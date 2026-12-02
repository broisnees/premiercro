import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Window > Workspaces > Edit Workspaces: put the workspaces in the order the
// menu and Alt+Shift+1..9 use, leave some out of the menu, and delete the
// ones I saved myself. Nothing changes until OK.
PDialog {
    id: dialog
    title: qsTr("Edit Workspaces")
    width: 460
    // [{id, name, custom, shown}] as I arrange them.
    property var draft: []
    property int picked: -1
    function openNow() {
        draft = Ui.orderedWorkspaces.map(w => ({ id: w.id, name: w.name, custom: String(w.id).startsWith("custom-") || !Ui.builtInWorkspaces.some(b => b.id === w.id),
                                                shown: !Ui.hiddenWorkspaces.includes(w.id) }))
        picked = draft.findIndex(w => w.id === Ui.workspace)
        open()
    }
    function move(delta) {
        const to = picked + delta
        if (picked < 0 || to < 0 || to >= draft.length)
            return
        const next = draft.slice()
        const item = next.splice(picked, 1)[0]
        next.splice(to, 0, item)
        draft = next
        picked = to
    }
    function setShown(index, shown) {
        const next = draft.slice()
        next[index] = Object.assign({}, next[index], { shown: shown })
        draft = next
    }
    function remove() {
        if (picked < 0 || !draft[picked].custom)
            return
        const next = draft.slice()
        next.splice(picked, 1)
        draft = next
        picked = Math.min(picked, draft.length - 1)
    }
    function apply() {
        Ui.arrangeWorkspaces(draft.map(w => w.id), draft.filter(w => !w.shown).map(w => w.id),
                             draft.filter(w => w.custom).map(w => w.id))
        close()
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("The menu lists the shown workspaces in this order; Alt+Shift+1 to 9 pick the first nine.")
            color: Style.textDim
            font.pixelSize: Style.small
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 300
                color: Style.field
                border.color: Style.border
                radius: Style.radius
                ListView {
                    WheelScroller {}
                    id: list
                    anchors.fill: parent
                    anchors.margins: 1
                    clip: true
                    model: dialog.draft
                    boundsBehavior: Flickable.StopAtBounds
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        required property int index
                        width: list.width
                        height: 26
                        color: dialog.picked === index ? Style.selection : "transparent"
                        MouseArea { anchors.fill: parent; onClicked: dialog.picked = row.index }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            spacing: 6
                            PCheckBox {
                                checked: row.modelData.shown
                                onToggled: dialog.setShown(row.index, checked)
                            }
                            Text {
                                Layout.fillWidth: true
                                text: row.modelData.name
                                color: row.modelData.shown ? Style.text : Style.textFaint
                                font.pixelSize: Style.body
                                elide: Text.ElideRight
                            }
                            Text {
                                text: row.modelData.custom ? qsTr("Custom") : ""
                                color: Style.textDim
                                font.pixelSize: Style.small
                            }
                            Text {
                                // Where the shortcut lands: the nth shown one.
                                readonly property int slot: row.modelData.shown ? dialog.draft.slice(0, row.index + 1).filter(w => w.shown).length : 0
                                text: slot > 0 && slot <= 9 ? "Alt+Shift+" + slot : ""
                                color: Style.textDim
                                font.pixelSize: Style.small
                            }
                        }
                    }
                }
            }
            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.fillWidth: false
                Layout.preferredWidth: 110
                spacing: 6
                PButton { Layout.fillWidth: true; text: qsTr("Move Up"); enabled: dialog.picked > 0; onClicked: dialog.move(-1) }
                PButton { Layout.fillWidth: true; text: qsTr("Move Down"); enabled: dialog.picked >= 0 && dialog.picked < dialog.draft.length - 1; onClicked: dialog.move(1) }
                PButton {
                    Layout.fillWidth: true
                    text: qsTr("Delete")
                    enabled: dialog.picked >= 0 && dialog.picked < dialog.draft.length && dialog.draft[dialog.picked].custom
                    onClicked: dialog.remove()
                }
            }
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
