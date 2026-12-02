import QtQuick
import QtQuick.Controls.Basic

// Dialog and panel button. `primary` is the blue default action.
Button {
    id: control
    property bool primary: false
    implicitHeight: 26
    implicitWidth: Math.max(72, contentItem.implicitWidth + 30)
    font.family: Style.font
    font.pixelSize: Style.body
    focusPolicy: Qt.TabFocus
    contentItem: Text {
        text: control.text
        font: control.font
        color: !control.enabled ? Style.textFaint : control.primary ? "white" : Style.text
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        renderType: Text.NativeRendering
    }
    background: Rectangle {
        radius: height / 2
        color: control.primary ? (control.down ? Qt.darker(Style.accent, 1.2) : control.hovered ? Qt.lighter(Style.accent, 1.1) : Style.accent)
                               : (control.down ? Style.pressed : control.hovered ? Style.hover : "transparent")
        border.width: control.primary ? 0 : 1
        border.color: control.visualFocus ? Style.accent : control.hovered ? "#8a8a8a" : "#5e5e5e"
    }
}
