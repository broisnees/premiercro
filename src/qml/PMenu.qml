import QtQuick
import QtQuick.Controls.Basic

// Premiere's panel menu: a rounded, slightly translucent sheet with a soft
// shadow, a check column at the left, shortcuts right-aligned in grey.
Menu {
    id: menu
    implicitWidth: 300
    // Concentric corners: the menu's radius is the rows' (4) plus this inset.
    padding: 5
    // Submenus open flush against the parent's edge, aligned to the row.
    overlap: 3
    font.family: Style.font
    font.pixelSize: Style.body + 1
    delegate: PMenuItem {}
    // While it is open the menu has the keyboard: Escape closes it rather
    // than reaching the app's Escape (deselect), arrows move in it.
    property bool counted: false
    onAboutToShow: if (!counted) { counted = true; Ui.openMenus += 1 }
    onAboutToHide: if (counted) { counted = false; Ui.openMenus = Math.max(0, Ui.openMenus - 1) }
    Component.onDestruction: if (counted) Ui.openMenus = Math.max(0, Ui.openMenus - 1)
    // Opens at once, as a native menu does; only the close fades.
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 60 } }
    background: Item {
        implicitWidth: 280
        // Soft drop shadow so a submenu reads as a layer above its parent.
        Rectangle {
            anchors { fill: parent; topMargin: 3; leftMargin: 1; rightMargin: -3; bottomMargin: -5 }
            radius: 11
            color: "#50000000"
        }
        Rectangle {
            anchors.fill: parent
            color: Qt.alpha(Style.menu, 0.97)
            border.color: Style.tipBorder
            radius: 9
        }
    }
}
