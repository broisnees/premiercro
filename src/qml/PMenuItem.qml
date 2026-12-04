import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A menu row. Give it `command` to take label, shortcut and enabled state
// from the command registry, or plain `text` and onTriggered.
MenuItem {
    id: item
    property string command
    // A dot instead of a check, for the one-of-many rows (the open sequence
    // in a mixer's menu, a radio group).
    property bool bullet: false
    property string shortcut: command ? keymapText : ""
    readonly property string keymapText: { if (!keymap) return ""; keymap.bindings; return command ? keymap.shortcutText(command) : "" }
    // A submenu row follows its menu's title, which may arrive after the row exists.
    text: command ? Ui.commandLabel(command) : subMenu ? subMenu.title : ""
    enabled: command ? Ui.commandEnabled(command) : true
    onTriggered: if (command) Ui.run(command)
    implicitHeight: 22
    implicitWidth: 230
    font.family: Style.font
    font.pixelSize: Style.body
    arrow: Icon {
        x: item.width - width - 8
        anchors.verticalCenter: parent.verticalCenter
        visible: item.subMenu
        name: "chevronRight"
        size: 13
        color: item.highlighted ? "white" : Style.text
    }
    indicator: Icon {
        x: 8
        anchors.verticalCenter: parent.verticalCenter
        visible: item.checkable && item.checked
        name: item.bullet ? "dot" : "check"
        size: item.bullet ? 16 : 13
        color: item.highlighted ? "white" : Style.text
    }
    contentItem: RowLayout {
        spacing: 24
        Text {
            Layout.fillWidth: true
            leftPadding: 22
            text: item.text
            font: item.font
            color: !item.enabled ? Style.textFaint : item.highlighted ? "white" : Style.strong
            elide: Text.ElideRight
            renderType: Text.NativeRendering
        }
        // Only rows with a shortcut give it room, so a narrow menu keeps
        // its labels whole.
        Text {
            visible: text !== ""
            rightPadding: item.subMenu ? 20 : 8
            text: item.shortcut
            font.family: Style.font
            font.pixelSize: Style.small
            color: item.highlighted ? "#e8f1fd" : Style.textFaint
            renderType: Text.NativeRendering
        }
    }
    background: Rectangle {
        color: item.highlighted && item.enabled ? Style.accent : "transparent"
        radius: 4
    }
}
