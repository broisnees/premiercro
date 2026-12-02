import QtQuick

Rectangle {
    id: toast
    property string message
    width: Math.min(parent.width - 40, text.implicitWidth + 32)
    height: text.implicitHeight + 16
    radius: Math.min(6, theme.radius)
    color: Style.gray(0.169)
    border.color: Style.edge(0.239)
    opacity: 0
    visible: opacity > 0

    function show(message) {
        Ui.logEvent(message)
        toast.message = message
        fade.restart()
    }

    Text {
        id: text
        anchors.centerIn: parent
        width: Math.min(implicitWidth, toast.parent.width - 72)
        text: toast.message
        color: Style.strong
        wrapMode: Text.Wrap
        font.pixelSize: Style.body
    }
    SequentialAnimation {
        id: fade
        NumberAnimation { target: toast; property: "opacity"; to: 1; duration: 120 }
        PauseAnimation { duration: 3200 }
        NumberAnimation { target: toast; property: "opacity"; to: 0; duration: 300 }
    }
}
