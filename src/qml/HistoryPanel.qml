import QtQuick
import QtQuick.Controls
import A1Edit

ListView {
    WheelScroller {}
    id: list
    clip: true
    // Keyed on the step's position: a new undo step adds its row only, and
    // an undo or a merged step (a drag's) updates its row in place, instead
    // of the string list rebuilding every visible row on each edit.
    model: KeyedListModel { keyProperty: "index"; values: timeline.history.map((text, index) => ({ index: index, text: text })) }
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
        required property var modelData
        width: ListView.view.width
        height: 26
        color: index === timeline.historyIndex ? Qt.alpha(Style.accent, 0.25) : mouse.containsMouse ? Style.hover : "transparent"
        Text {
            anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
            text: modelData.text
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
