import QtQuick

// The zoom lane along the bottom of a clip with Smart Zoom: one block per
// zoom, moved by dragging, trimmed at its edges, split and deleted from its
// menu, and cycled through 1.5x, 2x and 3x by a double-click. A click picks
// the block for the Program Monitor's zoom rectangle. Every drag is one undo
// step.
Item {
    id: lane
    objectName: "zoomLane"
    property Item host
    property Item panel // the TimelinePanel; typed as it, the panel and this file load each other in a cycle
    readonly property int clipId: host ? host.clipId : 0
    readonly property var blocks: { screenTools.revision; return clipId ? screenTools.zoomBlocks(clipId) : [] }
    readonly property real ppf: panel ? panel.ppf : 1
    // The clip's first frame on screen, so blocks line up while it is dragged.
    readonly property real origin: host ? host.shownStart : 0
    readonly property bool picked: screenTools.editing.clipId === clipId

    height: Math.max(9, Math.min(15, host ? host.height * 0.3 : 12))

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, 0.28)
    }

    // Double-click an empty stretch: a zoom there.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton
        onDoubleClicked: (event) => {
            const frame = Math.round(lane.origin + event.x / lane.ppf)
            const index = screenTools.addZoom(lane.clipId, frame)
            if (index >= 0)
                screenTools.editing = { clipId: lane.clipId, index: index }
        }
    }

    // A count, not the list, so a drag's own edits refresh the blocks
    // without rebuilding the one being dragged.
    Repeater {
        model: lane.blocks.length
        Rectangle {
            id: block
            objectName: "zoomBlock"
            required property int index
            readonly property var modelData: lane.blocks[index] || ({ index: -1, start: 0, length: 0, scale: 1 })
            // Where the neighbors are, so a block never slides over one.
            function room() {
                const before = index > 0 ? lane.blocks[index - 1] : null
                const after = index + 1 < lane.blocks.length ? lane.blocks[index + 1] : null
                return { lo: before ? before.start + before.length : lane.host.start,
                         hi: after ? after.start : lane.host.start + lane.host.length }
            }
            readonly property bool selected: lane.picked && screenTools.editing.index === modelData.index
            // While dragged, the block follows the pointer before the edit lands.
            property real liveStart: modelData.start
            property real liveLength: modelData.length
            x: (liveStart - lane.origin) * lane.ppf
            width: Math.max(4, liveLength * lane.ppf)
            height: lane.height
            radius: 2
            color: modelData.spotlight ? (selected ? "#f0c74f" : "#c99a2a") : (selected ? "#a98bf5" : "#7d62d0")
            border.width: selected ? 1 : 0
            border.color: "white"
            opacity: host && host.clipEnabled ? 1 : 0.5

            Text {
                anchors.centerIn: parent
                visible: parent.width > 22 && lane.height >= 10
                text: (block.modelData.spotlight ? "◎ " : block.modelData.follow ? "↗ " : "") + (Math.round(block.modelData.scale * 10) / 10) + "×"
                color: "white"
                font.family: Style.font
                font.pixelSize: Math.max(8, Math.min(Style.small, lane.height - 3))
                renderType: Text.NativeRendering
            }

            // The body moves the block.
            MouseArea {
                anchors { fill: parent; leftMargin: 4; rightMargin: 4 }
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                preventStealing: true
                property real pressX
                property bool dragged
                property var from: ({})
                property var bounds: ({})
                onPressed: (event) => {
                    screenTools.editing = { clipId: lane.clipId, index: block.modelData.index }
                    from = block.modelData
                    bounds = block.room()
                    if (event.button === Qt.RightButton) {
                        menu.index = block.modelData.index
                        menu.block = block.modelData
                        menu.popup()
                        return
                    }
                    pressX = mapToItem(lane, event.x, 0).x
                    dragged = false
                }
                onPositionChanged: (event) => {
                    if (!pressed || !(pressedButtons & Qt.LeftButton))
                        return
                    const dx = mapToItem(lane, event.x, 0).x - pressX
                    if (!dragged && Math.abs(dx) < 3)
                        return
                    if (!dragged) {
                        dragged = true
                        timeline.beginGesture()
                    }
                    block.liveStart = Math.max(bounds.lo, Math.min(bounds.hi - from.length, Math.round(from.start + dx / lane.ppf)))
                    screenTools.setZoomBlock(lane.clipId, from.index, { start: block.liveStart }, true)
                    if (lane.panel)
                        lane.panel.showHint(timeline.timecode(block.liveStart), lane, mapToItem(lane, event.x, 0).x, 0)
                }
                onReleased: finish()
                onCanceled: finish()
                function finish() {
                    if (dragged)
                        timeline.endGesture()
                    dragged = false
                    block.liveStart = Qt.binding(() => block.modelData.start)
                    if (lane.panel)
                        lane.panel.hint = ""
                }
                onDoubleClicked: (event) => {
                    if (event.button === Qt.LeftButton)
                        screenTools.cycleZoom(lane.clipId, block.modelData.index)
                }
            }

            // Edges trim.
            Repeater {
                model: 2
                MouseArea {
                    required property int index
                    readonly property bool head: index === 0
                    width: 5
                    height: parent.height
                    x: head ? -1 : parent.width - 4
                    cursorShape: Qt.SizeHorCursor
                    preventStealing: true
                    property real pressX
                    property bool dragged
                    property var from: ({})
                    property var bounds: ({})
                    onPressed: (event) => {
                        screenTools.editing = { clipId: lane.clipId, index: block.modelData.index }
                        from = block.modelData
                        bounds = block.room()
                        pressX = mapToItem(lane, event.x, 0).x
                        dragged = false
                    }
                    onPositionChanged: (event) => {
                        if (!pressed)
                            return
                        const dx = Math.round((mapToItem(lane, event.x, 0).x - pressX) / lane.ppf)
                        if (!dragged && dx === 0)
                            return
                        if (!dragged) {
                            dragged = true
                            timeline.beginGesture()
                        }
                        const m = from
                        if (head) {
                            const start = Math.max(bounds.lo, Math.min(m.start + m.length - 2, m.start + dx))
                            block.liveStart = start
                            block.liveLength = m.start + m.length - start
                        } else {
                            block.liveLength = Math.max(2, Math.min(bounds.hi - m.start, m.length + dx))
                        }
                        screenTools.setZoomBlock(lane.clipId, m.index, { start: block.liveStart, length: block.liveLength }, true)
                        if (lane.panel)
                            lane.panel.showHint(qsTr("Duration %1").arg(timeline.timecode(block.liveLength)), lane, mapToItem(lane, event.x, 0).x, 0)
                    }
                    onReleased: finish()
                    onCanceled: finish()
                    function finish() {
                        if (dragged)
                            timeline.endGesture()
                        dragged = false
                        block.liveStart = Qt.binding(() => block.modelData.start)
                        block.liveLength = Qt.binding(() => block.modelData.length)
                        if (lane.panel)
                            lane.panel.hint = ""
                    }
                }
            }
        }
    }

    PMenu {
        id: menu
        property int index: -1
        property var block: ({})
        PMenuItem { text: qsTr("Zoom 1.5×"); checkable: true; checked: menu.block.scale === 1.5; onTriggered: screenTools.setZoomBlock(lane.clipId, menu.index, { scale: 1.5 }) }
        PMenuItem { text: qsTr("Zoom 2×"); checkable: true; checked: menu.block.scale === 2; onTriggered: screenTools.setZoomBlock(lane.clipId, menu.index, { scale: 2 }) }
        PMenuItem { text: qsTr("Zoom 3×"); checkable: true; checked: menu.block.scale === 3; onTriggered: screenTools.setZoomBlock(lane.clipId, menu.index, { scale: 3 }) }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Follow Cursor")
            checkable: true
            checked: menu.block.follow === true
            enabled: screenTools.hasSidecar(lane.clipId)
            onTriggered: screenTools.setZoomBlock(lane.clipId, menu.index, { follow: !menu.block.follow })
        }
        PMenuItem {
            text: qsTr("Spotlight")
            checkable: true
            checked: menu.block.spotlight === true
            onTriggered: screenTools.setZoomBlock(lane.clipId, menu.index, { spotlight: !menu.block.spotlight })
        }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Split at Playhead")
            onTriggered: screenTools.splitZoom(lane.clipId, menu.index, Math.round(program.position))
        }
        PMenuItem {
            text: qsTr("Delete Zoom")
            onTriggered: { screenTools.removeZoom(lane.clipId, menu.index); screenTools.editing = { clipId: 0, index: -1 } }
        }
        PMenuSeparator {}
        PMenuItem { command: "screen.autoZoomClicks" }
        PMenuItem { command: "screen.autoZoomMotion" }
    }
}
