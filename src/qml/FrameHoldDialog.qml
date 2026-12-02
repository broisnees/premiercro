import QtQuick
import QtQuick.Layouts

// Clip > Video Options > Frame Hold Options: hold the selected video clips
// on one frame (a source timecode, the In or Out point, or the frame under
// the playhead), optionally freezing their effects there too.
PDialog {
    id: dialog
    title: qsTr("Frame Hold Options")
    width: 400
    property var ids: []
    // Source frames (at the sequence rate) for each choice, from the first clip.
    function holdFor(clip, choice) {
        const last = clip.inPoint + Math.max(0, clip.length - 1) * clip.speed
        switch (choice) {
        case 0: return Math.max(0, timeline.parseTimecode(sourceField.text, clip.holdAt >= 0 ? clip.holdAt : clip.inPoint))
        case 1: return clip.reverse ? last : clip.inPoint
        case 2: return clip.reverse ? clip.inPoint : last
        default: {
            const at = Math.max(clip.start, Math.min(program.position, clip.start + clip.length - 1)) - clip.start
            return clip.reverse ? last - at * clip.speed : clip.inPoint + at * clip.speed
        }
        }
    }
    function openFor(selection) {
        ids = selection.filter(id => timeline.clipIsVideo(id))
        if (ids.length === 0) {
            Ui.toast(qsTr("Select a video clip to hold a frame."))
            return
        }
        const clip = timeline.clip(ids[0])
        holdBox.checked = clip.holdAt >= 0
        filtersBox.checked = clip.holdFilters === true
        choiceBox.currentIndex = 0
        sourceField.text = timeline.timecode(Math.round(clip.holdAt >= 0 ? clip.holdAt : clip.inPoint))
        open()
    }
    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 10
        PCheckBox { id: holdBox; objectName: "frameHoldOn"; text: qsTr("Hold On") }
        PComboBox {
            id: choiceBox
            objectName: "frameHoldChoice"
            enabled: holdBox.checked
            Layout.preferredWidth: 180
            model: [qsTr("Source Timecode"), qsTr("In Point"), qsTr("Out Point"), qsTr("Playhead")]
        }
        Item { width: 1 }
        PTextField {
            id: sourceField
            objectName: "frameHoldSource"
            visible: choiceBox.currentIndex === 0
            enabled: holdBox.checked
            Layout.preferredWidth: 120
        }
        PCheckBox { id: filtersBox; objectName: "frameHoldFilters"; text: qsTr("Hold Filters"); Layout.columnSpan: 2 }
        Text {
            Layout.columnSpan: 2
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Hold Filters stops keyframed effects on the held frame as well.")
            color: Style.textDim
            font.pixelSize: Style.small
            renderType: Text.NativeRendering
        }
    }
    function apply() {
        timeline.setFrameHold(ids, ids.map(id => holdBox.checked ? holdFor(timeline.clip(id), choiceBox.currentIndex) : -1), filtersBox.checked)
        close()
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
