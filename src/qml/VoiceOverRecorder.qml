import QtQuick

// Runs a voice-over take as Voice-Over Record Settings asks: with preroll,
// playback starts that many seconds early and recording waits for the
// playhead (counting down, with sound cues if they're on); with postroll,
// playback runs on after the take stops. Track headers' microphone buttons
// go through here.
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
        const at = program.position
        const pre = prefs.voiceOverPrerollOn ? Math.round(prefs.voiceOverPreroll * timeline.fps) : 0
        pendingTrack = track
        pendingFrame = at
        prerolled = pre > 0 && at > 0
        if (!prerolled) {
            begin()
            return
        }
        countdown = 0
        program.seek(Math.max(0, at - pre))
        program.play()
    }
    // The playhead has reached where the take belongs: record from here.
    function begin() {
        const track = pendingTrack
        pendingTrack = -1
        countdown = 0
        if (prerolled && prefs.voiceOverCountdown)
            voiceOver.cue(true)
        if (voiceOver.start(track, pendingFrame, project.recordingsFolder())) {
            if (!program.playing)
                program.play()
        } else if (prerolled) {
            program.pause()
        }
    }
    function cancel() {
        pendingTrack = -1
        countdown = 0
    }
    function stop() {
        if (waiting) {
            cancel()
            program.pause()
            return
        }
        if (!voiceOver.recording)
            return
        voiceOver.stop()
        if (prefs.voiceOverPostrollOn && prefs.voiceOverPostroll > 0)
            postroll.restart()
        else
            program.pause()
    }
    Timer { id: postroll; interval: Math.max(1, prefs.voiceOverPostroll) * 1000; onTriggered: program.pause() }
    Connections {
        target: program
        function onPositionChanged() {
            if (!recorder.waiting)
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
            if (recorder.waiting)
                recorder.cancel()
            postroll.stop()
        }
    }
}
