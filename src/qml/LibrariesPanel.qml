import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Libraries panel (Creative Cloud Libraries on a folder): logos and
// stills, color palettes, graphics and text styles, shared through a
// library folder that can sit on a shared drive. Drag an item onto the
// timeline (or double-click it) to use it; click a swatch to give the
// Essential Graphics panel's picked layer that fill, or to copy it.
Item {
    id: panel
    property string filter: "all"
    property string query: ""
    readonly property var shown: assetLibrary.items.filter(i =>
        (filter === "all" || i.type === filter || (filter === "image" && i.type === "media"))
        && (query === "" || String(i.name).toLowerCase().includes(query.toLowerCase())))
    // The graphic and layer Essential Graphics has picked, for swatches
    // and text styles.
    readonly property var graphicsPanel: Ui.panelItems ? Ui.panelItems.graphics : null
    readonly property int targetClip: graphicsPanel ? graphicsPanel.graphicId : 0
    readonly property int targetLayer: graphicsPanel ? graphicsPanel.layerIndex : -1

    function copyText(text) {
        clipboard.text = text
        clipboard.selectAll()
        clipboard.copy()
    }
    function useColor(color) {
        if (targetClip > 0 && targetLayer >= 0 && assetLibrary.applyColor(color, targetClip, targetLayer))
            return
        copyText(color)
        if (Ui.collab)
            Ui.collab.toast.show(qsTr("Copied %1").arg(color))
    }
    function insertAtPlayhead(item) {
        if (item.type === "textStyle") {
            if (targetClip > 0 && targetLayer >= 0)
                assetLibrary.applyTextStyle(item.id, targetClip, [targetLayer])
            else
                assetLibrary.importTextStyle(item.id)
            return
        }
        if (item.type !== "colors")
            assetLibrary.insert(item.id, Math.round(program.position), -1)
    }

    TextEdit { id: clipboard; visible: false }
    PromptDialog { id: ask }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            PTextField {
                Layout.fillWidth: true
                placeholderText: qsTr("Search library")
                onTextChanged: panel.query = text
            }
            IconButton { objectName: "libraryAdd"; icon: "plus"; tip: qsTr("Add to library"); onClicked: addMenu.popup() }
            IconButton { icon: "more"; tip: qsTr("Library folder"); onClicked: folderMenu.popup() }
        }
        Row {
            Layout.leftMargin: 6
            Layout.bottomMargin: 4
            spacing: 4
            Repeater {
                model: [{ key: "all", label: qsTr("All") }, { key: "graphic", label: qsTr("Graphics") }, { key: "image", label: qsTr("Images") },
                        { key: "colors", label: qsTr("Colors") }, { key: "textStyle", label: qsTr("Text Styles") }]
                Rectangle {
                    required property var modelData
                    width: chip.implicitWidth + 14
                    height: 20
                    radius: 10
                    color: panel.filter === modelData.key ? Style.accent : chipMouse.containsMouse ? Style.hover : Style.raised
                    Text {
                        id: chip
                        anchors.centerIn: parent
                        text: modelData.label
                        color: panel.filter === modelData.key ? Style.accentText : Style.text
                        font.family: Style.font
                        font.pixelSize: Style.small
                    }
                    MouseArea { id: chipMouse; anchors.fill: parent; hoverEnabled: true; onClicked: panel.filter = modelData.key }
                }
            }
        }

        ListView {
            id: list
            objectName: "libraryList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 2
            model: panel.shown
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            WheelScroller {}
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                width: ListView.view.width
                height: modelData.type === "colors" ? 54 : 48
                color: rowMouse.containsMouse ? Style.hover : index % 2 ? Style.panelAlt : "transparent"
                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    drag.target: row.modelData.type === "colors" ? null : dragDummy
                    // The list would take the drag for scrolling.
                    preventStealing: row.modelData.type !== "colors"
                    onPressed: (event) => {
                        if (event.button === Qt.RightButton)
                            itemMenu.popup()
                        Ui.placeDragProxy(this, event.x, event.y)
                    }
                    onPositionChanged: (event) => Ui.followPointer(this, event.x, event.y)
                    drag.onActiveChanged: {
                        if (drag.active) {
                            Ui.beginMediaDrag({ name: row.modelData.name, path: row.modelData.file || "", libraryItem: row.modelData.id },
                                              ["a1edit/media"])
                            Ui.followPointer(this, mouseX, mouseY)
                        } else {
                            Ui.endMediaDrag()
                        }
                    }
                    onDoubleClicked: panel.insertAtPlayhead(row.modelData)
                    Item { id: dragDummy }
                }
                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 5
                    spacing: 8
                    // Thumbnail.
                    Rectangle {
                        Layout.preferredWidth: 68
                        Layout.preferredHeight: 38
                        visible: row.modelData.type !== "colors"
                        color: Style.field
                        radius: 3
                        clip: true
                        Image {
                            anchors.fill: parent
                            visible: row.modelData.type === "image" || row.modelData.type === "graphic"
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                            sourceSize.width: 136
                            source: row.modelData.type === "image" && row.modelData.available ? "file://" + row.modelData.file
                                  : row.modelData.type === "graphic" && row.modelData.available ? library.templateThumbnail(row.modelData.file) : ""
                        }
                        Text {
                            anchors.centerIn: parent
                            visible: row.modelData.type === "textStyle"
                            text: "Aa"
                            color: row.modelData.color || Style.text
                            font.family: row.modelData.font || Style.font
                            font.pixelSize: 20
                        }
                        Icon {
                            anchors.centerIn: parent
                            visible: row.modelData.type === "media"
                            name: "film"
                            size: 18
                            color: Style.textDim
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            Layout.fillWidth: true
                            text: row.modelData.name
                            elide: Text.ElideRight
                            color: Style.text
                            font.family: Style.font
                            font.pixelSize: Style.body
                        }
                        Row {
                            visible: row.modelData.type === "colors"
                            spacing: 3
                            Repeater {
                                model: row.modelData.type === "colors" ? row.modelData.colors : []
                                Rectangle {
                                    required property string modelData
                                    objectName: "librarySwatch"
                                    width: 22
                                    height: 22
                                    radius: 3
                                    color: modelData
                                    border.color: Style.fieldBorder
                                    PTip { text: modelData; visible: swatchMouse.containsMouse }
                                    MouseArea { id: swatchMouse; anchors.fill: parent; hoverEnabled: true; onClicked: panel.useColor(parent.modelData) }
                                }
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: {
                                const kinds = { image: qsTr("Image"), media: qsTr("Media"), colors: qsTr("Colors"), graphic: qsTr("Graphic"), textStyle: qsTr("Text style") }
                                return kinds[row.modelData.type] + (row.modelData.author ? qsTr(", added by %1").arg(row.modelData.author) : "")
                                       + (row.modelData.available ? "" : qsTr(" (still syncing)"))
                            }
                            elide: Text.ElideRight
                            color: Style.textFaint
                            font.family: Style.font
                            font.pixelSize: Style.small
                        }
                    }
                }
                PMenu {
                    id: itemMenu
                    PMenuItem {
                        text: row.modelData.type === "textStyle" ? qsTr("Apply to Picked Text Layer") : qsTr("Insert at Playhead")
                        visible: row.modelData.type !== "colors"
                        onTriggered: panel.insertAtPlayhead(row.modelData)
                    }
                    PMenuItem {
                        text: qsTr("Add Color...")
                        visible: row.modelData.type === "colors"
                        onTriggered: ask.ask(qsTr("Add a color (#rrggbb)"), "#", (c) => assetLibrary.setPaletteColors(row.modelData.id, row.modelData.colors.concat([c])))
                    }
                    PMenuItem {
                        text: qsTr("Copy Colors")
                        visible: row.modelData.type === "colors"
                        onTriggered: panel.copyText(row.modelData.colors.join(" "))
                    }
                    PMenuItem { text: qsTr("Rename..."); onTriggered: ask.ask(qsTr("Rename"), row.modelData.name, (name) => assetLibrary.rename(row.modelData.id, name)) }
                    PMenuSeparator {}
                    PMenuItem { text: qsTr("Delete from Library"); onTriggered: assetLibrary.remove(row.modelData.id) }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: assetLibrary.items.length === 0
                      ? qsTr("The library is empty. Add the selected graphic or clip, an image file, colors or a text style with +.")
                      : qsTr("Nothing matches.")
                color: Style.textFaint
                font.family: Style.font
                font.pixelSize: Style.body
            }
        }
        Text {
            Layout.fillWidth: true
            Layout.margins: 6
            text: qsTr("Library: %1").arg(assetLibrary.folder)
            elide: Text.ElideMiddle
            color: Style.textFaint
            font.family: Style.font
            font.pixelSize: Style.small
        }
    }

    PMenu {
        id: addMenu
        PMenuItem { text: qsTr("Selected Clip or Graphic"); enabled: timeline.selection.length > 0; onTriggered: Ui.run("library.addSelection") }
        PMenuItem {
            text: qsTr("Image or Logo File...")
            onTriggered: Ui.collab.chooseFile(false, qsTr("Add to Library"), "", qsTr("Images"),
                                              ["*.png", "*.jpg", "*.jpeg", "*.svg", "*.webp", "*.tif", "*.tiff", "*.gif", "*.psd"],
                                              (path) => assetLibrary.addFile(path))
        }
        PMenuItem {
            text: qsTr("Color Palette...")
            onTriggered: ask.ask(qsTr("Colors, separated by spaces (#rrggbb)"), "", (text) => assetLibrary.addPalette(qsTr("Colors"), text.split(/[\s,]+/).filter(s => s)))
        }
        PMenu {
            title: qsTr("Text Style")
            enabled: timeline.textStyles.length > 0
            Repeater {
                model: timeline.textStyles
                PMenuItem {
                    required property var modelData
                    text: modelData.name
                    onTriggered: assetLibrary.addTextStyle(modelData.id)
                }
            }
        }
    }
    PMenu {
        id: folderMenu
        PMenuItem {
            text: qsTr("Use a Shared Library Folder...")
            onTriggered: Ui.collab.chooseFolder(qsTr("Library folder"), (folder) => prefs.set("libraryFolder", folder))
        }
        PMenuItem {
            text: qsTr("Use My Own Library")
            enabled: prefs.libraryFolder !== ""
            onTriggered: prefs.set("libraryFolder", "")
        }
        PMenuItem { text: qsTr("Refresh"); onTriggered: assetLibrary.refresh() }
    }
}
