import QtQuick
import QtQuick.Layouts

// Audio Gain (G): set, adjust, or normalize the selected audio clips, or
// with the Project panel active the picked master clips (every instance),
// showing the loudest peak they play.
PDialog {
    id: dialog
    title: qsTr("Audio Gain")
    width: 420
    property var ids: []
    // Master clips (the Project panel): their media paths, with ids empty.
    property var paths: []
    property real peak: -96
    property int mode: 2
    function openForMedia(list) {
        paths = list.filter(p => mediaPool.get(p).hasAudio !== false)
        ids = []
        if (paths.length === 0) {
            Ui.toast(qsTr("Pick master clips with sound to change their gain."))
            return
        }
        // The peak the instances play: the file's, with the gain it has.
        let loudest = -96
        for (const p of paths)
            loudest = Math.max(loudest, timeline.mediaPeakDb(p) + timeline.masterAudioGain(p))
        peak = loudest
        setField.text = String(Math.round(timeline.masterAudioGain(paths[0]) * 10) / 10)
        open()
    }
    function apply(db, relative) {
        if (paths.length > 0)
            timeline.setMasterAudioGain(paths, db, relative)
        else
            timeline.setAudioLevel(ids, db, relative)
    }
    function openFor(selection) {
        paths = []
        ids = selection.filter(id => !timeline.clipIsVideo(id))
        if (ids.length === 0) {
            Ui.toast(qsTr("Select audio clips to change their gain."))
            return
        }
        let loudest = -96
        for (const id of ids)
            loudest = Math.max(loudest, timeline.peakDb(id))
        peak = loudest
        open()
    }
    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 8
        columnSpacing: 10
        component Choice: PCheckBox {
            property int value
            checked: dialog.mode === value
            onToggled: dialog.mode = value
        }
        Choice { id: setChoice; value: 0; text: qsTr("Set Gain to:") }
        RowLayout { PTextField { id: setField; Layout.preferredWidth: 70; text: "0"; enabled: dialog.mode === 0 } Text { text: "dB"; color: Style.textDim } }
        Choice { value: 1; text: qsTr("Adjust Gain by:") }
        RowLayout { PTextField { id: adjustField; Layout.preferredWidth: 70; text: "0"; enabled: dialog.mode === 1 } Text { text: "dB"; color: Style.textDim } }
        Choice { value: 2; text: qsTr("Normalize Max Peak to:") }
        RowLayout { PTextField { id: peakField; Layout.preferredWidth: 70; text: "-1"; enabled: dialog.mode === 2 } Text { text: "dB"; color: Style.textDim } }
        Text { Layout.columnSpan: 2; Layout.topMargin: 6; text: qsTr("Peak Amplitude: %1 dB").arg(dialog.peak.toFixed(1)); color: Style.textDim; font.pixelSize: Style.small }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            onClicked: {
                if (dialog.mode === 0)
                    dialog.apply(Number(setField.text), false)
                else if (dialog.mode === 1)
                    dialog.apply(Number(adjustField.text), true)
                else
                    dialog.apply(Number(peakField.text) - dialog.peak, true)
                dialog.close()
            }
        }
    ]
}
