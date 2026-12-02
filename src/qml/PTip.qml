import QtQuick
import QtQuick.Controls.Basic

// Premiere-style tooltip: dark, sharp, small.
ToolTip {
    id: tip
    delay: 650
    timeout: 6000
    padding: 6
    font.family: Style.font
    font.pixelSize: Style.small
    contentItem: Text {
        text: tip.text
        color: Style.text
        font: tip.font
        renderType: Text.NativeRendering
    }
    background: Rectangle {
        color: Style.tipBack
        border.color: Style.tipBorder
        radius: Style.radius
    }
}
