import QtQuick
import A1Edit

// The Labels track (Audacity's): the sequence markers as labels in a row
// under the tracks, a range marker as a labeled span. Drag in an empty
// part for a new label over that span (a click for a point label); drag a
// label to move it, its right edge to change its length; double-click to
// rename; right-click to delete. Every change is one undo step, made on
// release. Only labels in view are made into items' content.
Rectangle {
    id: track
    objectName: "labelsTrack"
    height: 28
    color: Style.panel
    property real ppf: 4
    property real viewLeft: 0
    property real headerWidth: 120
    readonly property real laneWidth: width - headerWidth
    KeyedListModel { id: labelModel; keyProperty: "id"; values: track.visible ? timeline.markers : [] }

    function frameAt(x) { return Math.max(0, Math.round((x - headerWidth + viewLeft) / ppf)) }
    function nextName() {
        let n = timeline.markers.length + 1
        const names = new Set(timeline.markers.map(m => m.name))
        while (names.has(qsTr("Label %1").arg(n)))
            ++n
        return qsTr("Label %1").arg(n)
    }

    Rectangle {
        width: track.headerWidth
        height: parent.height
        color: Style.panelAlt
        border.color: Style.border
        Text {
            x: 8
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Labels")
            color: Style.text
            font.pixelSize: Style.small
        }
    }
    Item {
        id: lane
        x: track.headerWidth
        width: track.laneWidth
        height: parent.height
        clip: true
        // A new label: drag over the span, or click for a point.
        MouseArea {
            anchors.fill: parent
            property real from: -1
            onPressed: (event) => { from = event.x; ghost.x = event.x; ghost.width = 0; ghost.visible = true }
            onPositionChanged: (event) => {
                ghost.x = Math.min(from, event.x)
                ghost.width = Math.abs(event.x - from)
            }
            onReleased: (event) => {
                ghost.visible = false
                const a = track.frameAt(Math.min(from, event.x) + track.headerWidth), b = track.frameAt(Math.max(from, event.x) + track.headerWidth)
                timeline.addLabel(a, Math.abs(event.x - from) > 3 ? b - a : 0, track.nextName())
            }
        }
        Rectangle {
            id: ghost
            visible: false
            y: 3
            height: parent.height - 6
            color: Qt.rgba(1, 1, 1, 0.15)
            border.color: Qt.rgba(1, 1, 1, 0.5)
        }
        Repeater {
            model: labelModel
            Rectangle {
                id: label
                required property var modelData
                objectName: "label_" + modelData.name
                property real dragDx: 0
                property real dragDw: 0
                readonly property real baseX: modelData.frame * track.ppf - track.viewLeft
                readonly property real baseW: Math.max(modelData.duration * track.ppf, 0)
                x: baseX + dragDx
                y: 3
                width: Math.max(8, baseW + dragDw)
                height: parent.height - 6
                // Hidden means inert: off-screen labels draw nothing.
                visible: x + width >= -20 && x <= lane.width + 20
                radius: 3
                color: Qt.rgba(markerColor.r, markerColor.g, markerColor.b, 0.32)
                border.color: markerColor
                readonly property color markerColor: Style.markerColor(modelData.color)
                Text {
                    x: 5
                    width: parent.width - 8
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !editor.visible
                    text: label.modelData.name || label.modelData.timecode
                    elide: Text.ElideRight
                    color: Style.text
                    font.pixelSize: Style.small
                }
                TextInput {
                    id: editor
                    visible: false
                    x: 5
                    width: Math.max(80, parent.width - 8)
                    anchors.verticalCenter: parent.verticalCenter
                    color: Style.strong
                    font.pixelSize: Style.small
                    selectByMouse: true
                    onAccepted: { visible = false; const m = label.modelData; timeline.editMarker(m.frame, m.frame, m.duration, text, m.comment, m.color) }
                    onActiveFocusChanged: if (!activeFocus) visible = false
                    Keys.onEscapePressed: visible = false
                }
                MouseArea {
                    anchors.fill: parent
                    anchors.rightMargin: 5
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    property real pressX: 0
                    onPressed: (event) => { pressX = mapToItem(lane, event.x, 0).x }
                    onPositionChanged: (event) => { if (pressed && pressedButtons & Qt.LeftButton) label.dragDx = Math.round((mapToItem(lane, event.x, 0).x - pressX) / track.ppf) * track.ppf }
                    onReleased: (event) => {
                        if (event.button === Qt.RightButton) {
                            timeline.removeMarker(label.modelData.frame)
                            return
                        }
                        const frames = Math.round(label.dragDx / track.ppf)
                        label.dragDx = 0
                        const m = label.modelData
                        if (frames !== 0 && timeline.markerIndexAt(Math.max(0, m.frame + frames)) < 0)
                            timeline.editMarker(m.frame, Math.max(0, m.frame + frames), m.duration, m.name, m.comment, m.color)
                    }
                    onDoubleClicked: { editor.text = label.modelData.name; editor.visible = true; editor.forceActiveFocus(); editor.selectAll() }
                }
                // The right edge: the label's length.
                MouseArea {
                    anchors.right: parent.right
                    width: 5
                    height: parent.height
                    cursorShape: Qt.SizeHorCursor
                    property real pressX: 0
                    onPressed: (event) => { pressX = mapToItem(lane, event.x, 0).x }
                    onPositionChanged: (event) => { if (pressed) label.dragDw = Math.max(-label.baseW, Math.round((mapToItem(lane, event.x, 0).x - pressX) / track.ppf) * track.ppf) }
                    onReleased: {
                        const frames = Math.round(label.dragDw / track.ppf)
                        label.dragDw = 0
                        const m = label.modelData
                        if (frames !== 0)
                            timeline.editMarker(m.frame, m.frame, Math.max(0, m.duration + frames), m.name, m.comment, m.color)
                    }
                }
            }
        }
    }
}
