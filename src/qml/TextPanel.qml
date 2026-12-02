import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Text panel, Captions tab: every caption on the sequence in
// time order, its text edited in place. Click a row to go to it; the row
// under the playhead is highlighted as it plays.
Item {
    id: panel
    property int editing: 0
    property alias styleEditor: styleEditor

    Connections {
        target: Ui
        function onCaptionEditRequested(id) {
            panel.editing = id
            const index = timeline.captions.findIndex(c => c.id === id)
            if (index >= 0)
                list.positionViewAtIndex(index, ListView.Contain)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 4
            Text {
                Layout.fillWidth: true
                text: qsTr("Captions  ·  %n caption(s)", "", timeline.captions.length)
                color: Style.textDim
                font.pixelSize: Style.small
            }
            PCheckBox {
                text: qsTr("Show")
                checked: timeline.showCaptions
                onToggled: timeline.showCaptions = checked
            }
            IconButton { icon: "import"; tip: qsTr("Import Captions (SRT)"); onClicked: Ui.run("captions.import") }
            IconButton { icon: "exportArrow"; tip: qsTr("Export Captions (SRT)"); enabled: timeline.captions.length > 0; onClicked: Ui.run("captions.export") }
            IconButton { icon: "plus"; tip: qsTr("Add Caption at the Playhead"); onClicked: Ui.run("captions.add") }
        }
        CaptionStylePanel { id: styleEditor; Layout.fillWidth: true; Layout.bottomMargin: 4 }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: timeline.captions
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property bool live: program.position >= modelData.start && program.position < modelData.start + modelData.duration
                width: ListView.view.width
                height: Math.max(44, field.contentHeight + 26)
                color: Ui.selectedCaption === modelData.id ? Style.selection : live ? Qt.alpha(Style.accent, 0.12) : index % 2 ? Style.panelAlt : "transparent"
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
                Column {
                    x: 8
                    y: 6
                    spacing: 2
                    Text { text: row.modelData.timecode; color: Style.textDim; font.pixelSize: Style.small; font.features: { "tnum": 1 } }
                    Text { text: row.modelData.endTimecode; color: Style.textFaint; font.pixelSize: Style.small; font.features: { "tnum": 1 } }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        Ui.selectedCaption = row.modelData.id
                        program.seek(row.modelData.start)
                    }
                }
                TextArea {
                    id: field
                    x: 96
                    y: 4
                    width: parent.width - x - 34
                    height: parent.height - 8
                    text: row.modelData.text
                    wrapMode: TextEdit.Wrap
                    color: Style.text
                    selectionColor: Style.selection
                    font.family: Style.font
                    font.pixelSize: Style.body
                    background: Rectangle {
                        color: field.activeFocus ? Style.field : "transparent"
                        border.color: field.activeFocus ? Style.accent : "transparent"
                        radius: Style.radius
                    }
                    Component.onCompleted: if (panel.editing === row.modelData.id) { forceActiveFocus(); selectAll() }
                    onActiveFocusChanged: {
                        if (activeFocus) {
                            Ui.selectedCaption = row.modelData.id
                            program.seek(row.modelData.start)
                        } else if (text !== row.modelData.text) {
                            timeline.setCaption(row.modelData.id, row.modelData.start, row.modelData.duration, text)
                        }
                    }
                    Keys.onShortcutOverride: (event) => { if (!(event.modifiers & Qt.ControlModifier) || event.key === Qt.Key_Z) event.accepted = event.key !== Qt.Key_Z }
                    Keys.onEscapePressed: focus = false
                    Connections {
                        target: panel
                        function onEditingChanged() {
                            if (panel.editing === row.modelData.id) {
                                field.forceActiveFocus()
                                field.selectAll()
                            }
                        }
                    }
                }
                IconButton {
                    anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                    icon: "trash"
                    iconSize: 11
                    tip: qsTr("Delete Caption")
                    onClicked: timeline.removeCaption(row.modelData.id)
                }
            }
            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("No captions yet. Add one at the playhead (+), or import a SubRip (.srt) file.")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
    }
}
