import QtQuick
import QtQuick.Controls.Basic

// Premiere's slider: a thin track and a ring handle. `trackColors` paints the
// track as a gradient (Temperature blue to orange, Tint green to magenta);
// two colors meet in grey at the middle, three give the middle too;
// `centered` fills from the middle (the neutral) instead of from the left.
Slider {
    id: slider
    property var trackColors: []
    property bool centered: false
    property bool filled: true
    // Smaller in dense bars (the Project panel's).
    property real handleSize: 15
    implicitHeight: 22
    focusPolicy: Qt.NoFocus
    readonly property real centerPosition: centered ? (0 - from) / (to - from) : 0
    background: Item {
        x: slider.leftPadding
        y: slider.topPadding + slider.availableHeight / 2 - height / 2
        width: slider.availableWidth
        height: 3
        Rectangle {
            anchors.fill: parent
            radius: 1.5
            color: Style.gray(0.30)
            gradient: slider.trackColors.length > 1 ? trackGradient : null
            Gradient {
                id: trackGradient
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: slider.trackColors[0] || "transparent" }
                GradientStop { position: 0.5; color: slider.trackColors.length > 2 ? slider.trackColors[1] : Style.gray(0.42) }
                GradientStop { position: 1; color: slider.trackColors[slider.trackColors.length - 1] || "transparent" }
            }
        }
        Rectangle {
            visible: slider.filled && slider.trackColors.length < 2
            readonly property real a: Math.min(slider.centerPosition, slider.visualPosition)
            readonly property real b: Math.max(slider.centerPosition, slider.visualPosition)
            x: slider.horizontal ? a * parent.width : 0
            width: slider.horizontal ? (b - a) * parent.width : parent.width
            height: parent.height
            radius: 1.5
            color: Style.accent
        }
    }
    handle: Rectangle {
        x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
        y: slider.topPadding + slider.availableHeight / 2 - height / 2
        width: slider.handleSize
        height: slider.handleSize
        radius: slider.handleSize / 2
        color: Style.panel
        border.width: slider.handleSize < 13 ? 1.5 : 2
        border.color: slider.pressed || slider.hovered ? Style.strong : Style.gray(0.80)
    }
}
