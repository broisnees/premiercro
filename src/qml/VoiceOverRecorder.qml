import QtQuick

// Runs a voice-over take as Voice-Over Record Settings asks: with preroll,
// playback starts that many seconds early and recording waits for the
// playhead (counting down, with sound cues if they're on); with postroll,
// playback runs on after the take stops. Track headers' microphone buttons
// go through here.
//
// Punch-in: with sequence In and Out marks set, playback starts a preroll
// before In (Voice-Over Record Settings' preroll, else Preferences >
// Playback > Preroll), counts down to In, and the take's clip lands
// exactly from In to Out on the track, over what was there. Playback runs
// on for the postroll and stops. The file itself records from the start
// of the preroll to the end of the postroll, so the clip has handles and
// lines up with picture however late the sound card starts.
Item {
    id: recorder
    // The track a take is waiting to start on (preroll), or -1.
    property int pendingTrack: -1
    property real pendingFrame: 0
    property bool prerolled: false
    // Whole seconds of preroll left, for the Program Monitor's countdown.
    property int countdown: 0
    readonly property bool waiting: pendingTrack >= 0
    readonly property bool busy: waiting || voiceOver.recording
    // Postroll: playback continues this long after the take stops.
    readonly property bool postrolling: postroll.running
    // A punch-in under way: its In and Out (Out exclusive), the track, and
    // whether playback has reached Out.
    property bool punching: false
    property real punchIn: -1
    property real punchOut: -1
    property int punchTrack: -1
    property bool punchArmed: false // waiting for playback's clock to start the file
    property bool punchDone: false

    function toggle(track) {
        if (busy)
            stop()
        else
            start(track)
    }
    function start(track) {
        if (busy)
            return
        postroll.stop()
        if (timeline.inPoint >= 0 && timeline.outPoint > timeline.inPoint) {
            startPunch(track)
            return
        }
        const at = program.position
        const pre = prefs.voiceOverPrerollOn ? Math.round(prefs.voiceOverPreroll * timeline.fps) : 0
        pendingTrack = track
        pendingFrame = at
        prerolled = pre > 0 && at > 0
        if (!prerolled) {
            // No preroll to play: with Countdown Sound Cues on, count 3, 2,
            // 1 where the playhead stands, so it's clear the take is coming.
            if (prefs.voiceOverCountdown) {
                countdown = 3
                voiceOver.cue(false)
                stillCountdown.restart()
            } else {
                begin()
            }
            return
        }
        countdown = 0
        program.seek(Math.max(0, at - pre))
        program.play()
    }
    function startPunch(track) {
        const preSeconds = prefs.voiceOverPrerollOn ? prefs.voiceOverPreroll : prefs.playbackPreroll
        const pre = Math.max(0, Math.round((preSeconds || 0) * timeline.fps))
        punching = true
        punchDone = false
        punchIn = timeline.inPoint
        punchOut = timeline.outPoint
        punchTrack = track
        pendingTrack = track
        pendingFrame = punchIn
        prerolled = true
        countdown = 0
        punchArmed = true
        program.seek(Math.max(0, punchIn - pre))
        program.play()
    }
    // Playback's clock is running from the preroll's first frame: the file
    // starts here, so its samples line up with the frames playing.
    function armPunch() {
        punchArmed = false
        if (!voiceOver.startPunch(punchTrack, program.position, punchIn, punchOut, project.recordingsFolder())) {
            endPunch()
            program.pause()
        }
    }
    function endPunch() {
        punching = false
        punchArmed = false
        punchDone = false
        pendingTrack = -1
        countdown = 0
    }
    // Out: the clip ends here; playback (and the file, as a handle) runs
    // on through the postroll, at least half a second, then stops, which
    // ends the take.
    function reachOut() {
        punchDone = true
        const post = prefs.voiceOverPostrollOn ? prefs.voiceOverPostroll : prefs.playbackPostroll
        postroll.interval = Math.max(500, (post || 0) * 1000)
        postroll.restart()
    }
    // The playhead has reached where the take belongs: record from here.
    function begin() {
        if (punching) {
            // The file is already running; the countdown ends.
            pendingTrack = -1
            countdown = 0
            if (prefs.voiceOverCountdown)
                voiceOver.cue(true)
            return
        }
        const track = pendingTrack
        pendingTrack = -1
        countdown = 0
        if (prefs.voiceOverCountdown)
            voiceOver.cue(true)
        if (voiceOver.start(track, pendingFrame, project.recordingsFolder())) {
            if (!program.playing)
                program.play()
        } else if (prerolled) {
            program.pause()
        }
    }
    function cancel() {
        stillCountdown.stop()
        pendingTrack = -1
        countdown = 0
    }
    function stop() {
        if (punching) {
            // Before In nothing is kept; after, the clip ends where it stopped.
            const early = waiting
            endPunch()
            postroll.stop()
            if (!early && voiceOver.recording)
                voiceOver.stop()
            program.pause()
            return
        }
        if (waiting) {
            cancel()
            program.pause()
            return
        }
        if (!voiceOver.recording)
            return
        voiceOver.stop()
        if (prefs.voiceOverPostrollOn && prefs.voiceOverPostroll > 0) {
            postroll.interval = Math.max(1, prefs.voiceOverPostroll) * 1000
            postroll.restart()
        }
        else
            program.pause()
    }
    // The countdown without preroll: a second a step, the playhead still.
    Timer {
        id: stillCountdown
        interval: 1000
        repeat: true
        onTriggered: {
            if (!recorder.waiting) {
                stop()
                return
            }
            recorder.countdown -= 1
            if (recorder.countdown > 0) {
                voiceOver.cue(false)
            } else {
                stop()
                recorder.begin()
            }
        }
    }
    Timer {
        id: postroll
        interval: Math.max(1, prefs.voiceOverPostroll) * 1000
        onTriggered: {
            if (recorder.punching) {
                recorder.endPunch()
                if (voiceOver.recording)
                    voiceOver.stop()
            }
            program.pause()
        }
    }
    // A take records until it is stopped: playback runs on past the end of
    // the sequence instead of pausing there, which used to end the take as
    // soon as the playhead reached the last clip. A punch-in has its Out.
    Connections {
        target: voiceOver
        function onRecordingChanged() {
            program.runOn = voiceOver.recording && !recorder.punching
            if (!voiceOver.recording && !program.playing && program.position > program.duration)
                program.seek(program.duration)
        }
    }
    Connections {
        target: program
        function onClockStarted() {
            if (recorder.punchArmed)
                recorder.armPunch()
        }
        function onPositionChanged() {
            if (recorder.punching && !recorder.waiting && !recorder.punchDone && program.position >= recorder.punchOut) {
                recorder.reachOut()
                return
            }
            if (!recorder.waiting || recorder.punchArmed)
                return
            const left = recorder.pendingFrame - program.position
            if (left <= 0) {
                recorder.begin()
                return
            }
            const seconds = Math.ceil(left / timeline.fps)
            if (seconds !== recorder.countdown) {
                recorder.countdown = seconds
                if (prefs.voiceOverCountdown)
                    voiceOver.cue(false)
            }
        }
        // Stopping playback during preroll calls the take off; during
        // postroll it just ends the postroll.
        function onPlayingChanged() {
            if (program.playing)
                return
            if (recorder.punching)
                recorder.endPunch()
            if (recorder.waiting)
                recorder.cancel()
            postroll.stop()
        }
    }
}
