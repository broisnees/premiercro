import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Audio Plug-in Manager. Premiercro hosts no third-party
// plug-ins (VST3, AU), so the list is its own audio effects; turning one off
// takes it out of the Effects panel and the mixer's effect slots, as
// disabling a plug-in does in Premiere. Clips that already use it keep it.
PDialog {
    id: manager
    title: qsTr("Audio Plug-in Manager")
    width: 520
    bodyHeight: 460
    property var catalog: []
    property var disabled: []
    function open() {
        catalog = timeline.audioEffectCatalog().slice().sort((a, b) => a.category === b.category ? a.name.localeCompare(b.name) : a.category.localeCompare(b.category))
        const saved = prefs.audioDisabledEffects
        disabled = saved ? Array.from(saved) : []
        visible = true
    }
    function setEnabled(type, on) {
        const next = disabled.filter(t => t !== type)
        if (!on)
            next.push(type)
        disabled = next
        prefs.set("audioDisabledEffects", next)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 8
        Text {
            Layout.fillWidth: true
            text: qsTr("Effects turned off here leave the Effects panel and the Audio Track Mixer's effect slots. Third-party VST3 and Audio Unit plug-ins aren't supported.")
            color: Style.textDim
            font.pixelSize: Style.small
            wrapMode: Text.Wrap
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                WheelScroller {}
                id: list
                objectName: "pluginList"
                anchors.fill: parent
                anchors.margins: 1
                clip: true
                model: manager.catalog
                ScrollBar.vertical: PScrollBar {}
                delegate: Column {
                    required property var modelData
                    required property int index
                    // A category heading over the first effect in it.
                    readonly property bool heading: index === 0 || manager.catalog[index - 1].category !== modelData.category
                    width: ListView.view.width
                    Rectangle {
                        visible: parent.heading
                        width: parent.width
                        height: 22
                        color: Style.header
                        Text { x: 8; anchors.verticalCenter: parent.verticalCenter; text: modelData.category; color: Style.textDim; font.pixelSize: Style.small; font.weight: Font.DemiBold }
                    }
                    PCheckBox {
                        x: 12
                        height: 24
                        text: modelData.name
                        checked: !manager.disabled.includes(modelData.type)
                        onToggled: manager.setEnabled(modelData.type, checked)
                    }
                }
            }
        }
        RowLayout {
            spacing: 8
            PButton { text: qsTr("Enable All"); onClicked: { manager.disabled = []; prefs.set("audioDisabledEffects", []) } }
            PButton {
                text: qsTr("Disable All")
                onClicked: {
                    manager.disabled = manager.catalog.map(e => e.type)
                    prefs.set("audioDisabledEffects", manager.disabled)
                }
            }
            Item { Layout.fillWidth: true }
            Text {
                text: qsTr("%1 of %2 enabled").arg(manager.catalog.length - manager.disabled.filter(t => manager.catalog.some(e => e.type === t)).length).arg(manager.catalog.length)
                color: Style.textDim
                font.pixelSize: Style.small
            }
        }
    }
    buttons: PButton { text: qsTr("OK"); primary: true; onClicked: manager.close() }
}
