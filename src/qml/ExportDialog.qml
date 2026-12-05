import QtCore
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Export mode as a dialog: presets, format and destination on the left, the
// collapsible Video, Audio, Multiplexer, Captions, Effects, Metadata and
// General sections in the middle, and the preview with Range, Scaling, Crop
// and the size estimate on the right. Send to Media Encoder queues it.
PDialog {
    id: dialog
    title: qsTr("Export Settings")
    width: Math.min(1060, (transientParent ? transientParent.width : 1200) - 60)
    bodyHeight: Math.min(640, (transientParent ? transientParent.height : 800) - 170)
    closePolicy: exporter.running ? Popup.NoAutoClose : Popup.CloseOnEscape
    property string outputPath
    property string presetId: prefs.graphicsDefaultPreset !== "" ? prefs.graphicsDefaultPreset : exporter.defaultPreset()
    property bool useInOut: false
    readonly property var preset: exporter.presets.find(p => p.id === presetId) || ({ kind: "video", extension: "mp4" })
    readonly property bool hasVideo: preset.kind !== "audio"
    readonly property bool hasAudio: preset.kind !== "image" && presetId !== "gif"
    readonly property var caps: exporter.capabilities(presetId)

    // Video overrides; Match Sequence keeps the sequence's own size and rate.
    property bool matchSequence: true
    property int outWidth: timeline.frameWidth
    property int outHeight: timeline.frameHeight
    property int rateIndex: 0
    property string quality: "high"
    property real bitrateMbps: 0
    property int audioKbps: 320
    property bool sidecarCaptions: true
    // Everything else, by Export Settings key (see Exporter::Settings).
    property var opts: exporter.defaultSettings()
    function set(key, value) {
        const next = Object.assign({}, opts)
        next[key] = value
        opts = next
        if (key.startsWith("ftp"))
            rememberFtp()
    }
    // Source range: the whole sequence, In to Out, the work area bar's
    // stretch, or a custom one.
    property string rangeMode: "entire"
    property int customIn: 0
    property int customOut: 0
    property int previewFrame: 0
    property string previewUrl: ""
    property string presetName: ""
    // General > Import into project brings the finished file in.
    Connections {
        target: exporter
        function onImportRequested(path) { mediaPool.importFiles([path], Ui.projectBin) }
    }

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
    readonly property var aspects: [
        { label: qsTr("Sequence"), value: 0 }, { label: qsTr("Square Pixels (1.0)"), value: 1 },
        { label: qsTr("D1/DV NTSC (0.9091)"), value: 10 / 11 }, { label: qsTr("D1/DV NTSC Widescreen 16:9 (1.2121)"), value: 40 / 33 },
        { label: qsTr("D1/DV PAL (1.0940)"), value: 59 / 54 }, { label: qsTr("D1/DV PAL Widescreen 16:9 (1.4587)"), value: 118 / 81 },
        { label: qsTr("HD Anamorphic 1080 (1.333)"), value: 4 / 3 }, { label: qsTr("DVCPRO HD (1.5)"), value: 1.5 },
        { label: qsTr("Anamorphic 2:1 (2.0)"), value: 2 }
    ]
    readonly property var positions: [
        { label: qsTr("Top Left"), value: "topLeft" }, { label: qsTr("Top Center"), value: "top" }, { label: qsTr("Top Right"), value: "topRight" },
        { label: qsTr("Center Left"), value: "left" }, { label: qsTr("Center"), value: "center" }, { label: qsTr("Center Right"), value: "right" },
        { label: qsTr("Bottom Left"), value: "bottomLeft" }, { label: qsTr("Bottom Center"), value: "bottom" }, { label: qsTr("Bottom Right"), value: "bottomRight" }
    ]
    readonly property var audioCodecNames: ({ aac: "AAC", ac3: qsTr("Dolby Digital (AC-3)"), libmp3lame: "MP3", mp2: qsTr("MPEG (MP2)"),
                                              pcm_s16le: qsTr("Uncompressed 16-bit"), pcm_s24le: qsTr("Uncompressed 24-bit"),
                                              pcm_bluray: qsTr("Uncompressed (Blu-ray)"), pcm_dvd: qsTr("Uncompressed (DVD)"),
                                              libopus: "Opus", wmav2: qsTr("Windows Media Audio"), pcm_s24be: qsTr("Uncompressed 24-bit"),
                                              aac_m4a: "AAC" })

    // Destinations > FTP: its fields come back next time, all but the
    // password, which lasts only while the app runs.
    property string ftpPassword: ""
    readonly property var ftpKeys: ["ftp", "ftpServer", "ftpPort", "ftpDirectory", "ftpUser", "ftpRetries", "ftpDeleteLocal"]
    function rememberFtp() {
        const kept = {}
        for (const key of ftpKeys)
            if (opts[key] !== undefined) kept[key] = opts[key]
        prefs.set("exportFtp", kept)
    }
    function settings() {
        const rate = rates[rateIndex]
        const s = Object.assign({}, opts)
        if (s.ftp)
            s.ftpPassword = ftpPassword
        s.width = matchSequence || !hasVideo ? 0 : outWidth
        s.height = matchSequence || !hasVideo ? 0 : outHeight
        s.fpsNum = matchSequence ? 0 : rate.num
        s.fpsDen = rate.den
        s.quality = quality
        s.videoKbps = Math.round(bitrateMbps * 1000)
        s.audioKbps = audioKbps
        if (s.captions === "keep" && timeline.captions.length > 0)
            s.captions = timeline.showCaptions ? "burn" : "none"
        if (rangeMode === "custom") {
            s.rangeIn = customIn
            s.rangeOut = customOut
        } else if (rangeMode === "workarea") {
            s.rangeIn = workRange[0]
            s.rangeOut = workRange[1]
        }
        return s
    }
    readonly property real seconds: {
        let from = 0, to = timeline.duration
        if (rangeMode === "inout") {
            if (timeline.inPoint >= 0) from = timeline.inPoint
            if (timeline.outPoint >= 0) to = timeline.outPoint
        } else if (rangeMode === "custom") {
            from = customIn
            to = customOut
        } else if (rangeMode === "workarea") {
            from = workRange[0]
            to = workRange[1]
        }
        return Math.max(0, to - from) / Math.max(1, timeline.fps)
    }
    // The work area bar's stretch (the whole sequence where an end isn't set).
    readonly property var workRange: [Math.max(0, timeline.workIn), timeline.workOut >= 0 ? timeline.workOut : timeline.duration]
    function start() { exporter.start(outputPath, presetId, rangeMode === "inout", settings()) }
    function sendToQueue() { exporter.enqueue(outputPath, presetId, rangeMode === "inout", settings(), timeline.activeName + " · " + outputPath.split("/").pop()) }

    function suggestedPath() {
        const folder = StandardPaths.writableLocation(StandardPaths.MoviesLocation).toString().replace("file://", "")
        return folder + "/" + timeline.activeName + "." + exporter.extensionFor(presetId)
    }
    function retarget() {
        outputPath = outputPath === "" ? suggestedPath() : outputPath.replace(/\.[^./]+$/, "") + "." + exporter.extensionFor(presetId)
    }
    // Defaults that follow the sequence: its fields, pixels, sound and VR.
    function sequenceDefaults() {
        const seq = timeline.sequenceSettings || {}
        const s = exporter.defaultSettings()
        if (seq.fieldOrder) s.fieldOrder = seq.fieldOrder
        if (seq.workingColorSpace && seq.workingColorSpace !== "rec709") s.colorSpace = seq.workingColorSpace
        if (seq.pixelAspect && Math.abs(seq.pixelAspect - 1) > 0.001) s.pixelAspect = seq.pixelAspect
        if (seq.audioRate) s.sampleRate = seq.audioRate
        if (seq.audioMix === "mono") s.channels = 1
        if (seq.audioMix === "5.1") s.channels = 6
        if (seq.audioMix === "multichannel") s.channels = Math.max(2, seq.audioChannels || 2)
        s.maxDepth = !!seq.maxBitDepth
        s.maxQuality = !!seq.maxRenderQuality
        // A closed-caption or Teletext track exports in its standard's file.
        const track = timeline.captionTracks.find(t => t.index === timeline.activeCaptionTrack)
        if (track && track.format && track.format !== "subtitle" && track.sidecar)
            s.captionFormat = track.sidecar
        if (seq.vrProjection === "equirectangular") {
            s.vr = true
            s.vrLayout = seq.vrLayout || "mono"
            s.vrHorizontalFov = seq.vrHorizontal || 360
            s.vrVerticalFov = seq.vrVertical || 180
        }
        s.title = timeline.activeName
        return s
    }
    // Premiere's Match Source - Adaptive presets: H.264 at the sequence's
    // size and rate, with a bitrate that follows the pixels per second.
    function adaptive(level) {
        const bits = level === "high" ? 0.16 : level === "medium" ? 0.08 : 0.04
        const kbps = Math.max(500, Math.round(timeline.frameWidth * timeline.frameHeight * timeline.fps * bits / 1000))
        return { name: level === "high" ? qsTr("Match Source - Adaptive High Bitrate")
                     : level === "medium" ? qsTr("Match Source - Adaptive Medium Bitrate") : qsTr("Match Source - Adaptive Low Bitrate"),
                 presetId: "h264", builtIn: true,
                 settings: { bitrateMode: "vbr1", videoKbps: kbps, maxKbps: Math.round(kbps * 1.5), audioKbps: level === "low" ? 128 : 320 } }
    }
    // Presets shaped for where the file goes: H.264 at that site's size and
    // bitrate, the sequence's frame rate. A portrait sequence turns the
    // landscape ones on their side; TikTok is portrait whatever the sequence.
    function destination(name, site, width, height, mbps, fixedShape) {
        const portrait = !fixedShape && timeline.frameHeight > timeline.frameWidth
        const kbps = Math.round(mbps * 1000)
        return { name: name, destination: site, presetId: "h264", builtIn: true,
                 settings: { width: portrait ? height : width, height: portrait ? width : height, scaling: "fit",
                             bitrateMode: "vbr1", videoKbps: kbps, maxKbps: Math.round(kbps * 1.5), audioKbps: 320, sampleRate: 48000 } }
    }
    readonly property var destinationPresets: [
        destination(qsTr("YouTube 1080p Full HD"), "youtube", 1920, 1080, 16),
        destination(qsTr("YouTube 2160p 4K Ultra HD"), "youtube", 3840, 2160, 40),
        destination(qsTr("Vimeo 1080p Full HD"), "vimeo", 1920, 1080, 20),
        destination(qsTr("X 1080p Full HD"), "x", 1920, 1080, 10),
        destination(qsTr("Facebook 1080p Full HD"), "facebook", 1920, 1080, 12),
        destination(qsTr("TikTok 1080p Full HD"), "tiktok", 1080, 1920, 12, true)
    ]
    // Format templates' presets (formattemplates.h): a sequence made from
    // one opens the dialog on its preset.
    readonly property var templatePresets: formatTemplates.list.map(t => ({ name: t.exportName, presetId: t.exportPreset, builtIn: true,
                                                                             settings: t.exportSettings, template: t.id }))
    function templatePreset() {
        const id = (timeline.sequenceSettings || {}).formatTemplate || ""
        return id === "" ? null : templatePresets.find(p => p.template === id) || null
    }
    readonly property var builtIns: [adaptive("high"), adaptive("medium"), adaptive("low")].concat(destinationPresets, templatePresets)
    readonly property var allPresets: builtIns.concat(exporter.userPresets)
    function applyPreset(p) {
        presetName = p ? p.name : ""
        // Destinations aren't part of a preset: they stay as they are.
        const destinations = {}
        for (const key of ftpKeys)
            if (opts[key] !== undefined) destinations[key] = opts[key]
        opts = Object.assign(sequenceDefaults(), destinations)
        matchSequence = true
        bitrateMbps = 0
        quality = "high"
        audioKbps = 320
        if (!p)
            return
        presetId = p.presetId
        const s = p.settings || {}
        opts = Object.assign(sequenceDefaults(), s, destinations)
        matchSequence = !(s.width > 0)
        if (s.width > 0) { outWidth = s.width; outHeight = s.height }
        rateIndex = Math.max(0, rates.findIndex(r => r.num === (s.fpsNum || 0) && (r.num === 0 || r.den === s.fpsDen)))
        quality = s.quality || "high"
        bitrateMbps = (s.videoKbps || 0) / 1000
        audioKbps = s.audioKbps || 320
        retarget()
    }
    // Export Templates: the metadata fields saved by name in preferences.
    readonly property var metadataKeys: ["title", "author", "copyright", "description", "markers"]
    property string metadataTemplate: ""
    function saveMetadataTemplate(name) {
        name = String(name || "").trim()
        if (name === "")
            return false
        const fields = {}
        for (const key of metadataKeys)
            if (opts[key] !== undefined) fields[key] = opts[key]
        const all = Object.assign({}, prefs.exportTemplates || {})
        all[name] = fields
        prefs.set("exportTemplates", all)
        metadataTemplate = name
        return true
    }
    function applyMetadataTemplate(name) {
        metadataTemplate = name
        const fields = (prefs.exportTemplates || {})[name]
        if (!fields)
            return false
        const next = Object.assign({}, opts)
        for (const key of metadataKeys)
            if (fields[key] !== undefined) next[key] = fields[key]
        opts = next
        return true
    }
    function deleteMetadataTemplate(name) {
        const all = Object.assign({}, prefs.exportTemplates || {})
        delete all[name]
        prefs.set("exportTemplates", all)
        if (metadataTemplate === name)
            metadataTemplate = ""
    }
    // Files picked for the dialog (Main.qml forwards purposes "export:…").
    function picked(what, paths) {
        if (what === "lut") set("lut", paths[0])
        else if (what === "overlay") set("imageOverlay", paths[0])
        else if (what === "importPreset") {
            const name = exporter.importPreset(paths[0])
            toast.show(name !== "" ? qsTr("Imported export preset “%1”").arg(name) : qsTr("That file isn't an export preset."))
        } else if (what === "savePresetFile")
            exporter.exportPreset(presetName, paths[0]) ? toast.show(qsTr("Saved %1").arg(paths[0].split("/").pop())) : toast.show(qsTr("Couldn't save the preset."))
    }
    function refreshPreview() { if (visible && hasVideo) previewTimer.restart() }
    onOptsChanged: refreshPreview()
    onMatchSequenceChanged: refreshPreview()
    onOutWidthChanged: refreshPreview()
    onOutHeightChanged: refreshPreview()
    onPreviewFrameChanged: refreshPreview()
    Timer { id: previewTimer; interval: 250; onTriggered: exporter.renderPreview(dialog.previewFrame, dialog.settings()) }
    Connections {
        target: exporter
        function onPreviewReady(url) { dialog.previewUrl = url }
        function onImportRequested(path) { mediaPool.importFiles([path], Ui.projectBin) }
    }

    onAboutToShow: {
        rangeMode = timeline.inPoint >= 0 || timeline.outPoint >= 0 ? "inout" : "entire"
        customIn = Math.max(0, timeline.inPoint)
        customOut = timeline.outPoint >= 0 ? timeline.outPoint : timeline.duration
        outputPath = ""
        outWidth = timeline.frameWidth
        outHeight = timeline.frameHeight
        opts = Object.assign(sequenceDefaults(), prefs.exportFtp || {})
        previewFrame = Math.min(program.position, Math.max(0, timeline.duration - 1))
        retarget()
        const fromTemplate = templatePreset()
        if (fromTemplate && (presetName === "" || templatePresets.some(p => p.name === presetName)))
            applyPreset(fromTemplate)
        refreshPreview()
    }
    onPresetIdChanged: refreshPreview()

    RowLayout {
        anchors.fill: parent
        spacing: 14
        enabled: !exporter.running || true

        // ---- Left: preset, format, destination, queue ----
        ColumnLayout {
            Layout.preferredWidth: 270
            Layout.fillHeight: true
            spacing: 8
            enabled: !exporter.running
            Heading { text: qsTr("Destinations") }
            PCheckBox { text: qsTr("Media File"); checked: true; enabled: false }
            PCheckBox {
                objectName: "exportFtpDestination"
                text: qsTr("FTP")
                checked: !!dialog.opts.ftp
                onToggled: dialog.set("ftp", checked)
            }
            Heading { text: qsTr("Settings") }
            Label { text: qsTr("Preset"); dim: true }
            RowLayout {
                spacing: 4
                PComboBox {
                    id: presetBox
                    objectName: "exportPresetBox"
                    Layout.fillWidth: true
                    boxed: true
                    readonly property var list: dialog.allPresets
                    model: [qsTr("Match Source")].concat(list.map(p => p.name))
                    currentIndex: Math.max(0, list.findIndex(p => p.name === dialog.presetName) + 1)
                    onActivated: (index) => dialog.applyPreset(index > 0 ? list[index - 1] : null)
                }
                IconButton {
                    icon: "plus"
                    tip: qsTr("Save Preset…")
                    onClicked: prompt.ask(qsTr("Save Preset"), dialog.presetName !== "" ? dialog.presetName : qsTr("My Preset"), (name) => {
                        if (exporter.savePreset(name, dialog.presetId, dialog.settings())) dialog.presetName = name.trim()
                    })
                }
                IconButton {
                    icon: "close"
                    enabled: dialog.presetName !== "" && !dialog.builtIns.some(p => p.name === dialog.presetName)
                    tip: qsTr("Delete Preset")
                    onClicked: { exporter.deletePreset(dialog.presetName); dialog.presetName = "" }
                }
            }
            RowLayout {
                spacing: 6
                PButton { text: qsTr("Import…"); onClicked: win.openFiles("export:importPreset", qsTr("Import Export Preset"), false, qsTr("Export presets"), ["*.json"]) }
                PButton {
                    text: qsTr("Export…")
                    enabled: dialog.presetName !== "" && !dialog.builtIns.some(p => p.name === dialog.presetName)
                    onClicked: win.saveFile("export:savePresetFile", qsTr("Export Preset"), dialog.presetName + ".json", qsTr("Export presets"), ["*.json"])
                }
            }
            Label { text: qsTr("File Name"); dim: true }
            PTextField {
                Layout.fillWidth: true
                text: dialog.outputPath.split("/").pop()
                onEditingFinished: {
                    const folder = dialog.outputPath.substring(0, dialog.outputPath.lastIndexOf("/") + 1)
                    dialog.outputPath = folder + text
                }
            }
            Label { text: dialog.preset.kind === "image" ? qsTr("Output Folder") : qsTr("Location"); dim: true }
            RowLayout {
                PTextField {
                    Layout.fillWidth: true
                    text: dialog.outputPath
                    onEditingFinished: dialog.outputPath = text
                }
                PButton { text: qsTr("Browse"); onClicked: Ui.run("internal.browseExport") }
            }
            Label { text: qsTr("Format"); dim: true }
            PComboBox {
                Layout.fillWidth: true
                boxed: true
                readonly property var presets: exporter.presets
                model: presets.map(p => p.label)
                // Dividers between the format groups.
                sections: presets.map((p, i) => i > 0 && p.group !== presets[i - 1].group ? i : -1).filter(i => i > 0)
                currentIndex: Math.max(0, presets.findIndex(p => p.id === dialog.presetId))
                onActivated: (index) => { dialog.presetId = presets[index].id; dialog.set("profile", ""); dialog.set("level", ""); dialog.retarget() }
            }
            Label { visible: performance.visible; text: qsTr("Performance"); dim: true }
            PComboBox {
                id: performance
                readonly property string base: dialog.presetId.replace("_nvenc", "")
                readonly property bool hardware: exporter.presets.some(p => p.id === base + "_nvenc")
                visible: (base === "h264" || base === "hevc") && hardware
                Layout.fillWidth: true
                boxed: true
                model: [qsTr("Hardware Encoding"), qsTr("Software Encoding")]
                currentIndex: dialog.presetId.endsWith("_nvenc") ? 0 : 1
                onActivated: (index) => dialog.presetId = index === 0 ? base + "_nvenc" : base
            }

            Heading { text: qsTr("Queue") }
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 80
                color: Style.field
                border.color: Style.fieldBorder
                ListView {
                    WheelScroller {}
                    id: queueList
                    anchors.fill: parent
                    anchors.margins: 1
                    clip: true
                    model: exporter.queue
                    delegate: Rectangle {
                        required property int index
                        required property var modelData
                        width: ListView.view.width
                        height: 34
                        color: ListView.isCurrentItem ? Style.hover : "transparent"
                        Column {
                            anchors { left: parent.left; leftMargin: 6; right: removeButton.left; verticalCenter: parent.verticalCenter }
                            Text { width: parent.width; text: modelData.name; color: Style.text; font.pixelSize: Style.small; elide: Text.ElideMiddle; renderType: Text.NativeRendering }
                            Text {
                                width: parent.width
                                text: modelData.preset + " · " + (modelData.status === "waiting" ? qsTr("Waiting") : modelData.status === "running"
                                      ? qsTr("Rendering %1%").arg(Math.round(exporter.progress * 100)) : modelData.status === "done" ? qsTr("Done") : modelData.message)
                                color: modelData.status === "failed" ? Style.danger : Style.textDim
                                font.pixelSize: Style.small
                                elide: Text.ElideRight
                                renderType: Text.NativeRendering
                            }
                        }
                        IconButton { id: removeButton; anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter }
                            icon: "close"; iconSize: 8; visible: modelData.status !== "running"; tip: qsTr("Remove"); onClicked: exporter.removeFromQueue(index) }
                    }
                    Text {
                        anchors.centerIn: parent
                        visible: queueList.count === 0
                        text: qsTr("Send to Media Encoder queues exports here.")
                        color: Style.textDim
                        font.pixelSize: Style.small
                        width: parent.width - 20
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        renderType: Text.NativeRendering
                    }
                }
            }
            RowLayout {
                spacing: 6
                PButton { text: qsTr("Start Queue"); enabled: exporter.queue.some(j => j.status === "waiting"); onClicked: exporter.startQueue() }
                PButton { text: qsTr("Clear Finished"); enabled: exporter.queue.some(j => j.status === "done" || j.status === "failed"); onClicked: exporter.clearFinished() }
                PButton { text: qsTr("Watch Folders…"); onClicked: watchFoldersDialog.openNow() }
            }
        }

        // ---- Middle: the sections ----
        ScrollView {
            WheelScroller {}
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            enabled: !exporter.running
            ColumnLayout {
                width: scroll.availableWidth - 12
                spacing: 4

                Section {
                    title: qsTr("Video")
                    visible: dialog.hasVideo
                    Row2 {
                        label: ""
                        PCheckBox { text: qsTr("Match Sequence Settings"); checked: dialog.matchSequence; onToggled: dialog.matchSequence = checked }
                    }
                    Row2 {
                        label: qsTr("Frame Size")
                        visible: !dialog.matchSequence && !dialog.caps.fixedSize
                        PComboBox {
                            Layout.preferredWidth: 170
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
                            Layout.preferredWidth: 56
                            text: dialog.outWidth
                            validator: IntValidator { bottom: 16; top: 8192 }
                            onEditingFinished: dialog.outWidth = parseInt(text) || dialog.outWidth
                        }
                        Label { text: "×"; dim: true }
                        PTextField {
                            Layout.preferredWidth: 56
                            text: dialog.outHeight
                            validator: IntValidator { bottom: 16; top: 8192 }
                            onEditingFinished: dialog.outHeight = parseInt(text) || dialog.outHeight
                        }
                    }
                    Row2 {
                        label: qsTr("Frame Rate")
                        visible: !dialog.matchSequence
                        PComboBox {
                            Layout.preferredWidth: 170
                            boxed: true
                            model: dialog.rates.map(r => r.label)
                            currentIndex: dialog.rateIndex
                            onActivated: (index) => dialog.rateIndex = index
                        }
                    }
                    Row2 {
                        label: qsTr("Field Order")
                        visible: dialog.caps.interlace
                        Choice { key: "fieldOrder"; options: [{ value: "progressive", label: qsTr("Progressive") }, { value: "upper", label: qsTr("Upper First") }, { value: "lower", label: qsTr("Lower First") }] }
                    }
                    Row2 {
                        label: qsTr("Aspect")
                        visible: !dialog.caps.fixedSize && dialog.preset.kind !== "image"
                        PComboBox {
                            Layout.preferredWidth: 250
                            boxed: true
                            model: dialog.aspects.map(a => a.label)
                            currentIndex: Math.max(0, dialog.aspects.findIndex(a => Math.abs(a.value - (dialog.opts.pixelAspect || 0)) < 0.0005))
                            onActivated: (index) => dialog.set("pixelAspect", dialog.aspects[index].value)
                        }
                    }
                    Row2 {
                        label: qsTr("Profile")
                        visible: dialog.caps.profiles.length > 0
                        Choice {
                            key: "profile"
                            options: dialog.caps.profiles
                            fallback: dialog.caps.defaultProfile
                        }
                    }
                    Row2 {
                        label: qsTr("Level")
                        visible: dialog.caps.levels.length > 0
                        Choice { key: "level"; options: dialog.caps.levels }
                    }
                    Row2 {
                        label: qsTr("Export Color Space")
                        visible: dialog.caps.hdr
                        Choice { key: "colorSpace"; options: [{ value: "rec709", label: "Rec. 709" }, { value: "rec2020", label: "Rec. 2020" },
                                                              { value: "rec2100pq", label: "Rec. 2100 PQ" }, { value: "rec2100hlg", label: "Rec. 2100 HLG" }] }
                    }
                    Row2 {
                        label: qsTr("HDR Graphics White")
                        visible: dialog.caps.hdr && (dialog.opts.colorSpace === "rec2100pq" || dialog.opts.colorSpace === "rec2100hlg")
                        Choice { key: "hdrWhite"; options: [{ value: 100, label: qsTr("100 nits") }, { value: 203, label: qsTr("203 nits (75% HLG, 58% PQ)") }, { value: 300, label: qsTr("300 nits") }] }
                    }
                    Row2 {
                        label: ""
                        visible: dialog.caps.hdr10 && dialog.opts.colorSpace === "rec2100pq"
                        Toggle { key: "hdr10"; text: qsTr("Include HDR10 Metadata") }
                    }
                    Row2 {
                        label: qsTr("Mastering Display")
                        visible: dialog.caps.hdr10 && dialog.opts.colorSpace === "rec2100pq" && dialog.opts.hdr10
                        Choice { key: "masteringDisplay"; options: [{ value: "p3", label: "P3 D65" }, { value: "rec2020", label: "Rec. 2020" }] }
                        NumberField { key: "masteringPeak"; suffix: qsTr("nits"); high: 10000 }
                    }
                    Row2 {
                        label: qsTr("MaxCLL / MaxFALL")
                        visible: dialog.caps.hdr10 && dialog.opts.colorSpace === "rec2100pq" && dialog.opts.hdr10
                        NumberField { key: "maxCll"; high: 10000 }
                        NumberField { key: "maxFall"; suffix: qsTr("nits"); high: 10000 }
                    }
                    Row2 {
                        label: qsTr("Bitrate Encoding")
                        visible: dialog.caps.bitrateModes.length > 0
                        PComboBox {
                            Layout.preferredWidth: 170
                            boxed: true
                            readonly property var names: ({ quality: qsTr("Quality (VBR)"), cbr: qsTr("CBR"), vbr1: qsTr("VBR, 1 pass"), vbr2: qsTr("VBR, 2 pass") })
                            readonly property var modes: dialog.caps.bitrateModes
                            readonly property string current: dialog.opts.bitrateMode !== "" ? dialog.opts.bitrateMode : dialog.bitrateMbps > 0 ? "vbr1" : "quality"
                            model: modes.map(m => names[m])
                            currentIndex: Math.max(0, modes.indexOf(current))
                            onActivated: (index) => {
                                dialog.set("bitrateMode", modes[index])
                                if (modes[index] !== "quality" && dialog.bitrateMbps <= 0) dialog.bitrateMbps = 10
                            }
                        }
                    }
                    Row2 {
                        label: qsTr("Quality")
                        visible: dialog.preset.kind === "video" && (dialog.caps.bitrateModes.length === 0 || dialog.opts.bitrateMode === "quality" || (dialog.opts.bitrateMode === "" && dialog.bitrateMbps <= 0))
                        PComboBox {
                            Layout.preferredWidth: 120
                            boxed: true
                            readonly property var levels: ["draft", "good", "high", "best"]
                            model: [qsTr("Draft"), qsTr("Good"), qsTr("High"), qsTr("Best")]
                            currentIndex: levels.indexOf(dialog.quality)
                            onActivated: (index) => dialog.quality = levels[index]
                        }
                    }
                    Row2 {
                        label: qsTr("Target Bitrate")
                        visible: dialog.caps.bitrateModes.length > 0 && dialog.opts.bitrateMode !== "quality" && (dialog.opts.bitrateMode !== "" || dialog.bitrateMbps > 0)
                        PTextField {
                            Layout.preferredWidth: 60
                            text: dialog.bitrateMbps > 0 ? dialog.bitrateMbps : ""
                            placeholderText: qsTr("auto")
                            validator: DoubleValidator { bottom: 0; top: 500 }
                            onEditingFinished: dialog.bitrateMbps = Math.max(0, parseFloat(text) || 0)
                        }
                        Label { text: qsTr("Mbps"); dim: true }
                    }
                    Row2 {
                        label: qsTr("Maximum Bitrate")
                        visible: dialog.caps.bitrateModes.length > 0 && (dialog.opts.bitrateMode === "vbr1" || dialog.opts.bitrateMode === "vbr2")
                        PTextField {
                            Layout.preferredWidth: 60
                            text: dialog.opts.maxKbps > 0 ? dialog.opts.maxKbps / 1000 : ""
                            placeholderText: qsTr("auto")
                            validator: DoubleValidator { bottom: 0; top: 800 }
                            onEditingFinished: dialog.set("maxKbps", Math.round((parseFloat(text) || 0) * 1000))
                        }
                        Label { text: qsTr("Mbps"); dim: true }
                    }
                    Row2 {
                        label: qsTr("Key Frame Distance")
                        visible: dialog.caps.keyframes
                        PCheckBox { checked: dialog.opts.keyframeDistance > 0; onToggled: dialog.set("keyframeDistance", checked ? Math.max(1, Math.round(timeline.fps)) : 0) }
                        NumberField { key: "keyframeDistance"; visible: dialog.opts.keyframeDistance > 0; suffix: qsTr("frames"); high: 1000 }
                    }
                    Row2 {
                        label: ""
                        visible: dialog.caps.alpha
                        PCheckBox {
                            text: dialog.presetId === "gif" ? qsTr("Transparency") : qsTr("Include Alpha Channel")
                            checked: !!dialog.opts.alpha
                            onToggled: {
                                dialog.set("alpha", checked)
                                if (checked && dialog.caps.alphaNeedsProfile !== "" && !(dialog.opts.profile || dialog.caps.defaultProfile).startsWith("4444"))
                                    dialog.set("profile", dialog.caps.alphaNeedsProfile)
                            }
                        }
                    }
                    Row2 { label: ""; Toggle { key: "maxDepth"; text: qsTr("Render at Maximum Depth") } }
                    Row2 { label: ""; Toggle { key: "maxQuality"; text: qsTr("Use Maximum Render Quality") } }
                    Row2 { label: ""; Toggle { key: "alphaOnly"; text: qsTr("Render Alpha Channel Only") } }
                    Row2 {
                        label: qsTr("VR")
                        visible: dialog.caps.vr
                        Toggle { key: "vr"; text: qsTr("Video Is VR") }
                    }
                    Row2 {
                        label: qsTr("Frame Layout")
                        visible: dialog.caps.vr && dialog.opts.vr
                        Choice { key: "vrLayout"; options: [{ value: "mono", label: qsTr("Monoscopic") }, { value: "overUnder", label: qsTr("Stereoscopic - Over/Under") }, { value: "sideBySide", label: qsTr("Stereoscopic - Side by Side") }] }
                    }
                    Row2 {
                        label: qsTr("Field of View")
                        visible: dialog.caps.vr && dialog.opts.vr
                        NumberField { key: "vrHorizontalFov"; suffix: "° H"; high: 360 }
                        NumberField { key: "vrVerticalFov"; suffix: "° V"; high: 180 }
                    }
                }

                Section {
                    title: qsTr("Audio")
                    visible: dialog.hasAudio
                    Row2 {
                        label: qsTr("Audio Codec")
                        visible: dialog.caps.audioCodecs.length > 0
                        PComboBox {
                            Layout.preferredWidth: 210
                            boxed: true
                            readonly property var codecs: dialog.caps.audioCodecs
                            model: codecs.map(c => dialog.audioCodecNames[c] || c)
                            currentIndex: Math.max(0, codecs.indexOf(dialog.opts.audioCodec))
                            onActivated: (index) => dialog.set("audioCodec", codecs[index])
                        }
                    }
                    Row2 {
                        label: qsTr("Sample Rate")
                        Choice { key: "sampleRate"; options: [{ value: 32000, label: "32000 Hz" }, { value: 44100, label: "44100 Hz" }, { value: 48000, label: "48000 Hz" }, { value: 96000, label: "96000 Hz" }] }
                    }
                    Row2 {
                        label: qsTr("Channels")
                        Choice { key: "channels"; options: {
                            const list = [{ value: 1, label: qsTr("Mono") }, { value: 2, label: qsTr("Stereo") }, { value: 6, label: qsTr("5.1") }]
                            const seq = timeline.sequenceSettings || {}
                            const n = seq.audioMix === "multichannel" ? seq.audioChannels || 0 : 0
                            if (n > 2 && n !== 6)
                                list.push({ value: n, label: qsTr("Multichannel (%n channels)", "", n) })
                            return list
                        } }
                    }
                    Row2 {
                        readonly property string codec: dialog.opts.audioCodec !== "" && dialog.caps.audioCodecs.indexOf(dialog.opts.audioCodec) >= 0 ? dialog.opts.audioCodec : dialog.caps.audioCodecs[0] || ""
                        label: qsTr("Bitrate")
                        visible: codec !== "" && !codec.startsWith("pcm")
                        PComboBox {
                            Layout.preferredWidth: 120
                            boxed: true
                            readonly property var values: [64, 96, 128, 160, 192, 256, 320, 384, 448, 640]
                            model: values.map(v => qsTr("%1 kbps").arg(v))
                            currentIndex: Math.max(0, values.indexOf(dialog.audioKbps))
                            onActivated: (index) => dialog.audioKbps = values[index]
                        }
                    }
                    Row2 {
                        label: qsTr("Precedence")
                        visible: dialog.caps.audioCodecs.indexOf("aac") >= 0 || dialog.caps.audioCodecs.indexOf("libmp3lame") >= 0
                        Choice { key: "audioPrecedence"; options: [{ value: "bitrate", label: qsTr("Bitrate") }, { value: "sampleRate", label: qsTr("Sample Rate") }] }
                    }
                }

                Section {
                    title: qsTr("Multiplexer")
                    visible: dialog.caps.muxers.length > 0
                    Row2 {
                        label: qsTr("Multiplexer")
                        PComboBox {
                            Layout.preferredWidth: 210
                            boxed: true
                            readonly property var names: ({ mp4: "MP4", mpeg: qsTr("MPEG-2 Program Stream"), ts: qsTr("MPEG-2 Transport Stream"), none: qsTr("None (separate streams)") })
                            readonly property var list: dialog.caps.muxers
                            model: list.map(m => names[m])
                            currentIndex: Math.max(0, list.indexOf(dialog.opts.muxer))
                            onActivated: (index) => dialog.set("muxer", index === 0 ? "" : list[index])
                        }
                    }
                    Row2 {
                        label: qsTr("Stream Compatibility")
                        visible: dialog.caps.muxers[0] === "mp4" && (dialog.opts.muxer === "" || dialog.opts.muxer === "mp4")
                        Choice { key: "compatibility"; options: [{ value: "standard", label: qsTr("Standard") }, { value: "3gpp", label: "3GPP" }] }
                    }
                }

                Section {
                    title: qsTr("Captions")
                    visible: timeline.captions.length > 0 && dialog.preset.kind !== "audio"
                    Row2 {
                        label: qsTr("Export Options")
                        PComboBox {
                            Layout.preferredWidth: 210
                            boxed: true
                            readonly property var list: ["none", "sidecar", "burn"].concat(dialog.caps.embedCaptions ? ["embed"] : [])
                            readonly property var names: ({ none: qsTr("None"), sidecar: qsTr("Create Sidecar File"), burn: qsTr("Burn Captions Into Video"), embed: qsTr("Embed In Output File") })
                            readonly property string current: dialog.opts.captions === "keep" ? (timeline.showCaptions ? "burn" : "none") : dialog.opts.captions
                            model: list.map(m => names[m])
                            currentIndex: Math.max(0, list.indexOf(current))
                            onActivated: (index) => dialog.set("captions", list[index])
                        }
                    }
                    Row2 {
                        label: qsTr("File Format")
                        visible: dialog.opts.captions === "sidecar"
                        Choice { key: "captionFormat"; options: [{ value: "srt", label: qsTr("SubRip Subtitle (.srt)") }, { value: "scc", label: qsTr("Scenarist Closed Caption (.scc)") },
                                                                 { value: "mcc", label: qsTr("MacCaption (.mcc)") }, { value: "xml", label: qsTr("W3C/SMPTE/EBU Timed Text (.xml)") },
                                                                 { value: "stl", label: qsTr("EBU N19 Subtitle (.stl)") }, { value: "vtt", label: qsTr("WebVTT (.vtt)") }] }
                    }
                    Row2 {
                        label: qsTr("Frame Rate")
                        visible: dialog.opts.captions === "sidecar" && (dialog.opts.captionFormat === "mcc" || dialog.opts.captionFormat === "stl")
                        Choice {
                            key: "captionFps"
                            options: dialog.opts.captionFormat === "stl" ? [{ value: 25, label: "25" }, { value: 30, label: "30" }]
                                     : [{ value: 0, label: qsTr("Output") }, { value: 23.976, label: "23.976" }, { value: 24, label: "24" }, { value: 25, label: "25" },
                                        { value: 29.97, label: "29.97" }, { value: 30, label: "30" }, { value: 50, label: "50" }, { value: 59.94, label: "59.94" }, { value: 60, label: "60" }]
                        }
                    }
                }

                Section {
                    title: qsTr("Effects")
                    visible: dialog.preset.kind !== "image" || true
                    switchKey: "effects"
                    Row2 {
                        label: qsTr("Lumetri Look/LUT")
                        visible: dialog.hasVideo
                        Label { Layout.preferredWidth: 160; text: dialog.opts.lut ? dialog.opts.lut.split("/").pop() : qsTr("None"); elide: Text.ElideMiddle }
                        PButton { text: qsTr("Select…"); onClicked: win.openFiles("export:lut", qsTr("Choose a LUT"), false, qsTr("Cube LUTs"), ["*.cube", "*.CUBE"]) }
                        PButton { text: qsTr("None"); visible: !!dialog.opts.lut; onClicked: dialog.set("lut", "") }
                    }
                    Row2 {
                        label: qsTr("Image Overlay")
                        visible: dialog.hasVideo
                        Label { Layout.preferredWidth: 160; text: dialog.opts.imageOverlay ? dialog.opts.imageOverlay.split("/").pop() : qsTr("None"); elide: Text.ElideMiddle }
                        PButton { text: qsTr("Select…"); onClicked: win.openFiles("export:overlay", qsTr("Choose an Image"), false, qsTr("Images"), ["*.png", "*.jpg", "*.jpeg", "*.webp", "*.bmp"]) }
                        PButton { text: qsTr("None"); visible: !!dialog.opts.imageOverlay; onClicked: dialog.set("imageOverlay", "") }
                    }
                    Row2 {
                        label: ""
                        visible: dialog.hasVideo && !!dialog.opts.imageOverlay
                        Choice { key: "imagePosition"; options: dialog.positions; fieldWidth: 130 }
                        NumberField { key: "imageSize"; suffix: "%"; high: 100 }
                        NumberField { key: "imageOpacity"; suffix: qsTr("% opacity"); high: 100 }
                    }
                    Row2 {
                        label: qsTr("Offset")
                        visible: dialog.hasVideo && !!dialog.opts.imageOverlay
                        NumberField { key: "imageOffsetX"; suffix: "X"; low: -8000; high: 8000 }
                        NumberField { key: "imageOffsetY"; suffix: "Y"; low: -8000; high: 8000 }
                    }
                    Row2 {
                        label: qsTr("Name Overlay")
                        visible: dialog.hasVideo
                        PCheckBox { checked: dialog.opts.nameOverlay !== ""; onToggled: dialog.set("nameOverlay", checked ? timeline.activeName : "") }
                        PTextField { Layout.fillWidth: true; visible: dialog.opts.nameOverlay !== ""; text: dialog.opts.nameOverlay; onEditingFinished: dialog.set("nameOverlay", text) }
                    }
                    Row2 {
                        label: ""
                        visible: dialog.hasVideo && dialog.opts.nameOverlay !== ""
                        Choice { key: "namePosition"; options: dialog.positions; fieldWidth: 130 }
                        NumberField { key: "nameSize"; suffix: "%"; high: 50 }
                        NumberField { key: "nameOpacity"; suffix: qsTr("% opacity"); high: 100 }
                    }
                    Row2 {
                        label: qsTr("Timecode Overlay")
                        visible: dialog.hasVideo
                        Toggle { key: "timecodeOverlay"; text: "" }
                        Choice { key: "timecodeSource"; visible: dialog.opts.timecodeOverlay; options: [{ value: "sequence", label: qsTr("Sequence timecode") }, { value: "output", label: qsTr("Output, from start timecode") }]; fieldWidth: 200 }
                    }
                    Row2 {
                        label: ""
                        visible: dialog.hasVideo && dialog.opts.timecodeOverlay
                        Choice { key: "timecodePosition"; options: dialog.positions; fieldWidth: 130 }
                        NumberField { key: "timecodeSize"; suffix: "%"; high: 50 }
                        NumberField { key: "timecodeOpacity"; suffix: qsTr("% opacity"); high: 100 }
                    }
                    Row2 {
                        label: qsTr("Time Tuner")
                        PCheckBox { checked: dialog.opts.tuneSeconds > 0; onToggled: dialog.set("tuneSeconds", checked ? Math.round(dialog.seconds * 100) / 100 : 0) }
                        PTextField {
                            visible: dialog.opts.tuneSeconds > 0
                            Layout.preferredWidth: 100
                            text: timeline.timecode(Math.round(dialog.opts.tuneSeconds * timeline.fps))
                            onEditingFinished: {
                                const frames = timeline.parseTimecode(text, Math.round(dialog.opts.tuneSeconds * timeline.fps))
                                const target = Math.min(dialog.seconds * 1.1, Math.max(dialog.seconds * 0.9, frames / timeline.fps))
                                dialog.set("tuneSeconds", Math.round(target * 1000) / 1000)
                            }
                        }
                        Label {
                            visible: dialog.opts.tuneSeconds > 0
                            dim: true
                            text: qsTr("%1% (within ±10%)").arg(((dialog.opts.tuneSeconds / Math.max(0.001, dialog.seconds) - 1) * 100).toFixed(1))
                        }
                    }
                    Row2 {
                        label: qsTr("SDR Conform")
                        visible: dialog.hasVideo
                        Toggle { key: "sdrConform"; text: "" }
                        Label { visible: !!dialog.opts.sdrConform; text: qsTr("Brightness"); dim: true }
                        NumberField { key: "sdrBrightness"; visible: !!dialog.opts.sdrConform; low: -100; high: 100 }
                        Label { visible: !!dialog.opts.sdrConform; text: qsTr("Contrast"); dim: true }
                        NumberField { key: "sdrContrast"; visible: !!dialog.opts.sdrConform; low: -100; high: 100 }
                        Label { visible: !!dialog.opts.sdrConform; text: qsTr("Soft Knee"); dim: true }
                        NumberField { key: "sdrKnee"; visible: !!dialog.opts.sdrConform; low: 30; high: 98; suffix: "%" }
                    }
                    Row2 {
                        label: qsTr("Tone Mapping")
                        visible: dialog.hasVideo
                        Choice { key: "toneMapping"; fieldWidth: 220
                                 options: [{ value: "", label: qsTr("As the sequence (Auto Tone Map)") }, { value: "clip", label: qsTr("Clip") },
                                           { value: "neutral", label: qsTr("Neutral (hues hold)") }, { value: "filmic", label: qsTr("Filmic") }] }
                    }
                    Row2 {
                        label: qsTr("Video Limiter")
                        visible: dialog.hasVideo
                        Toggle { key: "videoLimiter"; text: "" }
                        Choice { key: "limiterLevel"; visible: dialog.opts.videoLimiter; fieldWidth: 160
                                 options: [{ value: 100, label: qsTr("100% (broadcast)") }, { value: 103, label: "103%" }, { value: 105, label: "105%" }, { value: 109, label: qsTr("109% (super white)") }] }
                    }
                    Row2 {
                        label: qsTr("Loudness")
                        visible: dialog.hasAudio
                        Toggle { key: "loudness"; text: qsTr("Normalization") }
                        Choice {
                            key: "loudnessTarget"
                            visible: dialog.opts.loudness
                            fieldWidth: 200
                            options: [{ value: -23, label: qsTr("EBU R128 (-23 LUFS)") }, { value: -24, label: qsTr("ATSC A/85 (-24 LKFS)") },
                                      { value: -16, label: qsTr("Podcast (-16 LUFS)") }, { value: -14, label: qsTr("Streaming (-14 LUFS)") }]
                        }
                    }
                    Row2 {
                        label: ""
                        visible: dialog.hasAudio && dialog.opts.loudness
                        Label { text: qsTr("Tolerance"); dim: true }
                        NumberField { key: "loudnessTolerance"; suffix: "LU"; high: 10; decimals: 1 }
                        Label { text: qsTr("Max True Peak"); dim: true }
                        NumberField { key: "truePeak"; suffix: "dBTP"; low: -20; high: 0; decimals: 1 }
                    }
                }

                Section {
                    title: qsTr("Metadata")
                    visible: dialog.preset.kind !== "image"
                    Row2 {
                        label: qsTr("Export Options")
                        Choice { key: "metadata"; fieldWidth: 210
                                 options: [{ value: "embed", label: qsTr("Embed in Output File") }, { value: "sidecar", label: qsTr("Create Sidecar File") },
                                           { value: "both", label: qsTr("Embed and Create Sidecar") }, { value: "minimal", label: qsTr("Minimum required") }, { value: "none", label: qsTr("None") }] }
                    }
                    // Export Template: the fields below saved under a name
                    // (New), picked to fill them in, or overwritten (Edit).
                    Row2 {
                        label: qsTr("Export Template")
                        visible: dialog.opts.metadata !== "none"
                        PComboBox {
                            id: templateBox
                            objectName: "exportTemplateBox"
                            Layout.preferredWidth: 130
                            boxed: true
                            readonly property var names: Object.keys(prefs.exportTemplates || {}).sort()
                            model: [qsTr("None")].concat(names)
                            currentIndex: Math.max(0, names.indexOf(dialog.metadataTemplate) + 1)
                            onActivated: (index) => dialog.applyMetadataTemplate(index > 0 ? names[index - 1] : "")
                        }
                        PButton {
                            text: qsTr("New…"); compact: true
                            onClicked: prompt.ask(qsTr("New Export Template"), dialog.opts.title || qsTr("My Template"), (name) => dialog.saveMetadataTemplate(name))
                        }
                        PButton {
                            text: qsTr("Edit"); compact: true
                            enabled: dialog.metadataTemplate !== ""
                            onClicked: dialog.saveMetadataTemplate(dialog.metadataTemplate)
                        }
                        PButton {
                            text: qsTr("Delete"); compact: true
                            enabled: dialog.metadataTemplate !== ""
                            onClicked: dialog.deleteMetadataTemplate(dialog.metadataTemplate)
                        }
                    }
                    Row2 { label: qsTr("Title"); visible: dialog.opts.metadata !== "none"; Field { key: "title" } }
                    Row2 { label: qsTr("Author"); visible: dialog.opts.metadata !== "none"; Field { key: "author" } }
                    Row2 { label: qsTr("Copyright"); visible: dialog.opts.metadata !== "none"; Field { key: "copyright" } }
                    Row2 { label: qsTr("Description"); visible: dialog.opts.metadata !== "none"; Field { key: "description" } }
                    Row2 { label: ""; visible: dialog.opts.metadata !== "none" && dialog.opts.metadata !== "minimal"; Toggle { key: "markers"; text: qsTr("Include markers (as chapters)") } }
                    Row2 {
                        label: ""
                        visible: dialog.caps.timecode
                        PCheckBox { text: qsTr("Set Start Timecode"); checked: dialog.opts.startTimecode !== ""; onToggled: dialog.set("startTimecode", checked ? "00:00:00:00" : "") }
                        PTextField {
                            Layout.preferredWidth: 100
                            visible: dialog.opts.startTimecode !== ""
                            text: dialog.opts.startTimecode
                            validator: RegularExpressionValidator { regularExpression: /\d{1,2}[:;.]\d{2}[:;.]\d{2}[:;.]\d{2}/ }
                            onEditingFinished: dialog.set("startTimecode", text)
                        }
                    }
                }

                Section {
                    title: qsTr("FTP")
                    switchKey: "ftp"
                    open: !!dialog.opts.ftp
                    Row2 { label: qsTr("Server"); Field { objectName: "exportFtpServer"; key: "ftpServer"; placeholderText: "ftp.example.com" } }
                    Row2 { label: qsTr("Port"); NumberField { key: "ftpPort"; low: 1; high: 65535 } }
                    Row2 { label: qsTr("Remote Directory"); Field { key: "ftpDirectory" } }
                    Row2 { label: qsTr("User Login"); Field { key: "ftpUser" } }
                    Row2 {
                        label: qsTr("Password")
                        PTextField {
                            Layout.fillWidth: true
                            echoMode: TextInput.Password
                            text: dialog.ftpPassword
                            onEditingFinished: dialog.ftpPassword = text
                        }
                    }
                    Row2 { label: qsTr("Retries"); NumberField { key: "ftpRetries"; low: 0; high: 10 } }
                    Row2 { label: ""; Toggle { key: "ftpDeleteLocal"; text: qsTr("Send local file to the trash after upload") } }
                }

                Section {
                    title: qsTr("General")
                    Row2 { label: ""; Toggle { key: "importIntoProject"; text: qsTr("Import into project") } }
                    Row2 { label: ""; visible: dialog.hasVideo; Toggle { key: "usePreviews"; text: qsTr("Use Previews") } }
                    Row2 { label: ""; visible: dialog.hasVideo; Toggle { key: "useProxies"; text: qsTr("Use Proxies") } }
                    Row2 { label: ""; visible: dialog.hasVideo; PCheckBox { text: qsTr("Use GPU acceleration"); checked: prefs.graphicsExportGpu; onToggled: prefs.set("graphicsExportGpu", checked) } }
                }
            }
        }

        // ---- Right: preview, range, scaling, crop, estimate ----
        ColumnLayout {
            Layout.preferredWidth: 300
            Layout.fillHeight: true
            spacing: 8
            Heading { text: qsTr("Preview") }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 300 * 9 / 16
                color: "black"
                border.color: Style.fieldBorder
                Image {
                    anchors.fill: parent
                    anchors.margins: 1
                    visible: dialog.hasVideo
                    source: dialog.previewUrl
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    cache: false
                }
                Text { anchors.centerIn: parent; visible: !dialog.hasVideo; text: qsTr("Audio only"); color: Style.textDim; renderType: Text.NativeRendering }
            }
            PSlider {
                Layout.fillWidth: true
                visible: dialog.hasVideo
                from: 0
                to: Math.max(1, timeline.duration - 1)
                value: dialog.previewFrame
                onMoved: dialog.previewFrame = Math.round(value)
            }
            Label { visible: dialog.hasVideo; text: timeline.timecode(dialog.previewFrame); dim: true }
            GridLayout {
                columns: 2
                columnSpacing: 8
                rowSpacing: 6
                enabled: !exporter.running
                Label { text: qsTr("Range"); dim: true }
                PComboBox {
                    Layout.fillWidth: true
                    boxed: true
                    objectName: "exportRange"
                    readonly property var list: ["entire", "inout", "workarea", "custom"]
                    model: [qsTr("Entire Source"), qsTr("Source In/Out"), qsTr("Work Area"), qsTr("Custom")]
                    currentIndex: list.indexOf(dialog.rangeMode)
                    onActivated: (index) => dialog.rangeMode = list[index]
                }
                Label { visible: dialog.rangeMode === "custom"; text: qsTr("In / Out"); dim: true }
                RowLayout {
                    visible: dialog.rangeMode === "custom"
                    PTextField { Layout.preferredWidth: 92; text: timeline.timecode(dialog.customIn); onEditingFinished: dialog.customIn = Math.max(0, Math.min(dialog.customOut - 1, timeline.parseTimecode(text, dialog.customIn))) }
                    PTextField { Layout.preferredWidth: 92; text: timeline.timecode(dialog.customOut); onEditingFinished: dialog.customOut = Math.min(timeline.duration, Math.max(dialog.customIn + 1, timeline.parseTimecode(text, dialog.customOut))) }
                }
                Label { visible: dialog.hasVideo; text: qsTr("Scaling"); dim: true }
                Choice { visible: dialog.hasVideo; key: "scaling"; fieldWidth: 180
                         options: [{ value: "fit", label: qsTr("Scale To Fit") }, { value: "fill", label: qsTr("Scale To Fill") }, { value: "stretch", label: qsTr("Stretch To Fill") }] }
                Label { visible: dialog.hasVideo; text: qsTr("Crop"); dim: true }
                RowLayout {
                    visible: dialog.hasVideo
                    spacing: 3
                    NumberField { key: "cropLeft"; suffix: "L"; high: 8000; fieldWidth: 44 }
                    NumberField { key: "cropTop"; suffix: "T"; high: 8000; fieldWidth: 44 }
                    NumberField { key: "cropRight"; suffix: "R"; high: 8000; fieldWidth: 44 }
                    NumberField { key: "cropBottom"; suffix: "B"; high: 8000; fieldWidth: 44 }
                }
            }
            Heading { text: qsTr("Summary") }
            Label {
                Layout.fillWidth: true
                text: {
                    const s = exporter.summary(dialog.presetId, dialog.settings(), dialog.seconds)
                    const base = dialog.matchSequence && dialog.hasVideo ? timeline.formatText : ""
                    return [base, s].filter(x => x !== "").join("  ·  ") + "  ·  " + timeline.timecode(Math.round(dialog.seconds * timeline.fps))
                }
                wrapMode: Text.WordWrap
            }
            Item { Layout.fillHeight: true }
        }
    }

    // A collapsible section with an optional on/off switch in its header.
    component Section: ColumnLayout {
        id: section
        property string title
        property string switchKey: ""
        property bool open: true
        default property alias content: body.data
        Layout.fillWidth: true
        spacing: 4
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            color: Style.header
            radius: 3
            Text {
                x: 8
                anchors.verticalCenter: parent.verticalCenter
                text: (section.open ? "▾  " : "▸  ") + section.title
                color: Style.text
                font.pixelSize: Style.body
                font.weight: Font.DemiBold
                renderType: Text.NativeRendering
            }
            MouseArea { anchors.fill: parent; onClicked: section.open = !section.open }
            PCheckBox {
                visible: section.switchKey !== ""
                anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                checked: section.switchKey !== "" && !!dialog.opts[section.switchKey]
                onToggled: dialog.set(section.switchKey, checked)
            }
        }
        ColumnLayout {
            id: body
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.bottomMargin: 6
            visible: section.open
            enabled: section.switchKey === "" || !!dialog.opts[section.switchKey]
            opacity: enabled ? 1 : 0.5
            spacing: 6
        }
    }
    // A label and its controls on one row.
    component Row2: RowLayout {
        property string label
        Layout.fillWidth: true
        spacing: 6
        Label { text: parent.label; Layout.preferredWidth: 130; dim: true; elide: Text.ElideRight }
    }
    // A menu bound to a settings key: options are [{value, label}].
    component Choice: PComboBox {
        property string key
        property var options: []
        property var fallback: ""
        property real fieldWidth: 170
        Layout.preferredWidth: fieldWidth
        boxed: true
        model: options.map(o => o.label)
        currentIndex: {
            const v = dialog.opts[key] === "" || dialog.opts[key] === undefined ? fallback : dialog.opts[key]
            return Math.max(0, options.findIndex(o => String(o.value) === String(v)))
        }
        onActivated: (index) => dialog.set(key, options[index].value)
    }
    component Toggle: PCheckBox {
        property string key
        checked: !!dialog.opts[key]
        onToggled: dialog.set(key, checked)
    }
    component NumberField: RowLayout {
        id: number
        property string key
        property string suffix
        property real low: 0
        property real high: 100
        property int decimals: 0
        property real fieldWidth: 56
        spacing: 3
        PTextField {
            Layout.preferredWidth: number.fieldWidth
            text: dialog.opts[number.key] !== undefined ? Number(dialog.opts[number.key]).toFixed(number.decimals) : ""
            validator: DoubleValidator { bottom: number.low; top: number.high }
            onEditingFinished: {
                const v = parseFloat(text)
                if (!isNaN(v)) dialog.set(number.key, Math.min(number.high, Math.max(number.low, v)))
            }
        }
        Label { visible: number.suffix !== ""; text: number.suffix; dim: true }
    }
    component Field: PTextField {
        property string key
        Layout.fillWidth: true
        text: dialog.opts[key] || ""
        onEditingFinished: dialog.set(key, text)
    }
    component Label: Text {
        property bool dim: false
        color: dim ? Style.textDim : Style.text
        font.pixelSize: Style.body
        renderType: Text.NativeRendering
    }
    component Heading: Text {
        Layout.topMargin: 4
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
            text: qsTr("Send to Media Encoder")
            enabled: timeline.duration > 0 && dialog.outputPath !== "" && dialog.presetId !== ""
            onClicked: { dialog.sendToQueue(); toast.show(qsTr("Queued %1").arg(dialog.outputPath.split("/").pop())) }
        },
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
