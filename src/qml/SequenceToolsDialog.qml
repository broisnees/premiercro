import QtQuick
import QtQuick.Layouts

// Sequence > Simplify Sequence and Sequence > Auto Reframe Sequence: both
// make a new sequence from the open one and leave the original alone.
PDialog {
    id: dialog
    property string kind: "simplify" // or "reframe"
    title: kind === "simplify" ? qsTr("Simplify Sequence") : qsTr("Auto Reframe Sequence")
    width: 440
    readonly property var aspects: [[qsTr("Vertical 9:16"), 9, 16], [qsTr("Square 1:1"), 1, 1], [qsTr("Vertical 4:5"), 4, 5],
                                    [qsTr("Horizontal 16:9"), 16, 9], [qsTr("Custom"), 0, 0]]
    function openSimplify() {
        kind = "simplify"
        nameField.text = timeline.activeName + "_Simplified"
        open()
    }
    function openReframe() {
        kind = "reframe"
        nameField.text = timeline.activeName + qsTr(" - Auto Reframed")
        aspectBox.currentIndex = 0
        open()
    }
    // The new frame: the short side kept, the other from the aspect.
    function frameSize() {
        const a = aspects[aspectBox.currentIndex]
        if (a[1] === 0)
            return [Math.max(16, parseInt(widthField.text) || 0), Math.max(16, parseInt(heightField.text) || 0)]
        const side = Math.min(timeline.frameWidth, timeline.frameHeight)
        const even = v => Math.round(v / 2) * 2
        return a[1] <= a[2] ? [even(side), even(side * a[2] / a[1])] : [even(side * a[1] / a[2]), even(side)]
    }
    function apply() {
        let id = 0
        if (kind === "simplify") {
            id = clipOps.simplifySequence(disabledBox.checked, gapsBox.checked, tracksBox.checked, mutedBox.checked)
            if (id > 0 && nameField.text.trim() !== "")
                timeline.renameSequence(id, nameField.text.trim())
        } else {
            const size = frameSize()
            id = clipOps.autoReframe(size[0], size[1], nameField.text, motionBox.currentIndex)
        }
        if (id > 0)
            mediaPool.moveToBin(["sequence://" + id], Ui.projectBin)
        close()
    }
    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 10
        Text { text: qsTr("Sequence Name:"); color: Style.text; font.pixelSize: Style.body }
        PTextField { id: nameField; objectName: "sequenceToolName"; Layout.fillWidth: true }
        // Simplify
        PCheckBox { id: disabledBox; visible: dialog.kind === "simplify"; Layout.columnSpan: 2; text: qsTr("Remove inactive (disabled) clips"); checked: true }
        PCheckBox { id: gapsBox; visible: dialog.kind === "simplify"; Layout.columnSpan: 2; text: qsTr("Close gaps"); checked: true }
        PCheckBox { id: mutedBox; visible: dialog.kind === "simplify"; Layout.columnSpan: 2; text: qsTr("Remove clips on hidden or muted tracks"); checked: false }
        PCheckBox { id: tracksBox; visible: dialog.kind === "simplify"; Layout.columnSpan: 2; text: qsTr("Remove empty tracks"); checked: true }
        // Auto Reframe
        Text { visible: dialog.kind === "reframe"; text: qsTr("Target Aspect Ratio:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox { id: aspectBox; objectName: "reframeAspect"; visible: dialog.kind === "reframe"; Layout.fillWidth: true; model: dialog.aspects.map(a => a[0]) }
        Text { visible: dialog.kind === "reframe" && aspectBox.currentIndex === dialog.aspects.length - 1; text: qsTr("Frame Size:"); color: Style.text; font.pixelSize: Style.body }
        RowLayout {
            visible: dialog.kind === "reframe" && aspectBox.currentIndex === dialog.aspects.length - 1
            PTextField { id: widthField; Layout.preferredWidth: 70; text: "1080" }
            Text { text: "x"; color: Style.textDim }
            PTextField { id: heightField; Layout.preferredWidth: 70; text: "1920" }
        }
        Text { visible: dialog.kind === "reframe"; text: qsTr("Motion Tracking:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox {
            id: motionBox
            objectName: "reframeMotion"
            visible: dialog.kind === "reframe"
            Layout.fillWidth: true
            model: [qsTr("Slower Motion"), qsTr("Default"), qsTr("Faster Motion")]
            currentIndex: 1
        }
        Text {
            Layout.columnSpan: 2
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.kind === "simplify"
                  ? qsTr("A copy of %1 is simplified; the original stays as it is.").arg(timeline.activeName)
                  : qsTr("A copy at %1 x %2 with Auto Reframe on every video clip: each fills the frame and pans to follow the action, faces first. Fine-tune with Reframe Offset in Effect Controls.")
                        .arg(dialog.frameSize()[0]).arg(dialog.frameSize()[1])
            color: Style.textDim
            font.pixelSize: Style.small
            renderType: Text.NativeRendering
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: dialog.kind === "simplify" ? qsTr("Simplify") : qsTr("Create"); primary: true; onClicked: dialog.apply() }
    ]
}
