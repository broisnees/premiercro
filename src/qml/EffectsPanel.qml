import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Effects panel: video and audio effects and transitions in Premiere's
// folders. Drag onto a clip (or a cut, for transitions) or double-click to
// apply to the selection.
Item {
    id: panel
    property string filter: ""
    property var openFolders: ({"Video Effects": true, "Video Transitions": true, "Audio Effects": true, "Audio Transitions": true, "Lumetri Presets": false})
    // Audio effects turned off in the Audio Plug-in Manager stay out.
    readonly property var catalog: { timeline.pluginRevision; const off = Array.from(prefs.audioDisabledEffects || []); return timeline.effectCatalog().filter(e => e.video !== false || e.transition || !off.includes(e.type)) }
    // The row last clicked: Delete Custom Item (Backspace) acts on it when
    // it's a custom bin or an item in one.
    property var picked: null
    // What makes an entry itself: a custom bin by its index, anything else
    // by its key, or its type, path and name.
    function identity(e) {
        if (!e)
            return ""
        if (e.custom && e.folder)
            return "bin:" + e.bin
        return [e.custom ? "c" + e.bin : "", e.folder ? "f" : "i", e.key !== undefined ? e.key : (e.type || "") + "|" + (e.path || "") + "|" + (e.name || "")].join("/")
    }

    function isDefault(item) { return item.type === (item.video ? prefs.transitionVideoDefault : prefs.transitionAudioDefault) }
    // The list's right-click menus, one each for every row: they act on the
    // picked entry.
    PMenu {
        id: presetMenu
        PMenuItem {
            text: panel.picked && panel.picked.preset ? qsTr("Export Preset…") : qsTr("Export All Presets…")
            onTriggered: win.exportPresets(panel.picked && panel.picked.preset ? [panel.picked.path] : [])
        }
        PMenuItem { text: qsTr("Import Presets…"); onTriggered: Ui.run("effects.importPremiere") }
        PMenuItem {
            visible: !!panel.picked && panel.picked.preset === true
            height: visible ? implicitHeight : 0
            text: qsTr("Delete Preset")
            onTriggered: library.deletePreset(panel.picked.path)
        }
    }
    PMenu {
        id: customMenu
        PMenuItem {
            visible: !!panel.picked && panel.picked.folder === true
            height: visible ? implicitHeight : 0
            text: qsTr("Rename")
            onTriggered: { const item = panel.picked; prompt.ask(qsTr("Rename Custom Bin"), item.name, (text) => library.renameCustomBin(item.bin, text)) }
        }
        PMenuItem { text: panel.picked && panel.picked.folder ? qsTr("Delete Custom Bin") : qsTr("Remove from Bin"); onTriggered: panel.deletePicked() }
    }
    PMenu {
        id: transitionMenu
        objectName: "transitionMenu"
        PMenuItem {
            objectName: "setDefaultTransition"
            text: qsTr("Set Selected as Default Transition")
            enabled: !!panel.picked && !panel.isDefault(panel.picked)
            onTriggered: prefs.set(panel.picked.video ? "transitionVideoDefault" : "transitionAudioDefault", panel.picked.type)
        }
        PMenuItem { text: qsTr("Apply to Selection"); enabled: timeline.selection.length > 0; onTriggered: panel.apply(panel.picked) }
    }
    function keyOf(item) { return item.preset ? "p:" + item.path : (item.transition ? "t:" : "e:") + item.type }
    function itemFor(key) {
        if (key.startsWith("p:"))
            return library.presets.concat(library.builtInPresets)
                                  .map(p => ({ folder: false, preset: true, name: p.name, path: p.path, video: p.video, transition: false, type: "" }))
                                  .find(p => p.path === key.substring(2)) || null
        const transition = key.startsWith("t:"), type = key.substring(2)
        return catalog.find(c => c.type === type && !!c.transition === transition) || null
    }
    // New Custom Bin (Ctrl+/ while the Effects panel is in front).
    function newCustomBin() {
        const index = library.newCustomBin("")
        if (index >= 0)
            picked = { folder: true, custom: true, bin: index }
        return index
    }
    // Delete Custom Item (Backspace): the picked custom bin, or the picked
    // item out of its custom bin. Built-in folders and effects stay.
    function deletePicked() {
        const p = picked
        if (!p || !p.custom)
            return false
        if (p.folder)
            library.deleteCustomBin(p.bin)
        else
            library.removeFromCustomBin(p.bin, p.key)
        picked = null
        return true
    }

    // A search matches the shown name or a name another editor uses (Audacity's
    // "Noise Reduction" finds DeNoise).
    function matches(item) {
        if (filter === "" || item.name.toLowerCase().indexOf(filter) >= 0)
            return true
        return (item.aliases || []).some(a => a.toLowerCase().indexOf(filter) >= 0)
    }

    // Flattened tree rows: folders then their items.
    readonly property var rows: {
        const groups = {}
        for (const item of catalog) {
            const parts = item.category.split("/")
            const top = parts[0], sub = parts[1] || ""
            groups[top] = groups[top] || {}
            groups[top][sub] = groups[top][sub] || []
            if (matches(item))
                groups[top][sub].push(item)
        }
        const list = []
        // Presets first, as Premiere lists them.
        const presetItems = library.presets.filter(p => filter === "" || p.name.toLowerCase().indexOf(filter) >= 0)
        if (presetItems.length > 0 || filter === "") {
            list.push({ folder: true, name: "Presets", depth: 0, key: "Presets" })
            if (openFolders["Presets"] !== false || filter !== "")
                for (const p of presetItems)
                    list.push({ folder: false, depth: 1, preset: true, name: p.name, path: p.path, video: p.video,
                                transition: false, type: "", source: p.source })
        }
        // Audio Chains: the built-in restoration and speech chains.
        const chains = library.builtInPresets.filter(p => filter === "" || p.name.toLowerCase().indexOf(filter) >= 0)
        if (chains.length > 0) {
            list.push({ folder: true, name: qsTr("Audio Chains"), depth: 0, key: "Audio Chains" })
            if (openFolders["Audio Chains"] !== false || filter !== "")
                for (const p of chains)
                    list.push({ folder: false, depth: 1, preset: true, name: p.name, path: p.path, video: false,
                                transition: false, type: "", source: "" })
        }
        // Lumetri Presets: the built-in looks in Premiere's five subfolders,
        // plus imported ones under Creative.
        const looks = library.looks.filter(l => filter === "" || l.name.toLowerCase().indexOf(filter) >= 0)
        if (looks.length > 0 || filter === "") {
            list.push({ folder: true, name: "Lumetri Presets", depth: 0, key: "Lumetri Presets" })
            if (openFolders["Lumetri Presets"] !== false || filter !== "")
                for (const sub of ["Cinematic", "Creative", "Filmstocks", "SpeedLooks", "Technical"]) {
                    const items = looks.filter(l => (l.folder || "Creative") === sub)
                    if (items.length === 0)
                        continue
                    const key = "Lumetri Presets/" + sub
                    list.push({ folder: true, name: sub, depth: 1, key: key })
                    if (openFolders[key] === false && filter === "")
                        continue
                    for (const l of items)
                        list.push({ folder: false, depth: 2, look: true, name: l.name, path: l.path, video: true,
                                    transition: false, type: "" })
                }
        }
        for (const top of ["Video Effects", "Video Transitions", "Audio Effects", "Audio Transitions"]) {
            if (!groups[top])
                continue
            list.push({ folder: true, name: top, depth: 0, key: top })
            if (!openFolders[top] && filter === "")
                continue
            // Plugins (third-party audio plug-ins) come last, as in Premiere.
            const subs = Object.keys(groups[top]).sort((a, b) => (a === "Plugins") - (b === "Plugins") || a.localeCompare(b))
            for (const sub of subs) {
                const items = groups[top][sub]
                if (items.length === 0)
                    continue
                const key = top + "/" + sub
                list.push({ folder: true, name: sub, depth: 1, key: key })
                if (openFolders[key] === false && filter === "")
                    continue
                // Deeper folders (Plugins > LADSPA > maker) nest further.
                const nest = (prefix, depth, entries) => {
                    const leaves = entries.filter(e => e.category.split("/").length <= depth)
                    const deeper = {}
                    for (const e of entries) {
                        const parts = e.category.split("/")
                        if (parts.length > depth)
                            (deeper[parts[depth]] = deeper[parts[depth]] || []).push(e)
                    }
                    for (const name of Object.keys(deeper).sort()) {
                        const k = prefix + "/" + name
                        list.push({ folder: true, name: name, depth: depth, key: k })
                        if (openFolders[k] === false && filter === "")
                            continue
                        nest(k, depth + 1, deeper[name])
                    }
                    for (const item of leaves)
                        list.push(Object.assign({ folder: false, depth: depth }, item))
                }
                nest(key, 2, items)
            }
        }
        // Custom bins last, as Premiere lists them.
        const bins = library.customBins
        for (let b = 0; b < bins.length; ++b) {
            const key = "custom:" + b
            const items = bins[b].items.map(k => ({ key: k, item: itemFor(k) }))
                                     .filter(e => e.item && matches(e.item))
            if (filter !== "" && items.length === 0)
                continue
            list.push({ folder: true, custom: true, bin: b, name: bins[b].name, depth: 0, key: key })
            if (openFolders[key] === false && filter === "")
                continue
            for (const e of items)
                list.push(Object.assign({}, e.item, { depth: 1, custom: true, bin: b, key: e.key, folder: false }))
        }
        return list
    }

    function apply(item) {
        if (item.look) {
            if (timeline.selection.length === 0)
                Ui.toast(qsTr("Select clips to apply the look to."))
            else {
                library.applyLook(item.path, timeline.selection)
                Ui.effectControlsRequested()
            }
            return
        }
        if (item.preset) {
            if (timeline.selection.length === 0)
                Ui.toast(qsTr("Select clips to apply the preset to."))
            else
                library.applyPreset(item.path, timeline.selection)
            return
        }
        if (item.transition)
            timeline.addTransition(program.position, item.video, !item.video, item.type,
                                   Ui.transitionFrames(item.video))
        else if (timeline.selection.length > 0) {
            timeline.addEffect(timeline.selection, item.type)
            Ui.effectControlsRequested()
        } else
            Ui.toast(qsTr("Select a clip in the timeline, or drag the effect onto one."))
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            PTextField {
                Layout.fillWidth: true
                placeholderText: qsTr("Search effects and presets")
                onTextChanged: panel.filter = text.toLowerCase()
            }
            IconButton { icon: "folder"; tip: qsTr("Import Premiere Pro presets (.prfpst)"); onClicked: Ui.run("effects.importPremiere") }
            IconButton { icon: "plus"; tip: qsTr("New Custom Bin (Ctrl+/)"); onClicked: panel.newCustomBin() }
        }
        ListView {
            objectName: "effectsList"
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: panel.rows
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: entry
                required property var modelData
                width: ListView.view.width
                height: 24
                // Only the one row: built-in effects carry no key, so they
                // are told apart by type, path and name.
                readonly property bool isPicked: panel.picked !== null && panel.identity(panel.picked) === panel.identity(entry.modelData)
                color: drop.containsDrag ? Qt.alpha(Style.accent, 0.3) : isPicked ? Style.selection : mouse.containsMouse ? Style.hover : "transparent"
                // Drag an effect, transition or preset onto a custom bin to add it.
                DropArea {
                    id: drop
                    anchors.fill: parent
                    enabled: entry.modelData.folder === true && entry.modelData.custom === true
                    keys: ["a1edit/effect"]
                    onDropped: if (Ui.dragMedia) library.addToCustomBin(entry.modelData.bin, panel.keyOf(Ui.dragMedia))
                }
                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    x: 6 + entry.modelData.depth * 16
                    spacing: 6
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        // The default transition's icon is outlined, as in Premiere.
                        Rectangle {
                            visible: entry.modelData.transition === true && panel.isDefault(entry.modelData)
                            anchors.centerIn: parent
                            width: parent.width + 5
                            height: parent.height + 5
                            radius: 3
                            color: "transparent"
                            border.color: Style.accent
                            border.width: 1.5
                        }
                        name: entry.modelData.folder ? ((panel.openFolders[entry.modelData.key] !== false || panel.filter !== "") ? "chevronDown" : "chevronRight")
                                                     : entry.modelData.preset || entry.modelData.look ? "star" : entry.modelData.transition ? "roll" : "fx"
                        size: entry.modelData.folder ? 10 : 13
                        color: entry.modelData.folder ? Style.textDim : entry.modelData.video ? Style.videoClip : Style.audioClip
                    }
                    Icon {
                        visible: entry.modelData.folder
                        anchors.verticalCenter: parent.verticalCenter
                        name: "folder"
                        size: 13
                        color: "#c9a85a"
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: entry.modelData.name
                        color: Style.text
                        font.family: Style.font
                        font.pixelSize: Style.body
                        renderType: Text.NativeRendering
                    }
                }
                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    drag.target: entry.modelData.folder ? null : Ui.dragProxy
                    drag.threshold: 6
                    onPositionChanged: (event) => { if (!pressed) Ui.placeDragProxy(this, event.x, event.y); else Ui.followPointer(this, event.x, event.y) }
                    onPressed: (event) => Ui.placeDragProxy(this, event.x, event.y)
                    drag.onActiveChanged: {
                        if (drag.active) {
                            Ui.beginMediaDrag(entry.modelData, ["a1edit/effect"])
                            Ui.followPointer(mouse, mouse.mouseX, mouse.mouseY)
                        }
                        else
                            Ui.endMediaDrag()
                    }
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: (event) => {
                        Ui.activePanel = "effects"
                        panel.picked = entry.modelData
                        if (event.button === Qt.RightButton) {
                            if (entry.modelData.custom)
                                customMenu.popup()
                            else if (entry.modelData.preset || entry.modelData.key === "Presets")
                                presetMenu.popup()
                            else if (entry.modelData.transition)
                                transitionMenu.popup()
                            return
                        }
                        if (!entry.modelData.folder)
                            return
                        const next = Object.assign({}, panel.openFolders)
                        next[entry.modelData.key] = panel.openFolders[entry.modelData.key] === false
                        panel.openFolders = next
                    }
                    onDoubleClicked: if (!entry.modelData.folder) panel.apply(entry.modelData)
                }
            }
        }
    }
}
