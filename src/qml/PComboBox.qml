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
    contentItem: editItem ? editItem : labelItem
    readonly property Item labelItem: Text {
        leftPadding: 8
        rightPadding: 24
        text: box.displayText
        font: box.font
        color: box.enabled ? Style.text : Style.textFaint
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    // The text input is made only for an editable box: most never are.
    readonly property Item editItem: editable ? editComponent.createObject(box) : null
    Component {
        id: editComponent
        TextInput {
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
    // The same rows as PMenu: lit blue under the pointer, the current
    // entry marked by a check. Rows never move: the list is
    // exactly as tall as its rows, so it only scrolls when it can't fit.
    readonly property int rowHeight: 24
    delegate: ItemDelegate {
        id: option
        required property int index
        required property var modelData
        readonly property bool divided: box.sections.indexOf(index) >= 0
        readonly property bool current: box.currentIndex === index
        width: ListView.view ? ListView.view.width : box.width
        height: box.rowHeight + (divided ? 7 : 0)
        highlighted: box.highlightedIndex === index
        hoverEnabled: true
        padding: 0
        contentItem: Item {
            Rectangle { visible: option.divided; y: 3; x: 6; width: parent.width - 12; height: 1; color: Style.line }
            Icon {
                x: 8
                y: (option.divided ? 7 : 0) + (box.rowHeight - height) / 2
                name: "check"
                size: 12
                color: option.highlighted ? "white" : Style.accent
                visible: option.current
            }
            Text {
                x: 26
                y: option.divided ? 7 : 0
                width: parent.width - x - 8
                height: box.rowHeight
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                text: box.textRole ? (Array.isArray(box.model) ? option.modelData[box.textRole] : option.model[box.textRole]) : option.modelData
                color: option.highlighted ? "white" : option.current ? Style.accent : Style.strong
                font: box.font
            }
        }
        background: Rectangle {
            y: option.divided ? 7 : 0
            width: parent.width
            height: box.rowHeight
            radius: 4
            color: option.highlighted ? Style.accent : "transparent"
        }
    }
    popup: Popup {
        y: box.height + 2
        width: Math.max(box.width, 160)
        padding: 4
        implicitHeight: Math.min((listLoader.item ? listLoader.item.contentHeight : 0) + topPadding + bottomPadding, 520)
        // Opens straight away, the list built once per opening.
        enter: null
        exit: null
        // The list view is made the first time the box opens.
        contentItem: Loader {
            id: listLoader
            active: shown || box.popup.visible
            property bool shown: false
            onLoaded: shown = true
            sourceComponent: listComponent
        }
        Component {
            id: listComponent
            ListView {
                id: list
                clip: contentHeight > height + 0.5
                interactive: contentHeight > height + 0.5
                model: box.popup.visible ? box.delegateModel : null
                boundsBehavior: Flickable.StopAtBounds
                highlightFollowsCurrentItem: false
                // A long list opens with the current entry in view.
                onCountChanged: if (count > 0 && box.currentIndex >= 0) positionViewAtIndex(box.currentIndex, ListView.Contain)
                WheelScroller {}
                ScrollBar.vertical: PScrollBar {}
            }
        }
        // Concentric with the rows: their radius (4) plus the padding.
        background: Rectangle {
            color: Style.menu
            border.color: Style.tipBorder
            radius: 8
        }
    }
}
