import QtQuick
import QtQuick.Layouts

Rectangle {
    id: header
    property var track: ({})
    property int baseHeight: 44
    property Item panel: null
    property int row: -1
    readonly property bool isTarget: track.index === (track.video ? timeline.videoTarget : timeline.audioTarget)

    color: Style.panelAlt
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onClicked: (event) => { if (event.button === Qt.RightButton) trackMenu.popup() }
        // Double-click the header's empty space to expand or collapse it.
        onDoubleClicked: (event) => {
            if (event.button === Qt.LeftButton)
                timeline.setTrackHeight(header.track.index, header.track.height > 0 ? 0 : Math.round(header.baseHeight * 2.4))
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
        PMenuItem { text: qsTr("Rename"); onTriggered: Ui.run("internal.renameTrack:" + header.track.index) }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Add Track"); onTriggered: timeline.addTrack(header.track.video) }
        PMenuItem { text: qsTr("Delete Track"); onTriggered: timeline.removeTrack(header.track.index) }
        PMenuSeparator {}
        PMenuItem { text: header.track.locked ? qsTr("Unlock Track") : qsTr("Lock Track"); onTriggered: timeline.setTrackFlag(header.track.index, "locked", !header.track.locked) }
        PMenuItem { text: qsTr("Target for Edits"); onTriggered: timeline.setTarget(header.track.index) }
        PMenuSeparator {}
        PMenuItem { text: header.track.height > 0 ? qsTr("Collapse Track") : qsTr("Expand Track"); onTriggered: timeline.setTrackHeight(header.track.index, header.track.height > 0 ? 0 : Math.round(header.baseHeight * 2.4)) }
        PMenuItem { command: "sequence.expandTracks" }
        PMenuItem { command: "sequence.minimizeTracks" }
    }
    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }

    RowLayout {
        // Controls keep to the top row when the track is taller.
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: Math.min(parent.height, header.baseHeight)
        anchors.leftMargin: 4
        anchors.rightMargin: 4
        spacing: 1

        IconButton {
            icon: header.track.locked ? "lock" : "unlock"
            iconSize: 12
            width: 22
            tint: header.track.locked ? Style.accent : Style.textDim
            tip: qsTr("Toggle Track Lock")
            onClicked: timeline.setTrackFlag(header.track.index, "locked", !header.track.locked)
        }
        // Source patching / targeting: blue when edits land here.
        Rectangle {
            Layout.preferredWidth: 24
            Layout.preferredHeight: 20
            radius: 2
            color: header.isTarget ? "#1d5a99" : "transparent"
            border.width: 0
            Text {
                anchors.centerIn: parent
                visible: header.isTarget
                text: header.track.name || ""
                color: "white"
                font.pixelSize: Style.small
            }
            MouseArea { id: targetMouse; anchors.fill: parent; hoverEnabled: true; onClicked: timeline.setTarget(header.track.index) }
            PTip { visible: targetMouse.containsMouse; text: qsTr("Source patching: insert, overwrite and transitions land here") }
        }
        Rectangle {
            Layout.preferredWidth: 26
            Layout.preferredHeight: 20
            radius: 2
            color: header.isTarget ? "#1d5a99" : "transparent"
            border.width: header.isTarget ? 0 : 1
            border.color: "#3c3c3c"
            Text { anchors.centerIn: parent; text: header.track.name || ""; color: header.isTarget ? "white" : Style.textDim; font.pixelSize: Style.small }
        }
        IconButton {
            icon: "syncLock"
            iconSize: 12
            width: 22
            tint: Style.textDim
            tip: qsTr("Sync lock: insert and ripple edits keep this track in sync")
        }
        IconButton {
            visible: header.track.video === true
            icon: header.track.hidden ? "eyeOff" : "eye"
            iconSize: 13
            width: 22
            tint: header.track.hidden ? Style.danger : Style.textDim
            tip: qsTr("Toggle Track Output")
            onClicked: timeline.setTrackFlag(header.track.index, "hidden", !header.track.hidden)
        }
        IconButton {
            visible: header.track.video === false
            text: "M"
            width: 20
            checked: header.track.muted === true
            tip: qsTr("Mute Track")
            onClicked: timeline.setTrackFlag(header.track.index, "muted", !header.track.muted)
        }
        IconButton {
            visible: header.track.video === false
            text: "S"
            width: 20
            checked: header.track.solo === true
            tip: qsTr("Solo Track")
            onClicked: timeline.setTrackFlag(header.track.index, "solo", !header.track.solo)
        }
        // Voice-over: record from the microphone onto this track while the
        // sequence plays from the playhead; click again (or stop) to finish.
        IconButton {
            visible: header.track.video === false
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
        Text {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignRight
            visible: header.height > 50
            text: header.track.label || ""
            color: Style.textFaint
            font.pixelSize: Style.small
            elide: Text.ElideRight
        }
    }
}
