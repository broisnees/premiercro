import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Production panel: the projects of the open production, each
// with its sequences and media. Double-click a project to open it; from
// another project, reference a sequence here or import its media (same
// files, same shared media cache); move a bin of the open project into
// another one from its menu, or by dragging the bin onto it.
Item {
    id: panel
    property var expanded: ({})
    function toggle(path) {
        const next = Object.assign({}, expanded)
        next[path] = !next[path]
        expanded = next
    }
    function openProject(path) {
        Ui.collab.host.guardUnsaved(() => production.openProject(path))
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            visible: !production.active
            Layout.fillWidth: true
            Layout.margins: 8
            spacing: 8
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("No production is open. A production is a folder of projects (episodes, reels) that share one media cache and can use each other's sequences and media. Put it on a shared folder to work on it from several machines.")
            }
            RowLayout {
                spacing: 6
                PButton { text: qsTr("New Production..."); primary: true; onClicked: Ui.run("file.newProduction") }
                PButton { text: qsTr("Open Production..."); onClicked: Ui.run("file.openProduction") }
            }
        }

        RowLayout {
            visible: production.active
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            Icon { name: "folder"; size: 16; color: Style.textDim }
            Label {
                Layout.fillWidth: true
                text: production.name
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            IconButton { icon: "plus"; tip: qsTr("New Project"); onClicked: newDialog.ask(qsTr("New Project"), qsTr("Project %1").arg(production.projects.length + 1), (name) => production.newProject(name)) }
            IconButton {
                icon: "import"
                tip: qsTr("Add Project to Production")
                onClicked: Ui.collab.chooseFile(false, qsTr("Add Project to Production"), "", qsTr("A1Edit project"), ["*.a1edit"],
                                                    (path) => production.addProject(path))
            }
        }
        Label {
            visible: production.active
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            Layout.bottomMargin: 4
            text: qsTr("Media cache: %1").arg(production.cacheFolder)
            color: Style.textFaint
            font.pixelSize: Style.small
            elide: Text.ElideMiddle
        }

        ListView {
            id: list
            objectName: "productionList"
            visible: production.active
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: production.projects
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            WheelScroller {}
            delegate: Column {
                id: entry
                required property var modelData
                required property int index
                readonly property bool open: !!panel.expanded[modelData.path]
                width: ListView.view.width

                Rectangle {
                    width: parent.width
                    height: 28
                    color: drop.containsDrag ? Qt.alpha(Style.accent, 0.3) : entry.modelData.current ? Style.selection : rowMouse.containsMouse ? Style.hover : "transparent"
                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (event) => {
                            if (event.button === Qt.RightButton)
                                rowMenu.popup()
                            else
                                panel.toggle(entry.modelData.path)
                        }
                        onDoubleClicked: if (!entry.modelData.current) panel.openProject(entry.modelData.path)
                    }
                    // A bin dragged from the Project panel moves into this project.
                    DropArea {
                        id: drop
                        anchors.fill: parent
                        keys: ["a1edit/bin"]
                        enabled: !entry.modelData.current
                        onDropped: {
                            const item = Ui.dragMedia
                            const id = item && item.isBin ? item.binId : 0
                            if (id > 0)
                                production.moveBin(id, entry.modelData.path)
                        }
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 6
                        spacing: 6
                        Icon { name: entry.open ? "chevronDown" : "chevronRight"; size: 12; color: Style.textDim }
                        Icon { name: "film"; size: 14; color: entry.modelData.current ? Style.accent : Style.textDim }
                        Label {
                            Layout.fillWidth: true
                            text: entry.modelData.name
                            font.weight: entry.modelData.current ? Font.DemiBold : Font.Normal
                            elide: Text.ElideRight
                        }
                        Label {
                            visible: entry.modelData.inUseBy !== ""
                            text: qsTr("In use by %1").arg(entry.modelData.inUseBy)
                            color: Style.warning
                            font.pixelSize: Style.small
                        }
                        Label {
                            text: qsTr("%1 seq, %2 media").arg(entry.modelData.sequences.length).arg(entry.modelData.media)
                            color: Style.textFaint
                            font.pixelSize: Style.small
                        }
                    }
                    PMenu {
                        id: rowMenu
                        PMenuItem { text: qsTr("Open Project"); enabled: !entry.modelData.current; onTriggered: panel.openProject(entry.modelData.path) }
                        PMenuItem {
                            text: qsTr("Rename...")
                            enabled: !entry.modelData.current
                            onTriggered: newDialog.ask(qsTr("Rename Project"), entry.modelData.name, (name) => production.renameProject(entry.modelData.path, name))
                        }
                        PMenu {
                            title: qsTr("Move Bin Here")
                            enabled: !entry.modelData.current && mediaPool.bins.length > 0
                            Repeater {
                                model: entry.modelData.current ? [] : mediaPool.bins
                                PMenuItem {
                                    required property var modelData
                                    text: modelData.name
                                    onTriggered: production.moveBin(modelData.id, entry.modelData.path)
                                }
                            }
                        }
                        PMenuSeparator {}
                        PMenuItem { text: qsTr("Remove from Production"); enabled: !entry.modelData.current; onTriggered: production.removeProject(entry.modelData.path) }
                    }
                }

                // Its sequences and media.
                Column {
                    visible: entry.open
                    width: parent.width
                    Repeater {
                        model: entry.open ? entry.modelData.sequences : []
                        Rectangle {
                            required property var modelData
                            width: entry.width
                            height: 24
                            color: seqMouse.containsMouse ? Style.hover : "transparent"
                            MouseArea { id: seqMouse; anchors.fill: parent; hoverEnabled: true }
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 32
                                anchors.rightMargin: 6
                                spacing: 6
                                Icon { name: "sequence"; size: 12; color: Style.sequenceClip }
                                Label { Layout.fillWidth: true; text: modelData.name + (modelData.referenced ? qsTr(" (reference)") : ""); elide: Text.ElideRight }
                                PButton {
                                    visible: !entry.modelData.current && !modelData.referenced
                                    compact: true
                                    text: qsTr("Reference Here")
                                    onClicked: production.referenceSequence(entry.modelData.path, modelData.id)
                                }
                            }
                        }
                    }
                    Repeater {
                        model: entry.open && !entry.modelData.current ? production.mediaOf(entry.modelData.path) : []
                        Rectangle {
                            required property var modelData
                            width: entry.width
                            height: 24
                            color: mediaMouse.containsMouse ? Style.hover : "transparent"
                            MouseArea { id: mediaMouse; anchors.fill: parent; hoverEnabled: true; onDoubleClicked: production.importMedia(entry.modelData.path, modelData.path) }
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 32
                                anchors.rightMargin: 6
                                spacing: 6
                                Icon { name: "film"; size: 12; color: modelData.online ? Style.textDim : Style.danger }
                                Label { Layout.fillWidth: true; text: modelData.name; elide: Text.ElideRight; color: modelData.online ? Style.text : Style.textFaint }
                                PButton {
                                    compact: true
                                    text: (mediaPool.revision, mediaPool.paths().includes(modelData.path)) ? qsTr("In This Project") : qsTr("Import")
                                    enabled: modelData.online && !(mediaPool.revision, mediaPool.paths().includes(modelData.path))
                                    onClicked: production.importMedia(entry.modelData.path, modelData.path)
                                }
                            }
                        }
                    }
                }
            }
        }

        // References in the open project.
        Label {
            visible: production.active && Object.keys(production.references).length > 0
            Layout.margins: 6
            text: qsTr("Referenced here (they follow their project):")
            color: Style.textDim
            font.pixelSize: Style.small
        }
        Repeater {
            model: production.active ? Object.keys(production.references) : []
            RowLayout {
                required property string modelData
                readonly property var ref: production.references[modelData]
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                spacing: 6
                Label { Layout.fillWidth: true; text: qsTr("%1 from %2").arg(ref.name).arg(String(ref.project).replace(/\.a1edit$/, "")); elide: Text.ElideRight }
                PButton { compact: true; text: qsTr("Make Local"); onClicked: production.breakReference(parseInt(modelData)) }
            }
        }
        Item { visible: !production.active; Layout.fillHeight: true }
    }

    PromptDialog { id: newDialog }

    component Label: Text {
        color: Style.text
        font.family: Style.font
        font.pixelSize: Style.body
        renderType: Text.NativeRendering
    }
}
