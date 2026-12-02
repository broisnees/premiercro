import QtQuick

// A small knob for the expanded audio track header: drag up or down (or
// wheel) to turn, double-click for the neutral value. The value shows
// beside it.
Item {
    id: knob
    property string label
    property real from: 0
    property real to: 1
    property real neutral: 0
    property real value: 0
    property string text
    signal edited(real value)
    implicitWidth: 18 + valueText.implicitWidth + 4
    implicitHeight: 18
    readonly property real fraction: (value - from) / Math.max(1e-6, to - from)

    Rectangle {
        id: dial
        width: 16
        height: 16
        radius: 8
        anchors.verticalCenter: parent.verticalCenter
        color: Style.gray(0.169)
        border.color: mouse.containsMouse || mouse.pressed ? Style.accent : "#555"
        Rectangle {
            width: 2
            height: 6
            radius: 1
            color: "white"
            x: dial.width / 2 - 1
            y: 1
            transformOrigin: Item.Bottom
            transform: Rotation { origin.x: 1; origin.y: 7; angle: -135 + 270 * knob.fraction }
        }
        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            property real startY
            property real startValue
            onPressed: (e) => { startY = e.y; startValue = knob.value }
            onPositionChanged: (e) => {
                if (pressed)
                    knob.edited(Math.max(knob.from, Math.min(knob.to, startValue + (startY - e.y) * (knob.to - knob.from) / 150)))
            }
            onDoubleClicked: knob.edited(knob.neutral)
            onWheel: (w) => knob.edited(Math.max(knob.from, Math.min(knob.to, knob.value + (w.angleDelta.y > 0 ? 1 : -1) * (knob.to - knob.from) / 60)))
        }
        PTip { visible: mouse.containsMouse; text: knob.label + ": " + knob.text }
    }
    Text {
        id: valueText
        x: 20
        anchors.verticalCenter: parent.verticalCenter
        text: knob.text
        color: Style.textDim
        font.pixelSize: 9
        font.features: { "tnum": 1 }
    }
}
