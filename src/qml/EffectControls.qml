import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Effect Controls, as in Premiere: the selected clip's video effects, then
// its linked audio clip's, each property with a stopwatch, value, keyframe
// navigator and reset on the left and its keyframes on a lane to the right.
Item {
    id: controls
    readonly property var transitionPick: Ui.selectedTransition
    property var transitionClip: ({})
    onTransitionPickChanged: transitionClip = transitionPick ? timeline.clip(transitionPick.clipId) : ({})
    readonly property int videoId: { const s = timeline.selection; for (const id of s) if (timeline.clipIsVideo(id)) return id; return 0 }
    readonly property int audioId: { const s = timeline.selection; for (const id of s) if (!timeline.clipIsVideo(id)) return id; return 0 }
    property var videoClip: ({})
    property var audioClip: ({})
    property var collapsed: ({})
    property real split: 0.6
    readonly property real leftWidth: Math.max(330, width * split)
    readonly property real laneWidth: Math.max(40, width - leftWidth - 14)
    readonly property var anyClip: videoId ? videoClip : audioClip
    readonly property real clipStart: anyClip.start || 0
    readonly property real clipLength: Math.max(1, anyClip.length || 1)

    function refresh() {
        videoClip = videoId ? timeline.clip(videoId, program.position) : ({})
        audioClip = audioId ? timeline.clip(audioId, program.position) : ({})
    }
    onVideoIdChanged: refresh()
    onAudioIdChanged: refresh()
    Connections { target: timeline; function onChanged() { controls.refresh() } }
    // Values follow the playhead (for keyframes), no faster than needed.
    Connections { target: program; function onPositionChanged() { if ((controls.videoId || controls.audioId) && !refreshTimer.running) refreshTimer.start() } }
    Timer { id: refreshTimer; interval: program.playing ? 100 : 33; onTriggered: controls.refresh() }

    function laneX(frame) { return (frame - clipStart) / clipLength * laneWidth }
    readonly property real lanePxPerFrame: laneWidth / clipLength

    // Keyframe drag: picked keys preview at frame + keyDrag until release,
    // which moves them all as one undo step.
    property real keyDrag: 0
    property bool keyDragging: false
    property string keyHint: ""
    property point keyHintAt
    // Marquee over the lanes, in controls coordinates.
    property rect keyMarquee: Qt.rect(0, 0, 0, 0)
    signal keyMarqueeCommitted(rect area, var picks)

    // Lands on the playhead when within 5 px of it.
    function snapKeyFrame(frame) {
        return Math.abs(frame - program.position) * lanePxPerFrame < 5 ? program.position : frame
    }
    function finishKeyDrag() {
        const delta = keyDrag
        keyDrag = 0
        keyDragging = false
        keyHint = ""
        if (delta === 0 || Ui.selectedKeys.length === 0)
            return
        const applied = timeline.moveKeys(Ui.selectedKeys, delta)
        if (applied !== 0)
            Ui.selectedKeys = Ui.selectedKeys.map(k => Object.assign({}, k, { frame: k.frame + applied }))
    }
    function showKeyHint(text, item, x) {
        const p = item.mapToItem(controls, x, 0)
        keyHintAt = Qt.point(Math.max(4, Math.min(controls.width - 120, p.x + 12)), Math.max(0, p.y - 26))
        keyHint = text
    }
    function frameAtLane(x) { return Math.round(clipStart + Math.max(0, Math.min(1, x / laneWidth)) * (clipLength - 1)) }

    // The rows an effect shows. Motion groups Position and Anchor Point
    // into pairs and Uniform Scale into a checkbox, as Premiere does.
    function rowsFor(fx) {
        const rows = []
        const byKey = {}
        for (const p of fx.params)
            byKey[p.key] = p
        if (fx.type === "motion") {
            rows.push({ kind: "pair", label: qsTr("Position"), params: [byKey.x, byKey.y], offset: [timeline.frameWidth / 2, timeline.frameHeight / 2] })
            rows.push({ kind: "param", param: byKey.scale, label: byKey.scale.label })
            rows.push({ kind: "param", param: byKey.scaleWidth, label: byKey.scaleWidth.label, disabled: byKey.uniform.value >= 0.5 })
            rows.push({ kind: "check", param: byKey.uniform, label: byKey.uniform.label })
            rows.push({ kind: "param", param: byKey.rotation, label: byKey.rotation.label })
            rows.push({ kind: "pair", label: qsTr("Anchor Point"), params: [byKey.anchorX, byKey.anchorY], offset: [0, 0] })
            return rows
        }
        if (fx.type === "opacity") {
            rows.push({ kind: "maskTools", param: byKey.maskShape, label: "" })
            rows.push({ kind: "param", param: byKey.opacity, label: byKey.opacity.label })
            rows.push({ kind: "choice", param: byKey.blend, label: byKey.blend.label })
            if (byKey.maskShape.value >= 1) {
                rows.push({ kind: "pair", label: qsTr("Mask Center"), params: [byKey.maskX, byKey.maskY], offset: [0, 0] })
                rows.push({ kind: "pair", label: qsTr("Mask Size"), params: [byKey.maskWidth, byKey.maskHeight], offset: [0, 0] })
                rows.push({ kind: "param", param: byKey.maskFeather, label: byKey.maskFeather.label })
                rows.push({ kind: "param", param: byKey.maskExpansion, label: byKey.maskExpansion.label })
                rows.push({ kind: "check", param: byKey.maskInvert, label: byKey.maskInvert.label })
            }
            return rows
        }
        if (fx.type === "lumetri") {
            // Premiere's Lumetri sections; curves and looks are edited in
            // the Lumetri Color panel.
            const section = (label, keys) => {
                rows.push({ kind: "heading", label: label })
                for (const k of keys) {
                    const p = byKey[k]
                    if (p)
                        rows.push({ kind: !p.animatable && p.min === 0 && p.max === 1 ? "check" : "param", param: p, label: p.label })
                }
            }
            const wheels = (label, pairs) => {
                rows.push({ kind: "heading", label: label })
                for (const w of pairs)
                    if (byKey[w[1]]) {
                        rows.push({ kind: "pair", label: w[0], params: [byKey[w[1]], byKey[w[2]]], offset: [0, 0] })
                        rows.push({ kind: "param", param: byKey[w[3]], label: w[0] + " " + qsTr("Level") })
                    }
            }
            section(qsTr("Basic Correction"), ["temperature", "tint", "exposure", "contrast", "highlights", "shadows", "whites", "blacks", "saturation", "vibrance"])
            section(qsTr("Creative"), ["lookIntensity", "fadedFilm", "creativeSharpen", "creativeVibrance", "creativeSaturation", "tintBalance"])
            rows.push({ kind: "pair", label: qsTr("Shadow Tint"), params: [byKey.shadowTintX, byKey.shadowTintY], offset: [0, 0] })
            rows.push({ kind: "pair", label: qsTr("Highlight Tint"), params: [byKey.highlightTintX, byKey.highlightTintY], offset: [0, 0] })
            wheels(qsTr("Color Wheels"), [[qsTr("Shadows"), "liftX", "liftY", "liftL"], [qsTr("Midtones"), "gammaX", "gammaY", "gammaL"],
                                          [qsTr("Highlights"), "gainX", "gainY", "gainL"]])
            section(qsTr("HSL Secondary"), ["hslOn", "hslHue", "hslRange", "hslSoftness", "hslSatMin", "hslLumMin", "hslLumMax",
                                            "hslHueShift", "hslSaturation", "hslLuminance"])
            section(qsTr("Vignette"), ["vignetteAmount", "vignetteMidpoint", "vignetteFeather"])
            return rows.filter(r => r.kind === "heading" || (r.param !== undefined ? !!r.param : r.params.every(x => !!x)))
        }
        for (const p of fx.params) {
            if (p.choices.length > 0)
                rows.push({ kind: "choice", param: p, label: p.label })
            else if (!p.animatable && p.min === 0 && p.max === 1)
                rows.push({ kind: "check", param: p, label: p.label })
            else
                rows.push({ kind: "param", param: p, label: p.label })
        }
        return rows
    }

    // A picked transition: its type and duration, as Premiere shows it.
    Rectangle {
        visible: controls.transitionPick !== null
        anchors.fill: parent
        color: Style.panel
        z: 10
        Connections { target: timeline; function onChanged() { if (controls.transitionPick) controls.transitionClip = timeline.clip(controls.transitionPick.clipId) } }
        readonly property bool head: controls.transitionPick ? controls.transitionPick.head : true
        readonly property string type: head ? (controls.transitionClip.transInType || "") : (controls.transitionClip.transOutType || "")
        readonly property real frames: head ? (controls.transitionClip.transIn || 0) : (controls.transitionClip.transOut || 0)
        Column {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 10
            Text { text: Ui.transitionName(parent.parent.type); color: "white"; font.pixelSize: Style.title; font.weight: Font.DemiBold }
            Text {
                text: qsTr("On %1, at its %2").arg(controls.transitionClip.name || "").arg(parent.parent.head ? qsTr("start") : qsTr("end"))
                color: Style.textDim
                font.pixelSize: Style.small
            }
            Row {
                spacing: 10
                Text { width: 90; text: qsTr("Duration"); color: Style.text; font.pixelSize: Style.body; anchors.verticalCenter: parent.verticalCenter }
                HotNumber {
                    anchors.verticalCenter: parent.verticalCenter
                    value: parent.parent.parent.frames
                    from: 1; to: 100000; step: 0.25; decimals: 0; suffix: qsTr(" frames")
                    onEdited: (v) => timeline.setClipTransition(controls.transitionPick.clipId, parent.parent.parent.head, Math.round(v), parent.parent.parent.type)
                }
                Text { anchors.verticalCenter: parent.verticalCenter; text: timeline.timecode(parent.parent.parent.frames); color: Style.textDim; font.pixelSize: Style.small }
            }
            Row {
                spacing: 10
                Text { width: 90; text: qsTr("Transition"); color: Style.text; font.pixelSize: Style.body; anchors.verticalCenter: parent.verticalCenter }
                PComboBox {
                    width: 180
                    readonly property var types: controls.transitionClip.isVideo === false ? Ui.audioTransitions : Ui.videoTransitions
                    model: types.map(t => Ui.transitionName(t))
                    currentIndex: Math.max(0, types.indexOf(parent.parent.parent.type))
                    onActivated: (index) => timeline.setClipTransition(controls.transitionPick.clipId, parent.parent.parent.head, parent.parent.parent.frames, types[index])
                }
            }
            Text {
                width: parent.width
                text: qsTr("Alignment: centered on the cut when the clips touch; otherwise a fade from or to black (or silence) inside the clip.")
                color: Style.textFaint
                font.pixelSize: Style.small
                wrapMode: Text.Wrap
            }
            PButton { text: qsTr("Clear Transition"); onClicked: { timeline.setClipTransition(controls.transitionPick.clipId, parent.parent.head, 0, ""); Ui.selectedTransition = null } }
        }
    }

    Text {
        visible: !controls.videoId && !controls.audioId
        anchors.centerIn: parent
        text: qsTr("(no clips selected)")
        color: Style.textDim
        font.pixelSize: Style.body
    }

    ColumnLayout {
        visible: controls.videoId || controls.audioId
        anchors.fill: parent
        spacing: 0

        // Header: clip name on the left, the clip's span and playhead on the lane.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            color: Style.panelAlt
            Text {
                x: 10
                width: controls.leftWidth - 20
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Source · %1").arg(controls.anyClip.name || "")
                color: Style.textDim
                font.pixelSize: Style.small
                elide: Text.ElideRight
            }
            Item {
                id: laneHeader
                x: controls.leftWidth
                width: controls.laneWidth
                height: parent.height
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    height: 16
                    radius: 2
                    color: Style.videoClip
                    Text { x: 4; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 8; text: controls.anyClip.name || ""; color: "#0e1a2c"; font.pixelSize: Style.small; elide: Text.ElideRight }
                }
                Rectangle {
                    visible: program.position >= controls.clipStart && program.position < controls.clipStart + controls.clipLength
                    x: controls.laneX(program.position)
                    width: 1
                    height: parent.height
                    color: Style.accent
                }
                MouseArea {
                    anchors.fill: parent
                    preventStealing: true
                    onPressed: (event) => program.seek(controls.frameAtLane(event.x))
                    onPositionChanged: (event) => program.seek(controls.frameAtLane(event.x))
                }
            }
        }

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentHeight: column.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            Column {
                id: column
                width: parent.width

                SectionHeader { visible: controls.videoId !== 0; text: qsTr("Video") }
                Repeater {
                    model: controls.videoId ? (controls.videoClip.effects || []).length : 0
                    EffectBlock { required property int index; clipId: controls.videoId; fx: controls.videoClip.effects[index] }
                }
                // Time Remapping: the clip's speed.
                Column {
                    visible: controls.videoId !== 0 && controls.videoClip.kind !== "title"
                    width: parent.width
                    BlockHeader { title: qsTr("Time Remapping"); fxEnabled: true; canToggle: false; blockKey: "time" }
                    Row {
                        visible: !controls.collapsed[controls.videoId + ":time"]
                        height: 26
                        Item { width: 46; height: 1 }
                        Text { width: 110; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Speed"); color: Style.text; font.pixelSize: Style.body }
                        HotNumber {
                            anchors.verticalCenter: parent.verticalCenter
                            value: (controls.videoClip.speed || 1) * 100
                            from: 1; to: 10000; step: 1; decimals: 2; suffix: "%"
                            onEdited: (v) => timeline.setSpeed([controls.videoId], v / 100, controls.videoClip.reverse === true, false)
                        }
                    }
                }

                SectionHeader { visible: controls.audioId !== 0; text: qsTr("Audio") }
                Repeater {
                    model: controls.audioId ? (controls.audioClip.effects || []).length : 0
                    EffectBlock { required property int index; clipId: controls.audioId; fx: controls.audioClip.effects[index] }
                }
                Item { width: 1; height: 24 }
            }
        }
    }
