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

    // Rubber band: opacity for video, volume for audio. Drag the line to set
    // the level; Ctrl-click (or the Pen tool) adds a keyframe; keys drag in
    // time and value.
    Item {
        id: rubber
        x: 0
        y: 14
        width: parent.width
        height: parent.height - 16
        visible: ((typeof prefs !== "undefined" && prefs.timelineBands) || clipItem.height >= 60) && clipItem.height >= 26 && clipItem.kind !== "adjustment"
        z: 5
        readonly property var keys: clipItem.band && clipItem.band.keys ? clipItem.band.keys : []
        readonly property real level: clipItem.band ? clipItem.band.level : 1
        function lineAt(fx) {
            if (keys.length === 0)
                return level
            if (fx <= keys[0].x)
                return keys[0].y
            for (let i = 0; i + 1 < keys.length; ++i)
                if (fx <= keys[i + 1].x)
                    return keys[i].y + (keys[i + 1].y - keys[i].y) * (fx - keys[i].x) / Math.max(1e-6, keys[i + 1].x - keys[i].x)
            return keys[keys.length - 1].y
        }
        onKeysChanged: line.requestPaint()
        onLevelChanged: line.requestPaint()
        onWidthChanged: line.requestPaint()
        onHeightChanged: line.requestPaint()

        Canvas {
            id: line
            anchors.fill: parent
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.strokeStyle = clipItem.isVideo ? "rgba(255,245,200,0.9)" : "rgba(20,60,40,0.9)"
                ctx.lineWidth = 1
                ctx.beginPath()
                const k = rubber.keys
                if (k.length === 0) {
                    const y = Math.round((1 - rubber.level) * height) + 0.5
                    ctx.moveTo(0, y)
                    ctx.lineTo(width, y)
                } else {
                    ctx.moveTo(0, (1 - k[0].y) * height)
                    for (const key of k)
                        ctx.lineTo(key.x * width, (1 - key.y) * height)
                    ctx.lineTo(width, (1 - k[k.length - 1].y) * height)
                }
                ctx.stroke()
            }
        }
        MouseArea {
            id: bandMouse
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            property bool onLine: false
            property real startY
            property real startLevel
            cursorShape: onLine ? (Ui.tool === "pen" || (keyMods & Qt.ControlModifier) ? Qt.CrossCursor : Qt.SizeVerCursor) : Qt.ArrowCursor
            property int keyMods: 0
            function near(event) {
                return Math.abs(event.y - (1 - rubber.lineAt(event.x / width)) * height) < 4
            }
            onPositionChanged: (event) => {
                keyMods = event.modifiers
                if (!pressed) {
                    onLine = (Ui.tool === "select" || Ui.tool === "pen") && near(event)
                    return
                }
                if (rubber.keys.length > 0)
                    return
                const value = Math.max(0, Math.min(1, startLevel - (event.y - startY) / height))
                timeline.setBand(clipItem.clipId, value, panel.frameAt(clipItem.x + event.x), false)
                const shown = clipItem.isVideo ? Math.round(value * 100) + "%" : (value * 75 - 60).toFixed(1) + " dB"
                panel.showHint(shown, rubber, event.x, event.y)
            }
            onExited: onLine = false
            onPressed: (event) => {
                if (!((Ui.tool === "select" || Ui.tool === "pen") && near(event))) {
                    event.accepted = false
                    return
                }
                Ui.activePanel = "timeline"
                const frame = panel.frameAt(clipItem.x + event.x)
                if (Ui.tool === "pen" || (event.modifiers & Qt.ControlModifier)) {
                    timeline.setBand(clipItem.clipId, rubber.lineAt(event.x / width), frame, true)
                    return
                }
                startY = event.y
                startLevel = rubber.level
            }
            onReleased: panel.hint = ""
        }
        Repeater {
            model: rubber.keys
            Rectangle {
                id: dot
                required property var modelData
                x: modelData.x * rubber.width - 3.5
                y: (1 - modelData.y) * rubber.height - 3.5
                width: 7
                height: 7
                radius: 3.5
                color: dotMouse.pressed ? Style.accent : "white"
                border.color: "#202020"
                MouseArea {
                    id: dotMouse
                    anchors.fill: parent
                    anchors.margins: -3
                    cursorShape: Qt.SizeAllCursor
                    preventStealing: true
                    property real fromFrame
                    property point press
                    property real startX
                    property real startY
                    onPressed: (event) => {
                        Ui.activePanel = "timeline"
                        fromFrame = Math.round(dot.modelData.frame)
                        press = mapToItem(rubber, event.x, event.y)
                        startX = dot.modelData.x
                        startY = dot.modelData.y
                    }
                    onPositionChanged: (event) => {
                        const p = mapToItem(rubber, event.x, event.y)
                        const toFrame = Math.round(clipItem.start + Math.max(0, Math.min(1, startX + (p.x - press.x) / rubber.width)) * clipItem.length)
                        const value = Math.max(0, Math.min(1, startY - (p.y - press.y) / rubber.height))
                        if (timeline.moveBandKey(clipItem.clipId, fromFrame, toFrame, value))
                            fromFrame = toFrame
                        panel.showHint(clipItem.isVideo ? Math.round(value * 100) + "%" : (value * 75 - 60).toFixed(1) + " dB", rubber, p.x, p.y)
                    }
                    onReleased: panel.hint = ""
                }
            }
        }
    }

    // Effects and transitions dragged from the Effects panel.
    DropArea {
        anchors.fill: parent
        keys: ["premiercro/effect"]
        onDropped: (drop) => {
            const effect = Ui.dragMedia
            if (!effect)
                return
            if (effect.transition) {
                const frame = clipItem.start + (drop.x < clipItem.width / 2 ? 0 : clipItem.length)
                timeline.applyTransitionToClip(clipItem.clipId, frame, effect.type,
                                               effect.video ? prefs.timelineVideoTransitionFrames : prefs.audioTransitionFrames)
            } else if (effect.look) {
                library.applyLook(effect.path, [clipItem.clipId])
                timeline.selectIds([clipItem.clipId])
                Ui.effectControlsRequested()
            } else if (effect.preset) {
                library.applyPreset(effect.path, [clipItem.clipId])
                timeline.selectIds([clipItem.clipId])
            } else {
                timeline.addEffect([clipItem.clipId], effect.type)
                timeline.selectIds([clipItem.clipId])
                Ui.effectControlsRequested()
            }
            drop.accept()
        }
    }

    component Edge: MouseArea {
        id: edge
        required property bool head
        width: Math.max(3, Math.min(9, clipItem.width / 3))
        height: parent.height
        enabled: Ui.tool === "select" || Ui.tool === "ripple" || Ui.tool === "roll" || Ui.tool === "rateStretch"
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SizeHorCursor
        property real pressX

        onPressed: (event) => {
            Ui.activePanel = "timeline"
            if (!clipItem.selected)
                timeline.select(clipItem.clipId, false)
            pressX = mapToItem(clipItem.parent, event.x, 0).x
            panel.trimId = clipItem.clipId
            panel.trimHead = head
            panel.trimLink = clipItem.link
            panel.dragMode = Ui.tool === "select" ? "trim" : Ui.tool === "rateStretch" ? "stretch" : Ui.tool
            panel.dragFrames = 0
        }
        onPositionChanged: (event) => {
            if (!pressed)
                return
            const x = mapToItem(clipItem.parent, event.x, 0).x
            let d = Math.round((x - pressX) / panel.ppf)
            const point = head ? clipItem.start : clipItem.start + clipItem.length
            if (Ui.snapping)
                d = panel.snap(point + d, [clipItem.clipId]) - point
            if (panel.dragMode === "stretch")
                d = head ? Math.min(clipItem.length - 1, d) : Math.max(1 - clipItem.length, d)
            else
                d = head ? Math.max(-clipItem.inPoint, Math.min(clipItem.length - 1, d))
                         : Math.max(1 - clipItem.length, Math.min(clipItem.sourceFrames - clipItem.inPoint - clipItem.length, d))
            panel.dragFrames = d
            const label = panel.dragMode === "ripple" ? qsTr("Ripple") : panel.dragMode === "roll" ? qsTr("Roll")
                        : panel.dragMode === "stretch" ? qsTr("Rate Stretch %1%").arg(Math.round(clipItem.speed * clipItem.length / Math.max(1, clipItem.length + (head ? -d : d)) * 100)) : qsTr("Trim")
            panel.showHint(label + " " + panel.signedTimecode(d) + " · " + timeline.timecode(clipItem.length + (head ? -d : d)), clipItem, edge.x + event.x, event.y)
        }
        onReleased: {
            const d = panel.dragFrames, mode = panel.dragMode
            panel.resetDrag()
            if (d === 0)
                return
            if (mode === "roll")
                timeline.rollEdit(clipItem.clipId, head, d)
            else if (mode === "stretch")
                timeline.rateStretch(clipItem.clipId, head, d)
            else
                timeline.trimClip(clipItem.clipId, head, d, mode === "ripple")
        }
        onCanceled: panel.resetDrag()

        Rectangle {
            visible: edge.containsMouse || edge.pressed
            anchors.fill: parent
            color: Qt.alpha(Style.accent, 0.6)
            radius: 1
        }
    }
    Edge { head: true; anchors.left: parent.left }
    Edge { head: false; anchors.right: parent.right }

    // Transitions as Premiere draws them: a labeled box on the cut, each
    // clipItem drawing its half. Click to select, drag the outer edge to change
    // the duration, right-click for more.
    component TransitionBox: Rectangle {
        id: box
        required property bool head
        readonly property real frames: head ? clipItem.transIn : clipItem.transOut
        readonly property bool paired: head ? clipItem.hasPrev : clipItem.hasNext
        readonly property string type: head ? clipItem.transInType : clipItem.transOutType
        readonly property bool picked: Ui.selectedTransition !== null && Ui.selectedTransition.clipId === clipItem.clipId
                                       && Ui.selectedTransition.head === head
        // Frames before the cut, from the transition's Alignment.
        property real lead: Math.floor(frames / 2)
        function updateLead() { lead = paired ? timeline.transitionLead(clipItem.clipId, head) : 0 }
        onFramesChanged: updateLead()
        onPairedChanged: updateLead()
        Component.onCompleted: updateLead()
        Connections { target: timeline; function onChanged() { box.updateLead() } }
        visible: frames > 0
        z: 30
        y: 1
        height: Math.min(18, clipItem.height - 2)
        width: Math.max(4, Math.min(clipItem.width, (paired ? (head ? frames - lead : lead) : frames) * panel.ppf))
        x: head ? 0 : clipItem.width - width
        radius: 2
        color: Style.transition
        border.color: picked ? "white" : "#7a5a85"
        border.width: picked ? 2 : 1
        Text {
            anchors.fill: parent
            anchors.leftMargin: 4
            anchors.rightMargin: 4
            verticalAlignment: Text.AlignVCenter
            // One label across the cut: the incoming half carries it.
            visible: box.head || !box.paired
            text: Ui.transitionName(box.type)
            color: "#2a1a30"
            font.pixelSize: 10
            elide: Text.ElideRight
        }
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onPressed: (event) => {
                Ui.activePanel = "timeline"
                Ui.selectedTransition = { clipId: clipItem.clipId, head: box.head }
                if (event.button === Qt.RightButton)
                    transitionMenu.popup()
            }
            onDoubleClicked: { Ui.selectedTransition = { clipId: clipItem.clipId, head: box.head }; Ui.effectControlsRequested() }
        }
        // The far edge changes the duration.
        MouseArea {
            width: 6
            height: parent.height
            x: box.head ? parent.width - 3 : -3
            cursorShape: Qt.SizeHorCursor
            preventStealing: true
            property real pressX
            property real startFrames
            onPressed: (event) => {
                pressX = mapToItem(clipItem, event.x, 0).x
                startFrames = box.frames
                Ui.selectedTransition = { clipId: clipItem.clipId, head: box.head }
            }
            onPositionChanged: (event) => {
                const dx = mapToItem(clipItem, event.x, 0).x - pressX
                // Centered, the duration grows on both sides of the cut.
                const scale = box.paired && Math.abs(box.lead * 2 - box.frames) <= 1 ? 2 : 1
                const frames = Math.max(1, Math.round(startFrames + (box.head ? dx : -dx) * scale / panel.ppf))
                timeline.setClipTransition(clipItem.clipId, box.head, frames, box.type)
                panel.showHint(qsTr("Duration %1").arg(timeline.timecode(frames)), clipItem, mapToItem(clipItem, event.x, 0).x, 0)
            }
            onReleased: panel.hint = ""
        }
        PMenu {
            id: transitionMenu
            PMenuItem { text: qsTr("Set Transition Duration…"); onTriggered: Ui.run("internal.transitionDuration") }
            PMenu {
                title: qsTr("Replace With")
                Repeater {
                    model: clipItem.isVideo ? Ui.videoTransitions : Ui.audioTransitions
                    PMenuItem {
                        required property string modelData
                        text: Ui.transitionName(modelData)
                        checkable: true
                        checked: box.type === modelData
                        onTriggered: timeline.setClipTransition(clipItem.clipId, box.head, box.frames, modelData)
                    }
                }
            }
            PMenuSeparator {}
            PMenuItem { text: qsTr("Clear"); onTriggered: { timeline.setClipTransition(clipItem.clipId, box.head, 0, ""); Ui.selectedTransition = null } }
        }
    }
    TransitionBox { head: true }
    TransitionBox { head: false }
}
