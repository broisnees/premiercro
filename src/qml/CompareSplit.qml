import QtQuick

// Before/After split on the Program Monitor: the line between the picture
// with effects off (left) and as edited (right), dragged along the frame.
// Moving it only redraws: the player keeps both pictures (Player::compare).
Item {
    id: split
    required property Item picture
    required property var player
    readonly property rect frame: picture.frameRect
    readonly property real lineX: frame.x + frame.width * player.compareSplit
    readonly property string what: player.compareEffect && player.compareEffect.clip > 0
                                   ? (player.compareEffect.name || qsTr("Effect")) : qsTr("All Effects")

    Rectangle {
        x: Math.round(split.lineX) - 1
        y: split.frame.y
        width: 2
        height: split.frame.height
        color: "white"
        opacity: 0.9
    }
    Rectangle {
        objectName: "compareHandle"
        x: split.lineX - width / 2
        y: split.frame.y + split.frame.height / 2 - height / 2
        width: 18
        height: 36
        radius: 4
        color: drag.pressed ? Style.accent : Qt.rgba(0, 0, 0, 0.55)
        border.color: "white"
        border.width: 1
        Icon { anchors.centerIn: parent; name: "compare"; size: 12; color: "white" }
    }
    // The whole height of the line can be grabbed, a few pixels each side.
    MouseArea {
        id: drag
        x: split.lineX - 6
        y: split.frame.y
        width: 12
        height: split.frame.height
        cursorShape: Qt.SizeHorCursor
        preventStealing: true
        onPositionChanged: (mouse) => {
            if (!pressed || split.frame.width <= 0)
                return
            const p = mapToItem(split, mouse.x, mouse.y)
            split.player.compareSplit = Math.max(0, Math.min(1, (p.x - split.frame.x) / split.frame.width))
        }
        onDoubleClicked: split.player.compareSplit = 0.5
    }
    component Tag: Rectangle {
        property alias text: label.text
        y: split.frame.y + 8
        width: label.implicitWidth + 12
        height: label.implicitHeight + 6
        radius: 3
        color: Qt.rgba(0, 0, 0, 0.6)
        Text { id: label; anchors.centerIn: parent; color: "white"; font.family: Style.font; font.pixelSize: Style.small }
    }
    Tag {
        objectName: "compareBefore"
        x: split.frame.x + 8
        visible: split.lineX - split.frame.x > width + 16
        text: qsTr("Before · %1 off").arg(split.what)
    }
    Tag {
        objectName: "compareAfter"
        x: split.frame.x + split.frame.width - width - 8
        visible: split.frame.x + split.frame.width - split.lineX > width + 16
        text: qsTr("After")
    }
}
