import QtQuick

// The Program Monitor's zoom rectangle for the zoom block picked on a
// clip's zoom lane: the part of the frame the camera will show, drawn over
// the unzoomed picture. Drag inside it to move it, drag a corner to zoom
// further or less, or drag out a new rectangle anywhere else. A click
// outside, or Escape, ends the edit.
Item {
    id: overlay
    required property Item picture
    readonly property rect frame: picture.frameRect
    readonly property var editing: screenTools.editing
    readonly property int clipId: editing.clipId || 0
    readonly property var block: {
        screenTools.revision
        if (!clipId)
            return null
        const list = screenTools.zoomBlocks(clipId)
        return list.find(b => b.index === editing.index) || null
    }
    // Where the clip's picture is (after its canvas), refreshed with edits.
    readonly property var pictureRect: { screenTools.revision; return clipId && block ? screenTools.pictureRect(clipId, Math.round(Math.max(block.start, Math.min(block.start + block.length - 1, program.position)))) : null }
    visible: block !== null && pictureRect !== null && pictureRect.w > 0

    // While a corner or the box is dragged, the rectangle follows the
    // pointer at once; the edit lands behind it.
    property var live: null
    readonly property var shown: live || (block ? { x: block.x, y: block.y, scale: block.scale } : { x: 0.5, y: 0.5, scale: 2 })

    // The view rectangle in frame fractions, as screenfx::camera() clamps it.
    function viewRect(v) {
        if (!pictureRect)
            return Qt.rect(0, 0, 1, 1)
        const spot = block && block.spotlight
        const w = spot ? pictureRect.w / v.scale : 1 / v.scale
        const h = spot ? pictureRect.h / v.scale : 1 / v.scale
        let cx = pictureRect.x + v.x * pictureRect.w, cy = pictureRect.y + v.y * pictureRect.h
        if (!spot) {
            cx = Math.max(w / 2, Math.min(1 - w / 2, cx))
            cy = Math.max(h / 2, Math.min(1 - h / 2, cy))
        }
        return Qt.rect(cx - w / 2, cy - h / 2, w, h)
    }
    readonly property rect viewArea: viewRect(shown)
    readonly property rect box: Qt.rect(frame.x + viewArea.x * frame.width, frame.y + viewArea.y * frame.height, viewArea.width * frame.width, viewArea.height * frame.height)

    // Frame fractions of a point in this item, and the block values for a
    // view centered there at `scale`.
    function toFrame(px, py) { return { x: (px - frame.x) / frame.width, y: (py - frame.y) / frame.height } }
    function valuesFor(cx, cy, scale) {
        return { x: Math.max(0, Math.min(1, (cx - pictureRect.x) / pictureRect.w)),
                 y: Math.max(0, Math.min(1, (cy - pictureRect.y) / pictureRect.h)),
                 scale: Math.max(1, Math.min(10, scale)) }
    }
    function commit(values, merge) {
        live = values
        screenTools.setZoomBlock(clipId, editing.index, values, merge)
    }
    function stop() { screenTools.editing = { clipId: 0, index: -1 } }

    Keys.onEscapePressed: stop()

    // The rest of the frame, dimmed, so the view reads as what will show.
    Repeater {
        model: [
            Qt.rect(overlay.frame.x, overlay.frame.y, overlay.frame.width, overlay.box.y - overlay.frame.y),
            Qt.rect(overlay.frame.x, overlay.box.y + overlay.box.height, overlay.frame.width, overlay.frame.y + overlay.frame.height - overlay.box.y - overlay.box.height),
            Qt.rect(overlay.frame.x, overlay.box.y, overlay.box.x - overlay.frame.x, overlay.box.height),
            Qt.rect(overlay.box.x + overlay.box.width, overlay.box.y, overlay.frame.x + overlay.frame.width - overlay.box.x - overlay.box.width, overlay.box.height)
        ]
        Rectangle {
            required property rect modelData
            x: modelData.x; y: modelData.y
            width: Math.max(0, modelData.width); height: Math.max(0, modelData.height)
            color: Qt.rgba(0, 0, 0, 0.45)
        }
    }

    // Anywhere outside the box: drag out a new view, or click to finish.
    MouseArea {
        id: rubber
        anchors.fill: parent
        cursorShape: Qt.CrossCursor
        property point from
        property bool dragging
        onPressed: (event) => {
            overlay.forceActiveFocus()
            from = Qt.point(event.x, event.y)
            dragging = false
        }
        onPositionChanged: (event) => {
            const dx = event.x - from.x, dy = event.y - from.y
            if (!dragging && Math.hypot(dx, dy) < 6)
                return
            if (!dragging) {
                dragging = true
                timeline.beginGesture()
            }
            // Square in frame fractions, as the camera's view is.
            const a = overlay.toFrame(from.x, from.y), b = overlay.toFrame(event.x, event.y)
            const size = Math.max(0.05, Math.max(Math.abs(b.x - a.x), Math.abs(b.y - a.y)))
            const cx = a.x + Math.sign(b.x - a.x || 1) * size / 2, cy = a.y + Math.sign(b.y - a.y || 1) * size / 2
            const spot = overlay.block.spotlight
            const scale = spot ? Math.min(overlay.pictureRect.w, overlay.pictureRect.h) / size : 1 / size
            overlay.commit(overlay.valuesFor(cx, cy, scale), true)
        }
        onReleased: {
            if (dragging)
                timeline.endGesture()
            else
                overlay.stop()
            dragging = false
            overlay.live = null
        }
    }

    Rectangle {
        id: frameBox
        x: overlay.box.x; y: overlay.box.y
        width: overlay.box.width; height: overlay.box.height
        color: "transparent"
        border.color: overlay.block && overlay.block.spotlight ? "#f0c74f" : "#a98bf5"
        border.width: 2

        Rectangle {
            anchors { left: parent.left; top: parent.top; margins: 4 }
            width: label.implicitWidth + 10
            height: label.implicitHeight + 4
            radius: 2
            color: Qt.rgba(0, 0, 0, 0.7)
            Text {
                id: label
                anchors.centerIn: parent
                text: (overlay.block && overlay.block.spotlight ? qsTr("Spotlight") + " " : qsTr("Zoom") + " ")
                      + (Math.round(overlay.shown.scale * 100) / 100) + "×"
                color: "white"
                font.family: Style.font
                font.pixelSize: Style.small
                renderType: Text.NativeRendering
            }
        }

        // Drag inside to move the view.
        MouseArea {
            anchors.fill: parent
            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.SizeAllCursor
            preventStealing: true
            property point from
            property var start
            property bool dragged
            onPressed: (event) => {
                overlay.forceActiveFocus()
                from = mapToItem(overlay, event.x, event.y)
                start = { x: overlay.viewArea.x + overlay.viewArea.width / 2, y: overlay.viewArea.y + overlay.viewArea.height / 2 }
                dragged = false
            }
            onPositionChanged: (event) => {
                const p = mapToItem(overlay, event.x, event.y)
                if (!dragged && Math.hypot(p.x - from.x, p.y - from.y) < 3)
                    return
                if (!dragged) {
                    dragged = true
                    timeline.beginGesture()
                }
                const cx = start.x + (p.x - from.x) / overlay.frame.width, cy = start.y + (p.y - from.y) / overlay.frame.height
                overlay.commit(overlay.valuesFor(cx, cy, overlay.shown.scale), true)
            }
            onReleased: { if (dragged) timeline.endGesture(); dragged = false; overlay.live = null }
            onCanceled: { if (dragged) timeline.endGesture(); dragged = false; overlay.live = null }
        }

        // Corners: zoom about the view's center.
        Repeater {
            model: 4
            Rectangle {
                required property int index
                readonly property bool atRight: index === 1 || index === 2
                readonly property bool atBottom: index >= 2
                x: (atRight ? frameBox.width : 0) - 4
                y: (atBottom ? frameBox.height : 0) - 4
                width: 8; height: 8
                color: "white"
                border.color: "black"
                MouseArea {
                    anchors { fill: parent; margins: -4 }
                    cursorShape: (parent.atRight !== parent.atBottom) ? Qt.SizeBDiagCursor : Qt.SizeFDiagCursor
                    preventStealing: true
                    property var center
                    property bool dragged
                    onPressed: {
                        overlay.forceActiveFocus()
                        center = { x: overlay.viewArea.x + overlay.viewArea.width / 2, y: overlay.viewArea.y + overlay.viewArea.height / 2 }
                        dragged = false
                    }
                    onPositionChanged: (event) => {
                        if (!dragged) {
                            dragged = true
                            timeline.beginGesture()
                        }
                        const p = mapToItem(overlay, event.x, event.y)
                        const f = overlay.toFrame(p.x, p.y)
                        const half = Math.max(0.025, Math.max(Math.abs(f.x - center.x), Math.abs(f.y - center.y)))
                        const spot = overlay.block.spotlight
                        const scale = spot ? Math.min(overlay.pictureRect.w, overlay.pictureRect.h) / (2 * half) : 1 / (2 * half)
                        overlay.commit(overlay.valuesFor(center.x, center.y, scale), true)
                    }
                    onReleased: { if (dragged) timeline.endGesture(); dragged = false; overlay.live = null }
                    onCanceled: { if (dragged) timeline.endGesture(); dragged = false; overlay.live = null }
                }
            }
        }
    }
}
