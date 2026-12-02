import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Audio Track Mixer, laid out as Premiere's: per track, five effect
// insert slots, the output, a pan knob, the automation mode, Mute, Solo and
// clear automation, then the fader with its dB scale beside a calibrated
// meter, and the track's name. The Mix strip ends the row. As the Audio
// Clip Mixer (clipMixer), each strip works on the clip under the playhead.
Item {
    id: mixer
    property bool clipMixer: false
    property bool showEffects: true
    readonly property var audioTracks: timeline.tracks.filter(t => !t.video)

    // ---- Values that follow the playhead ------------------------------------------
    property var values: ({})     // track index -> {volume, pan, automated}
    property var clipsHere: ({})  // track index -> clip map (clip mixer)
    function refresh() {
        const next = {}
        for (const v of timeline.trackValues(program.position))
            next[v.index] = v
        values = next
        if (clipMixer) {
            const clips = {}
            for (const t of audioTracks) {
                const id = timeline.clipAt(t.index, program.position)
                clips[t.index] = id ? timeline.clip(id, program.position) : null
            }
            clipsHere = clips
        }
    }
    function paramOf(clip, type, key, fallback) {
        const fx = clip && clip.effects ? clip.effects.find(e => e.type === type) : null
        const p = fx ? fx.params.find(q => q.key === key) : null
        return p ? p.value : fallback
    }
    function setClipParam(clip, type, key, value) {
        const fx = clip && clip.effects ? clip.effects.find(e => e.type === type) : null
        if (fx)
            timeline.setParam(clip.clipId, fx.index, key, value, program.position)
    }
    Component.onCompleted: refresh()
    onClipMixerChanged: refresh()
    Connections { target: timeline; function onChanged() { mixer.refresh() } function onTracksChanged() { mixer.refresh() } }
    Connections {
        target: program
        function onPositionChanged() { if (mixer.visible && !refreshTimer.running) refreshTimer.start() }
    }
    Timer { id: refreshTimer; interval: program.playing ? 60 : 30; onTriggered: mixer.refresh() }

    // The audio effects, grouped by Premiere's categories, for the slot menus.
    readonly property var catalog: timeline.audioEffectCatalog()
    readonly property var categories: {
        const order = ["Amplitude and Compression", "Delay and Echo", "Filter and EQ", "Modulation",
                       "Noise Reduction/Restoration", "Reverb", "Special", "Stereo Imagery", "Time and Pitch"]
        const found = order.filter(c => catalog.some(e => e.category === c))
        for (const e of catalog)
            if (!found.includes(e.category))
                found.push(e.category)
        return found
    }

    // dB to fader travel: Premiere's fader runs +15 to -∞ with most of its
    // length between +6 and -30.
    readonly property var faderPoints: [[15, 0], [6, 0.13], [0, 0.25], [-6, 0.37], [-12, 0.5], [-20, 0.63], [-30, 0.76], [-45, 0.88], [-60, 0.97], [-96, 1]]
    function faderPosition(value) {
        if (value >= 15)
            return 0
        for (let i = 1; i < faderPoints.length; ++i)
            if (value >= faderPoints[i][0]) {
                const a = faderPoints[i - 1], b = faderPoints[i]
                return a[1] + (b[1] - a[1]) * (a[0] - value) / (a[0] - b[0])
            }
        return 1
    }
    function faderValue(position) {
        for (let i = 1; i < faderPoints.length; ++i)
            if (position <= faderPoints[i][1]) {
                const a = faderPoints[i - 1], b = faderPoints[i]
                return a[0] + (b[0] - a[0]) * (position - a[1]) / (b[1] - a[1])
            }
        return -96
    }
    function meterPosition(dbValue) { return Math.max(0, Math.min(1, -dbValue / 60)) }

    component Meter: Rectangle {
        id: meterBar
        property real level   // linear peak
        property real held: -90
        readonly property real dbLevel: level <= 0.000001 ? -90 : 20 * Math.log10(level)
        width: 6
        color: "#0b0b0b"
        onDbLevelChanged: if (dbLevel > held || !holdTimer.running) { held = dbLevel; holdTimer.restart() }
        Timer { id: holdTimer; interval: 1200 }
        Item {
            anchors.bottom: parent.bottom
            width: parent.width
            height: parent.height * (1 - mixer.meterPosition(meterBar.dbLevel))
            clip: true
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: meterBar.height
                gradient: Gradient {
                    GradientStop { position: 0.0; color: "#e0362d" }
                    GradientStop { position: 0.05; color: "#e8c341" }
                    GradientStop { position: 0.2; color: "#4cbf5c" }
                    GradientStop { position: 1.0; color: "#2d8a3f" }
                }
            }
        }
        // Peak hold.
        Rectangle {
            visible: meterBar.held > -60
            y: parent.height * mixer.meterPosition(meterBar.held)
            width: parent.width
            height: 1
            color: meterBar.held > -1 ? "#ff5a4f" : "#e8c341"
        }
    }

    // Pan knob: drag up or down to turn; double-click to center.
    component PanKnob: Item {
        id: knob
        property real value
        signal edited(real value)
        width: 44
        height: 46
        Canvas {
            id: dial
            width: 28
            height: 28
            anchors.horizontalCenter: parent.horizontalCenter
            property real v: knob.value
            onVChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const c = width / 2, r = width / 2 - 3
                ctx.lineWidth = 1.5
                ctx.strokeStyle = "#d6d6d6"
                ctx.beginPath()
                ctx.arc(c, c, r, 0, Math.PI * 2)
                ctx.stroke()
                if (Math.abs(v) > 0.5) {
                    ctx.strokeStyle = Style.accent
                    ctx.lineWidth = 3
                    ctx.beginPath()
                    const start = -Math.PI / 2, end = start + v / 100 * Math.PI * 0.75
                    ctx.arc(c, c, r, Math.min(start, end), Math.max(start, end))
                    ctx.stroke()
                }
                const angle = -Math.PI / 2 + v / 100 * Math.PI * 0.75
                ctx.strokeStyle = "white"
                ctx.lineWidth = 2
                ctx.beginPath()
                ctx.moveTo(c, c)
                ctx.lineTo(c + Math.cos(angle) * r, c + Math.sin(angle) * r)
                ctx.stroke()
            }
            MouseArea {
                anchors.fill: parent
                preventStealing: true
                cursorShape: Qt.SizeVerCursor
                property real startY
                property real startValue
                onPressed: (e) => { startY = e.y; startValue = knob.value }
                onPositionChanged: (e) => knob.edited(Math.max(-100, Math.min(100, Math.round(startValue + (startY - e.y)))))
                onDoubleClicked: knob.edited(0)
                onWheel: (w) => knob.edited(Math.max(-100, Math.min(100, knob.value + (w.angleDelta.y > 0 ? 5 : -5))))
            }
        }
        Text { x: 2; y: 20; text: qsTr("L"); color: Style.accent; font.pixelSize: 8 }
        Text { x: knob.width - 7; y: 20; text: qsTr("R"); color: Style.accent; font.pixelSize: 8 }
        HotNumber {
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom }
            value: knob.value
            from: -100
            to: 100
            decimals: 1
            onEdited: (v) => knob.edited(v)
        }
    }

    // Fader with Premiere's scale on its left and the meter, with its own
    // scale, on its right.
    component Fader: Item {
        id: faderItem
        property real value
        property real levelLeft
        property real levelRight
        signal moved(real db)
        signal held(bool down)
        implicitWidth: 78
        Text { x: 2; y: 0; text: "dB"; color: Style.textFaint; font.pixelSize: 8 }
        Repeater {
            // Premiere's full scale when there's room, its main marks when not.
            model: faderItem.height > 330 ? [15, 11, 8, 6, 4, 2, 0, -2, -4, -7, -10, -13, -16, -19, -22, -28, -37]
                                          : [15, 6, 0, -6, -12, -20, -30, -45]
            Text {
                required property real modelData
                x: 2
                y: faderTrack.y + faderTrack.height * mixer.faderPosition(modelData) - 5
                text: modelData
                color: Style.textFaint
                font.pixelSize: 8
            }
        }
        Rectangle {
            id: faderTrack
            x: 26
            y: 18
            width: 3
            height: faderItem.height - 24
            color: "#2b2b2b"
            Rectangle { x: -4; y: parent.height * mixer.faderPosition(0); width: 11; height: 1; color: Style.textDim }
        }
        Rectangle {
            x: faderTrack.x - 9
            y: faderTrack.y + faderTrack.height * mixer.faderPosition(faderItem.value) - height / 2
            width: 21
            height: 13
            radius: 2
            color: drag.pressed ? "white" : "#cfcfcf"
            border.color: "#202020"
            Rectangle { anchors.centerIn: parent; width: 15; height: 1; color: "#555" }
        }
        MouseArea {
            id: drag
            x: faderTrack.x - 12
            y: faderTrack.y - 6
            width: 27
            height: faderTrack.height + 12
            preventStealing: true
            onPressedChanged: faderItem.held(pressed)
            function at(y) { return mixer.faderValue(Math.max(0, Math.min(1, (y - 6) / faderTrack.height))) }
            onPressed: (e) => faderItem.moved(Math.round(at(e.y) * 10) / 10)
            onPositionChanged: (e) => { if (pressed) faderItem.moved(Math.round(at(e.y) * 10) / 10) }
            onDoubleClicked: faderItem.moved(0)
            onWheel: (w) => faderItem.moved(Math.max(-96, Math.min(15, faderItem.value + (w.angleDelta.y > 0 ? 0.5 : -0.5))))
        }
        Row {
            x: 44
            y: faderTrack.y
            height: faderTrack.height
            spacing: 2
            Meter { height: parent.height; level: faderItem.levelLeft }
            Meter { height: parent.height; level: faderItem.levelRight }
        }
        Repeater {
            model: faderItem.height > 260 ? [0, -6, -12, -18, -24, -30, -36, -42, -48, -54] : [0, -12, -24, -36, -48]
            Text {
                required property real modelData
                x: 61
                y: faderTrack.y + faderTrack.height * mixer.meterPosition(modelData) - 5
                text: modelData
                color: Style.textFaint
                font.pixelSize: 8
            }
        }
        Text { x: 61; y: faderTrack.y + faderTrack.height + 1; text: "dB"; color: Style.textFaint; font.pixelSize: 8 }
    }
