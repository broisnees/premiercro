import QtQuick
import QtQuick.Controls.Basic

// Premiere's panel menu: a rounded, slightly translucent sheet with a soft
// shadow, a check column at the left, shortcuts right-aligned in grey.
Menu {
    id: menu
    implicitWidth: 300
    padding: 6
    // Submenus open flush against the parent's edge, aligned to the row.
    overlap: 3
    font.family: Style.font
    font.pixelSize: Style.body + 1
    delegate: PMenuItem {}
    // Opens at once, as a native menu does; only the close fades.
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 60 } }
    background: Item {
        implicitWidth: 280
        // Soft drop shadow so a submenu reads as a layer above its parent.
        Rectangle {
            anchors { fill: parent; topMargin: 3; leftMargin: 1; rightMargin: -3; bottomMargin: -5 }
            radius: 10
            color: "#50000000"
        }
        Rectangle {
            anchors.fill: parent
            color: Qt.alpha(Style.menu, 0.97)
            border.color: Style.tipBorder
            radius: 8
        }
    }
}
