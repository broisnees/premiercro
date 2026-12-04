import QtQuick
import QtQuick.Layouts

// Channel Map (Re-map… on an audio effect in Effect Controls): which of the
// clip's channels feed the effect's two inputs, and where its two outputs
// go. Stored on the effect as "inL,inR;outL,outR" (0 left, 1 right, -1
// none); AudioFx routes the sound by it. An output no effect channel goes
// to keeps its dry sound, so mapping one channel processes only that side.
// On a 5.1 bus (a 5.1 track or clip in a 5.1 sequence) the choices are the
// six channels, L R C LFE Ls Rs, so a pair effect can work on the center
// or the surrounds.
PDialog {
    id: dialog
    title: qsTr("Channel Map")
    width: 420
    property int clipId: 0
    property int track: -1     // a track's effect instead of a clip's
    property int slot: -1
    property int effectIndex: -1
    property string effectName
    property var inputs: [0, 1]
    property var outputs: [0, 1]
    // Channels of the bus the effect runs on: 6 for 5.1, else 2.
    property int channels: 2

    // "inL,inR;outL,outR" into inputs and outputs (anything unreadable stays as is).
    function parse(text) {
        const halves = (text || "0,1;0,1").split(";")
        const read = (half, fallback) => {
            const parts = (half || "").split(",").map(v => parseInt(v))
            return [0, 1].map(i => isNaN(parts[i]) ? fallback[i] : Math.max(-1, Math.min(5, parts[i])))
        }
        inputs = read(halves[0], [0, 1])
        outputs = read(halves[1], [0, 1])
    }
    function text() { return inputs.join(",") + ";" + outputs.join(",") }
    function mapOf(fx) {
        const s = (fx && fx.strings || []).find(s => s.key === "channelMap")
        return s ? s.value : "0,1;0,1"
    }
    // A 5.1 track (or a clip on one) mixes on six channels only in a 5.1 sequence.
    function busChannels(trackIndex) {
        const t = timeline.tracks.find(t => t.index === trackIndex)
        return t && t.kind === "5.1" && (timeline.sequenceSettings || {}).audioMix === "5.1" ? 6 : 2
    }
    function openFor(id, fx) {
        const c = timeline.clip(id)
        channels = c ? busChannels(c.track) : 2
        clipId = id
        track = -1
        slot = -1
        effectIndex = fx.index
        effectName = fx.name || ""
        parse(mapOf(fx))
        open()
    }
    function openForTrack(trackIndex, slotIndex, fx) {
        channels = busChannels(trackIndex)
        clipId = 0
        track = trackIndex
        slot = slotIndex
        effectIndex = -1
        effectName = fx.name || ""
        parse(mapOf(fx))
        open()
    }
    function apply() {
        if (clipId)
            timeline.setString(clipId, effectIndex, "channelMap", text())
        else if (track >= 0)
            timeline.setTrackEffectString(track, slot, "channelMap", text())
    }
    function setInput(c, v) { const next = inputs.slice(); next[c] = v; inputs = next }
    function setOutput(c, v) { const next = outputs.slice(); next[c] = v; outputs = next }

    readonly property var choices: channels === 6
        ? [qsTr("1 (L)"), qsTr("2 (R)"), qsTr("3 (C)"), qsTr("4 (LFE)"), qsTr("5 (Ls)"), qsTr("6 (Rs)"), qsTr("None")]
        : [qsTr("1 (Left)"), qsTr("2 (Right)"), qsTr("None")]
    function choiceOf(v) { return v < 0 || v >= channels ? channels : v }
    function valueOf(index) { return index >= channels ? -1 : index }

    ColumnLayout {
        width: parent.width
        spacing: 10
        Text {
            text: dialog.effectName
            color: Style.textDim
            font.family: Style.font
            font.pixelSize: Style.body
        }
        GridLayout {
            columns: 3
            rowSpacing: 8
            columnSpacing: 12
            Text { text: qsTr("Effect Channel"); color: Style.textDim; font.family: Style.font; font.pixelSize: Style.small }
            Text { text: qsTr("Input from"); color: Style.textDim; font.family: Style.font; font.pixelSize: Style.small }
            Text { text: qsTr("Output to"); color: Style.textDim; font.family: Style.font; font.pixelSize: Style.small }
            Repeater {
                model: 2
                delegate: Item {
                    required property int index
                    Layout.columnSpan: 3
                    Layout.fillWidth: true
                    implicitHeight: 24
                    RowLayout {
                        anchors.fill: parent
                        spacing: 12
                        Text {
                            Layout.preferredWidth: 100
                            text: index === 0 ? qsTr("1 (Left)") : qsTr("2 (Right)")
                            color: Style.text
                            font.family: Style.font
                            font.pixelSize: Style.body
                        }
                        PComboBox {
                            objectName: "channelMapIn" + index
                            Layout.preferredWidth: 120
                            model: dialog.choices
                            currentIndex: dialog.choiceOf(dialog.inputs[index])
                            onActivated: (i) => dialog.setInput(index, dialog.valueOf(i))
                        }
                        PComboBox {
                            objectName: "channelMapOut" + index
                            Layout.preferredWidth: 120
                            model: dialog.choices
                            currentIndex: dialog.choiceOf(dialog.outputs[index])
                            onActivated: (i) => dialog.setOutput(index, dialog.valueOf(i))
                        }
                    }
                }
            }
        }
    }
    footerLeft: PButton {
        text: qsTr("Default")
        onClicked: dialog.parse("0,1;0,1")
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { objectName: "channelMapOk"; text: qsTr("OK"); primary: true; onClicked: { dialog.apply(); dialog.close() } }
    ]
}
