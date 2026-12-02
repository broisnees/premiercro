import QtQuick
import QtQuick.Layouts

// File > Get Properties for: what a media file holds (format, picture,
// sound, length) and where it lives on disk, as Premiere's Properties
// window lists it.
PDialog {
    id: dialog
    title: qsTr("Properties")
    width: 520
    property var rows: []
    function openFor(path) {
        const probe = mediaPool.probe(path)
        const file = prefs.fileDetails(path)
        const list = []
        list.push([qsTr("File Path"), path])
        if (file.size !== undefined) {
            list.push([qsTr("Type"), (path.split(".").pop() || "").toUpperCase()])
            list.push([qsTr("File Size"), (file.size / 1048576).toFixed(2) + " MB"])
            list.push([qsTr("Modified"), file.modified])
        } else {
            list.push([qsTr("Status"), qsTr("Offline")])
        }
        if (probe.hasVideo) {
            list.push([qsTr("Image Size"), probe.mediaWidth + " × " + probe.mediaHeight])
            if (!probe.isStill)
                list.push([qsTr("Frame Rate"), Number(probe.fps).toFixed(2) + " fps"])
            list.push([qsTr("Video Codec"), (probe.videoCodec || "") + (probe.bitDepth > 8 ? " · " + qsTr("%1-bit").arg(probe.bitDepth) : "") + (probe.hdr ? " · " + probe.hdr : "")])
            if (probe.pixelAspect && Math.abs(probe.pixelAspect - 1) > 0.001)
                list.push([qsTr("Pixel Aspect Ratio"), Number(probe.pixelAspect).toFixed(4)])
        }
        if (probe.hasAudio)
            list.push([qsTr("Audio"), (probe.sampleRate || 0) + " Hz, " + (probe.channels === 1 ? qsTr("Mono") : probe.channels === 2 ? qsTr("Stereo") : qsTr("%1 channels").arg(probe.channels)) + (probe.audioCodec ? ", " + probe.audioCodec : "")])
        if (probe.durationUs > 0)
            list.push([qsTr("Duration"), mediaPool.formatDuration(probe.durationUs, probe.fps || timeline.fps)])
        const uses = timeline.usedMedia().includes(path)
        list.push([qsTr("Used in a Sequence"), uses ? qsTr("Yes") : qsTr("No")])
        rows = list
        title = qsTr("Properties: %1").arg(path.split("/").pop())
        open()
    }
    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 6
        columnSpacing: 14
        Repeater {
            model: dialog.rows.length * 2
            Text {
                required property int index
                readonly property var row: dialog.rows[Math.floor(index / 2)]
                readonly property bool label: index % 2 === 0
                text: row ? row[label ? 0 : 1] : ""
                color: label ? Style.textDim : Style.text
                font.pixelSize: Style.body
                renderType: Text.NativeRendering
                horizontalAlignment: label ? Text.AlignRight : Text.AlignLeft
                Layout.alignment: label ? Qt.AlignRight | Qt.AlignTop : Qt.AlignLeft | Qt.AlignTop
                Layout.fillWidth: !label
                wrapMode: label ? Text.NoWrap : Text.WrapAnywhere
            }
        }
    }
    buttons: [
        PButton { text: qsTr("Close"); primary: true; onClicked: dialog.close() }
    ]
}
