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
    property bool usePreviews: false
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
            sidecarCaptions: sidecarCaptions,
            usePreviews: hasVideo && usePreviews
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

        // ---- Video ----
        Heading { visible: dialog.hasVideo; text: qsTr("Video") }
        Label { visible: dialog.hasVideo; text: qsTr("Settings:") }
        PCheckBox {
            visible: dialog.hasVideo
            text: qsTr("Match Sequence Settings")
            checked: dialog.matchSequence
            onToggled: dialog.matchSequence = checked
        }
        Label { visible: dialog.hasVideo && !dialog.matchSequence; text: qsTr("Frame Size:") }
        RowLayout {
            visible: dialog.hasVideo && !dialog.matchSequence
            spacing: 6
            PComboBox {
                Layout.preferredWidth: 190
                boxed: true
                model: dialog.sizes.map(s => s.label)
                currentIndex: Math.max(0, dialog.sizes.findIndex(s => s.w === dialog.outWidth && s.h === dialog.outHeight))
                onActivated: (index) => {
                    if (index > 0) {
                        dialog.outWidth = dialog.sizes[index].w
                        dialog.outHeight = dialog.sizes[index].h
                    }
                }
            }
            PTextField {
                Layout.preferredWidth: 60
                text: dialog.outWidth
                validator: IntValidator { bottom: 16; top: 8192 }
                onEditingFinished: dialog.outWidth = parseInt(text) || dialog.outWidth
            }
            Label { text: "×"; dim: true }
            PTextField {
                Layout.preferredWidth: 60
                text: dialog.outHeight
                validator: IntValidator { bottom: 16; top: 8192 }
                onEditingFinished: dialog.outHeight = parseInt(text) || dialog.outHeight
            }
        }
        Label { visible: dialog.hasVideo && !dialog.matchSequence; text: qsTr("Frame Rate:") }
        PComboBox {
            visible: dialog.hasVideo && !dialog.matchSequence
            Layout.preferredWidth: 190
            boxed: true
            model: dialog.rates.map(r => r.label)
            currentIndex: dialog.rateIndex
            onActivated: (index) => dialog.rateIndex = index
        }
        Label { visible: dialog.hasVideo && dialog.preset.kind === "video"; text: qsTr("Quality:") }
        RowLayout {
            visible: dialog.hasVideo && dialog.preset.kind === "video"
            spacing: 6
            PComboBox {
                Layout.preferredWidth: 120
                boxed: true
                enabled: dialog.bitrateMbps <= 0
                readonly property var levels: ["draft", "good", "high", "best"]
                model: [qsTr("Draft"), qsTr("Good"), qsTr("High"), qsTr("Best")]
                currentIndex: levels.indexOf(dialog.quality)
                onActivated: (index) => dialog.quality = levels[index]
            }
            Label { text: qsTr("or target"); dim: true }
            PTextField {
                Layout.preferredWidth: 54
                text: dialog.bitrateMbps > 0 ? dialog.bitrateMbps : ""
                placeholderText: qsTr("auto")
                validator: DoubleValidator { bottom: 0; top: 500 }
                onEditingFinished: dialog.bitrateMbps = Math.max(0, parseFloat(text) || 0)
            }
            Label { text: qsTr("Mbps"); dim: true }
        }

        // ---- Audio ----
        Heading { visible: dialog.preset.kind !== "image" && dialog.presetId !== "gif"; text: qsTr("Audio") }
        Label { visible: dialog.preset.kind !== "image" && dialog.presetId !== "gif" && dialog.presetId !== "wav" && dialog.preset.extension !== "mov"; text: qsTr("Bitrate:") }
        PComboBox {
            visible: dialog.preset.kind !== "image" && dialog.presetId !== "gif" && dialog.presetId !== "wav" && dialog.preset.extension !== "mov"
            Layout.preferredWidth: 120
            boxed: true
            readonly property var values: [128, 192, 256, 320]
            model: values.map(v => qsTr("%1 kbps").arg(v))
            currentIndex: Math.max(0, values.indexOf(dialog.audioKbps))
            onActivated: (index) => dialog.audioKbps = values[index]
        }
        Label { visible: dialog.preset.kind !== "image" && dialog.presetId !== "gif" && (dialog.presetId === "wav" || dialog.preset.extension === "mov"); text: qsTr("Format:") }
        Label {
            visible: dialog.preset.kind !== "image" && dialog.presetId !== "gif" && (dialog.presetId === "wav" || dialog.preset.extension === "mov")
            text: dialog.presetId === "wav" ? qsTr("Uncompressed, 24-bit, 48 kHz stereo") : qsTr("Uncompressed, 16-bit, 48 kHz stereo")
            dim: true
        }

        Label { visible: dialog.hasVideo; text: qsTr("Previews:") }
        PCheckBox {
            visible: dialog.hasVideo
            text: qsTr("Use Previews (rendered stretches export from their preview files)")
            checked: dialog.usePreviews
            onToggled: dialog.usePreviews = checked
        }

        Heading { visible: timeline.captions.length > 0; text: qsTr("Captions") }
        Label { visible: timeline.captions.length > 0; text: qsTr("Captions:") }
        ColumnLayout {
            visible: timeline.captions.length > 0
            spacing: 4
            PCheckBox { text: qsTr("Burn captions into the video"); checked: timeline.showCaptions; onToggled: timeline.showCaptions = checked }
            PCheckBox { text: qsTr("Create a sidecar file (.srt)"); checked: dialog.sidecarCaptions; onToggled: dialog.sidecarCaptions = checked }
        }

        Heading { text: qsTr("Summary") }
        Label { text: qsTr("Output:"); dim: true }
        Label {
            Layout.fillWidth: true
            text: {
                const s = exporter.summary(dialog.presetId, dialog.settings(), dialog.seconds)
                const base = dialog.matchSequence && dialog.hasVideo ? timeline.formatText : ""
                return [base, s].filter(x => x !== "").join("  ·  ") + "  ·  " + timeline.timecode(Math.round(dialog.seconds * timeline.fps))
            }
            wrapMode: Text.WordWrap
        }
        Label { text: qsTr("Render:") }
        PCheckBox { text: qsTr("Use GPU acceleration"); checked: prefs.graphicsExportGpu; onToggled: prefs.set("graphicsExportGpu", checked) }
    }

    component Label: Text {
        property bool dim: false
        color: dim ? Style.textDim : Style.text
        font.pixelSize: Style.body
        renderType: Text.NativeRendering
    }
    component Heading: Text {
        Layout.columnSpan: 2
        Layout.topMargin: 6
        color: Style.textDim
        font.pixelSize: Style.small
        font.weight: Font.DemiBold
        font.capitalization: Font.AllUppercase
        renderType: Text.NativeRendering
    }

    footerLeft: ColumnLayout {
        visible: exporter.running || exporter.status !== ""
        Layout.preferredWidth: 300
        spacing: 4
        Rectangle {
            Layout.fillWidth: true
            height: 4
            radius: 2
            color: "#3a3a3a"
            Rectangle { width: parent.width * exporter.progress; height: parent.height; radius: 2; color: Style.accent }
        }
        Text {
            Layout.fillWidth: true
            text: exporter.running ? qsTr("Rendering %1%").arg(Math.round(exporter.progress * 100)) : exporter.status
            color: exporter.running || exporter.status === qsTr("Done") ? Style.textDim : Style.danger
            font.pixelSize: Style.small
            elide: Text.ElideRight
            renderType: Text.NativeRendering
        }
    }
    buttons: [
        PButton { text: exporter.running ? qsTr("Cancel") : qsTr("Close"); onClicked: exporter.running ? exporter.cancel() : dialog.close() },
        PButton {
            text: qsTr("Export")
            primary: true
            enabled: !exporter.running && timeline.duration > 0 && dialog.outputPath !== "" && dialog.presetId !== ""
            onClicked: {
                if (prefs.fileExists(dialog.outputPath))
                    Ui.run("internal.confirmOverwrite")
                else
                    dialog.start()
            }
        }
    ]
}
