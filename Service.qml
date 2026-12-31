import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Services.Pipewire
import qs.Commons
import qs.Commons as Commons
import "Model.js" as Model

// Single shell-wide service for merc.obsbot. Owns the single `obsbot-ctl watch`
// daemon, Tracking Guard notifications, and IPC endpoints across all monitors.
Item {
  id: root

  property var shell: null

  readonly property string helperPath: {
    var url = String(Qt.resolvedUrl("bin/obsbot-ctl"))
    var path = url.indexOf("file://") === 0 ? url.slice(7) : url
    try { return decodeURIComponent(path) } catch (e) { return path }
  }
  readonly property string notifyBinary: "/usr/bin/omarchy-notification-send"

  // Minimal explicit environments for child processes (no inherited LD_PRELOAD /
  // LD_LIBRARY_PATH or arbitrary shell variables).
  readonly property var helperEnvironment: {
    var env = { PATH: "/usr/bin:/bin" }
    var passed = ["HOME", "XDG_STATE_HOME", "XDG_RUNTIME_DIR"]
    for (var i = 0; i < passed.length; i++) {
      var val = Quickshell.env(passed[i])
      if (val !== undefined && val !== null && String(val) !== "") env[passed[i]] = String(val)
    }
    return env
  }

  readonly property var notifyEnvironment: {
    var env = { PATH: "/usr/bin:/bin" }
    var passed = ["HOME", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS", "WAYLAND_DISPLAY", "DISPLAY"]
    for (var i = 0; i < passed.length; i++) {
      var val = Quickshell.env(passed[i])
      if (val !== undefined && val !== null && String(val) !== "") env[passed[i]] = String(val)
    }
    return env
  }

  // Camera state populated by obsbot-ctl watch JSON events.
  property bool connected: false
  property string helperError: ""
  property bool fatalHelperError: false
  property int retryDelayMs: 5000
  property string modelName: ""
  property string videoDev: "/dev/video0"
  property string videoInUseBy: ""
  property int videoInUsePid: 0
  property bool sleeping: false
  property bool tracking: false
  property string aiMode: "off"
  property string aiSubMode: "normal"
  property bool trackingGuard: false
  property bool gestureTarget: false
  property bool gestureZoom: false
  property bool gestureDynZoom: false
  property int zoomRatio: 0
  property real zoomFactor: 1.0
  property real maxZoom: 4.0
  property real pitch: 0.0
  property real yaw: 0.0
  property real defaultPitch: 0.0
  property real defaultYaw: 0.0
  property real defaultZoom: 1.0
  property bool audioAgc: true
  property bool sleepMic: true

  property var pendingNotifications: []
  property double lastZoomSentMs: 0
  property double zoomHoldUntilMs: 0
  property int pendingZoomRatio: -1

  signal actionResult(string action, bool ok, string detail)

  readonly property var pwNodes: Pipewire.nodes ? Pipewire.nodes.values : []
  readonly property bool pipewireHasObsbot: {
    for (var i = 0; i < pwNodes.length; i++) {
      if (Model.isObsbotAnyNode(pwNodes[i])) return true
    }
    return false
  }
  // Never fall back to Pipewire.defaultAudioSource so middle-click / IPC never
  // accidentally mute an unrelated microphone when the OBSBOT is unplugged.
  readonly property var obsbotAudioSource: {
    for (var i = 0; i < pwNodes.length; i++) {
      if (Model.isObsbotAudioNode(pwNodes[i])) return pwNodes[i]
    }
    return null
  }

  onPipewireHasObsbotChanged: {
    if (!pipewireHasObsbot) {
      retryTimer.stop()
      resetLiveState()
      helperError = ""
      fatalHelperError = false
      retryDelayMs = 5000
    } else {
      // A fresh USB plug-in clears prior fatal errors and resets backoff.
      fatalHelperError = false
      helperError = ""
      retryDelayMs = 5000
    }
  }

  Commons.Translations {
    id: strings
    directory: Qt.resolvedUrl("i18n")
  }

  PwObjectTracker {
    objects: (Pipewire.ready && root.obsbotAudioSource) ? [root.obsbotAudioSource] : []
  }

  function resetLiveState() {
    connected = false
    tracking = false
    sleeping = false
    aiMode = "off"
    videoInUseBy = ""
    videoInUsePid = 0
  }

  function modeLabel(mode) {
    switch (mode) {
    case "human": return strings.t("tracking.mode.human")
    case "group": return strings.t("tracking.mode.group")
    case "hand": return strings.t("tracking.mode.hand")
    case "desk": return strings.t("tracking.mode.desk")
    case "whiteboard": return strings.t("tracking.mode.whiteboard")
    case "off": return strings.t("tracking.mode.off")
    default: return strings.t("tracking.mode.other")
    }
  }

  function sendCmd(cmd) {
    if (!ctlProc.running) return
    ctlProc.write(String(cmd) + "\n")
  }

  function drainNotifications() {
    if (notifyProc.running || pendingNotifications.length === 0) return
    var next = pendingNotifications[0]
    pendingNotifications = pendingNotifications.slice(1)
    notifyProc.command = [root.notifyBinary, next.title, next.body]
    notifyProc.running = true
  }

  function sendNotification(title, body) {
    var safeTitle = Model.sanitizePlainText(title, 64)
    var safeBody = Model.sanitizePlainText(body, 180)
    var queue = pendingNotifications.slice()
    if (queue.length >= 4) queue = queue.slice(queue.length - 3)
    queue.push({ title: safeTitle, body: safeBody })
    pendingNotifications = queue
    drainNotifications()
  }

  function toggleTracking() {
    if (!connected) return
    if (tracking) {
      tracking = false
      aiMode = "off"
      sendCmd("tracking off")
    } else {
      tracking = true
      trackingGuard = false
      aiMode = "human"
      sendCmd("tracking human " + aiSubMode)
    }
  }

  function trackingOff() {
    if (!connected) return
    tracking = false
    aiMode = "off"
    sendCmd("tracking off")
  }

  function setTrackingFraming(sub) {
    aiSubMode = sub
    if (tracking) sendCmd("tracking human " + sub)
  }

  function returnToDefault() {
    if (!connected) return
    tracking = false
    aiMode = "off"
    sleeping = false
    sendCmd("home")
  }

  function updateDefaultPosition() {
    if (!connected) return
    if (sleeping) {
      actionResult("save_default", false, "camera_sleeping")
      return
    }
    sendCmd("save_default")
  }

  function wakeForPreview() {
    if (connected && sleeping) {
      sleeping = false
      sendCmd("sleep off")
    }
    sendCmd("check_video")
  }

  function toggleSleep() {
    if (!connected) return
    var next = !sleeping
    sleeping = next
    if (next) {
      tracking = false
      aiMode = "off"
    }
    sendCmd("sleep " + (next ? "on" : "off"))
  }

  function toggleGuard() {
    if (!connected) return
    var next = !trackingGuard
    trackingGuard = next
    if (next) {
      if (tracking) {
        tracking = false
        aiMode = "off"
      }
      gestureTarget = false
      gestureZoom = false
      gestureDynZoom = false
    }
    sendCmd("guard " + (next ? "on" : "off"))
  }

  function toggleGestures() {
    if (!connected) return
    var anyOn = gestureTarget || gestureZoom || gestureDynZoom
    var next = !anyOn
    gestureTarget = next
    gestureZoom = next
    gestureDynZoom = next
    if (next && trackingGuard) {
      trackingGuard = false
    }
    sendCmd("gestures_all " + (next ? "on" : "off"))
  }

  function nudgeGimbal(dpitch, dyaw) {
    if (!connected) return
    if (tracking) {
      tracking = false
      aiMode = "off"
    }
    sendCmd("nudge " + dpitch + " " + dyaw)
  }

  function setZoom(pct, liveDrag) {
    if (!connected) return
    var rounded = Math.max(0, Math.min(100, Math.round(Number(pct))))
    var now = Date.now()
    if (liveDrag && rounded === pendingZoomRatio) return
    if (liveDrag && (now - lastZoomSentMs) < 120) return
    var wasSleeping = sleeping
    lastZoomSentMs = now
    zoomHoldUntilMs = now + (wasSleeping ? 1400 : 700)
    pendingZoomRatio = rounded
    sleeping = false
    zoomRatio = rounded
    zoomFactor = 1.0 + (rounded / 100.0) * (maxZoom - 1.0)
    sendCmd("zoom " + rounded)
  }

  function toggleAgc() {
    if (!connected) return
    var next = !audioAgc
    audioAgc = next
    sendCmd("agc " + (next ? "on" : "off"))
  }

  function toggleSleepMic() {
    if (!connected) return
    var next = !sleepMic
    sleepMic = next
    sendCmd("sleep_mic " + (next ? "on" : "off"))
  }

  function toggleMicMute() {
    if (obsbotAudioSource && obsbotAudioSource.audio) {
      obsbotAudioSource.audio.muted = !obsbotAudioSource.audio.muted
    }
  }

  function handleMessage(msg) {
    if (!msg) return
    if (msg.type === "status") {
      helperError = ""
      fatalHelperError = false
      retryDelayMs = 5000
      connected = msg.connected
      trackingGuard = msg.trackingGuard
      if (!msg.connected) {
        tracking = false
        sleeping = false
        aiMode = "off"
        return
      }
      modelName = msg.model
      videoDev = msg.videoDev
      videoInUseBy = msg.videoInUseBy
      videoInUsePid = msg.videoInUsePid
      sleeping = msg.sleeping
      tracking = msg.tracking
      aiMode = msg.aiMode
      aiSubMode = msg.aiSubMode
      gestureTarget = msg.gestureTarget
      gestureZoom = msg.gestureZoom
      gestureDynZoom = msg.gestureDynZoom
      var holdActive = Date.now() < zoomHoldUntilMs
      if (!holdActive || Math.abs(msg.zoomRatio - pendingZoomRatio) <= 1) {
        zoomRatio = msg.zoomRatio
        zoomFactor = msg.zoomFactor
        if (Math.abs(msg.zoomRatio - pendingZoomRatio) <= 1) {
          zoomHoldUntilMs = 0
        }
      }
      maxZoom = msg.maxZoom
      pitch = msg.pitch
      yaw = msg.yaw
      defaultPitch = msg.defaultPitch
      defaultYaw = msg.defaultYaw
      defaultZoom = msg.defaultZoom
      audioAgc = msg.audioAgc
      sleepMic = msg.sleepMic
      return
    }

    if (msg.type === "guard_triggered") {
      tracking = false
      aiMode = "off"
      sendNotification(
        strings.t("notify.title"),
        strings.t("notify.guardStopped").arg(modeLabel(msg.prevAiMode))
      )
      return
    }

    if (msg.type === "action") {
      actionResult(msg.action, msg.ok, msg.detail)
    }
  }

  Timer {
    id: retryTimer
    interval: root.retryDelayMs
    repeat: false
    onTriggered: {
      if (root.pipewireHasObsbot && !root.fatalHelperError && !ctlProc.running) {
        ctlProc.running = true
      }
    }
  }

  // Runs only while an OBSBOT device is present in PipeWire (zero background
  // processes when unplugged).
  Process {
    id: ctlProc
    running: root.pipewireHasObsbot && !root.fatalHelperError
    stdinEnabled: true
    clearEnvironment: true
    environment: root.helperEnvironment
    command: [root.helperPath, "watch"]
    stdout: SplitParser {
      onRead: function(line) {
        var parsed = Model.parseHelperLine(line)
        if (parsed) root.handleMessage(parsed)
      }
    }
    stderr: SplitParser {
      onRead: function(line) {
        var text = Model.sanitizePlainText(line, 180)
        if (text !== "") root.helperError = text
      }
    }
    onExited: function(exitCode) {
      root.resetLiveState()
      // Exit code 127 = missing binary or shared library (e.g. libdev.so.1.0.0);
      // stop retrying instead of crash-looping forever.
      if (exitCode === 127) {
        root.fatalHelperError = true
        if (root.helperError === "") {
          root.helperError = "obsbot-ctl failed to start (missing binary or libdev.so.1.0.0); run ./src/build.sh"
        }
        return
      }
      if (root.pipewireHasObsbot && !root.fatalHelperError) {
        retryTimer.interval = root.retryDelayMs
        retryTimer.restart()
        root.retryDelayMs = Math.min(60000, root.retryDelayMs * 2)
      }
    }
  }

  // Safe argv-only notification launcher with minimal environment and bounded queue.
  Process {
    id: notifyProc
    running: false
    clearEnvironment: true
    environment: root.notifyEnvironment
    onExited: root.drainNotifications()
  }

  // Single shell-wide IPC handler for optional Hyprland keybindings:
  //   omarchy-shell merc.obsbot home | trackingOff | saveDefault | toggleMic | toggleSleep
  ShellIpc {
    target: "merc.obsbot"
    function home(): void { root.returnToDefault() }
    function trackingOff(): void { root.trackingOff() }
    function saveDefault(): void { root.updateDefaultPosition() }
    function toggleMic(): void { root.toggleMicMute() }
    function toggleSleep(): void { root.toggleSleep() }
  }

  // Ensure hot-reload or shell teardown never leaves an orphaned watcher holding
  // the UVC device or lock file.
  Component.onDestruction: {
    retryTimer.stop()
    if (ctlProc.running) {
      ctlProc.write("quit\n")
      ctlProc.running = false
    }
    notifyProc.running = false
  }
}
