import QtQuick
import QtQuick.Layouts

// Text tabs with an underline under the current one (Project Settings).
RowLayout {
    id: tabs
    property var labels: []
    property int current: 0
    signal picked(int index)
    spacing: 26
    Repeater {
        model: tabs.labels
        Item {
            required property int index
            required property string modelData
            implicitWidth: label.implicitWidth
            implicitHeight: label.implicitHeight + 10
            Text {
                id: label
                text: modelData
                color: index === tabs.current ? Style.strong : Style.textDim
                font.family: Style.font
                font.pixelSize: Style.title
                renderType: Text.NativeRendering
            }
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 2
                color: Style.strong
                visible: index === tabs.current
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: { tabs.current = index; tabs.picked(index) }
            }
        }
    }
}
