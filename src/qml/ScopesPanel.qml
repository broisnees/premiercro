import QtQuick
import QtQuick.Layouts
import Premiercro

// Lumetri Scopes: what the Program monitor shows, measured. Right-click
// for the scope type, as in Premiere; the slider sets trace brightness.
Rectangle {
    id: panel
    color: "black"
    property string mode: "waveform"
    readonly property var modes: [
        { id: "waveform", name: qsTr("Waveform (Luma)") },
        { id: "waveformRgb", name: qsTr("Waveform (RGB)") },
        { id: "parade", name: qsTr("Parade (RGB)") },
        { id: "vectorscope", name: qsTr("Vectorscope YUV") },
        { id: "histogram", name: qsTr("Histogram") }
    ]

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Scope {
            id: scope
            Layout.fillWidth: true
            Layout.fillHeight: true
            mode: panel.mode
            brightness: brightnessSlider.value
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.RightButton
                onPressed: modeMenu.popup()
            }
            Text {
                anchors.centerIn: parent
                visible: !scope.hasFrame
                text: qsTr("Scopes measure the Program monitor. Play or move the playhead to fill them.")
                color: Style.textFaint
                font.pixelSize: Style.body
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 30
            color: Style.header
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                spacing: 8
                PComboBox {
                    Layout.preferredWidth: 170
                    model: panel.modes.map(m => m.name)
                    currentIndex: panel.modes.findIndex(m => m.id === panel.mode)
                    onActivated: (index) => panel.mode = panel.modes[index].id
                }
                Item { Layout.fillWidth: true }
                Text { text: qsTr("Brightness"); color: Style.textDim; font.pixelSize: Style.small }
                PSlider {
                    id: brightnessSlider
                    Layout.preferredWidth: 100
                    from: 0.25
                    to: 4
                    value: 1
                }
            }
        }
    }
    PMenu {
        id: modeMenu
        Repeater {
            model: panel.modes
            PMenuItem {
                required property var modelData
                text: modelData.name
                checkable: true
                checked: panel.mode === modelData.id
                onTriggered: panel.mode = modelData.id
            }
        }
    }
}
