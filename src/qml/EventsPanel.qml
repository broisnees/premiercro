import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Events panel: every message the app has shown, newest first, so a
// toast that went by too fast can be read again.
Item {
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            Text { Layout.fillWidth: true; text: qsTr("%n event(s)", "", Ui.events.length); color: Style.textDim; font.pixelSize: Style.small }
            PButton { text: qsTr("Clear"); enabled: Ui.events.length > 0; onClicked: Ui.events = [] }
        }
        ListView {
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: Ui.events
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            delegate: Rectangle {
                required property var modelData
                required property int index
                width: ListView.view.width
                height: Math.max(24, message.implicitHeight + 8)
                color: index % 2 ? Style.panelAlt : "transparent"
                Text { id: stamp; x: 8; y: 4; text: modelData.time; color: Style.textFaint; font.pixelSize: Style.small; font.features: { "tnum": 1 } }
                Text {
                    id: message
                    x: 70; y: 4
                    width: parent.width - 78
                    text: modelData.text
                    color: Style.text
                    font.pixelSize: Style.small
                    wrapMode: Text.WordWrap
                }
            }
            Text {
                anchors.centerIn: parent
                visible: Ui.events.length === 0
                text: qsTr("Nothing yet.")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
    }
}
