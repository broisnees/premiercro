import QtQuick
import QtQuick.Layouts

// A titled frame, as Premiere's settings dialogs group their controls: a
// thin border with the title sitting in its top edge.
Item {
    id: group
    property string title
    default property alias content: column.data
    property alias spacing: column.spacing
    Layout.fillWidth: true
    implicitHeight: column.implicitHeight + 34
    implicitWidth: column.implicitWidth + 36

    Rectangle {
        anchors.fill: parent
        anchors.topMargin: 9
        color: "transparent"
        border.color: Style.line
        radius: Math.min(4, Style.radius + 1)
    }
    Rectangle {
        x: 14
        width: titleText.implicitWidth + 12
        height: titleText.implicitHeight
        color: Style.panel
        visible: group.title !== ""
        Text {
            id: titleText
            x: 6
            text: group.title
            color: Style.text
            font.family: Style.font
            font.pixelSize: Style.title
            renderType: Text.NativeRendering
        }
    }
    ColumnLayout {
        id: column
        x: 18
        y: 30
        width: group.width - 36
        spacing: 10
    }
}
