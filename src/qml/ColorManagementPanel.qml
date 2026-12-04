import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Color Management (Window > Color Management, Premiere 25.2+): every color
// setting in one place, from the display down to the clip. Preferences
// (Display Color), the Project's, the Source Clip's (Input LUT, its color
// space, Preserve RGB), the Sequence's (Color Setup, Output Color Space,
// tone mapping) and the Sequence Clip's conversions. The same settings as
// Preferences, Project Settings, Source Settings and Sequence Settings.
Item {
    id: panel
    // Collapsed sections, by name.
    property var collapsed: ({})
    function toggle(name) { const next = Object.assign({}, collapsed); next[name] = !next[name]; collapsed = next }

    // The source clip: the one picked in the Project panel when it has the
    // keyboard, else the selected timeline clip's media, else the Source Monitor's.
    // Followed only while shown: a timeline click shouldn't re-probe the file
    // behind a hidden panel, and reading the whole clip on every slider tick
    // in the Color workspace cost each drag a frame.
    readonly property int clipId: visible && timeline.selection.length > 0 ? timeline.selection[0] : 0
    readonly property var clipData: { timeline.historyIndex; return clipId > 0 ? timeline.clip(clipId) : noClip }
    readonly property var noClip: ({})
    readonly property string sourcePath: {
        const picked = (Ui.projectSelection || []).filter(p => p && !p.startsWith("bin:") && !p.startsWith("sequence://") && !p.startsWith("search:"))
        if (Ui.activePanel === "project" && picked.length > 0)
            return picked[0].startsWith("subclip://") ? (mediaPool.get(picked[0]).path || "") : picked[0]
        if (clipData.kind === "media" && clipData.path)
            return clipData.path
        return session.sourcePath || ""
    }
    property int revision: 0
    Connections { target: mediaPool; function onSourceSettingsChanged() { panel.revision++ } function onOrganizationChanged() { panel.revision++ } }
    readonly property var source: { revision; return sourcePath !== "" ? mediaPool.get(sourcePath) : ({}) }
    readonly property int override: { revision; return sourcePath !== "" ? mediaPool.colorOverride(sourcePath) : -1 }
    readonly property int detected: sourcePath !== "" ? mediaPool.detectedLog(sourcePath) : 0
    // HDR as the file says (probed once per file shown).
    readonly property string hdr: sourcePath !== "" && !sourcePath.startsWith("sequence://") ? (mediaPool.probe(sourcePath).hdr || "") : ""
    readonly property string mediaSpace: hdr === "PQ" ? "Rec. 2100 PQ" : hdr === "HLG" ? "Rec. 2100 HLG"
                                       : detected > 0 ? mediaPool.logName(detected) : "Rec. 709"
    readonly property var overrideChoices: [0, 3, 4, 5, 6, 7]
    readonly property var seq: timeline.sequenceSettings || ({})
    readonly property string working: seq.workingColorSpace || "rec709"
    function setSeq(key, value) {
        const info = timeline.sequenceInfo(timeline.activeSequence)
        const next = Object.assign({}, timeline.sequenceSettings)
        next[key] = value
        timeline.applySequenceSettings(info.width, info.height, info.fpsNum, info.fpsDen, next, false)
    }
    // Sequence Clip settings: this clip's, and with Apply to all clip
    // instances every use of its media in the sequence.
    readonly property var clipColor: clipData.colorClip || ({})
    property bool allInstances: false
    function setClipColor(key, value) {
        const v = {}
        v[key] = value
        timeline.setClipColor([clipId], v, allInstances)
    }
    function setProject(key, value) { const v = {}; v[key] = value; project.setSettings(v) }
    readonly property bool sourceIsHdr: hdr !== "" && override !== 99
    readonly property string workingName: working === "rec2100pq" ? "Rec. 2100 PQ" : working === "rec2100hlg" ? "Rec. 2100 HLG" : "Rec. 709"

    component Heading: Rectangle {
        id: head
        property string name
        property string title
        property string detail: ""
        Layout.fillWidth: true
        Layout.topMargin: 6
        height: 26
        color: "transparent"
        Row {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            Text { text: panel.collapsed[head.name] ? "▸" : "▾"; color: Style.text; font.pixelSize: Style.body }
            Text { text: head.title; color: Style.strong; font.pixelSize: Style.body; font.weight: Font.DemiBold }
            Text { text: head.detail; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideMiddle; width: Math.max(0, head.width - 160) }
        }
        MouseArea { anchors.fill: parent; onClicked: panel.toggle(head.name) }
    }
    component Row2: RowLayout {
        property string label
        default property alias content: holder.data
        Layout.fillWidth: true
        Layout.leftMargin: 14
        spacing: 8
        Text { Layout.preferredWidth: Math.min(220, panel.width * 0.42); text: parent.label; color: parent.enabled ? Style.text : Style.textFaint; font.pixelSize: Style.body; elide: Text.ElideRight }
        Item { id: holder; Layout.fillWidth: true; implicitHeight: childrenRect.height; height: implicitHeight }
    }

    Flickable {
        WheelScroller {}
        anchors.fill: parent
        anchors.margins: 8
        contentHeight: column.height + 16
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: PScrollBar {}
        ColumnLayout {
            id: column
            width: parent.width - 12
            spacing: 6

            // ---- Preferences ----
            Heading { name: "prefs"; title: qsTr("Preferences") }
            ColumnLayout {
                visible: !panel.collapsed.prefs
                Layout.fillWidth: true
                PCheckBox {
                    Layout.leftMargin: 14
                    objectName: "cmDisplayColor"
                    text: qsTr("Display Color Management")
                    checked: prefs.colorDisplayManagement === true
                    onToggled: prefs.set("colorDisplayManagement", checked)
                }
                PCheckBox { Layout.leftMargin: 14; text: qsTr("Extended Dynamic Range Monitoring"); enabled: false; checked: false }
            }

            // ---- Project ----
            Heading { name: "project"; title: qsTr("Project:"); detail: project.title }
            ColumnLayout {
                visible: !panel.collapsed.project
                Layout.fillWidth: true
                Row2 {
                    label: qsTr("HDR Graphics White (Nits):")
                    PComboBox {
                        objectName: "cmGraphicsWhite"
                        width: parent.width
                        readonly property var values: [100, 203, 300]
                        model: [qsTr("100 (51% HLG, 51% PQ)"), qsTr("203 (75% HLG, 58% PQ)"), qsTr("300 (83% HLG, 62% PQ)")]
                        currentIndex: Math.max(0, values.indexOf(Number(project.settings.hdrGraphicsWhite)))
                        onActivated: (i) => panel.setProject("hdrGraphicsWhite", values[i])
                    }
                }
                Row2 {
                    label: qsTr("3D LUT Interpolation:")
                    PComboBox {
                        width: parent.width
                        readonly property var values: ["tetrahedral", "trilinear"]
                        model: [qsTr("Tetrahedral (requires GPU acceleration)"), qsTr("Trilinear")]
                        currentIndex: Math.max(0, values.indexOf(project.settings.lutInterpolation))
                        onActivated: (i) => panel.setProject("lutInterpolation", values[i])
                    }
                }
                Row2 {
                    label: qsTr("Viewer Gamma:")
                    PComboBox {
                        width: parent.width
                        readonly property var values: [2.4, 2.2, 1.96]
                        model: [qsTr("2.4 (Broadcast)"), qsTr("2.2 (Web)"), qsTr("1.96 (QuickTime)")]
                        currentIndex: Math.max(0, values.findIndex(v => Math.abs(v - Number(project.settings.viewerGamma)) < 0.01))
                        onActivated: (i) => panel.setProject("viewerGamma", values[i])
                    }
                }
                PCheckBox {
                    Layout.leftMargin: 14
                    objectName: "cmAutoLog"
                    text: qsTr("Color Manage Auto Detected Log and Raw Media")
                    checked: project.settings.colorManageLogRaw === true
                    onToggled: panel.setProject("colorManageLogRaw", checked)
                }
                PCheckBox {
                    Layout.leftMargin: 14
                    text: qsTr("Enable Color Space Aware Effects")
                    checked: project.settings.colorSpaceAwareEffects === true
                    onToggled: panel.setProject("colorSpaceAwareEffects", checked)
                }
            }

            // ---- Source Clip ----
            Heading { name: "source"; title: qsTr("Source Clip:"); detail: panel.sourcePath !== "" ? (panel.source.name || panel.sourcePath.split("/").pop()) : qsTr("(none)") }
            ColumnLayout {
                visible: !panel.collapsed.source
                enabled: panel.sourcePath !== "" && panel.source.hasVideo !== false
                Layout.fillWidth: true
                Row2 {
                    label: qsTr("Input LUT:")
                    InputLutBox {
                        objectName: "cmInputLut"
                        width: parent.width
                        value: { panel.revision; return panel.sourcePath !== "" ? mediaPool.inputLut(panel.sourcePath) : "" }
                        onPicked: (path) => mediaPool.setInputLut([panel.sourcePath], path)
                    }
                }
                RowLayout {
                    Layout.leftMargin: 14
                    Layout.fillWidth: true
                    PRadio {
                        objectName: "cmUseMedia"
                        Layout.preferredWidth: Math.min(220, panel.width * 0.42)
                        text: qsTr("Use Media Color Space:")
                        checked: panel.override < 0
                        enabled: panel.override !== 99
                        onClicked: mediaPool.setColorOverride([panel.sourcePath], -1)
                    }
                    Text { text: panel.mediaSpace; color: Style.text; font.pixelSize: Style.body }
                }
                RowLayout {
                    Layout.leftMargin: 14
                    Layout.fillWidth: true
                    PRadio {
                        objectName: "cmOverride"
                        Layout.preferredWidth: Math.min(220, panel.width * 0.42)
                        text: qsTr("Override Media Color Space:")
                        checked: panel.override >= 0 && panel.override !== 99
                        enabled: panel.override !== 99
                        onClicked: mediaPool.setColorOverride([panel.sourcePath], overrideBox.choice())
                    }
                    PComboBox {
                        id: overrideBox
                        objectName: "cmOverrideSpace"
                        Layout.fillWidth: true
                        enabled: panel.override >= 0 && panel.override !== 99
                        function choice() { return panel.overrideChoices[Math.max(0, currentIndex)] }
                        model: panel.overrideChoices.map(t => mediaPool.logName(t))
                        currentIndex: Math.max(0, panel.overrideChoices.indexOf(panel.override))
                        onActivated: (i) => mediaPool.setColorOverride([panel.sourcePath], panel.overrideChoices[i])
                    }
                }
                PCheckBox {
                    Layout.leftMargin: 14
                    objectName: "cmPreserveRgb"
                    text: qsTr("Preserve RGB (disable input color management for this item)")
                    checked: panel.override === 99
                    onToggled: mediaPool.setColorOverride([panel.sourcePath], checked ? 99 : -1)
                }
                PButton {
                    Layout.alignment: Qt.AlignRight
                    text: qsTr("Source Settings…")
                    onClicked: sourceSettingsDialog.openFor([panel.sourcePath])
                }
            }

            // ---- Sequence ----
            Heading { name: "sequence"; title: qsTr("Sequence:"); detail: timeline.activeName }
            ColumnLayout {
                visible: !panel.collapsed.sequence
                Layout.fillWidth: true
                Row2 {
                    label: qsTr("Color Setup:")
                    PComboBox {
                        objectName: "cmColorSetup"
                        width: parent.width
                        readonly property var values: ["rec709", "rec2100pq", "rec2100hlg"]
                        model: [qsTr("Direct Rec. 709 (SDR)"), qsTr("Direct Rec. 2100 PQ (HDR)"), qsTr("Direct Rec. 2100 HLG (HDR)")]
                        currentIndex: Math.max(0, values.indexOf(panel.working))
                        onActivated: (i) => panel.setSeq("workingColorSpace", values[i])
                    }
                }
                Row2 {
                    label: qsTr("Output Color Space:")
                    PComboBox {
                        width: parent.width
                        readonly property var values: ["rec709", "rec2100pq", "rec2100hlg"]
                        model: ["Rec. 709", "Rec. 2100 PQ", "Rec. 2100 HLG"]
                        currentIndex: Math.max(0, values.indexOf(panel.working))
                        onActivated: (i) => panel.setSeq("workingColorSpace", values[i])
                    }
                }
                Row2 {
                    label: qsTr("Output Peak Luminance:")
                    enabled: false
                    PComboBox { width: parent.width; model: [qsTr("Working and Output Color Spaces Match")] }
                }
                Heading { name: "advanced"; title: qsTr("Advanced"); Layout.leftMargin: 14 }
                ColumnLayout {
                    visible: panel.collapsed.advanced === false
                    Layout.fillWidth: true
                    PCheckBox {
                        Layout.leftMargin: 28
                        objectName: "cmAutoToneMap"
                        text: qsTr("Auto Tone Map Media")
                        checked: panel.seq.autoToneMap !== false
                        onToggled: panel.setSeq("autoToneMap", checked)
                    }
                }
            }

            // ---- Sequence Clip ----
            Heading { name: "clip"; title: qsTr("Sequence Clip:"); detail: panel.clipId > 0 ? (panel.clipData.name || "") : qsTr("(none selected)") }
            ColumnLayout {
                visible: !panel.collapsed.clip
                enabled: panel.clipId > 0 && panel.clipData.kind === "media"
                Layout.fillWidth: true
                Row2 {
                    label: qsTr("Color Space Input Conversion:")
                    Text {
                        width: parent.width
                        text: panel.sourceIsHdr || (panel.override >= 3 && panel.override !== 99) || (panel.override < 0 && panel.detected > 0 && project.settings.colorManageLogRaw === true)
                              ? qsTr("%1 to %2").arg(panel.override >= 3 && panel.override !== 99 ? mediaPool.logName(panel.override) : panel.mediaSpace).arg(panel.workingName)
                              : qsTr("Input and Working Color Spaces Match")
                        color: Style.text
                        font.pixelSize: Style.body
                        wrapMode: Text.WordWrap
                    }
                }
                Row2 {
                    label: qsTr("Color Space Output Conversion:")
                    Text { width: parent.width; text: qsTr("Working and Output Color Spaces Match"); color: Style.text; font.pixelSize: Style.body }
                }
                Row2 {
                    label: qsTr("Input Tone Mapping:")
                    enabled: panel.sourceIsHdr
                    PComboBox {
                        objectName: "cmToneMap"
                        width: parent.width
                        readonly property var values: ["clip", "neutral", "filmic"]
                        model: panel.sourceIsHdr ? [qsTr("Clip"), qsTr("Neutral"), qsTr("Filmic")] : [qsTr("Input and Working Color Spaces Match")]
                        currentIndex: panel.sourceIsHdr ? Math.max(0, values.indexOf(panel.seq.toneMapMethod || "neutral")) : 0
                        onActivated: (i) => { if (panel.sourceIsHdr) panel.setSeq("toneMapMethod", values[i]) }
                    }
                }
                // This clip's own conversion (Premiere 26): gamut compression
                // and the tone mapping's exposure, highlight color and knee.
                Row2 {
                    label: qsTr("Input Gamut Compression:")
                    enabled: panel.sourceIsHdr
                    PCheckBox {
                        objectName: "cmGamutCompress"
                        text: qsTr("Compress out-of-gamut colors")
                        checked: panel.clipColor.gamutCompress === true
                        onToggled: panel.setClipColor("gamutCompress", checked)
                    }
                }
                Row2 {
                    label: qsTr("Exposure:")
                    enabled: panel.sourceIsHdr
                    HotNumber {
                        objectName: "cmToneExposure"
                        width: parent.width
                        value: panel.clipColor.exposure !== undefined ? panel.clipColor.exposure : 0
                        from: -4; to: 4; step: 0.05; decimals: 2; suffix: qsTr(" stops")
                        onEdited: (v) => panel.setClipColor("exposure", v)
                    }
                }
                Row2 {
                    label: qsTr("Highlight Saturation:")
                    enabled: panel.sourceIsHdr
                    HotNumber {
                        objectName: "cmHighlightSat"
                        width: parent.width
                        value: (panel.clipColor.highlightSat !== undefined ? panel.clipColor.highlightSat : 1) * 100
                        from: 0; to: 100; step: 1; decimals: 0; suffix: " %"
                        onEdited: (v) => panel.setClipColor("highlightSat", v / 100)
                    }
                }
                Row2 {
                    label: qsTr("Knee:")
                    enabled: panel.sourceIsHdr
                    HotNumber {
                        objectName: "cmKnee"
                        width: parent.width
                        value: (panel.clipColor.knee !== undefined ? panel.clipColor.knee : 0.8) * 100
                        from: 30; to: 98; step: 1; decimals: 0; suffix: " %"
                        onEdited: (v) => panel.setClipColor("knee", v / 100)
                    }
                }
                RowLayout {
                    Layout.leftMargin: 14
                    PCheckBox {
                        objectName: "cmAllInstances"
                        text: qsTr("Apply to all clip instances")
                        checked: panel.allInstances
                        onToggled: panel.allInstances = checked
                    }
                    Item { Layout.fillWidth: true }
                    PButton {
                        text: qsTr("Reset")
                        enabled: Object.keys(panel.clipColor).length > 0
                        onClicked: timeline.setClipColor([panel.clipId], { gamutCompress: null, exposure: null, highlightSat: null, knee: null }, panel.allInstances)
                    }
                }
            }
            Item { height: 8 }
        }
    }
}
