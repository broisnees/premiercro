import QtQuick
import QtQuick.Layouts
import QtMultimedia

// Audacity's Effect, Analyze and Generate menus for clip audio: pick an
// operation, set its values, and it renders into a new file the clip plays
// (Restore Unrendered goes back), adds markers, or adds new media.
PDialog {
    id: dialog
    title: mode === "generate" ? qsTr("Generate Audio") : mode === "analyze" ? qsTr("Analyze Audio")
         : files.length > 0 ? qsTr("Batch Process %n File(s)", "", files.length) : qsTr("Process Audio")
    width: 460
    property string mode: "process"
    property var ids: []
    // Batch Process: media files (from the Project panel) instead of clips;
    // each becomes a new processed file beside it.
    property var files: []
    property string op: ""
    property var values: ({})
    readonly property var curves: [qsTr("Linear"), qsTr("Logarithmic"), qsTr("Exponential"), qsTr("S-Curve"), qsTr("Equal Power")]
    readonly property var waves: [qsTr("Sine"), qsTr("Square"), qsTr("Sawtooth"), qsTr("Square, No Alias"), qsTr("Triangle"), qsTr("Sawtooth, No Alias"), qsTr("Triangle, No Alias")]
    // Each operation's values: {key, label, value, from, to, step, decimals, suffix} or {key, label, value, choices} or {key, label, check}.
    readonly property var catalog: ({
        process: [
            { op: "normalize", name: qsTr("Normalize"), fields: [
                { key: "peak", label: qsTr("Peak Amplitude"), value: -1, from: -60, to: 0, step: 0.1, decimals: 1, suffix: " dB" },
                { key: "removeDc", label: qsTr("Remove DC Offset"), check: true },
                { key: "independent", label: qsTr("Normalize Channels Independently"), check: false } ] },
            { op: "loudness", name: qsTr("Loudness Normalization"), fields: [
                { key: "rms", label: qsTr("Normalize"), value: 0, choices: [qsTr("Perceived Loudness (LUFS)"), qsTr("RMS")] },
                { key: "standard", label: qsTr("Standard"), value: 0, choices: [qsTr("Custom (To, below)"), qsTr("EBU R128 broadcast (-23 LUFS)"), qsTr("ATSC A/85 (-24 LUFS)"),
                    qsTr("Spotify, YouTube, Tidal (-14 LUFS)"), qsTr("Apple Music, podcasts (-16 LUFS)"), qsTr("Netflix dialogue (-27 LUFS)")] },
                { key: "target", label: qsTr("To"), value: -23, from: -70, to: 0, step: 0.5, decimals: 1, suffix: " LUFS/dB" } ] },
            { op: "amplify", name: qsTr("Amplify"), fields: [
                { key: "gain", label: qsTr("Amplification"), value: 0, from: -60, to: 60, step: 0.1, decimals: 1, suffix: " dB" } ] },
            { op: "reverse", name: qsTr("Reverse"), fields: [] },
            { op: "matchEq", name: qsTr("Match EQ (to the first selected clip)"), fields: [
                { key: "amount", label: qsTr("Amount"), value: 100, from: 0, to: 100, step: 1, decimals: 0, suffix: " %" },
                { key: "maxDb", label: qsTr("Most Change per Band"), value: 12, from: 1, to: 24, step: 0.5, decimals: 1, suffix: " dB" } ] },
            { op: "spectralEdit", name: qsTr("Spectral Edit (In/Out range, or the whole clip)"), fields: [
                { key: "mode", label: qsTr("Action"), value: 0, choices: [qsTr("Delete the Band"), qsTr("Boost or Cut the Band"), qsTr("Keep Only the Band")] },
                { key: "lowHz", label: qsTr("Low Frequency"), value: 2000, from: 0, to: 24000, step: 10, decimals: 0, suffix: " Hz" },
                { key: "highHz", label: qsTr("High Frequency"), value: 4000, from: 10, to: 24000, step: 10, decimals: 0, suffix: " Hz" },
                { key: "gain", label: qsTr("Gain"), value: -12, from: -60, to: 24, step: 0.5, decimals: 1, suffix: " dB" } ] },
            { op: "reverseReverb", name: qsTr("Reverse Reverb"), fields: [
                { key: "roomSize", label: qsTr("Room Size"), value: 70, from: 0, to: 100, step: 1, decimals: 0, suffix: " %" },
                { key: "decay", label: qsTr("Decay"), value: 2.5, from: 0.1, to: 30, step: 0.1, decimals: 1, suffix: " s" },
                { key: "mix", label: qsTr("Mix"), value: 50, from: 0, to: 100, step: 1, decimals: 0, suffix: " %" } ] },
            { op: "fadeIn", name: qsTr("Fade In"), fields: [
                { key: "seconds", label: qsTr("Length"), value: 1, from: 0.01, to: 60, step: 0.1, decimals: 2, suffix: " s" },
                { key: "curve", label: qsTr("Curve"), value: 3, choices: dialog.curves } ] },
            { op: "fadeOut", name: qsTr("Fade Out"), fields: [
                { key: "seconds", label: qsTr("Length"), value: 1, from: 0.01, to: 60, step: 0.1, decimals: 2, suffix: " s" },
                { key: "curve", label: qsTr("Curve"), value: 3, choices: dialog.curves } ] },
            { op: "studioFadeOut", name: qsTr("Studio Fade Out"), fields: [
                { key: "seconds", label: qsTr("Length"), value: 3, from: 0.1, to: 60, step: 0.1, decimals: 2, suffix: " s" } ] },
            { op: "adjustableFade", name: qsTr("Adjustable Fade (In/Out range)"), fields: [
                { key: "start", label: qsTr("Start"), value: 0, from: 0, to: 400, step: 1, decimals: 0, suffix: " %" },
                { key: "end", label: qsTr("End"), value: 100, from: 0, to: 400, step: 1, decimals: 0, suffix: " %" },
                { key: "curve", label: qsTr("Curve"), value: 0, choices: dialog.curves } ] },
            { op: "truncateSilence", name: qsTr("Truncate Silence"), fields: [
                { key: "threshold", label: qsTr("Threshold"), value: -40, from: -80, to: -10, step: 1, decimals: 0, suffix: " dB" },
                { key: "minDuration", label: qsTr("Duration"), value: 0.5, from: 0.01, to: 30, step: 0.05, decimals: 2, suffix: " s" },
                { key: "mode", label: qsTr("Action"), value: 0, choices: [qsTr("Truncate Detected Silence"), qsTr("Compress Excess Silence")] },
                { key: "truncateTo", label: qsTr("Truncate to"), value: 0.5, from: 0, to: 30, step: 0.05, decimals: 2, suffix: " s" },
                { key: "compress", label: qsTr("Compress to"), value: 50, from: 0, to: 99, step: 1, decimals: 0, suffix: " %" } ] },
            { op: "clipFix", name: qsTr("Clip Fix"), fields: [
                { key: "threshold", label: qsTr("Threshold of Clipping"), value: 95, from: 1, to: 100, step: 0.5, decimals: 1, suffix: " %" },
                { key: "reduce", label: qsTr("Reduce Amplitude by"), value: 3, from: 0, to: 30, step: 0.5, decimals: 1, suffix: " dB" } ] },
            { op: "repair", name: qsTr("Repair (In/Out range, up to 0.5 s)"), fields: [] },
            { op: "dropouts", name: qsTr("Repair Dropouts"), fields: [] },
            { op: "silence", name: qsTr("Silence Audio (In/Out range)"), fields: [] },
            { op: "bleep", name: qsTr("Bleep (In/Out range)"), fields: [
                { key: "hz", label: qsTr("Frequency"), value: 1000, from: 100, to: 8000, step: 10, decimals: 0, suffix: " Hz" },
                { key: "level", label: qsTr("Level"), value: -12, from: -60, to: 0, step: 0.5, decimals: 1, suffix: " dBFS" } ] },
            { op: "mono", name: qsTr("Mix Stereo Down to Mono"), fields: [] },
            { op: "resample", name: qsTr("Resample to the Sequence Rate"), fields: [] },
            { op: "removeDc", name: qsTr("Remove DC Offset"), fields: [] },
            { op: "spectralRepair", name: qsTr("Spectral Repair (In/Out range, or drag with the Spectral Repair tool)"), fields: [
                { key: "lowHz", label: qsTr("Low Frequency"), value: 2000, from: 0, to: 24000, step: 10, decimals: 0, suffix: " Hz" },
                { key: "highHz", label: qsTr("High Frequency"), value: 4000, from: 10, to: 24000, step: 10, decimals: 0, suffix: " Hz" } ] },
            { op: "wowFlutter", name: qsTr("Wow and Flutter Removal (experimental)"), fields: [
                { key: "amount", label: qsTr("Amount"), value: 100, from: 0, to: 100, step: 5, decimals: 0, suffix: " %" } ] },
            { op: "applyEffects", name: qsTr("Apply Audio Effects to the File"), fields: [] },
            { op: "changeSpeed", name: qsTr("Change Speed (tempo and pitch)"), fields: [
                { key: "percent", label: qsTr("Percent Change"), value: 0, from: -99, to: 4900, step: 1, decimals: 2, suffix: " %" } ] },
            { op: "changeTempo", name: qsTr("Change Tempo (keeps pitch)"), fields: [
                { key: "percent", label: qsTr("Percent Change"), value: 0, from: -95, to: 3000, step: 1, decimals: 2, suffix: " %" },
                { key: "endPercent", label: qsTr("Ending Change (Sliding Stretch)"), value: 0, from: -95, to: 3000, step: 1, decimals: 2, suffix: " %" } ] },
            { op: "changePitch", name: qsTr("Change Pitch (keeps tempo)"), fields: [
                { key: "semitones", label: qsTr("Semitones"), value: 0, from: -24, to: 24, step: 0.1, decimals: 2, suffix: "" },
                { key: "formant", label: qsTr("Preserve Formants"), check: true } ] },
            { op: "paulstretch", name: qsTr("Paulstretch"), fields: [
                { key: "factor", label: qsTr("Stretch Factor"), value: 10, from: 1, to: 10000, step: 1, decimals: 1, suffix: "×" },
                { key: "resolution", label: qsTr("Time Resolution"), value: 0.25, from: 0.01, to: 10, step: 0.01, decimals: 3, suffix: " s" } ] }
        ],
        analyze: [
            { op: "clipping", name: qsTr("Find Clipping"), fields: [
                { key: "startRun", label: qsTr("Start Threshold"), value: 3, from: 1, to: 100, step: 1, decimals: 0, suffix: qsTr(" samples") },
                { key: "stopRun", label: qsTr("Stop Threshold"), value: 3, from: 1, to: 100, step: 1, decimals: 0, suffix: qsTr(" samples") } ] },
            { op: "sounds", name: qsTr("Label Sounds"), fields: [
                { key: "threshold", label: qsTr("Threshold"), value: -30, from: -100, to: 0, step: 1, decimals: 0, suffix: " dB" },
                { key: "minSilence", label: qsTr("Minimum Silence"), value: 1, from: 0.01, to: 60, step: 0.05, decimals: 2, suffix: " s" },
                { key: "minSound", label: qsTr("Minimum Label Interval"), value: 0.1, from: 0.01, to: 60, step: 0.05, decimals: 2, suffix: " s" } ] },
            { op: "silences", name: qsTr("Silence Finder"), fields: [
                { key: "threshold", label: qsTr("Threshold"), value: -40, from: -100, to: 0, step: 1, decimals: 0, suffix: " dB" },
                { key: "minDuration", label: qsTr("Minimum Duration"), value: 1, from: 0.05, to: 60, step: 0.05, decimals: 2, suffix: " s" },
                { key: "action", label: qsTr("Action"), value: 0, choices: [qsTr("Add Markers"), qsTr("Remove from Sequence (Ripple)"), qsTr("Remove from Sequence (Leave Gaps)")] },
                { key: "padding", label: qsTr("Keep at Each Side"), value: 0.15, from: 0, to: 5, step: 0.05, decimals: 2, suffix: " s" } ] },
            { op: "beats", name: qsTr("Beat Finder"), fields: [
                { key: "threshold", label: qsTr("Threshold"), value: 65, from: 1, to: 100, step: 1, decimals: 0, suffix: " %" } ] },
            { op: "spectrum", name: qsTr("Plot Spectrum"), fields: [
                { key: "size", label: qsTr("Size"), value: 4, choices: ["512", "1024", "2048", "4096", "8192", "16384", "32768", "65536"] },
                { key: "window", label: qsTr("Function"), value: 0, choices: [qsTr("Hann window"), qsTr("Hamming window"), qsTr("Blackman window"), qsTr("Blackman-Harris window"), qsTr("Rectangular window")] },
                { key: "logAxis", label: qsTr("Axis"), value: 1, choices: [qsTr("Linear frequency"), qsTr("Log frequency")] } ] },
            { op: "stats", name: qsTr("Statistics"), fields: [] },
            { op: "contrast", name: qsTr("Contrast (WCAG)"), fields: [] }
        ],
        generate: [
            { op: "tone", name: qsTr("Tone"), fields: [
                { key: "wave", label: qsTr("Waveform"), value: 0, choices: dialog.waves },
                { key: "hz", label: qsTr("Frequency"), value: 440, from: 1, to: 24000, step: 1, decimals: 1, suffix: " Hz" },
                { key: "amplitude", label: qsTr("Amplitude"), value: 0.8, from: 0, to: 1, step: 0.01, decimals: 2, suffix: "" },
                { key: "seconds", label: qsTr("Duration"), value: 30, from: 0.01, to: 3600, step: 1, decimals: 2, suffix: " s" },
                { key: "attack", label: qsTr("Attack"), value: 0, from: 0, to: 10000, step: 1, decimals: 0, suffix: " ms" },
                { key: "decay", label: qsTr("Decay"), value: 0, from: 0, to: 10000, step: 1, decimals: 0, suffix: " ms" },
                { key: "sustain", label: qsTr("Sustain"), value: 1, from: 0, to: 1, step: 0.01, decimals: 2, suffix: "" },
                { key: "release", label: qsTr("Release"), value: 0, from: 0, to: 10000, step: 1, decimals: 0, suffix: " ms" } ] },
            { op: "chirp", name: qsTr("Chirp"), fields: [
                { key: "wave", label: qsTr("Waveform"), value: 0, choices: dialog.waves },
                { key: "fromHz", label: qsTr("Frequency Start"), value: 440, from: 1, to: 24000, step: 1, decimals: 1, suffix: " Hz" },
                { key: "toHz", label: qsTr("Frequency End"), value: 1320, from: 1, to: 24000, step: 1, decimals: 1, suffix: " Hz" },
                { key: "fromAmplitude", label: qsTr("Amplitude Start"), value: 0.8, from: 0, to: 1, step: 0.01, decimals: 2, suffix: "" },
                { key: "toAmplitude", label: qsTr("Amplitude End"), value: 0.1, from: 0, to: 1, step: 0.01, decimals: 2, suffix: "" },
                { key: "logarithmic", label: qsTr("Logarithmic"), check: false },
                { key: "seconds", label: qsTr("Duration"), value: 30, from: 0.01, to: 3600, step: 1, decimals: 2, suffix: " s" } ] },
            { op: "noise", name: qsTr("Noise"), fields: [
                { key: "type", label: qsTr("Noise Type"), value: 0, choices: [qsTr("White"), qsTr("Pink"), qsTr("Brownian")] },
                { key: "amplitude", label: qsTr("Amplitude"), value: 0.8, from: 0, to: 1, step: 0.01, decimals: 2, suffix: "" },
                { key: "seconds", label: qsTr("Duration"), value: 30, from: 0.01, to: 3600, step: 1, decimals: 2, suffix: " s" } ] },
            { op: "dtmf", name: qsTr("DTMF Tones"), fields: [
                { key: "digits", label: qsTr("DTMF Sequence"), text: "0123456789" },
                { key: "duty", label: qsTr("Tone/Silence Ratio"), value: 55, from: 1, to: 100, step: 1, decimals: 0, suffix: " %" },
                { key: "amplitude", label: qsTr("Amplitude"), value: 0.8, from: 0, to: 1, step: 0.01, decimals: 2, suffix: "" },
                { key: "seconds", label: qsTr("Duration"), value: 1, from: 0.01, to: 600, step: 0.1, decimals: 2, suffix: " s" } ] },
            { op: "rhythm", name: qsTr("Rhythm Track"), fields: [
                { key: "bpm", label: qsTr("Tempo"), value: 120, from: 30, to: 300, step: 1, decimals: 0, suffix: " BPM" },
                { key: "beats", label: qsTr("Beats per Bar"), value: 4, from: 1, to: 20, step: 1, decimals: 0, suffix: "" },
                { key: "bars", label: qsTr("Number of Bars"), value: 16, from: 1, to: 1000, step: 1, decimals: 0, suffix: "" },
                { key: "sound", label: qsTr("Beat Sound"), value: 0, choices: [qsTr("Metronome Tick"), qsTr("Click"), qsTr("Ping"), qsTr("Cowbell")] },
                { key: "amplitude", label: qsTr("Amplitude"), value: 0.8, from: 0, to: 1, step: 0.01, decimals: 2, suffix: "" } ] },
            { op: "pluck", name: qsTr("Pluck"), fields: [
                { key: "hz", label: qsTr("Pitch"), value: 220, from: 20, to: 4000, step: 1, decimals: 1, suffix: " Hz" },
                { key: "seconds", label: qsTr("Duration"), value: 1, from: 0.05, to: 30, step: 0.1, decimals: 2, suffix: " s" } ] },
            { op: "risset", name: qsTr("Risset Drum"), fields: [
                { key: "hz", label: qsTr("Frequency"), value: 100, from: 20, to: 2000, step: 1, decimals: 1, suffix: " Hz" },
                { key: "decay", label: qsTr("Decay"), value: 2, from: 0.05, to: 10, step: 0.05, decimals: 2, suffix: " s" },
                { key: "centerHz", label: qsTr("Center Frequency of Noise"), value: 500, from: 50, to: 10000, step: 10, decimals: 0, suffix: " Hz" },
                { key: "width", label: qsTr("Width of Noise Band"), value: 400, from: 10, to: 5000, step: 10, decimals: 0, suffix: " Hz" },
                { key: "noiseMix", label: qsTr("Amount of Noise"), value: 0.25, from: 0, to: 1, step: 0.05, decimals: 2, suffix: "" },
                { key: "seconds", label: qsTr("Duration"), value: 2, from: 0.05, to: 30, step: 0.1, decimals: 2, suffix: " s" } ] },
            { op: "silence", name: qsTr("Silence"), fields: [
                { key: "seconds", label: qsTr("Duration"), value: 10, from: 0.01, to: 3600, step: 1, decimals: 2, suffix: " s" } ] },
            { op: "roomTone", name: qsTr("Room Tone"), fields: [
                { key: "fromSelection", label: qsTr("Match the Selected Clip's Quietest Second"), check: true },
                { key: "matchLevel", label: qsTr("Match Its Level"), check: true },
                { key: "level", label: qsTr("Level (otherwise)"), value: -50, from: -90, to: -10, step: 0.5, decimals: 1, suffix: " dB RMS" },
                { key: "seconds", label: qsTr("Duration"), value: 30, from: 0.01, to: 3600, step: 1, decimals: 2, suffix: " s" } ] },
            { op: "countdown", name: qsTr("Countdown Beeps (2-Pop)"), fields: [
                { key: "beeps", label: qsTr("Beeps (1 = a 2-pop)"), value: 1, from: 1, to: 10, step: 1, decimals: 0, suffix: "" },
                { key: "seconds", label: qsTr("Duration"), value: 2, from: 0.1, to: 30, step: 0.1, decimals: 2, suffix: " s" },
                { key: "fps", label: qsTr("Frame Rate"), value: 24, from: 1, to: 120, step: 0.001, decimals: 3, suffix: " fps" },
                { key: "hz", label: qsTr("Frequency"), value: 1000, from: 100, to: 8000, step: 10, decimals: 0, suffix: " Hz" },
                { key: "level", label: qsTr("Level"), value: -20, from: -60, to: 0, step: 0.5, decimals: 1, suffix: " dBFS" } ] }
        ]
    })
    readonly property var entries: catalog[mode] || []
    readonly property var entry: entries.find(e => e.op === op) || entries[0] || ({ fields: [] })
    property string report: ""
    // Plot Spectrum's result (clipOps.audioSpectrum), drawn under the fields.
    property var spectrum: null
    // The last process applied, for Repeat (Audacity's Repeat Last Effect).
    property var last: null
    property var pendingLast: null
    // Preview: a few seconds of the first clip from the playhead through
    // the op, rendered aside and played while the dialog stays open.
    property string previewPath: ""
    property bool previewWanted: false
    readonly property bool previewing: previewWanted || previewSound.playing
    function optionsNow() {
        const options = Object.assign({}, values)
        if (entry.op === "matchEq")
            options.reference = ids[0]
        return options
    }
    function preview() {
        if (previewing) {
            stopPreview()
            return
        }
        const target = entry.op === "matchEq" ? ids[1] : ids[0]
        if (mode !== "process" || files.length > 0 || target === undefined)
            return
        previewWanted = clipOps.previewAudioLater(target, entry.op, optionsNow(), program.position, 6)
    }
    function stopPreview() {
        previewWanted = false
        previewSound.stop()
    }
    onClosed: stopPreview()
    SoundEffect {
        id: previewSound
        source: dialog.previewPath === "" ? "" : "file://" + dialog.previewPath
        onStatusChanged: if (status === SoundEffect.Ready && dialog.previewWanted) { dialog.previewWanted = false; play() }
    }
    Connections {
        target: clipOps
        function onAudioPreviewReady(path) {
            if (!dialog.previewWanted)
                return
            if (path === "") {
                dialog.previewWanted = false
                Ui.toast(qsTr("%1 changes nothing there.").arg(dialog.entry.name))
                return
            }
            dialog.previewPath = path
        }
    }
    Connections {
        target: clipOps
        function onAudioProcessed(name, changed) {
            if (dialog.pendingLast && changed > 0)
                dialog.last = dialog.pendingLast
            dialog.pendingLast = null
        }
    }
    function repeatLast() {
        const clips = audioClips()
        if (!last || clips.length === 0)
            return 0
        const done = clipOps.processAudio(clips, last.op, last.options, folder())
        Ui.toast(done > 0 ? qsTr("%1: %2 clip(s) processed.").arg(last.name).arg(done) : qsTr("%1 changed nothing.").arg(last.name))
        return done
    }
    // Macros (Audacity's): process steps collected here, saved by name in
    // prefs (audioMacros: {name: [{op, name, options}]}) and run in order on
    // every selected audio clip, each step processing the last one's result.
    property var macroSteps: []
    readonly property var macros: prefs.audioMacros || ({})
    readonly property var macroNames: Object.keys(macros).sort()
    function addMacroStep() {
        if (mode !== "process" || entry.op === "matchEq")
            return false
        macroSteps = macroSteps.concat([{ op: entry.op, name: entry.name, options: Object.assign({}, values) }])
        return true
    }
    function saveMacro(name) {
        name = name.trim()
        if (name === "" || macroSteps.length === 0)
            return false
        const all = Object.assign({}, macros)
        all[name] = macroSteps
        prefs.set("audioMacros", all)
        macroSteps = []
        return true
    }
    function deleteMacro(name) {
        const all = Object.assign({}, macros)
        delete all[name]
        prefs.set("audioMacros", all)
    }
    function runMacro(name, clips) {
        const steps = macros[name] || []
        if (files.length > 0 && steps.length > 0)
            return runOnFiles(steps, name) ? files.length : 0
        clips = clips || audioClips()
        if (steps.length === 0 || clips.length === 0)
            return 0
        let done = 0
        for (const step of steps)
            done = Math.max(done, clipOps.processAudio(clips, step.op, step.options, folder()))
        Ui.toast(qsTr("Macro %1: %2 step(s) on %3 clip(s).").arg(name).arg(steps.length).arg(clips.length))
        return done
    }
    // The last Statistics or Contrast reading, for Export CSV.
    property var measured: null
    function csv() {
        if (!measured)
            return ""
        const keys = Object.keys(measured).filter(k => typeof measured[k] !== "object")
        const quote = (v) => { const t = String(v); return /[",\n]/.test(t) ? "\"" + t.replace(/"/g, "\"\"") + "\"" : t }
        return keys.map(quote).join(",") + "\n" + keys.map(k => quote(measured[k])).join(",") + "\n"
    }
    function spectrumSize() { return 512 << Number(values.size || 0) }

    function audioClips() { return timeline.selection.filter(id => !timeline.clipIsVideo(id) && timeline.clipKind(id) === "media") }
    function openFor(which, preset) {
        mode = which
        files = []
        if (which !== "generate") {
            ids = audioClips()
            if (ids.length === 0) {
                Ui.toast(qsTr("Select audio clips first."))
                return
            }
        }
        op = preset || (catalog[which][0].op)
        resetValues()
        report = ""
        levels = op === "clipFix" ? clipOps.levelHistogram(ids) : []
        open()
    }
    function openForFiles(paths) {
        paths = paths.filter(p => mediaPool.get(p).hasAudio === true)
        if (paths.length === 0) {
            Ui.toast(qsTr("Select media with sound first."))
            return
        }
        mode = "process"
        files = paths
        ids = []
        op = "normalize"
        resetValues()
        report = ""
        levels = []
        open()
    }
    function runOnFiles(steps, name) {
        if (!clipOps.processFilesLater(files, steps.map(s => ({ op: s.op, options: s.options })), folder(), name)) {
            Ui.toast(clipOps.busy ? qsTr("Wait for %1 to finish.").arg(clipOps.task) : qsTr("%1 can't run on files.").arg(name))
            return false
        }
        close()
        return true
    }
    function resetValues() {
        const next = {}
        for (const f of entry.fields)
            next[f.key] = f.check !== undefined ? f.check : f.text !== undefined ? f.text : f.value
        values = next
    }
    function setValue(key, v) { const next = Object.assign({}, values); next[key] = v; values = next }
    function folder() {
        return project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/")) + "/Processed Audio" : prefs.cacheDirectory + "/Processed Audio"
    }
    function apply() {
        if (mode === "process") {
            const options = Object.assign({}, values)
            if (files.length > 0) {
                runOnFiles([{ op: entry.op, options: options }], entry.name)
                return
            }
            if (entry.op === "matchEq") {
                // The first selected clip is the reference; the rest are matched to it.
                if (ids.length < 2) {
                    Ui.toast(qsTr("Select the reference clip first, then the clips to match to it."))
                    return
                }
                options.reference = ids[0]
            }
            // On a worker, with progress and Cancel; Main says how it went.
            if (!clipOps.processAudioLater(ids, entry.op, options, folder(), entry.name)) {
                Ui.toast(qsTr("Wait for %1 to finish.").arg(clipOps.task))
                return
            }
            pendingLast = entry.op !== "matchEq" ? { op: entry.op, name: entry.name, options: options } : null
            close()
        } else if (mode === "analyze") {
            if (entry.op === "spectrum") {
                spectrum = clipOps.audioSpectrum(ids[0], spectrumSize(), Number(values.window || 0))
                report = !spectrum || !spectrum.db ? qsTr("No sound to measure.")
                    : qsTr("Peak %1 Hz (%2, %3 cents) at %4 dB").arg(spectrum.peakHz.toFixed(1)).arg(spectrum.note)
                        .arg((spectrum.cents >= 0 ? "+" : "") + Math.round(spectrum.cents)).arg(spectrum.peakDb.toFixed(1))
                return
            }
            if (entry.op === "stats") {
                const s = clipOps.audioStats(ids[0])
                measured = s.seconds === undefined ? null : s
                report = s.seconds === undefined ? qsTr("No sound to measure.")
                    : qsTr("Peak %1 dBFS · True peak %2 dBTP · RMS %3 dB\nIntegrated %4 LUFS · Loudness range %5 LU\nDC offset %6 / %7 · Clipped samples %8 · %9 s")
                        .arg(s.peakDb.toFixed(2)).arg(s.truePeakDb.toFixed(2)).arg(s.rmsDb.toFixed(2)).arg(s.lufs.toFixed(1)).arg(s.lra.toFixed(1))
                        .arg(s.dcLeft.toFixed(5)).arg(s.dcRight.toFixed(5)).arg(s.clipped).arg(s.seconds.toFixed(2))
                      + "\n" + qsTr("Brightness (spectral centroid) %1 Hz · Tempo %2")
                        .arg(Math.round(s.centroidHz)).arg(s.bpm > 0 ? qsTr("%1 BPM").arg(s.bpm.toFixed(1)) : qsTr("not clear"))
                return
            }
            if (entry.op === "contrast") {
                const c = clipOps.audioContrast(ids[0])
                measured = c.differenceDb === undefined ? null : c
                report = c.differenceDb === undefined ? qsTr("No sound to measure.")
                    : qsTr("Foreground %1 dB RMS · Background %2 dB RMS (quietest second, at %3 s)\nDifference %4 dB: %5")
                        .arg(c.foregroundDb.toFixed(1)).arg(c.backgroundDb.toFixed(1)).arg(c.backgroundStart.toFixed(1)).arg(c.differenceDb.toFixed(1))
                        .arg(c.passes ? qsTr("passes WCAG 2 (20 dB or more)") : qsTr("fails WCAG 2 (needs 20 dB)"))
                return
            }
            if (entry.op === "silences" && Number(values.action) > 0) {
                const removed = clipOps.removeSilences(ids, Object.assign({}, values, { ripple: Number(values.action) === 1 }))
                Ui.toast(qsTr("Removed %1 silence(s).").arg(removed))
                close()
                return
            }
            // On a worker: the toast comes with clipOps.audioMarked.
            clipOps.markAudioLater(ids, entry.op, values, entry.name)
            close()
        } else {
            const options = Object.assign({}, values)
            if (entry.op === "roomTone" && values.fromSelection) {
                const clips = audioClips()
                options.source = clips.length > 0 ? clips[0] : -1
            }
            const path = clipOps.generateAudio(entry.op, options, folder(), Ui.projectBin)
            if (path !== "")
                Ui.toast(qsTr("Generated %1").arg(path.split("/").pop()))
            close()
        }
    }
    onOpChanged: { resetValues(); spectrum = null; measured = null; report = ""; levels = op === "clipFix" ? clipOps.levelHistogram(ids) : [] }
    // Clip Fix: the clips' level histogram, for how many samples the threshold catches.
    property var levels: []
    onIdsChanged: if (op === "clipFix") levels = clipOps.levelHistogram(ids)
    readonly property real caught: {
        if (op !== "clipFix" || levels.length !== 201)
            return -1
        const from = Math.min(200, Math.floor(Number(values.threshold || 95) * 2))
        let n = 0
        for (let i = from; i < 201; ++i) n += levels[i]
        return n
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        RowLayout {
            spacing: 10
            Text { Layout.preferredWidth: 150; text: qsTr("Operation"); color: Style.text; font.pixelSize: Style.body }
            PComboBox {
                objectName: "audioProcessOp"
                Layout.fillWidth: true
                model: dialog.entries.map(e => e.name)
                currentIndex: Math.max(0, dialog.entries.findIndex(e => e.op === dialog.op))
                onActivated: (index) => dialog.op = dialog.entries[index].op
            }
        }
        Repeater {
            model: dialog.entry.fields
            delegate: RowLayout {
                id: fieldRow
                required property var modelData
                spacing: 10
                Text { Layout.preferredWidth: 150; text: fieldRow.modelData.label; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight }
                HotNumber {
                    visible: fieldRow.modelData.from !== undefined
                    value: visible ? Number(dialog.values[fieldRow.modelData.key]) : 0
                    from: fieldRow.modelData.from !== undefined ? fieldRow.modelData.from : 0
                    to: fieldRow.modelData.to !== undefined ? fieldRow.modelData.to : 1
                    step: fieldRow.modelData.step || 1
                    decimals: fieldRow.modelData.decimals || 0
                    suffix: fieldRow.modelData.suffix || ""
                    onEdited: (v) => dialog.setValue(fieldRow.modelData.key, v)
                }
                PComboBox {
                    visible: fieldRow.modelData.choices !== undefined
                    Layout.preferredWidth: 220
                    model: visible ? fieldRow.modelData.choices : []
                    currentIndex: visible ? Number(dialog.values[fieldRow.modelData.key]) : 0
                    onActivated: (index) => dialog.setValue(fieldRow.modelData.key, index)
                }
                PCheckBox {
                    visible: fieldRow.modelData.check !== undefined
                    text: ""
                    checked: dialog.values[fieldRow.modelData.key] === true
                    onToggled: dialog.setValue(fieldRow.modelData.key, checked)
                }
                PTextField {
                    visible: fieldRow.modelData.text !== undefined
                    Layout.preferredWidth: 200
                    text: visible ? String(dialog.values[fieldRow.modelData.key]) : ""
                    onEditingFinished: dialog.setValue(fieldRow.modelData.key, text)
                }
            }
        }
        // Plot Spectrum: level (0 to -96 dB) over frequency, log or linear.
        Item {
            id: plot
            objectName: "spectrumPlot"
            visible: dialog.entry.op === "spectrum" && !!dialog.spectrum && !!dialog.spectrum.db
            Layout.fillWidth: true
            Layout.preferredHeight: 200
            readonly property bool logAxis: Number(dialog.values.logAxis) === 1
            readonly property real nyquist: dialog.spectrum && dialog.spectrum.rate ? dialog.spectrum.rate / 2 : 24000
            function xOf(hz) {
                if (logAxis)
                    return width * Math.max(0, Math.log(Math.max(hz, 20) / 20) / Math.log(nyquist / 20))
                return width * hz / nyquist
            }
            function yOf(db) { return height * Math.min(1, Math.max(0, -db / 96)) }
            onLogAxisChanged: plotCanvas.requestPaint()
            Connections { target: dialog; function onSpectrumChanged() { plotCanvas.requestPaint() } }
            Rectangle { anchors.fill: parent; color: Style.gray(0.078); border.color: Style.line }
            Canvas {
                id: plotCanvas
                anchors.fill: parent
                onWidthChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    ctx.strokeStyle = "#2a2a2a"
                    for (let d = -12; d > -96; d -= 12) {
                        const y = Math.round(plot.yOf(d)) + 0.5
                        ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                    }
                    for (const hz of [100, 1000, 10000]) {
                        const x = Math.round(plot.xOf(hz)) + 0.5
                        ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                    }
                    const s = dialog.spectrum
                    if (!s || !s.db)
                        return
                    ctx.fillStyle = Qt.alpha(Style.accent, 0.35)
                    ctx.strokeStyle = Style.accent
                    ctx.beginPath()
                    ctx.moveTo(0, height)
                    // One point per pixel column: the loudest bin in it.
                    let column = -1, best = -999
                    for (let k = 1; k < s.db.length; ++k) {
                        const x = Math.floor(plot.xOf(k * s.binHz))
                        if (x !== column && column >= 0) {
                            ctx.lineTo(column, plot.yOf(best))
                            best = -999
                        }
                        column = x
                        best = Math.max(best, s.db[k])
                    }
                    ctx.lineTo(column, plot.yOf(best))
                    ctx.lineTo(width, height)
                    ctx.closePath()
                    ctx.fill()
                    ctx.stroke()
                }
            }
            Repeater {
                model: [[100, "100"], [1000, "1k"], [10000, "10k"]]
                Text {
                    required property var modelData
                    x: plot.xOf(modelData[0]) + 2
                    y: plot.height - 12
                    text: modelData[1]
                    color: Style.textFaint
                    font.pixelSize: 9
                }
            }
            Text { x: 3; y: 2; text: "0 dB"; color: Style.textFaint; font.pixelSize: 9 }
        }
        PButton {
            visible: plot.visible
            text: qsTr("Export…")
            onClicked: win.chooseFile(true, qsTr("Export Spectrum"), "spectrum.txt", qsTr("Text"), ["*.txt"], (path) => {
                if (!clipOps.exportSpectrum(path, dialog.ids[0], dialog.spectrumSize(), Number(dialog.values.window || 0)))
                    Ui.toast(qsTr("Couldn't write %1").arg(path))
            })
        }
        PButton {
            visible: !!dialog.measured && (dialog.entry.op === "stats" || dialog.entry.op === "contrast")
            text: qsTr("Export CSV…")
            onClicked: win.chooseFile(true, qsTr("Export CSV"), dialog.entry.op + ".csv", qsTr("CSV"), ["*.csv"], (path) => {
                if (!clipOps.writeText(path, dialog.csv()))
                    Ui.toast(qsTr("Couldn't write %1").arg(path))
            })
        }
        RowLayout {
            objectName: "audioMacroRow"
            visible: dialog.mode === "process"
            spacing: 10
            Text {
                Layout.preferredWidth: 150
                text: dialog.macroSteps.length > 0 ? qsTr("Macro: %n step(s)", "", dialog.macroSteps.length) : qsTr("Macro")
                color: Style.text
                font.pixelSize: Style.body
            }
            PButton {
                text: qsTr("Add Step")
                enabled: dialog.entry.op !== "matchEq"
                onClicked: dialog.addMacroStep()
            }
            PButton {
                text: qsTr("Save Macro…")
                enabled: dialog.macroSteps.length > 0
                onClicked: prompt.ask(qsTr("Save Macro"), "", (text) => dialog.saveMacro(text))
            }
        }
        RowLayout {
            visible: dialog.mode === "process" && dialog.macroNames.length > 0
            spacing: 10
            Text { Layout.preferredWidth: 150; text: qsTr("Saved Macros"); color: Style.text; font.pixelSize: Style.body }
            PComboBox {
                id: macroPick
                objectName: "audioMacroPick"
                visible: dialog.macroNames.length > 0
                Layout.fillWidth: true
                model: dialog.macroNames
            }
            PButton {
                visible: macroPick.visible
                text: qsTr("Run")
                onClicked: { dialog.runMacro(dialog.macroNames[macroPick.currentIndex], dialog.ids); dialog.close() }
            }
            PButton {
                visible: macroPick.visible
                text: qsTr("Delete")
                onClicked: dialog.deleteMacro(dialog.macroNames[macroPick.currentIndex])
            }
        }
        Text {
            objectName: "clipFixCount"
            visible: dialog.caught >= 0
            Layout.fillWidth: true
            text: dialog.caught === 0 ? qsTr("No samples reach the threshold.")
                                      : qsTr("%L1 sample(s) at or over the threshold will be rebuilt.").arg(dialog.caught)
            color: dialog.caught > 0 ? Style.text : Style.textDim
            font.pixelSize: Style.body
        }
        Text {
            visible: dialog.report !== ""
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.report
            color: Style.text
            font.pixelSize: Style.body
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.mode === "process" ? qsTr("The clip plays a processed copy of its sound; Clip > Restore Unrendered brings the original back.")
                : dialog.mode === "analyze" ? qsTr("Findings become sequence markers.")
                : qsTr("The new sound is added to the Project panel.")
            color: Style.textDim
            font.pixelSize: Style.small
            renderType: Text.NativeRendering
        }
    }
    buttons: [
        PButton {
            objectName: "audioProcessPreview"
            visible: dialog.mode === "process" && dialog.files.length === 0
            text: dialog.previewing ? qsTr("Stop") : qsTr("Preview")
            onClicked: dialog.preview()
        },
        PButton { text: qsTr("Close"); onClicked: dialog.close() },
        PButton {
            objectName: "audioProcessApply"
            text: dialog.mode === "generate" ? qsTr("Generate") : dialog.mode === "analyze" ? qsTr("Analyze") : qsTr("Apply")
            primary: true
            onClicked: dialog.apply()
        }
    ]
}
