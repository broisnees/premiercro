import QtQuick
import QtQuick.Layouts

// A color value: swatch plus a popup with presets and a hex field.
Item {
    id: swatch
    property string value: "#ffffff"
    signal edited(string value)
    implicitWidth: 38
    implicitHeight: 18

    Rectangle {
        anchors.fill: parent
        radius: 2
        color: swatch.value
        border.color: "#7a7a7a"
    }
    MouseArea { anchors.fill: parent; onClicked: picker.open() }
    PDialog {
        id: picker
        title: qsTr("Color Picker")
        width: 300
        GridLayout {
            width: parent.width
            columns: 8
            rowSpacing: 6
            columnSpacing: 6
            Repeater {
                model: ["#ffffff", "#d9d9d9", "#9e9e9e", "#5c5c5c", "#2b2b2b", "#000000", "#ef5a52", "#e8b13c",
                        "#e4d04a", "#6cc08a", "#3cc4b4", "#2d8ceb", "#4a6fe3", "#9b93f0", "#d14ea8", "#c8a47e"]
                Rectangle {
                    required property string modelData
                    width: 26; height: 26; radius: 2
                    color: modelData
                    border.color: swatch.value.toLowerCase() === modelData ? Style.accent : "#555"
                    border.width: swatch.value.toLowerCase() === modelData ? 2 : 1
                    MouseArea { anchors.fill: parent; onClicked: swatch.edited(modelData) }
                }
            }
            PTextField {
                Layout.columnSpan: 8
                Layout.fillWidth: true
                text: swatch.value
                onAccepted: if (/^#[0-9a-fA-F]{6}$/.test(text)) swatch.edited(text)
            }
        }
        buttons: PButton { text: qsTr("OK"); primary: true; onClicked: picker.close() }
    }
}
