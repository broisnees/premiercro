import QtQuick
import Premiercro

// What the Clip, Sequence, Markers, View and Window menu commands do when
// it's more than a line: Main's command list calls in here, so the list
// stays a list. Main hands me its dialogs.
QtObject {
    id: ops
    property var confirm: null
    property var prompt: null

    // ---- View ----
    // The monitor the View menu talks to: the active one.
    function monitor() { return Ui.panelItems[Ui.activeMonitor === "source" ? "source" : "program"] }
    // Scope display modes measure the Program Monitor, so they go there.
    function programDisplay(mode) {
        Ui.showPanel("program")
        Ui.activeMonitor = "program"
        Ui.panelItems.program.displayMode = mode
    }

    // ---- Project panel ----
    function project() { return Ui.panelItems.project }
    // Its view settings, saved with the project: thumbnails, hoverScrub,
    // previewArea, fontSize, columns, iconSort, refreshed sort.
    function projectView() { mediaPool.bins; return mediaPool.viewState("projectPanel") || ({}) }
    // A command the panel carries out (panel.project.*). Their keys only
    // work while the panel has the keyboard, so they can share keys with
    // the rest of the app, as Premiere's panel shortcuts do.
    function projectCommand(name, label, keys, checked) {
        const c = { id: "panel.project." + name, label: label, category: qsTr("Project Panel"), keys: keys,
                    run: () => project().command(name) }
        if (checked)
            c.checked = checked
        return c
    }
    // The same for another panel: Ui.panelItems[panel].command(name) runs it.
    function panelCommand(panel, category, name, label, keys) {
        return { id: "panel." + panel + "." + name, label: label, category: category, keys: keys,
                 run: () => Ui.panelItems[panel].command(name) }
    }

    // ---- Markers ----
    // Mark Split: separate picture and sound In/Out on the Source clip,
    // {path: {videoIn, videoOut, audioIn, audioOut}} in microseconds.
    function splitMarks() { mediaPool.bins; return mediaPool.viewState("splitMarks") || ({}) }
    function markSplit(which) {
        const path = session.sourcePath
        if (path === "") {
            Ui.toast(qsTr("Open a clip in the Source monitor to mark a split edit."))
            return
        }
        const media = mediaPool.get(path)
        const fps = media.fps > 0 ? media.fps : 30
        const from = media.inUs >= 0 ? media.inUs : 0, to = media.outUs > 0 ? media.outUs : media.durationUs
        const all = Object.assign({}, splitMarks())
        const s = Object.assign({ videoIn: from, videoOut: to, audioIn: from, audioOut: to }, splitFor(path) || ({}))
        const out = which.endsWith("Out")
        // An Out includes the frame under the playhead, as Mark Out does.
        s[which] = Math.ceil((source.position + (out ? 1 : 0)) / fps * 1e6)
        const side = which.startsWith("video") ? "video" : "audio"
        if (s[side + "Out"] <= s[side + "In"])
            out ? s[side + "In"] = 0 : s[side + "Out"] = media.durationUs
        all[path] = s
        mediaPool.setViewState("splitMarks", all)
        // The clip's In and Out span both sides.
        mediaPool.setMarks(path, Math.min(s.videoIn, s.audioIn), Math.max(s.videoOut, s.audioOut))
        Ui.activeMonitor = "source"
    }
    // A clip's split marks while they still frame its In and Out; a plain
    // Mark In, Mark Out or Clear leaves the clip unsplit.
    function splitFor(path) {
        const s = path !== "" ? splitMarks()[path] : undefined
        if (!s)
            return null
        const media = mediaPool.get(path)
        return media.inUs === Math.min(s.videoIn, s.audioIn) && media.outUs === Math.max(s.videoOut, s.audioOut) ? s : null
    }
    function goToSplit(which) {
        const s = splitFor(session.sourcePath)
        if (!s) {
            Ui.toast(qsTr("The Source clip has no split marks."))
            return
        }
        const fps = mediaPool.get(session.sourcePath).fps || 30
        Ui.activeMonitor = "source"
        source.seek(Math.max(0, Math.round(s[which] / 1e6 * fps) - (which.endsWith("Out") ? 1 : 0)))
    }
    // Insert (,) and Overwrite (.): a clip with split marks goes in as a J or L cut.
    function editSource(overwrite) {
        const s = splitFor(session.sourcePath)
        if (!s)
            return session.editSource(overwrite)
        const ids = clipOps.splitEdit(session.sourcePath, program.position, !overwrite, s.videoIn, s.videoOut, s.audioIn, s.audioOut)
        if (ids.length === 0)
            return false
        let end = 0
        for (const id of ids) {
            const c = timeline.clip(id)
            end = Math.max(end, c.start + c.length)
        }
        program.seek(end)
        return true
    }
    // Copy Paste including Sequence Markers (Markers menu, per project).
    function markerOptions() { mediaPool.bins; return mediaPool.viewState("markerOptions") || ({}) }
    function setMarkerOption(key, on) {
        const next = Object.assign({}, markerOptions())
        next[key] = on
        mediaPool.setViewState("markerOptions", next)
    }
    property var markerClipboard: []
    // The sequence markers over the copied clips, from the first clip's start.
    function copyMarkers() {
        markerClipboard = []
        if (markerOptions().copyPaste !== true || timeline.selection.length === 0)
            return
        const clips = timeline.selection.map(id => timeline.clip(id))
        const from = Math.min(...clips.map(c => c.start)), to = Math.max(...clips.map(c => c.start + c.length))
        markerClipboard = timeline.markers.filter(m => m.frame >= from && m.frame < to)
                                          .map(m => Object.assign({}, m, { offset: m.frame - from }))
    }
    function pasteMarkers(at) {
        if (markerOptions().copyPaste === true && markerClipboard.length > 0)
            clipOps.pasteMarkers(markerClipboard, at)
    }

    // ---- Clip ----
    // Media items picked in the Project panel (not bins, sequences or subclips).
    function pickedMedia() {
        const keys = Ui.projectSelection.length > 0 ? Ui.projectSelection : (Ui.selectedMedia !== "" ? [Ui.selectedMedia] : [])
        return keys.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://"))
    }
    function pickedSubclip() {
        const keys = Ui.projectSelection.length > 0 ? Ui.projectSelection : [Ui.selectedMedia]
        return keys.find(k => k && k.startsWith("subclip://")) || ""
    }
    function selectedMulticams() { return timeline.selection.filter(id => clipOps.isMulticam(id) && timeline.clipIsVideo(id)) }
    // Where rendered files go: beside the project once it's saved, else the cache.
    function renderFolder() {
        return project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/")) + "/Rendered" : prefs.cacheDirectory + "/Rendered"
    }
    // Replace With Clip > From Source Monitor (match: the Source frame
    // lands under the playhead) and From Bin.
    function replaceFromSource(match) {
        if (session.sourcePath === "") {
            Ui.toast(qsTr("Open a clip in the Source Monitor to replace with."))
            return
        }
        if (match)
            clipOps.replaceWithClip(timeline.selection, session.sourcePath, Math.round(source.position / source.fps * 1e6), program.position)
        else
            clipOps.replaceWithClip(timeline.selection, session.sourcePath, session.sourceIn >= 0 ? Math.round(session.sourceIn / source.fps * 1e6) : 0, -1)
    }
    function replaceFromBin() {
        const path = pickedMedia()[0]
        if (!path) {
            Ui.toast(qsTr("Select a clip in the Project panel to replace with."))
            return
        }
        const media = mediaPool.get(path)
        clipOps.replaceWithClip(timeline.selection, path, Math.max(0, media.inUs), -1)
    }
    // Clip > Modify > Timecode: the file's starting timecode, kept with the project.
    function modifyTimecode() {
        const path = pickedMedia()[0] || (timeline.selection.length > 0 ? timeline.clip(timeline.selection[0]).path : "")
        if (!path || !mediaPool.get(path).path) {
            Ui.toast(qsTr("Select a clip to set its timecode."))
            return
        }
        const stamps = mediaPool.viewState("timecode") || {}
        const fps = mediaPool.get(path).fps || 30
        prompt.ask(qsTr("Timecode for %1").arg(mediaPool.get(path).name), mediaTimecode(stamps[path] || 0, fps), (text) => {
            const parts = text.trim().split(/[:;.]/).map(p => parseInt(p, 10))
            if (parts.some(p => isNaN(p) || p < 0))
                return
            while (parts.length < 4)
                parts.unshift(0)
            const next = Object.assign({}, mediaPool.viewState("timecode") || {})
            next[path] = parts[0] * 3600 + parts[1] * 60 + parts[2] + parts[3] / Math.round(fps)
            mediaPool.setViewState("timecode", next)
        })
    }
    // A media's start timecode (seconds into the day) as HH:MM:SS:FF.
    function mediaTimecode(seconds, fps) {
        const f = Math.round(fps || 30)
        const frames = Math.round(seconds * f)
        const pad = n => String(n).padStart(2, "0")
        return pad(Math.floor(frames / (3600 * f))) + ":" + pad(Math.floor(frames / (60 * f)) % 60) + ":" + pad(Math.floor(frames / f) % 60) + ":" + pad(frames % f)
    }
    function normalizeMaster() {
        prompt.ask(qsTr("Normalize Master Track to (dB)"), "-3", (text) => {
            const db = parseFloat(text)
            if (!isNaN(db))
                clipOps.normalizeMaster(Math.max(-60, Math.min(0, db)))
        })
    }
    // File > Replace Footage and the like hand their picked files back here.
    function picked(purpose, paths) {
        if (purpose.startsWith("ops:replaceFootage:")) {
            const from = purpose.substring("ops:replaceFootage:".length)
            if (project.relinkFile(from, paths[0]))
                Ui.toast(qsTr("Replaced %1 with %2").arg(from.split("/").pop()).arg(paths[0].split("/").pop()))
        }
    }
}
