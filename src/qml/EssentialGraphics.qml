import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Essential Graphics: Browse templates to drop into the sequence, or Edit
// the selected graphic's layers (front at the top, as in Premiere).
Item {
    id: panel
    property int tab: 0
    property string browseQuery: ""
    property int browseSource: 0
    readonly property var browseShown: Ui.filterTemplates(library.templates, browseQuery, browseSource)
    readonly property int graphicId: {
        for (const id of timeline.selection)
            if (timeline.clipKind(id) === "title")
                return id
        return 0
    }
    property var graphic: ({})
    property int layerIndex: -1
    // Layers picked for Align and Distribute: Ctrl-click adds one.
    property var picked: []
    // A hidden panel only notes that it's behind and catches up when shown:
    // rebuilding its rows on every edit of a drag costs the monitor frames.
    property bool stale: false
    function refresh(force) {
        // Hidden, a new selection waits for the panel to show.
        if (!visible && graphicId && force !== true) {
            stale = true
            return
        }
        stale = false
        // No graphic selected: keep the empty object rather than hand out a
        // new one on every edit, which reran the layer lists on each drag step.
        if (!graphicId && Object.keys(graphic).length === 0)
            return
        graphic = graphicId ? timeline.clip(graphicId, program.position) : ({})
    }
    onVisibleChanged: if (visible && stale) refresh()
    // Commands run with the panel hidden (Align, Arrange, nudges) read the
    // graphic as it is now.
    function catchUp() { if (stale) refresh(true) }
    onGraphicIdChanged: { refresh(); layerIndex = -1; picked = [] }
    function pickLayer(index, additive) {
        if (additive)
            picked = picked.includes(index) ? picked.filter(i => i !== index) : picked.concat([index])
        else
            picked = [index]
        layerIndex = picked.length ? picked[picked.length - 1] : -1
    }
    // Responsive Design - Position for the picked layer: what it's pinned to
    // (-1 the video frame, else a layer's index) and by which edges.
    readonly property var currentLayer: layerIndex >= 0 ? (graphic.effects || []).find(e => e.index === layerIndex) || null : null
    readonly property var pin: currentLayer && currentLayer.pin && currentLayer.pin.edges ? currentLayer.pin : null
    readonly property var pinTargets: layers.filter(l => l.index !== layerIndex)
    function pinTo(target) {
        // A new pin holds by every edge until edges are picked.
        const edges = target === -2 ? "" : pin ? pin.edges : "ltrb"
        timeline.pinLayer(graphicId, layerIndex, target, edges, program.position)
    }
    function togglePinEdge(edge) {
        if (!pin)
            return
        const edges = pin.edges.includes(edge) ? pin.edges.replace(edge, "") : pin.edges + edge
        timeline.pinLayer(graphicId, layerIndex, edges ? pin.target : -2, edges, program.position)
    }
    // Text styles: the picked text layer's linked style, and whether it
    // still looks like it (graphic is read so this follows every edit).
    readonly property bool textPicked: currentLayer !== null && currentLayer.type === "text"
    readonly property int layerStyle: textPicked ? currentLayer.styleId || 0 : 0
    readonly property bool styleMatches: layerStyle ? (graphic, timeline.textStyleMatches(graphicId, layerIndex)) : true
    function createStyle() {
        const index = layerIndex, id = graphicId
        prompt.ask(qsTr("New Text Style"), qsTr("Text Style %1").arg(timeline.textStyles.length + 1),
                   (name) => timeline.createTextStyle(id, index, name, program.position))
    }
    function layerName(e) {
        const string = (key) => (e.strings.find(s => s.key === key) || {}).value || ""
        if (e.type === "text")
            return string("text") || qsTr("Text")
        if (e.type === "image")
            return string("path").split("/").pop() || qsTr("Image")
        const kind = string("shape")
        return kind === "Ellipse" ? qsTr("Ellipse") : kind === "Polygon" ? qsTr("Polygon") : kind === "Star" ? qsTr("Star") : kind === "Path" ? qsTr("Path") : qsTr("Rectangle")
    }
    // The layers the Graphics and Titles commands act on: the picked ones,
    // else every layer of the selected graphic.
    function targetLayers() {
        catchUp()
        const all = layers.map(l => l.index)
        const chosen = picked.filter(i => all.includes(i))
        return chosen.length ? chosen : (layerIndex >= 0 && all.includes(layerIndex) ? [layerIndex] : all)
    }

    // Nudge Selected Object: the picked layers move by whole pixels.
    function nudgeLayers(dx, dy) {
        catchUp()
        if (!graphicId || layerIndex < 0)
            return false
        refresh()
        const value = (e, key) => (e.params.find(p => p.key === key) || {}).value || 0
        let moved = false
        for (const index of targetLayers()) {
            const e = (graphic.effects || []).find(l => l.index === index)
            if (!e || !e.params.some(p => p.key === "x"))
                continue
            if (dx) timeline.setParam(graphicId, index, "x", value(e, "x") + dx, program.position)
            if (dy) timeline.setParam(graphicId, index, "y", value(e, "y") + dy, program.position)
            moved = true
        }
        return moved
    }

    // New Layer > Text, Vertical Text, Rectangle, Ellipse, Polygon: into the
    // selected graphic, or a new graphic at the playhead.
    // Adds a layer to the selected graphic, or a new graphic at the playhead;
    // `extra` sets parameters (a shape tool's size and position). Returns
    // {clipId, index} of the layer, or null.
    function newLayer(type, strings, extra) {
        catchUp()
        // Ellipses and polygons start as round as they are wide.
        const params = type === "shape" && (strings.shape === "Ellipse" || strings.shape === "Polygon" || strings.shape === "Star") ? { width: 300, height: 300 } : {}
        Object.assign(params, extra || {})
        let made = null
        if (graphicId) {
            if (!timeline.addLayer(graphicId, type))
                return null
            const effects = timeline.clip(graphicId).effects
            let index = -1
            for (const e of effects)
                if (e.type === type)
                    index = e.index
            for (const key in strings)
                timeline.setString(graphicId, index, key, strings[key])
            for (const key in params)
                timeline.setParam(graphicId, index, key, params[key], program.position)
            pickLayer(index, false)
            made = { clipId: graphicId, index: index }
        } else {
            const id = timeline.addGraphic([{ type: type, enabled: true, params: params, strings: strings }], program.position,
                                           Ui.stillFrames(), type === "text" ? qsTr("Graphic") : qsTr("Shape"))
            if (!id)
                return null
            const first = timeline.clip(id).effects.find(e => e.type === type)
            if (first) {
                pickLayer(first.index, false)
                made = { clipId: id, index: first.index }
            }
        }
        Ui.effectControlsRequested()
        return made
    }
    // New Layer > From File, or an image layer's Replace in Effect Controls.
    property var pendingReplace: null
    function layerFromFile(path) {
        catchUp()
        const target = pendingReplace
        pendingReplace = null
        if (target)
            timeline.setString(target.clipId, target.index, "path", path)
        else
            newLayer("image", { path: path })
    }
    function arrange(how) {
        catchUp()
        if (!graphicId || layerIndex < 0)
            return
        const index = timeline.arrangeLayer(graphicId, layerIndex, how)
        if (index >= 0)
            pickLayer(index, false)
    }
    function align(how) {
        catchUp()
        if (graphicId)
            timeline.alignLayers(graphicId, targetLayers(), how, program.position)
    }
    // Select Next Layer goes up the stack (toward the front), wrapping.
    function selectLayer(step) {
        catchUp()
        if (!graphicId || layers.length === 0)
            return
        const order = layers.map(l => l.index).reverse() // back to front
        const at = order.indexOf(layerIndex)
        pickLayer(order[at < 0 ? (step > 0 ? 0 : order.length - 1) : (at + step + order.length) % order.length], false)
    }
    Connections { target: timeline; function onChanged() { if (panel.visible || !panel.graphicId) panel.refresh(); else panel.stale = true } }
    readonly property var layers: (graphic.effects || []).filter(e => e.type === "text" || e.type === "shape" || e.type === "image").reverse()
    // Layer groups: a header row heads each run of a group's members, which
    // fold away when the group is collapsed.
    property var collapsed: ({})
    readonly property Item groupButtonItem: groupButton
    readonly property var layerRows: {
        const out = []
        let prev = ""
        for (const l of layers) {
            const g = l.group || ""
            if (g && g !== prev) {
                const members = layers.filter(x => x.group === g)
                out.push({ header: true, group: g, members: members.map(x => x.index), enabled: members.some(x => x.enabled) })
            }
            prev = g
            if (!g || !collapsed[g])
                out.push({ header: false, group: g, layer: l })
        }
        return out
    }
    readonly property var groupNames: layers.map(l => l.group || "").filter((g, i, all) => g && all.indexOf(g) === i)
    function toggleGroup(name) {
        const next = Object.assign({}, collapsed)
        next[name] = !next[name]
        collapsed = next
    }
    function groupPicked(name) {
        const chosen = targetLayers()
        if (!graphicId || chosen.length === 0)
            return false
        // Grouping reorders the stack, so the members are picked again after.
        const group = (id, text) => {
            if (!timeline.groupLayers(id, chosen, text))
                return false
            refresh()
            const name = text.trim().replace(/\s+/g, " ")
            picked = layers.filter(l => l.group === name).map(l => l.index)
            layerIndex = picked.length ? picked[0] : -1
            return true
        }
        if (name !== undefined)
            return group(graphicId, name)
        let n = groupNames.length + 1
        while (groupNames.includes(qsTr("Group %1").arg(n)))
            ++n
        const id = graphicId
        prompt.ask(qsTr("Group Layers"), qsTr("Group %1").arg(n), (text) => group(id, text))
        return true
    }
    function ungroupPicked() {
        return graphicId !== 0 && timeline.groupLayers(graphicId, targetLayers(), "")
    }
    function renameGroup(name) {
        const id = graphicId
        prompt.ask(qsTr("Rename Group"), name, (text) => timeline.renameLayerGroup(id, name, text))
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Row {
            Layout.margins: 6
            spacing: 2
            Repeater {
                model: [qsTr("Browse"), qsTr("Edit")]
                IconButton {
                    required property int index
                    required property string modelData
                    text: modelData
                    checked: panel.tab === index
                    onClicked: panel.tab = index
                }
            }
        }

        // Browse: templates, built in, saved and in local folders, to search.
        RowLayout {
            visible: panel.tab === 0
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            spacing: 6
            PTextField {
                objectName: "browseSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search templates")
                text: panel.browseQuery
                onTextChanged: panel.browseQuery = text
            }
            PComboBox {
                Layout.preferredWidth: 120
                model: [qsTr("All"), qsTr("Built In"), qsTr("My Templates"), qsTr("Local Folders")]
                currentIndex: panel.browseSource
                onActivated: (index) => panel.browseSource = index
            }
            IconButton { id: browseFolders; icon: "newBin"; tip: qsTr("Local Templates Folders"); onClicked: browseFolderMenu.popup(browseFolders, 0, browseFolders.height) }
            TemplateFoldersMenu { id: browseFolderMenu }
        }
        GridView {
            WheelScroller {}
            visible: panel.tab === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 6
            clip: true
            cellWidth: Math.max(150, width / Math.max(1, Math.floor(width / 170)))
            cellHeight: 118
            model: panel.browseShown
            ScrollBar.vertical: PScrollBar {}
            delegate: Item {
                required property var modelData
                width: GridView.view.cellWidth
                height: 118
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 4
                    radius: Style.radius
                    color: mouse.containsMouse ? Style.hover : Style.panelAlt
                    border.color: "#333"
                    Column {
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 4
                        Rectangle {
                            width: parent.width
                            height: 52
                            radius: 2
                            color: "#0c0c0c"
                            Icon { anchors.centerIn: parent; name: "type"; size: 22; color: Style.titleClip }
                        }
                        Text { width: parent.width; text: modelData.name; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight }
                        Text { width: parent.width; text: modelData.description || (modelData.builtIn ? "" : modelData.folder ? modelData.folder.split("/").pop() : qsTr("Saved template")); color: Style.textFaint; font.pixelSize: Style.small; elide: Text.ElideRight }
                    }
                    MouseArea {
                        id: mouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onDoubleClicked: {
                            if (library.insertTemplate(modelData.path, program.position))
                                panel.tab = 1
                        }
                        onClicked: (event) => { if (event.button === Qt.RightButton && !modelData.builtIn && !modelData.folder) templateMenu.popup() }
                        PTip { visible: mouse.containsMouse; text: qsTr("Double-click to add at the playhead") }
                    }
                    PMenu {
                        id: templateMenu
                        PMenuItem { text: qsTr("Delete Template"); onTriggered: library.deleteTemplate(modelData.path) }
                    }
                }
            }
        }

        // Edit: the selected graphic's layers and the chosen layer's settings.
        ColumnLayout {
            visible: panel.tab === 1
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 6
            spacing: 6
            Text {
                visible: !panel.graphicId
                Layout.fillWidth: true
                text: qsTr("Select a graphic in the timeline, or add one: Graphics and Titles > New Layer > Text (Ctrl+T).")
                color: Style.textDim
                font.pixelSize: Style.body
                wrapMode: Text.Wrap
            }
            RowLayout {
                visible: panel.graphicId !== 0
                Layout.fillWidth: true
                Text { Layout.fillWidth: true; text: panel.graphic.name || ""; color: "white"; font.pixelSize: Style.body; font.weight: Font.DemiBold; elide: Text.ElideRight }
                IconButton { icon: "type"; tip: qsTr("New Text Layer"); onClicked: panel.newLayer("text", {}) }
                IconButton { icon: "rectangle"; tip: qsTr("New Rectangle"); onClicked: panel.newLayer("shape", {}) }
                IconButton { icon: "ellipse"; tip: qsTr("New Ellipse"); onClicked: panel.newLayer("shape", { shape: "Ellipse" }) }
                IconButton { id: groupButton; objectName: "groupLayersButton"; icon: "newBin"; enabled: panel.layers.length > 0; tip: qsTr("Group Layers (the picked ones)"); onClicked: panel.groupPicked() }
                IconButton { icon: "folder"; tip: qsTr("Save as Template"); onClicked: Ui.run("internal.saveTemplate") }
            }
            Rectangle {
                visible: panel.graphicId !== 0
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(160, panel.layerRows.length * 24 + 4)
                color: Style.field
                border.color: Style.fieldBorder
                ListView {
                    WheelScroller {}
                    anchors.fill: parent
                    anchors.margins: 2
                    clip: true
                    model: panel.layerRows
                    delegate: Rectangle {
                        id: rowItem
                        required property var modelData
                        readonly property bool isHeader: modelData.header
                        readonly property var entry: isHeader ? null : modelData.layer
                        width: ListView.view.width
                        height: 24
                        color: isHeader ? (row.containsMouse ? Style.hover : Style.panelAlt)
                             : panel.picked.includes(entry.index) || panel.layerIndex === entry.index ? Style.selection : row.containsMouse ? Style.hover : "transparent"
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: rowItem.isHeader ? 2 : rowItem.modelData.group ? 20 : 6
                            anchors.rightMargin: 4
                            IconButton {
                                visible: rowItem.isHeader
                                width: 16
                                icon: rowItem.isHeader && panel.collapsed[rowItem.modelData.group] ? "chevronRight" : "chevronDown"
                                iconSize: 9
                                tip: qsTr("Expand or Collapse Group")
                                onClicked: panel.toggleGroup(rowItem.modelData.group)
                            }
                            IconButton {
                                width: 20
                                icon: (rowItem.isHeader ? rowItem.modelData.enabled : rowItem.entry.enabled) ? "eye" : "eyeOff"
                                iconSize: 12
                                onClicked: rowItem.isHeader ? timeline.setLayerGroupEnabled(panel.graphicId, rowItem.modelData.group, !rowItem.modelData.enabled)
                                                          : timeline.setEffectEnabled(panel.graphicId, rowItem.entry.index, !rowItem.entry.enabled)
                            }
                            readonly property string shapeKind: !rowItem.isHeader && rowItem.entry.type === "shape" ? ((rowItem.entry.strings.find(s => s.key === "shape") || {}).value || "Rectangle") : ""
                            Icon {
                                name: rowItem.isHeader ? "folder" : rowItem.entry.type === "text" ? "type" : rowItem.entry.type === "image" ? "film" : parent.shapeKind === "Ellipse" ? "ellipse" : "rectangle"
                                size: 12
                                color: rowItem.isHeader ? Style.titleClip : Style.textDim
                            }
                            Text {
                                Layout.fillWidth: true
                                text: rowItem.isHeader ? rowItem.modelData.group : panel.layerName(rowItem.entry)
                                color: Style.text
                                font.pixelSize: Style.body
                                font.weight: rowItem.isHeader ? Font.DemiBold : Font.Normal
                                elide: Text.ElideRight
                            }
                            IconButton { visible: !rowItem.isHeader; width: 20; icon: "chevronDown"; iconSize: 9; tip: qsTr("Send Backward"); onClicked: timeline.arrangeLayer(panel.graphicId, rowItem.entry.index, "backward") }
                            IconButton { visible: !rowItem.isHeader; width: 20; icon: "trash"; iconSize: 11; tip: qsTr("Delete Layer"); onClicked: timeline.removeEffect(panel.graphicId, rowItem.entry.index) }
                        }
                        MouseArea {
                            id: row
                            anchors.fill: parent
                            z: -1
                            hoverEnabled: true
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: (event) => {
                                Ui.activePanel = "graphics"
                                const additive = (event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) !== 0
                                // A group's header picks every member.
                                if (rowItem.isHeader)
                                    panel.picked = additive ? panel.picked.concat(rowItem.modelData.members.filter(i => !panel.picked.includes(i))) : rowItem.modelData.members.slice()
                                else if (event.button === Qt.LeftButton || !panel.picked.includes(rowItem.entry.index))
                                    panel.pickLayer(rowItem.entry.index, additive && event.button === Qt.LeftButton)
                                if (rowItem.isHeader)
                                    panel.layerIndex = panel.picked.length ? panel.picked[panel.picked.length - 1] : -1
                                if (event.button === Qt.RightButton)
                                    layerMenu.popup()
                            }
                            onDoubleClicked: if (rowItem.isHeader) panel.renameGroup(rowItem.modelData.group)
                        }
                        PMenu {
                            id: layerMenu
                            PMenuItem { text: qsTr("Group…"); onTriggered: panel.groupPicked() }
                            PMenuItem { text: qsTr("Ungroup"); enabled: rowItem.modelData.group !== ""; onTriggered: panel.ungroupPicked() }
                            PMenuItem { text: qsTr("Rename Group…"); enabled: rowItem.modelData.group !== ""; onTriggered: panel.renameGroup(rowItem.modelData.group) }
                        }
                    }
                }
            }
            // Align and Transform: to the video frame for one layer, to each
            // other for several; Distribute needs three.
            Flow {
                visible: panel.graphicId !== 0
                Layout.fillWidth: true
                spacing: 2
                Repeater {
                    model: [{ how: "left", tip: qsTr("Align Left") }, { how: "hcenter", tip: qsTr("Align Center Horizontally") },
                            { how: "right", tip: qsTr("Align Right") }, { how: "top", tip: qsTr("Align Top") },
                            { how: "vcenter", tip: qsTr("Align Center Vertically") }, { how: "bottom", tip: qsTr("Align Bottom") },
                            { how: "distributeH", tip: qsTr("Distribute Horizontally") }, { how: "distributeV", tip: qsTr("Distribute Vertically") }]
                    AlignButton {
                        required property var modelData
                        how: modelData.how
                        tip: modelData.tip
                        enabled: !modelData.how.startsWith("distribute") || panel.targetLayers().length >= 3
                        onClicked: panel.align(modelData.how)
                    }
                }
                Item { width: 8; height: 1 }
                IconButton { icon: "chevronUp"; iconSize: 10; enabled: panel.layerIndex >= 0; tip: qsTr("Bring Forward"); onClicked: panel.arrange("forward") }
                IconButton { icon: "chevronDown"; iconSize: 10; enabled: panel.layerIndex >= 0; tip: qsTr("Send Backward"); onClicked: panel.arrange("backward") }
            }
            // Responsive Design: Position. A pinned layer keeps its pinned
            // edges where they were from the frame or its parent layer, so a
            // box pinned to a title grows with the text.
            Text {
                visible: panel.currentLayer !== null
                Layout.topMargin: 6
                text: qsTr("Responsive Design: Position")
                color: Style.textDim
                font.pixelSize: Style.small
                font.weight: Font.DemiBold
            }
            RowLayout {
                visible: panel.currentLayer !== null
                Layout.fillWidth: true
                spacing: 8
                Text { text: qsTr("Pin To"); color: Style.text; font.pixelSize: Style.body }
                PComboBox {
                    objectName: "pinTo"
                    Layout.fillWidth: true
                    boxed: true
                    model: [qsTr("None"), qsTr("Video Frame")].concat(panel.pinTargets.map(l => panel.layerName(l)))
                    readonly property int wanted: !panel.pin ? 0 : panel.pin.target === -1 ? 1 : 2 + panel.pinTargets.findIndex(l => l.index === panel.pin.target)
                    currentIndex: wanted
                    onWantedChanged: currentIndex = wanted
                    onModelChanged: Qt.callLater(() => currentIndex = wanted)
                    onActivated: (index) => panel.pinTo(index === 0 ? -2 : index === 1 ? -1 : panel.pinTargets[index - 2].index)
                }
                // Premiere's edge picker: a box with its four edges to click.
                Item {
                    width: 34
                    height: 28
                    opacity: panel.pin ? 1 : 0.4
                    Rectangle { anchors.centerIn: parent; width: 16; height: 12; color: "transparent"; border.color: Style.textFaint }
                    Repeater {
                        model: [{ edge: "l", x: 1, y: 4, w: 4, h: 20, tip: qsTr("Pin Left Edge") },
                                { edge: "r", x: 29, y: 4, w: 4, h: 20, tip: qsTr("Pin Right Edge") },
                                { edge: "t", x: 7, y: 0, w: 20, h: 4, tip: qsTr("Pin Top Edge") },
                                { edge: "b", x: 7, y: 24, w: 20, h: 4, tip: qsTr("Pin Bottom Edge") }]
                        Rectangle {
                            required property var modelData
                            x: modelData.x
                            y: modelData.y
                            width: modelData.w
                            height: modelData.h
                            radius: 1
                            color: panel.pin && panel.pin.edges.includes(modelData.edge) ? Style.accent : edgeMouse.containsMouse ? "#8a8a8a" : "#555"
                            MouseArea {
                                id: edgeMouse
                                anchors.fill: parent
                                anchors.margins: -2
                                hoverEnabled: true
                                enabled: panel.pin !== null
                                onClicked: panel.togglePinEdge(parent.modelData.edge)
                            }
                            PTip { visible: edgeMouse.containsMouse; text: parent.modelData.tip }
                        }
                    }
                }
            }
            // Styles: a text layer's look as a named style the sequence's
            // other text can share.
            Text {
                visible: panel.textPicked
                Layout.topMargin: 6
                text: qsTr("Styles")
                color: Style.textDim
                font.pixelSize: Style.small
                font.weight: Font.DemiBold
            }
            RowLayout {
                visible: panel.textPicked
                Layout.fillWidth: true
                spacing: 4
                PComboBox {
                    objectName: "textStyle"
                    Layout.fillWidth: true
                    boxed: true
                    readonly property var styles: timeline.textStyles
                    model: [qsTr("None")].concat(styles.map(s => panel.layerStyle === s.id && !panel.styleMatches ? s.name + qsTr(" (modified)") : s.name))
                                         .concat([qsTr("Create Style…")])
                    readonly property int wanted: panel.layerStyle ? 1 + styles.findIndex(s => s.id === panel.layerStyle) : 0
                    currentIndex: wanted
                    // A new model resets the index, so I put the wanted one back.
                    onWantedChanged: currentIndex = wanted
                    onModelChanged: Qt.callLater(() => currentIndex = wanted)
                    onActivated: (index) => {
                        if (index === styles.length + 1)
                            panel.createStyle()
                        else
                            timeline.setLayerTextStyle(panel.graphicId, [panel.layerIndex], index === 0 ? 0 : styles[index - 1].id)
                        currentIndex = wanted
                    }
                }
                IconButton {
                    icon: "chevronUp"
                    iconSize: 10
                    enabled: panel.layerStyle !== 0 && !panel.styleMatches
                    tip: qsTr("Push to Style: every text linked to it takes this look")
                    onClicked: timeline.pushTextStyle(panel.graphicId, panel.layerIndex, program.position)
                }
                IconButton {
                    icon: "chevronDown"
                    iconSize: 10
                    enabled: panel.layerStyle !== 0 && !panel.styleMatches
                    tip: qsTr("Sync from Style: back to the style's look")
                    onClicked: timeline.syncTextStyle(panel.graphicId, panel.layerIndex)
                }
            }
            Text {
                visible: panel.graphicId !== 0
                Layout.fillWidth: true
                text: panel.layerIndex >= 0 ? qsTr("Edit this layer's text, Align and Transform, and Appearance (fill, stroke, shadow) in Effect Controls; every value can be keyframed.")
                                            : qsTr("Pick a layer to edit it.")
                color: Style.textFaint
                font.pixelSize: Style.small
                wrapMode: Text.Wrap
            }
            PButton {
                visible: panel.layerIndex >= 0
                text: qsTr("Open in Effect Controls")
                onClicked: Ui.effectControlsRequested()
            }

            // Responsive Design: Time. Roll and Crawl move the whole graphic.
            Text {
                visible: panel.graphicId !== 0
                Layout.topMargin: 8
                text: qsTr("Responsive Design: Time")
                color: Style.textDim
                font.pixelSize: Style.small
                font.weight: Font.DemiBold
            }
            // Intro and Outro: keyframes there keep their timing from the
            // clip's start and end when it's trimmed; the middle stretches.
            RowLayout {
                visible: panel.graphicId !== 0
                Layout.fillWidth: true
                spacing: 8
                readonly property var item: panel.graphic.item || ({})
                function setTime(key, frames) {
                    const next = { introFrames: item.introFrames || 0, outroFrames: item.outroFrames || 0 }
                    next[key] = Math.max(0, Math.round(frames))
                    // The length and In they're measured against: kept from
                    // the first setting so later trims are what they absorb.
                    next.responsiveLength = item.responsiveLength || panel.graphic.length
                    next.responsiveIn = item.responsiveIn !== undefined ? item.responsiveIn : (panel.graphic.inPoint || 0)
                    timeline.setItemSettings(panel.graphicId, next)
                }
                Text { text: qsTr("Intro Duration"); color: Style.textDim; font.pixelSize: Style.small }
                HotNumber {
                    objectName: "graphicIntro"
                    Layout.preferredWidth: 60
                    value: (parent.item.introFrames || 0) / timeline.fps
                    from: 0; to: 600; step: 0.1; decimals: 2; suffix: qsTr(" s")
                    onEdited: (v) => parent.setTime("introFrames", v * timeline.fps)
                }
                Text { text: qsTr("Outro Duration"); color: Style.textDim; font.pixelSize: Style.small }
                HotNumber {
                    objectName: "graphicOutro"
                    Layout.preferredWidth: 60
                    value: (parent.item.outroFrames || 0) / timeline.fps
                    from: 0; to: 600; step: 0.1; decimals: 2; suffix: qsTr(" s")
                    onEdited: (v) => parent.setTime("outroFrames", v * timeline.fps)
                }
            }
            RowLayout {
                id: rollRow
                visible: panel.graphicId !== 0
                Layout.fillWidth: true
                spacing: 8
                readonly property int rollIndex: (panel.graphic.effects || []).findIndex(e => e.type === "roll")
                readonly property var roll: rollIndex >= 0 ? panel.graphic.effects[rollIndex] : null
                function value(key) { return roll ? (roll.params.find(p => p.key === key) || {}).value : 0 }
                PCheckBox {
                    text: qsTr("Roll / Crawl")
                    checked: parent.roll !== null
                    onToggled: checked ? timeline.addEffect([panel.graphicId], "roll") : timeline.removeEffect(panel.graphicId, parent.rollIndex)
                }
                PComboBox {
                    visible: parent.roll !== null
                    Layout.preferredWidth: 120
                    boxed: true
                    model: [qsTr("Roll"), qsTr("Crawl Left"), qsTr("Crawl Right")]
                    currentIndex: parent.value("mode")
                    onActivated: (index) => timeline.setParam(panel.graphicId, parent.rollIndex, "mode", index, program.position)
                }
            }
            RowLayout {
                readonly property var host: rollRow
                visible: panel.graphicId !== 0 && rollRow.roll !== null
                spacing: 8
                PCheckBox {
                    text: qsTr("Start Off Screen")
                    checked: parent.host && parent.host.value("startOff") >= 0.5
                    onToggled: timeline.setParam(panel.graphicId, parent.host.rollIndex, "startOff", checked ? 1 : 0, program.position)
                }
                PCheckBox {
                    text: qsTr("End Off Screen")
                    checked: parent.host && parent.host.value("endOff") >= 0.5
                    onToggled: timeline.setParam(panel.graphicId, parent.host.rollIndex, "endOff", checked ? 1 : 0, program.position)
                }
            }
            Item { Layout.fillHeight: true }
        }
    }

    // An align button drawn as Premiere's: the edge line and two bars.
    component AlignButton: IconButton {
        id: alignButton
        property string how
        width: 24
        height: 22
        Canvas {
            anchors.centerIn: parent
            width: 14
            height: 14
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.fillStyle = alignButton.enabled ? "#d0d0d0" : "#666"
                const h = alignButton.how
                const horizontal = ["left", "hcenter", "right", "distributeH"].includes(h)
                if (h.startsWith("distribute")) {
                    for (let i = 0; i < 3; ++i)
                        horizontal ? ctx.fillRect(i * 5.5, 2, 3, 10) : ctx.fillRect(2, i * 5.5, 10, 3)
                    return
                }
                // The line the bars line up on.
                const at = h === "left" || h === "top" ? 0.5 : h === "right" || h === "bottom" ? 12.5 : 6.5
                horizontal ? ctx.fillRect(at, 0, 1, 14) : ctx.fillRect(0, at, 14, 1)
                const bars = [[10, 2], [6, 8]]
                for (const [length, offset] of bars) {
                    const start = h === "left" || h === "top" ? 1.5 : h === "right" || h === "bottom" ? 12.5 - length : 7 - length / 2
                    horizontal ? ctx.fillRect(start, offset + 1, length, 3) : ctx.fillRect(offset + 1, start, 3, length)
                }
            }
            Connections { target: alignButton; function onEnabledChanged() { parent.requestPaint() } }
        }
    }
}
