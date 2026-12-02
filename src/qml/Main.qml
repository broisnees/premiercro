import QtQml.Models
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Premiercro

ApplicationWindow {
    id: win
    width: 1680
    height: 1000
    minimumWidth: 1100
    minimumHeight: 700
    visible: true
    title: project.title + (project.dirty ? " *" : "") + " · Premiercro"
    color: Style.window
    font.family: Style.font
    font.pixelSize: Style.body

    property bool quitting: false
    readonly property bool modalOpen: exportDialog.visible || preferencesDialog.visible || keyboardDialog.visible
                                      || resetDialog.visible || sequenceDialog.visible || speedDialog.visible || audioGainDialog.visible
                                      || linkDialog.visible
                                      || prompt.visible || confirm.visible || markerDialog.visible || interpretDialog.visible
    property bool showHome: prefs.generalStartup === "home" && !startedWithFile
    property bool startedWithFile: false

    // ---- File dialogs: the desktop portal on Linux, Qt's native dialogs elsewhere ----

    property string pendingPurpose
    property string pendingProxyFor
    property string pendingLocate
    // Folders: the portal on Linux (its file chooser accepts a folder
    // through the picker's directory mode), Qt's folder dialog elsewhere.
    function openFolder(purpose, heading) {
        pendingPurpose = purpose
        folderDialog.title = heading
        folderDialog.open()
    }
    FolderDialog {
        id: folderDialog
        onAccepted: win.picked(win.pendingPurpose, [decodeURIComponent(selectedFolder.toString().replace(/^file:\/\//, ""))])
    }
    function openFiles(purpose, heading, multiple, filterName, patterns) {
        if (picker) {
            picker.openFiles(purpose, heading, multiple, filterName, patterns)
            return
        }
        pendingPurpose = purpose
        nativeOpen.title = heading
        nativeOpen.fileMode = multiple ? FileDialog.OpenFiles : FileDialog.OpenFile
        nativeOpen.nameFilters = [filterName + " (" + patterns.join(" ") + ")", qsTr("All files (*)")]
        nativeOpen.open()
    }
    function saveFile(purpose, heading, name, filterName, patterns) {
        if (picker) {
            picker.saveFile(purpose, heading, name, filterName, patterns)
            return
        }
        pendingPurpose = purpose
        nativeSave.title = heading
        nativeSave.selectedFile = "file:///" + name
        nativeSave.nameFilters = [filterName + " (" + patterns.join(" ") + ")"]
        nativeSave.open()
    }
    function picked(purpose, paths) {
        if (purpose === "import" || purpose === "importFolder")
            mediaPool.importFiles(paths, Ui.projectBin)
        else if (purpose === "open")
            win.openPath(paths[0])
        else if (purpose === "save") {
            if (project.save(paths[0]) && win.quitting)
                Qt.quit()
        } else if (purpose === "saveCopy")
            project.saveCopy(paths[0])
        else if (purpose === "attachProxy")
            proxies.attach(win.pendingProxyFor, paths[0])
        else if (purpose === "srt")
            timeline.importSrt(paths[0])
        else if (purpose === "srtExport")
            timeline.exportSrt(paths[0]) ? toast.show(qsTr("Saved %1").arg(paths[0].split("/").pop())) : toast.show(qsTr("Couldn't save the captions."))
        else if (purpose === "export")
            exportDialog.outputPath = paths[0]
        else if (purpose === "relink")
            project.relinkFromFolder(paths[0])
        else if (purpose === "locate")
            project.relinkFile(win.pendingLocate, paths[0])
        else if (purpose === "collect")
            project.collectFiles(paths[0])
        else if (purpose === "presets")
            for (const p of paths) library.importPremierePresets(p)
        else if (purpose === "look") {
            const look = library.importLook(paths[0])
            if (look !== "")
                Ui.lookImported(look)
        }
        else if (purpose === "frame")
            program.saveFrame(paths[0]) ? toast.show(qsTr("Saved %1").arg(paths[0].split("/").pop())) : toast.show(qsTr("Couldn't save the frame."))
    }
    FileDialog {
        id: nativeOpen
        onAccepted: win.picked(win.pendingPurpose, selectedFiles.map(u => decodeURIComponent(u.toString().replace(/^file:\/\//, ""))))
    }
    FileDialog {
        id: nativeSave
        fileMode: FileDialog.SaveFile
        onAccepted: win.picked(win.pendingPurpose, [decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, ""))])
    }
    Connections {
        target: picker
        ignoreUnknownSignals: true
        function onPicked(purpose, paths) { win.picked(purpose, paths) }
        function onCanceled(purpose) { win.quitting = false }
        function onFailed(purpose, message) {
            win.quitting = false
            toast.show(message)
        }
    }

    // ---- Actions ----------------------------------------------------------------

    readonly property var mediaPatterns: {
        const list = []
        for (const p of ["mp4", "mov", "mkv", "webm", "avi", "m4v", "mts", "m2ts", "mxf", "mpg", "mpeg", "wmv", "flv", "3gp",
                         "mp3", "wav", "flac", "m4a", "aac", "ogg", "opus", "aif", "aiff",
                         "png", "jpg", "jpeg", "webp", "bmp", "tif", "tiff", "gif", "heic"])
            list.push("*." + p, "*." + p.toUpperCase())
        return list
    }
    function openPath(path) {
        if (project.open(path))
            showHome = false
    }
    function saveProject(as) {
        if (!as && project.path !== "")
            return project.save()
        saveFile("save", qsTr("Save Project"), project.title + ".pcro", qsTr("Premiercro project"), ["*.pcro"])
        return false
    }
    function guardUnsaved(action) {
        if (!project.dirty) {
            action()
            return
        }
        confirm.ask(qsTr("Save changes to %1?").arg(project.title), qsTr("Unsaved changes will be lost."),
                    qsTr("Discard"), action)
    }
    function markIn() {
        if (Ui.activeMonitor === "source") session.markSourceIn()
        else timeline.setInPoint(program.position)
    }
    function markOut() {
        if (Ui.activeMonitor === "source") session.markSourceOut()
        else timeline.setOutPoint(program.position + 1)
    }
    function markOf(which) {
        if (Ui.activeMonitor === "source")
            return which === "in" ? session.sourceIn : session.sourceOut
        return which === "in" ? timeline.inPoint : timeline.outPoint
    }
    function rippleTrimToPlayhead(head) {
        const at = program.position
        let id = timeline.clipAt(timeline.videoTarget, at)
        if (!id)
            id = timeline.clipAt(timeline.audioTarget, at)
        if (!id)
            return
        const clip = timeline.clip(id)
        if (head) {
            if (timeline.trimClip(id, true, at - clip.start, true))
                program.seek(clip.start)
        } else {
            timeline.trimClip(id, false, at - (clip.start + clip.length), true)
        }
    }
    // Copy and Paste work on keyframes while Effect Controls is in front
    // with keyframes picked, on clips otherwise.
    function copy() {
        if (Ui.activePanel === "effectControls" && Ui.selectedKeys.length > 0) {
            const first = Math.min(...Ui.selectedKeys.map(k => k.frame))
            Ui.keyClipboard = Ui.selectedKeys.map(k => ({ type: k.type, index: k.index, key: k.key, offset: k.frame - first,
                                                           value: k.value, interpolation: k.interpolation }))
            toast.show(qsTr("Copied %n keyframe(s)", "", Ui.keyClipboard.length))
            return
        }
        timeline.copySelection()
    }
    function paste() {
        if (Ui.activePanel === "effectControls" && Ui.keyClipboard.length > 0) {
            const target = timeline.selection.find(id => timeline.clipIsVideo(id)) || timeline.selection[0]
            if (target)
                timeline.pasteKeys(target, Ui.keyClipboard, program.position)
            return
        }
        timeline.paste(program.position, false)
    }
    // Multi-camera cut: the multicam clip under the playhead switches to
    // `angle` from here on, while playing or stopped.
    function cutToAngle(angle) {
        const id = timeline.multicamClipAt(program.position)
        if (!id)
            return
        const angles = timeline.multicamAngles(id, program.position)
        if (angle < angles.length)
            timeline.switchAngle(id, program.position, angle)
    }
    function deleteSelection(ripple) {
        if (Ui.activePanel === "timeline" && Ui.selectedCaption && timeline.selection.length === 0) {
            timeline.removeCaption(Ui.selectedCaption)
            Ui.selectedCaption = 0
            return
        }
        if (Ui.activePanel === "effectControls" && Ui.selectedKeys.length > 0) {
            const byClip = {}
            for (const k of Ui.selectedKeys)
                (byClip[k.clipId] = byClip[k.clipId] || []).push({ index: k.index, key: k.key, frame: k.frame })
            for (const id in byClip)
                timeline.deleteKeys(parseInt(id), byClip[id])
            Ui.selectedKeys = []
            return
        }
        if (Ui.selectedGap && Ui.activePanel === "timeline" && timeline.selection.length === 0) {
            timeline.rippleDeleteGap(Ui.selectedGap.track, Ui.selectedGap.start)
            Ui.selectedGap = null
            return
        }
        if (Ui.selectedTransition && Ui.activePanel === "timeline") {
            timeline.setClipTransition(Ui.selectedTransition.clipId, Ui.selectedTransition.head, 0, "")
            Ui.selectedTransition = null
            return
        }
        if (Ui.activePanel === "project") {
            removeProjectItem()
            return
        }
        timeline.deleteSelection(ripple)
    }
    function removeProjectItem() {
        const keys = Ui.projectSelection.length > 0 ? Ui.projectSelection : (Ui.selectedMedia !== "" ? [Ui.selectedMedia] : [])
        for (const key of keys) {
            if (key.startsWith("sequence://"))
                timeline.deleteSequence(parseInt(key.substring(11)))
            else if (key.startsWith("bin:"))
                mediaPool.deleteBin(parseInt(key.substring(4)))
            else if (key.startsWith("subclip://"))
                mediaPool.removeSubclip(key)
            else
                mediaPool.remove(key)
        }
        Ui.selectedMedia = ""
        Ui.projectSelection = []
    }
    function play(player) { player.togglePlay() }
    // New Item: synthetic clips land at the playhead on the targeted tracks.
    function addItem(kind) {
        const ids = timeline.addSynthetic(kind, program.position, Math.round(prefs.timelineStillSeconds * timeline.fps))
        if (ids.length > 0 && (kind === "matte" || kind === "adjustment"))
            Ui.effectControlsRequested()
    }
