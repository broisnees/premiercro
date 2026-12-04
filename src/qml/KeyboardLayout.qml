import QtQuick

// A drawn keyboard for the Keyboard Shortcuts dialog. Keys with a command
// under the modifiers held in `modifiers` are colored by kind (purple for
// application commands, green for tools, split when a key has both); a dot
// marks keys that do something with other modifiers. Click a key to pick
// it; drop a command from the list on a key to give it that key.
Item {
    id: board
    property var modifiers: []          // ["Ctrl", "Alt", "Shift", "Meta"] subset
    property string selectedKey: ""
    signal keyClicked(string key)
    signal commandDropped(string id, string key)

    readonly property real unit: Math.min(width / 18.6, 34)
    readonly property real gap: 3
    readonly property color appColor: "#7d5ad0"
    readonly property color toolColor: "#3a9a58"
    // A panel's own keys (panel.<name>.*) show, in blue, only while that
    // panel is picked in the dialog: they work only in it.
    property string panelScope: ""
    readonly property color panelColor: "#2f78b8"
    // Keys whose shifted symbol Qt reports on its own: "?" is Shift+/.
    readonly property var shifted: ({ "?": "/", "+": "=", "~": "`", "!": "1", "@": "2", "#": "3", "$": "4", "%": "5",
                                      "^": "6", "&": "7", "*": "8", "(": "9", ")": "0", "_": "-", ":": ";", "\"": "'",
                                      "<": ",", ">": ".", "{": "[", "}": "]", "|": "\\" })
    readonly property var order: ["Ctrl", "Alt", "Shift", "Meta"]
    function modsText(list) { return order.filter(m => list.includes(m)).join("+") }
    // Splits a portable sequence ("Ctrl+Shift+K", "Ctrl++") into key and modifiers.
    function parse(sequence) {
        let key, mods
        if (sequence === "+") { key = "+"; mods = [] }
        else if (sequence.endsWith("++")) { key = "+"; mods = sequence.slice(0, -2).split("+") }
        else { const parts = sequence.split("+"); key = parts.pop(); mods = parts }
        if (shifted[key] !== undefined) {
            key = shifted[key]
            if (!mods.includes("Shift"))
                mods.push("Shift")
        }
        return { key: key, mods: modsText(mods) }
    }
    function kindOf(command) { return keymap.scopeOf(command.id) !== "" ? "panel" : command.category === qsTr("Tools") ? "tool" : "app" }
    // key -> modifiers -> [{id, label, kind, sequence}]
    readonly property var index: {
        const map = {}
        keymap.bindings // re-run when keys change
        for (const c of keymap.commandList().filter(c => keymap.scopeOf(c.id) === "" || keymap.scopeOf(c.id) === panelScope))
            for (const sequence of c.keys) {
                const p = parse(sequence)
                map[p.key] = map[p.key] || {}
                map[p.key][p.mods] = (map[p.key][p.mods] || []).concat([{ id: c.id, label: c.label, kind: kindOf(c), sequence: sequence }])
            }
        return map
    }
    function commandsOn(key, mods) { return (index[key] || {})[mods] || [] }
    readonly property string currentMods: modsText(modifiers)

    // [label, key, width in units]; null key is a modifier or a key I don't map.
    readonly property var rows: [
        [["Esc", "Esc", 1], ["", null, 0.6], ["F1", "F1", 1], ["F2", "F2", 1], ["F3", "F3", 1], ["F4", "F4", 1], ["", null, 0.4],
         ["F5", "F5", 1], ["F6", "F6", 1], ["F7", "F7", 1], ["F8", "F8", 1], ["", null, 0.4],
         ["F9", "F9", 1], ["F10", "F10", 1], ["F11", "F11", 1], ["F12", "F12", 1]],
        [["`", "`", 1], ["1", "1", 1], ["2", "2", 1], ["3", "3", 1], ["4", "4", 1], ["5", "5", 1], ["6", "6", 1], ["7", "7", 1],
         ["8", "8", 1], ["9", "9", 1], ["0", "0", 1], ["-", "-", 1], ["=", "=", 1], ["Backspace", "Backspace", 2]],
        [["Tab", "Tab", 1.5], ["Q", "Q", 1], ["W", "W", 1], ["E", "E", 1], ["R", "R", 1], ["T", "T", 1], ["Y", "Y", 1], ["U", "U", 1],
         ["I", "I", 1], ["O", "O", 1], ["P", "P", 1], ["[", "[", 1], ["]", "]", 1], ["\\", "\\", 1.5]],
        [["Caps", null, 1.75], ["A", "A", 1], ["S", "S", 1], ["D", "D", 1], ["F", "F", 1], ["G", "G", 1], ["H", "H", 1], ["J", "J", 1],
         ["K", "K", 1], ["L", "L", 1], [";", ";", 1], ["'", "'", 1], ["Enter", "Return", 2.25]],
        [["Shift", "@Shift", 2.25], ["Z", "Z", 1], ["X", "X", 1], ["C", "C", 1], ["V", "V", 1], ["B", "B", 1], ["N", "N", 1], ["M", "M", 1],
         [",", ",", 1], [".", ".", 1], ["/", "/", 1], ["Shift", "@Shift", 2.75]],
        // A Mac keyboard's bottom row (Qt's Ctrl is Command there), else a PC's.
        Qt.platform.os === "osx"
            ? [["fn", null, 1], ["⌃ control", "@Meta", 1.25], ["⌥ option", "@Alt", 1.25], ["⌘ command", "@Ctrl", 1.5], ["Space", "Space", 6],
               ["⌘ command", "@Ctrl", 1.5], ["⌥ option", "@Alt", 1.25], ["⌃ control", "@Meta", 1.25]]
            : [["Ctrl", "@Ctrl", 1.25], ["Super", "@Meta", 1.25], ["Alt", "@Alt", 1.25], ["Space", "Space", 6.25], ["Alt", "@Alt", 1.25],
               ["Super", "@Meta", 1.25], ["Menu", null, 1.25], ["Ctrl", "@Ctrl", 1.25]]
    ]
    readonly property var navigation: [
        [["Ins", "Ins", 1], ["Home", "Home", 1], ["PgUp", "PgUp", 1]],
        [["Del", "Del", 1], ["End", "End", 1], ["PgDn", "PgDown", 1]],
        [["", null, 1], ["", null, 1], ["", null, 1]],
        [["", null, 1], ["↑", "Up", 1], ["", null, 1]],
        [["←", "Left", 1], ["↓", "Down", 1], ["→", "Right", 1]]
    ]
    function toggleModifier(name) {
        modifiers = modifiers.includes(name) ? modifiers.filter(m => m !== name) : modifiers.concat([name])
    }

    implicitHeight: unit * 6.4 + gap * 5

    component Key: Rectangle {
        id: key
        property string label
        property var name: null
        property real units: 1
        readonly property bool isModifier: name !== null && String(name).startsWith("@")
        readonly property var here: name === null || isModifier ? [] : board.commandsOn(name, board.currentMods)
        readonly property bool hasApp: here.some(c => c.kind === "app")
        readonly property bool hasTool: here.some(c => c.kind === "tool")
        readonly property bool hasPanel: here.some(c => c.kind === "panel")
        readonly property bool elsewhere: name !== null && !isModifier && Object.keys(board.index[name] || {}).some(m => m !== board.currentMods)
        readonly property bool held: isModifier && board.modifiers.includes(String(name).substring(1))
        width: units * board.unit - board.gap
        height: board.unit - board.gap
        radius: 3
        opacity: label === "" && name === null ? 0 : 1
        color: held ? Style.accent : hasPanel ? board.panelColor : hasApp && hasTool ? "transparent" : hasApp ? board.appColor : hasTool ? board.toolColor
             : name === null ? Style.panelAlt : Style.raised
        border.width: board.selectedKey !== "" && board.selectedKey === name ? 2 : 1
        border.color: board.selectedKey !== "" && board.selectedKey === name ? "white" : keyDrop.containsDrag ? Style.accent : "#454545"
        // Both kinds: half application, half tool.
        Row {
            visible: key.hasApp && key.hasTool && !key.hasPanel
            anchors.fill: parent
            anchors.margins: 1
            Rectangle { width: parent.width / 2; height: parent.height; color: board.appColor; radius: 2 }
            Rectangle { width: parent.width / 2; height: parent.height; color: board.toolColor; radius: 2 }
        }
        Text {
            x: 4; y: 2
            width: parent.width - 6
            elide: Text.ElideRight
            text: key.label
            color: key.name === null ? Style.textFaint : "white"
            font.pixelSize: Math.max(8, board.unit * 0.3)
            font.weight: Font.DemiBold
        }
        Text {
            visible: key.here.length > 0
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 3 }
            text: key.here.map(c => c.label).join(", ")
            color: "white"
            elide: Text.ElideRight
            font.pixelSize: Math.max(7, board.unit * 0.22)
        }
        Rectangle {
            visible: key.elsewhere
            anchors { right: parent.right; top: parent.top; margins: 3 }
            width: 5; height: 5; radius: 2.5
            color: Style.textDim
        }
        MouseArea {
            id: keyMouse
            anchors.fill: parent
            enabled: key.name !== null
            hoverEnabled: true
            onClicked: {
                if (key.isModifier)
                    board.toggleModifier(String(key.name).substring(1))
                else {
                    board.selectedKey = key.name
                    board.keyClicked(key.name)
                }
            }
        }
        PTip {
            visible: keyMouse.containsMouse && key.here.length > 0
            text: key.here.map(c => c.label).join("\n")
        }
        DropArea {
            id: keyDrop
            anchors.fill: parent
            enabled: key.name !== null && !key.isModifier
            keys: ["a1edit/command"]
            onDropped: (drop) => {
                board.selectedKey = key.name
                board.commandDropped(drop.source.commandId, key.name)
                drop.accept()
            }
        }
    }

    Column {
        id: main
        spacing: board.gap
        Repeater {
            model: board.rows
            Row {
                required property var modelData
                required property int index
                spacing: board.gap
                // A gap under the function row, as on a real keyboard.
                topPadding: index === 1 ? board.unit * 0.35 : 0
                Repeater {
                    model: parent.modelData
                    Key {
                        required property var modelData
                        label: modelData[0]
                        name: modelData[1]
                        units: modelData[2]
                        objectName: modelData[1] ? "key-" + modelData[1] : ""
                    }
                }
            }
        }
    }
    Column {
        x: main.width + board.unit * 0.5
        y: board.unit * 1.35
        spacing: board.gap
        Repeater {
            model: board.navigation
            Row {
                required property var modelData
                spacing: board.gap
                Repeater {
                    model: parent.modelData
                    Key {
                        required property var modelData
                        label: modelData[0]
                        name: modelData[1]
                        units: modelData[2]
                    }
                }
            }
        }
    }
}
