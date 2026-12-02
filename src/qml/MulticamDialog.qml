import QtQuick
import QtQuick.Layouts

// Create Multi-Camera Source Sequence: the picked clips, one camera each,
// lined up by their In points or by their sound.
PDialog {
    id: dialog
    title: qsTr("Create Multi-Camera Source Sequence")
    width: 440
    property var paths: []
    property bool byAudio: true
    function openFor(list) {
        paths = list
        nameField.text = (mediaPool.get(list[0]).name || "").replace(/\.[^.]+$/, "") + qsTr(" Multicam")
        open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    ColumnLayout {
        width: parent.width
        spacing: 10
        RowLayout {
            spacing: 8
            Text { text: qsTr("Name:"); color: Style.text; font.pixelSize: Style.body }
            PTextField { id: nameField; Layout.fillWidth: true }
        }
        Text { text: qsTr("Synchronize Point"); color: Style.textDim; font.pixelSize: Style.small; font.weight: Font.DemiBold }
        PCheckBox { text: qsTr("Audio (a clap or any shared sound)"); checked: dialog.byAudio; onToggled: dialog.byAudio = checked }
        PCheckBox { text: qsTr("In Points"); checked: !dialog.byAudio; onToggled: dialog.byAudio = !checked }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("%n camera(s): %1", "", dialog.paths.length).arg(dialog.paths.map(p => p.split("/").pop()).join(", "))
            color: Style.textFaint
            font.pixelSize: Style.small
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            onClicked: {
                dialog.close()
                const id = timeline.createMulticam(dialog.paths, nameField.text, dialog.byAudio)
                if (id)
                    Ui.toast(qsTr("Created %1. Drag it into a sequence, then cut between cameras with 1-9 in the multicam view.").arg(nameField.text))
            }
        }
    ]
}
