import QtQuick
import QtQuick.Controls.Basic

Slider {
    id: slider
    implicitHeight: 20
    focusPolicy: Qt.NoFocus
    background: Rectangle {
        x: slider.leftPadding
        y: slider.topPadding + slider.availableHeight / 2 - height / 2
        width: slider.availableWidth
        height: 3
        radius: 1.5
        color: "#3a3a3a"
        Rectangle {
            width: slider.horizontal ? slider.visualPosition * parent.width : parent.width
            height: parent.height
            radius: 1.5
            color: Style.accent
        }
    }
    handle: Rectangle {
        x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
        y: slider.topPadding + slider.availableHeight / 2 - height / 2
        width: 11
        height: 11
        radius: 5.5
        color: slider.pressed ? "white" : "#d8d8d8"
    }
}
