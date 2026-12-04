import QtQuick
import QtQuick.Layouts
import A1Edit

// The Sample View: the timeline zoomed past frames into one audio clip's
// samples, around the playhead (Audacity's waveform at sample level). The
// wheel scrolls and Ctrl+wheel zooms (down to one sample a 64th of a pixel
// up to 64 pixels a sample). A drag selects samples, snapped to zero
// crossings when that's on; Shift+drag scrubs sample by sample; with Draw
// on, a drag draws the samples under it. Selection tools and Apply write
// a processed copy of the clip on a worker, one undo step each. The
// clip's edges show as handles: drag one to trim the clip to that sample
// (snapped to a zero crossing when that's on), one undo step.
Rectangle {
    id: lens
    objectName: "sampleLens"
    visible: clipId >= 0
    height: 170
    color: Style.panelAlt
    border.color: Style.border
    property int clipId: -1
    property var clip: ({})
    readonly property int rate: timeline.sampleRate()
    readonly property real samplesPerFrame: rate / Math.max(1, timeline.fps)
    // Where the clip's media sits: sequence sample = media sample + offset.
    readonly property real offset: clipId >= 0 ? (clip.start - clip.inPoint) * samplesPerFrame : 0
    property real centerSample: 0 // media
    property bool drawing: false
    property bool zeroCrossings: true
    property bool following: true
    // Where the clip's sound starts and stops, in media samples.
    // Positions below are written out as (sample - view.firstSample) *
    // view.pixelsPerSample: view.xOf() is a call, which bindings don't
    // re-run on scroll or zoom.
    readonly property var edges: {
        if (clipId < 0)
            return [0, 0]
        const e = timeline.clipAudioEdges(clipId)
        void clip // re-read when the clip changes
        return e.length === 2 ? [e[0] * samplesPerFrame - offset, e[1] * samplesPerFrame - offset] : [0, 0]
    }

    function audioClipAt(frame) {
        const picked = timeline.selection.filter(id => !timeline.clipIsVideo(id) && timeline.clipKind(id) === "media")
        for (const id of picked) {
            const c = timeline.clip(id)
            if (frame >= c.start && frame < c.start + c.length)
                return id
        }
        for (const t of timeline.tracks) {
            if (t.video)
                continue
            const id = timeline.clipAt(t.index, frame)
            if (id && timeline.clipKind(id) === "media")
                return id
        }
        return -1
    }
    // Opens on the audio clip under the playhead; false when there is none.
    function openAtPlayhead() {
        const id = audioClipAt(program.position)
        if (id < 0) {
            Ui.toast(qsTr("Sample View needs an audio clip under the playhead."))
            return false
        }
        const c = timeline.clip(id)
        if (Math.abs(c.speed - 1) > 1e-9 || c.reverse) {
            Ui.toast(qsTr("Sample View shows clips at 100 % speed, not reversed."))
            return false
        }
        clip = c
        clipId = id
        following = true
        view.selectionFrom = view.selectionTo = -1
        view.clearEdits()
        followPlayhead()
        return true
    }
    function close() {
        clipId = -1
        clip = ({})
    }
    function toggle() { return clipId >= 0 ? (close(), true) : openAtPlayhead() }
    function followPlayhead() {
        if (clipId >= 0 && following)
            centerSample = program.position * samplesPerFrame - offset
    }
    Connections {
        target: program
        enabled: lens.clipId >= 0
        function onPositionChanged() { lens.followPlayhead() }
    }
    Connections {
        target: timeline
        enabled: lens.clipId >= 0
        // The clip changed under the view (a processed copy, an undo).
        function onChanged() {
            const c = timeline.clip(lens.clipId)
            if (!c.path)
                lens.close()
            else
                lens.clip = c
        }
    }
    function apply(op, options, name) {
        if (!clipOps.processAudioLater([clipId], op, options, folder(), name)) {
            Ui.toast(qsTr("Wait for %1 to finish.").arg(clipOps.task))
            return false
        }
        return true
    }
    function folder() {
        const base = typeof project !== "undefined" && project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/"))
                   : typeof prefs !== "undefined" ? prefs.cacheDirectory : ""
        return base + "/Processed Audio"
    }
    // The selection, as seconds into the clip.
    function selectionOptions() {
        const inSample = clip.inPoint * samplesPerFrame
        return { fromSec: (view.selectionFrom - inSample) / rate, toSec: (view.selectionTo - inSample) / rate }
    }
    readonly property bool hasSelection: view.selectionFrom >= 0 && view.selectionTo > view.selectionFrom
    function applyDrawing() {
        const inSample = Math.round(clip.inPoint * samplesPerFrame)
        const edits = view.edits().map(e => [e[0] - inSample, e[1], e[2]])
        if (edits.length > 0 && apply("drawSamples", { edits: edits }, qsTr("Draw Samples")))
            view.clearEdits()
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 1
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            Layout.leftMargin: 6
            Layout.rightMargin: 4
            spacing: 6
            Text {
                text: qsTr("Sample View")
                color: Style.text
                font.pixelSize: Style.small
                font.weight: Font.DemiBold
            }
            Text {
                Layout.fillWidth: true
                elide: Text.ElideRight
                color: Style.textDim
                font.pixelSize: Style.small
                text: lens.clipId < 0 ? "" : (lens.clip.name || "") + "  ·  " + qsTr("sample %1").arg(Math.round(lens.centerSample).toLocaleString(Qt.locale(), "f", 0))
                      + "  ·  " + (view.pixelsPerSample >= 1 ? qsTr("%1 px a sample").arg(view.pixelsPerSample.toFixed(view.pixelsPerSample < 10 ? 1 : 0))
                                                              : qsTr("%1 samples a px").arg((1 / view.pixelsPerSample).toFixed(0)))
                      + (lens.hasSelection ? "  ·  " + qsTr("%1 samples selected").arg(Math.round(view.selectionTo - view.selectionFrom)) : "")
            }
            component LensButton: Rectangle {
                id: button
                property string label
                property bool on: false
                property bool active: true
                signal clicked
                Layout.preferredHeight: 20
                Layout.preferredWidth: text.implicitWidth + 14
                radius: 3
                opacity: active ? 1 : 0.4
                color: on ? Style.gray(0.3) : buttonMouse.containsMouse && active ? Style.gray(0.2) : "transparent"
                border.color: Style.gray(0.32)
                Text { id: text; anchors.centerIn: parent; text: button.label; color: button.on ? Style.strong : Style.text; font.pixelSize: Style.small }
                MouseArea { id: buttonMouse; anchors.fill: parent; hoverEnabled: true; enabled: button.active; onClicked: button.clicked() }
            }
            LensButton { objectName: "lensDraw"; label: qsTr("Draw"); on: lens.drawing; onClicked: lens.drawing = !lens.drawing }
            LensButton { objectName: "lensZero"; label: qsTr("At Zero Crossings"); on: lens.zeroCrossings; onClicked: lens.zeroCrossings = !lens.zeroCrossings }
            LensButton { objectName: "lensSilence"; label: qsTr("Silence"); active: lens.hasSelection; onClicked: lens.apply("silence", lens.selectionOptions(), qsTr("Silence Audio")) }
            LensButton { objectName: "lensFadeIn"; label: qsTr("Fade In"); active: lens.hasSelection; onClicked: lens.apply("adjustableFade", Object.assign(lens.selectionOptions(), { start: 0, end: 100 }), qsTr("Fade In")) }
            LensButton { objectName: "lensFadeOut"; label: qsTr("Fade Out"); active: lens.hasSelection; onClicked: lens.apply("adjustableFade", Object.assign(lens.selectionOptions(), { start: 100, end: 0 }), qsTr("Fade Out")) }
            LensButton { objectName: "lensRepair"; label: qsTr("Repair"); active: lens.hasSelection && view.selectionTo - view.selectionFrom <= lens.rate / 2; onClicked: lens.apply("repair", lens.selectionOptions(), qsTr("Repair")) }
            LensButton { objectName: "lensApply"; label: qsTr("Apply Drawing (%1)").arg(view.editCount); visible: view.editCount > 0; onClicked: lens.applyDrawing() }
            LensButton { objectName: "lensDiscard"; label: qsTr("Discard"); visible: view.editCount > 0; onClicked: view.clearEdits() }
            LensButton { objectName: "lensClose"; label: "✕"; onClicked: lens.close() }
        }
        SampleView {
            id: view
            objectName: "sampleView"
            Layout.fillWidth: true
            Layout.fillHeight: true
            path: lens.clipId >= 0 ? lens.clip.path : ""
            rate: lens.rate
            channels: lens.clipId >= 0 ? lens.clip.channels : 0
            pixelsPerSample: 4
            firstSample: lens.centerSample - width / 2 / pixelsPerSample
            color: Style.waveform
            // The playhead.
            Rectangle {
                readonly property real at: (program.position * lens.samplesPerFrame - lens.offset - view.firstSample) * view.pixelsPerSample
                visible: at >= 0 && at <= view.width
                x: at
                width: 1
                height: parent.height
                color: Style.accent
            }
            // Outside the clip, dimmed; its edges, as handles.
            Rectangle {
                readonly property real edgeX: Math.min(view.width, (lens.edges[0] - view.firstSample) * view.pixelsPerSample)
                visible: edgeX > 0
                width: Math.max(0, edgeX)
                height: parent.height
                color: Qt.rgba(0, 0, 0, 0.55)
            }
            Rectangle {
                readonly property real edgeX: Math.max(0, (lens.edges[1] - view.firstSample) * view.pixelsPerSample)
                visible: edgeX < view.width
                x: edgeX
                width: Math.max(0, view.width - edgeX)
                height: parent.height
                color: Qt.rgba(0, 0, 0, 0.55)
            }
            component EdgeHandle: Item {
                id: handle
                required property bool head
                property real dragSample: -1
                readonly property real sample: dragSample >= 0 ? dragSample : lens.edges[head ? 0 : 1]
                readonly property real at: (sample - view.firstSample) * view.pixelsPerSample
                visible: at >= -6 && at <= view.width + 6
                x: at - 6
                width: 12
                height: parent.height
                z: 2
                Rectangle { x: 5.5; width: 1; height: parent.height; color: Style.strong }
                Rectangle { x: handle.head ? 6 : 0; y: 0; width: 6; height: 14; color: Style.strong }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.SizeHorCursor
                    property real grab: 0
                    onPressed: (event) => { lens.following = false; grab = handle.at - mapToItem(view, event.x, 0).x }
                    onPositionChanged: (event) => {
                        if (!pressed)
                            return
                        const s = view.sampleAt(Math.max(0, Math.min(view.width, mapToItem(view, event.x, 0).x + grab)))
                        handle.dragSample = lens.zeroCrossings ? view.nearestZeroCrossing(s, 2048) : Math.round(s)
                    }
                    onReleased: {
                        const s = handle.dragSample
                        handle.dragSample = -1
                        if (s >= 0 && Math.abs(s - lens.edges[handle.head ? 0 : 1]) >= 0.5
                                && !timeline.trimAudioToSample(lens.clipId, handle.head, s / lens.rate))
                            Ui.toast(qsTr("The clip can't be trimmed there."))
                    }
                }
            }
            EdgeHandle { objectName: "lensHead"; head: true }
            EdgeHandle { objectName: "lensTail"; head: false }
            MouseArea {
                id: mouse
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton
                cursorShape: lens.drawing ? Qt.CrossCursor : Qt.IBeamCursor
                property real anchor: -1
                property real lastSample: -1
                property real lastValue: 0
                property int lane: 0
                property bool scrubbing: false
                onPressed: (event) => {
                    lens.following = false
                    scrubbing = (event.modifiers & Qt.ShiftModifier) !== 0
                    const s = view.sampleAt(event.x)
                    if (scrubbing) {
                        program.scrubSample(Math.round(s + lens.offset))
                        return
                    }
                    if (lens.drawing) {
                        lane = view.laneAt(event.y)
                        lastSample = Math.round(s)
                        lastValue = view.valueAt(event.y)
                        view.draw(lastSample, lastValue, lastSample, lastValue, lane)
                        return
                    }
                    anchor = lens.zeroCrossings ? view.nearestZeroCrossing(s) : Math.round(s)
                    view.selectionFrom = view.selectionTo = -1
                }
                onPositionChanged: (event) => {
                    if (!pressed)
                        return
                    const s = view.sampleAt(Math.max(0, Math.min(view.width, event.x)))
                    if (scrubbing) {
                        program.scrubSample(Math.round(s + lens.offset))
                        return
                    }
                    if (lens.drawing) {
                        const sample = Math.round(s), value = view.valueAt(lane === 0 ? Math.min(event.y, view.height / 2 - 1) : Math.max(event.y, view.height / 2))
                        view.draw(lastSample, lastValue, sample, value, lane)
                        lastSample = sample
                        lastValue = value
                        return
                    }
                    const edge = lens.zeroCrossings ? view.nearestZeroCrossing(s) : Math.round(s)
                    view.selectionFrom = Math.min(anchor, edge)
                    view.selectionTo = Math.max(anchor, edge)
                }
                onReleased: { scrubbing = false; lens.following = !lens.hasSelection && view.editCount === 0 }
                onWheel: (wheel) => {
                    lens.following = false
                    const steps = (wheel.angleDelta.y || wheel.angleDelta.x) / 120
                    if (wheel.modifiers & (Qt.ControlModifier | Qt.AltModifier)) {
                        // Zoom around the pointer.
                        const under = view.sampleAt(wheel.x)
                        view.pixelsPerSample = view.pixelsPerSample * Math.pow(1.25, steps)
                        lens.centerSample = under - (wheel.x - view.width / 2) / view.pixelsPerSample
                    } else {
                        lens.centerSample -= steps * 40 / view.pixelsPerSample
                    }
                }
            }
        }
    }
}
