import QtQuick
import QtQuick.Layouts

// Edit > Paste Attributes: what the copied clip carries, video and audio
// apart, each with a checkbox (Motion, Opacity, Time Remapping, Volume,
// Channel Volume, Panner, then each added effect), and Scale Attribute
// Times to stretch keyframes to each target clip's length.
PDialog {
    id: dialog
    title: qsTr("Paste Attributes")
    width: 420
    property var attributes: []
    property var checked: ({})
    property bool scaleTimes: true
    readonly property var videoList: attributes.filter(a => a.video)
    readonly property var audioList: attributes.filter(a => !a.video)
    function openNow() {
        attributes = timeline.clipboardAttributes()
        const all = {}
        for (const a of attributes)
            all[a.key] = true
        checked = all
        open()
    }
    function chosen() {
        return attributes.filter(a => checked[a.key]).map(a => a.key)
    }
    ColumnLayout {
        width: parent.width
        spacing: 6
        PCheckBox {
            objectName: "scaleAttributeTimes"
            text: qsTr("Scale Attribute Times")
            checked: dialog.scaleTimes
            onToggled: dialog.scaleTimes = checked
        }
        Text {
            visible: dialog.attributes.length === 0
            text: qsTr("Copy a clip first: there are no attributes to paste.")
            color: Style.textDim
            font.pixelSize: Style.body
            renderType: Text.NativeRendering
        }
        Repeater {
            model: [{ title: qsTr("Video Attributes"), list: dialog.videoList },
                    { title: qsTr("Audio Attributes"), list: dialog.audioList }]
            ColumnLayout {
                id: group
                required property var modelData
                visible: modelData.list.length > 0
                spacing: 4
                PCheckBox {
                    text: group.modelData.title
                    font.weight: Font.DemiBold
                    checked: group.modelData.list.every(a => dialog.checked[a.key])
                    onToggled: {
                        const next = Object.assign({}, dialog.checked)
                        for (const a of group.modelData.list)
                            next[a.key] = checked
                        dialog.checked = next
                    }
                }
                Repeater {
                    model: group.modelData.list
                    PCheckBox {
                        required property var modelData
                        Layout.leftMargin: 20
                        text: modelData.name
                        checked: dialog.checked[modelData.key] === true
                        onToggled: {
                            const next = Object.assign({}, dialog.checked)
                            next[modelData.key] = checked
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
            onClicked: { timeline.pasteAttributesWith(dialog.chosen(), dialog.scaleTimes); dialog.close() }
        }
    ]
}
