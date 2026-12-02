import QtQuick
import QtQuick.Layouts

// Clip Speed / Duration.
PDialog {
    id: dialog
    title: qsTr("Clip Speed / Duration")
    width: 380
    property var ids: []
    function openFor(selection) {
        ids = selection
        const clip = timeline.clip(selection[0])
        speedField.text = Math.round((clip.speed || 1) * 1000) / 10
        durationField.text = clip.durationTimecode || ""
        reverseBox.checked = clip.reverse === true
        pitchBox.checked = clip.maintainPitch === true
        qualityBox.currentIndex = [2, 1, 0][clip.stretchQuality || 0]
        modeBox.currentIndex = clip.stretchMode || 0
        open()
    }
    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 10
        Text { text: qsTr("Speed:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        RowLayout {
            PTextField { id: speedField; Layout.preferredWidth: 80; validator: DoubleValidator { bottom: 1; top: 10000 } }
            Text { text: "%"; color: Style.textDim; renderType: Text.NativeRendering }
        }
        Text { text: qsTr("Duration:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        Text { id: durationField; color: Style.textDim; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        Item { width: 1 }
        PCheckBox { id: reverseBox; text: qsTr("Reverse Speed") }
        Item { width: 1 }
        PCheckBox { id: pitchBox; text: qsTr("Maintain Audio Pitch") }
        // 26.x: how the pitch is kept.
        Text { text: qsTr("Audio Stretching:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering; enabled: pitchBox.checked; opacity: enabled ? 1 : 0.5 }
        PComboBox {
            id: qualityBox
            objectName: "stretchQuality"
            Layout.fillWidth: true
            enabled: pitchBox.checked
            model: [qsTr("Rendered High"), qsTr("Rendered Medium"), qsTr("Legacy")]
        }
        Text { text: qsTr("Algorithm:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering; enabled: pitchBox.checked && qualityBox.currentIndex < 2; opacity: enabled ? 1 : 0.5 }
        PComboBox {
            id: modeBox
            objectName: "stretchMode"
            Layout.fillWidth: true
            enabled: pitchBox.checked && qualityBox.currentIndex < 2
            model: [qsTr("Polyphonic"), qsTr("Monophonic")]
        }
        Item { width: 1 }
        PCheckBox { id: rippleBox; text: qsTr("Ripple Edit, Shifting Trailing Clips") }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            onClicked: {
                timeline.setSpeed(dialog.ids, Number(speedField.text) / 100, reverseBox.checked, rippleBox.checked)
                timeline.setClipValue(dialog.ids, "maintainPitch", pitchBox.checked)
                timeline.setClipValue(dialog.ids, "stretchQuality", [2, 1, 0][qualityBox.currentIndex])
                timeline.setClipValue(dialog.ids, "stretchMode", modeBox.currentIndex)
                dialog.close()
            }
        }
    ]
}
