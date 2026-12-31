.pragma library

// Neutralize HTML/Qt rich-text markup and control characters before passing
// dynamic strings into Omarchy-owned UI components (such as tooltips, buttons,
// or desktop notifications) whose internal textFormat cannot be changed by a
// third-party plugin.
function sanitizePlainText(raw, maxLen) {
  var limit = (typeof maxLen === "number" && maxLen > 0) ? maxLen : 120
  var s = String(raw === undefined || raw === null ? "" : raw)
  // Strip control characters and bidi/zero-width overrides.
  s = s.replace(/[\u0000-\u001F\u007F\u202A-\u202E\u2066-\u2069]/g, " ")
  // Neutralize angle brackets and HTML entities so AutoText/RichText sinks
  // never interpret dynamic text as tags (e.g. <img src=...>).
  s = s.replace(/</g, "\u2039").replace(/>/g, "\u203A")
  s = s.replace(/\s+/g, " ").trim()
  if (s.length > limit) {
    s = s.slice(0, limit - 1).trim() + "\u2026"
  }
  return s
}

function clampNumber(val, minVal, maxVal, fallback) {
  var n = Number(val)
  if (!isFinite(n)) return fallback
  return Math.max(minVal, Math.min(maxVal, n))
}

function parseHelperLine(line) {
  if (typeof line !== "string") return null
  var trimmed = line.trim()
  if (trimmed.length === 0 || trimmed.length > 8192) return null
  var obj
  try {
    obj = JSON.parse(trimmed)
  } catch (e) {
    return null
  }
  if (!obj || typeof obj !== "object" || typeof obj.type !== "string") return null

  if (obj.type === "status") {
    return {
      type: "status",
      connected: Boolean(obj.connected),
      model: sanitizePlainText(obj.model || "OBSBOT Camera", 48),
      sn: sanitizePlainText(obj.sn || "", 32),
      firmware: sanitizePlainText(obj.firmware || "", 24),
      videoDev: sanitizePlainText(obj.videoDev || "", 32),
      videoInUseBy: sanitizePlainText(obj.videoInUseBy || "", 48),
      videoInUsePid: Math.max(0, Math.floor(clampNumber(obj.videoInUsePid, 0, 4194304, 0))),
      sleeping: Boolean(obj.sleeping),
      tracking: Boolean(obj.tracking),
      aiMode: sanitizePlainText(obj.aiMode || "off", 20),
      aiSubMode: sanitizePlainText(obj.aiSubMode || "normal", 20),
      trackingGuard: Boolean(obj.trackingGuard),
      gestureTarget: Boolean(obj.gestureTarget),
      gestureZoom: Boolean(obj.gestureZoom),
      gestureDynZoom: Boolean(obj.gestureDynZoom),
      zoomRatio: Math.round(clampNumber(obj.zoomRatio, 0, 100, 0)),
      zoomFactor: clampNumber(obj.zoomFactor, 1.0, 4.0, 1.0),
      maxZoom: clampNumber(obj.maxZoom, 1.0, 4.0, 4.0),
      fov: sanitizePlainText(obj.fov || "auto", 16),
      pitch: clampNumber(obj.pitch, -180, 180, 0),
      yaw: clampNumber(obj.yaw, -180, 180, 0),
      roll: clampNumber(obj.roll, -180, 180, 0),
      defaultPitch: clampNumber(obj.defaultPitch, -180, 180, 0),
      defaultYaw: clampNumber(obj.defaultYaw, -180, 180, 0),
      defaultZoom: clampNumber(obj.defaultZoom, 1.0, 4.0, 1.0),
      audioAgc: Boolean(obj.audioAgc),
      sleepMic: Boolean(obj.sleepMic),
      hdr: Boolean(obj.hdr),
      flipH: Boolean(obj.flipH)
    }
  }

  if (obj.type === "action") {
    return {
      type: "action",
      action: sanitizePlainText(obj.action || "", 32),
      ok: Boolean(obj.ok),
      detail: sanitizePlainText(obj.detail || "", 48)
    }
  }

  if (obj.type === "guard_triggered") {
    return {
      type: "guard_triggered",
      prevAiMode: sanitizePlainText(obj.prevAiMode || "other", 20)
    }
  }

  return null
}

function isObsbotAudioNode(node) {
  if (!node) return false
  if (node.isSink !== false || node.isStream) return false
  // Require a typed audio node and reject V4L2/libcamera video nodes.
  // Quickshell leaves `node.audio` null on Video/Source nodes; passing an
  // unbound V4L2 node to PwObjectTracker during a PipeWire disconnect
  // teardown triggers a null-deref crash in Quickshell's PwNode::bind().
  if (!node.audio) return false
  var name = String(node.name || "").toLowerCase()
  if (name.indexOf("v4l2_") === 0 || name.indexOf("libcamera") === 0) return false
  var desc = String(node.description || "").toLowerCase()
  if (desc.indexOf("(v4l2)") >= 0) return false
  return name.indexOf("obsbot") >= 0 || desc.indexOf("obsbot") >= 0 ||
         name.indexOf("remo_tech") >= 0 || desc.indexOf("remo tech") >= 0
}

function isObsbotAnyNode(node) {
  if (!node) return false
  var name = String(node.name || "").toLowerCase()
  var desc = String(node.description || "").toLowerCase()
  return name.indexOf("obsbot") >= 0 || desc.indexOf("obsbot") >= 0 ||
         name.indexOf("remo_tech") >= 0 || desc.indexOf("remo tech") >= 0
}

// True only when an active, unmuted, non-ignored capture stream is linked
// specifically from `sourceNode` in PipeWire's linkGroups.
function isSourceInUse(sourceNode, linkGroups, isIgnoredFn) {
  if (!sourceNode || !linkGroups) return false
  for (var i = 0; i < linkGroups.length; i++) {
    var group = linkGroups[i]
    if (!group || !group.source || !group.target) continue
    var sameSource = (group.source === sourceNode) ||
                     (sourceNode.id !== undefined && group.source.id === sourceNode.id)
    if (!sameSource) continue
    var stream = group.target
    if (!stream.isStream || stream.isSink !== false) continue
    if (stream.audio && stream.audio.muted) continue
    if (typeof isIgnoredFn === "function" && isIgnoredFn(stream.name)) continue
    return true
  }
  return false
}

function signedAngleText(value, formatFn) {
  var num = Number(value)
  if (!isFinite(num) || Math.abs(num) < 0.05) num = 0
  var formatted = typeof formatFn === "function" ? formatFn(num, 1) : num.toFixed(1)
  return num > 0 ? ("+" + formatted) : formatted
}

// Invert horizontal pan when viewing the horizontally mirrored live preview
// so left/right D-pad arrows match the on-screen direction.
function panYawDelta(delta, previewShowing, previewMirrored) {
  var d = Number(delta)
  if (!isFinite(d)) return 0
  return (previewShowing && previewMirrored) ? -d : d
}
