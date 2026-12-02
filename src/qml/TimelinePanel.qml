import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Premiercro

// The sequence timeline: timecode and toggles, ruler, track headers and
// lanes. Wheel scrolls; Alt or Ctrl with the wheel zooms around the pointer.
Item {
    id: tl
    readonly property real ppf: Ui.pxPerFrame
    readonly property int headerWidth: 176
    readonly property int trackHeight: typeof prefs === "undefined" ? 52 : prefs.timelineTrackHeight
    readonly property int dividerHeight: 6
    readonly property var tracks: timeline.tracks
    readonly property int videoRows: tracks.filter(t => t.video).length
    // Each track can be its own height; rows stack from these offsets, with
    // the divider between the video and audio tracks.
    // The caption track sits above the video tracks once there are captions.
    readonly property int captionHeight: timeline.captions.length > 0 || Ui.captionTrack ? 26 : 0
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
    readonly property real dividerY: videoRows < tracks.length ? rowOffsets[videoRows] - dividerHeight : lanesHeight - dividerHeight
    readonly property real viewLeft: lanes.contentX
    readonly property real viewRight: lanes.contentX + lanes.width

    // Drag preview state, read by every clip.
    property var dragIds: []
    property string dragMode: ""
    property real dragFrames: 0
    property int dragRows: 0
    property bool dragVideo: true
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
        return t && t.height > 0 ? t.height : trackHeight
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
        return Ui.snapping ? timeline.snap(frame, Math.max(1, Math.round(10 / ppf)), exclude || [], program.position) : frame
    }
    function razorFrame(x) { return snap(frameAt(x), []) }
    function zoomBy(factor, anchorX) {
        const ax = anchorX === undefined ? Math.min(lanes.width / 2, program.position * ppf - lanes.contentX) : anchorX
        const frame = (lanes.contentX + ax) / ppf
        Ui.pxPerFrame = Math.max(0.01, Math.min(80, ppf * factor))
        lanes.contentX = Math.max(0, frame * Ui.pxPerFrame - ax)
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
        trimId = 0
        trimLink = 0
        hint = ""
    }
    function showHint(text, item, x, y) {
        const p = item.mapToItem(tl, x, y)
        hintAt = Qt.point(Math.min(tl.width - 200, p.x + 16), Math.max(0, p.y - 34))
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
    function signedTimecode(frames) { return (frames < 0 ? "-" : "+") + timeline.timecode(Math.abs(frames)) }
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
        dropRows = rows
        dropping = true
    }

    Connections {
        target: program
        function onPositionChanged() {
            if (prefs.timelineScroll === "none" && program.playing)
                return
            const x = program.position * tl.ppf
            if (x > lanes.contentX + lanes.width - 30)
                lanes.contentX = Math.max(0, program.playing ? (prefs.timelineScroll === "smooth" ? x - lanes.width / 2 : x - 30) : x - lanes.width / 2)
            else if (x < lanes.contentX)
                lanes.contentX = Math.max(0, x - (program.playing ? 30 : lanes.width / 2))
        }
    }
