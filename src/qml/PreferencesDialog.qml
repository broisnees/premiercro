import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Preferences, laid out like Premiere's: categories on the left, settings
// on the right, in Premiere's order. Every control writes straight to
// `prefs`, which saves and reaches the engine at once.
PDialog {
    id: dialog
    title: qsTr("Preferences")
    width: 900
    bodyHeight: 560
    property int category: 0
    readonly property var categories: [qsTr("General"), qsTr("Appearance"), qsTr("Audio"), qsTr("Audio Hardware"),
        qsTr("Auto Save"), qsTr("Color"), qsTr("Graphics"), qsTr("Labels"), qsTr("Media"),
        qsTr("Media Analysis & Transcription"), qsTr("Media Cache"), qsTr("Memory"), qsTr("Playback"),
        qsTr("Timeline"), qsTr("Trim")]
    // Untranslated names, for openNamed() from code.
    readonly property var keys: ["General", "Appearance", "Audio", "Audio Hardware", "Auto Save", "Color", "Graphics",
        "Labels", "Media", "Media Analysis & Transcription", "Media Cache", "Memory", "Playback", "Timeline", "Trim"]
    function open(index) {
        category = index === undefined ? 0 : Math.max(0, Math.min(categories.length - 1, index))
        visible = true
    }
    function openNamed(name) { open(Math.max(0, keys.indexOf(name))) }

    // Units shown for audio times (Project Settings > General > Audio
    // Display Format).
    readonly property bool audioInMs: timeline.audioDisplayFormat === "ms"

    component Row2: RowLayout {
        property string label
        default property alias control: holder.data
        Layout.fillWidth: true
        spacing: 12
        Text {
            Layout.preferredWidth: 220
            horizontalAlignment: Text.AlignRight
            text: parent.label
            color: parent.enabled ? Style.text : Style.textFaint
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
        Layout.preferredWidth: 240
        model: labels
        currentIndex: Math.max(0, values.findIndex(v => String(v) === String(prefs[key])))
        onActivated: (index) => prefs.set(key, values[index])
    }
    // A font family from those installed.
    component FontChoice: PComboBox {
        property string key
        readonly property var families: Qt.fontFamilies()
        Layout.preferredWidth: 240
        model: families
        currentIndex: Math.max(0, families.indexOf(prefs[key]))
        onActivated: (index) => prefs.set(key, families[index])
    }
    component Heading: Text {
        Layout.topMargin: 8
        color: Style.strong
        font.family: Style.font
        font.pixelSize: Style.title
        font.weight: Font.DemiBold
        renderType: Text.NativeRendering
    }
    component Note: Text {
        Layout.fillWidth: true
        Layout.leftMargin: 232
        color: Style.textDim
        font.family: Style.font
        font.pixelSize: Style.small
        wrapMode: Text.Wrap
        renderType: Text.NativeRendering
    }
    component Value: Text {
        color: Style.text
        font.family: Style.font
        font.pixelSize: Style.body
        renderType: Text.NativeRendering
    }
    // A duration in frames or seconds (Timeline's unit combos). Switching
    // the unit converts the number so the duration stays the same.
    component UnitDuration: RowLayout {
        id: unitRoot
        property string key
        property string unitKey
        spacing: 8
        readonly property bool seconds: prefs[unitKey] === "seconds"
        NumberField { key: unitRoot.key; from: unitRoot.seconds ? 0.04 : 1; to: unitRoot.seconds ? 600 : 18000; decimals: unitRoot.seconds ? 2 : 0 }
        PComboBox {
            objectName: unitRoot.unitKey
            Layout.preferredWidth: 110
            model: [qsTr("Frames"), qsTr("Seconds")]
            currentIndex: unitRoot.seconds ? 1 : 0
            onActivated: (index) => {
                const toSeconds = index === 1
                if (toSeconds === unitRoot.seconds)
                    return
                const fps = Math.max(1, timeline.fps)
                const v = Number(prefs[unitRoot.key])
                prefs.set(unitRoot.key, toSeconds ? Math.round(v / fps * 100) / 100 : Math.max(1, Math.round(v * fps)))
                prefs.set(unitRoot.unitKey, toSeconds ? "seconds" : "frames")
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 12
        Rectangle {
            Layout.preferredWidth: 210
            Layout.fillHeight: true
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                WheelScroller {}
                objectName: "preferenceCategories"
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
                        width: parent.width - 16
                        elide: Text.ElideRight
                        text: modelData
                        color: index === dialog.category ? Style.accentText : Style.text
                        font.family: Style.font
                        font.pixelSize: Style.body
                        renderType: Text.NativeRendering
                    }
                    MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; onClicked: dialog.category = index }
                }
            }
        }
        ScrollView {
            id: pageScroll
            objectName: "prefPageScroll"
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            // Only the shown page sets the scroll height (StackLayout alone
            // takes the tallest page's), and each page opens at its top.
            contentHeight: pages.children[pages.currentIndex] ? pages.children[pages.currentIndex].implicitHeight : 0
            Connections {
                target: dialog
                function onCategoryChanged() { pageScroll.contentItem.contentY = 0 }
            }
            StackLayout {
                id: pages
                width: parent.width
                height: pageScroll.contentHeight
                currentIndex: dialog.category

                ColumnLayout { // General
                    spacing: 10
                    Row2 {
                        label: qsTr("Language:")
                        // Each language in its own name; the first follows Omarchy and the system.
                        PComboBox {
                            objectName: "languageChoice"
                            Layout.preferredWidth: 240
                            readonly property var codes: [""].concat(translator.languages.map(l => l.code))
                            model: [qsTr("Use System Language")].concat(translator.languages.map(l => l.name))
                            currentIndex: Math.max(0, codes.indexOf(prefs.generalLanguage))
                            onActivated: (index) => prefs.set("generalLanguage", codes[index])
                        }
                    }
                    Row2 { label: qsTr("At startup:"); Choice { key: "generalStartup"; values: ["home", "recent", "new"]; labels: [qsTr("Show Home"), qsTr("Open Most Recent"), qsTr("New Project")] } }
                    Row2 { label: qsTr("When opening a project:"); Choice { key: "generalOpenProject"; values: ["dialog", "home"]; labels: [qsTr("Show Open Dialog"), qsTr("Show Home")] } }
                    Row2 { label: qsTr("Media, double-click:"); Choice { key: "generalBinDoubleClick"; values: ["source", "timeline"]; labels: [qsTr("Open in Source Monitor"), qsTr("Add to Timeline")] } }
                    Heading { text: qsTr("Bins") }
                    Row2 { label: qsTr("Double-click:"); Choice { objectName: "binOpen"; key: "generalBinOpen"; values: ["place", "tab", "window"]; labels: [qsTr("Open in place"), qsTr("Open in new tab"), qsTr("Open in new window")] } }
                    Row2 { label: qsTr("+ Ctrl:"); Choice { key: "generalBinOpenCtrl"; values: ["place", "tab", "window"]; labels: [qsTr("Open in place"), qsTr("Open in new tab"), qsTr("Open in new window")] } }
                    Row2 { label: qsTr("+ Alt:"); Choice { key: "generalBinOpenAlt"; values: ["place", "tab", "window"]; labels: [qsTr("Open in place"), qsTr("Open in new tab"), qsTr("Open in new window")] } }
                    Heading { text: qsTr("Projects") }
                    Row2 { label: qsTr("Open:"); Choice { key: "generalProjectOpen"; values: ["here", "window"]; labels: [qsTr("Open in this window"), qsTr("Open in new window")] } }
                    Row2 { label: qsTr("+ Alt:"); Choice { key: "generalProjectOpenAlt"; values: ["here", "window"]; labels: [qsTr("Open in this window"), qsTr("Open in new window")] } }
                    Note { text: qsTr("A new window is a second A1Edit with that project; each project is open in one window at a time.") }
                    Row2 { label: ""; Check { key: "generalEventMessages"; text: qsTr("Show Event Indicator (status messages)") } }
                    Row2 { label: ""; Check { key: "generalTooltips"; text: qsTr("Show Tool Tips") } }
                    Row2 { label: ""; Check { enabled: prefs.generalTooltips === true; key: "generalRichTooltips"; text: qsTr("Enable rich tooltips (with keyboard shortcuts)") } }
                    Row2 { label: ""; Check { key: "generalWorkspaceResetWarning"; text: qsTr("Show warning dialog on workspace reset") } }
                    Row2 { label: ""; Check { key: "generalCompatibilityCheck"; text: qsTr("Show system compatibility issues at startup") } }
                    Row2 { label: ""; Check { key: "generalLoadErrors"; text: qsTr("Show Project Load Error dialog") } }
                    Row2 { label: ""; Check { key: "generalProjectTabLabels"; text: qsTr("Show “Project:” and “Bin:” labels in project tab names") } }
                    Row2 { label: ""; Check { key: "generalMaskTrackerPreview"; text: qsTr("Show mask tracker preview while tracking") } }
                }
                ColumnLayout { // Appearance
                    spacing: 10
                    Heading { text: qsTr("Color Theme") }
                    RowLayout {
                        Layout.leftMargin: 20
                        spacing: 16
                        Repeater {
                            model: [["darkest", qsTr("Darkest"), "#0f0f0f", "#1d1d1d", "#e6e6e6"],
                                    ["dark", qsTr("Dark"), "#121212", "#232323", "#ececec"],
                                    ["light", qsTr("Light"), "#dcdcdc", "#f4f4f4", "#1c1c1c"]]
                            ColumnLayout {
                                required property var modelData
                                spacing: 6
                                Rectangle {
                                    objectName: "theme_" + parent.modelData[0]
                                    implicitWidth: 150
                                    implicitHeight: 92
                                    radius: 6
                                    color: parent.modelData[2]
                                    border.width: prefs.appearanceTheme === parent.modelData[0] ? 2 : 1
                                    border.color: prefs.appearanceTheme === parent.modelData[0] ? Style.accent : Style.fieldBorder
                                    // A miniature of the panels in that theme.
                                    Rectangle { x: 10; y: 10; width: 60; height: parent.height - 20; radius: 3; color: parent.parent.modelData[3] }
                                    Rectangle { x: 76; y: 10; width: parent.width - 86; height: 34; radius: 3; color: parent.parent.modelData[3] }
                                    Rectangle { x: 76; y: 50; width: parent.width - 86; height: parent.height - 60; radius: 3; color: parent.parent.modelData[3] }
                                    Repeater {
                                        model: 3
                                        Rectangle { required property int index; x: 16; y: 18 + index * 12; width: 40 - index * 8; height: 4; radius: 2; color: parent.parent.modelData[4]; opacity: 0.6 }
                                    }
                                    Rectangle { x: 82; y: 58; width: 34; height: 8; radius: 2; color: "#1e4a65" }
                                    Rectangle { x: 118; y: 58; width: 18; height: 8; radius: 2; color: "#355517" }
                                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: prefs.set("appearanceTheme", parent.parent.modelData[0]) }
                                }
                                Value { Layout.alignment: Qt.AlignHCenter; text: parent.modelData[1] }
                            }
                        }
                    }
                    Row2 {
                        label: qsTr("Brightness:")
                        enabled: prefs.appearanceTheme !== "light"
                        PSlider { Layout.preferredWidth: 220; from: -1; to: 2; stepSize: 1; value: prefs.appearanceBrightness; onMoved: prefs.set("appearanceBrightness", value) }
                        Text { text: [qsTr("Darker"), qsTr("Default"), qsTr("Lighter"), qsTr("Lightest")][prefs.appearanceBrightness + 1]; color: Style.textDim; renderType: Text.NativeRendering }
                    }
                    Row2 { label: qsTr("Interactive controls:"); Choice { key: "appearanceHighlight"; values: ["blue", "accent"]; labels: [qsTr("Premiere Blue"), qsTr("Omarchy Accent")] } }
                    Row2 {
                        label: ""
                        PCheckBox {
                            objectName: "accessibleContrast"
                            text: qsTr("Accessible color contrast")
                            checked: prefs.appearanceContrast === "high"
                            onToggled: prefs.set("appearanceContrast", checked ? "high" : "normal")
                        }
                    }
                    Note { text: qsTr("Raises the contrast of text, lines and field borders against the panels.") }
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
                            labels: [qsTr("Front Only"), qsTr("Front + Rear Surround"), qsTr("Front + LFE"), qsTr("Front + Rear Surround + LFE")]
                        }
                    }
                    Row2 { label: ""; Check { key: "audioSourceMono"; text: qsTr("Sum multichannel outputs to mono in Source Monitor") } }
                    Row2 { label: ""; Check { key: "audioScrub"; text: qsTr("Play audio while scrubbing in Source and Program Monitors") } }
                    Row2 { label: ""; Check { key: "audioShuttlePitch"; text: qsTr("Maintain pitch while shuttling") } }
                    Row2 { label: ""; Check { key: "audioMuteInputRecording"; text: qsTr("Mute input during timeline recording") } }
                    Row2 { label: ""; Check { key: "audioWaveformsOnImport"; text: qsTr("Automatic audio waveform generation") } }
                    Row2 { label: ""; Check { key: "audioMultithreadWaveforms"; text: qsTr("Use multithreaded waveform generation") } }
                    Row2 { label: ""; Check { key: "audioRenderWithVideo"; text: qsTr("Render audio when rendering video") } }
                    Row2 { label: ""; Check { key: "audioExtendBuffer"; text: qsTr("Extend buffer for audio playback (fixes dropouts)") } }
                    Row2 { label: ""; Check { key: "audioAutoTag"; text: qsTr("Auto-tag audio types in the timeline") } }
                    Row2 { label: ""; Check { key: "audioOverrideTags"; enabled: prefs.audioAutoTag === true; text: qsTr("Always override audio tags") } }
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
                    Heading { text: qsTr("Edit in Audio Editor") }
                    Row2 {
                        label: qsTr("Render files to:")
                        Choice { key: "audioEditorRenderTo"; values: ["original", "scratch"]; labels: [qsTr("Original media location"), qsTr("Captured Audio scratch disk")] }
                    }
                    Row2 {
                        label: qsTr("Audio editor:")
                        PTextField {
                            Layout.preferredWidth: 240
                            placeholderText: prefs.findProgram(["audacity", "tenacity", "ocenaudio"]) || qsTr("System default for WAV")
                            text: prefs.audioEditorCommand
                            onEditingFinished: prefs.set("audioEditorCommand", text.trim())
                        }
                    }
                    Note { text: qsTr("Edit in Audio Editor renders the clip's span to a WAV, opens it there, and the clip switches to that file; saving in the editor updates it.") }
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
                    // ALSA's plug layer resamples and remaps anything; JACK runs at its server's rate.
                    // Asked of the device only while Preferences is open.
                    readonly property var info: nativeClass ? {"channels": 8, "minRate": 44100, "maxRate": 192000, "name": ""}
                                              : !dialog.visible ? {"channels": 2, "minRate": 44100, "maxRate": 48000, "name": ""}
                                              : prefs.audioOutputInfo(prefs.audioDevice)
                    readonly property var rates: [44100, 48000, 88200, 96000, 176400, 192000].filter(r => r >= info.minRate && r <= info.maxRate)
                    // The rate the buffer size is counted in.
                    readonly property int rate: prefs.audioForceDocumentRate ? 48000 : prefs.audioSampleRate
                    // pulse goes through Qt Multimedia; alsa and jack are driven directly.
                    readonly property string deviceClass: prefs.audioClass || "pulse"
                    readonly property bool nativeClass: deviceClass === "alsa" || deviceClass === "jack"
                    Row2 {
                        label: qsTr("Device Class:")
                        PComboBox {
                            objectName: "deviceClassChoice"
                            Layout.preferredWidth: 340
                            // Device lists are asked of the system only while
                            // Preferences is open: enumerating them took seconds
                            // at startup for a closed dialog.
                            readonly property var classes: dialog.visible ? program.audioDeviceClasses() : []
                            model: classes.map(c => c.available ? c.name : qsTr("%1 (not installed)").arg(c.name))
                            currentIndex: Math.max(0, classes.findIndex(c => c.id === hardware.deviceClass))
                            onActivated: (index) => {
                                if (!classes[index].available || classes[index].id === hardware.deviceClass) {
                                    currentIndex = Qt.binding(() => Math.max(0, classes.findIndex(c => c.id === hardware.deviceClass)))
                                    return
                                }
                                // Device ids belong to a class: start from its default.
                                prefs.set("audioDevice", "")
                                prefs.set("audioClass", classes[index].id)
                            }
                        }
                    }
                    Note {
                        text: hardware.deviceClass === "alsa" ? qsTr("ALSA plays straight to the sound card (or an ALSA plugin such as dmix), bypassing the sound server, at the rate and channels below.")
                            : hardware.deviceClass === "jack" ? qsTr("JACK plays through the running JACK server at its rate and period; A1Edit's ports connect to the playback ports chosen below.")
                            : qsTr("%1: Qt Multimedia reaches the sound server through PulseAudio, which PipeWire also serves.").arg(prefs.audioDeviceClass())
                    }
                    Row2 {
                        label: qsTr("Default Input:")
                        PComboBox {
                            objectName: "inputChoice"
                            Layout.preferredWidth: 340
                            readonly property var inputs: dialog.visible ? prefs.audioInputs() : []
                            model: inputs.map(o => o.name)
                            currentIndex: Math.max(0, inputs.findIndex(o => o.id === prefs.audioInputDevice))
                            onActivated: (index) => prefs.set("audioInputDevice", inputs[index].id)
                        }
                    }
                    Row2 {
                        label: qsTr("Default Output:")
                        PComboBox {
                            objectName: "outputChoice"
                            Layout.preferredWidth: 340
                            readonly property var outputs: !dialog.visible ? [] : hardware.nativeClass ? program.audioDevices(hardware.deviceClass) : prefs.audioOutputs()
                            model: outputs.map(o => o.name)
                            currentIndex: Math.max(0, outputs.findIndex(o => o.id === prefs.audioDevice))
                            onActivated: (index) => prefs.set("audioDevice", outputs[index].id)
                        }
                    }
                    Row2 {
                        label: qsTr("Master Clock:")
                        Choice { key: "audioClock"; values: ["system", "device"]; labels: [qsTr("System Timer"), qsTr("Audio Device")] }
                    }
                    Note { text: qsTr("With Audio Device, the playhead follows the sound card's own clock, so picture never drifts from sound on long plays.") }
                    Row2 {
                        label: qsTr("I/O Buffer Size:")
                        PComboBox {
                            objectName: "bufferChoice"
                            Layout.preferredWidth: 160
                            readonly property var sizes: [256, 512, 1024, 2048, 4096, 8192, 16384]
                            readonly property int current: Math.round(prefs.audioBufferMs * hardware.rate / 1000)
                            model: sizes.map(s => qsTr("%1 Samples").arg(s))
                            // The nearest size to the stored latency.
                            currentIndex: { let best = 0; for (let i = 1; i < sizes.length; ++i) if (Math.abs(sizes[i] - current) < Math.abs(sizes[best] - current)) best = i; return best }
                            onActivated: (index) => prefs.set("audioBufferMs", Math.max(5, Math.round(sizes[index] * 1000 / hardware.rate)))
                        }
                        Text { text: qsTr("(%1 ms)").arg(prefs.audioBufferMs); color: Style.textDim; renderType: Text.NativeRendering }
                    }
                    Note { text: qsTr("Smaller buffers keep picture and sound tighter; raise it if playback crackles.") }
                    Row2 {
                        label: qsTr("Sample Rate:")
                        enabled: !prefs.audioForceDocumentRate
                        PComboBox {
                            objectName: "sampleRateChoice"
                            Layout.preferredWidth: 160
                            readonly property var rates: hardware.rates.length ? hardware.rates : [48000]
                            model: rates.map(r => qsTr("%1 Hz").arg(r))
                            currentIndex: Math.max(0, rates.indexOf(prefs.audioSampleRate))
                            onActivated: (index) => prefs.set("audioSampleRate", rates[index])
                        }
                        PButton { text: qsTr("Settings…"); onClicked: if (!prefs.openSoundSettings()) toast.show(qsTr("No sound settings program was found (pavucontrol, GNOME or KDE settings).")) }
                    }
                    Row2 { label: ""; Check { objectName: "forceDocumentRate"; key: "audioForceDocumentRate"; text: qsTr("Force document sample rate when possible") } }
                    Note { text: qsTr("Sequences mix at 48 kHz. Forcing the document rate opens the device at 48 kHz so nothing is converted on the way out; otherwise the rate above is used and a rate the device refuses falls back to 48 kHz.") }
                    Heading { text: qsTr("Output Mapping") }
                    Row2 {
                        label: qsTr("Map Output for:")
                        Value { text: hardware.info.name; elide: Text.ElideRight; Layout.preferredWidth: 320 }
                    }
                    Row2 {
                        label: qsTr("Device channels:")
                        PComboBox {
                            objectName: "channelsChoice"
                            Layout.preferredWidth: 240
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
                                Layout.preferredWidth: 240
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
                    Row2 { label: qsTr("Automatically Save Every:"); enabled: prefs.autosaveEnabled; NumberField { key: "autosaveMinutes"; from: 1; to: 240; suffix: qsTr("minutes") } }
                    Row2 { label: qsTr("Maximum Project Versions:"); enabled: prefs.autosaveEnabled; NumberField { key: "autosaveMaxVersions"; from: 1; to: 500 } }
                    Note { text: qsTr("Versions go where Project Settings > Scratch Disks > Project Auto Save says (an “Auto-Save” folder beside the project by default).") }
                    Row2 { label: ""; Check { enabled: prefs.autosaveEnabled; key: "autosaveBackup"; text: qsTr("Save backup project to a backup folder") } }
                    Row2 {
                        label: qsTr("Backup folder:")
                        enabled: prefs.autosaveEnabled && prefs.autosaveBackup
                        PTextField { objectName: "backupFolder"; Layout.fillWidth: true; placeholderText: qsTr("A synced or external folder"); text: prefs.autosaveBackupFolder; onEditingFinished: prefs.set("autosaveBackupFolder", text.trim()) }
                        PButton { text: qsTr("Browse…"); onClicked: win.chooseFolder(qsTr("Backup Folder"), (path) => prefs.set("autosaveBackupFolder", path)) }
                    }
                    Note { text: qsTr("Each version is also written there, under a folder named after the project, keeping the same number of versions.") }
                    Row2 { label: ""; Check { key: "autosaveSaveProject"; text: qsTr("Auto Save also saves the current project(s)") } }
                    Row2 { label: qsTr("Crash recovery snapshot every:"); NumberField { key: "autosaveRecoverySeconds"; from: 10; to: 600; suffix: qsTr("seconds") } }
                }
                ColumnLayout { // Color
                    spacing: 10
                    Row2 { label: ""; Check { objectName: "displayColorManagement"; key: "colorDisplayManagement"; text: qsTr("Display Color Management (requires GPU acceleration)") } }
                    Note { text: qsTr("The monitors show the sequence through the project's Viewer Gamma (Project Settings > Color), as a broadcast display would, instead of the plain sRGB values.") }
                    Row2 { label: ""; Check { key: "colorExtendedRange"; enabled: false; text: qsTr("Extended Dynamic Range Monitoring") } }
                    Note { text: qsTr("Needs an HDR display path that Qt doesn't offer on Linux yet; HDR media is tone-mapped to the Rec. 709 sequence instead.") }
                    Heading { text: qsTr("Lumetri Color") }
                    Row2 {
                        label: qsTr("Color wheels and sliders:")
                        PButton { objectName: "colorControlOptions"; text: qsTr("Color Control Options…"); onClicked: colorControlDialog.open() }
                    }
                    Row2 {
                        label: qsTr("Program Monitor feedback:")
                        PButton { objectName: "hudOptions"; text: qsTr("Heads-up Display Options…"); onClicked: hudDialog.open() }
                    }
                    Heading { text: qsTr("Project color settings") }
                    Row2 {
                        label: ""
                        PButton { text: qsTr("Project Settings > Color…"); onClicked: { dialog.close(); projectSettingsDialog.open(1) } }
                    }
                    Note { text: qsTr("HDR Graphics White, 3D LUT Interpolation, Viewer Gamma and log media handling are saved with each project.") }
                }
                ColumnLayout { // Graphics
                    spacing: 10
                    Row2 {
                        label: qsTr("Preview renderer:")
                        Choice { key: "graphicsInterfaceRenderer"; values: ["auto", "gpu", "software"]; labels: [qsTr("Automatic"), qsTr("GPU"), qsTr("Software only")] }
                    }
                    Note {
                        text: (softwareInterface ? (interfaceRasterizer !== "" ? qsTr("In use: software only, as the graphics device is a CPU rasterizer (%1).").arg(interfaceRasterizer)
                                                                               : qsTr("In use: software only."))
                                                 : qsTr("In use: GPU (%1).").arg(platformName === "wayland" || platformName === "xcb" ? "Vulkan/OpenGL" : platformName))
                              + " " + qsTr("Software only draws the interface and monitors on the CPU, smoother on computers without a graphics card. A change takes effect when A1Edit restarts.")
                    }
                    Row2 { label: ""; Check { key: "graphicsHardwareDecode"; text: qsTr("Hardware-accelerated decoding (NVDEC, VAAPI, VideoToolbox, D3D11)") } }
                    Row2 { label: ""; Check { key: "graphicsExportGpu"; text: qsTr("Render exports on the GPU") } }
                    Row2 {
                        label: qsTr("Default export format:")
                        PComboBox {
                            Layout.preferredWidth: 280
                            readonly property var presets: dialog.visible ? exporter.presets : []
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
                    Row2 { label: ""; Check { key: "captions708Wide"; text: qsTr("Always import embedded CEA-708 closed captions with wide aspect") } }
                }
                ColumnLayout { // Labels
                    id: labelsPage
                    spacing: 6
                    // Label Colors: each of the sixteen renamed and recolored.
                    function setAt(key, index, value) {
                        const list = (prefs[key] || []).slice()
                        while (list.length < 16)
                            list.push("")
                        list[index] = value
                        prefs.set(key, list.every(v => v === "") ? [] : list)
                    }
                    property var presetNames: prefs.labelPresets()
                    // Label Color Presets, with icon buttons as Premiere has.
                    RowLayout {
                        spacing: 8
                        Value { text: qsTr("Label Color Presets:") }
                        PComboBox {
                            id: labelPresetChoice
                            objectName: "labelPresetChoice"
                            Layout.preferredWidth: 200
                            model: labelsPage.presetNames.length > 0 ? labelsPage.presetNames : [qsTr("Premiere Pro (built-in)")]
                            onActivated: (index) => {
                                if (labelsPage.presetNames.length > 0)
                                    prefs.loadLabelPreset(labelsPage.presetNames[index])
                            }
                        }
                        PButton {
                            text: qsTr("Save…")
                            onClicked: prompt.ask(qsTr("Save Label Color Preset"), qsTr("My Labels"), (name) => {
                                if (prefs.saveLabelPreset(name))
                                    labelsPage.presetNames = prefs.labelPresets()
                            })
                        }
                        PButton { text: qsTr("Import…"); onClicked: win.openFiles("labelPreset", qsTr("Import Label Color Preset"), false, qsTr("Label presets"), ["*.json"]) }
                        PButton {
                            text: qsTr("Delete")
                            enabled: labelsPage.presetNames.length > 0
                            onClicked: {
                                prefs.deleteLabelPreset(labelsPage.presetNames[labelPresetChoice.currentIndex])
                                labelsPage.presetNames = prefs.labelPresets()
                            }
                        }
                        PButton { text: qsTr("Folder"); onClicked: Qt.openUrlExternally("file://" + prefs.labelPresetFolder()) }
                    }
                    RowLayout {
                        spacing: 30
                        Layout.topMargin: 6
                        ColumnLayout {
                            Layout.alignment: Qt.AlignTop
                            spacing: 4
                            Heading { text: qsTr("Label Colors") }
                            Repeater {
                                model: 16
                                RowLayout {
                                    required property int index
                                    spacing: 6
                                    ColorSwatch {
                                        value: Style.labels[index].color
                                        onEdited: (v) => labelsPage.setAt("labelColors", index, v === Style.builtInLabels[index].color ? "" : v)
                                    }
                                    PTextField {
                                        objectName: "labelName" + index
                                        Layout.preferredWidth: 150
                                        text: Style.labels[index].name
                                        onEditingFinished: labelsPage.setAt("labelNames", index, text === Style.builtInLabels[index].name ? "" : text)
                                    }
                                }
                            }
                        }
                        ColumnLayout {
                            Layout.alignment: Qt.AlignTop
                            spacing: 6
                            Heading { text: qsTr("Label Defaults") }
                            Repeater {
                                model: [["labelBin", qsTr("Bin:")], ["labelSequence", qsTr("Sequence:")], ["labelVideo", qsTr("Video:")],
                                        ["labelAudio", qsTr("Audio:")], ["labelMovie", qsTr("Movie:")], ["labelStill", qsTr("Still:")],
                                        ["labelTitle", qsTr("Graphics and titles:")], ["labelAdjustment", qsTr("Adjustment layer:")],
                                        ["labelCaptions", qsTr("Captions:")]]
                                RowLayout {
                                    required property var modelData
                                    spacing: 8
                                    Text {
                                        Layout.preferredWidth: 130
                                        horizontalAlignment: Text.AlignRight
                                        text: parent.modelData[1]
                                        color: Style.text
                                        font.family: Style.font
                                        font.pixelSize: Style.body
                                        renderType: Text.NativeRendering
                                    }
                                    Rectangle { width: 14; height: 14; radius: 2; color: Style.labelColor(prefs[parent.modelData[0]], "transparent"); border.color: Style.fieldBorder }
                                    PComboBox {
                                        objectName: parent.modelData[0] + "Choice"
                                        Layout.preferredWidth: 170
                                        model: [qsTr("None")].concat(Style.labels.map(l => l.name))
                                        currentIndex: prefs[parent.modelData[0]] + 1
                                        onActivated: (index) => prefs.set(parent.modelData[0], index - 1)
                                    }
                                }
                            }
                            PButton {
                                Layout.topMargin: 10
                                text: qsTr("Reset Labels")
                                onClicked: prefs.resetKeys(["labelNames", "labelColors", "labelBin", "labelSequence", "labelVideo", "labelAudio", "labelMovie", "labelStill", "labelTitle", "labelAdjustment", "labelCaptions"])
                            }
                        }
                    }
                }
                ColumnLayout { // Media
                    spacing: 9
                    Row2 {
                        label: qsTr("Indeterminate Media Timebase:")
                        Choice {
                            objectName: "indeterminateFps"
                            key: "mediaIndeterminateFps"
                            values: [10, 12, 12.5, 15, 23.976, 24, 25, 29.97, 30, 50, 59.94, 60]
                            labels: ["10.00 fps", "12.00 fps", "12.50 fps", "15.00 fps", "23.976 fps", "24.00 fps", "25.00 fps", "29.97 fps", "30.00 fps", "50.00 fps", "59.94 fps", "60.00 fps"]
                        }
                    }
                    Note { text: qsTr("The rate for stills and image sequences, and for files that don't say theirs.") }
                    Row2 { label: qsTr("Timecode:"); Choice { key: "mediaTimecode"; values: ["source", "generate"]; labels: [qsTr("Use Media Source"), qsTr("Start at 00:00:00:00")] } }
                    Row2 { label: qsTr("Frame Count:"); Choice { objectName: "frameCount"; key: "mediaFrameCount"; values: ["0", "1", "timecode"]; labels: [qsTr("Start at 0"), qsTr("Start at 1"), qsTr("Timecode Conversion")] } }
                    Note { text: qsTr("Where Frames display (Project Settings > General) starts counting; Timecode Conversion counts from the sequence's start timecode.") }
                    Row2 {
                        label: qsTr("Default Media Scaling:")
                        Choice { key: "mediaScaling"; values: ["none", "fit", "set"]; labels: [qsTr("None"), qsTr("Scale to frame size"), qsTr("Set to frame size")] }
                    }
                    Note { text: qsTr("Both fit new clips to the frame. Scale to frame size draws them at the sequence size; Set to frame size keeps their full resolution so scaling back up stays sharp. A1Edit always keeps full resolution, so the two look alike.") }
                    Row2 { label: ""; Check { key: "mediaWriteXmpId"; text: qsTr("Write XMP ID to files on import") } }
                    Row2 { label: ""; Check { key: "mediaContentCredentials"; text: qsTr("Show Content Credentials (C2PA) for media that has them") } }
                    Row2 { label: ""; Check { key: "mediaWriteMarkersXmp"; text: qsTr("Write clip markers to XMP") } }
                    Row2 { label: ""; Check { key: "mediaXmpLinking"; text: qsTr("Enable clip and XMP metadata linking") } }
                    Row2 { label: ""; Check { key: "mediaShowIxml"; text: qsTr("Show audio channel names from iXML metadata") } }
                    Row2 { label: ""; Check { key: "mediaIncludeCaptions"; text: qsTr("Include captions on import") } }
                    Note { text: qsTr("XMP is written as a .xmp sidecar beside each file, so the media itself is never changed.") }
                    Heading { text: qsTr("Proxies") }
                    Row2 { label: ""; Check { objectName: "enableProxies"; key: "mediaEnableProxies"; text: qsTr("Enable proxies") } }
                    Row2 { label: ""; Check { key: "mediaCreateProxies"; text: qsTr("Create proxies on import") } }
                    Row2 { label: qsTr("Proxy resolution:"); Choice { key: "mediaProxyHeight"; values: [360, 540, 720, 1080]; labels: ["640 × 360", "960 × 540", "1280 × 720", "1920 × 1080"] } }
                    Row2 { label: qsTr("Proxy format:"); Choice { key: "mediaProxyCodec"; values: ["h264", "prores"]; labels: [qsTr("H.264 (small files)"), qsTr("Apple ProRes 422 Proxy (light to play)")] } }
                    Row2 { label: ""; Check { key: "mediaProxyWatermark"; text: qsTr("Add a \u201cPROXY\u201d watermark to new proxies") } }
                    // Named proxy presets: the format, size and watermark
                    // above saved under a name, applied by picking it.
                    Row2 {
                        label: qsTr("Proxy preset:")
                        PComboBox {
                            id: proxyPresetBox
                            objectName: "proxyPresetBox"
                            Layout.preferredWidth: 240
                            readonly property var presets: prefs.mediaProxyPresets || []
                            readonly property int matching: presets.findIndex(p => p.codec === prefs.mediaProxyCodec
                                && Number(p.height) === Number(prefs.mediaProxyHeight) && (p.watermark === true) === (prefs.mediaProxyWatermark === true))
                            model: [qsTr("(Custom)")].concat(presets.map(p => p.name))
                            currentIndex: matching + 1
                            // A new model resets the index; show the match again.
                            onModelChanged: currentIndex = Qt.binding(() => matching + 1)
                            onActivated: (index) => {
                                if (index < 1)
                                    return
                                const p = presets[index - 1]
                                prefs.set("mediaProxyCodec", p.codec)
                                prefs.set("mediaProxyHeight", Number(p.height))
                                prefs.set("mediaProxyWatermark", p.watermark === true)
                            }
                        }
                        PButton {
                            text: qsTr("Delete")
                            enabled: proxyPresetBox.currentIndex > 0
                            onClicked: prefs.set("mediaProxyPresets", proxyPresetBox.presets.filter((p, i) => i !== proxyPresetBox.currentIndex - 1))
                        }
                    }
                    Row2 {
                        label: ""
                        PTextField { id: proxyPresetName; objectName: "proxyPresetName"; Layout.preferredWidth: 240; placeholderText: qsTr("Preset name") }
                        PButton {
                            objectName: "saveProxyPreset"
                            text: qsTr("Save Preset")
                            enabled: proxyPresetName.text.trim() !== ""
                            onClicked: {
                                const name = proxyPresetName.text.trim()
                                const list = (prefs.mediaProxyPresets || []).filter(p => p.name !== name)
                                list.push({ name: name, codec: prefs.mediaProxyCodec, height: Number(prefs.mediaProxyHeight),
                                            watermark: prefs.mediaProxyWatermark === true })
                                prefs.set("mediaProxyPresets", list)
                                proxyPresetName.text = ""
                            }
                        }
                    }
                    Heading { text: qsTr("Import") }
                    Row2 { label: ""; Check { key: "mediaImportFolders"; text: qsTr("Import the files inside dropped folders") } }
                    Row2 { label: ""; Check { key: "mediaAllowDuplicates"; text: qsTr("Allow duplicate media during project import") } }
                    Row2 { label: ""; Check { key: "mediaProjectFolder"; text: qsTr("Create folder for imported projects") } }
                    Row2 { label: ""; Check { key: "mediaHideDependent"; text: qsTr("Automatically hide dependent clips") } }
                    Row2 { label: ""; Check { key: "mediaProresHardware"; text: qsTr("Enable hardware accelerated ProRes encoding when available") } }
                    Heading { text: qsTr("Growing Files") }
                    Row2 { label: ""; Check { key: "mediaGrowingRefresh"; text: qsTr("Automatically refresh growing files") } }
                    Row2 { label: qsTr("Refresh growing files every:"); enabled: prefs.mediaGrowingRefresh; NumberField { key: "mediaGrowingSeconds"; from: 1; to: 3600; suffix: qsTr("seconds") } }
                    Row2 { label: ""; Check { key: "mediaGrowingResume"; text: qsTr("Automatically resume playback for growing files in Source monitor") } }
                    // Camera RAW: the vendors' SDKs, loaded from these folders.
                    Heading { text: qsTr("Camera RAW") }
                    Item {
                        id: rawSdks
                        Layout.fillWidth: true
                        implicitHeight: 0
                        property int revision: 0
                        readonly property var status: { revision; prefs.brawSdkPath; prefs.r3dSdkPath; return mediaPool.rawSdkStatus() }
                    }
                    Row2 {
                        label: qsTr("Blackmagic RAW SDK:")
                        PTextField {
                            objectName: "brawSdkPath"
                            Layout.preferredWidth: 280
                            placeholderText: qsTr("Libraries folder (or the SDK's usual place)")
                            text: prefs.brawSdkPath
                            onEditingFinished: prefs.set("brawSdkPath", text.trim())
                        }
                    }
                    Note { objectName: "brawSdkStatus"; text: rawSdks.status.braw ? rawSdks.status.braw.text : "" }
                    Row2 {
                        label: qsTr("RED R3D SDK:")
                        PTextField {
                            objectName: "r3dSdkPath"
                            Layout.preferredWidth: 280
                            placeholderText: qsTr("Redistributable folder (or the SDK's usual place)")
                            text: prefs.r3dSdkPath
                            onEditingFinished: prefs.set("r3dSdkPath", text.trim())
                        }
                    }
                    Note { objectName: "r3dSdkStatus"; text: rawSdks.status.r3d ? rawSdks.status.r3d.text : "" }
                    Note { text: qsTr(".braw and .r3d files decode through their makers' SDKs, which can't ship with A1Edit: download them from Blackmagic Design and RED, build with BRAW_SDK_DIR and R3DSDK_DIR, and name the run-time folders here.") }
                    Heading { text: qsTr("Edit in Compositor") }
                    Row2 {
                        label: qsTr("Compositor:")
                        PTextField {
                            objectName: "compositorCommand"
                            Layout.fillWidth: true
                            placeholderText: qsTr("e.g. natron {source} (empty opens the link folder)")
                            text: prefs.compositorCommand
                            onEditingFinished: prefs.set("compositorCommand", text.trim())
                        }
                    }
                    Note { text: qsTr("Edit in Compositor sends the clip, with a second of handles, as source.mov in a link folder and runs this command ({source}, {output}, {dir}, {fps}, {frames}, {width}, {height} are filled in). Each time the compositor writes render.mov there, the clip plays it.") }
                }
                ColumnLayout { // Media Analysis & Transcription
                    spacing: 10
                    readonly property string whisper: { transcriber.revision; return transcriber.engine }
                    Heading { text: qsTr("Media Analysis") }
                    Row2 {
                        label: qsTr("Save analysis files:")
                        Choice { key: "analysisCache"; values: ["mediaCache", "nextToMedia", "none"]; labels: [qsTr("In the media cache"), qsTr("Next to the media"), qsTr("Don't save")] }
                    }
                    Row2 { label: ""; Check { key: "analysisOnImport"; text: qsTr("Analyze media on import (audio types, loudness, scene edits)") } }
                    Note { text: qsTr("Analysis results are kept so Essential Sound, Scene Edit Detection and auto-tagging don't read the file again.") }
                    Heading { text: qsTr("Transcription") }
                    Row2 { label: ""; Check { objectName: "transcribeAuto"; key: "transcribeAuto"; text: qsTr("Automatically transcribe on import") } }
                    Row2 {
                        label: qsTr("Transcribe:")
                        enabled: prefs.transcribeAuto
                        Choice { key: "transcribeScope"; values: ["sequence", "all"]; labels: [qsTr("Only clips used in sequences"), qsTr("All imported clips")] }
                    }
                    Row2 { label: qsTr("Speaker labels:"); Choice { key: "transcribeSpeakers"; values: ["none", "auto"]; labels: [qsTr("No, don't separate speakers"), qsTr("Yes, separate speakers")] } }
                    Row2 { label: ""; Check { key: "transcribeAutoLanguage"; text: qsTr("Auto-detect language") } }
                    Row2 {
                        label: qsTr("Language:")
                        enabled: !prefs.transcribeAutoLanguage
                        Choice {
                            key: "transcribeLanguage"
                            values: ["en", "es", "fr", "de", "it", "pt", "nl", "ru", "ja", "ko", "zh", "hi", "ar", "tr", "pl", "sv"]
                            labels: [qsTr("English"), qsTr("Spanish"), qsTr("French"), qsTr("German"), qsTr("Italian"), qsTr("Portuguese"), qsTr("Dutch"), qsTr("Russian"),
                                     qsTr("Japanese"), qsTr("Korean"), qsTr("Chinese"), qsTr("Hindi"), qsTr("Arabic"), qsTr("Turkish"), qsTr("Polish"), qsTr("Swedish")]
                        }
                    }
                    Row2 {
                        label: qsTr("Speech engine:")
                        PTextField { Layout.preferredWidth: 240; placeholderText: qsTr("whisper (found on PATH)"); text: prefs.transcribeCommand; onEditingFinished: prefs.set("transcribeCommand", text.trim()) }
                    }
                    Row2 {
                        label: qsTr("Model:")
                        PTextField { objectName: "transcribeModel"; Layout.fillWidth: true; placeholderText: transcriber.model || qsTr("ggml-base.bin, or a Whisper model name"); text: prefs.transcribeModel; onEditingFinished: prefs.set("transcribeModel", text.trim()) }
                        PButton { text: qsTr("Browse…"); onClicked: win.openFiles("transcribeModel", qsTr("Whisper Model"), false, qsTr("ggml models"), ["*.bin"]) }
                    }
                    Note {
                        text: { transcriber.revision
                            return parent.whisper === "" ? qsTr("No speech engine was found. Install whisper.cpp (whisper-cli, with a ggml model) or OpenAI Whisper and transcription runs on this computer.")
                                 : transcriber.model === "" ? qsTr("%1 is installed but needs a model file: download ggml-base.bin (or another) from the whisper.cpp models and choose it above.").arg(parent.whisper)
                                 : qsTr("Transcribing with %1 and %2, on this computer; nothing is uploaded.").arg(parent.whisper.split("/").pop()).arg(transcriber.model.split("/").pop()) }
                        color: parent.whisper !== "" && transcriber.model !== "" ? Style.textDim : "#e0a040"
                    }
                    Note { visible: prefs.transcribeSpeakers === "auto"; text: qsTr("Speaker labels need a tinydiarize model with whisper.cpp (ggml-small.en-tdrz.bin); other models give one speaker.") }
                    Row2 {
                        label: ""
                        PButton { text: qsTr("Transcribe Sequence"); enabled: parent.parent.whisper !== ""; onClicked: { const n = transcriber.transcribeSequence(); toast.show(n > 0 ? qsTr("Transcribing %n file(s)…", "", n) : qsTr("Everything in the sequence is transcribed.")) } }
                        Text { visible: transcriber.busy; text: qsTr("%1 — %2%").arg(transcriber.current.split("/").pop()).arg(Math.round(transcriber.progress * 100)); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                    }
                }
                ColumnLayout { // Media Cache
                    id: cachePage
                    spacing: 10
                    function refresh() { usedText.text = (prefs.cacheSize() / 1e9).toFixed(2) + " GB" }
                    Heading { text: qsTr("Media Cache Files") }
                    Row2 {
                        label: qsTr("Location:")
                        PTextField { Layout.fillWidth: true; text: prefs.mediaCacheLocation; onEditingFinished: prefs.set("mediaCacheLocation", text) }
                        PButton { text: qsTr("Browse…"); onClicked: win.chooseFolder(qsTr("Media Cache Location"), (path) => prefs.set("mediaCacheLocation", path)) }
                    }
                    Row2 { label: ""; Check { key: "mediaCacheNextToMedia"; text: qsTr("Save Media Cache files next to originals when possible") } }
                    Note { text: qsTr("Waveform (.pek) files go beside the media where that folder can be written to, so they travel with it.") }
                    Heading { text: qsTr("Media Cache Database") }
                    Row2 {
                        label: qsTr("Location:")
                        PTextField { Layout.fillWidth: true; placeholderText: prefs.mediaCacheLocation; text: prefs.mediaCacheDatabase; onEditingFinished: prefs.set("mediaCacheDatabase", text.trim()) }
                        PButton { text: qsTr("Browse…"); onClicked: win.chooseFolder(qsTr("Media Cache Database"), (path) => prefs.set("mediaCacheDatabase", path)) }
                    }
                    Heading { text: qsTr("Media Cache Management") }
                    Row2 {
                        label: qsTr("In use:")
                        Value { id: usedText; text: (prefs.cacheSize() / 1e9).toFixed(2) + " GB" }
                        PButton { objectName: "deleteCacheButton"; text: qsTr("Delete…"); onClicked: deleteCacheDialog.open() }
                    }
                    Row2 { label: qsTr("Automatic deletion:"); Choice { key: "mediaCacheManage"; values: ["never", "age", "size"]; labels: [qsTr("Do not automatically delete cache files"), qsTr("Delete cache files older than…"), qsTr("Delete oldest files when cache exceeds…")]; Layout.preferredWidth: 320 } }
                    Row2 { label: qsTr("Delete files older than:"); enabled: prefs.mediaCacheManage === "age"; NumberField { key: "mediaCacheMaxDays"; from: 1; to: 3650; suffix: qsTr("days") } }
                    Row2 { label: qsTr("Cache size limit:"); enabled: prefs.mediaCacheManage === "size"; NumberField { key: "mediaCacheMaxGb"; from: 1; to: 2000; suffix: "GB" } }
                    Note { text: qsTr("Waveform and thumbnail files are what gets deleted; proxies and render previews stay until you delete them with Delete….") }
                    PDialog {
                        id: deleteCacheDialog
                        objectName: "deleteCacheDialog"
                        title: qsTr("Delete Media Cache Files")
                        width: 460
                        property bool unused: true
                        ColumnLayout {
                            width: parent.width
                            spacing: 10
                            RadioButton { id: unusedRadio; checked: true; text: qsTr("Delete unused media cache files"); onToggled: deleteCacheDialog.unused = checked
                                contentItem: Text { leftPadding: 26; text: parent.text; color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering } }
                            Text { Layout.leftMargin: 26; Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("Files for media that isn't in the open project."); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                            RadioButton { checked: false; text: qsTr("Delete all media cache files"); onToggled: deleteCacheDialog.unused = !checked
                                contentItem: Text { leftPadding: 26; text: parent.text; color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering } }
                            PCheckBox { id: alsoProxies; text: qsTr("Delete proxies too") ; enabled: !deleteCacheDialog.unused }
                        }
                        buttons: [
                            PButton { text: qsTr("Cancel"); onClicked: deleteCacheDialog.close() },
                            PButton {
                                text: qsTr("OK")
                                primary: true
                                onClicked: {
                                    const n = prefs.deleteCacheFiles(deleteCacheDialog.unused, mediaPool.paths())
                                    if (!deleteCacheDialog.unused && alsoProxies.checked)
                                        prefs.clearCache(true)
                                    toast.show(qsTr("Deleted %n media cache file(s)", "", n))
                                    cachePage.refresh()
                                    deleteCacheDialog.close()
                                }
                            }
                        ]
                    }
                }
                ColumnLayout { // Memory
                    id: memoryPage
                    spacing: 10
                    readonly property real installed: prefs.installedRamGb()
                    Row2 { label: qsTr("Installed RAM:"); Value { objectName: "installedRam"; text: qsTr("%1 GB").arg(memoryPage.installed.toFixed(1)) } }
                    Row2 {
                        label: qsTr("RAM reserved for other applications:")
                        PSlider {
                            objectName: "reservedRam"
                            Layout.preferredWidth: 200
                            from: 1
                            to: Math.max(2, Math.floor(memoryPage.installed) - 1)
                            stepSize: 1
                            value: prefs.memoryReservedGb
                            onMoved: prefs.set("memoryReservedGb", Math.round(value))
                        }
                        Value { text: qsTr("%1 GB").arg(prefs.memoryReservedGb) }
                    }
                    Row2 { label: qsTr("RAM available for A1Edit:"); Value { text: qsTr("%1 GB").arg(Math.max(0, memoryPage.installed - prefs.memoryReservedGb).toFixed(1)) } }
                    Note { text: qsTr("Open decoders and the thumbnail cache are held within what is available, whatever the numbers below say.") }
                    Row2 { label: qsTr("Open decoders kept in memory:"); NumberField { key: "memoryMaxDecoders"; from: 2; to: 64 } }
                    Row2 { label: qsTr("Frames rendered ahead during playback:"); NumberField { key: "memoryPrefetchFrames"; from: 0; to: 60 } }
                    Row2 { label: qsTr("Thumbnails kept in memory:"); NumberField { key: "memoryThumbnailCache"; from: 50; to: 5000 } }
                    Row2 { label: qsTr("Optimize rendering for:"); Choice { key: "memoryOptimize"; values: ["performance", "memory"]; labels: [qsTr("Performance"), qsTr("Memory")] } }
                    Note { text: qsTr("Memory caps open decoders at four and read-ahead at two frames.") }
                }
                ColumnLayout { // Playback
                    spacing: 10
                    Row2 { label: qsTr("Preroll:"); NumberField { key: "playbackPreroll"; from: 0; to: 30; suffix: qsTr("seconds") } }
                    Row2 { label: qsTr("Postroll:"); NumberField { key: "playbackPostroll"; from: 0; to: 30; suffix: qsTr("seconds") } }
                    Row2 { label: qsTr("Step forward/back many:"); NumberField { key: "playbackStepLarge"; from: 2; to: 100; suffix: qsTr("frames") } }
                    Row2 { label: qsTr("Default playback resolution:"); Choice { key: "playbackResolution"; values: [0, 1, 2, 4]; labels: [qsTr("Auto"), qsTr("Full"), qsTr("1/2"), qsTr("1/4")] } }
                    Row2 { label: ""; Check { key: "playbackLoop"; text: qsTr("Loop playback") } }
                    Row2 { label: ""; Check { key: "playbackPauseQueue"; text: qsTr("Pause the export queue during playback") } }
                    Row2 { label: ""; PCheckBox { checked: prefs.playbackBackgroundVideo === false; onToggled: prefs.set("playbackBackgroundVideo", !checked); text: qsTr("Disable video output when in the background") } }
                    Heading { text: qsTr("Audio Device") }
                    Row2 {
                        label: qsTr("Device:")
                        // The primary audio device: every output of every class this
                        // system offers, as "Class: device"; picking one sets both.
                        PComboBox {
                            objectName: "playbackAudioDevice"
                            Layout.preferredWidth: 300
                            readonly property var choices: !dialog.visible ? [] : program.audioDeviceClasses().filter(c => c.available).reduce((all, c) =>
                                all.concat((c.id === "pulse" ? prefs.audioOutputs() : program.audioDevices(c.id))
                                    .map(d => ({ "cls": c.id, "id": d.id, "name": c.name + ": " + d.name }))), [])
                            model: choices.map(c => c.name)
                            currentIndex: Math.max(0, choices.findIndex(c => c.cls === (prefs.audioClass || "pulse") && c.id === prefs.audioDevice))
                            onActivated: (index) => {
                                prefs.set("audioClass", choices[index].cls)
                                prefs.set("audioDevice", choices[index].id)
                            }
                        }
                        PButton { text: qsTr("Audio Hardware…"); onClicked: dialog.category = 3 }
                    }
                    Row2 { label: qsTr("Offset:"); NumberField { key: "playbackAudioOffsetMs"; from: -1000; to: 1000; suffix: qsTr("ms") } }
                    Note { text: qsTr("How late your speakers or headphones play sound (Bluetooth often 150–250 ms); the picture waits that long to stay in sync.") }
                    Heading { text: qsTr("Video Device") }
                    Row2 { label: ""; Check { objectName: "playbackTransmit"; key: "playbackTransmit"; text: qsTr("Enable Transmit (send the Program picture to another display)") } }
                    // Premiere's Transmit table: one video device, the second screen.
                    GridLayout {
                        Layout.leftMargin: 232
                        enabled: prefs.playbackTransmit
                        columns: 3
                        columnSpacing: 14
                        rowSpacing: 6
                        Text { text: qsTr("Enabled"); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                        Text { text: qsTr("Device"); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                        Text { text: qsTr("Offset"); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                        Check { key: "transmitVideo" }
                        PComboBox {
                            objectName: "transmitScreen"
                            Layout.preferredWidth: 180
                            readonly property var screens: Qt.application.screens
                            readonly property var names: screens.map(s => s.name)
                            model: [qsTr("External display (next screen)")].concat(screens.map(s => qsTr("%1 (%2 × %3)").arg(s.name).arg(s.width).arg(s.height)))
                            currentIndex: Math.max(0, names.indexOf(prefs.transmitScreen) + 1)
                            onActivated: (index) => prefs.set("transmitScreen", index === 0 ? "" : names[index - 1])
                        }
                        NumberField { key: "transmitOffsetMs"; from: -500; to: 500; suffix: qsTr("ms") }
                    }
                    Row2 { label: ""; enabled: prefs.playbackTransmit; Check { key: "transmitFullScreen"; text: qsTr("Full screen on the device") } }
                    Note { text: qsTr("The picture shows on that display while Transmit is on; the offset delays (or advances) it against the sound.") }
                }
                ColumnLayout { // Timeline
                    spacing: 8
                    Row2 { label: qsTr("Video Transition Default Duration:"); UnitDuration { key: "timelineVideoTransitionFrames"; unitKey: "timelineVideoTransitionUnit" } }
                    Row2 { label: qsTr("Audio Transition Default Duration:"); UnitDuration { key: "audioTransitionFrames"; unitKey: "audioTransitionUnit" } }
                    Row2 { label: qsTr("Still Image Default Duration:"); UnitDuration { key: "timelineStillSeconds"; unitKey: "timelineStillUnit" } }
                    Row2 { label: qsTr("Timeline Playback Auto-Scrolling:"); Choice { key: "timelineScroll"; values: ["page", "smooth", "none"]; labels: [qsTr("Page Scroll"), qsTr("Smooth Scroll"), qsTr("No Scroll")] } }
                    Row2 { label: qsTr("Timeline Mouse Scrolling:"); Choice { objectName: "mouseScroll"; key: "timelineMouseScroll"; values: ["horizontal", "vertical"]; labels: [qsTr("Horizontal"), qsTr("Vertical")] } }
                    Heading { text: qsTr("Default Audio Tracks") }
                    Row2 { label: qsTr("Mono Media:"); Choice { key: "timelineMonoMedia"; values: ["file", "mono", "stereo"]; labels: [qsTr("Use File"), qsTr("Mono"), qsTr("Stereo")] } }
                    Row2 { label: qsTr("Stereo Media:"); Choice { key: "timelineStereoMedia"; values: ["file", "mono", "stereo"]; labels: [qsTr("Use File"), qsTr("Mono"), qsTr("Stereo")] } }
                    Row2 { label: qsTr("5.1 Media:"); Choice { key: "timeline51Media"; values: ["file", "mono"]; labels: [qsTr("Use File"), qsTr("Mono")] } }
                    Row2 { label: qsTr("Multichannel Mono Media:"); Choice { key: "timelineMultiMonoMedia"; values: ["file", "mono", "stereo"]; labels: [qsTr("Use File"), qsTr("Mono"), qsTr("Stereo")] } }
                    Note { text: qsTr("Mono breaks a clip's channels out to a mono clip each, on tracks of their own; Use File keeps them in one clip.") }
                    Row2 { label: qsTr("Default track height:"); NumberField { key: "timelineTrackHeight"; from: 24; to: 160; suffix: qsTr("px") } }
                    Row2 { label: ""; Check { key: "timelineFocusAfterEdit"; text: qsTr("Set focus on the Timeline when performing Insert/Overwrite edits") } }
                    Row2 { label: ""; Check { key: "timelineSnapPlayhead"; text: qsTr("Snap playhead in Timeline when Snap is enabled") } }
                    Row2 { label: ""; Check { key: "timelinePasteToTargets"; text: qsTr("Paste to the lowest targeted track (off: to the copied clips' own tracks)") } }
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
                    Row2 { label: qsTr("Large Trim Offset:"); NumberField { key: "trimLargeOffset"; from: 2; to: 100; suffix: qsTr("frames") } }
                    Row2 {
                        label: qsTr("Audio Large Trim Offset:")
                        NumberField { key: "trimAudioLargeOffset"; from: 1; to: 48000; suffix: dialog.audioInMs ? qsTr("ms") : qsTr("audio samples") }
                    }
                    Note { text: qsTr("Used instead of frames when Show Audio Time Units is on; the unit follows Project Settings > General > Audio Display Format.") }
                    Row2 { label: ""; Check { key: "trimNoModifier"; text: qsTr("Allow Selection tool to choose Roll and Ripple trims without modifier key") } }
                    Row2 { label: ""; Check { key: "trimShiftOverlapping"; text: qsTr("Shift clips that overlap trim point during ripple trimming") } }
                    Row2 { label: ""; Check { key: "trimAddEdits"; text: qsTr("Ripple trim adds edits to keep both sides of trim in sync") } }
                    Note { text: qsTr("Ripple trims move sync-locked tracks along. A clip on such a track that straddles the trim point is shifted with the first option, or cut at the trim point with the second; with neither it stays and limits the trim.") }
                    Row2 { label: ""; Check { key: "trimLoopFromPlayhead"; text: qsTr("Playhead position determines trim monitor loop playback") } }
                }
            }
        }
    }

    // Color > Color Control Options: how Lumetri's wheels and sliders feel.
    PDialog {
        id: colorControlDialog
        objectName: "colorControlDialog"
        title: qsTr("Color Control Options")
        width: 480
        ColumnLayout {
            width: parent.width
            spacing: 10
            RowLayout {
                spacing: 10
                Value { text: qsTr("Wheel and slider sensitivity:") }
                PSlider { Layout.preferredWidth: 160; from: 0.25; to: 2; value: prefs.colorWheelSensitivity; onMoved: prefs.set("colorWheelSensitivity", Math.round(value * 100) / 100) }
                Value { text: Math.round(prefs.colorWheelSensitivity * 100) + "%" }
            }
            Check { key: "colorDoubleClickReset"; text: qsTr("Double-click a wheel or slider to reset it") }
            Check { key: "colorWheelNumbers"; text: qsTr("Show numeric values under the color wheels") }
            Text { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("Holding Shift always drags finer, whatever the sensitivity."); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
        }
        buttons: PButton { text: qsTr("OK"); primary: true; onClicked: colorControlDialog.close() }
    }
    // Color > Heads-up Display Options: the overlay on the Program Monitor
    // while a Lumetri control is dragged.
    PDialog {
        id: hudDialog
        objectName: "hudDialog"
        title: qsTr("Heads-up Display Options")
        width: 480
        ColumnLayout {
            width: parent.width
            spacing: 10
            Check { key: "colorHud"; text: qsTr("Show the heads-up display while adjusting color") }
            ColumnLayout {
                enabled: prefs.colorHud
                spacing: 10
                RowLayout {
                    spacing: 10
                    Value { text: qsTr("Position:"); Layout.preferredWidth: 110 }
                    Choice { key: "colorHudPosition"; values: ["topLeft", "topRight", "bottomLeft", "bottomRight"]; labels: [qsTr("Top Left"), qsTr("Top Right"), qsTr("Bottom Left"), qsTr("Bottom Right")]; Layout.preferredWidth: 180 }
                }
                RowLayout {
                    spacing: 10
                    Value { text: qsTr("Opacity:"); Layout.preferredWidth: 110 }
                    PSlider { Layout.preferredWidth: 160; from: 0.2; to: 1; value: prefs.colorHudOpacity; onMoved: prefs.set("colorHudOpacity", Math.round(value * 100) / 100) }
                    Value { text: Math.round(prefs.colorHudOpacity * 100) + "%" }
                }
                RowLayout {
                    spacing: 10
                    Value { text: qsTr("Stays for:"); Layout.preferredWidth: 110 }
                    NumberField { key: "colorHudSeconds"; from: 0.2; to: 10; decimals: 1; suffix: qsTr("seconds after the drag") }
                }
                Check { key: "colorHudPixel"; text: qsTr("Show the RGB values under the pointer") }
            }
        }
        buttons: PButton { text: qsTr("OK"); primary: true; onClicked: hudDialog.close() }
    }

    footerLeft: PButton { text: qsTr("Reset…"); onClicked: { dialog.close(); resetDialog.open() } }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.close() }
    ]
}
