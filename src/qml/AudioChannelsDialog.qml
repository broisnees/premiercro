import QtQuick
import QtQuick.Layouts

// Modify Clip > Audio Channels: how the picked media's sound comes into a
// sequence from now on, over the Default Audio Tracks preference. Clips
// already in sequences keep their channels.
PDialog {
    id: dialog
    title: qsTr("Modify Clip")
    width: 440
    property var paths: []
    property int channels: 2
    readonly property var formats: [[-1, qsTr("Use Preference (Default Audio Tracks)")], [0, qsTr("One Clip (Mono, Stereo, 5.1 or Multichannel)")],
                                    [1, qsTr("Mono: a Clip per Channel")], [2, qsTr("Stereo Pairs")], [3, qsTr("Mono as Stereo")]]

    function openFor(keys) {
        paths = keys.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")
                                 && (mediaPool.get(k).hasAudio === true))
        if (paths.length === 0) {
            Ui.toast(qsTr("Select media with sound to modify its audio channels."))
            return
        }
        channels = mediaPool.get(paths[0]).channels || 2
        const current = mediaPool.audioFormat(paths[0])
        formatBox.currentIndex = Math.max(0, formats.findIndex(f => f[0] === current))
        open()
    }
    function accept() {
        mediaPool.setAudioFormat(paths, formats[formatBox.currentIndex][0])
        close()
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.paths.length > 1 ? qsTr("%n clips", "", dialog.paths.length)
                                          : qsTr("Source channels: %1").arg(dialog.channels)
            color: Style.textDim
        }
        RowLayout {
            Text { text: qsTr("Clip Channel Format:"); color: Style.textDim }
            PComboBox {
                id: formatBox
                objectName: "audioChannelsFormat"
                Layout.fillWidth: true
                boxed: true
                model: dialog.formats.map(f => f[1])
            }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Applies the next time the media is edited into a sequence.")
            color: Style.textFaint
            font.pixelSize: Style.small
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { objectName: "audioChannelsOk"; text: qsTr("OK"); primary: true; onClicked: dialog.accept() }
    ]
}
