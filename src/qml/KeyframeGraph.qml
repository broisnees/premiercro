import QtQuick

// A keyframed property twirled open in Effect Controls: its Value graph
// over the Velocity graph, lined up with the keyframe lane. Drag a key up
// or down to change its value, or a Bezier handle to bend the curve; in
// the velocity graph a handle sets the speed (up and down) and influence
// (sideways). Ctrl-drag breaks a Continuous Bezier's handles apart.
Item {
    id: graph
    property int clipId
    property int effectIndex
    property var paramKeys: []          // one curve each (Position has two)
    property real laneLeft: 300          // where the lane starts in this item
    property real laneWidth: 200
    property real clipStart: 0
    property real clipLength: 1
    property bool locked: false
    readonly property real valueHeight: 92
    readonly property real velocityHeight: 58
    readonly property var colors: ["#e8e8e8", "#e0a040"]
    height: valueHeight + velocityHeight + 6

    // {key: paramGraph(...)}; refreshed on every edit.
    property var graphs: ({})
    property real lo: 0
    property real hi: 1
    property real vlo: -1
    property real vhi: 1
    property bool frozen: false // keep the scale still while dragging
    function refresh() {
        const next = {}
        for (const key of paramKeys)
            next[key] = timeline.paramGraph(clipId, effectIndex, key, Math.max(2, Math.min(600, Math.round(laneWidth / 2))))
        graphs = next
        if (!frozen)
            rescale()
        canvas.requestPaint()
    }
    function rescale() {
        let a = Infinity, b = -Infinity, v = 0
        for (const key of paramKeys) {
            const g = graphs[key]
            if (!g || !g.keys)
                continue
            a = Math.min(a, g.min); b = Math.max(b, g.max)
            v = Math.max(v, Math.abs(g.vmin), Math.abs(g.vmax))
            const fps = timeline.fps
            for (const k of g.keys)
                v = Math.max(v, Math.abs(k.inSpeed * fps), Math.abs(k.outSpeed * fps))
        }
        if (!isFinite(a)) { a = 0; b = 1 }
        if (b - a < 1e-6) { a -= 1; b += 1 }
        const pad = (b - a) * 0.12
        lo = a - pad; hi = b + pad
        v = Math.max(v, 1e-3) * 1.15
        vlo = -v; vhi = v
    }
    Component.onCompleted: refresh()
    onParamKeysChanged: refresh()
    onLaneWidthChanged: refresh()
    Connections { target: timeline; function onChanged() { graph.refresh() } }

    function xOf(frame) { return laneLeft + (frame - clipStart) / clipLength * laneWidth }
    function frameOf(x) { return clipStart + (x - laneLeft) / laneWidth * clipLength }
    function yOf(value) { return 4 + (hi - value) / (hi - lo) * (valueHeight - 8) }
    function valueOf(y) { return hi - (y - 4) / (valueHeight - 8) * (hi - lo) }
    readonly property real velocityTop: valueHeight + 6
    function vyOf(v) { return velocityTop + 3 + (vhi - v) / (vhi - vlo) * (velocityHeight - 6) }
    function velocityOf(y) { return vhi - (y - velocityTop - 3) / (velocityHeight - 6) * (vhi - vlo) }
    function hasHandles(k) { return k.interpolation >= 2 }
    // Frames to the neighboring keys, which the influences are fractions of.
    function spans(list, i) {
        return { before: i > 0 ? list[i].frame - list[i - 1].frame : 0, after: i + 1 < list.length ? list[i + 1].frame - list[i].frame : 0 }
    }
    function fmt(v) { return Math.abs(v) >= 100 ? v.toFixed(0) : Math.abs(v) >= 10 ? v.toFixed(1) : v.toFixed(2) }

    Rectangle { x: graph.laneLeft; width: graph.laneWidth; height: graph.valueHeight; color: Style.gray(0.082) }
    Rectangle { x: graph.laneLeft; y: graph.velocityTop; width: graph.laneWidth; height: graph.velocityHeight; color: Style.gray(0.082) }
    // The scale, on the left as Premiere shows it.
    Column {
        x: graph.laneLeft - 70
        width: 64
        Text { width: parent.width; height: graph.valueHeight - 14; text: graph.fmt(graph.hi); color: Style.textFaint; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
        Text { width: parent.width; height: 20; text: graph.fmt(graph.lo); color: Style.textFaint; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
        Text { width: parent.width; height: graph.velocityHeight - 14; text: graph.fmt(graph.vhi) + qsTr("/sec"); color: Style.textFaint; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
        Text { width: parent.width; text: graph.fmt(graph.vlo) + qsTr("/sec"); color: Style.textFaint; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
    }
    Text { x: 46; y: 4; text: qsTr("Value"); color: Style.textDim; font.pixelSize: Style.small }
    Text { x: 46; y: graph.velocityTop + 2; text: qsTr("Velocity"); color: Style.textDim; font.pixelSize: Style.small }

    Canvas {
        id: canvas
        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.save()
            ctx.beginPath()
            ctx.rect(graph.laneLeft, 0, graph.laneWidth, graph.height)
            ctx.clip()
            // Zero velocity and the playhead.
            ctx.strokeStyle = "#333"
            ctx.lineWidth = 1
            ctx.beginPath()
            ctx.moveTo(graph.laneLeft, graph.vyOf(0) + 0.5)
            ctx.lineTo(graph.laneLeft + graph.laneWidth, graph.vyOf(0) + 0.5)
            ctx.stroke()
            const px = graph.xOf(program.position)
            ctx.strokeStyle = "#3d7fd6"
            ctx.beginPath()
            ctx.moveTo(px + 0.5, 0)
            ctx.lineTo(px + 0.5, graph.height)
            ctx.stroke()
            let c = 0
            for (const key of graph.paramKeys) {
                const g = graph.graphs[key]
                const color = graph.colors[c++ % graph.colors.length]
                if (!g || !g.frames)
                    continue
                const frames = g.frames, values = g.values, velocities = g.velocities
                ctx.strokeStyle = color
                ctx.lineWidth = 1.5
                ctx.beginPath()
                for (let i = 0; i < frames.length; ++i) {
                    const x = graph.xOf(frames[i]), y = graph.yOf(values[i])
                    i ? ctx.lineTo(x, y) : ctx.moveTo(x, y)
                }
                ctx.stroke()
                ctx.beginPath()
                for (let i = 0; i < frames.length; ++i) {
                    const x = graph.xOf(frames[i]), y = graph.vyOf(velocities[i])
                    i ? ctx.lineTo(x, y) : ctx.moveTo(x, y)
                }
                ctx.stroke()
                const keys = g.keys, fps = timeline.fps
                for (let i = 0; i < keys.length; ++i) {
                    const k = keys[i], s = graph.spans(keys, i)
                    const x = graph.xOf(k.frame), y = graph.yOf(k.value)
                    if (graph.hasHandles(k)) {
                        ctx.strokeStyle = "#7aa7e0"
                        ctx.fillStyle = "#7aa7e0"
                        ctx.lineWidth = 1
                        for (const side of [-1, 1]) {
                            const span = side < 0 ? s.before : s.after
                            if (span <= 0)
                                continue
                            const inf = side < 0 ? k.inInfluence : k.outInfluence, speed = side < 0 ? k.inSpeed : k.outSpeed
                            const hx = graph.xOf(k.frame + side * inf * span), hy = graph.yOf(k.value + side * speed * inf * span)
                            ctx.beginPath(); ctx.moveTo(x, y); ctx.lineTo(hx, hy); ctx.stroke()
                            ctx.beginPath(); ctx.arc(hx, hy, 3, 0, Math.PI * 2); ctx.fill()
                            const vy = graph.vyOf(speed * fps)
                            ctx.beginPath(); ctx.moveTo(x, vy); ctx.lineTo(hx, vy); ctx.stroke()
                            ctx.beginPath(); ctx.arc(hx, vy, 3, 0, Math.PI * 2); ctx.fill()
                        }
                    }
                    ctx.fillStyle = color
                    ctx.fillRect(x - 3, y - 3, 6, 6)
                }
            }
            ctx.restore()
        }
    }
    Connections { target: program; function onPositionChanged() { canvas.requestPaint() } }

    MouseArea {
        id: mouse
        x: graph.laneLeft
        width: graph.laneWidth
        height: graph.height
        enabled: !graph.locked
        preventStealing: true
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton
        // What the press caught: {kind: "key"|"handle"|"vhandle", key, index, side}.
        property var grab: null
        property real keyFrame
        function hit(px, py) {
            const x = px + graph.laneLeft
            const fps = timeline.fps
            let best = null, bestDistance = 7
            for (const key of graph.paramKeys) {
                const g = graph.graphs[key]
                if (!g || !g.keys)
                    continue
                for (let i = 0; i < g.keys.length; ++i) {
                    const k = g.keys[i], s = graph.spans(g.keys, i)
                    const consider = (kind, side, hx, hy) => {
                        const d = Math.hypot(hx - x, hy - py)
                        if (d < bestDistance) { bestDistance = d; best = { kind: kind, key: key, index: i, side: side } }
                    }
                    if (graph.hasHandles(k))
                        for (const side of [-1, 1]) {
                            const span = side < 0 ? s.before : s.after
                            if (span <= 0)
                                continue
                            const inf = side < 0 ? k.inInfluence : k.outInfluence, speed = side < 0 ? k.inSpeed : k.outSpeed
                            const hx = graph.xOf(k.frame + side * inf * span)
                            consider("handle", side, hx, graph.yOf(k.value + side * speed * inf * span))
                            consider("vhandle", side, hx, graph.vyOf(speed * fps))
                        }
                    consider("key", 0, graph.xOf(k.frame), graph.yOf(k.value))
                }
            }
            return best
        }
        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.ArrowCursor
        onPressed: (event) => {
            Ui.activePanel = "effectControls"
            grab = hit(event.x, event.y)
            if (!grab) {
                // A click on an empty graph moves the playhead, as on the lane.
                program.seek(Math.round(Math.max(graph.clipStart, Math.min(graph.clipStart + graph.clipLength - 1, graph.frameOf(event.x + graph.laneLeft)))))
                return
            }
            graph.frozen = true
            keyFrame = graph.graphs[grab.key].keys[grab.index].frame
        }
        onPositionChanged: (event) => {
            if (!pressed || !grab)
                return
            const g = graph.graphs[grab.key]
            const list = g.keys
            const i = list.findIndex(k => Math.abs(k.frame - keyFrame) < 0.5)
            if (i < 0)
                return
            const k = list[i], s = graph.spans(list, i)
            const x = event.x + graph.laneLeft
            if (grab.kind === "key") {
                timeline.moveKey(graph.clipId, graph.effectIndex, grab.key, k.frame, k.frame, graph.valueOf(event.y))
                return
            }
            const span = grab.side < 0 ? s.before : s.after
            if (span <= 0)
                return
            const influence = Math.max(0.01, Math.min(1, Math.abs(graph.frameOf(x) - k.frame) / span))
            let speed
            if (grab.kind === "handle") {
                const reach = Math.max(0.01, influence) * span
                speed = grab.side * (graph.valueOf(event.y) - k.value) / reach
            } else {
                speed = graph.velocityOf(event.y) / timeline.fps
            }
            let inSpeed = k.inSpeed, inInf = k.inInfluence, outSpeed = k.outSpeed, outInf = k.outInfluence
            if (grab.side < 0) { inSpeed = speed; inInf = influence } else { outSpeed = speed; outInf = influence }
            const broken = (event.modifiers & Qt.ControlModifier) !== 0
            // Continuous and Auto Bezier keep one speed through the key.
            if ((k.interpolation === 5 || k.interpolation === 6) && !broken) {
                if (grab.side < 0) outSpeed = speed; else inSpeed = speed
            } else if (broken && k.interpolation !== 2) {
                timeline.setKeyInterpolation(graph.clipId, graph.effectIndex, grab.key, k.frame, 2)
            }
            timeline.setKeyHandles(graph.clipId, graph.effectIndex, grab.key, k.frame, inSpeed, inInf, outSpeed, outInf)
        }
        onReleased: { grab = null; graph.frozen = false; graph.refresh() }
        onCanceled: { grab = null; graph.frozen = false; graph.refresh() }
    }
}
