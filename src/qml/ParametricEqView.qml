import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Parametric Equalizer editor: the master Gain slider on the
// left, the response over the live spectrum with a handle per band (L,
// 1-5, H, and HP and LP when on), dB up the right and Hz along the bottom;
// under it the band table (Frequency, Gain or slope, Q / Width, and a
// button per band to switch it on) and the Constant, Ultra-Quiet and
// Range options.
ColumnLayout {
    id: view
    property var host
    spacing: 6

    readonly property var bands: [
        { label: "HP", hz: "hpFrequency", on: "hpOn", pass: true, slope: "hpSlope" },
        { label: "L", hz: "lowFrequency", db: "lowGain", q: "lowQ", on: "lowOn", shelf: "low" },
        { label: "1", hz: "frequency1", db: "gain1", q: "q1", on: "band1" },
        { label: "2", hz: "frequency2", db: "gain2", q: "q2", on: "band2" },
        { label: "3", hz: "frequency3", db: "gain3", q: "q3", on: "band3" },
        { label: "4", hz: "frequency4", db: "gain4", q: "q4", on: "band4" },
        { label: "5", hz: "frequency5", db: "gain5", q: "q5", on: "band5" },
        { label: "H", hz: "highFrequency", db: "highGain", q: "highQ", on: "highOn", shelf: "high" },
        { label: "LP", hz: "lpFrequency", on: "lpOn", pass: true, slope: "lpSlope" }]
    readonly property bool constantWidth: host && host.value("constantWidth") >= 0.5
    // Range: 30 dB shows -15..+15, 96 dB shows -48..+48.
    readonly property real dbSpan: host && host.value("range") >= 0.5 ? 48 : 15
    readonly property real loHz: 20
    readonly property real hiHz: 30000

    function on(band) { return host.value(band.on) >= 0.5 }
    // Width (Hz) for a band's Q at its frequency, and back.
    function widthOf(band) { return host.value(band.hz) / Math.max(0.01, host.value(band.q)) }
    function setFrequency(band, hz) {
        hz = Math.round(Math.max(10, Math.min(20000, hz)))
        if (constantWidth && band.q && !band.shelf) {
            // Constant Width: the band keeps its width in Hz as it moves.
            const width = widthOf(band)
            const def = host.param(band.q)
            host.set(band.q, Math.round(Math.max(def.min, Math.min(def.max, hz / width)) * 100) / 100)
        }
        host.set(band.hz, hz)
    }

    readonly property var curveHz: { const list = []; for (let i = 0; i < 200; ++i) list.push(loHz * Math.pow(hiHz / loHz, i / 199)); return list }
    readonly property var curve: {
        if (!host || !host.fx)
            return []
        const values = {}
        for (const p of host.fx.params)
            values[p.key] = p.value
        values.master = 0   // the slider on the left shows it
        return audioTap.response("parametricEq", values, curveHz)
    }
    function curveAt(hz) {
        const c = curve
        if (!c.length)
            return 0
        const i = Math.round(Math.log(hz / loHz) / Math.log(hiHz / loHz) * 199)
        return c[Math.max(0, Math.min(199, i))]
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: 6

        // ---- Master gain ---------------------------------------------------------------
        ColumnLayout {
            Layout.fillHeight: true
            Layout.preferredWidth: 64
            Layout.maximumWidth: 64
            spacing: 2
            Text { Layout.alignment: Qt.AlignHCenter; text: qsTr("Gain"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
            Item {
                Layout.fillHeight: true
                Layout.fillWidth: true
                readonly property var def: view.host ? view.host.param("master") : null
                Repeater {
                    model: [30, 20, 10, 0, -10, -20, -30]
                    Text {
                        required property real modelData
                        x: 0
                        y: masterSlider.topPadding + (30 - modelData) / 60 * masterSlider.availableHeight - height / 2
                        width: 26
                        horizontalAlignment: Text.AlignRight
                        text: modelData
                        color: Style.textDim
                        font.family: Style.font
                        font.pixelSize: 10
                    }
                }
                Slider {
                    id: masterSlider
                    objectName: "eqMasterGain"
                    x: 30
                    width: 26
                    height: parent.height
                    orientation: Qt.Vertical
                    from: -30; to: 30
                    value: view.host ? view.host.value("master") : 0
                    onMoved: view.host.set("master", Math.round(value * 10) / 10)
                    handle: Rectangle {
                        x: masterSlider.leftPadding + masterSlider.availableWidth / 2 - width / 2
                        y: masterSlider.topPadding + masterSlider.visualPosition * (masterSlider.availableHeight - height)
                        width: 16; height: 16; radius: 8
                        color: "transparent"
                        border.width: 2
                        border.color: masterSlider.pressed ? "white" : "#cfcfcf"
                    }
                    background: Item {
                        Rectangle {
                            x: masterSlider.leftPadding + masterSlider.availableWidth / 2 - 1
                            y: masterSlider.topPadding
                            width: 2; height: masterSlider.availableHeight
                            color: "#6a6a6a"
                        }
                    }
                    TapHandler { onDoubleTapped: view.host.set("master", 0) }
                }
            }
            HotNumber {
                objectName: "eqMasterNumber"
                Layout.alignment: Qt.AlignHCenter
                value: view.host ? view.host.value("master") : 0
                from: -30; to: 30; step: 0.1; decimals: 0; suffix: " dB"
                onEdited: (v) => view.host.set("master", v)
            }
        }

        // ---- The graph ---------------------------------------------------------------
        Item {
            id: frame
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 200
            Rectangle { anchors.fill: parent; color: "transparent"; border.color: Style.line }
            Item {
                id: graph
                objectName: "eqGraph"
                x: 8; y: 20
                width: frame.width - 48
                height: frame.height - 46
                function xOf(hz) { return width * Math.log(Math.max(hz, view.loHz) / view.loHz) / Math.log(view.hiHz / view.loHz) }
                function hzAt(x) { return view.loHz * Math.pow(view.hiHz / view.loHz, Math.max(0, Math.min(1, x / width))) }
                function yOf(db) { return height * (view.dbSpan - Math.max(-view.dbSpan, Math.min(view.dbSpan, db))) / (2 * view.dbSpan) }
                function dbAt(y) { return view.dbSpan - Math.max(0, Math.min(1, y / height)) * 2 * view.dbSpan }
                Rectangle { anchors.fill: parent; color: "#000000" }
                Canvas {
                    id: eqCanvas
                    anchors.fill: parent
                    renderStrategy: Canvas.Cooperative
                    property var spectrum: view.host ? view.host.spectrum : []
                    property var curve: view.curve
                    property real span: view.dbSpan
                    onSpectrumChanged: requestPaint()
                    onCurveChanged: requestPaint()
                    onSpanChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.lineWidth = 1
                        const minor = [30, 40, 50, 60, 70, 80, 90, 200, 300, 400, 500, 600, 700, 800, 900, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 20000]
                        ctx.strokeStyle = "#262626"
                        for (const hz of minor) {
                            const x = Math.round(graph.xOf(hz)) + 0.5
                            ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                        }
                        ctx.strokeStyle = "#3c3c3c"
                        for (const hz of [100, 1000, 10000]) {
                            const x = Math.round(graph.xOf(hz)) + 0.5
                            ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                        }
                        const step = span > 20 ? 6 : 1
                        for (let d = -Math.floor(span / step) * step; d <= span; d += step) {
                            const y = Math.round(graph.yOf(d)) + 0.5
                            ctx.strokeStyle = d === 0 ? "#3c3c3c" : "#1e1e1e"
                            ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                        }
                        // The live spectrum (0 to -90 dB over the height), 20 Hz to 20 kHz.
                        const s = spectrum
                        if (s && s.length > 1) {
                            ctx.fillStyle = "#1d4a78"
                            ctx.strokeStyle = "#3d7fc0"
                            ctx.beginPath()
                            const x0 = graph.xOf(20), x1 = graph.xOf(20000)
                            ctx.moveTo(x0, height)
                            for (let i = 0; i < s.length; ++i)
                                ctx.lineTo(x0 + (x1 - x0) * (i + 0.5) / s.length, height * Math.min(1, Math.max(0, -s[i] / 90)))
                            ctx.lineTo(x1, height)
                            ctx.closePath()
                            ctx.fill()
                        }
                        const c = curve
                        if (c && c.length > 1) {
                            ctx.strokeStyle = "#4a6cf0"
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
                    model: view.bands
                    Item {
                        id: handle
                        required property var modelData
                        required property int index
                        objectName: "eqHandle_" + modelData.label
                        readonly property bool on: view.host ? view.on(modelData) : false
                        readonly property real hz: view.host ? view.host.value(modelData.hz) : 1000
                        readonly property real db: modelData.pass ? view.curveAt(hz) : (view.host ? view.host.value(modelData.db) : 0)
                        // HP and LP show only when on, as in Premiere.
                        visible: !modelData.pass || on
                        x: graph.xOf(hz) - 5
                        y: graph.yOf(db) - 5
                        width: 10; height: 10
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: 1
                            color: !handle.on ? "#777" : handleMouse.pressed ? "#5b78f0" : "white"
                        }
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            y: -height - 18
                            text: handle.modelData.label
                            color: handle.on ? "white" : "#888"
                            font.family: Style.font
                            font.pixelSize: Style.body
                            font.bold: true
                        }
                        MouseArea {
                            id: handleMouse
                            anchors.fill: parent
                            anchors.margins: -5
                            hoverEnabled: true
                            preventStealing: true
                            cursorShape: Qt.SizeAllCursor
                            onPositionChanged: (e) => {
                                if (!pressed)
                                    return
                                const p = mapToItem(graph, e.x, e.y)
                                view.setFrequency(handle.modelData, graph.hzAt(p.x))
                                if (handle.modelData.db)
                                    view.host.set(handle.modelData.db, Math.round(graph.dbAt(p.y) * 10) / 10)
                            }
                            onDoubleClicked: view.host.set(handle.modelData.on, handle.on ? 0 : 1)
                            // The wheel sets the band's Q (narrower up).
                            onWheel: (w) => {
                                if (!handle.modelData.q)
                                    return
                                const q = view.host.value(handle.modelData.q) * Math.pow(1.1, w.angleDelta.y / 120)
                                const def = view.host.param(handle.modelData.q)
                                view.host.set(handle.modelData.q, Math.round(Math.max(def.min, Math.min(def.max, q)) * 100) / 100)
                            }
                        }
                        PTip {
                            visible: handleMouse.containsMouse
                            text: handle.modelData.label + ": " + Math.round(handle.hz) + " Hz" + (handle.modelData.db ? ", " + handle.db.toFixed(1) + " dB" : "")
                        }
                    }
                }
            }
            // dB up the right.
            Repeater {
                model: view.dbSpan > 20 ? [48, 36, 24, 12, 0, -12, -24, -36, -48] : [15, 10, 5, 0, -5, -10, -15]
                Item {
                    required property real modelData
                    x: graph.x + graph.width
                    y: graph.y + graph.yOf(modelData)
                    Rectangle { width: 6; height: 1; color: Style.textDim }
                    Text { x: 9; y: -height / 2; text: modelData; color: Style.textDim; font.family: Style.font; font.pixelSize: 10 }
                }
            }
            Text { x: graph.x + graph.width + 9; y: 1; text: "dB"; color: Style.textDim; font.family: Style.font; font.pixelSize: 10 }
            // Hz along the bottom.
            Repeater {
                model: [["Hz", 20], ["30", 30], ["40", 40], ["50", 50], ["60", 60], ["80", 80], ["100", 100], ["200", 200], ["300", 300], ["400", 400],
                        ["500", 500], ["800", 800], ["1k", 1000], ["2k", 2000], ["3k", 3000], ["4k", 4000], ["5k", 5000], ["7k", 7000],
                        ["10k", 10000], ["20k", 20000], ["30k", 30000]]
                Item {
                    required property var modelData
                    readonly property bool major: [100, 1000, 10000].includes(modelData[1])
                    x: graph.x + graph.xOf(modelData[1])
                    y: graph.y + graph.height
                    Rectangle { width: 1; height: major ? 7 : 4; color: Style.textDim }
                    Text {
                        x: -width / 2; y: 8
                        text: modelData[0]
                        color: major ? Style.text : Style.textDim
                        font.family: Style.font
                        font.pixelSize: 10
                        font.bold: major
                    }
                }
            }
        }
    }

    // ---- Band table --------------------------------------------------------------------
    GridLayout {
        id: table
        objectName: "eqBandTable"
        Layout.fillWidth: true
        columns: 10
        rowSpacing: 4
        columnSpacing: 6
        // HP and LP are wider, for their slope menus.
        readonly property real passCell: 104
        readonly property real cell: Math.max(52, (width - 90 - 2 * passCell - 9 * columnSpacing) / 7)

        // Frequency
        Text { Layout.preferredWidth: 90; text: qsTr("Frequency"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
        Repeater {
            model: view.bands
            Item {
                required property var modelData
                Layout.preferredWidth: modelData.pass ? table.passCell : table.cell
                implicitHeight: 22
                HotNumber {
                    objectName: "eqFreq_" + modelData.label
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    enabled: view.host ? view.on(modelData) : false
                    value: view.host ? view.host.value(modelData.hz) : 0
                    from: 10; to: 20000; decimals: 0; suffix: " Hz"
                    onEdited: (v) => view.setFrequency(modelData, v)
                }
            }
        }
        // Gain (or the pass's slope)
        Text { Layout.preferredWidth: 90; text: qsTr("Gain"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
        Repeater {
            model: view.bands
            Item {
                required property var modelData
                Layout.preferredWidth: modelData.pass ? table.passCell : table.cell
                implicitHeight: 26
                HotNumber {
                    visible: !!modelData.db
                    objectName: "eqGain_" + modelData.label
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    enabled: view.host ? view.on(modelData) : false
                    value: modelData.db && view.host ? view.host.value(modelData.db) : 0
                    from: -30; to: 30; decimals: 1; step: 0.1; suffix: " dB"
                    onEdited: (v) => view.host.set(modelData.db, v)
                }
                PComboBox {
                    visible: !!modelData.slope
                    objectName: "eqSlope_" + modelData.label
                    anchors.centerIn: parent
                    width: parent.width
                    enabled: view.host ? view.on(modelData) : false
                    model: ["6dB/Oct", "12dB/Oct", "18dB/Oct", "24dB/Oct", "36dB/Oct", "48dB/Oct"]
                    currentIndex: modelData.slope && view.host ? view.host.value(modelData.slope) : 0
                    onActivated: (i) => view.host.set(modelData.slope, i)
                }
            }
        }
        // Q / Width (a shelf shows its shape)
        Text { Layout.preferredWidth: 90; text: qsTr("Q / Width"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
        Repeater {
            model: view.bands
            Item {
                required property var modelData
                Layout.preferredWidth: modelData.pass ? table.passCell : table.cell
                implicitHeight: 22
                HotNumber {
                    visible: !!modelData.q && !modelData.shelf
                    objectName: "eqQ_" + modelData.label
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    enabled: view.host ? view.on(modelData) : false
                    // Constant Width: the band's width in Hz.
                    value: !modelData.q || !view.host ? 0 : view.constantWidth ? view.widthOf(modelData) : view.host.value(modelData.q)
                    from: view.constantWidth ? 1 : 0.1
                    to: view.constantWidth ? 20000 : 100
                    decimals: view.constantWidth ? 0 : 2
                    step: view.constantWidth ? 1 : 0.05
                    suffix: view.constantWidth ? " Hz" : ""
                    onEdited: (v) => {
                        const def = view.host.param(modelData.q)
                        const q = view.constantWidth ? view.host.value(modelData.hz) / Math.max(1, v) : v
                        view.host.set(modelData.q, Math.round(Math.max(def.min, Math.min(def.max, q)) * 100) / 100)
                    }
                }
                // The shelf's shape, as Premiere draws it in the Q / Width row.
                Canvas {
                    visible: !!modelData.shelf
                    anchors.centerIn: parent
                    width: 26; height: 12
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.strokeStyle = "#d0d0d0"
                        ctx.lineWidth = 2
                        ctx.beginPath()
                        if (modelData.shelf === "low") { ctx.moveTo(1, 3); ctx.bezierCurveTo(12, 3, 14, 10, 25, 10) }
                        else { ctx.moveTo(1, 10); ctx.bezierCurveTo(12, 10, 14, 3, 25, 3) }
                        ctx.stroke()
                    }
                }
            }
        }
        // Band: a button per band, lit when it is on.
        Text { Layout.preferredWidth: 90; text: qsTr("Band"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
        Repeater {
            model: view.bands
            Item {
                required property var modelData
                Layout.preferredWidth: modelData.pass ? table.passCell : table.cell
                implicitHeight: 30
                Rectangle {
                    id: bandButton
                    objectName: "eqBand_" + modelData.label
                    readonly property bool on: view.host ? view.on(modelData) : false
                    anchors.centerIn: parent
                    width: Math.min(parent.width, 58); height: 26
                    radius: 3
                    color: on ? (bandMouse.containsMouse ? "#5a5a5a" : "#474747") : (bandMouse.containsMouse ? "#2a2a2a" : "#161616")
                    border.color: on ? "#5f5f5f" : "#3a3a3a"
                    Text {
                        anchors.centerIn: parent
                        text: modelData.label
                        color: bandButton.on ? "white" : Style.textDim
                        font.family: Style.font
                        font.pixelSize: Style.body
                    }
                    MouseArea {
                        id: bandMouse
                        objectName: "eqBandMouse_" + modelData.label
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: view.host.set(modelData.on, bandButton.on ? 0 : 1)
                    }
                }
            }
        }
    }

    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Style.line }

    // ---- Constant, Ultra-Quiet, Range ------------------------------------------------------
    RowLayout {
        Layout.alignment: Qt.AlignHCenter
        spacing: 10
        Text { text: qsTr("Constant:"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
        PRadio {
            objectName: "eqConstantQ"
            text: qsTr("Q")
            checked: !view.constantWidth
            onToggled: if (checked) view.host.set("constantWidth", 0)
        }
        PRadio {
            objectName: "eqConstantWidth"
            text: qsTr("Width")
            checked: view.constantWidth
            onToggled: if (checked) view.host.set("constantWidth", 1)
        }
        Rectangle { width: 1; height: 18; color: Style.line }
        PCheckBox {
            objectName: "eqUltraQuiet"
            text: qsTr("Ultra-Quiet")
            checked: view.host && view.host.value("ultraQuiet") >= 0.5
            onToggled: view.host.set("ultraQuiet", checked ? 1 : 0)
        }
        Rectangle { width: 1; height: 18; color: Style.line }
        Text { text: qsTr("Range:"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
        PRadio {
            objectName: "eqRange30"
            text: qsTr("30 dB")
            checked: view.dbSpan < 20
            onToggled: if (checked) view.host.set("range", 0)
        }
        PRadio {
            objectName: "eqRange96"
            text: qsTr("96 dB")
            checked: view.dbSpan > 20
            onToggled: if (checked) view.host.set("range", 1)
        }
    }
}
