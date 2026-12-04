import QtQuick
import QtQuick.Controls.Basic

// Premiere's panel menu: a rounded, slightly translucent sheet with a soft
// shadow, a check column at the left, shortcuts right-aligned in grey.
Menu {
    id: menu
    // As wide as its longest row (label, shortcut, submenu arrow), within
    // reason: a one-row menu stays a small sheet, a long label doesn't run
    // off the screen.
    property real minWidth: 180
    property real maxWidth: 440
    // Measured from the first opening on: while the menu is being built,
    // each new row would measure every row again, in menus never opened.
    property bool measured: false
    readonly property real widestRow: {
        if (!measured)
            return 0
        let w = 0
        for (let i = 0; i < count; ++i) {
            const row = itemAt(i)
            if (row && row.visible)
                w = Math.max(w, row.implicitWidth)
        }
        return w
    }
    implicitWidth: Math.max(minWidth, Math.min(maxWidth, widestRow + leftPadding + rightPadding))
    // Concentric corners: the menu's radius is the rows' (4) plus this inset.
    padding: 4
    // Submenus open flush against the parent's edge, aligned to the row.
    overlap: 3
    font.family: Style.font
    font.pixelSize: Style.body
    delegate: PMenuItem {}
    // While it is open the menu has the keyboard: Escape closes it rather
    // than reaching the app's Escape (deselect), arrows move in it.
    property bool counted: false
    onAboutToShow: {
        measured = true
        if (!counted) { counted = true; Ui.openMenus += 1 }
    }
    onAboutToHide: if (counted) { counted = false; Ui.openMenus = Math.max(0, Ui.openMenus - 1) }
    Component.onDestruction: if (counted) Ui.openMenus = Math.max(0, Ui.openMenus - 1)
    // Opens at once, as a native menu does; only the close fades.
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 60 } }
    background: Item {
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
