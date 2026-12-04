import QtQuick
import A1Edit

// Review notes as small orange flags along a ruler (the timeline's and
// the Program monitor's), with a band for a note's range. Clicking one
// jumps the playhead there and picks the note in the Review panel.
Item {
    id: marks
    property var notes: []
    // Where a frame sits on the ruler.
    property var xOf: (frame) => frame
    property real flagSize: 8
    z: 3

    // Keyed on the note's id: adding, resolving or moving one note builds or
    // updates its flag only, not every flag with its tip.
    KeyedListModel { id: noteModel; keyProperty: "id"; values: marks.notes }
    Repeater {
        model: noteModel
        Item {
            id: flag
            required property var modelData
            readonly property bool picked: reviewNotes.selected === modelData.id
            readonly property color tint: modelData.resolved ? Style.textFaint : "#f5a524"
            objectName: "reviewNoteMark"
            x: Math.round(marks.xOf(modelData.frame))
            width: 1
            height: marks.flagSize + 2
            visible: x > -marks.flagSize && x < marks.width + marks.flagSize
            Rectangle {
                visible: flag.modelData.end > flag.modelData.frame
                y: 2
                width: Math.max(2, marks.xOf(flag.modelData.end) - marks.xOf(flag.modelData.frame))
                height: 3
                color: Qt.alpha(flag.tint, 0.5)
            }
            // A speech-bubble tag: a rounded box with a point at the frame.
            Rectangle {
                x: -1
                width: marks.flagSize
                height: marks.flagSize - 2
                radius: 2
                color: flag.tint
                border.width: flag.picked ? 1 : 0
                border.color: "white"
            }
            Rectangle { x: -0.5; y: marks.flagSize - 3; width: 1.5; height: 4; color: flag.tint }
            MouseArea {
                id: hit
                x: -3
                width: marks.flagSize + 4
                height: marks.flagSize + 2
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    reviewNotes.selected = flag.modelData.id
                    program.pause()
                    program.seek(flag.modelData.frame)
                }
                onDoubleClicked: Ui.showPanel("review")
            }
            PTip {
                visible: hit.containsMouse
                text: flag.modelData.author + ": " + flag.modelData.text
            }
        }
    }
}
