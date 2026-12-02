import QtQuick
import QtQuick.Layouts

// Edit > Remove Attributes: the effects the selected clips carry, video and
// audio apart, each with a checkbox; OK takes the checked ones off (the
// fixed ones, Motion, Opacity, Volume and the like, go back to defaults).
PDialog {
    id: dialog
    title: qsTr("Remove Attributes")
    width: 420
    property var ids: []
    property var attributes: []
    property var checked: ({})
    readonly property var videoList: attributes.filter(a => a.video)
    readonly property var audioList: attributes.filter(a => !a.video)
    function openFor(selection) {
        ids = selection
        attributes = timeline.attributesOf(selection)
        const all = {}
        for (const a of attributes)
            all[a.type + (a.video ? ":v" : ":a")] = true
        checked = all
        open()
    }
    function chosen() {
        const types = []
        for (const a of attributes)
            if (checked[a.type + (a.video ? ":v" : ":a")] && !types.includes(a.type))
                types.push(a.type)
        return types
    }
    ColumnLayout {
        width: parent.width
        spacing: 6
        Text {
            visible: dialog.attributes.length === 0
            text: qsTr("The selected clips have no attributes to remove.")
            color: Style.textDim
            font.pixelSize: Style.body
            renderType: Text.NativeRendering
        }
        Repeater {
            model: [{ title: qsTr("Video Attributes"), list: dialog.videoList, suffix: ":v" },
                    { title: qsTr("Audio Attributes"), list: dialog.audioList, suffix: ":a" }]
            ColumnLayout {
                id: group
                required property var modelData
                visible: modelData.list.length > 0
                spacing: 4
                Text {
                    text: group.modelData.title
                    color: Style.text
                    font.pixelSize: Style.body
                    font.weight: Font.DemiBold
                    renderType: Text.NativeRendering
                }
                Repeater {
                    model: group.modelData.list
                    PCheckBox {
                        required property var modelData
                        Layout.leftMargin: 12
                        text: modelData.name
                        checked: dialog.checked[modelData.type + group.modelData.suffix] === true
                        onToggled: {
                            const next = Object.assign({}, dialog.checked)
                            next[modelData.type + group.modelData.suffix] = checked
                            dialog.checked = next
                        }
                    }
                }
            }
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            enabled: dialog.chosen().length > 0
            onClicked: { timeline.removeAttributes(dialog.ids, dialog.chosen()); dialog.close() }
        }
    ]
}
