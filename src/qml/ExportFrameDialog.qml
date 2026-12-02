import QtCore
import QtQuick
import QtQuick.Layouts

// Export Frame (the camera button): the frame under the playhead as a
// still, named, in one of Premiere's formats, in a folder, and optionally
// imported into the project.
PDialog {
    id: dialog
    title: qsTr("Export Frame")
    width: 460
    property int frame: 0
    readonly property var formats: [
        { id: "bmp", label: "BMP", ext: "bmp" }, { id: "dpx", label: "DPX", ext: "dpx" },
        { id: "jpeg", label: "JPEG", ext: "jpg" }, { id: "exr", label: "OpenEXR", ext: "exr" },
        { id: "png", label: "PNG", ext: "png" }, { id: "targa", label: "Targa", ext: "tga" },
        { id: "tiff", label: "TIFF", ext: "tif" }
    ]
    property alias name: nameField.text
    property alias folder: folderField.text
    property alias formatIndex: formatBox.currentIndex
    property alias importIntoProject: importBox.checked
    readonly property string path: folder.replace(/\/$/, "") + "/" + name + "." + formats[formatIndex].ext

    function openAt(position) {
        frame = position
        name = timeline.activeName + " " + timeline.smpteTimecode(position).replace(/[:;]/g, "-")
        folder = prefs.exportFrameFolder !== "" ? prefs.exportFrameFolder
                 : decodeURIComponent(StandardPaths.writableLocation(StandardPaths.PicturesLocation).toString().replace(/^file:\/\//, ""))
        formatIndex = Math.max(0, formats.findIndex(f => f.id === prefs.exportFrameFormat))
        importIntoProject = prefs.exportFrameImport
        open()
    }
    function picked(paths) {
        if (paths.length > 0)
            folder = paths[0]
    }
    function save() {
        if (name.trim() === "")
            return false
        prefs.set("exportFrameFolder", folder)
        prefs.set("exportFrameFormat", formats[formatIndex].id)
        prefs.set("exportFrameImport", importIntoProject)
        const file = path
        if (!exporter.exportFrame(frame, file, formats[formatIndex].id)) {
            Ui.toast(qsTr("Couldn't export the frame. %1").arg(exporter.status))
            return false
        }
        if (importIntoProject)
            mediaPool.importFiles([file], Ui.projectBin)
        Ui.toast(qsTr("Saved %1").arg(file.split("/").pop()))
        close()
        return true
    }

    GridLayout {
        width: parent.width
        columns: 3
        rowSpacing: 10
        columnSpacing: 10
        Text { text: qsTr("Name:"); color: Style.text; font.pixelSize: Style.small; renderType: Text.NativeRendering }
        PTextField { id: nameField; objectName: "exportFrameName"; Layout.fillWidth: true; Layout.columnSpan: 2 }
        Text { text: qsTr("Format:"); color: Style.text; font.pixelSize: Style.small; renderType: Text.NativeRendering }
        PComboBox {
            id: formatBox
            objectName: "exportFrameFormat"
            Layout.preferredWidth: 160
            Layout.columnSpan: 2
            model: dialog.formats.map(f => f.label)
        }
        Text { text: qsTr("Path:"); color: Style.text; font.pixelSize: Style.small; renderType: Text.NativeRendering }
        PTextField { id: folderField; objectName: "exportFramePath"; Layout.fillWidth: true }
        PButton { text: qsTr("Browse…"); onClicked: win.openFolder("frame:folder", qsTr("Export Frame to…")) }
        Item { width: 1 }
        PCheckBox { id: importBox; objectName: "exportFrameImport"; text: qsTr("Import into project"); Layout.columnSpan: 2 }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.save() }
    ]
}
