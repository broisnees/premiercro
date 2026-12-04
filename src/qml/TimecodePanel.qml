import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Timecode panel: big, readable times for the Program or
// Source Monitor, in layers I pick. The first layer is drawn large; the
// rest sit under it. Layers, their monitor and the time display are saved
// with the preferences.
Item {
    id: panel
    readonly property var kinds: [
        { id: "position", name: qsTr("Current Time") },
        { id: "duration", name: qsTr("Duration") },
        { id: "inOut", name: qsTr("In to Out Duration") },
        { id: "remaining", name: qsTr("Remaining") },
        { id: "in", name: qsTr("In Point") },
        { id: "out", name: qsTr("Out Point") },
        { id: "clip", name: qsTr("Clip Name") },
        { id: "track", name: qsTr("Track Name") }
    ]
    readonly property var defaultSettings: ({ format: "timecode", layers: [{ kind: "position", monitor: "program" },
                                                                           { kind: "inOut", monitor: "program" },
                                                                           { kind: "position", monitor: "source" }] })
    readonly property var settings: {
        try {
            const s = JSON.parse(prefs.timecodePanel || "")
            if (s && Array.isArray(s.layers))
                return s
        } catch (e) {}
        return defaultSettings
    }
    function save(next) { prefs.set("timecodePanel", JSON.stringify(next)) }
    function copy() { return JSON.parse(JSON.stringify(settings)) }
    function addLayer(kind, monitor) {
        const next = copy()
        next.layers.push({ kind: kind, monitor: monitor || "program" })
        save(next)
    }
    function removeLayer(index) {
        const next = copy()
        if (next.layers.length <= 1)
            return
        next.layers.splice(index, 1)
        save(next)
    }
    function setLayer(index, kind, monitor) {
        const next = copy()
        next.layers[index] = { kind: kind, monitor: monitor }
        save(next)
    }
    function moveLayer(index, delta) {
        const next = copy()
        const to = index + delta
        if (to < 0 || to >= next.layers.length)
            return
        const layer = next.layers.splice(index, 1)[0]
        next.layers.splice(to, 0, layer)
        save(next)
    }
    function setFormat(format) {
        const next = copy()
        next.format = format
        save(next)
    }
    function reset() { prefs.set("timecodePanel", "") }

    function kindName(kind) { const k = kinds.find(o => o.id === kind); return k ? k.name : kind }
    function playerOf(monitor) { return monitor === "source" ? source : program }
    // A frame count in the chosen display: timecode, or plain frames.
    function show(monitor, frames) {
        if (frames < 0)
            return qsTr("Not Set")
        return settings.format === "frames" ? String(Math.round(frames)) : playerOf(monitor).timecode(frames)
    }
    // What a layer reads, as text; the bindings below re-run on any change.
    function value(layer) {
        const player = playerOf(layer.monitor)
        const isSource = layer.monitor === "source"
        const markIn = isSource ? session.sourceIn : timeline.inPoint
        const markOut = isSource ? session.sourceOut : timeline.outPoint
        switch (layer.kind) {
        case "position": return show(layer.monitor, player.position)
        case "duration": return show(layer.monitor, player.duration)
        case "inOut": return show(layer.monitor, Math.max(0, (markOut >= 0 ? markOut : player.duration) - Math.max(0, markIn)))
        case "remaining": return show(layer.monitor, Math.max(0, (markOut >= 0 ? markOut : player.duration) - player.position))
        case "in": return show(layer.monitor, markIn)
        case "out": return show(layer.monitor, markOut)
        case "clip":
        case "track": {
            if (isSource)
                return layer.kind === "clip" ? (session.sourceName || qsTr("(no clip)")) : qsTr("Source")
            const id = timeline.topVideoClipAt(player.position)
            if (id <= 0)
                return layer.kind === "clip" ? qsTr("(no clip)") : "–"
            const c = timeline.clip(id, player.position)
            return (layer.kind === "clip" ? c.name : c.trackName) || ""
        }
        }
        return ""
    }
    function label(layer) {
        return (layer.monitor === "source" ? qsTr("Source") : qsTr("Program")) + " · " + kindName(layer.kind)
    }
    // A tick so the clip and track layers follow edits as well as the playhead.
    property int edits: 0
    // Hidden, it counts nothing: shown again, one tick catches it up.
    Connections { target: timeline; function onChanged() { if (panel.visible) panel.edits++ } }
    onVisibleChanged: if (visible) edits++

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.RightButton
        onPressed: (event) => { panel.menuIndex = -1; settingsMenu.popup() }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 6
        Repeater {
            model: panel.settings.layers
            Item {
                id: layerItem
                required property var modelData
                required property int index
                readonly property bool big: index === 0
                Layout.fillWidth: true
                Layout.preferredHeight: big ? Math.max(48, Math.min(panel.height * 0.4, panel.width / 6)) : 34
                Text {
                    id: layerLabel
                    anchors { left: parent.left; top: parent.top }
                    text: panel.label(layerItem.modelData)
                    color: Style.textDim
                    font.pixelSize: Style.small
                }
                Text {
                    objectName: "timecodeLayer" + layerItem.index
                    anchors { left: parent.left; right: parent.right; top: layerLabel.bottom; bottom: parent.bottom }
                    text: {
                        // A docked tab behind another reads nothing on each frame.
                        if (!panel.visible)
                            return ""
                        panel.edits
                        program.position; source.position; program.duration; source.duration
                        session.sourceIn; session.sourceOut; timeline.inPoint; timeline.outPoint; session.sourceName
                        panel.settings
                        return panel.value(layerItem.modelData)
                    }
                    color: layerItem.big ? Style.accent : Style.text
                    font.family: Style.font
                    font.pixelSize: layerItem.big ? Math.max(18, height * 0.8) : 16
                    font.features: { "tnum": 1 }
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 10
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.RightButton
                    onPressed: { panel.menuIndex = layerItem.index; settingsMenu.popup() }
                }
            }
        }
        Item { Layout.fillHeight: true }
    }

    // Right-click: change the layer under the pointer, add or remove layers,
    // and choose how times read.
    property int menuIndex: -1
    PMenu {
        id: settingsMenu
        PMenu {
            title: qsTr("Show")
            enabled: panel.menuIndex >= 0
            PMenuItem { text: panel.kindName("position"); onTriggered: panel.setLayer(panel.menuIndex, "position", panel.settings.layers[panel.menuIndex].monitor) }
            PMenuItem { text: panel.kindName("duration"); onTriggered: panel.setLayer(panel.menuIndex, "duration", panel.settings.layers[panel.menuIndex].monitor) }
            PMenuItem { text: panel.kindName("inOut"); onTriggered: panel.setLayer(panel.menuIndex, "inOut", panel.settings.layers[panel.menuIndex].monitor) }
            PMenuItem { text: panel.kindName("remaining"); onTriggered: panel.setLayer(panel.menuIndex, "remaining", panel.settings.layers[panel.menuIndex].monitor) }
            PMenuItem { text: panel.kindName("in"); onTriggered: panel.setLayer(panel.menuIndex, "in", panel.settings.layers[panel.menuIndex].monitor) }
            PMenuItem { text: panel.kindName("out"); onTriggered: panel.setLayer(panel.menuIndex, "out", panel.settings.layers[panel.menuIndex].monitor) }
            PMenuItem { text: panel.kindName("clip"); onTriggered: panel.setLayer(panel.menuIndex, "clip", panel.settings.layers[panel.menuIndex].monitor) }
            PMenuItem { text: panel.kindName("track"); onTriggered: panel.setLayer(panel.menuIndex, "track", panel.settings.layers[panel.menuIndex].monitor) }
        }
        PMenu {
            title: qsTr("Monitor")
            enabled: panel.menuIndex >= 0
            PMenuItem {
                text: qsTr("Program Monitor")
                checkable: true
                checked: panel.menuIndex >= 0 && panel.settings.layers[panel.menuIndex].monitor === "program"
                onTriggered: panel.setLayer(panel.menuIndex, panel.settings.layers[panel.menuIndex].kind, "program")
            }
            PMenuItem {
                text: qsTr("Source Monitor")
                checkable: true
                checked: panel.menuIndex >= 0 && panel.settings.layers[panel.menuIndex].monitor === "source"
                onTriggered: panel.setLayer(panel.menuIndex, panel.settings.layers[panel.menuIndex].kind, "source")
            }
        }
        PMenuItem { text: qsTr("Move Layer Up"); enabled: panel.menuIndex > 0; onTriggered: panel.moveLayer(panel.menuIndex, -1) }
        PMenuItem { text: qsTr("Move Layer Down"); enabled: panel.menuIndex >= 0 && panel.menuIndex < panel.settings.layers.length - 1; onTriggered: panel.moveLayer(panel.menuIndex, 1) }
        PMenuItem { text: qsTr("Remove Layer"); enabled: panel.menuIndex >= 0 && panel.settings.layers.length > 1; onTriggered: panel.removeLayer(panel.menuIndex) }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Add Program Layer"); onTriggered: panel.addLayer("position", "program") }
        PMenuItem { text: qsTr("Add Source Layer"); onTriggered: panel.addLayer("position", "source") }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Timecode"); checkable: true; checked: panel.settings.format !== "frames"; onTriggered: panel.setFormat("timecode") }
        PMenuItem { text: qsTr("Frames"); checkable: true; checked: panel.settings.format === "frames"; onTriggered: panel.setFormat("frames") }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Reset Layers"); onTriggered: panel.reset() }
    }
}
