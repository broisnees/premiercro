import QtCore
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Export Settings: format, range, destination and where it renders.
PDialog {
    id: dialog
    title: qsTr("Export Settings")
    width: 600
    closePolicy: exporter.running ? Popup.NoAutoClose : Popup.CloseOnEscape
    property string outputPath
    property string presetId: prefs.graphicsDefaultPreset !== "" ? prefs.graphicsDefaultPreset : exporter.defaultPreset()
    property bool useInOut: false
    readonly property var preset: exporter.presets.find(p => p.id === presetId) || ({ kind: "video", extension: "mp4" })
    readonly property bool hasVideo: preset.kind !== "audio"

    // Video overrides; Match Sequence keeps the sequence's own size and rate.
    property bool matchSequence: true
    property int outWidth: timeline.frameWidth
    property int outHeight: timeline.frameHeight
    property int rateIndex: 0
    property string quality: "high"
    property real bitrateMbps: 0
    property int audioKbps: 320
    property bool sidecarCaptions: true
    readonly property var rates: [
        { label: qsTr("Sequence (%1 fps)").arg(Math.round(timeline.fps * 1000) / 1000), num: 0, den: 1 },
        { label: "23.976", num: 24000, den: 1001 }, { label: "24", num: 24, den: 1 }, { label: "25", num: 25, den: 1 },
        { label: "29.97", num: 30000, den: 1001 }, { label: "30", num: 30, den: 1 }, { label: "50", num: 50, den: 1 },
        { label: "59.94", num: 60000, den: 1001 }, { label: "60", num: 60, den: 1 }, { label: "15", num: 15, den: 1 },
        { label: "12", num: 12, den: 1 }
    ]
    readonly property var sizes: [
        { label: qsTr("Custom"), w: 0, h: 0 }, { label: "3840 × 2160 (4K UHD)", w: 3840, h: 2160 },
        { label: "2560 × 1440", w: 2560, h: 1440 }, { label: "1920 × 1080 (HD)", w: 1920, h: 1080 },
        { label: "1280 × 720", w: 1280, h: 720 }, { label: "1080 × 1920 (Vertical)", w: 1080, h: 1920 },
        { label: "1080 × 1080 (Square)", w: 1080, h: 1080 }, { label: "854 × 480", w: 854, h: 480 }, { label: "640 × 360", w: 640, h: 360 }
    ]
    function settings() {
        const rate = rates[rateIndex]
        return {
            width: matchSequence || !hasVideo ? 0 : outWidth,
            height: matchSequence || !hasVideo ? 0 : outHeight,
            fpsNum: matchSequence ? 0 : rate.num,
            fpsDen: rate.den,
            quality: quality,
            videoKbps: Math.round(bitrateMbps * 1000),
            audioKbps: audioKbps,
            sidecarCaptions: sidecarCaptions
        }
    }
    readonly property real seconds: {
        const from = useInOut && timeline.inPoint >= 0 ? timeline.inPoint : 0
        const to = useInOut && timeline.outPoint >= 0 ? timeline.outPoint : timeline.duration
        return Math.max(0, to - from) / Math.max(1, timeline.fps)
    }
    function start() { exporter.start(outputPath, presetId, useInOut, settings()) }

    function suggestedPath() {
        const folder = StandardPaths.writableLocation(StandardPaths.MoviesLocation).toString().replace("file://", "")
        return folder + "/" + timeline.activeName + "." + exporter.extensionFor(presetId)
    }
    function retarget() {
        outputPath = outputPath === "" ? suggestedPath() : outputPath.replace(/\.[^./]+$/, "") + "." + exporter.extensionFor(presetId)
    }
    onOpened: {
        useInOut = timeline.inPoint >= 0 || timeline.outPoint >= 0
        outputPath = ""
        outWidth = timeline.frameWidth
        outHeight = timeline.frameHeight
        retarget()
    }

    GridLayout {
        width: parent.width
        columns: 2
        columnSpacing: 12
        rowSpacing: 9
        enabled: !exporter.running

        Label { text: qsTr("Sequence:"); dim: true }
        Label { text: timeline.activeName + "  ·  " + timeline.formatText + "  ·  " + timeline.timecode(timeline.duration) }

        Label { text: qsTr("Format:") }
        PComboBox {
            Layout.fillWidth: true
            boxed: true
            readonly property var presets: exporter.presets
            model: presets.map(p => p.label)
            // Dividers between Video, Image Sequences and Audio Only.
            sections: presets.map((p, i) => i > 0 && p.group !== presets[i - 1].group ? i : -1).filter(i => i > 0)
            currentIndex: Math.max(0, presets.findIndex(p => p.id === dialog.presetId))
            onActivated: (index) => { dialog.presetId = presets[index].id; dialog.retarget() }
        }
        Label { text: qsTr("Range:") }
        PComboBox {
            Layout.fillWidth: true
            boxed: true
            model: [qsTr("Entire Sequence"), qsTr("Sequence In/Out")]
            currentIndex: dialog.useInOut ? 1 : 0
            enabled: timeline.inPoint >= 0 || timeline.outPoint >= 0
            onActivated: (index) => dialog.useInOut = index === 1
        }
        Label { text: dialog.preset.kind === "image" ? qsTr("Output Folder:") : qsTr("Output Name:") }
        RowLayout {
            Layout.fillWidth: true
            PTextField { Layout.fillWidth: true; text: dialog.outputPath; onEditingFinished: dialog.outputPath = text }
            PButton { text: qsTr("Browse"); onClicked: Ui.run("internal.browseExport") }
        }
