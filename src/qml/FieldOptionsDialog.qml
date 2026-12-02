import QtQuick
import QtQuick.Layouts

// Clip > Video Options > Field Options: Reverse Field Dominance, and what
// to do with the fields: nothing, always deinterlace (keeping the leading
// field and rebuilding the other from it) or flicker removal (a slight
// vertical blur that steadies thin horizontal lines).
PDialog {
    id: dialog
    title: qsTr("Field Options")
    width: 380
    property var ids: []
    function openFor(selection) {
        ids = selection.filter(id => timeline.clipIsVideo(id))
        if (ids.length === 0) {
            Ui.toast(qsTr("Select a video clip to set its field options."))
            return
        }
        const clip = timeline.clip(ids[0])
        reverseBox.checked = clip.reverseFields === true
        modeBox.currentIndex = clip.fieldMode || 0
        open()
    }
    ColumnLayout {
        width: parent.width
        spacing: 10
        PCheckBox { id: reverseBox; objectName: "reverseFields"; text: qsTr("Reverse Field Dominance") }
        Text {
            text: qsTr("Processing Options")
            color: Style.text
            font.pixelSize: Style.body
            renderType: Text.NativeRendering
        }
        PComboBox {
            id: modeBox
            objectName: "fieldMode"
            Layout.preferredWidth: 220
            model: [qsTr("None"), qsTr("Always Deinterlace"), qsTr("Flicker Removal")]
        }
    }
    function apply() {
        timeline.setClipValue(ids, "fieldOptions", { mode: modeBox.currentIndex, reverse: reverseBox.checked })
        close()
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
