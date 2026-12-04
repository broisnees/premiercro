import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Motion panel gathers the rigging and animation tools that After
// Effects spreads over its Timeline switches and Tools panel: the Motion
// Blur switch, the Parent pick, null objects, Motion Sketch, the Anchor
// Point tool and staggering keys across clips. Everything acts on the
// timeline selection and is one undo step.
Item {
    id: panel
    // Only while shown: hidden, every click in the timeline would re-read the
    // parent choices and rebuild the menus here.
    readonly property var ids: visible ? timeline.selection.filter(id => timeline.clipIsVideo(id)) : []
    readonly property int clipId: ids.length ? ids[0] : 0
    // Re-read on every edit so undo and redo show up here, but only while
    // shown: hidden, this read the whole clip on every slider tick elsewhere.
    readonly property bool live: visible && clipId > 0
    readonly property var clipData: (timeline.historyIndex, live ? timeline.clip(clipId) : noClip)
    readonly property var noClip: ({})
    readonly property var choices: (timeline.historyIndex, live ? motionTools.parentChoices(clipId) : [])
    readonly property int parentId: (timeline.historyIndex, live ? motionTools.parentOf(clipId) : 0)
    property real staggerFrames: 2
    // The tracker follows footage (the first selected video file clip) and
    // moves the other selected clip with it.
    readonly property int trackSource: (timeline.historyIndex, visible && ids.find(id => timeline.clip(id).kind === "media") || 0)
    readonly property int trackTarget: ids.find(id => id !== trackSource) || 0
    Connections { target: motionTools; function onTracked(message) { Ui.toast(message) } }

    // Leaving the panel hidden must not leave the monitor in a tool mode.
    onVisibleChanged: if (!visible) motionTools.monitorMode = ""

    component Heading: Text {
        Layout.topMargin: 8
        color: Style.text
        font.pixelSize: Style.body
        font.weight: Font.DemiBold
    }
    component Hint: Text {
        Layout.fillWidth: true
        color: Style.textDim
        font.pixelSize: Style.small
        wrapMode: Text.WordWrap
    }

    Flickable {
        WheelScroller {}
        anchors.fill: parent
        anchors.margins: 8
        clip: true
        contentHeight: column.implicitHeight
        boundsBehavior: Flickable.StopAtBounds

        ColumnLayout {
            id: column
            width: parent.width
            spacing: 6

            Text {
                objectName: "motionClipName"
                Layout.fillWidth: true
                text: panel.clipId > 0 ? (panel.ids.length > 1 ? qsTr("%1 and %n more", "", panel.ids.length - 1).arg(panel.clipData.name || "")
                                                               : (panel.clipData.name || ""))
                                       : qsTr("Select a video clip in the timeline.")
                color: panel.clipId > 0 ? Style.strong : Style.textDim
                font.pixelSize: Style.body
                elide: Text.ElideRight
            }

            Heading { text: qsTr("Motion Blur") }
            PCheckBox {
                objectName: "motionPanelBlur"
                enabled: panel.clipId > 0
                text: qsTr("Motion Blur")
                checked: (timeline.historyIndex, panel.clipId > 0 && motionTools.motionBlur(panel.clipId))
                onToggled: motionTools.setMotionBlur(panel.ids, checked)
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Hint {
                    text: qsTr("Shutter %1°, phase %2°, %3 to %4 samples")
                        .arg(timeline.sequenceSettings.shutterAngle).arg(timeline.sequenceSettings.shutterPhase)
                        .arg(timeline.sequenceSettings.blurSamples).arg(timeline.sequenceSettings.blurSampleLimit)
                }
                PButton {
                    compact: true
                    text: qsTr("Sequence Settings")
                    onClicked: Ui.run("sequence.settings")
                }
            }

            Heading { text: qsTr("Parent") }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                PComboBox {
                    id: parentBox
                    objectName: "motionPanelParent"
                    Layout.fillWidth: true
                    enabled: panel.clipId > 0
                    boxed: true
                    model: [qsTr("None")].concat(panel.choices.map(c => c.name))
                    currentIndex: Math.max(0, panel.choices.findIndex(c => c.id === panel.parentId) + 1)
                    onActivated: (index) => {
                        const parent = index > 0 ? panel.choices[index - 1].id : 0
                        if (!motionTools.setParent(panel.ids, parent, program.position))
                            Ui.toast(qsTr("A clip can't be parented to its own child."))
                    }
                }
                PButton {
                    objectName: "motionPanelNull"
                    compact: true
                    text: qsTr("New Null Object")
                    onClicked: {
                        const id = motionTools.addNull(program.position)
                        if (id > 0)
                            timeline.selectIds([id])
                    }
                }
            }
            Hint { text: qsTr("A child follows its parent's position, rotation and scale from where they stood when linked.") }

            Heading { text: qsTr("Motion Sketch") }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                PButton {
                    objectName: "motionPanelSketch"
                    compact: true
                    enabled: panel.clipId > 0
                    primary: motionTools.monitorMode === "sketch"
                    text: motionTools.monitorMode === "sketch" ? qsTr("Stop Capture") : qsTr("Start Capture")
                    onClicked: motionTools.monitorMode = motionTools.monitorMode === "sketch" ? "" : "sketch"
                }
                Text { text: qsTr("Smoothing"); color: Style.textDim; font.pixelSize: Style.small }
                HotNumber {
                    objectName: "motionPanelSmoothing"
                    value: motionTools.sketchSmoothing
                    from: 0
                    to: 50
                    step: 0.5
                    decimals: 1
                    suffix: " px"
                    onEdited: (v) => motionTools.sketchSmoothing = v
                }
                Item { Layout.fillWidth: true }
            }
            Hint { text: qsTr("Drag in the Program Monitor. Time runs from the playhead while the button is held and the path becomes Position keys.") }

            Heading { text: qsTr("Anchor Point") }
            PButton {
                objectName: "motionPanelAnchor"
                compact: true
                enabled: panel.clipId > 0
                primary: motionTools.monitorMode === "anchor"
                text: qsTr("Anchor Point Tool")
                onClicked: motionTools.monitorMode = motionTools.monitorMode === "anchor" ? "" : "anchor"
            }
            Hint { text: qsTr("Drag in the Program Monitor to move the anchor point without moving the picture.") }

            Heading { text: qsTr("Sequence Layers") }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text { text: qsTr("Offset"); color: Style.textDim; font.pixelSize: Style.small }
                HotNumber {
                    objectName: "motionPanelStaggerFrames"
                    value: panel.staggerFrames
                    from: -600
                    to: 600
                    step: 1
                    decimals: 0
                    suffix: qsTr(" frames")
                    onEdited: (v) => panel.staggerFrames = v
                }
                PButton {
                    objectName: "motionPanelStagger"
                    compact: true
                    enabled: panel.ids.length > 1
                    text: qsTr("Stagger Keys")
                    onClicked: motionTools.staggerKeys(panel.ids, panel.staggerFrames)
                }
                Item { Layout.fillWidth: true }
            }
            Hint { text: qsTr("Shifts the keyframes of each selected clip, in the order they start, by one more offset than the clip before.") }

            Heading { text: qsTr("Tracking") }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                PButton {
                    objectName: "motionPanelTrackPoint"
                    compact: true
                    enabled: !motionTools.tracking && panel.trackSource > 0 && panel.trackTarget > 0
                    primary: motionTools.monitorMode === "track"
                    text: qsTr("Track Point")
                    onClicked: motionTools.monitorMode = motionTools.monitorMode === "track" ? "" : "track"
                }
                PButton {
                    objectName: "motionPanelFaceBlur"
                    compact: true
                    enabled: !motionTools.tracking && panel.trackSource > 0
                    text: qsTr("Blur Face")
                    onClicked: if (!motionTools.faceBlur(panel.trackSource)) Ui.toast(qsTr("Auto face blur needs a video file clip."))
                }
                Item { Layout.fillWidth: true }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: motionTools.tracking
                spacing: 8
                Rectangle {
                    Layout.fillWidth: true
                    height: 4
                    radius: 2
                    color: Style.gray(0.3)
                    Rectangle { width: parent.width * motionTools.trackProgress; height: parent.height; radius: 2; color: Style.accent }
                }
                PButton { compact: true; text: qsTr("Stop"); onClicked: motionTools.cancelTrack() }
            }
            Hint {
                text: qsTr("Track Point: select the footage and the clip to attach, then click the point to follow in the Program Monitor. Blur Face follows the main face in the selected footage.")
            }
        }
    }
}
