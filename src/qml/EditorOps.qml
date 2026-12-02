import QtQuick
import Premiercro

// What the Clip, Sequence, Markers, View and Window menu commands do when
// it's more than a line: Main's command list calls in here, so the list
// stays a list. Main hands me its dialogs.
QtObject {
    id: ops
    property var confirm: null
    property var prompt: null

    // ---- View ----
    // The monitor the View menu talks to: the active one.
    function monitor() { return Ui.panelItems[Ui.activeMonitor === "source" ? "source" : "program"] }
    // Scope display modes measure the Program Monitor, so they go there.
    function programDisplay(mode) {
        Ui.showPanel("program")
        Ui.activeMonitor = "program"
        Ui.panelItems.program.displayMode = mode
    }
}
