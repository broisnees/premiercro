import QtQuick
import QtQuick.Controls.Basic

// Premiere's dropdown: a rounded, outlined box with a large chevron, the
// list grouped with dividers (`sections` holds the indexes that start a new
// group) and a check beside the current entry. `boxed: false` drops the
// outline until hover, for dropdowns sitting inside dense rows.
ComboBox {
    id: box
    property var sections: []
    property bool boxed: true
    implicitHeight: 24
    implicitWidth: 140
    font.family: Style.font
    font.pixelSize: Style.body
    focusPolicy: Qt.TabFocus
    // Elided text normally; a TextInput when `editable` (Enter commits
    // through onAccepted, the list stays a click on the chevron away).
    contentItem: editable ? editItem : labelItem
    readonly property Item labelItem: Text {
        leftPadding: 8
        rightPadding: 24
        text: box.displayText
        font: box.font
        color: box.enabled ? Style.text : Style.textFaint
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    readonly property Item editItem: TextInput {
        leftPadding: 8
        rightPadding: 24
        text: box.editText
        font: box.font
        color: box.enabled ? Style.text : Style.textFaint
        selectionColor: Style.accent
        selectedTextColor: "white"
        verticalAlignment: Text.AlignVCenter
        clip: true
        selectByMouse: true
        validator: box.validator
        inputMethodHints: box.inputMethodHints
    }
    indicator: Icon {
        x: box.width - width - 6
        anchors.verticalCenter: parent.verticalCenter
        name: "chevronDown"
        size: 14
        color: box.enabled ? (box.hovered ? Style.strong : Style.text) : Style.textFaint
    }
    background: Rectangle {
        radius: 4
        color: box.down ? Style.pressed : box.hovered ? Style.hover : box.boxed ? Style.gray(0.115) : "transparent"
        border.width: box.hovered || box.boxed || box.visualFocus ? 1 : 0
        border.color: box.visualFocus ? Style.accent : box.hovered ? Style.gray(0.50) : Style.gray(0.38)
        opacity: box.enabled ? 1 : 0.5
    }
    delegate: ItemDelegate {
        id: option
        required property int index
        required property var modelData
        readonly property bool divided: box.sections.indexOf(index) >= 0
        width: ListView.view ? ListView.view.width : box.width
        height: 24 + (divided ? 7 : 0)
        highlighted: box.highlightedIndex === index
        padding: 0
        contentItem: Item {
            Rectangle { visible: option.divided; y: 3; x: 6; width: parent.width - 12; height: 1; color: Style.line }
            Row {
                y: option.divided ? 7 : 0
                height: 24
                spacing: 6
                Item { width: 4; height: 1 }
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: "check"
                    size: 12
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
            x: 2
            y: option.divided ? 7 : 0
            width: parent.width - 4
            height: 24
            radius: 4
            color: option.highlighted ? Style.accent : "transparent"
        }
    }
    popup: Popup {
        y: box.height + 1
        width: Math.max(box.width, 170)
        implicitHeight: Math.min(contentItem.implicitHeight + 6, 520)
        padding: 4
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: box.popup.visible ? box.delegateModel : null
            currentIndex: box.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds
        }
        background: Rectangle {
            color: Style.menu
            border.color: Style.tipBorder
            radius: 6
        }
    }
}
