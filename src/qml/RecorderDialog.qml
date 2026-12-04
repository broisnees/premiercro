import QtQuick
import QtQuick.Layouts

// File > Record Screen: picks what to capture alongside the screen, then
// hands over to the desktop's own picker (a monitor, a window or an area),
// counts down and records. Pause, Resume and Stop stay here; stopping puts
// the recording on a new sequence with its canvas, cursor and zooms.
PDialog {
    id: dialog
    title: qsTr("Record Screen")
    width: 380
    modal: false
    readonly property string phase: screenRecorder.state
    readonly property bool busy: phase !== "idle"

    // GStreamer's first plugin scan takes seconds; doing it while I pick
    // the options keeps the first take from starting late.
    onAboutToShow: screenRecorder.prepare()

    function clock(seconds) {
        const s = Math.floor(seconds)
        const pad = (n) => (n < 10 ? "0" : "") + n
        return pad(Math.floor(s / 3600)) + ":" + pad(Math.floor(s / 60) % 60) + ":" + pad(s % 60)
    }
    function record() {
        const ok = screenRecorder.start({
            microphone: mic.checked, systemAudio: system.checked, webcam: webcam.checked,
            sidecar: sidecar.checked, hideCursor: hideCursor.checked,
            countdown: [0, 3, 5][countdownBox.currentIndex]
        })
        if (!ok && screenRecorder.lastError !== "")
            Ui.toast(screenRecorder.lastError)
    }

    ColumnLayout {
        width: parent.width
        spacing: 6

        Text {
            Layout.fillWidth: true
            text: qsTr("Record along with the screen")
            color: Style.textDim
            font.family: Style.font
            font.pixelSize: Style.small
            font.capitalization: Font.AllUppercase
            font.weight: Font.DemiBold
        }
        PCheckBox { id: mic; objectName: "recordMic"; text: qsTr("Microphone"); checked: true; enabled: !dialog.busy }
        PCheckBox { id: system; text: qsTr("System Audio"); enabled: !dialog.busy }
        PCheckBox {
            id: webcam
            text: screenRecorder.webcamPresent ? qsTr("Webcam") : qsTr("Webcam (none found)")
            enabled: !dialog.busy && screenRecorder.webcamPresent
        }
        PCheckBox { id: sidecar; text: qsTr("Cursor, Clicks and Keys"); checked: true; enabled: !dialog.busy }
        PCheckBox {
            id: hideCursor
            Layout.leftMargin: 22
            text: qsTr("Hide the System Cursor (redrawn in the edit)")
            checked: true
            enabled: !dialog.busy && sidecar.checked
        }
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: 22
            visible: sidecar.checked && !screenRecorder.inputEvents
            wrapMode: Text.WordWrap
            text: qsTr("Only the cursor's path is saved: clicks and keys need read access to /dev/input (the input group).")
            color: Style.textFaint
            font.family: Style.font
            font.pixelSize: Style.small
        }
        RowLayout {
            Layout.topMargin: 4
            spacing: 8
            Text { text: qsTr("Countdown"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
            PComboBox {
                id: countdownBox
                Layout.preferredWidth: 110
                model: [qsTr("None"), qsTr("3 seconds"), qsTr("5 seconds")]
                currentIndex: 1
                enabled: !dialog.busy
            }
        }

        // The take: its time, or the countdown.
        Rectangle {
            Layout.fillWidth: true
            Layout.topMargin: 6
            implicitHeight: 44
            color: Style.field
            radius: Style.radius
            Row {
                anchors.centerIn: parent
                spacing: 8
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 10; height: 10; radius: 5
                    color: dialog.phase === "recording" ? Style.danger : Style.textFaint
                    SequentialAnimation on opacity {
                        running: dialog.phase === "recording"
                        loops: Animation.Infinite
                        NumberAnimation { to: 0.3; duration: 600 }
                        NumberAnimation { to: 1; duration: 600 }
                    }
                }
                Text {
                    objectName: "recordClock"
                    text: dialog.phase === "countdown" ? qsTr("Starting in %1").arg(screenRecorder.countdown)
                          : dialog.phase === "selecting" ? qsTr("Pick what to record")
                          : dialog.phase === "finishing" ? qsTr("Finishing")
                          : dialog.clock(screenRecorder.elapsed) + (dialog.phase === "paused" ? "  " + qsTr("Paused") : "")
                    color: Style.text
                    font.family: Style.font
                    font.pixelSize: 18
                    font.features: { "tnum": 1 }
                    renderType: Text.NativeRendering
                }
            }
        }
    }

    buttons: [
        PButton { text: dialog.busy ? qsTr("Cancel") : qsTr("Close"); onClicked: { if (dialog.busy) screenRecorder.cancel(); else dialog.close() } },
        PButton {
            visible: dialog.phase === "recording" || dialog.phase === "paused"
            text: dialog.phase === "paused" ? qsTr("Resume") : qsTr("Pause")
            onClicked: dialog.phase === "paused" ? screenRecorder.resume() : screenRecorder.pause()
        },
        PButton {
            objectName: "recordButton"
            primary: true
            enabled: screenRecorder.available && dialog.phase !== "finishing" && dialog.phase !== "selecting"
            text: dialog.phase === "recording" || dialog.phase === "paused" || dialog.phase === "countdown" ? qsTr("Stop") : qsTr("Record")
            onClicked: dialog.busy ? screenRecorder.stop() : dialog.record()
        }
    ]

    Connections {
        target: screenRecorder
        function onFinished(sequenceId, file) {
            Ui.toast(qsTr("Recording placed on a new sequence"))
            dialog.close()
        }
        function onFailed(message) { Ui.toast(message) }
    }
}
