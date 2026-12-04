import QtQuick
import QtQuick.Layouts

// Clip > Synchronize (timeline clips) and Clip > Merge Clips (project
// items): pick the sync point. Merge also names the merged clip and can
// drop the camera's own sound.
PDialog {
    id: dialog
    property bool merging: false
    property var ids: []    // Synchronize: clip ids
    property var paths: []  // Merge Clips: media paths
    title: merging ? qsTr("Merge Clips") : qsTr("Synchronize Clips")
    width: 420
    readonly property var points: merging
        ? [["in", qsTr("In Point")], ["out", qsTr("Out Point")], ["audio", qsTr("Audio")]]
        : [["start", qsTr("Clip Start")], ["end", qsTr("Clip End")], ["timecode", qsTr("Timecode")], ["marker", qsTr("Clip Marker")], ["audio", qsTr("Audio")]]
    // Clip Marker: the names the selected clips' markers share (clips with
    // no markers, such as the sound linked to a picture, follow along).
    readonly property var markerNames: {
        if (merging || ids.length === 0) return []
        let names = null
        for (const id of ids) {
            const own = (timeline.clip(id).markers || []).map(m => m.name || "")
            if (own.length === 0)
                continue
            names = names === null ? own.filter((n, i) => own.indexOf(n) === i) : names.filter(n => own.includes(n))
        }
        return names || []
    }

    function openSync(selection) {
        if (selection.length < 2) {
            Ui.toast(qsTr("Select two or more clips to synchronize."))
            return
        }
        merging = false
        ids = selection
        pointBox.currentIndex = 0
        open()
    }
    function openMerge(items) {
        const video = items.filter(p => mediaPool.get(p).hasVideo === true && mediaPool.get(p).isStill !== true)
        const sound = items.filter(p => mediaPool.get(p).hasVideo !== true && mediaPool.get(p).hasAudio === true)
        if (video.length !== 1 || sound.length === 0) {
            Ui.toast(qsTr("Merge Clips needs one video clip and one or more audio clips."))
            return
        }
        merging = true
        paths = video.concat(sound)
        nameField.text = mediaPool.get(video[0]).name.replace(/\.[^.]*$/, "") + qsTr(" - Merged")
        pointBox.currentIndex = 0
        removeBox.checked = false
        open()
    }
    function apply() {
        const point = points[pointBox.currentIndex][0]
        if (merging) {
            const id = clipOps.mergeClips(paths, nameField.text, point, removeBox.checked)
            if (id > 0) {
                mediaPool.moveToBin(["sequence://" + id], Ui.projectBin)
                Ui.toast(qsTr("Merged into %1").arg(nameField.text))
            }
        } else {
            const codes = {}
            const stamps = mediaPool.viewState("timecode") || {}
            for (const id of ids) {
                const path = timeline.clipPath(id)
                if (stamps[path] !== undefined)
                    codes[path] = stamps[path]
            }
            if (point === "marker" && markerBox.currentIndex >= 0 && markerNames.length > 0)
                codes.marker = markerNames[markerBox.currentIndex]
            clipOps.synchronize(ids, point, codes)
            if (point === "audio" && driftBox.checked)
                clipOps.correctDrift(ids)
        }
        close()
    }

    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 10
        Text { visible: dialog.merging; text: qsTr("Name:"); color: Style.text; font.pixelSize: Style.body }
        PTextField { id: nameField; objectName: "mergeName"; visible: dialog.merging; Layout.fillWidth: true }
        Text { text: qsTr("Synchronize Point:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox {
            id: pointBox
            objectName: "syncPoint"
            Layout.fillWidth: true
            model: dialog.points.map(p => p[1])
        }
        Text { visible: markerBox.visible; text: qsTr("Clip Marker:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox {
            id: markerBox
            objectName: "syncMarker"
            visible: !dialog.merging && dialog.points[pointBox.currentIndex] && dialog.points[pointBox.currentIndex][0] === "marker"
            Layout.fillWidth: true
            model: dialog.markerNames.map(n => n || qsTr("(unnamed)"))
        }
        PCheckBox { id: removeBox; visible: dialog.merging; text: qsTr("Remove Audio from AV Clip"); Layout.columnSpan: 2 }
        // Recorders and cameras keep slightly different time: over a long
        // take the sound slides out of sync unless it is stretched to match.
        PCheckBox {
            id: driftBox
            objectName: "syncCorrectDrift"
            visible: !dialog.merging && dialog.points[pointBox.currentIndex] && dialog.points[pointBox.currentIndex][0] === "audio"
            text: qsTr("Correct drift (stretch the audio to stay in sync)")
            Layout.columnSpan: 2
        }
        Text {
            Layout.columnSpan: 2
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.merging
                  ? qsTr("The merged clip is a sequence in the Project panel: the picture on V1 with each sound file on its own track, linked.")
                  : dialog.points[pointBox.currentIndex] && dialog.points[pointBox.currentIndex][0] === "timecode"
                    ? qsTr("Lines up the sources' own timecodes, set with Clip > Modify > Timecode.")
                    : qsTr("The clip on the targeted video track stays put; the others move to line up with it.")
            color: Style.textDim
            font.pixelSize: Style.small
            renderType: Text.NativeRendering
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
