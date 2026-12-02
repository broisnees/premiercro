import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Essential Graphics: Browse templates to drop into the sequence, or Edit
// the selected graphic's layers (front at the top, as in Premiere).
Item {
    id: panel
    property int tab: 0
    readonly property int graphicId: {
        for (const id of timeline.selection) {
            const kind = timeline.clip(id).kind
            if (kind === "title")
                return id
        }
        return 0
    }
    property var graphic: ({})
    property int layerIndex: -1
    function refresh() { graphic = graphicId ? timeline.clip(graphicId, program.position) : ({}) }
    onGraphicIdChanged: { refresh(); layerIndex = -1 }
    Connections { target: timeline; function onChanged() { panel.refresh() } }
    readonly property var layers: (graphic.effects || []).filter(e => e.type === "text" || e.type === "shape").reverse()

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Row {
            Layout.margins: 6
            spacing: 2
            Repeater {
                model: [qsTr("Browse"), qsTr("Edit")]
                IconButton {
                    required property int index
                    required property string modelData
                    text: modelData
                    checked: panel.tab === index
                    onClicked: panel.tab = index
                }
            }
        }

        // Browse: templates, built in and saved.
        GridView {
            visible: panel.tab === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 6
            clip: true
            cellWidth: Math.max(150, width / Math.max(1, Math.floor(width / 170)))
            cellHeight: 118
            model: library.templates
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                required property var modelData
                width: GridView.view.cellWidth
                height: 118
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 4
                    radius: Style.radius
                    color: mouse.containsMouse ? Style.hover : Style.panelAlt
                    border.color: "#333"
                    Column {
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 4
                        Rectangle {
                            width: parent.width
                            height: 52
                            radius: 2
                            color: "#0c0c0c"
                            Icon { anchors.centerIn: parent; name: "type"; size: 22; color: Style.titleClip }
                        }
                        Text { width: parent.width; text: modelData.name; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight }
                        Text { width: parent.width; text: modelData.description || (modelData.builtIn ? "" : qsTr("Saved template")); color: Style.textFaint; font.pixelSize: Style.small; elide: Text.ElideRight }
                    }
                    MouseArea {
                        id: mouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onDoubleClicked: {
                            if (library.insertTemplate(modelData.path, program.position))
                                panel.tab = 1
                        }
                        onClicked: (event) => { if (event.button === Qt.RightButton && !modelData.builtIn) templateMenu.popup() }
                        PTip { visible: mouse.containsMouse; text: qsTr("Double-click to add at the playhead") }
                    }
                    PMenu {
                        id: templateMenu
                        PMenuItem { text: qsTr("Delete Template"); onTriggered: library.deleteTemplate(modelData.path) }
                    }
                }
            }
        }
