import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Info panel: the selected item (clip or project media), the
// sequence, and where the playhead is.
Item {
    id: panel
    readonly property int clipId: timeline.selection.length ? timeline.selection[0] : 0
    property var clipData: ({})
    property string clipKey: ""
    // Replaced only when the clip's data changed, so edits elsewhere don't
    // redraw the panel.
    property bool stale: false
    // Ui.shareClip hands back the same object when nothing changed (only
    // the changed parts cross over), instead of the whole clip and its JSON
    // on every edit and click. Hidden, the panel catches up when shown.
    function refresh() {
        if (!visible && clipId) {
            stale = true
            return
        }
        stale = false
        if (!clipId && clipData.clipId === undefined)
            return
        const data = clipId ? Ui.shareClip(clipId, program.position, clipData.clipId === clipId ? clipData : null) : ({})
        if (data !== clipData) { clipKey = String(clipId); clipData = data }
    }
    onClipIdChanged: refresh()
    onVisibleChanged: if (visible && stale) refresh()
    Connections { target: timeline; function onChanged() { if (panel.visible || !panel.clipId) panel.refresh(); else panel.stale = true } }
    readonly property var media: Ui.selectedMedia !== "" && !Ui.selectedMedia.startsWith("sequence://") ? mediaPool.get(Ui.selectedMedia) : null

    component Row2: RowLayout {
        property string label
        property string value
        width: column.width
        spacing: 8
        Text { Layout.preferredWidth: 96; text: parent.label; color: Style.textDim; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
        Text { Layout.fillWidth: true; text: parent.value; color: Style.text; font.pixelSize: Style.small; elide: Text.ElideMiddle; font.features: { "tnum": 1 } }
    }
    component Heading: Text { topPadding: 8; color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }

    Flickable {
        WheelScroller {}
        anchors.fill: parent
        anchors.margins: 8
        clip: true
        contentHeight: column.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        Column {
            id: column
            width: parent.width
            spacing: 2
            Heading { visible: panel.clipId !== 0; text: panel.clipData.name || "" }
            Row2 { visible: panel.clipId !== 0; label: qsTr("Type:"); value: panel.clipData.isVideo ? qsTr("Video") : qsTr("Audio") }
            Row2 { visible: panel.clipId !== 0; label: qsTr("Track:"); value: panel.clipData.trackName || "" }
            Row2 { visible: panel.clipId !== 0; label: qsTr("Start:"); value: timeline.timecode(panel.clipData.start || 0) }
            Row2 { visible: panel.clipId !== 0; label: qsTr("End:"); value: timeline.timecode((panel.clipData.start || 0) + (panel.clipData.length || 0)) }
            Row2 { visible: panel.clipId !== 0; label: qsTr("Duration:"); value: timeline.timecode(panel.clipData.length || 0) }
            Row2 { visible: panel.clipId !== 0; label: qsTr("Speed:"); value: Math.round((panel.clipData.speed || 1) * 100) + " %" + (panel.clipData.reverse ? qsTr(", reversed") : "") }
            Row2 { visible: panel.clipId !== 0; label: qsTr("Selected:"); value: qsTr("%n clip(s)", "", timeline.selection.length) }

            Heading { visible: panel.clipId === 0 && panel.media !== null; text: panel.media ? panel.media.name : "" }
            Row2 { visible: panel.clipId === 0 && panel.media !== null; label: qsTr("Duration:"); value: panel.media ? panel.media.durationText : "" }
            Row2 { visible: panel.clipId === 0 && panel.media !== null; label: qsTr("Video:"); value: panel.media ? panel.media.videoInfo || "" : "" }
            Row2 { visible: panel.clipId === 0 && panel.media !== null; label: qsTr("Audio:"); value: panel.media ? panel.media.audioInfo || "" : "" }

            Heading { text: timeline.activeName }
            Row2 { label: qsTr("Format:"); value: timeline.formatText }
            Row2 { label: qsTr("Playhead:"); value: timeline.timecode(program.position) }
            Row2 { label: qsTr("Duration:"); value: timeline.timecode(timeline.duration) }
            Row2 { label: qsTr("In:"); value: timeline.inPoint >= 0 ? timeline.timecode(timeline.inPoint) : qsTr("Not Set") }
            Row2 { label: qsTr("Out:"); value: timeline.outPoint >= 0 ? timeline.timecode(timeline.outPoint) : qsTr("Not Set") }
            Row2 { label: qsTr("Markers:"); value: String(timeline.markers.length) }
        }
    }
}
