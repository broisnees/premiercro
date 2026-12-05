import QtQuick
import QtQuick.Layouts

// File > Watch Folders… (and the Export dialog's queue): media dropped into
// a watched folder is encoded with that folder's preset into its Output
// folder, through the export queue (watchfolders.h). Add Folder uses the
// preset the Export dialog has set up.
PDialog {
    id: dialog
    title: qsTr("Watch Folders")
    width: 620
    function openNow() { open() }
    function addFolder() {
        win.chooseFolder(qsTr("Folder to watch"), (folder) => {
            const name = exportDialog.presetName !== "" ? exportDialog.presetName : exporter.presets.find(p => p.id === exportDialog.presetId)?.label || ""
            if (!watchFolders.add(folder, exportDialog.presetId, exportDialog.settings(), name))
                toast.show(qsTr("%1 is watched already, or isn't a folder.").arg(folder))
        })
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("New media in a watched folder is encoded once it has finished copying. Files already there when the folder is added are left alone; Encode Existing queues them.")
            color: Style.textDim
            font.pixelSize: Style.small
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 200
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                id: list
                objectName: "watchFolderList"
                anchors.fill: parent
                anchors.margins: 1
                clip: true
                model: watchFolders.folders
                delegate: Rectangle {
                    required property var modelData
                    width: ListView.view.width
                    height: 44
                    color: "transparent"
                    PCheckBox {
                        id: enabledBox
                        anchors { left: parent.left; leftMargin: 6; verticalCenter: parent.verticalCenter }
                        checked: modelData.enabled
                        onToggled: watchFolders.setEnabled(modelData.folder, checked)
                    }
                    Column {
                        anchors { left: enabledBox.right; leftMargin: 4; right: buttons.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
                        Text { width: parent.width; text: modelData.folder; color: modelData.enabled ? Style.text : Style.textDim; font.pixelSize: Style.body; elide: Text.ElideMiddle }
                        Text { width: parent.width; text: modelData.presetName + "  →  " + modelData.output; color: Style.textDim; font.pixelSize: Style.small; elide: Text.ElideMiddle }
                    }
                    Row {
                        id: buttons
                        anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
                        spacing: 4
                        PButton { text: qsTr("Use Export Preset"); onClicked: watchFolders.setPreset(modelData.folder, exportDialog.presetId, exportDialog.settings(), exportDialog.presetName) }
                        PButton { text: qsTr("Encode Existing"); onClicked: { const n = watchFolders.encodeExisting(modelData.folder); toast.show(n > 0 ? qsTr("%1 files to encode").arg(n) : qsTr("Nothing new to encode")) } }
                        IconButton { icon: "close"; iconSize: 8; tip: qsTr("Stop Watching"); onClicked: watchFolders.remove(modelData.folder) }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: list.count === 0
                    text: qsTr("No watch folders yet.")
                    color: Style.textDim
                    font.pixelSize: Style.small
                }
            }
        }
        Text {
            Layout.fillWidth: true
            visible: watchFolders.pending > 0 || watchFolders.recent.length > 0
            elide: Text.ElideRight
            color: Style.textDim
            font.pixelSize: Style.small
            text: watchFolders.pending > 0 ? qsTr("%1 files waiting or encoding").arg(watchFolders.pending)
                  : watchFolders.recent.length > 0 ? (watchFolders.recent[0].status === "done" ? qsTr("Last: %1 done").arg(watchFolders.recent[0].output.split("/").pop())
                                                                                             : qsTr("Last: %1").arg(watchFolders.recent[0].message)) : ""
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            PButton { objectName: "watchFolderAdd"; text: qsTr("Add Folder…"); onClicked: dialog.addFolder() }
            PButton { text: qsTr("Check Now"); onClicked: watchFolders.rescan() }
            Item { Layout.fillWidth: true }
            PButton { text: qsTr("Close"); onClicked: dialog.close() }
        }
    }
}
