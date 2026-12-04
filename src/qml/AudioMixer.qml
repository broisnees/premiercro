import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import A1Edit

// The Audio Track Mixer, laid out as Premiere's: per track, five effect
// insert slots, the output, a pan knob, the automation mode, Mute, Solo and
// clear automation, then the fader with its dB scale beside a calibrated
// meter, and the track's name. The Mix strip ends the row. As the Audio
// Clip Mixer (clipMixer), each strip works on the clip under the playhead.
Item {
    id: mixer
    property bool clipMixer: false
    property bool showEffects: true
    // The right-click menu of the strips' background.
    readonly property alias contextMenu: mixerMenu
    // Show/Hide Tracks hides strips (not sound) in the track mixer.
    readonly property var hiddenKeys: clipMixer ? [] : Array.from(prefs.audioMixerHidden || [])
    function shown(label) { return !hiddenKeys.includes(timeline.activeSequence + ":" + label) }
    readonly property var audioTracks: timeline.tracks.filter(t => !t.video && shown(t.name))
    readonly property var submixStrips: clipMixer ? [] : timeline.submixes.filter(s => shown(s.label))
    // Meter Input(s) Only: the track meters show the recording input.
    readonly property bool meterInputs: !clipMixer && prefs.audioMeterInputs === true
    Binding { target: voiceOver; property: "metering"; value: mixer.meterInputs && mixer.visible; when: !mixer.clipMixer }

    // ---- Values that follow the playhead ------------------------------------------
    property var values: ({})     // track index -> {volume, pan, automated}
    // The sequence's mix: 5.1 gives standard tracks the surround panner;
    // Multichannel lets Adaptive tracks route to its channels.
    readonly property string mixType: (timeline.sequenceSettings || {}).audioMix || "stereo"
    readonly property int mixChannels: mixType === "5.1" ? 6 : mixType === "multichannel" ? Math.max(2, (timeline.sequenceSettings || {}).audioChannels || 2) : 2
    property var clipsHere: ({})  // track index -> clip map (clip mixer)
    // Hidden, the mixer only notes it's behind and catches up when shown.
    property bool stale: false
    onVisibleChanged: {
        if (visible)
            everShown = true
        if (visible && stale)
            refresh()
    }
    // The strips are made the first time the mixer shows: hidden, it would
    // build a strip (with its menus) per track at startup for nothing.
    property bool everShown: visible
    // Keyed by track, so a mute, a fader move or a new track updates the
    // strips in place instead of rebuilding every one.
    KeyedListModel { id: trackStripModel; keyProperty: "index"; values: mixer.everShown ? mixer.audioTracks : [] }
    KeyedListModel { id: submixStripModel; keyProperty: "index"; values: mixer.everShown ? mixer.submixStrips : [] }
    function refresh() {
        if (!visible) {
            stale = true
            return
        }
        stale = false
        const next = {}
        for (const v of timeline.trackValues(program.position))
            next[v.index] = v
        // The Mix track, as track -2.
        next[-2] = { index: -2, volume: timeline.masterVolumeAt(program.position), pan: 0,
                     automated: timeline.masterAutomationKeys().length > 0, automation: timeline.masterAutomation(),
                     safe: timeline.trackSafe(-2, "volume") ? ["volume"] : [] }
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
    // Less the ones turned off in the Audio Plug-in Manager.
    readonly property var catalog: { const off = Array.from(prefs.audioDisabledEffects || []); return timeline.audioEffectCatalog().filter(e => !off.includes(e.type)) }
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
        property real rms: -1 // linear RMS, drawn as a brighter core with Show RMS; -1 none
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
        Rectangle {
            objectName: "mixerMeterRms"
            visible: meterBar.rms >= 0 && prefs.meterRms === true
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.max(2, parent.width - 2)
            height: parent.height * (1 - mixer.meterPosition(meterBar.rms <= 0.000001 ? -90 : 20 * Math.log10(meterBar.rms)))
            color: Qt.rgba(1, 1, 1, 0.45)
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

    component Bracket: Item {
        property string glyph
        width: 18
        Rectangle { x: 9; width: 1; height: parent.height / 2 - 9; color: Style.textDim }
        Rectangle { x: 9; y: parent.height / 2 + 9; width: 1; height: parent.height / 2 - 9; color: Style.textDim }
        Rectangle { x: 9; y: parent.height - 1; width: 4; height: 1; color: Style.textDim }
        Icon { anchors.centerIn: parent; name: parent.glyph; size: 14; color: Style.text }
    }

    // Pan knob: drag up or down to turn; double-click to center.
    // The 5.1 panner: a puck on a square, left/right across and front/rear
    // up and down, with the share sent to the center and the LFE level.
    component SurroundPad: Item {
        id: pad
        property real panX: 0
        property real panY: 100
        property real center: 0
        property real lfe: -96
        signal movedTo(real x, real y)
        signal centerEdited(real value)
        signal lfeEdited(real value)
        width: 80
        height: 56
        Rectangle {
            id: square
            objectName: "surroundPad"
            width: 44; height: 44
            y: 2
            color: Style.field
            border.color: Style.line
            radius: 3
            // Speakers: L, C, R across the front, Ls and Rs at the back.
            Repeater {
                model: [[0, 0], [0.5, 0], [1, 0], [0, 1], [1, 1]]
                delegate: Rectangle {
                    required property var modelData
                    width: 4; height: 4; radius: 2
                    color: Style.textFaint
                    x: modelData[0] * (square.width - 4); y: modelData[1] * (square.height - 4)
                }
            }
            Rectangle {
                width: 9; height: 9; radius: 4.5
                color: Style.accent
                x: (pad.panX + 100) / 200 * (square.width - 9)
                y: (100 - pad.panY) / 200 * (square.height - 9)
            }
            MouseArea {
                anchors.fill: parent
                preventStealing: true
                cursorShape: Qt.CrossCursor
                function emitAt(e) {
                    const x = Math.round(Math.max(-100, Math.min(100, e.x / width * 200 - 100)))
                    const y = Math.round(Math.max(-100, Math.min(100, 100 - e.y / height * 200)))
                    pad.movedTo(x, y)
                }
                onPressed: (e) => emitAt(e)
                onPositionChanged: (e) => emitAt(e)
                onDoubleClicked: pad.movedTo(0, 100)
            }
        }
        Column {
            x: 48
            y: 0
            spacing: 2
            Text { text: qsTr("C"); color: Style.textDim; font.pixelSize: 9 }
            HotNumber {
                objectName: "surroundCenter"
                width: 32
                value: pad.center; from: 0; to: 100; decimals: 0; suffix: "%"
                onEdited: (v) => pad.centerEdited(v)
            }
            Text { text: qsTr("LFE"); color: Style.textDim; font.pixelSize: 9 }
            HotNumber {
                objectName: "surroundLfe"
                width: 32
                value: pad.lfe; from: -96; to: 15; decimals: 0
                onEdited: (v) => pad.lfeEdited(v)
            }
        }
    }

    component PanKnob: Item {
        id: knob
        property real value
        property bool safe: false      // Safe During Write: drawn in amber
        signal edited(real value)
        signal contextMenu()
        width: 52
        height: 56
        Canvas {
            id: dial
            width: 38
            height: 38
            anchors.horizontalCenter: parent.horizontalCenter
            property real v: knob.value
            onVChanged: requestPaint()
            property bool safe: knob.safe
            onSafeChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const c = width / 2, r = width / 2 - 3
                ctx.lineWidth = 2
                ctx.strokeStyle = Style.textDim
                ctx.beginPath()
                ctx.arc(c, c, r, 0, Math.PI * 2)
                ctx.stroke()
                if (Math.abs(v) > 0.5) {
                    ctx.strokeStyle = knob.safe ? "#d99a22" : Style.accent
                    ctx.lineWidth = 3
                    ctx.beginPath()
                    const start = -Math.PI / 2, end = start + v / 100 * Math.PI * 0.75
                    ctx.arc(c, c, r, Math.min(start, end), Math.max(start, end))
                    ctx.stroke()
                }
                const angle = -Math.PI / 2 + v / 100 * Math.PI * 0.75
                ctx.strokeStyle = Style.strong
                ctx.lineWidth = 2
                ctx.beginPath()
                ctx.moveTo(c + Math.cos(angle) * r * 0.15, c + Math.sin(angle) * r * 0.15)
                ctx.lineTo(c + Math.cos(angle) * r, c + Math.sin(angle) * r)
                ctx.stroke()
            }
            MouseArea {
                anchors.fill: parent
                preventStealing: true
                cursorShape: Qt.SizeVerCursor
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                property real startY
                property real startValue
                onPressed: (e) => { if (e.button === Qt.RightButton) { knob.contextMenu(); return } startY = e.y; startValue = knob.value }
                onPositionChanged: (e) => { if (pressedButtons & Qt.LeftButton) knob.edited(Math.max(-100, Math.min(100, Math.round(startValue + (startY - e.y))))) }
                onDoubleClicked: (e) => { if (e.button === Qt.LeftButton) knob.edited(0) }
                onWheel: (w) => knob.edited(Math.max(-100, Math.min(100, knob.value + (w.angleDelta.y > 0 ? 5 : -5))))
            }
        }
        Text { x: 0; y: 26; text: qsTr("L"); color: Style.textDim; font.pixelSize: 9 }
        Text { x: knob.width - 6; y: 26; text: qsTr("R"); color: Style.textDim; font.pixelSize: 9 }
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
        property real rmsLeft: -1
        property real rmsRight: -1
        property bool safe: false      // Safe During Write: an amber cap
        // The Mix strip in a 5.1 sequence: six thin meters (L R C LFE Ls Rs).
        property var channelLevels: []
        signal moved(real db)
        signal held(bool down)
        signal contextMenu()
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
            color: drag.pressed ? "white" : faderItem.safe ? "#e3b65a" : "#cfcfcf"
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
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onPressedChanged: faderItem.held(pressed && (pressedButtons & Qt.LeftButton))
            function at(y) { return mixer.faderValue(Math.max(0, Math.min(1, (y - 6) / faderTrack.height))) }
            onPressed: (e) => {
                if (e.button === Qt.RightButton)
                    faderItem.contextMenu()
                else
                    faderItem.moved(Math.round(at(e.y) * 10) / 10)
            }
            onPositionChanged: (e) => { if (pressedButtons & Qt.LeftButton) faderItem.moved(Math.round(at(e.y) * 10) / 10) }
            onDoubleClicked: (e) => { if (e.button === Qt.LeftButton) faderItem.moved(0) }
            onWheel: (w) => faderItem.moved(Math.max(-96, Math.min(15, faderItem.value + (w.angleDelta.y > 0 ? 0.5 : -0.5))))
        }
        Row {
            x: 44
            y: faderTrack.y
            height: faderTrack.height
            spacing: faderItem.channelLevels.length ? 1 : 2
            Meter { visible: faderItem.channelLevels.length === 0; height: parent.height; level: faderItem.levelLeft; rms: faderItem.rmsLeft }
            Meter { visible: faderItem.channelLevels.length === 0; height: parent.height; level: faderItem.levelRight; rms: faderItem.rmsRight }
            Repeater {
                objectName: "mixChannelMeters"
                model: faderItem.channelLevels.length
                Meter { required property int index; width: 2; height: parent.height; level: faderItem.channelLevels[index] || 0 }
            }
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

    // Premiere's small strip controls: a flat dropdown with a tiny arrow,
    // and square toggle buttons.
    // The strip's small dropdowns. `status` gives the automation pill
    // Premiere 25 draws: the mode's name and, at the right, a round badge
    // in the mode's colour (green Read, amber Latch and Touch, red Write).
    component MiniCombo: Rectangle {
        id: combo
        property var options: []      // display names
        property int current: 0
        property var statusColors: []  // per option; "" keeps the chevron
        readonly property color status: statusColors[current] || "transparent"
        readonly property bool hasStatus: !!statusColors[current]
        signal picked(int index)
        implicitHeight: 20
        radius: height / 2 > 8 ? 6 : 4
        color: comboMouse.pressed ? Style.pressed : comboMouse.containsMouse ? Style.hover : Style.gray(0.16)
        border.color: comboMouse.containsMouse ? Style.gray(0.50) : Style.gray(0.36)
        Text {
            x: 7
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - 28
            text: combo.options[combo.current] || ""
            color: comboMouse.containsMouse ? Style.strong : Style.text
            font.family: Style.font
            font.pixelSize: Style.small
            elide: Text.ElideRight
        }
        Rectangle {
            visible: combo.hasStatus
            anchors { right: parent.right; rightMargin: 3; verticalCenter: parent.verticalCenter }
            width: combo.height - 6
            height: width
            radius: width / 2
            color: combo.status
            Icon { anchors.centerIn: parent; name: "check"; size: parent.width - 4; color: "white" }
        }
        Icon {
            visible: !combo.hasStatus
            anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
            name: "chevronDown"; size: 12; color: Style.text
        }
        MouseArea { id: comboMouse; anchors.fill: parent; hoverEnabled: true; onClicked: comboMenu.popup(combo, 0, combo.height + 2) }
        // A list as narrow as the strip, as Premiere's mode menu is.
        PMenu {
            id: comboMenu
            width: Math.max(combo.width, 112)
            Repeater {
                model: combo.options
                PMenuItem {
                    required property string modelData
                    required property int index
                    text: modelData
                    implicitWidth: 112
                    checkable: true
                    checked: index === combo.current
                    onTriggered: combo.picked(index)
                }
            }
        }
    }
    component MiniToggle: Rectangle {
        id: toggle
        property string label
        property bool on: false
        property string tip
        property color onColor: Style.accent
        signal clicked()
        width: 20
        height: 18
        radius: 4
        color: on ? onColor : toggleMouse.containsMouse ? Style.hover : Style.gray(0.115)
        border.color: on ? onColor : Style.gray(0.38)
        Text { anchors.centerIn: parent; text: toggle.label; color: toggle.on ? "white" : Style.text; font.family: Style.font; font.pixelSize: 10; font.weight: Font.DemiBold }
        MouseArea { id: toggleMouse; anchors.fill: parent; hoverEnabled: true; onClicked: toggle.clicked() }
        PTip { text: toggle.tip; visible: toggleMouse.containsMouse && toggle.tip !== "" }
    }

    component Strip: Rectangle {
        id: strip
        property var trackInfo: ({})
        property int trackIndex: -1
        property bool master: false
        property var clip: null
        readonly property var v: mixer.values[trackIndex] || ({ volume: master ? timeline.masterVolume : 0, pan: 0, automated: false })
        readonly property real volume: mixer.clipMixer && !master ? mixer.paramOf(clip, "volume", "level", 0) : v.volume
        readonly property real pan: mixer.clipMixer && !master ? mixer.paramOf(clip, "panner", "pan", 0) : v.pan
        readonly property string mode: (master ? v.automation : trackInfo.automation) || "read"
        // Safe During Write: automation writing leaves these alone.
        readonly property var safeIds: (master ? v.safe : trackInfo.safe) || []
        readonly property bool safeVolume: safeIds.includes("volume")
        readonly property bool safePan: safeIds.includes("pan")
        readonly property bool writing: program.playing && ["write", "latch", "touch"].includes(mode)
        readonly property bool submix: trackIndex >= 1000
        // Hidden, the meter stops following the levels.
        readonly property real level: !mixer.visible ? 0 : mixer.meterInputs && !submix && !master ? voiceOver.level
                                    : program.trackLevels[submix ? timeline.tracks.length + trackIndex - 1000 : trackIndex] || 0
        property var sends: []
        function refreshSends() { if (!master && !submix && trackIndex >= 0) sends = timeline.trackSends(trackIndex) }
        Component.onCompleted: refreshSends()
        onTrackIndexChanged: refreshSends()
        Connections { target: timeline; function onChanged() { if (strip.visible) strip.refreshSends() } }
        onVisibleChanged: if (visible) refreshSends()
        property bool touching: false
        property bool latched: false
        property real heldValue: 0
        width: 88
        color: master ? Style.panelAlt : "transparent"
        border.color: Style.line

        // Automation: Write records the whole time it plays, Latch from the
        // first touch until playback stops, Touch only while held.
        function writeVolume(dbValue) {
            if (mixer.clipMixer && !master) {
                mixer.setClipParam(clip, "volume", "level", dbValue)
                return
            }
            // A safe fader that's automated keeps what was recorded.
            if (writing && safeVolume && v.automated)
                return
            if ((writing && !safeVolume) || (v.automated && mode !== "off"))
                timeline.writeTrackAutomation(trackIndex, "volume", dbValue, program.position)
            else if (master)
                timeline.setMasterVolume(dbValue)
            else
                timeline.setTrackFlag(trackIndex, "volume", dbValue)
            heldValue = dbValue
            if (mode === "latch" && program.playing)
                latched = true
        }
        function writePan(value) {
            if (mixer.clipMixer && !master) {
                mixer.setClipParam(clip, "panner", "pan", value)
                return
            }
            if (writing && safePan && v.automated)
                return
            if ((writing && !safePan) || (v.automated && mode !== "off"))
                timeline.writeTrackAutomation(trackIndex, "pan", value, program.position)
            else
                timeline.setTrackFlag(trackIndex, "pan", value)
        }
        Timer {
            interval: 66
            repeat: true
            running: !mixer.clipMixer && program.playing && !strip.touching && !strip.safeVolume
                     && (strip.mode === "write" || (strip.mode === "latch" && strip.latched))
            onTriggered: timeline.writeTrackAutomation(strip.trackIndex, "volume", strip.heldValue, program.position)
        }
        // Touch: on letting go, the fader glides back to what was recorded
        // over Preferences > Audio > Automatch Time, writing as it goes.
        property real releasedAt: 0
        property real releasedValue: 0
        onTouchingChanged: {
            if (!touching && mode === "touch" && program.playing && !master && !mixer.clipMixer && !safeVolume && prefs.audioAutomatchSeconds > 0) {
                releasedAt = Date.now()
                releasedValue = heldValue
                automatch.start()
            } else if (touching) {
                automatch.stop()
            }
        }
        Timer {
            id: automatch
            interval: 66
            repeat: true
            onTriggered: {
                const t = (Date.now() - strip.releasedAt) / (prefs.audioAutomatchSeconds * 1000)
                if (t >= 1 || !program.playing) {
                    stop()
                    return
                }
                const recorded = timeline.trackValues(program.position + 1).find(v => v.index === strip.trackIndex)
                const target = recorded ? recorded.volume : strip.releasedValue
                timeline.writeTrackAutomation(strip.trackIndex, "volume", strip.releasedValue + (target - strip.releasedValue) * t, program.position)
            }
        }
        Connections {
            target: program
            function onPlayingChanged() {
                if (!program.playing) {
                    strip.latched = false
                    // Switch to Touch after Write: the pass is done.
                    if (strip.mode === "write" && !mixer.clipMixer && prefs.mixerTouchAfterWrite)
                        timeline.setTrackAutomation(strip.trackIndex, "touch")
                } else {
                    strip.heldValue = strip.volume
                }
            }
        }
        // Right-click a fader, pan knob or effect parameter.
        PMenu {
            id: safeMenu
            objectName: "safeMenu"
            property string paramId: "volume"
            PMenuItem {
                objectName: "safeDuringWrite"
                text: qsTr("Safe During Write")
                checkable: true
                checked: strip.safeIds.includes(safeMenu.paramId)
                onTriggered: timeline.setTrackSafe(strip.trackIndex, safeMenu.paramId, !strip.safeIds.includes(safeMenu.paramId))
            }
        }
        function safeMenuItem() { return safeMenu.itemAt(0) }
        function openSafeMenu(id) {
            if (mixer.clipMixer || (master && id !== "volume"))
                return
            safeMenu.paramId = id
            safeMenu.popup()
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 4
            spacing: 3

            // Effect inserts: five slots in Premiere's light box.
            Rectangle {
                visible: mixer.showEffects && !mixer.clipMixer
                Layout.fillWidth: true
                Layout.preferredHeight: 5 * 16 + 4 + (strip.master || strip.submix ? 0 : 2 * 16 + 3)
                radius: 5
                border.color: "#8a8a8a"
                gradient: Gradient {
                    GradientStop { position: 0; color: "#b4b4b4" }
                    GradientStop { position: 0.04; color: "#c6c6c6" }
                    GradientStop { position: 0.96; color: "#bdbdbd" }
                    GradientStop { position: 1; color: "#9c9c9c" }
                }
                opacity: strip.master ? 0.35 : 1
                Column {
                    anchors.fill: parent
                    anchors.margins: 2
                    Repeater {
                        model: 5
                        Item {
                            id: slot
                            required property int index
                            readonly property string effect: strip.master ? "" : ((strip.trackInfo.effectNames || [])[index] || "")
                            // Bypassed inserts read struck through and faded, as in Premiere.
                            readonly property bool bypassed: slot.effect !== "" && (strip.trackInfo.effectsOn || [])[index] === false
                            objectName: "mixerInsert" + index
                            width: parent.width
                            height: 16
                            Rectangle { visible: slot.index < 4; anchors.bottom: parent.bottom; width: parent.width; height: 1; color: "#afafaf" }
                            Text {
                                x: 3
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width - 14
                                text: slot.effect
                                font.strikeout: slot.bypassed
                                opacity: slot.bypassed ? 0.5 : 1
                                color: "#111"
                                font.family: Style.font
                                font.pixelSize: 9
                                elide: Text.ElideRight
                            }
                            Icon {
                                visible: !strip.master
                                anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter }
                                name: "cornerDown"
                                size: 9
                                color: "#6a6a6a"
                            }
                            MouseArea {
                                id: slotMouse
                                anchors.fill: parent
                                enabled: !strip.master
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                hoverEnabled: true
                                onClicked: {
                                    slotMenu.slot = slot.index
                                    slotMenu.filled = slot.effect !== ""
                                    const fx = slotMenu.filled ? timeline.trackEffects(strip.trackIndex)[slot.index] : null
                                    const user = fx ? ((prefs.audioUserPresets || {})[fx.type] || []).map(p => ({ name: "★ " + p.name, values: p.values })) : []
                                    slotMenu.presets = fx ? audioTap.presets(fx.type).concat(user) : []
                                    slotMenu.popup()
                                }
                                onDoubleClicked: if (slot.effect !== "") Ui.openTrackFx(strip.trackIndex, slot.index)
                            }
                            PTip { text: slot.effect === "" ? qsTr("Effect Selection") : slot.bypassed ? qsTr("%1, bypassed (double-click to edit)").arg(slot.effect) : qsTr("%1 (double-click to edit)").arg(slot.effect); visible: slotMouse.containsMouse }
                        }
                    }
                }
                // The insert chain's delay, when it has one.
                Text {
                    objectName: "mixerFxLatency"
                    // In the last slot's corner, while that slot is free.
                    visible: !strip.master && (strip.trackInfo.fxLatencyMs || 0) >= 0.05 && !(strip.trackInfo.effectNames || [])[4]
                    anchors { right: parent.right; rightMargin: 14; top: parent.top; topMargin: 5 * 16 - 12 }
                    text: qsTr("%1 ms").arg(Number(strip.trackInfo.fxLatencyMs || 0).toFixed(1))
                    color: "#555"
                    font.pixelSize: 8
                    PTip { text: qsTr("Delay through this track's effects (compensated in playback)"); visible: latencyMouse.containsMouse }
                    MouseArea { id: latencyMouse; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.NoButton }
                }
                // Sends: under the inserts, as in Premiere's box.
                Rectangle {
                    visible: !strip.master && !strip.submix
                    x: 0; y: 5 * 16 + 3
                    width: parent.width; height: 1
                    color: "#5a5a5a"
                }
                Column {
                    visible: !strip.master && !strip.submix
                    x: 2; y: 5 * 16 + 5
                    width: parent.width - 4
                    Repeater {
                        model: 2
                        Item {
                            id: sendRow
                            required property int index
                            readonly property var send: (strip.sends || [])[index] || ({ target: -1, level: 0, pre: false })
                            readonly property string targetName: send.target >= 0 && timeline.submixes[send.target] ? timeline.submixes[send.target].name : ""
                            width: parent.width
                            height: 16
                            Text {
                                x: 2
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width - 34
                                text: sendRow.targetName !== "" ? (sendRow.send.pre ? "› " : "") + sendRow.targetName : ""
                                color: "#111"
                                font.family: Style.font
                                font.pixelSize: 9
                                elide: Text.ElideRight
                            }
                            Text {
                                visible: sendRow.targetName !== ""
                                anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                                text: Number(sendRow.send.level).toFixed(1)
                                color: "#174a8a"
                                font.pixelSize: 9
                            }
                            Icon {
                                anchors { right: parent.right; rightMargin: 1; verticalCenter: parent.verticalCenter }
                                name: "cornerDown"; size: 9; color: "#6a6a6a"
                            }
                            MouseArea {
                                id: sendMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                // Drag the level up or down; click for the target.
                                property real startY
                                property real startLevel
                                property bool dragged: false
                                onPressed: (e) => { startY = e.y; startLevel = sendRow.send.level; dragged = false }
                                onPositionChanged: (e) => {
                                    if (!pressed || sendRow.targetName === "" || Math.abs(e.y - startY) < 3)
                                        return
                                    dragged = true
                                    timeline.setTrackSend(strip.trackIndex, sendRow.index, sendRow.send.target,
                                                          Math.max(-96, Math.min(15, Math.round((startLevel + (startY - e.y) * 0.25) * 10) / 10)), sendRow.send.pre)
                                }
                                onClicked: if (!dragged) { sendMenu.row = sendRow.index; sendMenu.popup() }
                                onDoubleClicked: if (sendRow.targetName !== "") timeline.setTrackSend(strip.trackIndex, sendRow.index, sendRow.send.target, 0, sendRow.send.pre)
                            }
                            PTip { text: qsTr("Send: click to pick a submix, drag up or down for its level"); visible: sendMouse.containsMouse }
                        }
                    }
                }
                PMenu {
                    id: sendMenu
                    property int row: 0
                    readonly property var send: (strip.sends || [])[row] || ({ target: -1, level: 0, pre: false })
                    PMenuItem { text: qsTr("None"); onTriggered: timeline.setTrackSend(strip.trackIndex, sendMenu.row, -1, 0, false) }
                    PMenuSeparator {}
                    Repeater {
                        model: timeline.submixes
                        PMenuItem {
                            required property var modelData
                            text: modelData.name
                            checkable: true
                            checked: sendMenu.send.target === modelData.submix
                            onTriggered: timeline.setTrackSend(strip.trackIndex, sendMenu.row, modelData.submix, sendMenu.send.level, sendMenu.send.pre)
                        }
                    }
                    PMenuItem { text: qsTr("New Submix Track"); onTriggered: { const i = timeline.addSubmix(); timeline.setTrackSend(strip.trackIndex, sendMenu.row, i, 0, false) } }
                    PMenuSeparator {}
                    PMenuItem {
                        enabled: sendMenu.send.target >= 0
                        text: qsTr("Pre-Fader")
                        checkable: true
                        checked: sendMenu.send.pre
                        onTriggered: timeline.setTrackSend(strip.trackIndex, sendMenu.row, sendMenu.send.target, sendMenu.send.level, !sendMenu.send.pre)
                    }
                }
                PMenu {
                    id: slotMenu
                    property int slot: 0
                    property bool filled: false
                    property var presets: []
                    // The effect submenus (the whole audio catalog) are
                    // made the first time this menu opens.
                    property bool armed: false
                    onAboutToShow: armed = true
                    PMenuItem { enabled: slotMenu.filled; text: qsTr("Edit…"); onTriggered: Ui.openTrackFx(strip.trackIndex, slotMenu.slot) }
                    PMenu {
                        title: qsTr("Presets")
                        enabled: slotMenu.presets.length > 0
                        Repeater {
                            model: slotMenu.presets
                            PMenuItem {
                                required property var modelData
                                text: modelData.name
                                onTriggered: timeline.setTrackEffectParams(strip.trackIndex, slotMenu.slot, modelData.values, qsTr("Apply Preset"))
                            }
                        }
                    }
                    PMenuItem {
                        enabled: slotMenu.filled
                        text: qsTr("Bypass")
                        checkable: true
                        checked: slotMenu.filled && (strip.trackInfo.effectsOn || [])[slotMenu.slot] === false
                        onTriggered: {
                            const fx = timeline.trackEffects(strip.trackIndex)[slotMenu.slot]
                            if (fx)
                                timeline.setTrackEffectEnabled(strip.trackIndex, slotMenu.slot, !fx.enabled)
                        }
                    }
                    PMenuItem { text: slotMenu.filled ? qsTr("Remove") : qsTr("None"); onTriggered: timeline.setTrackEffect(strip.trackIndex, slotMenu.slot, "") }
                    PMenuSeparator {}
                    PMenuItem {
                        text: qsTr("Copy Effect Chain")
                        enabled: timeline.trackEffectsJson(strip.trackIndex).length > 0
                        onTriggered: Ui.effectChainClipboard = timeline.trackEffectsJson(strip.trackIndex)
                    }
                    PMenuItem {
                        text: qsTr("Paste Effect Chain")
                        enabled: !!Ui.effectChainClipboard
                        onTriggered: timeline.pasteTrackEffects(strip.trackIndex, Ui.effectChainClipboard, true)
                    }
                    PMenuItem {
                        text: qsTr("Paste Effect Chain into Free Slots")
                        enabled: !!Ui.effectChainClipboard
                        onTriggered: timeline.pasteTrackEffects(strip.trackIndex, Ui.effectChainClipboard, false)
                    }
                    PMenuItem {
                        text: qsTr("Paste Effect Chain to Selected Clips")
                        enabled: !!Ui.effectChainClipboard && timeline.selection.length > 0
                        onTriggered: timeline.applyEffects(timeline.selection, Ui.effectChainClipboard, qsTr("Paste Effect Chain"))
                    }
                    PMenuSeparator {}
                    // Submenus come in through insertMenu; a Repeater can't make menus.
                    Instantiator {
                        model: slotMenu.armed ? mixer.categories : []
                        onObjectAdded: (index, object) => slotMenu.insertMenu(slotMenu.count, object)
                        onObjectRemoved: (index, object) => slotMenu.removeMenu(object)
                        delegate: PMenu {
                            id: categoryMenu
                            // Instantiator hands delegates the model through
                            // context properties; a required property stays
                            // empty, and so did every submenu title.
                            readonly property string category: modelData
                            title: category
                            Repeater {
                                model: mixer.catalog.filter(e => e.category === categoryMenu.category)
                                PMenuItem {
                                    required property var modelData
                                    text: modelData.name
                                    onTriggered: {
                                        const count = (strip.trackInfo.effectCount || 0)
                                        timeline.setTrackEffect(strip.trackIndex, slotMenu.slot, modelData.type)
                                        Ui.openTrackFx(strip.trackIndex, Math.min(slotMenu.slot, count))
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Output assignment.
            MiniCombo {
                visible: !mixer.clipMixer && !strip.master
                Layout.fillWidth: true
                options: [qsTr("Mix")].concat(strip.submix ? [] : timeline.submixes.map(m => m.name)).concat(strip.submix ? [] : [qsTr("New Submix Track")])
                current: strip.submix || strip.trackInfo.output === undefined ? 0 : strip.trackInfo.output + 1
                onPicked: (index) => {
                    if (strip.submix)
                        return
                    if (index === options.length - 1) {
                        const created = timeline.addSubmix()
                        timeline.setTrackFlag(strip.trackIndex, "output", created)
                    } else {
                        timeline.setTrackFlag(strip.trackIndex, "output", index - 1)
                    }
                }
            }
            // Phase correlation of the mix: +1 mono-compatible, 0 wide or
            // unrelated, below 0 (red) cancelling when folded to mono.
            Item {
                objectName: "mixCorrelation"
                visible: strip.master && !mixer.clipMixer
                Layout.preferredHeight: 16
                Layout.fillWidth: true
                readonly property real value: program.correlation
                Rectangle {
                    anchors.fill: parent
                    anchors.topMargin: 4
                    anchors.bottomMargin: 4
                    color: "#0b0b0b"
                    border.color: Style.line
                    Rectangle { x: parent.width / 2; width: 1; height: parent.height; color: Style.textFaint }
                    Rectangle {
                        readonly property real at: (parent.parent.value + 1) / 2 * parent.width
                        x: Math.min(at, parent.width / 2)
                        width: Math.max(2, Math.abs(at - parent.width / 2))
                        height: parent.height
                        color: parent.parent.value < 0 ? Style.danger : "#4cbf5c"
                    }
                }
                PTip { visible: corrHover.hovered; text: qsTr("Phase correlation %1 (+1 mono, 0 wide, below 0 cancels in mono)").arg(parent.value.toFixed(2)) }
                HoverHandler { id: corrHover }
            }

            readonly property string trackKind: strip.trackInfo.kind || ""
            readonly property bool surroundPan: !strip.master && !mixer.clipMixer && mixer.mixType === "5.1"
                                                && trackKind !== "5.1" && trackKind !== "adaptive"
            PanKnob {
                Layout.alignment: Qt.AlignHCenter
                visible: !strip.master && !parent.surroundPan && !(parent.trackKind === "5.1" && mixer.mixChannels > 2 && !mixer.clipMixer)
                         && !(parent.trackKind === "adaptive" && mixer.mixChannels > 2 && !mixer.clipMixer)
                value: strip.pan
                safe: strip.safePan
                onEdited: (value) => strip.writePan(value)
                onContextMenu: strip.openSafeMenu("pan")
            }
            SurroundPad {
                Layout.alignment: Qt.AlignHCenter
                visible: parent.surroundPan
                panX: strip.pan
                panY: strip.trackInfo.surroundY !== undefined ? strip.trackInfo.surroundY : 100
                center: strip.trackInfo.center || 0
                lfe: strip.trackInfo.lfe !== undefined ? strip.trackInfo.lfe : -96
                onMovedTo: (x, y) => { strip.writePan(x); timeline.setTrackFlag(strip.trackIndex, "surroundY", y) }
                onCenterEdited: (v) => timeline.setTrackFlag(strip.trackIndex, "center", v)
                onLfeEdited: (v) => timeline.setTrackFlag(strip.trackIndex, "lfe", v)
            }
            // A 5.1 track plays its channels straight through; an Adaptive
            // one routes them.
            Item {
                Layout.alignment: Qt.AlignHCenter
                visible: !strip.master && !mixer.clipMixer && mixer.mixChannels > 2 && (parent.trackKind === "5.1" || parent.trackKind === "adaptive")
                width: 80; height: 56
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 6
                    text: parent.parent.trackKind === "5.1" ? qsTr("5.1") : qsTr("Adaptive")
                    color: Style.textDim
                    font.pixelSize: Style.small
                }
                PButton {
                    objectName: "adaptiveRouting"
                    visible: parent.parent.trackKind === "adaptive"
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 26
                    compact: true
                    text: qsTr("Routing…")
                    onClicked: routingPopup.openFor(strip.trackIndex, strip.trackInfo)
                }
            }
            Item { visible: strip.master; Layout.preferredHeight: 46 }

            MiniCombo {
                objectName: strip.master ? "masterAutomationMode" : ""
                visible: !mixer.clipMixer
                Layout.fillWidth: true
                readonly property var modes: ["off", "read", "latch", "touch", "write"]
                options: [qsTr("Off"), qsTr("Read"), qsTr("Latch"), qsTr("Touch"), qsTr("Write")]
                statusColors: ["", "#3aa655", "#d99a22", "#d99a22", "#d6453d"]
                current: Math.max(0, modes.indexOf(strip.mode))
                onPicked: (index) => timeline.setTrackAutomation(strip.trackIndex, modes[index])
            }
            Row {
                Layout.alignment: Qt.AlignHCenter
                spacing: 3
                MiniToggle {
                    visible: !strip.master
                    label: "M"
                    onColor: "#c9a227"
                    on: mixer.clipMixer ? (strip.clip ? strip.clip.enabled === false : false) : strip.trackInfo.muted === true
                    tip: mixer.clipMixer ? qsTr("Mute Clip") : qsTr("Mute Track")
                    onClicked: mixer.clipMixer ? (strip.clip && timeline.setClipValue([strip.clip.clipId], "enabled", strip.clip.enabled === false))
                                               : timeline.setTrackFlag(strip.trackIndex, "muted", !strip.trackInfo.muted)
                }
                MiniToggle {
                    visible: !mixer.clipMixer && !strip.submix && !strip.master
                    label: "S"
                    onColor: "#3f9a4e"
                    on: strip.trackInfo.solo === true
                    tip: qsTr("Solo Track")
                    onClicked: timeline.setTrackFlag(strip.trackIndex, "solo", !strip.trackInfo.solo)
                }
                MiniToggle {
                    visible: !mixer.clipMixer
                    label: "A"
                    on: strip.v.automated === true
                    tip: strip.v.automated ? qsTr("Clear this track's volume and pan automation") : qsTr("No automation recorded yet")
                    onClicked: timeline.clearTrackAutomation(strip.trackIndex, program.position)
                }
            }
            Fader {
                Layout.fillHeight: true
                Layout.alignment: Qt.AlignHCenter
                Layout.minimumHeight: 120
                value: strip.volume
                levelLeft: strip.master ? program.levelLeft : strip.level
                levelRight: strip.master ? program.levelRight : strip.level
                rmsLeft: strip.master ? program.rmsLeft : -1
                rmsRight: strip.master ? program.rmsRight : -1
                channelLevels: strip.master && program.meterChannels === 6 ? program.channelLevels : []
                safe: strip.safeVolume
                onMoved: (dbValue) => strip.writeVolume(dbValue)
                onHeld: (down) => strip.touching = down
                onContextMenu: strip.openSafeMenu("volume")
            }
            HotNumber {
                Layout.alignment: Qt.AlignHCenter
                value: strip.volume
                from: -96
                to: 15
                decimals: 1
                step: 0.2
                onEdited: (v) => strip.writeVolume(v)
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 20
                color: Style.header
                Text {
                    anchors.centerIn: parent
                    width: parent.width - 4
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    text: strip.master ? qsTr("Mix")
                        : mixer.clipMixer ? (strip.clip ? strip.clip.name : qsTr("(no clip)"))
                        : strip.submix ? strip.trackInfo.label + "  " + strip.trackInfo.name
                        : strip.trackInfo.name + "  " + strip.trackInfo.label
                    color: Style.text
                    font.pixelSize: Style.small
                }
                // Double-click the strip's name to rename its track (or submix).
                MouseArea {
                    objectName: "stripName"
                    anchors.fill: parent
                    enabled: !strip.master && !mixer.clipMixer
                    onDoubleClicked: {
                        const index = strip.trackIndex
                        prompt.ask(strip.submix ? qsTr("Rename Submix") : qsTr("Rename Track"), strip.trackInfo.label || "",
                                   (text) => timeline.setTrackFlag(index, "name", text))
                    }
                }
            }
        }
    }

    // ---- Layout ----------------------------------------------------------------------
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            // The gutter: show or hide the effect inserts.
            Rectangle {
                Layout.preferredWidth: 18
                Layout.fillHeight: true
                color: Style.panelAlt
                visible: !mixer.clipMixer
                IconButton {
                    y: 2
                    width: 18
                    implicitHeight: 18
                    icon: mixer.showEffects ? "chevronDown" : "chevronRight"
                    iconSize: 12
                    tip: qsTr("Show/Hide Effects and Sends")
                    onClicked: mixer.showEffects = !mixer.showEffects
                }
                // Brackets beside the inserts and the sends, as in Premiere.
                Bracket { visible: mixer.showEffects; y: 22; height: 5 * 16 - 16; glyph: "fx" }
                Bracket { visible: mixer.showEffects; y: 22 + 5 * 16 - 12; height: 2 * 16 + 6; glyph: "sends" }
            }
            Flickable {
                WheelScroller {}
                id: stripView
                MouseArea {
                    width: Math.max(stripView.width, stripView.contentWidth)
                    height: stripView.height
                    z: -1
                    acceptedButtons: Qt.RightButton
                    onClicked: mixerMenu.popup()
                }
                PMenu {
                    id: mixerMenu
                    objectName: "mixerMenu"
                    PMenuItem { command: "sequence.addSubmix" }
                    PMenuItem { text: mixer.showEffects ? qsTr("Hide Effects and Sends") : qsTr("Show Effects and Sends"); onTriggered: mixer.showEffects = !mixer.showEffects }
                    PMenuSeparator { visible: !mixer.clipMixer }
                    PMenuItem { visible: !mixer.clipMixer; command: "mixer.showHideTracks" }
                    PMenuItem { visible: !mixer.clipMixer; text: qsTr("Loop"); shortcut: "Ctrl+L"; checkable: true; checked: program.loop
                                 onTriggered: { Ui.run("mixer.loop"); checked = Qt.binding(() => program.loop) } }
                    PMenuItem {
                        visible: !mixer.clipMixer
                        text: qsTr("Meter Input(s) Only")
                        shortcut: "Ctrl+Shift+I"
                        checkable: true
                        checked: mixer.meterInputs
                        onTriggered: { Ui.run("mixer.meterInputs"); checked = Qt.binding(() => mixer.meterInputs) }
                    }
                    PMenuItem {
                        visible: !mixer.clipMixer
                        objectName: "touchAfterWrite"
                        text: qsTr("Switch to Touch after Write")
                        checkable: true
                        checked: prefs.mixerTouchAfterWrite === true
                        onTriggered: { Ui.run("mixer.touchAfterWrite"); checked = Qt.binding(() => prefs.mixerTouchAfterWrite === true) }
                    }
                }
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: strips.implicitWidth + 8
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.horizontal: PScrollBar {}
                Row {
                    id: strips
                    x: 4
                    y: 4
                    height: stripView.height - 12
                    spacing: 3
                    Repeater {
                        model: trackStripModel
                        Strip {
                            required property var modelData
                            height: strips.height
                            trackInfo: modelData
                            trackIndex: modelData.index
                            clip: mixer.clipMixer ? (mixer.clipsHere[modelData.index] || null) : null
                            enabled: !mixer.clipMixer || clip !== null
                            opacity: enabled ? 1 : 0.45
                        }
                    }
                    Repeater {
                        model: submixStripModel
                        Strip {
                            required property var modelData
                            height: strips.height
                            trackInfo: modelData
                            trackIndex: modelData.index
                            color: "#1d2430"
                            MouseArea {
                                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                                height: 24
                                acceptedButtons: Qt.RightButton
                                onClicked: submixMenu.popup()
                            }
                            PMenu {
                                id: submixMenu
                                PMenuItem { text: qsTr("Rename…"); onTriggered: Ui.run("internal.renameSubmix:" + modelData.submix) }
                                PMenuItem { text: qsTr("Delete Submix Track"); onTriggered: timeline.removeSubmix(modelData.submix) }
                            }
                        }
                    }
                    Strip {
                        visible: !mixer.clipMixer
                        height: strips.height
                        master: true
                        trackIndex: -2
                    }
                }
            }
        }
        // Transport, as at the foot of Premiere's mixer.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            color: Style.header
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                Text { text: timeline.timecode(program.position); color: Style.accent; font.pixelSize: Style.body; font.features: { "tnum": 1 } }
                Text { visible: mixer.meterInputs; text: qsTr("Metering inputs"); color: "#e8c341"; font.pixelSize: Style.small }
                Item { Layout.fillWidth: true }
                IconButton { icon: "goIn"; tip: qsTr("Go to In"); onClicked: Ui.run("markers.goIn") }
                IconButton { icon: "goOut"; tip: qsTr("Go to Out"); onClicked: Ui.run("markers.goOut") }
                IconButton { icon: program.playing ? "pause" : "play"; tip: qsTr("Play/Stop"); onClicked: program.togglePlay() }
                IconButton { icon: "playInOut"; tip: qsTr("Play In to Out"); onClicked: Ui.run("play.inToOut") }
                IconButton { icon: "loop"; checked: program.loop; tip: qsTr("Loop"); onClicked: program.loop = !program.loop }
                Item { Layout.fillWidth: true }
                Text { text: timeline.timecode(timeline.duration); color: Style.textDim; font.pixelSize: Style.body; font.features: { "tnum": 1 } }
            }
        }
    }

    // An Adaptive track's routing: which output channel each source channel
    // of its clips feeds (Premiere's Audio Channel Mapping for the track).
    Popup {
        id: routingPopup
        objectName: "adaptiveRoutingPopup"
        property int track: -1
        property var routes: []
        function openFor(index, info) {
            track = index
            const list = (info.routes || []).slice()
            const count = Math.max(list.length, mixer.mixChannels)
            for (let i = list.length; i < count; ++i)
                list.push(i < mixer.mixChannels ? i : -1)
            routes = list
            open()
        }
        readonly property var outputNames: {
            const names = [qsTr("Off")]
            const surround = [qsTr("L"), qsTr("R"), qsTr("C"), qsTr("LFE"), qsTr("Ls"), qsTr("Rs")]
            for (let i = 0; i < mixer.mixChannels; ++i)
                names.push(mixer.mixChannels === 6 ? surround[i] : qsTr("Channel %1").arg(i + 1))
            return names
        }
        anchors.centerIn: Overlay.overlay
        modal: true
        padding: 12
        background: Rectangle { color: Style.panel; border.color: Style.line; radius: 4 }
        contentItem: ColumnLayout {
            spacing: 6
            Text { text: qsTr("Track Routing"); color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
            Repeater {
                model: routingPopup.routes.length
                delegate: RowLayout {
                    id: routeRow
                    required property int index
                    Text { Layout.preferredWidth: 90; text: qsTr("Source %1").arg(routeRow.index + 1); color: Style.textDim; font.pixelSize: Style.small }
                    PComboBox {
                        objectName: "route_" + routeRow.index
                        Layout.preferredWidth: 120
                        model: routingPopup.outputNames
                        currentIndex: routingPopup.routes[routeRow.index] + 1
                        onActivated: (i) => {
                            const next = routingPopup.routes.slice()
                            next[routeRow.index] = i - 1
                            routingPopup.routes = next
                            timeline.setTrackFlag(routingPopup.track, "routes", next)
                        }
                    }
                }
            }
            PButton { Layout.alignment: Qt.AlignRight; text: qsTr("Close"); onClicked: routingPopup.close() }
        }
    }
}
