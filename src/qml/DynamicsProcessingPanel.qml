import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Dynamics Processing's custom setup, as Premiere draws it: a Dynamics tab
// with the transfer curve (input dB across, output dB up, -100 to 0) whose
// points split it into numbered segments, + and - to add and remove
// points, Spline Curves, Make-Up Gain, an output meter and a table of the
// segments; and a Settings tab for the level detector and gain processor.
// The points live on the effect as its "curve" text ("in,out;in,out"),
// so they save, load and undo with the clip. Until a point is moved the
// curve is the one Threshold and Ratio make.
ColumnLayout {
    id: panel
    property var host
    property int tab: 0
    property int selected: -1
    spacing: 6

    readonly property var values: host ? host.valueMap() : ({})
    readonly property string curveText: values.curve || ""
    // The points, sorted by input.
    readonly property var points: {
        const list = []
        for (const pair of curveText.split(";")) {
            const xy = pair.split(",").map(Number)
            if (xy.length === 2 && isFinite(xy[0]) && isFinite(xy[1]))
                list.push([xy[0], xy[1]])
        }
        list.sort((a, b) => a[0] - b[0])
        if (list.length >= 2)
            return list
        // No drawn curve yet: Threshold and Ratio's own.
        const thr = values.threshold !== undefined ? values.threshold : -20
        const ratio = Math.max(1, values.ratio !== undefined ? values.ratio : 4)
        if (thr >= 0 || thr <= -100)
            return [[-100, -100], [0, 0]]
        return [[-100, -100], [thr, thr], [0, thr - thr / ratio]]
    }
    readonly property bool drawn: curveText.split(";").filter(p => p.split(",").length === 2).length >= 2
    function pointsText(list) { return list.map(p => p[0].toFixed(2) + "," + p[1].toFixed(2)).join(";") }
    function store(list, label) { host.setText("curve", pointsText(list), label) }

    // The curve's output for an input, without make-up gain (the points sit on it).
    function shapeValues() {
        const v = Object.assign({}, values)
        v.makeup = 0
        v.autoMakeup = 0
        return v
    }
    function curveAt(inputs) { return audioTap.transfer("compressor", shapeValues(), inputs) }

    // ---- Editing the points ------------------------------------------------------------
    function movePoint(i, inDb, outDb) {
        const list = points.map(p => p.slice())
        if (i < 0 || i >= list.length)
            return
        const last = list.length - 1
        // The ends keep their input (-100 and 0); the rest stay between their neighbours.
        if (i > 0 && i < last)
            list[i][0] = Math.round(Math.max(list[i - 1][0] + 0.5, Math.min(list[i + 1][0] - 0.5, inDb)) * 10) / 10
        list[i][1] = Math.round(Math.max(-100, Math.min(0, outDb)) * 10) / 10
        store(list)
    }
    function addPointAt(inDb) {
        const list = points.map(p => p.slice())
        inDb = Math.round(Math.max(-99.5, Math.min(-0.5, inDb)) * 10) / 10
        if (list.some(p => Math.abs(p[0] - inDb) < 0.5))
            return -1
        const out = curveAt([inDb])
        list.push([inDb, Math.round((out.length ? out[0] : inDb) * 10) / 10])
        list.sort((a, b) => a[0] - b[0])
        store(list, qsTr("Add Point"))
        selected = list.findIndex(p => p[0] === inDb)
        return selected
    }
    // +: a point halfway along the selected point's segment above it, or the longest.
    function addPoint() {
        const list = points
        let seg = -1
        if (selected >= 0 && selected < list.length - 1)
            seg = selected
        else
            for (let i = 0; i + 1 < list.length; ++i)
                if (seg < 0 || list[i + 1][0] - list[i][0] > list[seg + 1][0] - list[seg][0])
                    seg = i
        return addPointAt((list[seg][0] + list[seg + 1][0]) / 2)
    }
    // -: the selected point (not an end), else the last one added between the ends.
    function removePoint() {
        const list = points.map(p => p.slice())
        if (list.length <= 2)
            return false
        const i = selected > 0 && selected < list.length - 1 ? selected : list.length - 2
        list.splice(i, 1)
        store(list, qsTr("Remove Point"))
        selected = -1
        return true
    }
    // Reset: Premiere's default, 1:1 with a point at -20 dB.
    function resetCurve() {
        store([[-100, -100], [-20, -20], [0, 0]], qsTr("Reset Curve"))
        selected = -1
    }

    // ---- Segments, from the top (1 is the loudest) ------------------------------------------
    readonly property var segments: {
        const list = points, out = []
        for (let i = list.length - 2; i >= 0; --i) {
            const a = list[i], b = list[i + 1]
            const slope = (b[1] - a[1]) / Math.max(1e-6, b[0] - a[0])
            const type = Math.abs(slope - 1) < 0.005 ? qsTr("Neutral") : slope < 1 ? qsTr("Compressor") : qsTr("Expander")
            const ratio = slope < 1 ? (slope <= 0.001 ? "∞:1" : (1 / slope).toFixed(2) + ":1") : slope - 1 < 0.005 ? "1.00:1" : "1:" + slope.toFixed(2)
            let threshold
            if (list.length === 2)
                threshold = qsTr("All levels")
            else if (i === list.length - 2)
                threshold = qsTr("Above %1 dB").arg(a[0].toFixed(2))
            else if (i === 0)
                threshold = qsTr("Below %1 dB").arg(b[0].toFixed(2))
            else
                threshold = qsTr("%1 to %2 dB").arg(a[0].toFixed(2)).arg(b[0].toFixed(2))
            out.push({ number: out.length + 1, ratio: ratio, slope: slope, type: type, threshold: threshold, from: a, to: b })
        }
        return out
    }

    // ---- Tabs --------------------------------------------------------------------------
    Row {
        spacing: 22
        Layout.topMargin: 2
        Repeater {
            model: [qsTr("Dynamics"), qsTr("Settings")]
            Item {
                required property string modelData
                required property int index
                objectName: "dpTab" + index
                width: tabText.implicitWidth
                height: 26
                Text {
                    id: tabText
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData
                    color: panel.tab === index ? Style.strong : Style.textDim
                    font.family: Style.font
                    font.pixelSize: Style.body + 1
                }
                Rectangle { visible: panel.tab === index; anchors.bottom: parent.bottom; width: parent.width; height: 2; color: Style.strong }
                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: panel.tab = index }
            }
        }
    }

    // ---- Dynamics tab ------------------------------------------------------------------
    ColumnLayout {
        visible: panel.tab === 0
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 10
            Item {
                id: graph
                objectName: "dpGraph"
                Layout.fillHeight: true
                Layout.preferredWidth: height + 40
                Layout.minimumHeight: 220
                readonly property real plotSize: Math.max(10, Math.min(width - 50, height - 20))
                readonly property var inputs: Array.from({ length: 101 }, (_, i) => -100 + i)
                readonly property var outputs: panel.host && panel.host.fx ? panel.curveAt(inputs) : []
                readonly property real liveIn: panel.host ? Math.max(panel.host.inputLevels[0], panel.host.inputLevels[1]) : -120
                readonly property real liveOut: { const o = panel.curveAt([liveIn]); return o.length ? o[0] : -120 }
                onOutputsChanged: dpCanvas.requestPaint()
                onPlotSizeChanged: dpCanvas.requestPaint()
                Connections { target: panel; function onSelectedChanged() { dpCanvas.requestPaint() } }
                function xOf(db) { return plot.width * (Math.max(-100, Math.min(0, db)) + 100) / 100 }
                function yOf(db) { return plot.height * (1 - (Math.max(-100, Math.min(0, db)) + 100) / 100) }
                function inAt(x) { return Math.max(-100, Math.min(0, x / plot.width * 100 - 100)) }
                function outAt(y) { return Math.max(-100, Math.min(0, (1 - y / plot.height) * 100 - 100)) }
                Rectangle {
                    x: plot.x - 1; y: plot.y - 1
                    width: plot.width + 34; height: plot.height + 20
                    color: "transparent"
                    border.color: dpMouse.containsMouse ? Style.accent : Style.line
                }
                Rectangle {
                    id: plot
                    x: 10; y: 1
                    width: graph.plotSize; height: graph.plotSize
                    color: "#000000"
                    Canvas {
                        id: dpCanvas
                        anchors.fill: parent
                        renderStrategy: Canvas.Cooperative
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            ctx.lineWidth = 1
                            ctx.strokeStyle = "#3a3a3a"
                            for (let d = -90; d < 0; d += 10) {
                                const x = Math.round(graph.xOf(d)) + 0.5
                                ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                            }
                            for (let d = -95; d < 0; d += 5) {
                                const y = Math.round(graph.yOf(d)) + 0.5
                                ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                            }
                            // 1:1, for reference.
                            ctx.strokeStyle = "#5a5a5a"
                            ctx.beginPath(); ctx.moveTo(0, height); ctx.lineTo(width, 0); ctx.stroke()
                            const out = graph.outputs
                            if (out.length) {
                                ctx.strokeStyle = "#5b78f0"
                                ctx.lineWidth = 2
                                ctx.beginPath()
                                for (let i = 0; i < out.length; ++i) {
                                    const x = graph.xOf(graph.inputs[i]), y = graph.yOf(out[i])
                                    if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                                }
                                ctx.stroke()
                            }
                        }
                    }
                    // Segment numbers, halfway along each.
                    Repeater {
                        model: panel.segments
                        Text {
                            required property var modelData
                            readonly property real midIn: (modelData.from[0] + modelData.to[0]) / 2
                            readonly property real midOut: { const o = panel.curveAt([midIn]); return o.length ? o[0] : midIn }
                            x: graph.xOf(midIn) - width / 2
                            y: graph.yOf(midOut) - height - 3
                            text: modelData.number
                            color: "white"
                            font.family: Style.font
                            font.pixelSize: Style.small
                        }
                    }
                    Repeater {
                        model: panel.points
                        Rectangle {
                            required property var modelData
                            required property int index
                            objectName: "dpPoint" + index
                            readonly property bool picked: panel.selected === index
                            x: graph.xOf(modelData[0]) - width / 2
                            y: graph.yOf(modelData[1]) - height / 2
                            width: picked ? 11 : 8
                            height: width
                            color: picked ? "#5b78f0" : "white"
                            border.color: picked ? "white" : "#222"
                        }
                    }
                    Rectangle {
                        visible: graph.liveIn > -100
                        width: 7; height: 7; radius: 3.5
                        x: graph.xOf(graph.liveIn) - 3.5
                        y: graph.yOf(graph.liveOut) - 3.5
                        color: "#e8c341"
                    }
                    MouseArea {
                        id: dpMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        preventStealing: true
                        property int dragging: -1
                        property bool moved: false
                        function hit(mx, my) {
                            const list = panel.points
                            for (let i = 0; i < list.length; ++i)
                                if (Math.abs(graph.xOf(list[i][0]) - mx) <= 7 && Math.abs(graph.yOf(list[i][1]) - my) <= 7)
                                    return i
                            return -1
                        }
                        cursorShape: hit(mouseX, mouseY) >= 0 ? Qt.SizeAllCursor : Qt.CrossCursor
                        onPressed: (m) => {
                            moved = false
                            dragging = hit(m.x, m.y)
                            panel.selected = dragging
                            // One drag, one undo step.
                            if (dragging >= 0)
                                timeline.beginGesture()
                        }
                        onPositionChanged: (m) => {
                            if (!pressed || dragging < 0)
                                return
                            moved = true
                            panel.movePoint(dragging, graph.inAt(m.x), graph.outAt(m.y))
                        }
                        onReleased: (m) => {
                            // A click on the curve away from the points adds one there.
                            if (dragging < 0 && !moved)
                                panel.addPointAt(graph.inAt(m.x))
                            if (dragging >= 0)
                                timeline.endGesture()
                            dragging = -1
                        }
                        onCanceled: {
                            if (dragging >= 0)
                                timeline.endGesture()
                            dragging = -1
                        }
                        onDoubleClicked: (m) => {
                            const i = hit(m.x, m.y)
                            if (i > 0 && i < panel.points.length - 1) {
                                panel.selected = i
                                panel.removePoint()
                            }
                        }
                    }
                }
                // Output dB up the right, input dB along the bottom.
                Repeater {
                    model: 21
                    Text {
                        required property int index
                        readonly property int db: -index * 5
                        x: plot.x + plot.width + 6
                        y: plot.y + graph.yOf(db) - height / 2
                        text: index === 0 ? "0 dB" : db
                        color: Style.textDim
                        font.family: Style.font
                        font.pixelSize: 10
                    }
                }
                Repeater {
                    model: 11
                    Text {
                        required property int index
                        readonly property int db: -100 + index * 10
                        x: plot.x + graph.xOf(db) - width / 2
                        y: plot.y + plot.height + 3
                        text: index === 0 ? "dB" : db
                        color: Style.textDim
                        font.family: Style.font
                        font.pixelSize: 10
                    }
                }
            }
            // The output level, as Premiere's meter beside the graph.
            Item {
                id: outMeter
                objectName: "dpOutputMeter"
                Layout.fillHeight: true
                Layout.preferredWidth: 46
                readonly property real level: panel.host ? Math.max(panel.host.outputLevels[0], panel.host.outputLevels[1]) : -120
                function yOf(db) { return (height - 20) * Math.max(0, Math.min(1, -db / 48)) }
                Rectangle {
                    id: meterBar
                    width: 10; height: parent.height - 20
                    color: "#101010"
                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: Math.max(0, parent.height - outMeter.yOf(outMeter.level))
                        color: outMeter.level > -6 ? "#e0594a" : outMeter.level > -18 ? "#e8c341" : "#3fbf5a"
                    }
                }
                Repeater {
                    model: 9
                    Item {
                        required property int index
                        readonly property int db: -index * 6
                        y: outMeter.yOf(db)
                        x: 12
                        Rectangle { width: 4; height: 1; color: Style.textDim }
                        Text { x: 8; y: -height / 2; text: index === 8 ? "dB" : db; color: Style.textDim; font.family: Style.font; font.pixelSize: 10 }
                    }
                }
            }
            Item { Layout.fillWidth: true }
        }

        RowLayout {
            spacing: 6
            IconButton { objectName: "dpAddPoint"; icon: "plus"; iconSize: 14; tip: qsTr("Add a point"); onClicked: panel.addPoint() }
            IconButton {
                objectName: "dpRemovePoint"
                text: "−"
                enabled: panel.points.length > 2
                tip: qsTr("Remove the selected point")
                onClicked: panel.removePoint()
            }
            IconButton { objectName: "dpResetCurve"; icon: "resetArrow"; iconSize: 15; tip: qsTr("Reset the curve"); onClicked: panel.resetCurve() }
            PCheckBox {
                objectName: "dpSpline"
                text: qsTr("Spline Curves")
                checked: panel.host && panel.host.value("spline") >= 0.5
                onToggled: panel.host.set("spline", checked ? 1 : 0)
            }
            Text { text: qsTr("Make-Up Gain:"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body; Layout.leftMargin: 10 }
            HotNumber {
                objectName: "dpMakeup"
                readonly property var def: panel.host ? panel.host.param("makeup") : null
                value: panel.host ? panel.host.value("makeup") : 0
                from: def ? def.min : -12; to: def ? def.max : 30; step: 0.1; decimals: 1; suffix: " dB"
                onEdited: (v) => panel.host.set("makeup", v)
            }
            Item { Layout.fillWidth: true }
        }

        // The segments, loudest first.
        Rectangle {
            objectName: "dpSegments"
            Layout.fillWidth: true
            Layout.preferredHeight: 30 + Math.max(2, panel.segments.length) * 22
            color: Style.gray(0.09)
            border.color: Style.line
            readonly property var widths: [0.16, 0.2, 0.24, 0.4]
            Row {
                id: segHeader
                x: 8; y: 6
                Repeater {
                    model: [qsTr("Segment"), qsTr("Ratio"), qsTr("Type"), qsTr("Threshold")]
                    Text {
                        required property string modelData
                        required property int index
                        width: (segHeader.parent.width - 16) * segHeader.parent.widths[index]
                        text: modelData
                        color: Style.textDim
                        font.family: Style.font
                        font.pixelSize: Style.body
                    }
                }
            }
            Rectangle { x: 1; y: 26; width: parent.width - 2; height: 1; color: Style.line }
            Column {
                x: 8; y: 30
                Repeater {
                    model: panel.segments
                    Row {
                        required property var modelData
                        readonly property var cells: [String(modelData.number), modelData.ratio, modelData.type, modelData.threshold]
                        height: 22
                        Repeater {
                            model: 4
                            Text {
                                required property int index
                                width: (segHeader.parent.width - 16) * segHeader.parent.widths[index]
                                text: parent.cells[index]
                                color: Style.text
                                font.family: Style.font
                                font.pixelSize: Style.body
                            }
                        }
                    }
                }
            }
        }
    }

    // ---- Settings tab ------------------------------------------------------------------
    component Setting: RowLayout {
        property string key
        property string label
        readonly property var def: panel.host ? panel.host.param(key) : null
        spacing: 8
        Text { Layout.preferredWidth: 150; text: parent.label; color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
        HotNumber {
            objectName: "dpSetting_" + parent.key
            value: panel.host ? panel.host.value(parent.key) : 0
            from: parent.def ? parent.def.min : 0
            to: parent.def ? parent.def.max : 1
            step: parent.def ? parent.def.step : 1
            decimals: parent.def ? parent.def.decimals : 1
            suffix: parent.def ? parent.def.suffix : ""
            onEdited: (v) => panel.host.set(parent.key, v)
        }
    }
    component Heading: Text {
        color: Style.textDim
        font.family: Style.font
        font.pixelSize: Style.small
        font.weight: Font.DemiBold
        font.capitalization: Font.AllUppercase
        Layout.topMargin: 6
    }
    Flickable {
        visible: panel.tab === 1
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        contentHeight: settings.implicitHeight
        ColumnLayout {
            id: settings
            objectName: "dpSettings"
            width: parent.width
            spacing: 4
            Heading { text: qsTr("Level Detector") }
            Setting { key: "inputGain"; label: qsTr("Input Gain") }
            Setting { key: "detAttack"; label: qsTr("Attack Time") }
            Setting { key: "detRelease"; label: qsTr("Release Time") }
            RowLayout {
                spacing: 12
                Item { Layout.preferredWidth: 150 }
                PRadio {
                    objectName: "dpPeakMode"
                    text: qsTr("Peak Mode")
                    checked: panel.host && panel.host.value("detect") >= 0.5
                    onToggled: if (checked) panel.host.set("detect", 1)
                }
                PRadio {
                    objectName: "dpRmsMode"
                    text: qsTr("RMS Mode")
                    checked: panel.host && panel.host.value("detect") < 0.5
                    onToggled: if (checked) panel.host.set("detect", 0)
                }
            }
            Heading { text: qsTr("Gain Processor") }
            Setting { key: "attack"; label: qsTr("Attack Time") }
            Setting { key: "release"; label: qsTr("Release Time") }
            PCheckBox {
                objectName: "dpAutoRelease"
                text: qsTr("Auto Release")
                checked: panel.host && panel.host.value("autoRelease") >= 0.5
                onToggled: panel.host.set("autoRelease", checked ? 1 : 0)
            }
            Setting { key: "link"; label: qsTr("Link Channels") }
            Heading { text: qsTr("Look-Ahead and Side-Chain") }
            Setting { key: "lookahead"; label: qsTr("Look-Ahead Time") }
            RowLayout {
                spacing: 8
                Text { Layout.preferredWidth: 150; text: qsTr("Side-Chain Input"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
                PComboBox {
                    objectName: "dpSidechain"
                    Layout.preferredWidth: 160
                    readonly property var def: panel.host ? panel.host.param("sidechain") : null
                    model: def ? def.choices : []
                    currentIndex: panel.host ? panel.host.value("sidechain") : 0
                    onActivated: (i) => panel.host.set("sidechain", i)
                }
            }
            Heading { text: qsTr("Frequency Band") }
            Setting { key: "sidechainHp"; label: qsTr("Low Cutoff") }
            Setting { key: "sidechainLp"; label: qsTr("High Cutoff") }
            Heading { text: qsTr("Output") }
            Setting { key: "mix"; label: qsTr("Mix") }
            PCheckBox {
                objectName: "dpAutoMakeup"
                text: qsTr("Auto Make-Up Gain")
                checked: panel.host && panel.host.value("autoMakeup") >= 0.5
                onToggled: panel.host.set("autoMakeup", checked ? 1 : 0)
            }
            Text {
                visible: !panel.drawn
                Layout.topMargin: 8
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("The curve follows Threshold (%1 dB) and Ratio (%2:1) until a point is moved.")
                      .arg(panel.values.threshold !== undefined ? Number(panel.values.threshold).toFixed(1) : "-20.0")
                      .arg(panel.values.ratio !== undefined ? Number(panel.values.ratio).toFixed(1) : "4.0")
                color: Style.textFaint
                font.family: Style.font
                font.pixelSize: Style.small
            }
        }
    }
}
