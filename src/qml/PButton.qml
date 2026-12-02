import QtQuick
import QtQuick.Controls.Basic

// Dialog and panel button. `primary` is the blue default action.
Button {
    id: control
    property bool primary: false
    // A small rounded rectangle instead of the dialog pill: panel buttons
    // such as Clear All, Source Settings… and Color Controls.
    property bool compact: false
    property string iconName
    implicitHeight: 26
    implicitWidth: Math.max(72, contentItem.implicitWidth + 30)
    font.family: Style.font
    font.pixelSize: Style.body
    focusPolicy: Qt.TabFocus
    contentItem: Item {
        implicitWidth: row.implicitWidth
        implicitHeight: row.implicitHeight
        Row {
            id: row
            anchors.centerIn: parent
            spacing: 7
            Icon {
                visible: control.iconName !== ""
                anchors.verticalCenter: parent.verticalCenter
                name: control.iconName
                size: 16
                color: label.color
            }
            Text {
                id: label
                anchors.verticalCenter: parent.verticalCenter
                text: control.text
                font: control.font
                color: !control.enabled ? Style.textFaint : control.primary ? "white" : Style.text
                renderType: Text.NativeRendering
            }
        }
    }
    background: Rectangle {
        radius: control.compact ? 5 : height / 2
        color: control.primary ? (control.down ? Qt.darker(Style.accent, 1.2) : control.hovered ? Qt.lighter(Style.accent, 1.1) : Style.accent)
                               : (control.down ? Style.pressed : control.hovered ? Style.hover : "transparent")
        border.width: control.primary ? 0 : 1
        border.color: control.visualFocus ? Style.accent : control.hovered ? Style.gray(0.54) : Style.gray(0.37)
    }
}
