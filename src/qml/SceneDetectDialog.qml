import QtQuick
import QtQuick.Layouts

// Clip (or Sequence) > Scene Edit Detection: ffmpeg finds the cuts inside
// the selected clips; I choose what to do with them, as in Premiere.
PDialog {
    id: dialog
    title: qsTr("Scene Edit Detection")
    width: 440
    property var ids: []
    function openFor(selection) {
        // The Sequence menu's version works on every video clip when none is picked.
        let list = selection.filter(id => timeline.clipIsVideo(id) && timeline.clip(id).kind === "media")
        if (list.length === 0 && selection.length === 0) {
            timeline.selectAll()
            list = timeline.selection.filter(id => timeline.clipIsVideo(id) && timeline.clip(id).kind === "media")
            timeline.clearSelection()
        }
        if (list.length === 0) {
            Ui.toast(qsTr("Select video clips to detect scene edits in."))
            return
        }
        ids = list
        open()
    }
    function apply() {
        if (!cutBox.checked && !subclipBox.checked && !markerBox.checked)
            return
        clipOps.detectScenes(ids, cutBox.checked, subclipBox.checked, markerBox.checked, sensitivity.value, Ui.projectBin)
        Ui.toast(qsTr("Looking for scene changes…"))
        close()
    }
    ColumnLayout {
        width: parent.width
        spacing: 10
        PCheckBox { id: cutBox; objectName: "sceneCut"; text: qsTr("Apply a cut at each detected cut point"); checked: true }
        PCheckBox { id: subclipBox; objectName: "sceneSubclips"; text: qsTr("Create a subclip master clip for each detected cut segment") }
        PCheckBox { id: markerBox; objectName: "sceneMarkers"; text: qsTr("Create a marker at each detected cut point") }
        RowLayout {
            spacing: 10
            Text { text: qsTr("Sensitivity:"); color: Style.text; font.pixelSize: Style.body }
            // Higher sensitivity finds softer changes: a lower ffmpeg threshold.
            PSlider { id: sensitivityRaw; Layout.preferredWidth: 180; from: 0.1; to: 0.9; value: 0.6 }
            Text { text: Math.round(sensitivityRaw.value * 100) + "%"; color: Style.textDim; font.pixelSize: Style.small }
            QtObject { id: sensitivity; readonly property real value: 1 - sensitivityRaw.value }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Each clip is analyzed in the background; its linked sound is cut with it.")
            color: Style.textDim
            font.pixelSize: Style.small
            renderType: Text.NativeRendering
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("Analyze"); primary: true; enabled: cutBox.checked || subclipBox.checked || markerBox.checked; onClicked: dialog.apply() }
    ]
}
