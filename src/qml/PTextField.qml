import QtQuick
import QtQuick.Controls.Basic

// Flat text field. Escape gives focus back to the window and Enter commits
// and leaves, so typing never traps the keyboard shortcuts.
TextField {
    id: field
    implicitHeight: 22
    leftPadding: 7
    rightPadding: 7
    topPadding: 0
    bottomPadding: 0
    verticalAlignment: TextInput.AlignVCenter
    font.family: Style.font
    font.pixelSize: Style.body
    color: Style.text
    placeholderTextColor: Style.textFaint
    selectionColor: Style.accent
    selectedTextColor: "white"
    selectByMouse: true
    renderType: Text.NativeRendering
    background: Rectangle {
        radius: Style.radius
        color: Style.field
        border.width: 1
        border.color: field.activeFocus ? Style.accent : field.hovered ? "#4a4a4a" : Style.fieldBorder
    }
    signal escaped()
    // Escape belongs to the field while it's typing, not to the app's
    // Escape shortcut (Deselect), so claim it before shortcuts see it.
    Keys.onShortcutOverride: (event) => {
        if (event.key === Qt.Key_Escape || event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
            event.accepted = true
    }
    // Unaccepted, so a dialog around the field still closes on the same press.
    Keys.onEscapePressed: (event) => { field.escaped(); field.focus = false; event.accepted = false }
    onAccepted: field.focus = false
}
