import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window

// Premiere's Track Fx Editor: one effect in one insert slot, in its own
// window. DeNoise and the Multiband Compressor get their full panels over a
// live spectrum of the track; every other effect gets its controls in rows.
Window {
    id: editor
    property int track: -1
    property int slot: 0
    property var fx: null
    readonly property string type: fx ? fx.type : ""
    readonly property string trackName: { const t = timeline.tracks.find(t => t.index === track); return t ? t.name : "" }
    property var spectrum: []
    property var inputLevels: [-90, -90]
    property var outputLevels: [-90, -90]
    property var reduction: [0, 0, 0, 0]

    title: fx ? qsTr("Track Fx Editor - %1: %2, Slot %3").arg(fx.name).arg(trackName).arg(slot + 1) : qsTr("Track Fx Editor")
    flags: Qt.Tool
    color: Style.panel
    width: type === "multiband" ? 560 : type === "denoise" ? 640 : 460
    height: type === "multiband" ? 620 : type === "denoise" ? 400 : Math.min(560, 120 + (fx ? fx.params.length : 0) * 30)

    function show(trackIndex, slotIndex) {
        track = trackIndex
        slot = slotIndex
        refresh()
        audioTap.track = trackIndex
        visible = true
        raise()
        requestActivate()
    }
    function refresh() {
        const list = timeline.trackEffects(track)
        fx = list[slot] || null
        if (!fx && visible)
            close()
    }
    function value(key) {
        const p = fx ? fx.params.find(p => p.key === key) : null
        return p ? p.value : 0
    }
    function param(key) { return fx ? fx.params.find(p => p.key === key) : null }
    function set(key, v) { timeline.setTrackEffectParam(track, slot, key, v) }
    onClosing: audioTap.track = -1
    Connections { target: timeline; function onChanged() { if (editor.visible) editor.refresh() } }
    Timer {
        interval: 66
        repeat: true
        running: editor.visible
        onTriggered: {
            const input = editor.type === "multiband" && editor.value("spectrumInput") >= 0.5
            editor.spectrum = audioTap.spectrum(input, 120)
            editor.inputLevels = audioTap.levels(true)
            editor.outputLevels = audioTap.levels(false)
            editor.reduction = audioTap.reduction()
        }
    }

    // ---- Presets: the effect's own, then (Default) resets everything ------------------
    readonly property var presets: ({
        denoise: [{ name: qsTr("Light Noise Reduction"), values: { amount: 20, focus: 0 } },
                  { name: qsTr("Heavy Noise Reduction"), values: { amount: 80, focus: 0 } },
                  { name: qsTr("Hiss Reduction"), values: { amount: 60, focus: 4 } },
                  { name: qsTr("Rumble Reduction"), values: { amount: 60, focus: 1 } }],
        multiband: [{ name: qsTr("Broadcast"), values: { low: 137, mid: 1147, high: 6910,
                        thresh1: -20.2, gain1: 1, ratio1: 3, thresh2: -17.6, gain2: 0, ratio2: 2,
                        thresh3: -24.8, gain3: 1, ratio3: 2, thresh4: -25, gain4: 3, ratio4: 3,
                        attack1: 1, attack2: 1, attack3: 1, attack4: 1, release1: 100, release2: 100, release3: 100, release4: 100,
                        limitThresh: -10, margin: -0.1, limitAttack: 4, limitRelease: 500, brickwall: 1 } },
                    { name: qsTr("Voice Clarity"), values: { low: 180, mid: 2500, high: 7000,
                        thresh1: -30, ratio1: 4, gain1: -3, thresh2: -22, ratio2: 2.5, gain2: 2, thresh3: -24, ratio3: 2, gain3: 3, thresh4: -28, ratio4: 3, gain4: 0 } },
                    { name: qsTr("Tighten Low End"), values: { low: 120, thresh1: -28, ratio1: 6, gain1: 2, attack1: 10, release1: 150 } },
                    { name: qsTr("Tame Highs"), values: { high: 6000, thresh4: -32, ratio4: 5, gain4: -2 } }],
        reverb: [{ name: qsTr("Small Room"), values: { roomSize: 25, damping: 60, mix: 18 } },
                 { name: qsTr("Large Hall"), values: { roomSize: 90, damping: 30, mix: 30 } },
                 { name: qsTr("Plate"), values: { roomSize: 60, damping: 10, width: 100, mix: 25 } }],
        chorus: [{ name: qsTr("Classic Chorus"), values: { mode: 0, rate: 0.8, depth: 50, feedback: 10, mix: 50 } },
                 { name: qsTr("Jet Flanger"), values: { mode: 1, rate: 0.2, depth: 80, feedback: 70, mix: 50 } }],
        compressor: [{ name: qsTr("Voice Leveler"), values: { threshold: -24, ratio: 4, attack: 5, release: 120, makeup: 6 } }]
    })
    function applyPreset(values) {
        for (const p of fx.params)
            set(p.key, values === null ? p.defaultValue : (values[p.key] !== undefined ? values[p.key] : p.value))
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            spacing: 8
            IconButton {
                icon: "power"
                checked: editor.fx ? editor.fx.enabled : false
                tip: qsTr("Turn the effect on or off")
                onClicked: timeline.setTrackEffectEnabled(editor.track, editor.slot, !editor.fx.enabled)
            }
            Text { text: qsTr("Presets:"); color: Style.textDim; font.pixelSize: Style.body }
            PComboBox {
                Layout.fillWidth: true
                boxed: true
                readonly property var list: [{ name: qsTr("(Default)"), values: null }].concat(editor.presets[editor.type] || [])
                model: list.map(p => p.name)
                onActivated: (index) => editor.applyPreset(list[index].values)
            }
        }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 10
            Layout.rightMargin: 10
            sourceComponent: editor.type === "denoise" ? denoisePanel : editor.type === "multiband" ? multibandPanel : genericPanel
        }
        Text {
            Layout.margins: 8
            text: qsTr("In: L, R | Out: L, R")
            color: Style.textFaint
            font.pixelSize: Style.small
        }
    }

    // ---- Spectrum ----------------------------------------------------------------------
    // A live spectrum on a log frequency axis (20 Hz to 20 kHz) and a dB axis
    // (0 to -80), filled per band when `colors` are given.
    component Spectrum: Item {
        id: graph
        property var levels: editor.spectrum
        property var crossovers: []   // Hz
        property var colors: []       // one per band (crossovers.length + 1)
        property color fill: "#3d8a5b"
        signal crossoverMoved(int index, real hz)
        function xOf(hz) { return width * Math.log(hz / 20) / Math.log(1000) }
        function hzAt(x) { return 20 * Math.pow(1000, Math.max(0, Math.min(1, x / width))) }
        function yOf(dbValue) { return height * Math.max(0, Math.min(1, -dbValue / 80)) }
        onLevelsChanged: canvas.requestPaint()
        onWidthChanged: canvas.requestPaint()
        Rectangle { anchors.fill: parent; color: "#141414"; border.color: Style.line }
        Canvas {
            id: canvas
            anchors.fill: parent
            renderStrategy: Canvas.Cooperative
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.strokeStyle = "#262626"
                ctx.lineWidth = 1
                for (const hz of [30, 40, 60, 100, 200, 300, 500, 1000, 2000, 3000, 4000, 6000, 10000, 20000]) {
                    const x = Math.round(graph.xOf(hz)) + 0.5
                    ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                }
                for (let d = -10; d > -80; d -= 10) {
                    const y = Math.round(graph.yOf(d)) + 0.5
                    ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                }
                const levels = graph.levels
                if (!levels || levels.length < 2)
                    return
                const bands = Math.max(1, graph.colors.length)
                for (let b = 0; b < bands; ++b) {
                    const lo = b === 0 ? 20 : graph.crossovers[b - 1], hi = b === bands - 1 ? 20000 : graph.crossovers[b]
                    ctx.fillStyle = graph.colors.length ? graph.colors[b] : graph.fill
                    ctx.globalAlpha = 0.75
                    ctx.beginPath()
                    ctx.moveTo(graph.xOf(lo), height)
                    for (let i = 0; i < levels.length; ++i) {
                        const hz = 20 * Math.pow(1000, (i + 0.5) / levels.length)
                        if (hz < lo || hz > hi)
                            continue
                        ctx.lineTo(graph.xOf(hz), graph.yOf(levels[i]))
                    }
                    ctx.lineTo(graph.xOf(hi), height)
                    ctx.closePath()
                    ctx.fill()
                }
                ctx.globalAlpha = 1
            }
        }
        Repeater {
            model: graph.crossovers.length
            Rectangle {
                required property int index
                x: graph.xOf(graph.crossovers[index]) - 1
                width: 2
                height: graph.height
                color: crossMouse.containsMouse || crossMouse.pressed ? "white" : "#b0b0b0"
                MouseArea {
                    id: crossMouse
                    x: -4
                    width: 10
                    height: parent.height
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SizeHorCursor
                    onPositionChanged: (e) => { if (pressed) graph.crossoverMoved(index, Math.round(graph.hzAt(mapToItem(graph, e.x, 0).x))) }
                }
            }
        }
        // Axis labels: Hz under, dB on the right.
        Repeater {
            model: [["Hz", 20], ["30", 30], ["40", 40], ["60", 60], ["100", 100], ["200", 200], ["300", 300], ["500", 500], ["1k", 1000],
                    ["2k", 2000], ["3k", 3000], ["4k", 4000], ["6k", 6000], ["10k", 10000], ["20k", 20000]]
            Text {
                required property var modelData
                x: Math.max(0, graph.xOf(modelData[1]) - width / 2)
                y: graph.height + 2
                text: modelData[0]
                color: Style.textFaint
                font.pixelSize: 9
            }
        }
        Repeater {
            model: graph.height > 180 ? [0, -10, -20, -30, -40, -50, -60, -70, -80] : [0, -20, -40, -60, -80]
            Text {
                required property real modelData
                x: graph.width + 4
                y: graph.yOf(modelData) - 6
                text: modelData === 0 ? "dB" : modelData
                color: Style.textFaint
                font.pixelSize: 9
            }
        }
    }

    // A small vertical meter (dB, 0 to -60).
    component DbMeter: Rectangle {
        id: dbMeter
        property real level: -90
        width: 6
        color: "#0b0b0b"
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: parent.height * Math.max(0, Math.min(1, 1 + dbMeter.level / 60))
            gradient: Gradient {
                GradientStop { position: 0.0; color: "#e8c341" }
                GradientStop { position: 0.25; color: "#4cbf5c" }
                GradientStop { position: 1.0; color: "#2d8a3f" }
            }
        }
    }

    // A gain fader with a meter beside it, as the editors' Output Gain.
    component GainFader: ColumnLayout {
        id: gainFader
        property string key
        property real from: -18
        property real to: 18
        property var levels: [-90, -90]
        spacing: 4
        RowLayout {
            Layout.fillHeight: true
            spacing: 6
            Slider {
                id: gainSlider
                orientation: Qt.Vertical
                Layout.fillHeight: true
                from: gainFader.from
                to: gainFader.to
                value: editor.value(gainFader.key)
                onMoved: editor.set(gainFader.key, Math.round(value * 10) / 10)
                handle: Rectangle {
                    x: gainSlider.leftPadding + gainSlider.availableWidth / 2 - width / 2
                    y: gainSlider.topPadding + gainSlider.visualPosition * (gainSlider.availableHeight - height)
                    width: 12; height: 12; radius: 6
                    color: gainSlider.pressed ? "white" : "#cfcfcf"
                }
                background: Rectangle {
                    x: gainSlider.leftPadding + gainSlider.availableWidth / 2 - 1
                    width: 2
                    height: gainSlider.availableHeight
                    y: gainSlider.topPadding
                    color: "#3a3a3a"
                }
                TapHandler { onDoubleTapped: editor.set(gainFader.key, 0) }
            }
            DbMeter { Layout.fillHeight: true; level: gainFader.levels[0] }
            DbMeter { Layout.fillHeight: true; level: gainFader.levels[1] }
        }
        RowLayout {
            spacing: 4
            Text { text: qsTr("Gain:"); color: Style.textDim; font.pixelSize: Style.small }
            HotNumber {
                value: editor.value(gainFader.key)
                from: gainFader.from; to: gainFader.to; decimals: 1; step: 0.1; suffix: " dB"
                onEdited: (v) => editor.set(gainFader.key, v)
            }
        }
    }
