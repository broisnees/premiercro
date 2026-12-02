import QtQuick
import QtQuick.Layouts

// A monitor's transport row, laid out from Preferences so the Button Editor
// can change it: each entry is a button id, or "spacer" for a gap. The "+"
// at the right opens the Button Editor, as in Premiere.
RowLayout {
    id: transport
    required property Item host
    readonly property string prefKey: host.isSource ? "monitorSourceButtons" : "monitorProgramButtons"
    readonly property var layout: prefs[prefKey] || []
    spacing: 2

    // Every button a monitor can carry. `where` limits a button to one
    // monitor; `command` runs through the registry after the monitor takes
    // the keyboard, so Mark In on the Source monitor marks the source clip.
    readonly property var catalog: [
        { id: "addMarker", icon: "addMarker", command: "markers.add" },
        { id: "markIn", icon: "markIn", command: "markers.in" },
        { id: "markOut", icon: "markOut", command: "markers.out" },
        { id: "markClip", icon: "markClip", command: "markers.clip", where: "program" },
        { id: "clearIn", icon: "clearIn", command: "markers.clearIn" },
        { id: "clearOut", icon: "clearOut", command: "markers.clearOut" },
        { id: "goIn", icon: "goIn", command: "markers.goIn" },
        { id: "goOut", icon: "goOut", command: "markers.goOut" },
        { id: "previousMarker", icon: "prevMarker", command: "markers.previous", where: "program" },
        { id: "nextMarker", icon: "nextMarker", command: "markers.next", where: "program" },
        { id: "previousEdit", icon: "toStart", command: "play.previousEdit", where: "program" },
        { id: "nextEdit", icon: "toEnd", command: "play.nextEdit", where: "program" },
        { id: "shuttleLeft", icon: "shuttleLeft", command: "play.shuttleLeft" },
        { id: "stepBack", icon: "stepBack", command: "play.stepBack" },
        { id: "play", icon: "play", command: "play.toggle" },
        { id: "stepForward", icon: "stepForward", command: "play.stepForward" },
        { id: "shuttleRight", icon: "shuttleRight", command: "play.shuttleRight" },
        { id: "playInToOut", icon: "playInOut", command: "play.inToOut" },
        { id: "playAround", icon: "playAround", command: "play.around" },
        { id: "loop", icon: "loop", label: qsTr("Loop Playback") },
        { id: "insert", icon: "insert", command: "clip.insert", where: "source" },
        { id: "overwrite", icon: "overwrite", command: "clip.overwrite", where: "source" },
        { id: "lift", icon: "lift", command: "sequence.lift", where: "program" },
        { id: "extract", icon: "extract", command: "sequence.extract", where: "program" },
        { id: "exportFrame", icon: "camera", command: "file.exportFrame", where: "program" },
        { id: "safe", icon: "safe", command: "view.safeMargins" },
        { id: "proxy", icon: "proxy", label: qsTr("Toggle Proxies") },
        { id: "comparison", icon: "compare", command: "view.comparison", where: "program" },
        { id: "multicam", icon: "multicam", command: "multicam.view", where: "program" },
        { id: "trimMode", icon: "trim", command: "sequence.trimMode", where: "program" },
        { id: "rulers", icon: "ruler", command: "view.rulers", where: "program" }
    ]
    function find(id) { return catalog.find(b => b.id === id) || null }
    function allowed(button) { return button !== null && (!button.where || button.where === host.role) }
    function label(button) { return button.label || Ui.commandLabel(button.command) }
    // On or off for the buttons that toggle something.
    function checked(id) {
        switch (id) {
        case "loop": return host.player.loop
        case "proxy": return host.player.useProxies
        case "safe": return Ui.safeMargins
        case "comparison": return Ui.comparisonView
        case "multicam": return Ui.multicamView
        case "trimMode": return Ui.trimMode
        case "rulers": return prefs.programRulers === true
        }
        return false
    }
    function isEnabled(id) {
        switch (id) {
        case "goIn": return host.markIn >= 0
        case "goOut": return host.markOut >= 0
        case "insert": case "overwrite": return !host.empty
        }
        return true
    }
    function trigger(button) {
        host.activate()
        if (button.id === "loop")
            host.player.loop = !host.player.loop
        else if (button.id === "proxy")
            host.player.useProxies = !host.player.useProxies
        else
            Ui.run(button.command)
    }

    // Premiere's overflow: the buttons that don't fit the monitor's width
    // move into the >> menu, from the right end inward.
    readonly property int slotWidth: 30
    readonly property int spacerWidth: 12
    readonly property var shownIds: layout.filter(id => id === "spacer" || allowed(find(id)))
    readonly property int fitCount: {
        const room = width - 30 - 30 - 8
        let used = 0
        for (let i = 0; i < shownIds.length; ++i) {
            used += shownIds[i] === "spacer" ? spacerWidth : slotWidth + spacing
            if (used > room)
                return i
        }
        return shownIds.length
    }
    readonly property var overflow: shownIds.slice(fitCount).filter(id => id !== "spacer")

    Item { Layout.fillWidth: true }
    Repeater {
        model: transport.shownIds
        Item {
            id: slot
            required property string modelData
            required property int index
            readonly property var button: transport.find(modelData)
            readonly property bool spacer: modelData === "spacer"
            visible: index < transport.fitCount
            implicitWidth: spacer ? transport.spacerWidth : transport.slotWidth
            implicitHeight: 28
            IconButton {
                anchors.fill: parent
                visible: !slot.spacer && slot.button !== null
                objectName: "transport-" + slot.modelData
                icon: slot.spacer || !slot.button ? "" : slot.modelData === "play" && transport.host.player.playing ? "pause" : slot.button.icon
                iconSize: slot.modelData === "play" ? 18 : 17
                tip: slot.button ? transport.label(slot.button) : ""
                shortcut: slot.button && slot.button.command ? (keymap.bindings, keymap.shortcutText(slot.button.command)) : ""
                checked: transport.checked(slot.modelData)
                enabled: transport.isEnabled(slot.modelData)
                onClicked: if (slot.button) transport.trigger(slot.button)
            }
        }
    }
    Item { Layout.fillWidth: true }
    IconButton {
        objectName: "transportOverflow"
        visible: transport.overflow.length > 0
        icon: "chevronsRight"
        iconSize: 15
        implicitWidth: 26
        tip: qsTr("More Buttons")
        onClicked: overflowMenu.popup(this, 0, -overflowMenu.implicitHeight)
        PMenu {
            id: overflowMenu
            implicitWidth: 260
            Instantiator {
                model: transport.overflow
                onObjectAdded: (index, object) => overflowMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => overflowMenu.removeItem(object)
                delegate: PMenuItem {
                    readonly property var button: transport.find(modelData)
                    text: transport.label(button)
                    shortcut: button.command ? (keymap.bindings, keymap.shortcutText(button.command)) : ""
                    checkable: transport.checked(modelData)
                    checked: transport.checked(modelData)
                    enabled: transport.isEnabled(modelData)
                    onTriggered: transport.trigger(button)
                }
            }
        }
    }
    IconButton {
        objectName: "buttonEditorButton"
        icon: "plus"
        iconSize: 16
        implicitWidth: 26
        tip: qsTr("Button Editor")
        onClicked: { transport.host.activate(); Ui.buttonEditorRequested(transport.host.role) }
    }
}
