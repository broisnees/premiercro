import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Keyboard Shortcuts, as Premiere lays it out: a preset menu with Save As,
// Delete, Import and Export; a drawn keyboard colored by what each key
// does under the modifiers I pick; every command with its keys below. Click
// + on a command and press a key to add it, drop a command on a key, or
// pick a key and assign the selected command; a key taken from another
// command says so and moves.
PDialog {
    id: dialog
    title: qsTr("Keyboard Shortcuts")
    width: 1060
    bodyHeight: 700
    property string filter: ""
    property string recording: ""
    property string notice: ""
    property string selectedCommand: ""
    property alias selectedKey: board.selectedKey
    property alias modifiers: board.modifiers

    readonly property var rows: {
        keymap.bindings // re-run when keys change
        const list = keymap.commandList().filter(c => filter === "" || c.label.toLowerCase().indexOf(filter) >= 0
                                             || c.display.join(" ").toLowerCase().indexOf(filter) >= 0)
        list.sort((a, b) => a.category === b.category ? 0 : a.category < b.category ? -1 : 1)
        return list
    }
    readonly property string customName: qsTr("Custom")
    readonly property var presetNames: keymap.currentPreset === "" ? [customName].concat(keymap.presets) : keymap.presets

    // The key on the drawn keyboard plus the modifiers held there, as a
    // sequence the keymap understands.
    function sequenceFor(key) {
        const mods = board.order.filter(m => board.modifiers.includes(m))
        return mods.concat([key]).join("+")
    }
    function assign(id, sequence) {
        if (id === "" || sequence === "")
            return
        const owner = keymap.commandFor(sequence)
        keymap.addKey(id, sequence)
        notice = owner && owner !== id
            ? qsTr("%1 was moved from “%2”.").arg(keymap.nativeText(sequence)).arg(keymap.labelFor(owner)) : ""
    }
    // Everything the picked key does, under any modifiers.
    readonly property var keyDetails: {
        const key = board.selectedKey
        if (key === "")
            return []
        const byMods = board.index[key] || {}
        const out = []
        for (const mods in byMods)
            for (const c of byMods[mods])
                out.push({ mods: mods, id: c.id, label: c.label, kind: c.kind, sequence: c.sequence })
        out.sort((a, b) => a.mods.length - b.mods.length || a.mods.localeCompare(b.mods))
        return out
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Text { text: qsTr("Keyboard Layout Preset:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox {
                objectName: "keyboardPreset"
                Layout.preferredWidth: 220
                model: dialog.presetNames
                currentIndex: Math.max(0, dialog.presetNames.indexOf(keymap.currentPreset === "" ? dialog.customName : keymap.currentPreset))
                onActivated: (index) => {
                    const name = dialog.presetNames[index]
                    if (name !== dialog.customName && keymap.loadPreset(name))
                        dialog.notice = qsTr("Loaded “%1”.").arg(name)
                }
            }
            PButton {
                text: qsTr("Save As…")
                onClicked: prompt.ask(qsTr("Save Keyboard Preset"), keymap.currentPreset !== "" && keymap.currentPreset !== keymap.presets[0] ? keymap.currentPreset : qsTr("My Shortcuts"),
                                      (name) => { if (keymap.savePreset(name)) dialog.notice = qsTr("Saved “%1”.").arg(name.trim()) })
            }
            PButton {
                text: qsTr("Delete")
                enabled: keymap.currentPreset !== "" && keymap.currentPreset !== keymap.presets[0]
                onClicked: {
                    const name = keymap.currentPreset
                    confirm.ask(qsTr("Delete “%1”?").arg(name), qsTr("The keys in use stay as they are."), qsTr("Delete"),
                                () => keymap.deletePreset(name))
                }
            }
            PButton { text: qsTr("Import…"); onClicked: win.openFiles("keyboardImport", qsTr("Import Keyboard Shortcuts"), false, qsTr("Keyboard shortcuts"), ["*.json"]) }
            PButton {
                text: qsTr("Export…")
                onClicked: win.saveFile("keyboardExport", qsTr("Export Keyboard Shortcuts"),
                                        (keymap.currentPreset || dialog.customName) + ".json", qsTr("Keyboard shortcuts"), ["*.json"])
            }
            Item { Layout.fillWidth: true }
            PTextField { Layout.preferredWidth: 220; placeholderText: qsTr("Search commands or keys"); onTextChanged: dialog.filter = text.toLowerCase() }
        }

        // Modifier toggles and the legend.
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Text { text: qsTr("Modifiers:"); color: Style.textDim; font.pixelSize: Style.small }
            Repeater {
                model: [["Ctrl", qsTr("Ctrl")], ["Shift", qsTr("Shift")], ["Alt", qsTr("Alt")], ["Meta", qsTr("Super")]]
                PButton {
                    required property var modelData
                    objectName: "modifier-" + modelData[0]
                    text: modelData[1]
                    primary: board.modifiers.includes(modelData[0])
                    onClicked: board.toggleModifier(modelData[0])
                }
            }
            Item { Layout.fillWidth: true }
            Rectangle { width: 12; height: 12; radius: 2; color: board.appColor }
            Text { text: qsTr("Application"); color: Style.textDim; font.pixelSize: Style.small }
            Rectangle { width: 12; height: 12; radius: 2; color: board.toolColor; Layout.leftMargin: 8 }
            Text { text: qsTr("Tools"); color: Style.textDim; font.pixelSize: Style.small }
            Row {
                Layout.leftMargin: 8
                Rectangle { width: 6; height: 12; color: board.appColor }
                Rectangle { width: 6; height: 12; color: board.toolColor }
            }
            Text { text: qsTr("Both"); color: Style.textDim; font.pixelSize: Style.small }
            Rectangle { width: 6; height: 6; radius: 3; color: Style.textDim; Layout.leftMargin: 8 }
            Text { text: qsTr("Used with other modifiers"); color: Style.textDim; font.pixelSize: Style.small }
        }

        KeyboardLayout {
            id: board
            objectName: "keyboardLayout"
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            onCommandDropped: (id, key) => dialog.assign(id, dialog.sequenceFor(key))
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 8

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: Style.field
                border.color: Style.fieldBorder
                ListView {
                    id: list
                    anchors.fill: parent
                    anchors.margins: 1
                    clip: true
                    model: dialog.rows
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    section.property: "category"
                    section.delegate: Rectangle {
                        required property string section
                        width: ListView.view.width
                        height: 24
                        color: Style.raised
                        Text { anchors.verticalCenter: parent.verticalCenter; x: 8; text: section; color: "white"; font.pixelSize: Style.body; font.weight: Font.DemiBold; renderType: Text.NativeRendering }
                    }
                    delegate: Rectangle {
                        id: line
                        required property var modelData
                        width: ListView.view.width
                        height: 28
                        color: dialog.recording === modelData.id || dialog.selectedCommand === modelData.id ? Style.selection : hover.hovered ? Style.hover : "transparent"
                        HoverHandler { id: hover }
                        // Click picks the command; drag it onto a key to give it that key.
                        MouseArea {
                            anchors.fill: parent
                            drag.target: commandGhost
                            drag.threshold: 6
                            onPressed: (event) => {
                                dialog.selectedCommand = line.modelData.id
                                const p = mapToItem(commandGhost.parent, event.x, event.y)
                                commandGhost.x = p.x - 10
                                commandGhost.y = p.y - commandGhost.height / 2
                                commandGhost.commandId = line.modelData.id
                                commandGhost.label = line.modelData.label
                            }
                            drag.onActiveChanged: {
                                if (drag.active) {
                                    commandGhost.Drag.active = true
                                } else {
                                    commandGhost.Drag.drop()
                                    commandGhost.Drag.active = false
                                }
                            }
                        }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 18
                            anchors.rightMargin: 8
                            spacing: 6
                            Text {
                                Layout.preferredWidth: 300
                                text: line.modelData.label + (line.modelData.modified ? "  •" : "")
                                color: Style.text
                                font.pixelSize: Style.body
                                elide: Text.ElideRight
                                renderType: Text.NativeRendering
                            }
                            Repeater {
                                model: line.modelData.keys
                                Rectangle {
                                    required property string modelData
                                    required property int index
                                    height: 20
                                    width: chip.implicitWidth + 30
                                    radius: 3
                                    color: Style.raised
                                    border.color: "#5a5a5a"
                                    Text { id: chip; x: 7; anchors.verticalCenter: parent.verticalCenter; text: line.modelData.display[index]; color: "white"; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                                    IconButton {
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 18; height: 18
                                        icon: "close"; iconSize: 8
                                        onClicked: keymap.removeKey(line.modelData.id, modelData)
                                    }
                                }
                            }
                            IconButton {
                                icon: "plus"
                                iconSize: 11
                                tip: qsTr("Add shortcut: click, then press the keys")
                                checked: dialog.recording === line.modelData.id
                                onClicked: {
                                    dialog.recording = line.modelData.id
                                    dialog.notice = qsTr("Press the new shortcut for “%1” (Escape cancels).").arg(line.modelData.label)
                                    catcher.forceActiveFocus()
                                }
                            }
                            Item { Layout.fillWidth: true }
                            IconButton {
                                visible: line.modelData.modified
                                icon: "undo"
                                iconSize: 12
                                tip: qsTr("Restore default")
                                onClicked: keymap.resetCommand(line.modelData.id)
                            }
                        }
                    }
                }
            }

            // The picked key: what it does with each set of modifiers.
            Rectangle {
                Layout.preferredWidth: 300
                Layout.fillHeight: true
                color: Style.field
                border.color: Style.fieldBorder
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 6
                    Text {
                        Layout.fillWidth: true
                        text: board.selectedKey === "" ? qsTr("Click a key to see its commands.") : qsTr("Key: %1").arg(keymap.nativeText(board.selectedKey) || board.selectedKey)
                        color: board.selectedKey === "" ? Style.textDim : "white"
                        font.pixelSize: Style.body
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                    }
                    ListView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        model: dialog.keyDetails
                        delegate: RowLayout {
                            required property var modelData
                            width: ListView.view.width
                            height: 24
                            spacing: 6
                            Rectangle { width: 8; height: 8; radius: 2; color: modelData.kind === "tool" ? board.toolColor : board.appColor }
                            Text {
                                Layout.preferredWidth: 80
                                text: modelData.mods === "" ? qsTr("(none)") : modelData.mods
                                color: modelData.mods === board.currentMods ? "white" : Style.textDim
                                font.pixelSize: Style.small
                                elide: Text.ElideRight
                            }
                            Text { Layout.fillWidth: true; text: modelData.label; color: Style.text; font.pixelSize: Style.small; elide: Text.ElideRight }
                            IconButton { icon: "close"; iconSize: 8; width: 18; height: 18; tip: qsTr("Remove"); onClicked: keymap.removeKey(modelData.id, modelData.sequence) }
                        }
                    }
                    PButton {
                        objectName: "assignKey"
                        Layout.fillWidth: true
                        enabled: board.selectedKey !== "" && dialog.selectedCommand !== ""
                        text: dialog.selectedCommand === "" ? qsTr("Pick a command to assign")
                              : qsTr("Assign “%1” to %2").arg(keymap.labelFor(dialog.selectedCommand)).arg(dialog.sequenceFor(board.selectedKey))
                        onClicked: dialog.assign(dialog.selectedCommand, dialog.sequenceFor(board.selectedKey))
                    }
                }
            }
        }
        Text {
            Layout.fillWidth: true
            text: dialog.notice
            color: Style.warning
            font.pixelSize: Style.small
            wrapMode: Text.Wrap
            renderType: Text.NativeRendering
        }
    }
    // The command being dragged onto the keyboard.
    Rectangle {
        id: commandGhost
        property string commandId
        property string label
        parent: dialog.contentItem
        visible: Drag.active
        z: 100
        width: ghostText.implicitWidth + 20
        height: 22
        radius: Style.radius
        color: Qt.alpha(Style.accent, 0.9)
        Drag.keys: ["premiercro/command"]
        Drag.hotSpot.x: 10
        Drag.hotSpot.y: 11
        Text { id: ghostText; anchors.centerIn: parent; text: commandGhost.label; color: "white"; font.pixelSize: Style.small }
    }
    // Captures the next key press while recording.
    Item {
        id: catcher
        focus: dialog.recording !== ""
        Keys.onPressed: (event) => {
            if (dialog.recording === "")
                return
            event.accepted = true
            if (event.key === Qt.Key_Escape) {
                dialog.recording = ""
                dialog.notice = ""
                return
            }
            const sequence = keymap.sequenceFor(event.key, event.modifiers)
            if (sequence === "")
                return
            dialog.assign(dialog.recording, sequence)
            dialog.recording = ""
        }
    }
    footerLeft: PButton { text: qsTr("Reset All to Defaults"); onClicked: keymap.resetAll() }
    buttons: PButton { text: qsTr("OK"); primary: true; onClicked: { dialog.recording = ""; dialog.close() } }
}
