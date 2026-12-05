import QtQuick
import QtQuick.Layouts

// A track's header: source patch and target on the left, then the buttons
// picked with Customize Video/Audio Header (Preferences keeps the order).
// Taller tracks show the name, and for audio a volume knob, pan knob and
// meter, below. Shift-click Sync Lock, the eye, Mute or Solo to set every
// track of the kind.
Rectangle {
    id: header
    property var track: ({})
    property int baseHeight: 36
    property Item panel: null // the TimelinePanel; typed as it, the panel and this file load each other in a cycle
    property int row: -1
    readonly property bool isTarget: track.index === (track.video ? timeline.videoTarget : timeline.audioTarget)
    // The target cell lights only while its kind is targeted (Ctrl+0/9).
    readonly property bool targeted: timeline.targetedTracks.indexOf(track.index) >= 0
    readonly property bool patched: track.video ? timeline.videoPatched : timeline.audioPatched
    readonly property var buttons: (track.video ? prefs.timelineVideoHeader : prefs.timelineAudioHeader) || []
    readonly property bool expanded: height >= baseHeight * 1.6
    // Volume, pan and meter fit beside the buttons only in a wide header;
    // a narrow one cut them off, so they wait for the expanded track.
    readonly property bool inline: !expanded && width >= 280
    readonly property string keyframeMode: track.keyframes || ""
    readonly property string bandKey: track.video ? "opacity" : "level"
    readonly property string bandEffect: track.video ? "opacity" : "volume"

    color: Style.panelAlt
    Behavior on height { enabled: prefs.timelineAnimateHeights && !(header.panel && header.panel.resizingRow === header.row); NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }

    // A track's number within its kind (V2 is 2).
    function kindNumber(t) { return parseInt((t.name || "").slice(1)) || 1 }
    function trackOfKind(video, n) {
        if (!panel) return null
        for (const t of panel.tracks)
            if (t.video === video && kindNumber(t) === n) return t
        return null
    }
    // Shift-drag on a patch: both source patches move by the same number
    // of tracks, each kept within its own kind.
    function shiftPatches(delta) {
        if (!delta) return
        for (const video of [true, false]) {
            const from = timeline.tracks.find(t => t.index === (video ? timeline.videoTarget : timeline.audioTarget))
            if (!from) continue
            const to = trackOfKind(video, kindNumber(from) + delta)
            if (to) {
                const was = timeline.targetedTracks.indexOf(from.index) >= 0
                timeline.setTarget(to.index)
                if (!was) timeline.setTargeted(video, false)
            }
        }
    }
    // Ctrl-drag on patches: on moves the kind's patch to the crossed track,
    // off unpatches the kind.
    function paintPatch(t, on, visited) {
        if (visited[t.index]) return
        visited[t.index] = true
        if (on) {
            timeline.setTarget(t.index)
            if (t.video) timeline.videoPatched = true
            else timeline.audioPatched = true
        } else if (t.index === (t.video ? timeline.videoTarget : timeline.audioTarget)) {
            if (t.video) timeline.videoPatched = false
            else timeline.audioPatched = false
        }
    }
    // Ctrl+Alt-drag: the gap state of the first kind spreads to each kind crossed.
    function paintGap(t, gap, visited) {
        const key = t.video ? "v" : "a"
        if (visited[key]) return
        visited[key] = true
        if (t.video) timeline.videoPatched = !gap
        else timeline.audioPatched = !gap
    }

    // The clip under the playhead on this track, for the keyframe buttons.
    function clipHere() { return timeline.clipAt(track.index, program.position) }
    function bandIndex(id) {
        const c = timeline.clip(id)
        return c.effects ? c.effects.findIndex(e => e.type === bandEffect) : -1
    }
    // The track automation the keyframe buttons work on: volume, or the
    // Panner's Balance.
    readonly property string autoKey: keyframeMode === "trackPan" ? "pan" : "volume"
    function goToKey(forward) {
        if (keyframeMode === "track" || keyframeMode === "trackPan") {
            const keys = timeline.trackAutomationKeys(track.index, autoKey)
            const now = program.position
            let best = -1
            for (const k of keys) {
                const f = Math.round(k.frame)
                if (forward ? f > now && (best < 0 || f < best) : f < now && f > best)
                    best = f
            }
            if (best >= 0)
                program.seek(best)
            return
        }
        const id = clipHere()
        const from = id ? program.position : -1
        // Off a clip, look along the track for the next or previous one.
        let target = id
        if (!id) {
            const frame = forward ? timeline.nextEdit(program.position) : timeline.previousEdit(program.position)
            target = timeline.clipAt(track.index, forward ? frame : Math.max(0, frame - 1))
        }
        if (!target)
            return
        const next = timeline.nextKey(target, id ? from : (forward ? -1 : 1e12), forward)
        if (next !== from && next >= 0)
            program.seek(next)
    }
    function toggleKey() {
        if (keyframeMode === "track" || keyframeMode === "trackPan") {
            const keys = timeline.trackAutomationKeys(track.index, autoKey)
            const here = keys.find(k => Math.abs(k.frame - program.position) < 0.5)
            if (here)
                timeline.removeTrackAutomationKey(track.index, autoKey, here.frame)
            else
                timeline.writeTrackAutomation(track.index, autoKey, autoKey === "pan" ? (track.pan || 0) : (track.volume || 0), program.position)
            return
        }
        const id = clipHere()
        const index = id ? bandIndex(id) : -1
        if (index < 0)
            return
        timeline.toggleKey(id, index, bandKey, program.position)
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        // The menu opens on press, as native context menus do.
        onPressed: (event) => { if (event.button === Qt.RightButton) trackMenu.popup() }
        // Double-click the header's empty space to expand or collapse it.
        onDoubleClicked: (event) => {
            if (event.button === Qt.LeftButton)
                timeline.setTrackHeight(header.track.index, header.track.height > 0 ? 0 : Math.round(header.baseHeight * 2.4))
        }
        // Alt+wheel: this track's height. Shift+wheel: every video or every
        // audio track's height, from this one's.
        onWheel: (wheel) => {
            const alt = (wheel.modifiers & Qt.AltModifier) !== 0, shift = (wheel.modifiers & Qt.ShiftModifier) !== 0
            if (!alt && !shift) {
                wheel.accepted = false
                return
            }
            // In proportion to the turn, so a high-resolution wheel isn't six times as fast.
            const turn = wheel.angleDelta.y || wheel.angleDelta.x || wheel.pixelDelta.y || wheel.pixelDelta.x
            const step = Math.pow(1.15, Math.max(-2, Math.min(2, turn / 120)))
            const h = Math.round(Math.max(22, Math.min(400, header.height * step)))
            if (shift && !alt)
                timeline.setTrackHeights(header.track.video ? 0 : 1, h)
            else
                timeline.setTrackHeight(header.track.index, h)
        }
    }
    // Drag the bottom edge to make the track taller or shorter.
    MouseArea {
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 5
        z: 5
        cursorShape: Qt.SizeVerCursor
        preventStealing: true
        hoverEnabled: true
        property real startY
        property real startHeight
        onPressed: (event) => {
            startY = mapToItem(null, event.x, event.y).y
            startHeight = header.height
            if (header.panel) {
                header.panel.resizingHeight = startHeight
                header.panel.resizingRow = header.row
            }
        }
        onPositionChanged: (event) => {
            if (pressed && header.panel)
                header.panel.resizingHeight = Math.max(22, Math.min(400, Math.round(startHeight + mapToItem(null, event.x, event.y).y - startY)))
        }
        onReleased: {
            if (!header.panel)
                return
            const height = header.panel.resizingHeight
            header.panel.resizingRow = -1
            timeline.setTrackHeight(header.track.index, Math.abs(height - header.baseHeight) < 3 ? 0 : height)
        }
        onCanceled: if (header.panel) header.panel.resizingRow = -1
        onDoubleClicked: timeline.setTrackHeight(header.track.index, 0)
    }
    // Freeze Track: the track plays its render; editing waits for Unfreeze.
    // In the corner, so it shows however small the track is.
    Rectangle {
        objectName: "frozenBadge"
        visible: header.track.frozen === true
        anchors.right: parent.right
        anchors.rightMargin: 3
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 2
        z: 5
        width: frozenText.implicitWidth + 8
        height: 13
        radius: 3
        color: Qt.rgba(0.2, 0.42, 0.75, 0.85)
        Text { id: frozenText; anchors.centerIn: parent; text: qsTr("Frozen"); color: "white"; font.pixelSize: Style.small - 2 }
    }
    PMenu {
        id: trackMenu
        PMenuItem { text: qsTr("Rename"); onTriggered: nameField.edit() }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Add Track"); onTriggered: timeline.addTrack(header.track.video) }
        PMenuItem { command: "sequence.addTracks" }
        PMenuItem { text: qsTr("Delete Track"); onTriggered: timeline.deleteTracks([header.track.index]) }
        PMenuItem { command: "sequence.deleteTracks" }
        PMenuItem { command: "sequence.deleteEmptyTracks" }
        PMenuItem { command: "sequence.addSubmix"; visible: header.track.video === false }
        PMenuSeparator {}
        // As Premiere's track menu: on every targeted track of this kind,
        // in one undo step.
        PMenuItem { objectName: "toggleTargetedOutput"; visible: header.track.video === true; height: visible ? implicitHeight : 0; text: qsTr("Toggle Track Output for All Targeted Video Tracks"); onTriggered: timeline.toggleTargetedFlag(true, "hidden") }
        PMenuItem { objectName: "toggleTargetedMute"; visible: header.track.video === false; height: visible ? implicitHeight : 0; text: qsTr("Toggle Mute for All Targeted Audio Tracks"); onTriggered: timeline.toggleTargetedFlag(false, "muted") }
        PMenuItem { objectName: "toggleTargetedSolo"; visible: header.track.video === false; height: visible ? implicitHeight : 0; text: qsTr("Toggle Solo for All Targeted Audio Tracks"); onTriggered: timeline.toggleTargetedFlag(false, "solo") }
        PMenuSeparator {}
        PMenuItem { text: header.track.locked ? qsTr("Unlock Track") : qsTr("Lock Track"); onTriggered: timeline.setTrackFlag(header.track.index, "locked", !header.track.locked) }
        PMenuItem {
            objectName: "freezeTrackItem"
            visible: header.track.video === false
            enabled: header.track.frozen === true || (!clipOps.busy && header.track.kind !== "5.1" && header.track.kind !== "adaptive" && header.track.empty === false)
            text: header.track.frozen === true ? qsTr("Unfreeze Track") : qsTr("Freeze Track")
            onTriggered: {
                if (header.track.frozen === true) {
                    clipOps.unfreezeTrack(header.track.index)
                    return
                }
                const base = typeof project !== "undefined" && project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/"))
                           : typeof prefs !== "undefined" ? prefs.cacheDirectory : ""
                clipOps.freezeTrackLater(header.track.index, base + "/Frozen Tracks")
            }
        }
        PMenuItem { text: qsTr("Sync Lock"); checkable: true; checked: header.track.syncLock !== false; onTriggered: timeline.setTrackFlag(header.track.index, "syncLock", checked) }
        PMenuItem { text: qsTr("Target for Edits"); onTriggered: timeline.setTarget(header.track.index) }
        PMenuSeparator {}
        PMenuItem { text: header.track.height > 0 ? qsTr("Collapse Track") : qsTr("Expand Track"); onTriggered: timeline.setTrackHeight(header.track.index, header.track.height > 0 ? 0 : Math.round(header.baseHeight * 2.4)) }
        PMenuItem { command: "sequence.expandTracks" }
        PMenuItem { command: "sequence.minimizeTracks" }
        PMenuSeparator {}
        PMenuItem { text: header.track.video ? qsTr("Customize Video Header…") : qsTr("Customize Audio Header…"); onTriggered: Ui.run(header.track.video ? "timeline.customizeVideoHeader" : "timeline.customizeAudioHeader") }
    }
    PMenu {
        id: keyframeMenu
        PMenuItem {
            text: header.track.video ? qsTr("Clip Keyframes (Opacity)") : qsTr("Clip Keyframes (Volume)")
            checkable: true
            checked: header.keyframeMode === ""
            onTriggered: timeline.setTrackKeyframes(header.track.index, "")
        }
        PMenuItem {
            visible: header.track.video === false
            text: qsTr("Track Keyframes (Volume)")
            checkable: true
            checked: header.keyframeMode === "track"
            onTriggered: timeline.setTrackKeyframes(header.track.index, "track")
        }
        PMenuItem {
            visible: header.track.video === false
            text: qsTr("Track Keyframes (Panner: Balance)")
            checkable: true
            checked: header.keyframeMode === "trackPan"
            onTriggered: timeline.setTrackKeyframes(header.track.index, "trackPan")
        }
        PMenuItem {
            text: qsTr("Hide Keyframes")
            checkable: true
            checked: header.keyframeMode === "none"
            onTriggered: timeline.setTrackKeyframes(header.track.index, "none")
        }
    }
    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }

    // Compact rounded cells on the controls' row: the source patch, the
    // lock between them, then the track target.
    readonly property color cellBlue: Style.light ? Qt.lighter(Style.accent, 1.05) : "#2f68d8"
    readonly property real cellHeight: Math.min(20, Math.max(16, height - 6))
    readonly property bool lockFirst: buttons.indexOf("lock") >= 0
    Row {
        id: cells
        x: 4
        y: Math.max(2, Math.round(Math.min(header.baseHeight, header.height) / 2 - 3 - header.cellHeight / 2))
        spacing: 3
        // Source patch: where Insert and Overwrite put the Source clip.
        // Click moves it here (or switches it off and on); Alt-click
        // leaves the kind out of the next edit; drag it to another track.
        Rectangle {
            id: patchCell
            objectName: "patch"
            width: 24
            height: header.cellHeight
            radius: 4
            color: header.isTarget && header.patched ? header.cellBlue : targetMouse.containsMouse ? Style.hover : "transparent"
            border.width: header.isTarget && !header.patched ? 1 : 0
            border.color: header.cellBlue
            Text {
                anchors.centerIn: parent
                visible: header.isTarget
                text: (header.track.video ? "V" : "A") + (header.track.name || "").slice(1)
                color: header.patched ? "white" : Style.textDim
                font.family: Style.font
                font.pixelSize: Style.body
            }
            MouseArea {
                id: targetMouse
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                property real pressY
                property int mode: 0        // 0 click/drag, 1 Ctrl toggle, 2 Ctrl+Alt gap
                property bool paint
                property var visited: ({})
                onPressed: (event) => {
                    pressY = mapToItem(header.parent, 0, event.y).y
                    visited = ({})
                    const ctrl = event.modifiers & Qt.ControlModifier
                    mode = ctrl && (event.modifiers & Qt.AltModifier) ? 2 : ctrl ? 1 : 0
                    if (mode === 1) {
                        // The first track decides: lit cells switch off as
                        // the drag crosses them, dark ones switch on.
                        paint = !(header.isTarget && header.patched)
                        header.paintPatch(header.track, paint, visited)
                    } else if (mode === 2) {
                        paint = header.patched
                        header.paintGap(header.track, paint, visited)
                    }
                }
                onPositionChanged: (event) => {
                    if (!pressed || mode === 0 || !header.panel)
                        return
                    const t = header.panel.tracks[header.panel.rowAt(mapToItem(header.parent, 0, event.y).y)]
                    if (!t)
                        return
                    if (mode === 1) header.paintPatch(t, paint, visited)
                    else header.paintGap(t, paint, visited)
                }
                onReleased: (event) => {
                    if (mode !== 0)
                        return
                    const y = mapToItem(header.parent, 0, event.y).y
                    if (Math.abs(y - pressY) > 6 && header.panel) {
                        const t = header.panel.tracks[header.panel.rowAt(y)]
                        if (t && t.video === header.track.video) {
                            if (event.modifiers & Qt.ShiftModifier)
                                header.shiftPatches(header.kindNumber(t) - header.kindNumber(header.track))
                            else
                                timeline.setTarget(t.index)   // dropped on another track of the kind: the patch moves there
                        }
                        return
                    }
                    if (event.modifiers & Qt.AltModifier) {
                        if (header.track.video) timeline.videoPatched = !timeline.videoPatched
                        else timeline.audioPatched = !timeline.audioPatched
                    } else if (header.isTarget) {
                        if (header.track.video) timeline.videoPatched = !timeline.videoPatched
                        else timeline.audioPatched = !timeline.audioPatched
                    } else {
                        timeline.setTarget(header.track.index)
                        if (header.track.video) timeline.videoPatched = true
                        else timeline.audioPatched = true
                    }
                }
            }
            PTip { visible: targetMouse.containsMouse; text: qsTr("Source patching: Insert and Overwrite land here. Click to switch off, Alt-click to leave a gap, drag to another track, Shift-drag to move video and audio together, Ctrl-drag to switch tracks on or off, Ctrl+Alt-drag to toggle the gap") }
        }
        Loader {
            y: (header.cellHeight - height) / 2
            active: header.lockFirst
            sourceComponent: lockButton
        }
        // Track target: Paste, Match Frame and Up/Down edits use it.
        Rectangle {
            id: targetCell
            width: 24
            height: header.cellHeight
            radius: 4
            objectName: "target"
            color: header.targeted ? header.cellBlue : targetCellMouse.containsMouse ? Style.hover : "transparent"
            Text {
                anchors.centerIn: parent
                text: header.track.name || ""
                color: header.targeted ? "white" : Style.text
                font.family: Style.font
                font.pixelSize: Style.body
            }
            // Clicking the lit target switches targeting off for the kind.
            // Click toggles this track's target; Ctrl-drag sweeps the
            // first track's new state across every track it crosses.
            MouseArea {
                id: targetCellMouse
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                property bool paint
                property bool sweeping
                property var visited: ({})
                onPressed: (event) => {
                    sweeping = (event.modifiers & Qt.ControlModifier) !== 0
                    paint = !header.targeted
                    visited = ({})
                    if (sweeping) {
                        visited[header.track.index] = true
                        timeline.setTrackTargeted(header.track.index, paint)
                    }
                }
                onPositionChanged: (event) => {
                    if (!pressed || !sweeping || !header.panel)
                        return
                    const t = header.panel.tracks[header.panel.rowAt(mapToItem(header.parent, 0, event.y).y)]
                    if (t && !visited[t.index]) {
                        visited[t.index] = true
                        timeline.setTrackTargeted(t.index, paint)
                    }
                }
                onClicked: {
                    if (!sweeping)
                        timeline.setTrackTargeted(header.track.index, paint)
                }
            }
            PTip { visible: targetCellMouse.containsMouse; text: qsTr("Track targeting: Paste, Match Frame and Up/Down edits use the lit tracks. Click to toggle, Ctrl-drag to switch several") }
        }
    }

    RowLayout {
        id: topRow
        // Controls keep to the top row when the track is taller.
        anchors { left: cells.right; right: parent.right; top: parent.top }
        height: Math.min(parent.height, header.baseHeight)
        anchors.leftMargin: 3
        anchors.rightMargin: 4
        spacing: 2

        Repeater {
            model: header.buttons
            delegate: Loader {
                required property string modelData
                Layout.preferredWidth: item ? item.implicitWidth : 0
                Layout.fillWidth: modelData === "name"
                Layout.preferredHeight: 24
                visible: item !== null
                sourceComponent: ({
                    syncLock: syncLockButton, lock: null, output: outputButton, mute: muteButton, solo: soloButton,
                    // The keyframe controls show on an expanded track, as in Premiere.
                    voiceOver: voiceOverButton, keyframes: header.expanded ? keyframesButton : null,
                    prevKey: header.expanded ? prevKeyButton : null, addKey: header.expanded ? addKeyButton : null,
                    nextKey: header.expanded ? nextKeyButton : null, name: nameLabel, volume: header.inline ? volumeKnob : null,
                    pan: header.inline ? panKnob : null, meter: header.inline ? meterBar : null
                })[modelData] || null
            }
        }
        // Track type badge, as Premiere's: Standard (stereo), Mono, 5.1 or
        // Adaptive, the clips the track takes.
        Rectangle {
            objectName: "trackTypeBadge"
            readonly property string kind: header.track.kind || ""
            readonly property string tag: kind === "mono" ? "M" : kind === "5.1" ? "5.1" : kind === "adaptive" ? "AD" : "ST"
            visible: header.track.video === false
            Layout.preferredWidth: badgeText.implicitWidth + 8
            Layout.preferredHeight: 14
            Layout.alignment: Qt.AlignVCenter
            radius: 3
            color: "transparent"
            border.color: kind === "5.1" ? Style.accent : Style.edge(0.3)
            Text {
                id: badgeText
                anchors.centerIn: parent
                text: parent.tag
                color: parent.kind === "5.1" ? Style.accent : Style.textDim
                font.family: Style.font
                font.pixelSize: Style.small - 1
                font.weight: Font.DemiBold
            }
            MouseArea { id: badgeMouse; anchors.fill: parent; hoverEnabled: true }
            PTip {
                visible: badgeMouse.containsMouse
                text: parent.kind === "mono" ? qsTr("Mono track") : parent.kind === "5.1" ? qsTr("5.1 track")
                      : parent.kind === "adaptive" ? qsTr("Adaptive track") : qsTr("Standard track (stereo and mono clips)")
            }
        }
        Item { Layout.fillWidth: header.buttons.indexOf("name") < 0; Layout.preferredHeight: 1 }
    }

    // Expanded: the editable name, and for audio the knobs and meter.
    ColumnLayout {
        visible: header.expanded
        anchors { left: cells.right; right: parent.right; top: topRow.bottom; leftMargin: 6; rightMargin: 6 }
        spacing: 4
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
        TextInput {
            id: nameField
            Layout.fillWidth: true
            text: header.track.label || ""
            color: activeFocus ? Style.strong : Style.text
            font.family: Style.font
            font.pixelSize: Style.body + 1
            selectByMouse: true
            readOnly: !activeFocus
            function edit() {
                if (!header.expanded)
                    timeline.setTrackHeight(header.track.index, Math.round(header.baseHeight * 2.4))
                forceActiveFocus()
                selectAll()
            }
            onAccepted: {
                timeline.setTrackFlag(header.track.index, "name", text)
                if (header.panel) header.panel.forceActiveFocus()
            }
            Keys.onEscapePressed: { text = Qt.binding(() => header.track.label || ""); if (header.panel) header.panel.forceActiveFocus() }
            onActiveFocusChanged: if (!activeFocus) text = Qt.binding(() => header.track.label || "")
            MouseArea { anchors.fill: parent; enabled: !nameField.activeFocus; onDoubleClicked: nameField.edit() }
        }
        // Enable for recording: the microphone buttons record onto the
        // armed track, and its meter follows the input.
        Rectangle {
            id: armButton
            objectName: "recordArm"
            visible: header.track.video === false
            readonly property bool armed: voiceOver.armedTrack === header.track.index
            Layout.preferredWidth: 26
            Layout.preferredHeight: 24
            radius: 5
            color: armed ? (armMouse.containsMouse ? "#f0705f" : "#e45a49") : armMouse.containsMouse ? Style.hover : Style.raised
            Text {
                anchors.centerIn: parent
                text: "R"
                color: armButton.armed ? "white" : Style.text
                font.family: Style.font
                font.pixelSize: Style.body
            }
            MouseArea {
                id: armMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: voiceOver.armedTrack = armButton.armed ? -1 : header.track.index
            }
            PTip { visible: armMouse.containsMouse; text: qsTr("Enable Track for Recording") }
        }
        }
        RowLayout {
            visible: header.track.video === false
            spacing: 8
            Loader { active: header.buttons.indexOf("volume") >= 0; sourceComponent: volumeKnob }
            Loader { active: header.buttons.indexOf("pan") >= 0; sourceComponent: panKnob }
            Loader { Layout.fillWidth: true; active: header.buttons.indexOf("meter") >= 0; sourceComponent: meterBar }
        }
    }

    // Mute and Solo as Premiere draws them: a small letter that fills with
    // its color when on (green Mute, yellow Solo).
    component TrackToggle: Item {
        id: chip
        property string letter
        property bool on: false
        property color onColor: Style.accent
        property string tip
        property int clickModifiers: 0
        signal clicked()
        implicitWidth: 22
        implicitHeight: 24
        Rectangle {
            anchors.centerIn: parent
            width: 18
            height: 17
            radius: 3
            // Off, just the letter; on, filled with its color.
            color: chip.on ? chip.onColor : chipMouse.containsMouse ? Style.hover : "transparent"
            border.width: 0
            Text {
                anchors.centerIn: parent
                text: chip.letter
                color: chip.on ? "#151515" : chipMouse.containsMouse ? Style.strong : Style.textDim
                font.pixelSize: 11
                font.bold: true
            }
        }
        MouseArea {
            id: chipMouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: (event) => { chip.clickModifiers = event.modifiers; chip.clicked() }
        }
        PTip { visible: chipMouse.containsMouse && chip.tip !== ""; text: chip.tip }
    }
    Component {
        id: syncLockButton
        IconButton {
            objectName: "syncLock"
            icon: "syncLock"
            iconSize: 15
            implicitWidth: 24
            tint: header.track.syncLock !== false ? Style.text : Style.textFaint
            opacity: header.track.syncLock !== false ? 1 : 0.6
            tip: qsTr("Toggle Sync Lock (Shift-click: every %1 track)").arg(header.track.video ? qsTr("video") : qsTr("audio"))
            onClicked: {
                if (clickModifiers & Qt.ShiftModifier)
                    timeline.setSyncLockAll(header.track.video, header.track.syncLock === false)
                else
                    timeline.setTrackFlag(header.track.index, "syncLock", header.track.syncLock === false)
            }
        }
    }
    Component {
        id: lockButton
        IconButton {
            icon: header.track.locked ? "lock" : "unlock"
            iconSize: 15
            implicitWidth: 24
            tint: header.track.locked ? Style.accent : Style.text
            tip: qsTr("Toggle Track Lock")
            onClicked: {
                if (clickModifiers & Qt.ShiftModifier)
                    timeline.setFlagAll(header.track.video, "locked", !header.track.locked)
                else
                    timeline.setTrackFlag(header.track.index, "locked", !header.track.locked)
            }
        }
    }
    Component {
        id: outputButton
        IconButton {
            icon: header.track.hidden ? "eyeOff" : "eye"
            iconSize: 17
            implicitWidth: 24
            tint: header.track.hidden ? Style.danger : Style.text
            tip: qsTr("Toggle Track Output (Shift-click: every video track)")
            onClicked: {
                if (clickModifiers & Qt.ShiftModifier)
                    timeline.setFlagAll(true, "hidden", !header.track.hidden)
                else
                    timeline.setTrackFlag(header.track.index, "hidden", !header.track.hidden)
            }
        }
    }
    Component {
        id: muteButton
        TrackToggle {
            objectName: "muteButton"
            letter: "M"
            on: header.track.muted === true
            onColor: "#3fbf6f"
            tip: qsTr("Mute Track (Shift-click: every audio track)")
            onClicked: {
                if (clickModifiers & Qt.ShiftModifier)
                    timeline.setFlagAll(false, "muted", !header.track.muted)
                else
                    timeline.setTrackFlag(header.track.index, "muted", !header.track.muted)
            }
        }
    }
    Component {
        id: soloButton
        TrackToggle {
            objectName: "soloButton"
            letter: "S"
            on: header.track.solo === true
            onColor: "#e9c63b"
            tip: qsTr("Solo Track (Shift-click: every audio track)")
            onClicked: {
                if (clickModifiers & Qt.ShiftModifier)
                    timeline.setFlagAll(false, "solo", !header.track.solo)
                else
                    timeline.setTrackFlag(header.track.index, "solo", !header.track.solo)
            }
        }
    }
    // Voice-over: record from the microphone onto this track while the
    // sequence plays from the playhead; click again (or stop) to finish.
    Component {
        id: voiceOverButton
        IconButton {
            objectName: "voiceOverButton"
            readonly property var recorder: Ui.voiceOverRecorder
            readonly property int target: voiceOver.armedTrack >= 0 ? voiceOver.armedTrack : header.track.index
            readonly property bool live: voiceOver.recording && voiceOver.track === header.track.index
            readonly property bool counting: !!recorder && recorder.waiting && recorder.pendingTrack === header.track.index
            // Recording (or counting down to it), the microphone turns into
            // a red Stop square, as Premiere's does.
            icon: live || counting ? "stop" : "mic"
            iconSize: live || counting ? 13 : 15
            implicitWidth: 22
            tint: live || counting ? Style.danger : Style.text
            tip: live ? qsTr("Stop Voice-over Recording")
                 : counting ? qsTr("Cancel Voice-over Recording")
                 : qsTr("Voice-over Record (right-click for Voice-Over Record Settings)")
            onClicked: if (recorder) recorder.toggle(target)
            onRightClicked: if (Ui.voiceOverSettings) Ui.voiceOverSettings.open()
        }
    }
    Component {
        id: keyframesButton
        IconButton {
            icon: "keyframe"
            iconSize: 15
            implicitWidth: 22
            checked: header.keyframeMode !== "none"
            tip: qsTr("Show Keyframes: clip, track or none")
            onClicked: keyframeMenu.popup()
        }
    }
    Component {
        id: prevKeyButton
        IconButton { icon: "chevronLeft"; iconSize: 13; implicitWidth: 18; tip: qsTr("Go to Previous Keyframe"); onClicked: header.goToKey(false) }
    }
    Component {
        id: addKeyButton
        IconButton { icon: "keyframeOutline"; iconSize: 12; implicitWidth: 18; tip: qsTr("Add-Remove Keyframe"); onClicked: header.toggleKey() }
    }
    Component {
        id: nextKeyButton
        IconButton { icon: "chevronRight"; iconSize: 13; implicitWidth: 18; tip: qsTr("Go to Next Keyframe"); onClicked: header.goToKey(true) }
    }
    Component {
        id: nameLabel
        Item {
            implicitWidth: 30
            implicitHeight: 20
            Text {
                anchors.fill: parent
                horizontalAlignment: Text.AlignRight
                verticalAlignment: Text.AlignVCenter
                // A collapsed track shows no name, as in Premiere: its
                // target cell already says V1 or A2. Expanded, the editable
                // name below shows it.
                text: ""
                visible: false
                color: Style.textDim
                font.pixelSize: Style.small
                elide: Text.ElideRight
            }
            MouseArea { anchors.fill: parent; onDoubleClicked: nameField.edit() }
        }
    }
    Component {
        id: volumeKnob
        HeaderKnob {
            label: qsTr("Volume")
            from: -96
            to: 15
            neutral: 0
            value: header.track.volume || 0
            text: (value <= -96 ? "-∞" : Number(value).toFixed(1)) + " dB"
            onEdited: (v) => timeline.setTrackFlag(header.track.index, "volume", v)
        }
    }
    Component {
        id: panKnob
        HeaderKnob {
            label: qsTr("Pan")
            from: -100
            to: 100
            neutral: 0
            value: header.track.pan || 0
            text: value === 0 ? qsTr("C") : (value < 0 ? "L" : "R") + Math.abs(Math.round(value))
            onEdited: (v) => timeline.setTrackFlag(header.track.index, "pan", Math.round(v))
        }
    }
    Component {
        id: meterBar
        Item {
            implicitWidth: 34
            implicitHeight: 8
            readonly property real level: voiceOver.armedTrack === header.track.index ? voiceOver.level : program.trackLevels[header.track.index] || 0
            readonly property real fraction: level <= 0 ? 0 : Math.max(0, Math.min(1, 1 + 20 * Math.log10(level) / prefs.audioMeterRange))
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 6; color: Style.gray(0.078); border.color: Style.edge(0.165) }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                x: 1
                width: Math.max(0, (parent.width - 2) * parent.fraction)
                height: 4
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: "#2fae4f" }
                    GradientStop { position: 0.8; color: "#d8c23a" }
                    GradientStop { position: 1; color: "#d23c2c" }
                }
            }
        }
    }
}
