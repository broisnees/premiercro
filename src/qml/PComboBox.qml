import QtQuick
import QtQuick.Controls.Basic

// Premiere's dropdown: flat text and a chevron that only shows a box on
// hover; the list can be grouped with dividers (`sections` holds the
// indexes that start a new group).
ComboBox {
    id: box
    property var sections: []
    property bool boxed: false
    implicitHeight: 22
    implicitWidth: 140
    font.family: Style.font
    font.pixelSize: Style.body
    focusPolicy: Qt.TabFocus
    contentItem: Text {
        leftPadding: 6
        rightPadding: 18
        text: box.displayText
        font: box.font
        color: box.enabled ? Style.text : Style.textFaint
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    indicator: Icon {
        x: box.width - width - 5
        anchors.verticalCenter: parent.verticalCenter
        name: "chevronDown"
        size: 10
        color: box.hovered ? Style.text : Style.textDim
    }
    background: Rectangle {
        radius: 2
        color: box.down ? Style.pressed : (box.hovered || box.boxed) ? Style.field : "transparent"
        border.width: box.hovered || box.boxed || box.visualFocus ? 1 : 0
        border.color: box.visualFocus ? Style.accent : Style.fieldBorder
        Rectangle {
            visible: !box.hovered && !box.boxed
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: "#4a4a4a"
        }
    }
    delegate: ItemDelegate {
        id: option
        required property int index
        required property var modelData
        readonly property bool divided: box.sections.indexOf(index) >= 0
        width: ListView.view ? ListView.view.width : box.width
        height: 22 + (divided ? 7 : 0)
        highlighted: box.highlightedIndex === index
        padding: 0
        contentItem: Item {
            Rectangle { visible: option.divided; y: 3; x: 6; width: parent.width - 12; height: 1; color: "#4a4a4a" }
            Row {
                y: option.divided ? 7 : 0
                height: 22
                spacing: 4
                Item { width: 6; height: 1 }
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: "check"
                    size: 11
                    color: option.highlighted ? "white" : Style.text
                    opacity: box.currentIndex === option.index ? 1 : 0
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: box.textRole ? (Array.isArray(box.model) ? option.modelData[box.textRole] : option.model[box.textRole]) : option.modelData
                    color: option.highlighted ? "white" : Style.text
                    font: box.font
                }
            }
        }
        background: Rectangle {
            y: option.divided ? 7 : 0
            height: 22
            color: option.highlighted ? Style.accent : "transparent"
        }
    }
    popup: Popup {
        y: box.height + 1
        width: Math.max(box.width, 170)
        implicitHeight: Math.min(contentItem.implicitHeight + 6, 520)
        padding: 3
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: box.popup.visible ? box.delegateModel : null
            currentIndex: box.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds
        }
        background: Rectangle {
            color: Style.menu
            border.color: "#484848"
            radius: 2
        }
    }
}
