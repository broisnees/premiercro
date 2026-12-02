import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Keyboard Shortcuts: every command with its keys. Click + and press a key
// to add it; a key taken from another command says so and moves.
PDialog {
    id: dialog
    title: qsTr("Keyboard Shortcuts")
    width: 820
    bodyHeight: 520
    property string filter: ""
    property string recording: ""
    property string notice: ""

    readonly property var rows: {
        const list = keymap.commands.filter(c => filter === "" || c.label.toLowerCase().indexOf(filter) >= 0
                                             || c.display.join(" ").toLowerCase().indexOf(filter) >= 0)
        list.sort((a, b) => a.category === b.category ? 0 : a.category < b.category ? -1 : 1)
        return list
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            Text { text: qsTr("Keyboard Layout Preset:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox { Layout.preferredWidth: 220; model: [qsTr("Premiere Pro Default")] }
            Item { Layout.fillWidth: true }
            PTextField { Layout.preferredWidth: 240; placeholderText: qsTr("Search commands or keys"); onTextChanged: dialog.filter = text.toLowerCase() }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                id: list
                anchors.fill: parent
                anchors.margins: 1
                clip: true
                model: dialog.rows
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                section.property: "category"
                section.delegate: Rectangle {
                    required property string section
                    width: ListView.view.width
                    height: 24
                    color: Style.raised
                    Text { anchors.verticalCenter: parent.verticalCenter; x: 8; text: section; color: "white"; font.pixelSize: Style.body; font.weight: Font.DemiBold; renderType: Text.NativeRendering }
                }
                delegate: Rectangle {
                    id: line
                    required property var modelData
                    width: ListView.view.width
                    height: 28
                    color: dialog.recording === modelData.id ? Style.selection : hover.hovered ? Style.hover : "transparent"
                    HoverHandler { id: hover }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 18
                        anchors.rightMargin: 8
                        spacing: 6
                        Text {
                            Layout.preferredWidth: 320
                            text: line.modelData.label + (line.modelData.modified ? "  •" : "")
                            color: Style.text
                            font.pixelSize: Style.body
                            elide: Text.ElideRight
                            renderType: Text.NativeRendering
                        }
                        Repeater {
                            model: line.modelData.keys
                            Rectangle {
                                required property string modelData
                                required property int index
                                height: 20
                                width: chip.implicitWidth + 30
                                radius: 3
                                color: Style.raised
                                border.color: "#5a5a5a"
                                Text { id: chip; x: 7; anchors.verticalCenter: parent.verticalCenter; text: line.modelData.display[index]; color: "white"; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                                IconButton {
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 18; height: 18
                                    icon: "close"; iconSize: 8
                                    onClicked: keymap.removeKey(line.modelData.id, modelData)
                                }
                            }
                        }
                        IconButton {
                            icon: "plus"
                            iconSize: 11
                            tip: qsTr("Add shortcut: click, then press the keys")
                            checked: dialog.recording === line.modelData.id
                            onClicked: {
                                dialog.recording = line.modelData.id
                                dialog.notice = qsTr("Press the new shortcut for “%1” (Escape cancels).").arg(line.modelData.label)
                                catcher.forceActiveFocus()
                            }
                        }
                        Item { Layout.fillWidth: true }
                        IconButton {
                            visible: line.modelData.modified
                            icon: "undo"
                            iconSize: 12
                            tip: qsTr("Restore default")
                            onClicked: keymap.resetCommand(line.modelData.id)
                        }
                    }
                }
            }
        }
        Text {
            Layout.fillWidth: true
            text: dialog.notice
            color: Style.warning
            font.pixelSize: Style.small
            wrapMode: Text.Wrap
            renderType: Text.NativeRendering
        }
    }
    // Captures the next key press while recording.
    Item {
        id: catcher
        focus: dialog.recording !== ""
        Keys.onPressed: (event) => {
            if (dialog.recording === "")
                return
            event.accepted = true
            if (event.key === Qt.Key_Escape) {
                dialog.recording = ""
                dialog.notice = ""
                return
            }
            const sequence = keymap.sequenceFor(event.key, event.modifiers)
            if (sequence === "")
                return
            const owner = keymap.commandFor(sequence)
            keymap.addKey(dialog.recording, sequence)
            dialog.notice = owner && owner !== dialog.recording
                ? qsTr("%1 was moved from “%2”.").arg(keymap.nativeText(sequence)).arg(keymap.labelFor(owner)) : ""
            dialog.recording = ""
        }
    }
    footerLeft: PButton { text: qsTr("Reset All to Defaults"); onClicked: keymap.resetAll() }
    buttons: PButton { text: qsTr("OK"); primary: true; onClicked: { dialog.recording = ""; dialog.close() } }
}
