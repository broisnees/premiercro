import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Shapes
import A1Edit

// Premiere 26's Color panel, under the Program Monitor in the Color
// workspace. Clip grades the selected video clip (or the top one under the
// playhead), Sequence the Sequence Style over every track. Each chip is an
// Adjustment: a Color Mode effect named Adjust 1, Adjust 2... with its own
// masks (the mask tools in the Tools panel add them), so Effect Controls
// shows and keyframes the same values. The dials edit the chosen
// Adjustment: Color & Contrast (for the whole picture or its Shadows,
// Midtones or Highlights), Color Shift (one swatch's colors at a time) and
// Detail.
Rectangle {
    id: panel
    color: Style.panel
    radius: Style.radius
    border.color: Style.border
    clip: true

    Component.onCompleted: Ui.colorPanel = panel
    // The mask tools belong to this workspace.
    onVisibleChanged: {
        if (!visible && Ui.tool.startsWith("mask"))
            Ui.tool = "select"
        if (visible)
            refresh()
    }

    // ---- Target ---------------------------------------------------------------
    property string scope: "clip" // or "sequence"
    readonly property int clipTargetId: {
        program.position
        for (const id of timeline.selection)
            if (timeline.clipIsVideo(id))
                return id
        return timeline.topVideoClipAt(program.position)
    }
    readonly property int targetId: scope === "sequence" ? timeline.styleClipId : clipTargetId
    property var clipData: ({})
    property var styleData: ({})
    // Replaced only when they changed, keeping what didn't (Ui.shareClip):
    // a dial drag then redraws that dial, not the chips and every control.
    function refresh() {
        if (!visible)
            return
        clipData = Ui.shareClip(clipTargetId, program.position, clipData)
        styleData = Ui.shareClip(timeline.styleClipId, program.position, styleData)
    }
    onClipTargetIdChanged: { clipPick = 0; refresh() }
    Connections { target: timeline; function onChanged() { panel.refresh() } }
    Connections {
        target: program
        function onPositionChanged() { if (!refreshTimer.running) refreshTimer.start() }
    }
    Timer { id: refreshTimer; interval: program.playing ? 120 : 40; onTriggered: panel.refresh() }

    readonly property var clipAdjustments: Ui.stable("color.clipAdjustments", (clipData.effects || []).filter(e => e.type === "colorMode"))
    readonly property var styleAdjustments: Ui.stable("color.styleAdjustments", (styleData.effects || []).filter(e => e.type === "colorMode"))
    property int clipPick: 0
    property int stylePick: 0
    readonly property var targetData: scope === "sequence" ? styleData : clipData
    readonly property var adjustments: scope === "sequence" ? styleAdjustments : clipAdjustments
    readonly property int pick: scope === "sequence" ? stylePick : clipPick
    readonly property var current: adjustments.length ? adjustments[Math.min(pick, adjustments.length - 1)] : null
    readonly property var masks: Ui.stable("color.masks", current ? (targetData.effects || []).filter(e => e.type === "colorMask" && e.adjustment === current.index) : [])
    readonly property var values: {
        const map = {}
        if (current)
            for (const p of current.params)
                map[p.key] = p.value
        return map
    }
    readonly property bool canEdit: targetId > 0
    function value(key, fallback) { return values[key] !== undefined ? values[key] : fallback }
    // "Adjustment (Adjust 1)" in Effect Controls is "Adjust 1" here.
    function chipName(fx) { return fx.instance || fx.name }

    // ---- Edits ----------------------------------------------------------------------
    // The Adjustment the dials edit, adding Adjust 1 (or Sequence Style 1)
    // when there is none yet.
    function ensure() {
        if (!canEdit)
            return -1
        if (current)
            return current.index
        return addAdjustment(scope)
    }
    function addAdjustment(which) {
        scope = which
        const id = which === "sequence" ? timeline.styleClipId : clipTargetId
        if (!id)
            return -1
        const index = timeline.addColorAdjustment(id)
        refresh()
        if (index >= 0) {
            const list = which === "sequence" ? styleAdjustments : clipAdjustments
            const at = list.findIndex(e => e.index === index)
            if (which === "sequence") stylePick = Math.max(0, at)
            else clipPick = Math.max(0, at)
        }
        return index
    }
    function choose(which, at) {
        scope = which
        if (which === "sequence") stylePick = at
        else clipPick = at
    }
    function removeAdjustment(which, fx) {
        const id = which === "sequence" ? timeline.styleClipId : clipTargetId
        timeline.removeColorAdjustment(id, fx.index)
        if (which === "sequence") stylePick = Math.max(0, stylePick - 1)
        else clipPick = Math.max(0, clipPick - 1)
    }
    function hud(key, v) {
        if (typeof prefs !== "undefined" && prefs.colorHud) {
            const name = key.replace(/[SMH]$|[0-9]$/, "").replace(/([A-Z])/g, " $1").replace(/^./, c => c.toUpperCase())
            Ui.colorHud = name + "  " + (Math.abs(v) < 10 ? v.toFixed(2) : v.toFixed(1))
            Ui.colorHudStamp = Date.now()
        }
    }
    function set(key, v) {
        const index = ensure()
        if (index < 0)
            return
        timeline.setParam(targetId, index, key, v, program.position)
        hud(key, v)
    }
    function setMany(map, label) {
        const index = ensure()
        if (index >= 0)
            timeline.setParams(targetId, index, map, program.position, label)
    }
    // Back to the defaults, as one undo step.
    function resetKeys(keys, label) {
        if (!current)
            return
        const map = {}
        for (const p of current.params)
            if (keys.includes(p.key))
                map[p.key] = p.defaultValue
        timeline.setParams(targetId, current.index, map, program.position, label)
    }

    // ---- Masks ---------------------------------------------------------------------
    readonly property var maskKinds: ({ maskEllipse: 1, maskRect: 2, maskPen: 4, maskObject: 5, maskHsl: 6, maskLuma: 7 })
    // A point of the frame (fractions) on the target's layer, which may be
    // moved, scaled or turned (the same sums as the Monitor's mask overlay).
    function toLayer(fx, fy) {
        const g = timeline.layerGeometry(targetId, program.position)
        if (!g.w)
            return { x: fx, y: fy }
        const px = fx * timeline.frameWidth - g.cx - g.ax, py = fy * timeline.frameHeight - g.cy - g.ay
        const a = -g.rotation * Math.PI / 180, c = Math.cos(a), sn = Math.sin(a)
        return { x: (c * px - sn * py + g.ax) / g.w + 0.5, y: (sn * px + c * py + g.ay) / g.h + 0.5 }
    }
    // A mask on the current Adjustment from a mask tool's click at fx, fy
    // (fractions of the frame) or drag (`box`, fractions of the frame).
    property var pendingPen: null
    function addMask(tool, fx, fy, box) {
        const kind = maskKinds[tool]
        if (!kind || !canEdit)
            return false
        const index = ensure()
        if (index < 0)
            return false
        let layerBox = {}
        if (kind <= 2) {
            if (box) {
                const a = toLayer(box.x, box.y), b = toLayer(box.x + box.w, box.y + box.h)
                layerBox = { x: Math.min(a.x, b.x), y: Math.min(a.y, b.y), w: Math.abs(b.x - a.x), h: Math.abs(b.y - a.y) }
            } else {
                const p = toLayer(fx, fy)
                fx = p.x
                fy = p.y
            }
        }
        const at = timeline.addColorMask(targetId, index, kind, program.position, fx, fy, layerBox)
        if (at < 0)
            return false
        if (scope === "clip")
            timeline.selectIds([targetId])
        Ui.pickMask(targetId, at)
        if (kind === 4) {
            // Its path comes from the clicks that follow.
            pendingPen = { id: targetId, index: at }
            Ui.maskDrawClip = targetId
        }
        return true
    }
    // A Pen mask given up on before its path closed goes away again.
    Connections {
        target: Ui
        function onMaskDrawClipChanged() {
            const pen = panel.pendingPen
            if (Ui.maskDrawClip !== 0 || !pen)
                return
            panel.pendingPen = null
            const fx = (timeline.clip(pen.id).effects || [])[pen.index]
            if (fx && fx.type === "colorMask" && fx.params.find(p => p.key === "maskShape").value < 1) {
                timeline.removeEffect(pen.id, pen.index)
                Ui.pickMask(0, -1)
            }
        }
    }

    // ---- Eyedroppers ----------------------------------------------------------------
    function toggleDropper(purpose) {
        if (ScopeSource.picking && ScopeSource.pickPurpose === purpose)
            ScopeSource.cancelPick()
        else
            ScopeSource.startPick(purpose)
    }
    function dropperOn(purpose) { return ScopeSource.picking && ScopeSource.pickPurpose === purpose }
    function clampTo(v, lo, hi) { return Math.max(lo, Math.min(hi, v)) }
    Connections {
        target: ScopeSource
        function onPicked(purpose, color) {
            if (purpose === "colorPanel:temperature") {
                // The picked color should come out gray: Temperature scales
                // red up and blue down by a quarter of its value, Tint
                // green against both (colorlut.cpp, ColorMode).
                const r = color.r, g = color.g, b = color.b, m = (r + b) / 2
                const suffix = panel.range
                const t = panel.value("temperature" + suffix, 0) + (b - r) / Math.max(0.02, 0.25 * (r + b))
                const map = {}
                map["temperature" + suffix] = Math.round(panel.clampTo(t, -1, 1) * 100) / 100
                if (suffix === "")
                    map.tint = Math.round(panel.clampTo(panel.value("tint", 0) + (g - m) / Math.max(0.02, 0.2 * g + 0.1 * m), -1, 1) * 100) / 100
                panel.setMany(map, qsTr("Temperature Eyedropper"))
            } else if (purpose === "colorPanel:shift") {
                if (color.hsvSaturation < 0.05 || color.hsvHue < 0) {
                    Ui.toast(qsTr("That's a gray: there's no hue to shift."))
                    return
                }
                panel.set("shiftHue" + panel.slot, Math.round(color.hsvHue * 360))
            }
        }
    }

    // ---- What the dials edit -------------------------------------------------------
    // Color & Contrast's range: "" the whole picture, S, M or H.
    property string range: ""
    property bool showMidtones: false
    property int slot: 1 // the Color Shift swatch
    readonly property int slotCount: Math.round(value("shiftCount", 5))
    onSlotCountChanged: if (slot > slotCount) slot = 1
    readonly property var contrastKeys: {
        const keys = ["contrast", "pivot", "exposure", "black", "temperature", "tint", "saturation", "balanceX", "balanceY"]
        for (const s of ["S", "M", "H"])
            for (const k of ["contrast", "exposure", "temperature", "balanceX", "balanceY", "saturation"])
                keys.push(k + s)
        return keys
    }
    readonly property var shiftKeys: {
        const keys = []
        for (let i = 1; i <= 8; ++i)
            keys.push("hueShift" + i, "satShift" + i, "lumShift" + i)
        return keys
    }
    readonly property var detailKeys: ["texture", "sharpness"]
    // A swatch's hue; before there is an Adjustment, Color Mode's defaults.
    readonly property var defaultHues: [0, 30, 225, 270, 330, 120, 60, 180]
    function swatchHue(n) { return value("shiftHue" + n, defaultHues[n - 1] || 0) }
    function hueColor(degrees) { return Qt.hsva(((degrees % 360) + 360) % 360 / 360, 0.72, 0.86, 1) }

    // ---- Layout ---------------------------------------------------------------------
    // Clip and Sequence, each with its Adjustments.
    Row {
        id: scopes
        x: 14
        y: 10
        spacing: 14
        Repeater {
            model: [{ id: "clip", label: qsTr("Clip"), icon: "clipBars" }, { id: "sequence", label: qsTr("Sequence"), icon: "sequence" }]
            Column {
                id: scopeColumn
                required property var modelData
                readonly property string which: modelData.id
                readonly property var list: which === "sequence" ? panel.styleAdjustments : panel.clipAdjustments
                readonly property bool active: panel.scope === which
                readonly property int picked: which === "sequence" ? panel.stylePick : panel.clipPick
                spacing: 6
                Row {
                    spacing: 6
                    height: 18
                    Icon { anchors.verticalCenter: parent.verticalCenter; name: scopeColumn.modelData.icon; size: 13; color: scopeColumn.active ? Style.accent : Style.textDim }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: scopeColumn.modelData.label
                        color: scopeColumn.active ? Style.strong : Style.textDim
                        font.pixelSize: Style.body
                        MouseArea { anchors.fill: parent; onClicked: panel.scope = scopeColumn.which }
                    }
                }
                Rectangle {
                    objectName: "colorScope_" + scopeColumn.which
                    width: Math.max(120, chips.width + 12)
                    height: 32
                    radius: 4
                    color: "transparent"
                    border.color: scopeColumn.active ? Style.gray(0.45) : Style.line
                    MouseArea { anchors.fill: parent; onClicked: panel.scope = scopeColumn.which }
                    Row {
                        id: chips
                        x: 6
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 4
                        Repeater {
                            // A count, so a dial drag (a new value in the
                            // Adjustment) updates the chip instead of rebuilding it.
                            model: scopeColumn.list.length
                            Rectangle {
                                id: chip
                                required property int index
                                readonly property var modelData: scopeColumn.list[index] || ({})
                                readonly property bool chosen: scopeColumn.active && index === Math.min(scopeColumn.picked, scopeColumn.list.length - 1)
                                property bool renaming: false
                                objectName: "colorChip_" + panel.chipName(modelData)
                                width: chipRow.width + 14
                                height: 24
                                radius: 4
                                color: chosen ? Style.gray(0.27) : chipMouse.containsMouse ? Style.hover : Style.gray(0.19)
                                border.color: chosen ? Style.gray(0.5) : "transparent"
                                opacity: modelData.enabled ? 1 : 0.5
                                MouseArea {
                                    id: chipMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    onClicked: (event) => {
                                        panel.choose(scopeColumn.which, chip.index)
                                        if (event.button === Qt.RightButton)
                                            chipMenu.popup()
                                    }
                                    onDoubleClicked: chip.renaming = true
                                }
                                Row {
                                    id: chipRow
                                    x: 7
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 5
                                    Icon { anchors.verticalCenter: parent.verticalCenter; name: scopeColumn.which === "sequence" ? "globe" : "halfCircle"; size: 13; color: Style.text }
                                    Text {
                                        visible: !chip.renaming
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: panel.chipName(chip.modelData)
                                        color: chip.chosen ? Style.strong : Style.text
                                        font.pixelSize: Style.body
                                    }
                                    TextInput {
                                        visible: chip.renaming
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: Math.max(60, contentWidth + 4)
                                        text: panel.chipName(chip.modelData)
                                        color: Style.strong
                                        font.pixelSize: Style.body
                                        selectByMouse: true
                                        onVisibleChanged: if (visible) { forceActiveFocus(); selectAll() }
                                        onAccepted: {
                                            const id = scopeColumn.which === "sequence" ? timeline.styleClipId : panel.clipTargetId
                                            if (text.trim() !== "")
                                                timeline.setString(id, chip.modelData.index, "instanceName", text.trim())
                                            chip.renaming = false
                                        }
                                        Keys.onEscapePressed: chip.renaming = false
                                        onActiveFocusChanged: if (!activeFocus) chip.renaming = false
                                    }
                                    // Its masks, on the chosen one: pick one to show
                                    // and edit it in the Program Monitor.
                                    IconButton {
                                        id: masksButton
                                        visible: chip.chosen && panel.masks.length > 0
                                        objectName: "colorChipMasks"
                                        width: 20
                                        height: 20
                                        icon: "maskPen"
                                        iconSize: 13
                                        checked: Ui.maskClip === panel.targetId && panel.masks.some(m => m.index === Ui.maskEffect)
                                        tip: qsTr("Masks")
                                        onClicked: maskMenu.popup(masksButton, 0, masksButton.height)
                                    }
                                }
                                PMenu {
                                    id: chipMenu
                                    PMenuItem { text: qsTr("Rename"); onTriggered: chip.renaming = true }
                                    PMenuItem {
                                        text: chip.modelData.enabled ? qsTr("Turn Off") : qsTr("Turn On")
                                        onTriggered: timeline.setEffectEnabled(scopeColumn.which === "sequence" ? timeline.styleClipId : panel.clipTargetId,
                                                                               chip.modelData.index, !chip.modelData.enabled)
                                    }
                                    PMenuSeparator {}
                                    PMenuItem { text: qsTr("Remove"); onTriggered: panel.removeAdjustment(scopeColumn.which, chip.modelData) }
                                }
                            }
                        }
                        IconButton {
                            objectName: "colorAdd_" + scopeColumn.which
                            width: 24
                            height: 24
                            icon: "plus"
                            iconSize: 13
                            enabled: scopeColumn.which === "sequence" || panel.clipTargetId > 0
                            tip: scopeColumn.which === "sequence" ? qsTr("Add a Sequence Style") : qsTr("Add an Adjustment")
                            onClicked: panel.addAdjustment(scopeColumn.which)
                        }
                    }
                }
            }
        }
    }
    PMenu {
        id: maskMenu
        Instantiator {
            model: panel.masks
            onObjectAdded: (index, object) => maskMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => maskMenu.removeItem(object)
            delegate: PMenuItem {
                required property var modelData
                text: modelData.name
                checkable: true
                bullet: true
                checked: Ui.maskClip === panel.targetId && Ui.maskEffect === modelData.index
                onTriggered: {
                    if (panel.scope === "clip")
                        timeline.selectIds([panel.targetId])
                    Ui.pickMask(panel.targetId, modelData.index)
                }
            }
        }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Delete Mask")
            enabled: Ui.maskClip === panel.targetId && panel.masks.some(m => m.index === Ui.maskEffect)
            onTriggered: { timeline.removeEffect(panel.targetId, Ui.maskEffect); Ui.pickMask(0, -1) }
        }
    }

    Text {
        visible: panel.scope === "clip" && panel.clipTargetId <= 0
        anchors.centerIn: groupsView
        text: qsTr("Select a video clip, or park the playhead over one, to grade it.")
        color: Style.textFaint
        font.pixelSize: Style.body
    }

    // The three groups of dials.
    Flickable {
        id: groupsView
        anchors { left: parent.left; right: sideButtons.left; top: scopes.bottom; bottom: parent.bottom; topMargin: 12; leftMargin: 10 }
        contentWidth: groups.width
        contentHeight: groups.height
        flickableDirection: Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        interactive: contentWidth > width
        Row {
            id: groups
            spacing: 18
            opacity: panel.canEdit ? 1 : 0.4
            enabled: panel.canEdit

            // Color & Contrast.
            Group {
                title: qsTr("Color & Contrast")
                groupId: "contrast"
                on: panel.value("lumOn", 1) >= 0.5 || panel.value("chromaOn", 1) >= 0.5
                onToggled: { const next = on ? 0 : 1; panel.setMany({ lumOn: next, chromaOn: next }, next ? qsTr("Show Color & Contrast") : qsTr("Hide Color & Contrast")) }
                onReset: panel.resetKeys(panel.contrastKeys, qsTr("Reset Color & Contrast"))
                Row {
                    spacing: 8
                    ColorDial { label: qsTr("Contrast"); baseKey: "contrast"; key: "contrast" + panel.range; from: 0; to: 2; neutral: 1; glyph: "halfCircle" }
                    ColorDial { label: qsTr("Exposure"); baseKey: "exposure"; key: "exposure" + panel.range; from: panel.range === "" ? -4 : -2; to: -from; neutral: 0; glyph: "sun" }
                    ColorDial {
                        label: qsTr("Temperature"); baseKey: "temperature"; key: "temperature" + panel.range; from: -1; to: 1; neutral: 0; ring: "temperature"; glyph: "dot"
                        IconButton {
                            objectName: "colorTemperatureDropper"
                            x: 2; y: -4
                            width: 18; height: 18
                            icon: "eyedropper"
                            iconSize: 12
                            checked: panel.dropperOn("colorPanel:temperature")
                            tip: qsTr("Pick something that should be neutral in the Program Monitor")
                            onClicked: panel.toggleDropper("colorPanel:temperature")
                        }
                    }
                    BalanceDial {}
                    ColorDial { label: qsTr("Saturation"); baseKey: "saturation"; key: "saturation" + panel.range; from: 0; to: 2; neutral: 1; ring: "hue"; glyph: "halfCircle" }
                }
                // Whole picture, Shadows, Highlights; + adds Midtones.
                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: 6
                    Repeater {
                        model: [{ id: "", icon: "globe", tip: qsTr("The whole picture") }, { id: "S", icon: "halfCircle", tip: qsTr("Shadows") },
                                { id: "M", icon: "dot", tip: qsTr("Midtones") }, { id: "H", icon: "sun", tip: qsTr("Highlights") }]
                        IconButton {
                            required property var modelData
                            objectName: "colorRange_" + (modelData.id || "all")
                            visible: modelData.id !== "M" || panel.showMidtones
                            width: 24; height: 22
                            icon: modelData.icon
                            iconSize: 14
                            checked: panel.range === modelData.id
                            tip: modelData.tip
                            onClicked: panel.range = modelData.id
                            Rectangle { visible: parent.checked; anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter } width: 14; height: 2; radius: 1; color: Style.strong }
                        }
                    }
                    IconButton {
                        objectName: "colorRange_more"
                        visible: !panel.showMidtones
                        width: 24; height: 22
                        icon: "plus"
                        iconSize: 12
                        tip: qsTr("Midtones")
                        onClicked: { panel.showMidtones = true; panel.range = "M" }
                    }
                }
            }
            Rectangle { width: 1; height: 120; color: Style.line }

            // Color Shift: one swatch's colors at a time.
            Group {
                title: qsTr("Color Shift")
                groupId: "shift"
                on: panel.value("shiftOn", 1) >= 0.5
                onToggled: panel.set("shiftOn", on ? 0 : 1)
                onReset: panel.resetKeys(panel.shiftKeys, qsTr("Reset Color Shift"))
                Row {
                    spacing: 8
                    ColorDial { label: qsTr("Sat Shift"); baseKey: "satShift"; key: "satShift" + panel.slot; from: -1; to: 1; neutral: 0; ring: "swatch"; glyph: "more" }
                    ColorDial { label: qsTr("Hue Shift"); baseKey: "hueShift"; key: "hueShift" + panel.slot; from: -90; to: 90; neutral: 0; ring: "swatch"; glyph: "more" }
                    ColorDial { label: qsTr("Lum Shift"); baseKey: "lumShift"; key: "lumShift" + panel.slot; from: -1; to: 1; neutral: 0; ring: "swatch"; glyph: "more" }
                }
                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: 7
                    Repeater {
                        model: panel.slotCount
                        Item {
                            required property int index
                            readonly property int number: index + 1
                            objectName: "colorSwatch_" + number
                            width: 18; height: 22
                            Rectangle {
                                anchors.horizontalCenter: parent.horizontalCenter
                                y: 2
                                width: 16; height: 16; radius: 8
                                color: panel.hueColor(panel.swatchHue(parent.number))
                                border.color: swatchMouse.containsMouse ? Style.strong : "#00000000"
                            }
                            Rectangle {
                                visible: panel.slot === parent.number
                                anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter }
                                width: 14; height: 2; radius: 1; color: Style.strong
                            }
                            MouseArea { id: swatchMouse; anchors.fill: parent; hoverEnabled: true; onClicked: panel.slot = parent.number }
                        }
                    }
                    IconButton {
                        objectName: "colorShiftDropper"
                        width: 22; height: 22
                        icon: "eyedropper"
                        iconSize: 13
                        checked: panel.dropperOn("colorPanel:shift")
                        tip: qsTr("Pick the color this swatch shifts in the Program Monitor")
                        onClicked: panel.toggleDropper("colorPanel:shift")
                    }
                    IconButton {
                        objectName: "colorShiftAdd"
                        width: 22; height: 22
                        icon: "plus"
                        iconSize: 12
                        enabled: panel.slotCount < 8
                        tip: qsTr("Add a color")
                        onClicked: { const next = panel.slotCount + 1; panel.set("shiftCount", next); panel.slot = next }
                    }
                }
            }
            Rectangle { width: 1; height: 120; color: Style.line }

            // Detail.
            Group {
                title: qsTr("Detail")
                groupId: "detail"
                on: panel.value("detailOn", 1) >= 0.5
                onToggled: panel.set("detailOn", on ? 0 : 1)
                onReset: panel.resetKeys(panel.detailKeys, qsTr("Reset Detail"))
                Row {
                    spacing: 8
                    ColorDial { label: qsTr("Texture"); baseKey: "texture"; key: "texture"; from: -1; to: 1; neutral: 0; glyph: "grid" }
                    ColorDial { label: qsTr("Sharpness"); baseKey: "sharpness"; key: "sharpness"; from: -1; to: 1; neutral: 0; glyph: "play" }
                }
                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: 32
                    Repeater {
                        model: 2
                        IconButton {
                            width: 24; height: 22
                            icon: "sliders"
                            iconSize: 13
                            tip: qsTr("Show it in Effect Controls")
                            onClicked: Ui.showPanel("effectControls")
                        }
                    }
                }
            }
        }
    }

    // The Adjustment as a whole: on or off, reset, Effect Controls, help.
    Column {
        id: sideButtons
        anchors { right: parent.right; top: parent.top; rightMargin: 8; topMargin: 10 }
        spacing: 6
        IconButton {
            objectName: "colorAdjustmentOn"
            icon: panel.current && !panel.current.enabled ? "eyeOff" : "eye"
            iconSize: 15
            enabled: panel.current !== null
            tip: qsTr("Turn the Adjustment on or off")
            onClicked: timeline.setEffectEnabled(panel.targetId, panel.current.index, !panel.current.enabled)
        }
        IconButton {
            objectName: "colorAdjustmentReset"
            icon: "resetArrow"
            iconSize: 15
            enabled: panel.current !== null
            tip: qsTr("Reset the Adjustment")
            onClicked: timeline.resetEffect(panel.targetId, panel.current.index)
        }
        IconButton {
            icon: "wrench"
            iconSize: 14
            tip: qsTr("Show the Adjustment in Effect Controls")
            onClicked: {
                if (panel.scope === "clip" && panel.clipTargetId > 0)
                    timeline.selectIds([panel.clipTargetId])
                Ui.showPanel("effectControls")
            }
        }
        IconButton {
            icon: "help"
            iconSize: 14
            tip: qsTr("Drag a dial up or down (Shift for fine steps), double-click it to reset. The mask tools in the Tools panel limit the chosen Adjustment to part of the picture.")
        }
    }

    // ---- Parts ----------------------------------------------------------------------
    // A titled group: its eye and reset down the left, dials and the row
    // under them on the right.
    component Group: Item {
        id: group
        property string title
        property string groupId
        property bool on: true
        signal toggled()
        signal reset()
        default property alias content: body.data
        width: 30 + body.width
        height: 140
        Text { text: group.title; color: Style.textDim; font.pixelSize: Style.small }
        Column {
            y: 26
            spacing: 4
            IconButton {
                objectName: "colorGroupOn_" + group.groupId
                width: 22; height: 22
                icon: group.on ? "eye" : "eyeOff"
                iconSize: 14
                tip: qsTr("Turn %1 on or off").arg(group.title)
                onClicked: group.toggled()
            }
            IconButton {
                objectName: "colorGroupReset_" + group.groupId
                width: 22; height: 22
                icon: "resetArrow"
                iconSize: 14
                tip: qsTr("Reset %1").arg(group.title)
                onClicked: group.reset()
            }
        }
        Column {
            id: body
            x: 30
            y: 20
            spacing: 4
            opacity: group.on ? 1 : 0.45
        }
    }

    // A dial: drag up or down (Shift for fine steps) or wheel to turn,
    // double-click for the neutral value. The value shows while it turns.
    component ColorDial: Item {
        id: dial
        property string label
        property string baseKey
        property string key
        property real from: -1
        property real to: 1
        property real neutral: 0
        property string ring: "gray" // gray, temperature, hue, swatch
        property string glyph
        readonly property real value: panel.value(key, neutral)
        readonly property real fraction: Math.max(0, Math.min(1, (value - from) / Math.max(1e-6, to - from)))
        objectName: "colorDial_" + baseKey
        width: 66
        height: 74
        function turn(v) { panel.set(key, Math.round(Math.max(from, Math.min(to, v)) * 1000) / 1000) }

        Item {
            id: face
            width: 46; height: 46
            anchors.horizontalCenter: parent.horizontalCenter
            y: 4
            Shape {
                anchors.fill: parent
                layer.enabled: true
                layer.samples: 4
                visible: dial.ring !== "gray"
                ShapePath {
                    strokeColor: "transparent"
                    fillGradient: ConicalGradient {
                        centerX: 23; centerY: 23
                        angle: 90
                        GradientStop { position: 0.000; color: dial.ring === "temperature" ? "#e0a040" : dial.ring === "swatch" ? panel.hueColor(panel.swatchHue(panel.slot)) : Qt.hsva(0.0, 0.7, 0.85, 1) }
                        GradientStop { position: 0.250; color: dial.ring === "temperature" ? "#9aa0a8" : dial.ring === "swatch" ? Qt.darker(panel.hueColor(panel.swatchHue(panel.slot)), 1.6) : Qt.hsva(0.25, 0.7, 0.85, 1) }
                        GradientStop { position: 0.500; color: dial.ring === "temperature" ? "#4a88e0" : dial.ring === "swatch" ? panel.hueColor(panel.swatchHue(panel.slot)) : Qt.hsva(0.5, 0.7, 0.85, 1) }
                        GradientStop { position: 0.750; color: dial.ring === "temperature" ? "#9aa0a8" : dial.ring === "swatch" ? Qt.darker(panel.hueColor(panel.swatchHue(panel.slot)), 1.6) : Qt.hsva(0.75, 0.7, 0.85, 1) }
                        GradientStop { position: 1.000; color: dial.ring === "temperature" ? "#e0a040" : dial.ring === "swatch" ? panel.hueColor(panel.swatchHue(panel.slot)) : Qt.hsva(1.0, 0.7, 0.85, 1) }
                    }
                    PathAngleArc { centerX: 23; centerY: 23; radiusX: 23; radiusY: 23; startAngle: 0; sweepAngle: 360 }
                }
            }
            Rectangle {
                visible: dial.ring === "gray"
                anchors.fill: parent
                radius: width / 2
                color: Style.gray(0.42)
            }
            Rectangle {
                anchors.centerIn: parent
                width: 38; height: 38; radius: 19
                color: dialMouse.pressed ? Style.gray(0.22) : Style.gray(0.17)
                border.color: dialMouse.containsMouse ? Style.gray(0.6) : Style.gray(0.1)
                Icon { anchors.centerIn: parent; name: dial.glyph; size: 15; color: Style.text }
            }
            // Where the value sits: a mark on the ring, neutral at the top.
            Rectangle {
                readonly property real angle: (-135 + 270 * dial.fraction) * Math.PI / 180
                width: 5; height: 5; radius: 2.5
                color: "white"
                border.color: "#202020"
                x: 23 + 20.5 * Math.sin(angle) - 2.5
                y: 23 - 20.5 * Math.cos(angle) - 2.5
            }
            MouseArea {
                id: dialMouse
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.SizeVerCursor
                property real startY
                property real startValue
                onPressed: (e) => { startY = e.y; startValue = dial.value }
                onPositionChanged: (e) => {
                    if (pressed)
                        dial.turn(startValue + (startY - e.y) * (dial.to - dial.from) / ((e.modifiers & Qt.ShiftModifier) ? 1200 : 240))
                }
                onDoubleClicked: dial.turn(dial.neutral)
                onWheel: (w) => dial.turn(dial.value + (w.angleDelta.y > 0 ? 1 : -1) * (dial.to - dial.from) / 100)
            }
        }
        Text {
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom }
            text: dialMouse.pressed || dialMouse.containsMouse ? Number(dial.value).toFixed(Math.abs(dial.to) >= 10 ? 1 : 2) : dial.label
            color: dialMouse.pressed ? Style.strong : Style.text
            font.pixelSize: Style.small
        }
    }

    // Balance: a puck to drag about the wheel, toward the hue to push the
    // picture to; double-click centers it.
    component BalanceDial: Item {
        id: balance
        readonly property string keyX: "balanceX" + panel.range
        readonly property string keyY: "balanceY" + panel.range
        readonly property real bx: panel.value(keyX, 0)
        readonly property real by: panel.value(keyY, 0)
        objectName: "colorDial_balance"
        width: 66
        height: 74
        function move(x, y) {
            const d = Math.hypot(x, y)
            if (d > 1) { x /= d; y /= d }
            const map = {}
            map[keyX] = Math.round(x * 1000) / 1000
            map[keyY] = Math.round(y * 1000) / 1000
            panel.setMany(map, qsTr("Balance"))
        }
        Item {
            width: 46; height: 46
            anchors.horizontalCenter: parent.horizontalCenter
            y: 4
            Shape {
                anchors.fill: parent
                layer.enabled: true
                layer.samples: 4
                ShapePath {
                    strokeColor: "transparent"
                    // Red to the right, going counterclockwise as the sums do.
                    fillGradient: ConicalGradient {
                        centerX: 23; centerY: 23
                        angle: 0
                        GradientStop { position: 0.000; color: Qt.hsva(0.0, 0.7, 0.85, 1) }
                        GradientStop { position: 0.167; color: Qt.hsva(0.167, 0.7, 0.85, 1) }
                        GradientStop { position: 0.333; color: Qt.hsva(0.333, 0.7, 0.85, 1) }
                        GradientStop { position: 0.500; color: Qt.hsva(0.5, 0.7, 0.85, 1) }
                        GradientStop { position: 0.667; color: Qt.hsva(0.667, 0.7, 0.85, 1) }
                        GradientStop { position: 0.833; color: Qt.hsva(0.833, 0.7, 0.85, 1) }
                        GradientStop { position: 1.000; color: Qt.hsva(1.0, 0.7, 0.85, 1) }
                    }
                    PathAngleArc { centerX: 23; centerY: 23; radiusX: 23; radiusY: 23; startAngle: 0; sweepAngle: 360 }
                }
            }
            Rectangle {
                anchors.centerIn: parent
                width: 38; height: 38; radius: 19
                color: Style.gray(0.17)
                border.color: balanceMouse.containsMouse ? Style.gray(0.6) : Style.gray(0.1)
            }
            Rectangle {
                width: 7; height: 7; radius: 3.5
                color: balance.bx !== 0 || balance.by !== 0 ? "white" : Style.textDim
                border.color: "#202020"
                x: 23 + 15 * balance.bx - 3.5
                y: 23 - 15 * balance.by - 3.5
            }
            MouseArea {
                id: balanceMouse
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.SizeAllCursor
                property point start
                property point startValue
                onPressed: (e) => { start = Qt.point(e.x, e.y); startValue = Qt.point(balance.bx, balance.by) }
                onPositionChanged: (e) => {
                    if (!pressed)
                        return
                    const k = (e.modifiers & Qt.ShiftModifier) ? 300 : 60
                    balance.move(startValue.x + (e.x - start.x) / k, startValue.y - (e.y - start.y) / k)
                }
                onDoubleClicked: balance.move(0, 0)
            }
        }
        Text {
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom }
            text: balanceMouse.pressed || balanceMouse.containsMouse ? balance.bx.toFixed(2) + ", " + balance.by.toFixed(2) : qsTr("Balance")
            color: balanceMouse.pressed ? Style.strong : Style.text
            font.pixelSize: Style.small
        }
    }
}
