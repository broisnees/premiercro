import QtQuick

Item {
    id: button
    property string icon
    property string text
    property string tip
    property bool checked: false
    property real iconSize: 14
    property color tint: Style.textDim
    property bool flat: true
    property int clickModifiers: 0 // the keys held for the last click, for Shift-click
    signal clicked()
    signal rightClicked()

    implicitWidth: text ? label.implicitWidth + (icon ? iconSize + 14 : 14) : 26
    implicitHeight: 22
    opacity: enabled ? 1 : 0.35

    Rectangle {
        anchors.fill: parent
        radius: Style.radius
        color: mouse.pressed ? Style.pressed : mouse.containsMouse ? Style.hover : button.flat ? "transparent" : Style.raised
        border.width: button.flat ? 0 : 1
        border.color: Style.fieldBorder
    }
    Row {
        anchors.centerIn: parent
        spacing: 5
        Icon {
            visible: button.icon !== ""
            anchors.verticalCenter: parent.verticalCenter
            name: button.icon
            size: button.iconSize
            color: button.checked ? Style.accent : mouse.containsMouse ? "white" : button.tint
        }
        Text {
            id: label
            visible: button.text !== ""
            anchors.verticalCenter: parent.verticalCenter
            text: button.text
            color: button.checked ? Style.accent : mouse.containsMouse ? "white" : button.tint
            font.family: Style.font
            font.pixelSize: Style.body
            renderType: Text.NativeRendering
        }
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onClicked: (event) => {
            button.clickModifiers = event.modifiers
            event.button === Qt.RightButton ? button.rightClicked() : button.clicked()
        }
    }
    PTip {
        visible: mouse.containsMouse && button.tip !== "" && (typeof prefs === "undefined" || prefs.generalTooltips)
        text: button.tip
    }
}
