import QtQuick

// The bar under a monitor: whole duration, In/Out range and the playhead.
Item {
    id: bar
    property var player
    property real inPoint: -1
    property real outPoint: -1
    property var markers: []
    signal scrubbed()
    readonly property real total: Math.max(1, player ? player.duration : 1)
    function xOf(frame) { return frame / total * width }

    implicitHeight: 22

    Rectangle {
        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter }
        height: 4
        radius: 2
        color: "#3a3a3a"
    }
    Rectangle {
        visible: bar.inPoint >= 0 || bar.outPoint >= 0
        x: bar.xOf(Math.max(0, bar.inPoint))
        width: Math.max(2, bar.xOf(bar.outPoint >= 0 ? bar.outPoint : bar.total) - x)
        anchors.verticalCenter: parent.verticalCenter
        height: 8
        color: Qt.alpha(Style.accent, 0.35)
    }
    Repeater {
        model: bar.markers
        Item {
            required property var modelData
            x: bar.xOf(modelData.frame)
            y: 1
            Rectangle {
                visible: modelData.duration > 0
                y: 2
                width: Math.max(2, bar.xOf(modelData.duration))
                height: 4
                color: Qt.alpha(Style.markerColor(modelData.color), 0.45)
            }
            Rectangle { x: -3.5; width: 7; height: 5; color: Style.markerColor(modelData.color) }
            Rectangle { x: -2.5; y: 2.6; width: 5; height: 5; rotation: 45; color: Style.markerColor(modelData.color) }
        }
    }
    Rectangle {
        x: bar.xOf(bar.player ? bar.player.position : 0) - 1
        width: 2
        height: parent.height
        color: Style.accent
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 10
            height: 6
            radius: 1
            color: Style.accent
        }
    }
    MouseArea {
        anchors.fill: parent
        preventStealing: true
        function seekTo(x) {
            if (bar.player)
                bar.player.scrub(Math.round(Math.max(0, Math.min(1, x / width)) * bar.total))
        }
        onPressed: (event) => { bar.scrubbed(); seekTo(event.x) }
        onPositionChanged: (event) => seekTo(event.x)
    }
}
