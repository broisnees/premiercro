import QtQuick
import QtQuick.Window
import Premiercro

// The header bar's Maximize video output: the Program Monitor's picture
// alone, full screen on a black background, for showing a cut to someone.
// The editing shortcuts still work; Escape or a double-click comes back.
Window {
    id: output
    color: "black"
    title: qsTr("Video Output: %1").arg(timeline.activeName)
    // Visible full screen while it's shown, gone otherwise.
    property bool shown: false
    visibility: shown ? Window.FullScreen : Window.Hidden
    onClosing: shown = false

    ProgramView {
        id: view
        anchors.fill: parent
        player: output.shown ? program : null
        focus: true
        Keys.onShortcutOverride: (event) => event.accepted = event.key === Qt.Key_Escape
        Keys.onPressed: (event) => {
            if (event.key === Qt.Key_Escape) {
                output.shown = false
                event.accepted = true
            }
        }
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: hideCursor.running || !containsMouse ? Qt.ArrowCursor : Qt.BlankCursor
            onPositionChanged: hideCursor.restart()
            onDoubleClicked: output.shown = false
        }
        // The pointer hides itself after a moment still.
        Timer { id: hideCursor; interval: 1500 }
    }
    Text {
        anchors { right: parent.right; bottom: parent.bottom; margins: 16 }
        visible: hideCursor.running
        text: qsTr("Esc or double-click to return")
        color: "#a0a0a0"
        font.pixelSize: 13
    }
    // The Program Monitor, whose picture size the player goes back to.
    property Item monitor: null
    onShownChanged: {
        if (shown) {
            view.forceActiveFocus()
            hideCursor.restart()
            requestActivate()
        } else if (monitor) {
            // The player renders at the last view's size; a zoom there and
            // back hands it the monitor's size again.
            const z = monitor.zoom
            monitor.zoom = z + 0.001
            monitor.zoom = z
        }
    }
}
