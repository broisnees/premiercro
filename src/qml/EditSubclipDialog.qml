import QtQuick
import QtQuick.Layouts

// Clip > Edit Subclip: the subclip's start and end in its file, as
// timecodes at the file's own frame rate. The master clip's length bounds them.
PDialog {
    id: dialog
    title: qsTr("Edit Subclip")
    width: 400
    property string key
    property var sub: null
    property real fps: 30
    function toTimecode(us) {
        const frames = Math.round(us / 1e6 * fps)
        const f = Math.round(fps)
        const pad = n => String(n).padStart(2, "0")
        return pad(Math.floor(frames / (3600 * f))) + ":" + pad(Math.floor(frames / (60 * f)) % 60) + ":" + pad(Math.floor(frames / f) % 60) + ":" + pad(frames % f)
    }
    // HH:MM:SS:FF, or fewer fields from the right; -1 if it doesn't read.
    function toUs(text) {
        const parts = text.trim().split(/[:;.]/).map(p => parseInt(p, 10))
        if (parts.length === 0 || parts.some(p => isNaN(p) || p < 0))
            return -1
        while (parts.length < 4)
            parts.unshift(0)
        const f = Math.round(fps)
        return ((parts[0] * 3600 + parts[1] * 60 + parts[2]) * f + parts[3]) / fps * 1e6
    }
    function openFor(subKey) {
        const found = mediaPool.subclips.find(s => s.key === subKey)
        if (!found) {
            Ui.toast(qsTr("Select a subclip in the Project panel to edit it."))
            return
        }
        key = subKey
        sub = found
        const media = mediaPool.get(found.path)
        fps = media.fps > 0 ? media.fps : 30
        masterLabel.text = qsTr("Master Clip: %1 (%2)").arg(media.name).arg(toTimecode(media.durationUs))
        startField.text = toTimecode(found.inUs)
        endField.text = toTimecode(found.outUs)
        open()
    }
    function apply() {
        const a = toUs(startField.text), b = toUs(endField.text)
        if (a < 0 || b <= a) {
            Ui.toast(qsTr("The end has to come after the start."))
            return
        }
        mediaPool.setSubclipRange(key, Math.round(a), Math.round(b))
        close()
    }
    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 10
        Text { id: masterLabel; Layout.columnSpan: 2; color: Style.textDim; font.pixelSize: Style.small }
        Text { text: qsTr("Start:"); color: Style.text; font.pixelSize: Style.body }
        PTextField { id: startField; objectName: "subclipStart"; Layout.preferredWidth: 120 }
        Text { text: qsTr("End:"); color: Style.text; font.pixelSize: Style.body }
        PTextField { id: endField; objectName: "subclipEnd"; Layout.preferredWidth: 120 }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
