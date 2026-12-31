#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "dev/dev.hpp"
#include "dev/devs.hpp"
#include "obsbot-util.hpp"

namespace {

using obsbot_util::InstanceLock;
using obsbot_util::MAX_EVENT_QUEUE_SIZE;
using obsbot_util::MAX_STDIN_LINE_BYTES;
using obsbot_util::PersistedState;
using obsbot_util::formatFloat;
using obsbot_util::jsonEscape;
using obsbot_util::loadStateFromPath;
using obsbot_util::resolveLockDir;
using obsbot_util::sanitizePlain;
using obsbot_util::saveStateToDir;
using obsbot_util::stateDir;
using obsbot_util::zoomRatioToFactor;

constexpr const char *STATE_FILE_NAME = "merc-obsbot.json";
constexpr const char *LOCK_FILE_NAME = "merc-obsbot.lock";

volatile sig_atomic_t g_sigStop = 0;
int g_sigWakeWriteFd = -1;

void handleSignal(int) {
    g_sigStop = 1;
    if (g_sigWakeWriteFd >= 0) {
        char b = 's';
        ssize_t ignored = write(g_sigWakeWriteFd, &b, 1);
        (void)ignored;
    }
}

void quiet_log(int32_t, const char *, va_list, void *) {}

PersistedState loadState() {
    std::string dir = stateDir();
    if (dir.empty()) return PersistedState{};
    return loadStateFromPath(dir + "/" + STATE_FILE_NAME);
}

void saveState(const PersistedState &st) {
    std::string dir = stateDir();
    if (dir.empty()) return;
    saveStateToDir(dir, STATE_FILE_NAME, st);
}

struct VideoHolder {
    int pid = 0;
    std::string name;
};

VideoHolder findVideoHolder(const std::string &videoDev) {
    VideoHolder res;
    if (videoDev.empty()) return res;
    pid_t selfPid = getpid();
    DIR *procDir = opendir("/proc");
    if (!procDir) return res;
    struct dirent *ent;
    while ((ent = readdir(procDir)) != nullptr) {
        if (ent->d_name[0] < '0' || ent->d_name[0] > '9') continue;
        int pid = atoi(ent->d_name);
        if (pid <= 0 || pid == selfPid) continue;
        std::string fdPath = std::string("/proc/") + ent->d_name + "/fd";
        DIR *fdDir = opendir(fdPath.c_str());
        if (!fdDir) continue;
        bool matched = false;
        struct dirent *fdEnt;
        while ((fdEnt = readdir(fdDir)) != nullptr) {
            if (fdEnt->d_name[0] == '.') continue;
            std::string linkPath = fdPath + "/" + fdEnt->d_name;
            char target[256];
            ssize_t n = readlink(linkPath.c_str(), target, sizeof(target) - 1);
            if (n > 0) {
                target[n] = '\0';
                if (videoDev == target) {
                    matched = true;
                    break;
                }
            }
        }
        closedir(fdDir);
        if (matched) {
            std::ifstream commFile(std::string("/proc/") + ent->d_name + "/comm");
            std::string comm;
            if (commFile.is_open()) std::getline(commFile, comm);
            comm = sanitizePlain(comm, 48);
            // Ignore our own UVC-control helper, shell preview, and PipeWire probe fds
            // (control-only opens do not block V4L2 video streaming).
            if (comm == "obsbot-ctl" || comm == "quickshell" ||
                comm == "omarchy-shell" || comm == "pipewire" ||
                comm == "wireplumber") {
                continue;
            }
            res.pid = pid;
            res.name = comm.empty() ? ("pid " + std::to_string(pid)) : comm;
            break;
        }
    }
    closedir(procDir);
    return res;
}

std::string productLabel(ObsbotProductType pt) {
    switch (pt) {
    case ObsbotProdTiny:      return "OBSBOT Tiny";
    case ObsbotProdTiny4k:    return "OBSBOT Tiny 4K";
    case ObsbotProdTiny2:     return "OBSBOT Tiny 2";
    case ObsbotProdTiny2Lite: return "OBSBOT Tiny 2 Lite";
    case ObsbotProdTinySE:    return "OBSBOT Tiny SE";
    case ObsbotProdTiny3:     return "OBSBOT Tiny 3";
    case ObsbotProdTiny3Lite: return "OBSBOT Tiny 3 Lite";
    case ObsbotProdMeet:      return "OBSBOT Meet";
    case ObsbotProdMeet4k:    return "OBSBOT Meet 4K";
    case ObsbotProdMeet2:     return "OBSBOT Meet 2";
    case ObsbotProdMeetSE:    return "OBSBOT Meet SE";
    case ObsbotProdTailAir:   return "OBSBOT Tail Air";
    case ObsbotProdTail2:     return "OBSBOT Tail 2";
    default:                  return "OBSBOT Camera";
    }
}

std::string aiModeName(uint8_t mode) {
    switch (mode) {
    case Device::AiWorkModeNone:       return "off";
    case Device::AiWorkModeGroup:      return "group";
    case Device::AiWorkModeHuman:      return "human";
    case Device::AiWorkModeHand:       return "hand";
    case Device::AiWorkModeWhiteBoard: return "whiteboard";
    case Device::AiWorkModeDesk:       return "desk";
    default:                           return "other";
    }
}

std::string aiSubModeName(uint8_t sub) {
    switch (sub) {
    case Device::AiSubModeNormal:    return "normal";
    case Device::AiSubModeUpperBody: return "upper_body";
    case Device::AiSubModeCloseUp:   return "close_up";
    case Device::AiSubModeHeadHide:  return "headless";
    case Device::AiSubModeLowerBody: return "lower_body";
    default:                         return "normal";
    }
}

std::string fovName(uint8_t fov) {
    switch (fov) {
    case Device::FovType86: return "wide";
    case Device::FovType78: return "medium";
    case Device::FovType65: return "narrow";
    default:                return "auto";
    }
}

float maxZoomForProduct(ObsbotProductType pt) {
    switch (pt) {
    case ObsbotProdTiny2:
    case ObsbotProdTiny2Lite:
    case ObsbotProdTiny4k:
    case ObsbotProdTinySE:
    case ObsbotProdMeet2:
    case ObsbotProdMeet4k:
    case ObsbotProdTailAir:
        return 4.0f;
    default:
        return 2.0f;
    }
}

struct StatusSignature {
    bool valid = false;
    uint8_t dev_status = 0;
    uint8_t ai_mode = 0;
    uint8_t ai_sub_mode = 0;
    uint16_t zoom_ratio = 0;
    uint8_t audio_auto_gain = 0;
    uint8_t sleep_micro = 0;
    uint8_t fov = 0;
    uint8_t hdr = 0;

    bool differs(const Device::CameraStatus &cs) const {
        return !valid ||
               dev_status != cs.tiny.dev_status ||
               ai_mode != cs.tiny.ai_mode ||
               ai_sub_mode != cs.tiny.ai_sub_mode ||
               zoom_ratio != cs.tiny.zoom_ratio ||
               audio_auto_gain != cs.tiny.audio_auto_gain ||
               sleep_micro != cs.tiny.sleep_micro ||
               fov != cs.tiny.fov ||
               hdr != cs.tiny.hdr;
    }

    void update(const Device::CameraStatus &cs) {
        valid = true;
        dev_status = cs.tiny.dev_status;
        ai_mode = cs.tiny.ai_mode;
        ai_sub_mode = cs.tiny.ai_sub_mode;
        zoom_ratio = cs.tiny.zoom_ratio;
        audio_auto_gain = cs.tiny.audio_auto_gain;
        sleep_micro = cs.tiny.sleep_micro;
        fov = cs.tiny.fov;
        hdr = cs.tiny.hdr;
    }
};

class ObsbotDaemon {
public:
    ObsbotDaemon() : state_(loadState()) {}

    ~ObsbotDaemon() {
        closeWakePipe();
    }

    void emitLine(const std::string &line) {
        std::lock_guard<std::mutex> lk(outMtx_);
        std::cout << line << "\n" << std::flush;
    }

    std::shared_ptr<Device> currentDev() {
        std::lock_guard<std::mutex> lk(devMtx_);
        return dev_;
    }

    void wakeLoop() {
        int fd = wakePipe_[1];
        if (fd >= 0) {
            char b = 'w';
            ssize_t ignored = write(fd, &b, 1);
            (void)ignored;
        }
    }

    struct QueuedEvent {
        std::string line;
        bool internal = false;
    };

    void enqueueEvent(const std::string &ev, bool internal = false) {
        {
            std::lock_guard<std::mutex> lk(evMtx_);
            if (shuttingDown_) return;
            // Coalesce duplicate internal status_push events.
            if (internal && ev == "_status_push" && !evQueue_.empty() &&
                evQueue_.back().internal && evQueue_.back().line == "_status_push") {
                return;
            }
            if (evQueue_.size() >= MAX_EVENT_QUEUE_SIZE) {
                // Drop oldest coalescable push first, otherwise oldest queued event.
                auto it = std::find_if(evQueue_.begin(), evQueue_.end(), [](const QueuedEvent &q) {
                    return q.internal && q.line == "_status_push";
                });
                if (it != evQueue_.end()) {
                    evQueue_.erase(it);
                } else {
                    evQueue_.pop_front();
                }
            }
            evQueue_.push_back(QueuedEvent{ev, internal});
        }
        wakeLoop();
    }

    void refreshDeviceHandle() {
        auto list = Devices::get().getDevList();
        std::shared_ptr<Device> next = list.empty() ? nullptr : list.front();
        std::shared_ptr<Device> prev;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lk(devMtx_);
            if (next != dev_) {
                prev = dev_;
                dev_ = next;
                changed = true;
            }
        }
        if (changed) {
            if (prev) {
                prev->enableDevStatusCallback(false);
                prev->setDevStatusCallbackFunc([](void *, const void *) {}, nullptr);
            }
            {
                std::lock_guard<std::mutex> slk(sigMtx_);
                lastSig_.valid = false;
            }
            if (next) {
                if (watchMode_) {
                    next->setDevStatusCallbackFunc(
                        [this](void *, const void *data) {
                            if (!data || shuttingDown_) return;
                            const auto *cs = static_cast<const Device::CameraStatus *>(data);
                            onDeviceStatusPush(*cs);
                        },
                        nullptr);
                    next->enableDevStatusCallback(true);
                }
                devReadyCv_.notify_all();
            }
        }
    }

    void onDeviceStatusPush(const Device::CameraStatus &cs) {
        bool guardActive = false;
        {
            std::lock_guard<std::mutex> lk(stateMtx_);
            guardActive = state_.trackingGuard;
        }

        if (guardActive && cs.tiny.dev_status == Device::DevStatusRun &&
            cs.tiny.ai_mode != Device::AiWorkModeNone) {
            auto now = std::chrono::steady_clock::now();
            bool shouldTrigger = false;
            {
                std::lock_guard<std::mutex> lk(guardMtx_);
                if (now - lastGuardTrigger_ > std::chrono::milliseconds(1500)) {
                    lastGuardTrigger_ = now;
                    shouldTrigger = true;
                }
            }
            if (shouldTrigger) {
                enqueueEvent("_guard " + std::to_string(static_cast<int>(cs.tiny.ai_mode)), true);
                return;
            }
        }

        bool changed = false;
        {
            std::lock_guard<std::mutex> lk(sigMtx_);
            if (lastSig_.differs(cs)) {
                lastSig_.update(cs);
                changed = true;
            }
        }
        if (watchMode_ && changed) {
            enqueueEvent("_status_push", true);
        }
    }

    void disarmTrackingGuardIfActive() {
        std::lock_guard<std::mutex> lk(stateMtx_);
        if (state_.trackingGuard) {
            state_.trackingGuard = false;
            saveState(state_);
        }
    }

    bool disableActiveGesturesLocked(const std::shared_ptr<Device> &dev, bool forceAll) {
        if (!dev) return false;
        bool changed = false;
        if (forceAll) {
            dev->aiSetGestureCtrlIndividualR(0, false);
            dev->aiSetGestureCtrlIndividualR(1, false);
            dev->aiSetGestureCtrlIndividualR(2, false);
            return true;
        }
        Device::AiStatus ai{};
        if (dev->aiGetAiStatusR(&ai) == RM_RET_OK) {
            if (ai.gesture_target) {
                dev->aiSetGestureCtrlIndividualR(0, false);
                changed = true;
            }
            if (ai.gesture_zoom) {
                dev->aiSetGestureCtrlIndividualR(1, false);
                changed = true;
            }
            if (ai.gesture_dynamic_zoom) {
                dev->aiSetGestureCtrlIndividualR(2, false);
                changed = true;
            }
        }
        return changed;
    }

    void enforceGuardOnConnect() {
        bool guardActive = false;
        {
            std::lock_guard<std::mutex> lk(stateMtx_);
            guardActive = state_.trackingGuard;
        }
        if (!guardActive) return;
        auto dev = currentDev();
        if (!dev) return;
        bool changed = false;
        bool stoppedTracking = false;
        {
            std::lock_guard<std::mutex> lk(cmdMtx_);
            if (disableActiveGesturesLocked(dev, false)) {
                changed = true;
            }
            dev->cameraSetBootModeU(Device::AiWorkModeNone, Device::AiSubModeNormal);
            Device::CameraStatus cs{};
            if (dev->cameraGetCameraStatusU(cs) != RM_RET_OK) {
                cs = dev->cameraStatus();
            }
            if (cs.tiny.dev_status == Device::DevStatusRun &&
                cs.tiny.ai_mode != Device::AiWorkModeNone) {
                {
                    std::lock_guard<std::mutex> glk(guardMtx_);
                    lastGuardTrigger_ = std::chrono::steady_clock::now();
                }
                dev->cameraSetAiModeU(Device::AiWorkModeNone, 0);
                std::this_thread::sleep_for(std::chrono::milliseconds(120));
                dev->aiTrgGimbalBootPosR(false);
                stoppedTracking = true;
                changed = true;
            }
        }
        if (stoppedTracking) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        } else if (changed) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    void triggerTrackingGuard(uint8_t prevMode) {
        bool guardActive = false;
        {
            std::lock_guard<std::mutex> lk(stateMtx_);
            guardActive = state_.trackingGuard;
        }
        if (!guardActive) return;
        auto dev = currentDev();
        if (!dev) return;
        bool stopped = false;
        {
            std::lock_guard<std::mutex> lk(cmdMtx_);
            Device::CameraStatus cs{};
            if (dev->cameraGetCameraStatusU(cs) == RM_RET_OK &&
                (cs.tiny.dev_status != Device::DevStatusRun ||
                 cs.tiny.ai_mode == Device::AiWorkModeNone)) {
                return;
            }
            disableActiveGesturesLocked(dev, false);
            dev->cameraSetBootModeU(Device::AiWorkModeNone, Device::AiSubModeNormal);
            dev->cameraSetAiModeU(Device::AiWorkModeNone, 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(120));
            dev->aiTrgGimbalBootPosR(false);
            stopped = true;
        }
        if (!stopped) return;
        emitLine(std::string("{\"type\":\"guard_triggered\",\"prevAiMode\":\"") +
                 aiModeName(prevMode) + "\"}");
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        emitStatus(false);
    }

    void emitStatus(bool scanVideo = true) {
        auto dev = currentDev();
        PersistedState stCopy;
        {
            std::lock_guard<std::mutex> lk(stateMtx_);
            stCopy = state_;
        }

        if (!dev) {
            std::ostringstream oss;
            oss << "{\"type\":\"status\",\"connected\":false"
                << ",\"trackingGuard\":" << (stCopy.trackingGuard ? "true" : "false")
                << "}";
            emitLine(oss.str());
            return;
        }

        std::lock_guard<std::mutex> lk(cmdMtx_);
        Device::CameraStatus cs{};
        int rCs = dev->cameraGetCameraStatusU(cs);
        if (rCs != RM_RET_OK) {
            cs = dev->cameraStatus();
        }
        {
            std::lock_guard<std::mutex> slk(sigMtx_);
            lastSig_.update(cs);
        }

        Device::AiStatus ai{};
        int rAi = dev->aiGetAiStatusR(&ai);

        Device::PresetPosInfo bootPos{};
        int rBoot = dev->aiGetGimbalBootPosR(&bootPos);

        Device::AiGimbalStateInfo gs{};
        int rGs = dev->aiGetGimbalStateR(&gs);
        float pitch = 0.0f, yaw = 0.0f, roll = 0.0f;
        if (rGs == RM_RET_OK) {
            roll = gs.roll_motor;
            pitch = gs.pitch_motor;
            yaw = gs.yaw_motor;
        } else {
            float xyz[3] = {0, 0, 0};
            if (dev->gimbalGetAttitudeInfoR(xyz) == RM_RET_OK) {
                roll = xyz[0];
                pitch = xyz[1];
                yaw = xyz[2];
            }
        }

        ObsbotProductType pt = dev->productType();
        float maxZoom = maxZoomForProduct(pt);
        uint16_t zoomRatio = std::min<uint16_t>(cs.tiny.zoom_ratio, 100);
        float zoomFactor = zoomRatioToFactor(zoomRatio, maxZoom);

        std::string videoDev = sanitizePlain(dev->videoDevPath(), 64);
        VideoHolder holder;
        if (scanVideo) {
            holder = findVideoHolder(videoDev);
            lastHolder_ = holder;
        } else {
            holder = lastHolder_;
        }

        bool sleeping = (cs.tiny.dev_status == Device::DevStatusSleep ||
                         cs.tiny.dev_status == Device::DevStatusPrivacy);
        bool trackingOn = (!sleeping && cs.tiny.ai_mode != Device::AiWorkModeNone);

        float defPitch = (rBoot == RM_RET_OK) ? bootPos.pitch : stCopy.defPitch;
        float defYaw = (rBoot == RM_RET_OK) ? bootPos.yaw : stCopy.defYaw;
        float defZoom = (rBoot == RM_RET_OK && bootPos.zoom >= 1.0f) ? bootPos.zoom : stCopy.defZoom;

        std::ostringstream oss;
        oss << "{\"type\":\"status\""
            << ",\"connected\":true"
            << ",\"model\":\"" << jsonEscape(productLabel(pt)) << "\""
            << ",\"sn\":\"" << jsonEscape(sanitizePlain(dev->devSn(), 32)) << "\""
            << ",\"firmware\":\"" << jsonEscape(sanitizePlain(dev->devVersion(), 32)) << "\""
            << ",\"videoDev\":\"" << jsonEscape(videoDev) << "\""
            << ",\"videoInUseBy\":\"" << jsonEscape(holder.name) << "\""
            << ",\"videoInUsePid\":" << holder.pid
            << ",\"sleeping\":" << (sleeping ? "true" : "false")
            << ",\"devStatus\":" << static_cast<int>(cs.tiny.dev_status)
            << ",\"tracking\":" << (trackingOn ? "true" : "false")
            << ",\"aiMode\":\"" << aiModeName(cs.tiny.ai_mode) << "\""
            << ",\"aiModeCode\":" << static_cast<int>(cs.tiny.ai_mode)
            << ",\"aiSubMode\":\"" << aiSubModeName(cs.tiny.ai_sub_mode) << "\""
            << ",\"aiSubModeCode\":" << static_cast<int>(cs.tiny.ai_sub_mode)
            << ",\"trackingGuard\":" << (stCopy.trackingGuard ? "true" : "false")
            << ",\"gestureTarget\":" << ((rAi == RM_RET_OK && ai.gesture_target) ? "true" : "false")
            << ",\"gestureZoom\":" << ((rAi == RM_RET_OK && ai.gesture_zoom) ? "true" : "false")
            << ",\"gestureDynZoom\":" << ((rAi == RM_RET_OK && ai.gesture_dynamic_zoom) ? "true" : "false")
            << ",\"zoomRatio\":" << zoomRatio
            << ",\"zoomFactor\":" << formatFloat(zoomFactor)
            << ",\"maxZoom\":" << formatFloat(maxZoom, 1)
            << ",\"fov\":\"" << fovName(cs.tiny.fov) << "\""
            << ",\"pitch\":" << formatFloat(pitch, 1)
            << ",\"yaw\":" << formatFloat(yaw, 1)
            << ",\"roll\":" << formatFloat(roll, 1)
            << ",\"defaultPitch\":" << formatFloat(defPitch, 1)
            << ",\"defaultYaw\":" << formatFloat(defYaw, 1)
            << ",\"defaultZoom\":" << formatFloat(defZoom, 2)
            << ",\"audioAgc\":" << (cs.tiny.audio_auto_gain ? "true" : "false")
            << ",\"sleepMic\":" << (cs.tiny.sleep_micro ? "true" : "false")
            << ",\"hdr\":" << (cs.tiny.hdr ? "true" : "false")
            << ",\"flipH\":" << (cs.tiny.image_flip_hor ? "true" : "false")
            << "}";
        emitLine(oss.str());
    }

    void emitAction(const std::string &action, bool ok, const std::string &detail = "") {
        std::ostringstream oss;
        oss << "{\"type\":\"action\",\"action\":\"" << jsonEscape(action) << "\""
            << ",\"ok\":" << (ok ? "true" : "false");
        if (!detail.empty()) {
            oss << ",\"detail\":\"" << jsonEscape(detail) << "\"";
        }
        oss << "}";
        emitLine(oss.str());
    }

    bool handleCommand(const std::string &rawLine, bool allowInternal = false) {
        std::istringstream iss(rawLine);
        std::string cmd;
        if (!(iss >> cmd)) return true;

        if (cmd == "quit" || cmd == "exit") {
            return false;
        }
        if (allowInternal && cmd == "_dev_changed") {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            refreshDeviceHandle();
            if (watchMode_) enforceGuardOnConnect();
            emitStatus(true);
            return true;
        }
        if (allowInternal && cmd == "_status_push") {
            emitStatus(false);
            return true;
        }
        if (allowInternal && cmd == "_guard") {
            int modeCode = 0;
            iss >> modeCode;
            triggerTrackingGuard(static_cast<uint8_t>(modeCode));
            return true;
        }
        if (cmd == "refresh" || cmd == "status" || cmd == "check_video") {
            refreshDeviceHandle();
            emitStatus(true);
            return true;
        }
        if (cmd == "guard") {
            std::string arg;
            iss >> arg;
            bool on = (arg == "on" || arg == "1" || arg == "true");
            {
                std::lock_guard<std::mutex> lk(stateMtx_);
                state_.trackingGuard = on;
                saveState(state_);
            }
            auto dev = currentDev();
            if (on && dev) {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                disableActiveGesturesLocked(dev, true);
                dev->cameraSetBootModeU(Device::AiWorkModeNone, Device::AiSubModeNormal);
                Device::CameraStatus cs{};
                if (dev->cameraGetCameraStatusU(cs) == RM_RET_OK &&
                    cs.tiny.dev_status == Device::DevStatusRun &&
                    cs.tiny.ai_mode != Device::AiWorkModeNone) {
                    dev->cameraSetAiModeU(Device::AiWorkModeNone, 0);
                }
            }
            emitAction("guard", true, on ? "on" : "off");
            if (on && dev) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            emitStatus(false);
            return true;
        }

        auto dev = currentDev();
        if (!dev) {
            refreshDeviceHandle();
            dev = currentDev();
        }
        if (!dev) {
            emitAction(cmd, false, "no_device");
            emitStatus(false);
            return true;
        }

        if (cmd == "tracking") {
            std::string modeArg, subArg;
            iss >> modeArg >> subArg;
            Device::AiWorkModeType mode = Device::AiWorkModeNone;
            if (modeArg == "human" || modeArg == "on" || modeArg == "1") mode = Device::AiWorkModeHuman;
            else if (modeArg == "group") mode = Device::AiWorkModeGroup;
            else if (modeArg == "hand") mode = Device::AiWorkModeHand;
            else if (modeArg == "desk") mode = Device::AiWorkModeDesk;
            else if (modeArg == "whiteboard") mode = Device::AiWorkModeWhiteBoard;
            else mode = Device::AiWorkModeNone;

            int sub = Device::AiSubModeNormal;
            if (subArg == "upper_body") sub = Device::AiSubModeUpperBody;
            else if (subArg == "close_up") sub = Device::AiSubModeCloseUp;
            else if (subArg == "headless") sub = Device::AiSubModeHeadHide;
            else if (subArg == "lower_body") sub = Device::AiSubModeLowerBody;

            if (mode != Device::AiWorkModeNone) {
                disarmTrackingGuardIfActive();
            }

            int rc = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                Device::CameraStatus cs{};
                if (mode != Device::AiWorkModeNone &&
                    dev->cameraGetCameraStatusU(cs) == RM_RET_OK &&
                    cs.tiny.dev_status != Device::DevStatusRun) {
                    dev->cameraSetDevRunStatusR(Device::DevStatusRun);
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
                rc = dev->cameraSetAiModeU(mode, sub);
            }
            emitAction("tracking", rc == RM_RET_OK, aiModeName(mode));
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            emitStatus(false);
            return true;
        }

        if (cmd == "home") {
            int rc = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                Device::CameraStatus cs{};
                bool wasSleeping = (dev->cameraGetCameraStatusU(cs) == RM_RET_OK &&
                                    cs.tiny.dev_status != Device::DevStatusRun);
                if (wasSleeping) {
                    dev->cameraSetDevRunStatusR(Device::DevStatusRun);
                    std::this_thread::sleep_for(std::chrono::milliseconds(550));
                }
                dev->cameraSetAiModeU(Device::AiWorkModeNone, 0);
                std::this_thread::sleep_for(std::chrono::milliseconds(80));
                rc = dev->aiTrgGimbalBootPosR(false);
            }
            emitAction("home", rc == RM_RET_OK);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            emitStatus(false);
            return true;
        }

        if (cmd == "save_default") {
            int rc = RM_RET_ERR;
            std::string detail;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                Device::CameraStatus cs{};
                if (dev->cameraGetCameraStatusU(cs) != RM_RET_OK) {
                    cs = dev->cameraStatus();
                }
                if (cs.tiny.dev_status != Device::DevStatusRun) {
                    detail = "camera_sleeping";
                } else {
                    Device::AiGimbalStateInfo gs{};
                    float roll = 0.0f, pitch = 0.0f, yaw = 0.0f;
                    bool gotAngle = false;
                    if (dev->aiGetGimbalStateR(&gs) == RM_RET_OK) {
                        roll = gs.roll_motor;
                        pitch = gs.pitch_motor;
                        yaw = gs.yaw_motor;
                        gotAngle = true;
                    } else {
                        float xyz[3] = {0, 0, 0};
                        if (dev->gimbalGetAttitudeInfoR(xyz) == RM_RET_OK) {
                            roll = xyz[0];
                            pitch = xyz[1];
                            yaw = xyz[2];
                            gotAngle = true;
                        }
                    }

                    if (!gotAngle) {
                        detail = "gimbal_read_failed";
                    } else {
                        float maxZoom = maxZoomForProduct(dev->productType());
                        float zoomFactor = zoomRatioToFactor(cs.tiny.zoom_ratio, maxZoom);
                        Device::PresetPosInfo preset{};
                        std::memset(&preset, 0, sizeof(preset));
                        preset.id = 0;
                        preset.roll = roll;
                        preset.pitch = pitch;
                        preset.yaw = yaw;
                        preset.zoom = zoomFactor;
                        rc = dev->aiSetGimbalBootPosR(preset, false);
                        if (rc == RM_RET_OK) {
                            std::lock_guard<std::mutex> slk(stateMtx_);
                            state_.hasLocalDefault = true;
                            state_.defRoll = roll;
                            state_.defPitch = pitch;
                            state_.defYaw = yaw;
                            state_.defZoom = zoomFactor;
                            saveState(state_);
                            detail = "saved";
                        } else {
                            detail = "sdk_error";
                        }
                    }
                }
            }
            emitAction("save_default", rc == RM_RET_OK, detail);
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            emitStatus(false);
            return true;
        }

        if (cmd == "center") {
            int rc = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                dev->cameraSetAiModeU(Device::AiWorkModeNone, 0);
                std::this_thread::sleep_for(std::chrono::milliseconds(80));
                rc = dev->gimbalRstPosR();
            }
            emitAction("center", rc == RM_RET_OK);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            emitStatus(false);
            return true;
        }

        if (cmd == "nudge") {
            float dpitch = 0.0f, dyaw = 0.0f;
            iss >> dpitch >> dyaw;
            dpitch = std::clamp(dpitch, -30.0f, 30.0f);
            dyaw = std::clamp(dyaw, -45.0f, 45.0f);
            int rc = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                Device::CameraStatus cs{};
                if (dev->cameraGetCameraStatusU(cs) == RM_RET_OK &&
                    cs.tiny.dev_status != Device::DevStatusRun) {
                    dev->cameraSetDevRunStatusR(Device::DevStatusRun);
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
                dev->cameraSetAiModeU(Device::AiWorkModeNone, 0);
                Device::AiGimbalStateInfo gs{};
                float curPitch = 0.0f, curYaw = 0.0f;
                if (dev->aiGetGimbalStateR(&gs) == RM_RET_OK) {
                    curPitch = gs.pitch_motor;
                    curYaw = gs.yaw_motor;
                } else {
                    float xyz[3] = {0, 0, 0};
                    if (dev->gimbalGetAttitudeInfoR(xyz) == RM_RET_OK) {
                        curPitch = xyz[1];
                        curYaw = xyz[2];
                    }
                }
                float targetPitch = std::clamp(curPitch + dpitch, -45.0f, 45.0f);
                float targetYaw = std::clamp(curYaw + dyaw, -120.0f, 120.0f);
                rc = dev->gimbalSetSpeedPositionR(0.0f, targetPitch, targetYaw, 0.0f, 35.0f, 35.0f);
            }
            emitAction("nudge", rc == RM_RET_OK);
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            emitStatus(false);
            return true;
        }

        if (cmd == "zoom") {
            int pct = 0;
            iss >> pct;
            pct = std::clamp(pct, 0, 100);
            int rc = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                Device::CameraStatus cs{};
                if (dev->cameraGetCameraStatusU(cs) == RM_RET_OK &&
                    cs.tiny.dev_status != Device::DevStatusRun) {
                    dev->cameraSetDevRunStatusR(Device::DevStatusRun);
                    std::this_thread::sleep_for(std::chrono::milliseconds(550));
                }
                float maxZoom = maxZoomForProduct(dev->productType());
                float factor = zoomRatioToFactor(static_cast<uint16_t>(pct), maxZoom);
                uint32_t zoom100 = static_cast<uint32_t>(std::lround(factor * 100.0f));
                rc = dev->cameraSetZoomWithSpeedAbsoluteR(zoom100, 255);
                if (rc != RM_RET_OK) {
                    // Fallback for models that only accept normalized 1.0~2.0 UVC zoom.
                    float norm = 1.0f + (static_cast<float>(pct) / 100.0f);
                    rc = dev->cameraSetZoomAbsoluteR(norm);
                }
            }
            emitAction("zoom", rc == RM_RET_OK);
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            emitStatus(false);
            return true;
        }

        if (cmd == "fov") {
            std::string arg;
            iss >> arg;
            Device::FovType f = Device::FovType86;
            if (arg == "medium") f = Device::FovType78;
            else if (arg == "narrow") f = Device::FovType65;
            int rc = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                rc = dev->cameraSetFovU(f);
            }
            emitAction("fov", rc == RM_RET_OK);
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            emitStatus(false);
            return true;
        }

        if (cmd == "sleep") {
            std::string arg;
            iss >> arg;
            bool goSleep = (arg == "on" || arg == "1" || arg == "true");
            int rc = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                if (goSleep) {
                    dev->cameraSetAiModeU(Device::AiWorkModeNone, 0);
                    std::this_thread::sleep_for(std::chrono::milliseconds(60));
                }
                rc = dev->cameraSetDevRunStatusR(goSleep ? Device::DevStatusSleep : Device::DevStatusRun);
                if (goSleep) {
                    // If a video stream was still tearing down, retry once so sleep sticks.
                    std::this_thread::sleep_for(std::chrono::milliseconds(350));
                    Device::CameraStatus cs{};
                    if (dev->cameraGetCameraStatusU(cs) == RM_RET_OK &&
                        cs.tiny.dev_status == Device::DevStatusRun) {
                        rc = dev->cameraSetDevRunStatusR(Device::DevStatusSleep);
                    }
                }
            }
            emitAction("sleep", rc == RM_RET_OK, goSleep ? "on" : "off");
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            emitStatus(false);
            return true;
        }

        if (cmd == "gesture_target") {
            std::string arg;
            iss >> arg;
            bool on = (arg == "on" || arg == "1" || arg == "true");
            if (on) disarmTrackingGuardIfActive();
            int rc = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                rc = dev->aiSetGestureCtrlIndividualR(0, on);
            }
            emitAction("gesture_target", rc == RM_RET_OK, on ? "on" : "off");
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            emitStatus(false);
            return true;
        }

        if (cmd == "gesture_zoom") {
            std::string arg;
            iss >> arg;
            bool on = (arg == "on" || arg == "1" || arg == "true");
            if (on) disarmTrackingGuardIfActive();
            int rc1 = RM_RET_ERR, rc2 = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                rc1 = dev->aiSetGestureCtrlIndividualR(1, on);
                rc2 = dev->aiSetGestureCtrlIndividualR(2, on);
            }
            emitAction("gesture_zoom", (rc1 == RM_RET_OK || rc2 == RM_RET_OK), on ? "on" : "off");
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            emitStatus(false);
            return true;
        }

        if (cmd == "gestures_all") {
            std::string arg;
            iss >> arg;
            bool on = (arg == "on" || arg == "1" || arg == "true");
            if (on) disarmTrackingGuardIfActive();
            int rc = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                rc = dev->aiSetGestureCtrlIndividualR(0, on);
                dev->aiSetGestureCtrlIndividualR(1, on);
                dev->aiSetGestureCtrlIndividualR(2, on);
            }
            emitAction("gestures_all", rc == RM_RET_OK, on ? "on" : "off");
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            emitStatus(false);
            return true;
        }

        if (cmd == "agc") {
            std::string arg;
            iss >> arg;
            bool on = (arg == "on" || arg == "1" || arg == "true");
            int rc = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                rc = dev->cameraSetAudioAutoGainU(on);
            }
            emitAction("agc", rc == RM_RET_OK, on ? "on" : "off");
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            emitStatus(false);
            return true;
        }

        if (cmd == "sleep_mic") {
            std::string arg;
            iss >> arg;
            bool on = (arg == "on" || arg == "1" || arg == "true");
            int rc = RM_RET_ERR;
            {
                std::lock_guard<std::mutex> lk(cmdMtx_);
                rc = dev->cameraSetMicrophoneDuringSleepU(on ? 1 : 0);
            }
            emitAction("sleep_mic", rc == RM_RET_OK, on ? "on" : "off");
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            emitStatus(false);
            return true;
        }

        emitAction(cmd, false, "unknown_command");
        return true;
    }

    bool waitForInitialDevice(int maxWaitMs) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(maxWaitMs);
        while (std::chrono::steady_clock::now() < deadline && !g_sigStop) {
            refreshDeviceHandle();
            if (currentDev()) return true;
            std::unique_lock<std::mutex> lk(devReadyMtx_);
            devReadyCv_.wait_for(lk, std::chrono::milliseconds(100));
        }
        refreshDeviceHandle();
        return currentDev() != nullptr;
    }

    int runWatch() {
        std::string lockErr;
        std::string lockDir = resolveLockDir(
            getenv("XDG_RUNTIME_DIR"), getenv("XDG_STATE_HOME"), getenv("HOME"));
        if (!instanceLock_.acquire(lockDir, LOCK_FILE_NAME, lockErr)) {
            std::cerr << "obsbot-ctl: " << lockErr << "\n";
            return 2;
        }

        if (pipe2(wakePipe_, O_NONBLOCK | O_CLOEXEC) != 0) {
            std::cerr << "obsbot-ctl: failed to initialize wakeup pipe\n";
            return 1;
        }

        g_sigStop = 0;
        g_sigWakeWriteFd = wakePipe_[1];
        struct sigaction sa{};
        sa.sa_handler = handleSignal;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGTERM, &sa, nullptr);
        sigaction(SIGINT, &sa, nullptr);

        int stdinFlags = fcntl(STDIN_FILENO, F_GETFL, 0);
        if (stdinFlags >= 0) {
            fcntl(STDIN_FILENO, F_SETFL, stdinFlags | O_NONBLOCK);
        }

        watchMode_ = true;
        auto &devs = Devices::get();
        devs.setEnableMdnsScan(false);
        devs.setDevChangedCallback(
            [this](std::string, bool, void *) {
                devReadyCv_.notify_all();
                enqueueEvent("_dev_changed", true);
            },
            nullptr);

        waitForInitialDevice(4000);
        enforceGuardOnConnect();
        emitStatus(true);

        std::string stdinBuf;
        bool discardingLine = false;
        bool stdinOpen = true;
        bool running = true;

        while (running && !g_sigStop) {
            // Drain queued events first.
            while (running && !g_sigStop) {
                QueuedEvent ev;
                {
                    std::lock_guard<std::mutex> lk(evMtx_);
                    if (evQueue_.empty()) break;
                    ev = evQueue_.front();
                    evQueue_.pop_front();
                }
                if (!handleCommand(ev.line, ev.internal)) {
                    running = false;
                    break;
                }
            }
            if (!running || g_sigStop) break;

            struct pollfd fds[2];
            nfds_t nfds = 0;
            fds[nfds].fd = wakePipe_[0];
            fds[nfds].events = POLLIN;
            fds[nfds].revents = 0;
            ++nfds;

            if (stdinOpen) {
                fds[nfds].fd = STDIN_FILENO;
                fds[nfds].events = POLLIN;
                fds[nfds].revents = 0;
                ++nfds;
            }

            int rc = poll(fds, nfds, 1000);
            if (rc < 0) {
                if (errno == EINTR) continue;
                break;
            }

            if (fds[0].revents & POLLIN) {
                char drain[64];
                while (read(wakePipe_[0], drain, sizeof(drain)) > 0) {}
            }

            if (stdinOpen && nfds > 1) {
                if (fds[1].revents & POLLIN) {
                    char chunk[256];
                    while (true) {
                        ssize_t n = read(STDIN_FILENO, chunk, sizeof(chunk));
                        if (n < 0) {
                            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                            if (errno == EINTR) continue;
                            stdinOpen = false;
                            running = false;
                            break;
                        }
                        if (n == 0) {
                            stdinOpen = false;
                            running = false;
                            break;
                        }
                        for (ssize_t i = 0; i < n; ++i) {
                            char c = chunk[i];
                            if (c == '\n') {
                                if (!discardingLine && !stdinBuf.empty()) {
                                    if (stdinBuf.back() == '\r') stdinBuf.pop_back();
                                    enqueueEvent(stdinBuf);
                                }
                                stdinBuf.clear();
                                discardingLine = false;
                            } else if (!discardingLine) {
                                if (stdinBuf.size() < MAX_STDIN_LINE_BYTES) {
                                    stdinBuf.push_back(c);
                                } else {
                                    stdinBuf.clear();
                                    discardingLine = true;
                                }
                            }
                        }
                    }
                } else if (fds[1].revents & (POLLHUP | POLLERR | POLLNVAL)) {
                    stdinOpen = false;
                    running = false;
                }
            }
        }

        shuttingDown_ = true;
        g_sigWakeWriteFd = -1;
        auto dev = currentDev();
        if (dev) {
            dev->enableDevStatusCallback(false);
            dev->setDevStatusCallbackFunc([](void *, const void *) {}, nullptr);
        }
        devs.setDevChangedCallback([](std::string, bool, void *) {}, nullptr);
        devs.close();
        closeWakePipe();
        instanceLock_.release();
        return 0;
    }

    int runOnce(const std::string &cmdLine) {
        watchMode_ = false;
        auto &devs = Devices::get();
        devs.setEnableMdnsScan(false);
        devs.setDevChangedCallback(
            [this](std::string, bool, void *) {
                devReadyCv_.notify_all();
            },
            nullptr);
        waitForInitialDevice(5000);
        handleCommand(cmdLine);
        shuttingDown_ = true;
        devs.setDevChangedCallback([](std::string, bool, void *) {}, nullptr);
        devs.close();
        return 0;
    }

private:
    void closeWakePipe() {
        if (wakePipe_[0] >= 0) { close(wakePipe_[0]); wakePipe_[0] = -1; }
        if (wakePipe_[1] >= 0) { close(wakePipe_[1]); wakePipe_[1] = -1; }
    }

    std::atomic<bool> watchMode_{false};
    std::atomic<bool> shuttingDown_{false};
    int wakePipe_[2] = {-1, -1};
    InstanceLock instanceLock_;
    std::mutex outMtx_;
    std::mutex devMtx_;
    std::mutex cmdMtx_;
    std::mutex stateMtx_;
    std::mutex guardMtx_;
    std::mutex sigMtx_;
    std::mutex evMtx_;
    std::mutex devReadyMtx_;
    std::condition_variable devReadyCv_;
    std::deque<QueuedEvent> evQueue_;
    std::shared_ptr<Device> dev_;
    PersistedState state_;
    StatusSignature lastSig_;
    VideoHolder lastHolder_;
    std::chrono::steady_clock::time_point lastGuardTrigger_{std::chrono::steady_clock::now() - std::chrono::seconds(10)};
};

} // namespace

int main(int argc, char **argv) {
    dev_set_log_handler(quiet_log, nullptr);

    ObsbotDaemon daemon;
    if (argc >= 2 && std::string(argv[1]) == "watch") {
        return daemon.runWatch();
    }

    std::ostringstream oss;
    if (argc < 2) {
        oss << "status";
    } else {
        for (int i = 1; i < argc; ++i) {
            if (i > 1) oss << " ";
            oss << argv[i];
        }
    }
    return daemon.runOnce(oss.str());
}
