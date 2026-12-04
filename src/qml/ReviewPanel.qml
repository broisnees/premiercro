import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Review notes (Frame.io style comments) on the open sequence, in time
// order: who wrote what at which timecode, replies, and a resolved tick.
// Type a note and press Enter to pin it to the playhead (or to In/Out
// when the playhead is inside them); click a note to jump there.
Item {
    id: panel
    readonly property color noteColor: "#f5a524"
    readonly property var notes: reviewNotes.current

    function addFromField() {
        const text = field.text.trim()
        if (text === "")
            return
        const range = useRange.checked && timeline.inPoint >= 0 && timeline.outPoint > timeline.inPoint
        reviewNotes.add(text, range ? timeline.inPoint : Math.round(program.position), range ? timeline.outPoint : -1)
        field.text = ""
    }
    function jump(note) {
        reviewNotes.selected = note.id
        program.pause()
        program.seek(note.frame)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            PTextField {
                id: field
                objectName: "reviewNoteField"
                Layout.fillWidth: true
                placeholderText: qsTr("Note at %1...").arg(timeline.timecode(Math.round(program.position)))
                onAccepted: panel.addFromField()
            }
            PButton { text: qsTr("Add"); compact: true; enabled: field.text.trim() !== ""; onClicked: panel.addFromField() }
            IconButton { icon: "more"; tip: qsTr("Review notes menu"); onClicked: notesMenu.popup() }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            spacing: 10
            PCheckBox {
                id: useRange
                text: qsTr("Use In/Out as the range")
                enabled: timeline.inPoint >= 0 && timeline.outPoint > timeline.inPoint
            }
            Item { Layout.fillWidth: true }
            PCheckBox {
                text: qsTr("Show resolved")
                checked: reviewNotes.showResolved
                onToggled: reviewNotes.showResolved = checked
            }
        }
        ListView {
            id: list
            objectName: "reviewList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 4
            clip: true
            spacing: 1
            boundsBehavior: Flickable.StopAtBounds
            model: panel.notes
            ScrollBar.vertical: PScrollBar {}
            WheelScroller {}
            Keys.onDeletePressed: if (reviewNotes.selected !== "") reviewNotes.remove(reviewNotes.selected)

            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property bool selected: reviewNotes.selected === modelData.id
                readonly property bool here: program.position >= modelData.frame
                                             && program.position <= Math.max(modelData.frame, modelData.end)
                width: ListView.view.width
                height: body.implicitHeight + 12
                color: selected ? Style.selection : rowMouse.containsMouse ? Style.hover : index % 2 ? Style.panelAlt : "transparent"
                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onPressed: (event) => {
                        list.forceActiveFocus()
                        if (event.button === Qt.RightButton) {
                            reviewNotes.selected = row.modelData.id
                            rowMenu.popup()
                        } else {
                            panel.jump(row.modelData)
                        }
                    }
                    onDoubleClicked: editNote(row.modelData)
                }
                ColumnLayout {
                    id: body
                    x: 8
                    y: 6
                    width: parent.width - 16
                    spacing: 3
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        PCheckBox {
                            checked: row.modelData.resolved
                            onToggled: reviewNotes.setResolved(row.modelData.id, checked)
                            PTip { text: qsTr("Resolved"); visible: parent.hovered }
                        }
                        Rectangle { width: 8; height: 8; radius: 4; color: row.modelData.resolved ? Style.textFaint : panel.noteColor }
                        Text {
                            text: reviewNotes.timecode(row.modelData.frame) + (row.modelData.end >= 0 ? " to " + reviewNotes.timecode(row.modelData.end) : "")
                            color: row.here ? Style.accent : Style.textDim
                            font.family: Style.font
                            font.pixelSize: Style.small
                            font.features: { "tnum": 1 }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: row.modelData.author
                            elide: Text.ElideRight
                            color: Style.text
                            font.family: Style.font
                            font.pixelSize: Style.small
                            font.weight: Font.DemiBold
                        }
                        Text {
                            text: row.modelData.replies && row.modelData.replies.length ? qsTr("%n reply(s)", "", row.modelData.replies.length) : ""
                            color: Style.textFaint
                            font.family: Style.font
                            font.pixelSize: Style.small
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        Layout.leftMargin: 26
                        text: row.modelData.text
                        wrapMode: Text.Wrap
                        color: row.modelData.resolved ? Style.textDim : Style.text
                        font.family: Style.font
                        font.pixelSize: Style.body
                        font.strikeout: row.modelData.resolved
                    }
                    Repeater {
                        model: row.modelData.replies || []
                        Text {
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.leftMargin: 40
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            text: modelData.author + ": " + modelData.text
                            color: Style.textDim
                            font.family: Style.font
                            font.pixelSize: Style.small
                        }
                    }
                    PTextField {
                        visible: row.selected
                        Layout.fillWidth: true
                        Layout.leftMargin: 40
                        placeholderText: qsTr("Reply...")
                        onAccepted: {
                            if (reviewNotes.reply(row.modelData.id, text))
                                text = ""
                        }
                    }
                }
                PMenu {
                    id: rowMenu
                    PMenuItem { text: qsTr("Edit Note..."); onTriggered: editNote(row.modelData) }
                    PMenuItem { text: qsTr("Reply..."); onTriggered: replyTo(row.modelData) }
                    PMenuItem {
                        text: row.modelData.resolved ? qsTr("Mark Unresolved") : qsTr("Mark Resolved")
                        onTriggered: reviewNotes.setResolved(row.modelData.id, !row.modelData.resolved)
                    }
                    PMenuItem {
                        text: qsTr("Set Range to In/Out")
                        enabled: timeline.inPoint >= 0 && timeline.outPoint > timeline.inPoint
                        onTriggered: reviewNotes.setRange(row.modelData.id, timeline.inPoint, timeline.outPoint)
                    }
                    PMenuItem { text: qsTr("Move to Playhead"); onTriggered: reviewNotes.setRange(row.modelData.id, Math.round(program.position), -1) }
                    PMenuSeparator {}
                    PMenuItem { text: qsTr("Delete Note"); onTriggered: reviewNotes.remove(row.modelData.id) }
                }
            }

            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("No review notes on this sequence. Type one above to pin it to the playhead, or import a Frame.io CSV.")
                color: Style.textFaint
                font.family: Style.font
                font.pixelSize: Style.body
            }
        }
        Text {
            Layout.fillWidth: true
            Layout.margins: 6
            text: {
                const open = panel.notes.filter(n => !n.resolved).length
                return qsTr("%1 open, %2 resolved").arg(open).arg(panel.notes.length - open)
            }
            color: Style.textFaint
            font.family: Style.font
            font.pixelSize: Style.small
        }
    }

    function editNote(note) {
        ask.ask(qsTr("Edit Note"), note.text, (text) => reviewNotes.setText(note.id, text))
    }
    function replyTo(note) {
        ask.ask(qsTr("Reply to %1").arg(note.author), "", (text) => reviewNotes.reply(note.id, text))
    }
    PromptDialog { id: ask }

    PMenu {
        id: notesMenu
        PMenuItem { text: qsTr("Import Notes (JSON or Frame.io CSV)..."); onTriggered: Ui.run("review.import") }
        PMenuItem { text: qsTr("Export Notes as CSV..."); onTriggered: Ui.run("review.exportCsv") }
        PMenuItem { text: qsTr("Export Notes as JSON..."); onTriggered: Ui.run("review.exportJson") }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Previous Note"); onTriggered: Ui.run("review.previousNote") }
        PMenuItem { text: qsTr("Next Note"); onTriggered: Ui.run("review.nextNote") }
    }
}
