import QtQuick
import QtQuick.Layouts
import Premiercro

// The Program Monitor's scope display modes (View > Display Mode): the
// picture swapped for Premiere's reference scopes, one or several at once.
// They measure what the monitor renders underneath.
Rectangle {
    id: scopes
    property string mode: "composite"
    color: "black"
    visible: plots.length > 0
    // Premiere's combinations, in its order.
    readonly property var plots: ({
        allScopes: ["vectorscope", "waveform", "paradeYuv", "parade"],
        vectorscope: ["vectorscope"],
        ycWaveform: ["waveform"],
        ycbcrParade: ["paradeYuv"],
        rgbParade: ["parade"],
        vectWaveYcbcr: ["vectorscope", "waveform", "paradeYuv"],
        vectWaveRgb: ["vectorscope", "waveform", "parade"]
    })[mode] || []
    readonly property var names: ({ vectorscope: qsTr("Vectorscope"), waveform: qsTr("YC Waveform"),
                                    paradeYuv: qsTr("YCbCr Parade"), parade: qsTr("RGB Parade") })

    GridLayout {
        anchors.fill: parent
        anchors.margins: 2
        columns: scopes.plots.length > 1 ? 2 : 1
        rowSpacing: 2
        columnSpacing: 2
        Repeater {
            model: scopes.plots
            Item {
                required property string modelData
                required property int index
                Layout.fillWidth: true
                Layout.fillHeight: true
                // Three plots: the vectorscope takes the left column, as in Premiere.
                Layout.rowSpan: scopes.plots.length === 3 && index === 0 ? 2 : 1
                Scope {
                    anchors.fill: parent
                    mode: modelData
                }
                Text {
                    anchors { right: parent.right; top: parent.top; margins: 4 }
                    text: scopes.names[modelData] || modelData
                    color: Style.textFaint
                    font.pixelSize: Style.small
                }
            }
        }
    }
}
