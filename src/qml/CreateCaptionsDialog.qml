import QtQuick
import QtQuick.Layouts

// Captions > Create Captions from Transcript: how the transcript breaks
// into captions. Maximum length per line, single or double lines, a
// minimum duration, a gap between captions, or one word per caption.
PDialog {
    id: dialog
    title: qsTr("Create Captions")
    width: 420
    function openNew() {
        maxField.text = String(prefs.captionsMaxChars || 42)
        minField.text = String(prefs.captionsMinSeconds || 0)
        gapField.text = String(prefs.captionsGapFrames || 0)
        linesBox.currentIndex = prefs.captionsLines === 1 ? 1 : 0
        wordBox.checked = prefs.captionsSingleWord === true
        replaceBox.checked = false
        open()
    }
    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 10
        Text { text: qsTr("Maximum length in characters:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PTextField { id: maxField; objectName: "captionsMaxChars"; enabled: !wordBox.checked; Layout.preferredWidth: 70; validator: IntValidator { bottom: 16; top: 200 } }
        Text { text: qsTr("Minimum duration in seconds:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PTextField { id: minField; Layout.preferredWidth: 70; validator: DoubleValidator { bottom: 0; top: 10 } }
        Text { text: qsTr("Gap between captions (frames):"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PTextField { id: gapField; Layout.preferredWidth: 70; validator: IntValidator { bottom: 0; top: 60 } }
        Text { text: qsTr("Lines:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PComboBox { id: linesBox; enabled: !wordBox.checked; Layout.preferredWidth: 140; model: [qsTr("Double"), qsTr("Single")] }
        PCheckBox { id: wordBox; objectName: "captionsSingleWord"; text: qsTr("Single word (one word per caption)"); Layout.columnSpan: 2 }
        PCheckBox { id: replaceBox; text: qsTr("Replace existing captions"); Layout.columnSpan: 2 }
    }
    function apply() {
        const options = { maxChars: parseInt(maxField.text) || 42, minSeconds: parseFloat(minField.text) || 0,
                          gapFrames: parseInt(gapField.text) || 0, lines: linesBox.currentIndex === 1 ? 1 : 2,
                          singleWord: wordBox.checked, replace: replaceBox.checked }
        prefs.set("captionsMaxChars", options.maxChars)
        prefs.set("captionsMinSeconds", options.minSeconds)
        prefs.set("captionsGapFrames", options.gapFrames)
        prefs.set("captionsLines", options.lines)
        prefs.set("captionsSingleWord", options.singleWord)
        const n = transcriber.createCaptionsWith(options)
        Ui.toast(n > 0 ? qsTr("Created %n caption(s).", "", n) : qsTr("The sequence has no transcript yet: Transcribe Sequence first."))
        close()
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("Create"); primary: true; onClicked: dialog.apply() }
    ]
}
