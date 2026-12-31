import QtQuick
import QtMultimedia
import qs.Commons
import qs.Commons as Commons

Item {
  id: previewRoot

  property bool mirrored: true
  property string preferredDevicePath: ""
  property color foreground: Commons.Color.popups.text
  property string fontFamily: Style.font.family
  property string errorMessage: ""
  readonly property bool hasError: cam.error !== Camera.NoError

  MediaDevices {
    id: mediaDevices
  }

  function pickObsbotCamera() {
    var inputs = mediaDevices.videoInputs
    if (!inputs || inputs.length === 0) return mediaDevices.defaultVideoInput
    // Prefer exact video device path match (e.g. /dev/video0) if exposed in id.
    if (previewRoot.preferredDevicePath !== "") {
      for (var i = 0; i < inputs.length; i++) {
        if (String(inputs[i].id || "") === previewRoot.preferredDevicePath) {
          return inputs[i]
        }
      }
    }
    for (var j = 0; j < inputs.length; j++) {
      var desc = String(inputs[j].description || "").toLowerCase()
      if (desc.indexOf("obsbot") >= 0) {
        return inputs[j]
      }
    }
    return mediaDevices.defaultVideoInput
  }

  CaptureSession {
    camera: Camera {
      id: cam
      cameraDevice: previewRoot.pickObsbotCamera()
      active: true
      onErrorOccurred: function(err, errStr) {
        previewRoot.errorMessage = String(errStr || "")
      }
    }
    videoOutput: videoOut
  }

  VideoOutput {
    id: videoOut
    anchors.fill: parent
    fillMode: VideoOutput.PreserveAspectCrop
    transform: Scale {
      origin.x: videoOut.width / 2
      origin.y: videoOut.height / 2
      xScale: previewRoot.mirrored ? -1 : 1
    }
  }

  Component.onDestruction: {
    cam.active = false
    cam.stop()
  }
}
