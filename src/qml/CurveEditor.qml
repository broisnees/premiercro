import QtQuick

// A curve on a grid: Lumetri's RGB and hue curves, Luma Curves and RGB
// Curves. Points are "x,y;x,y" strings, drawn with the same monotone cubic
// the renderer uses (ToneCurve in colorlut.cpp). Click to add a point, drag
// to shape, Ctrl-click to remove, double-click to reset. Hue Saturation
// Curves are neutral at 0.5: `periodic` ones wrap around (hue), `flat` ones
// don't (luma, saturation); empty means no curve.
Item {
    id: editor
    property string curveKey      // the effect string it edits, for callers
    property string value         // "x,y;x,y", empty for none
    signal edited(string text)
    property bool periodic: false
    property bool flat: false
    readonly property bool neutral: periodic || flat
    // The strip along the bottom: "hue", "luma", "saturation" or none.
    property string strip: periodic ? "hue" : ""
    property color lineColor: "white"
    readonly property var points: parse(value !== "" ? value : neutral ? "" : "0,0;1,1")
    property int dragging: -1

    function parse(text) {
        const list = []
        for (const pair of text.split(";")) {
            const xy = pair.split(",")
            if (xy.length === 2 && !isNaN(parseFloat(xy[0])) && !isNaN(parseFloat(xy[1])))
                list.push({ x: Math.max(0, Math.min(1, parseFloat(xy[0]))), y: Math.max(0, Math.min(1, parseFloat(xy[1]))) })
        }
        list.sort((a, b) => a.x - b.x)
        return list
    }
    function store(list) {
        list.sort((a, b) => a.x - b.x)
        edited(list.map(p => p.x.toFixed(4) + "," + p.y.toFixed(4)).join(";"))
    }
    // Fritsch-Carlson, as ToneCurve in colorlut.cpp.
    function monotone(p, x) {
        const n = p.length
        if (n === 0) return neutral ? 0.5 : x
        if (n === 1) return p[0].y
        if (x <= p[0].x) return p[0].y
        if (x >= p[n - 1].x) return p[n - 1].y
        const slope = [], tangent = new Array(n)
        for (let i = 0; i < n - 1; ++i)
            slope.push((p[i + 1].y - p[i].y) / Math.max(1e-9, p[i + 1].x - p[i].x))
        tangent[0] = slope[0]
        tangent[n - 1] = slope[n - 2]
        for (let i = 1; i < n - 1; ++i)
            tangent[i] = slope[i - 1] * slope[i] <= 0 ? 0 : (slope[i - 1] + slope[i]) / 2
        for (let i = 0; i < n - 1; ++i) {
            if (Math.abs(slope[i]) < 1e-12) { tangent[i] = tangent[i + 1] = 0; continue }
            const a = tangent[i] / slope[i], b = tangent[i + 1] / slope[i], h = a * a + b * b
            if (h > 9) { const t = 3 / Math.sqrt(h); tangent[i] = t * a * slope[i]; tangent[i + 1] = t * b * slope[i] }
        }
        let i = 0
        while (i < n - 2 && x > p[i + 1].x) ++i
        const h = p[i + 1].x - p[i].x, t = (x - p[i].x) / h, t2 = t * t, t3 = t2 * t
        return (2 * t3 - 3 * t2 + 1) * p[i].y + (t3 - 2 * t2 + t) * h * tangent[i]
               + (-2 * t3 + 3 * t2) * p[i + 1].y + (t3 - t2) * h * tangent[i + 1]
    }
    function valueAt(x) {
        const p = points
        if (!periodic)
            return Math.max(0, Math.min(1, monotone(p, x)))
        if (p.length < 2)
            return p.length === 1 ? p[0].y : 0.5
        const padded = [{ x: p[p.length - 1].x - 1, y: p[p.length - 1].y }].concat(p).concat([{ x: p[0].x + 1, y: p[0].y }])
        return Math.max(0, Math.min(1, monotone(padded, x)))
    }
    // The eyedropper's three points: one at x and one either side, each on
    // the curve as it is, so nothing changes until one is dragged.
    function addAround(x) {
        const list = points.map(p => ({ x: p.x, y: p.y }))
        const spread = periodic ? 0.08 : 0.15
        const xs = periodic ? [(x + 1 - spread) % 1, x, (x + spread) % 1]
                            : [Math.max(0, x - spread), x, Math.min(1, x + spread)]
        for (const at of xs) {
            const y = valueAt(at)
            const near = list.findIndex(p => Math.abs(p.x - at) < 0.02)
            if (near >= 0 && at !== x)
                continue
            if (near >= 0)
                list.splice(near, 1)
            list.push({ x: at, y: y })
        }
        store(list)
    }
    onPointsChanged: canvas.requestPaint()
    onLineColorChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()

    Rectangle {
        anchors.fill: parent
        color: Style.gray(0.086)
        border.color: Style.line
        // The hue strip behind the hue curves.
        Rectangle {
            visible: editor.strip === "hue"
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 1 }
            height: 6
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0.0; color: "#ff0000" }
                GradientStop { position: 0.17; color: "#ffff00" }
                GradientStop { position: 0.33; color: "#00ff00" }
                GradientStop { position: 0.5; color: "#00ffff" }
                GradientStop { position: 0.67; color: "#0000ff" }
                GradientStop { position: 0.83; color: "#ff00ff" }
                GradientStop { position: 1.0; color: "#ff0000" }
            }
        }
        // Dark to light, or gray to full color, under the others.
        Rectangle {
            visible: editor.strip === "luma" || editor.strip === "saturation"
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 1 }
            height: 6
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0.0; color: editor.strip === "luma" ? "#000000" : "#808080" }
                GradientStop { position: 1.0; color: editor.strip === "luma" ? "#ffffff" : "#ff3030" }
            }
        }
    }
    Canvas {
        id: canvas
        anchors.fill: parent
        renderStrategy: Canvas.Cooperative
        onPaint: {
            const ctx = getContext("2d")
            const w = width, h = height
            ctx.reset()
            ctx.strokeStyle = "#2c2c2c"
            ctx.lineWidth = 1
            for (let i = 1; i < 4; ++i) {
                ctx.beginPath(); ctx.moveTo(Math.round(w * i / 4) + 0.5, 0); ctx.lineTo(Math.round(w * i / 4) + 0.5, h); ctx.stroke()
                ctx.beginPath(); ctx.moveTo(0, Math.round(h * i / 4) + 0.5); ctx.lineTo(w, Math.round(h * i / 4) + 0.5); ctx.stroke()
            }
            ctx.strokeStyle = "#3a3a3a"
            ctx.beginPath()
            if (editor.neutral) { ctx.moveTo(0, h / 2); ctx.lineTo(w, h / 2) }
            else { ctx.moveTo(0, h); ctx.lineTo(w, 0) }
            ctx.stroke()
            ctx.strokeStyle = editor.lineColor
            ctx.lineWidth = 1.5
            ctx.beginPath()
            for (let px = 0; px <= w; px += 2) {
                const y = (1 - editor.valueAt(px / w)) * h
                if (px === 0) ctx.moveTo(px, y)
                else ctx.lineTo(px, y)
            }
            ctx.stroke()
            for (let i = 0; i < editor.points.length; ++i) {
                const p = editor.points[i]
                ctx.fillStyle = i === editor.dragging ? Style.accent : editor.lineColor
                ctx.beginPath()
                ctx.arc(p.x * w, (1 - p.y) * h, 4, 0, Math.PI * 2)
                ctx.fill()
            }
        }
    }
    MouseArea {
        anchors.fill: parent
        preventStealing: true
        cursorShape: editor.dragging >= 0 ? Qt.ClosedHandCursor : Qt.CrossCursor
        property var working: []
        function at(e) { return { x: Math.max(0, Math.min(1, e.x / width)), y: Math.max(0, Math.min(1, 1 - e.y / height)) } }
        function nearest(e) {
            let best = -1, bestDistance = 9
            for (let i = 0; i < editor.points.length; ++i) {
                const p = editor.points[i]
                const d = Math.hypot(p.x * width - e.x, (1 - p.y) * height - e.y)
                if (d < bestDistance) { best = i; bestDistance = d }
            }
            return best
        }
        onPressed: (e) => {
            working = editor.points.map(p => ({ x: p.x, y: p.y }))
            const hit = nearest(e)
            if (hit >= 0 && (e.modifiers & Qt.ControlModifier)) {
                // Keep two points on the RGB curves so they stay a line.
                if (editor.neutral || working.length > 2) {
                    working.splice(hit, 1)
                    editor.store(working)
                }
                editor.dragging = -1
                return
            }
            if (hit >= 0) {
                editor.dragging = hit
            } else {
                const p = at(e)
                if (editor.neutral && working.length === 0) {
                    // A hue curve starts with the point and two neutral
                    // neighbors, so the change stays local.
                    working = editor.periodic ? [{ x: (p.x + 0.92) % 1, y: 0.5 }, p, { x: (p.x + 0.08) % 1, y: 0.5 }]
                                              : [{ x: Math.max(0, p.x - 0.15), y: 0.5 }, p, { x: Math.min(1, p.x + 0.15), y: 0.5 }]
                    working = working.filter(q => q === p || Math.abs(q.x - p.x) > 0.01)
                    working.sort((a, b) => a.x - b.x)
                } else {
                    p.y = editor.valueAt(p.x)
                    working.push(p)
                    working.sort((a, b) => a.x - b.x)
                }
                editor.dragging = working.findIndex(q => Math.abs(q.x - p.x) < 1e-6)
                editor.store(working)
            }
            canvas.requestPaint()
        }
        onPositionChanged: (e) => {
            if (!pressed || editor.dragging < 0)
                return
            const p = at(e)
            const i = editor.dragging
            // A point stays between its neighbors so the curve stays a function.
            const lo = i > 0 ? working[i - 1].x + 0.01 : 0
            const hi = i < working.length - 1 ? working[i + 1].x - 0.01 : 1
            working[i] = { x: Math.max(lo, Math.min(hi, p.x)), y: p.y }
            editor.store(working.slice())
        }
        onReleased: { editor.dragging = -1; canvas.requestPaint() }
        onDoubleClicked: editor.edited(editor.neutral ? "" : "0,0;1,1")
    }
}
