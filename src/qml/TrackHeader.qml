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
    property int baseHeight: 44
    property Item panel: null
    property int row: -1
    readonly property bool isTarget: track.index === (track.video ? timeline.videoTarget : timeline.audioTarget)
    // The target cell lights only while its kind is targeted (Ctrl+0/9).
    readonly property bool targeted: isTarget && (track.video ? timeline.videoTargeted : timeline.audioTargeted)
    readonly property bool patched: track.video ? timeline.videoPatched : timeline.audioPatched
    readonly property var buttons: (track.video ? prefs.timelineVideoHeader : prefs.timelineAudioHeader) || []
    readonly property bool expanded: height >= baseHeight * 1.6
    readonly property string keyframeMode: track.keyframes || ""
    readonly property string bandKey: track.video ? "opacity" : "level"
    readonly property string bandEffect: track.video ? "opacity" : "volume"

    color: Style.panelAlt
    Behavior on height { enabled: prefs.timelineAnimateHeights && !(header.panel && header.panel.resizingRow === header.row); NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }

    // The clip under the playhead on this track, for the keyframe buttons.
    function clipHere() { return timeline.clipAt(track.index, program.position) }
    function bandIndex(id) {
        const c = timeline.clip(id)
        return c.effects ? c.effects.findIndex(e => e.type === bandEffect) : -1
    }
    function goToKey(forward) {
        if (keyframeMode === "track") {
            const keys = timeline.trackAutomationKeys(track.index, "volume")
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
        if (keyframeMode === "track") {
            const keys = timeline.trackAutomationKeys(track.index, "volume")
            const here = keys.find(k => Math.abs(k.frame - program.position) < 0.5)
            if (here)
                timeline.removeTrackAutomationKey(track.index, "volume", here.frame)
            else
                timeline.writeTrackAutomation(track.index, "volume", track.volume || 0, program.position)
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
        onClicked: (event) => { if (event.button === Qt.RightButton) trackMenu.popup() }
        // Double-click the header's empty space to expand or collapse it.
        onDoubleClicked: (event) => {
            if (event.button === Qt.LeftButton)
                timeline.setTrackHeight(header.track.index, header.track.height > 0 ? 0 : Math.round(header.baseHeight * 2.4))
        }
        // Alt+wheel: this track's height.
        onWheel: (wheel) => {
            if (!(wheel.modifiers & Qt.AltModifier)) {
                wheel.accepted = false
                return
            }
            const step = (wheel.angleDelta.y || wheel.angleDelta.x) > 0 ? 1.15 : 1 / 1.15
            timeline.setTrackHeight(header.track.index, Math.round(Math.max(22, Math.min(400, header.height * step))))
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
        PMenuItem { text: header.track.locked ? qsTr("Unlock Track") : qsTr("Lock Track"); onTriggered: timeline.setTrackFlag(header.track.index, "locked", !header.track.locked) }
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
            text: qsTr("Hide Keyframes")
            checkable: true
            checked: header.keyframeMode === "none"
            onTriggered: timeline.setTrackKeyframes(header.track.index, "none")
        }
    }
    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }

    RowLayout {
        id: topRow
        // Controls keep to the top row when the track is taller.
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: Math.min(parent.height, header.baseHeight)
        anchors.leftMargin: 3
        anchors.rightMargin: 4
        spacing: 1

        // Source patch: where Insert and Overwrite put the Source clip.
        // Click moves it here (or switches it off and on); Alt-click
        // leaves the kind out of the next edit; drag it to another track.
        Rectangle {
            id: patchCell
            objectName: "patch"
            Layout.preferredWidth: 22
            Layout.preferredHeight: 20
            radius: 2
            color: header.isTarget && header.patched ? "#1d5a99" : "transparent"
            border.width: header.isTarget && !header.patched ? 1 : 0
            border.color: "#1d5a99"
            Text {
                anchors.centerIn: parent
                visible: header.isTarget
                text: (header.track.video ? "V" : "A") + (header.track.name || "").slice(1)
                color: header.patched ? "white" : Style.textDim
                font.pixelSize: Style.small
            }
            MouseArea {
                id: targetMouse
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                property real pressY
                onPressed: (event) => pressY = mapToItem(header.parent, 0, event.y).y
                onReleased: (event) => {
                    const y = mapToItem(header.parent, 0, event.y).y
                    if (Math.abs(y - pressY) > 6 && header.panel) {
                        // Dropped on another track of the kind: the patch moves there.
                        const t = header.panel.tracks[header.panel.rowAt(y)]
                        if (t && t.video === header.track.video)
                            timeline.setTarget(t.index)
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
            PTip { visible: targetMouse.containsMouse; text: qsTr("Source patching: Insert and Overwrite land here. Click to switch off, Alt-click to leave a gap, drag to another track") }
        }
        // Track target: Paste, Match Frame and Up/Down edits use it.
        Rectangle {
            Layout.preferredWidth: 26
            Layout.preferredHeight: 20
            radius: 2
            objectName: "target"
            color: header.targeted ? "#1d5a99" : "transparent"
            border.width: header.targeted ? 0 : 1
            border.color: "#3c3c3c"
            Text { anchors.centerIn: parent; text: header.track.name || ""; color: header.targeted ? "white" : Style.textDim; font.pixelSize: Style.small }
            // Clicking the lit target switches targeting off for the kind.
            MouseArea { anchors.fill: parent; onClicked: header.targeted ? timeline.setTargeted(header.track.video, false) : timeline.setTarget(header.track.index) }
        }
        Repeater {
            model: header.buttons
            delegate: Loader {
                required property string modelData
                Layout.preferredWidth: item ? item.implicitWidth : 0
                Layout.fillWidth: modelData === "name"
                Layout.preferredHeight: 20
                visible: item !== null
                sourceComponent: ({
                    syncLock: syncLockButton, lock: lockButton, output: outputButton, mute: muteButton, solo: soloButton,
                    voiceOver: voiceOverButton, keyframes: keyframesButton, prevKey: prevKeyButton, addKey: addKeyButton,
                    nextKey: nextKeyButton, name: nameLabel, volume: header.expanded ? null : volumeKnob,
                    pan: header.expanded ? null : panKnob, meter: header.expanded ? null : meterBar
                })[modelData] || null
            }
        }
        Item { Layout.fillWidth: header.buttons.indexOf("name") < 0; Layout.preferredHeight: 1 }
    }

    // Expanded: the editable name, and for audio the knobs and meter.
    ColumnLayout {
        visible: header.expanded
        anchors { left: parent.left; right: parent.right; top: topRow.bottom; leftMargin: 8; rightMargin: 6 }
        spacing: 4
        TextInput {
            id: nameField
            Layout.fillWidth: true
            text: header.track.label || ""
            color: activeFocus ? "white" : Style.textDim
            font.pixelSize: Style.small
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
        RowLayout {
            visible: header.track.video === false
            spacing: 8
            Loader { active: header.buttons.indexOf("volume") >= 0; sourceComponent: volumeKnob }
            Loader { active: header.buttons.indexOf("pan") >= 0; sourceComponent: panKnob }
            Loader { Layout.fillWidth: true; active: header.buttons.indexOf("meter") >= 0; sourceComponent: meterBar }
        }
    }

    Component {
        id: syncLockButton
        IconButton {
            objectName: "syncLock"
            icon: "syncLock"
            iconSize: 12
            width: 22
            checked: header.track.syncLock !== false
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
            iconSize: 12
            width: 22
            tint: header.track.locked ? Style.accent : Style.textDim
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
            iconSize: 13
            width: 22
            tint: header.track.hidden ? Style.danger : Style.textDim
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
        IconButton {
            text: "M"
            width: 20
            checked: header.track.muted === true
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
        IconButton {
            text: "S"
            width: 20
            checked: header.track.solo === true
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
            readonly property bool live: voiceOver.recording && voiceOver.track === header.track.index
            icon: "mic"
            iconSize: 12
            width: 20
            checked: live
            tint: live ? Style.danger : Style.textDim
            tip: live ? qsTr("Stop Voice-over Recording") : qsTr("Voice-over Record")
            onClicked: {
                if (voiceOver.recording) {
                    voiceOver.stop()
                    program.pause()
                } else if (voiceOver.start(header.track.index, program.position, project.recordingsFolder())) {
                    program.play()
                }
            }
        }
    }
    Component {
        id: keyframesButton
        IconButton {
            icon: "keyframe"
            iconSize: 12
            width: 20
            checked: header.keyframeMode !== "none"
            tip: qsTr("Show Keyframes: clip, track or none")
            onClicked: keyframeMenu.popup()
        }
    }
    Component {
        id: prevKeyButton
        IconButton { icon: "chevronLeft"; iconSize: 11; width: 16; tip: qsTr("Go to Previous Keyframe"); onClicked: header.goToKey(false) }
    }
    Component {
        id: addKeyButton
        IconButton { icon: "dot"; iconSize: 11; width: 16; tip: qsTr("Add-Remove Keyframe"); onClicked: header.toggleKey() }
    }
    Component {
        id: nextKeyButton
        IconButton { icon: "chevronRight"; iconSize: 11; width: 16; tip: qsTr("Go to Next Keyframe"); onClicked: header.goToKey(true) }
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
                text: header.expanded ? "" : (header.track.label || "")
                color: Style.textFaint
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
            readonly property real level: program.trackLevels[header.track.index] || 0
            readonly property real fraction: level <= 0 ? 0 : Math.max(0, Math.min(1, 1 + 20 * Math.log10(level) / prefs.audioMeterRange))
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 6; color: "#141414"; border.color: "#2a2a2a" }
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
