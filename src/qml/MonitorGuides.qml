import QtQuick

// Rulers and guides over the Program Monitor (View > Show Rulers, Show
// Guides). Guides are kept in sequence pixels, per sequence, with the
// project; drag one out of a ruler to add it, drag it back off the picture
// to remove it. Snap in Program Monitor pulls guides, and clips moved with
// the transform handles, onto guides and the frame's edges and center.
Item {
    id: root
    required property Item picture // the ProgramView, for frameRect
    readonly property rect frame: picture.frameRect
    readonly property real frameW: Math.max(1, timeline.frameWidth)
    readonly property real frameH: Math.max(1, timeline.frameHeight)
    readonly property real s: frame.height / frameH
    readonly property real sx: frame.width / frameW // wider with non-square pixels
    readonly property bool rulers: prefs.programRulers === true
    readonly property bool showGuides: prefs.programGuides === true
    readonly property bool locked: prefs.programGuidesLocked === true
    readonly property bool snapping: prefs.programSnapGuides === true
    // View > Show Grid: a grid over the frame, its cells a fraction of the
    // frame's height (square cells), which clips snap to as well.
    readonly property bool grid: prefs.programGrid === true
    readonly property int gridDivisions: Math.max(2, Number(prefs.programGridDivisions) || 8)
    readonly property real gridStep: frameH / gridDivisions
    // While a clip is dragged: the other clips' edges and centers it can
    // line up with ({v: [x...], h: [y...]}, sequence pixels), and the lines
    // it lines up on right now, drawn across the monitor as in Premiere.
    property var others: ({ v: [], h: [] })
    property var hits: []
    readonly property int rulerSize: 16
    readonly property string key: "guides:" + timeline.activeSequence
    property var guides: []               // [{o: "h" | "v", pos, color}]
    property var pending: null            // a guide being pulled out of a ruler

    function refresh() {
        // The saved list comes back as a sequence, not a JS array; copy it.
        const saved = mediaPool.viewState(key)
        const list = []
        for (let i = 0; saved && i < (saved.length || 0); ++i) {
            const g = saved[i]
            if (g && (g.o === "h" || g.o === "v") && isFinite(g.pos))
                list.push({ o: g.o, pos: Number(g.pos), color: g.color || "#36c5f0" })
        }
        guides = list
    }
    Component.onCompleted: refresh()
    onKeyChanged: refresh()
    Connections { target: mediaPool; function onOrganizationChanged() { root.refresh() } }

    function save(list) { mediaPool.setViewState(key, list.length > 0 ? list : null) }
    function addGuide(orientation, pos, color) {
        save(guides.concat([{ o: orientation, pos: Math.round(pos * 100) / 100, color: color || "#36c5f0" }]))
    }
    function moveGuide(index, pos) {
        const next = guides.slice()
        next[index] = Object.assign({}, next[index], { pos: Math.round(pos * 100) / 100 })
        save(next)
    }
    function removeGuide(index) { save(guides.filter((g, i) => i !== index)) }
    function clearGuides() { save([]) }
    function updateGuide(index, changes) {
        const next = guides.slice()
        next[index] = Object.assign({}, next[index], changes)
        save(next)
    }

    // View > Guide Templates: sets of guides kept as fractions of the
    // frame, so a template fits any frame size. Premiere's own few, then
    // the user's (Save Guides as Template), then .guides files to share.
    readonly property var builtInTemplates: {
        const w = frameW, h = frameH
        const third = (o, size) => [{ o: o, f: 1 / 3 }, { o: o, f: 2 / 3 }]
        const vertical916 = Math.min(1, h * 9 / 16 / w), square = Math.min(1, h / w), fourFive = Math.min(1, h * 4 / 5 / w)
        const crop = (fraction) => [{ o: "v", f: 0.5 - fraction / 2 }, { o: "v", f: 0.5 + fraction / 2 }]
        return [
            { name: qsTr("Rule of Thirds"), builtIn: true, guides: third("h").concat(third("v")) },
            { name: qsTr("Center Cross"), builtIn: true, guides: [{ o: "h", f: 0.5 }, { o: "v", f: 0.5 }] },
            { name: qsTr("Title Safe (90%)"), builtIn: true, guides: [{ o: "h", f: 0.05 }, { o: "h", f: 0.95 }, { o: "v", f: 0.05 }, { o: "v", f: 0.95 }] },
            { name: qsTr("Action Safe (93%)"), builtIn: true, guides: [{ o: "h", f: 0.035 }, { o: "h", f: 0.965 }, { o: "v", f: 0.035 }, { o: "v", f: 0.965 }] },
            { name: qsTr("Vertical 9:16 Crop"), builtIn: true, guides: crop(vertical916) },
            { name: qsTr("Square 1:1 Crop"), builtIn: true, guides: crop(square) },
            { name: qsTr("Portrait 4:5 Crop"), builtIn: true, guides: crop(fourFive) }
        ]
    }
    readonly property var userTemplates: {
        const saved = prefs.guideTemplates
        const list = []
        for (let i = 0; saved && i < (saved.length || 0); ++i)
            if (saved[i] && saved[i].name)
                list.push({ name: String(saved[i].name), guides: Array.from(saved[i].guides || []) })
        return list
    }
    readonly property var templates: builtInTemplates.concat(userTemplates)
    function asFractions() {
        return guides.map(g => ({ o: g.o, f: g.pos / (g.o === "v" ? frameW : frameH), color: g.color }))
    }
    function fromFractions(list, color) {
        return Array.from(list || []).filter(g => g && (g.o === "h" || g.o === "v") && isFinite(g.f)).map(g => ({
            o: g.o, pos: Math.round(Math.max(0, Math.min(1, g.f)) * (g.o === "v" ? frameW : frameH) * 100) / 100,
            color: g.color || color || "#36c5f0" }))
    }
    // Replaces the guides, or adds to them.
    function applyTemplate(name, add) {
        const t = templates.find(t => t.name === name)
        if (!t)
            return false
        save((add ? guides : []).concat(fromFractions(t.guides)))
        if (!prefs.programGuides)
            prefs.set("programGuides", true)
        return true
    }
    function saveTemplate(name) {
        name = String(name || "").trim()
        if (!name || guides.length === 0)
            return false
        const list = userTemplates.filter(t => t.name !== name)
        list.push({ name: name, guides: asFractions() })
        prefs.set("guideTemplates", list)
        return true
    }
    function deleteTemplate(name) { prefs.set("guideTemplates", userTemplates.filter(t => t.name !== name)) }
    function exportGuides(path) {
        return prefs.writeJsonFile(path, { format: "a1edit-guides", version: 1, frameWidth: frameW, frameHeight: frameH,
                                           guides: asFractions() })
    }
    // A .guides file: its guides replace these; true when it had some.
    function importGuides(path) {
        const data = prefs.readJsonFile(path)
        if (!data || !data.guides)
            return false
        const list = fromFractions(data.guides)
        if (list.length === 0)
            return false
        save(list)
        if (!prefs.programGuides)
            prefs.set("programGuides", true)
        return true
    }

    // Screen and sequence coordinates.
    function toFrameX(x) { return (x - frame.x) / sx }
    function toFrameY(y) { return (y - frame.y) / s }
    function targets(orientation) {
        const size = orientation === "v" ? frameW : frameH
        let list = [0, size / 2, size].concat(guides.filter(g => g.o === orientation).map(g => g.pos))
        list = list.concat(others[orientation] || [])
        if (grid)
            for (let t = gridStep; t < size - 0.5; t += gridStep)
                list.push(orientation === "v" ? size / 2 + Math.round((t - size / 2) / gridStep) * gridStep : t)
        return list
    }
    // The other video clips at the playhead, for snapMotion to line up with.
    function collectOthers(exceptId, frame) {
        const v = [], h = []
        for (const t of timeline.tracks) {
            if (!t.video)
                continue
            const id = timeline.clipAt(t.index, frame)
            if (id <= 0 || id === exceptId)
                continue
            const b = timeline.clipBounds(id, frame, prefs.mediaScaling === "fit")
            if (!b.valid || Math.abs(b.rotation || 0) > 0.01)
                continue
            v.push(b.cx - b.w / 2, b.cx, b.cx + b.w / 2)
            h.push(b.cy - b.h / 2, b.cy, b.cy + b.h / 2)
        }
        others = { v: v, h: h }
    }
    function endMotion() {
        others = { v: [], h: [] }
        hits = []
    }
    // The nearest target within six screen pixels, or the value as it was.
    function snapValue(orientation, value) {
        if (!snapping)
            return value
        let best = value, distance = 6 / Math.max(0.0001, s)
        for (const t of targets(orientation))
            if (Math.abs(t - value) < distance) {
                distance = Math.abs(t - value)
                best = t
            }
        return best
    }
    // Motion x/y for a clip being dragged, nudged so an edge or its center
    // lands on a guide or the frame's edges and center. Bounds come from
    // timeline.clipBounds (center cx/cy and size w/h in sequence pixels).
    // `free` (Ctrl held) moves without snapping; the lines still show when
    // something lines up exactly.
    function snapMotion(bounds, x, y, free) {
        const snapAxis = (orientation, offset, center, half) => {
            const c = center + offset
            let shift = 0, distance = (snapping && !free ? 6 : 0.5) / Math.max(0.0001, s)
            for (const t of targets(orientation))
                for (const edge of [c - half, c, c + half])
                    if (Math.abs(t - edge) < distance) {
                        distance = Math.abs(t - edge)
                        shift = t - edge
                    }
            return snapping && !free ? offset + shift : offset
        }
        const out = Qt.point(snapAxis("v", x, frameW / 2, (bounds.w || 0) / 2), snapAxis("h", y, frameH / 2, (bounds.h || 0) / 2))
        // Every edge or center sitting on a target, after the snap.
        const lines = []
        const mark = (orientation, values) => {
            for (const t of targets(orientation))
                if (values.some(v => Math.abs(v - t) < 0.5) && !lines.some(l => l.o === orientation && Math.abs(l.pos - t) < 0.5))
                    lines.push({ o: orientation, pos: t })
        }
        const cx = frameW / 2 + out.x, cy = frameH / 2 + out.y, hw = (bounds.w || 0) / 2, hh = (bounds.h || 0) / 2
        mark("v", [cx - hw, cx, cx + hw])
        mark("h", [cy - hh, cy, cy + hh])
        hits = lines
        return out
    }

    // Guides across the whole monitor, so they line up with things outside
    // the frame too.
    Repeater {
        model: root.showGuides ? root.guides : []
        Item {
            id: guide
            required property var modelData
            required property int index
            readonly property bool vertical: modelData.o === "v"
            x: vertical ? root.frame.x + modelData.pos * root.sx - 3 : 0
            y: vertical ? 0 : root.frame.y + modelData.pos * root.s - 3
            width: vertical ? 7 : root.width
            height: vertical ? root.height : 7
            z: 2
            Rectangle {
                anchors.centerIn: parent
                width: guide.vertical ? 1 : parent.width
                height: guide.vertical ? parent.height : 1
                color: guide.modelData.color || "#36c5f0"
                opacity: guideMouse.containsMouse || guideMouse.pressed ? 1 : 0.8
            }
            MouseArea {
                id: guideMouse
                anchors.fill: parent
                enabled: !root.locked
                hoverEnabled: true
                preventStealing: true
                cursorShape: guide.vertical ? Qt.SplitHCursor : Qt.SplitVCursor
                onPositionChanged: (event) => {
                    if (!pressed)
                        return
                    const p = mapToItem(root, event.x, event.y)
                    const value = guide.vertical ? root.toFrameX(p.x) : root.toFrameY(p.y)
                    root.pending = { o: guide.modelData.o, pos: root.snapValue(guide.modelData.o, value), color: guide.modelData.color, index: guide.index }
                }
                onReleased: (event) => {
                    const p = mapToItem(root, event.x, event.y)
                    const moved = root.pending
                    root.pending = null
                    if (!moved)
                        return
                    // Off the picture (or onto a ruler) takes it away.
                    const off = guide.vertical ? p.x < root.frame.x || p.x > root.frame.x + root.frame.width || (root.rulers && p.x < root.rulerSize)
                                               : p.y < root.frame.y || p.y > root.frame.y + root.frame.height || (root.rulers && p.y < root.rulerSize)
                    if (off)
                        root.removeGuide(guide.index)
                    else
                        root.moveGuide(guide.index, moved.pos)
                }
                onDoubleClicked: Ui.addGuideRequested()
            }
        }
    }
    // The grid, inside the frame.
    Canvas {
        id: gridCanvas
        visible: root.grid
        x: root.frame.x
        y: root.frame.y
        // 1 x 1 while hidden: Qt repaints a Canvas whenever its size
        // changes, shown or not, so hidden grids and rulers redrew on every
        // panel and window resize step.
        width: visible ? root.frame.width : 1
        height: visible ? root.frame.height : 1
        z: 1
        property real step: root.gridStep
        onStepChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onVisibleChanged: if (visible) requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.lineWidth = 1
            const sy = height / root.frameH, sx = width / root.frameW
            for (let t = root.gridStep; t < root.frameH - 0.5; t += root.gridStep) {
                const y = Math.round(t * sy) + 0.5
                ctx.strokeStyle = Math.abs(t - root.frameH / 2) < 0.5 ? "rgba(255,255,255,0.42)" : "rgba(255,255,255,0.2)"
                ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
            }
            // Columns from the center out, so the middle one is always there.
            const half = root.frameW / 2
            for (let k = -Math.floor(half / root.gridStep); k <= Math.floor(half / root.gridStep); ++k) {
                const t = half + k * root.gridStep
                if (t <= 0.5 || t >= root.frameW - 0.5)
                    continue
                const x = Math.round(t * sx) + 0.5
                ctx.strokeStyle = k === 0 ? "rgba(255,255,255,0.42)" : "rgba(255,255,255,0.2)"
                ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
            }
        }
    }

    // Alignment lines while a clip is dragged: wherever its edges or center
    // meet the frame's, a guide's or another clip's.
    Repeater {
        model: root.hits
        Rectangle {
            required property var modelData
            readonly property bool vertical: modelData.o === "v"
            x: vertical ? Math.round(root.frame.x + modelData.pos * root.sx) : 0
            y: vertical ? 0 : Math.round(root.frame.y + modelData.pos * root.s)
            width: vertical ? 1 : root.width
            height: vertical ? root.height : 1
            color: "#4fd6f5"
            z: 5
        }
    }

    // The guide being dragged, with its position.
    Rectangle {
        visible: root.pending !== null
        z: 3
        readonly property bool vertical: root.pending !== null && root.pending.o === "v"
        x: vertical ? root.frame.x + root.pending.pos * root.sx : 0
        y: vertical || root.pending === null ? 0 : root.frame.y + root.pending.pos * root.s
        width: vertical ? 1 : root.width
        height: vertical ? root.height : 1
        color: root.pending && root.pending.color ? root.pending.color : "#36c5f0"
        Rectangle {
            x: parent.vertical ? 4 : 24
            y: parent.vertical ? 24 : 4
            width: posLabel.implicitWidth + 8
            height: posLabel.implicitHeight + 4
            color: "#dd000000"
            Text {
                id: posLabel
                anchors.centerIn: parent
                text: root.pending ? qsTr("%1 px").arg(Math.round(root.pending.pos)) : ""
                color: "white"
                font.pixelSize: Style.small
            }
        }
    }

    // Rulers along the top and left, in sequence pixels.
    component Ruler: Rectangle {
        id: ruler
        property bool vertical: false
        color: "#e01a1a1a"
        z: 4
        Canvas {
            id: ticks
            // 1 x 1 while hidden (see the grid): only shown rulers repaint.
            width: visible ? parent.width : 1
            height: visible ? parent.height : 1
            property rect frame: root.frame
            onFrameChanged: if (visible) requestPaint()
            onWidthChanged: if (visible) requestPaint()
            onHeightChanged: if (visible) requestPaint()
            onVisibleChanged: if (visible) requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const s = ruler.vertical ? root.s : root.sx
                if (s <= 0)
                    return
                const steps = [1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000]
                const minor = steps.find(v => v * s >= 6) || 2000
                const major = steps.find(v => v * s >= 64 && v % minor === 0) || minor * 10
                const origin = ruler.vertical ? root.frame.y - ruler.y : root.frame.x - ruler.x
                const length = ruler.vertical ? height : width
                const first = Math.floor(-origin / s / minor) * minor
                ctx.strokeStyle = "#8a8a8a"
                ctx.fillStyle = "#b8b8b8"
                ctx.font = "9px '" + Style.font + "'"
                ctx.lineWidth = 1
                ctx.beginPath()
                for (let v = first; origin + v * s <= length; v += minor) {
                    const at = Math.round(origin + v * s) + 0.5
                    const big = v % major === 0
                    const size = big ? root.rulerSize : v % (minor * 5) === 0 ? 7 : 4
                    if (ruler.vertical) {
                        ctx.moveTo(root.rulerSize - size, at)
                        ctx.lineTo(root.rulerSize, at)
                    } else {
                        ctx.moveTo(at, root.rulerSize - size)
                        ctx.lineTo(at, root.rulerSize)
                    }
                    if (big) {
                        if (ruler.vertical) {
                            ctx.save()
                            ctx.translate(9, at + 2)
                            ctx.rotate(-Math.PI / 2)
                            ctx.fillText(String(v), 0, 0)
                            ctx.restore()
                        } else {
                            ctx.fillText(String(v), at + 2, 9)
                        }
                    }
                }
                ctx.stroke()
            }
        }
        // Pull a guide out: the top ruler makes horizontal guides, the
        // left one vertical guides.
        MouseArea {
            anchors.fill: parent
            enabled: !root.locked
            preventStealing: true
            cursorShape: ruler.vertical ? Qt.SplitHCursor : Qt.SplitVCursor
            onPressed: if (!prefs.programGuides) prefs.set("programGuides", true)
            onPositionChanged: (event) => {
                if (!pressed)
                    return
                const p = mapToItem(root, event.x, event.y)
                const o = ruler.vertical ? "v" : "h"
                const value = ruler.vertical ? root.toFrameX(p.x) : root.toFrameY(p.y)
                root.pending = { o: o, pos: root.snapValue(o, value), color: "#36c5f0", index: -1 }
            }
            onReleased: (event) => {
                const p = mapToItem(root, event.x, event.y)
                const made = root.pending
                root.pending = null
                if (!made)
                    return
                const inside = ruler.vertical ? p.x >= root.frame.x && p.x <= root.frame.x + root.frame.width && p.x > root.rulerSize
                                              : p.y >= root.frame.y && p.y <= root.frame.y + root.frame.height && p.y > root.rulerSize
                if (inside)
                    root.addGuide(made.o, made.pos)
            }
        }
    }
    Ruler { objectName: "rulerTop"; visible: root.rulers; x: root.rulerSize; width: parent.width - root.rulerSize; height: root.rulerSize }
    Ruler { objectName: "rulerLeft"; visible: root.rulers; vertical: true; y: root.rulerSize; width: root.rulerSize; height: parent.height - root.rulerSize }
    Rectangle { visible: root.rulers; width: root.rulerSize; height: root.rulerSize; color: "#e01a1a1a"; z: 4 }
}
