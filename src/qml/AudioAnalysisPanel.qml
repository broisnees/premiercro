import QtQuick
import QtQuick.Layouts
import A1Edit

// Audio Analysis: the master mix as it plays, measured. A spectrum
// analyzer (log frequency, with a falling peak hold), a scrolling
// spectrogram and a phase scope (goniometer with a correlation bar); the
// buttons along the top choose which show, side by side.
Rectangle {
    id: panel
    objectName: "audioAnalysisPanel"
    color: "black"
    property var shown: ["spectrum", "spectrogram", "phase"]
    readonly property var kinds: [
        { id: "spectrum", name: qsTr("Spectrum") },
        { id: "spectrogram", name: qsTr("Spectrogram") },
        { id: "phase", name: qsTr("Phase Scope") }
    ]
    readonly property int bands: 96
    property var spectrum: []
    property var peaks: []
    property var points: []
    property real correlation: 0
    property real monoLoss: 0
    // Columns the spectrogram has drawn, for tests.
    property int columns: 0
    readonly property bool active: visible && width > 0
    onActiveChanged: audioTap.setWatchMix(active)
    Component.onDestruction: audioTap.setWatchMix(false)

    function toggle(id) {
        const next = shown.includes(id) ? shown.filter(k => k !== id) : kinds.map(k => k.id).filter(k => k === id || shown.includes(k))
        if (next.length > 0)
            shown = next
    }

    Timer {
        interval: 33
        repeat: true
        running: panel.active
        onTriggered: {
            const s = audioTap.mixSpectrum(panel.bands)
            const held = panel.peaks.length === s.length ? panel.peaks : s.map(() => -90)
            // Peaks hold, then fall about 20 dB a second.
            panel.peaks = s.map((v, i) => Math.max(v, held[i] - 0.66))
            panel.spectrum = s
            if (panel.shown.includes("phase")) {
                panel.points = audioTap.mixGoniometer(512)
                panel.correlation = audioTap.mixCorrelation()
                panel.monoLoss = audioTap.mixMonoLoss()
            }
            if (panel.shown.includes("spectrogram"))
                spectrogram.addColumn(s)
            if (panel.shown.includes("spectrum"))
                spectrumCanvas.requestPaint()
            if (panel.shown.includes("phase"))
                phaseCanvas.requestPaint()
        }
    }

    // dB to 0..1 over -90..0.
    function level(db) { return Math.max(0, Math.min(1, (db + 90) / 90)) }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Row {
            Layout.fillWidth: true
            Layout.preferredHeight: 24
            leftPadding: 6
            spacing: 4
            Repeater {
                model: panel.kinds
                Rectangle {
                    required property var modelData
                    objectName: "analysis_" + modelData.id
                    y: 3
                    height: 18
                    width: label.implicitWidth + 14
                    radius: 3
                    readonly property bool on: panel.shown.includes(modelData.id)
                    color: on ? Style.gray(0.28) : "transparent"
                    border.color: Style.gray(0.3)
                    Text {
                        id: label
                        anchors.centerIn: parent
                        text: parent.modelData.name
                        color: parent.on ? Style.text : Style.textDim
                        font.pixelSize: Style.small
                    }
                    TapHandler { onTapped: panel.toggle(parent.modelData.id) }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 2

            // Spectrum: bars per band, peak ticks above them.
            Canvas {
                id: spectrumCanvas
                objectName: "analysisSpectrum"
                visible: panel.shown.includes("spectrum")
                Layout.fillWidth: true
                Layout.fillHeight: true
                renderStrategy: Canvas.Cooperative
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.fillStyle = "#0b0b0b"
                    ctx.fillRect(0, 0, width, height)
                    const top = 4, bottom = height - 16, h = bottom - top
                    ctx.strokeStyle = "#262626"
                    ctx.fillStyle = "#777"
                    ctx.font = "9px sans-serif"
                    for (let db = 0; db >= -84; db -= 12) {
                        const y = top + h * (1 - panel.level(db))
                        ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                        ctx.fillText(String(db), 2, y - 2)
                    }
                    for (const hz of [50, 100, 200, 500, 1000, 2000, 5000, 10000]) {
                        const x = width * Math.log(hz / 20) / Math.log(1000)
                        ctx.beginPath(); ctx.moveTo(x, top); ctx.lineTo(x, bottom); ctx.stroke()
                        ctx.fillText(hz >= 1000 ? (hz / 1000) + "k" : String(hz), x + 2, height - 4)
                    }
                    const n = panel.spectrum.length
                    if (n === 0)
                        return
                    const w = width / n
                    for (let i = 0; i < n; ++i) {
                        const v = panel.level(panel.spectrum[i])
                        ctx.fillStyle = v > 0.93 ? "#e0483e" : v > 0.86 ? "#d6b62c" : "#3fb950"
                        ctx.fillRect(i * w + 0.5, bottom - h * v, Math.max(1, w - 1), h * v)
                        const p = panel.level(panel.peaks[i])
                        ctx.fillStyle = "#e6e6e6"
                        ctx.fillRect(i * w + 0.5, bottom - h * p - 1, Math.max(1, w - 1), 1.5)
                    }
                }
            }

            // Spectrogram: one column a tick, scrolling left, low notes at
            // the bottom; louder is brighter (black, blue, red, yellow, white).
            Item {
                id: spectrogram
                objectName: "analysisSpectrogram"
                visible: panel.shown.includes("spectrogram")
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                property var history: []
                function heat(v) {
                    const stops = [[0, 0, 0], [20, 30, 140], [200, 30, 60], [250, 200, 40], [255, 255, 255]]
                    const x = Math.max(0, Math.min(0.9999, v)) * (stops.length - 1), i = Math.floor(x), f = x - i
                    const a = stops[i], b = stops[i + 1]
                    return "rgb(" + Math.round(a[0] + (b[0] - a[0]) * f) + "," + Math.round(a[1] + (b[1] - a[1]) * f) + "," + Math.round(a[2] + (b[2] - a[2]) * f) + ")"
                }
                function addColumn(s) {
                    const keep = Math.max(1, Math.floor(width / 2))
                    history.push(s)
                    if (history.length > keep)
                        history.splice(0, history.length - keep)
                    panel.columns += 1
                    gram.requestPaint()
                }
                Canvas {
                    id: gram
                    anchors.fill: parent
                    renderStrategy: Canvas.Cooperative
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.fillStyle = "black"
                        ctx.fillRect(0, 0, width, height)
                        const cols = spectrogram.history
                        if (cols.length === 0)
                            return
                        const n = cols[0].length, rowH = height / n
                        const x0 = width - cols.length * 2
                        for (let c = 0; c < cols.length; ++c)
                            for (let i = 0; i < n; ++i) {
                                const v = panel.level(cols[c][i])
                                if (v < 0.25)
                                    continue
                                ctx.fillStyle = spectrogram.heat((v - 0.25) / 0.75)
                                ctx.fillRect(x0 + c * 2, height - (i + 1) * rowH, 2, Math.ceil(rowH))
                            }
                    }
                }
            }

            // Phase scope: mid up, side across; a correlation bar under it
            // from -1 (out of phase) to +1 (mono).
            Item {
                objectName: "analysisPhase"
                visible: panel.shown.includes("phase")
                Layout.fillHeight: true
                Layout.preferredWidth: Math.min(parent.height, 260)
                Canvas {
                    id: phaseCanvas
                    anchors { left: parent.left; right: parent.right; top: parent.top; bottom: corr.top; bottomMargin: 4 }
                    renderStrategy: Canvas.Cooperative
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.fillStyle = "#0b0b0b"
                        ctx.fillRect(0, 0, width, height)
                        const cx = width / 2, cy = height / 2, r = Math.min(width, height) / 2 - 4
                        ctx.strokeStyle = "#2c2c2c"
                        ctx.beginPath(); ctx.moveTo(cx - r, cy); ctx.lineTo(cx + r, cy); ctx.stroke()
                        ctx.beginPath(); ctx.moveTo(cx, cy - r); ctx.lineTo(cx, cy + r); ctx.stroke()
                        ctx.beginPath(); ctx.moveTo(cx - r * 0.707, cy - r * 0.707); ctx.lineTo(cx + r * 0.707, cy + r * 0.707); ctx.stroke()
                        ctx.beginPath(); ctx.moveTo(cx + r * 0.707, cy - r * 0.707); ctx.lineTo(cx - r * 0.707, cy + r * 0.707); ctx.stroke()
                        ctx.fillStyle = "#777"
                        ctx.font = "9px sans-serif"
                        ctx.fillText("L", cx - r * 0.707 - 8, cy - r * 0.707)
                        ctx.fillText("R", cx + r * 0.707 + 2, cy - r * 0.707)
                        ctx.fillText("M", cx + 3, 10)
                        ctx.fillStyle = "rgba(90, 220, 140, 0.55)"
                        const pts = panel.points
                        for (let i = 0; i + 1 < pts.length; i += 2)
                            ctx.fillRect(cx + Math.max(-1, Math.min(1, pts[i])) * r, cy - Math.max(-1, Math.min(1, pts[i + 1])) * r, 1.5, 1.5)
                    }
                }
                Item {
                    id: corr
                    objectName: "analysisCorrelation"
                    anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 4 }
                    height: 22
                    Rectangle { id: corrTrack; width: parent.width; height: 8; radius: 2; color: Style.gray(0.1); border.color: Style.gray(0.3) }
                    Rectangle {
                        y: 1
                        height: 6
                        x: Math.min(corrTrack.width / 2, corrTrack.width / 2 * (1 + panel.correlation))
                        width: Math.abs(corrTrack.width / 2 * panel.correlation)
                        color: panel.correlation < 0 ? "#e0483e" : "#3fb950"
                    }
                    Text { y: 10; text: "-1"; color: Style.textDim; font.pixelSize: Style.small - 1 }
                    Text { y: 10; anchors.horizontalCenter: parent.horizontalCenter; text: panel.correlation.toFixed(2) + (panel.monoLoss > 0.05 ? "  " + qsTr("mono −%1 dB").arg(panel.monoLoss.toFixed(1)) : ""); color: Style.text; font.pixelSize: Style.small - 1 }
                    Text { y: 10; anchors.right: parent.right; text: "+1"; color: Style.textDim; font.pixelSize: Style.small - 1 }
                }
            }
        }
    }
}
