import QtQuick

// A panel's own shortcuts: the panel.<name>.* commands, matched while the
// panel is active and has the keyboard, so they can share keys with the
// app's (Left in the History panel steps back; elsewhere it steps a frame).
// Main leaves panel.* keys out of its application-wide shortcuts.
QtObject {
    property string panel
    readonly property string prefix: "panel." + panel + "."
    readonly property var map: {
        const m = {}
        for (const b of keymap.bindings)
            if (b.id.startsWith(prefix))
                m[b.sequence] = b.id
        return m
    }
    function commandFor(event) {
        if (Ui.activePanel !== panel)
            return ""
        const tab = event.key === Qt.Key_Backtab
        return map[keymap.sequenceFor(tab ? Qt.Key_Tab : event.key, tab ? (event.modifiers | Qt.ShiftModifier) : event.modifiers)] || ""
    }
    // For Keys.onShortcutOverride and Keys.onPressed.
    function override(event) {
        if (commandFor(event) !== "")
            event.accepted = true
    }
    function press(event) {
        const id = commandFor(event)
        if (id === "")
            return
        event.accepted = true
        Ui.run(id)
    }
}
