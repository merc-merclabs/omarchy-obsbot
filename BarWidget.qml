import QtQuick
import QtQuick.Controls
import Quickshell
import Quickshell.Services.Pipewire
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Model.js" as Model

BarWidget {
  id: root
  moduleName: "merc.obsbot"

  // Local plain-text wrapper to guarantee Text.PlainText on all plugin-owned text.
  component PlainText: Text {
    textFormat: Text.PlainText
    color: root.foreground
    font.family: root.fontFamily
    font.pixelSize: Style.font.body
  }

  // Compact row with label, optional subtitle, and trailing ToggleSwitch.
  component SwitchRow: Item {
    id: swRow
    property string label: ""
    property string subtitle: ""
    property bool checked: false
    property bool busy: false
    property bool interactive: true
    signal toggled()

    width: parent ? parent.width : Style.space(320)
    implicitHeight: Math.max(labelCol.implicitHeight, rowSwitch.implicitHeight) + Style.space(2)

    Column {
      id: labelCol
      anchors.left: parent.left
      anchors.right: rowSwitch.left
      anchors.rightMargin: Style.space(10)
      anchors.verticalCenter: parent.verticalCenter
      spacing: Style.space(1)

      PlainText {
        width: parent.width
        text: swRow.label
        font.pixelSize: Style.font.bodySmall
        font.bold: true
        elide: Text.ElideRight
      }

      PlainText {
        visible: swRow.subtitle !== ""
        width: parent.width
        text: swRow.subtitle
        color: root.dim
        font.pixelSize: Style.font.caption
        elide: Text.ElideRight
      }
    }

    ToggleSwitch {
      id: rowSwitch
      anchors.right: parent.right
      anchors.verticalCenter: parent.verticalCenter
      checked: swRow.checked
      busy: swRow.busy
      interactive: swRow.interactive
      foreground: root.foreground
      accent: root.accent
      onToggled: swRow.toggled()
    }
  }

  readonly property color foreground: bar ? bar.foreground : Commons.Color.popups.text
  readonly property color background: bar ? bar.background : Commons.Color.popups.background
  readonly property color accent: Commons.Color.accent
  readonly property color urgent: bar ? bar.urgent : Commons.Color.urgent
  readonly property color dim: Qt.darker(foreground, 1.4)
  readonly property string fontFamily: bar ? bar.fontFamily : Style.font.family

  // Test/preview harness flag (automatic under `omarchy agent look plugin`, or
  // explicitly via `--set demoMode=true`).
  property bool demoMode: false
  readonly property bool isPreviewHarness: demoMode || moduleName === "preview"
  property bool opened: false
  property bool previewEnabled: false
  property bool previewMirrored: true

  // Shared single-daemon service mounted once per omarchy-shell session.
  readonly property var svc: (!isPreviewHarness && bar && bar.shell && typeof bar.shell.serviceFor === "function")
    ? bar.shell.serviceFor("merc.obsbot") : null

  // Camera state (driven by svc in live mode, directly settable via `--set` in look harness).
  property bool connected: false
  property string helperError: ""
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

  // Live bindings from Service.qml (disabled in preview harness so `--set` owns properties).
  Binding { target: root; property: "connected"; value: root.svc ? root.svc.connected : false; when: !!root.svc }
  Binding { target: root; property: "helperError"; value: root.svc ? root.svc.helperError : ""; when: !!root.svc }
  Binding { target: root; property: "modelName"; value: root.svc ? root.svc.modelName : ""; when: !!root.svc }
  Binding { target: root; property: "videoDev"; value: root.svc ? root.svc.videoDev : "/dev/video0"; when: !!root.svc }
  Binding { target: root; property: "videoInUseBy"; value: root.svc ? root.svc.videoInUseBy : ""; when: !!root.svc }
  Binding { target: root; property: "videoInUsePid"; value: root.svc ? root.svc.videoInUsePid : 0; when: !!root.svc }
  Binding { target: root; property: "sleeping"; value: root.svc ? root.svc.sleeping : false; when: !!root.svc }
  Binding { target: root; property: "tracking"; value: root.svc ? root.svc.tracking : false; when: !!root.svc }
  Binding { target: root; property: "aiMode"; value: root.svc ? root.svc.aiMode : "off"; when: !!root.svc }
  Binding { target: root; property: "aiSubMode"; value: root.svc ? root.svc.aiSubMode : "normal"; when: !!root.svc }
  Binding { target: root; property: "trackingGuard"; value: root.svc ? root.svc.trackingGuard : false; when: !!root.svc }
  Binding { target: root; property: "gestureTarget"; value: root.svc ? root.svc.gestureTarget : false; when: !!root.svc }
  Binding { target: root; property: "gestureZoom"; value: root.svc ? root.svc.gestureZoom : false; when: !!root.svc }
  Binding { target: root; property: "gestureDynZoom"; value: root.svc ? root.svc.gestureDynZoom : false; when: !!root.svc }
  Binding { target: root; property: "zoomRatio"; value: root.svc ? root.svc.zoomRatio : 0; when: !!root.svc && !zoomSlider.dragging }
  Binding { target: root; property: "zoomFactor"; value: root.svc ? root.svc.zoomFactor : 1.0; when: !!root.svc && !zoomSlider.dragging }
  Binding { target: root; property: "maxZoom"; value: root.svc ? root.svc.maxZoom : 4.0; when: !!root.svc }
  Binding { target: root; property: "pitch"; value: root.svc ? root.svc.pitch : 0.0; when: !!root.svc }
  Binding { target: root; property: "yaw"; value: root.svc ? root.svc.yaw : 0.0; when: !!root.svc }
  Binding { target: root; property: "defaultPitch"; value: root.svc ? root.svc.defaultPitch : 0.0; when: !!root.svc }
  Binding { target: root; property: "defaultYaw"; value: root.svc ? root.svc.defaultYaw : 0.0; when: !!root.svc }
  Binding { target: root; property: "defaultZoom"; value: root.svc ? root.svc.defaultZoom : 1.0; when: !!root.svc }
  Binding { target: root; property: "audioAgc"; value: root.svc ? root.svc.audioAgc : true; when: !!root.svc }
  Binding { target: root; property: "sleepMic"; value: root.svc ? root.svc.sleepMic : true; when: !!root.svc }

  onConnectedChanged: if (!connected && !isPreviewHarness) previewEnabled = false
  onSleepingChanged: if (sleeping && !isPreviewHarness) previewEnabled = false

  // Transient UI feedback.
  property bool saveJustConfirmed: false
  property string statusNotice: ""

  readonly property bool gesturesAnyOn: gestureTarget || gestureZoom || gestureDynZoom
  readonly property bool previewShowingLive: previewEnabled && !cameraBusyByOther && !sleeping
  readonly property bool cameraBusyByOther: {
    if (!videoInUseBy || videoInUseBy === "") return false
    var lower = videoInUseBy.toLowerCase()
    if (lower === "quickshell" || lower === "omarchy-shell") return false
    return true
  }

  // PipeWire microphone integration (never falls back to unrelated defaultAudioSource).
  readonly property var pwNodes: Pipewire.nodes ? Pipewire.nodes.values : []
  readonly property var pwLinkGroups: Pipewire.linkGroups ? Pipewire.linkGroups.values : []
  readonly property var obsbotAudioSource: {
    for (var i = 0; i < pwNodes.length; i++) {
      if (Model.isObsbotAudioNode(pwNodes[i])) return pwNodes[i]
    }
    return null
  }
  readonly property bool hasObsbotMic: !!(obsbotAudioSource && obsbotAudioSource.audio)
  readonly property bool micMuted: hasObsbotMic ? obsbotAudioSource.audio.muted : false
  readonly property real micVolume: hasObsbotMic ? obsbotAudioSource.audio.volume : 1.0
  readonly property string micDisplayName: {
    if (!obsbotAudioSource) return strings.t("mic.defaultName")
    var raw = obsbotAudioSource.description || obsbotAudioSource.name || strings.t("mic.defaultName")
    return Model.sanitizePlainText(raw, 42)
  }
  readonly property var pwNodeNames: {
    var names = []
    for (var i = 0; i < pwNodes.length; i++)
      if (pwNodes[i] && pwNodes[i].name) names.push(String(pwNodes[i].name))
    return names
  }
  readonly property bool micInUse: {
    if (!hasObsbotMic || micMuted) return false
    return Model.isSourceInUse(obsbotAudioSource, pwLinkGroups, function(streamName) {
      return Commons.AudioNodes.isShellLevelMeter(streamName) ||
             Commons.AudioNodes.platformHides(streamName, pwNodeNames)
    })
  }

  // Highlight bar button urgently whenever AI tracking is active or helper errored.
  readonly property bool barUrgent: (connected && tracking) || (!connected && helperError !== "")
  readonly property string barGlyph: {
    if (!connected) return "󱜷"
    if (tracking) return "󰆤"
    if (sleeping) return "󱜷"
    return "󰖠"
  }

  readonly property string safeModelTitle: Model.sanitizePlainText(
    modelName !== "" ? modelName : strings.t("title.default"),
    48
  )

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

  readonly property string heroMetaText: {
    if (!connected) return helperError !== "" ? strings.t("meta.error") : strings.t("meta.disconnected")
    if (sleeping) return strings.t("meta.sleeping")
    if (tracking) return strings.t("meta.tracking").arg(modeLabel(aiMode))
    var base = strings.t("meta.ready").arg(Commons.I18n.formatNumber(zoomFactor, 2))
    return trackingGuard ? (base + " · " + strings.t("meta.guardActive")) : base
  }

  readonly property string barTooltipText: {
    if (!connected) {
      if (helperError !== "") return Model.sanitizePlainText(strings.t("tooltip.error").arg(helperError), 160)
      return Model.sanitizePlainText(strings.t("tooltip.disconnected"), 160)
    }
    if (tracking) return Model.sanitizePlainText(strings.t("tooltip.tracking").arg(modeLabel(aiMode)), 160)
    if (sleeping) return Model.sanitizePlainText(strings.t("tooltip.sleeping"), 160)
    return Model.sanitizePlainText(strings.t("tooltip.ready"), 160)
  }

  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  Commons.Translations {
    id: strings
    directory: Qt.resolvedUrl("i18n")
  }

  PwObjectTracker {
    objects: (Pipewire.ready && root.obsbotAudioSource) ? [root.obsbotAudioSource] : []
  }

  Connections {
    target: root.svc
    ignoreUnknownSignals: true
    function onActionResult(action, ok, detail) {
      if (action === "save_default") {
        if (ok) {
          root.saveJustConfirmed = true
          saveConfirmTimer.restart()
          root.statusNotice = ""
        } else if (detail === "camera_sleeping") {
          root.statusNotice = strings.t("notify.sleepError")
          noticeResetTimer.restart()
        }
      }
    }
  }

  function open() {
    root.opened = true
    if (root.svc) root.svc.sendCmd("refresh")
  }

  function close() {
    root.previewEnabled = false
    root.opened = false
  }

  function toggle() {
    if (root.opened) root.close()
    else root.open()
  }

  function togglePreview() {
    if (root.previewEnabled) {
      root.previewEnabled = false
      return
    }
    sleepDelayTimer.stop()
    if (root.svc) root.svc.wakeForPreview()
    root.previewEnabled = true
  }

  function requestToggleSleep() {
    if (!root.svc) return
    if (!root.sleeping && root.previewEnabled) {
      // Stop and unload the V4L2 preview stream first; OBSBOT firmware ignores
      // sleep requests while a live video stream is still active.
      root.previewEnabled = false
      sleepDelayTimer.restart()
      return
    }
    sleepDelayTimer.stop()
    root.svc.toggleSleep()
  }

  function toggleMicMute() {
    if (root.obsbotAudioSource && root.obsbotAudioSource.audio) {
      root.obsbotAudioSource.audio.muted = !root.obsbotAudioSource.audio.muted
    }
  }

  function setMicVolume(v) {
    if (root.obsbotAudioSource && root.obsbotAudioSource.audio) {
      root.obsbotAudioSource.audio.volume = Math.max(0, Math.min(1, Number(v)))
    }
  }

  Timer {
    id: saveConfirmTimer
    interval: 2200
    repeat: false
    onTriggered: root.saveJustConfirmed = false
  }

  Timer {
    id: noticeResetTimer
    interval: 3500
    repeat: false
    onTriggered: root.statusNotice = ""
  }

  Timer {
    id: sleepDelayTimer
    interval: 400
    repeat: false
    onTriggered: {
      if (root.svc && !root.svc.sleeping) root.svc.toggleSleep()
    }
  }

  Connections {
    target: root.bar
    ignoreUnknownSignals: true
    function onActivePopoutChanged() {
      if (root.opened && root.bar && root.bar.activePopout !== root) {
        root.close()
      }
    }
  }

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: root.barGlyph
    active: root.barUrgent
    tooltipText: root.barTooltipText
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton) {
        if (root.svc) root.svc.returnToDefault()
      } else if (mouseButton === Qt.MiddleButton) {
        root.toggleMicMute()
      } else {
        root.toggle()
      }
    }
  }

  // Exposed so visual harness tests can inspect the popup card content.
  readonly property alias popupContent: contentColumn

  PopupCard {
    id: card
    anchorItem: button
    bar: root.bar
    owner: root
    open: root.opened
    contentWidth: card.fittedContentWidth(Style.space(380))
    contentHeight: card.fittedContentHeight(contentColumn.implicitHeight)

    Flickable {
      id: contentFlick
      anchors.fill: parent
      contentWidth: width
      contentHeight: contentColumn.implicitHeight
      clip: true
      boundsBehavior: Flickable.StopAtBounds
      flickableDirection: Flickable.VerticalFlick
      interactive: contentHeight > height &&
                   !zoomSlider.dragging && !zoomSliderHover.hovered &&
                   !micSlider.dragging && !micSliderHover.hovered
      ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

      Column {
        id: contentColumn
        width: contentFlick.width
        spacing: Style.space(12)

        // ---- Header ---------------------------------------------------------
        PanelHero {
          width: parent.width
          title: root.safeModelTitle
          meta: Model.sanitizePlainText(root.heroMetaText, 64)
          foreground: root.foreground
          fontFamily: root.fontFamily
          iconOpacity: root.sleeping ? 0.55 : 1.0

          iconComponent: Component {
            PlainText {
              text: root.barGlyph
              color: root.tracking ? root.urgent : root.foreground
              font.pixelSize: Style.font.display
            }
          }

          trailingControl: Component {
            Row {
              spacing: Style.space(6)

              PanelActionButton {
                iconText: root.previewEnabled ? "󰈉" : "󰈈"
                tooltipText: Model.sanitizePlainText(
                  root.previewEnabled ? strings.t("button.previewHide") : strings.t("button.previewShow"),
                  80
                )
                foreground: root.foreground
                fontFamily: root.fontFamily
                bordered: true
                outlined: root.previewEnabled
                enabled: root.connected || root.demoMode
                onClicked: root.togglePreview()
              }

              PanelActionButton {
                iconText: root.sleeping ? "󰐥" : "󰒲"
                tooltipText: Model.sanitizePlainText(
                  root.sleeping ? strings.t("button.wake") : strings.t("button.sleep"),
                  80
                )
                foreground: root.foreground
                fontFamily: root.fontFamily
                bordered: true
                enabled: root.connected || root.demoMode
                onClicked: root.requestToggleSleep()
              }
            }
          }
        }

        // ---- Collapsible Live Camera Preview --------------------------------
        Column {
          id: previewSection
          visible: root.previewEnabled && (root.connected || root.demoMode)
          width: parent.width
          spacing: Style.space(6)

          BorderSurface {
            id: previewFrame
            width: parent.width
            height: Math.round(width * 9 / 16)
            radius: Style.cornerRadius
            color: Qt.darker(root.background, 1.35)
            borderSpec: Border.controlSpec("normal", root.foreground, root.accent)
            clip: true

            // Real QtMultimedia preview — active ONLY while popup & preview
            // are open and camera is free, releasing /dev/video0 on close.
            Loader {
              id: livePreviewLoader
              anchors.fill: parent
              anchors.margins: 1
              active: root.opened && root.previewEnabled && !root.isPreviewHarness && !root.cameraBusyByOther && !root.sleeping
              source: Qt.resolvedUrl("CameraPreview.qml")
              onLoaded: {
                if (item) {
                  item.mirrored = Qt.binding(function() { return root.previewMirrored })
                  item.preferredDevicePath = Qt.binding(function() { return root.videoDev })
                  item.foreground = Qt.binding(function() { return root.foreground })
                  item.fontFamily = Qt.binding(function() { return root.fontFamily })
                }
              }
            }

            // Demo / look-tool viewfinder preview.
            Item {
              anchors.fill: parent
              visible: root.isPreviewHarness

              Rectangle {
                anchors.centerIn: parent
                width: parent.width * 0.84
                height: parent.height * 0.72
                radius: Style.cornerRadius
                color: "transparent"
                border.width: 1
                border.color: Qt.rgba(root.accent.r, root.accent.g, root.accent.b, 0.45)
              }

              Column {
                anchors.centerIn: parent
                spacing: Style.space(4)

                PlainText {
                  anchors.horizontalCenter: parent.horizontalCenter
                  text: "󰖠"
                  color: root.accent
                  font.pixelSize: Style.font.display
                }
                PlainText {
                  anchors.horizontalCenter: parent.horizontalCenter
                  text: strings.t("preview.demoLabel")
                  font.pixelSize: Style.font.bodySmall
                  font.bold: true
                }
                PlainText {
                  anchors.horizontalCenter: parent.horizontalCenter
                  text: strings.t("preview.demoSub")
                  color: root.dim
                  font.pixelSize: Style.font.caption
                }
              }
            }

            // Busy / in-use fallback message.
            Column {
              anchors.centerIn: parent
              width: parent.width - Style.space(24)
              visible: !root.isPreviewHarness && root.cameraBusyByOther
              spacing: Style.space(4)

              PlainText {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "󰕨"
                color: root.urgent
                font.pixelSize: Style.font.display
              }
              PlainText {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: strings.t("preview.inUse").arg(root.videoInUseBy)
                color: root.foreground
                font.pixelSize: Style.font.bodySmall
                font.bold: true
              }
              PlainText {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: strings.t("preview.inUseHint")
                color: root.dim
                font.pixelSize: Style.font.caption
              }
            }

            // Camera sleeping fallback message.
            Column {
              anchors.centerIn: parent
              width: parent.width - Style.space(24)
              visible: !root.isPreviewHarness && !root.cameraBusyByOther && root.sleeping
              spacing: Style.space(4)

              PlainText {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "󰒲"
                color: root.dim
                font.pixelSize: Style.font.display
              }
              PlainText {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: strings.t("preview.sleeping")
                font.pixelSize: Style.font.bodySmall
                font.bold: true
              }
              PlainText {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: strings.t("preview.wakeHint")
                color: root.dim
                font.pixelSize: Style.font.caption
              }
            }

            // Loader or camera error fallback.
            Column {
              anchors.centerIn: parent
              width: parent.width - Style.space(24)
              visible: !root.isPreviewHarness && !root.cameraBusyByOther && !root.sleeping &&
                       (livePreviewLoader.status === Loader.Error || (livePreviewLoader.item && livePreviewLoader.item.hasError))
              spacing: Style.space(4)

              PlainText {
                anchors.horizontalCenter: parent.horizontalCenter
                text: strings.t("preview.unavailable")
                color: root.urgent
                font.pixelSize: Style.font.bodySmall
                font.bold: true
              }
            }
          }

          Item {
            width: parent.width
            height: Math.max(previewReadout.implicitHeight, mirrorBtn.implicitHeight)

            PlainText {
              id: previewReadout
              anchors.left: parent.left
              anchors.verticalCenter: parent.verticalCenter
              text: strings.t("preview.readout")
                .arg(Model.signedAngleText(root.yaw, Commons.I18n.formatNumber))
                .arg(Model.signedAngleText(root.pitch, Commons.I18n.formatNumber))
                .arg(Commons.I18n.formatNumber(root.zoomFactor, 2))
              color: root.dim
              font.pixelSize: Style.font.caption
            }

            Button {
              id: mirrorBtn
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              text: Model.sanitizePlainText(strings.t("button.mirror"), 24)
              iconText: "󱃧"
              selected: root.previewMirrored
              bordered: true
              fontSize: Style.font.caption
              iconSize: Style.font.bodySmall
              horizontalPadding: Style.space(8)
              verticalPadding: Style.space(3)
              foreground: root.foreground
              background: root.background
              accent: root.accent
              fontFamily: root.fontFamily
              onClicked: root.previewMirrored = !root.previewMirrored
            }
          }
        }

        // ---- Disconnected / Error State -------------------------------------
        Column {
          visible: !root.connected && !root.demoMode
          width: parent.width
          spacing: Style.space(6)

          PanelSeparator { foreground: root.foreground }

          PlainText {
            width: parent.width
            text: root.helperError !== "" ? strings.t("error.title") : strings.t("disconnected.title")
            color: root.helperError !== "" ? root.urgent : root.foreground
            font.pixelSize: Style.font.bodySmall
            font.bold: true
          }
          PlainText {
            width: parent.width
            wrapMode: Text.WordWrap
            text: root.helperError !== "" ? root.helperError : strings.t("disconnected.hint")
            color: root.helperError !== "" ? root.urgent : root.dim
            font.pixelSize: Style.font.caption
          }
        }

        // ---- Connected Camera Controls --------------------------------------
        Column {
          visible: root.connected || root.demoMode
          width: parent.width
          spacing: Style.space(12)

          PanelSeparator { foreground: root.foreground }

          // -- Section 1: AI Tracking & Accidental Activation Protection ------
          Column {
            width: parent.width
            spacing: Style.space(8)

            PanelSectionHeader {
              text: strings.t("section.tracking")
              foreground: root.foreground
              fontFamily: root.fontFamily
            }

            SwitchRow {
              label: strings.t("tracking.aiLabel")
              subtitle: root.tracking ? strings.t("tracking.aiHintOn") : strings.t("tracking.aiHintOff")
              checked: root.tracking
              onToggled: if (root.svc) root.svc.toggleTracking()
            }

            ButtonGroup {
              visible: root.tracking
              focusable: false
              value: root.aiSubMode
              foreground: root.foreground
              background: root.background
              accent: root.accent
              fontFamily: root.fontFamily
              fontSize: Style.font.caption
              options: [
                { value: "normal", label: Model.sanitizePlainText(strings.t("tracking.framing.normal"), 20) },
                { value: "upper_body", label: Model.sanitizePlainText(strings.t("tracking.framing.upper_body"), 20) },
                { value: "close_up", label: Model.sanitizePlainText(strings.t("tracking.framing.close_up"), 20) }
              ]
              onChanged: function(v) { if (root.svc) root.svc.setTrackingFraming(v) }
            }

            SwitchRow {
              label: strings.t("tracking.guardLabel")
              subtitle: root.trackingGuard ? strings.t("tracking.guardHintOn") : strings.t("tracking.guardHintOff")
              checked: root.trackingGuard
              onToggled: if (root.svc) root.svc.toggleGuard()
            }

            SwitchRow {
              label: strings.t("tracking.gesturesLabel")
              subtitle: root.gesturesAnyOn ? strings.t("tracking.gesturesHintOn") : strings.t("tracking.gesturesHintOff")
              checked: root.gesturesAnyOn
              onToggled: if (root.svc) root.svc.toggleGestures()
            }
          }

          PanelSeparator { foreground: root.foreground }

          // -- Section 2: Default Position & PTZ ------------------------------
          Column {
            width: parent.width
            spacing: Style.space(8)

            PanelSectionHeader {
              text: strings.t("section.position")
              foreground: root.foreground
              fontFamily: root.fontFamily
            }

            Row {
              width: parent.width
              spacing: Style.space(8)

              Button {
                width: Math.floor((parent.width - parent.spacing) / 2)
                text: Model.sanitizePlainText(strings.t("button.returnDefault"), 32)
                iconText: "󰋜"
                bordered: true
                selected: root.tracking
                foreground: root.foreground
                background: root.background
                accent: root.tracking ? root.urgent : root.accent
                fontFamily: root.fontFamily
                fontSize: Style.font.bodySmall
                onClicked: if (root.svc) root.svc.returnToDefault()
              }

              Button {
                width: parent.width - Math.floor((parent.width - parent.spacing) / 2) - parent.spacing
                text: Model.sanitizePlainText(
                  root.saveJustConfirmed ? strings.t("button.updateDefaultSaved") : strings.t("button.updateDefault"),
                  32
                )
                iconText: root.saveJustConfirmed ? "󰃁" : "󱣪"
                tooltipText: root.sleeping ? Model.sanitizePlainText(strings.t("button.updateDefaultSleeping"), 80) : ""
                bordered: true
                selected: root.saveJustConfirmed
                enabled: !root.sleeping
                opacity: root.sleeping ? 0.55 : 1.0
                foreground: root.foreground
                background: root.background
                accent: root.accent
                fontFamily: root.fontFamily
                fontSize: Style.font.bodySmall
                onClicked: if (root.svc) root.svc.updateDefaultPosition()
              }
            }

            PlainText {
              visible: root.statusNotice !== ""
              width: parent.width
              wrapMode: Text.WordWrap
              text: root.statusNotice
              color: root.urgent
              font.pixelSize: Style.font.caption
            }

            // Compact PTZ D-Pad + saved/current position info.
            Row {
              width: parent.width
              spacing: Style.space(12)

              Grid {
                id: dpad
                columns: 3
                rowSpacing: Style.space(3)
                columnSpacing: Style.space(3)

                Item { width: Style.space(28); height: Style.space(26) }
                PanelActionButton {
                  size: Style.space(28)
                  iconText: "󰅃"
                  tooltipText: Model.sanitizePlainText(strings.t("position.nudgeUp"), 40)
                  foreground: root.foreground
                  fontFamily: root.fontFamily
                  bordered: true
                  onClicked: if (root.svc) root.svc.nudgeGimbal(-5, 0)
                }
                Item { width: Style.space(28); height: Style.space(26) }

                PanelActionButton {
                  size: Style.space(28)
                  iconText: Commons.I18n.rightToLeft ? "󰅂" : "󰅁"
                  tooltipText: Model.sanitizePlainText(strings.t("position.nudgeLeft"), 40)
                  foreground: root.foreground
                  fontFamily: root.fontFamily
                  bordered: true
                  onClicked: if (root.svc) root.svc.nudgeGimbal(0, Model.panYawDelta(6, root.previewShowingLive, root.previewMirrored))
                }
                PanelActionButton {
                  size: Style.space(28)
                  iconText: "󰦛"
                  tooltipText: Model.sanitizePlainText(strings.t("button.center"), 40)
                  foreground: root.foreground
                  fontFamily: root.fontFamily
                  bordered: true
                  onClicked: if (root.svc) root.svc.sendCmd("center")
                }
                PanelActionButton {
                  size: Style.space(28)
                  iconText: Commons.I18n.rightToLeft ? "󰅁" : "󰅂"
                  tooltipText: Model.sanitizePlainText(strings.t("position.nudgeRight"), 40)
                  foreground: root.foreground
                  fontFamily: root.fontFamily
                  bordered: true
                  onClicked: if (root.svc) root.svc.nudgeGimbal(0, Model.panYawDelta(-6, root.previewShowingLive, root.previewMirrored))
                }

                Item { width: Style.space(28); height: Style.space(26) }
                PanelActionButton {
                  size: Style.space(28)
                  iconText: "󰅀"
                  tooltipText: Model.sanitizePlainText(strings.t("position.nudgeDown"), 40)
                  foreground: root.foreground
                  fontFamily: root.fontFamily
                  bordered: true
                  onClicked: if (root.svc) root.svc.nudgeGimbal(5, 0)
                }
                Item { width: Style.space(28); height: Style.space(26) }
              }

              Column {
                width: Math.max(0, parent.width - dpad.width - parent.spacing)
                anchors.verticalCenter: parent.verticalCenter
                spacing: Style.space(6)

                PlainText {
                  width: parent.width
                  wrapMode: Text.WordWrap
                  text: strings.t("position.savedMeta")
                    .arg(Model.signedAngleText(root.defaultYaw, Commons.I18n.formatNumber))
                    .arg(Model.signedAngleText(root.defaultPitch, Commons.I18n.formatNumber))
                    .arg(Commons.I18n.formatNumber(root.defaultZoom, 2))
                  color: root.dim
                  font.pixelSize: Style.font.caption
                }

                PlainText {
                  width: parent.width
                  visible: !root.sleeping
                  wrapMode: Text.WordWrap
                  text: strings.t("position.currentMeta")
                    .arg(Model.signedAngleText(root.yaw, Commons.I18n.formatNumber))
                    .arg(Model.signedAngleText(root.pitch, Commons.I18n.formatNumber))
                  color: root.dim
                  font.pixelSize: Style.font.caption
                }

                Column {
                  width: parent.width
                  spacing: Style.space(2)

                  Item {
                    width: parent.width
                    height: zoomLbl.implicitHeight

                    PlainText {
                      id: zoomLbl
                      anchors.left: parent.left
                      anchors.verticalCenter: parent.verticalCenter
                      text: strings.t("position.zoom")
                      font.pixelSize: Style.font.caption
                      font.bold: true
                    }

                    PlainText {
                      anchors.right: parent.right
                      anchors.verticalCenter: parent.verticalCenter
                      text: {
                        var factor = 1.0 + (zoomSlider.liveValue / 100.0) * (root.maxZoom - 1.0)
                        return strings.t("position.zoomValue").arg(Commons.I18n.formatNumber(factor, 2))
                      }
                      color: zoomSlider.dragging ? root.foreground : root.dim
                      font.pixelSize: Style.font.caption
                    }
                  }

                  PanelSlider {
                    id: zoomSlider
                    width: parent.width
                    bar: root.bar
                    minimum: 0
                    maximum: 100
                    step: 5
                    integer: true
                    value: root.zoomRatio
                    onMoved: function(v) {
                      if (root.svc) root.svc.setZoom(v, true)
                    }
                    onReleased: function(v) {
                      if (root.svc) root.svc.setZoom(v, false)
                    }
                    onRightClicked: {
                      if (root.svc) root.svc.setZoom(0, false)
                    }

                    HoverHandler {
                      id: zoomSliderHover
                    }
                  }
                }
              }
            }
          }
        }

        // ---- Section 3: Microphone Controls ---------------------------------
        PanelSeparator { foreground: root.foreground }

        Column {
          width: parent.width
          spacing: Style.space(8)

          Item {
            width: parent.width
            height: micHeader.implicitHeight

            PanelSectionHeader {
              id: micHeader
              anchors.left: parent.left
              anchors.verticalCenter: parent.verticalCenter
              text: strings.t("section.microphone")
              foreground: root.foreground
              fontFamily: root.fontFamily
            }

            PlainText {
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              text: (!root.hasObsbotMic && !root.demoMode) ? strings.t("mic.disconnected")
                  : (root.micMuted ? strings.t("mic.muted")
                  : (root.micInUse ? strings.t("mic.inUse") : strings.t("mic.ready")))
              color: (!root.hasObsbotMic && !root.demoMode) ? root.dim
                   : (root.micMuted ? root.dim : (root.micInUse ? root.urgent : root.accent))
              font.pixelSize: Style.font.caption
              font.bold: true
            }
          }

          Item {
            width: parent.width
            height: Math.max(micMuteBtn.implicitHeight, micVolCol.implicitHeight)
            opacity: (root.hasObsbotMic || root.demoMode) ? 1.0 : 0.5

            PanelActionButton {
              id: micMuteBtn
              anchors.left: parent.left
              anchors.verticalCenter: parent.verticalCenter
              size: Style.space(30)
              iconText: root.micMuted ? "󰍭" : "󰍬"
              tooltipText: Model.sanitizePlainText(
                root.micMuted ? strings.t("button.micUnmute") : strings.t("button.micMute"),
                60
              )
              foreground: root.micMuted ? root.urgent : root.foreground
              fontFamily: root.fontFamily
              bordered: true
              outlined: !root.micMuted && root.micInUse
              enabled: root.hasObsbotMic || root.demoMode
              onClicked: root.toggleMicMute()
            }

            Column {
              id: micVolCol
              anchors.left: micMuteBtn.right
              anchors.leftMargin: Style.space(10)
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              spacing: Style.space(3)

              Item {
                width: parent.width
                height: micNameText.implicitHeight

                PlainText {
                  id: micNameText
                  anchors.left: parent.left
                  anchors.right: micPctText.left
                  anchors.rightMargin: Style.space(8)
                  anchors.verticalCenter: parent.verticalCenter
                  text: root.micDisplayName
                  font.pixelSize: Style.font.bodySmall
                  font.bold: true
                  elide: Text.ElideRight
                }

                PlainText {
                  id: micPctText
                  anchors.right: parent.right
                  anchors.verticalCenter: parent.verticalCenter
                  text: strings.t("mic.percent").arg(Commons.I18n.formatNumber(Math.round(micSlider.liveValue)))
                  color: micSlider.dragging ? root.foreground : root.dim
                  font.pixelSize: Style.font.caption
                }
              }

              PanelSlider {
                id: micSlider
                width: parent.width
                bar: root.bar
                enabled: root.hasObsbotMic || root.demoMode
                minimum: 0
                maximum: 100
                step: 5
                integer: true
                value: Math.round(root.micVolume * 100)
                onMoved: function(v) { root.setMicVolume(v / 100.0) }
                onReleased: function(v) { root.setMicVolume(v / 100.0) }

                HoverHandler {
                  id: micSliderHover
                }
              }
            }
          }

          SwitchRow {
            visible: root.connected || root.demoMode
            label: strings.t("mic.agcLabel")
            checked: root.audioAgc
            onToggled: if (root.svc) root.svc.toggleAgc()
          }

          SwitchRow {
            visible: root.connected || root.demoMode
            label: strings.t("mic.sleepMicLabel")
            checked: root.sleepMic
            onToggled: if (root.svc) root.svc.toggleSleepMic()
          }
        }
      }
    }
  }
}
