#!/usr/bin/env node
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";

const pluginDir = path.resolve(path.dirname(new URL(import.meta.url).pathname), "..");

// Load QML JS library Model.js by stripping the QML `.pragma library` directive.
const modelSrc = fs.readFileSync(path.join(pluginDir, "Model.js"), "utf8").replace(/^\s*\.pragma\s+library\s*/m, "");
const ctx = vm.createContext({});
vm.runInContext(modelSrc, ctx);

// 1. Markup neutralization tests (AutoText / RichText sink protection).
const payloads = [
  '<img src="https://example.invalid/tracker">',
  '<b>OBSBOT</b> <a href="http://evil.invalid">click</a>',
  '<svg onload=alert(1)>Tiny 2',
  "Normal\u0000\u0007\u202Ertl\u001b[31mName",
  "A".repeat(300)
];

for (const payload of payloads) {
  const clean = ctx.sanitizePlainText(payload, 48);
  assert.ok(!clean.includes("<"), `angle bracket < leaked: ${clean}`);
  assert.ok(!clean.includes(">"), `angle bracket > leaked: ${clean}`);
  assert.ok(!/[\u0000-\u001F\u007F\u202A-\u202E]/.test(clean), `control/bidi char leaked: ${JSON.stringify(clean)}`);
  assert.ok(clean.length <= 48, `length exceeded cap: ${clean.length}`);
}

// 2. Helper JSON parsing bounds & markup neutralization across all dynamic fields.
const hostileStatus = JSON.stringify({
  type: "status",
  connected: true,
  model: '<img src="https://example.invalid/x">OBSBOT',
  sn: "<script>bad</script>",
  videoDev: "/dev/video0",
  videoInUseBy: '<a href="https://example.invalid">chromium</a>',
  videoInUsePid: 999999999,
  sleeping: false,
  tracking: true,
  aiMode: "<b>human</b>",
  aiSubMode: "normal",
  trackingGuard: false,
  gestureTarget: true,
  gestureZoom: false,
  gestureDynZoom: true,
  zoomRatio: 999,
  zoomFactor: 99.5,
  maxZoom: 4.0,
  pitch: -999,
  yaw: 999,
  defaultPitch: -4.5,
  defaultYaw: 5.0,
  defaultZoom: 2.17,
  audioAgc: true,
  sleepMic: true
});

const parsed = ctx.parseHelperLine(hostileStatus);
assert.ok(parsed && parsed.type === "status");
assert.ok(!parsed.model.includes("<") && !parsed.model.includes(">"));
assert.ok(!parsed.videoInUseBy.includes("<") && !parsed.videoInUseBy.includes(">"));
assert.ok(!parsed.aiMode.includes("<") && !parsed.aiMode.includes(">"));
assert.equal(parsed.zoomRatio, 100);
assert.equal(parsed.zoomFactor, 4.0);
assert.equal(parsed.pitch, -180);
assert.equal(parsed.yaw, 180);
assert.equal(parsed.videoInUsePid, 4194304);

// Reject oversized or malformed helper lines.
assert.equal(ctx.parseHelperLine("not-json"), null);
assert.equal(ctx.parseHelperLine('{"type":"status","model":"' + "x".repeat(9000) + '"}'), null);

// Guard event neutralization.
const guardEvt = ctx.parseHelperLine(JSON.stringify({
  type: "guard_triggered",
  prevAiMode: '<img src="https://example.invalid/g">'
}));
assert.ok(guardEvt && guardEvt.type === "guard_triggered");
assert.ok(!guardEvt.prevAiMode.includes("<") && !guardEvt.prevAiMode.includes(">"));

// 3. PipeWire OBSBOT audio node filtering & source-specific mic-in-use detection.
const obsbotSrc = {
  id: 68,
  name: "alsa_input.usb-Remo_Tech_Co.__Ltd._OBSBOT_Tiny_2_Lite-02.analog-stereo",
  description: "OBSBOT Tiny 2 Lite Analog Stereo",
  isSink: false,
  isStream: false,
  audio: { muted: false, volume: 1.0 }
};
const obsbotV4l2 = {
  id: 50,
  name: "v4l2_input.pci-0000_80_14.0-usb-0_3.1.3_1.0",
  description: "OBSBOT Tiny 2 Lite (V4L2)",
  isSink: false,
  isStream: false,
  audio: null
};
const obsbotV4l2WithAudio = { ...obsbotV4l2, audio: {} };
const obsbotSink = { ...obsbotSrc, isSink: true };
const obsbotStream = { ...obsbotSrc, isStream: true };
const otherSrc = { id: 20, name: "alsa_input.pci-built-in", description: "Built-in Mic", isSink: false, isStream: false, audio: { muted: false } };

assert.equal(ctx.isObsbotAudioNode(obsbotSrc), true);
assert.equal(ctx.isObsbotAudioNode(obsbotV4l2), false, "Must reject V4L2 video node");
assert.equal(ctx.isObsbotAudioNode(obsbotV4l2WithAudio), false, "Must reject v4l2_input.* node even if audio is truthy");
assert.equal(ctx.isObsbotAudioNode(obsbotSink), false);
assert.equal(ctx.isObsbotAudioNode(obsbotStream), false);
assert.equal(ctx.isObsbotAudioNode(otherSrc), false);
assert.equal(ctx.isObsbotAudioNode(null), false);

assert.equal(ctx.isObsbotAnyNode(obsbotSrc), true);
assert.equal(ctx.isObsbotAnyNode(obsbotV4l2), true);
assert.equal(ctx.isObsbotAnyNode(otherSrc), false);

const activeStream = { id: 30, name: "chromium-capture", isSink: false, isStream: true, audio: { muted: false } };
const mutedStream = { id: 31, name: "zoom-capture", isSink: false, isStream: true, audio: { muted: true } };
const meterStream = { id: 32, name: "omarchy-level-meter", isSink: false, isStream: true, audio: { muted: false } };
const ignoreMeter = (name) => name === "omarchy-level-meter";

assert.equal(ctx.isSourceInUse(obsbotSrc, [{ source: otherSrc, target: activeStream }], ignoreMeter), false);
assert.equal(ctx.isSourceInUse(obsbotSrc, [{ source: obsbotSrc, target: mutedStream }], ignoreMeter), false);
assert.equal(ctx.isSourceInUse(obsbotSrc, [{ source: obsbotSrc, target: meterStream }], ignoreMeter), false);
assert.equal(ctx.isSourceInUse(obsbotSrc, [{ source: obsbotSrc, target: activeStream }], ignoreMeter), true);
assert.equal(ctx.isSourceInUse(null, [{ source: obsbotSrc, target: activeStream }], ignoreMeter), false);

// Horizontal pan yaw inversion when mirrored live preview is active.
assert.equal(ctx.panYawDelta(6, false, false), 6);
assert.equal(ctx.panYawDelta(-6, false, false), -6);
assert.equal(ctx.panYawDelta(6, false, true), 6);
assert.equal(ctx.panYawDelta(-6, false, true), -6);
assert.equal(ctx.panYawDelta(6, true, false), 6);
assert.equal(ctx.panYawDelta(-6, true, false), -6);
assert.equal(ctx.panYawDelta(6, true, true), -6);
assert.equal(ctx.panYawDelta(-6, true, true), 6);
assert.equal(ctx.panYawDelta(NaN, true, true), 0);

// 4. Static QML safety & hardening audit.
const barQml = fs.readFileSync(path.join(pluginDir, "BarWidget.qml"), "utf8");
const serviceQml = fs.readFileSync(path.join(pluginDir, "Service.qml"), "utf8");
const previewQml = fs.readFileSync(path.join(pluginDir, "CameraPreview.qml"), "utf8");

const stripComments = (src) => src.replace(/\/\/[^\n]*/g, "");
assert.ok(!stripComments(barQml).includes("bar.run("), "BarWidget.qml must not use shell-interpolated bar.run()");
assert.ok(!stripComments(serviceQml).includes("bar.run("), "Service.qml must not use bar.run()");
assert.ok(!stripComments(barQml).includes("Pipewire.defaultAudioSource"), "BarWidget.qml must not silently fall back to defaultAudioSource");
assert.ok(!stripComments(serviceQml).includes("Pipewire.defaultAudioSource"), "Service.qml must not silently fall back to defaultAudioSource");

// Every PwObjectTracker must gate objects on Pipewire.ready so teardown never binds against a nulled registry.
for (const [name, src] of [["BarWidget.qml", barQml], ["Service.qml", serviceQml]]) {
  const trackers = [...stripComments(src).matchAll(/PwObjectTracker\s*\{([^}]*)\}/g)];
  assert.ok(trackers.length >= 1, `${name} should declare PwObjectTracker`);
  for (const m of trackers) {
    assert.ok(m[1].includes("Pipewire.ready"), `${name} PwObjectTracker must gate on Pipewire.ready`);
  }
}

// Qt 6.12 safety: no unqualified Color.* or AudioNodes.* references in QML.
for (const [name, src] of [["BarWidget.qml", barQml], ["Service.qml", serviceQml], ["CameraPreview.qml", previewQml]]) {
  const code = stripComments(src);
  assert.ok(!/(?<!Commons\.)\bColor\./.test(code), `${name} has unqualified Color.* reference (Qt 6.12 collision)`);
  assert.ok(!/(?<!Commons\.)\bAudioNodes\./.test(code), `${name} has unqualified AudioNodes.* reference`);
}

// Every bare `Text {` declaration outside the PlainText component definition must set textFormat: Text.PlainText.
const textBlocks = [...barQml.matchAll(/\bText\s*\{([^}]*)\}/g)];
assert.equal(textBlocks.length, 1, "Only PlainText component should directly instantiate Text");
assert.ok(textBlocks[0][1].includes("textFormat: Text.PlainText"), "PlainText must set Text.PlainText");

// Every tooltipText binding must use Model.sanitizePlainText (or be root.barTooltipText).
for (const m of barQml.matchAll(/tooltipText:\s*([^\n]+)/g)) {
  const expr = m[1].trim();
  const ok = expr === "root.barTooltipText" || expr.includes("Model.sanitizePlainText");
  assert.ok(ok, `Unsanitized tooltipText sink: ${expr}`);
}

// Service.qml hardening invariants.
assert.ok(
  serviceQml.includes("var safeTitle = Model.sanitizePlainText(title") &&
  serviceQml.includes("var safeBody = Model.sanitizePlainText(body"),
  "Notification sink must sanitize title and body"
);
assert.equal(
  (serviceQml.match(/clearEnvironment:\s*true/g) || []).length,
  2,
  "Both ctlProc and notifyProc must set clearEnvironment: true"
);
assert.ok(
  serviceQml.includes('notifyBinary: "/usr/bin/omarchy-notification-send"'),
  "Notification helper must use absolute binary path"
);
assert.ok(serviceQml.includes("stderr: SplitParser"), "ctlProc must capture stderr");
assert.ok(serviceQml.includes("exitCode === 127"), "ctlProc must stop crash-looping on exit code 127");
assert.ok(serviceQml.includes("Component.onDestruction"), "Service.qml must clean up child processes on destruction");
assert.ok(serviceQml.includes("root.resetLiveState()"), "Service.qml must reset live camera state when helper exits");
assert.ok(serviceQml.includes("decodeURIComponent"), "Service.qml must URL-decode helperPath for paths with spaces");

// Build script & C++ helper hardening invariants.
const buildSh = fs.readFileSync(path.join(pluginDir, "src/build.sh"), "utf8");
const ctlCpp = fs.readFileSync(path.join(pluginDir, "src/obsbot-ctl.cpp"), "utf8");
assert.ok(buildSh.includes("--proto '=https'"), "build.sh must restrict curl to HTTPS");
assert.ok(buildSh.includes('--max-filesize "$max_bytes"'), "build.sh must enforce a byte cap during curl transfers");
assert.ok(buildSh.includes('verify_sha256 "/usr/lib/libdev.so.1.0.0"'), "build.sh must verify SHA-256 before staging local libdev.so");
assert.ok(buildSh.includes('verify_sha256 "$TMP_LIB" "$SHA_LIBDEV_UPSTREAM"'), "build.sh must re-verify staged libdev.so bytes before patching");
assert.ok(!buildSh.includes("need_stage_libdev"), "build.sh must not skip libdev.so verification on rebuild");
assert.ok(buildSh.includes('"$TMP_LIB" \\'), "build.sh must link against the freshly verified staged libdev.so");
assert.ok(buildSh.includes("-Wl,-z,relro,-z,now"), "build.sh must link obsbot-ctl with Full RELRO");
assert.ok(ctlCpp.includes("allowInternal && cmd == \"_guard\""), "obsbot-ctl must reject internal _guard commands from external stdin/CLI");

// 5. i18n completeness and dead-key check.
const enCatalog = JSON.parse(fs.readFileSync(path.join(pluginDir, "i18n/en.json"), "utf8"));
const usedKeys = new Set();
for (const src of [barQml, serviceQml]) {
  for (const m of src.matchAll(/strings\.t\("([^"]+)"\)/g)) {
    usedKeys.add(m[1]);
    assert.ok(Object.prototype.hasOwnProperty.call(enCatalog, m[1]), `Missing i18n key in en.json: ${m[1]}`);
  }
}
for (const key of Object.keys(enCatalog)) {
  assert.ok(usedKeys.has(key), `Unused i18n key in en.json: ${key}`);
}

console.log("PASS: all safety, bounds, hardening, and i18n regression tests succeeded.");
