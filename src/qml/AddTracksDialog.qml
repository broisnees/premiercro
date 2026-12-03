import QtQuick
import QtQuick.Layouts

// Sequence > Add Tracks: how many video, audio and submix tracks, and where
// the video and audio ones go among the tracks already there.
PDialog {
    id: dialog
    objectName: "addTracksDialog"
    title: qsTr("Add Tracks")
    width: 440
    readonly property var videoNames: timeline.tracks.filter(t => t.video).map(t => t.name).reverse()
    readonly property var audioNames: timeline.tracks.filter(t => !t.video).map(t => t.name)
    readonly property var submixNames: timeline.submixes.map(t => t.name)
    function placements(names) {
        return [qsTr("Before First Track")].concat(names.map(n => qsTr("After %1").arg(n)))
    }
    function openWith(video, audio) {
        videoCount.text = String(video === undefined ? 1 : video)
        audioCount.text = String(audio === undefined ? 1 : audio)
        submixCount.text = "0"
        audioKind.currentIndex = 0
        submixKind.currentIndex = 0
        submixPlace.currentIndex = submixNames.length
        videoPlace.currentIndex = videoNames.length
        audioPlace.currentIndex = audioNames.length
        open()
    }
    function apply() {
        const v = Math.max(0, Math.min(64, parseInt(videoCount.text) || 0))
        const a = Math.max(0, Math.min(64, parseInt(audioCount.text) || 0))
        const s = Math.max(0, Math.min(16, parseInt(submixCount.text) || 0))
        if (v + a + s > 0)
            timeline.addTracks(v, videoPlace.currentIndex, a, audioPlace.currentIndex, s, ["", "mono", "adaptive", "5.1"][audioKind.currentIndex],
                               submixPlace.currentIndex, ["", "mono", "adaptive", "5.1"][submixKind.currentIndex])
        close()
    }

    component CountRow: RowLayout {
        property alias field: input
        property string label
        spacing: 8
        Text { text: qsTr("Add"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PTextField { id: input; Layout.preferredWidth: 52; validator: IntValidator { bottom: 0; top: 64 } }
        Text { text: parent.label; color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
    }
    component Heading: Text {
        color: "white"
        font.pixelSize: Style.body
        font.weight: Font.DemiBold
        renderType: Text.NativeRendering
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Heading { text: qsTr("Video Tracks") }
        CountRow { id: videoRow; label: qsTr("video track(s)") }
        RowLayout {
            Text { text: qsTr("Placement:"); color: Style.textDim; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox { id: videoPlace; objectName: "videoPlacement"; Layout.preferredWidth: 220; model: dialog.placements(dialog.videoNames) }
        }
        Heading { text: qsTr("Audio Tracks"); Layout.topMargin: 6 }
        CountRow { id: audioRow; label: qsTr("audio track(s)") }
        RowLayout {
            Text { text: qsTr("Placement:"); color: Style.textDim; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox { id: audioPlace; objectName: "audioPlacement"; Layout.preferredWidth: 220; model: dialog.placements(dialog.audioNames) }
        }
        RowLayout {
            Text { text: qsTr("Track Type:"); color: Style.textDim; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox { id: audioKind; objectName: "audioTrackKind"; Layout.preferredWidth: 220; model: [qsTr("Standard"), qsTr("Mono"), qsTr("Adaptive"), qsTr("5.1")] }
        }
        Heading { text: qsTr("Audio Submix Tracks"); Layout.topMargin: 6 }
        CountRow { id: submixRow; label: qsTr("audio submix track(s)") }
        RowLayout {
            Text { text: qsTr("Placement:"); color: Style.textDim; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox { id: submixPlace; objectName: "submixPlacement"; Layout.preferredWidth: 220; model: dialog.placements(dialog.submixNames) }
        }
        RowLayout {
            Text { text: qsTr("Track Type:"); color: Style.textDim; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox { id: submixKind; objectName: "submixTrackKind"; Layout.preferredWidth: 220; model: [qsTr("Standard"), qsTr("Mono"), qsTr("Adaptive"), qsTr("5.1")] }
        }
    }
    readonly property alias videoCount: videoRow.field
    readonly property alias audioCount: audioRow.field
    readonly property alias submixCount: submixRow.field
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
