#pragma once

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iomanip>
#include <sstream>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace obsbot_util {

constexpr size_t MAX_STATE_BYTES = 16384;
constexpr size_t MAX_STDIN_LINE_BYTES = 1024;
constexpr size_t MAX_EVENT_QUEUE_SIZE = 64;

inline std::string jsonEscape(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

inline std::string sanitizePlain(const std::string &s, size_t maxLen = 64) {
    std::string out;
    out.reserve(std::min(s.size(), maxLen));
    for (unsigned char c : s) {
        if (out.size() >= maxLen) break;
        if (c < 0x20 || c == 0x7f) continue;
        if (c == '<' || c == '>') continue;
        out.push_back(static_cast<char>(c));
    }
    return out;
}

inline std::string formatFloat(double v, int prec = 2) {
    if (!std::isfinite(v)) v = 0.0;
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(prec) << v;
    return oss.str();
}

inline float zoomRatioToFactor(uint16_t ratio, float maxZoom) {
    float r = std::clamp(static_cast<float>(ratio), 0.0f, 100.0f);
    float mz = std::clamp(maxZoom, 1.0f, 10.0f);
    return 1.0f + (r / 100.0f) * (mz - 1.0f);
}

inline bool isPrivateDirStat(const struct stat &st) {
    return S_ISDIR(st.st_mode) &&
           st.st_uid == getuid() &&
           (st.st_mode & 0777) == 0700;
}

inline bool isPrivateDir(const std::string &path) {
    if (path.empty() || path[0] != '/') return false;
    struct stat st{};
    if (lstat(path.c_str(), &st) != 0) return false;
    return isPrivateDirStat(st);
}

inline std::string resolveStateDir(const char *xdgStateHome, const char *home) {
    if (xdgStateHome && xdgStateHome[0] == '/') {
        std::string base(xdgStateHome);
        while (base.size() > 1 && base.back() == '/') base.pop_back();
        return base + "/omarchy";
    }
    if (home && home[0] == '/') {
        std::string base(home);
        while (base.size() > 1 && base.back() == '/') base.pop_back();
        return base + "/.local/state/omarchy";
    }
    // Never fall back to world-writable /tmp.
    return "";
}

inline std::string stateDir() {
    return resolveStateDir(getenv("XDG_STATE_HOME"), getenv("HOME"));
}

inline std::string resolveLockDir(const char *xdgRuntimeDir, const char *xdgStateHome, const char *home) {
    if (xdgRuntimeDir && xdgRuntimeDir[0] == '/') {
        std::string rt(xdgRuntimeDir);
        while (rt.size() > 1 && rt.back() == '/') rt.pop_back();
        if (isPrivateDir(rt)) return rt;
    }
    return resolveStateDir(xdgStateHome, home);
}

inline bool ensurePrivateDir(const std::string &dir) {
    if (dir.empty() || dir[0] != '/') return false;
    std::string cur;
    for (size_t i = 0; i < dir.size(); ++i) {
        cur.push_back(dir[i]);
        if (dir[i] == '/' && cur.size() > 1) {
            if (mkdir(cur.c_str(), 0700) != 0 && errno != EEXIST) {
                return false;
            }
        }
    }
    if (mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST) {
        return false;
    }
    struct stat st{};
    if (lstat(dir.c_str(), &st) != 0) return false;
    if (!S_ISDIR(st.st_mode) || st.st_uid != getuid()) return false;
    if ((st.st_mode & 0777) != 0700) {
        if (chmod(dir.c_str(), 0700) != 0) return false;
    }
    return isPrivateDir(dir);
}

struct PersistedState {
    bool trackingGuard = false;
    bool hasLocalDefault = false;
    float defRoll = 0.0f;
    float defPitch = 0.0f;
    float defYaw = 0.0f;
    float defZoom = 1.0f;
};

inline bool extractJsonBool(const std::string &json, const std::string &key, bool defVal) {
    std::string pat = "\"" + key + "\"";
    auto pos = json.find(pat);
    if (pos == std::string::npos) return defVal;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return defVal;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    if (json.compare(pos, 4, "true") == 0) return true;
    if (json.compare(pos, 5, "false") == 0) return false;
    return defVal;
}

inline float extractJsonFloat(const std::string &json, const std::string &key, float defVal) {
    std::string pat = "\"" + key + "\"";
    auto pos = json.find(pat);
    if (pos == std::string::npos) return defVal;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return defVal;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    char *end = nullptr;
    float v = strtof(json.c_str() + pos, &end);
    if (end == json.c_str() + pos || !std::isfinite(v)) return defVal;
    return v;
}

inline PersistedState loadStateFromPath(const std::string &path) {
    PersistedState st;
    if (path.empty()) return st;

    int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return st;

    struct stat info{};
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_uid != getuid()) {
        close(fd);
        return st;
    }

    std::string raw;
    raw.reserve(256);
    char buf[1024];
    while (raw.size() <= MAX_STATE_BYTES) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return st;
        }
        if (n == 0) break;
        raw.append(buf, static_cast<size_t>(n));
    }
    close(fd);

    if (raw.size() > MAX_STATE_BYTES) return st;
    st.trackingGuard = extractJsonBool(raw, "trackingGuard", false);
    st.hasLocalDefault = extractJsonBool(raw, "hasLocalDefault", false);
    st.defRoll = std::clamp(extractJsonFloat(raw, "defRoll", 0.0f), -180.0f, 180.0f);
    st.defPitch = std::clamp(extractJsonFloat(raw, "defPitch", 0.0f), -180.0f, 180.0f);
    st.defYaw = std::clamp(extractJsonFloat(raw, "defYaw", 0.0f), -180.0f, 180.0f);
    st.defZoom = std::clamp(extractJsonFloat(raw, "defZoom", 1.0f), 1.0f, 4.0f);
    return st;
}

inline bool writeAll(int fd, const char *data, size_t len) {
    size_t written = 0;
    while (written < len) {
        ssize_t n = write(fd, data + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        written += static_cast<size_t>(n);
    }
    return true;
}

inline bool saveStateToDir(const std::string &dir, const std::string &filename, const PersistedState &st) {
    if (dir.empty() || filename.empty() || filename.find('/') != std::string::npos) {
        return false;
    }
    if (!ensurePrivateDir(dir)) return false;

    int dirFd = open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dirFd < 0) return false;

    struct stat dirInfo{};
    if (fstat(dirFd, &dirInfo) != 0 || !isPrivateDirStat(dirInfo)) {
        close(dirFd);
        return false;
    }

    // Refuse to replace a symlink or a file owned by another user.
    struct stat targetInfo{};
    if (fstatat(dirFd, filename.c_str(), &targetInfo, AT_SYMLINK_NOFOLLOW) == 0) {
        if (!S_ISREG(targetInfo.st_mode) || targetInfo.st_uid != getuid()) {
            close(dirFd);
            return false;
        }
    }

    std::string tmpName = filename + ".tmp." + std::to_string(getpid());
    int fd = openat(dirFd, tmpName.c_str(),
                    O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        close(dirFd);
        return false;
    }

    struct stat tmpInfo{};
    if (fstat(fd, &tmpInfo) != 0 || !S_ISREG(tmpInfo.st_mode) ||
        tmpInfo.st_uid != getuid() || fchmod(fd, 0600) != 0) {
        close(fd);
        unlinkat(dirFd, tmpName.c_str(), 0);
        close(dirFd);
        return false;
    }

    std::ostringstream oss;
    oss << "{"
        << "\"trackingGuard\":" << (st.trackingGuard ? "true" : "false") << ","
        << "\"hasLocalDefault\":" << (st.hasLocalDefault ? "true" : "false") << ","
        << "\"defRoll\":" << formatFloat(std::clamp(st.defRoll, -180.0f, 180.0f)) << ","
        << "\"defPitch\":" << formatFloat(std::clamp(st.defPitch, -180.0f, 180.0f)) << ","
        << "\"defYaw\":" << formatFloat(std::clamp(st.defYaw, -180.0f, 180.0f)) << ","
        << "\"defZoom\":" << formatFloat(std::clamp(st.defZoom, 1.0f, 4.0f))
        << "}\n";
    std::string payload = oss.str();

    bool ok = writeAll(fd, payload.data(), payload.size()) && (fsync(fd) == 0);
    close(fd);
    if (!ok) {
        unlinkat(dirFd, tmpName.c_str(), 0);
        close(dirFd);
        return false;
    }

    ok = (renameat(dirFd, tmpName.c_str(), dirFd, filename.c_str()) == 0);
    if (!ok) {
        unlinkat(dirFd, tmpName.c_str(), 0);
    }
    close(dirFd);
    return ok;
}

class InstanceLock {
public:
    InstanceLock() = default;
    ~InstanceLock() { release(); }

    InstanceLock(const InstanceLock &) = delete;
    InstanceLock &operator=(const InstanceLock &) = delete;

    bool acquire(const std::string &dir, const std::string &lockName, std::string &errOut) {
        release();
        if (dir.empty() || lockName.empty() || lockName.find('/') != std::string::npos) {
            errOut = "no private runtime directory available for lock";
            return false;
        }
        if (!ensurePrivateDir(dir)) {
            errOut = "lock directory is not private (mode 0700 owned by user)";
            return false;
        }

        int dirFd = open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (dirFd < 0) {
            errOut = "failed to open lock directory";
            return false;
        }
        struct stat dirInfo{};
        if (fstat(dirFd, &dirInfo) != 0 || !isPrivateDirStat(dirInfo)) {
            close(dirFd);
            errOut = "lock directory failed ownership/mode check";
            return false;
        }

        int fd = openat(dirFd, lockName.c_str(),
                        O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
        close(dirFd);
        if (fd < 0) {
            errOut = "failed to open lock file (symlink or permission error)";
            return false;
        }

        struct stat info{};
        if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) ||
            info.st_uid != getuid() || fchmod(fd, 0600) != 0) {
            close(fd);
            errOut = "lock file is not a regular file owned by this user";
            return false;
        }

        if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
            close(fd);
            errOut = "another obsbot-ctl watch instance is already running";
            return false;
        }

        fd_ = fd;
        return true;
    }

    void release() {
        if (fd_ >= 0) {
            flock(fd_, LOCK_UN);
            close(fd_);
            fd_ = -1;
        }
    }

    bool held() const { return fd_ >= 0; }

private:
    int fd_ = -1;
};

} // namespace obsbot_util
