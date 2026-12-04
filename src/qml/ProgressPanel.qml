import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Progress panel: everything working in the background, with a bar and
// a way to stop it where it can stop.
Item {
    id: progressPanel
    readonly property var jobs: [
        { name: qsTr("Export"), active: exporter.running, progress: exporter.progress, detail: exporter.status, cancel: () => exporter.cancel() },
        { name: qsTr("Render Previews"), active: previews.busy, progress: previews.progress, detail: "", cancel: () => previews.cancel() },
        { name: qsTr("Proxies"), active: proxies.busy, progress: proxies.progress, detail: "", cancel: null },
        { name: mediaJobs.current || qsTr("Warp Stabilizer and Optical Flow"), active: mediaJobs.busy, progress: mediaJobs.progress,
          detail: "", cancel: () => mediaJobs.cancelAll() },
        { name: qsTr("Importing"), active: mediaPool.pending > 0, progress: -1, detail: qsTr("%n file(s) left", "", mediaPool.pending), cancel: null },
        { name: qsTr("Voice-over"), active: voiceOver.recording, progress: -1, detail: qsTr("Recording"), cancel: () => voiceOver.stop() }
    ]
    readonly property var running: jobs.filter(j => j.active)
    Text {
        anchors.centerIn: parent
        visible: parent.running.length === 0
        text: qsTr("Nothing running.")
        color: Style.textFaint
        font.pixelSize: Style.body
    }
    Column {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 10
        // Keyed by the jobs' count, not the fresh list: an import's every
        // file rebuilt the rows before.
        Repeater {
            model: progressPanel.jobs.length
            ColumnLayout {
                required property int index
                readonly property var modelData: progressPanel.jobs[index] || ({})
                visible: modelData.active === true
                width: parent.width
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    Text { Layout.fillWidth: true; text: modelData.name; color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
                    Text { text: modelData.progress >= 0 ? Math.round(modelData.progress * 100) + " %" : modelData.detail; color: Style.textDim; font.pixelSize: Style.small }
                    IconButton { visible: modelData.cancel !== null; icon: "close"; iconSize: 10; tip: qsTr("Stop"); onClicked: modelData.cancel() }
                }
                Rectangle {
                    Layout.fillWidth: true
                    height: 4
                    radius: 2
                    color: "#3a3a3a"
                    Rectangle {
                        width: modelData.progress >= 0 ? parent.width * modelData.progress : parent.width * 0.3
                        height: parent.height
                        radius: 2
                        color: Style.accent
                        SequentialAnimation on x {
                            // Only while it shows: hidden rows (and a hidden
                            // panel) kept it ticking every frame.
                            running: modelData.progress < 0 && parent.visible
                            loops: Animation.Infinite
                            NumberAnimation { from: 0; to: parent.width * 0.7; duration: 900 }
                            NumberAnimation { from: parent.width * 0.7; to: 0; duration: 900 }
                        }
                    }
                }
            }
        }
    }
}
