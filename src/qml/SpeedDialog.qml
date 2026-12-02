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
                dialog.close()
            }
        }
    ]
}
