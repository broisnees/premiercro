import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Preferences, laid out like Premiere's: categories on the left, settings
// on the right. Every control writes straight to `prefs`, which saves and
// reaches the engine at once.
PDialog {
    id: dialog
    title: qsTr("Preferences")
    width: 860
    bodyHeight: 520
    property int category: 0
    readonly property var categories: [qsTr("General"), qsTr("Appearance"), qsTr("Audio"), qsTr("Audio Hardware"),
        qsTr("Auto Save"), qsTr("Graphics"), qsTr("Labels"), qsTr("Media"), qsTr("Media Cache"), qsTr("Memory"),
        qsTr("Playback"), qsTr("Timeline"), qsTr("Trim")]
    function open(index) {
        category = index === undefined ? 0 : index
        visible = true
    }

    component Row2: RowLayout {
        property string label
        default property alias control: holder.data
        Layout.fillWidth: true
        spacing: 12
        Text {
            Layout.preferredWidth: 230
            horizontalAlignment: Text.AlignRight
            text: parent.label
            color: Style.text
            font.family: Style.font
            font.pixelSize: Style.body
            wrapMode: Text.Wrap
            renderType: Text.NativeRendering
        }
        RowLayout { id: holder; Layout.fillWidth: true; spacing: 8 }
    }
    component Check: PCheckBox {
        property string key
        checked: prefs[key] === true
        onToggled: prefs.set(key, checked)
    }
    component NumberField: RowLayout {
        id: numberRoot
        property string key
        property real from: 0
        property real to: 1000
        property int decimals: 0
        property string suffix
        spacing: 6
        PTextField {
            Layout.preferredWidth: 80
            text: Number(prefs[numberRoot.key]).toFixed(numberRoot.decimals)
            validator: DoubleValidator { bottom: numberRoot.from; top: numberRoot.to }
            onEditingFinished: {
                const v = Math.min(numberRoot.to, Math.max(numberRoot.from, Number(text)))
                if (!isNaN(v)) prefs.set(numberRoot.key, numberRoot.decimals === 0 ? Math.round(v) : v)
            }
        }
        Text { text: numberRoot.suffix; color: Style.textDim; font.pixelSize: Style.body; renderType: Text.NativeRendering }
    }
    component Choice: PComboBox {
        property string key
        property var values: []
        property var labels: []
        Layout.preferredWidth: 220
        model: labels
        currentIndex: Math.max(0, values.indexOf(prefs[key]))
        onActivated: (index) => prefs.set(key, values[index])
    }
    component Heading: Text {
        Layout.topMargin: 8
        color: "white"
        font.family: Style.font
        font.pixelSize: Style.title
        font.weight: Font.DemiBold
        renderType: Text.NativeRendering
    }
    component Note: Text {
        Layout.fillWidth: true
        Layout.leftMargin: 242
        color: Style.textDim
        font.family: Style.font
        font.pixelSize: Style.small
        wrapMode: Text.Wrap
        renderType: Text.NativeRendering
    }

    RowLayout {
        anchors.fill: parent
        spacing: 12
        Rectangle {
            Layout.preferredWidth: 190
            Layout.fillHeight: true
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                anchors.fill: parent
                anchors.margins: 1
                model: dialog.categories
                delegate: Rectangle {
                    required property int index
                    required property string modelData
                    width: ListView.view.width
                    height: 26
                    color: index === dialog.category ? Style.accent : mouse.containsMouse ? Style.hover : "transparent"
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        x: 10
                        text: modelData
                        color: index === dialog.category ? "white" : Style.text
                        font.family: Style.font
                        font.pixelSize: Style.body
                        renderType: Text.NativeRendering
                    }
                    MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; onClicked: dialog.category = index }
                }
            }
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            StackLayout {
                width: parent.width
                currentIndex: dialog.category

                ColumnLayout { // General
                    spacing: 10
                    Row2 {
                        label: qsTr("Language:")
                        // Each language in its own name; the first follows Omarchy and the system.
                        PComboBox {
                            objectName: "languageChoice"
                            Layout.preferredWidth: 220
                            readonly property var codes: [""].concat(translator.languages.map(l => l.code))
                            model: [qsTr("Use System Language")].concat(translator.languages.map(l => l.name))
                            currentIndex: Math.max(0, codes.indexOf(prefs.generalLanguage))
                            onActivated: (index) => prefs.set("generalLanguage", codes[index])
                        }
                    }
                    Row2 { label: qsTr("At startup:"); Choice { key: "generalStartup"; values: ["home", "recent", "new"]; labels: [qsTr("Show Home"), qsTr("Open Most Recent"), qsTr("New Project")] } }
                    Row2 { label: qsTr("Bins, double-click:"); Choice { key: "generalBinDoubleClick"; values: ["source", "timeline"]; labels: [qsTr("Open in Source Monitor"), qsTr("Add to Timeline")] } }
                    Row2 { label: ""; Check { key: "generalTooltips"; text: qsTr("Show Tool Tips") } }
                    Row2 { label: ""; Check { key: "generalEventMessages"; text: qsTr("Show Event Indicator (status messages)") } }
                }
                ColumnLayout { // Appearance
                    spacing: 10
                    Row2 {
                        label: qsTr("Brightness:")
                        PSlider { Layout.preferredWidth: 220; from: -1; to: 2; stepSize: 1; value: prefs.appearanceBrightness; onMoved: prefs.set("appearanceBrightness", value) }
                        Text { text: [qsTr("Darkest"), qsTr("Default"), qsTr("Lighter"), qsTr("Lightest")][prefs.appearanceBrightness + 1]; color: Style.textDim; renderType: Text.NativeRendering }
                    }
                    Row2 { label: qsTr("Interactive controls:"); Choice { key: "appearanceHighlight"; values: ["blue", "accent"]; labels: [qsTr("Premiere Blue"), qsTr("Omarchy Accent")] } }
                    Row2 { label: qsTr("Interface font size:"); NumberField { key: "appearanceFontSize"; from: 10; to: 18; suffix: qsTr("px") } }
                }
                ColumnLayout { // Audio
                    spacing: 10
                    Row2 { label: qsTr("Automatch Time:"); NumberField { key: "audioAutomatchSeconds"; from: 0; to: 10; decimals: 1; suffix: qsTr("seconds") } }
                    Note { text: qsTr("How long a Touch fader takes to glide back to the recorded automation once you let go.") }
                    Row2 {
                        label: qsTr("5.1 Mixdown Type:")
                        Choice {
                            objectName: "mixdownChoice"
                            key: "audioMixdown"
                            values: ["front", "frontRear", "frontLfe", "all"]
                            labels: [qsTr("Front Only"), qsTr("Front + Rear"), qsTr("Front + LFE"), qsTr("Front + Rear + LFE")]
                        }
                    }
                    Row2 { label: ""; Check { key: "audioSourceMono"; text: qsTr("Sum multichannel outputs to mono in Source Monitor") } }
                    Row2 { label: ""; Check { key: "audioScrub"; text: qsTr("Play audio while scrubbing in Source and Program Monitors") } }
                    Row2 { label: ""; Check { key: "audioShuttlePitch"; text: qsTr("Maintain pitch while shuttling") } }
                    Row2 { label: ""; Check { key: "audioMuteInputRecording"; text: qsTr("Mute input during timeline recording") } }
                    Row2 { label: ""; Check { key: "audioWaveformsOnImport"; text: qsTr("Generate waveforms automatically during import") } }
                    Row2 { label: ""; Check { key: "audioRenderWithVideo"; text: qsTr("Render audio when rendering video") } }
                    Row2 { label: ""; Check { key: "audioExtendBuffer"; text: qsTr("Extend buffer for audio playback (fixes dropouts)") } }
                    Row2 { label: ""; Check { key: "audioAutoTag"; text: qsTr("Auto-tag audio types in the timeline") } }
                    Row2 { label: ""; Check { key: "audioOverrideTags"; enabled: prefs.audioAutoTag === true; text: qsTr("Always override audio tags") } }
                    Row2 { label: qsTr("Default audio transition duration:"); NumberField { key: "audioTransitionFrames"; from: 1; to: 600; suffix: qsTr("frames") } }
                    Row2 { label: qsTr("Audio meter range:"); Choice { key: "audioMeterRange"; values: [48, 60, 96]; labels: ["48 dB", "60 dB", "96 dB"] } }
                    Heading { text: qsTr("Automation Keyframe Optimization") }
                    Row2 { label: ""; Check { key: "audioThinLinear"; text: qsTr("Linear keyframe thinning") } }
                    Row2 {
                        label: ""
                        Check { key: "audioThinInterval"; text: qsTr("Minimum time interval thinning") }
                        NumberField { enabled: prefs.audioThinInterval === true; key: "audioThinIntervalMs"; from: 1; to: 2000; suffix: qsTr("ms") }
                    }
                    Row2 { label: qsTr("Large Volume Adjustment:"); NumberField { key: "audioLargeVolumeStep"; from: 1; to: 30; suffix: "dB" } }
                    Note { text: qsTr("How far Increase or Decrease Clip Volume Many (Shift+] and Shift+[) moves a clip.") }
                    Row2 {
                        label: qsTr("Audio Plug-in Manager:")
                        PButton { objectName: "pluginManagerButton"; text: qsTr("Audio Plug-in Manager…"); onClicked: pluginManager.open() }
                    }
                    AudioPluginManager { id: pluginManager; objectName: "pluginManager" }
                }
                ColumnLayout { // Audio Hardware
                    id: hardware
                    spacing: 10
                    // What the chosen output can do: its channels and rates.
                    readonly property var info: prefs.audioOutputInfo(prefs.audioDevice)
                    readonly property var rates: [44100, 48000, 88200, 96000, 176400, 192000].filter(r => r >= info.minRate && r <= info.maxRate)
                    Row2 {
                        label: qsTr("Device Class:")
                        Text { text: prefs.audioDeviceClass(); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
                    }
                    Note { text: qsTr("Qt Multimedia reaches the sound server through PulseAudio here, which PipeWire also serves. ALSA and JACK aren't offered by this Qt build.") }
                    Row2 {
                        label: qsTr("Default Input:")
                        PComboBox {
                            objectName: "inputChoice"
                            Layout.preferredWidth: 320
                            readonly property var inputs: prefs.audioInputs()
                            model: inputs.map(o => o.name)
                            currentIndex: Math.max(0, inputs.findIndex(o => o.id === prefs.audioInputDevice))
                            onActivated: (index) => prefs.set("audioInputDevice", inputs[index].id)
                        }
                    }
                    Row2 {
                        label: qsTr("Default Output:")
                        PComboBox {
                            Layout.preferredWidth: 320
                            readonly property var outputs: prefs.audioOutputs()
                            model: outputs.map(o => o.name)
                            currentIndex: Math.max(0, outputs.findIndex(o => o.id === prefs.audioDevice))
                            onActivated: (index) => prefs.set("audioDevice", outputs[index].id)
                        }
                    }
                    Row2 {
                        label: qsTr("Sample Rate:")
                        PComboBox {
                            objectName: "sampleRateChoice"
                            Layout.preferredWidth: 220
                            readonly property var rates: hardware.rates.length ? hardware.rates : [48000]
                            model: rates.map(r => qsTr("%1 kHz").arg(r / 1000))
                            currentIndex: Math.max(0, rates.indexOf(prefs.audioSampleRate))
                            onActivated: (index) => prefs.set("audioSampleRate", rates[index])
                        }
                    }
                    Note { text: qsTr("Sequences mix at 48 kHz; another device rate is converted on the way out. If the device refuses it, 48 kHz is used.") }
                    Row2 {
                        label: qsTr("Clock:")
                        Choice { key: "audioClock"; values: ["system", "device"]; labels: [qsTr("System Timer"), qsTr("Audio Device")] }
                    }
                    Note { text: qsTr("With Audio Device, the playhead follows the sound card's own clock, so picture never drifts from sound on long plays.") }
                    Row2 { label: qsTr("Latency (buffer):"); NumberField { key: "audioBufferMs"; from: 20; to: 500; suffix: qsTr("ms") } }
                    Note { text: qsTr("Smaller buffers keep picture and sound tighter; raise it if playback crackles.") }
                    Heading { text: qsTr("Output Mapping") }
                    Row2 {
                        label: qsTr("Map Output for:")
                        Text { text: hardware.info.name; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight; Layout.preferredWidth: 300; renderType: Text.NativeRendering }
                    }
                    Row2 {
                        label: qsTr("Device channels:")
                        PComboBox {
                            objectName: "channelsChoice"
                            Layout.preferredWidth: 220
                            readonly property var counts: { const list = []; for (let c = 2; c <= Math.min(8, hardware.info.channels); ++c) list.push(c); return list }
                            model: counts.map(c => c === 2 ? qsTr("2 (stereo)") : c === 6 ? qsTr("6 (5.1)") : c === 8 ? qsTr("8 (7.1)") : String(c))
                            currentIndex: Math.max(0, counts.indexOf(prefs.audioOutputChannels))
                            onActivated: (index) => {
                                prefs.set("audioOutputChannels", counts[index])
                                if (prefs.audioMapLeft >= counts[index]) prefs.set("audioMapLeft", 0)
                                if (prefs.audioMapRight >= counts[index]) prefs.set("audioMapRight", Math.min(1, counts[index] - 1))
                            }
                        }
                    }
                    Repeater {
                        model: [["audioMapLeft", qsTr("Sequence Left →")], ["audioMapRight", qsTr("Sequence Right →")]]
                        Row2 {
                            required property var modelData
                            label: modelData[1]
                            PComboBox {
                                objectName: modelData[0] + "Choice"
                                Layout.preferredWidth: 220
                                // Speaker names for the usual layouts, numbers beyond.
                                readonly property var names: [qsTr("Front Left"), qsTr("Front Right"), qsTr("Center"), qsTr("LFE"),
                                                              qsTr("Rear Left"), qsTr("Rear Right"), qsTr("Side Left"), qsTr("Side Right")]
                                model: { const list = [qsTr("None")]; for (let c = 0; c < prefs.audioOutputChannels; ++c) list.push(names[c] ? qsTr("%1: %2").arg(c + 1).arg(names[c]) : String(c + 1)); return list }
                                currentIndex: prefs[modelData[0]] + 1
                                onActivated: (index) => prefs.set(modelData[0], index - 1)
                            }
                        }
                    }
                }
                ColumnLayout { // Auto Save
                    spacing: 10
                    Row2 { label: ""; Check { key: "autosaveEnabled"; text: qsTr("Automatically save projects") } }
                    Row2 { label: qsTr("Automatically save every:"); NumberField { key: "autosaveMinutes"; from: 1; to: 240; suffix: qsTr("minutes") } }
                    Row2 { label: qsTr("Maximum project versions:"); NumberField { key: "autosaveMaxVersions"; from: 1; to: 500 } }
                    Note { text: qsTr("Versions go to a “Premiercro Auto-Save” folder next to the project.") }
                    Row2 { label: qsTr("Crash recovery snapshot every:"); NumberField { key: "autosaveRecoverySeconds"; from: 10; to: 600; suffix: qsTr("seconds") } }
                }
                ColumnLayout { // Graphics
                    spacing: 10
                    Row2 { label: qsTr("Preview renderer:"); Text { text: qsTr("GPU (%1)").arg(platformName === "wayland" || platformName === "xcb" ? "Vulkan/OpenGL" : platformName); color: Style.text; renderType: Text.NativeRendering } }
                    Row2 { label: ""; Check { key: "graphicsHardwareDecode"; text: qsTr("Hardware-accelerated decoding (NVDEC, VAAPI, VideoToolbox, D3D11)") } }
                    Row2 { label: ""; Check { key: "graphicsExportGpu"; text: qsTr("Render exports on the GPU") } }
                    Row2 {
                        label: qsTr("Default export format:")
                        PComboBox {
                            Layout.preferredWidth: 280
                            readonly property var presets: exporter.presets
                            model: presets.map(p => p.label)
                            currentIndex: Math.max(0, presets.findIndex(p => p.id === prefs.graphicsDefaultPreset))
                            onActivated: (index) => prefs.set("graphicsDefaultPreset", presets[index].id)
                        }
                    }
                }
                ColumnLayout { // Labels
                    spacing: 8
                    Repeater {
                        model: [["labelVideo", qsTr("Video:")], ["labelAudio", qsTr("Audio:")], ["labelTitle", qsTr("Titles:")], ["labelSequence", qsTr("Sequence:")]]
                        Row2 {
                            required property var modelData
                            label: modelData[1]
                            Rectangle { width: 16; height: 16; radius: 2; color: Style.labelColor(prefs[modelData[0]], "#888") }
                            PComboBox {
                                Layout.preferredWidth: 180
                                model: Style.labels.map(l => l.name)
                                currentIndex: prefs[modelData[0]]
                                onActivated: (index) => prefs.set(modelData[0], index)
                            }
                        }
                    }
                }
                ColumnLayout { // Media
                    spacing: 10
                    Row2 { label: qsTr("Default media scaling:"); Choice { key: "mediaScaling"; values: ["fit", "none"]; labels: [qsTr("Scale to Frame Size"), qsTr("None (native pixels)")] } }
                    Row2 { label: ""; Check { key: "mediaCreateProxies"; text: qsTr("Create proxies on import") } }
                    Row2 { label: qsTr("Proxy resolution:"); Choice { key: "mediaProxyHeight"; values: [360, 540, 720, 1080]; labels: ["640 × 360", "960 × 540", "1280 × 720", "1920 × 1080"] } }
                    Row2 { label: qsTr("Proxy format:"); Choice { key: "mediaProxyCodec"; values: ["h264", "prores"]; labels: [qsTr("H.264 (small files)"), qsTr("Apple ProRes 422 Proxy (light to play)")] } }
                    Row2 { label: ""; Check { key: "mediaImportFolders"; text: qsTr("Import the files inside dropped folders") } }
                }
                ColumnLayout { // Media Cache
                    spacing: 10
                    Row2 {
                        label: qsTr("Media cache location:")
                        PTextField { Layout.fillWidth: true; text: prefs.mediaCacheLocation; onEditingFinished: prefs.set("mediaCacheLocation", text) }
                    }
                    Row2 { label: qsTr("Cache size limit:"); NumberField { key: "mediaCacheMaxGb"; from: 1; to: 2000; suffix: "GB" } }
                    Row2 {
                        label: qsTr("In use:")
                        Text { id: used; text: (prefs.cacheSize() / 1e9).toFixed(2) + " GB"; color: Style.text; renderType: Text.NativeRendering }
                        PButton {
                            text: qsTr("Delete Cache Files")
                            onClicked: {
                                prefs.clearCache(false)
                                used.text = (prefs.cacheSize() / 1e9).toFixed(2) + " GB"
                            }
                        }
                        PButton {
                            text: qsTr("Delete Proxies Too")
                            onClicked: {
                                prefs.clearCache(true)
                                used.text = (prefs.cacheSize() / 1e9).toFixed(2) + " GB"
                            }
                        }
                    }
                }
                ColumnLayout { // Memory
                    spacing: 10
                    Row2 { label: qsTr("Open decoders kept in memory:"); NumberField { key: "memoryMaxDecoders"; from: 2; to: 64 } }
                    Note { text: qsTr("Each open decoder holds frame buffers (and GPU surfaces with hardware decoding). More keeps cutting between many clips quick; fewer uses less RAM.") }
                    Row2 { label: qsTr("Frames rendered ahead during playback:"); NumberField { key: "memoryPrefetchFrames"; from: 0; to: 60 } }
                    Row2 { label: qsTr("Thumbnails kept in memory:"); NumberField { key: "memoryThumbnailCache"; from: 50; to: 5000 } }
                }
                ColumnLayout { // Playback
                    spacing: 10
                    Row2 { label: qsTr("Preroll:"); NumberField { key: "playbackPreroll"; from: 0; to: 30; suffix: qsTr("seconds") } }
                    Row2 { label: qsTr("Postroll:"); NumberField { key: "playbackPostroll"; from: 0; to: 30; suffix: qsTr("seconds") } }
                    Row2 { label: qsTr("Step forward/back many:"); NumberField { key: "playbackStepLarge"; from: 2; to: 100; suffix: qsTr("frames") } }
                    Row2 { label: qsTr("Default playback resolution:"); Choice { key: "playbackResolution"; values: [1, 2, 4]; labels: [qsTr("Full"), qsTr("1/2"), qsTr("1/4")] } }
                    Row2 { label: ""; Check { key: "playbackLoop"; text: qsTr("Loop playback") } }
                }
                ColumnLayout { // Timeline
                    spacing: 10
                    Row2 { label: qsTr("Video transition default duration:"); NumberField { key: "timelineVideoTransitionFrames"; from: 1; to: 600; suffix: qsTr("frames") } }
                    Row2 { label: qsTr("Still image default duration:"); NumberField { key: "timelineStillSeconds"; from: 0.1; to: 600; decimals: 1; suffix: qsTr("seconds") } }
                    Row2 { label: qsTr("Timeline playback auto-scrolling:"); Choice { key: "timelineScroll"; values: ["page", "smooth", "none"]; labels: [qsTr("Page Scroll"), qsTr("Smooth Scroll"), qsTr("No Scroll")] } }
                    Row2 { label: qsTr("Default track height:"); NumberField { key: "timelineTrackHeight"; from: 24; to: 160; suffix: qsTr("px") } }
                    Row2 { label: ""; Check { key: "timelineSnapPlayhead"; text: qsTr("Snap playhead in Timeline when Snap is enabled") } }
                    Row2 { label: ""; Check { key: "timelineWaveforms"; text: qsTr("Show audio waveforms") } }
                }
                ColumnLayout { // Trim
                    spacing: 10
                    Row2 { label: qsTr("Large trim offset:"); NumberField { key: "trimLargeOffset"; from: 2; to: 100; suffix: qsTr("frames") } }
                }
            }
        }
    }
    footerLeft: PButton { text: qsTr("Reset…"); onClicked: { dialog.close(); resetDialog.open() } }
    buttons: PButton { text: qsTr("OK"); primary: true; onClicked: dialog.close() }
}
