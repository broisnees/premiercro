import QtQuick
import QtQuick.Layouts

// Effect Controls > Save Preset: a name, Premiere's three types for what
// happens to keyframes on a clip of another length, and a description.
PDialog {
    id: dialog
    title: qsTr("Save Preset")
    width: 420
    property int clipId: 0
    property var indexes: []
    property string type: "scale"
    property alias name: nameField.text
    property alias description: descriptionField.text
    function openDialog(id, list) {
        const clip = timeline.clip(id)
        if (!clip || !clip.effects || list.length === 0)
            return
        clipId = id
        indexes = list
        type = "scale"
        nameField.text = list.length === 1 ? clip.effects[list[0]].name : qsTr("Preset")
        descriptionField.text = ""
        open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    function apply() {
        const name = nameField.text.trim()
        if (name === "")
            return
        if (library.savePreset(name, clipId, indexes, type, descriptionField.text))
            close()
    }
    ColumnLayout {
        width: parent.width
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Text { text: qsTr("Name:"); color: Style.text; font.pixelSize: Style.body }
            PTextField {
                id: nameField
                objectName: "presetName"
                Layout.fillWidth: true
                onAccepted: dialog.apply()
            }
        }
        Text { text: qsTr("Type"); color: Style.text; font.pixelSize: Style.body; font.bold: true }
        Repeater {
            model: [
                { key: "scale", label: qsTr("Scale"), tip: qsTr("Keyframes stretch to fit the clip's length.") },
                { key: "in", label: qsTr("Anchor to In Point"), tip: qsTr("Keyframes keep their distance from the clip's first frame.") },
                { key: "out", label: qsTr("Anchor to Out Point"), tip: qsTr("Keyframes keep their distance from the clip's last frame.") }
            ]
            PCheckBox {
                required property var modelData
                Layout.leftMargin: 8
                text: modelData.label
                checked: dialog.type === modelData.key
                // These act as radio buttons: picking one unpicks the others.
                onClicked: { dialog.type = modelData.key; checked = Qt.binding(() => dialog.type === modelData.key) }
                PTip { visible: parent.hovered; text: parent.modelData.tip }
            }
        }
        Text { text: qsTr("Description:"); color: Style.text; font.pixelSize: Style.body }
        PTextField {
            id: descriptionField
            Layout.fillWidth: true
            onAccepted: dialog.apply()
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; enabled: nameField.text.trim() !== ""; onClicked: dialog.apply() }
    ]
}
