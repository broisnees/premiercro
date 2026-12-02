import QtQuick
import QtQuick.Controls

ListView {
    WheelScroller {}
    id: list
    clip: true
    model: timeline.history
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: PScrollBar {}
    onCountChanged: positionViewAtEnd()

    // Left and Right step through the states, Backspace deletes the
    // current one with everything after it (panel.history.*).
    function step(delta) {
        const next = Math.max(0, Math.min(count - 1, timeline.historyIndex + delta))
        if (next !== timeline.historyIndex)
            timeline.jumpToHistory(next)
        positionViewAtIndex(next, ListView.Contain)
    }
    function command(name) {
        if (name === "stepBackward")
            step(-1)
        else if (name === "stepForward")
            step(1)
        else if (name === "delete" && timeline.historyIndex > 0)
            clipOps.deleteHistory(timeline.historyIndex)
    }
    PanelKeys { id: keys; panel: "history" }
    Keys.onShortcutOverride: (event) => keys.override(event)
    Keys.onPressed: (event) => keys.press(event)

    delegate: Rectangle {
        required property int index
        required property string modelData
        width: ListView.view.width
        height: 26
        color: index === timeline.historyIndex ? Qt.alpha(Style.accent, 0.25) : mouse.containsMouse ? Style.hover : "transparent"
        Text {
            anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
            text: modelData
            color: index > timeline.historyIndex ? Style.textFaint : Style.text
            font.pixelSize: Style.body
        }
        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: {
                Ui.activePanel = "history"
                list.forceActiveFocus()
                timeline.jumpToHistory(index)
            }
        }
    }
}
