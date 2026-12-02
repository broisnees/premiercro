import QtQuick

Rectangle {
    id: toast
    property string message
    width: Math.min(parent.width - 40, text.implicitWidth + 32)
    height: text.implicitHeight + 16
    radius: Math.min(6, theme.radius)
    color: "#2b2b2b"
    border.color: "#3d3d3d"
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
        color: "white"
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
