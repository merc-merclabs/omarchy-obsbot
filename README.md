# OBSBOT Control for Omarchy Shell (`merc.obsbot`)

An Omarchy shell plugin (`service` + `bar-widget`) for controlling an OBSBOT webcam (built and tested with **OBSBOT Tiny 2 Lite**) directly from the top bar.

![OBSBOT Control popup](preview.png)

## Features

- **Top-bar status & quick shortcuts**
  - Ready (`󰖠`), Sleeping/Privacy (`󱜷`), and urgent-highlighted Tracking Active (`󰆤`) or helper error state.
  - **Left-click**: Open/close control popup.
  - **Right-click**: Stop AI tracking and return to the saved default gimbal position.
  - **Middle-click**: Mute/unmute the OBSBOT microphone (no-op when unplugged; never mutes an unrelated mic).
- **AI Tracking & Accidental Activation Protection**
  - Toggle AI Auto-Tracking on/off and switch framing mode (`Normal`, `Upper`, `Close`).
  - **Allow Hand Gestures** toggle to enable or disable palm-triggered tracking and gesture zoom in camera firmware (automatically turns off Tracking Guard when enabled).
  - **Tracking Guard** disables firmware hand gestures and watches live camera status pushes; if tracking turns on unexpectedly while awake, it turns tracking off, returns to your default position, and sends a desktop notification.
- **Default Position & Aiming**
  - **Return to Default** triggers the camera's stored hardware default/boot position (waking and turning tracking off first if needed).
  - **Update Default** saves the current gimbal angles and zoom as the new hardware default position (blocked while sleeping so the downward sleep angle isn't saved accidentally).
  - Pan/Tilt nudge D-pad, Center, and `1.0x–4.0x` Zoom slider.
- **On-Demand Live Preview**
  - Embedded `QtMultimedia` preview with a Mirror toggle so you can verify framing before joining a call.
  - Automatically stops and releases `/dev/video0` when hidden, when put to sleep, or when the popup closes.
  - Detects when another app (browser, Zoom, OBS, etc.) already holds `/dev/video0` while keeping all gimbal, tracking, and microphone controls usable.
- **Microphone & Sleep Controls**
  - PipeWire mute/unmute, volume slider, source-accurate live capture indicator (checks `Pipewire.linkGroups` against the OBSBOT source), hardware Auto Gain Control (AGC), Keep Mic Active in Sleep, and camera Sleep/Wake toggle.

## Requirements

- [Omarchy](https://omarchy.org/) desktop shell (`omarchy-shell` / Quickshell, Qt 6.12+)
- `qt6-multimedia` & `qt6-multimedia-ffmpeg` (for embedded live camera preview)
- `g++`, `curl`, and `patchelf` (to build the self-contained `obsbot-ctl` helper)
- `obsbot-camera-control` is **not** required: `./src/build.sh` fetches the pinned OBSBOT SDK v2.1.0_8 headers and `libdev.so.1.0.0` (verified by SHA-256 checksum), strips the upstream `RUNPATH`, stages `bin/libdev.so.1.0.0` alongside `bin/obsbot-ctl`, and links with `-Wl,-rpath,'$ORIGIN'`.

## Install & Build

### Via `omarchy plugin add` (recommended)

```bash
omarchy plugin add https://github.com/merc-merclabs/omarchy-obsbot.git --enable
cd ~/.config/omarchy/plugins/merc.obsbot
./src/build.sh
omarchy bar put merc.obsbot --section right
omarchy restart shell
```

### Manual clone

```bash
git clone https://github.com/merc-merclabs/omarchy-obsbot.git
cd omarchy-obsbot
./src/build.sh
cp -a "$(pwd)" ~/.config/omarchy/plugins/merc.obsbot
omarchy plugin validate ~/.config/omarchy/plugins/merc.obsbot
omarchy bar put merc.obsbot --section right
omarchy restart shell
```

When upgrading an already-installed copy, rebuild with `./src/build.sh` if `src/` changed and run `omarchy restart shell` so Qt reloads updated QML/JS files from disk.

## Removal

```bash
omarchy plugin remove merc.obsbot
omarchy restart shell
```

Optionally remove saved local state (Tracking Guard preference and local default position backup):

```bash
rm -f ~/.local/state/omarchy/merc-obsbot.json
```

## Security & Hardening

- `Service.qml` launches `obsbot-ctl` and `/usr/bin/omarchy-notification-send` with `clearEnvironment: true` and minimal allowlisted environments.
- `./src/build.sh` verifies SHA-256 checksums for all fetched/staged OBSBOT SDK files, requires `patchelf` to strip upstream `RUNPATH`, and builds `obsbot-ctl` with PIE, Full RELRO (`-Wl,-z,relro,-z,now`), `-fstack-protector-strong`, `-D_FORTIFY_SOURCE=2`, and non-executable stack.
- `obsbot-ctl watch` enforces a single-instance exclusive `flock` (`$XDG_RUNTIME_DIR/merc-obsbot.lock`, mode `0600`), isolates internal callbacks from stdin/CLI commands, bounds stdin lines and event queue size, handles `SIGTERM`/`SIGINT` cleanly via `poll()`, and persists state atomically with `O_NOFOLLOW`, `0600` permissions, a 16 KiB read cap, and no `/tmp` fallback.
- All plugin-owned QML text uses `Text.PlainText`, and all dynamic strings passed to Omarchy tooltips/buttons/notifications are sanitized through `Model.sanitizePlainText()`.

## Optional IPC / Keybindings

```bash
omarchy-shell merc.obsbot home          # Stop tracking & return to default position
omarchy-shell merc.obsbot trackingOff   # Turn AI tracking off
omarchy-shell merc.obsbot saveDefault   # Save current aim/zoom as default position
omarchy-shell merc.obsbot toggleMic     # Mute/unmute OBSBOT microphone
omarchy-shell merc.obsbot toggleSleep   # Toggle camera sleep/privacy mode
```

## Testing & Validation

```bash
node tests/test_safety.mjs
g++ -std=c++17 -O2 -Wall -Wextra tests/test_ctl.cpp -o tests/test_ctl && ./tests/test_ctl && rm -f tests/test_ctl
omarchy plugin validate .
omarchy agent look plugin . --set connected=true
```

## License

Plugin source code is licensed under the [MIT License](LICENSE). The OBSBOT SDK headers and `libdev.so.1.0.0` fetched at build time by `./src/build.sh` are third-party proprietary OBSBOT SDK components and are not redistributed in this repository.
