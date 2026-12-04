import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The custom setup for the EQs, in the Fx host: Parametric Equalizer (a
// curve with a handle per band over the live spectrum), the Graphic
// Equalizers (a slider per band) and the FFT Filter (a drawn curve).
ColumnLayout {
    id: panel
    property var host
    readonly property string type: host && host.fx ? host.fx.type : ""
    readonly property bool parametric: type === "parametricEq"
    readonly property bool fft: type === "fftFilter"
    readonly property int graphicBands: type.startsWith("graphicEq") ? parseInt(type.substring(9)) : 0
    spacing: 8

    readonly property var bandColors: ["#d8d8d8", "#e0594a", "#e8a33a", "#d9d23f", "#56bf5a", "#3fa9d9", "#7d6be0", "#c860c8", "#d8d8d8"]
    readonly property var fftPoints: [30, 80, 200, 500, 1200, 3000, 7000, 16000]

    // The bands the curve shows handles for.
    readonly property var handles: {
        if (parametric)
            return [{ label: "HP", hz: "hpFrequency", on: "hpOn", pass: true },
                    { label: "L", hz: "lowFrequency", db: "lowGain", q: "lowQ", on: "lowOn" },
                    { label: "1", hz: "frequency1", db: "gain1", q: "q1", on: "band1" },
                    { label: "2", hz: "frequency2", db: "gain2", q: "q2", on: "band2" },
                    { label: "3", hz: "frequency3", db: "gain3", q: "q3", on: "band3" },
                    { label: "4", hz: "frequency4", db: "gain4", q: "q4", on: "band4" },
                    { label: "5", hz: "frequency5", db: "gain5", q: "q5", on: "band5" },
                    { label: "H", hz: "highFrequency", db: "highGain", q: "highQ", on: "highOn" },
                    { label: "LP", hz: "lpFrequency", on: "lpOn", pass: true }]
        if (fft)
            return fftPoints.map((hz, i) => ({ label: "", fixedHz: hz, db: "point" + (i + 1) }))
        return []
    }
    readonly property real dbTop: fft ? 20 : parametric ? 30 : 24
    readonly property real dbBottom: fft ? -60 : -dbTop

    // The response, from the same filters the audio runs through.
    readonly property var curveHz: { const list = []; for (let i = 0; i < 160; ++i) list.push(20 * Math.pow(1000, i / 159)); return list }
    readonly property var curve: {
        if (!host || !host.fx)
            return []
        const values = {}
        const params = host.fx.params
        for (const p of params)
            values[p.key] = p.value
        return audioTap.response(type, values, curveHz)
    }
    function dbAt(hz) {
        const c = curve
        if (!c.length)
            return 0
        const i = Math.max(0, Math.min(c.length - 1, Math.round(Math.log(hz / 20) / Math.log(1000) * 159)))
        return c[i]
    }

    // The Parametric Equalizer has Premiere's own layout.
    ParametricEqView {
        visible: panel.parametric
        host: panel.host
        Layout.fillWidth: true
        Layout.fillHeight: true
    }

    // ---- The graph -------------------------------------------------------------------
    Item {
        id: graph
        visible: !panel.parametric
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 160
        Layout.rightMargin: 26
        Layout.bottomMargin: 14
        function xOf(hz) { return width * Math.log(hz / 20) / Math.log(1000) }
        function hzAt(x) { return 20 * Math.pow(1000, Math.max(0, Math.min(1, x / width))) }
        function yOf(db) { return height * (panel.dbTop - db) / (panel.dbTop - panel.dbBottom) }
        function dbAt(y) { return panel.dbTop - Math.max(0, Math.min(1, y / height)) * (panel.dbTop - panel.dbBottom) }
        Rectangle { anchors.fill: parent; color: Style.gray(0.078); border.color: Style.line }
        Canvas {
            id: canvas
            anchors.fill: parent
            renderStrategy: Canvas.Cooperative
            property var spectrum: panel.host ? panel.host.spectrum : []
            property var curve: panel.curve
            onSpectrumChanged: requestPaint()
            onCurveChanged: requestPaint()
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.strokeStyle = "#262626"
                ctx.lineWidth = 1
                for (const hz of [50, 100, 200, 500, 1000, 2000, 5000, 10000]) {
                    const x = Math.round(graph.xOf(hz)) + 0.5
                    ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                }
                const step = panel.fft ? 20 : 6
                for (let d = Math.ceil(panel.dbBottom / step) * step; d <= panel.dbTop; d += step) {
                    const y = Math.round(graph.yOf(d)) + 0.5
                    ctx.strokeStyle = d === 0 ? "#444" : "#262626"
                    ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                }
                // The live spectrum, faint, 0 to -90 dB over the full height.
                const s = spectrum
                if (s && s.length > 1) {
                    ctx.fillStyle = "#2c4a3a"
                    ctx.beginPath()
                    ctx.moveTo(0, height)
                    for (let i = 0; i < s.length; ++i)
                        ctx.lineTo(width * (i + 0.5) / s.length, height * Math.min(1, -s[i] / 90))
                    ctx.lineTo(width, height)
                    ctx.closePath()
                    ctx.fill()
                }
                const c = curve
                if (c && c.length > 1) {
                    ctx.strokeStyle = "#e8c341"
                    ctx.lineWidth = 2
                    ctx.beginPath()
                    for (let i = 0; i < c.length; ++i) {
                        const x = width * i / (c.length - 1), y = Math.max(0, Math.min(height, graph.yOf(c[i])))
                        if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                    }
                    ctx.stroke()
                }
            }
        }
        Repeater {
            model: panel.handles.length
            Rectangle {
                id: handle
                required property int index
                readonly property var band: panel.handles[index]
                readonly property bool on: !band.on || panel.host.value(band.on) >= 0.5
                readonly property real hz: band.fixedHz ? band.fixedHz : panel.host.value(band.hz)
                readonly property real db: band.pass ? panel.dbAt(hz) : panel.host.value(band.db)
                x: graph.xOf(hz) - width / 2
                y: graph.yOf(Math.max(panel.dbBottom, Math.min(panel.dbTop, db))) - height / 2
                width: 16; height: 16; radius: 8
                color: on ? (handleMouse.pressed ? "white" : panel.parametric ? panel.bandColors[index] : "#e8c341") : "#555"
                border.color: "#111"
                Text {
                    anchors.centerIn: parent
                    text: handle.band.label
                    font.pixelSize: 8
                    font.bold: true
                    color: "#111"
                }
                MouseArea {
                    id: handleMouse
                    anchors.fill: parent
                    anchors.margins: -4
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SizeAllCursor
                    onPositionChanged: (e) => {
                        if (!pressed)
                            return
                        const p = mapToItem(graph, e.x, e.y)
                        if (!handle.band.fixedHz)
                            panel.host.set(handle.band.hz, Math.round(graph.hzAt(p.x)))
                        if (handle.band.db)
                            panel.host.set(handle.band.db, Math.round(graph.dbAt(p.y) * 10) / 10)
                    }
                    onDoubleClicked: if (handle.band.on) panel.host.set(handle.band.on, handle.on ? 0 : 1)
                    // The wheel sets the band's Q (narrower up).
                    onWheel: (w) => {
                        if (!handle.band.q)
                            return
                        const q = panel.host.value(handle.band.q) * Math.pow(1.1, w.angleDelta.y / 120)
                        const def = panel.host.param(handle.band.q)
                        panel.host.set(handle.band.q, Math.round(Math.max(def.min, Math.min(def.max, q)) * 100) / 100)
                    }
                }
                PTip {
                    visible: handleMouse.containsMouse
                    text: (handle.band.label ? handle.band.label + ": " : "") + Math.round(handle.hz) + " Hz" + (handle.band.db ? ", " + handle.db.toFixed(1) + " dB" : "")
                }
            }
        }
        Repeater {
            model: [["50", 50], ["100", 100], ["200", 200], ["500", 500], ["1k", 1000], ["2k", 2000], ["5k", 5000], ["10k", 10000]]
            Text {
                required property var modelData
                x: graph.xOf(modelData[1]) - width / 2
                y: graph.height + 2
                text: modelData[0]
                color: Style.textFaint
                font.pixelSize: 9
            }
        }
        Repeater {
            model: panel.fft ? [20, 0, -20, -40, -60] : [panel.dbTop, panel.dbTop / 2, 0, -panel.dbTop / 2, -panel.dbTop]
            Text {
                required property real modelData
                x: graph.width + 4
                y: graph.yOf(modelData) - 6
                text: modelData > 0 ? "+" + modelData : modelData
                color: Style.textFaint
                font.pixelSize: 9
            }
        }
    }

    // ---- Parametric bands ----------------------------------------------------------------
    GridLayout {
        visible: false
        columns: 10
        rowSpacing: 2
        columnSpacing: 8
        Layout.fillWidth: true
        Text { text: ""; Layout.preferredWidth: 40 }
        Repeater {
            model: panel.parametric ? panel.handles : []
            RowLayout {
                required property var modelData
                required property int index
                spacing: 2
                PCheckBox {
                    checked: panel.host.value(modelData.on) >= 0.5
                    onToggled: panel.host.set(modelData.on, checked ? 1 : 0)
                }
                Text { text: modelData.label; color: panel.bandColors[index]; font.pixelSize: Style.body; font.bold: true }
            }
        }
        Text { text: qsTr("Freq"); color: Style.textDim; font.pixelSize: Style.small }
        Repeater {
            model: panel.parametric ? panel.handles : []
            HotNumber {
                required property var modelData
                value: panel.host.value(modelData.hz)
                from: 10; to: 20000; decimals: 0; suffix: " Hz"
                onEdited: (v) => panel.host.set(modelData.hz, v)
            }
        }
        Text { text: qsTr("Gain"); color: Style.textDim; font.pixelSize: Style.small }
        Repeater {
            model: panel.parametric ? panel.handles : []
            Item {
                required property var modelData
                implicitWidth: gainNumber.implicitWidth
                implicitHeight: 20
                HotNumber {
                    id: gainNumber
                    visible: !!modelData.db
                    value: modelData.db ? panel.host.value(modelData.db) : 0
                    from: -30; to: 30; decimals: 1; step: 0.1; suffix: " dB"
                    onEdited: (v) => panel.host.set(modelData.db, v)
                }
            }
        }
        Text { text: qsTr("Q / Slope"); color: Style.textDim; font.pixelSize: Style.small }
        Repeater {
            model: panel.parametric ? panel.handles : []
            Item {
                required property var modelData
                implicitWidth: modelData.pass ? 96 : qNumber.implicitWidth
                implicitHeight: 22
                HotNumber {
                    id: qNumber
                    visible: !!modelData.q
                    value: modelData.q ? panel.host.value(modelData.q) : 0
                    from: 0.1; to: 100; decimals: 2; step: 0.05
                    onEdited: (v) => panel.host.set(modelData.q, v)
                }
                PComboBox {
                    visible: !!modelData.pass
                    width: 96
                    readonly property string key: modelData.label === "HP" ? "hpSlope" : "lpSlope"
                    model: ["6 dB/oct", "12 dB/oct", "18 dB/oct", "24 dB/oct", "36 dB/oct", "48 dB/oct"]
                    currentIndex: panel.host.value(key)
                    onActivated: (i) => panel.host.set(key, i)
                }
            }
        }
    }

    // Listen: hear only the region one band works on (click again to stop).
    // The Parametric editor offers it as a menu in the footer.
    RowLayout {
        visible: false
        spacing: 8
        Text { text: qsTr("Listen"); color: Style.textDim; font.pixelSize: Style.small; Layout.preferredWidth: 40 }
        Repeater {
            model: panel.parametric ? panel.handles : []
            PButton {
                required property var modelData
                required property int index
                objectName: "eqListen" + index
                compact: true
                checkable: true
                checked: panel.host.value("listen") === index + 1
                text: modelData.label
                implicitWidth: 34
                onClicked: panel.host.set("listen", checked ? index + 1 : 0)
            }
        }
    }

    // ---- Graphic bands ---------------------------------------------------------------------
    Item {
        id: sliderRow
        visible: panel.graphicBands > 0
        Layout.fillWidth: true
        Layout.preferredHeight: 170
        Layout.rightMargin: 26
        Repeater {
            model: panel.graphicBands
            ColumnLayout {
                id: bandColumn
                required property int index
                readonly property string key: "band" + (index + 1)
                x: index * sliderRow.width / panel.graphicBands
                width: sliderRow.width / panel.graphicBands
                height: sliderRow.height
                spacing: 2
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: panel.host.value(bandColumn.key).toFixed(1)
                    color: Style.accent
                    font.pixelSize: 9
                }
                Slider {
                    id: bandSlider
                    orientation: Qt.Vertical
                    Layout.fillHeight: true
                    Layout.alignment: Qt.AlignHCenter
                    from: -24; to: 24
                    value: panel.host.value(bandColumn.key)
                    onMoved: panel.host.set(bandColumn.key, Math.round(value * 10) / 10)
                    handle: Rectangle {
                        x: bandSlider.leftPadding + bandSlider.availableWidth / 2 - width / 2
                        y: bandSlider.topPadding + bandSlider.visualPosition * (bandSlider.availableHeight - height)
                        width: 14; height: 8; radius: 2
                        color: bandSlider.pressed ? "white" : "#cfcfcf"
                    }
                    background: Rectangle {
                        x: bandSlider.leftPadding + bandSlider.availableWidth / 2 - 1
                        y: bandSlider.topPadding
                        width: 2; height: bandSlider.availableHeight
                        color: "#3a3a3a"
                    }
                    TapHandler { onDoubleTapped: panel.host.set(bandColumn.key, 0) }
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: {
                        const p = panel.host.param(bandColumn.key)
                        return p ? p.label.replace(" kHz", "k").replace(" Hz", "") : ""
                    }
                    color: Style.textDim
                    font.pixelSize: 9
                }
            }
        }
    }

    // ---- Shared footer: master gain, range, FFT size ----------------------------------------
    RowLayout {
        spacing: 8
        Text { visible: !panel.fft && !panel.parametric; text: qsTr("Master Gain:"); color: Style.textDim; font.pixelSize: Style.body }
        HotNumber {
            visible: !panel.fft && !panel.parametric
            readonly property var def: panel.host.param("master")
            value: panel.host.value("master")
            from: def ? def.min : -30; to: def ? def.max : 30; decimals: 1; step: 0.1; suffix: " dB"
            onEdited: (v) => panel.host.set("master", v)
        }
        Text { visible: panel.graphicBands > 0; text: qsTr("Range:"); color: Style.textDim; font.pixelSize: Style.body }
        HotNumber {
            visible: panel.graphicBands > 0
            value: panel.host.value("range")
            from: 1; to: 96; decimals: 0; suffix: " dB"
            onEdited: (v) => panel.host.set("range", v)
        }
        // Graphic: whether the sliders are exact at their centers.
        PComboBox {
            objectName: "eqBandResponse"
            visible: panel.graphicBands > 0
            boxed: true
            model: [qsTr("Classic"), qsTr("Matched")]
            currentIndex: panel.host.value("accuracy")
            onActivated: (i) => panel.host.set("accuracy", i)
        }
        // Parametric: minimum phase (no latency) or linear phase.
        PComboBox {
            objectName: "eqPhase"
            visible: panel.type === "parametricEq"
            boxed: true
            model: [qsTr("Minimum Phase"), qsTr("Linear Phase")]
            currentIndex: panel.host.value("phase")
            onActivated: (i) => panel.host.set("phase", i)
        }
        Text { visible: panel.parametric; text: qsTr("Listen:"); color: Style.textDim; font.pixelSize: Style.body }
        PComboBox {
            objectName: "eqListen"
            visible: panel.parametric
            boxed: true
            readonly property var def: panel.host ? panel.host.param("listen") : null
            model: def ? def.choices : []
            currentIndex: panel.host ? panel.host.value("listen") : 0
            onActivated: (i) => panel.host.set("listen", i)
        }
        PCheckBox {
            objectName: "eqAutoGain"
            visible: panel.parametric
            text: qsTr("Auto Gain")
            checked: panel.host && panel.host.value("autoGain") >= 0.5
            onToggled: panel.host.set("autoGain", checked ? 1 : 0)
        }
        Text { visible: panel.fft; text: qsTr("FFT Size:"); color: Style.textDim; font.pixelSize: Style.body }
        PComboBox {
            visible: panel.fft
            boxed: true
            model: ["1024", "2048", "4096", "8192"]
            currentIndex: panel.host.value("fftSize")
            onActivated: (i) => panel.host.set("fftSize", i)
        }
        Item { Layout.fillWidth: true }
        PButton {
            text: qsTr("Reset Curve")
            onClicked: {
                const params = panel.host.fx.params
                for (const p of params)
                    if (/^(gain|band|point)\d+$/.test(p.key) && p.max - p.min > 1)
                        panel.host.set(p.key, p.defaultValue)
            }
        }
    }
}
