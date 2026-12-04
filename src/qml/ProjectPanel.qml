import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import A1Edit

// The Project panel: bins, sequences and imported media as a sortable list,
// thumbnails in a grid, or a freeform canvas where I place tiles anywhere.
// Double-click opens media in the Source monitor, sequences in the Timeline
// and bins in place; drag items into a sequence or a bin; right-click for
// the item menu.
Item {
    id: bin
    // "list", "icon" or "freeform", as Premiere's three views.
    property string viewMode: "icon"
    readonly property bool listMode: viewMode === "list"
    // The list's top in 200 px steps: the tiles read it to know they're
    // near the view without re-checking at every pixel of a scroll.
    readonly property real tilesTop: Math.floor(list.contentY / 200) * 200
    readonly property bool freeformMode: viewMode === "freeform"
    property real tileWidth: 150
    property string filter: ""
    property var menuItem: null
    // The bin being shown (0 is the project's root), and which bins are
    // expanded in the list view.
    property int currentBin: rootBin
    // A bin opened in its own tab or window shows that bin ("bin:<id>"
    // panel); 0 is the Project panel itself.
    property int rootBin: 0
    readonly property string panelId: rootBin > 0 ? "bin:" + rootBin : "project"
    property var expanded: ({})
    property var selected: []
    property string anchorKey: ""
    property string renamingKey: ""
    property string sortKey: "name"
    property bool sortAscending: true
    // The item the keyboard is on (the last one picked or moved to).
    property string cursorKey: ""
    // An open search bin (its id), shown in place of the bin's contents.
    property int searchBin: 0
    // A field being edited in the List view: {key, column}.
    property var editCell: null

    // ---- View settings, saved with the project (EditorOps.projectView) ----
    readonly property var view: { mediaPool.bins; return mediaPool.viewState("projectPanel") || ({}) }
    function setView(key, value) {
        const next = Object.assign({}, mediaPool.viewState("projectPanel") || ({}))
        next[key] = value
        mediaPool.setViewState("projectPanel", next)
    }
    readonly property bool thumbnails: view.thumbnails !== false
    readonly property bool hoverScrub: view.hoverScrub !== false
    readonly property bool previewArea: view.previewArea === true
    readonly property bool readOnly: view.readOnly === true
    // Icon view order: "list" (the List view's sort) or "user" (as I dragged them).
    readonly property string iconSort: view.iconSort || "list"
    readonly property real fontScale: ({ small: 0.9, medium: 1, large: 1.2, extraLarge: 1.45 })[view.fontSize || "medium"] || 1
    readonly property real rowHeight: Math.round(24 * fontScale)
    readonly property var defaultColumns: ["name", "fps", "duration", "video", "audio"]
    readonly property var columns: view.columns && view.columns.length > 0 ? view.columns : defaultColumns
    // Every List view column: `edit` ones are typed into, `check` ones ticked.
    readonly property var columnDefs: [
        { id: "name", title: qsTr("Name"), width: 160 },
        { id: "label", title: qsTr("Label"), width: 70 },
        { id: "fps", title: qsTr("Frame Rate"), width: 80 },
        { id: "mediaStart", title: qsTr("Media Start"), width: 96, mono: true },
        { id: "mediaEnd", title: qsTr("Media End"), width: 96, mono: true },
        { id: "duration", title: qsTr("Media Duration"), width: 104, mono: true },
        { id: "videoIn", title: qsTr("Video In Point"), width: 96, mono: true },
        { id: "videoOut", title: qsTr("Video Out Point"), width: 96, mono: true },
        { id: "videoDuration", title: qsTr("Video Duration"), width: 96, mono: true },
        { id: "audioIn", title: qsTr("Audio In Point"), width: 96, mono: true },
        { id: "audioOut", title: qsTr("Audio Out Point"), width: 96, mono: true },
        { id: "audioDuration", title: qsTr("Audio Duration"), width: 96, mono: true },
        { id: "video", title: qsTr("Video Info"), width: 130 },
        { id: "audio", title: qsTr("Audio Info"), width: 140 },
        { id: "videoUsage", title: qsTr("Video Usage"), width: 84 },
        { id: "audioUsage", title: qsTr("Audio Usage"), width: 84 },
        { id: "tapeName", title: qsTr("Tape Name"), width: 100, edit: true },
        { id: "description", title: qsTr("Description"), width: 150, edit: true },
        { id: "comment", title: qsTr("Comment"), width: 150, edit: true },
        { id: "logNote", title: qsTr("Log Note"), width: 150, edit: true },
        { id: "status", title: qsTr("Status"), width: 70 },
        { id: "scene", title: qsTr("Scene"), width: 70, edit: true },
        { id: "shot", title: qsTr("Shot"), width: 70, edit: true },
        { id: "client", title: qsTr("Client"), width: 100, edit: true },
        { id: "good", title: qsTr("Good"), width: 50, check: true },
        { id: "mediaType", title: qsTr("Media Type"), width: 90 },
        { id: "filePath", title: qsTr("Media File Path"), width: 240 },
        { id: "proxy", title: qsTr("Proxy"), width: 70 },
        { id: "proxyPath", title: qsTr("Proxy Media File Path"), width: 240 },
        { id: "colorSpace", title: qsTr("Color Space"), width: 110 },
        { id: "captured", title: qsTr("Captured"), width: 70 },
        { id: "captureSettings", title: qsTr("Capture Settings"), width: 120 },
        { id: "offlineProps", title: qsTr("Offline Properties"), width: 140 },
        { id: "subclipStart", title: qsTr("Subclip Start"), width: 96, mono: true },
        { id: "subclipEnd", title: qsTr("Subclip End"), width: 96, mono: true }
    ]
    readonly property var shownColumns: columns.filter(id => id !== "name").map(id => columnDefs.find(c => c.id === id)).filter(c => c !== undefined)
    readonly property real columnsWidth: shownColumns.reduce((w, c) => w + c.width, 0)
    // Typed-in fields per item ({key: {field: text}}), saved with the project.
    readonly property var metadata: { mediaPool.bins; return mediaPool.viewState("metadata") || ({}) }
    // What the sort sees of them: edits only re-sort on Refresh Sort, so a
    // row doesn't jump away while I type down a column.
    property var sortedMetadata: ({})
    function setMetadata(key, field, value) {
        if (!editable())
            return
        const all = Object.assign({}, mediaPool.viewState("metadata") || ({}))
        const fields = Object.assign({}, all[key] || ({}))
        if (value === "" || value === false)
            delete fields[field]
        else
            fields[field] = value
        if (Object.keys(fields).length > 0)
            all[key] = fields
        else
            delete all[key]
        mediaPool.setViewState("metadata", all)
    }
    // Poster frames: {key: microseconds into the media}.
    readonly property var posters: { mediaPool.bins; return mediaPool.viewState("posterFrames") || ({}) }
    function setPosterFor(key, us) {
        const all = Object.assign({}, mediaPool.viewState("posterFrames") || ({}))
        if (us === null)
            delete all[key]
        else
            all[key] = Math.round(us)
        mediaPool.setViewState("posterFrames", all)
    }
    // Icon view's User Order per bin: {bin: [keys]}.
    readonly property var userOrder: { mediaPool.bins; return mediaPool.viewState("projectOrder") || ({}) }
    // Search bins: [{id, name, query, parent}].
    readonly property var searchBins: { mediaPool.bins; return mediaPool.viewState("searchBins") || [] }
    // Video/Audio Usage over every sequence, refreshed shortly after edits.
    property var usage: ({})
    Timer { id: usageTimer; interval: 150; onTriggered: bin.usage = clipOps.usageCounts() }
    Connections {
        target: timeline
        function onStateChanged() { usageTimer.restart() }
        function onSequencesChanged() { usageTimer.restart() }
    }

    // Hover scrub: the tile under the mouse shows the frame under it; I, O
    // and J/K/L work on that clip while the mouse stays there.
    property string scrubKey: ""
    property real scrubUs: 0
    property real shuttle: 0
    readonly property var scrubItem: scrubKey === "" ? null : (rows.find(r => r.item.path === scrubKey) || { item: null }).item
    function scrubbable(item) {
        return !item.isBin && !item.isSequence && !item.isSearchBin && item.hasVideo && !item.isStill && !item.offline && item.durationUs > 0
    }
    function scrubRange(item) { return item.isSubclip ? [item.inUs, item.outUs] : [0, item.durationUs] }
    function hoverAt(item, fraction, overThumb, shift) {
        if (!thumbnails || !(hoverScrub || shift) || !overThumb || !scrubbable(item)) {
            if (scrubKey === item.path)
                hoverEnd(item)
            return
        }
        const range = scrubRange(item)
        scrubKey = item.path
        scrubUs = range[0] + Math.max(0, Math.min(1, fraction)) * (range[1] - range[0])
        shuttle = 0
    }
    function hoverEnd(item) {
        if (scrubKey === item.path) {
            scrubKey = ""
            shuttle = 0
        }
    }
    Timer {
        interval: 80
        repeat: true
        running: bin.shuttle !== 0 && bin.scrubItem !== null
        onTriggered: {
            const range = bin.scrubRange(bin.scrubItem)
            bin.scrubUs = Math.max(range[0], Math.min(range[1] - 1, bin.scrubUs + bin.shuttle * interval * 1000))
            if (bin.scrubUs <= range[0] || bin.scrubUs >= range[1] - 1)
                bin.shuttle = 0
        }
    }
    // I, O and J/K/L on the scrubbed clip, by whatever keys they have.
    function scrubKeyCommand(id) {
        const item = scrubItem
        if (!item)
            return false
        const frameUs = 1e6 / (item.fps > 0 ? item.fps : 30)
        if (id === "markers.in" || id === "markers.out") {
            if (item.isSubclip)
                return true
            const media = mediaPool.get(item.path)
            if (id === "markers.in")
                mediaPool.setMarks(item.path, Math.round(scrubUs), media.outUs > scrubUs ? media.outUs : -1)
            else
                mediaPool.setMarks(item.path, media.inUs >= 0 && media.inUs < scrubUs ? media.inUs : -1, Math.round(scrubUs + frameUs))
        } else if (id === "play.shuttleRight") {
            shuttle = shuttle <= 0 ? 1 : Math.min(8, shuttle * 2)
        } else if (id === "play.shuttleLeft") {
            shuttle = shuttle >= 0 ? -1 : Math.max(-8, shuttle * 2)
        } else if (id === "play.shuttleStop") {
            shuttle = 0
        }
        return true
    }

    // ---- Keyboard ----
    // The panel's own keys (panel.project.*), matched while it has focus.
    readonly property var panelKeys: {
        const map = {}
        for (const b of keymap.bindings)
            if (b.id.startsWith("panel.project."))
                map[b.sequence] = b.id
        return map
    }
    function sequenceOf(event) {
        return keymap.sequenceFor(event.key === Qt.Key_Backtab ? Qt.Key_Tab : event.key,
                                  event.key === Qt.Key_Backtab ? (event.modifiers | Qt.ShiftModifier) : event.modifiers)
    }
    // The command a key press means here, or "".
    function keyCommand(event) {
        if (Ui.activePanel !== bin.panelId || renamingKey !== "" || editCell !== null)
            return ""
        const sequence = sequenceOf(event)
        if (scrubItem !== null) {
            const global = keymap.commandFor(sequence)
            if (["markers.in", "markers.out", "play.shuttleLeft", "play.shuttleStop", "play.shuttleRight"].includes(global))
                return global
        }
        const id = panelKeys[sequence] || ""
        // Enter belongs to the app unless I'm typing in a field.
        if (id === "panel.project.nextRow" || id === "panel.project.previousRow")
            return ""
        return id
    }
    Keys.onShortcutOverride: (event) => { if (keyCommand(event) !== "") event.accepted = true }
    Keys.onPressed: (event) => {
        const id = keyCommand(event)
        if (id === "")
            return
        event.accepted = true
        if (id.startsWith("panel."))
            Ui.run(id)
        else
            scrubKeyCommand(id)
    }

    // What the panel.project.* commands (and the poster frame ones) do.
    function command(name) {
        const steps = [100, 130, 160, 200, 240, 280]
        switch (name) {
        case "toggleView": viewMode = listMode ? "icon" : "list"; break
        case "hoverScrub": setView("hoverScrub", !hoverScrub); break
        case "thumbnails": setView("thumbnails", !thumbnails); break
        case "previewArea": setView("previewArea", !previewArea); break
        case "fontSmall": setView("fontSize", "small"); break
        case "fontMedium": setView("fontSize", "medium"); break
        case "fontLarge": setView("fontSize", "large"); break
        case "fontExtraLarge": setView("fontSize", "extraLarge"); break
        case "refreshSort": sortedMetadata = metadata; break
        case "thumbnailNext":
        case "thumbnailPrevious": {
            const up = name === "thumbnailNext"
            const now = freeformMode ? mediaPool.freeformTileSize : tileWidth
            const next = up ? (steps.find(s => s > now + 1) || steps[steps.length - 1])
                            : (steps.slice().reverse().find(s => s < now - 1) || steps[0])
            freeformMode ? mediaPool.freeformTileSize = next : tileWidth = next
            break
        }
        case "zoomIn":
        case "zoomOut": {
            const factor = name === "zoomIn" ? 1.15 : 1 / 1.15
            if (freeformMode)
                mediaPool.freeformTileSize = mediaPool.freeformTileSize * factor
            else
                tileWidth = Math.max(100, Math.min(280, tileWidth * factor))
            break
        }
        case "nextField": case "previousField": {
            const key = cursorKey !== "" ? cursorKey : (selected.length > 0 ? selected[selected.length - 1] : "")
            const fields = editableFields(rows.find(r => r.item.path === key))
            if (fields.length > 0)
                startEdit(key, name === "nextField" ? fields[0] : fields[fields.length - 1])
            break
        }
        case "setPoster": setPoster(); break
        case "clearPoster": {
            const keys = scrubKey !== "" ? [scrubKey] : selected
            for (const key of keys)
                setPosterFor(key, null)
            break
        }
        case "newSearchBin": newSearchBin(); break
        case "readOnly":
            setView("readOnly", !readOnly)
            // The lock is part of the project, so it's saved as it's set.
            if (readOnly && project.path !== "")
                project.save()
            break
        default:
            moveCursor(name)
        }
    }
    function editable() {
        if (!readOnly)
            return true
        Ui.toast(qsTr("The project is read-only. Unlock it at the bottom of the Project panel to change it."))
        return false
    }

    // Arrow keys, Home/End and Page Up/Down; with Shift they extend the
    // selection from where it started.
    function gridColumns() {
        if (listMode)
            return 1
        if (freeformMode)
            return canvas.columns
        return Math.max(1, Math.floor((content.width + 10) / (tileWidth + 10)))
    }
    function moveCursor(name) {
        const keys = rows.map(r => r.item.path)
        if (keys.length === 0)
            return
        const extend = name.startsWith("extend")
        const dir = extend ? name.substring(6).toLowerCase() : name
        const cols = gridColumns()
        let at = keys.indexOf(cursorKey !== "" && keys.includes(cursorKey) ? cursorKey : (selected.length > 0 ? selected[selected.length - 1] : ""))
        if (listMode && (dir === "left" || dir === "right")) {
            // The List view's Left and Right fold and unfold bins.
            const row = at >= 0 ? rows[at].item : null
            if (row && row.isBin && !extend) {
                const next = Object.assign({}, expanded)
                next[row.binId] = dir === "right"
                expanded = next
            }
            return
        }
        const tileHeight = freeformMode ? canvas.tile * canvas.cellH : tileWidth * 9 / 16 + 38
        const perPage = listMode ? Math.max(1, Math.floor(list.height / rowHeight))
                                 : Math.max(1, Math.floor((freeformMode ? canvas.height : list.height) / tileHeight)) * cols
        if (at < 0)
            at = dir === "up" || dir === "left" || dir === "end" || dir === "pageup" ? keys.length : -1
        let next = at
        switch (dir) {
        case "up": next = at - cols; break
        case "down": next = at + cols; break
        case "left": next = at - 1; break
        case "right": next = at + 1; break
        case "home": next = 0; break
        case "end": next = keys.length - 1; break
        case "pageUp": next = at - perPage; break
        case "pageDown": next = at + perPage; break
        }
        next = Math.max(0, Math.min(keys.length - 1, next))
        const key = keys[next]
        if (extend && anchorKey !== "" && keys.includes(anchorKey)) {
            const a = keys.indexOf(anchorKey)
            setSelection(keys.slice(Math.min(a, next), Math.max(a, next) + 1))
        } else {
            setSelection([key])
            anchorKey = key
        }
        cursorKey = key
        showRow(next)
    }
    // Scrolls so row `index` is in view.
    function showRow(index) {
        if (freeformMode) {
            const p = canvas.placed[rows[index].item.path]
            if (!p)
                return
            const y = p.y * canvas.tile, h = canvas.tile * 9 / 16 + 28
            if (y < canvas.contentY)
                canvas.contentY = y
            else if (y + h > canvas.contentY + canvas.height)
                canvas.contentY = Math.min(canvas.contentHeight - canvas.height, y + h - canvas.height)
            return
        }
        const cols = gridColumns()
        const h = listMode ? rowHeight : tileWidth * 9 / 16 + 38
        const y = Math.floor(index / cols) * h
        if (y < list.contentY)
            list.contentY = y
        else if (y + h > list.contentY + list.height)
            list.contentY = Math.max(0, Math.min(list.contentHeight - list.height, y + h - list.height))
    }

    // ---- Fields ----
    // What can be typed into for a row, in column order: its name (bins,
    // sequences, subclips and search bins can be renamed) then the shown
    // metadata fields.
    function editableFields(row) {
        if (!row)
            return []
        const item = row.item
        const out = []
        if (item.isBin || item.isSequence || item.isSubclip || item.isSearchBin)
            out.push("name")
        if (listMode && !item.isBin && !item.isSearchBin)
            for (const c of shownColumns)
                if (c.edit)
                    out.push(c.id)
        return out
    }
    function startEdit(key, column) {
        if (!editable())
            return
        if (column === "name") {
            editCell = null
            renamingKey = key
        } else {
            renamingKey = ""
            editCell = { key: key, column: column }
        }
        cursorKey = key
    }
    // Tab / Shift+Tab move along the row's fields, Enter / Shift+Enter to
    // the same field in the next or previous row.
    function moveEdit(key, column, name) {
        renamingKey = ""
        editCell = null
        const index = rows.findIndex(r => r.item.path === key)
        if (index < 0)
            return
        if (name === "nextField" || name === "previousField") {
            const step = name === "nextField" ? 1 : -1
            let i = index
            let fields = editableFields(rows[i])
            let at = fields.indexOf(column) + step
            while (i >= 0 && i < rows.length) {
                if (at >= 0 && at < fields.length) {
                    setSelection([rows[i].item.path])
                    startEdit(rows[i].item.path, fields[at])
                    showRow(i)
                    return
                }
                i += step
                if (i < 0 || i >= rows.length)
                    return
                fields = editableFields(rows[i])
                at = step > 0 ? 0 : fields.length - 1
            }
        } else if (listMode) {
            const step = name === "nextRow" ? 1 : -1
            for (let i = index + step; i >= 0 && i < rows.length; i += step)
                if (editableFields(rows[i]).includes(column)) {
                    setSelection([rows[i].item.path])
                    startEdit(rows[i].item.path, column)
                    showRow(i)
                    return
                }
        }
    }
    // A key press inside a field: the panel's field keys, by the keymap.
    function fieldKey(event, key, column, commit) {
        const id = panelKeys[sequenceOf(event)] || ""
        const name = id.substring("panel.project.".length)
        if (!["nextField", "previousField", "nextRow", "previousRow"].includes(name))
            return
        event.accepted = true
        commit()
        moveEdit(key, column, name)
        if (renamingKey === "" && editCell === null)
            bin.forceActiveFocus()
    }

    // ---- Column values ----
    function frameUs(item) { return 1e6 / (item.fps > 0 ? item.fps : 30) }
    function timecodeStart(item) {
        const offsets = mediaPool.viewState("timecode") || ({})
        const seconds = offsets[item.mediaPath || item.path]
        return seconds ? seconds * 1e6 : 0
    }
    function tc(item, us) { return mediaPool.formatDuration(Math.max(0, Math.round(us)), item.fps > 0 ? item.fps : 30) }
    function markRange(item) {
        const full = item.durationUs > 0 ? item.durationUs : 0
        const a = item.inUs >= 0 ? item.inUs : 0
        const b = item.outUs > a ? item.outUs : full
        return [a, b]
    }
    function cellValue(item, id) {
        mediaPool.bins
        const meta = metadata[item.path] || ({})
        const timed = !item.isBin && !item.isSearchBin && item.durationUs > 0
        switch (id) {
        case "label": return item.label >= 0 && Style.labels[item.label] ? Style.labels[item.label].name : ""
        case "fps": return item.fps > 0 ? (Math.round(item.fps * 100) / 100) + " fps" : ""
        case "mediaStart": return timed ? tc(item, timecodeStart(item)) : ""
        case "mediaEnd": return timed ? tc(item, timecodeStart(item) + item.durationUs - frameUs(item)) : ""
        case "duration": return item.durationText || ""
        case "videoIn": case "audioIn":
            return timed && (id === "videoIn" ? item.hasVideo && !item.isStill : item.hasAudio) ? tc(item, timecodeStart(item) + markRange(item)[0]) : ""
        case "videoOut": case "audioOut":
            return timed && (id === "videoOut" ? item.hasVideo && !item.isStill : item.hasAudio) ? tc(item, timecodeStart(item) + markRange(item)[1] - frameUs(item)) : ""
        case "videoDuration": case "audioDuration": {
            const r = markRange(item)
            return timed && (id === "videoDuration" ? item.hasVideo && !item.isStill : item.hasAudio) ? tc(item, r[1] - r[0]) : ""
        }
        case "video": return item.videoInfo || ""
        case "audio": return item.audioInfo || ""
        case "videoUsage": case "audioUsage": {
            if (item.isBin || item.isSearchBin || item.isSubclip)
                return ""
            const u = usage[item.path]
            return String(u ? (id === "videoUsage" ? u.video : u.audio) : 0)
        }
        case "status": return item.isBin || item.isSearchBin || item.isTextStyle ? "" : item.offline ? qsTr("Offline") : qsTr("Online")
        case "mediaType":
            return item.isBin ? qsTr("Bin") : item.isSearchBin ? qsTr("Search Bin") : item.isTextStyle ? qsTr("Text Style") : item.isSequence ? qsTr("Sequence")
                 : item.isSubclip ? qsTr("Subclip") : item.isStill ? qsTr("Still Image") : item.hasVideo ? qsTr("Movie") : qsTr("Audio")
        case "filePath": return item.isBin || item.isSearchBin || item.isSequence || item.isTextStyle ? "" : (item.mediaPath || item.path)
        case "proxy": { proxies.revision; return item.isBin || item.isSearchBin || item.isSequence || item.isSubclip ? "" : proxies.status(item.path) === "ready" ? qsTr("Attached") : "" }
        case "proxyPath": { proxies.revision; return item.isBin || item.isSearchBin || item.isSequence || item.isSubclip ? "" : proxies.proxyFile(item.path) }
        case "colorSpace": {
            if (item.isBin || item.isSearchBin || item.isSequence || !item.hasVideo)
                return ""
            const forced = mediaPool.colorOverride(item.mediaPath || item.path)
            const log = forced >= 0 ? forced : mediaPool.detectedLog(item.mediaPath || item.path)
            return mediaPool.logName(Math.max(0, log))
        }
        // Media brought in from a file is never captured from tape; an
        // offline file's own spec is what it was logged as.
        case "captured": return item.isBin || item.isSearchBin || item.isSequence || item.isSubclip ? "" : qsTr("No")
        case "captureSettings": return item.isBin || item.isSearchBin || item.isSequence || item.isSubclip ? "" : qsTr("None")
        case "offlineProps": {
            if (!item.offline || item.isBin || item.isSearchBin)
                return ""
            const spec = mediaPool.offlineSpec(item.path)
            const fps = spec.fpsNum > 0 && spec.fpsDen > 0 ? Math.round(spec.fpsNum / spec.fpsDen * 100) / 100 : 0
            return spec.width ? spec.width + "×" + spec.height + (fps ? ", " + fps + " fps" : "") : qsTr("Media Offline")
        }
        case "subclipStart": return item.isSubclip ? tc(item, timecodeStart(item) + item.inUs) : ""
        case "subclipEnd": return item.isSubclip ? tc(item, timecodeStart(item) + item.outUs - frameUs(item)) : ""
        case "good": return meta.good === true
        default: return meta[id] || ""
        }
    }
    // What a column sorts by: numbers for times and counts, text otherwise.
    function sortValue(item, key) {
        switch (key) {
        case "name": return item.name
        case "fps": return item.fps
        case "duration": return item.durationUs
        case "mediaStart": return timecodeStart(item)
        case "mediaEnd": return timecodeStart(item) + item.durationUs
        case "videoIn": case "audioIn": return timecodeStart(item) + markRange(item)[0]
        case "videoOut": case "audioOut": return timecodeStart(item) + markRange(item)[1]
        case "videoDuration": case "audioDuration": return markRange(item)[1] - markRange(item)[0]
        case "videoUsage": case "audioUsage": return parseInt(cellValue(item, key)) || 0
        case "label": return item.label
        case "subclipStart": return item.isSubclip ? item.inUs : -1
        case "subclipEnd": return item.isSubclip ? item.outUs : -1
        }
        const def = columnDefs.find(c => c.id === key)
        if (def && (def.edit || def.check)) {
            const meta = sortedMetadata[item.path] || ({})
            return def.check ? (meta[key] === true ? 1 : 0) : String(meta[key] || "")
        }
        return String(cellValue(item, key))
    }
    onSortKeyChanged: sortedMetadata = metadata

    // ---- Search bins ----
    function newSearchBin() {
        if (!editable())
            return
        const query = searchField.text.trim()
        if (query === "") {
            Ui.toast(qsTr("Type what to look for in the search field, then make a search bin of it."))
            searchField.forceActiveFocus()
            return
        }
        const list = searchBins.slice()
        const id = list.reduce((m, s) => Math.max(m, s.id), 0) + 1
        list.push({ id: id, name: query, query: query, parent: currentBin })
        mediaPool.setViewState("searchBins", list)
        searchField.text = ""
        setSelection(["search:" + id])
        cursorKey = "search:" + id
    }
    // New > Project Shortcut: an item that opens another project.
    property int shortcutRevision: 0
    readonly property var shortcuts: { bin.poolRevision; shortcutRevision; return mediaPool.viewState("projectShortcuts") || [] }
    function newProjectShortcut(path) {
        const list = shortcuts.slice()
        const id = list.reduce((m, s) => Math.max(m, s.id), 0) + 1
        const name = String(path).split("/").pop().replace(/\.a1edit$/i, "")
        list.push({ id: id, name: name, path: String(path) })
        mediaPool.setViewState("projectShortcuts", list)
        ++shortcutRevision
        mediaPool.moveToBin(["shortcut:" + id], currentBin)
        setSelection(["shortcut:" + id])
        return "shortcut:" + id
    }
    function removeShortcut(key) {
        const id = parseInt(key.substring(9))
        mediaPool.setViewState("projectShortcuts", shortcuts.filter(s => s.id !== id))
        ++shortcutRevision
    }
    function describeShortcut(s) {
        const key = "shortcut:" + s.id
        return { isBin: false, isShortcut: true, isSequence: false, sequenceId: 0, path: key, target: s.path, name: s.name,
                 durationText: "", summary: qsTr("Project Shortcut: %1").arg(s.path), hasVideo: false, hasAudio: false,
                 isStill: false, offline: false, fps: 0, videoInfo: "", audioInfo: "", durationUs: -1, inUs: -1, outUs: -1,
                 bin: mediaPool.binOf(key), label: mediaPool.labelOf(key) }
    }
    // Text styles (Essential Graphics > Create Style) live in the bin too:
    // drag one onto a graphic, or open it with graphics selected, to apply.
    function describeStyle(st) {
        const key = "textstyle:" + st.id
        return { isBin: false, isTextStyle: true, styleId: st.id, isSequence: false, sequenceId: 0, path: key, name: st.name,
                 durationText: "", summary: qsTr("Text Style: %1, %2").arg(st.font).arg(Math.round(st.size)),
                 hasVideo: false, hasAudio: false, isStill: false, offline: false, fps: 0, videoInfo: "", audioInfo: "",
                 durationUs: -1, inUs: -1, outUs: -1, bin: mediaPool.binOf(key), label: mediaPool.labelOf(key) }
    }
    // A style applied to every text layer of these graphic clips.
    function applyStyle(styleId, clipIds) {
        let applied = 0
        for (const id of clipIds) {
            const clip = timeline.clip(id)
            const layers = clip && clip.effects ? clip.effects.filter(e => e.type === "text").map(e => e.index) : []
            if (layers.length > 0 && timeline.setLayerTextStyle(id, layers, styleId))
                ++applied
        }
        return applied
    }
    function removeSearchBin(key) {
        const id = parseInt(key.substring(7))
        mediaPool.setViewState("searchBins", searchBins.filter(s => s.id !== id))
        if (searchBin === id)
            searchBin = 0
    }
    // Whether an item matches a search: its name or any field I typed.
    function matches(item, query) {
        const q = query.toLowerCase()
        if (item.name.toLowerCase().indexOf(q) >= 0)
            return true
        const meta = metadata[item.path] || ({})
        return Object.keys(meta).some(k => typeof meta[k] === "string" && meta[k].toLowerCase().indexOf(q) >= 0)
    }

    // ---- Poster frames ----
    // Shift+P: the hover-scrubbed frame, or the Source monitor's frame for
    // the clip it shows.
    function setPoster() {
        if (!editable())
            return
        if (scrubItem !== null) {
            setPosterFor(scrubKey, scrubUs)
            return
        }
        const path = session.sourcePath
        const subclip = selected.find(k => k.startsWith("subclip://") && (allItems.find(i => i.path === k) || {}).mediaPath === path)
        const key = selected.includes(path) || selected.length === 0 ? path : subclip || ""
        if (path === "" || key === "") {
            Ui.toast(qsTr("Hover-scrub a clip, or open it in the Source monitor, to set its poster frame."))
            return
        }
        const fps = mediaPool.get(path).fps || 30
        setPosterFor(key, source.position / fps * 1e6)
    }
    // The frame a tile shows: the scrubbed one, its poster frame, or a
    // second in (a tenth of the way into short clips).
    // Sequences render their own frame (a Multi-Camera Source Sequence as
    // the panel menu's Multi-Camera Thumbnails says); media decode theirs.
    property int sequenceRevision: 0
    Timer { id: sequenceThumbTimer; interval: 600; onTriggered: bin.sequenceRevision++ }
    Connections { target: timeline; function onStateChanged() { sequenceThumbTimer.restart() } }
    function thumbSource(item) {
        if (item.isSequence)
            return "image://seqthumb/" + item.sequenceId + "/" + bin.thumbUs(item) + "/" + (prefs.projectMulticamThumbs || "grid") + "/" + sequenceRevision
        return "image://thumb/" + bin.thumbUs(item) + "/" + encodeURIComponent(item.mediaPath || item.path)
    }
    function thumbUs(item) {
        if (item.path === scrubKey) {
            const step = frameUs(item)
            return Math.round(Math.round(scrubUs / step) * step)
        }
        if (posters[item.path] !== undefined)
            return posters[item.path]
        return item.isStill ? 0 : item.isSubclip ? item.inUs : Math.min(1000000, item.durationUs / 10)
    }

    // Automate to Sequence: the selection as [{path, inUs, outUs}], in the
    // panel's order or the order it was picked.
    function automateItems(selectionOrder) {
        const keys = selectionOrder ? selected : rows.map(r => r.item.path).filter(k => selected.includes(k))
        const out = []
        for (const key of keys) {
            const item = allItems.find(i => i.path === key)
            if (!item || item.isSequence)
                continue
            out.push({ path: item.mediaPath || item.path, inUs: item.inUs, outUs: item.outUs })
        }
        return out
    }
    // Double-click: opens the item; one I was hover-scrubbing opens in the
    // Source monitor at the frame under the mouse.
    function openScrubbed(item, modifiers) {
        const at = scrubKey === item.path ? scrubUs : -1
        openItem(item, modifiers)
        if (at >= 0 && session.sourcePath === (item.mediaPath || item.path))
            source.seek(Math.round(at / 1e6 * (item.fps > 0 ? item.fps : 30)))
    }
    // Icon view User Order: moves the dragged items before `target`.
    function reorder(dragged, target) {
        const keys = rows.filter(r => !r.item.isBin && !r.item.isSearchBin).map(r => r.item.path)
        if (!keys.includes(target) || dragged.includes(target))
            return
        const rest = keys.filter(k => !dragged.includes(k))
        const at = rest.indexOf(target)
        const order = Object.assign({}, userOrder)
        order[currentBin] = rest.slice(0, at).concat(dragged.filter(k => keys.includes(k))).concat(rest.slice(at))
        mediaPool.setViewState("projectOrder", order)
        setView("iconSort", "user")
    }

    function activate() {
        Ui.activePanel = bin.panelId
        if (!searchField.activeFocus)
            bin.forceActiveFocus()
    }
    function openItem(item, modifiers) {
        if (item.isBin) {
            // Preferences > General > Bins: double-click, with Ctrl or with
            // Alt opens in place, in a new tab or in a new window.
            const mods = modifiers || 0
            const how = (mods & Qt.ControlModifier) ? prefs.generalBinOpenCtrl
                      : (mods & Qt.AltModifier) ? prefs.generalBinOpenAlt : prefs.generalBinOpen
            if (how === "tab" || how === "window") {
                Ui.openBinPanel(item.binId, how === "window")
                return
            }
            currentBin = item.binId
            searchBin = 0
            selected = []
            return
        }
        if (item.isTextStyle) {
            const n = applyStyle(item.styleId, timeline.selection)
            Ui.toast(n > 0 ? qsTr("Applied “%1” to %n graphic(s)", "", n).arg(item.name) : qsTr("Select graphics in the timeline to apply “%1”").arg(item.name))
            return
        }
        if (item.isShortcut) {
            // Opens the project it points at, after asking about unsaved work.
            const target = item.target
            win.guardUnsaved(() => win.openPath(target))
            return
        }
        if (item.isSearchBin) {
            searchBin = item.searchId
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
        // Its own statement: a line opening with "(" would call select()'s result.
        const menu = item ? (item.isBin ? binMenu : item.isSearchBin ? searchMenu : item.isSequence ? sequenceMenu : mediaMenu) : emptyMenu
        menu.popup()
    }
    function setSelection(keys) {
        selected = keys
        Ui.projectSelection = keys
        const last = keys.length > 0 ? keys[keys.length - 1] : ""
        Ui.selectedMedia = last.startsWith("bin:") || last.startsWith("search:") || last.startsWith("shortcut:") || last.startsWith("textstyle:") ? "" : last
        if (last !== "")
            cursorKey = last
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
        if (!editable())
            return 0
        const parent = currentBin
        const id = mediaPool.newBin("", parent)
        const keys = selected.filter(k => !k.startsWith("bin:") || parseInt(k.substring(4)) !== id)
        setSelection(["bin:" + id])
        renamingKey = "bin:" + id
        return id
    }
    // Freeform View > Align to Grid snaps every tile in the bin to the grid;
    // Reset to Grid lays them out again in the current sort order.
    function alignToGrid() {
        canvas.pinAll()
        mediaPool.alignFreeformToGrid(rows.map(r => r.item.path), canvas.cellW, canvas.cellH)
    }
    function resetToGrid() {
        mediaPool.resetFreeformToGrid(rows.map(r => r.item.path), canvas.columns, canvas.cellW, canvas.cellH)
    }
    // Freeform layouts: Save as New Layout keeps where every tile sits and
    // the clip size; Restore puts them back; Delete forgets one.
    property int layoutRevision: 0
    readonly property var freeformLayouts: { bin.poolRevision; layoutRevision; return mediaPool.viewState("freeformLayouts") || ({}) }
    readonly property var freeformLayoutNames: Object.keys(freeformLayouts).sort()
    function saveFreeformLayout(name) {
        if (!name)
            return
        canvas.pinAll()
        const all = Object.assign({}, freeformLayouts)
        all[name] = { positions: mediaPool.freeformPositions(), tile: mediaPool.freeformTileSize }
        mediaPool.setViewState("freeformLayouts", all)
        ++layoutRevision
    }
    function restoreFreeformLayout(name) {
        const layout = freeformLayouts[name]
        if (!layout)
            return
        mediaPool.clearFreeformPositions(Object.keys(mediaPool.freeformPositions()))
        mediaPool.setFreeformPositions(layout.positions || {})
        if (layout.tile > 0)
            mediaPool.freeformTileSize = layout.tile
    }
    function deleteFreeformLayout(name) {
        const all = Object.assign({}, freeformLayouts)
        delete all[name]
        mediaPool.setViewState("freeformLayouts", all)
        ++layoutRevision
    }
    // Stack: the selected tiles pile up on the first one, each a little
    // down and to the right; Unstack spreads a pile back onto free cells.
    function stackSelected() {
        const keys = selected.filter(k => canvas.placed[k])
        if (keys.length < 2)
            return
        canvas.pinAll()
        const base = canvas.placed[keys[0]]
        const next = {}
        keys.forEach((k, i) => next[k] = { x: base.x + i * 0.06, y: base.y + i * 0.06 })
        mediaPool.setFreeformPositions(next)
    }
    function unstackSelected() {
        const keys = selected.filter(k => canvas.placed[k])
        if (keys.length === 0)
            return
        canvas.pinAll()
        mediaPool.clearFreeformPositions(keys)
        canvas.pinAll()
    }
    // Freeform clip metadata: one column's value under each tile's name.
    readonly property string freeformInfo: { bin.poolRevision; layoutRevision; return mediaPool.viewState("freeformInfo") || "" }
    function setFreeformInfo(id) {
        mediaPool.setViewState("freeformInfo", id)
        ++layoutRevision
    }
    function finishRename(item, text) {
        renamingKey = ""
        if (text.trim() === "" || text === item.name || !editable())
            return
        if (item.isSearchBin)
            mediaPool.setViewState("searchBins", searchBins.map(s => s.id === item.searchId ? Object.assign({}, s, { name: text }) : s))
        else if (item.isBin)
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
        if (dragged === "" || !editable())
            return
        const keys = (selected.includes(dragged) ? selected : [dragged]).filter(k => !k.startsWith("search:"))
        if (mediaPool.moveToBin(keys, target) && target !== currentBin && !expanded[target])
            Ui.toast(qsTr("Moved %n item(s) to %1", "", keys.length).arg(target === 0 ? project.title : mediaPool.binName(target)))
    }

    // Which Label Default (Preferences > Labels) an item falls under.
    function labelKind(item) {
        return item.isBin ? "bin" : item.isSequence ? "sequence" : item.isStill ? "still"
             : item.hasVideo && item.hasAudio ? "movie" : item.hasVideo ? "video" : "audio"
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

    // View Hidden: hidden items show (dimmed) instead of dropping out.
    property bool viewHidden: false
    // The pool's revision as the lists read it: at once for an edit, at most
    // five times a second while an import is still probing files (each file
    // probed bumped the revision, and every list was rebuilt for each one).
    property int poolRevision: 0 // set at load (Component.onCompleted)
    Connections {
        target: mediaPool
        function onRevisionChanged() {
            if (mediaPool.pending > 0) {
                if (!poolRevisionTimer.running)
                    poolRevisionTimer.start()
            } else {
                poolRevisionTimer.stop()
                bin.poolRevision = mediaPool.revision
            }
        }
        function onPendingChanged() { if (mediaPool.pending === 0) { poolRevisionTimer.stop(); bin.poolRevision = mediaPool.revision } }
    }
    Timer { id: poolRevisionTimer; interval: 200; onTriggered: bin.poolRevision = mediaPool.revision }
    readonly property var allItems: {
        bin.poolRevision
        shortcutRevision
        timeline.textStyles
        const all = timeline.sequences.map(describe).concat(mediaPool.items().map(describe)).concat(mediaPool.subclips.map(describeSubclip))
                    .concat(shortcuts.map(describeShortcut)).concat(timeline.textStyles.map(describeStyle))
        for (const i of all)
            i.hidden = mediaPool.isHidden(i.path)
        return viewHidden ? all : all.filter(i => !i.hidden)
    }
    function hideSelected(hidden) {
        mediaPool.setHidden(selected.filter(k => !k.startsWith("bin:") && !k.startsWith("search:")), hidden)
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
    readonly property var allBins: { bin.poolRevision; return mediaPool.bins.map(describeBin) }
    // How many items and bins each bin holds, counted once per change (each
    // bin tile filtered every item for its own count).
    readonly property var binCounts: {
        const counts = ({})
        for (const i of allItems)
            counts[i.bin] = (counts[i.bin] || 0) + 1
        for (const b of allBins)
            counts[b.bin] = (counts[b.bin] || 0) + 1
        return counts
    }

    function describeSearch(s) {
        return { isBin: false, isSearchBin: true, searchId: s.id, query: s.query, path: "search:" + s.id, name: s.name, bin: s.parent,
                 label: mediaPool.labelOf("search:" + s.id), isSequence: false, durationText: "", summary: "", hasVideo: false,
                 hasAudio: false, offline: false, fps: 0, videoInfo: "", audioInfo: "", durationUs: -1, inUs: -1, outUs: -1 }
    }
    readonly property var allSearchBins: searchBins.map(describeSearch)

    function compare(a, b) {
        const x = sortValue(a, sortKey), y = sortValue(b, sortKey)
        let d = typeof x === "number" && typeof y === "number" ? x - y
              : String(x).localeCompare(String(y), undefined, { numeric: true, sensitivity: "base" })
        if (d === 0) d = a.name.localeCompare(b.name, undefined, { numeric: true, sensitivity: "base" })
        return sortAscending ? d : -d
    }
    // Icon view in User Order: the order I dragged them into, newcomers
    // after in the sort order.
    function arrange(items, binId) {
        const sorted = items.sort(compare)
        if (listMode || iconSort !== "user" || !userOrder[binId])
            return sorted
        const order = userOrder[binId]
        const rank = k => { const i = order.indexOf(k); return i < 0 ? order.length : i }
        return sorted.map((item, i) => ({ item: item, i: i }))
                     .sort((p, q) => (rank(p.item.path) - rank(q.item.path)) || (p.i - q.i))
                     .map(p => p.item)
    }
    // The rows on screen: bins first, then items, walking into expanded
    // bins in the list view. A search (or an open search bin) lists
    // matches from every bin.
    readonly property var rows: {
        const out = []
        const query = filter !== "" ? filter : searchBin !== 0 ? ((searchBins.find(s => s.id === searchBin) || {}).query || "") : ""
        if (query !== "") {
            const pool = searchBin !== 0 && filter === "" ? allItems : allBins.concat(allSearchBins).concat(allItems)
            for (const b of pool)
                if (matches(b, query))
                    out.push({ item: b, depth: 0 })
            const folder = i => i.isBin || i.isSearchBin
            out.sort((x, y) => (folder(x.item) === folder(y.item)) ? compare(x.item, y.item) : (folder(x.item) ? -1 : 1))
            return out
        }
        const walk = (id, depth) => {
            const bins = allBins.concat(allSearchBins).filter(b => b.bin === id).sort((x, y) => x.name.localeCompare(y.name, undefined, { numeric: true }))
            for (const b of bins) {
                out.push({ item: b, depth: depth })
                if (listMode && b.isBin && expanded[b.binId])
                    walk(b.binId, depth + 1)
            }
            for (const i of arrange(allItems.filter(i => i.bin === id), id))
                out.push({ item: i, depth: depth })
        }
        walk(currentBin, 0)
        return out
    }
    // The tiles and rows keyed by item: an import, an edit that changes a
    // sequence's length or a relabel updates the rows that changed instead
    // of destroying and rebuilding every tile (and its thumbnail).
    KeyedListModel { id: rowModel; keyProperty: "item.path"; values: bin.freeformMode ? [] : bin.rows }
    KeyedListModel { id: freeformModel; keyProperty: "item.path"; values: bin.freeformMode ? bin.rows : [] }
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

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            Layout.bottomMargin: 4
            spacing: 4
            // Breadcrumbs: the project, then each bin down to the open one.
            // Each is a drop target, so dragging items onto one moves them up.
            Repeater {
                model: [{ id: 0, name: project.title + ".a1edit" }].concat(bin.binPath(bin.currentBin))
                RowLayout {
                    required property var modelData
                    required property int index
                    spacing: 4
                    Icon { visible: index > 0; name: "chevronRight"; size: 9; color: Style.textFaint }
                    Text {
                        text: modelData.name
                        color: crumbMouse.containsMouse || crumbDrop.containsDrag ? Style.text : (index === 0 && bin.currentBin === 0) || modelData.id === bin.currentBin ? Style.text : Style.textDim
                        font.pixelSize: Style.small
                        font.underline: crumbDrop.containsDrag
                        elide: Text.ElideMiddle
                        Layout.maximumWidth: 160
                        MouseArea { id: crumbMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: { bin.currentBin = modelData.id; bin.searchBin = 0; bin.setSelection([]) } }
                        DropArea { id: crumbDrop; anchors.fill: parent; anchors.margins: -4; keys: ["a1edit/media", "a1edit/bin"]; onDropped: bin.dropInto(modelData.id) }
                    }
                }
            }
            // An open search bin sits after the bin it lives in.
            RowLayout {
                visible: bin.searchBin !== 0
                spacing: 4
                Icon { name: "chevronRight"; size: 9; color: Style.textFaint }
                Icon { name: "search"; size: 10; color: Style.textDim }
                Text {
                    text: (bin.searchBins.find(s => s.id === bin.searchBin) || { name: "" }).name
                    color: Style.text
                    font.pixelSize: Style.small
                    elide: Text.ElideMiddle
                    Layout.maximumWidth: 160
                }
            }
            Item { Layout.fillWidth: true }
            Text {
                text: mediaPool.pending > 0 ? qsTr("Importing %1…").arg(mediaPool.pending)
                    : proxies.busy ? qsTr("Building proxy %1%").arg(Math.round(proxies.progress * 100))
                    : bin.selected.length > 1 ? qsTr("%1 of %n items selected", "", bin.rows.length).arg(bin.selected.length)
                    : qsTr("%n items", "", bin.rows.length)
                color: Style.textFaint
                font.pixelSize: Style.small
            }
        }
        // Preview Area (panel menu): the picked item's frame and particulars.
        PreviewArea {
            visible: bin.previewArea
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            Layout.bottomMargin: 6
            Layout.preferredHeight: 84
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            spacing: 4
            PTextField {
                id: searchField
                objectName: "projectSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search")
                // A moment after typing stops (or at once when cleared or on
                // Enter): each keystroke rebuilt the list of a big bin.
                onTextChanged: { if (text === "") { filterTimer.stop(); bin.filter = "" } else filterTimer.restart() }
                onAccepted: { filterTimer.stop(); bin.filter = text.toLowerCase() }
                Timer { id: filterTimer; interval: 120; onTriggered: bin.filter = searchField.text.toLowerCase() }
                Keys.onEscapePressed: { text = ""; bin.forceActiveFocus() }
                Connections {
                    target: Ui
                    function onFindRequested() { searchField.forceActiveFocus(); searchField.selectAll() }
                }
            }
            IconButton {
                icon: "search"
                tip: qsTr("Create a search bin from this query")
                enabled: searchField.text.trim() !== ""
                onClicked: bin.newSearchBin()
            }
        }

        // Column headers for the list view; click to sort, again to reverse.
        Rectangle {
            visible: bin.listMode
            Layout.fillWidth: true
            Layout.topMargin: 6
            Layout.preferredHeight: 22
            color: Style.header
            clip: true
            // Right-click a heading for Metadata Display, as in Premiere.
            MouseArea { anchors.fill: parent; acceptedButtons: Qt.RightButton; onClicked: Ui.run("panel.project.metadataDisplay") }
            Row {
                x: 6 - list.contentX
                height: parent.height
                Head { width: list.nameWidth; key: "name"; text: qsTr("Name") }
                Repeater {
                    model: bin.shownColumns
                    Head { required property var modelData; width: modelData.width; key: modelData.id; text: modelData.title }
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: bin.listMode ? 0 : 6

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: (event) => {
                    bin.activate()
                    bin.setSelection([])
                    bin.renamingKey = ""
                    if (event.button === Qt.RightButton)
                        bin.showMenu(null)
                }
                onDoubleClicked: Ui.run("file.import")
            }
            // Dropping on empty space files the items in the open bin.
            DropArea {
                anchors.fill: parent
                keys: ["a1edit/media", "a1edit/bin"]
                onDropped: bin.dropInto(bin.currentBin)
            }

            Flickable {
                WheelScroller {}
                id: list
                objectName: "projectList"
                visible: !bin.freeformMode
                anchors.fill: parent
                clip: true
                contentHeight: content.implicitHeight
                contentWidth: bin.listMode ? Math.max(width, nameWidth + bin.columnsWidth + 6) : width
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: PScrollBar {}
                ScrollBar.horizontal: PScrollBar { visible: bin.listMode && list.contentWidth > list.width }
                readonly property real nameWidth: Math.max(160 * bin.fontScale, width - bin.columnsWidth - 6)
                // Empty space between tiles and below the rows: a click
                // clears the selection, a drag draws a marquee over the
                // items it should pick (Shift or Cmd adds to what's picked).
                // Behind the Flow, so the tiles still take their own presses.
                MouseArea {
                    id: listMarquee
                    width: list.contentWidth
                    height: Math.max(list.height, list.contentHeight)
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    preventStealing: true
                    property point from
                    property var base: []
                    onPressed: (event) => {
                        bin.activate()
                        bin.renamingKey = ""
                        from = Qt.point(event.x, event.y)
                        base = (event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier | Qt.MetaModifier)) ? bin.selected : []
                        bin.setSelection(base)
                        if (event.button === Qt.RightButton)
                            bin.showMenu(null)
                    }
                    onPositionChanged: (event) => {
                        if (!(pressedButtons & Qt.LeftButton))
                            return
                        // Past the edge, the list scrolls to follow.
                        if (event.y - list.contentY > list.height - 8)
                            list.contentY = Math.min(list.contentHeight - list.height, list.contentY + 12)
                        else if (event.y - list.contentY < 8)
                            list.contentY = Math.max(0, list.contentY - 12)
                        const x0 = Math.max(0, Math.min(from.x, event.x)), x1 = Math.max(from.x, event.x)
                        const y0 = Math.max(0, Math.min(from.y, event.y)), y1 = Math.max(from.y, event.y)
                        listMarqueeBox.x = x0; listMarqueeBox.y = y0
                        listMarqueeBox.width = x1 - x0; listMarqueeBox.height = y1 - y0
                        listMarqueeBox.visible = true
                        const hits = []
                        for (let i = 0; i < content.children.length; ++i) {
                            const cell = content.children[i]
                            if (!cell.item || !cell.visible)
                                continue
                            // A List view row counts by its name column, as Finder does.
                            const right = bin.listMode ? cell.x + list.nameWidth : cell.x + cell.width
                            if (cell.x < x1 && right > x0 && cell.y < y1 && cell.y + cell.height > y0 && !base.includes(cell.item.path))
                                hits.push(cell.item.path)
                        }
                        bin.setSelection(base.concat(hits))
                    }
                    onReleased: listMarqueeBox.visible = false
                    onCanceled: listMarqueeBox.visible = false
                    onDoubleClicked: Ui.run("file.import")
                }
                Rectangle {
                    id: listMarqueeBox
                    visible: false
                    z: 10
                    color: Qt.alpha(Style.accent, 0.15)
                    border.color: Style.accent
                }
                Flow {
                    id: content
                    // The gutter is padding, not a margin, so a marquee can start in it.
                    padding: bin.listMode ? 0 : 6
                    width: bin.listMode ? list.contentWidth : list.width
                    spacing: bin.listMode ? 0 : 10
                    Repeater {
                        model: rowModel
                        delegate: bin.listMode ? rowDelegate : tileDelegate
                    }
                }
            }
            FreeformCanvas { id: canvas; visible: bin.freeformMode; anchors.fill: parent; anchors.margins: 6 }
            Text {
                visible: bin.rows.length === 0
                anchors.centerIn: parent
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: bin.filter !== "" || bin.searchBin !== 0 ? qsTr("Nothing matches.")
                    : bin.currentBin !== 0 ? qsTr("This bin is empty. Drag items here, or import into it (Ctrl+I).")
                    : qsTr("Import media to start (Ctrl+I), or drop files here.")
                color: Style.textDim
                font.pixelSize: Style.body
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 30
            color: Style.header
            // Premiere's bin bar: the write lock (a green pencil while the
            // project can be edited), the three views as a set, the size
            // slider, then sort, automate, new bin, new item and clear.
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 6
                anchors.rightMargin: 6
                spacing: 1
                IconButton {
                    objectName: "projectLock"
                    icon: bin.readOnly ? "lock" : "pencil"
                    iconSize: 15
                    tint: bin.readOnly ? Style.danger : "#5ec27a"
                    tip: bin.readOnly ? qsTr("The project is read-only; click to make it writable") : qsTr("The project is writable; click to make it read-only")
                    onClicked: bin.command("readOnly")
                }
                Item { width: 4; height: 1 }
                IconButton { segment: true; implicitWidth: 24; implicitHeight: 22; icon: "listView"; iconSize: 15; tip: qsTr("List View"); shortcut: "Ctrl+Page Up"; checked: bin.listMode; onClicked: bin.viewMode = "list" }
                IconButton { segment: true; implicitWidth: 24; implicitHeight: 22; icon: "iconView"; iconSize: 15; tip: qsTr("Icon View"); shortcut: "Ctrl+Page Down"; checked: bin.viewMode === "icon"; onClicked: bin.viewMode = "icon" }
                IconButton { segment: true; implicitWidth: 24; implicitHeight: 22; objectName: "freeformButton"; icon: "freeform"; iconSize: 15; tip: qsTr("Freeform View"); checked: bin.freeformMode; onClicked: bin.viewMode = "freeform" }
                Item { width: 4; height: 1 }
                PSlider {
                    filled: false
                    handleSize: 11
                    Layout.preferredWidth: 84
                    visible: !bin.listMode
                    from: bin.freeformMode ? 60 : 100
                    to: bin.freeformMode ? 400 : 280
                    // Freeform's clip size belongs to the project, as its layout does.
                    value: bin.freeformMode ? mediaPool.freeformTileSize : bin.tileWidth
                    onMoved: bin.freeformMode ? mediaPool.freeformTileSize = value : bin.tileWidth = value
                }
                IconButton {
                    visible: bin.freeformMode
                    icon: "settings"
                    tip: qsTr("Freeform View Options")
                    onClicked: freeformMenu.popup(this, 0, -freeformMenu.implicitHeight)
                }
                IconButton {
                    visible: bin.viewMode === "icon"
                    icon: "sortIcon"
                    iconSize: 15
                    tip: qsTr("Sort Icons")
                    onClicked: sortIconsMenu.popup(this, 0, -sortIconsMenu.implicitHeight)
                }
                Item { Layout.fillWidth: true }
                IconButton { icon: "automate"; iconSize: 15; tip: qsTr("Automate to Sequence"); enabled: Ui.commandEnabled("project.automate"); onClicked: Ui.run("project.automate") }
                IconButton { icon: "newBin"; iconSize: 15; tip: qsTr("New Bin"); shortcut: "Ctrl+/"; onClicked: bin.newBin() }
                IconButton { icon: "import"; iconSize: 15; tip: qsTr("Import"); shortcut: "Ctrl+I"; onClicked: Ui.run("file.import") }
                IconButton { icon: "newItem"; iconSize: 15; tip: qsTr("New Item"); onClicked: newItemMenu.popup(this, 0, -newItemMenu.implicitHeight) }
                IconButton { icon: "trashOutline"; iconSize: 15; tip: qsTr("Clear"); shortcut: "Delete"; enabled: bin.selected.length > 0; onClicked: Ui.run("project.removeItem") }
            }
        }
    }

    Connections {
        target: Ui
        function onNewBinRequested() { bin.newBin() }
        function onProjectViewRequested(list) { bin.viewMode = list ? "list" : "icon" }
        function onProjectViewModeRequested(mode) { bin.viewMode = mode }
        function onFreeformArrangeRequested(how) {
            bin.viewMode = "freeform"
            how === "reset" ? bin.resetToGrid() : bin.alignToGrid()
        }
    }
    // Files imported while a bin is open land in it (Main passes this on).
    Component.onCompleted: {
        poolRevision = mediaPool.revision
        Ui.projectBin = currentBin
        sortedMetadata = metadata
        usageTimer.start()
    }

    component Head: Item {
        property string key
        property alias text: label.text
        height: 22
        Text {
            id: label
            anchors.verticalCenter: parent.verticalCenter
            x: 4
            width: parent.width - 18
            elide: Text.ElideRight
            color: bin.sortKey === parent.key ? Style.text : Style.textDim
            font.pixelSize: Style.small
        }
        Icon {
            visible: bin.sortKey === parent.key
            anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
            name: bin.sortAscending ? "chevronUp" : "chevronDown"
            size: 8
            color: Style.textDim
        }
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height - 8; anchors.verticalCenter: parent.verticalCenter; color: Style.line }
        MouseArea {
            anchors.fill: parent
            onClicked: {
                if (bin.sortKey === parent.key)
                    bin.sortAscending = !bin.sortAscending
                else {
                    bin.sortKey = parent.key
                    bin.sortAscending = true
                }
            }
        }
    }

    component ItemMouse: MouseArea {
        id: itemMouse
        required property var item
        // On the freeform canvas a drag moves the tiles; it becomes a media
        // drag (to a sequence, another panel) once it leaves the canvas.
        property bool freeform: false
        property point pressPoint
        property bool moved: false
        property bool outside: false
        // A tile: hovering its thumbnail scrubs through the clip.
        property bool tile: false
        hoverEnabled: true
        preventStealing: freeform
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        drag.target: freeform ? null : Ui.dragProxy
        drag.threshold: 6
        onExited: if (tile) bin.hoverEnd(item)
        onPositionChanged: (event) => {
            if (!pressed) {
                if (!freeform)
                    Ui.placeDragProxy(this, event.x, event.y)
                if (tile)
                    bin.hoverAt(item, event.x / width, event.y < width * 9 / 16, (event.modifiers & Qt.ShiftModifier) !== 0)
                return
            }
            if (!freeform) {
                Ui.followPointer(this, event.x, event.y)
                return
            }
            if (!(pressedButtons & Qt.LeftButton))
                return
            const p = mapToItem(canvas.contentItem, event.x, event.y)
            const dx = p.x - pressPoint.x, dy = p.y - pressPoint.y
            if (!moved && Math.hypot(dx, dy) < 6)
                return
            moved = true
            const v = mapToItem(canvas, event.x, event.y)
            if (!outside && (v.x < 0 || v.y < 0 || v.x > canvas.width || v.y > canvas.height)) {
                outside = true
                canvas.cancelMove()
                Ui.beginMediaDrag(item, item.isBin ? ["a1edit/bin"] : item.isTextStyle ? ["a1edit/effect"] : ["a1edit/media"])
            }
            if (outside) {
                // Moving the proxy is what sends the drag on to drop targets.
                const q = mapToItem(Ui.dragProxy.parent, event.x, event.y)
                Ui.dragProxy.x = q.x - Ui.dragProxy.width / 2
                Ui.dragProxy.y = q.y - Ui.dragProxy.height / 2
                return
            }
            canvas.moveBy(dx, dy)
        }
        onCanceled: {
            if (outside)
                Ui.endMediaDrag()
            canvas.cancelMove()
            moved = outside = false
        }
        onPressed: (event) => {
            if (freeform) {
                pressPoint = mapToItem(canvas.contentItem, event.x, event.y)
                moved = outside = false
            }
            bin.activate()
            if (bin.renamingKey !== item.path)
                bin.renamingKey = ""
            const mods = (event.modifiers & Qt.ControlModifier) ? 1 : (event.modifiers & Qt.ShiftModifier) ? 2 : 0
            if (event.button === Qt.RightButton)
                bin.showMenu(item)
            else if (mods !== 0 || !bin.selected.includes(item.path))
                bin.select(item, mods)
            Ui.placeDragProxy(this, event.x, event.y)
        }
        onReleased: (event) => {
            if (freeform && moved) {
                if (outside)
                    Ui.endMediaDrag()
                else
                    canvas.commitMove(event.modifiers & Qt.AltModifier)
                moved = outside = false
                return
            }
            // A plain click inside a multi-selection narrows it, once it's
            // clear the press didn't start a drag.
            if (!drag.active && event.button === Qt.LeftButton && !(event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier))
                    && bin.selected.length > 1)
                bin.select(item, 0)
        }
        drag.onActiveChanged: {
            if (freeform)
                return
            if (drag.active) {
                Ui.beginMediaDrag(item, item.isBin ? ["a1edit/bin"] : item.isTextStyle ? ["a1edit/effect"] : ["a1edit/media"])
                Ui.followPointer(this, mouseX, mouseY)
            } else
                Ui.endMediaDrag()
        }
        onDoubleClicked: (event) => bin.openScrubbed(item, event.modifiers)
    }

    // The Preview Area: the picked item's frame (hover to scrub, the camera
    // sets the poster frame) and what it is.
    component PreviewArea: Item {
        id: preview
        readonly property var item: {
            const key = bin.selected.length > 0 ? bin.selected[bin.selected.length - 1] : ""
            if (key === "")
                return null
            return bin.allItems.find(i => i.path === key) || bin.allBins.find(b => b.path === key) || bin.allSearchBins.find(s => s.path === key) || null
        }
        Text {
            visible: preview.item === null
            anchors.centerIn: parent
            text: qsTr("Select an item to preview it.")
            color: Style.textFaint
            font.pixelSize: Style.small
        }
        Rectangle {
            id: previewThumb
            visible: preview.item !== null
            width: 128
            height: 72
            radius: Style.radius
            color: "#0d0d0d"
            border.color: "#2c2c2c"
            clip: true
            Image {
                id: previewImage
                anchors.fill: parent
                anchors.margins: 1
                visible: preview.item !== null && bin.thumbnails && preview.item.hasVideo && !preview.item.offline
                         && !preview.item.isBin && !preview.item.isSearchBin
                asynchronous: true
                retainWhileLoading: true
                fillMode: Image.PreserveAspectFit
                sourceSize.width: 256
                source: visible ? bin.thumbSource(preview.item) : ""
            }
            Icon {
                visible: !previewImage.visible && preview.item !== null
                anchors.centerIn: parent
                name: !preview.item ? "film" : preview.item.isBin ? "folder" : preview.item.isSearchBin ? "search" : preview.item.isTextStyle ? "type" : preview.item.isShortcut ? "exportArrow" : preview.item.isSequence ? "sequence" : preview.item.hasVideo ? "film" : "wave"
                size: 26
                color: Style.textDim
            }
            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                onPositionChanged: (event) => { if (preview.item) bin.hoverAt(preview.item, event.x / width, true, (event.modifiers & Qt.ShiftModifier) !== 0) }
                onExited: if (preview.item) bin.hoverEnd(preview.item)
                onDoubleClicked: if (preview.item) bin.openScrubbed(preview.item)
            }
            IconButton {
                visible: previewImage.visible
                anchors { left: parent.left; bottom: parent.bottom; margins: 2 }
                icon: "camera"
                tip: qsTr("Set Poster Frame (Shift+P)")
                onClicked: Ui.run("project.setPosterFrame")
            }
        }
        Column {
            visible: preview.item !== null
            anchors { left: previewThumb.right; leftMargin: 10; right: parent.right; top: parent.top }
            spacing: 2
            Text { width: parent.width; elide: Text.ElideMiddle; text: preview.item ? preview.item.name : ""; color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
            Repeater {
                model: preview.item ? [bin.cellValue(preview.item, "mediaType") + (preview.item.fps > 0 ? ", " + bin.cellValue(preview.item, "fps") : ""),
                                       preview.item.videoInfo, preview.item.durationText, preview.item.audioInfo,
                                       preview.item.isBin || preview.item.isSearchBin || preview.item.isSubclip ? ""
                                           : qsTr("Video Usage: %1, Audio Usage: %2").arg(bin.cellValue(preview.item, "videoUsage")).arg(bin.cellValue(preview.item, "audioUsage"))].filter(t => t)
                                     : []
                Text { required property string modelData; width: parent.width; elide: Text.ElideRight; text: modelData; color: Style.textDim; font.pixelSize: Style.small }
            }
        }
    }

    component RenameField: PTextField {
        required property var item
        Component.onCompleted: { text = item.name; forceActiveFocus(); selectAll() }
        onAccepted: bin.finishRename(item, text)
        onActiveFocusChanged: if (!activeFocus && bin.renamingKey === item.path) bin.finishRename(item, text)
        onEscaped: bin.renamingKey = ""
        Keys.onPressed: (event) => bin.fieldKey(event, item.path, "name", () => bin.finishRename(item, text))
    }
    // A metadata field typed into in the List view.
    component MetaField: PTextField {
        id: metaField
        required property var item
        required property string column
        Component.onCompleted: { text = bin.cellValue(item, column); forceActiveFocus(); selectAll() }
        function commit() {
            if (bin.editCell && bin.editCell.key === item.path && bin.editCell.column === column) {
                const value = text.trim()
                bin.editCell = null
                bin.setMetadata(item.path, column, value)
            }
        }
        onAccepted: commit()
        onActiveFocusChanged: if (!activeFocus) commit()
        onEscaped: bin.editCell = null
        Keys.onPressed: (event) => bin.fieldKey(event, item.path, column, metaField.commit)
    }

    Component { id: tileDelegate; TileCell {} }
    // A tile on the freeform canvas: placed where I left it, and moving
    // with the rest of the selection while I drag.
    Component {
        id: freeformDelegate
        TileCell {
            id: placedCell
            freeform: true
            tileSize: canvas.tile
            readonly property var spot: canvas.placed[item.path] || ({ x: 0, y: 0 })
            x: spot.x * canvas.tile + (chosen ? canvas.dragOffset.x : 0)
            y: spot.y * canvas.tile + (chosen ? canvas.dragOffset.y : 0)
            z: chosen && canvas.moving ? 2 : 1
        }
    }
    component TileCell: Item {
            id: cell
            required property var modelData
            property real tileSize: bin.tileWidth
            property bool freeform: false
            readonly property var item: modelData.item
            opacity: item.hidden ? 0.45 : 1
            readonly property bool chosen: bin.selected.includes(item.path)
            readonly property string proxyState: { proxies.revision; return item.isSequence || item.isBin || item.isSubclip ? "none" : proxies.status(item.path) }
            width: tileSize
            height: tileSize * 9 / 16 + 28 + (freeform && bin.freeformInfo !== "" ? 14 : 0)
            // Near the view (a screen's margin): only then does the tile ask
            // for its thumbnail, kept once it has one. A big bin asked for
            // every thumbnail at once, a decode each, though a screenful shows.
            readonly property bool near: freeform || (y + height >= bin.tilesTop - 400 && y <= bin.tilesTop + list.height + 600)
            property bool seen: false
            onNearChanged: if (near) seen = true
            Component.onCompleted: if (near) seen = true

            Rectangle {
                id: thumb
                // Above the tile's mouse area, so the usage badge can be clicked.
                z: 1
                width: parent.width
                height: parent.width * 9 / 16
                radius: Style.radius
                color: cell.item.isBin ? (tileDrop.containsDrag ? Qt.alpha(Style.accent, 0.25) : Style.gray(0.082)) : "#0d0d0d"
                border.width: cell.chosen || tileDrop.containsDrag ? 2 : 1
                border.color: cell.chosen || tileDrop.containsDrag ? Style.accent : "#2c2c2c"
                clip: true
                Image {
                    id: thumbImage
                    anchors.fill: parent
                    anchors.margins: 1
                    visible: bin.thumbnails && cell.item.hasVideo && !cell.item.offline && !cell.item.isSearchBin
                    asynchronous: true
                    // Keeps the last frame up while the next one decodes, so scrubbing doesn't flicker.
                    retainWhileLoading: true
                    fillMode: Image.PreserveAspectFit
                    sourceSize.width: 320
                    source: visible && cell.seen ? bin.thumbSource(cell.item) : ""
                }
                Icon {
                    visible: !thumbImage.visible
                    anchors.centerIn: parent
                    name: cell.item.isBin ? "folder" : cell.item.isSearchBin ? "search" : cell.item.isTextStyle ? "type" : cell.item.isShortcut ? "exportArrow" : cell.item.offline ? "close" : cell.item.isSequence ? "sequence" : cell.item.hasVideo ? "film" : "wave"
                    size: 30
                    color: cell.item.isBin || cell.item.isSearchBin ? "#b9a46a" : cell.item.offline ? Style.danger : cell.item.isSequence ? Style.sequenceClip
                         : cell.item.hasVideo ? Style.videoClip : Style.audioClip
                }
                Text {
                    visible: cell.item.isBin || cell.item.isSearchBin === true
                    anchors { horizontalCenter: parent.horizontalCenter; top: parent.verticalCenter; topMargin: 20 }
                    width: parent.width - 12
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    text: {
                        if (cell.item.isSearchBin)
                            return qsTr("Search: %1").arg(cell.item.query)
                        if (!cell.item.isBin)
                            return ""
                        return qsTr("%n item(s)", "", bin.binCounts[cell.item.binId] || 0)
                    }
                    color: Style.textFaint
                    font.pixelSize: Style.small
                }
                // Hover scrub: where the mouse is in the clip, and its In/Out.
                Rectangle {
                    visible: bin.scrubKey === cell.item.path
                    anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 1 }
                    height: 4
                    color: "#a0000000"
                    readonly property var range: bin.scrubRange(cell.item)
                    readonly property real span: Math.max(1, range[1] - range[0])
                    Rectangle {
                        readonly property var marks: bin.markRange(cell.item)
                        visible: !cell.item.isSubclip && (cell.item.inUs >= 0 || cell.item.outUs > 0)
                        x: (marks[0] - parent.range[0]) / parent.span * parent.width
                        width: Math.max(1, (marks[1] - marks[0]) / parent.span * parent.width)
                        height: parent.height
                        color: Qt.alpha(Style.accent, 0.6)
                    }
                    Rectangle {
                        x: (bin.scrubUs - parent.range[0]) / parent.span * parent.width - 1
                        width: 2
                        height: parent.height
                        color: "white"
                    }
                }
                // How often it's used in sequences; click for where.
                Rectangle {
                    id: usageBadge
                    readonly property var counts: bin.usage[cell.item.path] || null
                    readonly property int total: counts ? counts.video + counts.audio : 0
                    visible: total > 0 && !cell.item.isBin
                    anchors { left: parent.left; top: parent.top; margins: 4 }
                    width: usageRow.implicitWidth + 8
                    height: 16
                    radius: 2
                    color: usageMouse.containsMouse ? Style.accent : "#cc000000"
                    Row {
                        id: usageRow
                        anchors.centerIn: parent
                        spacing: 3
                        Icon { name: "sequence"; size: 10; color: "white"; anchors.verticalCenter: parent.verticalCenter }
                        Text { text: Math.max(usageBadge.counts ? usageBadge.counts.video : 0, usageBadge.counts ? usageBadge.counts.audio : 0); color: "white"; font.pixelSize: 9 }
                    }
                    MouseArea {
                        id: usageMouse
                        anchors.fill: parent
                        anchors.margins: -2
                        z: 5
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: bin.showUses(cell.item, usageBadge)
                    }
                }
                Rectangle {
                    visible: cell.item.durationText !== ""
                    anchors { right: parent.right; bottom: parent.bottom; margins: 4 }
                    width: durationLabel.implicitWidth + 8
                    height: durationLabel.implicitHeight + 2
                    radius: 2
                    color: "#cc000000"
                    Text {
                        id: durationLabel
                        anchors.centerIn: parent
                        text: cell.item.durationText
                        color: "white"
                        font.pixelSize: 10
                        font.features: { "tnum": 1 }
                    }
                }
                Rectangle {
                    visible: cell.proxyState !== "none"
                    anchors { left: parent.left; bottom: parent.bottom; margins: 4 }
                    width: proxyLabel.implicitWidth + 8
                    height: proxyLabel.implicitHeight + 2
                    radius: 2
                    color: cell.proxyState === "ready" ? "#cc1f6f3a" : "#cc7a5a10"
                    Text { id: proxyLabel; anchors.centerIn: parent; text: cell.proxyState === "ready" ? qsTr("PROXY") : qsTr("…"); color: "white"; font.pixelSize: 9 }
                }
            }
            Rectangle {
                id: tileLabel
                anchors { top: thumb.bottom; topMargin: 6; left: parent.left }
                width: 9
                height: 9
                radius: 1
                color: Style.itemColor(cell.item.label, bin.labelKind(cell.item), cell.item.isBin ? "#b9a46a" : cell.item.isSequence ? Style.sequenceClip : cell.item.hasVideo ? Style.videoClip : "#3aa77a")
            }
            Text {
                visible: bin.renamingKey !== cell.item.path
                anchors { top: thumb.bottom; topMargin: 4; left: tileLabel.right; leftMargin: 5; right: parent.right }
                text: cell.item.name
                color: cell.item.offline ? Style.danger : Style.text
                font.pixelSize: Math.round(Style.small * bin.fontScale)
                elide: Text.ElideMiddle
            }
            Text {
                visible: cell.freeform && bin.freeformInfo !== ""
                objectName: "freeformInfo"
                anchors { top: thumb.bottom; topMargin: 20; left: parent.left; leftMargin: 14; right: parent.right }
                text: visible ? bin.cellValue(cell.item, bin.freeformInfo) : ""
                color: Style.textDim
                font.pixelSize: Math.round((Style.small - 1) * bin.fontScale)
                elide: Text.ElideRight
            }
            ItemMouse { anchors.fill: parent; item: cell.item; freeform: cell.freeform; tile: true }
            DropArea {
                id: tileDrop
                enabled: cell.item.isBin
                anchors.fill: parent
                keys: ["a1edit/media", "a1edit/bin"]
                onEntered: (drag) => { if (Ui.dragMedia && Ui.dragMedia.path === cell.item.path) drag.accepted = false }
                onDropped: bin.dropInto(cell.item.binId)
            }
            // Icon view: dropping a clip from this bin on another puts it
            // before that one, in User Order.
            DropArea {
                id: orderDrop
                enabled: !cell.freeform && !cell.item.isBin && !cell.item.isSearchBin && bin.filter === "" && bin.searchBin === 0
                anchors.fill: parent
                keys: ["a1edit/media"]
                onEntered: (drag) => {
                    const dragged = Ui.dragMedia ? Ui.dragMedia.path : ""
                    if (dragged === "" || dragged === cell.item.path || !bin.rows.some(r => r.item.path === dragged))
                        drag.accepted = false
                }
                onDropped: {
                    const dragged = Ui.dragMedia ? Ui.dragMedia.path : ""
                    if (bin.editable())
                        bin.reorder(bin.selected.includes(dragged) ? bin.selected : [dragged], cell.item.path)
                }
            }
            Rectangle {
                visible: orderDrop.containsDrag
                x: -6
                width: 2
                height: thumb.height
                color: Style.accent
            }
            Loader {
                active: bin.renamingKey === cell.item.path
                anchors { top: thumb.bottom; topMargin: 1; left: parent.left; right: parent.right }
                sourceComponent: RenameField { item: cell.item }
            }
    }

    Component {
        id: rowDelegate
        Rectangle {
            id: line
            required property var modelData
            readonly property var item: modelData.item
            opacity: item.hidden ? 0.45 : 1
            readonly property bool chosen: bin.selected.includes(item.path)
            width: content.width
            height: bin.rowHeight
            color: rowDrop.containsDrag ? Qt.alpha(Style.accent, 0.3) : chosen ? Style.selection : rowHover.hovered ? Style.hover : "transparent"
            HoverHandler { id: rowHover }
            Row {
                anchors.fill: parent
                anchors.leftMargin: 6
                Item {
                    width: list.nameWidth
                    height: parent.height
                    Row {
                        x: line.modelData.depth * 16
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 6
                        Item {
                            width: 12
                            height: 12
                            Icon {
                                visible: line.item.isBin
                                anchors.centerIn: parent
                                name: bin.expanded[line.item.binId] ? "chevronDown" : "chevronRight"
                                size: 9
                                color: Style.textDim
                            }
                        }
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 10
                            height: 10
                            radius: 1
                            color: Style.itemColor(line.item.label, bin.labelKind(line.item), line.item.isBin ? "#b9a46a" : line.item.isSequence ? Style.sequenceClip : line.item.hasVideo ? Style.videoClip : "#3aa77a")
                        }
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: line.item.isBin ? "folder" : line.item.isSearchBin ? "search" : line.item.isTextStyle ? "type" : line.item.isShortcut ? "exportArrow" : line.item.offline ? "close" : line.item.isSequence ? "sequence" : line.item.hasVideo ? "film" : "wave"
                            size: 12
                            color: line.item.isBin || line.item.isSearchBin ? "#b9a46a" : line.item.offline ? Style.danger : line.item.isSequence ? Style.sequenceClip : line.item.hasVideo ? Style.videoClip : "#3aa77a"
                        }
                        Text {
                            visible: bin.renamingKey !== line.item.path
                            width: list.nameWidth - line.modelData.depth * 16 - 60
                            text: line.item.name
                            color: line.item.offline ? Style.danger : Style.text
                            font.pixelSize: Math.round(Style.body * bin.fontScale)
                            elide: Text.ElideMiddle
                        }
                    }
                }
                Repeater {
                    model: bin.shownColumns
                    Cell {
                        required property var modelData
                        width: modelData.width
                        height: line.height
                        mono: modelData.mono === true
                        text: modelData.check ? "" : bin.cellValue(line.item, modelData.id)
                    }
                }
            }
            ItemMouse { anchors.fill: parent; item: line.item }
            // Fields I can type in or tick, above the row's mouse area: a
            // click on a picked row's field edits it.
            Row {
                x: 6 + list.nameWidth
                height: parent.height
                Repeater {
                    model: bin.shownColumns
                    Item {
                        id: field
                        required property var modelData
                        readonly property bool editing: bin.editCell !== null && bin.editCell.key === line.item.path && bin.editCell.column === modelData.id
                        readonly property bool usable: (modelData.edit === true || modelData.check === true) && !line.item.isBin && !line.item.isSearchBin
                        width: modelData.width
                        height: parent.height
                        PCheckBox {
                            visible: field.modelData.check === true && field.usable
                            anchors.verticalCenter: parent.verticalCenter
                            x: 4
                            checked: bin.cellValue(line.item, field.modelData.id) === true
                            onToggled: bin.setMetadata(line.item.path, field.modelData.id, checked)
                        }
                        MouseArea {
                            enabled: field.usable && field.modelData.edit === true && !field.editing
                            anchors.fill: parent
                            property bool wasPicked: false
                            onPressed: (event) => {
                                bin.activate()
                                wasPicked = line.chosen && bin.selected.length === 1
                                if (!wasPicked)
                                    bin.select(line.item, (event.modifiers & Qt.ControlModifier) ? 1 : (event.modifiers & Qt.ShiftModifier) ? 2 : 0)
                            }
                            onClicked: if (wasPicked) bin.startEdit(line.item.path, field.modelData.id)
                            onDoubleClicked: bin.startEdit(line.item.path, field.modelData.id)
                        }
                        Loader {
                            active: field.editing
                            anchors.fill: parent
                            anchors.margins: 1
                            sourceComponent: MetaField { item: line.item; column: field.modelData.id }
                        }
                    }
                }
            }
            // The disclosure triangle sits above the row's mouse area.
            MouseArea {
                visible: line.item.isBin
                x: 6 + line.modelData.depth * 16 - 4
                width: 20
                height: parent.height
                onClicked: {
                    const next = Object.assign({}, bin.expanded)
                    next[line.item.binId] = !next[line.item.binId]
                    bin.expanded = next
                }
            }
            DropArea {
                id: rowDrop
                enabled: line.item.isBin
                anchors.fill: parent
                keys: ["a1edit/media", "a1edit/bin"]
                onEntered: (drag) => { if (Ui.dragMedia && Ui.dragMedia.path === line.item.path) drag.accepted = false }
                onDropped: bin.dropInto(line.item.binId)
            }
            Loader {
                active: bin.renamingKey === line.item.path
                x: 6 + line.modelData.depth * 16 + 46
                width: list.nameWidth - x
                height: parent.height
                sourceComponent: RenameField { item: line.item }
            }
        }
    }

    component Cell: Text {
        property bool mono: false
        height: bin.rowHeight
        leftPadding: 4
        rightPadding: 6
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        color: Style.textDim
        font.pixelSize: Math.round(Style.small * bin.fontScale)
        font.features: mono ? { "tnum": 1 } : {}
    }

    component FreeformCanvas: Flickable {
        WheelScroller {}
        id: area
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: PScrollBar {}
        ScrollBar.horizontal: PScrollBar {}
        // Positions are kept in tile widths; a cell is one tile plus its gap.
        readonly property real tile: mediaPool.freeformTileSize
        readonly property real cellW: 1 + 12 / tile
        readonly property real cellH: (tile * 9 / 16 + 28 + (bin.freeformInfo !== "" ? 14 : 0) + 12) / tile
        readonly property int columns: Math.max(1, Math.floor((width + 12) / (cellW * tile)))
        property point dragOffset: Qt.point(0, 0)
        property bool moving: false
        // Where every tile on screen sits: its saved spot, or, for one I
        // haven't placed yet, the first grid cell no placed tile covers.
        readonly property var placed: {
            bin.poolRevision
            const saved = mediaPool.freeformPositions()
            const out = {}
            // The grid cells covered by placed tiles, as a set: each new tile
            // checked every placed one before (quadratic on a big bin).
            const taken = new Set()
            const cellKey = (x, y) => Math.round(x / cellW) + ":" + Math.round(y / cellH)
            for (const r of bin.rows)
                if (saved[r.item.path]) {
                    out[r.item.path] = saved[r.item.path]
                    taken.add(cellKey(saved[r.item.path].x, saved[r.item.path].y))
                }
            let slot = 0
            for (const r of bin.rows) {
                if (out[r.item.path])
                    continue
                for (;; ++slot) {
                    const p = { x: (slot % columns) * cellW, y: Math.floor(slot / columns) * cellH }
                    if (!taken.has(cellKey(p.x, p.y))) {
                        out[r.item.path] = p
                        taken.add(cellKey(p.x, p.y))
                        ++slot
                        break
                    }
                }
            }
            return out
        }
        readonly property point extent: {
            let w = 0, h = 0
            for (const key in placed) {
                w = Math.max(w, placed[key].x + 1)
                h = Math.max(h, placed[key].y + cellH)
            }
            return Qt.point(w * tile, h * tile)
        }
        contentWidth: Math.max(width, extent.x + 40)
        contentHeight: Math.max(height, extent.y + 40)

        function moveBy(dx, dy) {
            moving = true
            dragOffset = Qt.point(dx, dy)
        }
        function cancelMove() {
            moving = false
            dragOffset = Qt.point(0, 0)
        }
        // Drops the dragged tiles where they are; with Alt each one snaps to
        // the grid, as Premiere's Alt-drag does.
        function commitMove(snap) {
            const next = {}
            for (const key of bin.selected) {
                const p = placed[key]
                if (!p)
                    continue
                let x = Math.max(0, p.x + dragOffset.x / tile), y = Math.max(0, p.y + dragOffset.y / tile)
                if (snap) {
                    x = Math.round(x / cellW) * cellW
                    y = Math.round(y / cellH) * cellH
                }
                next[key] = { x: x, y: y }
            }
            cancelMove()
            pinAll()
            mediaPool.setFreeformPositions(next)
        }
        // Saves where the auto-placed tiles are, so moving one tile doesn't
        // reshuffle the ones that were only filling the grid.
        function pinAll() {
            const saved = mediaPool.freeformPositions()
            const pins = {}
            for (const key in placed)
                if (!saved[key])
                    pins[key] = placed[key]
            if (Object.keys(pins).length > 0)
                mediaPool.setFreeformPositions(pins)
        }

        WheelHandler {
            // Ctrl+wheel changes the clip size, as the zoom slider does.
            acceptedModifiers: Qt.ControlModifier
            onWheel: (event) => mediaPool.freeformTileSize = mediaPool.freeformTileSize * (event.angleDelta.y > 0 ? 1.1 : 1 / 1.1)
        }

        // Empty canvas: click clears the selection, drag draws a marquee.
        MouseArea {
            width: area.contentWidth
            height: area.contentHeight
            preventStealing: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            property point from
            property var base: []
            onPressed: (event) => {
                bin.activate()
                bin.renamingKey = ""
                from = Qt.point(event.x, event.y)
                base = (event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) ? bin.selected : []
                bin.setSelection(base)
                if (event.button === Qt.RightButton)
                    bin.showMenu(null)
            }
            onPositionChanged: (event) => {
                if (!(pressedButtons & Qt.LeftButton))
                    return
                const x0 = Math.min(from.x, event.x), x1 = Math.max(from.x, event.x)
                const y0 = Math.min(from.y, event.y), y1 = Math.max(from.y, event.y)
                marquee.x = x0; marquee.y = y0; marquee.width = x1 - x0; marquee.height = y1 - y0
                marquee.visible = true
                const hits = []
                for (const r of bin.rows) {
                    const p = area.placed[r.item.path]
                    if (!p)
                        continue
                    const tx = p.x * area.tile, ty = p.y * area.tile
                    if (tx < x1 && tx + area.tile > x0 && ty < y1 && ty + area.tile * 9 / 16 + 28 > y0 && !base.includes(r.item.path))
                        hits.push(r.item.path)
                }
                bin.setSelection(base.concat(hits))
            }
            onReleased: marquee.visible = false
            onDoubleClicked: Ui.run("file.import")
        }
        Repeater {
            model: freeformModel
            delegate: freeformDelegate
        }
        Rectangle {
            id: marquee
            visible: false
            z: 10
            color: Qt.alpha(Style.accent, 0.15)
            border.color: Style.accent
        }
    }

    PMenu {
        id: freeformMenu
        PMenuItem { command: "project.alignToGrid" }
        PMenuItem { command: "project.resetToGrid" }
        PMenuSeparator {}
        PMenu {
            title: qsTr("Clip Size")
            Repeater {
                model: [[qsTr("Small"), 100], [qsTr("Medium"), 150], [qsTr("Large"), 220], [qsTr("Extra Large"), 320]]
                PMenuItem {
                    required property var modelData
                    text: modelData[0]
                    checkable: true
                    checked: Math.abs(mediaPool.freeformTileSize - modelData[1]) < 1
                    onTriggered: mediaPool.freeformTileSize = modelData[1]
                }
            }
        }
    }

    component LabelMenu: PMenu {
        title: qsTr("Label")
        Repeater {
            model: Style.labels
            PMenuItem {
                required property var modelData
                required property int index
                text: modelData.name
                onTriggered: mediaPool.setLabel(bin.selected, index)
            }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Default"); onTriggered: mediaPool.setLabel(bin.selected, -1) }
    }

    PMenu {
        id: binMenu
        PMenuItem { text: qsTr("Open Bin"); onTriggered: bin.openItem(bin.menuItem) }
        PMenuItem { text: qsTr("New Bin"); onTriggered: { const id = mediaPool.newBin("", bin.menuItem.binId); bin.expanded = Object.assign({}, bin.expanded, { [bin.menuItem.binId]: true }); bin.setSelection(["bin:" + id]); bin.renamingKey = "bin:" + id } }
        PMenuItem { text: qsTr("Rename"); onTriggered: bin.renamingKey = bin.menuItem.path }
        LabelMenu {}
        PMenuSeparator {}
        PMenuItem { text: bin.menuItem && bin.menuItem.hidden ? qsTr("Unhide") : qsTr("Hide"); onTriggered: bin.hideSelected(!(bin.menuItem && bin.menuItem.hidden)) }
        PMenuItem { text: qsTr("View Hidden"); checkable: true; checked: bin.viewHidden; onTriggered: bin.viewHidden = !bin.viewHidden }
        PMenuItem { text: qsTr("Clear"); onTriggered: Ui.run("project.removeItem") }
    }
    PMenu {
        id: mediaMenu
        // Grouped as Premiere's: open and place, make new items from it,
        // timing and settings, the file behind it, organising, then removal.
        PMenuItem { text: qsTr("Open in Source Monitor"); onTriggered: bin.openItem(Object.assign({}, bin.menuItem, { isSequence: false })) }
        PMenuItem { text: qsTr("Insert at Playhead"); onTriggered: timeline.placeMedia(bin.menuItem.path, program.position, -1, true, bin.menuItem.inUs, bin.menuItem.outUs) }
        PMenuItem { text: qsTr("Overwrite at Playhead"); onTriggered: timeline.placeMedia(bin.menuItem.path, program.position, -1, false, bin.menuItem.inUs, bin.menuItem.outUs) }
        PMenuSeparator {}
        PMenuItem { enabled: bin.menuItem && !bin.menuItem.isSubclip; text: qsTr("New Sequence From Clip"); onTriggered: Ui.run("internal.sequenceFromClip") }
        PMenuItem { text: qsTr("New Bin from Selection"); onTriggered: { const keys = bin.selected; const id = mediaPool.newBin("", bin.currentBin); mediaPool.moveToBin(keys, id); bin.setSelection(["bin:" + id]); bin.renamingKey = "bin:" + id } }
        PMenuItem {
            enabled: bin.menuItem && !bin.menuItem.isSubclip
            text: qsTr("Make Subclip…")
            onTriggered: {
                const item = bin.menuItem
                Ui.run("internal.makeSubclip:" + item.path)
            }
        }
        PMenuItem { visible: bin.menuItem && bin.menuItem.isSubclip === true; height: visible ? implicitHeight : 0; command: "clip.editSubclip" }
        PMenuItem { visible: bin.menuItem && bin.menuItem.isSubclip === true; height: visible ? implicitHeight : 0; text: qsTr("Rename"); onTriggered: bin.renamingKey = bin.menuItem.path }
        PMenuItem { command: "clip.createMulticam" }
        PMenuSeparator {}
        // On master clips: the speed new instances get, and a gain every
        // instance plays at.
        PMenuItem {
            objectName: "masterSpeedItem"
            enabled: bin.menuItem && !bin.menuItem.isSubclip && !bin.menuItem.isStill
            text: qsTr("Speed/Duration…")
            onTriggered: speedDialog.openForMedia(bin.selected.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")))
        }
        PMenuItem {
            objectName: "masterGainItem"
            enabled: bin.menuItem && !bin.menuItem.isSubclip && bin.menuItem.hasAudio === true
            text: qsTr("Audio Gain…")
            onTriggered: audioGainDialog.openForMedia(bin.selected.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")))
        }
        // Audacity's Macros on files: the chosen media through a Process
        // Audio step or a saved macro, each written as a new file beside it.
        PMenuItem {
            objectName: "batchProcessAudioItem"
            enabled: bin.menuItem && !bin.menuItem.isSubclip && bin.menuItem.hasAudio === true
            text: qsTr("Batch Process Audio…")
            onTriggered: audioProcessDialog.openForFiles(bin.selected.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")))
        }
        // Master clip effects off for these media, or on again.
        PMenuItem {
            objectName: "toggleMasterEffects"
            readonly property var paths: bin.selected.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://"))
            readonly property bool anyOn: paths.some(p => timeline.masterEffectsEnabled(p))
            enabled: paths.some(p => timeline.masterEffects(p).length > 0)
            text: anyOn || !enabled ? qsTr("Disable Masterclip Effects") : qsTr("Enable Masterclip Effects")
            onTriggered: timeline.setMasterEffectsEnabled(paths, !anyOn)
        }
        PMenu {
            title: qsTr("Modify")
            PMenuItem { enabled: bin.menuItem && !bin.menuItem.isSubclip; text: qsTr("Interpret Footage…"); onTriggered: Ui.run("clip.interpret") }
            PMenuItem { command: "clip.audioChannels" }
            PMenuItem { command: "clip.modifyTimecode" }
        }
        PMenuItem { enabled: bin.menuItem && !bin.menuItem.isSubclip && bin.menuItem.hasVideo; text: qsTr("Source Settings…"); onTriggered: sourceSettingsDialog.openFor(bin.selected) }
        PMenuItem { command: "file.propertiesSelection" }
        PMenuSeparator {}
        PMenuItem { command: "file.linkMedia" }
        PMenuItem { command: "clip.replaceFootage" }
        PMenuItem {
            enabled: bin.menuItem && !bin.menuItem.isSubclip && !bin.menuItem.offline
            text: qsTr("Make Offline")
            onTriggered: mediaPool.makeOffline(bin.selected.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")))
        }
        PMenuItem { visible: bin.menuItem && bin.menuItem.offline === true; height: visible ? implicitHeight : 0; command: "file.editOffline" }
        PMenuItem { command: "clip.mergeClips" }
        PMenu {
            title: qsTr("Proxy")
            PMenuItem { text: qsTr("Create Proxies"); onTriggered: proxies.create([bin.menuItem.path]) }
            PMenuItem { text: qsTr("Attach Proxy…"); onTriggered: Ui.run("internal.attachProxy:" + bin.menuItem.path) }
            PMenuItem { text: qsTr("Delete Proxy"); onTriggered: proxies.remove(bin.menuItem.path) }
        }
        PMenuSeparator {}
        LabelMenu {}
        PMenuItem { text: bin.menuItem && bin.menuItem.hidden ? qsTr("Unhide") : qsTr("Hide"); onTriggered: bin.hideSelected(!(bin.menuItem && bin.menuItem.hidden)) }
        PMenuItem { text: qsTr("View Hidden"); checkable: true; checked: bin.viewHidden; onTriggered: bin.viewHidden = !bin.viewHidden }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; enabled: bin.selected.length > 1; text: qsTr("Stack"); onTriggered: bin.stackSelected() }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; text: qsTr("Unstack"); onTriggered: bin.unstackSelected() }
        PMenuItem { command: "project.automate" }
        PMenuSeparator {}
        PMenuItem { command: "project.setPosterFrame" }
        PMenuItem { command: "project.clearPosterFrame" }
        PMenuSeparator {}
        PMenuItem { command: "edit.editOriginal" }
        PMenuItem {
            enabled: bin.menuItem && !bin.menuItem.offline
            text: Qt.platform.os === "osx" ? qsTr("Reveal in Finder") : Qt.platform.os === "windows" ? qsTr("Reveal in Explorer") : qsTr("Reveal in File Manager")
            onTriggered: {
                const path = bin.menuItem.mediaPath || bin.menuItem.path
                Qt.openUrlExternally(Qt.url("file://" + encodeURI(path.substring(0, path.lastIndexOf("/")))))
            }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Clear"); onTriggered: Ui.run("project.removeItem") }
        PMenuItem { command: "panel.project.deleteOptions" }
    }
    // A search bin: open, rename or remove it; what it finds stays put.
    PMenu {
        id: searchMenu
        PMenuItem { text: qsTr("Open Search Bin"); onTriggered: bin.openItem(bin.menuItem) }
        PMenuItem { text: qsTr("Rename"); onTriggered: bin.startEdit(bin.menuItem.path, "name") }
        LabelMenu {}
        PMenuSeparator {}
        PMenuItem { text: qsTr("Clear"); onTriggered: Ui.run("project.removeItem") }
    }
    // Icon view > Sort Icons.
    PMenu {
        id: sortIconsMenu
        PMenuItem { text: qsTr("User Order"); checkable: true; checked: bin.iconSort === "user"; onTriggered: bin.setView("iconSort", "user") }
        PMenuItem { text: qsTr("List View Sort"); checkable: true; checked: bin.iconSort === "list"; onTriggered: bin.setView("iconSort", "list") }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Ascending"); checkable: true; checked: bin.sortAscending; onTriggered: { bin.sortAscending = true; bin.setView("iconSort", "list") } }
        PMenuItem { text: qsTr("Descending"); checkable: true; checked: !bin.sortAscending; onTriggered: { bin.sortAscending = false; bin.setView("iconSort", "list") } }
        PMenuSeparator {}
        // Metadata Sort: any column, the same the List view sorts by.
        Repeater {
            model: bin.columnDefs
            PMenuItem {
                required property var modelData
                text: modelData.title
                checkable: true
                checked: bin.iconSort === "list" && bin.sortKey === modelData.id
                onTriggered: { bin.sortKey = modelData.id; bin.setView("iconSort", "list") }
            }
        }
    }
    // The usage badge: every place the clip is used, to jump there.
    property var usesList: []
    function showUses(item, anchor) {
        // A linked clip's sound is the same use as its picture.
        const all = clipOps.usesOf(item.path)
        usesList = all.filter(u => u.video || !all.some(v => v.video && v.sequenceId === u.sequenceId && v.frame === u.frame))
        usesMenu.popup(anchor, 0, anchor.height)
    }
    function jumpTo(use) {
        timeline.openSequence(use.sequenceId)
        Ui.activePanel = "timeline"
        Ui.activeMonitor = "program"
        program.seek(use.frame)
        timeline.selectIds([use.clipId])
    }
    PMenu {
        id: usesMenu
        Repeater {
            model: bin.usesList
            PMenuItem {
                required property var modelData
                text: qsTr("%1: %2 (%3)").arg(modelData.sequence).arg(timeline.timecode(modelData.frame))
                          .arg(modelData.video ? qsTr("Video") : qsTr("Audio"))
                onTriggered: bin.jumpTo(modelData)
            }
        }
    }
    PMenu {
        id: sequenceMenu
        PMenuItem { text: qsTr("Open in Timeline"); onTriggered: bin.openItem(bin.menuItem) }
        PMenuItem { text: qsTr("Sequence Settings…"); onTriggered: { timeline.openSequence(bin.menuItem.sequenceId); Ui.run("sequence.settings") } }
        PMenuItem { text: qsTr("Rename"); onTriggered: bin.renamingKey = bin.menuItem.path }
        PMenuItem { text: qsTr("Duplicate"); onTriggered: timeline.duplicateSequence(bin.menuItem.sequenceId) }
        PMenuSeparator {}
        LabelMenu {}
        PMenuItem { text: qsTr("New Bin from Selection"); onTriggered: { const keys = bin.selected; const id = mediaPool.newBin("", bin.currentBin); mediaPool.moveToBin(keys, id); bin.setSelection(["bin:" + id]); bin.renamingKey = "bin:" + id } }
        PMenuSeparator {}
        PMenuItem { text: bin.menuItem && bin.menuItem.hidden ? qsTr("Unhide") : qsTr("Hide"); onTriggered: bin.hideSelected(!(bin.menuItem && bin.menuItem.hidden)) }
        PMenuItem { text: qsTr("View Hidden"); checkable: true; checked: bin.viewHidden; onTriggered: bin.viewHidden = !bin.viewHidden }
        PMenuItem { text: qsTr("Delete"); enabled: timeline.sequences.length > 1; onTriggered: timeline.deleteSequence(bin.menuItem.sequenceId) }
    }
    PMenu {
        id: emptyMenu
        PMenuItem { command: "file.import" }
        PMenuItem { command: "project.newBin" }
        PMenuItem { command: "project.newSearchBin" }
        PMenuItem { command: "file.newSequence" }
        PMenuItem { command: "graphics.newTitle" }
        PMenu {
            title: qsTr("New Item")
            PMenuItem { command: "new.adjustment" }
            PMenuItem { command: "new.bars" }
            PMenuItem { command: "new.generateAudio" }
            PMenuItem { command: "new.hdBars" }
            PMenuItem { command: "new.offlineFile" }
            PMenuItem { command: "new.leader" }
            PMenuItem { command: "new.blackVideo" }
            PMenuItem { command: "new.colorMatte" }
            PMenuItem { command: "new.transparent" }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Create Proxies for All Media"); onTriggered: proxies.create(mediaPool.paths()) }
        PMenuItem { text: qsTr("View Hidden"); checkable: true; checked: bin.viewHidden; onTriggered: bin.viewHidden = !bin.viewHidden }
        PMenuSeparator { visible: bin.freeformMode; height: visible ? implicitHeight : 0 }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; command: "project.alignToGrid" }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; command: "project.resetToGrid" }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; text: qsTr("Save as New Layout…")
                    onTriggered: prompt.ask(qsTr("Save as New Layout"), qsTr("Layout %1").arg(bin.freeformLayoutNames.length + 1), (name) => bin.saveFreeformLayout(name)) }
        PMenu {
            title: qsTr("Restore Layout")
            enabled: bin.freeformMode && bin.freeformLayoutNames.length > 0
            Repeater { model: bin.freeformLayoutNames; PMenuItem { required property string modelData; text: modelData; onTriggered: bin.restoreFreeformLayout(modelData) } }
        }
        PMenu {
            title: qsTr("Delete Layout")
            enabled: bin.freeformMode && bin.freeformLayoutNames.length > 0
            Repeater { model: bin.freeformLayoutNames; PMenuItem { required property string modelData; text: modelData; onTriggered: bin.deleteFreeformLayout(modelData) } }
        }
        PMenu {
            title: qsTr("Clip Metadata Display")
            enabled: bin.freeformMode
            Repeater {
                model: [["", qsTr("Name Only")], ["duration", qsTr("Media Duration")], ["fps", qsTr("Frame Rate")], ["mediaStart", qsTr("Media Start")],
                        ["video", qsTr("Video Info")], ["audio", qsTr("Audio Info")], ["label", qsTr("Label")], ["videoUsage", qsTr("Video Usage")]]
                PMenuItem { required property var modelData; text: modelData[1]; checkable: true; checked: bin.freeformInfo === modelData[0]; onTriggered: bin.setFreeformInfo(modelData[0]) }
            }
        }
    }
    PMenu {
        id: newItemMenu
        PMenuItem { command: "project.newBin" }
        PMenuItem { command: "file.newSequence" }
        PMenuItem { command: "graphics.newTitle" }
        PMenuSeparator {}
        PMenuItem { command: "new.adjustment" }
        PMenuItem { command: "new.bars" }
        PMenuItem { command: "new.hdBars" }
        PMenuItem { command: "new.offlineFile" }
        PMenuItem { command: "new.leader" }
        PMenuItem { command: "new.blackVideo" }
        PMenuItem { command: "new.colorMatte" }
        PMenuItem { command: "new.transparent" }
    }
}
