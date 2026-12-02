import QtQuick
import QtQuick.Layouts

// New Sequence, or Sequence Settings for the open one: presets plus the
// frame size, timebase and track counts.
PDialog {
    id: dialog
    property bool settingsMode: false
    title: settingsMode ? qsTr("Sequence Settings") : qsTr("New Sequence")
    width: 620
    readonly property var presets: [
        { name: "HD 1080p 23.976", w: 1920, h: 1080, n: 24000, d: 1001 },
        { name: "HD 1080p 24", w: 1920, h: 1080, n: 24, d: 1 },
        { name: "HD 1080p 25", w: 1920, h: 1080, n: 25, d: 1 },
        { name: "HD 1080p 29.97", w: 1920, h: 1080, n: 30000, d: 1001 },
        { name: "HD 1080p 30", w: 1920, h: 1080, n: 30, d: 1 },
        { name: "HD 1080p 60", w: 1920, h: 1080, n: 60, d: 1 },
        { name: "HD 720p 30", w: 1280, h: 720, n: 30, d: 1 },
        { name: "UHD 4K 24", w: 3840, h: 2160, n: 24, d: 1 },
        { name: "UHD 4K 30", w: 3840, h: 2160, n: 30, d: 1 },
        { name: "UHD 4K 60", w: 3840, h: 2160, n: 60, d: 1 },
        { name: "Vertical 1080 × 1920 30", w: 1080, h: 1920, n: 30, d: 1 },
        { name: "Square 1080 × 1080 30", w: 1080, h: 1080, n: 30, d: 1 }
    ]
    readonly property var rates: [[24000, 1001], [24, 1], [25, 1], [30000, 1001], [30, 1], [50, 1], [60000, 1001], [60, 1]]

    function openNew() {
        settingsMode = false
        nameField.text = qsTr("Sequence %1").arg(String(timeline.sequences.length + 1).padStart(2, "0"))
        pick(4)
        open()
    }
    function openSettings() {
        settingsMode = true
        const info = timeline.sequenceInfo(timeline.activeSequence)
        nameField.text = info.name
        widthField.text = info.width
        heightField.text = info.height
        rateBox.currentIndex = Math.max(0, rates.findIndex(r => r[0] === info.fpsNum && r[1] === info.fpsDen))
        dropBox.currentIndex = timeline.dropFrame ? 0 : 1
        presetList.currentIndex = -1
        open()
    }
    function pick(index) {
        presetList.currentIndex = index
        const p = presets[index]
        widthField.text = p.w
        heightField.text = p.h
        rateBox.currentIndex = Math.max(0, rates.findIndex(r => r[0] === p.n && r[1] === p.d))
    }

    RowLayout {
        width: parent.width
        spacing: 14
        Rectangle {
            visible: !dialog.settingsMode
            Layout.preferredWidth: 230
            Layout.preferredHeight: 300
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                id: presetList
                anchors.fill: parent
                anchors.margins: 1
                clip: true
                model: dialog.presets
                delegate: Rectangle {
                    required property int index
                    required property var modelData
                    width: ListView.view.width
                    height: 24
                    color: ListView.isCurrentItem ? Style.accent : mouse.containsMouse ? Style.hover : "transparent"
                    Text { anchors.verticalCenter: parent.verticalCenter; x: 8; text: modelData.name; color: "white"; font.pixelSize: Style.body; renderType: Text.NativeRendering }
                    MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; onClicked: dialog.pick(index) }
                }
            }
        }
        GridLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            columns: 2
            columnSpacing: 10
            rowSpacing: 10
            Text { text: qsTr("Sequence Name:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PTextField { id: nameField; Layout.fillWidth: true }
            Text { text: qsTr("Frame Size:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            RowLayout {
                PTextField { id: widthField; Layout.preferredWidth: 70; validator: IntValidator { bottom: 16; top: 16384 } }
                Text { text: "×"; color: Style.textDim; renderType: Text.NativeRendering }
                PTextField { id: heightField; Layout.preferredWidth: 70; validator: IntValidator { bottom: 16; top: 16384 } }
            }
            Text { text: qsTr("Timebase:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox {
                id: rateBox
                Layout.fillWidth: true
                model: ["23.976 fps", "24 fps", "25 fps", "29.97 fps", "30 fps", "50 fps", "59.94 fps", "60 fps"]
            }
            Text {
                visible: rateBox.currentIndex === 3 || rateBox.currentIndex === 6
                text: qsTr("Display Format:")
                color: Style.text
                font.pixelSize: Style.body
                renderType: Text.NativeRendering
            }
            PComboBox {
                id: dropBox
                visible: rateBox.currentIndex === 3 || rateBox.currentIndex === 6
                Layout.fillWidth: true
                model: [qsTr("Drop-Frame Timecode (00;00;00;00)"), qsTr("Non Drop-Frame Timecode (00:00:00:00)")]
            }
            Text { visible: !dialog.settingsMode; text: qsTr("Video Tracks:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PTextField { id: videoTracks; visible: !dialog.settingsMode; text: "3"; Layout.preferredWidth: 60; validator: IntValidator { bottom: 1; top: 32 } }
            Text { visible: !dialog.settingsMode; text: qsTr("Audio Tracks:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PTextField { id: audioTracks; visible: !dialog.settingsMode; text: "3"; Layout.preferredWidth: 60; validator: IntValidator { bottom: 1; top: 32 } }
            Text {
                Layout.columnSpan: 2
                Layout.fillWidth: true
                visible: dialog.settingsMode
                text: qsTr("Changing the timebase keeps every edit at the same time in seconds.")
                color: Style.textDim
                font.pixelSize: Style.small
                wrapMode: Text.Wrap
                renderType: Text.NativeRendering
            }
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            onClicked: {
                const rate = dialog.rates[rateBox.currentIndex]
                const w = parseInt(widthField.text), h = parseInt(heightField.text)
                if (dialog.settingsMode) {
                    timeline.setSequenceFormat(w, h, rate[0], rate[1])
                    timeline.dropFrame = dropBox.currentIndex === 0
                    timeline.renameSequence(timeline.activeSequence, nameField.text)
                } else {
                    timeline.newSequence(nameField.text, w, h, rate[0], rate[1], parseInt(videoTracks.text), parseInt(audioTracks.text))
                }
                dialog.close()
            }
        }
    ]
}
