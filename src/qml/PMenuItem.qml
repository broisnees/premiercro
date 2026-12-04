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
    // An icon before the label (tool menus, as Premiere's flyouts show).
    property string iconName
    // Looked up once the menu first opens, not for every row of every
    // menu while the window is built.
    property string shortcut: command && (!menu || menu.measured !== false) ? keymapText : ""
    readonly property string keymapText: { if (!keymap) return ""; keymap.bindings; return command ? keymap.shortcutText(command) : "" }
    // A submenu row follows its menu's title, which may arrive after the row exists.
    text: command ? Ui.commandLabel(command) : subMenu ? subMenu.title : ""
    // Evaluated only while the menu shows: each closed menu's rows otherwise
    // re-ran their command checks on every seek and edit.
    enabled: command && (!menu || menu.visible) ? Ui.commandEnabled(command) : true
    onTriggered: if (command) Ui.run(command)
    // Right-click a command's row to give it a shortcut: the Keyboard
    // Shortcuts editor opens on it.
    TapHandler {
        enabled: item.command !== ""
        acceptedButtons: Qt.RightButton
        onTapped: {
            if (item.menu)
                item.menu.dismiss()
            Ui.bindCommandRequested(item.command)
        }
    }
    implicitHeight: Style.menuRow
    // Its label and shortcut, room for the submenu arrow, and a margin:
    // the menu takes its width from its widest row.
    implicitWidth: contentItem.implicitWidth + (subMenu && !shortcut ? 22 : 0) + 18
    // The font comes from the PMenu (Style.font at Style.body); setting it
    // again on every row relaid each row's texts at creation.
    arrow: Icon {
        x: item.width - width - 8
        anchors.verticalCenter: parent.verticalCenter
        visible: item.subMenu
        name: "chevronRight"
        size: 12
        color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.menuSecondary
    }
    indicator: Icon {
        x: 6
        anchors.verticalCenter: parent.verticalCenter
        visible: item.checkable && item.checked
        name: item.bullet ? "dot" : "check"
        size: item.bullet ? 16 : 13
        color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.strong
    }
    Icon {
        visible: item.iconName !== ""
        x: 22
        anchors.verticalCenter: parent.verticalCenter
        name: item.iconName
        size: 15
        color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.text
    }
    contentItem: RowLayout {
        spacing: 24
        Text {
            Layout.fillWidth: true
            leftPadding: item.iconName !== "" ? 44 : 22
            text: item.text
            font: item.font
            color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.strong
            elide: Text.ElideRight
            renderType: Text.NativeRendering
        }
        // Only rows with a shortcut give it room, so a narrow menu keeps
        // its labels whole.
        Text {
            visible: text !== ""
            rightPadding: item.subMenu ? 22 : 8
            text: item.shortcut
            font: item.font
            color: !item.enabled ? Style.menuDisabled : item.highlighted ? Qt.rgba(1, 1, 1, 0.85) : Style.menuSecondary
            renderType: Text.NativeRendering
        }
    }
    background: Rectangle {
        color: item.highlighted && item.enabled ? Style.accent : "transparent"
        radius: 5
    }
}
