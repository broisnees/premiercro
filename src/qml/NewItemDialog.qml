import QtQuick
import QtQuick.Layouts

// New Item's Video Settings (Width, Height, Timebase, Pixel Aspect Ratio,
// and the audio sample rate where there's sound), filled in from the
// sequence. The Universal Counting Leader goes on to its setup: colors,
// cue blips and its 11-second length. Double-clicking a leader in the
// timeline opens the setup again to re-edit it.
PDialog {
    id: dialog
    property string kind: "bars"
    property int editId: 0 // a leader being re-edited
    readonly property bool hasAudio: kind === "bars" || kind === "hdBars" || kind === "leader"
    readonly property bool leader: kind === "leader"
    readonly property var names: ({ bars: qsTr("Bars and Tone"), hdBars: qsTr("HD Bars and Tone"), black: qsTr("Black Video"),
                                    matte: qsTr("Color Matte"), transparent: qsTr("Transparent Video"),
                                    adjustment: qsTr("Adjustment Layer"), leader: qsTr("Universal Counting Leader") })
    title: editId ? qsTr("Universal Counting Leader Setup") : qsTr("New %1").arg(names[kind] || "")
    width: 440

    readonly property var timebases: [[24000, 1001], [24, 1], [25, 1], [30000, 1001], [30, 1], [50, 1], [60000, 1001], [60, 1]]
    readonly property var aspects: [[1, qsTr("Square Pixels (1.0)")], [0.9091, qsTr("D1/DV NTSC (0.9091)")], [1.2121, qsTr("D1/DV NTSC Widescreen 16:9 (1.2121)")],
                                    [1.0940, qsTr("D1/DV PAL (1.0940)")], [1.4587, qsTr("D1/DV PAL Widescreen 16:9 (1.4587)")],
                                    [1.3333, qsTr("HDV 1080/DVCPRO HD 720 (1.3333)")], [1.5, qsTr("DVCPRO HD 1080 (1.5)")], [2, qsTr("Anamorphic 2:1 (2.0)")]]
    readonly property var rates: [32000, 44100, 48000, 96000]
    property var item: ({})

    function openFor(itemKind) {
        kind = itemKind
        editId = 0
        const settings = timeline.sequenceSettings
        widthField.text = String(timeline.frameWidth)
        heightField.text = String(timeline.frameHeight)
        const fps = timeline.fps
        let best = 0
        for (let i = 0; i < timebases.length; ++i)
            if (Math.abs(timebases[i][0] / timebases[i][1] - fps) < Math.abs(timebases[best][0] / timebases[best][1] - fps))
                best = i
        timebaseBox.currentIndex = best
        const par = settings.pixelAspect || 1
        let near = 0
        for (let i = 0; i < aspects.length; ++i)
            if (Math.abs(aspects[i][0] - par) < Math.abs(aspects[near][0] - par))
                near = i
        aspectBox.currentIndex = near
        rateBox.currentIndex = Math.max(0, rates.indexOf(settings.audioRate || 48000))
        toneField.text = "-12"
        item = { wipeColor: "#969696", backgroundColor: "#464646", lineColor: "#ebebeb", targetColor: "#ebebeb", numeralColor: "#ffffff",
                 cueBlipOnOut: false, cueBlipOn2: true, cueBlipAllSeconds: false }
        open()
    }
    // A leader's setup again, from the clip.
    function editLeader(id) {
        const clip = timeline.clip(id)
        if (!clip.clipId || clip.kind !== "leader")
            return
        openFor("leader")
        editId = id
        item = Object.assign({}, item, clip.item || {})
    }
    function setItem(key, value) { const next = Object.assign({}, item); next[key] = value; item = next }
    function settings() {
        const out = Object.assign({}, leader ? item : {})
        out.width = Math.max(16, Math.min(16384, parseInt(widthField.text) || timeline.frameWidth))
        out.height = Math.max(16, Math.min(16384, parseInt(heightField.text) || timeline.frameHeight))
        out.fpsNum = timebases[timebaseBox.currentIndex][0]
        out.fpsDen = timebases[timebaseBox.currentIndex][1]
        out.pixelAspect = aspects[aspectBox.currentIndex][0]
        if (hasAudio) {
            out.sampleRate = rates[rateBox.currentIndex]
            if (kind === "bars" || kind === "hdBars")
                out.toneDb = Math.max(-96, Math.min(0, Number(toneField.text) || -12))
        }
        return out
    }
    function accept() {
        if (editId) {
            timeline.setItemSettings(editId, item)
        } else {
            const seconds = leader ? 11 : prefs.timelineStillSeconds
            const ids = timeline.addSynthetic(kind, program.position, Math.round(seconds * timeline.fps), settings())
            if (ids.length > 0 && (kind === "matte" || kind === "adjustment"))
                Ui.effectControlsRequested()
        }
        close()
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Text { visible: !dialog.editId; text: qsTr("Video Settings"); color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
        GridLayout {
            visible: !dialog.editId
            Layout.fillWidth: true
            columns: 2
            rowSpacing: 6
            columnSpacing: 10
            Text { text: qsTr("Width:"); color: Style.textDim }
            PTextField { id: widthField; objectName: "newItemWidth"; Layout.preferredWidth: 80; validator: IntValidator { bottom: 16; top: 16384 } }
            Text { text: qsTr("Height:"); color: Style.textDim }
            PTextField { id: heightField; objectName: "newItemHeight"; Layout.preferredWidth: 80; validator: IntValidator { bottom: 16; top: 16384 } }
            Text { text: qsTr("Timebase:"); color: Style.textDim }
            PComboBox {
                id: timebaseBox
                Layout.fillWidth: true
                boxed: true
                model: dialog.timebases.map(t => (t[0] / t[1]).toFixed(t[1] === 1 ? 0 : 2) + qsTr(" fps"))
            }
            Text { text: qsTr("Pixel Aspect Ratio:"); color: Style.textDim }
            PComboBox { id: aspectBox; objectName: "newItemAspect"; Layout.fillWidth: true; boxed: true; model: dialog.aspects.map(a => a[1]) }
            Text { visible: dialog.hasAudio; text: qsTr("Audio Sample Rate:"); color: Style.textDim }
            PComboBox { id: rateBox; visible: dialog.hasAudio; Layout.fillWidth: true; boxed: true; model: dialog.rates.map(r => r + " Hz") }
            Text { visible: dialog.kind === "bars" || dialog.kind === "hdBars"; text: qsTr("Tone Level:"); color: Style.textDim }
            RowLayout {
                visible: dialog.kind === "bars" || dialog.kind === "hdBars"
                PTextField { id: toneField; objectName: "newItemTone"; Layout.preferredWidth: 60 }
                Text { text: qsTr("dB (1 kHz, referenced to 0 dBFS)"); color: Style.textDim; font.pixelSize: Style.small }
            }
        }
        // The leader's own setup.
        Text { visible: dialog.leader; Layout.topMargin: 4; text: qsTr("Leader Setup"); color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
        GridLayout {
            visible: dialog.leader
            Layout.fillWidth: true
            columns: 4
            rowSpacing: 6
            columnSpacing: 10
            Repeater {
                model: [{ key: "wipeColor", label: qsTr("Wipe Color") }, { key: "backgroundColor", label: qsTr("Background Color") },
                        { key: "lineColor", label: qsTr("Line Color") }, { key: "targetColor", label: qsTr("Target Color") },
                        { key: "numeralColor", label: qsTr("Numeral Color") }]
                RowLayout {
                    required property var modelData
                    Layout.columnSpan: 2
                    spacing: 8
                    ColorSwatch { value: dialog.item[modelData.key] || "#ffffff"; onEdited: (v) => dialog.setItem(modelData.key, v) }
                    Text { text: modelData.label; color: Style.textDim }
                }
            }
        }
        PCheckBox { visible: dialog.leader; objectName: "cueBlipOnOut"; text: qsTr("Cue Blip on Out"); checked: !!dialog.item.cueBlipOnOut; onToggled: dialog.setItem("cueBlipOnOut", checked) }
        PCheckBox { visible: dialog.leader; objectName: "cueBlipOn2"; text: qsTr("Cue Blip on 2"); checked: dialog.item.cueBlipOn2 !== false; onToggled: dialog.setItem("cueBlipOn2", checked) }
        PCheckBox { visible: dialog.leader; objectName: "cueBlipAllSeconds"; text: qsTr("Cue Blip at all Second Starts"); checked: !!dialog.item.cueBlipAllSeconds; onToggled: dialog.setItem("cueBlipAllSeconds", checked) }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { objectName: "newItemOk"; text: qsTr("OK"); primary: true; onClicked: dialog.accept() }
    ]
}
