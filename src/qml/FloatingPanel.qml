import QtQuick
import QtQuick.Window

// An undocked panel group in its own window (Undock Panel, Ctrl-drag).
// It holds one DockFrame for its "F…" slot of the layout and remembers
// where I put it; closing the window closes its panels.
Window {
    id: floater
    property string slot
    readonly property var geometry: (Ui.layout.floating || {})[slot] || ({})
    readonly property string currentId: { Ui.layout; return Ui.currentOf(slot) }
    title: Ui.panelTitle(currentId)
    color: Style.window
    minimumWidth: 240
    minimumHeight: 160
    flags: Qt.Window

    Component.onCompleted: {
        const g = geometry
        width = g.width > 0 ? g.width : 480
        height = g.height > 0 ? g.height : 360
        if (g.x >= 0 && g.y >= 0) {
            x = g.x
            y = g.y
        } else if (transientParent) {
            x = transientParent.x + (transientParent.width - width) / 2
            y = transientParent.y + (transientParent.height - height) / 2
        }
        visible = true
    }
    // Moving or resizing saves the place, a moment after the last change.
    onXChanged: saver.restart()
    onYChanged: saver.restart()
    onWidthChanged: saver.restart()
    onHeightChanged: saver.restart()
    Timer {
        id: saver
        interval: 500
        onTriggered: if (floater.visible) Ui.setFloatingGeometry(floater.slot, { x: floater.x, y: floater.y, width: floater.width, height: floater.height })
    }
    onClosing: Ui.closeFloating(slot)
    onActiveChanged: if (active && currentId !== "") Ui.activePanel = currentId

    DockFrame {
        id: frame
        anchors.fill: parent
        anchors.margins: 4
        slot: floater.slot
    }
}
