import QtCore
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Qt.labs.folderlistmodel

// Premiere's Media Browser: walk the disk, preview a file in the Source
// monitor without importing it, and import files or whole folders (as bins)
// with a double-click, the Import button or a drag into the Project panel.
Item {
    id: browser
    property url folder: StandardPaths.writableLocation(StandardPaths.MoviesLocation)
    property var picked: []
    readonly property string folderPath: decodeURIComponent(folder.toString().replace(/^file:\/\//, ""))
    readonly property var places: [
        { name: qsTr("Home"), url: StandardPaths.writableLocation(StandardPaths.HomeLocation) },
        { name: qsTr("Movies"), url: StandardPaths.writableLocation(StandardPaths.MoviesLocation) },
        { name: qsTr("Music"), url: StandardPaths.writableLocation(StandardPaths.MusicLocation) },
        { name: qsTr("Pictures"), url: StandardPaths.writableLocation(StandardPaths.PicturesLocation) },
        { name: qsTr("Desktop"), url: StandardPaths.writableLocation(StandardPaths.DesktopLocation) },
        { name: qsTr("Downloads"), url: StandardPaths.writableLocation(StandardPaths.DownloadLocation) }
    ].concat(project.path !== "" ? [{ name: qsTr("Project Folder"), url: "file://" + project.path.substring(0, project.path.lastIndexOf("/")) }] : [])
    function pathOf(url) { return decodeURIComponent(url.toString().replace(/^file:\/\//, "")) }
    function importPicked() {
        const paths = picked.length ? picked : []
        if (paths.length)
            mediaPool.importFiles(paths, Ui.projectBin)
    }

    FolderListModel {
        id: files
        folder: browser.folder
        showDirsFirst: true
        showDotAndDotDot: false
        showHidden: false
        nameFilters: ["*.mp4", "*.mov", "*.mkv", "*.webm", "*.avi", "*.mxf", "*.m4v", "*.mts", "*.m2ts", "*.mpg", "*.wmv",
                      "*.wav", "*.mp3", "*.aac", "*.m4a", "*.flac", "*.ogg", "*.opus", "*.aif", "*.aiff",
                      "*.png", "*.jpg", "*.jpeg", "*.tif", "*.tiff", "*.bmp", "*.gif", "*.webp", "*.pcro",
                      "*.MP4", "*.MOV", "*.MKV", "*.WAV", "*.MP3", "*.PNG", "*.JPG", "*.JPEG"]
        caseSensitive: false
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0
        // Places.
        Rectangle {
            Layout.preferredWidth: 130
            Layout.fillHeight: true
            color: Style.panelAlt
            Column {
                anchors.fill: parent
                anchors.topMargin: 6
                Repeater {
                    model: browser.places
                    Rectangle {
                        required property var modelData
                        width: parent.width
                        height: 24
                        color: browser.pathOf(modelData.url) === browser.folderPath ? Style.selection : placeMouse.containsMouse ? Style.hover : "transparent"
                        Icon { x: 8; anchors.verticalCenter: parent.verticalCenter; name: "folder"; size: 12; color: "#b9a46a" }
                        Text { x: 26; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 30; text: modelData.name; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight }
                        MouseArea { id: placeMouse; anchors.fill: parent; hoverEnabled: true; onClicked: browser.folder = modelData.url }
                    }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            RowLayout {
                Layout.fillWidth: true
                Layout.margins: 6
                spacing: 4
                IconButton {
                    icon: "chevronUp"
                    iconSize: 11
                    tip: qsTr("Up one folder")
                    enabled: browser.folderPath !== "/"
                    onClicked: browser.folder = "file://" + (browser.folderPath.substring(0, browser.folderPath.lastIndexOf("/")) || "/")
                }
                PTextField {
                    Layout.fillWidth: true
                    text: browser.folderPath
                    onAccepted: browser.folder = "file://" + text
                }
            }
            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: files
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    id: row
                    required property string fileName
                    required property url fileUrl
                    required property bool fileIsDir
                    required property int index
                    readonly property string path: browser.pathOf(fileUrl)
                    readonly property bool chosen: browser.picked.includes(path)
                    width: ListView.view.width
                    height: 24
                    color: chosen ? Style.selection : rowMouse.containsMouse ? Style.hover : index % 2 ? Style.panelAlt : "transparent"
                    Icon {
                        x: 8
                        anchors.verticalCenter: parent.verticalCenter
                        name: row.fileIsDir ? "folder" : /\.(wav|mp3|aac|m4a|flac|ogg|opus|aif|aiff)$/i.test(row.fileName) ? "wave" : "film"
                        size: 12
                        color: row.fileIsDir ? "#b9a46a" : Style.textDim
                    }
                    Text { x: 26; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 34; text: row.fileName; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideMiddle }
                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (event) => {
                            if (event.modifiers & Qt.ControlModifier)
                                browser.picked = row.chosen ? browser.picked.filter(p => p !== row.path) : browser.picked.concat([row.path])
                            else
                                browser.picked = [row.path]
                            if (!row.fileIsDir && !row.fileName.endsWith(".pcro"))
                                session.previewFile(row.path)
                            if (event.button === Qt.RightButton)
                                rowMenu.popup()
                        }
                        onDoubleClicked: {
                            if (row.fileIsDir)
                                browser.folder = row.fileUrl
                            else if (row.fileName.endsWith(".pcro"))
                                Ui.run("internal.openPath:" + row.path)
                            else
                                mediaPool.importFiles([row.path], Ui.projectBin)
                        }
                    }
                    PMenu {
                        id: rowMenu
                        PMenuItem { text: qsTr("Import"); onTriggered: browser.importPicked() }
                        PMenuItem { enabled: !row.fileIsDir; text: qsTr("Open in Source Monitor"); onTriggered: session.previewFile(row.path) }
                        PMenuItem { text: qsTr("Reveal in File Manager"); onTriggered: Qt.openUrlExternally("file://" + browser.folderPath) }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: list.count === 0
                    text: qsTr("No media here.")
                    color: Style.textFaint
                    font.pixelSize: Style.body
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 30
                color: Style.header
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 6
                    Text { Layout.fillWidth: true; text: qsTr("%n selected", "", browser.picked.length); color: Style.textDim; font.pixelSize: Style.small }
                    PButton { text: qsTr("Import"); enabled: browser.picked.length > 0; onClicked: browser.importPicked() }
                }
            }
        }
    }
}
