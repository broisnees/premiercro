import QtQuick
import QtQuick.Layouts

// File > New > Captions… (and New Captions Track): a caption track of one
// standard, CEA-608, CEA-708, Teletext, Open Subtitling, Australian OP-47 or
// plain Subtitle, on one of its streams. The standard sets how many
// characters and lines a caption may have and what it exports as.
PDialog {
    id: dialog
    title: qsTr("New Captions Track")
    width: 420
    readonly property var standards: [
        { value: "subtitle", label: qsTr("Subtitle") }, { value: "cea608", label: qsTr("CEA-608") },
        { value: "cea708", label: qsTr("CEA-708") }, { value: "teletext", label: qsTr("Teletext") },
        { value: "opensubtitling", label: qsTr("Open Subtitling") }, { value: "op47", label: qsTr("Australian OP-47") }
    ]
    readonly property string standard: standards[Math.max(0, standardBox.currentIndex)].value
    readonly property var info: timeline.captionFormatInfo(standard)
    function openNew() {
        standardBox.currentIndex = 0
        nameField.text = ""
        open()
    }
    function create() {
        const label = standards[standardBox.currentIndex].label
        const stream = streamBox.visible ? streamBox.currentText : ""
        const name = nameField.text.trim() !== "" ? nameField.text.trim()
                   : standard === "subtitle" ? "" : (label + (stream ? " " + stream : ""))
        timeline.addCaptionTrack(name, standard, stream)
        Ui.captionTrack = true
        close()
    }

    GridLayout {
        width: parent.width
        columns: 2
        columnSpacing: 12
        rowSpacing: 10
        Text { text: qsTr("Standard:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox {
            id: standardBox
            objectName: "captionStandard"
            Layout.fillWidth: true
            model: dialog.standards.map(s => s.label)
        }
        Text { text: qsTr("Stream:"); color: Style.text; font.pixelSize: Style.body; visible: streamBox.visible }
        PComboBox {
            id: streamBox
            objectName: "captionStream"
            Layout.fillWidth: true
            visible: (dialog.info.streams || []).length > 0
            model: dialog.info.streams || []
        }
        Text { text: qsTr("Name:"); color: Style.text; font.pixelSize: Style.body }
        PTextField {
            id: nameField
            objectName: "captionTrackName"
            Layout.fillWidth: true
            placeholderText: qsTr("From the standard")
            onAccepted: dialog.create()
        }
        Text {
            Layout.columnSpan: 2
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Style.textDim
            font.pixelSize: Style.small
            text: dialog.info.maxChars > 0
                  ? qsTr("Up to %1 characters a line and %2 lines a caption; exports as .%3.").arg(dialog.info.maxChars).arg(dialog.info.maxLines).arg(dialog.info.sidecar)
                  : qsTr("Any length; exports as .srt or any other caption file.")
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.create() }
    ]
}
