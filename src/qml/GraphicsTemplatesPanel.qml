import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere 25's Graphics Templates panel: every motion graphics template,
// built in and installed, as a still of how it looks, to search, add at
// the playhead (double-click, or drag onto the Program Monitor) and manage.
// Editing what's added happens in the Properties panel and Essential
// Graphics.
Item {
    id: panel
    property string query: ""
    // 0 all, 1 built in, 2 my templates, 3 local template folders
    property int source: 0
    readonly property var shown: Ui.filterTemplates(library.templates, query, source)
    property string selectedPath: ""

    function add(path) {
        const id = library.insertTemplate(path, program.position)
        if (id)
            timeline.selectIds([id])
        return id
    }
    function durationText(seconds) {
        return seconds >= 60 ? qsTr("%1:%2").arg(Math.floor(seconds / 60)).arg(String(Math.round(seconds % 60)).padStart(2, "0"))
                             : qsTr("%1 s").arg(Math.round(seconds * 10) / 10)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            PTextField {
                objectName: "templateSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search templates")
                text: panel.query
                onTextChanged: panel.query = text
            }
            PComboBox {
                objectName: "templateSource"
                Layout.preferredWidth: 130
                model: [qsTr("All"), qsTr("Built In"), qsTr("My Templates"), qsTr("Local Folders")]
                currentIndex: panel.source
                onActivated: (index) => panel.source = index
            }
            IconButton { icon: "folder"; tip: qsTr("Install Motion Graphics Template…"); onClicked: Ui.run("graphics.installTemplate") }
            IconButton { id: foldersButton; icon: "newBin"; tip: qsTr("Local Templates Folders"); onClicked: folderMenu.popup(foldersButton, 0, foldersButton.height) }
            TemplateFoldersMenu { id: folderMenu }
        }
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            text: qsTr("%n template(s)", "", panel.shown.length)
            color: Style.textFaint
            font.pixelSize: Style.small
        }
        GridView {
            id: grid
            objectName: "templateGrid"
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 6
            clip: true
            cellWidth: Math.max(150, width / Math.max(1, Math.floor(width / 180)))
            cellHeight: cellWidth * 9 / 16 + 46
            model: panel.shown
            ScrollBar.vertical: PScrollBar {}
            delegate: Item {
                id: card
                required property var modelData
                width: GridView.view.cellWidth
                height: GridView.view.cellHeight
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 4
                    radius: Style.radius
                    color: mouse.containsMouse ? Style.hover : Style.panelAlt
                    border.color: panel.selectedPath === card.modelData.path ? Style.accent : "#333"
                    Column {
                        anchors.fill: parent
                        anchors.margins: 6
                        spacing: 3
                        Image {
                            width: parent.width
                            height: width * 9 / 16
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                            cache: false
                            source: library.templateThumbnail(card.modelData.path)
                            Text {
                                anchors { right: parent.right; bottom: parent.bottom; margins: 3 }
                                text: panel.durationText(card.modelData.seconds)
                                color: "white"
                                style: Text.Outline
                                styleColor: "black"
                                font.pixelSize: Style.small
                            }
                        }
                        Text { width: parent.width; text: card.modelData.name; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight }
                        Text {
                            width: parent.width
                            text: card.modelData.description || (card.modelData.builtIn ? qsTr("Built in") : card.modelData.folder ? card.modelData.folder.split("/").pop() : qsTr("My template"))
                            color: Style.textFaint
                            font.pixelSize: Style.small
                            elide: Text.ElideRight
                        }
                    }
                    MouseArea {
                        id: mouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (event) => {
                            panel.selectedPath = card.modelData.path
                            if (event.button === Qt.RightButton)
                                menu.popup()
                        }
                        onDoubleClicked: panel.add(card.modelData.path)
                        PTip { visible: mouse.containsMouse && !mouse.pressed; text: qsTr("Double-click to add at the playhead") }
                    }
                    PMenu {
                        id: menu
                        PMenuItem { text: qsTr("Add at Playhead"); onTriggered: panel.add(card.modelData.path) }
                        PMenuItem { text: qsTr("Delete Template"); enabled: !card.modelData.builtIn && !card.modelData.folder; onTriggered: library.deleteTemplate(card.modelData.path) }
                    }
                }
            }
        }
        Text {
            Layout.fillWidth: true
            Layout.margins: 8
            visible: panel.shown.length === 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: library.templates.length ? qsTr("No templates match.") : qsTr("No templates yet: save a graphic as one, or install one.")
            color: Style.textFaint
            font.pixelSize: Style.small
        }
    }
}
