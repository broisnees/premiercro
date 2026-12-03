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
    // Import mode hands the files to its own settings instead.
    property var importHandler: null
    function importFiles(paths) {
        if (!paths.length)
            return
        if (importHandler)
            importHandler(paths)
        else
            mediaPool.importFiles(paths, Ui.projectBin)
    }
    function importPicked() { importFiles(picked.length ? picked : []) }

    // The keyboard (panel.browser.*): Shift+Left and Shift+Right pick the
    // directory list or the media list, Up and Down move in it, Enter
    // opens a folder or imports a file, Shift+O shows it in the Source monitor.
    property string focusList: "media"
    property int cursor: -1
    onFolderChanged: cursor = -1
    function activate() {
        Ui.activePanel = "browser"
        browser.forceActiveFocus()
    }
    function pick(index) {
        if (index < 0 || index >= files.count)
            return
        cursor = index
        const path = pathOf(files.get(index, "fileUrl"))
        picked = [path]
        if (!files.get(index, "fileIsDir") && !/\.a1edit$/i.test(path))
            session.previewFile(path)
        list.positionViewAtIndex(index, ListView.Contain)
    }
    function command(name) {
        const placeIndex = places.findIndex(p => pathOf(p.url) === folderPath)
        switch (name) {
        case "directoryList": focusList = "directory"; break
        case "mediaList":
            focusList = "media"
            if (cursor < 0)
                pick(0)
            break
        case "up": case "down": {
            const step = name === "down" ? 1 : -1
            if (focusList === "directory")
                folder = places[Math.max(0, Math.min(places.length - 1, placeIndex < 0 ? 0 : placeIndex + step))].url
            else
                pick(Math.max(0, Math.min(files.count - 1, cursor < 0 ? 0 : cursor + step)))
            break
        }
        case "open":
            if (focusList === "media" && cursor >= 0) {
                const path = pathOf(files.get(cursor, "fileUrl"))
                if (files.get(cursor, "fileIsDir"))
                    folder = files.get(cursor, "fileUrl")
                else if (/\.a1edit$/i.test(path))
                    Ui.run("internal.openPath:" + path)
                else
                    browser.importFiles([path])
            }
            break
        case "import": importPicked(); break
        case "openInSource":
            if (picked.length > 0 && !/\.a1edit$/i.test(picked[0])) {
                session.previewFile(picked[0])
                Ui.activeMonitor = "source"
                Ui.showSourceTab()
            }
            break
        }
    }
    PanelKeys { id: keys; panel: "browser" }
    Keys.onShortcutOverride: (event) => keys.override(event)
    Keys.onPressed: (event) => keys.press(event)

    FolderListModel {
        id: files
        folder: browser.folder
        showDirsFirst: true
        showDotAndDotDot: false
        showHidden: false
        nameFilters: ["*.mp4", "*.mov", "*.mkv", "*.webm", "*.avi", "*.mxf", "*.m4v", "*.mts", "*.m2ts", "*.mpg", "*.wmv",
                      "*.wav", "*.mp3", "*.aac", "*.m4a", "*.flac", "*.ogg", "*.opus", "*.aif", "*.aiff",
                      "*.png", "*.jpg", "*.jpeg", "*.tif", "*.tiff", "*.bmp", "*.gif", "*.webp", "*.a1edit",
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
            // Which list the keyboard is in.
            Rectangle {
                anchors.right: parent.right
                width: 2
                height: parent.height
                color: Style.accent
                visible: Ui.activePanel === "browser"
                opacity: browser.focusList === "directory" ? 1 : 0.25
            }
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
                        MouseArea { id: placeMouse; anchors.fill: parent; hoverEnabled: true; onClicked: { browser.activate(); browser.focusList = "directory"; browser.folder = modelData.url } }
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
                WheelScroller {}
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: files
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: PScrollBar {}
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
                            browser.activate()
                            browser.focusList = "media"
                            browser.cursor = row.index
                            if (event.modifiers & Qt.ControlModifier)
                                browser.picked = row.chosen ? browser.picked.filter(p => p !== row.path) : browser.picked.concat([row.path])
                            else
                                browser.picked = [row.path]
                            if (!row.fileIsDir && !/\.a1edit$/i.test(row.fileName))
                                session.previewFile(row.path)
                            if (event.button === Qt.RightButton)
                                rowMenu.popup()
                        }
                        onDoubleClicked: {
                            if (row.fileIsDir)
                                browser.folder = row.fileUrl
                            else if (/\.a1edit$/i.test(row.fileName))
                                Ui.run("internal.openPath:" + row.path)
                            else
                                browser.importFiles([row.path])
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
