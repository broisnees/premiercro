import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window

// Premiere's Track Fx Editor: one effect in one insert slot, in its own
// window. DeNoise and the Multiband Compressor get their full panels over a
// live spectrum of the track; every other effect gets its controls in rows.
// The EQs and loudness meters have their own panels (EqEditorPanel,
// LoudnessPanel). It also opens on a clip's effect (Custom Setup in Effect
// Controls), where edits go through the clip's keyframes.
Window {
    id: editor
    property int track: -1
    property int slot: 0
    property int clipId: 0        // a clip's effect instead of a track's
    property int effectIndex: -1
    property var fx: null
    property var loudness: ({})
    readonly property string meterKey: clipId ? "c" + clipId + ":" + effectIndex : "t" + track + ":" + slot
    readonly property bool eqType: ["parametricEq", "graphicEq10", "graphicEq20", "graphicEq30", "fftFilter"].includes(type)
    readonly property bool meterType: type === "loudnessRadar" || type === "loudnessMeter"
    readonly property bool dynamicsType: ["compressor", "singleBand", "tubeCompressor", "expander", "limiter", "noiseGate", "dynamics", "loudnessMaximizer"].includes(type)
    // The last ten seconds of gain reduction and input level (dB, one a tick),
    // for the dynamics graphs and the gate's noise floor.
    property var reductionHistory: []
    property var inputHistory: []
    // The effect's values by key, for the curve functions.
    // The repeats a delay makes, for its tap display: [{t (s), db, side}]
    // where side is -1 left, 1 right, 0 both; down to -60 dB.
    function delayTaps() {
        const v = (k) => value(k)
        const out = []
        const repeat = (t, firstDb, gain, side, alternate) => {
            let db = firstDb
            for (let k = 1; k <= 32 && db > -60 && t > 0; ++k) {
                out.push({ t: t * k, db: db, side: alternate ? (k % 2 ? -1 : 1) : side })
                if (gain <= 0)
                    break
                db += 20 * Math.log10(Math.min(gain, 0.999))
            }
        }
        if (type === "delay")
            repeat(v("time") / 1000, 0, v("feedback") / 100, 0, v("pingPong") >= 0.5)
        else if (type === "stereoDelay") {
            repeat(v("leftTime") / 1000, 0, v("feedback") / 100, -1, false)
            repeat(v("rightTime") / 1000, 0, v("feedback") / 100, 1, false)
        } else if (type === "analogDelay")
            repeat(v("delay") / 1000, 20 * Math.log10(Math.max(0.001, v("wet") / 100)), v("feedback") / 100, 0, false)
        else if (type === "audioEcho")
            repeat(v("delay"), 20 * Math.log10(Math.max(0.001, v("decay"))), v("decay"), 0, false)
        else if (type === "multitapDelay")
            for (let i = 1; i <= 4; ++i) {
                const pan = v("pan" + i)
                repeat(v("delay" + i), v("level" + i), v("feedback" + i) / 100, pan < -33 ? -1 : pan > 33 ? 1 : 0, false)
            }
        return out
    }
    function valueMap() {
        const m = {}
        if (fx) {
            for (const p of fx.params)
                m[p.key] = p.value
            for (const s of fx.strings || [])
                if (s.value !== undefined)
                    m[s.key] = s.value
        }
        return m
    }
    // User presets, every effect's own list in prefs (audioUserPresets:
    // {type: [{name, values}]}), offered after the built-in ones.
    function userPresets(kind) {
        const all = prefs.audioUserPresets || {}
        return (all[kind] || []).map(p => ({ name: p.name, values: p.values, user: true }))
    }
    function saveUserPreset(name) {
        name = name.trim()
        if (!fx || name === "")
            return
        const all = Object.assign({}, prefs.audioUserPresets || {})
        const list = (all[type] || []).filter(p => p.name !== name)
        list.push({ name: name, values: valueMap() })
        list.sort((a, b) => a.name.localeCompare(b.name))
        all[type] = list
        prefs.set("audioUserPresets", all)
    }
    function deleteUserPreset(name) {
        const all = Object.assign({}, prefs.audioUserPresets || {})
        all[type] = (all[type] || []).filter(p => p.name !== name)
        if (all[type].length === 0)
            delete all[type]
        prefs.set("audioUserPresets", all)
    }
    // Noise floor: the quietest tenth of the input heard so far (dB), or
    // NaN with under two seconds heard.
    function noiseFloor() {
        const heard = inputHistory.filter(v => v > -89)
        if (heard.length < 30)
            return NaN
        const sorted = heard.slice().sort((a, b) => a - b)
        return sorted[Math.floor(sorted.length * 0.1)]
    }
    // Noise Gate: the threshold 6 dB over the noise floor.
    function setGateFromNoise() {
        const floor = noiseFloor()
        if (isNaN(floor))
            return false
        const def = param("threshold")
        set("threshold", Math.round(Math.max(def ? def.min : -96, Math.min(def ? def.max : 0, floor + 6)) * 2) / 2)
        return true
    }
    property string clipName
    readonly property string type: fx ? fx.type : ""
    readonly property string trackName: { const t = timeline.tracks.find(t => t.index === track); return t ? t.name : "" }
    property var spectrum: []
    property var inputLevels: [-90, -90]
    // Stereo image effects show the phase correlation going in and out.
    readonly property bool stereoType: ["stereo", "haas", "midSide", "stereoRotation", "monoSum", "polarity", "phaseAlign",
                                        "autoPan", "vocalReduction", "doppler", "audioInvert", "swapChannels"].includes(type) || modulationType
    // Effects that widen with modulated or offset copies: the editor checks
    // that their output still holds up summed to mono.
    readonly property bool modulationType: ["chorus", "ensemble", "flanger", "rotary", "vibrato", "stereoDelay", "phaser"].includes(type)
    property real monoLoss: 0
    property var scopePoints: []
    // Spectral repair effects: how much each band is turned down right now,
    // measured as output over input and smoothed, with the input under it.
    readonly property bool spectralType: ["noiseReduction", "denoise", "adaptiveNoise", "dehiss", "windReduction", "dereverb", "dehummer",
                                          "decrackle", "debreath", "deplosive", "vocalReduction", "fftFilter", "filterCurve"].includes(type)
    property var maskDb: []
    property var inputSpectrum: []
    property var correlation: [0, 0]
    property var outputLevels: [-90, -90]
    property var reduction: [0, 0, 0, 0]

    title: !fx ? qsTr("Track Fx Editor")
             : clipId ? qsTr("Clip Fx Editor - %1: %2, %3, Effect %4").arg(fx.name).arg(trackName).arg(clipName).arg(effectIndex + 1)
             : qsTr("Track Fx Editor - %1: %2, Slot %3").arg(fx.name).arg(trackName).arg(slot + 1)
    flags: Qt.Tool
    color: Style.panel
    readonly property int defaultWidth: type === "multiband" ? 560 : type === "denoise" ? 640 : type === "parametricEq" ? 980 : type === "compressor" ? 640 : type === "graphicEq30" ? 980
         : type === "graphicEq20" ? 760 : eqType ? 600 : meterType ? 520 : 460
    readonly property int defaultHeight: type === "multiband" ? 620 : type === "denoise" ? 400 : type === "parametricEq" ? 640 : type === "compressor" ? 760 : eqType ? 480
          : type === "loudnessRadar" ? 600 : meterType ? 520 : Math.min(560, 120 + (fx ? fx.params.length : 0) * 30)
    width: defaultWidth
    height: defaultHeight
    minimumWidth: 360
    minimumHeight: 200
    // Each effect's editor opens at the size it was last left at
    // (prefs fxEditorSizes: {type: [width, height]}), else its own default.
    property bool sizing: false
    function applySize() {
        sizing = true
        const saved = (prefs.fxEditorSizes || {})[type]
        width = saved ? saved[0] : defaultWidth
        height = saved ? saved[1] : defaultHeight
        sizing = false
    }
    function resetSize() {
        const all = Object.assign({}, prefs.fxEditorSizes || {})
        delete all[type]
        prefs.set("fxEditorSizes", all)
        applySize()
    }
    Timer {
        id: sizeSave
        interval: 400
        onTriggered: {
            if (!editor.type || (editor.width === editor.defaultWidth && editor.height === editor.defaultHeight))
                return
            const all = Object.assign({}, prefs.fxEditorSizes || {})
            all[editor.type] = [editor.width, editor.height]
            prefs.set("fxEditorSizes", all)
        }
    }
    onWidthChanged: if (visible && !sizing) sizeSave.restart()
    onHeightChanged: if (visible && !sizing) sizeSave.restart()

    // A/B compare: two sets of settings to flip between; switching stores
    // what's on now in its slot and brings back the other (a first switch
    // starts B as a copy of A).
    property string abSlot: "a"
    property var abStore: ({})
    function switchAb(to) {
        if (to === abSlot || !fx)
            return
        const store = Object.assign({}, abStore)
        store[abSlot] = valueMap()
        if (store[to])
            applyPreset(store[to])
        abStore = store
        abSlot = to
    }
    function copyAb() {
        const store = Object.assign({}, abStore)
        store[abSlot === "a" ? "b" : "a"] = valueMap()
        abStore = store
    }
    function resetAb() {
        abStore = {}
        abSlot = "a"
    }
    // Listen (an EQ band solo) is for while the editor is open.
    onVisibleChanged: if (!visible && fx && param("listen") && value("listen") !== 0) set("listen", 0)

    function show(trackIndex, slotIndex) {
        resetAb()
        clipId = 0
        effectIndex = -1
        reductionHistory = []
        inputHistory = []
        track = trackIndex
        slot = slotIndex
        refresh()
        applySize()
        audioTap.track = trackIndex
        visible = true
        raise()
        requestActivate()
    }
    function showClip(id, index) {
        if (id !== clipId || index !== effectIndex)
            resetAb()
        reductionHistory = []
        inputHistory = []
        const c = timeline.clip(id)
        if (!c.clipId)
            return
        clipId = id
        effectIndex = index
        track = c.track
        slot = index
        refresh()
        applySize()
        audioTap.track = c.track
        visible = true
        raise()
        requestActivate()
    }
    function refresh() {
        if (clipId) {
            const c = timeline.clip(clipId, program.position)
            const list = c.effects || []
            fx = list.find(e => e.index === effectIndex) || null
            clipName = c.name || ""
        } else {
            const list = timeline.trackEffects(track, program.position)
            fx = list[slot] || null
        }
        if (!fx && visible)
            close()
    }
    function value(key) {
        const p = fx ? fx.params.find(p => p.key === key) : null
        return p ? p.value : 0
    }
    function param(key) { return fx ? fx.params.find(p => p.key === key) : null }
    // An effect's text (Dynamics Processing's curve, the Channel Map).
    // With `label` it is an undo step of its own; without, quick edits in
    // a row (a drag) merge into one.
    function setText(key, v, label) {
        if (label) {
            const values = {}
            values[key] = v
            if (clipId)
                timeline.setParams(clipId, effectIndex, values, program.position, label)
            else
                timeline.setTrackEffectParams(track, slot, values, label)
        } else if (clipId) {
            timeline.setString(clipId, effectIndex, key, v)
        } else {
            timeline.setTrackEffectString(track, slot, key, v)
        }
    }
    // The footer, as Premiere's: how many channels go in and come out, by
    // the clip's or track's layout and the Channel Map ("In: 1 | Out: 1"
    // for a mono clip, 6 for 5.1 in a 5.1 mix).
    readonly property string ioText: {
        const io = fx ? (timeline.historyIndex, fx, timeline.effectChannels(clipId, track, clipId ? effectIndex : slot)) : ({})
        return io.in !== undefined ? qsTr("In: %1 | Out: %2").arg(io.in).arg(io.out) : ""
    }
    // Sets a multiband band's value (key without the band number, band 1-4);
    // with Link Band Controls on, every band moves by the same amount.
    function setBand(key, band, v) {
        const bands = value("link") >= 0.5 ? [1, 2, 3, 4] : [band]
        const delta = v - value(key + band)
        for (const b of bands) {
            const def = param(key + b)
            const moved = value(key + b) + delta
            set(key + b, def ? Math.max(def.min, Math.min(def.max, moved)) : moved)
        }
    }
    // The track (or submix) the slot is on, for its automation mode and
    // Safe During Write.
    readonly property var busInfo: track >= 1000 ? (timeline.submixes.find(s => s.index === track) || {})
                                                 : (timeline.tracks.find(t => t.index === track) || {})
    function safeId(key) { return "fx:" + slot + ":" + key }
    function isSafe(key) { return !clipId && (busInfo.safe || []).includes(safeId(key)) }
    function set(key, v) {
        if (clipId) {
            timeline.setParam(clipId, effectIndex, key, v, program.position)
            return
        }
        // As the mixer's faders: Write, Latch and Touch record the move
        // while playing; an automated parameter takes a point; a safe one
        // isn't written over.
        const p = param(key)
        const mode = busInfo.automation || "read"
        const writing = program.playing && ["write", "latch", "touch"].includes(mode)
        const automated = p && p.automated === true
        if (writing && isSafe(key) && automated)
            return
        if (p && p.animatable && ((writing && !isSafe(key)) || (automated && mode !== "off")))
            timeline.writeTrackEffectAutomation(track, slot, key, v, program.position)
        else
            timeline.setTrackEffectParam(track, slot, key, v)
    }
    PMenu {
        id: safeMenu
        objectName: "fxSafeMenu"
        property string key
        PMenuItem {
            objectName: "fxSafeDuringWrite"
            text: qsTr("Safe During Write")
            checkable: true
            checked: editor.isSafe(safeMenu.key)
            onTriggered: timeline.setTrackSafe(editor.track, editor.safeId(safeMenu.key), !editor.isSafe(safeMenu.key))
        }
    }
    function safeMenuItem() { return safeMenu.itemAt(0) }
    function openSafeMenu(key) {
        if (clipId)
            return
        safeMenu.key = key
        safeMenu.popup()
    }
    function toggleEnabled() {
        if (clipId)
            timeline.setEffectEnabled(clipId, effectIndex, !fx.enabled)
        else
            timeline.setTrackEffectEnabled(track, slot, !fx.enabled)
    }
    onClosing: audioTap.track = -1
    Connections { target: timeline; function onChanged() { if (editor.visible) editor.refresh() } }
    // Keyframed and automated values follow the playhead.
    Connections { target: program; function onPositionChanged() { if (editor.visible) editor.refresh() } }
    // 30 times a second: what one tick reads is cheap (a 120-band Goertzel
    // spectrum of 2048 samples, peak levels; under a millisecond).
    Timer {
        interval: 33
        repeat: true
        running: editor.visible
        onTriggered: {
            const input = editor.type === "multiband" && editor.value("spectrumInput") >= 0.5
            editor.spectrum = audioTap.spectrum(input, 120)
            editor.inputLevels = audioTap.levels(true)
            editor.outputLevels = audioTap.levels(false)
            if (editor.stereoType)
                editor.correlation = [audioTap.correlation(true), audioTap.correlation(false)]
            if (editor.modulationType)
                editor.monoLoss = audioTap.monoLoss(false)
            if (editor.stereoType)
                editor.scopePoints = audioTap.goniometer(false, 1024)
            if (editor.spectralType) {
                const before = audioTap.spectrum(true, 120), after = input ? audioTap.spectrum(false, 120) : editor.spectrum
                const old = editor.maskDb, mask = []
                for (let b = 0; b < before.length; ++b) {
                    // Only where there is something to measure; bands of
                    // silence keep their last reading.
                    const now = before[b] > -80 ? Math.max(-48, Math.min(6, after[b] - before[b])) : (old.length > b ? old[b] : 0)
                    mask.push(old.length > b ? old[b] * 0.8 + now * 0.2 : now)
                }
                editor.maskDb = mask
                editor.inputSpectrum = before
            }
            editor.reduction = audioTap.reduction()
            if (editor.dynamicsType) {
                const keep = 150
                editor.reductionHistory = editor.reductionHistory.concat([editor.reduction[0] || 0]).slice(-keep)
                editor.inputHistory = editor.inputHistory.concat([Math.max(editor.inputLevels[0], editor.inputLevels[1])]).slice(-keep)
            }
            if (editor.meterType) {
                // Nothing measured yet (or not playing): keep the last reading.
                const reading = audioTap.loudness(editor.meterKey)
                if (reading.seconds !== undefined)
                    editor.loudness = reading
            }
        }
    }

    // ---- Presets: the effect's own, then (Default) resets everything ------------------
    readonly property var presets: ({
        denoise: [{ name: qsTr("Light Noise Reduction"), values: { amount: 20, focus: 0 } },
                  { name: qsTr("Heavy Noise Reduction"), values: { amount: 80, focus: 0 } },
                  { name: qsTr("Hiss Reduction"), values: { amount: 60, focus: 4 } },
                  { name: qsTr("Rumble Reduction"), values: { amount: 60, focus: 1 } }],
        multiband: [{ name: qsTr("Broadcast"), values: { low: 137, mid: 1147, high: 6910,
                        thresh1: -20.2, gain1: 1, ratio1: 3, thresh2: -17.6, gain2: 0, ratio2: 2,
                        thresh3: -24.8, gain3: 1, ratio3: 2, thresh4: -25, gain4: 3, ratio4: 3,
                        attack1: 1, attack2: 1, attack3: 1, attack4: 1, release1: 100, release2: 100, release3: 100, release4: 100,
                        limitThresh: -10, margin: -0.1, limitAttack: 4, limitRelease: 500, brickwall: 1 } },
                    { name: qsTr("Voice Clarity"), values: { low: 180, mid: 2500, high: 7000,
                        thresh1: -30, ratio1: 4, gain1: -3, thresh2: -22, ratio2: 2.5, gain2: 2, thresh3: -24, ratio3: 2, gain3: 3, thresh4: -28, ratio4: 3, gain4: 0 } },
                    { name: qsTr("Tighten Low End"), values: { low: 120, thresh1: -28, ratio1: 6, gain1: 2, attack1: 10, release1: 150 } },
                    { name: qsTr("Tame Highs"), values: { high: 6000, thresh4: -32, ratio4: 5, gain4: -2 } }],
        reverb: [{ name: qsTr("Small Room"), values: { roomSize: 25, damping: 60, mix: 18 } },
                 { name: qsTr("Large Hall"), values: { roomSize: 90, damping: 30, mix: 30 } },
                 { name: qsTr("Plate"), values: { roomSize: 60, damping: 10, width: 100, mix: 25 } }],
        chorus: [{ name: qsTr("Classic Chorus"), values: { mode: 0, rate: 0.8, depth: 50, feedback: 10, mix: 50 } },
                 { name: qsTr("Jet Flanger"), values: { mode: 1, rate: 0.2, depth: 80, feedback: 70, mix: 50 } }],
        compressor: [{ name: qsTr("Voice Leveler"), values: { threshold: -24, ratio: 4, attack: 5, release: 120, makeup: 6 } }],
        parametricEq: [{ name: qsTr("Vocal Presence"), values: { hpOn: 1, hpFrequency: 80, gain1: -2, frequency1: 250, gain4: 3, frequency4: 4000, q4: 1.2 } },
                       { name: qsTr("Loudness Contour"), values: { lowGain: 6, lowFrequency: 90, highGain: 4, highFrequency: 9000, gain3: -2, frequency3: 1000, q3: 0.8 } },
                       { name: qsTr("Telephone"), values: { hpOn: 1, hpFrequency: 400, hpSlope: 3, lpOn: 1, lpFrequency: 3400, lpSlope: 3, gain3: 4, frequency3: 1500 } },
                       { name: qsTr("Remove Rumble"), values: { hpOn: 1, hpFrequency: 60, hpSlope: 5 } }],
        graphicEq10: [{ name: qsTr("Smiley"), values: { band1: 6, band2: 4, band3: 2, band5: -2, band6: -2, band8: 2, band9: 4, band10: 6 } },
                      { name: qsTr("Mid Scoop"), values: { band5: -4, band6: -6, band7: -4 } }],
        notch: [{ name: qsTr("50 Hz Hum and Harmonics"), values: { notch1: 1, frequency1: 50, notch2: 1, frequency2: 100, notch3: 1, frequency3: 150, notch4: 1, frequency4: 200 } },
                { name: qsTr("60 Hz Hum and Harmonics"), values: { notch1: 1, frequency1: 60, notch2: 1, frequency2: 120, notch3: 1, frequency3: 180, notch4: 1, frequency4: 240 } }],
        singleBand: [{ name: qsTr("Voice Leveler"), values: { threshold: -24, ratio: 4, attack: 5, release: 120, output: 6 } },
                     { name: qsTr("Gentle Glue"), values: { threshold: -18, ratio: 2, attack: 30, release: 200, output: 2 } }],
        tubeCompressor: [{ name: qsTr("Warm Vocal"), values: { input: 3, threshold: -22, ratio: 3, attack: 8, release: 150, output: 2 } }],
        dynamics: [{ name: qsTr("Noise Gate"), values: { gateOn: 1, gateThreshold: -45, compOn: 0 } },
                   { name: qsTr("Voice Compressor"), values: { compOn: 1, compThreshold: -24, compRatio: 4, compAuto: 1, limOn: 1, limThreshold: -1 } }],
        phaser: [{ name: qsTr("Slow Sweep"), values: { stages: 8, rate: 0.15, depth: 80, feedback: 40 } },
                 { name: qsTr("Fast Wobble"), values: { stages: 4, rate: 4, depth: 50, feedback: 20 } }],
        flanger: [{ name: qsTr("Jet"), values: { initial: 0.3, final: 6, feedback: 80, rate: 0.12 } },
                  { name: qsTr("Through Zero"), values: { initial: 0.1, final: 2, feedback: 0, inverted: 1, rate: 0.3 } }],
        analogDelay: [{ name: qsTr("Slapback"), values: { mode: 0, delay: 110, feedback: 10, wet: 45 } },
                      { name: qsTr("Dub Echo"), values: { mode: 1, delay: 375, feedback: 75, trash: 30, wet: 60 } }],
        multitapDelay: [{ name: qsTr("Even Steps"), values: { delay1: 0.25, delay2: 0.5, delay3: 0.75, delay4: 1, mix: 40 } }],
        surroundReverb: [{ name: qsTr("Small Room"), values: { decay: 600, roomSize: 20, preDelay: 8, wet: 25 } },
                         { name: qsTr("Concert Hall"), values: { decay: 2600, roomSize: 85, preDelay: 30, wet: 35 } }],
        convolutionReverb: [{ name: qsTr("Bright Plate"), values: { impulse: 5, dampHigh: 0, mix: 30 } },
                            { name: qsTr("Big Cathedral"), values: { impulse: 4, roomSize: 140, mix: 45 } }],
        mastering: [{ name: qsTr("Loud and Clear"), values: { highGain: 2, exciter: 20, widener: 60, maximizer: 60 } },
                    { name: qsTr("Warm Master"), values: { lowGain: 2, highGain: -1, exciterMode: 2, exciter: 15, maximizer: 40 } }],
        guitarSuite: [{ name: qsTr("Clean Combo"), values: { compressor: 40, distortion: 0, amp: 1 } },
                      { name: qsTr("Heavy Stack"), values: { compressor: 60, distortion: 85, distortionType: 0, amp: 2 } }],
        adaptiveNoise: [{ name: qsTr("Light Hiss"), values: { reduce: 6, noisiness: 20 } },
                        { name: qsTr("Heavy Noise"), values: { reduce: 24, noisiness: 60, decay: 250 } }],
        loudnessRadar: [{ name: qsTr("EBU R128"), values: { target: -23, peakMax: -1 } },
                        { name: qsTr("ATSC A/85"), values: { target: -24, peakMax: -2 } },
                        { name: qsTr("Streaming (-14 LUFS)"), values: { target: -14, peakMax: -1 } }],
        loudnessMeter: [{ name: qsTr("EBU R128"), values: { target: -23, peakMax: -1 } },
                        { name: qsTr("ATSC A/85"), values: { target: -24, peakMax: -2 } },
                        { name: qsTr("Streaming (-14 LUFS)"), values: { target: -14, peakMax: -1 } }],
        gain: [{ name: qsTr("+6 dB"), values: { gain: 6 } }, { name: qsTr("-6 dB"), values: { gain: -6 } }, { name: qsTr("+12 dB"), values: { gain: 12 } }],
        limiter: [{ name: qsTr("Limit to -0.1 dB"), values: { ceiling: -0.1, inputBoost: 0, release: 80 } },
                  { name: qsTr("Limit to -3 dB"), values: { ceiling: -3, inputBoost: 0, release: 80 } },
                  { name: qsTr("Boost and Limit"), values: { ceiling: -1, inputBoost: 6, release: 50 } }],
        eq: [{ name: qsTr("Bass Boost"), values: { low: 6, lowFrequency: 120 } },
             { name: qsTr("Presence"), values: { mid: 4, midFrequency: 3500, midQ: 1 } },
             { name: qsTr("De-mud"), values: { mid: -4, midFrequency: 300, midQ: 1.4 } }],
        highpass: [{ name: qsTr("Rumble (80 Hz)"), values: { cutoff: 80 } }, { name: qsTr("Voice (120 Hz)"), values: { cutoff: 120 } }],
        lowpass: [{ name: qsTr("Hiss (10 kHz)"), values: { cutoff: 10000 } }, { name: qsTr("Muffled (1 kHz)"), values: { cutoff: 1000 } }],
        dehummer: [{ name: qsTr("50 Hz Hum"), values: { frequency: 0 } }, { name: qsTr("60 Hz Hum"), values: { frequency: 1 } },
                   { name: qsTr("Heavy 60 Hz Buzz"), values: { frequency: 1, harmonics: 8, reduction: 45 } }],
        declick: [{ name: qsTr("Light"), values: { sensitivity: 30 } }, { name: qsTr("Heavy"), values: { sensitivity: 85 } }],
        deesser: [{ name: qsTr("Male Voice"), values: { frequency: 5000, threshold: -30 } }, { name: qsTr("Female Voice"), values: { frequency: 7000, threshold: -30 } }],
        dereverb: [{ name: qsTr("Light"), values: { amount: 25 } }, { name: qsTr("Heavy"), values: { amount: 75 } }],
        stereo: [{ name: qsTr("Mono"), values: { width: 0 } }, { name: qsTr("Wide"), values: { width: 180 } }],
        distortion: [{ name: qsTr("Warm"), values: { drive: 15, mix: 50 } }, { name: qsTr("Fuzz"), values: { drive: 90, mix: 100 } }],
        pitch: [{ name: qsTr("Octave Up"), values: { semitones: 12, cents: 0 } }, { name: qsTr("Octave Down"), values: { semitones: -12, cents: 0 } },
                { name: qsTr("Fifth Up"), values: { semitones: 7, cents: 0 } }],
        delay: [{ name: qsTr("Slapback"), values: { time: 90, feedback: 0, mix: 35 } }, { name: qsTr("Long Echo"), values: { time: 600, feedback: 45, mix: 30 } }],
        channelMixer: [{ name: qsTr("Swap Channels"), values: { ll: 0, lr: 100, rl: 100, rr: 0 } },
                       { name: qsTr("Mono Sum"), values: { ll: 50, lr: 50, rl: 50, rr: 50 } },
                       { name: qsTr("Left Only"), values: { ll: 100, lr: 100, rl: 0, rr: 0 } }],
        channelVolume: [{ name: qsTr("Mute Left"), values: { left: -96, right: 0 } }, { name: qsTr("Mute Right"), values: { left: 0, right: -96 } }],
        bass: [{ name: qsTr("Boost"), values: { boost: 6 } }, { name: qsTr("Cut"), values: { boost: -6 } }],
        treble: [{ name: qsTr("Boost"), values: { boost: 6 } }, { name: qsTr("Cut"), values: { boost: -6 } }],
        bandpass: [{ name: qsTr("Telephone"), values: { center: 1500, q: 0.7 } }, { name: qsTr("Narrow 1 kHz"), values: { center: 1000, q: 8 } }],
        simpleNotch: [{ name: qsTr("50 Hz Hum"), values: { center: 50, q: 10 } }, { name: qsTr("60 Hz Hum"), values: { center: 60, q: 10 } }],
        graphicEq20: [{ name: qsTr("Smiley"), values: { band1: 6, band2: 5, band3: 4, band4: 2, band8: -2, band9: -3, band10: -3, band11: -2, band15: 2, band16: 3, band17: 4, band18: 5, band19: 6 } }],
        graphicEq30: [{ name: qsTr("Voice Clarity"), values: { band4: -6, band5: -4, band10: -2, band11: -2, band21: 3, band22: 3, band23: 3, band24: 2 } }],
        scientificFilter: [{ name: qsTr("Steep Low Pass 8 kHz"), values: { type: 3, mode: 0, order: 8, cutoff: 8000 } },
                           { name: qsTr("Butterworth High Pass 100 Hz"), values: { type: 1, mode: 1, order: 4, cutoff: 100 } },
                           { name: qsTr("Voice Band"), values: { type: 2, mode: 2, order: 4, cutoff: 300, highCutoff: 3400 } }],
        fftFilter: [{ name: qsTr("Remove Lows"), values: { point1: -60, point2: -40, point3: -6 } },
                    { name: qsTr("Remove Highs"), values: { point7: -20, point8: -60 } },
                    { name: qsTr("Telephone"), values: { point1: -60, point2: -60, point3: -30, point7: -40, point8: -60 } }],
        vocalEnhancer: [{ name: qsTr("Low Tone"), values: { mode: 0 } }, { name: qsTr("High Tone"), values: { mode: 1 } }, { name: qsTr("Music"), values: { mode: 2 } }],
        pannerAmbisonics: [{ name: qsTr("Front Left"), values: { pan: 45, elevation: 0 } }, { name: qsTr("Behind"), values: { pan: 180, elevation: 0 } },
                           { name: qsTr("Overhead"), values: { pan: 0, elevation: 70 } }],
        binauralizer: [{ name: qsTr("Turn Left"), values: { pan: 90, tilt: 0, roll: 0 } }, { name: qsTr("Turn Right"), values: { pan: -90, tilt: 0, roll: 0 } },
                       { name: qsTr("Look Up"), values: { pan: 0, tilt: 45, roll: 0 } }]
    })
    // The built-in presets (audiopresets.cpp) and this editor's own, by name.
    function presetList(kind) {
        const list = audioTap.presets(kind)
        for (const p of (presets[kind] || []))
            if (!list.some(q => q.name === p.name))
                list.push(p)
        return list.concat(userPresets(kind))
    }
    // Every value at once, as one undo step: (Default) puts them all back.
    function applyPreset(values) {
        const all = {}
        for (const p of fx.params)
            all[p.key] = values === null ? p.defaultValue : (values[p.key] !== undefined ? values[p.key] : p.value)
        for (const s of fx.strings || [])
            if (values === null || values[s.key] !== undefined)
                all[s.key] = values === null ? s.defaultValue : values[s.key]
        if (clipId)
            timeline.setParams(clipId, effectIndex, all, program.position, qsTr("Apply Preset"))
        else
            timeline.setTrackEffectParams(track, slot, all, qsTr("Apply Preset"))
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            spacing: 8
            IconButton {
                icon: "power"
                checked: editor.fx ? editor.fx.enabled : false
                tip: qsTr("Turn the effect on or off")
                onClicked: editor.toggleEnabled()
            }
            // A clip's editor switches between the clip's effects.
            PComboBox {
                objectName: "clipFxBox"
                visible: editor.clipId > 0
                Layout.preferredWidth: 160
                boxed: true
                readonly property var list: editor.clipId ? (timeline.clip(editor.clipId).effects || []) : []
                model: list.map(e => e.name)
                currentIndex: list.findIndex(e => e.index === editor.effectIndex)
                onActivated: (i) => editor.showClip(editor.clipId, list[i].index)
            }
            Row {
                spacing: 2
                Repeater {
                    model: ["a", "b"]
                    PButton {
                        required property string modelData
                        objectName: "ab" + modelData.toUpperCase()
                        compact: true
                        checkable: true
                        checked: editor.abSlot === modelData
                        text: modelData.toUpperCase()
                        implicitWidth: 26
                        onClicked: { editor.switchAb(modelData); checked = Qt.binding(() => editor.abSlot === modelData) }
                    }
                }
                PButton {
                    compact: true
                    text: editor.abSlot === "a" ? qsTr("A→B") : qsTr("B→A")
                    implicitWidth: 44
                    onClicked: editor.copyAb()
                }
            }
            Text { text: qsTr("Presets:"); color: Style.textDim; font.pixelSize: Style.body }
            PComboBox {
                Layout.fillWidth: true
                boxed: true
                objectName: "fxPresetBox"
                readonly property var list: [{ name: qsTr("(Default)"), values: null }].concat(editor.presetList(editor.type))
                model: list.map(p => p.user ? "★ " + p.name : p.name)
                onActivated: (index) => editor.applyPreset(list[index].values)
            }
            IconButton {
                objectName: "fxPresetMenu"
                icon: "more"
                iconSize: 14
                tip: qsTr("Save or delete your presets")
                onClicked: userPresetMenu.popup()
            }
            PMenu {
                id: userPresetMenu
                PMenuItem {
                    text: qsTr("Save Preset…")
                    onTriggered: presetPrompt.ask(qsTr("Save Preset"), "", (text) => editor.saveUserPreset(text))
                }
                PMenu {
                    title: qsTr("Delete Preset")
                    enabled: editor.userPresets(editor.type).length > 0
                    Repeater {
                        model: editor.userPresets(editor.type)
                        PMenuItem {
                            required property var modelData
                            text: modelData.name
                            onTriggered: editor.deleteUserPreset(modelData.name)
                        }
                    }
                }
            }
        }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 10
            Layout.rightMargin: 10
            sourceComponent: editor.type === "denoise" ? denoisePanel : editor.type === "multiband" ? multibandPanel
                           : editor.type === "compressor" ? dpPanel
                           : editor.eqType ? eqPanel : editor.meterType ? loudnessPanel
                           : editor.dynamicsType ? dynamicsPanel : genericPanel
        }
        Text {
            objectName: "fxInOut"
            Layout.margins: 8
            text: editor.ioText
            color: Style.textDim
            font.pixelSize: Style.small
        }
    }

    // ---- Spectrum ----------------------------------------------------------------------
    // A live spectrum on a log frequency axis (20 Hz to 20 kHz) and a dB axis
    // (0 to -80), filled per band when `colors` are given.
    component Spectrum: Item {
        id: graph
        property var levels: editor.spectrum
        property var crossovers: []   // Hz
        property var colors: []       // one per band (crossovers.length + 1)
        property color fill: "#3d8a5b"
        property var thresholds: []   // dB per band, drawn as draggable lines when given
        signal crossoverMoved(int index, real hz)
        signal thresholdMoved(int index, real db)
        function xOf(hz) { return width * Math.log(hz / 20) / Math.log(1000) }
        function hzAt(x) { return 20 * Math.pow(1000, Math.max(0, Math.min(1, x / width))) }
        function yOf(dbValue) { return height * Math.max(0, Math.min(1, -dbValue / 80)) }
        onLevelsChanged: canvas.requestPaint()
        onWidthChanged: canvas.requestPaint()
        Rectangle { anchors.fill: parent; color: Style.gray(0.078); border.color: Style.line }
        Canvas {
            id: canvas
            anchors.fill: parent
            renderStrategy: Canvas.Cooperative
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.strokeStyle = "#262626"
                ctx.lineWidth = 1
                for (const hz of [30, 40, 60, 100, 200, 300, 500, 1000, 2000, 3000, 4000, 6000, 10000, 20000]) {
                    const x = Math.round(graph.xOf(hz)) + 0.5
                    ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                }
                for (let d = -10; d > -80; d -= 10) {
                    const y = Math.round(graph.yOf(d)) + 0.5
                    ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                }
                const levels = graph.levels
                if (!levels || levels.length < 2)
                    return
                const bands = Math.max(1, graph.colors.length)
                for (let b = 0; b < bands; ++b) {
                    const lo = b === 0 ? 20 : graph.crossovers[b - 1], hi = b === bands - 1 ? 20000 : graph.crossovers[b]
                    ctx.fillStyle = graph.colors.length ? graph.colors[b] : graph.fill
                    ctx.globalAlpha = 0.75
                    ctx.beginPath()
                    ctx.moveTo(graph.xOf(lo), height)
                    for (let i = 0; i < levels.length; ++i) {
                        const hz = 20 * Math.pow(1000, (i + 0.5) / levels.length)
                        if (hz < lo || hz > hi)
                            continue
                        ctx.lineTo(graph.xOf(hz), graph.yOf(levels[i]))
                    }
                    ctx.lineTo(graph.xOf(hi), height)
                    ctx.closePath()
                    ctx.fill()
                }
                ctx.globalAlpha = 1
            }
        }
        Repeater {
            model: graph.crossovers.length
            Rectangle {
                required property int index
                x: graph.xOf(graph.crossovers[index]) - 1
                width: 2
                height: graph.height
                color: crossMouse.containsMouse || crossMouse.pressed ? "white" : "#b0b0b0"
                MouseArea {
                    id: crossMouse
                    x: -4
                    width: 10
                    height: parent.height
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SizeHorCursor
                    onPositionChanged: (e) => { if (pressed) graph.crossoverMoved(index, Math.round(graph.hzAt(mapToItem(graph, e.x, 0).x))) }
                }
            }
        }
        // A band's threshold: a line across the band, dragged up and down.
        Repeater {
            model: graph.thresholds.length
            Rectangle {
                required property int index
                readonly property real lo: index === 0 ? 20 : graph.crossovers[index - 1]
                readonly property real hi: index === graph.thresholds.length - 1 ? 20000 : graph.crossovers[index]
                x: graph.xOf(lo) + 2
                width: Math.max(4, graph.xOf(hi) - graph.xOf(lo) - 4)
                y: graph.yOf(graph.thresholds[index]) - 1
                height: 2
                color: threshMouse.containsMouse || threshMouse.pressed ? "white" : (graph.colors[index] || "#d0d0d0")
                MouseArea {
                    id: threshMouse
                    y: -4
                    width: parent.width
                    height: 10
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SizeVerCursor
                    onPositionChanged: (e) => {
                        if (!pressed)
                            return
                        const y = mapToItem(graph, 0, e.y).y
                        graph.thresholdMoved(index, Math.round(-80 * Math.max(0, Math.min(1, y / graph.height)) * 10) / 10)
                    }
                }
                Text {
                    anchors { left: parent.left; bottom: parent.top; leftMargin: 2 }
                    visible: threshMouse.containsMouse || threshMouse.pressed
                    text: graph.thresholds[parent.index].toFixed(1) + " dB"
                    color: "white"
                    font.pixelSize: 9
                }
            }
        }
        // Axis labels: Hz under, dB on the right.
        Repeater {
            model: [["Hz", 20], ["30", 30], ["40", 40], ["60", 60], ["100", 100], ["200", 200], ["300", 300], ["500", 500], ["1k", 1000],
                    ["2k", 2000], ["3k", 3000], ["4k", 4000], ["6k", 6000], ["10k", 10000], ["20k", 20000]]
            Text {
                required property var modelData
                x: Math.max(0, graph.xOf(modelData[1]) - width / 2)
                y: graph.height + 2
                text: modelData[0]
                color: Style.textFaint
                font.pixelSize: 9
            }
        }
        Repeater {
            model: graph.height > 180 ? [0, -10, -20, -30, -40, -50, -60, -70, -80] : [0, -20, -40, -60, -80]
            Text {
                required property real modelData
                x: graph.width + 4
                y: graph.yOf(modelData) - 6
                text: modelData === 0 ? "dB" : modelData
                color: Style.textFaint
                font.pixelSize: 9
            }
        }
    }

    // A small vertical meter (dB, 0 to -60).
    component DbMeter: Rectangle {
        id: dbMeter
        property real level: -90
        width: 6
        color: "#0b0b0b"
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: parent.height * Math.max(0, Math.min(1, 1 + dbMeter.level / 60))
            gradient: Gradient {
                GradientStop { position: 0.0; color: "#e8c341" }
                GradientStop { position: 0.25; color: "#4cbf5c" }
                GradientStop { position: 1.0; color: "#2d8a3f" }
            }
        }
    }

    // A gain fader with a meter beside it, as the editors' Output Gain.
    component GainFader: ColumnLayout {
        id: gainFader
        property string key
        property real from: -18
        property real to: 18
        property var levels: [-90, -90]
        spacing: 4
        RowLayout {
            Layout.fillHeight: true
            spacing: 6
            Slider {
                id: gainSlider
                orientation: Qt.Vertical
                Layout.fillHeight: true
                from: gainFader.from
                to: gainFader.to
                value: editor.value(gainFader.key)
                onMoved: editor.set(gainFader.key, Math.round(value * 10) / 10)
                handle: Rectangle {
                    x: gainSlider.leftPadding + gainSlider.availableWidth / 2 - width / 2
                    y: gainSlider.topPadding + gainSlider.visualPosition * (gainSlider.availableHeight - height)
                    width: 12; height: 12; radius: 6
                    color: gainSlider.pressed ? "white" : "#cfcfcf"
                }
                background: Rectangle {
                    x: gainSlider.leftPadding + gainSlider.availableWidth / 2 - 1
                    width: 2
                    height: gainSlider.availableHeight
                    y: gainSlider.topPadding
                    color: "#3a3a3a"
                }
                TapHandler { onDoubleTapped: editor.set(gainFader.key, 0) }
            }
            DbMeter { Layout.fillHeight: true; level: gainFader.levels[0] }
            DbMeter { Layout.fillHeight: true; level: gainFader.levels[1] }
        }
        RowLayout {
            spacing: 4
            Text { text: qsTr("Gain:"); color: Style.textDim; font.pixelSize: Style.small }
            HotNumber {
                value: editor.value(gainFader.key)
                from: gainFader.from; to: gainFader.to; decimals: 1; step: 0.1; suffix: " dB"
                onEdited: (v) => editor.set(gainFader.key, v)
            }
        }
    }

    // ---- DeNoise -------------------------------------------------------------------------
    Component {
        id: denoisePanel
        RowLayout {
            spacing: 14
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 10
                Spectrum {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.rightMargin: 24
                    Layout.bottomMargin: 14
                }
                RowLayout {
                    spacing: 6
                    Text { text: qsTr("Processing Focus:"); color: Style.textDim; font.pixelSize: Style.body }
                    // All, lower, middle, low and high, higher: drawn as their curves.
                    Repeater {
                        model: [{ tip: qsTr("Focus on all frequencies"), path: "M2 9 H22" },
                                { tip: qsTr("Focus on lower frequencies"), path: "M2 4 H9 C12 4 12 14 15 14 H22" },
                                { tip: qsTr("Focus on middle frequencies"), path: "M2 14 C8 14 8 4 12 4 C16 4 16 14 22 14" },
                                { tip: qsTr("Focus on low and high frequencies"), path: "M2 4 C8 4 8 14 12 14 C16 14 16 4 22 4" },
                                { tip: qsTr("Focus on higher frequencies"), path: "M2 14 H9 C12 14 12 4 15 4 H22" }]
                        Rectangle {
                            required property var modelData
                            required property int index
                            width: 30
                            height: 22
                            radius: 3
                            color: editor.value("focus") === index ? Qt.alpha(Style.accent, 0.25) : focusMouse.containsMouse ? Style.hover : "transparent"
                            Canvas {
                                anchors.centerIn: parent
                                width: 24; height: 18
                                property bool on: editor.value("focus") === index
                                onOnChanged: requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.reset()
                                    ctx.strokeStyle = on ? Style.accent : "#cfcfcf"
                                    ctx.lineWidth = 2
                                    ctx.path = modelData.path
                                    ctx.stroke()
                                }
                            }
                            MouseArea { id: focusMouse; anchors.fill: parent; hoverEnabled: true; onClicked: editor.set("focus", index) }
                            PTip { text: modelData.tip; visible: focusMouse.containsMouse }
                        }
                    }
                }
                RowLayout {
                    spacing: 8
                    Text { text: qsTr("Amount:"); color: Style.textDim; font.pixelSize: Style.body }
                    Item {
                        Layout.fillWidth: true
                        height: 30
                        PSlider {
                            id: amountSlider
                            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                            from: 0; to: 100
                            value: editor.value("amount")
                            onMoved: editor.set("amount", Math.round(value))
                        }
                        Repeater {
                            model: [0, 50, 100]
                            Text {
                                required property real modelData
                                x: amountSlider.leftPadding + (amountSlider.availableWidth - 11) * modelData / 100 + 5.5 - width / 2
                                y: 0
                                text: modelData
                                color: Style.textFaint
                                font.pixelSize: 9
                            }
                        }
                    }
                    HotNumber {
                        value: editor.value("amount")
                        from: 0; to: 100; decimals: 0; suffix: " %"
                        onEdited: (v) => editor.set("amount", v)
                    }
                }
            }
            ColumnLayout {
                Layout.preferredWidth: 130
                Layout.fillHeight: true
                spacing: 8
                PCheckBox {
                    text: qsTr("Output Noise Only")
                    checked: editor.value("noiseOnly") >= 0.5
                    onToggled: editor.set("noiseOnly", checked ? 1 : 0)
                }
                GainFader {
                    Layout.fillHeight: true
                    Layout.alignment: Qt.AlignHCenter
                    key: "gain"
                    from: -24; to: 24
                    levels: editor.outputLevels
                }
            }
        }
    }

    // ---- Multiband Compressor ----------------------------------------------------------
    Component {
        id: multibandPanel
        ColumnLayout {
            id: mb
            spacing: 8
            readonly property var bandColors: ["#2f7d95", "#c8811f", "#6e9a2c", "#9a43a8"]
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 210
                spacing: 12
                Spectrum {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.rightMargin: 24
                    Layout.bottomMargin: 14
                    crossovers: [editor.value("low"), editor.value("mid"), editor.value("high")]
                    colors: mb.bandColors
                    thresholds: [editor.value("thresh1"), editor.value("thresh2"), editor.value("thresh3"), editor.value("thresh4")]
                    onThresholdMoved: (index, db) => editor.setBand("thresh", index + 1, db)
                    onCrossoverMoved: (index, hz) => {
                        const keys = ["low", "mid", "high"]
                        const limits = [[20, editor.value("mid") - 10], [editor.value("low") + 10, editor.value("high") - 10], [editor.value("mid") + 10, 18000]]
                        editor.set(keys[index], Math.max(limits[index][0], Math.min(limits[index][1], hz)))
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: 110
                    Layout.fillHeight: true
                    Text { text: qsTr("Output Gain"); color: Style.textDim; font.pixelSize: Style.small }
                    GainFader { Layout.fillHeight: true; Layout.minimumHeight: 150; key: "output"; levels: editor.outputLevels }
                }
            }
            RowLayout {
                spacing: 8
                Text { text: qsTr("Crossover:"); color: Style.textDim; font.pixelSize: Style.body }
                Repeater {
                    model: [["low", qsTr("Low:")], ["mid", qsTr("Mid:")], ["high", qsTr("High:")]]
                    RowLayout {
                        required property var modelData
                        spacing: 3
                        Text { text: modelData[1]; color: Style.textDim; font.pixelSize: Style.body }
                        HotNumber {
                            value: editor.value(modelData[0])
                            from: editor.param(modelData[0]) ? editor.param(modelData[0]).min : 20
                            to: editor.param(modelData[0]) ? editor.param(modelData[0]).max : 20000
                            decimals: 0; step: 5; suffix: " Hz"
                            onEdited: (v) => editor.set(modelData[0], v)
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 6
                Repeater {
                    model: 4
                    Rectangle {
                        id: band
                        required property int index
                        readonly property string n: String(index + 1)
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        color: Style.panelAlt
                        border.color: Style.line
                        function setBand(key, v) { editor.setBand(key, index + 1, v) }
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 4
                            spacing: 4
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 20
                                color: mb.bandColors[band.index]
                                opacity: editor.value("bypass" + band.n) >= 0.5 ? 0.4 : 1
                                Row {
                                    anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter }
                                    spacing: 1
                                    IconButton { implicitWidth: 18; height: 16; text: "S"; flat: false; checked: editor.value("solo" + band.n) >= 0.5; tip: qsTr("Solo Band"); onClicked: editor.set("solo" + band.n, checked ? 0 : 1) }
                                    IconButton { implicitWidth: 18; height: 16; text: "B"; flat: false; checked: editor.value("bypass" + band.n) >= 0.5; tip: qsTr("Bypass Band"); onClicked: editor.set("bypass" + band.n, checked ? 0 : 1) }
                                }
                            }
                            RowLayout {
                                Layout.fillHeight: true
                                Layout.alignment: Qt.AlignHCenter
                                spacing: 6
                                // Level in the band and its gain reduction.
                                DbMeter {
                                    Layout.fillHeight: true
                                    level: {
                                        const s = editor.spectrum
                                        if (!s || !s.length)
                                            return -90
                                        const lo = band.index === 0 ? 20 : editor.value(["low", "mid", "high"][band.index - 1])
                                        const hi = band.index === 3 ? 20000 : editor.value(["low", "mid", "high"][band.index])
                                        let peak = -90
                                        for (let i = 0; i < s.length; ++i) {
                                            const hz = 20 * Math.pow(1000, (i + 0.5) / s.length)
                                            if (hz >= lo && hz < hi)
                                                peak = Math.max(peak, s[i])
                                        }
                                        return peak
                                    }
                                }
                                Slider {
                                    id: threshSlider
                                    orientation: Qt.Vertical
                                    Layout.fillHeight: true
                                    from: -60; to: 0
                                    value: editor.value("thresh" + band.n)
                                    onMoved: band.setBand("thresh", Math.round(value * 10) / 10)
                                    handle: Rectangle {
                                        x: threshSlider.leftPadding + threshSlider.availableWidth / 2 - width / 2
                                        y: threshSlider.topPadding + threshSlider.visualPosition * (threshSlider.availableHeight - height)
                                        width: 12; height: 12; radius: 6
                                        color: threshSlider.pressed ? "white" : "#cfcfcf"
                                    }
                                    background: Rectangle {
                                        x: threshSlider.leftPadding + threshSlider.availableWidth / 2 - 1
                                        y: threshSlider.topPadding
                                        width: 2; height: threshSlider.availableHeight
                                        color: "#3a3a3a"
                                    }
                                }
                                // Gain reduction, hanging down from the top.
                                Rectangle {
                                    Layout.fillHeight: true
                                    width: 6
                                    color: "#0b0b0b"
                                    Rectangle {
                                        width: parent.width
                                        height: parent.height * Math.min(1, (editor.reduction[band.index] || 0) / 24)
                                        color: "#e8c341"
                                    }
                                }
                            }
                            GridLayout {
                                columns: 2
                                rowSpacing: 0
                                columnSpacing: 4
                                Layout.alignment: Qt.AlignHCenter
                                Repeater {
                                    model: [["thresh", qsTr("Thresh:"), " dB", 1], ["gain", qsTr("Gain:"), " dB", 1], ["ratio", qsTr("Ratio:"), ":1", 1],
                                            ["attack", qsTr("Attack:"), " ms", 0], ["release", qsTr("Release:"), " ms", 0]]
                                    Item {
                                        id: cell
                                        required property var modelData
                                        Layout.columnSpan: 2
                                        implicitWidth: 112
                                        implicitHeight: 18
                                        Text { anchors.right: number.left; anchors.rightMargin: 4; anchors.verticalCenter: parent.verticalCenter; text: cell.modelData[1]; color: Style.textDim; font.pixelSize: Style.small }
                                        HotNumber {
                                            id: number
                                            x: 58
                                            anchors.verticalCenter: parent.verticalCenter
                                            readonly property var def: editor.param(cell.modelData[0] + band.n)
                                            value: editor.value(cell.modelData[0] + band.n)
                                            from: def ? def.min : 0; to: def ? def.max : 100
                                            decimals: cell.modelData[3]; suffix: cell.modelData[2]
                                            step: def ? def.step : 1
                                            onEdited: (v) => band.setBand(cell.modelData[0], v)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                // Limiter and options.
                ColumnLayout {
                    Layout.preferredWidth: 126
                    Layout.fillHeight: true
                    spacing: 3
                    Text { text: qsTr("Limiter"); color: Style.textDim; font.pixelSize: Style.small }
                    IconButton {
                        implicitWidth: 22; text: "B"; flat: false
                        checked: editor.value("limitBypass") >= 0.5
                        tip: qsTr("Bypass Limiter")
                        onClicked: editor.set("limitBypass", checked ? 0 : 1)
                    }
                    Repeater {
                        model: [["limitThresh", qsTr("Thresh:"), " dB", 1], ["margin", qsTr("Margin:"), " dB", 1],
                                ["limitAttack", qsTr("Attack:"), " ms", 0], ["limitRelease", qsTr("Release:"), " ms", 0]]
                        RowLayout {
                            required property var modelData
                            spacing: 4
                            Text { Layout.preferredWidth: 52; horizontalAlignment: Text.AlignRight; text: modelData[1]; color: Style.textDim; font.pixelSize: Style.small }
                            HotNumber {
                                readonly property var def: editor.param(modelData[0])
                                value: editor.value(modelData[0])
                                from: def ? def.min : 0; to: def ? def.max : 100
                                decimals: modelData[3]; suffix: modelData[2]; step: def ? def.step : 1
                                onEdited: (v) => editor.set(modelData[0], v)
                            }
                        }
                    }
                    Text { Layout.topMargin: 8; text: qsTr("Options"); color: Style.textDim; font.pixelSize: Style.small }
                    PCheckBox { text: qsTr("Spectrum on Input"); checked: editor.value("spectrumInput") >= 0.5; onToggled: editor.set("spectrumInput", checked ? 1 : 0) }
                    PCheckBox { text: qsTr("Brickwall Limiter"); checked: editor.value("brickwall") >= 0.5; onToggled: editor.set("brickwall", checked ? 1 : 0) }
                    PCheckBox { text: qsTr("Link Band Controls"); checked: editor.value("link") >= 0.5; onToggled: editor.set("link", checked ? 1 : 0) }
                    Item { Layout.fillHeight: true }
                }
            }
        }
    }

    Component { id: eqPanel; EqEditorPanel { host: editor } }
    Component { id: dpPanel; DynamicsProcessingPanel { host: editor } }
    Component { id: loudnessPanel; LoudnessPanel { host: editor } }

    // ---- Dynamics: transfer curve with a live dot, gain reduction history, controls ----
    Component {
        id: dynamicsPanel
        ColumnLayout {
            spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 170
                Layout.maximumHeight: 170
                spacing: 12
                // Input dB across, output dB up, both -60 to +6.
                Item {
                    id: curve
                    objectName: "dynamicsCurve"
                    Layout.preferredWidth: height
                    Layout.fillHeight: true
                    readonly property var inputs: Array.from({ length: 67 }, (_, i) => -60 + i)
                    readonly property var outputs: editor.fx ? audioTap.transfer(editor.type, editor.valueMap(), inputs) : []
                    readonly property real liveIn: Math.max(editor.inputLevels[0], editor.inputLevels[1])
                    readonly property real liveOut: {
                        const o = audioTap.transfer(editor.type, editor.valueMap(), [liveIn])
                        return o.length ? o[0] : -90
                    }
                    function xOf(db) { return width * Math.max(0, Math.min(1, (db + 60) / 66)) }
                    function yOf(db) { return height * (1 - Math.max(0, Math.min(1, (db + 60) / 66))) }
                    onOutputsChanged: curveCanvas.requestPaint()
                    onWidthChanged: curveCanvas.requestPaint()
                    Rectangle { anchors.fill: parent; color: Style.gray(0.078); border.color: Style.line }
                    Canvas {
                        id: curveCanvas
                        anchors.fill: parent
                        renderStrategy: Canvas.Cooperative
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            ctx.strokeStyle = "#262626"
                            ctx.lineWidth = 1
                            for (let d = -54; d <= 0; d += 6) {
                                const x = Math.round(curve.xOf(d)) + 0.5, y = Math.round(curve.yOf(d)) + 0.5
                                ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                                ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                            }
                            ctx.strokeStyle = "#4a4a4a"
                            ctx.beginPath(); ctx.moveTo(curve.xOf(-60), curve.yOf(-60)); ctx.lineTo(curve.xOf(6), curve.yOf(6)); ctx.stroke()
                            const out = curve.outputs
                            if (!out.length)
                                return
                            ctx.strokeStyle = "#e8c341"
                            ctx.lineWidth = 2
                            ctx.beginPath()
                            for (let i = 0; i < out.length; ++i) {
                                const x = curve.xOf(curve.inputs[i]), y = curve.yOf(out[i])
                                if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                            }
                            ctx.stroke()
                        }
                    }
                    Rectangle {
                        visible: curve.liveIn > -60
                        width: 8; height: 8; radius: 4
                        x: curve.xOf(curve.liveIn) - 4
                        y: curve.yOf(curve.liveOut) - 4
                        color: "white"
                    }
                    Text { x: 4; y: 2; text: qsTr("Out"); color: Style.textFaint; font.pixelSize: 9 }
                    Text { anchors { right: parent.right; bottom: parent.bottom; margins: 3 } text: qsTr("In"); color: Style.textFaint; font.pixelSize: 9 }
                }
                // Gain reduction over the last ten seconds, hanging from the top (0 to 24 dB).
                Item {
                    id: history
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    readonly property var values: editor.reductionHistory
                    onValuesChanged: historyCanvas.requestPaint()
                    Rectangle { anchors.fill: parent; color: Style.gray(0.078); border.color: Style.line }
                    Canvas {
                        id: historyCanvas
                        anchors.fill: parent
                        renderStrategy: Canvas.Cooperative
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            ctx.strokeStyle = "#262626"
                            for (let d = 6; d < 24; d += 6) {
                                const y = Math.round(height * d / 24) + 0.5
                                ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                            }
                            const v = history.values
                            if (!v.length)
                                return
                            const step = width / 149
                            const x0 = width - (v.length - 1) * step
                            ctx.fillStyle = "#e8c341"
                            ctx.globalAlpha = 0.6
                            ctx.beginPath()
                            ctx.moveTo(x0, 0)
                            for (let i = 0; i < v.length; ++i)
                                ctx.lineTo(x0 + i * step, height * Math.min(1, Math.max(0, v[i]) / 24))
                            ctx.lineTo(width, 0)
                            ctx.closePath()
                            ctx.fill()
                        }
                    }
                    Text { anchors { left: parent.left; bottom: parent.bottom; margins: 3 } text: qsTr("Gain Reduction"); color: Style.textFaint; font.pixelSize: 9 }
                    Text {
                        anchors { right: parent.right; top: parent.top; margins: 3 }
                        text: (editor.reduction[0] || 0).toFixed(1) + " dB"
                        color: Style.textDim
                        font.pixelSize: Style.small
                    }
                }
            }
            RowLayout {
                visible: editor.type === "noiseGate"
                spacing: 8
                PButton {
                    text: qsTr("Set Threshold from Noise Floor")
                    enabled: !isNaN(editor.noiseFloor())
                    onClicked: editor.setGateFromNoise()
                }
                Text {
                    text: isNaN(editor.noiseFloor()) ? qsTr("Play the track for a few seconds to measure its noise floor.")
                                                     : qsTr("Noise floor: %1 dB").arg(editor.noiseFloor().toFixed(1))
                    color: Style.textDim
                    font.pixelSize: Style.small
                }
            }
            Loader {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 120
                sourceComponent: genericPanel
            }
        }
    }

    // ---- Every other effect: its controls in rows -------------------------------------
    Component {
        id: genericPanel
        Flickable {
            WheelScroller {}
            clip: true
            contentHeight: rows.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            Column {
                id: rows
                width: parent.width
                spacing: 4
                // DeHummer on a clip: learn the hum's base and harmonics from
                // the In/Out range (or the clip), as Get Noise Profile does.
                RowLayout {
                    objectName: "learnHumRow"
                    visible: editor.type === "dehummer" && editor.clipId > 0
                    width: rows.width
                    height: visible ? 24 : 0
                    spacing: 8
                    property string note: ""
                    PButton {
                        objectName: "learnHum"
                        implicitHeight: 20
                        text: qsTr("Learn Hum")
                        onClicked: {
                            const seconds = timeline.captureNoiseProfile(editor.clipId, editor.effectIndex)
                            parent.note = seconds > 0 ? qsTr("Learnt from %1 s").arg(seconds.toFixed(1))
                                                      : qsTr("No hum found: set In/Out over a part with hum")
                        }
                    }
                    Text { Layout.fillWidth: true; text: parent.note; color: Style.textDim; font.pixelSize: Style.small; elide: Text.ElideRight }
                }
                // Spectral repair: the input spectrum, and over it the gain
                // each band gets right now (0 dB at the top line).
                Canvas {
                    objectName: "gainMask"
                    visible: editor.spectralType
                    width: rows.width
                    height: visible ? 110 : 0
                    readonly property var mask: editor.maskDb
                    onMaskChanged: if (visible) requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = "#0b0b0b"
                        ctx.fillRect(0, 0, width, height)
                        const zero = 12, yMask = (db) => zero + (height - zero - 2) * Math.min(1, -Math.min(0, db) / 48)
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "9px '" + Style.font + "'"
                        for (const [hz, label] of [[100, "100"], [1000, "1k"], [10000, "10k"]]) {
                            const x = Math.log(hz / 20) / Math.log(1000) * width
                            ctx.fillRect(x, 0, 1, height)
                            ctx.fillText(label, x + 2, height - 3)
                        }
                        ctx.fillText(qsTr("Gain applied (0 to -48 dB)"), 3, 9)
                        ctx.fillRect(0, zero, width, 1)
                        const spec = editor.inputSpectrum, m = mask
                        if (spec.length > 1) {
                            ctx.beginPath()
                            ctx.moveTo(0, height)
                            for (let i = 0; i < spec.length; ++i)
                                ctx.lineTo((i + 0.5) / spec.length * width, height * (1 - Math.max(0, Math.min(1, (spec[i] + 90) / 90))))
                            ctx.lineTo(width, height)
                            ctx.closePath()
                            ctx.fillStyle = Qt.rgba(0.6, 0.6, 0.6, 0.25)
                            ctx.fill()
                        }
                        if (m.length > 1) {
                            ctx.strokeStyle = Style.accent
                            ctx.lineWidth = 2
                            ctx.beginPath()
                            for (let i = 0; i < m.length; ++i) {
                                const x = (i + 0.5) / m.length * width
                                if (i === 0) ctx.moveTo(x, yMask(m[i])); else ctx.lineTo(x, yMask(m[i]))
                            }
                            ctx.stroke()
                        }
                    }
                }
                // Noise Reduction: the captured noise print over frequency.
                Canvas {
                    id: printCanvas
                    objectName: "noisePrint"
                    readonly property string profile: {
                        if (editor.type !== "noiseReduction" || !editor.fx || !editor.fx.strings)
                            return ""
                        const s = editor.fx.strings.find(s => s.key === "profile")
                        return s && s.value ? String(s.value) : ""
                    }
                    readonly property var curve: profile !== "" ? audioTap.noiseProfileCurve(profile, 160) : []
                    visible: curve.length > 0
                    width: rows.width
                    height: visible ? 100 : 0
                    onCurveChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = "#0b0b0b"
                        ctx.fillRect(0, 0, width, height)
                        const c = curve
                        if (c.length < 2)
                            return
                        const top = Math.max(...c), bottom = top - 60
                        const yOf = (db) => height * (1 - Math.max(0, Math.min(1, (db - bottom) / 60)))
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "9px '" + Style.font + "'"
                        for (const [hz, label] of [[100, "100"], [1000, "1k"], [10000, "10k"]]) {
                            const x = Math.log(hz / 20) / Math.log(1000) * width
                            ctx.fillRect(x, 0, 1, height)
                            ctx.fillText(label, x + 2, height - 3)
                        }
                        ctx.fillText(qsTr("Noise print"), 3, 11)
                        ctx.beginPath()
                        ctx.moveTo(0, height)
                        for (let i = 0; i < c.length; ++i)
                            ctx.lineTo(i / (c.length - 1) * width, yOf(c[i]))
                        ctx.lineTo(width, height)
                        ctx.closePath()
                        ctx.fillStyle = Qt.rgba(0.35, 0.55, 0.95, 0.45)
                        ctx.fill()
                    }
                }
                // Reverbs: the measured energy decay (the effect run on an
                // impulse), with the -60 dB line where RT60 is read.
                Canvas {
                    id: decayCanvas
                    objectName: "reverbDecay"
                    readonly property bool shown: ["reverb", "plateReverb", "springReverb", "gatedReverb", "shimmerReverb", "audacityReverb",
                                                   "surroundReverb", "convolutionReverb", "reverbLegacy"].includes(editor.type)
                    visible: shown
                    width: rows.width
                    height: shown ? 120 : 0
                    readonly property real span: Math.min(12, Math.max(1.5, (editor.value("decay") > 50 ? editor.value("decay") / 1000 : editor.value("decay") || 2) * 1.6))
                    property var curve: []
                    // Measured off the UI's back: at most every 150 ms while a slider moves.
                    Timer { id: decayMeasure; interval: 150; onTriggered: decayCanvas.curve = audioTap.decayCurve(editor.type, editor.valueMap(), decayCanvas.span, 120) }
                    Connections { target: editor; function onFxChanged() { if (decayCanvas.shown) decayMeasure.restart() } }
                    onShownChanged: if (shown) decayMeasure.restart()
                    onCurveChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = "#0b0b0b"
                        ctx.fillRect(0, 0, width, height)
                        const yOf = (db) => Math.min(height, -db / 80 * height)
                        ctx.strokeStyle = Style.line
                        ctx.beginPath(); ctx.moveTo(0, yOf(-60)); ctx.lineTo(width, yOf(-60)); ctx.stroke()
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "9px '" + Style.font + "'"
                        ctx.fillText("-60 dB", 3, yOf(-60) - 3)
                        ctx.fillText(span.toFixed(1) + " s", width - 30, height - 3)
                        const c = curve
                        if (c.length < 2)
                            return
                        ctx.strokeStyle = Style.accent
                        ctx.lineWidth = 2
                        ctx.beginPath()
                        for (let i = 0; i < c.length; ++i) {
                            const x = i / (c.length - 1) * width, y = yOf(c[i])
                            if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                        }
                        ctx.stroke()
                        // RT60: where the curve crosses -60 dB.
                        const cross = c.findIndex(v => v <= -60)
                        if (cross > 0)
                            ctx.fillText(qsTr("RT60 %1 s").arg((cross / (c.length - 1) * span).toFixed(2)), 3, 12)
                    }
                }
                // Delays: where the repeats land and how loud, side by side
                // (left above the line, right below; both for mono taps).
                Canvas {
                    id: tapCanvas
                    objectName: "delayTaps"
                    readonly property bool shown: ["delay", "stereoDelay", "analogDelay", "multitapDelay", "audioEcho"].includes(editor.type)
                    visible: shown
                    width: rows.width
                    height: shown ? 120 : 0
                    property var taps: shown && editor.fx ? editor.delayTaps() : []
                    onTapsChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = "#0b0b0b"
                        ctx.fillRect(0, 0, width, height)
                        const list = taps
                        const span = Math.max(0.5, ...list.map(t => t.t)) * 1.05
                        const mid = height / 2
                        ctx.strokeStyle = Style.line
                        ctx.beginPath(); ctx.moveTo(0, mid); ctx.lineTo(width, mid); ctx.stroke()
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "9px '" + Style.font + "'"
                        for (let s = 0; s <= span; s += span > 4 ? 1 : span > 1.5 ? 0.5 : 0.1) {
                            const x = s / span * width
                            ctx.fillRect(x, mid - 2, 1, 4)
                        }
                        ctx.fillText(span.toFixed(1) + " s", width - 30, height - 3)
                        for (const tap of list) {
                            const x = tap.t / span * width
                            const h = Math.max(0, (tap.db + 60) / 60) * (mid - 6)
                            ctx.fillStyle = Style.accent
                            if (tap.side <= 0)
                                ctx.fillRect(x - 1, mid - h, 3, h)
                            if (tap.side >= 0)
                                ctx.fillRect(x - 1, mid, 3, h)
                        }
                    }
                }
                // Distortion: its waveshaper, output against input, with
                // the straight line it bends away from.
                Canvas {
                    id: shapeCanvas
                    objectName: "distortionCurve"
                    visible: editor.type === "distortion"
                    width: Math.min(rows.width, 260)
                    height: visible ? 160 : 0
                    property var curve: {
                        if (!visible || !editor.fx)
                            return []
                        const xs = []
                        for (let i = 0; i <= 128; ++i)
                            xs.push(-1 + i / 64)
                        return audioTap.waveshape("distortion", editor.valueMap(), xs)
                    }
                    onCurveChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = "#0b0b0b"
                        ctx.fillRect(0, 0, width, height)
                        const xOf = (v) => (v + 1) / 2 * width, yOf = (v) => height * (1 - (Math.max(-1.2, Math.min(1.2, v)) + 1.2) / 2.4)
                        ctx.strokeStyle = Style.line
                        ctx.lineWidth = 1
                        ctx.beginPath(); ctx.moveTo(0, yOf(0)); ctx.lineTo(width, yOf(0)); ctx.moveTo(xOf(0), 0); ctx.lineTo(xOf(0), height); ctx.stroke()
                        ctx.strokeStyle = Style.textFaint
                        ctx.beginPath(); ctx.moveTo(xOf(-1), yOf(-1)); ctx.lineTo(xOf(1), yOf(1)); ctx.stroke()
                        const c = curve
                        if (c.length < 2)
                            return
                        ctx.strokeStyle = Style.accent
                        ctx.lineWidth = 2
                        ctx.beginPath()
                        for (let i = 0; i < c.length; ++i) {
                            const x = xOf(-1 + i / 64), y = yOf(c[i])
                            if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                        }
                        ctx.stroke()
                    }
                }
                // Phaser: the response of its all-pass cascade at the
                // sweep's current point, so the notches move as it plays.
                Canvas {
                    id: phaserCanvas
                    objectName: "phaserNotches"
                    visible: editor.type === "phaser"
                    width: Math.min(rows.width, 320)
                    height: visible ? 140 : 0
                    property real lfo: 0
                    property real cornerHz: 0
                    property int notchCount: 0
                    Timer {
                        interval: 33
                        repeat: true
                        running: phaserCanvas.visible && editor.visible
                        onTriggered: {
                            const v = editor.valueMap()
                            phaserCanvas.lfo = (phaserCanvas.lfo + Math.max(0.01, v.rate || 0.3) * 0.033) % 1
                            phaserCanvas.requestPaint()
                        }
                    }
                    // |H| of the whole effect at hz: the cascade A^N inside
                    // the feedback loop, blended with the dry signal.
                    function response(v, a, hz) {
                        const fs = 48000, w = 2 * Math.PI * hz / fs
                        const cr = Math.cos(w), ci = -Math.sin(w)   // z^-1
                        // A = (a + z^-1) / (1 + a z^-1)
                        const nr = a + cr, ni = ci, dr = 1 + a * cr, di = a * ci
                        const dd = dr * dr + di * di
                        const ar = (nr * dr + ni * di) / dd, ai = (ni * dr - nr * di) / dd
                        let pr = 1, pi = 0
                        const stages = Math.max(1, Math.min(12, Math.round(v.stages || 1)))
                        for (let s = 0; s < stages; ++s) {
                            const r = pr * ar - pi * ai
                            pi = pr * ai + pi * ar
                            pr = r
                        }
                        const fb = Math.max(-0.95, Math.min(0.95, (v.feedback || 0) / 100))
                        const qr = 1 - fb * pr, qi = -fb * pi, qd = qr * qr + qi * qi
                        const tr = (pr * qr + pi * qi) / qd, ti = (pi * qr - pr * qi) / qd
                        const k = (v.intensity === undefined ? 100 : v.intensity) / 100
                        const mix = (v.mix === undefined ? 100 : v.mix) / 100
                        const hr = (1 + k * tr) / (1 + k), hi = k * ti / (1 + k)
                        const or_ = 1 - mix + mix * hr, oi = mix * hi
                        return Math.sqrt(or_ * or_ + oi * oi)
                    }
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = "#0b0b0b"
                        ctx.fillRect(0, 0, width, height)
                        if (!editor.fx)
                            return
                        const v = editor.valueMap()
                        const p = lfo + (v.startPhase || 0) / 360
                        const triangle = (v.wave || 0) >= 0.5
                        const wave = triangle ? 1 - Math.abs(2 * (p - Math.floor(p)) - 1) : 0.5 + 0.5 * Math.sin(2 * Math.PI * p)
                        const upper = Math.max(20, Math.min(21600, v.upper || 3000))
                        const hz = upper * Math.pow(2, -(v.depth || 0) / 100 * 5 * (1 - wave))
                        cornerHz = hz
                        const t = Math.tan(Math.PI * Math.min(hz, 21600) / 48000), a = (t - 1) / (t + 1)
                        const lo = Math.log(20), hi = Math.log(20000)
                        const xOf = (f) => (Math.log(f) - lo) / (hi - lo) * width
                        const yOf = (db) => height * (6 - Math.max(-36, Math.min(6, db))) / 42
                        ctx.strokeStyle = Style.line
                        ctx.lineWidth = 1
                        ctx.beginPath()
                        for (const f of [100, 1000, 10000]) { ctx.moveTo(xOf(f), 0); ctx.lineTo(xOf(f), height) }
                        ctx.moveTo(0, yOf(0)); ctx.lineTo(width, yOf(0))
                        ctx.stroke()
                        ctx.strokeStyle = Style.accent
                        ctx.lineWidth = 2
                        ctx.beginPath()
                        let prev = 0, falling = false, notches = 0
                        for (let i = 0; i <= width; i += 2) {
                            const f = Math.exp(lo + i / width * (hi - lo))
                            const g = response(v, a, f), db = 20 * Math.log(Math.max(1e-6, g)) / Math.LN10
                            if (i > 0 && db > prev && falling && prev < -6)
                                ++notches
                            if (i > 0)
                                falling = db < prev
                            prev = db
                            if (i === 0) ctx.moveTo(i, yOf(db)); else ctx.lineTo(i, yOf(db))
                        }
                        ctx.stroke()
                        notchCount = notches
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "10px '" + Style.font + "'"
                        ctx.fillText(Math.round(hz) + " Hz", 4, 12)
                    }
                }
                RowLayout {
                    objectName: "stereoCorrelation"
                    visible: editor.stereoType
                    width: rows.width
                    height: visible ? 26 : 0
                    spacing: 8
                    Text { Layout.preferredWidth: 140; text: qsTr("Correlation"); color: Style.text; font.pixelSize: Style.body }
                    Repeater {
                        model: [[qsTr("In"), 0], [qsTr("Out"), 1]]
                        RowLayout {
                            required property var modelData
                            readonly property real value: editor.correlation[modelData[1]] || 0
                            Layout.fillWidth: true
                            spacing: 4
                            Text { text: parent.modelData[0]; color: Style.textDim; font.pixelSize: Style.small }
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 8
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
                            Text { text: parent.value.toFixed(2); color: Style.text; font.pixelSize: Style.small; Layout.preferredWidth: 32 }
                        }
                    }
                }
                // Goniometer: the output's left/right as a Lissajous figure,
                // mono a vertical line, wide a cloud, out of phase sideways.
                Canvas {
                    id: goniometer
                    objectName: "goniometer"
                    visible: editor.stereoType
                    width: visible ? 150 : 0
                    height: visible ? 150 : 0
                    readonly property var points: editor.scopePoints
                    onPointsChanged: if (visible) requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = "#0b0b0b"
                        ctx.fillRect(0, 0, width, height)
                        const cx = width / 2, cy = height / 2, r = width / 2 - 4
                        ctx.strokeStyle = Style.line
                        ctx.lineWidth = 1
                        ctx.beginPath()
                        ctx.moveTo(cx, 0); ctx.lineTo(cx, height)
                        ctx.moveTo(0, cy); ctx.lineTo(width, cy)
                        ctx.moveTo(cx - r * 0.7, cy - r * 0.7); ctx.lineTo(cx + r * 0.7, cy + r * 0.7)
                        ctx.moveTo(cx + r * 0.7, cy - r * 0.7); ctx.lineTo(cx - r * 0.7, cy + r * 0.7)
                        ctx.stroke()
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "9px '" + Style.font + "'"
                        ctx.fillText("L", 4, 12)
                        ctx.fillText("R", width - 10, 12)
                        ctx.fillText("M", cx + 3, 10)
                        const p = points
                        ctx.fillStyle = Style.accent
                        ctx.globalAlpha = 0.6
                        for (let i = 0; i + 1 < p.length; i += 2)
                            ctx.fillRect(cx + Math.max(-1, Math.min(1, p[i])) * r, cy - Math.max(-1, Math.min(1, p[i + 1])) * r, 1.5, 1.5)
                    }
                }
                RowLayout {
                    objectName: "monoCompatibility"
                    visible: editor.modulationType
                    width: rows.width
                    height: visible ? 22 : 0
                    spacing: 8
                    readonly property bool risky: editor.monoLoss > 4.5
                    Text { Layout.preferredWidth: 140; text: qsTr("Mono sum"); color: Style.text; font.pixelSize: Style.body }
                    Text {
                        Layout.fillWidth: true
                        text: parent.risky ? qsTr("%1 dB quieter in mono: the copies cancel, lower Spread or Feedback").arg(editor.monoLoss.toFixed(1))
                                           : qsTr("%1 dB quieter in mono: safe").arg(editor.monoLoss.toFixed(1))
                        color: parent.risky ? Style.danger : Style.textDim
                        font.pixelSize: Style.small
                        elide: Text.ElideRight
                    }
                }
                Repeater {
                    model: editor.fx ? editor.fx.params : []
                    Item {
                        id: paramRow
                        required property var modelData
                        width: rows.width
                        height: 26
                        // Right-click: Safe During Write (amber label when on).
                        MouseArea {
                            anchors.fill: parent
                            z: 10
                            acceptedButtons: Qt.RightButton
                            enabled: !editor.clipId && paramRow.modelData.animatable
                            onClicked: editor.openSafeMenu(paramRow.modelData.key)
                        }
                        RowLayout {
                            anchors.fill: parent
                            spacing: 8
                            Text {
                                Layout.preferredWidth: 140
                                text: modelData.label
                                color: editor.isSafe(modelData.key) ? "#e3b65a" : Style.text
                                font.pixelSize: Style.body
                                elide: Text.ElideRight
                            }
                            PComboBox {
                                visible: modelData.choices.length > 0
                                Layout.fillWidth: true
                                boxed: true
                                model: modelData.choices
                                currentIndex: modelData.value
                                onActivated: (index) => editor.set(modelData.key, index)
                            }
                            PCheckBox {
                                visible: modelData.choices.length === 0 && !modelData.animatable && modelData.min === 0 && modelData.max === 1
                                checked: modelData.value >= 0.5
                                onToggled: editor.set(modelData.key, checked ? 1 : 0)
                            }
                            PSlider {
                                objectName: "fxSlider_" + modelData.key
                                visible: modelData.choices.length === 0 && (modelData.animatable || modelData.max - modelData.min > 1)
                                Layout.fillWidth: true
                                from: modelData.min; to: modelData.max
                                value: modelData.value
                                resetValue: modelData.defaultValue !== undefined ? modelData.defaultValue : NaN
                                onMoved: editor.set(modelData.key, Math.round(value / modelData.step) * modelData.step)
                            }
                            HotNumber {
                                visible: modelData.choices.length === 0 && (modelData.animatable || modelData.max - modelData.min > 1)
                                Layout.preferredWidth: 64
                                value: modelData.value
                                from: modelData.min; to: modelData.max
                                decimals: modelData.decimals; step: modelData.step; suffix: modelData.suffix
                                onEdited: (v) => editor.set(modelData.key, v)
                            }
                        }
                    }
                }
                // Files the effect reads (Convolution Reverb's impulse).
                Repeater {
                    model: editor.fx && editor.fx.strings ? editor.fx.strings.filter(s => s.kind === "file") : []
                    RowLayout {
                        required property var modelData
                        width: rows.width
                        height: 26
                        spacing: 8
                        Text { Layout.preferredWidth: 140; text: modelData.label; color: Style.text; font.pixelSize: Style.body }
                        Text {
                            Layout.fillWidth: true
                            text: modelData.value ? String(modelData.value).split("/").pop() : qsTr("None")
                            color: modelData.value ? Style.text : Style.textFaint
                            font.pixelSize: Style.body
                            elide: Text.ElideMiddle
                        }
                        PButton {
                            implicitHeight: 22
                            text: qsTr("Load…")
                            onClicked: win.openFiles("effectFile:" + (editor.clipId ? editor.clipId + ":" + editor.effectIndex : "t" + editor.track + ":" + editor.slot)
                                                     + ":" + modelData.key, qsTr("Load Impulse"), false, qsTr("Audio files"),
                                                     ["*.wav", "*.aif", "*.aiff", "*.flac", "*.mp3", "*.ogg"])
                        }
                    }
                }
            }
        }
    }

    PromptDialog { id: presetPrompt }
}
