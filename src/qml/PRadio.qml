import QtQuick
import QtQuick.Controls.Basic

// A radio button in Premiere's style: a ring that fills with a dot when on.
RadioButton {
    id: radio
    font.family: Style.font
    font.pixelSize: Style.body
    spacing: 8
    padding: 2
    focusPolicy: Qt.TabFocus
    autoExclusive: false
    indicator: Rectangle {
        x: radio.leftPadding
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: 16
        implicitHeight: 16
        radius: 8
        color: "transparent"
        border.width: 2
        border.color: radio.enabled ? (radio.hovered ? Style.strong : Style.gray(0.7)) : Style.gray(0.35)
        Rectangle { anchors.centerIn: parent; width: 8; height: 8; radius: 4; visible: radio.checked; color: radio.enabled ? Style.strong : Style.gray(0.4) }
    }
    contentItem: Text {
        leftPadding: radio.indicator.width + radio.spacing
        text: radio.text
        font: radio.font
        color: radio.enabled ? Style.text : Style.textFaint
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
}
