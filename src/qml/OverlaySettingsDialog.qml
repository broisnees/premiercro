import QtQuick
import QtQuick.Layouts

// Overlay Settings: what the monitors print in each corner while Overlays
// is on (timecode, the clip or sequence name, duration, the frame number,
// marker, In/Out...), how big and how solid, and whether they stay up
// during playback. Settings save to and load from a .json file.
PDialog {
    id: dialog
    title: qsTr("Overlay Settings")
    width: 460
    property var values: ({})
    readonly property var kinds: [["none", qsTr("None")], ["timecode", qsTr("Timecode")], ["name", qsTr("Clip / Sequence Name")],
                                  ["duration", qsTr("Duration")], ["frame", qsTr("Frame Number")], ["inOut", qsTr("In / Out")],
                                  ["marker", qsTr("Marker Name")], ["format", qsTr("Frame Size and Rate")]]
    readonly property var corners: [["topLeft", qsTr("Top Left")], ["topRight", qsTr("Top Right")],
                                    ["bottomLeft", qsTr("Bottom Left")], ["bottomRight", qsTr("Bottom Right")]]

    function openDialog() {
        values = Object.assign({}, prefs.overlaySettings || {})
        open()
    }
    function setValue(key, value) { const next = Object.assign({}, values); next[key] = value; values = next }
    function apply() { prefs.set("overlaySettings", values) }

    ColumnLayout {
        width: parent.width
        spacing: 8
        GridLayout {
            Layout.fillWidth: true
            columns: 2
            rowSpacing: 6
            columnSpacing: 10
            Repeater {
                model: dialog.corners
                delegate: Item {
                    required property var modelData
                    Layout.columnSpan: 2
                    Layout.fillWidth: true
                    implicitHeight: row.implicitHeight
                    RowLayout {
                        id: row
                        width: parent.width
                        Text { Layout.preferredWidth: 110; text: modelData[1] + ":"; color: Style.textDim }
                        PComboBox {
                            objectName: "overlay_" + modelData[0]
                            Layout.fillWidth: true
                            boxed: true
                            model: dialog.kinds.map(k => k[1])
                            currentIndex: Math.max(0, dialog.kinds.findIndex(k => k[0] === (dialog.values[modelData[0]] || "none")))
                            onActivated: (index) => dialog.setValue(modelData[0], dialog.kinds[index][0])
                        }
                    }
                }
            }
            Text { text: qsTr("Opacity:"); color: Style.textDim }
            HotNumber { Layout.fillWidth: true; from: 10; to: 100; decimals: 0; suffix: " %"; value: dialog.values.opacity || 70; onEdited: (v) => dialog.setValue("opacity", v) }
            Text { text: qsTr("Text Size:"); color: Style.textDim }
            HotNumber { Layout.fillWidth: true; from: 8; to: 48; decimals: 0; suffix: " px"; value: dialog.values.size || 14; onEdited: (v) => dialog.setValue("size", v) }
        }
        PCheckBox { text: qsTr("Show Overlays during playback"); checked: dialog.values.playback !== false; onToggled: dialog.setValue("playback", checked) }
        RowLayout {
            PButton {
                text: qsTr("Import…")
                onClicked: win.chooseFile(false, qsTr("Import Overlay Settings"), "", qsTr("Overlay settings"), ["*.json"], (path) => {
                    const read = prefs.readJsonFile(path)
                    if (read && typeof read === "object")
                        dialog.values = Object.assign({}, dialog.values, read)
                })
            }
            PButton {
                text: qsTr("Export…")
                onClicked: win.chooseFile(true, qsTr("Export Overlay Settings"), "overlays.json", qsTr("Overlay settings"), ["*.json"],
                                          (path) => prefs.writeJsonFile(path, dialog.values))
            }
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { objectName: "overlayOk"; text: qsTr("OK"); primary: true; onClicked: { dialog.apply(); dialog.close() } }
    ]
}
