import QtQuick

// Track keyframes in an audio lane: the track's volume automation as a line
// with its points, drawn when the header's keyframe button says "Track
// Keyframes". Ctrl-click (or the Pen tool) on the line adds a point; drag a
// point in time and level; Alt-click one to delete it.
Item {
    id: lane
    property Item panel // the TimelinePanel; typed as it, the panel and this file load each other in a cycle
    property var track: ({})
    property var keys: []
    // The automated value: "volume" (dB, -60 to +15) or "pan" (Panner
    // Balance, -100 left to +100 right).
    property string key: "volume"
    readonly property real low: key === "pan" ? -100 : -60
    readonly property real high: key === "pan" ? 100 : 15
    function valueText(v) { return key === "pan" ? (Math.abs(v) < 0.5 ? qsTr("Center") : (v < 0 ? "L " : "R ") + Math.round(Math.abs(v))) : v.toFixed(1) + " dB" }
    // A point being dragged: drawn where it's going and moved on release
    // (an edit mid-drag would rebuild the points under the mouse).
    property real dragFrom: -1
    property real dragTo: 0
    property real dragDb: 0
    function finishDrag() {
        const from = dragFrom, to = dragTo, db = dragDb
        dragFrom = -1
        if (from >= 0)
            timeline.moveTrackAutomationKey(track.index, lane.key, from, to, db)
    }
    readonly property real volume: key === "pan" ? (track.pan || 0) : (track.volume || 0)
    // Only a real change repaints: every edit calls this, and the line is
    // drawn point by point across the whole view.
    property string keysSignature: ""
    function refresh() {
        const next = visible ? timeline.trackAutomationKeys(track.index, lane.key) : []
        const signature = JSON.stringify(next)
        if (signature === keysSignature)
            return
        keysSignature = signature
        keys = next
    }
    // The value as height: the low end at the bottom, the high at the top.
    function yOf(db) { return (1 - Math.max(0, Math.min(1, (db - low) / (high - low)))) * (height - 8) + 4 }
    function dbAt(y) { return Math.max(low, Math.min(high, (1 - (y - 4) / Math.max(1, height - 8)) * (high - low) + low)) }
    function valueAt(frame) {
        if (keys.length === 0)
            return volume
        if (frame <= keys[0].frame)
            return keys[0].value
        for (let i = 0; i + 1 < keys.length; ++i)
            if (frame <= keys[i + 1].frame)
                return keys[i].value + (keys[i + 1].value - keys[i].value) * (frame - keys[i].frame) / Math.max(1e-6, keys[i + 1].frame - keys[i].frame)
        return keys[keys.length - 1].value
    }
    onVisibleChanged: refresh()
    Component.onCompleted: refresh()
    // Repainted only with keys: without them the line is the flat Rectangle
    // below, which zooming and scrolling move for free (the Mix lane is
    // always shown, and repainting it cost every zoom step milliseconds).
    function repaint() { if (keys.length > 0) line.requestPaint() }
    onKeysChanged: repaint()
    onHeightChanged: repaint()
    Connections { target: timeline; function onChanged() { lane.refresh() } }
    Connections { target: lanes; function onContentXChanged() { lane.repaint() } }
    Connections { target: lane.panel; function onPpfChanged() { lane.repaint() } }

    Rectangle {
        visible: lane.keys.length === 0
        width: parent.width
        height: 1
        y: Math.round(lane.yOf(lane.volume))
        color: Qt.rgba(240 / 255, 210 / 255, 90 / 255, 0.95)
    }
    // Only the visible stretch is drawn; the lane can be very wide. The
    // level is linear between keys, so the line is exact through them.
    Canvas {
        id: line
        visible: lane.keys.length > 0
        x: lane.panel ? lane.panel.viewLeft : 0
        width: lane.panel ? lane.panel.viewRight - lane.panel.viewLeft : 0
        height: lane.height
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.strokeStyle = "rgba(240, 210, 90, 0.95)"
            ctx.lineWidth = 1
            ctx.beginPath()
            const ppf = lane.panel.ppf
            const from = x / ppf, to = (x + width) / ppf
            ctx.moveTo(0, lane.yOf(lane.valueAt(from)))
            for (const key of lane.keys)
                if (key.frame > from && key.frame < to)
                    ctx.lineTo(key.frame * ppf - x, lane.yOf(key.value))
            ctx.lineTo(width, lane.yOf(lane.valueAt(to)))
            ctx.stroke()
        }
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton
        hoverEnabled: true
        propagateComposedEvents: true
        function near(event) { return Math.abs(event.y - lane.yOf(lane.valueAt(event.x / lane.panel.ppf))) < 4 }
        cursorShape: containsMouse && near({ x: mouseX, y: mouseY }) ? Qt.CrossCursor : Qt.ArrowCursor
        onPressed: (event) => {
            if (!near(event) || !((event.modifiers & Qt.ControlModifier) || Ui.tool === "pen")) {
                event.accepted = false
                return
            }
            Ui.activePanel = "timeline"
            const frame = Math.round(event.x / lane.panel.ppf)
            timeline.writeTrackAutomation(lane.track.index, lane.key, lane.valueAt(frame), frame)
        }
    }
    Repeater {
        model: lane.keys
        Rectangle {
            id: point
            objectName: "trackKey"
            required property var modelData
            readonly property bool dragged: lane.dragFrom >= 0 && Math.abs(modelData.frame - lane.dragFrom) < 0.5
            x: (dragged ? lane.dragTo : modelData.frame) * lane.panel.ppf - 4
            y: lane.yOf(dragged ? lane.dragDb : modelData.value) - 4
            width: 8
            height: 8
            rotation: 45
            color: pointMouse.pressed ? Style.accent : "white"
            border.color: "#202020"
            MouseArea {
                id: pointMouse
                anchors.fill: parent
                anchors.margins: -3
                preventStealing: true
                cursorShape: Qt.SizeAllCursor
                property bool removing: false
                onPressed: (event) => {
                    Ui.activePanel = "timeline"
                    removing = (event.modifiers & Qt.AltModifier) !== 0
                    if (removing)
                        timeline.removeTrackAutomationKey(lane.track.index, lane.key, point.modelData.frame)
                }
                onPositionChanged: (event) => {
                    if (!pressed || removing)
                        return
                    const p = mapToItem(lane, event.x, event.y)
                    if (lane.dragFrom < 0)
                        lane.dragFrom = point.modelData.frame
                    lane.dragTo = Math.max(0, Math.round(p.x / lane.panel.ppf))
                    lane.dragDb = lane.dbAt(p.y)
                    lane.panel.showHint(lane.valueText(lane.dragDb) + " · " + timeline.timecode(lane.dragTo), lane, p.x, p.y)
                }
                onReleased: {
                    lane.panel.hint = ""
                    if (lane.dragFrom >= 0)
                        lane.finishDrag()
                }
            }
        }
    }
}
