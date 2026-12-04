import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Essential Sound panel. Tag the selected audio clips as
// Dialogue, Music, SFX or Ambience, then shape them with plain controls:
// each control adds or tunes a real effect on the clips (DeNoise, Highpass,
// DeHummer, DeEsser, DeReverb, Dynamics, EQ, Studio Reverb, Stereo
// Expander), so everything stays visible and keyframable in Effect Controls.
Item {
    id: panel
    readonly property var ids: { const s = timeline.selection; return s.filter(id => !timeline.clipIsVideo(id)) }
    property var first: ({})
    readonly property string type: first.soundType || ""
    property real measured: -70

    // A hidden panel only notes that it's behind; it catches up when shown,
    // so edits elsewhere (a drag in the monitor) don't rebuild it each step.
    property bool stale: false
    function refresh() {
        if (!visible) {
            stale = true
            return
        }
        stale = false
        first = ids.length ? timeline.clip(ids[0], program.position) : ({})
    }
    onIdsChanged: { refresh(); measureTimer.restart() }
    // Measuring mixes the whole clip: only for the panel on screen, and off
    // the GUI thread, so selecting a long clip doesn't freeze the timeline.
    onVisibleChanged: if (visible) { if (stale) refresh(); measureTimer.restart() }
    Connections {
        target: timeline
        function onChanged() { panel.refresh() }
        function onLoudnessMeasured(id, lufs) { if (panel.ids.length && id === panel.ids[0]) panel.measured = lufs }
    }
    Timer {
        id: measureTimer
        interval: 350
        onTriggered: {
            if (!panel.ids.length)
                panel.measured = -70
            else if (panel.visible)
                timeline.measureLoudnessLater(panel.ids[0])
        }
    }

    // ---- Effects behind the controls ----------------------------------------------
    function fxIndex(clip, type) { return clip && clip.effects ? clip.effects.findIndex(e => e.type === type) : -1 }
    function fxOf(type) { const i = fxIndex(first, type); return i >= 0 ? first.effects[i] : null }
    function has(type) { return fxOf(type) !== null }
    function value(type, key, fallback) {
        const fx = fxOf(type)
        const p = fx ? fx.params.find(p => p.key === key) : null
        return p ? p.value : fallback
    }
    function ensure(type) {
        for (const id of ids)
            if (fxIndex(timeline.clip(id), type) < 0)
                timeline.addEffect([id], type)
    }
    function remove(type) {
        for (const id of ids) {
            const i = fxIndex(timeline.clip(id), type)
            if (i >= 0)
                timeline.removeEffect(id, i)
        }
    }
    function set(type, values) {
        ensure(type)
        for (const id of ids) {
            const clip = timeline.clip(id)
            const i = fxIndex(clip, type)
            if (i < 0)
                continue
            for (const key in values)
                timeline.setParam(id, i, key, values[key], clip.start)
        }
    }
    function toggle(type, on, values) { if (on) set(type, values); else remove(type) }
    function setType(kind) { timeline.setClipValue(ids, "soundType", kind) }
    readonly property var targets: ({ dialogue: -23, music: -25, sfx: -23, ambience: -28 })
    property var duckAgainst: ["dialogue"]

    // ---- Presets ---------------------------------------------------------------------
    // A preset is the panel's effects and their settings for one audio type:
    // {name, type, fx: {effectType: {param: value}}}. Applying one replaces
    // the panel's effects on the clips with its own.
    readonly property var managed: ["denoise", "highpass", "dehummer", "deesser", "dereverb", "compressor", "eq", "reverb", "stereo"]
    readonly property var builtInPresets: [
        { name: qsTr("Balanced Male Voice"), type: "dialogue", fx: { highpass: { cutoff: 80 }, compressor: { threshold: -22, ratio: 3, makeup: 4 },
              eq: { low: 1, lowFrequency: 150, mid: 3.5, midFrequency: 2600, midQ: 1.2, high: 1, highFrequency: 8000 } } },
        { name: qsTr("Balanced Female Voice"), type: "dialogue", fx: { highpass: { cutoff: 120 }, compressor: { threshold: -22, ratio: 3, makeup: 4 },
              eq: { low: -1, lowFrequency: 180, mid: 3.5, midFrequency: 3200, midQ: 1.2, high: 1.5, highFrequency: 9000 } } },
        { name: qsTr("Clean Up Noisy Dialogue"), type: "dialogue", fx: { denoise: { amount: 60 }, highpass: { cutoff: 100 }, dehummer: { frequency: 1 } } },
        { name: qsTr("From Telephone"), type: "dialogue", fx: { eq: { low: -24, lowFrequency: 400, mid: 6, midFrequency: 1500, midQ: 0.7, high: -24, highFrequency: 3400 } } },
        { name: qsTr("From Inside"), type: "dialogue", fx: { reverb: { mix: 20, roomSize: 25, damping: 60 } } },
        { name: qsTr("Podcast Voice"), type: "dialogue", fx: { highpass: { cutoff: 90 }, deesser: { threshold: -30, reduction: 5 },
              compressor: { threshold: -24, ratio: 3.5, makeup: 5 },
              eq: { low: -4, lowFrequency: 150, mid: 3, midFrequency: 2500, midQ: 0.8, high: 2, highFrequency: 9000 } } },
        { name: qsTr("From Radio"), type: "dialogue", fx: { highpass: { cutoff: 250 }, compressor: { threshold: -20, ratio: 4, makeup: 4 },
              eq: { low: -10, lowFrequency: 250, mid: 4, midFrequency: 2000, midQ: 0.9, high: -6, highFrequency: 6000 } } },
        // Muffled highs, a heavier low end and a dark, close wash: heard
        // through water.
        { name: qsTr("Underwater"), type: "dialogue", fx: { eq: { low: 4, lowFrequency: 200, mid: 2, midFrequency: 350, midQ: 0.7, high: -24, highFrequency: 700 },
              reverb: { mix: 35, roomSize: 55, damping: 95 } } },
        { name: qsTr("Background Music"), type: "music", fx: { eq: { low: 0, lowFrequency: 150, mid: -3, midFrequency: 2500, midQ: 0.8, high: 0, highFrequency: 8000 } } },
        { name: qsTr("Wide Ambience"), type: "ambience", fx: { stereo: { width: 160 } } },
        { name: qsTr("Large Room"), type: "ambience", fx: { reverb: { mix: 30, roomSize: 90, damping: 30 }, stereo: { width: 140 } } },
        { name: qsTr("Outdoor Effect"), type: "sfx", fx: { reverb: { mix: 15, roomSize: 40, damping: 85 } } },
        { name: qsTr("Underwater"), type: "sfx", fx: { eq: { low: 4, lowFrequency: 200, mid: 2, midFrequency: 350, midQ: 0.7, high: -24, highFrequency: 700 },
              reverb: { mix: 40, roomSize: 60, damping: 95 } } },
        { name: qsTr("Underwater"), type: "ambience", fx: { eq: { low: 3, lowFrequency: 200, mid: 0, midFrequency: 350, midQ: 0.7, high: -24, highFrequency: 700 },
              reverb: { mix: 45, roomSize: 70, damping: 95 }, stereo: { width: 120 } } },
        { name: qsTr("Large Room"), type: "dialogue", fx: { reverb: { mix: 25, roomSize: 90, damping: 30 } } }
    ]
    readonly property var userPresets: { try { return JSON.parse(prefs.soundPresets) } catch (e) { return [] } }
    readonly property var presets: builtInPresets.concat(userPresets).filter(p => p.type === type)
    function applyPreset(preset) {
        for (const fxType of managed)
            if (!(fxType in preset.fx))
                remove(fxType)
        for (const fxType in preset.fx)
            set(fxType, preset.fx[fxType])
    }
    function capturePreset(name) {
        const fx = {}
        for (const fxType of managed) {
            const effect = fxOf(fxType)
            if (!effect)
                continue
            const values = {}
            for (const p of effect.params)
                values[p.key] = p.value
            fx[fxType] = values
        }
        const list = userPresets.filter(p => !(p.name === name && p.type === type))
        list.push({ name: name, type: type, fx: fx })
        prefs.set("soundPresets", JSON.stringify(list))
    }
    // Clarity's EQ: the picked preset with its gains scaled by an amount
    // (0-10, 5 as the preset has them).
    property int eqPreset: 0
    property real eqAmount: 5
    function eqValues(index, amount) {
        const v = Object.assign({}, eqPresets[index].v)
        for (const key of ["low", "mid", "high"])
            v[key] = Math.round(v[key] * amount / 5 * 10) / 10
        return v
    }
    // Enhance Speech: noise, room and rumble out, voice evened and brought
    // forward, all from one Mix Amount (0-10).
    property real enhanceMix: 7
    readonly property bool enhanced: has("denoise") && has("dereverb") && has("highpass") && has("compressor") && has("eq")
    function enhance(mix) {
        const m = Math.max(0, Math.min(10, mix)) / 10
        set("denoise", { amount: Math.round(20 + 60 * m) })
        set("dereverb", { amount: Math.round(15 + 55 * m) })
        set("highpass", { cutoff: Math.round(60 + 40 * m) })
        set("compressor", { threshold: Math.round(-14 - 12 * m), ratio: Math.round((2 + 2 * m) * 10) / 10, makeup: Math.round(2 + 4 * m) })
        set("eq", { low: -Math.round(2 * m * 10) / 10, lowFrequency: 150, mid: Math.round(3 * m * 10) / 10, midFrequency: 3000, midQ: 1,
                    high: Math.round(1.5 * m * 10) / 10, highFrequency: 8000 })
    }
    function unenhance() {
        for (const type of ["denoise", "dereverb", "highpass", "compressor", "eq"])
            remove(type)
    }
    // Duration: Remix (0) or Stretch (1) the one selected music clip to `frames`.
    function applyDuration(method, frames) {
        const clip = first
        if (!clip.clipId || frames <= 0 || frames === clip.length)
            return false
        if (method === 0)
            return timeline.remix(clip.clipId, frames)
        timeline.setClipValue([clip.clipId], "maintainPitch", true)
        return timeline.setSpeed([clip.clipId], clip.length * (clip.speed || 1) / frames, !!clip.reverse, false)
    }
    function deletePreset(name) {
        prefs.set("soundPresets", JSON.stringify(userPresets.filter(p => !(p.name === name && p.type === type))))
    }
    readonly property var eqPresets: [
        { name: qsTr("Subtle Voice Enhance"), v: { low: -2, lowFrequency: 120, mid: 2, midFrequency: 3000, midQ: 1, high: 1, highFrequency: 8000 } },
        { name: qsTr("Podcast Voice"), v: { low: -4, lowFrequency: 150, mid: 3, midFrequency: 2500, midQ: 0.8, high: 2, highFrequency: 9000 } },
        { name: qsTr("Warm Voice"), v: { low: 2, lowFrequency: 220, mid: -1, midFrequency: 1500, midQ: 1, high: -2, highFrequency: 7000 } },
        { name: qsTr("Telephone"), v: { low: -24, lowFrequency: 400, mid: 6, midFrequency: 1500, midQ: 0.7, high: -24, highFrequency: 3400 } },
        { name: qsTr("Radio"), v: { low: -10, lowFrequency: 250, mid: 4, midFrequency: 2000, midQ: 0.9, high: -6, highFrequency: 6000 } }
    ]
    readonly property var reverbPresets: [
        { name: qsTr("Small Room"), v: { roomSize: 25, damping: 60 } },
        { name: qsTr("Large Hall"), v: { roomSize: 90, damping: 30 } },
        { name: qsTr("Plate"), v: { roomSize: 60, damping: 10 } },
        { name: qsTr("Outside"), v: { roomSize: 40, damping: 85 } }
    ]

    // ---- Pieces --------------------------------------------------------------------
    component Section: Column {
        id: section
        property string title
        property bool open: true
        default property alias content: body.data
        width: parent ? parent.width : 0
        Rectangle {
            width: parent.width
            height: 26
            color: sectionMouse.containsMouse ? Style.hover : Style.panelAlt
            Icon { x: 8; anchors.verticalCenter: parent.verticalCenter; name: section.open ? "chevronDown" : "chevronRight"; size: 9; color: Style.textDim }
            Text { x: 24; anchors.verticalCenter: parent.verticalCenter; text: section.title; color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
            MouseArea { id: sectionMouse; anchors.fill: parent; hoverEnabled: true; onClicked: section.open = !section.open }
        }
        Column {
            id: body
            visible: section.open
            width: parent.width
            topPadding: 4
            bottomPadding: 8
            spacing: 2
        }
    }
    // A checkbox that turns an effect on, with a 0-10 amount beside it.
    component Amount: RowLayout {
        id: amount
        property string label
        property bool on: false
        property real value: 5
        signal toggled(bool on)
        signal moved(real value)
        x: 12
        width: parent ? parent.width - 24 : 0
        height: 26
        spacing: 8
        PCheckBox { text: amount.label; checked: amount.on; Layout.preferredWidth: 130; onToggled: amount.toggled(checked) }
        PSlider {
            Layout.fillWidth: true
            enabled: amount.on
            from: 0; to: 10
            value: amount.value
            onMoved: amount.moved(Math.round(value * 10) / 10)
        }
        Text {
            Layout.preferredWidth: 28
            text: amount.value.toFixed(1)
            color: amount.on ? Style.accent : Style.textFaint
            font.pixelSize: Style.small
            horizontalAlignment: Text.AlignRight
        }
    }

    // ---- Layout --------------------------------------------------------------------
    Text {
        anchors.centerIn: parent
        visible: panel.ids.length === 0
        width: parent.width - 40
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        text: qsTr("Select audio clips in the timeline to tag them as Dialogue, Music, SFX or Ambience.")
        color: Style.textFaint
        font.pixelSize: Style.body
    }

    Flickable {
        WheelScroller {}
        anchors.fill: parent
        visible: panel.ids.length > 0
        clip: true
        contentHeight: column.implicitHeight + 20
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: PScrollBar {}

        Column {
            id: column
            width: parent.width
            spacing: 0

            // Audio type: four big buttons until one is picked.
            Item {
                width: parent.width
                height: panel.type === "" ? 210 : 64
                Column {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 6
                    Text {
                        text: panel.type === "" ? qsTr("Audio Type") : qsTr("%n clip(s) · %1", "", panel.ids.length).arg(
                                  { dialogue: qsTr("Dialogue"), music: qsTr("Music"), sfx: qsTr("SFX"), ambience: qsTr("Ambience") }[panel.type])
                        color: Style.textDim
                        font.pixelSize: Style.small
                    }
                    Repeater {
                        model: panel.type === "" ? [{ id: "dialogue", name: qsTr("Dialogue") }, { id: "music", name: qsTr("Music") },
                                                    { id: "sfx", name: qsTr("SFX") }, { id: "ambience", name: qsTr("Ambience") }] : []
                        PButton {
                            required property var modelData
                            width: parent.width
                            text: modelData.name
                            onClicked: panel.setType(modelData.id)
                        }
                    }
                    RowLayout {
                        visible: panel.type !== ""
                        width: parent.width
                        spacing: 6
                        PButton { text: qsTr("Clear Audio Type"); compact: true; onClicked: panel.setType("") }
                        // Preset: apply one, or keep these settings as one.
                        PComboBox {
                            id: presetBox
                            objectName: "soundPreset"
                            Layout.fillWidth: true
                            Layout.preferredWidth: 80
                            Layout.minimumWidth: 60
                            boxed: true
                            displayText: qsTr("Preset")
                            model: panel.presets.map(p => p.name)
                            onActivated: (index) => panel.applyPreset(panel.presets[index])
                        }
                        IconButton {
                            objectName: "soundPresetSave"
                            icon: "save"
                            iconSize: 13
                            tip: qsTr("Save Preset")
                            onClicked: savePopup.open()
                            Popup {
                                id: savePopup
                                y: parent.height + 2
                                x: parent.width - width
                                width: 220
                                padding: 8
                                background: Rectangle { color: Style.panel; border.color: Style.border; radius: 4 }
                                onOpened: { presetName.text = ""; presetName.forceActiveFocus() }
                                PTextField {
                                    id: presetName
                                    objectName: "soundPresetName"
                                    width: parent.width
                                    placeholderText: qsTr("Preset name")
                                    onAccepted: { if (text.trim() !== "") panel.capturePreset(text.trim()); savePopup.close() }
                                }
                            }
                        }
                    }
                }
            }

            Section {
                visible: panel.type !== ""
                title: qsTr("Loudness")
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    spacing: 8
                    PButton { text: qsTr("Auto-Match"); onClicked: { timeline.matchLoudness(panel.ids, panel.targets[panel.type]); measureTimer.restart() } }
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Target %1 LUFS · now %2 LUFS").arg(panel.targets[panel.type] || -23)
                              .arg(panel.measured <= -69 ? "-∞" : (panel.measured + panel.value("volume", "level", 0)).toFixed(1))
                        color: Style.textDim
                        font.pixelSize: Style.small
                        elide: Text.ElideRight
                    }
                }
            }

            // Enhance Speech (Premiere 24's one button): clean, dry, even
            // speech from the repair effects together, scaled by Mix Amount.
            Section {
                visible: panel.type === "dialogue"
                title: qsTr("Enhance Speech")
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 28
                    spacing: 8
                    PButton {
                        objectName: "enhanceSpeech"
                        text: panel.enhanced ? qsTr("Enhanced") : qsTr("Enhance")
                        primary: panel.enhanced
                        compact: true
                        onClicked: panel.enhanced ? panel.unenhance() : panel.enhance(panel.enhanceMix)
                    }
                    Text { text: qsTr("Mix Amount"); color: Style.text; font.pixelSize: Style.body }
                    PSlider {
                        objectName: "enhanceMix"
                        Layout.fillWidth: true
                        from: 0; to: 10
                        value: panel.enhanceMix
                        onMoved: { panel.enhanceMix = Math.round(value * 10) / 10; if (panel.enhanced) panel.enhance(panel.enhanceMix) }
                    }
                    Text { Layout.preferredWidth: 28; text: panel.enhanceMix.toFixed(1); color: Style.accent; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
                }
            }

            Section {
                visible: panel.type === "dialogue"
                title: qsTr("Repair")
                Amount { label: qsTr("Reduce Noise"); on: panel.has("denoise"); value: panel.value("denoise", "amount", 40) / 10
                         onToggled: (on) => panel.toggle("denoise", on, { amount: 40 }); onMoved: (v) => panel.set("denoise", { amount: v * 10 }) }
                Amount { label: qsTr("Reduce Rumble"); on: panel.has("highpass"); value: (panel.value("highpass", "cutoff", 100) - 40) / 12
                         onToggled: (on) => panel.toggle("highpass", on, { cutoff: 100 }); onMoved: (v) => panel.set("highpass", { cutoff: 40 + v * 12 }) }
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 26
                    PCheckBox {
                        text: qsTr("DeHum")
                        Layout.preferredWidth: 130
                        checked: panel.has("dehummer")
                        onToggled: panel.toggle("dehummer", checked, { frequency: 1 })
                    }
                    PComboBox {
                        enabled: panel.has("dehummer")
                        Layout.fillWidth: true
                        boxed: true
                        model: [qsTr("50 Hz"), qsTr("60 Hz")]
                        currentIndex: panel.value("dehummer", "frequency", 1)
                        onActivated: (index) => panel.set("dehummer", { frequency: index })
                    }
                }
                Amount { label: qsTr("DeEss"); on: panel.has("deesser"); value: (-panel.value("deesser", "threshold", -30) - 20) / 3
                         onToggled: (on) => panel.toggle("deesser", on, { threshold: -35 }); onMoved: (v) => panel.set("deesser", { threshold: -20 - v * 3 }) }
                Amount { label: qsTr("Reduce Reverb"); on: panel.has("dereverb"); value: panel.value("dereverb", "amount", 40) / 10
                         onToggled: (on) => panel.toggle("dereverb", on, { amount: 40 }); onMoved: (v) => panel.set("dereverb", { amount: v * 10 }) }
            }

            Section {
                visible: panel.type === "dialogue"
                title: qsTr("Clarity")
                Amount { label: qsTr("Dynamics"); on: panel.has("compressor"); value: (-panel.value("compressor", "threshold", -20) - 10) / 2.5
                         onToggled: (on) => panel.toggle("compressor", on, { threshold: -22, ratio: 3, makeup: 4 })
                         onMoved: (v) => panel.set("compressor", { threshold: -10 - v * 2.5, ratio: 2 + v * 0.4, makeup: v * 0.8 }) }
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 26
                    PCheckBox { text: qsTr("EQ"); Layout.preferredWidth: 130; checked: panel.has("eq"); onToggled: panel.toggle("eq", checked, panel.eqValues(panel.eqPreset, panel.eqAmount)) }
                    PComboBox {
                        enabled: panel.has("eq")
                        Layout.fillWidth: true
                        boxed: true
                        model: panel.eqPresets.map(p => p.name)
                        currentIndex: panel.eqPreset
                        onActivated: (index) => { panel.eqPreset = index; panel.set("eq", panel.eqValues(index, panel.eqAmount)) }
                    }
                }
                // How much of the preset: its gains scaled, 5 as designed.
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 26
                    Text { Layout.preferredWidth: 130; leftPadding: 24; text: qsTr("Amount"); color: panel.has("eq") ? Style.text : Style.textFaint; font.pixelSize: Style.body }
                    PSlider {
                        objectName: "eqAmount"
                        Layout.fillWidth: true
                        enabled: panel.has("eq")
                        from: 0; to: 10
                        value: panel.eqAmount
                        onMoved: { panel.eqAmount = Math.round(value * 10) / 10; panel.set("eq", panel.eqValues(panel.eqPreset, panel.eqAmount)) }
                    }
                    Text { Layout.preferredWidth: 28; text: panel.eqAmount.toFixed(1); color: panel.has("eq") ? Style.accent : Style.textFaint; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
                }
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 26
                    PCheckBox {
                        id: enhance
                        text: qsTr("Enhance Speech")
                        Layout.preferredWidth: 130
                        checked: panel.has("eq") && panel.value("eq", "mid", 0) >= 2.5 && panel.value("eq", "midFrequency", 0) >= 2400
                        onToggled: panel.set("eq", checked ? { mid: 3.5, midFrequency: voice.currentIndex === 0 ? 3200 : 2600, midQ: 1.2 } : { mid: 0 })
                    }
                    PComboBox {
                        id: voice
                        enabled: enhance.checked
                        Layout.fillWidth: true
                        boxed: true
                        model: [qsTr("Higher Voice"), qsTr("Lower Voice")]
                        onActivated: (index) => panel.set("eq", { mid: 3.5, midFrequency: index === 0 ? 3200 : 2600, midQ: 1.2 })
                    }
                }
            }

            // Duration: Remix cuts the music where it repeats itself; Stretch
            // changes its speed, keeping the pitch.
            Section {
                visible: panel.type === "music"
                title: qsTr("Duration")
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Method"); color: Style.text; font.pixelSize: Style.body }
                    PComboBox {
                        id: durationMethod
                        objectName: "durationMethod"
                        Layout.fillWidth: true
                        boxed: true
                        model: [qsTr("Remix"), qsTr("Stretch")]
                    }
                }
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Target"); color: Style.text; font.pixelSize: Style.body }
                    PTextField {
                        id: targetDuration
                        objectName: "durationTarget"
                        Layout.fillWidth: true
                        text: panel.first.length ? timeline.timecode(panel.first.length) : ""
                    }
                    PButton {
                        objectName: "durationApply"
                        text: qsTr("Apply")
                        compact: true
                        enabled: panel.ids.length === 1
                        onClicked: panel.applyDuration(durationMethod.currentIndex, timeline.parseTimecode(targetDuration.text, -1))
                    }
                }
            }

            Section {
                visible: panel.type === "music" || panel.type === "ambience"
                title: qsTr("Ducking")
                Text { x: 12; width: parent.width - 24; wrapMode: Text.WordWrap; color: Style.textFaint; font.pixelSize: Style.small
                       text: qsTr("Dips these clips wherever the types below play, with volume keyframes you can edit.") }
                // Duck against: which tagged clips push these down.
                Flow {
                    x: 12
                    width: parent.width - 24
                    spacing: 4
                    Text { width: 90; height: 24; verticalAlignment: Text.AlignVCenter; text: qsTr("Duck Against"); color: Style.text; font.pixelSize: Style.body }
                    Repeater {
                        model: [{ id: "dialogue", name: qsTr("Dialogue") }, { id: "music", name: qsTr("Music") }, { id: "sfx", name: qsTr("SFX") },
                                { id: "ambience", name: qsTr("Ambience") }, { id: "", name: qsTr("Unknown") }]
                        PButton {
                            required property var modelData
                            objectName: "duckAgainst_" + (modelData.id || "unknown")
                            text: modelData.name
                            compact: true
                            implicitWidth: Math.max(56, contentItem.implicitWidth + 16)
                            readonly property bool isOn: panel.duckAgainst.includes(modelData.id)
                            primary: isOn
                            onClicked: {
                                const list = panel.duckAgainst.filter(t => t !== modelData.id)
                                panel.duckAgainst = isOn ? list : list.concat([modelData.id])
                            }
                        }
                    }
                }
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Sensitivity"); color: Style.text; font.pixelSize: Style.body }
                    PSlider { id: sensitivity; objectName: "duckSensitivity"; Layout.fillWidth: true; from: 0; to: 10; value: 6 }
                    Text { text: sensitivity.value.toFixed(1); color: Style.accent; font.pixelSize: Style.small }
                }
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Reduce By"); color: Style.text; font.pixelSize: Style.body }
                    PSlider { id: reduceBy; Layout.fillWidth: true; from: 3; to: 30; value: 18 }
                    Text { text: "-" + Math.round(reduceBy.value) + " dB"; color: Style.accent; font.pixelSize: Style.small }
                }
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Fades"); color: Style.text; font.pixelSize: Style.body }
                    PSlider { id: fades; Layout.fillWidth: true; from: 0; to: 2000; value: 500 }
                    Text { text: Math.round(fades.value) + " ms"; color: Style.accent; font.pixelSize: Style.small }
                }
                PButton {
                    x: 12
                    text: qsTr("Generate Keyframes")
                    onClicked: {
                        const n = timeline.duck(panel.ids, Math.round(reduceBy.value), Math.round(fades.value / 1000 * timeline.fps),
                                                panel.duckAgainst, Math.round(sensitivity.value * 10) / 10)
                        if (n > 0)
                            Ui.toast(qsTr("Ducked %n clip(s).", "", n))
                    }
                }
            }

            Section {
                visible: panel.type === "ambience"
                title: qsTr("Stereo Width")
                Amount { label: qsTr("Width"); on: panel.has("stereo"); value: (panel.value("stereo", "width", 100) - 100) / 20
                         onToggled: (on) => panel.toggle("stereo", on, { width: 160 }); onMoved: (v) => panel.set("stereo", { width: 100 + v * 20 }) }
            }

            Section {
                visible: panel.type === "sfx"
                title: qsTr("Pan")
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Position"); color: Style.text; font.pixelSize: Style.body }
                    PSlider {
                        Layout.fillWidth: true
                        from: -100; to: 100
                        value: panel.value("panner", "pan", 0)
                        onMoved: panel.set("panner", { pan: Math.round(value) })
                    }
                    Text { text: Math.round(panel.value("panner", "pan", 0)); color: Style.accent; font.pixelSize: Style.small }
                }
            }

            Section {
                visible: panel.type !== ""
                title: qsTr("Creative")
                Amount { label: qsTr("Reverb"); on: panel.has("reverb"); value: panel.value("reverb", "mix", 25) / 5
                         onToggled: (on) => panel.toggle("reverb", on, Object.assign({ mix: 20 }, panel.reverbPresets[0].v))
                         onMoved: (v) => panel.set("reverb", { mix: v * 5 }) }
                PComboBox {
                    x: 12
                    width: parent.width - 24
                    enabled: panel.has("reverb")
                    boxed: true
                    model: panel.reverbPresets.map(p => p.name)
                    onActivated: (index) => panel.set("reverb", panel.reverbPresets[index].v)
                }
            }

            Section {
                visible: panel.type !== ""
                title: qsTr("Clip Volume")
                RowLayout {
                    x: 12
                    width: parent.width - 24
                    height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Level"); color: Style.text; font.pixelSize: Style.body }
                    PSlider {
                        Layout.fillWidth: true
                        from: -30; to: 15
                        value: panel.value("volume", "level", 0)
                        onMoved: panel.set("volume", { level: Math.round(value * 10) / 10 })
                    }
                    Text { text: panel.value("volume", "level", 0).toFixed(1) + " dB"; color: Style.accent; font.pixelSize: Style.small }
                }
                PCheckBox {
                    x: 12
                    text: qsTr("Mute")
                    checked: panel.first.enabled === false
                    onToggled: timeline.setClipValue(panel.ids, "enabled", !checked)
                }
            }
        }
    }
}
