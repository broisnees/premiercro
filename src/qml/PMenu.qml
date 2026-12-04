import QtQuick
import QtQuick.Controls.Basic

// A menu drawn as macOS draws its own: an opaque rounded sheet with a
// hairline rim and a soft shadow, rows inset with a rounded blue highlight,
// a check column at the left, shortcut glyphs right-aligned in grey.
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
    // Concentric corners: the sheet's radius (10) is the rows' (5) plus
    // this inset.
    padding: 5
    // Submenus open flush against the parent's edge, aligned to the row.
    overlap: 5
    font.family: Style.font
    font.pixelSize: Style.menuFont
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
        // A soft shadow, two layers wide, so a submenu reads as a layer
        // above its parent; plain rectangles, no blur pass per opening.
        Rectangle {
            anchors { fill: parent; topMargin: 2; leftMargin: -4; rightMargin: -4; bottomMargin: -10 }
            radius: Style.menuRadius + 6
            color: Style.light ? "#0f000000" : "#26000000"
        }
        Rectangle {
            anchors { fill: parent; topMargin: 1; leftMargin: -1; rightMargin: -1; bottomMargin: -4 }
            radius: Style.menuRadius + 2
            color: Style.light ? "#1a000000" : "#40000000"
        }
        // Dark outline, then the sheet with its light rim just inside.
        Rectangle {
            anchors { fill: parent; margins: -1 }
            radius: Style.menuRadius + 1
            color: Style.menuOutline
        }
        Rectangle {
            anchors.fill: parent
            color: Style.menu
            border.color: Style.menuRim
            border.width: 1
            radius: Style.menuRadius
        }
    }
}
