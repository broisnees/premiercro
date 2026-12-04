import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Text > Align Script: paste the script that was read, and captions are
// made in its own words (spelling, names, punctuation), timed by the
// sequence transcript. Words the transcript misheard or missed are lined up
// around the ones it got.
PDialog {
    id: dialog
    objectName: "alignScriptDialog"
    title: qsTr("Align Script")
    width: 560
    property alias script: scriptField.text
    property alias replaceExisting: replaceBox.checked
    signal aligned(int count)

    function openNow() {
        scriptField.text = ""
        open()
        scriptField.forceActiveFocus()
    }
    function apply() {
        const count = transcriptTools.alignScript(scriptField.text, Number(prefs.captionsMaxChars || 42), replaceBox.checked)
        aligned(count)
        return count
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Text {
            Layout.fillWidth: true
            text: transcriber.sequenceTranscript().length > 0
                  ? qsTr("Paste the script. Captions take its wording and the transcript's timing.")
                  : qsTr("Transcribe the sequence first: the script is timed by its transcript.")
            color: Style.textDim
            font.pixelSize: Style.small
            wrapMode: Text.Wrap
            renderType: Text.NativeRendering
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: 220
            TextArea {
                id: scriptField
                objectName: "alignScriptText"
                color: Style.text
                font.family: Style.font
                font.pixelSize: Style.body
                wrapMode: TextArea.Wrap
                placeholderText: qsTr("The script, as written")
                placeholderTextColor: Style.textFaint
                background: Rectangle { color: Style.field; border.color: scriptField.activeFocus ? Style.accent : Style.fieldBorder; radius: Style.radius }
            }
        }
        PCheckBox { id: replaceBox; checked: true; text: qsTr("Replace the captions already there") }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            objectName: "alignScriptOk"
            text: qsTr("Align")
            primary: true
            enabled: scriptField.text.trim() !== ""
            onClicked: {
                const n = dialog.apply()
                Ui.toast(n > 0 ? qsTr("Made %n caption(s) from the script", "", n) : qsTr("Nothing to align: transcribe the sequence first."))
                if (n > 0)
                    dialog.close()
            }
        }
    ]
}
