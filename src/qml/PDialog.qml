import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A Premiere dialog: title bar, content, buttons on the right. Put the
// content inside; put PButtons in `buttons`. Escape closes it.
Popup {
    id: dialog
    property string title
    default property alias content: body.data
    property alias buttons: buttonRow.data
    property alias footerLeft: footerLeftRow.data
    property real bodyHeight: -1
    readonly property real cornerRadius: Math.min(8, Math.max(4, theme.radius))

    modal: true
    focus: true
    anchors.centerIn: Overlay.overlay
    width: 520
    padding: 0
    closePolicy: Popup.CloseOnEscape
    Overlay.modal: Rectangle { color: "#8c000000" }
    background: Rectangle {
        color: Style.panel
        radius: dialog.cornerRadius
        border.color: "#3c3c3c"
    }
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 110; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.97; to: 1; duration: 140; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: 80 } }

    contentItem: ColumnLayout {
        spacing: 0

        // Title bar: square bottom so it sits flush on the body.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 38
            Layout.margins: 1
            Layout.bottomMargin: 0
            color: Style.header
            topLeftRadius: dialog.cornerRadius - 1
            topRightRadius: dialog.cornerRadius - 1
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
            Text {
                anchors { left: parent.left; leftMargin: 16; right: closeButton.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                text: dialog.title
                color: Style.text
                elide: Text.ElideRight
                font.family: Style.font
                font.pixelSize: Style.title
                font.weight: Font.DemiBold
                renderType: Text.NativeRendering
            }
            IconButton {
                id: closeButton
                anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                icon: "close"
                iconSize: 9
                tip: qsTr("Close (Esc)")
                onClicked: dialog.close()
            }
        }

        Item {
            id: body
            Layout.fillWidth: true
            Layout.preferredHeight: dialog.bodyHeight >= 0 ? dialog.bodyHeight : childrenRect.height
            Layout.fillHeight: dialog.bodyHeight >= 0
            Layout.leftMargin: 18
            Layout.rightMargin: 18
            Layout.topMargin: 16
            Layout.bottomMargin: 18
        }

        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Style.line; opacity: 0.6 }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.topMargin: 12
            Layout.bottomMargin: 12
            spacing: 6
            RowLayout { id: footerLeftRow; spacing: 6 }
            Item { Layout.fillWidth: true; Layout.minimumWidth: 12 }
            RowLayout { id: buttonRow; spacing: 8 }
        }
    }
}
