import QtQuick
import QtQuick.Controls

ListView {
    id: list
    clip: true
    model: timeline.history
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}
    onCountChanged: positionViewAtEnd()

    delegate: Rectangle {
        required property int index
        required property string modelData
        width: ListView.view.width
        height: 26
        color: index === timeline.historyIndex ? Qt.alpha(Style.accent, 0.25) : mouse.containsMouse ? Style.hover : "transparent"
        Text {
            anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
            text: modelData
            color: index > timeline.historyIndex ? Style.textFaint : Style.text
            font.pixelSize: Style.body
        }
        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: timeline.jumpToHistory(index)
        }
    }
}
