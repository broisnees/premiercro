import QtQuick
import Premiercro

// One clipItem on the timeline. Drags only preview here (through the panel's
// drag state); the edit happens once, on release, in C++.
Item {
    id: clipItem
    required property int index
    required property int clipId
    required property string name
    required property string path
    required property int track
    required property int row
    required property real start
    required property real length
    required property real inPoint
    required property bool isVideo
    required property int link
    required property bool selected
    required property string kind
    required property real volume
    required property real transIn
    required property real transOut
    required property string transInType
    required property string transOutType
    required property real sourceUs
    required property real inUs
    required property bool hasPrev
    required property bool hasNext
    required property real speed
    required property bool reverse
    required property int label
    required property bool clipEnabled
    required property int effectCount
    required property bool keyframed
    required property var band
    property Item panel

    readonly property var trackInfo: panel.tracks[row] || ({})
    readonly property bool inGroup: panel.dragIds.indexOf(clipId) >= 0
    readonly property bool moving: inGroup && panel.dragMode === "move"
    readonly property bool trimming: (panel.dragMode === "trim" || panel.dragMode === "ripple" || panel.dragMode === "roll" || panel.dragMode === "stretch")
                                     && (panel.trimId === clipId
                                         || (panel.trimLink !== 0 && link === panel.trimLink && timeline.linkedSelection))
    readonly property real delta: panel.dragFrames
    readonly property real shownStart: start + (moving || (inGroup && panel.dragMode === "slide") ? delta : 0)
                                       + (trimming && panel.trimHead && panel.dragMode !== "ripple" ? delta : 0)
    readonly property real shownLength: length + (trimming ? (panel.trimHead ? -delta : delta) : 0)
    readonly property int shownRow: {
        if (!moving || isVideo !== panel.dragVideo)
            return row
        const target = row + panel.dragRows
        return isVideo ? Math.max(0, Math.min(panel.videoRows - 1, target))
                       : Math.max(panel.videoRows, Math.min(panel.tracks.length - 1, target))
    }
    readonly property real sourceFrames: sourceUs < 0 ? 1e12 : Math.floor(sourceUs * timeline.fps / 1e6 + 1e-6)
    readonly property real usPerFrame: 1e6 / timeline.fps
    readonly property bool modified: effectCount > 0 || keyframed
    readonly property color baseColor: Style.labelColor(label, kind === "title" ? Style.titleClip
                                                               : kind === "sequence" ? Style.sequenceClip
                                                               : isVideo ? Style.videoClip : Style.audioClip)
    readonly property bool trackOff: isVideo ? trackInfo.hidden === true : trackInfo.muted === true

    x: shownStart * panel.ppf
    y: panel.rowY(shownRow) + 1
    width: Math.max(2, shownLength * panel.ppf)
    height: panel.heightOf(shownRow) - 2
    z: moving || trimming ? 20 : selected ? 2 : 1
    visible: x + width >= panel.viewLeft - 50 && x <= panel.viewRight + 50

    readonly property real visLeft: Math.max(0, panel.viewLeft - x)
    readonly property real visRight: Math.max(visLeft, Math.min(width, panel.viewRight - x))

    Rectangle {
        id: body
        anchors.fill: parent
        radius: Math.min(3, theme.radius)
        color: !clipItem.isVideo && clipItem.label < 0 && clipItem.kind === "media"
               ? (clipItem.selected ? Style.audioClipSelected : Style.audioClip)
               : (clipItem.selected ? Qt.lighter(clipItem.baseColor, 1.18) : clipItem.baseColor)
        opacity: clipItem.trackOff || !clipItem.clipEnabled ? 0.35 : (clipItem.moving ? 0.8 : 1)
        border.width: clipItem.selected ? 2 : 1
        border.color: clipItem.selected ? "white" : Qt.darker(color, 1.5)
        clip: true

        // Locked tracks show their clips hatched, as in Premiere.
        Canvas {
            anchors.fill: parent
            visible: clipItem.trackInfo.locked === true
            onVisibleChanged: requestPaint()
            onWidthChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.strokeStyle = "rgba(0,0,0,0.35)"
                ctx.lineWidth = 1.5
                for (let x = -height; x < width; x += 7) {
                    ctx.beginPath()
                    ctx.moveTo(x, height)
                    ctx.lineTo(x + height, 0)
                    ctx.stroke()
                }
            }
        }
        Image {
            visible: clipItem.isVideo && clipItem.kind === "media" && clipItem.width > 30 && clipItem.height > 34 && (typeof prefs === "undefined" || prefs.timelineThumbnails !== "none")
            x: clipItem.visLeft + 2
            y: 16
            height: parent.height - 18
            width: Math.min(height * 16 / 9, clipItem.visRight - clipItem.visLeft - 4)
            fillMode: Image.PreserveAspectCrop
            horizontalAlignment: Image.AlignLeft
            asynchronous: true
            sourceSize.height: 72
            source: clipItem.isVideo && clipItem.kind === "media" ? "image://thumb/" + Math.round(clipItem.inUs) + "/" + encodeURIComponent(clipItem.path) : ""
        }
        Rectangle {
            visible: !clipItem.isVideo && clipItem.kind === "media" && clipItem.label < 0 && (typeof prefs === "undefined" || prefs.timelineWaveforms)
            x: 1
            y: 14
            width: parent.width - 2
            height: parent.height - 15
            color: clipItem.selected ? Style.audioLaneSelected : Style.audioLane
        }
        Waveform {
            visible: !clipItem.isVideo && clipItem.kind === "media" && (typeof prefs === "undefined" || prefs.timelineWaveforms)
            x: clipItem.visLeft
            y: 14
            width: clipItem.visRight - clipItem.visLeft
            height: parent.height - 16
            path: clipItem.isVideo || clipItem.kind !== "media" ? "" : clipItem.path
            startUs: clipItem.inUs + clipItem.visLeft / panel.ppf * clipItem.usPerFrame * clipItem.speed
            endUs: clipItem.inUs + clipItem.visRight / panel.ppf * clipItem.usPerFrame * clipItem.speed
            gain: Math.pow(10, clipItem.volume / 20)
            color: clipItem.selected ? Style.waveformSelected : Style.waveform
        }
        Row {
            x: clipItem.visLeft + 5
            y: 1
            spacing: 4
            Rectangle {
                visible: clipItem.modified
                anchors.verticalCenter: parent.verticalCenter
                width: 14
                height: 11
                radius: 2
                color: clipItem.isVideo ? "#e3c249" : "#a687d8"
                border.color: clipItem.keyframed ? "white" : "transparent"
                Text { anchors.centerIn: parent; text: "fx"; font.pixelSize: 8; font.italic: true; font.bold: true; color: "#1c1c1c" }
            }
            Text {
                text: clipItem.name + (clipItem.kind === "media" ? (clipItem.isVideo ? " [V]" : "") : "")
                      + (Math.abs(clipItem.speed - 1) > 1e-6 || clipItem.reverse
                         ? " [" + (clipItem.reverse ? "-" : "") + Math.round(clipItem.speed * 100) + "%]" : "")
                color: clipItem.isVideo || clipItem.kind !== "media" ? "#f4f7fb" : "#dfe6ef"
                font.pixelSize: Style.small
                font.weight: Font.Medium
                width: Math.max(0, clipItem.visRight - clipItem.visLeft - 14 - (clipItem.modified ? 18 : 0))
                visible: typeof prefs === "undefined" || prefs.timelineShowNames
                elide: Text.ElideRight
            }
        }

    }

    MouseArea {
        id: bodyMouse
        anchors.fill: parent
        enabled: Ui.tool !== "hand"
        hoverEnabled: true
        preventStealing: true
        cursorShape: Ui.tool === "razor" ? Qt.CrossCursor : Ui.tool === "slip" || Ui.tool === "slide" ? Qt.SizeHorCursor
                   : Ui.tool === "zoom" ? Qt.PointingHandCursor : Ui.tool === "pen" ? Qt.CrossCursor : Qt.ArrowCursor
        property point pressAt
        property bool dragging: false
        acceptedButtons: Qt.LeftButton | Qt.RightButton

        onPressed: (event) => {
            Ui.selectedTransition = null
            if (event.button === Qt.RightButton) {
                Ui.activePanel = "timeline"
                if (!clipItem.selected)
                    timeline.select(clipItem.clipId, false)
                panel.openClipMenu(clipItem.clipId)
                return
            }
            Ui.activePanel = "timeline"
            Ui.activeMonitor = "program"
            pressAt = mapToItem(clipItem.parent, event.x, event.y)
            dragging = false
            const shift = (event.modifiers & Qt.ShiftModifier) !== 0
            if (Ui.tool === "razor") {
                const frame = panel.razorFrame(pressAt.x)
                if (shift) {
                    timeline.clearSelection()
                    timeline.splitAt(frame)
                } else {
                    timeline.splitClip(clipItem.clipId, frame)
                }
                return
            }
            if (Ui.tool === "trackForward") {
                timeline.selectForward(clipItem.start, shift ? clipItem.track : -1)
                return
            }
            if (Ui.tool === "trackBackward") {
                timeline.selectBackward(clipItem.start + clipItem.length, shift ? clipItem.track : -1)
                return
            }
            if (Ui.tool === "zoom") {
                panel.zoomBy((event.modifiers & Qt.AltModifier) ? 1 / 1.6 : 1.6, pressAt.x - panel.viewLeft)
                return
            }
            if (Ui.tool === "pen") {
                panel.addBandKey(clipItem, pressAt.x, event.y)
                return
            }
            // Alt-click picks one side of a linked or grouped clip, as in Premiere.
            if (event.modifiers & Qt.AltModifier)
                timeline.selectSingle(clipItem.clipId, shift)
            else if (!clipItem.selected || shift)
                timeline.select(clipItem.clipId, shift)
            panel.dragIds = timeline.dragGroup(clipItem.clipId)
            panel.dragVideo = clipItem.isVideo
        }
        onPositionChanged: (event) => {
            const p = mapToItem(clipItem.parent, event.x, event.y)
            if (Ui.tool === "razor")
                panel.razorX = panel.razorFrame(p.x) * panel.ppf
            if (!pressed || Ui.tool === "razor" || Ui.tool === "trackForward" || Ui.tool === "trackBackward")
                return
            const dx = p.x - pressAt.x, dy = p.y - pressAt.y
            if (!dragging && Math.abs(dx) < 4 && Math.abs(dy) < 4)
                return
            dragging = true
            if (Ui.tool === "slide") {
                const f = Math.round(dx / panel.ppf)
                panel.dragMode = "slide"
                panel.dragFrames = f
                panel.showHint(qsTr("Slide %1").arg(panel.signedTimecode(f)), clipItem, event.x, event.y)
                return
            }
            if (Ui.tool === "slip") {
                const f = Math.max(-clipItem.inPoint, Math.min(clipItem.sourceFrames - clipItem.inPoint - clipItem.length, -Math.round(dx / panel.ppf)))
                panel.dragMode = "slip"
                panel.dragFrames = f
                panel.showHint(qsTr("Slip %1 · In %2").arg(panel.signedTimecode(f)).arg(timeline.timecode(clipItem.inPoint + f)), clipItem, event.x, event.y)
                return
            }
            if (Ui.tool !== "select")
                return
            let f = Math.round(dx / panel.ppf)
            if (Ui.snapping) {
                const snappedStart = panel.snap(clipItem.start + f, panel.dragIds)
                if (snappedStart !== clipItem.start + f)
                    f = snappedStart - clipItem.start
                else
                    f = panel.snap(clipItem.start + clipItem.length + f, panel.dragIds) - clipItem.start - clipItem.length
            }
            f = Math.max(f, -clipItem.start)
            panel.dragMode = "move"
            panel.dragFrames = f
            // Rows can differ in height, so find the row under the clip's middle.
            panel.dragRows = panel.rowAt(panel.rowY(clipItem.row) + panel.heightOf(clipItem.row) / 2 + dy) - clipItem.row
            panel.showHint(panel.signedTimecode(f), clipItem, event.x, event.y)
        }
        onReleased: (event) => {
            if (event.button === Qt.RightButton)
                return
            if (dragging) {
                const mode = panel.dragMode, ids = panel.dragIds, frames = panel.dragFrames, rows = panel.dragRows
                panel.resetDrag()
                if (mode === "move" && (frames !== 0 || rows !== 0))
                    timeline.moveClips(ids, frames, rows)
                else if (mode === "slip" && frames !== 0)
                    timeline.slipClips(ids, frames)
                else if (mode === "slide" && frames !== 0)
                    timeline.slideClip(clipItem.clipId, frames)
            } else {
                panel.resetDrag()
                if (Ui.tool === "select" && !(event.modifiers & Qt.ShiftModifier) && timeline.selection.length > timeline.dragGroup(clipItem.clipId).length)
                    timeline.select(clipItem.clipId, false)
            }
            dragging = false
        }
        onCanceled: { panel.resetDrag(); dragging = false }
        onExited: if (Ui.tool === "razor") panel.razorX = -1
        onDoubleClicked: {
            session.loadSource(clipItem.path)
            Ui.activeMonitor = "source"
            Ui.showSourceTab()
        }
    }
