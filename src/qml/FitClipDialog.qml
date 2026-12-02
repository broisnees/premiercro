import QtQuick
import QtQuick.Layouts

// Fit Clip: a four-point edit whose source and sequence marks disagree.
// The answer can stick (Preferences > Timeline resets it).
PDialog {
    id: dialog
    title: qsTr("Fit Clip")
    width: 440
    property bool overwrite: true
    property int sourceFrames: 0
    property int sequenceFrames: 0
    property string choice: "speed"
    readonly property var options: [
        ["speed", qsTr("Change Clip Speed (Fit to Fill)")],
        ["ignoreSourceIn", qsTr("Ignore Source In Point")],
        ["ignoreSourceOut", qsTr("Ignore Source Out Point")],
        ["ignoreSequenceIn", qsTr("Ignore Sequence In Point")],
        ["ignoreSequenceOut", qsTr("Ignore Sequence Out Point")]
    ]
    function ask(overwriteEdit, source, sequence) {
        overwrite = overwriteEdit
        sourceFrames = source
        sequenceFrames = sequence
        choice = "speed"
        always.checked = false
        open()
    }
    function accept() {
        if (always.checked)
            prefs.set("timelineFitClip", choice)
        close()
        session.editSourceFit(overwrite, choice)
    }
    ColumnLayout {
        width: parent.width
        spacing: 6
        Text {
            Layout.fillWidth: true
            text: qsTr("The source clip is %1 and the sequence range is %2. Choose how to fit it:")
                  .arg(timeline.timecode(dialog.sourceFrames)).arg(timeline.timecode(dialog.sequenceFrames))
            color: Style.text
            font.pixelSize: Style.body
            wrapMode: Text.Wrap
            renderType: Text.NativeRendering
        }
        Repeater {
            model: dialog.options
            Item {
                required property var modelData
                Layout.fillWidth: true
                implicitHeight: 22
                Rectangle {
                    id: dot
                    anchors.verticalCenter: parent.verticalCenter
                    x: 8
                    width: 13
                    height: 13
                    radius: 7
                    color: Style.field
                    border.color: dialog.choice === modelData[0] ? Style.accent : Style.fieldBorder
                    Rectangle { anchors.centerIn: parent; width: 7; height: 7; radius: 4; color: Style.accent; visible: dialog.choice === modelData[0] }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: dot.right
                    anchors.leftMargin: 8
                    text: modelData[1]
                    color: Style.text
                    font.pixelSize: Style.body
                    renderType: Text.NativeRendering
                }
                MouseArea { anchors.fill: parent; onClicked: dialog.choice = modelData[0]; onDoubleClicked: { dialog.choice = modelData[0]; dialog.accept() } }
            }
        }
        PCheckBox { id: always; Layout.topMargin: 6; text: qsTr("Always use this choice") }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.accept() }
    ]
}
