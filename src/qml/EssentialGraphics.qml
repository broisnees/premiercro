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

        // Edit: the selected graphic's layers and the chosen layer's settings.
        ColumnLayout {
            visible: panel.tab === 1
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 6
            spacing: 6
            Text {
                visible: !panel.graphicId
                Layout.fillWidth: true
                text: qsTr("Select a graphic in the timeline, or add one: Graphics and Titles > New Layer > Text (Ctrl+T).")
                color: Style.textDim
                font.pixelSize: Style.body
                wrapMode: Text.Wrap
            }
            RowLayout {
                visible: panel.graphicId !== 0
                Layout.fillWidth: true
                Text { Layout.fillWidth: true; text: panel.graphic.name || ""; color: "white"; font.pixelSize: Style.body; font.weight: Font.DemiBold; elide: Text.ElideRight }
                IconButton { icon: "type"; tip: qsTr("New Text Layer"); onClicked: timeline.addLayer(panel.graphicId, "text") }
                IconButton { icon: "rectangle"; tip: qsTr("New Rectangle"); onClicked: timeline.addLayer(panel.graphicId, "shape") }
                IconButton { icon: "folder"; tip: qsTr("Save as Template"); onClicked: Ui.run("internal.saveTemplate") }
            }
            Rectangle {
                visible: panel.graphicId !== 0
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(160, panel.layers.length * 24 + 4)
                color: Style.field
                border.color: Style.fieldBorder
                ListView {
                    anchors.fill: parent
                    anchors.margins: 2
                    clip: true
                    model: panel.layers
                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 24
                        color: panel.layerIndex === modelData.index ? Style.selection : row.containsMouse ? Style.hover : "transparent"
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 6
                            anchors.rightMargin: 4
                            IconButton {
                                width: 20
                                icon: modelData.enabled ? "eye" : "eyeOff"
                                iconSize: 12
                                onClicked: timeline.setEffectEnabled(panel.graphicId, modelData.index, !modelData.enabled)
                            }
                            Icon { name: modelData.type === "text" ? "type" : "rectangle"; size: 12; color: Style.textDim }
                            Text {
                                Layout.fillWidth: true
                                text: modelData.type === "text"
                                      ? (modelData.strings.find(s => s.key === "text") || {}).value || qsTr("Text")
                                      : qsTr("Shape")
                                color: Style.text
                                font.pixelSize: Style.body
                                elide: Text.ElideRight
                            }
                            IconButton { width: 20; icon: "chevronDown"; iconSize: 9; tip: qsTr("Send Backward"); onClicked: timeline.moveEffect(panel.graphicId, modelData.index, modelData.index - 1) }
                            IconButton { width: 20; icon: "trash"; iconSize: 11; tip: qsTr("Delete Layer"); onClicked: timeline.removeEffect(panel.graphicId, modelData.index) }
                        }
                        MouseArea {
                            id: row
                            anchors.fill: parent
                            z: -1
                            hoverEnabled: true
                            onClicked: panel.layerIndex = modelData.index
                        }
                    }
                }
            }
            Text {
                visible: panel.graphicId !== 0
                Layout.fillWidth: true
                text: panel.layerIndex >= 0 ? qsTr("Edit this layer's text, Align and Transform, and Appearance (fill, stroke, shadow) in Effect Controls; every value can be keyframed.")
                                            : qsTr("Pick a layer to edit it.")
                color: Style.textFaint
                font.pixelSize: Style.small
                wrapMode: Text.Wrap
            }
            PButton {
                visible: panel.layerIndex >= 0
                text: qsTr("Open in Effect Controls")
                onClicked: Ui.effectControlsRequested()
            }

            // Responsive Design: Time. Roll and Crawl move the whole graphic.
            Text {
                visible: panel.graphicId !== 0
                Layout.topMargin: 8
                text: qsTr("Responsive Design: Time")
                color: Style.textDim
                font.pixelSize: Style.small
                font.weight: Font.DemiBold
            }
            RowLayout {
                id: rollRow
                visible: panel.graphicId !== 0
                Layout.fillWidth: true
                spacing: 8
                readonly property int rollIndex: (panel.graphic.effects || []).findIndex(e => e.type === "roll")
                readonly property var roll: rollIndex >= 0 ? panel.graphic.effects[rollIndex] : null
                function value(key) { return roll ? (roll.params.find(p => p.key === key) || {}).value : 0 }
                PCheckBox {
                    text: qsTr("Roll / Crawl")
                    checked: parent.roll !== null
                    onToggled: checked ? timeline.addEffect([panel.graphicId], "roll") : timeline.removeEffect(panel.graphicId, parent.rollIndex)
                }
                PComboBox {
                    visible: parent.roll !== null
                    Layout.preferredWidth: 120
                    boxed: true
                    model: [qsTr("Roll"), qsTr("Crawl Left"), qsTr("Crawl Right")]
                    currentIndex: parent.value("mode")
                    onActivated: (index) => timeline.setParam(panel.graphicId, parent.rollIndex, "mode", index, program.position)
                }
            }
            RowLayout {
                readonly property var host: rollRow
                visible: panel.graphicId !== 0 && rollRow.roll !== null
                spacing: 8
                PCheckBox {
                    text: qsTr("Start Off Screen")
                    checked: parent.host && parent.host.value("startOff") >= 0.5
                    onToggled: timeline.setParam(panel.graphicId, parent.host.rollIndex, "startOff", checked ? 1 : 0, program.position)
                }
                PCheckBox {
                    text: qsTr("End Off Screen")
                    checked: parent.host && parent.host.value("endOff") >= 0.5
                    onToggled: timeline.setParam(panel.graphicId, parent.host.rollIndex, "endOff", checked ? 1 : 0, program.position)
                }
            }
            Item { Layout.fillHeight: true }
        }
    }
}
