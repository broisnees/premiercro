import QtQuick
import QtQuick.Controls.Basic

// Premiere's scroll bar: a thin rounded thumb that thickens while the
// pointer is over it or it is dragged, on no track at all. Hidden when
// everything fits. Click the gutter to page.
ScrollBar {
    id: bar
    readonly property bool lit: hovered || pressed
    policy: size < 1 ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
    minimumSize: 0.06
    padding: 2
    implicitWidth: orientation === Qt.Vertical ? 12 : 100
    implicitHeight: orientation === Qt.Horizontal ? 12 : 100
    visible: size < 1
    contentItem: Rectangle {
        implicitWidth: bar.lit ? 8 : 5
        implicitHeight: bar.lit ? 8 : 5
        radius: Math.min(width, height) / 2
        color: bar.pressed ? Style.gray(0.62) : bar.lit ? Style.gray(0.52) : Style.gray(0.38)
        opacity: bar.policy === ScrollBar.AlwaysOn || bar.size < 1 ? 1 : 0
        Behavior on implicitWidth { NumberAnimation { duration: 90 } }
        Behavior on implicitHeight { NumberAnimation { duration: 90 } }
    }
    background: Rectangle {
        color: bar.lit ? Qt.alpha(Style.gray(0.5), 0.10) : "transparent"
        radius: 6
    }
}
