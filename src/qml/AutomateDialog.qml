import QtQuick
import QtQuick.Layouts

// Project panel > Automate to Sequence: the selected items go into the
// open sequence one after another (or at its unnumbered markers), in the
// bin's sort order or the order I picked them, with the default
// transitions between them, as in Premiere.
PDialog {
    id: dialog
    title: qsTr("Automate To Sequence")
    width: 460
    property var sorted: []   // [{path, inUs, outUs}] in the panel's order
    property var picked: []   // the same, in the order they were selected
    function openFor(sortOrder, selectionOrder) {
        sorted = sortOrder
        picked = selectionOrder
        if (sorted.length === 0) {
            Ui.toast(qsTr("Select clips in the Project panel to automate them to the sequence."))
            return
        }
        overlapField.text = String(Math.round(timeline.fps))
        stillField.text = String(Math.round(prefs.timelineStillSeconds * timeline.fps))
        open()
    }
    function apply() {
        const items = orderBox.currentIndex === 0 ? sorted : picked
        const ids = clipOps.automateToSequence(items, {
            placement: placementBox.currentIndex === 0 ? "sequential" : "markers",
            insert: methodBox.currentIndex === 0,
            at: program.position,
            overlap: Math.max(0, parseInt(overlapField.text) || 0),
            stillFrames: stillFramesBox.checked ? Math.max(1, parseInt(stillField.text) || 1) : 0,
            videoTransitions: videoTransBox.checked,
            audioTransitions: audioTransBox.checked,
            ignoreAudio: ignoreAudioBox.checked,
            ignoreVideo: ignoreVideoBox.checked
        })
        if (ids.length > 0) {
            timeline.selectIds(ids)
            Ui.showPanel("timeline")
        }
        close()
    }
    GridLayout {
        width: parent.width
        columns: 2
        columnSpacing: 12
        rowSpacing: 8
        Text {
            Layout.columnSpan: 2
            text: qsTr("From %1 to %2").arg(qsTr("%n item(s)", "", dialog.sorted.length)).arg(timeline.activeName)
            color: Style.textDim
            font.pixelSize: Style.small
        }
        Text { text: qsTr("Ordering:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox { id: orderBox; objectName: "automateOrder"; Layout.fillWidth: true; model: [qsTr("Sort Order"), qsTr("Selection Order")] }
        Text { text: qsTr("Placement:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox { id: placementBox; objectName: "automatePlacement"; Layout.fillWidth: true; model: [qsTr("Sequentially"), qsTr("At Unnumbered Markers")] }
        Text { text: qsTr("Method:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox { id: methodBox; objectName: "automateMethod"; Layout.fillWidth: true; model: [qsTr("Insert Edit"), qsTr("Overwrite Edit")] }
        Text { text: qsTr("Clip Overlap:"); color: Style.text; font.pixelSize: Style.body }
        RowLayout {
            enabled: placementBox.currentIndex === 0
            PTextField { id: overlapField; objectName: "automateOverlap"; Layout.preferredWidth: 60; text: "30"; validator: IntValidator { bottom: 0; top: 9999 } }
            Text { text: qsTr("frames"); color: Style.textDim; font.pixelSize: Style.small }
        }
        Text { Layout.columnSpan: 2; topPadding: 4; text: qsTr("Still Clip Duration"); color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
        PCheckBox {
            id: inOutBox
            Layout.columnSpan: 2
            text: qsTr("Use In Point/Out Point Range")
            checked: true
            onToggled: stillFramesBox.checked = !checked
        }
        RowLayout {
            Layout.columnSpan: 2
            PCheckBox { id: stillFramesBox; objectName: "automateStillFrames"; text: qsTr("Frames per still:"); onToggled: inOutBox.checked = !checked }
            PTextField { id: stillField; Layout.preferredWidth: 60; enabled: stillFramesBox.checked; validator: IntValidator { bottom: 1; top: 99999 } }
        }
        Text { Layout.columnSpan: 2; topPadding: 4; text: qsTr("Transitions"); color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
        PCheckBox { id: audioTransBox; objectName: "automateAudioTransition"; Layout.columnSpan: 2; text: qsTr("Apply Default Audio Transition"); checked: true; enabled: placementBox.currentIndex === 0 }
        PCheckBox { id: videoTransBox; objectName: "automateVideoTransition"; Layout.columnSpan: 2; text: qsTr("Apply Default Video Transition"); checked: true; enabled: placementBox.currentIndex === 0 }
        Text { Layout.columnSpan: 2; topPadding: 4; text: qsTr("Ignore Options"); color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
        PCheckBox { id: ignoreAudioBox; objectName: "automateIgnoreAudio"; Layout.columnSpan: 2; text: qsTr("Ignore Audio"); onToggled: if (checked) ignoreVideoBox.checked = false }
        PCheckBox { id: ignoreVideoBox; objectName: "automateIgnoreVideo"; Layout.columnSpan: 2; text: qsTr("Ignore Video"); onToggled: if (checked) ignoreAudioBox.checked = false }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
