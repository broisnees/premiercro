import QtQuick

// Local Templates Folders: folders whose templates show among the others,
// read in place. Add one, or pick one to stop reading it.
PMenu {
    id: menu
    PMenuItem {
        text: qsTr("Add Local Templates Folder…")
        onTriggered: win.chooseFolder(qsTr("Local Templates Folder"), (folder) => library.addTemplateFolder(folder))
    }
    PMenuSeparator { visible: library.templateFolders.length > 0 }
    Repeater {
        model: library.templateFolders
        PMenuItem {
            required property string modelData
            text: qsTr("Remove %1").arg(modelData.split("/").pop())
            onTriggered: library.removeTemplateFolder(modelData)
        }
    }
}
