import QtQuick
import QtQuick.Layouts
import A1Edit

// A color value: swatch plus a popup with presets and a hex field. With a
// `dropperPurpose` it also gets Premiere's eyedropper: armed, the next click
// on the Program monitor picks that pixel (Ctrl-click a 5x5 average), Esc
// or right-click cancels.
Item {
    id: swatch
    property string value: "#ffffff"
    // Unique to what the swatch edits ("swatch:..."); empty, no eyedropper.
    property string dropperPurpose: ""
    readonly property bool dropperArmed: dropperPurpose !== "" && ScopeSource.picking && ScopeSource.pickPurpose === dropperPurpose
    signal edited(string value)
    implicitWidth: dropperPurpose !== "" ? 38 + 4 + 20 : 38
    implicitHeight: 18

    Rectangle {
        width: 38
        height: parent.height
        radius: 2
        color: swatch.value
        border.color: "#7a7a7a"
        MouseArea { anchors.fill: parent; onClicked: picker.open() }
    }
    IconButton {
        objectName: "swatchDropper"
        visible: swatch.dropperPurpose !== ""
        x: 42
        width: 20
        height: parent.height
        icon: "eyedropper"
        iconSize: 13
        checked: swatch.dropperArmed
        tip: qsTr("Eyedropper: click the Program Monitor to pick a color (Ctrl-click averages 5x5 pixels)")
        onClicked: swatch.armDropper(!swatch.dropperArmed)
    }
    function armDropper(on) {
        if (on)
            ScopeSource.startPick(dropperPurpose)
        else if (dropperArmed)
            ScopeSource.cancelPick()
    }
    Connections {
        target: swatch.dropperPurpose !== "" ? ScopeSource : null
        function onPicked(purpose, color) {
            if (purpose === swatch.dropperPurpose && color.valid)
                swatch.edited(color.toString())
        }
    }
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
