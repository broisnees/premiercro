import QtQuick

// Premiere's hot-text timecode: drag sideways on it to move the playhead
// (Shift ten times faster, Ctrl a frame per ten pixels), click to type one.
TextInput {
    id: field
    // The player whose playhead it shows and moves.
    property var player
    // The text while not typing.
    property string shown
    // Turns typed text into a frame; NaN or below 0 leaves the playhead.
    property var parse: (input) => NaN
    // A typed timecode went in, or Escape left the field.
    signal done()

    text: shown
    color: Style.accent
    font.features: { "tnum": 1 }
    selectByMouse: true
    onAccepted: {
        const frame = parse(text)
        if (frame >= 0 && player)
            player.seek(Math.round(frame))
        text = Qt.binding(() => field.shown)
        done()
    }
    onActiveFocusChanged: if (!activeFocus) text = Qt.binding(() => field.shown)
    Keys.onEscapePressed: done()

    MouseArea {
        objectName: "timecodeScrub"
        anchors.fill: parent
        // While typing, presses go to the text for selecting.
        visible: !field.activeFocus
        hoverEnabled: true
        cursorShape: Qt.SizeHorCursor
        preventStealing: true
        property real pressX
        property real startFrame
        property bool dragged: false
        onPressed: (event) => {
            pressX = event.x
            startFrame = field.player ? field.player.position : 0
            dragged = false
        }
        onPositionChanged: (event) => {
            if (!pressed || !field.player)
                return
            const dx = event.x - pressX
            if (!dragged && Math.abs(dx) < 3)
                return
            if (!dragged)
                field.player.pause()
            dragged = true
            const speed = (event.modifiers & Qt.ShiftModifier) ? 10 : (event.modifiers & Qt.ControlModifier) ? 0.1 : 1
            field.player.scrub(Math.max(0, Math.min(field.player.duration, Math.round(startFrame + dx * speed))))
        }
        onReleased: (event) => {
            if (dragged)
                return
            // Cmd-click: timecode and frames swap, as in Premiere (the
            // project's display format).
            if (event.modifiers & Qt.ControlModifier) {
                const now = timeline.displayFormat
                project.setSettings({ videoDisplayFormat: now === "frames" ? "timecode" : "frames" })
                return
            }
            field.forceActiveFocus()
            field.selectAll()
        }
    }
}
