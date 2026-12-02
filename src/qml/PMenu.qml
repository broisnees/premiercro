import QtQuick
import QtQuick.Controls.Basic

// Premiere's flat dark menu: blue hover, shortcuts right-aligned in grey.
Menu {
    id: menu
    implicitWidth: 300
    padding: 5
    // Submenus open flush against the parent's edge, aligned to the row.
    overlap: 3
    font.family: Style.font
    font.pixelSize: Style.body
    delegate: PMenuItem {}
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 70 } }
    background: Item {
        implicitWidth: 280
        // Soft drop shadow so a submenu reads as a layer above its parent.
        Rectangle {
            anchors { fill: parent; topMargin: 3; leftMargin: 1; rightMargin: -3; bottomMargin: -5 }
            radius: Math.min(6, Math.max(4, theme.radius)) + 2
            color: "#55000000"
        }
        Rectangle {
            anchors.fill: parent
            color: Style.menu
            border.color: "#4a4a4a"
            radius: Math.min(6, Math.max(4, theme.radius))
        }
    }
}
