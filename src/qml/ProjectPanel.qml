import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Project panel: bins, sequences and imported media as thumbnails or a
// sortable list. Double-click opens media in the Source monitor, sequences
// in the Timeline and bins in place; drag items into a sequence or a bin;
// right-click for the item menu.
Item {
    id: bin
    property bool listMode: false
    property real tileWidth: 150
    property string filter: ""
    property var menuItem: null
    // The bin being shown (0 is the project's root), and which bins are
    // expanded in the list view.
    property int currentBin: 0
    property var expanded: ({})
    property var selected: []
    property string anchorKey: ""
    property string renamingKey: ""
    property string sortKey: "name"
    property bool sortAscending: true

    function activate() { Ui.activePanel = "project" }
    function openItem(item) {
        if (item.isBin) {
            currentBin = item.binId
            selected = []
            return
        }
        if (item.isSubclip) {
            // Opens on its own stretch of the file.
            mediaPool.setMarks(item.mediaPath, item.inUs, item.outUs)
            session.loadSource(item.mediaPath)
            Ui.activeMonitor = "source"
            Ui.activePanel = "source"
            Ui.showSourceTab()
            return
        }
        if (item.isSequence) {
            timeline.openSequence(item.sequenceId)
            Ui.activePanel = "timeline"
        } else if (prefs.generalBinDoubleClick === "timeline") {
            timeline.placeMedia(item.path, program.position, -1, false, item.inUs, item.outUs)
        } else {
            session.loadSource(item.path)
            Ui.activeMonitor = "source"
            Ui.activePanel = "source"
            Ui.showSourceTab()
        }
    }
    function showMenu(item) {
        menuItem = item
        if (item && !selected.includes(item.path))
            select(item, 0)
        (item ? (item.isBin ? binMenu : item.isSequence ? sequenceMenu : mediaMenu) : emptyMenu).popup()
    }
    function setSelection(keys) {
        selected = keys
        Ui.projectSelection = keys
        const last = keys.length > 0 ? keys[keys.length - 1] : ""
        Ui.selectedMedia = last.startsWith("bin:") ? "" : last
    }
    // modifiers: 0 plain, 1 toggle (Ctrl), 2 range (Shift)
    function select(item, modifiers) {
        if (modifiers === 1) {
            setSelection(selected.includes(item.path) ? selected.filter(k => k !== item.path) : selected.concat([item.path]))
            anchorKey = item.path
        } else if (modifiers === 2 && anchorKey !== "") {
            const keys = rows.map(r => r.item.path)
            const a = keys.indexOf(anchorKey), b = keys.indexOf(item.path)
            if (a >= 0 && b >= 0)
                setSelection(keys.slice(Math.min(a, b), Math.max(a, b) + 1))
        } else {
            setSelection([item.path])
            anchorKey = item.path
        }
    }
    function newBin() {
        const parent = selected.length === 1 && selected[0].startsWith("bin:") && !listMode ? currentBin
                     : currentBin
        const id = mediaPool.newBin("", parent)
        const keys = selected.filter(k => !k.startsWith("bin:") || parseInt(k.substring(4)) !== id)
        setSelection(["bin:" + id])
        renamingKey = "bin:" + id
        return id
    }
    function finishRename(item, text) {
        renamingKey = ""
        if (text.trim() === "")
            return
        if (item.isBin)
            mediaPool.renameBin(item.binId, text)
        else if (item.isSequence)
            timeline.renameSequence(item.sequenceId, text)
        else if (item.isSubclip)
            mediaPool.renameSubclip(item.path, text)
    }
    function binPath(id) {
        const path = []
        for (let guard = 0; id !== 0 && guard < 100; ++guard) {
            path.unshift({ id: id, name: mediaPool.binName(id) })
            id = mediaPool.binParent(id)
        }
        return path
    }
    // Moves what's being dragged (the selection when the dragged item is in
    // it) into `target`.
    function dropInto(target) {
        const dragged = Ui.dragMedia ? Ui.dragMedia.path : ""
        if (dragged === "")
            return
        const keys = selected.includes(dragged) ? selected : [dragged]
        if (mediaPool.moveToBin(keys, target) && target !== currentBin && !expanded[target])
            Ui.toast(qsTr("Moved %n item(s) to %1", "", keys.length).arg(target === 0 ? project.title : mediaPool.binName(target)))
    }

    // Both kinds normalized to one shape for the delegates.
    function describe(data) {
        if (data.fpsNum !== undefined) // a sequence
            return { isBin: false, isSequence: true, sequenceId: data.id, path: data.path, name: data.name, durationText: data.durationText,
                     summary: data.summary, hasVideo: true, hasAudio: true, isStill: false, offline: false,
                     durationUs: data.durationUs, inUs: -1, outUs: -1, fps: data.fps,
                     videoInfo: data.width + " x " + data.height, audioInfo: "48000 Hz - " + qsTr("Stereo"),
                     bin: mediaPool.binOf(data.path), label: mediaPool.labelOf(data.path) }
        return { isBin: false, isSequence: false, sequenceId: 0, path: data.path, name: data.name, durationText: data.durationText,
                 summary: data.summary, hasVideo: data.hasVideo, hasAudio: data.hasAudio, isStill: data.isStill,
                 offline: data.offline, durationUs: data.durationUs, inUs: data.inUs, outUs: data.outUs,
                 fps: data.isStill || !data.hasVideo ? 0 : data.fps, videoInfo: data.videoInfo, audioInfo: data.audioInfo,
                 bin: data.bin, label: data.label }
    }
    function describeBin(b) {
        return { isBin: true, binId: b.id, path: "bin:" + b.id, name: b.name, bin: b.parent, label: mediaPool.labelOf("bin:" + b.id),
                 isSequence: false, durationText: "", summary: "", hasVideo: false, hasAudio: false, offline: false,
                 fps: 0, videoInfo: "", audioInfo: "", durationUs: -1 }
    }

    readonly property var allItems: {
        mediaPool.revision
        return timeline.sequences.map(describe).concat(mediaPool.items().map(describe)).concat(mediaPool.subclips.map(describeSubclip))
    }
    // A subclip: its own key for bins and labels, the file's path to play.
    function describeSubclip(sub) {
        const media = mediaPool.get(sub.path)
        return { isBin: false, isSequence: false, isSubclip: true, sequenceId: 0, path: sub.key, mediaPath: sub.path,
                 name: sub.name, durationText: mediaPool.formatDuration(sub.outUs - sub.inUs, media.fps || 30),
                 summary: media.summary || "", hasVideo: media.hasVideo === true, hasAudio: media.hasAudio === true,
                 isStill: media.isStill === true, offline: media.offline === true, durationUs: sub.outUs - sub.inUs,
                 inUs: sub.inUs, outUs: sub.outUs, fps: media.fps || 0, videoInfo: media.videoInfo || "",
                 audioInfo: media.audioInfo || "", bin: mediaPool.binOf(sub.key), label: mediaPool.labelOf(sub.key) }
    }
    readonly property var allBins: { mediaPool.revision; return mediaPool.bins.map(describeBin) }

    function compare(a, b) {
        const k = sortKey
        let d = 0
        if (k === "fps") d = a.fps - b.fps
        else if (k === "duration") d = a.durationUs - b.durationUs
        else if (k === "video") d = String(a.videoInfo).localeCompare(String(b.videoInfo))
        else if (k === "audio") d = String(a.audioInfo).localeCompare(String(b.audioInfo))
        if (d === 0) d = a.name.localeCompare(b.name, undefined, { numeric: true, sensitivity: "base" })
        return sortAscending ? d : -d
    }
    // The rows on screen: bins first, then items, walking into expanded
    // bins in the list view. A search lists matches from every bin.
    readonly property var rows: {
        const out = []
        if (filter !== "") {
            for (const b of allBins.concat(allItems))
                if (b.name.toLowerCase().indexOf(filter) >= 0)
                    out.push({ item: b, depth: 0 })
            out.sort((x, y) => (x.item.isBin === y.item.isBin) ? compare(x.item, y.item) : (x.item.isBin ? -1 : 1))
            return out
        }
        const walk = (id, depth) => {
            const bins = allBins.filter(b => b.bin === id).sort((x, y) => x.name.localeCompare(y.name, undefined, { numeric: true }))
            for (const b of bins) {
                out.push({ item: b, depth: depth })
                if (listMode && expanded[b.binId])
                    walk(b.binId, depth + 1)
            }
            for (const i of allItems.filter(i => i.bin === id).sort(compare))
                out.push({ item: i, depth: depth })
        }
        walk(currentBin, 0)
        return out
    }
    onCurrentBinChanged: {
        if (currentBin !== 0 && mediaPool.binName(currentBin) === "")
            currentBin = 0
        Ui.projectBin = currentBin
    }
    Connections {
        target: mediaPool
        function onOrganizationChanged() {
            if (bin.currentBin !== 0 && mediaPool.binName(bin.currentBin) === "")
                bin.currentBin = 0
        }
    }
