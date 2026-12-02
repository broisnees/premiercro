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
    // A font family from those installed.
    component FontChoice: PComboBox {
        property string key
        readonly property var families: Qt.fontFamilies()
        Layout.preferredWidth: 220
        model: families
        currentIndex: Math.max(0, families.indexOf(prefs[key]))
        onActivated: (index) => prefs.set(key, families[index])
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
                    Row2 { label: qsTr("When opening a project:"); Choice { key: "generalOpenProject"; values: ["dialog", "home"]; labels: [qsTr("Show Open Dialog"), qsTr("Show Home")] } }
                    Row2 { label: qsTr("Bins, double-click:"); Choice { key: "generalBinDoubleClick"; values: ["source", "timeline"]; labels: [qsTr("Open in Source Monitor"), qsTr("Add to Timeline")] } }
                    Row2 { label: ""; Check { key: "generalTooltips"; text: qsTr("Show Tool Tips") } }
                    Row2 { label: ""; Check { key: "generalEventMessages"; text: qsTr("Show Event Indicator (status messages)") } }
                    Row2 { label: ""; Check { key: "generalLoadErrors"; text: qsTr("Show Project Load Error dialog") } }
                }
                ColumnLayout { // Appearance
                    spacing: 10
                    Row2 {
                        label: qsTr("Brightness:")
                        PSlider { Layout.preferredWidth: 220; from: -1; to: 2; stepSize: 1; value: prefs.appearanceBrightness; onMoved: prefs.set("appearanceBrightness", value) }
                        Text { text: [qsTr("Darkest"), qsTr("Default"), qsTr("Lighter"), qsTr("Lightest")][prefs.appearanceBrightness + 1]; color: Style.textDim; renderType: Text.NativeRendering }
                    }
                    Row2 { label: qsTr("Interactive controls:"); Choice { key: "appearanceHighlight"; values: ["blue", "accent"]; labels: [qsTr("Premiere Blue"), qsTr("Omarchy Accent")] } }
                    Row2 { label: qsTr("Contrast:"); Choice { key: "appearanceContrast"; values: ["low", "normal", "high"]; labels: [qsTr("Low Contrast"), qsTr("Normal"), qsTr("High Contrast")] } }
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
                    Row2 { label: ""; Check { key: "autosaveSaveProject"; text: qsTr("Auto Save also saves the current project") } }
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
                    Heading { text: qsTr("Text") }
                    Row2 { label: ""; Check { key: "graphicsLigatures"; text: qsTr("Ligatures") } }
                    Row2 { label: ""; Check { key: "graphicsHindiDigits"; text: qsTr("Hindi digits (Arabic-Indic numerals)") } }
                    Row2 { label: ""; Check { key: "graphicsSmartQuotes"; text: qsTr("Smart quotes") } }
                    Row2 { label: qsTr("Default paragraph direction:"); Choice { key: "graphicsDirection"; values: ["ltr", "rtl"]; labels: [qsTr("Left to right"), qsTr("Right to left")] } }
                    Row2 {
                        label: qsTr("Stroke line join:")
                        Choice { key: "graphicsTextJoin"; values: ["miter", "round", "bevel"]; labels: [qsTr("Miter"), qsTr("Round"), qsTr("Bevel")]; Layout.preferredWidth: 120 }
                        Text { text: qsTr("Miter limit:"); color: Style.textDim; visible: prefs.graphicsTextJoin === "miter"; renderType: Text.NativeRendering }
                        NumberField { key: "graphicsMiterLimit"; from: 1; to: 100; decimals: 1; visible: prefs.graphicsTextJoin === "miter" }
                    }
                    Row2 { label: qsTr("Stroke line cap:"); Choice { key: "graphicsTextCap"; values: ["butt", "round", "square"]; labels: [qsTr("Butt"), qsTr("Round"), qsTr("Square")] } }
                    Row2 { label: qsTr("Background fill:"); Choice { key: "graphicsBackgroundFill"; values: ["all", "perLine"]; labels: [qsTr("All lines"), qsTr("Per-line")] } }
                    Row2 { label: qsTr("Default text font:"); FontChoice { key: "graphicsDefaultFont" } }
                    Row2 { label: qsTr("Missing font replacement:"); FontChoice { key: "graphicsMissingFont" } }
                    Row2 { label: qsTr("Default emoji font:"); FontChoice { key: "graphicsEmojiFont" } }
                    Heading { text: qsTr("Shapes") }
                    Row2 { label: qsTr("Stroke line join:"); Choice { key: "graphicsShapeJoin"; values: ["miter", "round", "bevel"]; labels: [qsTr("Miter"), qsTr("Round"), qsTr("Bevel")] } }
                    Row2 { label: qsTr("Stroke line cap:"); Choice { key: "graphicsShapeCap"; values: ["butt", "round", "square"]; labels: [qsTr("Butt"), qsTr("Round"), qsTr("Square")] } }
                    Heading { text: qsTr("Closed Captions") }
                    Row2 { label: qsTr("Default caption font:"); FontChoice { key: "graphicsCaptionFont" } }
                }
                ColumnLayout { // Labels
                    spacing: 6
                    // Label Colors: each of the sixteen renamed and recolored.
                    function setAt(key, index, value) {
                        const list = (prefs[key] || []).slice()
                        while (list.length < 16)
                            list.push("")
                        list[index] = value
                        prefs.set(key, list.every(v => v === "") ? [] : list)
                    }
                    Heading { text: qsTr("Label Colors") }
                    GridLayout {
                        id: labelGrid
                        columns: 2
                        columnSpacing: 18
                        rowSpacing: 4
                        Repeater {
                            model: 16
                            RowLayout {
                                required property int index
                                spacing: 6
                                ColorSwatch {
                                    value: Style.labels[index].color
                                    onEdited: (v) => labelGrid.parent.setAt("labelColors", index, v === Style.builtInLabels[index].color ? "" : v)
                                }
                                PTextField {
                                    objectName: "labelName" + index
                                    Layout.preferredWidth: 150
                                    text: Style.labels[index].name
                                    onEditingFinished: labelGrid.parent.setAt("labelNames", index, text === Style.builtInLabels[index].name ? "" : text)
                                }
                            }
                        }
                    }
                    Heading { text: qsTr("Label Defaults") }
                    Repeater {
                        model: [["labelBin", qsTr("Bin:")], ["labelSequence", qsTr("Sequence:")], ["labelVideo", qsTr("Video:")],
                                ["labelAudio", qsTr("Audio:")], ["labelMovie", qsTr("Movie:")], ["labelStill", qsTr("Still:")],
                                ["labelTitle", qsTr("Graphics and titles:")], ["labelAdjustment", qsTr("Adjustment layer:")]]
                        Row2 {
                            required property var modelData
                            label: modelData[1]
                            Rectangle { width: 16; height: 16; radius: 2; color: Style.labelColor(prefs[modelData[0]], "transparent"); border.color: "#555" }
                            PComboBox {
                                Layout.preferredWidth: 180
                                model: [qsTr("None (kind's own color)")].concat(Style.labels.map(l => l.name))
                                currentIndex: prefs[modelData[0]] + 1
                                onActivated: (index) => prefs.set(modelData[0], index - 1)
                            }
                        }
                    }
                    Heading { text: qsTr("Label Color Presets") }
                    Row2 {
                        label: qsTr("Preset:")
                        PComboBox {
                            id: labelPresetChoice
                            Layout.preferredWidth: 180
                            property var names: prefs.labelPresets()
                            model: names.length > 0 ? names : [qsTr("(none saved)")]
                            enabled: names.length > 0
                        }
                        PButton { text: qsTr("Apply"); enabled: labelPresetChoice.names.length > 0; onClicked: prefs.loadLabelPreset(labelPresetChoice.names[labelPresetChoice.currentIndex]) }
                    }
                    Row2 {
                        label: ""
                        PButton {
                            text: qsTr("Save Preset…")
                            onClicked: prompt.ask(qsTr("Save Label Color Preset"), qsTr("My Labels"), (name) => {
                                if (prefs.saveLabelPreset(name))
                                    labelPresetChoice.names = prefs.labelPresets()
                            })
                        }
                        PButton { text: qsTr("Import…"); onClicked: win.openFiles("labelPreset", qsTr("Import Label Color Preset"), false, qsTr("Label presets"), ["*.json"]) }
                        PButton { text: qsTr("Open Folder"); onClicked: Qt.openUrlExternally("file://" + prefs.labelPresetFolder()) }
                        PButton { text: qsTr("Reset Labels"); onClicked: prefs.resetKeys(["labelNames", "labelColors", "labelBin", "labelSequence", "labelVideo", "labelAudio", "labelMovie", "labelStill", "labelTitle", "labelAdjustment"]) }
                    }
                }
                ColumnLayout { // Media
                    spacing: 10
                    Row2 { label: qsTr("Default media scaling:"); Choice { key: "mediaScaling"; values: ["fit", "none"]; labels: [qsTr("Scale to Frame Size"), qsTr("None (native pixels)")] } }
                    Row2 { label: qsTr("Timecode:"); Choice { key: "mediaTimecode"; values: ["source", "generate"]; labels: [qsTr("Use Media Source"), qsTr("Generate (start at 00:00:00:00)")] } }
                    Row2 { label: ""; Check { key: "mediaCreateProxies"; text: qsTr("Create proxies on import") } }
                    Row2 { label: qsTr("Proxy resolution:"); Choice { key: "mediaProxyHeight"; values: [360, 540, 720, 1080]; labels: ["640 × 360", "960 × 540", "1280 × 720", "1920 × 1080"] } }
                    Row2 { label: qsTr("Proxy format:"); Choice { key: "mediaProxyCodec"; values: ["h264", "prores"]; labels: [qsTr("H.264 (small files)"), qsTr("Apple ProRes 422 Proxy (light to play)")] } }
                    Row2 { label: ""; Check { key: "mediaImportFolders"; text: qsTr("Import the files inside dropped folders") } }
                    Heading { text: qsTr("Growing Files") }
                    Row2 { label: ""; Check { key: "mediaGrowingRefresh"; text: qsTr("Automatically refresh growing files") } }
                    Row2 { label: qsTr("Refresh growing files every:"); enabled: prefs.mediaGrowingRefresh; NumberField { key: "mediaGrowingSeconds"; from: 1; to: 3600; suffix: qsTr("seconds") } }
                    Row2 { label: ""; Check { key: "mediaGrowingResume"; text: qsTr("Automatically resume playback for growing files in Source monitor") } }
                }
                ColumnLayout { // Media Cache
                    spacing: 10
                    Row2 {
                        label: qsTr("Media cache location:")
                        PTextField { Layout.fillWidth: true; text: prefs.mediaCacheLocation; onEditingFinished: prefs.set("mediaCacheLocation", text) }
                    }
                    Row2 { label: qsTr("Media cache management:"); Choice { key: "mediaCacheManage"; values: ["never", "age", "size"]; labels: [qsTr("Do not automatically delete cache files"), qsTr("Delete cache files older than…"), qsTr("Delete oldest files over the size limit")]; Layout.preferredWidth: 300 } }
                    Row2 { label: qsTr("Delete files older than:"); enabled: prefs.mediaCacheManage === "age"; NumberField { key: "mediaCacheMaxDays"; from: 1; to: 3650; suffix: qsTr("days") } }
                    Row2 { label: qsTr("Cache size limit:"); enabled: prefs.mediaCacheManage === "size"; NumberField { key: "mediaCacheMaxGb"; from: 1; to: 2000; suffix: "GB" } }
                    Note { text: qsTr("Waveform and thumbnail files are what gets deleted; proxies and render previews stay until you delete them below.") }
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
                    Row2 { label: qsTr("Optimize rendering for:"); Choice { key: "memoryOptimize"; values: ["performance", "memory"]; labels: [qsTr("Performance"), qsTr("Memory")] } }
                    Note { text: qsTr("Memory caps open decoders at four and read-ahead at two frames, whatever the numbers above say.") }
                }
                ColumnLayout { // Playback
                    spacing: 10
                    Row2 { label: qsTr("Preroll:"); NumberField { key: "playbackPreroll"; from: 0; to: 30; suffix: qsTr("seconds") } }
                    Row2 { label: qsTr("Postroll:"); NumberField { key: "playbackPostroll"; from: 0; to: 30; suffix: qsTr("seconds") } }
                    Row2 { label: qsTr("Step forward/back many:"); NumberField { key: "playbackStepLarge"; from: 2; to: 100; suffix: qsTr("frames") } }
                    Row2 { label: qsTr("Default playback resolution:"); Choice { key: "playbackResolution"; values: [1, 2, 4]; labels: [qsTr("Full"), qsTr("1/2"), qsTr("1/4")] } }
                    Row2 { label: ""; Check { key: "playbackLoop"; text: qsTr("Loop playback") } }
                    Row2 { label: qsTr("Audio offset:"); NumberField { key: "playbackAudioOffsetMs"; from: -1000; to: 1000; suffix: qsTr("ms") } }
                    Note { text: qsTr("How late your speakers or headphones play sound (Bluetooth often 150–250 ms); the picture waits that long to stay in sync.") }
                    Row2 { label: ""; PCheckBox { checked: prefs.playbackBackgroundVideo === false; onToggled: prefs.set("playbackBackgroundVideo", !checked); text: qsTr("Disable video output when in the background") } }
                }
                ColumnLayout { // Timeline
                    spacing: 8
                    Row2 { label: qsTr("Video transition default duration:"); NumberField { key: "timelineVideoTransitionFrames"; from: 1; to: 600; suffix: qsTr("frames") } }
                    Row2 { label: qsTr("Still image default duration:"); NumberField { key: "timelineStillSeconds"; from: 0.1; to: 600; decimals: 1; suffix: qsTr("seconds") } }
                    Row2 { label: qsTr("Timeline playback auto-scrolling:"); Choice { key: "timelineScroll"; values: ["page", "smooth", "none"]; labels: [qsTr("Page Scroll"), qsTr("Smooth Scroll"), qsTr("No Scroll")] } }
                    Row2 { label: qsTr("Timeline mouse scrolling:"); Choice { objectName: "mouseScroll"; key: "timelineMouseScroll"; values: ["horizontal", "vertical"]; labels: [qsTr("Horizontal"), qsTr("Vertical")] } }
                    Row2 { label: qsTr("Stereo media, default audio tracks:"); Choice { key: "timelineStereoMedia"; values: ["file", "mono"]; labels: [qsTr("Use File (one stereo clip)"), qsTr("Mono (a clip per channel)")] } }
                    Row2 { label: qsTr("Default track height:"); NumberField { key: "timelineTrackHeight"; from: 24; to: 160; suffix: qsTr("px") } }
                    Row2 { label: ""; Check { key: "timelineFocusAfterEdit"; text: qsTr("Set focus on the Timeline when performing Insert/Overwrite edits") } }
                    Row2 { label: ""; Check { key: "timelineSnapPlayhead"; text: qsTr("Snap playhead in Timeline when Snap is enabled") } }
                    Row2 { label: ""; Check { key: "timelineReturnToStart"; text: qsTr("At playback end, return to beginning when restarting playback") } }
                    Row2 { label: ""; Check { key: "timelineOutOfSync"; text: qsTr("Display out of sync indicators for unlinked clips") } }
                    Row2 { label: ""; Check { key: "timelinePlayAfterRender"; text: qsTr("Play after rendering previews") } }
                    Row2 { label: ""; Check { key: "timelineMismatchWarning"; text: qsTr("Show Clip Mismatch Warning dialog") } }
                    Row2 { label: ""; Check { key: "timelineMatchFrameIn"; text: qsTr("Match frame sets in point") } }
                    Row2 { label: ""; Check { key: "timelineRestoreSequences"; text: qsTr("Restore open sequences when opening projects") } }
                    Row2 { label: ""; Check { key: "timelineAutoTracks"; text: qsTr("Add tracks automatically when editing source clips onto the Timeline") } }
                    Row2 { label: ""; Check { key: "timelineWaveforms"; text: qsTr("Show audio waveforms") } }
                    Row2 { label: ""; PButton { text: qsTr("Reset Fit Clip Dialog"); enabled: prefs.timelineFitClip !== ""; onClicked: prefs.set("timelineFitClip", "") } }
                }
                ColumnLayout { // Trim
                    spacing: 10
                    Row2 { label: qsTr("Large trim offset:"); NumberField { key: "trimLargeOffset"; from: 2; to: 100; suffix: qsTr("frames") } }
                    Row2 { label: ""; Check { key: "trimNoModifier"; text: qsTr("Allow Selection tool to choose Roll and Ripple trims without modifier key") } }
                    Row2 { label: ""; Check { key: "trimShiftOverlapping"; text: qsTr("Shift clips that overlap trim point during ripple trimming") } }
                    Row2 { label: ""; Check { key: "trimAddEdits"; text: qsTr("Ripple trim adds edits to keep both sides of trim in sync") } }
                    Note { text: qsTr("Ripple trims move sync-locked tracks along. A clip on such a track that straddles the trim point is shifted with the first option, or cut at the trim point with the second; with neither it stays and limits the trim.") }
                    Row2 { label: ""; Check { key: "trimLoopFromPlayhead"; text: qsTr("Playhead position determines trim monitor loop playback") } }
                }
            }
        }
    }
    footerLeft: PButton { text: qsTr("Reset…"); onClicked: { dialog.close(); resetDialog.open() } }
    buttons: PButton { text: qsTr("OK"); primary: true; onClicked: dialog.close() }
}
