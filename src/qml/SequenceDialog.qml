import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// New Sequence, or Sequence Settings for the open one, as Premiere lays it
// out: Sequence Presets (the preset families, my saved presets and the
// description), Settings, Tracks and VR Video tabs, the name at the bottom.
PDialog {
    id: dialog
    property bool settingsMode: false
    title: settingsMode ? qsTr("Sequence Settings") : qsTr("New Sequence")
    width: 760
    bodyHeight: 520
    property int tab: 0 // 0 presets, 1 settings, 2 tracks, 3 VR
    readonly property var tabs: settingsMode ? [1, 3] : [0, 1, 2, 3]
    readonly property var tabNames: [qsTr("Sequence Presets"), qsTr("Settings"), qsTr("Tracks"), qsTr("VR Video")]
    readonly property var rates: [[24000, 1001], [24, 1], [25, 1], [30000, 1001], [30, 1], [50, 1], [60000, 1001], [60, 1], [48, 1], [15, 1], [12, 1], [10, 1]]
    readonly property var rateNames: ["23.976 fps", "24 fps", "25 fps", "29.97 fps", "30 fps", "50 fps", "59.94 fps", "60 fps", "48 fps", "15 fps", "12 fps", "10 fps"]
    readonly property var aspects: [
        { label: qsTr("Square Pixels (1.0)"), value: 1 }, { label: qsTr("D1/DV NTSC (0.9091)"), value: 10 / 11 },
        { label: qsTr("D1/DV NTSC Widescreen 16:9 (1.2121)"), value: 40 / 33 }, { label: qsTr("D1/DV PAL (1.0940)"), value: 59 / 54 },
        { label: qsTr("D1/DV PAL Widescreen 16:9 (1.4587)"), value: 118 / 81 }, { label: qsTr("Anamorphic 2:1 (2.0)"), value: 2 },
        { label: qsTr("HD Anamorphic 1080 (1.333)"), value: 4 / 3 }, { label: qsTr("DVCPRO HD (1.5)"), value: 1.5 }
    ]
    readonly property var editingModes: ["Custom", "ARRI Cinema", "AVC-Intra", "AVCHD", "Canon XF MPEG2", "Digital SLR", "DNxHR/DNxHD",
        "DV 24p", "DV NTSC", "DV PAL", "DVCPRO50", "DVCPROHD", "HDV", "RED R3D", "XDCAM EX", "XDCAM HD422", "XDCAM HD"]

    // What OK applies: the format, the SequenceSettings map and the tracks.
    property var form: blank()
    property var selected: null
    property var expanded: ({ "HD and UHD": true })
    property var originalSize: [0, 0]
    function blank() {
        return { width: 1920, height: 1080, fpsNum: 30, fpsDen: 1, dropFrame: true, videoTracks: 3,
                 settings: { editingMode: "Custom", pixelAspect: 1, fieldOrder: "progressive", workingColorSpace: "rec709", autoToneMap: true, toneMapMethod: "neutral", audioRate: 48000,
                             previewFormat: "auto", previewWidth: 0, previewHeight: 0, maxBitDepth: false, maxRenderQuality: false, compositeLinear: false,
                             audioMix: "stereo", audioChannels: 2, vrProjection: "none", vrLayout: "mono", vrHorizontal: 360, vrVertical: 180 },
                 audioTracks: [{ name: "", kind: "", pan: 0 }, { name: "", kind: "", pan: 0 }, { name: "", kind: "", pan: 0 }],
                 scaleMotion: false }
    }
    function set(key, value) { const f = Object.assign({}, form); f[key] = value; form = f }
    function setS(key, value) { const s = Object.assign({}, form.settings); s[key] = value; set("settings", s) }
    function setTrack(index, key, value) {
        const list = form.audioTracks.map(t => Object.assign({}, t))
        list[index][key] = value
        set("audioTracks", list)
    }
    function rateIndex() { return Math.max(0, rates.findIndex(r => r[0] * form.fpsDen === form.fpsNum * r[1])) }

    function openNew() {
        settingsMode = false
        tab = 0
        form = blank()
        nameField.text = qsTr("Sequence %1").arg(String(timeline.sequences.length + 1).padStart(2, "0"))
        const families = sequencePresets.families
        pick(families[0].presets[4])
        open()
    }
    function openSettings() {
        settingsMode = true
        tab = 1
        const info = timeline.sequenceInfo(timeline.activeSequence)
        const f = blank()
        f.width = info.width
        f.height = info.height
        f.fpsNum = info.fpsNum
        f.fpsDen = info.fpsDen
        f.dropFrame = timeline.dropFrame
        f.settings = Object.assign(f.settings, timeline.sequenceSettings)
        form = f
        originalSize = [info.width, info.height]
        nameField.text = info.name
        selected = null
        open()
    }
    function pick(p) {
        selected = p
        const f = Object.assign({}, form)
        f.width = p.width
        f.height = p.height
        f.fpsNum = p.fpsNum
        f.fpsDen = p.fpsDen
        const s = Object.assign({}, f.settings)
        for (const key of ["editingMode", "pixelAspect", "fieldOrder", "workingColorSpace", "audioRate", "previewFormat", "previewWidth",
                           "previewHeight", "maxBitDepth", "maxRenderQuality", "compositeLinear", "audioMix", "audioChannels", "panLaw", "vrProjection", "vrLayout",
                           "vrHorizontal", "vrVertical"])
            if (p[key] !== undefined)
                s[key] = p[key]
        f.settings = s
        if (p.videoTracks) f.videoTracks = p.videoTracks
        if (p.audioTracks) f.audioTracks = p.audioTracks
        form = f
    }
    // My presets: everything the Settings and Tracks tabs hold.
    function presetFromForm(name) {
        const p = Object.assign({ name: name, width: form.width, height: form.height, fpsNum: form.fpsNum, fpsDen: form.fpsDen,
                                  videoTracks: form.videoTracks, audioTracks: form.audioTracks }, form.settings)
        p.description = qsTr("My preset: %1 × %2, %3, %4 video and %5 audio tracks.").arg(form.width).arg(form.height)
                        .arg(rateNames[rateIndex()]).arg(form.videoTracks).arg(form.audioTracks.length)
        return p
    }
    function picked(what, paths) {
        if (what === "import") {
            let added = 0
            for (const p of paths) added += sequencePresets.importFile(p)
            toast.show(added > 0 ? qsTr("Imported %n sequence preset(s)", "", added) : qsTr("No sequence presets in that file."))
            expanded = Object.assign({}, expanded, { Custom: true })
        }
    }
    // The tree, flattened: a family row, then its presets when open.
    readonly property var rows: {
        const out = []
        const families = sequencePresets.families.concat([{ name: "Custom", presets: sequencePresets.custom }])
        for (const family of families) {
            out.push({ family: family.name, header: true, count: family.presets.length })
            if (expanded[family.name])
                for (const p of family.presets)
                    out.push({ family: family.name, header: false, preset: p })
        }
        return out
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        // Tabs
        Row {
            spacing: 2
            Repeater {
                model: dialog.tabs
                delegate: Rectangle {
                    required property int modelData
                    width: label.implicitWidth + 24
                    height: 26
                    radius: 3
                    color: dialog.tab === modelData ? Style.header : "transparent"
                    border.color: dialog.tab === modelData ? Style.border : "transparent"
                    Text {
                        id: label
                        anchors.centerIn: parent
                        text: dialog.tabNames[parent.modelData]
                        color: dialog.tab === parent.modelData ? Style.text : Style.textDim
                        font.pixelSize: Style.body
                        renderType: Text.NativeRendering
                    }
                    MouseArea { anchors.fill: parent; onClicked: dialog.tab = parent.modelData }
                }
            }
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: dialog.tab

            // ---- Sequence Presets ----
            RowLayout {
                spacing: 12
                ColumnLayout {
                    Layout.preferredWidth: 360
                    Layout.maximumWidth: 360
                    Layout.fillHeight: true
                    Text { text: qsTr("Available Presets"); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        color: Style.field
                        border.color: Style.fieldBorder
                        ListView {
                            WheelScroller {}
                            id: presetList
                            anchors.fill: parent
                            anchors.margins: 1
                            clip: true
                            // Rows only while open: a closed dialog's window
                            // still lays its list out.
                            model: dialog.visible ? dialog.rows : []
                            ScrollBar.vertical: PScrollBar {}
                            delegate: Rectangle {
                                required property var modelData
                                readonly property bool isSelected: !modelData.header && dialog.selected && dialog.selected.name === modelData.preset.name
                                                                   && dialog.selected.family === modelData.preset.family
                                width: ListView.view.width
                                height: 22
                                color: isSelected ? Style.accent : mouse.containsMouse ? Style.hover : "transparent"
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: parent.modelData.header ? 6 : 26
                                    text: parent.modelData.header ? (dialog.expanded[parent.modelData.family] ? "▾  " : "▸  ") + (parent.modelData.family === "Custom" ? qsTr("Custom") : parent.modelData.family)
                                                                  : parent.modelData.preset.name
                                    color: Style.text
                                    font.pixelSize: Style.body
                                    renderType: Text.NativeRendering
                                }
                                MouseArea {
                                    id: mouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    onClicked: {
                                        if (parent.modelData.header) {
                                            const next = Object.assign({}, dialog.expanded)
                                            next[parent.modelData.family] = !next[parent.modelData.family]
                                            dialog.expanded = next
                                        } else {
                                            dialog.pick(parent.modelData.preset)
                                        }
                                    }
                                }
                            }
                        }
                    }
                    RowLayout {
                        PButton {
                            text: qsTr("Delete Preset")
                            enabled: dialog.selected !== null && !!dialog.selected.custom
                            onClicked: { sequencePresets.remove(dialog.selected.name); dialog.selected = null }
                        }
                        PButton {
                            text: qsTr("Import Presets…")
                            onClicked: win.openFiles("sequence:import", qsTr("Import Sequence Presets"), true, qsTr("Sequence presets"), ["*.json", "*.sqpreset"])
                        }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Text { text: qsTr("Description"); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        color: Style.field
                        border.color: Style.fieldBorder
                        Text {
                            anchors.fill: parent
                            anchors.margins: 10
                            text: dialog.selected ? (dialog.selected.description || "") : qsTr("Choose a preset for the kind of footage you'll edit.")
                            color: Style.text
                            font.pixelSize: Style.body
                            wrapMode: Text.Wrap
                            renderType: Text.NativeRendering
                        }
                    }
                }
            }

            // ---- Settings ----
            ScrollView {
                WheelScroller {}
                id: settingsScroll
                contentWidth: availableWidth
                GridLayout {
                    width: settingsScroll.availableWidth - 12
                    columns: 2
                    columnSpacing: 12
                    rowSpacing: 8
                    Label { text: qsTr("Editing Mode:") }
                    PComboBox {
                        Layout.preferredWidth: 240
                        boxed: true
                        model: dialog.editingModes
                        currentIndex: Math.max(0, dialog.editingModes.indexOf(dialog.form.settings.editingMode))
                        onActivated: (index) => {
                            dialog.setS("editingMode", dialog.editingModes[index])
                            // DNx and camera-raw modes preview best in an intermediate codec.
                            const mode = dialog.editingModes[index]
                            dialog.setS("previewFormat", mode.startsWith("DNx") ? "dnxhr" : mode === "ARRI Cinema" || mode === "RED R3D" ? "prores" : "auto")
                        }
                    }
                    Label { text: qsTr("Timebase:") }
                    PComboBox {
                        Layout.preferredWidth: 240
                        boxed: true
                        model: dialog.rateNames
                        currentIndex: dialog.rateIndex()
                        onActivated: (index) => { dialog.set("fpsNum", dialog.rates[index][0]); dialog.set("fpsDen", dialog.rates[index][1]) }
                    }
                    Heading { text: qsTr("Video") }
                    Label { text: qsTr("Frame Size:") }
                    RowLayout {
                        PTextField {
                            id: widthField
                            Layout.preferredWidth: 70
                            text: dialog.form.width
                            validator: IntValidator { bottom: 16; top: 16384 }
                            onEditingFinished: dialog.set("width", parseInt(text) || dialog.form.width)
                        }
                        Text { text: qsTr("horizontal"); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                        PTextField {
                            id: heightField
                            Layout.preferredWidth: 70
                            text: dialog.form.height
                            validator: IntValidator { bottom: 16; top: 16384 }
                            onEditingFinished: dialog.set("height", parseInt(text) || dialog.form.height)
                        }
                        Text {
                            text: qsTr("vertical   %1").arg((dialog.form.width * dialog.form.settings.pixelAspect / Math.max(1, dialog.form.height)).toFixed(3) + ":1")
                            color: Style.textDim
                            font.pixelSize: Style.small
                            renderType: Text.NativeRendering
                        }
                    }
                    Label { text: qsTr("Pixel Aspect Ratio:") }
                    PComboBox {
                        Layout.preferredWidth: 280
                        boxed: true
                        model: dialog.aspects.map(a => a.label)
                        currentIndex: Math.max(0, dialog.aspects.findIndex(a => Math.abs(a.value - dialog.form.settings.pixelAspect) < 0.0005))
                        onActivated: (index) => dialog.setS("pixelAspect", dialog.aspects[index].value)
                    }
                    Label { text: qsTr("Fields:") }
                    PComboBox {
                        Layout.preferredWidth: 280
                        boxed: true
                        readonly property var values: ["progressive", "upper", "lower"]
                        model: [qsTr("No Fields (Progressive Scan)"), qsTr("Upper Field First"), qsTr("Lower Field First")]
                        currentIndex: Math.max(0, values.indexOf(dialog.form.settings.fieldOrder))
                        onActivated: (index) => dialog.setS("fieldOrder", values[index])
                    }
                    Label { text: qsTr("Display Format:") }
                    PComboBox {
                        Layout.preferredWidth: 280
                        boxed: true
                        readonly property bool dropRate: dialog.form.fpsDen === 1001
                        model: dropRate ? [qsTr("Drop-Frame Timecode (00;00;00;00)"), qsTr("Non Drop-Frame Timecode (00:00:00:00)")]
                                        : [qsTr("%1 Timecode").arg(dialog.rateNames[dialog.rateIndex()].replace(" fps", " fps"))]
                        currentIndex: dropRate && !dialog.form.dropFrame ? 1 : 0
                        onActivated: (index) => dialog.set("dropFrame", index === 0)
                    }
                    Label { text: qsTr("Working Color Space:") }
                    PComboBox {
                        Layout.preferredWidth: 280
                        boxed: true
                        readonly property var values: ["rec709", "rec2100pq", "rec2100hlg"]
                        model: ["Rec. 709", "Rec. 2100 PQ", "Rec. 2100 HLG"]
                        currentIndex: Math.max(0, values.indexOf(dialog.form.settings.workingColorSpace))
                        onActivated: (index) => dialog.setS("workingColorSpace", values[index])
                    }
                    Label { text: "" }
                    RowLayout {
                        spacing: 8
                        PCheckBox {
                            objectName: "autoToneMap"
                            text: qsTr("Auto Tone Map Media")
                            checked: dialog.form.settings.autoToneMap !== false
                            onToggled: dialog.setS("autoToneMap", checked)
                        }
                        PComboBox {
                            objectName: "toneMapMethod"
                            Layout.preferredWidth: 150
                            boxed: true
                            enabled: dialog.form.settings.autoToneMap !== false
                            readonly property var values: ["clip", "neutral", "filmic"]
                            model: [qsTr("Clip"), qsTr("Neutral"), qsTr("Filmic")]
                            currentIndex: Math.max(0, values.indexOf(dialog.form.settings.toneMapMethod || "neutral"))
                            onActivated: (index) => dialog.setS("toneMapMethod", values[index])
                        }
                    }
                    Label { text: ""; visible: dialog.settingsMode }
                    PCheckBox {
                        visible: dialog.settingsMode
                        enabled: dialog.form.width !== dialog.originalSize[0] || dialog.form.height !== dialog.originalSize[1]
                        text: qsTr("Scale motion effects proportionally when changing frame size")
                        checked: dialog.form.scaleMotion
                        onToggled: dialog.set("scaleMotion", checked)
                    }
                    Heading { text: qsTr("Audio") }
                    Label { text: qsTr("Sample Rate:") }
                    PComboBox {
                        Layout.preferredWidth: 160
                        boxed: true
                        readonly property var values: [32000, 44100, 48000, 96000]
                        model: values.map(v => qsTr("%1 Hz").arg(v))
                        currentIndex: Math.max(0, values.indexOf(dialog.form.settings.audioRate))
                        onActivated: (index) => dialog.setS("audioRate", values[index])
                    }
                    Label { text: qsTr("Pan Law:") }
                    PComboBox {
                        objectName: "panLawBox"
                        Layout.preferredWidth: 240
                        boxed: true
                        readonly property var values: ["balance", "-3", "-4.5", "-6"]
                        model: [qsTr("Balance (0 dB center)"), qsTr("-3 dB (constant power)"), qsTr("-4.5 dB"), qsTr("-6 dB (linear)")]
                        currentIndex: Math.max(0, values.indexOf(dialog.form.settings.panLaw || "balance"))
                        onActivated: (index) => dialog.setS("panLaw", values[index])
                    }
                    Heading { text: qsTr("Video Previews") }
                    Label { text: qsTr("Preview File Format:") }
                    PComboBox {
                        Layout.preferredWidth: 240
                        boxed: true
                        readonly property var values: ["auto", "h264", "prores", "dnxhr"]
                        model: [qsTr("Automatic (H.264, GPU first)"), qsTr("H.264"), qsTr("Apple ProRes 422 HQ"), qsTr("DNxHR HQ")]
                        currentIndex: Math.max(0, values.indexOf(dialog.form.settings.previewFormat))
                        onActivated: (index) => dialog.setS("previewFormat", values[index])
                    }
                    Label { text: qsTr("Width / Height:") }
                    RowLayout {
                        PCheckBox {
                            text: qsTr("Frame size")
                            checked: dialog.form.settings.previewWidth === 0
                            onToggled: {
                                dialog.setS("previewWidth", checked ? 0 : Math.round(dialog.form.width / 4) * 2)
                                dialog.setS("previewHeight", checked ? 0 : Math.round(dialog.form.height / 4) * 2)
                            }
                        }
                        PTextField {
                            visible: dialog.form.settings.previewWidth > 0
                            Layout.preferredWidth: 64
                            text: dialog.form.settings.previewWidth
                            validator: IntValidator { bottom: 16; top: 16384 }
                            onEditingFinished: dialog.setS("previewWidth", parseInt(text) || 0)
                        }
                        PTextField {
                            visible: dialog.form.settings.previewWidth > 0
                            Layout.preferredWidth: 64
                            text: dialog.form.settings.previewHeight
                            validator: IntValidator { bottom: 16; top: 16384 }
                            onEditingFinished: dialog.setS("previewHeight", parseInt(text) || 0)
                        }
                    }
                    Label { text: "" }
                    PCheckBox { text: qsTr("Maximum Bit Depth"); checked: dialog.form.settings.maxBitDepth; onToggled: dialog.setS("maxBitDepth", checked) }
                    Label { text: "" }
                    PCheckBox { text: qsTr("Maximum Render Quality"); checked: dialog.form.settings.maxRenderQuality; onToggled: dialog.setS("maxRenderQuality", checked) }
                    Label { text: "" }
                    PCheckBox {
                        objectName: "compositeLinear"
                        text: qsTr("Composite in Linear Color (requires GPU acceleration or max render quality)")
                        checked: !!dialog.form.settings.compositeLinear
                        onToggled: dialog.setS("compositeLinear", checked)
                    }
                    // Motion blur, as After Effects' Composition Settings >
                    // Advanced: layers with their Motion Blur switch on (and
                    // Transform effects using the composition's shutter)
                    // blur with these.
                    Heading { text: qsTr("Motion Blur") }
                    Label { text: qsTr("Shutter Angle:") }
                    RowLayout {
                        PTextField {
                            objectName: "shutterAngle"
                            Layout.preferredWidth: 60
                            text: dialog.form.settings.shutterAngle !== undefined ? dialog.form.settings.shutterAngle : 180
                            validator: DoubleValidator { bottom: 0; top: 720 }
                            onEditingFinished: dialog.setS("shutterAngle", Math.max(0, Math.min(720, parseFloat(text) || 0)))
                        }
                        Text { text: "°"; color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                    }
                    Label { text: qsTr("Shutter Phase:") }
                    RowLayout {
                        PTextField {
                            objectName: "shutterPhase"
                            Layout.preferredWidth: 60
                            text: dialog.form.settings.shutterPhase !== undefined ? dialog.form.settings.shutterPhase : -90
                            validator: DoubleValidator { bottom: -360; top: 360 }
                            onEditingFinished: dialog.setS("shutterPhase", Math.max(-360, Math.min(360, parseFloat(text) || 0)))
                        }
                        Text { text: "°"; color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                    }
                    Label { text: qsTr("Samples Per Frame:") }
                    PTextField {
                        objectName: "blurSamples"
                        Layout.preferredWidth: 60
                        text: dialog.form.settings.blurSamples !== undefined ? dialog.form.settings.blurSamples : 16
                        validator: IntValidator { bottom: 2; top: 64 }
                        onEditingFinished: dialog.setS("blurSamples", Math.max(2, Math.min(64, parseInt(text) || 16)))
                    }
                    Label { text: qsTr("Adaptive Sample Limit:") }
                    PTextField {
                        objectName: "blurSampleLimit"
                        Layout.preferredWidth: 60
                        text: dialog.form.settings.blurSampleLimit !== undefined ? dialog.form.settings.blurSampleLimit : 128
                        validator: IntValidator { bottom: 2; top: 256 }
                        onEditingFinished: dialog.setS("blurSampleLimit", Math.max(2, Math.min(256, parseInt(text) || 128)))
                    }
                    Text {
                        Layout.columnSpan: 2
                        Layout.fillWidth: true
                        visible: dialog.settingsMode
                        text: qsTr("Changing the timebase keeps every edit at the same time in seconds.")
                        color: Style.textDim
                        font.pixelSize: Style.small
                        wrapMode: Text.Wrap
                        renderType: Text.NativeRendering
                    }
                }
            }

            // ---- Tracks ----
            ColumnLayout {
                spacing: 8
                Heading { text: qsTr("Video") }
                RowLayout {
                    PTextField {
                        Layout.preferredWidth: 50
                        text: dialog.form.videoTracks
                        validator: IntValidator { bottom: 1; top: 32 }
                        onEditingFinished: dialog.set("videoTracks", Math.max(1, Math.min(32, parseInt(text) || 3)))
                    }
                    Label { text: qsTr("video tracks") }
                }
                Heading { text: qsTr("Audio") }
                RowLayout {
                    Label { text: qsTr("Mix:") }
                    PComboBox {
                        Layout.preferredWidth: 150
                        boxed: true
                        readonly property var values: ["stereo", "5.1", "multichannel", "mono"]
                        model: [qsTr("Stereo"), "5.1", qsTr("Multichannel"), qsTr("Mono")]
                        currentIndex: Math.max(0, values.indexOf(dialog.form.settings.audioMix))
                        onActivated: (index) => dialog.setS("audioMix", values[index])
                    }
                    Label { visible: dialog.form.settings.audioMix === "multichannel"; text: qsTr("Number of Channels:") }
                    PTextField {
                        visible: dialog.form.settings.audioMix === "multichannel"
                        Layout.preferredWidth: 50
                        text: dialog.form.settings.audioChannels
                        validator: IntValidator { bottom: 1; top: 32 }
                        onEditingFinished: dialog.setS("audioChannels", parseInt(text) || 2)
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: Style.field
                    border.color: Style.fieldBorder
                    ListView {
                        WheelScroller {}
                        id: trackList
                        anchors.fill: parent
                        anchors.margins: 1
                        clip: true
                        model: dialog.form.audioTracks
                        header: Row {
                            spacing: 8
                            leftPadding: 8
                            height: 24
                            Repeater {
                                model: [[qsTr("Track"), 70], [qsTr("Track Name"), 200], [qsTr("Track Type"), 140], [qsTr("Pan/Balance"), 120]]
                                Text { required property var modelData; width: modelData[1]; height: 24; verticalAlignment: Text.AlignVCenter; text: modelData[0]; color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                            }
                        }
                        delegate: Rectangle {
                            id: trackRow
                            required property int index
                            required property var modelData
                            width: ListView.view.width
                            height: 30
                            color: trackList.currentIndex === index ? Style.hover : "transparent"
                            MouseArea { anchors.fill: parent; onClicked: trackList.currentIndex = trackRow.index }
                            Row {
                                x: 8
                                spacing: 8
                                anchors.verticalCenter: parent.verticalCenter
                                Text { width: 70; text: qsTr("Audio %1").arg(trackRow.index + 1); color: Style.text; font.pixelSize: Style.body; anchors.verticalCenter: parent.verticalCenter; renderType: Text.NativeRendering }
                                PTextField { width: 200; text: trackRow.modelData.name; placeholderText: qsTr("Audio %1").arg(trackRow.index + 1); onEditingFinished: dialog.setTrack(trackRow.index, "name", text) }
                                PComboBox {
                                    width: 140
                                    boxed: true
                                    readonly property var values: ["", "mono", "adaptive", "5.1"]
                                    model: [qsTr("Standard"), qsTr("Mono"), qsTr("Adaptive"), "5.1"]
                                    currentIndex: Math.max(0, values.indexOf(trackRow.modelData.kind || ""))
                                    onActivated: (i) => dialog.setTrack(trackRow.index, "kind", values[i])
                                }
                                PTextField {
                                    width: 60
                                    text: trackRow.modelData.pan
                                    validator: IntValidator { bottom: -100; top: 100 }
                                    onEditingFinished: dialog.setTrack(trackRow.index, "pan", Math.max(-100, Math.min(100, parseInt(text) || 0)))
                                }
                            }
                        }
                    }
                }
                RowLayout {
                    PButton {
                        text: qsTr("Add")
                        enabled: dialog.form.audioTracks.length < 32
                        onClicked: dialog.set("audioTracks", dialog.form.audioTracks.concat([{ name: "", kind: "", pan: 0 }]))
                    }
                    PButton {
                        text: qsTr("Delete")
                        enabled: dialog.form.audioTracks.length > 1
                        onClicked: {
                            const at = Math.max(0, Math.min(trackList.currentIndex, dialog.form.audioTracks.length - 1))
                            dialog.set("audioTracks", dialog.form.audioTracks.filter((t, i) => i !== (trackList.currentIndex >= 0 ? at : dialog.form.audioTracks.length - 1)))
                        }
                    }
                }
            }

            // ---- VR Video ----
            GridLayout {
                columns: 2
                columnSpacing: 12
                rowSpacing: 8
                Label { text: qsTr("Projection:") }
                PComboBox {
                    Layout.preferredWidth: 200
                    boxed: true
                    readonly property var values: ["none", "equirectangular"]
                    model: [qsTr("None"), qsTr("Equirectangular")]
                    currentIndex: Math.max(0, values.indexOf(dialog.form.settings.vrProjection))
                    onActivated: (index) => dialog.setS("vrProjection", values[index])
                }
                Label { text: qsTr("Layout:") }
                PComboBox {
                    Layout.preferredWidth: 260
                    boxed: true
                    enabled: dialog.form.settings.vrProjection !== "none"
                    readonly property var values: ["mono", "overUnder", "sideBySide"]
                    model: [qsTr("Monoscopic"), qsTr("Stereoscopic - Over/Under"), qsTr("Stereoscopic - Side by Side")]
                    currentIndex: Math.max(0, values.indexOf(dialog.form.settings.vrLayout))
                    onActivated: (index) => dialog.setS("vrLayout", values[index])
                }
                Label { text: qsTr("Captured View:") }
                RowLayout {
                    enabled: dialog.form.settings.vrProjection !== "none"
                    PTextField { Layout.preferredWidth: 56; text: dialog.form.settings.vrHorizontal; validator: IntValidator { bottom: 1; top: 360 }
                                 onEditingFinished: dialog.setS("vrHorizontal", parseInt(text) || 360) }
                    Label { text: qsTr("° horizontal") }
                    PTextField { Layout.preferredWidth: 56; text: dialog.form.settings.vrVertical; validator: IntValidator { bottom: 1; top: 180 }
                                 onEditingFinished: dialog.setS("vrVertical", parseInt(text) || 180) }
                    Label { text: qsTr("° vertical") }
                }
                Text {
                    Layout.columnSpan: 2
                    Layout.preferredWidth: 520
                    text: qsTr("Exports from a VR sequence are marked as 360° video, with this layout and field of view.")
                    color: Style.textDim
                    font.pixelSize: Style.small
                    wrapMode: Text.Wrap
                    renderType: Text.NativeRendering
                }
                Item { Layout.columnSpan: 2; Layout.fillHeight: true }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Label { text: qsTr("Sequence Name:") }
            PTextField { id: nameField; Layout.fillWidth: true }
        }
    }

    component Label: Text {
        color: Style.text
        font.pixelSize: Style.body
        renderType: Text.NativeRendering
    }
    component Heading: Text {
        Layout.columnSpan: 2
        Layout.topMargin: 4
        color: Style.textDim
        font.pixelSize: Style.small
        font.weight: Font.DemiBold
        font.capitalization: Font.AllUppercase
        renderType: Text.NativeRendering
    }

    footerLeft: PButton {
        visible: !dialog.settingsMode && (dialog.tab === 1 || dialog.tab === 2)
        text: qsTr("Save Preset…")
        onClicked: prompt.ask(qsTr("Save Settings"), nameField.text, (name) => {
            if (sequencePresets.save(dialog.presetFromForm(name))) {
                dialog.expanded = Object.assign({}, dialog.expanded, { Custom: true })
                toast.show(qsTr("Saved sequence preset “%1”").arg(name.trim()))
            }
        })
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            onClicked: {
                const f = dialog.form
                if (dialog.settingsMode) {
                    timeline.applySequenceSettings(f.width, f.height, f.fpsNum, f.fpsDen, f.settings, f.scaleMotion)
                    timeline.dropFrame = f.dropFrame
                    timeline.renameSequence(timeline.activeSequence, nameField.text)
                } else {
                    timeline.newSequenceFrom({ name: nameField.text, width: f.width, height: f.height, fpsNum: f.fpsNum, fpsDen: f.fpsDen,
                                               dropFrame: f.dropFrame, settings: f.settings, videoTracks: f.videoTracks, audioTracks: f.audioTracks })
                }
                dialog.close()
            }
        }
    ]
}
