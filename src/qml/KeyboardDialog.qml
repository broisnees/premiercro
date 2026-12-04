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

    // Which commands the list shows: "" all, "app" the application's,
    // "tools", or a panel's own (its scope name, as Keymap.scopeOf gives).
    property string scope: ""
    readonly property var scopes: {
        keymap.bindings
        const out = [{ id: "", name: qsTr("All") }, { id: "app", name: qsTr("Application") }, { id: "tools", name: qsTr("Tools") }]
        for (const c of keymap.commandList()) {
            const s = keymap.scopeOf(c.id)
            if (s !== "" && !out.some(o => o.id === s))
                out.push({ id: s, name: c.category })
        }
        return out
    }
    function inScope(c) {
        const s = keymap.scopeOf(c.id)
        return scope === "" || (scope === "app" ? s === "" && c.category !== qsTr("Tools")
                                : scope === "tools" ? c.category === qsTr("Tools") : s === scope)
    }
    readonly property var rows: {
        keymap.bindings // re-run when keys change
        const list = keymap.commandList().filter(c => inScope(c) && (filter === "" || c.label.toLowerCase().indexOf(filter) >= 0
                                             || c.display.join(" ").toLowerCase().indexOf(filter) >= 0))
        list.sort((a, b) => a.category === b.category ? 0 : a.category < b.category ? -1 : 1)
        return list
    }
    // The last assignment that took a key from another command, for the
    // warning under the list: {sequence, id, owner, idKeys, ownerKeys}.
    property var conflict: null
    // Ctrl+Shift held while the dialog opens shows the Clipboard button.
    property bool clipboardButton: false
    onAboutToShow: {
        conflict = null
        pending = null
        notice = ""
        clipboardButton = (keymap.keyboardModifiers() & (Qt.ControlModifier | Qt.ShiftModifier)) === (Qt.ControlModifier | Qt.ShiftModifier)
    }
    function selectCommand(id) {
        filter = ""
        searchField.text = ""
        if (!rows.some(c => c.id === id))
            scope = ""
        selectedCommand = id
        const index = rows.findIndex(c => c.id === id)
        if (index >= 0)
            list.positionViewAtIndex(index, ListView.Center)
    }
    readonly property string customName: qsTr("Custom")
    readonly property var presetNames: keymap.currentPreset === "" ? [customName].concat(keymap.presets) : keymap.presets

    // The key on the drawn keyboard plus the modifiers held there, as a
    // sequence the keymap understands.
    // `held` adds the modifiers physically down (Qt flags), as when a
    // command is dropped on a key with Ctrl or Shift held.
    function sequenceFor(key, held) {
        const flags = held || 0
        const down = { Ctrl: (flags & Qt.ControlModifier) !== 0, Alt: (flags & Qt.AltModifier) !== 0,
                       Shift: (flags & Qt.ShiftModifier) !== 0, Meta: (flags & Qt.MetaModifier) !== 0 }
        const mods = board.order.filter(m => board.modifiers.includes(m) || down[m])
        return mods.concat([key]).join("+")
    }
    // A key already in use asks first: `pending` holds the assignment until
    // Reassign (or Enter) takes the key, Cancel (or Escape) leaves both
    // commands as they were. Taking it silently, with a warning after,
    // read as though the shortcut hadn't been set.
    property var pending: null
    function assign(id, sequence) {
        if (id === "" || sequence === "")
            return
        const owner = keymap.conflictFor(id, sequence)
        notice = ""
        if (owner !== "") {
            pending = { sequence: sequence, id: id, owner: owner }
            catcher.forceActiveFocus()
            return
        }
        keymap.addKey(id, sequence)
        conflict = null
    }
    function confirmPending() {
        if (!pending)
            return
        const p = pending
        pending = null
        conflict = { sequence: p.sequence, id: p.id, owner: p.owner, idKeys: keymap.keys(p.id), ownerKeys: keymap.keys(p.owner) }
        keymap.addKey(p.id, p.sequence)
    }
    function cancelPending() { pending = null }
    // The warning's Undo puts both commands' keys back; Clear takes the
    // key off the command I just gave it to, leaving it free.
    function undoConflict() {
        if (!conflict)
            return
        keymap.setKeys(conflict.id, conflict.idKeys)
        keymap.setKeys(conflict.owner, conflict.ownerKeys)
        conflict = null
    }
    function clearConflict() {
        if (!conflict)
            return
        keymap.removeKey(conflict.id, conflict.sequence)
        conflict = null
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
                onClicked: prompt.ask(qsTr("Save Keyboard Preset"), keymap.presets.indexOf(keymap.currentPreset) > 2 ? keymap.currentPreset : qsTr("My Shortcuts"),
                                      (name) => { if (keymap.savePreset(name)) dialog.notice = qsTr("Saved “%1”.").arg(name.trim()) })
            }
            PButton {
                text: qsTr("Delete")
                enabled: keymap.presets.indexOf(keymap.currentPreset) > 2
                onClicked: {
                    const name = keymap.currentPreset
                    confirm.ask(qsTr("Delete “%1”?").arg(name), qsTr("The keys in use stay as they are."), qsTr("Delete"),
                                () => keymap.deletePreset(name))
                }
            }
            PButton { text: qsTr("Import…"); onClicked: win.openFiles("keyboardImport", qsTr("Import Keyboard Shortcuts"), false, qsTr("Keyboard shortcuts"), ["*.kys", "*.json"]) }
            PButton {
                text: qsTr("Export…")
                onClicked: win.saveFile("keyboardExport", qsTr("Export Keyboard Shortcuts"),
                                        (keymap.currentPreset || dialog.customName) + ".kys", qsTr("Keyboard shortcuts"), ["*.kys", "*.json"])
            }
            PButton {
                objectName: "keyboardClipboard"
                visible: dialog.clipboardButton
                text: qsTr("Clipboard")
                onClicked: { keymap.copyText(keymap.listText()); dialog.notice = qsTr("Copied every command and its keys.") }
            }
            Item { Layout.fillWidth: true }
            PComboBox {
                objectName: "keyboardScope"
                Layout.preferredWidth: 170
                model: dialog.scopes.map(s => s.name)
                currentIndex: Math.max(0, dialog.scopes.findIndex(s => s.id === dialog.scope))
                onActivated: (index) => {
                    dialog.scope = dialog.scopes[index].id
                    board.panelScope = dialog.scope === "app" || dialog.scope === "tools" ? "" : dialog.scope
                }
            }
            PTextField { id: searchField; Layout.preferredWidth: 220; placeholderText: qsTr("Search commands or keys"); onTextChanged: dialog.filter = text.toLowerCase() }
        }

        // Modifier toggles and the legend.
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Text { text: qsTr("Modifiers:"); color: Style.textDim; font.pixelSize: Style.small }
            Repeater {
                // The Mac's own names: Qt's Ctrl is the Command key there.
                model: Qt.platform.os === "osx"
                       ? [["Ctrl", qsTr("⌘ Command")], ["Shift", qsTr("⇧ Shift")], ["Alt", qsTr("⌥ Option")], ["Meta", qsTr("⌃ Control")]]
                       : [["Ctrl", qsTr("Ctrl")], ["Shift", qsTr("Shift")], ["Alt", qsTr("Alt")], ["Meta", qsTr("Super")]]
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
            Rectangle { width: 12; height: 12; radius: 2; color: board.panelColor; Layout.leftMargin: 8; visible: board.panelScope !== "" }
            Text { text: qsTr("Panel"); color: Style.textDim; font.pixelSize: Style.small; visible: board.panelScope !== "" }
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
            onCommandDropped: (id, key) => dialog.assign(id, dialog.sequenceFor(key, keymap.keyboardModifiers()))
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
                    WheelScroller {}
                    id: list
                    anchors.fill: parent
                    anchors.margins: 1
                    clip: true
                    model: dialog.rows
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: PScrollBar {}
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
                                objectName: "addShortcut"
                                icon: "plus"
                                iconSize: 11
                                // Says what it does, and that it's listening.
                                text: dialog.recording === line.modelData.id ? qsTr("Type shortcut…")
                                      : line.modelData.display.length === 0 ? qsTr("Add") : ""
                                flat: dialog.recording !== line.modelData.id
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
                        WheelScroller {}
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        model: dialog.keyDetails
                        delegate: RowLayout {
                            required property var modelData
                            width: ListView.view.width
                            height: 24
                            spacing: 6
                            Rectangle { width: 8; height: 8; radius: 2; color: modelData.kind === "panel" ? board.panelColor : modelData.kind === "tool" ? board.toolColor : board.appColor }
                            Text {
                                Layout.preferredWidth: 80
                                text: modelData.mods === "" ? qsTr("(none)") : modelData.mods
                                color: modelData.mods === board.currentMods ? Style.strong : Style.textDim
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
            visible: dialog.notice !== "" || dialog.conflict === null
            text: dialog.notice
            color: Style.warning
            font.pixelSize: Style.small
            wrapMode: Text.Wrap
            renderType: Text.NativeRendering
        }
        // A key in use: which command has it, and the choice.
        Rectangle {
            objectName: "keyboardPending"
            visible: dialog.pending !== null
            Layout.fillWidth: true
            implicitHeight: 40
            radius: 6
            color: Qt.alpha(Style.warning, 0.12)
            border.color: Qt.alpha(Style.warning, 0.45)
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 6
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    text: dialog.pending ? qsTr("%1 is already used by “%2”. Give it to “%3” instead?")
                                           .arg(keymap.nativeText(dialog.pending.sequence)).arg(keymap.labelFor(dialog.pending.owner)).arg(keymap.labelFor(dialog.pending.id)) : ""
                    color: Style.strong
                    font.pixelSize: Style.body
                    elide: Text.ElideRight
                }
                PButton { objectName: "pendingCancel"; text: qsTr("Cancel"); compact: true; onClicked: dialog.cancelPending() }
                PButton { objectName: "pendingReassign"; text: qsTr("Reassign"); compact: true; primary: true; onClicked: dialog.confirmPending() }
            }
        }
        // A key taken from another command: say which (click it to find
        // it in the list), with Undo and Clear.
        RowLayout {
            objectName: "keyboardConflict"
            visible: dialog.conflict !== null
            Layout.fillWidth: true
            spacing: 8
            Icon { name: "help"; size: 12; color: Style.warning }
            Text {
                text: dialog.conflict ? qsTr("%1 was in use by").arg(keymap.nativeText(dialog.conflict.sequence)) : ""
                color: Style.warning
                font.pixelSize: Style.small
                renderType: Text.NativeRendering
            }
            Text {
                text: dialog.conflict ? "“" + keymap.labelFor(dialog.conflict.owner) + "”" : ""
                color: Style.accent
                font.pixelSize: Style.small
                font.underline: ownerMouse.containsMouse
                renderType: Text.NativeRendering
                MouseArea { id: ownerMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: dialog.selectCommand(dialog.conflict.owner) }
            }
            Text {
                Layout.fillWidth: true
                text: dialog.conflict ? qsTr("and now runs “%1”.").arg(keymap.labelFor(dialog.conflict.id)) : ""
                color: Style.warning
                font.pixelSize: Style.small
                elide: Text.ElideRight
                renderType: Text.NativeRendering
            }
            PButton { objectName: "conflictUndo"; text: qsTr("Undo"); onClicked: dialog.undoConflict() }
            PButton { objectName: "conflictClear"; text: qsTr("Clear"); onClicked: dialog.clearConflict() }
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
        Drag.keys: ["a1edit/command"]
        Drag.hotSpot.x: 10
        Drag.hotSpot.y: 11
        Text { id: ghostText; anchors.centerIn: parent; text: commandGhost.label; color: "white"; font.pixelSize: Style.small }
    }
    // Captures the next key press while recording.
    Item {
        id: catcher
        focus: dialog.recording !== "" || dialog.pending !== null
        Keys.onPressed: (event) => {
            if (dialog.pending) {
                event.accepted = true
                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                    dialog.confirmPending()
                else if (event.key === Qt.Key_Escape)
                    dialog.cancelPending()
                return
            }
            if (dialog.recording === "")
                return
            event.accepted = true
            if (event.key === Qt.Key_Escape) {
                dialog.recording = ""
                dialog.notice = ""
                return
            }
            // Numpad + and - type relative timecodes ("+15"), so they stay free.
            if ((event.modifiers & Qt.KeypadModifier) && (event.key === Qt.Key_Plus || event.key === Qt.Key_Minus)) {
                dialog.notice = qsTr("Numpad + and - are reserved for entering relative timecode.")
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
