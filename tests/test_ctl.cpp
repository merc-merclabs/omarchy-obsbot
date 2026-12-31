#include <cassert>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/obsbot-util.hpp"

using namespace obsbot_util;

static std::string makeTempDir() {
    char tmpl[] = "/tmp/obsbot-ctl-test-XXXXXX";
    char *dir = mkdtemp(tmpl);
    assert(dir != nullptr);
    assert(chmod(dir, 0700) == 0);
    return std::string(dir);
}

static void removeAll(const std::string &path) {
    // Simple cleanup for test files/dirs we created under /tmp/obsbot-ctl-test-*.
    struct stat st{};
    if (lstat(path.c_str(), &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        rmdir(path.c_str());
    } else {
        unlink(path.c_str());
    }
}

int main() {
    // 1. jsonEscape & sanitizePlain
    assert(jsonEscape("a\"b\\c\nd\x01") == "a\\\"b\\\\c\\nd\\u0001");
    assert(sanitizePlain("<img src=x>OBSBOT\x07\nTiny", 64) == "img src=xOBSBOTTiny");
    assert(sanitizePlain(std::string(100, 'A'), 16).size() == 16);

    // 2. zoomRatioToFactor bounds
    assert(formatFloat(zoomRatioToFactor(0, 4.0f)) == "1.00");
    assert(formatFloat(zoomRatioToFactor(100, 4.0f)) == "4.00");
    assert(formatFloat(zoomRatioToFactor(500, 4.0f)) == "4.00");
    assert(formatFloat(zoomRatioToFactor(50, 2.0f)) == "1.50");

    // 3. No /tmp fallback when env vars are unset or relative
    assert(resolveStateDir(nullptr, nullptr).empty());
    assert(resolveStateDir("relative/path", "relative/home").empty());
    assert(resolveStateDir("/home/u/.state", "/home/u") == "/home/u/.state/omarchy");
    assert(resolveStateDir(nullptr, "/home/u/") == "/home/u/.local/state/omarchy");
    assert(resolveLockDir(nullptr, nullptr, nullptr).empty());

    // 4. Hardened saveStateToDir & loadStateFromPath
    std::string root = makeTempDir();
    std::string stateSub = root + "/state";
    std::string stateFile = stateSub + "/merc-obsbot.json";

    PersistedState orig;
    orig.trackingGuard = true;
    orig.hasLocalDefault = true;
    orig.defRoll = 1.5f;
    orig.defPitch = -4.25f;
    orig.defYaw = 12.0f;
    orig.defZoom = 2.5f;

    assert(saveStateToDir(stateSub, "merc-obsbot.json", orig));

    // Verify 0700 directory and 0600 file permissions.
    struct stat dirSt{};
    assert(lstat(stateSub.c_str(), &dirSt) == 0);
    assert((dirSt.st_mode & 0777) == 0700);
    struct stat fileSt{};
    assert(lstat(stateFile.c_str(), &fileSt) == 0);
    assert((fileSt.st_mode & 0777) == 0600);

    // Verify round-trip load.
    PersistedState loaded = loadStateFromPath(stateFile);
    assert(loaded.trackingGuard == true);
    assert(loaded.hasLocalDefault == true);
    assert(formatFloat(loaded.defPitch) == "-4.25");
    assert(formatFloat(loaded.defYaw) == "12.00");
    assert(formatFloat(loaded.defZoom) == "2.50");

    // 5. Refuse symlink on load and save (O_NOFOLLOW)
    std::string victim = root + "/victim.txt";
    int vfd = open(victim.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(vfd >= 0);
    const char *victimBody = "{\"trackingGuard\":true}\n";
    assert(write(vfd, victimBody, strlen(victimBody)) == static_cast<ssize_t>(strlen(victimBody)));
    close(vfd);

    std::string symState = stateSub + "/sym.json";
    assert(symlink(victim.c_str(), symState.c_str()) == 0);
    PersistedState fromSym = loadStateFromPath(symState);
    assert(fromSym.trackingGuard == false); // symlink must be ignored
    assert(!saveStateToDir(stateSub, "sym.json", orig)); // must refuse replacing symlink

    // 6. Reject oversized (>16 KiB) state file
    std::string bigFile = stateSub + "/big.json";
    int bfd = open(bigFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(bfd >= 0);
    std::string bigPayload = "{\"trackingGuard\":true,\"pad\":\"" + std::string(MAX_STATE_BYTES + 100, 'x') + "\"}\n";
    assert(write(bfd, bigPayload.data(), bigPayload.size()) == static_cast<ssize_t>(bigPayload.size()));
    close(bfd);
    PersistedState fromBig = loadStateFromPath(bigFile);
    assert(fromBig.trackingGuard == false);

    // 7. Single-instance flock lock tests
    std::string lockDir = root + "/run";
    std::string lockErr;
    InstanceLock lock1;
    assert(lock1.acquire(lockDir, "merc-obsbot.lock", lockErr));
    assert(lock1.held());

    // Lock file mode must be 0600.
    struct stat lockSt{};
    assert(lstat((lockDir + "/merc-obsbot.lock").c_str(), &lockSt) == 0);
    assert((lockSt.st_mode & 0777) == 0600);

    // Second lock must fail while first is held.
    InstanceLock lock2;
    assert(!lock2.acquire(lockDir, "merc-obsbot.lock", lockErr));
    assert(lockErr.find("already running") != std::string::npos);

    // After release, second lock succeeds.
    lock1.release();
    assert(lock2.acquire(lockDir, "merc-obsbot.lock", lockErr));
    lock2.release();

    // Refuse symlinked lock file.
    std::string symLock = lockDir + "/sym.lock";
    assert(symlink(victim.c_str(), symLock.c_str()) == 0);
    InstanceLock lock3;
    assert(!lock3.acquire(lockDir, "sym.lock", lockErr));

    // Clean up temp files.
    removeAll(symLock);
    removeAll(lockDir + "/merc-obsbot.lock");
    removeAll(lockDir);
    removeAll(bigFile);
    removeAll(symState);
    removeAll(stateFile);
    removeAll(stateSub);
    removeAll(victim);
    removeAll(root);

    std::cout << "PASS: all obsbot-ctl C++ utility, permission, symlink, and lock tests succeeded.\n";
    return 0;
}
