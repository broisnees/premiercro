import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// File > Project Settings: General, Color, Scratch Disks and Ingest
// Settings, as Premiere lays them out. Everything here is saved in the
// project. Changes collect in a draft; OK applies them, Cancel drops them.
PDialog {
    id: dialog
    objectName: "projectSettingsDialog"
    title: qsTr("Project Settings")
    width: 760
    bodyHeight: 560
    property int tab: 0
    property var draft: ({})
    readonly property var tabs: [qsTr("General"), qsTr("Color"), qsTr("Scratch Disks"), qsTr("Ingest Settings")]

    function open(index) {
        tab = index === undefined ? 0 : index
        draft = Object.assign({}, project.settings)
        visible = true
    }
    function set(key, value) {
        const next = Object.assign({}, draft)
        next[key] = value
        draft = next
    }
    function apply() {
        project.setSettings(draft)
        close()
    }

    // The renderer the monitors draw with, by its graphics API.
    readonly property string rendererName: {
        const api = GraphicsInfo.api
        return api === GraphicsInfo.Vulkan ? qsTr("Vulkan") : api === GraphicsInfo.Metal ? qsTr("Metal")
             : api === GraphicsInfo.Direct3D11 || api === GraphicsInfo.Direct3D12 ? qsTr("Direct3D")
             : api === GraphicsInfo.OpenGL ? qsTr("OpenGL") : api === GraphicsInfo.Software ? "" : qsTr("GPU")
    }

    component Label2: Text {
        Layout.preferredWidth: 150
        horizontalAlignment: Text.AlignRight
        color: enabled ? Style.text : Style.textFaint
        font.family: Style.font
        font.pixelSize: Style.body
        renderType: Text.NativeRendering
    }
    component Hint: Text {
        Layout.fillWidth: true
        color: Style.textDim
        font.family: Style.font
        font.pixelSize: Style.small
        wrapMode: Text.Wrap
        renderType: Text.NativeRendering
    }
    // A choice stored in the draft.
    component DraftChoice: PComboBox {
        property string key
        property var values: []
        property var labels: []
        Layout.preferredWidth: 300
        model: labels
        currentIndex: Math.max(0, values.findIndex(v => String(v) === String(dialog.draft[key])))
        onActivated: (index) => dialog.set(key, values[index])
    }
    component Percent: PTextField {
        property string key
        Layout.preferredWidth: 56
        horizontalAlignment: Text.AlignHCenter
        text: String(Math.round(Number(dialog.draft[key]) * 10) / 10)
        validator: DoubleValidator { bottom: 0; top: 50 }
        onEditingFinished: {
            const v = Number(text)
            if (!isNaN(v))
                dialog.set(key, Math.max(0, Math.min(50, v)))
        }
    }
    component DraftCheck: PCheckBox {
        property string key
        checked: dialog.draft[key] === true
        onToggled: dialog.set(key, checked)
    }
    // A Scratch Disks row: where one kind of file goes, with Browse… and
    // the path and free space under it.
    component ScratchRow: ColumnLayout {
        id: scratch
        property string key
        property string kind
        property string label
        property bool allowCache: true
        Layout.fillWidth: true
        spacing: 4
        readonly property string choice: String(dialog.draft[key] || "project")
        readonly property bool custom: !["project", "documents", "cache"].includes(choice)
        // Where it resolves to, with the draft's choice.
        readonly property string resolved: {
            if (choice === "project")
                return project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/")) : qsTr("(the media cache until the project is saved)")
            if (choice === "documents")
                return qsTr("Documents/Premiercro")
            if (choice === "cache")
                return prefs.cacheDirectory
            return choice
        }
        RowLayout {
            spacing: 10
            Label2 { text: scratch.label }
            PComboBox {
                objectName: "scratch_" + scratch.kind
                Layout.preferredWidth: 280
                readonly property var values: scratch.allowCache ? ["project", "documents", "cache", "custom"] : ["project", "documents", "custom"]
                model: scratch.allowCache ? [qsTr("Same as Project"), qsTr("Documents"), qsTr("Media Cache"), scratch.custom ? scratch.choice : qsTr("Custom…")]
                                          : [qsTr("Same as Project"), qsTr("Documents"), scratch.custom ? scratch.choice : qsTr("Custom…")]
                currentIndex: scratch.custom ? values.length - 1 : Math.max(0, values.indexOf(scratch.choice))
                onActivated: (index) => {
                    if (values[index] === "custom")
                        win.chooseFolder(qsTr("Choose a folder for %1").arg(scratch.label.replace(":", "")), (path) => dialog.set(scratch.key, path))
                    else
                        dialog.set(scratch.key, values[index])
                }
            }
            PButton {
                text: qsTr("Browse…")
                onClicked: win.chooseFolder(qsTr("Choose a folder for %1").arg(scratch.label.replace(":", "")), (path) => dialog.set(scratch.key, path))
            }
        }
        Text {
            Layout.leftMargin: 160
            Layout.fillWidth: true
            readonly property double free: project.freeSpace(scratch.custom ? scratch.choice : scratch.choice === "cache" ? prefs.cacheDirectory : scratch.resolved)
            text: scratch.resolved + (free >= 0 ? "   ·   " + qsTr("%1 GB free").arg((free / 1e9).toFixed(1)) : "")
            color: Style.textDim
            elide: Text.ElideMiddle
            font.family: Style.font
            font.pixelSize: Style.small
            renderType: Text.NativeRendering
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 14

        RowLayout {
            spacing: 10
            Text { text: qsTr("Project:"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox {
                Layout.fillWidth: true
                model: [project.title + ".pcro"]
                enabled: false
            }
        }
        SettingsTabs {
            objectName: "projectSettingsTabs"
            labels: dialog.tabs
            current: dialog.tab
            onPicked: (index) => dialog.tab = index
        }

        ScrollView {
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            StackLayout {
                width: parent.width
                currentIndex: dialog.tab

                ColumnLayout { // General
                    spacing: 18
                    SettingsGroup {
                        title: qsTr("Video Rendering and Playback")
                        RowLayout {
                            spacing: 10
                            Label2 { text: qsTr("Renderer:"); enabled: false }
                            PComboBox {
                                Layout.preferredWidth: 420
                                enabled: false
                                model: [dialog.rendererName !== "" ? qsTr("GPU Acceleration (%1) - Recommended").arg(dialog.rendererName) : qsTr("Software Only")]
                            }
                        }
                        RowLayout {
                            spacing: 10
                            Label2 { text: qsTr("Preview Cache:"); enabled: false }
                            PComboBox { Layout.preferredWidth: 160; enabled: false; model: [qsTr("None")] }
                        }
                        Hint { text: qsTr("The monitors and exports always render on the GPU when one is available; render previews go to the Video Previews scratch disk.") }
                    }
                    SettingsGroup {
                        title: qsTr("Video")
                        RowLayout {
                            spacing: 10
                            Label2 { text: qsTr("Display Format:") }
                            DraftChoice {
                                objectName: "videoDisplayFormat"
                                key: "videoDisplayFormat"
                                values: ["timecode", "frames", "feet16", "feet35"]
                                labels: [qsTr("Timecode"), qsTr("Frames"), qsTr("Feet + Frames 16mm"), qsTr("Feet + Frames 35mm")]
                            }
                        }
                        Hint { text: qsTr("How times show in the monitors, the timeline and the panels. Frames count from 0 or 1 as Preferences > Media > Frame Count says.") }
                    }
                    SettingsGroup {
                        title: qsTr("Audio")
                        RowLayout {
                            spacing: 10
                            Label2 { text: qsTr("Display Format:") }
                            DraftChoice {
                                key: "audioDisplayFormat"
                                values: ["samples", "ms"]
                                labels: [qsTr("Audio Samples"), qsTr("Milliseconds")]
                            }
                        }
                        Hint { text: qsTr("The units Show Audio Time Units uses in Effect Controls.") }
                    }
                    SettingsGroup {
                        title: qsTr("Action and Title Safe Areas")
                        RowLayout {
                            spacing: 10
                            Label2 { text: qsTr("Title Safe Area") }
                            Percent { objectName: "titleSafeH"; key: "titleSafeH" }
                            Text { text: qsTr("% horizontal"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
                            Percent { key: "titleSafeV" }
                            Text { text: qsTr("% vertical"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
                        }
                        RowLayout {
                            spacing: 10
                            Label2 { text: qsTr("Action Safe Area") }
                            Percent { key: "actionSafeH" }
                            Text { text: qsTr("% horizontal"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
                            Percent { key: "actionSafeV" }
                            Text { text: qsTr("% vertical"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
                        }
                        Hint { text: qsTr("The share of the frame each margin of the Program Monitor's Safe Margins takes, split between the two sides.") }
                    }
                }

                ColumnLayout { // Color
                    spacing: 14
                    SettingsGroup {
                        title: qsTr("Color Settings")
                        RowLayout {
                            spacing: 10
                            Label2 { text: qsTr("HDR Graphics White (Nits):"); Layout.preferredWidth: 190 }
                            DraftChoice {
                                objectName: "hdrGraphicsWhite"
                                key: "hdrGraphicsWhite"
                                values: [100, 203, 300]
                                labels: [qsTr("100 (51% HLG, 51% PQ)"), qsTr("203 (75% HLG, 58% PQ)"), qsTr("300 (83% HLG, 63% PQ)")]
                            }
                        }
                        RowLayout {
                            spacing: 10
                            Label2 { text: qsTr("3D LUT Interpolation:"); Layout.preferredWidth: 190 }
                            DraftChoice {
                                objectName: "lutInterpolation"
                                key: "lutInterpolation"
                                values: ["trilinear", "tetrahedral"]
                                labels: [qsTr("Trilinear"), qsTr("Tetrahedral (requires GPU acceleration)")]
                            }
                        }
                        RowLayout {
                            spacing: 10
                            Label2 { text: qsTr("Viewer Gamma:"); Layout.preferredWidth: 190 }
                            DraftChoice {
                                objectName: "viewerGamma"
                                key: "viewerGamma"
                                values: [1.96, 2.2, 2.4]
                                labels: [qsTr("1.96 (QuickTime)"), qsTr("2.2 (Web)"), qsTr("2.4 (Broadcast)")]
                            }
                        }
                        DraftCheck { key: "colorManageLogRaw"; text: qsTr("Color Manage Auto Detected Log and Raw Media") }
                        DraftCheck { key: "colorSpaceAwareEffects"; text: qsTr("Enable Color Space Aware Effects") }
                    }
                    Hint {
                        text: qsTr("HDR Graphics White sets where sequence white sits when HDR media is converted to the Rec. 709 sequence. Viewer Gamma applies to the monitors while Preferences > Color > Display Color Management is on. Log media (detected from the file's transfer or camera tags) is converted from log to Rec. 709 when its option is on; Color Space Aware Effects apply exposure in linear light.")
                    }
                    PButton { text: qsTr("Open Preferences > Color…"); onClicked: { dialog.close(); preferencesDialog.openNamed("Color") } }
                }

                ColumnLayout { // Scratch Disks
                    spacing: 16
                    Hint { text: qsTr("Where this project's files go. “Same as Project” is a folder beside the project file.") }
                    ScratchRow { key: "scratchCapturedAudio"; kind: "capturedAudio"; label: qsTr("Captured Audio:"); allowCache: false }
                    ScratchRow { key: "scratchVideoPreviews"; kind: "videoPreviews"; label: qsTr("Video Previews:") }
                    ScratchRow { key: "scratchAudioPreviews"; kind: "audioPreviews"; label: qsTr("Audio Previews:") }
                    ScratchRow { key: "scratchAutoSave"; kind: "autoSave"; label: qsTr("Project Auto Save:") }
                    Hint { text: qsTr("Captured Audio holds voice-over takes. Previews already rendered stay where they were made and are used again if that folder is chosen again.") }
                }

                ColumnLayout { // Ingest Settings
                    spacing: 14
                    RowLayout {
                        spacing: 10
                        DraftCheck { objectName: "ingestEnabled"; key: "ingestEnabled"; text: qsTr("Ingest") }
                        DraftChoice {
                            objectName: "ingestMode"
                            enabled: dialog.draft.ingestEnabled === true
                            key: "ingestMode"
                            values: ["copy", "transcode", "proxy", "copyProxy"]
                            labels: [qsTr("Copy"), qsTr("Transcode"), qsTr("Create Proxies"), qsTr("Copy and Create Proxies")]
                        }
                    }
                    ColumnLayout {
                        enabled: dialog.draft.ingestEnabled === true
                        spacing: 12
                        Layout.fillWidth: true
                        ScratchRow {
                            visible: dialog.draft.ingestMode !== "proxy"
                            key: "ingestDestination"
                            kind: "ingest"
                            label: qsTr("Primary Destination:")
                            allowCache: false
                        }
                        RowLayout {
                            visible: dialog.draft.ingestMode === "transcode"
                            spacing: 10
                            Label2 { text: qsTr("Preset:") }
                            DraftChoice {
                                key: "ingestPreset"
                                values: ["prores422", "proresLt", "dnxhr", "h264"]
                                labels: [qsTr("Apple ProRes 422 (match source size)"), qsTr("Apple ProRes 422 LT"), qsTr("DNxHR HQ (MXF)"), qsTr("H.264 High Quality")]
                            }
                        }
                        RowLayout {
                            visible: dialog.draft.ingestMode === "proxy" || dialog.draft.ingestMode === "copyProxy"
                            spacing: 10
                            Label2 { text: qsTr("Proxy Preset:") }
                            PComboBox {
                                Layout.preferredWidth: 300
                                readonly property var codecs: ["h264", "prores"]
                                model: [qsTr("H.264 (small files)"), qsTr("Apple ProRes 422 Proxy")]
                                currentIndex: Math.max(0, codecs.indexOf(prefs.mediaProxyCodec))
                                onActivated: (index) => prefs.set("mediaProxyCodec", codecs[index])
                            }
                            PComboBox {
                                Layout.preferredWidth: 140
                                readonly property var heights: [360, 540, 720, 1080]
                                model: ["640 × 360", "960 × 540", "1280 × 720", "1920 × 1080"]
                                currentIndex: Math.max(0, heights.indexOf(prefs.mediaProxyHeight))
                                onActivated: (index) => prefs.set("mediaProxyHeight", heights[index])
                            }
                        }
                    }
                    Hint {
                        text: dialog.draft.ingestMode === "copy" ? qsTr("Imported files are copied to the destination, and the project switches to the copies once each is complete.")
                            : dialog.draft.ingestMode === "transcode" ? qsTr("Imported files are re-encoded with ffmpeg into the destination at full size, and the project switches to the new files once each is done.")
                            : dialog.draft.ingestMode === "proxy" ? qsTr("Proxies are made for imported video in the background; Toggle Proxies plays them.")
                            : qsTr("Imported files are copied to the destination, then proxies are made from the copies.")
                    }
                    Text {
                        visible: ingest.busy
                        text: qsTr("Ingesting %1 — %2% (%3 waiting)").arg(ingest.current.split("/").pop()).arg(Math.round(ingest.progress * 100)).arg(ingest.queued)
                        color: Style.textDim
                        font.pixelSize: Style.small
                        renderType: Text.NativeRendering
                    }
                }
            }
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { objectName: "projectSettingsOk"; text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
