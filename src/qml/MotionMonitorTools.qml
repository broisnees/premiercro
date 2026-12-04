import QtQuick

// Program Monitor drags for the Motion panel's tools, laid over the frame:
// Motion Sketch records the pointer as Position keys while time runs from
// the playhead (After Effects' Motion Sketch), and the Anchor Point tool
// moves a clip's anchor without the picture moving (Pan Behind). In "track"
// mode a click picks the point the point tracker follows.
Item {
    id: tools
    readonly property int clipId: {
        for (const id of timeline.selection)
            if (timeline.clipIsVideo(id))
                return id
        return 0
    }
    readonly property real sx: width / Math.max(1, timeline.frameWidth)
    readonly property real sy: height / Math.max(1, timeline.frameHeight)
    function toFrame(x, y) { return Qt.point(x / sx, y / sy) }

    // ---- Motion Sketch ----
    property var path: []
    property real sketchStart: 0
    property point pointer
    property bool sketching: false
    Timer {
        id: sketchClock
        interval: Math.max(5, Math.round(1000 / Math.max(1, timeline.fps)))
        repeat: true
        property real startedAt: 0
        onTriggered: tools.step()
    }
    function step() {
        const frame = sketchStart + Math.floor((Date.now() - sketchClock.startedAt) / 1000 * timeline.fps)
        const p = toFrame(pointer.x, pointer.y)
        path.push({ frame: frame, x: p.x, y: p.y })
        program.seek(frame)
    }
    function startSketch(x, y) {
        pointer = Qt.point(x, y)
        path = []
        sketchStart = program.position
        sketchClock.startedAt = Date.now()
        sketching = true
        step()
        sketchClock.start()
    }
    function finishSketch() {
        if (!sketching)
            return
        sketchClock.stop()
        step()
        sketching = false
        if (!motionTools.writeSketch(clipId, path, motionTools.sketchSmoothing))
            Ui.toast(qsTr("Motion Sketch needs a video clip selected and a drag that lasts more than a frame."))
        program.seek(sketchStart)
    }

    // ---- Anchor Point ----
    readonly property var pivot: (timeline.historyIndex, program.position, clipId > 0 ? motionTools.pivot(clipId, program.position) : ({}))
    property point dragAt: Qt.point(-1, -1)
    readonly property point shownPivot: dragAt.x >= 0 ? dragAt : Qt.point((pivot.x || 0) * sx, (pivot.y || 0) * sy)

    Item {
        visible: motionTools.monitorMode === "anchor" && tools.clipId > 0 && tools.pivot.x !== undefined
        x: tools.shownPivot.x
        y: tools.shownPivot.y
        Rectangle { x: -9; y: -0.5; width: 18; height: 1; color: Style.accent }
        Rectangle { x: -0.5; y: -9; width: 1; height: 18; color: Style.accent }
        Rectangle { x: -5; y: -5; width: 10; height: 10; radius: 5; color: "transparent"; border.color: Style.accent }
    }
    Rectangle {
        anchors.fill: parent
        color: "transparent"
        border.color: motionTools.monitorMode === "sketch" ? (tools.sketching ? Style.danger : Style.accent) : "transparent"
        border.width: 1
    }
    Text {
        x: 8
        y: 8
        visible: motionTools.monitorMode === "sketch" || motionTools.monitorMode === "track"
        text: motionTools.monitorMode === "track" ? qsTr("Track Point: click the point to follow")
              : tools.sketching ? qsTr("Recording Position") : qsTr("Motion Sketch: drag the clip to record its path")
        color: Style.strong
        font.pixelSize: Style.small
        style: Text.Outline
        styleColor: "black"
    }

    MouseArea {
        objectName: "motionMonitorArea"
        anchors.fill: parent
        enabled: tools.clipId > 0
        preventStealing: true
        cursorShape: motionTools.monitorMode !== "sketch" ? Qt.CrossCursor : Qt.PointingHandCursor
        onPressed: (e) => {
            if (motionTools.monitorMode === "track") {
                const p = tools.toFrame(e.x, e.y)
                const ok = motionTools.trackPoint(Ui.panelItems.motion.trackSource, program.position, p.x, p.y, Ui.panelItems.motion.trackTarget)
                motionTools.monitorMode = ""
                if (!ok)
                    Ui.toast(qsTr("Click on the footage, with it and the clip to attach selected."))
            } else if (motionTools.monitorMode === "sketch")
                tools.startSketch(e.x, e.y)
            else
                tools.dragAt = Qt.point(e.x, e.y)
        }
        onPositionChanged: (e) => {
            if (motionTools.monitorMode === "track")
                return
            if (motionTools.monitorMode === "sketch")
                tools.pointer = Qt.point(e.x, e.y)
            else if (pressed)
                tools.dragAt = Qt.point(e.x, e.y)
        }
        onReleased: (e) => {
            if (motionTools.monitorMode === "track" || motionTools.monitorMode === "") {
                return
            } else if (motionTools.monitorMode === "sketch") {
                tools.pointer = Qt.point(e.x, e.y)
                tools.finishSketch()
            } else if (tools.dragAt.x >= 0) {
                const p = tools.toFrame(tools.dragAt.x, tools.dragAt.y)
                motionTools.moveAnchorTo(tools.clipId, program.position, p.x, p.y)
                tools.dragAt = Qt.point(-1, -1)
            }
        }
        onCanceled: { tools.finishSketch(); tools.dragAt = Qt.point(-1, -1) }
    }
}
