import QtQuick
import QtQuick.Controls.Basic

CheckBox {
    id: box
    font.family: Style.font
    font.pixelSize: Style.body
    spacing: 8
    padding: 2
    focusPolicy: Qt.TabFocus
    indicator: Rectangle {
        x: box.leftPadding
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: 15
        implicitHeight: 15
        radius: 2
        color: box.checked ? Style.accent : Style.field
        border.color: box.checked ? Style.accent : box.hovered ? "#8a8a8a" : "#6a6a6a"
        Icon {
            anchors.centerIn: parent
            visible: box.checked
            name: "check"
            size: 12
            color: "white"
        }
    }
    contentItem: Text {
        leftPadding: box.indicator.width + box.spacing
        text: box.text
        font: box.font
        color: box.enabled ? Style.text : Style.textFaint
        verticalAlignment: Text.AlignVCenter
        wrapMode: Text.Wrap
        renderType: Text.NativeRendering
    }
}
