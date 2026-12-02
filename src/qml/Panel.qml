import QtQuick
import QtQuick.Layouts

// A Premiere panel frame: tabs along the top with the panel menu, the
// active panel outlined in blue, content below. `~` maximizes the panel
// under the pointer.
Rectangle {
    id: panel
    property var titles: []
    property int current: 0
    property string panelId
    property alias extras: extraRow.data
    property var panelMenu: null
    property var closable: []          // tab indexes that show a close button
    signal tabClicked(int index)
    signal tabClosed(int index)
    signal tabMenu(int index)
    default property alias content: stack.data

    color: Style.panel
    radius: Style.radius
    border.width: 1
    border.color: Ui.activePanel === panelId ? Style.accent : Style.border
    clip: true

    HoverHandler {
        onHoveredChanged: if (hovered) Ui.hoveredPanel = panel.panelId
    }

    Rectangle {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 1 }
        height: 24
        color: Style.header

        Row {
            anchors { left: parent.left; leftMargin: 4; top: parent.top; bottom: parent.bottom }
            spacing: 0
            Repeater {
                model: panel.titles
                Item {
                    width: tabLabel.implicitWidth + 22 + (closeButton.visible ? 16 : 0)
                    height: parent.height
                    Text {
                        id: tabLabel
                        x: 11
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData
                        color: index === panel.current ? Style.strong : Style.textDim
                        font.family: Style.font
                        font.pixelSize: Style.body
                        font.weight: index === panel.current ? Font.DemiBold : Font.Normal
                        renderType: Text.NativeRendering
                    }
                    Rectangle {
                        visible: index === panel.current
                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 8; rightMargin: 8 }
                        height: 2
                        color: Ui.activePanel === panel.panelId ? Style.accent : Style.gray(0.55)
                    }
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (event) => {
                            panel.current = index
                            Ui.activePanel = panel.panelId
                            panel.tabClicked(index)
                            if (event.button === Qt.RightButton)
                                panel.tabMenu(index)
                        }
                        onDoubleClicked: Ui.maximizedPanel = Ui.maximizedPanel === panel.panelId ? "" : panel.panelId
                    }
                    IconButton {
                        id: closeButton
                        visible: panel.closable.indexOf(index) >= 0
                        anchors.right: parent.right
                        anchors.rightMargin: 4
                        anchors.verticalCenter: parent.verticalCenter
                        width: 16; height: 16
                        icon: "close"; iconSize: 8
                        onClicked: panel.tabClosed(index)
                    }
                }
            }
            IconButton {
                visible: panel.panelMenu !== null
                anchors.verticalCenter: parent.verticalCenter
                width: 22
                icon: "list"
                iconSize: 12
                tip: qsTr("Panel menu")
                onClicked: if (panel.panelMenu) panel.panelMenu.popup(this, 0, height)
            }
        }
        Row {
            id: extraRow
            anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
            spacing: 2
        }
    }

    StackLayout {
        id: stack
        anchors { left: parent.left; right: parent.right; top: header.bottom; bottom: parent.bottom; margins: 1 }
        currentIndex: panel.current
    }
}
