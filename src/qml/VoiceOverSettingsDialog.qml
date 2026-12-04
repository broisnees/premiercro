import QtQuick
import QtQuick.Layouts

// Voice-Over Record Settings, from a track's microphone button (right-click),
// as Premiere's: what takes are called, the input and which of its channels
// to record, the countdown, preroll and postroll, and a meter to set the
// level by before recording.
PDialog {
    id: dialog
    objectName: "voiceOverSettings"
    title: qsTr("Voice-Over Record Settings")
    width: 430
    modal: false
    // Devices come and go: the list is read each time the dialog opens.
    property var inputs: []
    readonly property int inputIndex: Math.max(0, inputs.findIndex(o => o.id === prefs.audioInputDevice))
    readonly property int channelCount: (inputs[inputIndex] || {}).channels || 1
    // The meter runs while the dialog is open, whatever else wants it.
    property bool meteredBefore: false
    onAboutToShow: { inputs = prefs.audioInputs(); meteredBefore = voiceOver.metering; voiceOver.metering = true; nameField.text = prefs.voiceOverName }
    onAboutToHide: voiceOver.metering = meteredBefore
    // The input in dBFS, -54 at the floor as the dialog's scale is.
    readonly property real levelDb: voiceOver.level > 0 ? 20 * Math.log10(voiceOver.level) : -96
    property real peakDb: -96
    onLevelDbChanged: if (levelDb > peakDb) { peakDb = levelDb; peakHold.restart() }
    Timer { id: peakHold; interval: 1500; onTriggered: dialog.peakDb = dialog.levelDb }

    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 12
        Text { text: qsTr("Name:"); color: Style.text; font.pixelSize: Style.body; Layout.alignment: Qt.AlignRight }
        PTextField {
            id: nameField
            objectName: "voiceOverName"
            Layout.fillWidth: true
            onEditingFinished: prefs.set("voiceOverName", text.trim() || "Voice-over")
        }
        Text { text: qsTr("Source:"); color: Style.text; font.pixelSize: Style.body; Layout.alignment: Qt.AlignRight }
        PComboBox {
            objectName: "voiceOverSource"
            Layout.fillWidth: true
            model: dialog.inputs.map(o => o.name)
            currentIndex: dialog.inputIndex
            onActivated: (index) => {
                prefs.set("audioInputDevice", dialog.inputs[index].id)
                prefs.set("voiceOverInputChannel", -1)
            }
        }
        Text { text: qsTr("Input:"); color: Style.text; font.pixelSize: Style.body; Layout.alignment: Qt.AlignRight }
        PComboBox {
            objectName: "voiceOverInput"
            Layout.fillWidth: true
            // All channels mixed to mono, or one of them.
            model: [dialog.channelCount > 1 ? qsTr("All Channels (Mono Mix)") : qsTr("Mono")]
                   .concat(dialog.channelCount > 1 ? Array.from({ length: dialog.channelCount }, (_, i) => qsTr("Channel %1").arg(i + 1)) : [])
            currentIndex: Math.min(count - 1, prefs.voiceOverInputChannel + 1)
            onActivated: (index) => prefs.set("voiceOverInputChannel", index - 1)
        }
        Text { text: qsTr("Gain:"); color: Style.text; font.pixelSize: Style.body; Layout.alignment: Qt.AlignRight }
        RowLayout {
            spacing: 8
            PTextField {
                objectName: "voiceOverGain"
                Layout.preferredWidth: 56
                text: Number(prefs.voiceOverGain).toFixed(1)
                horizontalAlignment: TextInput.AlignRight
                validator: DoubleValidator { bottom: -48; top: 24; decimals: 1 }
                onEditingFinished: prefs.set("voiceOverGain", Math.max(-48, Math.min(24, parseFloat(text) || 0)))
            }
            Text { text: qsTr("dB"); color: Style.textDim; font.pixelSize: Style.body }
        }
        Text { text: qsTr("Latency:"); color: Style.text; font.pixelSize: Style.body; Layout.alignment: Qt.AlignRight }
        RowLayout {
            spacing: 8
            PTextField {
                objectName: "voiceOverLatency"
                Layout.preferredWidth: 56
                text: String(prefs.voiceOverLatencyMs)
                horizontalAlignment: TextInput.AlignRight
                validator: IntValidator { bottom: 0; top: 2000 }
                onEditingFinished: prefs.set("voiceOverLatencyMs", Math.max(0, Math.min(2000, parseInt(text) || 0)))
            }
            Text { text: qsTr("ms, dropped from each take so overdubs land in time"); color: Style.textDim; font.pixelSize: Style.body; Layout.fillWidth: true; wrapMode: Text.Wrap }
        }
        Item { width: 1; height: 1 }
        PCheckBox {
            objectName: "voiceOverCountdown"
            text: qsTr("Countdown Sound Cues")
            checked: prefs.voiceOverCountdown
            onToggled: prefs.set("voiceOverCountdown", checked)
        }
        Item { width: 1; height: 1 }
        RowLayout {
            spacing: 8
            PCheckBox {
                objectName: "voiceOverPrerollOn"
                Layout.preferredWidth: 84 // the seconds fields line up
                text: qsTr("Preroll")
                checked: prefs.voiceOverPrerollOn
                onToggled: prefs.set("voiceOverPrerollOn", checked)
            }
            PTextField {
                objectName: "voiceOverPreroll"
                Layout.preferredWidth: 46
                enabled: prefs.voiceOverPrerollOn
                text: String(prefs.voiceOverPreroll)
                horizontalAlignment: TextInput.AlignRight
                validator: IntValidator { bottom: 0; top: 60 }
                onEditingFinished: prefs.set("voiceOverPreroll", Math.max(0, Math.min(60, parseInt(text) || 0)))
            }
            Text { text: qsTr("seconds"); color: Style.textDim; font.pixelSize: Style.body }
        }
        Item { width: 1; height: 1 }
        RowLayout {
            spacing: 8
            PCheckBox {
                objectName: "voiceOverPostrollOn"
                Layout.preferredWidth: 84 // the seconds fields line up
                text: qsTr("Postroll")
                checked: prefs.voiceOverPostrollOn
                onToggled: prefs.set("voiceOverPostrollOn", checked)
            }
            PTextField {
                objectName: "voiceOverPostroll"
                Layout.preferredWidth: 46
                enabled: prefs.voiceOverPostrollOn
                text: String(prefs.voiceOverPostroll)
                horizontalAlignment: TextInput.AlignRight
                validator: IntValidator { bottom: 0; top: 60 }
                onEditingFinished: prefs.set("voiceOverPostroll", Math.max(0, Math.min(60, parseInt(text) || 0)))
            }
            Text { text: qsTr("seconds"); color: Style.textDim; font.pixelSize: Style.body }
        }

        // The input meter: green to -12, yellow to -6, red above, with a
        // peak line that holds a moment, over a -54..0 dB scale.
        Item {
            objectName: "voiceOverMeter"
            Layout.columnSpan: 2
            Layout.fillWidth: true
            Layout.topMargin: 6
            implicitHeight: 34
            readonly property real floorDb: -54
            function xOf(db) { return width * (Math.max(floorDb, Math.min(0, db)) - floorDb) / -floorDb }
            Rectangle {
                id: track
                width: parent.width
                height: 10
                radius: 2
                color: Style.gray(0.08)
                border.color: Style.gray(0.30)
                clip: true
                Row {
                    x: 1; y: 1
                    height: parent.height - 2
                    readonly property real lit: parent.parent.xOf(dialog.levelDb) - 1
                    Rectangle { height: parent.height; width: Math.max(0, Math.min(parent.lit, track.parent.xOf(-12) - 1)); color: "#3fb950" }
                    Rectangle { height: parent.height; width: Math.max(0, Math.min(parent.lit, track.parent.xOf(-6) - 1) - track.parent.xOf(-12) + 1); color: "#d6b62c" }
                    Rectangle { height: parent.height; width: Math.max(0, parent.lit - track.parent.xOf(-6) + 1); color: "#e0483e" }
                }
                Rectangle {
                    visible: dialog.peakDb > track.parent.floorDb
                    x: track.parent.xOf(dialog.peakDb) - 1
                    width: 2
                    height: parent.height
                    color: dialog.peakDb > -6 ? "#ff6b61" : "white"
                }
            }
            Repeater {
                model: [-54, -48, -42, -36, -30, -24, -18, -12, -6, 0]
                Item {
                    required property int modelData
                    x: track.parent.xOf(modelData)
                    y: track.height + 2
                    Rectangle { width: 1; height: 4; color: Style.gray(0.45) }
                    Text {
                        y: 5
                        x: modelData === 0 ? -implicitWidth : modelData === -54 ? 0 : -implicitWidth / 2
                        text: modelData
                        color: Style.textDim
                        font.family: Style.font
                        font.pixelSize: Style.small - 1
                        font.features: { "tnum": 1 }
                    }
                }
            }
        }
    }
    buttons: [
        PButton { text: qsTr("Close"); primary: true; onClicked: { prefs.set("voiceOverName", nameField.text.trim() || "Voice-over"); dialog.close() } }
    ]
}
