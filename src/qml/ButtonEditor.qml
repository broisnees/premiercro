import QtQuick
import QtQuick.Layouts

// Button Editor: every button a monitor can carry above, the monitor's own
// row below. Drag a button (or click it) into the row; drag buttons along
// the row to reorder them, or off it to take them away. OK keeps the row in
// Preferences; Reset Layout brings back the default one.
PDialog {
    id: dialog
    title: qsTr("Button Editor")
    width: 760
    property string monitorRole: "program"
    property Item transport: null
    property var draft: []
    property int picked: -1 // the button picked in the row, for Remove and the arrows
    readonly property string prefKey: monitorRole === "source" ? "monitorSourceButtons" : "monitorProgramButtons"
    readonly property var available: transport ? transport.catalog.filter(b => transport.allowed(b)) : []

    function openFor(role) {
        monitorRole = role
        transport = Ui.panelItems[role] ? Ui.panelItems[role].transport : null
        draft = (prefs[prefKey] || []).slice()
        picked = -1
        open()
    }
    function insert(id, index) {
        const next = draft.slice()
        next.splice(index < 0 || index > next.length ? next.length : index, 0, id)
        draft = next
        picked = index < 0 || index > draft.length - 1 ? draft.length - 1 : index
    }
    function move(from, to) {
        if (from === to || from < 0)
            return
        const next = draft.slice()
        const [id] = next.splice(from, 1)
        next.splice(to > from ? to - 1 : to, 0, id)
        draft = next
        picked = to > from ? to - 1 : to
    }
    function remove(index) {
        if (index < 0 || index >= draft.length)
            return
        const next = draft.slice()
        next.splice(index, 1)
        draft = next
        picked = -1
    }
    function resetLayout() {
        draft = prefs.defaultValue(prefKey).slice()
        picked = -1
    }
    function buttonFor(id) { return transport ? transport.find(id) : null }
    function iconFor(id) { const b = buttonFor(id); return id === "spacer" ? "spacer" : b ? b.icon : "" }
    function labelFor(id) { const b = buttonFor(id); return id === "spacer" ? qsTr("Spacer") : b ? transport.label(b) : id }
    // Where a drop at x (in the row's coordinates) lands among the buttons.
    function indexAt(x) {
        let index = 0
        for (let i = 0; i < rowRepeater.count; ++i) {
            const item = rowRepeater.itemAt(i)
            if (item && x > item.x + item.width / 2)
                index = i + 1
        }
        return index
    }

    ColumnLayout {
        width: parent.width
        spacing: 10
        Text {
            Layout.fillWidth: true
            text: qsTr("Drag buttons into the row below, or click one to add it at the end. Drag buttons along the row to reorder them, or out of it to remove them.")
            wrapMode: Text.Wrap
            color: Style.textDim
            font.pixelSize: Style.small
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: palette.implicitHeight + 16
            color: Style.field
            border.color: Style.fieldBorder
            radius: Style.radius
            Flow {
                id: palette
                x: 8; y: 8
                width: parent.width - 16
                spacing: 6
                Repeater {
                    model: dialog.available.map(b => b.id).concat(["spacer"])
                    Chip {
                        required property string modelData
                        buttonId: modelData
                        fromIndex: -1
                        objectName: "palette-" + modelData
                    }
                }
            }
        }
        Text { text: dialog.monitorRole === "source" ? qsTr("Source Monitor") : qsTr("Program Monitor"); color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
        Rectangle {
            id: rowBox
            Layout.fillWidth: true
            Layout.preferredHeight: 44
            color: rowDrop.containsDrag ? Qt.alpha(Style.accent, 0.12) : Style.panel
            border.color: rowDrop.containsDrag ? Style.accent : Style.fieldBorder
            radius: Style.radius
            Row {
                id: buttonRow
                anchors.centerIn: parent
                spacing: 2
                Repeater {
                    id: rowRepeater
                    model: dialog.draft
                    Chip {
                        required property string modelData
                        required property int index
                        buttonId: modelData
                        fromIndex: index
                        compact: true
                    }
                }
            }
            // Where a drop would go.
            Rectangle {
                visible: rowDrop.containsDrag
                width: 2
                height: 30
                anchors.verticalCenter: parent.verticalCenter
                color: Style.accent
                x: {
                    const index = dialog.indexAt(rowDrop.dragX - buttonRow.x)
                    const item = rowRepeater.itemAt(Math.min(index, rowRepeater.count - 1))
                    return buttonRow.x + (!item ? 0 : index >= rowRepeater.count ? item.x + item.width + 1 : item.x - 2)
                }
            }
            DropArea {
                id: rowDrop
                anchors.fill: parent
                keys: ["premiercro/transport"]
                property real dragX: 0
                onPositionChanged: (drag) => dragX = drag.x
                onEntered: (drag) => dragX = drag.x
                onDropped: (drop) => {
                    const index = dialog.indexAt(drop.x - buttonRow.x)
                    if (ghost.fromIndex >= 0)
                        dialog.move(ghost.fromIndex, index)
                    else
                        dialog.insert(ghost.buttonId, index)
                    drop.accept()
                }
            }
        }
        RowLayout {
            spacing: 6
            Text {
                Layout.fillWidth: true
                text: dialog.picked >= 0 ? dialog.labelFor(dialog.draft[dialog.picked]) : qsTr("%n button(s) in the row", "", dialog.draft.filter(id => id !== "spacer").length)
                color: Style.textDim
                font.pixelSize: Style.small
            }
            IconButton { icon: "chevronLeft"; tip: qsTr("Move Left"); enabled: dialog.picked > 0; onClicked: dialog.move(dialog.picked, dialog.picked - 1) }
            IconButton { icon: "chevronRight"; tip: qsTr("Move Right"); enabled: dialog.picked >= 0 && dialog.picked < dialog.draft.length - 1; onClicked: dialog.move(dialog.picked, dialog.picked + 2) }
            PButton { text: qsTr("Remove"); enabled: dialog.picked >= 0; onClicked: dialog.remove(dialog.picked) }
        }
    }

    // What follows the pointer while a button is dragged.
    Rectangle {
        id: ghost
        property string buttonId
        property int fromIndex: -1
        parent: dialog.contentItem
        visible: Drag.active
        z: 100
        width: 30
        height: 30
        radius: Style.radius
        color: Qt.alpha(Style.accent, 0.85)
        Drag.keys: ["premiercro/transport"]
        Drag.hotSpot.x: 15
        Drag.hotSpot.y: 15
        Icon { anchors.centerIn: parent; name: dialog.iconFor(ghost.buttonId); size: 16; color: "white" }
    }

    component Chip: Rectangle {
        id: chip
        property string buttonId
        property int fromIndex: -1
        property bool compact: false
        width: compact ? (buttonId === "spacer" ? 14 : 28) : 34
        height: compact ? 28 : 34
        radius: Style.radius
        color: compact && dialog.picked === fromIndex ? Style.selection : chipMouse.containsMouse ? Style.hover : compact ? "transparent" : Style.raised
        border.color: compact && dialog.picked === fromIndex ? Style.accent : compact ? "transparent" : Style.fieldBorder
        Icon {
            anchors.centerIn: parent
            name: dialog.iconFor(chip.buttonId)
            size: chip.buttonId === "spacer" ? 10 : 15
            color: chipMouse.containsMouse ? "white" : Style.textDim
        }
        PTip { visible: chipMouse.containsMouse && !chipMouse.pressed; text: dialog.labelFor(chip.buttonId) }
        MouseArea {
            id: chipMouse
            anchors.fill: parent
            hoverEnabled: true
            drag.target: ghost
            drag.threshold: 4
            onPressed: (event) => {
                const p = mapToItem(ghost.parent, event.x, event.y)
                ghost.x = p.x - 15
                ghost.y = p.y - 15
                ghost.buttonId = chip.buttonId
                ghost.fromIndex = chip.fromIndex
                if (chip.compact)
                    dialog.picked = chip.fromIndex
            }
            drag.onActiveChanged: {
                if (drag.active) {
                    ghost.Drag.active = true
                    return
                }
                const action = ghost.Drag.drop()
                ghost.Drag.active = false
                // Dragged out of the row: gone, as in Premiere.
                if (action === Qt.IgnoreAction && chip.fromIndex >= 0)
                    dialog.remove(chip.fromIndex)
            }
            onClicked: {
                if (!chip.compact)
                    dialog.insert(chip.buttonId, -1)
            }
        }
    }

    footerLeft: PButton { text: qsTr("Reset Layout"); onClicked: dialog.resetLayout() }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            onClicked: {
                prefs.set(dialog.prefKey, dialog.draft)
                dialog.close()
            }
        }
    ]
}
