import QtQuick

// The Program Monitor's four-up while the Slip or Slide tool drags a clip
// (Ui.slipPreview), as Premiere shows it. Slip: the previous clip's out
// frame and the next clip's in frame on top, the slipped clip's new in and
// out frames large below. Slide: the clip's own in and out on top, the
// previous clip's new out and the next clip's new in below. Frames come
// from the thumbnail cache, a keyframe at once and the exact frame over it.
Rectangle {
    id: four
    readonly property var preview: Ui.slipPreview
    readonly property var clip: preview ? timeline.clip(preview.clipId) : ({})
    readonly property int prevId: clip.track !== undefined ? timeline.clipAt(clip.track, clip.start - 1) : 0
    readonly property int nextId: clip.track !== undefined ? timeline.clipAt(clip.track, clip.start + clip.length) : 0
    readonly property var prevClip: prevId > 0 ? timeline.clip(prevId) : ({})
    readonly property var nextClip: nextId > 0 ? timeline.clip(nextId) : ({})
    readonly property real frames: preview ? preview.frames : 0
    readonly property bool slide: preview ? preview.slide === true : false
    color: "#0b0b0b"
    visible: preview !== null && clip.start !== undefined

    // The source frame `offset` sequence frames into `c` once its in point
    // moves by `shift` source frames, or -1 when there's no picture.
    function sourceFrame(c, offset, shift) {
        if (!c || c.start === undefined || !c.path || c.kind !== "media")
            return -1
        return Math.max(0, c.inPoint + shift + Math.max(0, offset) * (c.speed || 1))
    }
    function frameUrl(c, frame, keyframe) {
        if (frame < 0)
            return ""
        return "image://thumb/" + (keyframe ? "k" : "") + Math.round(frame * 1e6 / timeline.fps) + "/" + encodeURIComponent(c.path)
    }
    // Slip moves the clip's source by `frames`; slide moves its neighbors' edit points.
    readonly property var panes: slide ? [
        { label: qsTr("In"), c: clip, frame: sourceFrame(clip, 0, 0) },
        { label: qsTr("Out"), c: clip, frame: sourceFrame(clip, clip.length - 1, 0) },
        { label: qsTr("Previous Out"), c: prevClip, frame: sourceFrame(prevClip, prevClip.length - 1 + frames, 0) },
        { label: qsTr("Next In"), c: nextClip, frame: sourceFrame(nextClip, 0, frames * (nextClip.speed || 1)) }
    ] : [
        { label: qsTr("Previous Out"), c: prevClip, frame: sourceFrame(prevClip, prevClip.length - 1, 0) },
        { label: qsTr("Next In"), c: nextClip, frame: sourceFrame(nextClip, 0, 0) },
        { label: qsTr("In"), c: clip, frame: sourceFrame(clip, 0, frames) },
        { label: qsTr("Out"), c: clip, frame: sourceFrame(clip, clip.length - 1, frames) }
    ]

    component Pane: Rectangle {
        required property var pane
        color: "black"
        border.width: 1
        border.color: Style.line
        clip: true
        Image {
            id: coarse
            anchors.fill: parent
            anchors.margins: 1
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            sourceSize.height: 360
            source: four.frameUrl(parent.pane.c, parent.pane.frame, true)
        }
        Image {
            anchors.fill: coarse
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            sourceSize.height: 540
            source: four.frameUrl(parent.pane.c, parent.pane.frame, false)
            visible: status === Image.Ready
        }
        Text {
            anchors.centerIn: parent
            visible: parent.pane.frame < 0
            text: parent.pane.c && parent.pane.c.start !== undefined ? qsTr("(no picture)") : qsTr("(gap)")
            color: Style.textFaint
            font.pixelSize: Style.small
        }
        Text {
            objectName: "slipPaneLabel"
            anchors { left: parent.left; bottom: parent.bottom; margins: 6 }
            text: parent.pane.label + (parent.pane.frame >= 0 ? "  " + timeline.timecode(Math.round(parent.pane.frame)) : "")
            color: "white"
            style: Text.Outline
            styleColor: "black"
            font.pixelSize: Style.small
            font.features: { "tnum": 1 }
        }
    }

    // Two small frames on top, two large below, as Premiere lays them out.
    readonly property real gap: 6
    readonly property real topHeight: Math.min((height - gap * 3) * 0.36, (width - gap * 3) / 2 * 9 / 16)
    readonly property real topWidth: topHeight * 16 / 9
    Pane { pane: four.panes[0]; x: four.width / 2 - four.gap / 2 - width; y: four.gap; width: four.topWidth; height: four.topHeight }
    Pane { pane: four.panes[1]; x: four.width / 2 + four.gap / 2; y: four.gap; width: four.topWidth; height: four.topHeight }
    Pane { pane: four.panes[2]; x: four.gap; y: four.topHeight + four.gap * 2; width: (four.width - four.gap * 3) / 2; height: four.height - y - four.gap }
    Pane { pane: four.panes[3]; x: four.width / 2 + four.gap / 2; y: four.topHeight + four.gap * 2; width: (four.width - four.gap * 3) / 2; height: four.height - y - four.gap }
}
