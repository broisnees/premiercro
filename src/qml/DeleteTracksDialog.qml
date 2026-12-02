import QtQuick
import QtQuick.Layouts

// Sequence > Delete Tracks: video, audio and submix tracks to take away,
// each kind as every empty track or one track by name. Their clips go with
// them; one video and one audio track always stay.
PDialog {
    id: dialog
    title: qsTr("Delete Tracks")
    width: 420
    readonly property var videoTracks: timeline.tracks.filter(t => t.video).slice().reverse()
    readonly property var audioTracks: timeline.tracks.filter(t => !t.video)
    function choices(list) {
        return [qsTr("All Empty Tracks"), qsTr("Target Track")].concat(list.map(t => t.name + (t.label ? "  " + t.label : "")))
    }
    // The track indexes a choice stands for.
    function picked(list, index, target) {
        if (index === 0)
            return list.filter(t => t.empty).map(t => t.index)
        if (index === 1)
            return [target]
        return [list[index - 2].index]
    }
    function openFor() {
        videoBox.checked = true
        audioBox.checked = false
        submixBox.checked = false
        videoChoice.currentIndex = 0
        audioChoice.currentIndex = 0
        submixChoice.currentIndex = 0
        open()
    }
    function apply() {
        let doomed = []
        if (videoBox.checked)
            doomed = doomed.concat(picked(videoTracks, videoChoice.currentIndex, timeline.videoTarget))
        if (audioBox.checked)
            doomed = doomed.concat(picked(audioTracks, audioChoice.currentIndex, timeline.audioTarget))
        if (doomed.length > 0)
            timeline.deleteTracks(doomed)
        if (submixBox.checked && timeline.submixes.length > 0) {
            if (submixChoice.currentIndex === 0) {
                for (let i = timeline.submixes.length - 1; i >= 0; --i)
                    timeline.removeSubmix(i)
            } else {
                timeline.removeSubmix(submixChoice.currentIndex - 1)
            }
        }
        close()
    }

    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 10
        PCheckBox { id: videoBox; objectName: "deleteVideo"; text: qsTr("Delete Video Tracks") }
        PComboBox { id: videoChoice; objectName: "deleteVideoChoice"; enabled: videoBox.checked; Layout.preferredWidth: 200; model: dialog.choices(dialog.videoTracks) }
        PCheckBox { id: audioBox; objectName: "deleteAudio"; text: qsTr("Delete Audio Tracks") }
        PComboBox { id: audioChoice; objectName: "deleteAudioChoice"; enabled: audioBox.checked; Layout.preferredWidth: 200; model: dialog.choices(dialog.audioTracks) }
        PCheckBox { id: submixBox; text: qsTr("Delete Audio Submix Tracks"); enabled: timeline.submixes.length > 0 }
        PComboBox {
            id: submixChoice
            enabled: submixBox.checked
            Layout.preferredWidth: 200
            model: [qsTr("All Submix Tracks")].concat(timeline.submixes.map(s => s.label || s.name))
        }
        Text {
            Layout.columnSpan: 2
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Clips on the deleted tracks are removed with them. One video and one audio track always stay.")
            color: Style.textDim
            font.pixelSize: Style.small
            renderType: Text.NativeRendering
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; enabled: videoBox.checked || audioBox.checked || submixBox.checked; onClicked: dialog.apply() }
    ]
}
