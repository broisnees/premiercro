import QtQuick
import A1Edit

// Timecode ruler: ticks, In/Out range, markers, and the playhead handle.
// Dragging in it scrubs.
Item {
    id: ruler
    property bool scrubShift: false
    property real ppf: 4
    property real offset: 0
    property real fps: 30
    property real inPoint: -1
    property real outPoint: -1
    property var markers: []
    property var notes: [] // review notes
    property real position: 0
    property real duration: 0
    // The In/Out bar while its ends or middle are dragged; -1 otherwise.
    property real dragIn: -1
    property real dragOut: -1
    readonly property real shownIn: dragIn >= 0 ? dragIn : inPoint
    readonly property real shownOut: dragOut >= 0 ? dragOut : outPoint
    signal scrub(real frame)
    signal rangeMoved(real inFrame, real outFrame)

    clip: true

    Rectangle { anchors.fill: parent; color: Style.panelAlt }

    // Ticks are scene-graph items, so scrolling moves them without
    // repainting anything.
    readonly property int nominal: Math.max(1, Math.round(fps))
    readonly property real major: {
        const units = [1, 2, 5, 10].filter(u => u < nominal)
        for (const s of [1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600])
            units.push(s * nominal)
        for (const u of units)
            if (u * ppf >= 110)
                return u
        return units[units.length - 1]
    }
    readonly property int parts: major === 1 ? 1 : major === 2 ? 2 : (major % 5 === 0 ? 5 : 4)
    readonly property real minor: major / parts
    readonly property real firstTick: Math.floor(offset / ppf / major) * major
    // Ticks are at least 22 px apart (a major tick spans 110 px or more, in
    // at most five parts), so a count from the width alone covers it at any
    // zoom. A count that followed the zoom made the Repeater rebuild every
    // tick and label on each zoom step; the spare ticks wait past the edge.
    readonly property int tickCount: Math.max(Math.ceil(width / 22) + 6, Math.ceil(width / (minor * ppf)) + parts + 1)

    Repeater {
        model: ruler.tickCount
        Rectangle {
            required property int index
            readonly property real frame: ruler.firstTick + index * ruler.minor
            readonly property bool isMajor: index % ruler.parts === 0
            visible: x <= ruler.width
            x: Math.round(frame * ruler.ppf - ruler.offset)
            y: ruler.height - height - 3
            width: 1
            height: isMajor ? 10 : 4
            color: "#5a5a5a"
            Text {
                // Sequence menu > Time Ruler Numbers hides them.
                visible: parent.isMajor && parent.visible && prefs.timelineRulerNumbers !== false
                x: 4
                y: -12
                text: !visible ? "" : timeline.audioUnits ? timeline.audioTimecode(parent.frame) : timeline.timecode(Math.round(parent.frame))
                color: Style.textDim
                font.pixelSize: 10
                font.features: { "tnum": 1 }
            }
        }
    }

    Rectangle {
        visible: ruler.shownIn >= 0 || ruler.shownOut >= 0
        x: Math.max(0, ruler.shownIn) * ruler.ppf - ruler.offset
        width: Math.max(2, (ruler.shownOut >= 0 ? ruler.shownOut : ruler.duration) * ruler.ppf - ruler.offset - x)
        anchors.bottom: parent.bottom
        height: 5
        color: Qt.alpha(Style.accent, ruler.dragIn >= 0 ? 0.75 : 0.5)
    }
    // The render bar, as Premiere's: green where a render preview plays,
    // yellow where effects run live, red where frames may drop until the
    // stretch is rendered (Enter renders In to Out).
    // Keyed on the count: an edit hands over a new list, and a Repeater on
    // the list itself rebuilt every segment (each with its tip and menu) on
    // every edit. Now segments stay and only follow their entry.
    readonly property var renderBar: previews.renderBar
    property var barPick: ({ from: 0, to: 0, state: "" })
    Repeater {
        model: ruler.renderBar.length
        Rectangle {
            id: segment
            required property int index
            readonly property var entry: ruler.renderBar[index] || ({ from: 0, to: 0, state: "" })
            x: entry.from * ruler.ppf - ruler.offset
            anchors.bottom: parent.bottom
            width: Math.max(1, (entry.to - entry.from) * ruler.ppf)
            height: 3
            color: entry.state === "rendered" ? "#3fbf5f" : entry.state === "heavy" ? "#d9443b" : "#e6d24a"
            z: 4
            // Over the bar: double-click renders this stretch; right-click
            // for render and delete.
            MouseArea {
                id: barMouse
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                height: 7
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: (event) => {
                    if (event.button === Qt.RightButton) {
                        ruler.barPick = segment.entry
                        barMenu.popup()
                    } else {
                        event.accepted = false
                    }
                }
                onDoubleClicked: if (segment.entry.state !== "rendered") previews.render(segment.entry.from, segment.entry.to)
                // The tip is made while the pointer is over the segment.
                Loader {
                    active: barMouse.containsMouse
                    sourceComponent: PTip {
                        visible: true
                        text: segment.entry.state === "rendered" ? qsTr("Rendered preview: plays from the render file")
                            : segment.entry.state === "heavy" ? qsTr("Needs rendering for smooth playback; double-click to render")
                            : qsTr("Plays in real time; double-click to render anyway")
                    }
                }
            }
        }
    }
    // One menu for every segment, about the one right-clicked.
    PMenu {
        id: barMenu
        PMenuItem { enabled: ruler.barPick.state !== "rendered" && !previews.busy; text: qsTr("Render This Section"); onTriggered: previews.render(ruler.barPick.from, ruler.barPick.to) }
        PMenuItem { enabled: ruler.barPick.state === "rendered"; text: qsTr("Delete Render Files Here"); onTriggered: previews.deleteRange(ruler.barPick.from, ruler.barPick.to) }
        PMenuSeparator {}
        PMenuItem { command: "sequence.renderInOut" }
        PMenuItem { command: "sequence.deleteRenderFiles" }
    }
    Rectangle {
        visible: previews.busy
        x: -ruler.offset
        anchors.bottom: parent.bottom
        width: Math.max(0, ruler.duration * ruler.ppf) * previews.progress
        height: 1
        color: "white"
        opacity: 0.6
    }
    Item {
        z: 3
        x: ruler.position * ruler.ppf - ruler.offset
        height: parent.height
        Rectangle {
            x: -6
            y: parent.height - 16
            width: 12
            height: 8
            radius: 2
            color: Style.accent
        }
        Rectangle {
            x: -4.2
            y: parent.height - 12
            width: 8.5
            height: 8.5
            rotation: 45
            color: Style.accent
        }
        Rectangle { x: 0; width: 1; height: parent.height; color: Style.accent }
    }
    MouseArea {
        anchors.fill: parent
        preventStealing: true
        function scrubTo(x) { ruler.scrub(Math.max(0, Math.round((x + ruler.offset) / ruler.ppf))) }
        // Shift while dragging the playhead snaps it to edits and markers.
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onPressed: (event) => {
            Ui.activePanel = "timeline"
            Ui.activeMonitor = "program"
            // Right-click: Premiere's ruler menu (marks, markers).
            if (event.button === Qt.RightButton) {
                ruler.menuMarker = -1
                rulerMenu.popup()
                return
            }
            ruler.scrubShift = (event.modifiers & Qt.ShiftModifier) !== 0
            scrubTo(event.x)
        }
        onPositionChanged: (event) => { if (pressed && (pressedButtons & Qt.LeftButton)) { ruler.scrubShift = (event.modifiers & Qt.ShiftModifier) !== 0; scrubTo(event.x) } }
    }
    // One menu for the ruler and every marker on it: `menuMarker` is the
    // marker right-clicked, -1 for the bare ruler.
    property real menuMarker: -1
    PMenu {
        id: rulerMenu
        objectName: "rulerMenu"
        PMenuItem { visible: ruler.menuMarker >= 0; height: visible ? implicitHeight : 0; text: qsTr("Edit Marker…"); onTriggered: Ui.editMarker(ruler.menuMarker) }
        PMenuItem { visible: ruler.menuMarker >= 0; height: visible ? implicitHeight : 0; text: qsTr("Go to Marker"); onTriggered: ruler.scrub(ruler.menuMarker) }
        PMenuItem { visible: ruler.menuMarker >= 0; height: visible ? implicitHeight : 0; text: qsTr("Clear Selected Marker"); onTriggered: timeline.removeMarker(ruler.menuMarker) }
        PMenuSeparator { visible: ruler.menuMarker >= 0; height: visible ? implicitHeight : 0 }
        PMenuItem { command: "markers.in" }
        PMenuItem { command: "markers.out" }
        PMenuItem { command: "markers.clip" }
        PMenuItem { command: "markers.selection" }
        PMenuSeparator {}
        PMenuItem { command: "markers.goIn" }
        PMenuItem { command: "markers.goOut" }
        PMenuSeparator {}
        PMenuItem { command: "markers.clearIn" }
        PMenuItem { command: "markers.clearOut" }
        PMenuItem { command: "markers.clearInOut" }
        PMenuSeparator {}
        PMenuItem { command: "markers.add" }
        PMenuItem { command: "markers.next" }
        PMenuItem { command: "markers.previous" }
        PMenuItem { command: "markers.clearAll" }
        PMenuSeparator {}
        PMenuItem { command: "markers.ripple"; checkable: true; checked: !!prefs.markersRipple }
        PMenuItem { command: "markers.copyPaste"; checkable: true; checked: typeof ops !== "undefined" && ops.markerOptions().copyPaste === true }
    }
    // The In/Out bar: drag an end to move In or Out, the middle to move the
    // whole range; a click without a drag scrubs as anywhere on the ruler.
    MouseArea {
        id: rangeMouse
        objectName: "inOutBar"
        visible: ruler.inPoint >= 0 || ruler.outPoint >= 0
        readonly property real barLeft: Math.max(0, ruler.inPoint) * ruler.ppf - ruler.offset
        readonly property real barRight: (ruler.outPoint >= 0 ? ruler.outPoint : ruler.duration) * ruler.ppf - ruler.offset
        x: barLeft - 4
        width: Math.max(8, barRight - barLeft + 8)
        anchors.bottom: parent.bottom
        height: 8
        z: 1
        hoverEnabled: true
        preventStealing: true
        property string mode: ""
        property real pressX: 0
        property real startIn: 0
        property real startOut: 0
        property bool moved: false
        function modeAt(x) { return x < 7 ? "in" : x > width - 7 ? "out" : "move" }
        cursorShape: (pressed ? mode : modeAt(mouseX)) === "move" ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : Qt.SizeHorCursor
        onPressed: (event) => {
            Ui.activePanel = "timeline"
            mode = modeAt(event.x)
            pressX = mapToItem(ruler, event.x, 0).x
            startIn = Math.max(0, ruler.inPoint)
            startOut = ruler.outPoint >= 0 ? ruler.outPoint : ruler.duration
            moved = false
        }
        onPositionChanged: (event) => {
            if (!pressed)
                return
            const d = Math.round((mapToItem(ruler, event.x, 0).x - pressX) / ruler.ppf)
            if (d !== 0)
                moved = true
            if (!moved)
                return
            if (mode === "in") {
                ruler.dragIn = Math.max(0, Math.min(startOut - 1, startIn + d))
                ruler.dragOut = startOut
            } else if (mode === "out") {
                ruler.dragIn = startIn
                ruler.dragOut = Math.max(startIn + 1, startOut + d)
            } else {
                const by = Math.max(-startIn, d)
                ruler.dragIn = startIn + by
                ruler.dragOut = startOut + by
            }
        }
        onReleased: (event) => {
            if (moved && ruler.dragIn >= 0)
                ruler.rangeMoved(ruler.dragIn, ruler.dragOut)
            else
                ruler.scrub(Math.max(0, Math.round((mapToItem(ruler, event.x, 0).x + ruler.offset) / ruler.ppf)))
            ruler.dragIn = ruler.dragOut = -1
            moved = false
        }
    }
    // Markers: a colored tag per marker, a band for its duration and its
    // name beside it when there's room. Click jumps to it, drag moves it,
    // double-click opens the Marker dialog, right-click offers the rest.
    // Keyed on the marker's id: adding or moving one marker builds or
    // updates that tag only, not every tag with its menu, and a moved
    // marker keeps its tag.
    KeyedListModel { id: markerModel; keyProperty: "id"; values: ruler.markers }
    Repeater {
        model: markerModel
        Item {
            id: tag
            objectName: "markerTag"
            required property var modelData
            required property int index
            readonly property var next: ruler.markers[index + 1]
            property real dragFrames: 0
            // Alt-drag: the marker's new duration while dragging (-1: none).
            property real dragDuration: -1
            readonly property real shownDuration: dragDuration >= 0 ? dragDuration : modelData.duration
            readonly property real frame: modelData.frame + dragFrames
            readonly property color tint: Style.markerColor(modelData.color)
            z: 2
            x: Math.round(frame * ruler.ppf - ruler.offset)
            y: ruler.height - 15
            height: 12
            Rectangle {
                visible: tag.shownDuration > 0
                x: 0
                y: 2
                width: Math.max(2, tag.shownDuration * ruler.ppf)
                height: 6
                color: Qt.alpha(tag.tint, 0.45)
            }
            Rectangle { x: -4.5; width: 9; height: 7; color: tag.tint }
            Rectangle { x: -3.2; y: 3.6; width: 6.4; height: 6.4; rotation: 45; color: tag.tint }
            Text {
                readonly property real room: (tag.next ? tag.next.frame * ruler.ppf - ruler.offset : ruler.width) - tag.x - 10
                visible: tag.modelData.name.length > 0 && room > 24
                x: 7
                y: -1
                width: room
                elide: Text.ElideRight
                text: tag.modelData.name
                color: Style.text
                style: Text.Outline
                styleColor: "#000000"
                font.pixelSize: 9
                renderType: Text.NativeRendering
            }
            MouseArea {
                id: grip
                x: -6
                width: 12
                height: 12
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                preventStealing: true
                cursorShape: pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
                property real pressX
                property bool moved: false
                property bool lengthen: false
                onPressed: (event) => {
                    pressX = mapToItem(ruler, event.x, 0).x
                    moved = false
                    // Alt-drag gives the marker a duration, as in Premiere.
                    lengthen = (event.modifiers & Qt.AltModifier) !== 0
                    Ui.activePanel = "timeline"
                    if (event.button === Qt.RightButton) {
                        ruler.menuMarker = tag.modelData.frame
                        rulerMenu.popup()
                    }
                }
                onPositionChanged: (event) => {
                    if (!pressed || pressedButtons !== Qt.LeftButton)
                        return
                    const dx = mapToItem(ruler, event.x, 0).x - pressX
                    if (!moved && Math.abs(dx) < 3)
                        return
                    moved = true
                    if (lengthen) {
                        tag.dragDuration = Math.max(0, Math.round(dx / ruler.ppf))
                        return
                    }
                    let to = Math.max(0, Math.round(tag.modelData.frame + dx / ruler.ppf))
                    if (Ui.snapping)
                        to = timeline.snap(to, Math.max(1, Math.round(6 / ruler.ppf)), [], -1)
                    tag.dragFrames = to - tag.modelData.frame
                }
                onReleased: (event) => {
                    if (event.button !== Qt.LeftButton)
                        return
                    const m = tag.modelData
                    if (moved && lengthen && tag.dragDuration >= 0)
                        timeline.editMarker(m.frame, m.frame, tag.dragDuration, m.name, m.comment, m.color)
                    else if (moved && tag.dragFrames !== 0)
                        timeline.editMarker(m.frame, m.frame + tag.dragFrames, m.duration, m.name, m.comment, m.color)
                    else if (!moved)
                        ruler.scrub(m.frame)
                    tag.dragFrames = 0
                    tag.dragDuration = -1
                }
                onDoubleClicked: Ui.editMarker(tag.modelData.frame)
                Loader {
                    active: grip.containsMouse
                    sourceComponent: PTip {
                    visible: grip.containsMouse && !grip.pressed
                    text: (tag.modelData.name || qsTr("Marker")) + "  " + timeline.timecode(tag.modelData.frame)
                          + (tag.modelData.comment ? "\n" + tag.modelData.comment : "")
                    }
                }
            }
        }
    }
    ReviewNoteMarks {
        anchors.fill: parent
        notes: ruler.notes
        xOf: (frame) => frame * ruler.ppf - ruler.offset
    }
}
