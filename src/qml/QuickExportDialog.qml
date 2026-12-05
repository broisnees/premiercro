import QtCore
import QtQuick
import QtQuick.Layouts

// Quick Export from the header bar: a file name and location and a preset
// (the Match Source - Adaptive ones, one per destination such as
// YouTube or TikTok, or a saved one), then straight out
// with the sequence's own settings.
PDialog {
    id: dialog
    title: qsTr("Quick Export")
    width: 460
    property alias outputPath: pathField.text
    property alias presetIndex: presetBox.currentIndex
    readonly property var presets: exportDialog.allPresets
    readonly property var preset: presets[Math.max(0, Math.min(presetIndex, presets.length - 1))]

    function openNow() {
        const fromTemplate = exportDialog.templatePreset()
        presetIndex = fromTemplate ? Math.max(0, presets.findIndex(p => p.name === fromTemplate.name)) : 0
        const folder = StandardPaths.writableLocation(StandardPaths.MoviesLocation).toString().replace(/^file:\/\//, "")
        outputPath = decodeURIComponent(folder) + "/" + timeline.activeName + "." + exporter.extensionFor(preset.presetId)
        open()
    }
    function picked(paths) {
        if (paths.length > 0)
            outputPath = paths[0]
    }
    function settingsFor(p) {
        const s = Object.assign(exportDialog.sequenceDefaults(), p.settings || {})
        if (s.captions === "keep" && timeline.captions.length > 0)
            s.captions = timeline.showCaptions ? "burn" : "none"
        return s
    }
    function start() {
        if (outputPath.trim() === "" || exporter.running)
            return false
        exporter.start(outputPath, preset.presetId, false, settingsFor(preset))
        Ui.toast(qsTr("Exporting %1").arg(outputPath.split("/").pop()))
        close()
        return true
    }
    onPresetIndexChanged: if (outputPath !== "") outputPath = outputPath.replace(/\.[^./]+$/, "") + "." + exporter.extensionFor(preset.presetId)

    GridLayout {
        width: parent.width
        columns: 3
        rowSpacing: 10
        columnSpacing: 10
        Text { text: qsTr("File Name & Location"); color: Style.text; font.pixelSize: Style.small; renderType: Text.NativeRendering; Layout.columnSpan: 3 }
        PTextField { id: pathField; objectName: "quickExportPath"; Layout.fillWidth: true; Layout.columnSpan: 2 }
        PButton {
            text: qsTr("Browse…")
            onClicked: win.saveFile("quick:path", qsTr("Quick Export"), dialog.outputPath.split("/").pop(), qsTr("Media"),
                                    ["*." + exporter.extensionFor(dialog.preset.presetId)])
        }
        Text { text: qsTr("Preset"); color: Style.text; font.pixelSize: Style.small; renderType: Text.NativeRendering; Layout.columnSpan: 3 }
        PComboBox {
            id: presetBox
            objectName: "quickExportPreset"
            Layout.fillWidth: true
            Layout.columnSpan: 3
            model: dialog.presets.map(p => p.name)
        }
        Text {
            Layout.columnSpan: 3
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            // Summarized while open: each edit that moved the sequence's
            // length asked the exporter again for a closed dialog.
            text: !dialog.visible ? "" : exporter.summary(dialog.preset.presetId, dialog.settingsFor(dialog.preset), timeline.duration / Math.max(1, timeline.fps))
            color: Style.textDim
            font.pixelSize: Style.small
            renderType: Text.NativeRendering
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("Export"); primary: true; enabled: !exporter.running; onClicked: dialog.start() }
    ]
}
