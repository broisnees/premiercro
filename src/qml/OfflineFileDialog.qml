import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// File > New > Offline File and File > Edit Offline: a placeholder for
// media I don't have yet, with its format, length and log notes. It cuts
// into sequences like any clip and shows "Media offline" until Link Media
// finds the real file.
PDialog {
    id: dialog
    title: editing === "" ? qsTr("New Offline File") : qsTr("Edit Offline File")
    width: 480
    property string editing: "" // the item's path when editing one
    readonly property var rates: [[24000, 1001], [24, 1], [25, 1], [30000, 1001], [30, 1], [50, 1], [60000, 1001], [60, 1]]
    readonly property var notes: [{ id: "tapeName", name: qsTr("Tape Name") }, { id: "description", name: qsTr("Description") },
                                  { id: "scene", name: qsTr("Scene") }, { id: "shot", name: qsTr("Shot/Take") },
                                  { id: "logNote", name: qsTr("Log Note") }]
    property var values: ({})
    property string error: ""

    function rateName(r) { return r[1] === 1 ? String(r[0]) : (r[0] / r[1]).toFixed(3) }
    function fps() { const r = rates[rateBox.currentIndex] || [30, 1]; return r[0] / r[1] }
    // "00:00:10:00", "10:00" or plain seconds, in microseconds; -1 if it doesn't read.
    function parseDuration(text) {
        const t = text.trim()
        if (/^\d+(\.\d+)?$/.test(t))
            return Math.round(parseFloat(t) * 1e6)
        const parts = t.split(/[:;]/).map(p => parseInt(p, 10))
        if (parts.length < 2 || parts.some(p => isNaN(p) || p < 0))
            return -1
        while (parts.length < 4)
            parts.unshift(0)
        const frames = ((parts[0] * 60 + parts[1]) * 60 + parts[2]) * Math.round(fps()) + parts[3]
        return Math.round(frames / fps() * 1e6)
    }
    function durationText(us) {
        const f = Math.round(us / 1e6 * fps()), base = Math.round(fps())
        const pad = (n) => String(n).padStart(2, "0")
        const s = Math.floor(f / base)
        return pad(Math.floor(s / 3600)) + ":" + pad(Math.floor(s / 60) % 60) + ":" + pad(s % 60) + ":" + pad(f % base)
    }
    function load(spec, meta) {
        nameField.text = spec.name || qsTr("Offline File")
        widthField.text = String(spec.width || timeline.frameWidth || 1920)
        heightField.text = String(spec.height || timeline.frameHeight || 1080)
        const num = spec.fpsNum || 30, den = spec.fpsDen || 1
        const at = rates.findIndex(r => r[0] * den === num * r[1])
        rateBox.currentIndex = at >= 0 ? at : 4
        contentsBox.currentIndex = spec.hasVideo === false ? 2 : spec.hasAudio === false ? 1 : 0
        durationField.text = durationText(spec.durationUs || 10e6)
        sampleBox.currentIndex = (spec.sampleRate || 48000) === 44100 ? 0 : (spec.sampleRate || 48000) === 96000 ? 2 : 1
        channelsBox.currentIndex = (spec.channels || 2) === 1 ? 0 : (spec.channels || 2) === 6 ? 2 : 1
        const v = {}
        for (const n of notes)
            v[n.id] = (meta || {})[n.id] || ""
        values = v
        error = ""
    }
    function openNew() {
        editing = ""
        load({ width: timeline.frameWidth, height: timeline.frameHeight, fpsNum: Math.round(timeline.fps * 1000), fpsDen: 1000 }, {})
        nameField.enabled = true
        open()
    }
    function openEdit(path) {
        const spec = mediaPool.offlineSpec(path)
        if (!spec.path)
            return
        editing = path
        load(spec, projectPanel.metadata[path] || {})
        nameField.enabled = false
        open()
    }
    function spec() {
        const r = rates[rateBox.currentIndex]
        return { name: nameField.text, width: parseInt(widthField.text, 10), height: parseInt(heightField.text, 10),
                 fpsNum: r[0], fpsDen: r[1], durationUs: parseDuration(durationField.text),
                 hasVideo: contentsBox.currentIndex !== 2, hasAudio: contentsBox.currentIndex !== 1,
                 sampleRate: [44100, 48000, 96000][sampleBox.currentIndex], channels: [1, 2, 6][channelsBox.currentIndex],
                 folder: project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/")) : "" }
    }
    function accept() {
        const s = spec()
        if (s.durationUs <= 0) { error = qsTr("Type the duration as a timecode, such as 00:00:10:00."); return false }
        if (!(s.width >= 16 && s.height >= 16)) { error = qsTr("Give the frame a width and height of 16 or more."); return false }
        let path = editing
        if (editing === "") {
            path = mediaPool.addOfflineFile(s, Ui.projectBin)
            Ui.projectSelection = [path]
        } else if (!mediaPool.editOfflineFile(editing, s)) {
            error = qsTr("Only an offline item can be edited this way.")
            return false
        }
        for (const n of notes)
            projectPanel.setMetadata(path, n.id, values[n.id] || "")
        close()
        return true
    }

    component Label2: Text { color: Style.textDim; font.pixelSize: Style.body; Layout.alignment: Qt.AlignRight }
    GridLayout {
        width: parent.width
        columns: 2
        columnSpacing: 10
        rowSpacing: 6
        Label2 { text: qsTr("Name:") }
        PTextField { id: nameField; objectName: "offlineName"; Layout.fillWidth: true }
        Label2 { text: qsTr("Contains:") }
        PComboBox { id: contentsBox; Layout.fillWidth: true; model: [qsTr("Audio and Video"), qsTr("Video"), qsTr("Audio")] }
        Label2 { text: qsTr("Frame Size:"); visible: contentsBox.currentIndex !== 2 }
        RowLayout {
            visible: contentsBox.currentIndex !== 2
            PTextField { id: widthField; Layout.preferredWidth: 70; validator: IntValidator { bottom: 16; top: 16384 } }
            Text { text: "×"; color: Style.textDim }
            PTextField { id: heightField; Layout.preferredWidth: 70; validator: IntValidator { bottom: 16; top: 16384 } }
        }
        Label2 { text: qsTr("Timebase:") }
        PComboBox { id: rateBox; Layout.fillWidth: true; model: dialog.rates.map(r => dialog.rateName(r) + " fps") }
        Label2 { text: qsTr("Duration:") }
        PTextField { id: durationField; objectName: "offlineDuration"; Layout.fillWidth: true; font.features: { "tnum": 1 } }
        Label2 { text: qsTr("Audio:"); visible: contentsBox.currentIndex !== 1 }
        RowLayout {
            visible: contentsBox.currentIndex !== 1
            PComboBox { id: sampleBox; Layout.preferredWidth: 110; model: ["44100 Hz", "48000 Hz", "96000 Hz"] }
            PComboBox { id: channelsBox; Layout.preferredWidth: 110; model: [qsTr("Mono"), qsTr("Stereo"), qsTr("5.1")] }
        }
        Repeater {
            model: dialog.notes
            delegate: Item {
                required property var modelData
                Layout.columnSpan: 2
                Layout.fillWidth: true
                implicitHeight: noteRow.implicitHeight
                RowLayout {
                    id: noteRow
                    width: parent.width
                    spacing: 10
                    Text {
                        Layout.preferredWidth: 72
                        horizontalAlignment: Text.AlignRight
                        text: modelData.name + ":"
                        color: Style.textDim
                        font.pixelSize: Style.body
                    }
                    PTextField {
                        Layout.fillWidth: true
                        text: dialog.values[modelData.id] || ""
                        onTextEdited: { const v = Object.assign({}, dialog.values); v[modelData.id] = text; dialog.values = v }
                    }
                }
            }
        }
        Text {
            Layout.columnSpan: 2
            Layout.fillWidth: true
            visible: dialog.error !== ""
            text: dialog.error
            color: "#e0a040"
            wrapMode: Text.Wrap
            font.pixelSize: Style.small
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.accept() }
    ]
}
