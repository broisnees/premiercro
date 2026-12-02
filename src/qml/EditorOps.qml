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
