import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Shapes
import A1Edit

// Premiere's Lumetri Color panel. It grades the selected video clip (or the
// top clip under the playhead): Basic Correction, Creative looks, RGB
// curves, the five Hue Saturation Curves, three color wheels, HSL Secondary
// and a vignette. The eyedroppers sample the Program monitor. The first change adds a Lumetri Color effect to the clip;
// everything after edits that effect, so it shows in Effect Controls too
// and keyframes the same way.
Item {
    id: panel

    // ---- Target ---------------------------------------------------------------
    readonly property int targetId: {
        program.position
        for (const id of timeline.selection)
            if (timeline.clipIsVideo(id))
                return id
        return timeline.topVideoClipAt(program.position)
    }
    property var target: ({})
    // Every Lumetri Color on the clip, and which one the panel edits
    // (the instance dropdown); the first by default.
    readonly property var instances: Ui.stable("lumetri.instances", (target.effects || []).filter(e => e.type === "lumetri"))
    property int instance: 0
    readonly property var effect: instances.length ? instances[Math.min(instance, instances.length - 1)] : null
    function addInstance() {
        if (!targetId)
            return
        timeline.addEffect([targetId], "lumetri")
        refresh(true)
        instance = instances.length - 1
    }
    function renameInstance(name) {
        if (effectIndex >= 0)
            timeline.setString(targetId, effectIndex, "instanceName", name.trim())
    }
    readonly property int effectIndex: effect ? effect.index : -1
    // Where each key sits in the effect's params and strings, so value() reads
    // the one entry instead of a map of all 72 rebuilt on every drag step.
    // Mutated, never reassigned: filling it doesn't notify any binding. A
    // lookup that finds another key there (the layout changed) re-indexes.
    readonly property var slots: ({ params: {}, strings: {} })
    function lookup(list, index, key) {
        if (!list)
            return undefined
        let at = index[key]
        const stale = at === undefined || (at < 0 ? index["\u0000n"] !== list.length : !list[at] || list[at].key !== key)
        if (stale) {
            for (const k in index)
                delete index[k]
            for (let i = 0; i < list.length; ++i)
                index[list[i].key] = i
            index["\u0000n"] = list.length
            at = index[key]
            if (at === undefined)
                at = index[key] = -1 // not there: no re-index per call while the list keeps its length
        }
        return at < 0 ? undefined : list[at].value
    }
    property var collapsed: ({ hsl: true, vignette: true })

    // Replaced only when the clip's data changed, with what didn't change
    // kept as it was (Ui.shareClip): a slider drag then moves that slider,
    // not every control here. Hidden (another tab), the panel catches up
    // when shown, or when an edit or Save .cube needs the values now.
    property string targetKey: ""
    property bool stale: false
    function refresh(force) {
        if (!visible && force !== true && targetKey !== "") {
            stale = true
            return
        }
        stale = false
        target = Ui.shareClip(targetId, program.position, target)
        targetKey = "loaded"
    }
    onVisibleChanged: if (visible && stale) refresh()
    onTargetIdChanged: { instance = 0; refresh() }
    Connections { target: timeline; function onChanged() { panel.refresh() } }
    Connections {
        target: program
        function onPositionChanged() { if (panel.targetId && !refreshTimer.running) refreshTimer.start() }
    }
    Timer { id: refreshTimer; interval: program.playing ? 120 : 40; onTriggered: panel.refresh() }
    Connections { target: Ui; function onLookImported(path) { panel.setText("look", path) } }

    // The Lumetri effect's index, adding one when the clip has none.
    function ensure() {
        if (!targetId)
            return -1
        if (stale)
            refresh(true)
        if (effectIndex >= 0)
            return effectIndex
        timeline.addEffect([targetId], "lumetri")
        refresh(true)
        return effectIndex
    }
    function value(key, fallback) {
        const v = effect ? lookup(effect.params, slots.params, key) : undefined
        return v !== undefined ? v : fallback
    }
    function text(key, fallback) {
        const v = effect ? lookup(effect.strings, slots.strings, key) : undefined
        return v !== undefined && v !== "" ? v : fallback
    }
    function set(key, v) {
        const index = ensure()
        if (index >= 0) {
            timeline.setParam(targetId, index, key, v, program.position)
            // Preferences > Color > Heads-up Display: what changed, shown
            // over the Program Monitor for a moment.
            if (prefs.colorHud) {
                const name = key.replace(/([A-Z])/g, " $1").replace(/^./, c => c.toUpperCase())
                Ui.colorHud = name + "  " + (typeof v === "number" ? (Math.abs(v) < 10 ? v.toFixed(2) : v.toFixed(1)) : String(v))
                Ui.colorHudStamp = Date.now()
            }
        }
    }
    // A wheel's two axes as one edit: two would apply, broadcast and
    // refresh the panels twice per pointer move.
    function setPair(keyX, x, keyY, y) {
        const index = ensure()
        if (index < 0)
            return
        const values = {}
        values[keyX] = x
        values[keyY] = y
        timeline.setParams(targetId, index, values, program.position)
        if (prefs.colorHud) {
            const name = keyX.replace(/X$/, "").replace(/^./, c => c.toUpperCase())
            Ui.colorHud = name + "  " + x.toFixed(2) + ", " + y.toFixed(2)
            Ui.colorHudStamp = Date.now()
        }
    }
    // Apply Match: the wheels that bring this clip to the reference frame.
    function applyMatch() {
        if (!targetId || Ui.referenceFrame === "")
            return false
        const values = timeline.matchColor(targetId, program.position, Ui.referenceFrame, prefs.lumetriFaceDetection !== false)
        if (values.liftX === undefined)
            return false
        const index = ensure()
        if (index < 0)
            return false
        const wheels = {}
        for (const key of ["liftX", "liftY", "liftL", "gammaX", "gammaY", "gammaL", "gainX", "gainY", "gainL"])
            wheels[key] = values[key]
        timeline.setParams(targetId, index, wheels, program.position, qsTr("Apply Match"))
        return true
    }
    // Color Control Options: double-click resets unless turned off.
    function reset(key, value) {
        if (prefs.colorDoubleClickReset)
            set(key, value)
    }
    function setText(key, v) {
        const index = ensure()
        if (index >= 0)
            timeline.setString(targetId, index, key, v)
    }
    // Curves that are neutral when empty.
    readonly property var hueCurveKeys: ["curveHueSat", "curveHueHue", "curveHueLuma", "curveLumaSat", "curveSatSat"]
    function resetKeys(keys) {
        if (effectIndex < 0)
            return
        for (const p of effect.params)
            if (keys.includes(p.key))
                timeline.setParam(targetId, effectIndex, p.key, p.defaultValue, program.position)
        for (const s of effect.strings)
            if (keys.includes(s.key))
                timeline.setString(targetId, effectIndex, s.key, s.key === "look" || hueCurveKeys.includes(s.key) ? "" : "0,0;1,1")
    }
    function round1(v) { return Math.round(v * 10) / 10 }
    function clampTo(v, lo, hi) { return Math.max(lo, Math.min(hi, v)) }

    // ---- Eyedroppers ---------------------------------------------------------------
    // One armed at a time; the Program monitor's next click answers it.
    function toggleDropper(purpose) {
        if (ScopeSource.picking && ScopeSource.pickPurpose === purpose)
            ScopeSource.cancelPick()
        else
            ScopeSource.startPick(purpose)
    }
    function dropperOn(purpose) { return ScopeSource.picking && ScopeSource.pickPurpose === purpose }
    function lumaOf(c) { return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b }
    // What a curve's eyedropper reads from the color, 0..1; -1 for a gray
    // on a hue curve, which has no hue to find.
    function axisValue(c, axis) {
        if (axis === "luma")
            return lumaOf(c)
        if (axis === "saturation")
            return Math.max(0, c.hsvSaturation)
        return c.hsvSaturation < 0.02 || c.hsvHue < 0 ? -1 : c.hsvHue
    }
    // White Balance Selector: the picked color should be gray. Temperature
    // and Tint move red against blue and green against both (see
    // gradePixel), so the difference left over is what they must undo,
    // scaled back up by the saturation that follows them.
    function whiteBalance(c) {
        const saturation = Math.max(0.05, value("saturation", 100) / 100)
        const temperature = value("temperature", 0) + (c.b - c.r) / 0.006 / saturation
        const tint = value("tint", 0) + (c.g - (c.r + c.b) / 2) / 0.003 / saturation
        set("temperature", round1(clampTo(temperature, -100, 100)))
        set("tint", round1(clampTo(tint, -100, 100)))
    }
    function hueDelta(from, to) { return ((to - from) % 360 + 540) % 360 - 180 }
    // HSL Secondary's Set color, Add color and Remove color.
    function hslPick(c, how) {
        if (c.hsvSaturation < 0.02 || c.hsvHue < 0) {
            Ui.toast(qsTr("That's a gray: there's no hue to key on."))
            return
        }
        const hue = c.hsvHue * 360, lum = lumaOf(c) * 100
        if (how === "set" || value("hslOn", 0) < 0.5) {
            set("hslOn", 1)
            set("hslHue", Math.round(hue))
            set("hslRange", 40)
            set("hslSatMin", round1(clampTo(c.hsvSaturation * 50, 0, 100)))
            set("hslLumMin", round1(clampTo(lum - 35, 0, 100)))
            set("hslLumMax", round1(clampTo(lum + 35, 0, 100)))
            return
        }
        const center = value("hslHue", 0), range = value("hslRange", 40)
        const delta = hueDelta(center, hue)
        let lo = -range / 2, hi = range / 2
        if (how === "add") {
            // Grow the band toward the color, and the limits to take it in.
            if (delta > hi) hi = Math.min(lo + 180, delta + 5)
            if (delta < lo) lo = Math.max(hi - 180, delta - 5)
            set("hslSatMin", round1(Math.min(value("hslSatMin", 10), c.hsvSaturation * 50)))
            set("hslLumMin", round1(clampTo(Math.min(value("hslLumMin", 0), lum - 10), 0, 100)))
            set("hslLumMax", round1(clampTo(Math.max(value("hslLumMax", 100), lum + 10), 0, 100)))
        } else {
            // Pull the nearer edge in past the color.
            if (Math.abs(delta) >= range / 2)
                return
            if (delta >= 0) hi = Math.max(lo + 1, delta - 5)
            else lo = Math.min(hi - 1, delta + 5)
        }
        set("hslHue", Math.round(((center + (lo + hi) / 2) % 360 + 360) % 360))
        set("hslRange", Math.round(clampTo(hi - lo, 1, 180)))
    }
    Connections {
        target: ScopeSource
        function onPicked(purpose, color) {
            if (panel.stale)
                panel.refresh(true)
            if (purpose === "wb")
                panel.whiteBalance(color)
            else if (purpose.startsWith("hsl:"))
                panel.hslPick(color, purpose.slice(4))
        }
        function onFrameChanged() { if (panel.autoPending) panel.finishAuto() }
    }

    // ---- Auto ----------------------------------------------------------------------
    // Auto stretches the picture to the full range with Whites and Blacks,
    // measured from what the Program monitor shows. Those two are the last
    // straight-line step before color, so the new pair folds in the old.
    property bool autoPending: false
    function autoTone() {
        if (autoPending || !targetId)
            return
        autoPending = true
        ScopeSource.watch(true)
        autoTimer.restart()
    }
    function finishAuto() {
        autoPending = false
        autoTimer.stop()
        ScopeSource.watch(false)
        if (stale)
            refresh(true)
        const levels = ScopeSource.levels()
        if (levels.low === undefined) {
            Ui.toast(qsTr("Auto needs the Program monitor showing the clip."))
            return
        }
        const next = autoLevels(levels.low, levels.high, value("whites", 0), value("blacks", 0))
        set("whites", next.whites)
        set("blacks", next.blacks)
    }
    function autoLevels(low, high, whites, blacks) {
        if (high - low < 0.05)
            return { whites: whites, blacks: blacks }
        const gain = (0.99 - 0.01) / (high - low), offset = 0.01 - gain * low
        const k = gain * (1 + whites * 0.005), b = gain * blacks * 0.005 + offset
        return { whites: round1(clampTo((k - 1) / 0.005, -100, 100)), blacks: round1(clampTo(b / 0.005, -100, 100)) }
    }
    Timer { id: autoTimer; interval: 1500; onTriggered: if (panel.autoPending) panel.finishAuto() }

    // Save .cube / .look: the grade as the panel holds it, Basic Correction
    // first (the path's extension picks the format).
    function saveCube(path) {
        if (stale)
            refresh(true)
        // The whole grade as maps, built here, once per save.
        const values = {}, strings = {}
        if (effect) {
            for (const p of effect.params)
                values[p.key] = p.value
            for (const s of effect.strings)
                strings[s.key] = s.value
        }
        return library.saveLumetriCube(path, values, strings)
    }

    // ---- Layout ----------------------------------------------------------------
    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 30
            color: Style.header
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 6
                spacing: 6
                Text {
                    Layout.fillWidth: true
                    text: panel.targetId ? qsTr("%1 · %2").arg(timeline.activeName).arg(panel.target.name || "")
                                         : qsTr("No clip under the playhead")
                    color: panel.targetId ? Style.text : Style.textFaint
                    font.pixelSize: Style.body
                    elide: Text.ElideMiddle
                }
                PComboBox {
                    id: instanceBox
                    objectName: "lumetriInstance"
                    visible: panel.targetId !== 0
                    Layout.preferredWidth: 150
                    readonly property int instanceCount: panel.instances.length
                    // A string, so the list (and its popup) is rebuilt only
                    // when a name changes, not with every value.
                    readonly property string instanceNames: panel.instances.map(e => e.name).join("\n")
                    model: (instanceCount ? instanceNames.split("\n") : [qsTr("Lumetri Color")])
                           .concat([qsTr("Add Lumetri Color"), qsTr("Rename…")])
                    sections: [Math.max(1, instanceCount)]
                    currentIndex: Math.min(panel.instance, Math.max(0, instanceCount - 1))
                    onActivated: (index) => {
                        const n = Math.max(1, instanceCount)
                        if (index < n)
                            panel.instance = index
                        else if (index === n)
                            panel.addInstance()
                        else if (panel.effect)
                            renamePopup.open()
                        currentIndex = Qt.binding(() => Math.min(panel.instance, Math.max(0, instanceCount - 1)))
                    }
                    Popup {
                        id: renamePopup
                        y: parent.height + 2
                        width: 220
                        padding: 8
                        background: Rectangle { color: Style.panel; border.color: Style.border; radius: 4 }
                        onOpened: { renameField.text = panel.effect ? panel.effect.name : ""; renameField.forceActiveFocus(); renameField.selectAll() }
                        PTextField {
                            id: renameField
                            objectName: "lumetriRename"
                            width: parent.width
                            onAccepted: { panel.renameInstance(text); renamePopup.close() }
                        }
                    }
                }
                PCheckBox {
                    visible: panel.effect !== null
                    text: qsTr("fx")
                    checked: panel.effect ? panel.effect.enabled : false
                    onToggled: timeline.setEffectEnabled(panel.targetId, panel.effectIndex, checked)
                    PTip { text: qsTr("Turn the whole Lumetri grade on or off"); visible: parent.hovered }
                }
                IconButton {
                    icon: "undo"
                    iconSize: 12
                    enabled: panel.effect !== null
                    tip: qsTr("Reset Lumetri Color")
                    onClicked: timeline.resetEffect(panel.targetId, panel.effectIndex)
                }
                IconButton {
                    id: menuButton
                    icon: "list"
                    iconSize: 12
                    tip: qsTr("Lumetri Color menu")
                    onClicked: lumetriMenu.popup(menuButton, 0, menuButton.height)
                }
            }
            PMenu {
                id: lumetriMenu
                PMenuItem { text: qsTr("Save .cube…"); enabled: panel.targetId !== 0; onTriggered: Ui.run("lumetri.saveCube") }
                PMenuItem { objectName: "lumetriSaveLook"; text: qsTr("Save .look…"); enabled: panel.targetId !== 0; onTriggered: Ui.run("lumetri.saveLook") }
                PMenuItem { text: qsTr("Browse for a Look…"); onTriggered: Ui.run("lumetri.browseLook") }
                PMenuSeparator {}
                PMenuItem {
                    text: qsTr("Reset Lumetri Color")
                    enabled: panel.effect !== null
                    onTriggered: timeline.resetEffect(panel.targetId, panel.effectIndex)
                }
            }
        }

        Flickable {
            WheelScroller {}
            id: scroller
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            enabled: panel.targetId !== 0
            opacity: enabled ? 1 : 0.45
            contentHeight: body.implicitHeight + 20
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            Column {
                id: body
                width: scroller.width
                spacing: 0

                // ---- Basic Correction ----
                Section {
                    id: basic
                    key: "basic"
                    title: qsTr("Basic Correction")
                    resetKeys: ["temperature", "tint", "exposure", "contrast", "highlights", "shadows", "whites", "blacks", "saturation", "vibrance"]
                    // Input LUT: a camera or technical LUT ahead of the grade
                    // (the source clip's own one is in Color Management).
                    Sub { text: qsTr("Input LUT") }
                    InputLutBox {
                        objectName: "lumetriInputLut"
                        x: 12
                        width: parent.width - 24
                        value: panel.text("inputLut", "")
                        onPicked: (path) => panel.setText("inputLut", path)
                    }
                    Sub { text: qsTr("White Balance") }
                    Item {
                        width: parent.width
                        height: 24
                        Text {
                            x: 12
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("WB Selector")
                            color: Style.textDim
                            font.pixelSize: Style.body
                        }
                        IconButton {
                            x: 114
                            anchors.verticalCenter: parent.verticalCenter
                            icon: "eyedropper"
                            iconSize: 14
                            checked: panel.dropperOn("wb")
                            tip: qsTr("Click something that should be white or gray in the Program monitor")
                            onClicked: panel.toggleDropper("wb")
                        }
                    }
                    LumSlider { key: "temperature"; label: qsTr("Temperature"); from: -100; to: 100; colors: ["#3f7fe0", "#d8d8d8", "#e0b03f"] }
                    LumSlider { key: "tint"; label: qsTr("Tint"); from: -100; to: 100; colors: ["#3fc05a", "#d8d8d8", "#d04fc8"] }
                    Sub { text: qsTr("Tone") }
                    LumSlider { key: "exposure"; label: qsTr("Exposure"); from: -5; to: 5; decimals: 2 }
                    LumSlider { key: "contrast"; label: qsTr("Contrast"); from: -100; to: 100 }
                    LumSlider { key: "highlights"; label: qsTr("Highlights"); from: -100; to: 100 }
                    LumSlider { key: "shadows"; label: qsTr("Shadows"); from: -100; to: 100 }
                    LumSlider { key: "whites"; label: qsTr("Whites"); from: -100; to: 100 }
                    LumSlider { key: "blacks"; label: qsTr("Blacks"); from: -100; to: 100 }
                    Row {
                        x: 12
                        spacing: 6
                        topPadding: 2
                        bottomPadding: 2
                        PButton {
                            text: qsTr("Reset")
                            enabled: panel.effect !== null
                            onClicked: panel.resetKeys(["exposure", "contrast", "highlights", "shadows", "whites", "blacks"])
                        }
                        PButton {
                            text: panel.autoPending ? qsTr("Measuring…") : qsTr("Auto")
                            enabled: panel.targetId !== 0 && !panel.autoPending
                            onClicked: panel.autoTone()
                        }
                    }
                    LumSlider { key: "saturation"; label: qsTr("Saturation"); from: 0; to: 200; fallback: 100; colors: ["#8a8a8a", "#e04f4f"] }
                    LumSlider { key: "vibrance"; label: qsTr("Vibrance"); from: -100; to: 100 }
                }

                // ---- Creative ----
                Section {
                    key: "creative"
                    title: qsTr("Creative")
                    resetKeys: ["look", "lookIntensity", "fadedFilm", "creativeSharpen", "creativeVibrance", "creativeSaturation",
                                "shadowTintX", "shadowTintY", "highlightTintX", "highlightTintY", "tintBalance"]
                    Sub { text: qsTr("Look") }
                    RowLayout {
                        width: parent.width - 24
                        x: 12
                        spacing: 6
                        PComboBox {
                            id: lookBox
                            Layout.fillWidth: true
                            boxed: true
                            readonly property var entries: [{ name: qsTr("None"), path: "" }].concat(library.looks)
                                                           .concat([{ name: qsTr("Browse…"), path: "browse" }])
                            model: entries.map(e => e.name)
                            sections: [1, entries.length - 1]
                            currentIndex: {
                                const current = panel.text("look", "")
                                const i = entries.findIndex(e => e.path === current)
                                return i >= 0 ? i : 0
                            }
                            onActivated: (index) => {
                                const entry = entries[index]
                                if (entry.path === "browse")
                                    Ui.run("lumetri.browseLook")
                                else
                                    panel.setText("look", entry.path)
                            }
                        }
                    }
                    Text {
                        x: 12
                        width: parent.width - 24
                        visible: panel.text("look", "") !== "" && lookBox.currentIndex === 0
                        text: qsTr("Using %1").arg(panel.text("look", "").split("/").pop())
                        color: Style.textDim
                        font.pixelSize: Style.small
                        elide: Text.ElideMiddle
                    }
                    LumSlider { key: "lookIntensity"; label: qsTr("Intensity"); from: 0; to: 200; fallback: 100 }
                    Sub { text: qsTr("Adjustments") }
                    LumSlider { key: "fadedFilm"; label: qsTr("Faded Film"); from: 0; to: 100 }
                    LumSlider { key: "creativeSharpen"; label: qsTr("Sharpen"); from: 0; to: 100 }
                    LumSlider { key: "creativeVibrance"; label: qsTr("Vibrance"); from: -100; to: 100 }
                    LumSlider { key: "creativeSaturation"; label: qsTr("Saturation"); from: 0; to: 200; fallback: 100; colors: ["#8a8a8a", "#e04f4f"] }
                    Row {
                        x: 12
                        spacing: 18
                        topPadding: 6
                        ColorWheel { label: qsTr("Shadow Tint"); keyX: "shadowTintX"; keyY: "shadowTintY"; diameter: 104 }
                        ColorWheel { label: qsTr("Highlight Tint"); keyX: "highlightTintX"; keyY: "highlightTintY"; diameter: 104 }
                    }
                    LumSlider { key: "tintBalance"; label: qsTr("Tint Balance"); from: -100; to: 100 }
                }

                // ---- Curves ----
                Section {
                    key: "curves"
                    title: qsTr("Curves")
                    resetKeys: ["curveMaster", "curveRed", "curveGreen", "curveBlue"].concat(panel.hueCurveKeys)
                    Sub { text: qsTr("RGB Curves") }
                    Row {
                        x: 12
                        spacing: 8
                        Repeater {
                            model: [{ key: "curveMaster", color: "#f0f0f0", tip: qsTr("Luma (all channels)") },
                                    { key: "curveRed", color: "#e5534b", tip: qsTr("Red") },
                                    { key: "curveGreen", color: "#57c46a", tip: qsTr("Green") },
                                    { key: "curveBlue", color: "#4a8ff0", tip: qsTr("Blue") }]
                            Rectangle {
                                required property var modelData
                                width: 16
                                height: 16
                                radius: 8
                                color: modelData.color
                                border.width: rgbCurve.channel === modelData.key ? 2 : 0
                                border.color: Style.accent
                                opacity: rgbCurve.channel === modelData.key ? 1 : 0.55
                                PTip { text: modelData.tip; visible: dotMouse.containsMouse }
                                MouseArea { id: dotMouse; anchors.fill: parent; hoverEnabled: true; onClicked: rgbCurve.channel = modelData.key }
                            }
                        }
                    }
                    CurveEditor {
                        id: rgbCurve
                        x: 12
                        width: Math.min(parent.width - 24, 280)
                        height: width
                        property string channel: "curveMaster"
                        curveKey: channel
                        value: panel.text(channel, "0,0;1,1")
                        onEdited: (v) => panel.setText(channel, v)
                        lineColor: channel === "curveRed" ? "#e5534b" : channel === "curveGreen" ? "#57c46a" : channel === "curveBlue" ? "#4a8ff0" : "#f0f0f0"
                    }
                    Sub { text: qsTr("Hue Saturation Curves") }
                    HueCurve { key: "curveHueSat"; title: qsTr("Hue vs Saturation") }
                    HueCurve { key: "curveHueHue"; title: qsTr("Hue vs Hue") }
                    HueCurve { key: "curveHueLuma"; title: qsTr("Hue vs Luma") }
                    HueCurve { key: "curveLumaSat"; title: qsTr("Luma vs Saturation"); axis: "luma" }
                    HueCurve { key: "curveSatSat"; title: qsTr("Saturation vs Saturation"); axis: "saturation" }
                    Text {
                        x: 12
                        width: parent.width - 24
                        wrapMode: Text.WordWrap
                        text: qsTr("Click to add points, drag to shape, Ctrl-click a point to remove it, double-click to reset. An eyedropper adds three points at the color you click in the Program monitor.")
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                }

                // ---- Color Wheels ----
                Section {
                    key: "wheels"
                    title: qsTr("Color Wheels & Match")
                    resetKeys: ["liftX", "liftY", "liftL", "gammaX", "gammaY", "gammaL", "gainX", "gainY", "gainL", "wheelHdrRange"]
                    // Color Match: the Program Monitor's Comparison View holds
                    // the reference; Apply Match sets the wheels to it.
                    RowLayout {
                        x: 12
                        width: parent.width - 24
                        spacing: 8
                        PButton {
                            text: qsTr("Comparison View")
                            checkable: true
                            checked: Ui.comparisonView
                            onClicked: Ui.run("view.comparison")
                        }
                        PCheckBox {
                            objectName: "lumetriFaceDetection"
                            text: qsTr("Face Detection")
                            checked: prefs.lumetriFaceDetection !== false
                            onToggled: prefs.set("lumetriFaceDetection", checked)
                        }
                        Item { Layout.fillWidth: true }
                        PButton {
                            objectName: "lumetriApplyMatch"
                            text: qsTr("Apply Match")
                            enabled: panel.targetId > 0 && Ui.referenceFrame !== ""
                            onClicked: panel.applyMatch()
                        }
                    }
                    Flow {
                        x: 12
                        width: parent.width - 24
                        spacing: 14
                        topPadding: 6
                        ColorWheel { label: qsTr("Shadows"); keyX: "liftX"; keyY: "liftY"; keyL: "liftL" }
                        ColorWheel { label: qsTr("Midtones"); keyX: "gammaX"; keyY: "gammaY"; keyL: "gammaL" }
                        ColorWheel { label: qsTr("Highlights"); keyX: "gainX"; keyY: "gainY"; keyL: "gainL" }
                    }
                    // The level the wheels span, for HDR material: above 100 the
                    // highlights wheel reaches past SDR white.
                    LumSlider { objectName: "lumetriHdrRange"; key: "wheelHdrRange"; label: qsTr("HDR Range"); from: 100; to: 1000; decimals: 0; fallback: 100 }
                }

                // ---- HSL Secondary ----
                Section {
                    key: "hsl"
                    title: qsTr("HSL Secondary")
                    resetKeys: ["hslOn", "hslHue", "hslRange", "hslSoftness", "hslSatMin", "hslLumMin", "hslLumMax", "hslHueShift", "hslSaturation", "hslLuminance",
                                "hslInvert", "hslPreview", "hslWheels", "hslMidX", "hslMidY", "hslLowX", "hslLowY", "hslHighX", "hslHighY",
                                "hslTemperature", "hslTint", "hslContrast", "hslDenoise", "hslBlur"]
                    PCheckBox {
                        x: 12
                        text: qsTr("Key on a color range")
                        checked: panel.value("hslOn", 0) >= 0.5
                        onToggled: panel.set("hslOn", checked ? 1 : 0)
                    }
                    Row {
                        x: 12
                        spacing: 4
                        Text {
                            width: 96
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Set color")
                            color: Style.textDim
                            font.pixelSize: Style.body
                        }
                        IconButton {
                            icon: "eyedropper"
                            checked: panel.dropperOn("hsl:set")
                            tip: qsTr("Key on the color you click in the Program monitor")
                            onClicked: panel.toggleDropper("hsl:set")
                        }
                        IconButton {
                            icon: "eyedropper"
                            text: "+"
                            checked: panel.dropperOn("hsl:add")
                            tip: qsTr("Add the color you click to the key")
                            onClicked: panel.toggleDropper("hsl:add")
                        }
                        IconButton {
                            icon: "eyedropper"
                            text: "−"
                            checked: panel.dropperOn("hsl:remove")
                            tip: qsTr("Take the color you click out of the key")
                            onClicked: panel.toggleDropper("hsl:remove")
                        }
                    }
                    // The selected hue band over a hue strip.
                    Item {
                        x: 12
                        clip: true
                        width: parent.width - 24
                        height: 16
                        Rectangle {
                            anchors.fill: parent
                            radius: 2
                            gradient: Gradient {
                                orientation: Gradient.Horizontal
                                GradientStop { position: 0.0; color: "#ff0000" }
                                GradientStop { position: 0.17; color: "#ffff00" }
                                GradientStop { position: 0.33; color: "#00ff00" }
                                GradientStop { position: 0.5; color: "#00ffff" }
                                GradientStop { position: 0.67; color: "#0000ff" }
                                GradientStop { position: 0.83; color: "#ff00ff" }
                                GradientStop { position: 1.0; color: "#ff0000" }
                            }
                        }
                        Repeater {
                            // The band can wrap past red, so draw it at -360, 0 and +360.
                            model: [-360, 0, 360]
                            Rectangle {
                                required property real modelData
                                readonly property real center: panel.value("hslHue", 0) + modelData
                                readonly property real range: panel.value("hslRange", 40)
                                x: (center - range / 2) / 360 * parent.width
                                width: range / 360 * parent.width
                                height: parent.height
                                color: "transparent"
                                border.color: "white"
                                border.width: 2
                                visible: panel.value("hslOn", 0) >= 0.5
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            enabled: panel.value("hslOn", 0) >= 0.5
                            onPressed: (e) => panel.set("hslHue", Math.round(Math.max(0, Math.min(1, e.x / width)) * 360))
                            onPositionChanged: (e) => { if (pressed) panel.set("hslHue", Math.round(Math.max(0, Math.min(1, e.x / width)) * 360)) }
                        }
                    }
                    LumSlider { key: "hslHue"; label: qsTr("Hue"); from: 0; to: 360; decimals: 0 }
                    LumSlider { key: "hslRange"; label: qsTr("Hue Range"); from: 1; to: 180; fallback: 40; decimals: 0 }
                    LumSlider { key: "hslSatMin"; label: qsTr("Min Saturation"); from: 0; to: 100; fallback: 10 }
                    LumSlider { key: "hslLumMin"; label: qsTr("Min Lightness"); from: 0; to: 100 }
                    LumSlider { key: "hslLumMax"; label: qsTr("Max Lightness"); from: 0; to: 100; fallback: 100 }
                    LumSlider { key: "hslSoftness"; label: qsTr("Softness"); from: 0; to: 100; fallback: 30 }
                    // Show the key in the Program monitor, and turn it inside out.
                    RowLayout {
                        x: 12
                        width: parent.width - 24
                        spacing: 8
                        PComboBox {
                            objectName: "hslPreview"
                            Layout.preferredWidth: 130
                            boxed: true
                            model: [qsTr("Preview Off"), qsTr("Color/Gray"), qsTr("Color/Black"), qsTr("White/Black")]
                            currentIndex: Math.round(panel.value("hslPreview", 0))
                            onActivated: (index) => panel.set("hslPreview", index)
                        }
                        PCheckBox {
                            objectName: "hslInvert"
                            text: qsTr("Invert Mask")
                            checked: panel.value("hslInvert", 0) >= 0.5
                            onToggled: panel.set("hslInvert", checked ? 1 : 0)
                        }
                    }
                    Sub { text: qsTr("Refine") }
                    LumSlider { objectName: "hslDenoise"; key: "hslDenoise"; label: qsTr("Denoise"); from: 0; to: 100 }
                    LumSlider { objectName: "hslBlur"; key: "hslBlur"; label: qsTr("Blur"); from: 0; to: 100 }
                    Sub { text: qsTr("Correction") }
                    RowLayout {
                        x: 12
                        width: parent.width - 24
                        spacing: 8
                        Text { text: qsTr("Wheels"); color: Style.textDim; font.pixelSize: Style.body }
                        PComboBox {
                            objectName: "hslWheels"
                            Layout.preferredWidth: 130
                            boxed: true
                            model: [qsTr("Single"), qsTr("Three-Way")]
                            currentIndex: Math.round(panel.value("hslWheels", 0))
                            onActivated: (index) => panel.set("hslWheels", index)
                        }
                    }
                    Flow {
                        id: hslWheelRow
                        x: 12
                        width: parent.width - 24
                        spacing: 14
                        topPadding: 4
                        readonly property bool threeWay: panel.value("hslWheels", 0) >= 0.5
                        ColorWheel { visible: hslWheelRow.threeWay; label: qsTr("Shadows"); keyX: "hslLowX"; keyY: "hslLowY"; keyL: ""; diameter: 96 }
                        ColorWheel { label: hslWheelRow.threeWay ? qsTr("Midtones") : qsTr("Correction"); keyX: "hslMidX"; keyY: "hslMidY"; keyL: ""; diameter: 96 }
                        ColorWheel { visible: hslWheelRow.threeWay; label: qsTr("Highlights"); keyX: "hslHighX"; keyY: "hslHighY"; keyL: ""; diameter: 96 }
                    }
                    LumSlider { key: "hslTemperature"; label: qsTr("Temperature"); from: -100; to: 100; colors: ["#4a8ff0", "#f0b040"] }
                    LumSlider { key: "hslTint"; label: qsTr("Tint"); from: -100; to: 100; colors: ["#57c46a", "#d060d0"] }
                    LumSlider { key: "hslContrast"; label: qsTr("Contrast"); from: -100; to: 100 }
                    LumSlider { key: "hslHueShift"; label: qsTr("Hue Shift"); from: -180; to: 180 }
                    LumSlider { key: "hslSaturation"; label: qsTr("Saturation"); from: 0; to: 200; fallback: 100 }
                    LumSlider { key: "hslLuminance"; label: qsTr("Lightness"); from: -100; to: 100 }
                }

                // ---- Vignette ----
                Section {
                    key: "vignette"
                    title: qsTr("Vignette")
                    resetKeys: ["vignetteAmount", "vignetteMidpoint", "vignetteRoundness", "vignetteFeather"]
                    LumSlider { key: "vignetteAmount"; label: qsTr("Amount"); from: -3; to: 3; decimals: 2; colors: ["#101010", "#8a8a8a", "#f0f0f0"] }
                    LumSlider { key: "vignetteMidpoint"; label: qsTr("Midpoint"); from: 0; to: 100; fallback: 50 }
                    LumSlider { key: "vignetteRoundness"; label: qsTr("Roundness"); from: -100; to: 100; fallback: 0 }
                    LumSlider { key: "vignetteFeather"; label: qsTr("Feather"); from: 0; to: 100; fallback: 50 }
                }
            }
        }
    }

    // ---- Pieces ------------------------------------------------------------------

    // A collapsible Lumetri section with its own reset.
    component Section: Column {
        id: section
        property string key
        property string title
        property var resetKeys: []
        // The parameter that turns the whole section on or off.
        readonly property string switchKey: ({ basic: "basicOn", creative: "creativeOn", curves: "curvesOn", wheels: "wheelsOn",
                                           hsl: "hslOn", vignette: "vignetteOn" })[section.key] || ""
        readonly property bool sectionOn: section.switchKey === "" || panel.value(section.switchKey, section.key === "hsl" ? 0 : 1) >= 0.5
        default property alias content: inner.data
        width: parent ? parent.width : 0
        Rectangle {
            width: parent.width
            height: 28
            color: sectionMouse.containsMouse ? Style.hover : Style.panelAlt
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
            Icon {
                x: 8
                anchors.verticalCenter: parent.verticalCenter
                name: panel.collapsed[section.key] ? "chevronRight" : "chevronDown"
                size: 9
                color: Style.textDim
            }
            Text {
                x: 24
                anchors.verticalCenter: parent.verticalCenter
                text: section.title
                color: section.sectionOn ? Style.text : Style.textFaint
                font.pixelSize: Style.body
                font.weight: Font.DemiBold
            }
            MouseArea {
                id: sectionMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: {
                    const next = Object.assign({}, panel.collapsed)
                    next[section.key] = !next[section.key]
                    panel.collapsed = next
                }
            }
            PCheckBox {
                objectName: "lumetriSectionOn_" + section.key
                visible: section.switchKey !== ""
                anchors { right: parent.right; rightMargin: 30; verticalCenter: parent.verticalCenter }
                checked: section.sectionOn
                onToggled: panel.set(section.switchKey, checked ? 1 : 0)
                PTip { text: qsTr("Turn %1 on or off").arg(section.title); visible: parent.hovered }
            }
            IconButton {
                anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                icon: "undo"
                iconSize: 11
                tip: qsTr("Reset %1").arg(section.title)
                enabled: panel.effect !== null
                onClicked: panel.resetKeys(section.resetKeys)
            }
        }
        Column {
            id: inner
            visible: !panel.collapsed[section.key]
            width: parent.width
            spacing: 2
            topPadding: 6
            bottomPadding: 10
        }
    }

    // One Hue Saturation Curve: its name, an eyedropper, a reset, the curve.
    component HueCurve: Column {
        id: hueCurve
        property string key
        property string title
        property string axis: "hue" // what the eyedropper reads
        readonly property string purpose: "curve:" + key
        width: parent ? parent.width : 0
        spacing: 2
        topPadding: 4
        Item {
            x: 12
            width: Math.min(parent.width - 24, 280)
            height: 22
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: hueCurve.title
                color: panel.text(hueCurve.key, "") !== "" ? Style.text : Style.textDim
                font.pixelSize: Style.small
            }
            Row {
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                IconButton {
                    icon: "eyedropper"
                    iconSize: 13
                    checked: panel.dropperOn(hueCurve.purpose)
                    tip: qsTr("Pick a color in the Program monitor to put points on %1").arg(hueCurve.title)
                    onClicked: panel.toggleDropper(hueCurve.purpose)
                }
                IconButton {
                    icon: "undo"
                    iconSize: 11
                    enabled: panel.text(hueCurve.key, "") !== ""
                    tip: qsTr("Reset %1").arg(hueCurve.title)
                    onClicked: panel.setText(hueCurve.key, "")
                }
            }
        }
        CurveEditor {
            id: hueEditor
            x: 12
            width: Math.min(parent.width - 24, 280)
            height: width * 0.5
            curveKey: hueCurve.key
            value: panel.text(hueCurve.key, "")
            onEdited: (v) => panel.setText(hueCurve.key, v)
            periodic: hueCurve.axis === "hue"
            flat: hueCurve.axis !== "hue"
            strip: hueCurve.axis
            lineColor: "#f0f0f0"
        }
        Connections {
            target: ScopeSource
            function onPicked(purpose, color) {
                if (purpose !== hueCurve.purpose)
                    return
                const x = panel.axisValue(color, hueCurve.axis)
                if (x < 0)
                    Ui.toast(qsTr("That's a gray: there's no hue to put a point on."))
                else
                    hueEditor.addAround(x)
            }
        }
    }

    component Sub: Text {
        x: 12
        topPadding: 6
        bottomPadding: 2
        color: Style.textDim
        font.pixelSize: Style.small
        font.weight: Font.DemiBold
    }

    // Label, slider, value. Double-click the label or track to reset.
    component LumSlider: Item {
        id: row
        property string key
        property string label
        property real from: -100
        property real to: 100
        property real fallback: 0
        property int decimals: 1
        property var colors: []
        readonly property real current: panel.value(key, fallback)
        width: parent ? parent.width : 0
        height: 24
        Text {
            id: rowLabel
            x: 12
            width: 96
            anchors.verticalCenter: parent.verticalCenter
            text: row.label
            color: Math.abs(row.current - row.fallback) > 1e-6 ? Style.text : Style.textDim
            font.pixelSize: Style.body
            elide: Text.ElideRight
            MouseArea { anchors.fill: parent; onDoubleClicked: panel.reset(row.key, row.fallback) }
        }
        Slider {
            id: track
            anchors { left: rowLabel.right; leftMargin: 6; right: number.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
            from: row.from
            to: row.to
            value: row.current
            focusPolicy: Qt.NoFocus
            onMoved: panel.set(row.key, Math.round(value * Math.pow(10, row.decimals)) / Math.pow(10, row.decimals))
            background: Rectangle {
                x: track.leftPadding
                y: track.topPadding + track.availableHeight / 2 - height / 2
                width: track.availableWidth
                height: row.colors.length > 0 ? 4 : 2
                radius: 2
                color: "#3a3a3a"
                gradient: row.colors.length > 0 ? trackGradient : null
                Gradient {
                    id: trackGradient
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: row.colors[0] || "#3a3a3a" }
                    GradientStop { position: 0.5; color: row.colors.length > 2 ? row.colors[1] : (row.colors[0] || "#3a3a3a") }
                    GradientStop { position: 1; color: row.colors[row.colors.length - 1] || "#3a3a3a" }
                }
                // The default value, as a tick.
                Rectangle {
                    x: (row.fallback - row.from) / (row.to - row.from) * parent.width - 0.5
                    y: -3
                    width: 1
                    height: parent.height + 6
                    color: Style.textFaint
                }
            }
            handle: Rectangle {
                x: track.leftPadding + track.visualPosition * (track.availableWidth - width)
                y: track.topPadding + track.availableHeight / 2 - height / 2
                width: 10
                height: 10
                radius: 5
                color: track.pressed ? "white" : "#d8d8d8"
                border.color: "#202020"
            }
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.NoButton
                onDoubleClicked: panel.reset(row.key, row.fallback)
            }
            TapHandler { onDoubleTapped: panel.reset(row.key, row.fallback) }
        }
        HotNumber {
            id: number
            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
            width: 44
            value: row.current
            from: row.from
            to: row.to
            decimals: row.decimals
            step: (row.to - row.from) / 400
            onEdited: (v) => panel.set(row.key, v)
        }
    }

    // A color wheel: drag the puck to push the color, double-click to
    // center it. With `keyL`, a level slider beside it.
    component ColorWheel: Column {
        id: wheel
        property string label
        property string keyX
        property string keyY
        property string keyL
        property real diameter: 116
        readonly property real vx: panel.value(keyX, 0)
        readonly property real vy: panel.value(keyY, 0)
        spacing: 4
        Text {
            text: wheel.label
            color: Style.textDim
            font.pixelSize: Style.small
            anchors.horizontalCenter: parent.horizontalCenter
        }
        Row {
            spacing: 6
            Slider {
                id: level
                visible: wheel.keyL !== ""
                orientation: Qt.Vertical
                height: wheel.diameter
                width: 14
                from: -100
                to: 100
                value: wheel.keyL ? panel.value(wheel.keyL, 0) : 0
                focusPolicy: Qt.NoFocus
                onMoved: panel.set(wheel.keyL, Math.round(value))
                background: Rectangle {
                    x: level.leftPadding + level.availableWidth / 2 - width / 2
                    y: level.topPadding
                    width: 3
                    height: level.availableHeight
                    radius: 1.5
                    gradient: Gradient {
                        GradientStop { position: 0; color: "#f0f0f0" }
                        GradientStop { position: 1; color: "#101010" }
                    }
                }
                handle: Rectangle {
                    x: level.leftPadding + level.availableWidth / 2 - width / 2
                    y: level.topPadding + level.visualPosition * (level.availableHeight - height)
                    width: 12
                    height: 6
                    radius: 2
                    color: level.pressed ? "white" : "#d8d8d8"
                    border.color: "#202020"
                }
                TapHandler { onDoubleTapped: panel.reset(wheel.keyL, 0) }
            }
            Item {
                width: wheel.diameter
                height: wheel.diameter
                Shape {
                    anchors.fill: parent
                    layer.enabled: true
                    layer.samples: 4
                    ShapePath {
                        strokeColor: "#151515"
                        strokeWidth: 1
                        fillGradient: ConicalGradient {
                            centerX: wheel.diameter / 2
                            centerY: wheel.diameter / 2
                            angle: 0
                            // Hue at each angle matches lumetri::wheelColor().
                            GradientStop { position: 0.000; color: Qt.hsva(0.95, 0.75, 0.9, 1) }
                            GradientStop { position: 0.167; color: Qt.hsva(0.117, 0.75, 0.9, 1) }
                            GradientStop { position: 0.333; color: Qt.hsva(0.283, 0.75, 0.9, 1) }
                            GradientStop { position: 0.500; color: Qt.hsva(0.45, 0.75, 0.9, 1) }
                            GradientStop { position: 0.667; color: Qt.hsva(0.617, 0.75, 0.9, 1) }
                            GradientStop { position: 0.833; color: Qt.hsva(0.783, 0.75, 0.9, 1) }
                            GradientStop { position: 1.000; color: Qt.hsva(0.95, 0.75, 0.9, 1) }
                        }
                        PathAngleArc {
                            centerX: wheel.diameter / 2
                            centerY: wheel.diameter / 2
                            radiusX: wheel.diameter / 2 - 1
                            radiusY: wheel.diameter / 2 - 1
                            startAngle: 0
                            sweepAngle: 360
                        }
                    }
                    ShapePath {
                        strokeWidth: -1
                        fillGradient: RadialGradient {
                            centerX: wheel.diameter / 2
                            centerY: wheel.diameter / 2
                            centerRadius: wheel.diameter / 2
                            focalX: centerX
                            focalY: centerY
                            GradientStop { position: 0.0; color: "#ff7a7a7a" }
                            GradientStop { position: 1.0; color: "#007a7a7a" }
                        }
                        PathAngleArc {
                            centerX: wheel.diameter / 2
                            centerY: wheel.diameter / 2
                            radiusX: wheel.diameter / 2 - 1
                            radiusY: wheel.diameter / 2 - 1
                            startAngle: 0
                            sweepAngle: 360
                        }
                    }
                }
                // Crosshair at the center.
                Rectangle { anchors.centerIn: parent; width: 9; height: 1; color: "#40000000" }
                Rectangle { anchors.centerIn: parent; width: 1; height: 9; color: "#40000000" }
                Rectangle {
                    id: puck
                    width: 10
                    height: 10
                    radius: 5
                    x: wheel.diameter / 2 + wheel.vx * (wheel.diameter / 2 - 6) - width / 2
                    y: wheel.diameter / 2 - wheel.vy * (wheel.diameter / 2 - 6) - height / 2
                    color: "transparent"
                    border.color: "white"
                    border.width: 2
                    Rectangle { anchors.fill: parent; anchors.margins: -1; radius: width / 2; color: "transparent"; border.color: "#80000000" }
                }
                MouseArea {
                    anchors.fill: parent
                    preventStealing: true
                    cursorShape: Qt.CrossCursor
                    // Shift moves the puck ten times finer. Away from 100%
                    // sensitivity (Color Control Options) the puck moves by
                    // drag, scaled, instead of jumping to the pointer.
                    readonly property real sensitivity: Number(prefs.colorWheelSensitivity) || 1
                    property real startX
                    property real startY
                    property real originX
                    property real originY
                    function place(e) {
                        const r = wheel.diameter / 2 - 6
                        let x, y
                        if (e.modifiers & Qt.ShiftModifier) {
                            x = originX + (e.x - startX) / r / 10
                            y = originY - (e.y - startY) / r / 10
                        } else if (Math.abs(sensitivity - 1) > 0.01) {
                            x = originX + (e.x - startX) / r * sensitivity
                            y = originY - (e.y - startY) / r * sensitivity
                        } else {
                            x = (e.x - wheel.diameter / 2) / r
                            y = -(e.y - wheel.diameter / 2) / r
                        }
                        const length = Math.hypot(x, y)
                        if (length > 1) {
                            x /= length
                            y /= length
                        }
                        panel.setPair(wheel.keyX, Math.round(x * 1000) / 1000, wheel.keyY, Math.round(y * 1000) / 1000)
                    }
                    onPressed: (e) => {
                        startX = e.x
                        startY = e.y
                        originX = wheel.vx
                        originY = wheel.vy
                        if (!(e.modifiers & Qt.ShiftModifier) && Math.abs(sensitivity - 1) <= 0.01)
                            place(e)
                    }
                    onPositionChanged: (e) => { if (pressed) place(e) }
                    onDoubleClicked: { if (prefs.colorDoubleClickReset) panel.setPair(wheel.keyX, 0, wheel.keyY, 0) }
                }
            }
        }
        // Color Control Options > numeric values under the wheels.
        Text {
            visible: prefs.colorWheelNumbers === true
            anchors.horizontalCenter: parent.horizontalCenter
            text: "x " + wheel.vx.toFixed(2) + "   y " + wheel.vy.toFixed(2) + (wheel.keyL ? "   L " + Math.round(panel.value(wheel.keyL, 0)) : "")
            color: Style.textDim
            font.pixelSize: Style.small
            font.features: { "tnum": 1 }
        }
    }
}
