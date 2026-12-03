import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import A1Edit

// The sequence timeline: timecode and toggles, ruler, track headers and
// lanes. Wheel scrolls; Alt or Ctrl with the wheel zooms around the pointer.
Item {
    id: tl
    readonly property real ppf: Ui.pxPerFrame
    readonly property int headerWidth: 208
    readonly property int trackHeight: typeof prefs === "undefined" ? 52 : prefs.timelineTrackHeight
    readonly property int dividerHeight: 6
    readonly property var tracks: timeline.tracks
    readonly property int videoRows: tracks.filter(t => t.video).length
    // Each track can be its own height; rows stack from these offsets, with
    // the divider between the video and audio tracks.
    // The caption track sits above the video tracks once there are captions.
    readonly property int captionHeight: timeline.captions.length > 0 || timeline.captionTracks.length > 0 || Ui.captionTrack ? 26 : 0
    readonly property var rowOffsets: {
        const out = []
        let y = captionHeight
        for (let i = 0; i < tracks.length; ++i) {
            if (i === videoRows)
                y += dividerHeight
            out.push(y)
            y += heightOf(i)
        }
        if (tracks.length === videoRows)
            y += dividerHeight
        out.push(y)
        return out
    }
    readonly property real lanesHeight: rowOffsets[rowOffsets.length - 1]
    // The Mix track under the audio tracks: the master volume and its keyframes.
    readonly property real mixHeight: prefs.timelineShowMix === false ? 0 : 34
    // Submix tracks, a row each between the audio tracks and the Mix.
    readonly property var submixRows: prefs.timelineShowMix === false ? [] : timeline.submixes
    readonly property real busHeight: submixRows.length * 34
    readonly property real dividerY: videoRows < tracks.length ? rowOffsets[videoRows] - dividerHeight : lanesHeight - dividerHeight
    readonly property real viewLeft: lanes.contentX
    readonly property real viewRight: lanes.contentX + lanes.width

    // Drag preview state, read by every clip.
    property var dragIds: []
    property string dragMode: ""
    property real dragFrames: 0
    property int dragRows: 0
    property bool dragVideo: true
    // Alt-drag copies the clips, Ctrl-drag inserts them (Premiere's
    // modifiers); the originals stay put and an outline shows where.
    property bool dragCopy: false
    property bool dragInsert: false
    // Where each dragged clip will land, as outlines in lane coordinates.
    readonly property var dragGhosts: {
        if (dragMode !== "move" || !(dragCopy || dragInsert))
            return []
        const out = []
        for (const id of dragIds) {
            const c = timeline.clip(id)
            if (!c || c.track === undefined)
                continue
            const row = tracks.findIndex(t => t.index === c.track)
            if (row < 0)
                continue
            const target = c.video === dragVideo
                ? (c.video ? Math.max(0, Math.min(videoRows - 1, row + dragRows)) : Math.max(videoRows, Math.min(tracks.length - 1, row + dragRows)))
                : row
            out.push({ x: (c.start + dragFrames) * ppf, y: rowY(target) + 1, w: Math.max(2, c.length * ppf), h: heightOf(target) - 2 })
        }
        return out
    }
    property int trimId: 0
    property bool trimHead: false
    property int trimLink: 0
    property real razorX: -1
    property string hint: ""
    property point hintAt

    // Drop preview for media dragged from the bin.
    property bool dropping: false
    property real dropFrame: 0
    property real dropLength: 0
    property var dropRows: []

    // While a header's edge is dragged, its height previews here and is
    // stored once on release (storing rebuilds the track list).
    property int resizingRow: -1
    property int resizingHeight: 0
    function heightOf(row) {
        if (row === resizingRow)
            return resizingHeight
        const t = tracks[row]
        const h = t && t.height > 0 ? t.height : trackHeight
        return zoomScale === 1 ? h : Math.max(22, Math.min(400, Math.round(h * zoomScale)))
    }
    // While a round end of the vertical zoom bar is dragged, every track
    // scales by this, live; the release stores the heights.
    property real zoomScale: 1
    function commitZoomScale() {
        const s = zoomScale
        if (s === 1)
            return
        const fit = (h) => Math.max(22, Math.min(400, Math.round(h * s)))
        for (const t of tracks)
            if (t.height > 0)
                timeline.setTrackHeight(t.index, fit(t.height))
        prefs.set("timelineTrackHeight", Math.max(24, Math.min(160, Math.round(prefs.timelineTrackHeight * s))))
        zoomScale = 1
    }
    function rowY(row) { return rowOffsets[Math.max(0, Math.min(row, rowOffsets.length - 1))] }
    function rowAt(y) {
        for (let i = 0; i < tracks.length; ++i)
            if (y < rowOffsets[i] + heightOf(i))
                return Math.max(0, y < rowOffsets[i] ? i - 1 : i)
        return Math.max(0, tracks.length - 1)
    }
    function frameAt(x) { return Math.max(0, Math.round(x / ppf)) }
    function snap(frame, exclude) {
        // A trim preview moves the playhead; snap to where it was.
        return Ui.snapping ? timeline.snap(frame, Math.max(1, Math.round(10 / ppf)), exclude || [], trimReturn >= 0 ? trimReturn : program.position) : frame
    }
    function razorFrame(x) { return snap(frameAt(x), []) }
    // The furthest out the ruler goes: the whole sequence across the view,
    // as Premiere stops, so zooming out never leaves the lanes half empty.
    readonly property real minPpf: Math.max(0.002, Math.min(80, (lanes.width - 60) / Math.max(1, timeline.duration + timeline.fps * 10)))
    function zoomBy(factor, anchorX) {
        const ax = anchorX === undefined ? Math.min(lanes.width / 2, program.position * ppf - lanes.contentX) : anchorX
        const frame = (lanes.contentX + ax) / ppf
        Ui.pxPerFrame = Math.max(minPpf, Math.min(80, ppf * factor))
        // The frame under the pointer stays under it; the view never runs
        // past either end.
        const maxX = Math.max(0, (timeline.duration + Math.max(300, timeline.fps * 60)) * Ui.pxPerFrame - lanes.width)
        lanes.contentX = Math.max(0, Math.min(maxX, frame * Ui.pxPerFrame - ax))
    }
    // Page Up / Page Down: a screen of time back or forward; the playhead
    // goes to the left edge of the new view, as in Premiere.
    function pageBy(direction) {
        const frames = Math.max(1, Math.floor(lanes.width / ppf))
        const target = Math.max(0, Math.round(lanes.contentX / ppf) + direction * frames)
        lanes.contentX = target * ppf
        program.pause()
        program.seek(target)
    }
    function zoomToRange(from, to) {
        const frames = Math.max(1, to - from)
        Ui.pxPerFrame = Math.max(0.01, Math.min(80, lanes.width / frames))
        lanes.contentX = Math.max(0, from * Ui.pxPerFrame)
    }
    function zoomToFit() {
        Ui.pxPerFrame = Math.max(0.01, Math.min(80, (lanes.width - 60) / Math.max(1, timeline.duration)))
        lanes.contentX = 0
    }
    function resetDrag() {
        dragIds = []
        dragMode = ""
        dragFrames = 0
        dragRows = 0
        dragCopy = false
        dragInsert = false
        trimId = 0
        trimLink = 0
        hint = ""
        Ui.statusHint = ""
    }
    // The time readout follows the pointer, just below it, as Premiere's does.
    function showHint(text, item, x, y) {
        const p = item.mapToItem(tl, x, y)
        hintAt = Qt.point(Math.max(4, Math.min(tl.width - 260, p.x - 20)), Math.min(tl.height - 30, p.y + 26))
        hint = text
    }
    property int menuClip: 0
    function openClipMenu(id) {
        menuClip = id
        clipMenu.popup()
    }
    function addBandKey(clipItem, contentX, localY) {
        const value = 1 - Math.max(0, Math.min(1, (localY - 14) / Math.max(1, clipItem.height - 16)))
        timeline.setBand(clipItem.clipId, value, frameAt(contentX), true)
    }
    // Picked rubber-band keys ({from, y}) moved by `shift` frames and `dy`
    // band units, in order, then picked again where they landed.
    function moveBandKeys(id, index, key, moves, shift, dy) {
        for (const g of moves)
            timeline.moveBandKey(id, g.from, g.from + shift, Math.max(0, Math.min(1, g.y + dy)))
        Ui.selectedKeys = moves.map(g => ({ clipId: id, index: index, key: key, frame: g.from + shift, band: true }))
    }
    function signedTimecode(frames) { return (frames < 0 ? "-" : "+") + timeline.timecode(Math.abs(frames)) }

    // Edge trims preview in the Program Monitor: the composite at the new
    // edit point, or, with Composite Preview During Trim off, the trimmed
    // clip's own frame. The playhead comes back afterwards.
    property real trimReturn: -1
    function trimPreview(clipItem, head, d) {
        const frame = head ? clipItem.start + d : clipItem.start + clipItem.length + d - 1
        if (prefs.timelineTrimComposite) {
            if (trimReturn < 0)
                trimReturn = program.position
            program.pause()
            program.scrub(Math.max(0, frame))
        } else if (clipItem.isVideo && clipItem.kind === "media") {
            const into = head ? d : clipItem.length + d - 1
            const us = clipItem.inUs + into * clipItem.usPerFrame * clipItem.speed
            Ui.trimFrame = "image://thumb/" + Math.round(us / 40000) * 40000 + "/" + encodeURIComponent(clipItem.path)
        }
    }
    function endTrimPreview() {
        Ui.trimFrame = ""
        if (trimReturn >= 0) {
            program.seek(trimReturn)
            trimReturn = -1
        }
    }

    // The work area bar, and what the render commands cover: the work area
    // while its bar shows, else In to Out (the whole sequence without marks).
    readonly property bool workAreaShown: prefs.timelineWorkArea
    readonly property real workStart: Math.max(0, timeline.workIn)
    readonly property real workEnd: Math.max(workStart + 1, timeline.workOut >= 0 ? timeline.workOut : timeline.duration)
    function renderRange() {
        if (workAreaShown)
            return [workStart, workEnd]
        return [timeline.inPoint >= 0 ? timeline.inPoint : 0, timeline.outPoint >= 0 ? timeline.outPoint : timeline.duration]
    }
    // Starts a render; minCost 2 renders only red (Render Effects In to
    // Out), 1 red and yellow. Play after rendering previews picks up from
    // the start once it finishes.
    property real playAfterFrom: -1
    property real playAfterTo: -1
    property int playAfterCost: 1
    function render(from, to, minCost) {
        if (previews.busy || to <= from)
            return
        playAfterFrom = prefs.timelinePlayAfterRender ? from : -1
        playAfterTo = to
        playAfterCost = minCost || 1
        previews.render(from, to, minCost || 1)
    }
    function renderSelection() {
        const ids = timeline.selection.slice()
        if (ids.length === 0)
            return
        let from = 1e15, to = 0
        for (const id of ids) {
            const c = timeline.clip(id)
            from = Math.min(from, c.start)
            to = Math.max(to, c.start + c.length)
        }
        render(from, to, 1)
    }
    function setWorkPoint(isIn) {
        const frame = program.position
        if (isIn)
            timeline.setWorkArea(frame, timeline.workOut >= 0 && timeline.workOut > frame ? timeline.workOut : -1)
        else
            timeline.setWorkArea(timeline.workIn >= 0 && timeline.workIn < frame ? timeline.workIn : -1, frame)
    }
    Connections {
        target: previews
        function onBusyChanged() {
            if (previews.busy || tl.playAfterFrom < 0)
                return
            const from = tl.playAfterFrom, to = tl.playAfterTo, cost = tl.playAfterCost
            tl.playAfterFrom = -1
            // Only a finished render plays: nothing left that it was asked to do.
            const bar = previews.renderBar
            const left = bar.some(s => s.from < to && s.to > from && (s.state === "heavy" || (cost < 2 && s.state === "live")))
            if (!left) {
                program.seek(from)
                program.play()
            }
        }
    }

    // Saves the wrench menu's settings as a named preset.
    function saveDisplayPreset() {
        prompt.ask(qsTr("Save Timeline Display Preset"), qsTr("My Timeline Display"), (name) => { if (name) displayPresets.capture(name) })
    }
    // Timeline preferences that answer engine events.
    Connections {
        target: timeline
        function onClipMismatch(name, width, height, fpsNum, fpsDen) {
            confirm.ask(qsTr("Clip Mismatch Warning"),
                        qsTr("“%1” (%2 × %3, %4 fps) doesn't match the sequence settings. Change the sequence to match the clip?")
                            .arg(name).arg(width).arg(height).arg(Number(fpsNum / Math.max(1, fpsDen)).toFixed(2).replace(/\.00$/, "")),
                        qsTr("Change Sequence Settings"), () => timeline.setSequenceFormat(width, height, fpsNum, fpsDen),
                        qsTr("Keep Existing Settings"), () => {})
        }
    }
    Connections {
        target: session
        // Set focus on the Timeline when performing Insert/Overwrite edits.
        function onSourceEdited() {
            if (!prefs.timelineFocusAfterEdit)
                return
            Ui.activePanel = "timeline"
            Ui.activeMonitor = "program"
            tl.forceActiveFocus()
        }
    }
    AddTracksDialog { id: addTracksDialog }
    DeleteTracksDialog { id: deleteTracksDialog }
    HeaderEditor { id: headerEditor }
    DisplayPresetsDialog { id: displayPresets }
    FitClipDialog { id: fitClipDialog }
    property alias fitClip: fitClipDialog
    // Four-point edits that don't fit: the remembered answer, or ask.
    Connections {
        target: session
        function onFitClipNeeded(overwrite, sourceFrames, sequenceFrames) {
            if (prefs.timelineFitClip)
                session.editSourceFit(overwrite, prefs.timelineFitClip)
            else
                fitClipDialog.ask(overwrite, sourceFrames, sequenceFrames)
        }
    }
    function openAddTracks() { addTracksDialog.openWith(1, 1) }
    function openDeleteTracks() { deleteTracksDialog.openFor() }
    function customizeHeader(video) { headerEditor.openFor(video) }
    function partnerRow(row) {
        const t = tracks[row]
        const name = (t.video ? "A" : "V") + t.name.slice(1)
        for (let i = 0; i < tracks.length; ++i)
            if (tracks[i].name === name)
                return i
        for (let i = 0; i < tracks.length; ++i)
            if (tracks[i].video !== t.video)
                return i
        return -1
    }
    function updateDrop(x, y) {
        const media = Ui.dragMedia
        if (!media)
            return
        const row = rowAt(y)
        const startUs = Math.max(0, media.inUs)
        const endUs = media.outUs > 0 ? media.outUs : (media.isStill ? startUs + 5e6 : media.durationUs)
        dropLength = Math.max(1, Math.floor((endUs - startUs) * timeline.fps / 1e6))
        let frame = frameAt(x)
        if (Ui.snapping) {
            const s = snap(frame, [])
            frame = s !== frame ? s : snap(frame + dropLength, []) - dropLength
        }
        dropFrame = Math.max(0, frame)
        const rows = []
        const video = tracks[row].video
        const partner = partnerRow(row)
        if (video ? media.hasVideo : media.hasAudio)
            rows.push(row)
        if ((video ? media.hasAudio : media.hasVideo) && partner >= 0)
            rows.push(partner)
        // Same rows: the ghost clips stay, rather than being made again
        // on every pointer move.
        if (rows.length !== dropRows.length || rows.some((r, i) => r !== dropRows[i]))
            dropRows = rows
        dropping = true
    }
    onDroppingChanged: Ui.dropPreview = dropping

    Connections {
        target: program
        function onPositionChanged() {
            if (prefs.timelineScroll === "none" && program.playing)
                return
            const x = program.position * tl.ppf
            // Smooth Scroll: once the playhead reaches the middle it stays
            // there and the sequence slides under it.
            if (program.playing && prefs.timelineScroll === "smooth" && x > lanes.contentX + lanes.width / 2) {
                lanes.contentX = Math.min(Math.max(0, lanes.contentWidth - lanes.width), x - lanes.width / 2)
                if (x <= lanes.contentX + lanes.width - 30)
                    return
            }
            if (x > lanes.contentX + lanes.width - 30)
                lanes.contentX = Math.max(0, program.playing ? (prefs.timelineScroll === "smooth" ? x - lanes.width / 2 : x - 30) : x - lanes.width / 2)
            else if (x < lanes.contentX)
                lanes.contentX = Math.max(0, x - (program.playing ? 30 : lanes.width / 2))
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Timecode and timeline toggles
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 72
            color: Style.panel
            ColumnLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 8
                anchors.topMargin: 4
                anchors.bottomMargin: 6
                spacing: 4
                TextInput {
                    id: timecodeInput
                    // With Show Audio Time Units, seconds then samples or ms.
                    function shown() { return timeline.audioUnits ? timeline.audioTimecode(program.position) : timeline.timecode(program.position) }
                    function parsed(input) {
                        const parts = input.trim().split(/[:;.]/)
                        if (!timeline.audioUnits || parts.length !== 4 || parts.some(p => !/^\d+$/.test(p)))
                            return timeline.parseTimecode(input, program.position)
                        const settings = timeline.sequenceSettings
                        const unit = timeline.audioDisplayFormat === "ms" ? 1000 : (settings.audioRate || 48000)
                        const seconds = +parts[0] * 3600 + +parts[1] * 60 + +parts[2] + +parts[3] / unit
                        return Math.round(seconds * timeline.fps)
                    }
                    text: shown()
                    color: Style.accent
                    font.pixelSize: 19
                    font.features: { "tnum": 1 }
                    selectByMouse: true
                    onAccepted: {
                        program.seek(parsed(text))
                        text = Qt.binding(() => shown())
                        tl.forceActiveFocus()
                    }
                    onActiveFocusChanged: if (!activeFocus) text = Qt.binding(() => shown())
                    Keys.onEscapePressed: tl.forceActiveFocus()
                }
                RowLayout {
                spacing: 8
                IconButton {
                    objectName: "nestSequencesButton"
                    chip: true; icon: "insertNest"; iconSize: 17
                    tip: timeline.nestSequences ? qsTr("Insert and overwrite sequences as nests (click for individual clips)")
                                                : qsTr("Insert and overwrite sequences as individual clips (click for nests)")
                    checked: timeline.nestSequences
                    onClicked: prefs.set("timelineNestSequences", !timeline.nestSequences)
                }
                Binding { target: timeline; property: "nestSequences"; value: prefs.timelineNestSequences !== false }
                IconButton { chip: true; icon: "magnet"; iconSize: 18; tip: qsTr("Snap in Timeline"); shortcut: "S"; checked: Ui.snapping; onClicked: Ui.snapping = !Ui.snapping }
                IconButton { chip: true; icon: "link"; iconSize: 18; tip: qsTr("Linked Selection"); checked: timeline.linkedSelection; onClicked: timeline.linkedSelection = !timeline.linkedSelection }
                IconButton {
                    objectName: "selectionFollowsButton"
                    chip: true; icon: "selectionFollows"; iconSize: 18
                    tip: qsTr("Selection Follows Playhead")
                    checked: Ui.selectionFollowsPlayhead
                    onClicked: Ui.run("sequence.selectionFollowsPlayhead")
                }
                IconButton { icon: "addMarker"; iconSize: 16; tip: qsTr("Add Marker"); shortcut: "M"; onClicked: Ui.run("markers.add") }
                IconButton { icon: "wrench"; iconSize: 17; tip: qsTr("Timeline Display Settings"); onClicked: displayMenu.popup(this, 0, height) }
                // Caption track options: show them, pick the active track, add one.
                IconButton {
                    objectName: "captionOptionsButton"
                    text: "CC"
                    tip: qsTr("Caption Track Options")
                    onClicked: captionOptionsMenu.popup(this, 0, height)
                    PMenu {
                        id: captionOptionsMenu
                        PMenuItem { text: qsTr("Show Captions"); checkable: true; checked: timeline.showCaptions; onTriggered: timeline.showCaptions = checked }
                        PMenuSeparator {}
                        Repeater {
                            model: timeline.captionTracks
                            PMenuItem {
                                required property var modelData
                                text: modelData.name
                                checkable: true
                                checked: modelData.index === timeline.activeCaptionTrack
                                onTriggered: timeline.setActiveCaptionTrack(modelData.index)
                            }
                        }
                        PMenuSeparator {}
                        PMenuItem { command: "captions.newTrack" }
                        PMenuItem { command: "captions.import" }
                    }
                }
                Item { Layout.fillWidth: true }
                Text {
                    text: timeline.formatText
                    color: Style.textFaint
                    font.pixelSize: Style.small
                }
                Item { width: 10; height: 1 }
                IconButton { text: "−"; tip: qsTr("Zoom Out (-)"); onClicked: tl.zoomBy(1 / 1.5) }
                PSlider {
                    Layout.preferredWidth: 120
                    from: Math.log(tl.minPpf)
                    to: Math.log(80)
                    value: Math.log(Ui.pxPerFrame)
                    onMoved: tl.zoomBy(Math.exp(value) / Ui.pxPerFrame)
                }
                IconButton { text: "+"; tip: qsTr("Zoom In (=)"); onClicked: tl.zoomBy(1.5) }
                IconButton { text: qsTr("Fit"); tip: qsTr("Zoom to Sequence (\\)"); onClicked: tl.zoomToFit() }
                }
            }
        }

        // Work area bar (sequence panel menu > Work Area Bar): drag its ends
        // or the bar; render commands cover it while it shows.
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: false
            Layout.preferredHeight: 10
            visible: tl.workAreaShown
            spacing: 0
            Rectangle { Layout.preferredWidth: tl.headerWidth; Layout.fillHeight: true; color: Style.panelAlt }
            Item {
                id: workArea
                objectName: "workArea"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                property real dragIn: -1
                property real dragOut: -1
                readonly property real shownIn: dragIn >= 0 ? dragIn : tl.workStart
                readonly property real shownOut: dragOut >= 0 ? dragOut : tl.workEnd
                Rectangle { anchors.fill: parent; color: Style.gray(0.106) }
                Rectangle {
                    id: workBar
                    x: workArea.shownIn * tl.ppf - lanes.contentX
                    width: Math.max(4, (workArea.shownOut - workArea.shownIn) * tl.ppf)
                    y: 2
                    height: parent.height - 4
                    radius: 2
                    color: workMouse.containsMouse || workMouse.pressed ? "#9aa7b8" : "#6f7b8b"
                    MouseArea {
                        id: workMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        preventStealing: true
                        property real pressX
                        property string mode: ""
                        cursorShape: mode !== "" || mouseX < 5 || mouseX > width - 5 ? Qt.SizeHorCursor : Qt.OpenHandCursor
                        onPressed: (event) => {
                            pressX = mapToItem(workArea, event.x, 0).x
                            mode = event.x < 5 ? "in" : event.x > width - 5 ? "out" : "move"
                        }
                        onPositionChanged: (event) => {
                            if (!pressed)
                                return
                            const d = Math.round((mapToItem(workArea, event.x, 0).x - pressX) / tl.ppf)
                            if (mode === "in")
                                workArea.dragIn = Math.max(0, Math.min(tl.workEnd - 1, tl.workStart + d))
                            else if (mode === "out")
                                workArea.dragOut = Math.max(tl.workStart + 1, tl.workEnd + d)
                            else {
                                const shift = Math.max(-tl.workStart, d)
                                workArea.dragIn = tl.workStart + shift
                                workArea.dragOut = tl.workEnd + shift
                            }
                        }
                        onReleased: {
                            if (workArea.dragIn >= 0 || workArea.dragOut >= 0)
                                timeline.setWorkArea(workArea.shownIn, workArea.shownOut)
                            workArea.dragIn = workArea.dragOut = -1
                            mode = ""
                        }
                        // Double-click: the work area covers the whole sequence again.
                        onDoubleClicked: timeline.setWorkArea(-1, -1)
                    }
                    PTip {
                        visible: workMouse.containsMouse || workMouse.pressed
                        text: qsTr("Start: %1\nEnd: %2\nDuration: %3").arg(timeline.timecode(workArea.shownIn))
                              .arg(timeline.timecode(workArea.shownOut)).arg(timeline.timecode(workArea.shownOut - workArea.shownIn))
                    }
                }
            }
        }

        // Ruler
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: false
            Layout.preferredHeight: 28
            spacing: 0
            Rectangle {
                Layout.preferredWidth: tl.headerWidth
                Layout.fillHeight: true
                color: Style.panelAlt
                Row {
                    anchors { left: parent.left; leftMargin: 6; verticalCenter: parent.verticalCenter }
                    spacing: 2
                    IconButton { icon: "plus"; iconSize: 12; text: "V"; tip: qsTr("Add Video Track"); onClicked: timeline.addTrack(true) }
                    IconButton { icon: "plus"; iconSize: 12; text: "A"; tip: qsTr("Add Audio Track"); onClicked: timeline.addTrack(false) }
                    IconButton { icon: "plus"; iconSize: 12; text: "…"; tip: qsTr("Add Tracks…"); onClicked: tl.openAddTracks() }
                }
                Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Style.border }
            }
            TimeRuler {
                Layout.fillWidth: true
                Layout.fillHeight: true
                ppf: tl.ppf
                offset: lanes.contentX
                fps: timeline.fps
                inPoint: timeline.inPoint
                outPoint: timeline.outPoint
                markers: timeline.markers
                position: program.position
                duration: timeline.duration
                onScrub: (frame) => {
                    program.pause()
                    // Preferences > Timeline > Snap playhead in Timeline when Snap
                    // is enabled; Shift-drag snaps to edits and markers regardless.
                    const snapIt = scrubShift || (Ui.snapping && prefs.timelineSnapPlayhead)
                    program.scrub(snapIt ? timeline.snap(frame, Math.max(1, Math.round((scrubShift ? 12 : 6) / tl.ppf)), [], -1) : frame)
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Item {
                Layout.preferredWidth: tl.headerWidth
                Layout.fillHeight: true
                clip: true
                Item {
                    y: -lanes.contentY
                    width: parent.width
                    height: tl.lanesHeight
                    // Caption track header.
                    Rectangle {
                        visible: tl.captionHeight > 0
                        width: tl.headerWidth - 1
                        height: tl.captionHeight
                        color: Style.panelAlt
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
                        // The active caption track; click to switch or add one.
                        Text {
                            x: 10
                            width: parent.width - 40
                            anchors.verticalCenter: parent.verticalCenter
                            text: {
                                const list = timeline.captionTracks
                                const t = list[timeline.activeCaptionTrack]
                                return qsTr("C%1  %2").arg(timeline.activeCaptionTrack + 1).arg(t ? t.name : qsTr("Subtitle"))
                                       + (list.length > 1 ? "  ▾" : "")
                            }
                            color: Style.textDim
                            font.pixelSize: Style.small
                            elide: Text.ElideRight
                            MouseArea {
                                anchors.fill: parent
                                onClicked: captionTrackMenu.popup()
                            }
                            PMenu {
                                id: captionTrackMenu
                                Repeater {
                                    model: timeline.captionTracks
                                    PMenuItem {
                                        required property var modelData
                                        text: modelData.name
                                        checkable: true
                                        checked: modelData.index === timeline.activeCaptionTrack
                                        onTriggered: timeline.setActiveCaptionTrack(modelData.index)
                                    }
                                }
                                PMenuSeparator {}
                                PMenuItem { command: "captions.newTrack" }
                            }
                        }
                        IconButton {
                            anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                            icon: timeline.showCaptions ? "eye" : "eyeOff"
                            iconSize: 12
                            tip: qsTr("Show captions in the Program Monitor and exports")
                            onClicked: timeline.showCaptions = !timeline.showCaptions
                        }
                    }
                    Repeater {
                        model: tl.tracks
                        TrackHeader {
                            required property var modelData
                            required property int index
                            y: tl.rowY(index)
                            width: tl.headerWidth - 1
                            height: tl.heightOf(index)
                            baseHeight: tl.trackHeight
                            panel: tl
                            row: index
                            track: modelData
                        }
                    }
                    Rectangle {
                        y: tl.dividerY
                        width: parent.width
                        height: tl.dividerHeight
                        color: Style.window
                    }
                    // Mix track header: its level at the playhead, and the
                    // automation mode it follows.
                    Repeater {
                        model: tl.submixRows
                        Rectangle {
                            required property var modelData
                            required property int index
                            objectName: "submixHeader" + index
                            y: tl.lanesHeight + index * 34
                            width: tl.headerWidth - 1
                            height: 34
                            color: Qt.darker(Style.panelAlt, 1.08)
                            Rectangle { width: parent.width; height: 1; color: Style.border }
                            Text {
                                x: 10
                                width: parent.width - 90
                                anchors.verticalCenter: parent.verticalCenter
                                text: modelData.label + "  " + modelData.name
                                color: Style.text
                                font.pixelSize: Style.small
                                elide: Text.ElideRight
                            }
                            Text {
                                anchors { right: muteButton.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                                text: modelData.volume.toFixed(1) + " dB"
                                color: Style.textDim
                                font.pixelSize: Style.small
                            }
                            Text {
                                id: muteButton
                                anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                                text: "M"
                                color: modelData.muted ? "#c9a227" : Style.textFaint
                                font.pixelSize: Style.small
                                font.weight: Font.DemiBold
                                MouseArea { anchors.fill: parent; anchors.margins: -4; onClicked: timeline.setTrackFlag(modelData.index, "muted", !modelData.muted) }
                            }
                        }
                    }
                    Rectangle {
                        objectName: "mixTrackHeader"
                        visible: tl.mixHeight > 0
                        y: tl.lanesHeight + tl.busHeight
                        width: tl.headerWidth - 1
                        height: tl.mixHeight
                        color: Style.panelAlt
                        Rectangle { width: parent.width; height: 1; color: Style.border }
                        Text {
                            x: 10
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Mix")
                            color: Style.text
                            font.pixelSize: Style.small
                            font.weight: Font.DemiBold
                        }
                        Text {
                            anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                            text: { timeline.masterVolume; return timeline.masterVolumeAt(program.position).toFixed(1) + " dB" + (timeline.masterAutomation() === "off" ? "" : "  ·  " + timeline.masterAutomation()) }
                            color: Style.textDim
                            font.pixelSize: Style.small
                        }
                    }
                }
                Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Style.border }
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                Flickable {
                    id: lanes
                    objectName: "timelineLanes"
                    anchors { fill: parent; rightMargin: vZoomBar.width }
                    clip: true
                    interactive: false
                    boundsBehavior: Flickable.StopAtBounds
                    contentWidth: Math.max(width, (timeline.duration + Math.max(300, timeline.fps * 60)) * tl.ppf)
                    contentHeight: Math.max(height, tl.lanesHeight + tl.busHeight + tl.mixHeight + 24)


                    // The caption track: a block per caption; click to pick,
                    // drag to move, drag an edge to trim, double-click to edit.
                    Rectangle {
                        visible: tl.captionHeight > 0
                        width: lanes.contentWidth
                        height: tl.captionHeight
                        color: Style.gray(0.110)
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.gray(0.094) }
                        Repeater {
                            model: timeline.captions
                            Rectangle {
                                id: captionBlock
                                required property var modelData
                                property real moveFrames: 0
                                property real headFrames: 0
                                property real tailFrames: 0
                                readonly property bool picked: Ui.selectedCaption === modelData.id
                                x: (modelData.start + moveFrames + headFrames) * tl.ppf
                                y: 2
                                width: Math.max(3, (modelData.duration - headFrames + tailFrames) * tl.ppf)
                                height: tl.captionHeight - 4
                                radius: 2
                                color: picked ? "#b8c8de" : "#8fa0b8"
                                border.color: picked ? "white" : "#5d6b7e"
                                clip: true
                                Text {
                                    x: 4
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width - 8
                                    text: captionBlock.modelData.text.replace(/\n/g, " ")
                                    color: "#14181e"
                                    font.pixelSize: Style.small
                                    elide: Text.ElideRight
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    preventStealing: true
                                    hoverEnabled: true
                                    property real pressX
                                    property string mode: ""
                                    cursorShape: mode === "head" || mode === "tail" ? Qt.SizeHorCursor
                                               : containsMouse && (mouseX < 6 || mouseX > width - 6) ? Qt.SizeHorCursor : Qt.ArrowCursor
                                    onPressed: (event) => {
                                        Ui.activePanel = "timeline"
                                        Ui.selectedCaption = captionBlock.modelData.id
                                        pressX = mapToItem(lanes.contentItem, event.x, 0).x
                                        mode = event.x < 6 ? "head" : event.x > width - 6 ? "tail" : "move"
                                    }
                                    onPositionChanged: (event) => {
                                        if (!pressed)
                                            return
                                        const d = Math.round((mapToItem(lanes.contentItem, event.x, 0).x - pressX) / tl.ppf)
                                        const c = captionBlock.modelData
                                        if (mode === "move")
                                            captionBlock.moveFrames = Math.max(-c.start, d)
                                        else if (mode === "head")
                                            captionBlock.headFrames = Math.max(-c.start, Math.min(c.duration - 1, d))
                                        else
                                            captionBlock.tailFrames = Math.max(1 - c.duration, d)
                                    }
                                    onReleased: {
                                        const c = captionBlock.modelData
                                        const start = c.start + captionBlock.moveFrames + captionBlock.headFrames
                                        const duration = c.duration - captionBlock.headFrames + captionBlock.tailFrames
                                        if (start !== c.start || duration !== c.duration)
                                            timeline.setCaption(c.id, start, duration, c.text)
                                        else if (mode === "move")
                                            program.seek(c.start)
                                        captionBlock.moveFrames = captionBlock.headFrames = captionBlock.tailFrames = 0
                                        mode = ""
                                    }
                                    onDoubleClicked: {
                                        Ui.showPanel("text")
                                        Ui.captionEditRequested(captionBlock.modelData.id)
                                    }
                                }
                            }
                        }
                    }
                    Repeater {
                        model: tl.tracks
                        Rectangle {
                            required property var modelData
                            required property int index
                            y: tl.rowY(index)
                            width: lanes.contentWidth
                            height: tl.heightOf(index)
                            color: index % 2 ? Style.gray(0.122) : Style.gray(0.129)
                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.gray(0.094) }
                            Rectangle {
                                visible: modelData.locked
                                anchors.fill: parent
                                color: Style.light ? "#0c000000" : "#08ffffff"
                            }
                        }
                    }
                    Rectangle {
                        y: tl.dividerY
                        width: lanes.contentWidth
                        height: tl.dividerHeight
                        color: Style.window
                    }
                    Rectangle {
                        visible: timeline.inPoint >= 0 || timeline.outPoint >= 0
                        x: Math.max(0, timeline.inPoint) * tl.ppf
                        width: Math.max(1, (timeline.outPoint >= 0 ? timeline.outPoint : timeline.duration) * tl.ppf - x)
                        height: tl.lanesHeight
                        color: Qt.alpha(Style.accent, 0.04)
                    }
                    Repeater {
                        model: timeline.markers
                        Rectangle {
                            required property var modelData
                            x: modelData.frame * tl.ppf
                            width: 1
                            height: tl.lanesHeight
                            color: Qt.alpha(Style.markerColor(modelData.color), 0.45)
                        }
                    }

                    // Empty lane: deselect, Track Select Forward, Hand.
                    MouseArea {
                        width: lanes.contentWidth
                        height: lanes.contentHeight
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        hoverEnabled: Ui.tool === "razor"
                        cursorShape: Ui.tool === "hand" ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : Qt.ArrowCursor
                        property real pressGlobalX
                        property real pressGlobalY
                        property real startX
                        property real startY
                        onPressed: (event) => {
                            Ui.activePanel = "timeline"
                            Ui.activeMonitor = "program"
                            Ui.selectedTransition = null
                            const g = mapToGlobal(event.x, event.y)
                            pressGlobalX = g.x
                            pressGlobalY = g.y
                            startX = lanes.contentX
                            startY = lanes.contentY
                            if (event.button === Qt.RightButton) {
                                tl.menuFrame = tl.frameAt(event.x)
                                tl.menuTrack = timeline.trackAtRow(tl.rowAt(event.y))
                                // Right-click in a gap between clips picks it and
                                // offers Ripple Delete alone, as Premiere does.
                                const gap = event.y < tl.lanesHeight ? timeline.gapAt(tl.menuTrack, tl.menuFrame) : ({})
                                if (gap.end !== undefined && gap.start < tl.menuFrame) {
                                    timeline.clearSelection()
                                    Ui.selectedGap = { track: tl.menuTrack, row: tl.rowAt(event.y), start: gap.start, end: gap.end }
                                    gapMenu.popup()
                                } else {
                                    laneMenu.popup()
                                }
                                return
                            }
                            if (Ui.tool === "zoom") {
                                marqueeStart = Qt.point(event.x, event.y)
                                return
                            }
                            if (Ui.tool === "trackForward" || Ui.tool === "trackBackward") {
                                const track = timeline.trackAtRow(tl.rowAt(event.y))
                                const only = (event.modifiers & Qt.ShiftModifier) ? -1 : track
                                if (Ui.tool === "trackForward")
                                    timeline.selectForward(tl.frameAt(event.x), only)
                                else
                                    timeline.selectBackward(tl.frameAt(event.x), only)
                            } else if (Ui.tool !== "hand") {
                                if (!(event.modifiers & Qt.ShiftModifier))
                                    timeline.clearSelection()
                                // A plain click between two clips picks the gap.
                                Ui.selectedGap = null
                                if (!(event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) && event.y < tl.lanesHeight) {
                                    const row = tl.rowAt(event.y)
                                    const track = timeline.trackAtRow(row)
                                    const gap = timeline.gapAt(track, tl.frameAt(event.x))
                                    if (gap.end !== undefined)
                                        Ui.selectedGap = { track: track, row: row, start: gap.start, end: gap.end }
                                }
                                marqueeStart = Qt.point(event.x, event.y)
                                tl.marquee = Qt.rect(event.x, event.y, 0, 0)
                            }
                        }
                        property point marqueeStart
                        onReleased: (event) => {
                            if (Ui.tool === "zoom") {
                                // Zoom tool: a marquee fills the view with its
                                // stretch of time; a click zooms in on the
                                // point, Alt-click out.
                                const m = tl.marquee
                                tl.marquee = Qt.rect(0, 0, 0, 0)
                                if (m.width > 3)
                                    tl.zoomToRange(tl.frameAt(m.x), tl.frameAt(m.x + m.width))
                                else
                                    tl.zoomBy((event.modifiers & Qt.AltModifier) ? 1 / 1.6 : 1.6, event.x - lanes.contentX)
                                return
                            }
                            if (tl.marquee.width > 3 || tl.marquee.height > 3) {
                                const m = tl.marquee
                                timeline.selectRange(tl.frameAt(m.x), tl.frameAt(m.x + m.width), tl.rowAt(m.y), tl.rowAt(m.y + m.height),
                                                     (event.modifiers & Qt.ShiftModifier) !== 0)
                            }
                            tl.marquee = Qt.rect(0, 0, 0, 0)
                        }
                        onPositionChanged: (event) => {
                            if (Ui.tool === "razor")
                                tl.razorX = -1
                            if (pressed && Ui.tool !== "hand" && Ui.tool !== "trackForward" && Ui.tool !== "trackBackward") {
                                if (Math.abs(event.x - marqueeStart.x) > 3 || Math.abs(event.y - marqueeStart.y) > 3)
                                    Ui.selectedGap = null
                                tl.marquee = Qt.rect(Math.min(marqueeStart.x, event.x), Math.min(marqueeStart.y, event.y),
                                                     Math.abs(event.x - marqueeStart.x), Math.abs(event.y - marqueeStart.y))
                                return
                            }
                            if (!pressed || Ui.tool !== "hand")
                                return
                            const g = mapToGlobal(event.x, event.y)
                            lanes.contentX = Math.max(0, Math.min(lanes.contentWidth - lanes.width, startX - (g.x - pressGlobalX)))
                            lanes.contentY = Math.max(0, Math.min(lanes.contentHeight - lanes.height, startY - (g.y - pressGlobalY)))
                        }
                    }

                    DropArea {
                        width: lanes.contentWidth
                        height: lanes.contentHeight
                        keys: ["a1edit/media"]
                        onEntered: (drag) => tl.updateDrop(drag.x, drag.y)
                        onPositionChanged: (drag) => tl.updateDrop(drag.x, drag.y)
                        onExited: tl.dropping = false
                        onDropped: (drop) => {
                            const media = Ui.dragMedia
                            const row = tl.rowAt(drop.y)
                            tl.dropping = false
                            if (!media)
                                return
                            Ui.activePanel = "timeline"
                            if (media.transition !== undefined)
                                return
                            timeline.placeMedia(media.mediaPath || media.path, tl.dropFrame, timeline.trackAtRow(row),
                                                (drop.modifiers & Qt.ControlModifier) !== 0, media.inUs, media.outUs, 0, media.streams || 0)
                            drop.accept()
                        }
                    }

                    Repeater {
                        model: timeline
                        delegate: TimelineClip { panel: tl }
                    }

                    // Show Track Keyframes: the track's volume line over its
                    // clips, so its points can be grabbed anywhere; presses
                    // away from the line go through to the clips.
                    Repeater {
                        model: tl.tracks
                        TrackKeyframes {
                            required property var modelData
                            required property int index
                            visible: modelData.video === false && modelData.keyframes === "track"
                            y: tl.rowY(index)
                            width: lanes.contentWidth
                            height: tl.heightOf(index)
                            panel: tl
                            track: modelData
                            z: 25
                        }
                    }

                    // The Mix track's lane: the master volume line; Ctrl-click
                    // (or the Pen) adds a point, drag moves one.
                    Repeater {
                        model: tl.submixRows
                        Item {
                            required property var modelData
                            required property int index
                            y: tl.lanesHeight + index * 34
                            width: lanes.contentWidth
                            height: 34
                            z: 25
                            Rectangle { anchors.fill: parent; color: Qt.alpha(Style.panelAlt, 0.45) }
                            Rectangle { width: parent.width; height: 1; color: Style.border }
                            TrackKeyframes {
                                objectName: "submixKeys" + index
                                anchors.fill: parent
                                panel: tl
                                track: ({ index: modelData.index, volume: modelData.volume, video: false })
                            }
                        }
                    }
                    Rectangle {
                        visible: tl.mixHeight > 0
                        y: tl.lanesHeight + tl.busHeight
                        width: lanes.contentWidth
                        height: tl.mixHeight
                        color: Qt.alpha(Style.panelAlt, 0.6)
                        Rectangle { width: parent.width; height: 1; color: Style.border }
                    }
                    TrackKeyframes {
                        objectName: "mixTrackKeys"
                        visible: tl.mixHeight > 0
                        y: tl.lanesHeight + tl.busHeight
                        width: lanes.contentWidth
                        height: tl.mixHeight
                        panel: tl
                        track: ({ index: -2, volume: timeline.masterVolume, video: false })
                        z: 25
                    }

                    Repeater {
                        model: tl.dropping ? tl.dropRows : []
                        Rectangle {
                            required property int modelData
                            x: tl.dropFrame * tl.ppf
                            y: tl.rowY(modelData) + 1
                            width: Math.max(2, tl.dropLength * tl.ppf)
                            height: tl.heightOf(modelData) - 2
                            radius: Math.min(3, theme.radius)
                            color: Qt.alpha(tl.tracks[modelData].video ? Style.videoClip : Style.audioClip, 0.55)
                            border.color: "white"
                            z: 30
                        }
                    }

                    // The picked gap: light gray, as Premiere shows it, ready
                    // for Delete or the right-click Ripple Delete.
                    Rectangle {
                        readonly property var gap: Ui.selectedGap
                        visible: gap !== null && gap.row < tl.tracks.length
                        x: gap ? gap.start * tl.ppf : 0
                        y: gap ? tl.rowY(gap.row) + 1 : 0
                        width: gap ? (gap.end - gap.start) * tl.ppf : 0
                        height: gap ? tl.heightOf(gap.row) - 2 : 0
                        color: Style.light ? "#9a9a9a" : "#c4c4c4"
                        radius: 2
                        z: 20
                    }
                    // Alt- and Ctrl-drags: where the copies or inserted clips land.
                    Repeater {
                        model: tl.dragGhosts
                        Rectangle {
                            required property var modelData
                            x: modelData.x
                            y: modelData.y
                            width: modelData.w
                            height: modelData.h
                            radius: 2
                            color: Qt.rgba(1, 1, 1, 0.12)
                            border.color: "white"
                            border.width: 1
                            z: 40
                        }
                    }
                    // Insert point: a line through the tracks with Premiere's
                    // triangles at the top and bottom.
                    Item {
                        visible: tl.dragInsert && tl.dragGhosts.length > 0
                        x: tl.dragGhosts.length > 0 ? Math.min(...tl.dragGhosts.map(g => g.x)) : 0
                        width: 1
                        height: tl.lanesHeight
                        z: 41
                        Rectangle { width: 1; height: parent.height; color: "white" }
                        Canvas {
                            x: -6; y: 0; width: 13; height: 8
                            onPaint: { const c = getContext("2d"); c.reset(); c.fillStyle = "white"; c.beginPath(); c.moveTo(0, 0); c.lineTo(13, 0); c.lineTo(6.5, 8); c.closePath(); c.fill() }
                        }
                        Canvas {
                            x: -6; y: parent.height - 8; width: 13; height: 8
                            onPaint: { const c = getContext("2d"); c.reset(); c.fillStyle = "white"; c.beginPath(); c.moveTo(0, 8); c.lineTo(13, 8); c.lineTo(6.5, 0); c.closePath(); c.fill() }
                        }
                    }
                    Rectangle {
                        visible: tl.marquee.width > 0 || tl.marquee.height > 0
                        x: tl.marquee.x
                        y: tl.marquee.y
                        width: tl.marquee.width
                        height: tl.marquee.height
                        color: Qt.alpha(Style.accent, 0.12)
                        border.color: Style.accent
                        z: 45
                    }
                    Rectangle {
                        visible: Ui.tool === "razor" && tl.razorX >= 0
                        x: tl.razorX
                        width: 1
                        height: tl.lanesHeight
                        color: "white"
                        z: 40
                    }
                    Rectangle {
                        x: program.position * tl.ppf
                        width: 1
                        height: lanes.contentHeight
                        color: Style.accent
                        z: 50
                    }
                }

                // Pinch on a trackpad or touch screen zooms the time ruler
                // about the fingers.
                PinchHandler {
                    target: null
                    property real startPpf: 1
                    onActiveChanged: if (active) startPpf = tl.ppf
                    onActiveScaleChanged: if (active) tl.zoomBy(startPpf * activeScale / tl.ppf, Math.max(0, Math.min(lanes.width, centroid.position.x)))
                }
                MouseArea {
                    anchors.fill: lanes
                    acceptedButtons: Qt.NoButton
                    onWheel: (wheel) => {
                        const pixel = wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0
                        const across = prefs.timelineMouseScroll !== "vertical"
                        // Horizontal scrolling (Windows): Ctrl scrolls up and
                        // down instead; Alt zooms. Vertical (macOS): Ctrl and
                        // Alt zoom.
                        const ctrlVertical = across && (wheel.modifiers & Qt.ControlModifier) && !(wheel.modifiers & Qt.AltModifier)
                        if (ctrlVertical && !pixel) {
                            lanes.contentY = Math.max(0, Math.min(lanes.contentHeight - lanes.height, lanes.contentY - (wheel.angleDelta.y || wheel.angleDelta.x)))
                        } else if (wheel.modifiers & (Qt.AltModifier | Qt.ControlModifier)) {
                            // A trackpad zooms in proportion to the swipe; a wheel a step a notch.
                            tl.zoomBy(pixel ? Math.exp(wheel.pixelDelta.y * 0.01) : wheel.angleDelta.y > 0 ? 1.25 : 0.8, wheel.x)
                        } else if (pixel) {
                            // A trackpad scrolls both ways at once, one to one, as native views do.
                            lanes.contentX = Math.max(0, Math.min(lanes.contentWidth - lanes.width, lanes.contentX - wheel.pixelDelta.x))
                            lanes.contentY = Math.max(0, Math.min(lanes.contentHeight - lanes.height, lanes.contentY - wheel.pixelDelta.y))
                        } else if (wheel.angleDelta.x === 0 && ((wheel.modifiers & Qt.ShiftModifier) !== 0) === across) {
                            // Timeline Mouse Scrolling: the plain wheel goes
                            // across (Shift: up and down), or the other way round.
                            lanes.contentY = Math.max(0, Math.min(lanes.contentHeight - lanes.height, lanes.contentY - wheel.angleDelta.y))
                        } else {
                            const delta = wheel.angleDelta.x !== 0 ? wheel.angleDelta.x : wheel.angleDelta.y
                            lanes.contentX = Math.max(0, Math.min(lanes.contentWidth - lanes.width, lanes.contentX - delta))
                        }
                    }
                }

                // The vertical zoom scroll bar: drag the bar to scroll the
                // tracks, its round ends to make every track taller or shorter.
                Item {
                    id: vZoomBar
                    anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
                    width: 16
                    readonly property real total: Math.max(1, lanes.contentHeight)
                    readonly property real knob: 13
                    readonly property real room: height - knob
                    Rectangle { anchors.horizontalCenter: parent.horizontalCenter; width: 6; height: parent.height; radius: 3; color: Style.gray(0.15) }
                    Rectangle {
                        id: vThumb
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: lanes.contentY / vZoomBar.total * vZoomBar.room
                        height: Math.max(vZoomBar.knob * 2, Math.min(1, lanes.height / vZoomBar.total) * vZoomBar.room + vZoomBar.knob)
                        width: 12
                        radius: 6
                        color: vThumbMouse.pressed || vThumbMouse.containsMouse ? Style.gray(0.50) : Style.gray(0.42)
                        MouseArea {
                            id: vThumbMouse
                            anchors { fill: parent; topMargin: vZoomBar.knob; bottomMargin: vZoomBar.knob }
                            hoverEnabled: true
                            preventStealing: true
                            property real pressY
                            property real startContent
                            onPressed: (event) => { pressY = mapToItem(vZoomBar, 0, event.y).y; startContent = lanes.contentY }
                            onPositionChanged: (event) => {
                                if (!pressed)
                                    return
                                const dy = mapToItem(vZoomBar, 0, event.y).y - pressY
                                lanes.contentY = Math.max(0, Math.min(lanes.contentHeight - lanes.height, startContent + dy / vZoomBar.room * vZoomBar.total))
                            }
                        }
                        Repeater {
                            model: [0, 1]
                            Rectangle {
                                required property int modelData
                                objectName: "trackZoomKnob" + modelData
                                y: modelData === 0 ? 0 : vThumb.height - height
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: vZoomBar.knob; height: vZoomBar.knob; radius: width / 2
                                color: Style.gray(0.13)
                                border.width: 2
                                border.color: vKnobMouse.pressed || vKnobMouse.containsMouse ? Style.strong : Style.text
                                MouseArea {
                                    id: vKnobMouse
                                    anchors { fill: parent; margins: -3 }
                                    hoverEnabled: true
                                    preventStealing: true
                                    cursorShape: Qt.SizeVerCursor
                                    property real pressY
                                    onPressed: (event) => { pressY = mapToItem(vZoomBar, 0, event.y).y; tl.zoomScale = 1 }
                                    onPositionChanged: (event) => {
                                        if (!pressed)
                                            return
                                        const dy = mapToItem(vZoomBar, 0, event.y).y - pressY
                                        // A shorter bar shows fewer, taller tracks.
                                        tl.zoomScale = Math.pow(1.01, modelData === 1 ? -dy : dy)
                                    }
                                    onReleased: tl.commitZoomScale()
                                    onCanceled: tl.commitZoomScale()
                                    onDoubleClicked: {
                                        for (const t of tl.tracks)
                                            if (t.height > 0)
                                                timeline.setTrackHeight(t.index, 0)
                                        prefs.set("timelineTrackHeight", 44)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    
        // Premiere's zoom scroll bar: drag the bar to scroll, its round ends
        // to zoom.
        Item {
            id: zoomBar
            Layout.fillWidth: true
            Layout.preferredHeight: 16
            Layout.leftMargin: tl.headerWidth
            readonly property real total: Math.max(1, lanes.contentWidth)
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 6; radius: 3; color: Style.gray(0.15) }
            Rectangle {
                id: thumb
                x: lanes.contentX / zoomBar.total * zoomBar.width
                width: Math.max(24, lanes.width / zoomBar.total * zoomBar.width)
                anchors.verticalCenter: parent.verticalCenter
                height: 12
                radius: 6
                color: thumbMouse.pressed || thumbMouse.containsMouse ? Style.gray(0.50) : Style.gray(0.42)
                MouseArea {
                    id: thumbMouse
                    hoverEnabled: true
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8
                    property real pressX
                    property real startContent
                    onPressed: (event) => { pressX = mapToItem(zoomBar, event.x, 0).x; startContent = lanes.contentX }
                    onPositionChanged: (event) => {
                        const dx = mapToItem(zoomBar, event.x, 0).x - pressX
                        lanes.contentX = Math.max(0, Math.min(lanes.contentWidth - lanes.width, startContent + dx / zoomBar.width * zoomBar.total))
                    }
                }
                Repeater {
                    model: [0, 1]
                    Rectangle {
                        required property int modelData
                        x: modelData === 0 ? -5 : thumb.width - 9
                        anchors.verticalCenter: parent.verticalCenter
                        width: 13; height: 13; radius: 6.5
                        color: Style.gray(0.13)
                        border.color: handleMouse.pressed || handleMouse.containsMouse ? Style.strong : Style.text
                        border.width: 2
                        MouseArea {
                            id: handleMouse
                            hoverEnabled: true
                            anchors.fill: parent
                            anchors.margins: -3
                            cursorShape: Qt.SizeHorCursor
                            preventStealing: true
                            property real pressX
                            property real startWidth
                            property real startPpf
                            onPressed: (event) => {
                                pressX = mapToItem(zoomBar, event.x, 0).x
                                startWidth = thumb.width
                                startPpf = tl.ppf
                            }
                            onPositionChanged: (event) => {
                                const dx = mapToItem(zoomBar, event.x, 0).x - pressX
                                const width = Math.max(24, startWidth + (modelData === 1 ? dx : -dx))
                                // A narrower bar shows less of the sequence: zoom in.
                                tl.zoomBy(startPpf * startWidth / width / tl.ppf, modelData === 1 ? 0 : lanes.width)
                            }
                        }
                    }
                }
            }
        }
}

    Rectangle {
        visible: tl.hint !== ""
        x: tl.hintAt.x
        y: tl.hintAt.y
        width: hintText.implicitWidth + 16
        height: hintText.implicitHeight + 8
        radius: 2
        color: Style.light ? "#f2f2f2" : "#4b4b4b"
        border.color: Style.light ? "#a0a0a0" : "#5a5a5a"
        z: 100
        Text {
            id: hintText
            anchors.centerIn: parent
            text: tl.hint
            color: Style.light ? "#111111" : "#ececec"
            font.pixelSize: Style.body
            font.features: { "tnum": 1 }
        }
    }

    property rect marquee: Qt.rect(0, 0, 0, 0)
    property real menuFrame: 0
    property int menuTrack: -1

    // The clip's right-click menu, in Premiere's order. Rows that only mean
    // something for one kind of clip (frame holds on video, gain on audio)
    // appear only for it, as Premiere's do.
    readonly property var menuData: menuClip > 0 ? timeline.clip(menuClip) : ({})
    readonly property bool menuVideo: menuData.isVideo === true
    readonly property bool menuAudio: menuClip > 0 && menuData.isVideo === false
    readonly property bool menuMedia: menuData.kind === "media"
    component VItem: PMenuItem { visible: tl.menuVideo; height: visible ? implicitHeight : 0 }
    component AItem: PMenuItem { visible: tl.menuAudio; height: visible ? implicitHeight : 0 }
    component VSeparator: PMenuSeparator { visible: tl.menuVideo; height: visible ? implicitHeight : 0 }
    component ASeparator: PMenuSeparator { visible: tl.menuAudio; height: visible ? implicitHeight : 0 }
    PMenu {
        id: clipMenu
        PMenuItem { command: "edit.cut" }
        PMenuItem { command: "edit.copy" }
        PMenuItem { command: "edit.pasteAttributes" }
        PMenuItem { command: "edit.removeAttributes" }
        PMenuItem { command: "edit.clear" }
        PMenuItem { command: "edit.rippleDelete" }
        PMenuSeparator {}
        PMenuItem { command: "edit.editOriginal" }
        AItem { command: "clip.editInAudioEditor" }
        PMenu {
            title: qsTr("Audio Processing")
            PMenuItem { command: "clip.processAudio" }
            PMenuItem { command: "clip.repeatAudioProcess" }
            PMenuItem { command: "clip.normalizeAudio" }
            PMenuItem { command: "clip.reverseAudio" }
            PMenuItem { command: "clip.truncateSilence" }
            PMenuItem { command: "clip.applyAudioEffects" }
            PMenuItem { command: "clip.analyzeAudio" }
        }
        PMenu {
            title: qsTr("Replace With Clip")
            PMenuItem { command: "clip.replaceFromSource" }
            PMenuItem { command: "clip.replaceFromSourceMatch" }
            PMenuItem { command: "clip.replaceFromBin" }
        }
        PMenuItem { command: "clip.renderReplace" }
        PMenuItem { command: "clip.renderReplaceEffects" }
        PMenuItem { command: "clip.restoreUnrendered" }
        PMenuItem { command: "clip.restoreCaptions"; visible: tl.menuData.kind === "title"; height: visible ? implicitHeight : 0 }
        PMenuItem { command: "sequence.joinThroughEdits"; visible: timeline.throughEditCount(timeline.selection) > 0; height: visible ? implicitHeight : 0 }
        PMenuSeparator {}
        PMenuItem { command: "edit.duplicate" }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Enable")
            checkable: true
            checked: tl.menuData.enabled === true
            onTriggered: timeline.setClipValue(timeline.selection, "enabled", checked)
        }
        // Unlink on a linked clip, Link on a selection that can be.
        PMenuItem { command: "clip.unlink"; visible: tl.menuData.link !== 0 || !Ui.commandEnabled("clip.link"); height: visible ? implicitHeight : 0 }
        PMenuItem { command: "clip.link"; visible: tl.menuData.link === 0 && Ui.commandEnabled("clip.link"); height: visible ? implicitHeight : 0 }
        PMenuItem { command: "clip.group" }
        PMenuItem { command: "clip.ungroup" }
        PMenuItem { command: "clip.synchronize" }
        PMenuItem { command: "clip.mergeClips" }
        PMenuItem { command: "clip.nest" }
        VItem { command: "sequence.makeSubsequence" }
        PMenu {
            title: qsTr("Multi-Camera")
            PMenuItem { command: "clip.multicamEnable"; checkable: true; checked: timeline.selection.some(id => timeline.multicamEnabled(id)) }
            PMenuItem { command: "clip.multicamFlatten" }
        }
        PMenuSeparator {}
        PMenu {
            title: qsTr("Label")
            Repeater {
                model: Style.labels
                PMenuItem {
                    required property var modelData
                    required property int index
                    text: modelData.name
                    onTriggered: timeline.setClipValue(timeline.selection, "label", index)
                }
            }
            PMenuSeparator {}
            PMenuItem { text: qsTr("Default"); onTriggered: timeline.setClipValue(timeline.selection, "label", -1) }
        }
        PMenuSeparator {}
        PMenuItem { command: "clip.speed" }
        VItem { command: "clip.sceneDetect" }
        PMenuSeparator { visible: tl.menuMedia; height: visible ? implicitHeight : 0 }
        // Ignore Transcript: the clip's words stay out of the Text panel's
        // transcript and the captions made from it.
        PMenuItem {
            objectName: "clipMenuIgnoreTranscript"
            visible: tl.menuMedia
            height: visible ? implicitHeight : 0
            text: qsTr("Ignore Transcript")
            checkable: true
            checked: tl.menuData.ignoreTranscript === true
            onTriggered: timeline.setClipValue(timeline.selection, "ignoreTranscript", checked)
        }
        ASeparator {}
        AItem { command: "clip.audioGain" }
        AItem { command: "clip.audioChannels" }
        AItem { command: "clip.bypassAudioEffects" }
        AItem { command: "clip.autoEqSpeech" }
        AItem { command: "clip.copyAudioEffectChain" }
        AItem { command: "clip.pasteAudioEffectChain" }
        PMenu {
            title: qsTr("Channel Mode")
            enabled: tl.menuAudio
            Repeater {
                model: [qsTr("Stereo"), qsTr("Left Channel Only"), qsTr("Right Channel Only"), qsTr("Mono (Mix Both)"), qsTr("Swap Channels")]
                PMenuItem {
                    required property string modelData
                    required property int index
                    text: modelData
                    checkable: true
                    checked: (timeline.clip(tl.menuClip).channels || 0) === index
                    onTriggered: timeline.setClipValue(timeline.selection.filter(id => !timeline.clipIsVideo(id)), "channels", index)
                }
            }
        }
        AItem { command: "clip.breakoutMono" }
        AItem { objectName: "clipMenuCrosstalk"; command: "clip.separateCrosstalk" }
        AItem {
            objectName: "clipMenuAutoTag"
            text: qsTr("Auto-Tag Audio Types")
            onTriggered: autoTagger.tag(timeline.selection.filter(id => !timeline.clipIsVideo(id)))
        }
        PMenu {
            title: qsTr("Enhance Audio")
            enabled: tl.menuAudio
            PMenuItem {
                objectName: "clipMenuEnhance"
                text: qsTr("Enhance Speech")
                onTriggered: { soundTools.active = true; soundTools.item.enhance(soundTools.item.enhanceMix) }
            }
            PMenuItem {
                text: qsTr("Remove Enhance Speech")
                onTriggered: { soundTools.active = true; soundTools.item.unenhance() }
            }
        }
        // Remix (music clips): to a new length, from Essential Sound's Duration.
        PMenu {
            title: qsTr("Remix")
            enabled: tl.menuAudio
            PMenuItem {
                objectName: "clipMenuRemix"
                text: qsTr("Remix to Duration…")
                onTriggered: {
                    const id = tl.menuClip
                    const c = timeline.clip(id)
                    prompt.ask(qsTr("Remix to Duration (seconds)"), (c.length / timeline.fps).toFixed(1), (text) => {
                        const seconds = parseFloat(text)
                        if (seconds > 0 && !timeline.remix(id, Math.round(seconds * timeline.fps)))
                            Ui.toast(qsTr("This clip can't be remixed: Remix needs music at least a few seconds long."))
                    })
                }
            }
        }
        VSeparator {}
        VItem { command: "clip.frameHoldOptions" }
        VItem { command: "clip.addFrameHold" }
        VItem { command: "clip.insertFrameHold" }
        VItem { command: "clip.fieldOptions" }
        PMenu {
            title: qsTr("Time Interpolation")
            enabled: tl.menuVideo
            Repeater {
                model: [qsTr("Frame Sampling"), qsTr("Frame Blending"), qsTr("Optical Flow")]
                PMenuItem {
                    required property string modelData
                    required property int index
                    text: modelData
                    checkable: true
                    checked: (timeline.clip(tl.menuClip).interpolation || 0) === index
                    onTriggered: timeline.setClipValue(timeline.selection.filter(i => timeline.clipIsVideo(i)), "interpolation", index)
                }
            }
        }
        VItem {
            command: "clip.scaleToFrame"
            checkable: true
            checked: { const c = tl.menuData; return c.fit === undefined ? false : c.fit < 0 ? prefs.mediaScaling === "fit" : c.fit === 1 }
        }
        VItem { command: "clip.setToFrame" }
        VItem { command: "clip.fitToFrame" }
        VItem { command: "clip.fillFrame" }
        // Adjustment Layer: a synthetic item (matte, title, bars...) works
        // as an adjustment layer, its effects on everything below.
        VItem {
            objectName: "clipMenuAdjustment"
            readonly property var menuData: tl.menuClip > 0 ? timeline.clip(tl.menuClip) : ({})
            enabled: menuData.isVideo === true && menuData.kind !== "media" && menuData.kind !== "sequence" && menuData.kind !== "adjustment"
            text: qsTr("Adjustment Layer")
            checkable: true
            checked: menuData.kind === "adjustment" || (!!menuData.item && menuData.item.adjustmentLayer === true)
            onTriggered: timeline.setItemSettings(tl.menuClip, { adjustmentLayer: checked })
        }
        PMenuSeparator {}
        PMenuItem { command: "file.linkMedia" }
        PMenuItem {
            enabled: tl.menuMedia
            text: qsTr("Make Offline…")
            onTriggered: mediaPool.makeOffline(timeline.selection.map(id => timeline.clip(id)).filter(c => c.kind === "media").map(c => c.path))
        }
        PMenuSeparator {}
        PMenuItem { command: "clip.rename" }
        PMenuItem { command: "clip.makeSubclip" }
        PMenuItem { command: "clip.revealInProject" }
        PMenuItem {
            enabled: tl.menuMedia
            text: Qt.platform.os === "osx" ? qsTr("Reveal in Finder…") : Qt.platform.os === "windows" ? qsTr("Reveal in Explorer…") : qsTr("Reveal in File Manager…")
            onTriggered: { const path = timeline.clip(tl.menuClip).path; Qt.openUrlExternally("file://" + path.substring(0, path.lastIndexOf("/"))) }
        }
        PMenuItem { command: "file.propertiesSelection" }
        PMenu {
            title: qsTr("Show Clip Keyframes")
            PMenuItem {
                text: timeline.clipIsVideo(tl.menuClip) ? qsTr("Opacity") : qsTr("Volume")
                checkable: true
                checked: { const t = tl.tracks.find(t => t.index === timeline.clip(tl.menuClip).track); return !t || t.keyframes === "" }
                onTriggered: timeline.setTrackKeyframes(timeline.clip(tl.menuClip).track, "")
            }
            PMenuItem {
                objectName: "showTimeRemapping"
                visible: timeline.clipIsVideo(tl.menuClip)
                text: qsTr("Time Remapping > Speed")
                checkable: true
                checked: { const t = tl.tracks.find(t => t.index === timeline.clip(tl.menuClip).track); return t !== undefined && t.keyframes === "timeRemap" }
                onTriggered: timeline.setTrackKeyframes(timeline.clip(tl.menuClip).track, "timeRemap")
            }
            PMenuItem {
                text: qsTr("None")
                checkable: true
                checked: { const t = tl.tracks.find(t => t.index === timeline.clip(tl.menuClip).track); return t !== undefined && t.keyframes === "none" }
                onTriggered: timeline.setTrackKeyframes(timeline.clip(tl.menuClip).track, "none")
            }
        }
        PMenuSeparator {}
        PMenuItem { command: "clip.openInSource" }
        PMenuItem { command: "clip.interpret" }
        PMenuItem { command: "edit.selectMatching" }
        PMenuItem { command: "clip.removeTransitions" }
        PMenuItem { command: "sequence.renderSelection" }
        PMenuItem { text: qsTr("Add Clip Marker"); onTriggered: timeline.addClipMarker(tl.menuClip, program.position) }
        PMenuItem { command: "window.effectControls" }
    }
    // Essential Sound's tools for the clip menu's Enhance Audio, made on
    // first use; it works on the selection, as the panel does.
    Loader { id: soundTools; active: false; visible: false; sourceComponent: Component { EssentialSound { visible: false } } }

    PMenu {
        id: gapMenu
        PMenuItem {
            objectName: "gapRippleDelete"
            text: qsTr("Ripple Delete")
            onTriggered: {
                const gap = Ui.selectedGap
                if (gap)
                    timeline.rippleDeleteGap(gap.track, gap.start)
                Ui.selectedGap = null
            }
        }
    }
    PMenu {
        id: laneMenu
        PMenuItem {
            text: qsTr("Ripple Delete")
            onTriggered: timeline.rippleDeleteGap(tl.menuTrack, tl.menuFrame)
        }
        PMenuItem { text: qsTr("Paste"); enabled: timeline.hasClipboard(); onTriggered: timeline.paste(tl.menuFrame, false) }
        PMenuItem { text: qsTr("Add Marker"); onTriggered: timeline.addMarker(tl.menuFrame) }
        PMenuSeparator {}
        PMenuItem { command: "sequence.addVideoTrack" }
        PMenuItem { command: "sequence.addAudioTrack" }
        PMenuItem { command: "sequence.addTracks" }
        PMenuItem { command: "sequence.deleteTracks" }
        PMenuItem { command: "sequence.deleteEmptyTracks" }
        PMenuSeparator {}
        PMenuItem { command: "sequence.joinThroughEdits" }
    }

    function openSequenceMenu() { sequenceMenu.popup() }
    PMenu {
        id: sequenceMenu
        PMenuItem { command: "sequence.settings" }
        PMenuItem { command: "sequence.rename" }
        PMenuItem { command: "sequence.duplicate" }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Close"); enabled: timeline.openSequences.length > 1; onTriggered: timeline.closeSequence(timeline.activeSequence) }
        PMenuItem {
            text: qsTr("Close Others in Panel Group")
            enabled: timeline.openSequences.length > 1
            onTriggered: {
                const keep = timeline.activeSequence
                for (const s of timeline.openSequences.slice())
                    if (s.id !== keep)
                        timeline.closeSequence(s.id)
            }
        }
        PMenuSeparator {}
        PMenuItem { command: "sequence.workAreaBar"; checkable: true; checked: prefs.timelineWorkArea }
        PMenuItem {
            objectName: "audioUnits"
            text: qsTr("Show Audio Time Units")
            checkable: true
            checked: timeline.audioUnits
            onTriggered: timeline.setAudioUnits(checked)
        }
        PMenuItem {
            objectName: "rulerNumbers"
            text: qsTr("Time Ruler Numbers")
            checkable: true
            checked: prefs.timelineRulerNumbers !== false
            onTriggered: prefs.set("timelineRulerNumbers", checked)
        }
        PMenuSeparator {}
        // The waveform and track-height options, which Premiere keeps here
        // rather than under the wrench.
        PMenuItem { text: qsTr("Rectified Audio Waveforms"); checkable: true; checked: prefs.timelineRectified; onTriggered: prefs.set("timelineRectified", checked) }
        PMenuItem { text: qsTr("Logarithmic Waveform Scaling"); checkable: true; checked: prefs.timelineLogWaveforms; onTriggered: prefs.set("timelineLogWaveforms", checked) }
        PMenuItem { text: qsTr("Dynamic Waveforms"); checkable: true; checked: prefs.timelineDynamicWaveforms; onTriggered: prefs.set("timelineDynamicWaveforms", checked) }
        PMenuItem { text: qsTr("Show Clipping in Waveforms"); checkable: true; checked: prefs.timelineShowClipping; onTriggered: prefs.set("timelineShowClipping", checked) }
        PMenu {
            title: qsTr("Audio Clip View")
            PMenuItem { text: qsTr("Waveform"); checkable: true; checked: prefs.timelineAudioView === "waveform"; onTriggered: prefs.set("timelineAudioView", "waveform") }
            PMenuItem { text: qsTr("Spectrogram"); checkable: true; checked: prefs.timelineAudioView === "spectrogram"; onTriggered: prefs.set("timelineAudioView", "spectrogram") }
            PMenuItem { text: qsTr("Multi-view"); checkable: true; checked: prefs.timelineAudioView === "multi"; onTriggered: prefs.set("timelineAudioView", "multi") }
            PMenuSeparator {}
            PMenu {
                title: qsTr("Spectrogram Scale")
                Repeater {
                    model: [["linear", qsTr("Linear")], ["log", qsTr("Logarithmic")], ["mel", qsTr("Mel")], ["bark", qsTr("Bark")], ["erb", qsTr("ERB")]]
                    PMenuItem { required property var modelData; text: modelData[1]; checkable: true; checked: prefs.spectrogramScale === modelData[0]; onTriggered: prefs.set("spectrogramScale", modelData[0]) }
                }
            }
            PMenu {
                title: qsTr("Spectrogram Colors")
                Repeater {
                    model: [["color", qsTr("Color")], ["inferno", qsTr("Inferno")], ["gray", qsTr("Grayscale")], ["inverse", qsTr("Inverse Grayscale")]]
                    PMenuItem { required property var modelData; text: modelData[1]; checkable: true; checked: prefs.spectrogramScheme === modelData[0]; onTriggered: prefs.set("spectrogramScheme", modelData[0]) }
                }
            }
            PMenu {
                title: qsTr("Spectrogram Window Size")
                Repeater {
                    model: [[1024, qsTr("1024 (sharper in time)")], [2048, qsTr("2048")], [4096, qsTr("4096 (sharper in frequency)")]]
                    PMenuItem { required property var modelData; text: modelData[1]; checkable: true; checked: prefs.spectrogramSize === modelData[0]; onTriggered: prefs.set("spectrogramSize", modelData[0]) }
                }
            }
            PMenu {
                title: qsTr("Spectrogram Range")
                Repeater {
                    model: [60, 80, 100, 120]
                    PMenuItem { required property var modelData; text: qsTr("%1 dB").arg(modelData); checkable: true; checked: prefs.spectrogramRange === modelData; onTriggered: prefs.set("spectrogramRange", modelData) }
                }
            }
        }
        PMenuItem { text: qsTr("Animate Track Height Changes"); checkable: true; checked: prefs.timelineAnimateHeights; onTriggered: prefs.set("timelineAnimateHeights", checked) }
        PMenuSeparator {}
        // The timeline's panel group, as the other panels' menus have it.
        PMenu {
            title: qsTr("Panel Group Settings")
            PMenuItem { text: qsTr("Maximize Panel Group"); checkable: true; checked: Ui.maximizedPanel === "timeline"; onTriggered: Ui.maximizedPanel = checked ? "timeline" : "" }
            PMenuItem { text: qsTr("Close Panel Group"); enabled: timeline.openSequences.length > 1; onTriggered: { const keep = timeline.activeSequence; for (const s of timeline.openSequences.slice()) if (s.id !== keep) timeline.closeSequence(s.id) } }
        }
    }

    PMenu {
        id: displayMenu
        component Toggle: PMenuItem {
            property string key
            checkable: true
            checked: prefs[key] === true
            onTriggered: prefs.set(key, checked)
        }
        // Premiere's list, in Premiere's order.
        Toggle { objectName: "showSourceNames"; key: "timelineSourceNames"; text: qsTr("Show Source Clip Name and Label") }
        PMenu {
            title: qsTr("Show Video Thumbnails")
            Repeater {
                model: [["none", qsTr("None")], ["head", qsTr("Video Head")], ["headTail", qsTr("Video Head and Tail")], ["continuous", qsTr("Continuous Video Thumbnails")]]
                PMenuItem {
                    required property var modelData
                    text: modelData[1]
                    checkable: true
                    checked: prefs.timelineThumbnails === modelData[0]
                    onTriggered: prefs.set("timelineThumbnails", modelData[0])
                }
            }
        }
        Toggle { key: "timelineBands"; text: qsTr("Show Video Keyframes") }
        Toggle { key: "timelineShowNames"; text: qsTr("Show Video Names") }
        Toggle { key: "timelineVideoFades"; text: qsTr("Show Video Fade Handles") }
        PMenuSeparator {}
        Toggle { key: "timelineAudioClipHeader"; text: qsTr("Show Audio Clip Header on Small Tracks") }
        Toggle { key: "timelineWaveforms"; text: qsTr("Show Audio Waveform") }
        Toggle { key: "timelineAudioBands"; text: qsTr("Show Audio Keyframes") }
        Toggle { key: "timelineAudioNames"; text: qsTr("Show Audio Names") }
        Toggle { key: "timelineAudioFades"; text: qsTr("Show Audio Fade Handles") }
        Toggle { key: "timelineSoundBadges"; text: qsTr("Show Audio Type Badges") }
        Toggle { key: "timelineChannelLabels"; text: qsTr("Show Audio Channel Labels") }
        PMenuSeparator {}
        Toggle { key: "timelineClipMarkers"; text: qsTr("Show Clip Markers") }
        Toggle { key: "timelineDuplicateFrames"; text: qsTr("Show Duplicate Frame Markers") }
        Toggle { key: "timelineThroughEdits"; text: qsTr("Show Through Edits") }
        Toggle { key: "timelineFxBadges"; text: qsTr("Show FX Badges") }
        Toggle { key: "timelineProxyBadges"; text: qsTr("Show Proxy Badges") }
        Toggle { key: "timelineSequenceLabel"; text: qsTr("Show Sequence Label Color") }
        PMenuSeparator {}
        Toggle { key: "timelineTrimComposite"; text: qsTr("Composite Preview During Trim") }
        PMenuSeparator {}
        PMenuItem { command: "sequence.minimizeTracks" }
        PMenuItem { command: "sequence.expandTracks" }
        PMenuItem { text: qsTr("Save Preset…"); onTriggered: tl.saveDisplayPreset() }
        PMenuItem { text: qsTr("Manage Presets…"); onTriggered: displayPresets.open() }
        Repeater {
            model: displayPresets.presets
            PMenuItem {
                required property var modelData
                required property int index
                text: modelData.name
                onTriggered: displayPresets.apply(index)
            }
        }
        PMenuSeparator {}
        PMenuItem { command: "timeline.customizeVideoHeader" }
        PMenuItem { command: "timeline.customizeAudioHeader" }
    }
}
