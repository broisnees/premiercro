import QtQuick

Rectangle {
    color: Style.panel
    radius: Style.radius
    border.color: Style.border

    readonly property var tools: [
        { id: "select", icon: "select", tip: qsTr("Selection Tool (V)") },
        { id: "trackForward", icon: "trackForward", tip: qsTr("Track Select Forward Tool (A)") },
        { id: "trackBackward", icon: "trackBackward", tip: qsTr("Track Select Backward Tool (Shift+A)") },
        { id: "ripple", icon: "ripple", tip: qsTr("Ripple Edit Tool (B)") },
        { id: "roll", icon: "roll", tip: qsTr("Rolling Edit Tool (N)") },
        { id: "razor", icon: "razor", tip: qsTr("Razor Tool (C)") },
        { id: "slip", icon: "slip", tip: qsTr("Slip Tool (Y)") },
        { id: "slide", icon: "slide", tip: qsTr("Slide Tool (U)") },
        { id: "rateStretch", icon: "rateStretch", tip: qsTr("Rate Stretch Tool (R)") },
        { id: "pen", icon: "pen", tip: qsTr("Pen Tool (P): click a rubber band to add a keyframe") },
        { id: "hand", icon: "hand", tip: qsTr("Hand Tool (H)") },
        { id: "zoom", icon: "zoom", tip: qsTr("Zoom Tool (Z): click to zoom in, Alt-click to zoom out") },
        { id: "type", icon: "type", tip: qsTr("Type Tool (T): click in the Program Monitor") }
    ]

    Column {
        anchors { top: parent.top; topMargin: 8; horizontalCenter: parent.horizontalCenter }
        spacing: 3
        Repeater {
            model: parent.parent.tools
            IconButton {
                required property var modelData
                width: 30
                height: 30
                icon: modelData.icon
                iconSize: 17
                tip: modelData.tip
                checked: Ui.tool === modelData.id
                onClicked: Ui.tool = modelData.id
            }
        }
    }
}
