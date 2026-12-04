import QtQuick
import QtQuick.Layouts

// Clip > Source Settings: how the picked files decode. The Color Space
// Override says what a file was shot in when its metadata is wrong or
// missing: Rec. 709, or one of the camera logs A1Edit converts.
PDialog {
    id: dialog
    title: qsTr("Source Settings")
    width: 420
    property var paths: []
    readonly property var choices: [-1, 0, 3, 4, 5, 6, 7]
    readonly property int detected: paths.length ? mediaPool.detectedLog(paths[0]) : 0
    function openFor(list) {
        paths = list.filter(p => p && !p.startsWith("bin:") && !p.startsWith("sequence://") && !p.startsWith("search:")
                                 && !p.startsWith("shortcut:") && !p.startsWith("textstyle:") && !p.startsWith("subclip://") && mediaPool.get(p).hasVideo)
        if (paths.length === 0) {
            Ui.toast(qsTr("Select a video clip or file to change its source settings."))
            return
        }
        overrideBox.currentIndex = Math.max(0, choices.indexOf(mediaPool.colorOverride(paths[0])))
        open()
    }
    ColumnLayout {
        width: parent.width
        spacing: 10
        Text {
            Layout.fillWidth: true
            elide: Text.ElideMiddle
            text: dialog.paths.length === 1 ? dialog.paths[0].split("/").pop() : qsTr("%n file(s)", "", dialog.paths.length)
            color: Style.text
            font.pixelSize: Style.body
            font.bold: true
            renderType: Text.NativeRendering
        }
        Text {
            text: qsTr("Detected color space: %1").arg(dialog.detected > 0 ? mediaPool.logName(dialog.detected) : qsTr("Rec. 709"))
            color: Style.textDim
            font.pixelSize: Style.small
            renderType: Text.NativeRendering
        }
        RowLayout {
            spacing: 10
            Text { text: qsTr("Color Space Override"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox {
                id: overrideBox
                objectName: "colorOverride"
                Layout.preferredWidth: 220
                model: [qsTr("Use Media Color Space"), qsTr("Rec. 709")].concat(dialog.choices.slice(2).map(t => mediaPool.logName(t)))
            }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("A log override converts the file to the sequence's Rec. 709 whether or not Color Manage Log is on in Project Settings.")
            color: Style.textDim
            font.pixelSize: Style.small
            renderType: Text.NativeRendering
        }
    }
    function apply() {
        mediaPool.setColorOverride(paths, choices[overrideBox.currentIndex])
        close()
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
