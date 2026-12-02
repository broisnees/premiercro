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

    function refresh() { first = ids.length ? timeline.clip(ids[0], program.position) : ({}) }
    onIdsChanged: { refresh(); measureTimer.restart() }
    Connections { target: timeline; function onChanged() { panel.refresh() } }
    Timer { id: measureTimer; interval: 350; onTriggered: panel.measured = panel.ids.length ? timeline.measureLoudness(panel.ids[0]) : -70 }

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
