import QtQuick
import QtQuick.Layouts

// Transition Settings: double-click a transition on the timeline (or pick
// Transition Settings... from its menu). The type, the duration, where it
// sits on the cut, and a preview of the frame partway through.
PDialog {
    id: dialog
    title: qsTr("Transition Settings")
    width: 440
    property int clipId: 0
    property bool head: true
    property var clip: ({})
    readonly property bool video: clip.isVideo !== false
    readonly property bool paired: head ? clip.hasPrev === true : clip.hasNext === true
    readonly property var types: video ? Ui.videoTransitions : Ui.audioTransitions
    readonly property string type: head ? (clip.transInType || "") : (clip.transOutType || "")
    readonly property real frames: head ? (clip.transIn || 0) : (clip.transOut || 0)
    readonly property var values: (head ? clip.transInSettings : clip.transOutSettings) || ({})

    function openFor(id, atHead) {
        clipId = id
        head = atHead
        clip = timeline.clip(id)
        typeBox.currentIndex = Math.max(0, types.indexOf(type))
        durationField.text = timeline.timecode(frames)
        alignBox.currentIndex = Math.min(2, Number(values.alignment || 0))
        defaultBox.checked = type === (video ? prefs.transitionVideoDefault : prefs.transitionAudioDefault)
        previewAt.value = 0.5
        open()
    }
    function apply() {
        const nextType = types[typeBox.currentIndex] || type
        const nextFrames = Math.max(1, timeline.parseTimecode(durationField.text, frames))
        if (nextType !== type || nextFrames !== frames)
            timeline.setClipTransition(clipId, head, nextFrames, nextType)
        if (paired && alignBox.currentIndex !== Number(values.alignment || 0))
            timeline.setClipTransitionSetting(clipId, head, "alignment", alignBox.currentIndex)
        if (defaultBox.checked)
            prefs.set(video ? "transitionVideoDefault" : "transitionAudioDefault", nextType)
        close()
    }

    ColumnLayout {
        width: parent.width
        spacing: 12

        // The frame partway through, from the clips' own pictures.
        Rectangle {
            visible: dialog.video
            Layout.fillWidth: true
            Layout.preferredHeight: width * 9 / 16
            radius: 4
            color: "#0d0d0d"
            border.color: Style.line
            Image {
                anchors.fill: parent
                anchors.margins: 1
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                cache: false
                source: dialog.visible && dialog.video && dialog.clipId > 0 ? timeline.transitionPreview(dialog.clipId, dialog.head, previewAt.value, true) : ""
            }
        }
        RowLayout {
            visible: dialog.video
            Layout.fillWidth: true
            spacing: 8
            Text { text: "A"; color: Style.textDim; font.pixelSize: Style.small }
            PSlider { id: previewAt; objectName: "transitionPreviewAt"; Layout.fillWidth: true; from: 0; to: 1; value: 0.5 }
            Text { text: "B"; color: Style.textDim; font.pixelSize: Style.small }
        }

        GridLayout {
            Layout.fillWidth: true
            columns: 2
            rowSpacing: 10
            columnSpacing: 12
            Text { text: qsTr("Transition"); color: Style.text; font.pixelSize: Style.body }
            PComboBox {
                id: typeBox
                objectName: "transitionType"
                Layout.fillWidth: true
                model: dialog.types.map(t => Ui.transitionName(t))
            }
            Text { text: qsTr("Duration"); color: Style.text; font.pixelSize: Style.body }
            PTextField {
                id: durationField
                objectName: "transitionDuration"
                Layout.preferredWidth: 140
                onAccepted: dialog.apply()
            }
            Text { visible: dialog.paired; text: qsTr("Alignment"); color: Style.text; font.pixelSize: Style.body }
            PComboBox {
                id: alignBox
                objectName: "transitionAlignment"
                visible: dialog.paired
                Layout.fillWidth: true
                model: [qsTr("Center at Cut"), qsTr("Start at Cut"), qsTr("End at Cut")]
            }
            Item { width: 1; height: 1 }
            PCheckBox { id: defaultBox; objectName: "transitionDefault"; text: qsTr("Set as Default Transition") }
        }
    }
    footerLeft: [
        PButton {
            text: qsTr("Effect Controls")
            compact: true
            onClicked: { dialog.close(); Ui.selectedTransition = { clipId: dialog.clipId, head: dialog.head }; Ui.effectControlsRequested() }
        }
    ]
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { objectName: "transitionOk"; text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
