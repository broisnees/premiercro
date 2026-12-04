import QtQuick
import QtQuick.Controls.Basic

// macOS's divider: a faint hairline inset from both edges of the sheet.
MenuSeparator {
    topPadding: 5
    bottomPadding: 5
    leftPadding: 9
    rightPadding: 9
    contentItem: Rectangle {
        implicitHeight: 1
        implicitWidth: 0
        color: Style.menuSeparator
    }
}
