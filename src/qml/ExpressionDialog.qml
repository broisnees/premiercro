import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A property's modifiers, as After Effects layers them over keyframes: an
// expression (JavaScript, with a pick whip that writes the link to another
// property), Loop Keyframes and Wiggle. Errors show with their line number
// as I type, and the property row in Effect Controls shows them too.
PDialog {
    id: dialog
    title: qsTr("Expression: %1").arg(label)
    width: 560
    property int clipId: 0
    property int effectIndex: -1
    property string key: ""
    property string label: ""
    property string error: ""
    readonly property var loopModes: ["", "cycle", "pingpong", "continue"]

    function edit(id, index, paramKey, paramLabel) {
        clipId = id
        effectIndex = index
        key = paramKey
        label = paramLabel
        const m = motionTools.modifiers(id, index, paramKey, program.position)
        source.text = m.expression || ""
        loop.currentIndex = Math.max(0, loopModes.indexOf(m.loop || ""))
        frequency.text = m.wiggleFrequency > 0 ? String(m.wiggleFrequency) : "2"
        amount.text = m.wiggleAmount !== 0 ? String(m.wiggleAmount) : "0"
        error = m.error || ""
        targets.model = [qsTr("Pick Whip: link to a property...")].concat(motionTools.linkTargets(id).map(t => t.label))
        open()
        source.forceActiveFocus()
    }
    // Writes everything back as one undo step each, then reads the error.
    function apply() {
        timeline.beginGesture()
        motionTools.setExpression(clipId, effectIndex, key, source.text)
        motionTools.setLoop(clipId, effectIndex, key, loopModes[loop.currentIndex])
        motionTools.setWiggle(clipId, effectIndex, key, parseFloat(frequency.text) || 0, parseFloat(amount.text) || 0)
        timeline.endGesture()
        error = motionTools.modifiers(clipId, effectIndex, key, program.position).error || ""
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Text {
            text: qsTr("Expression (JavaScript: value, time, wiggle(), loopOut(), linear(), ease(), effect(), thisComp.layer())")
            color: Style.textDim
            font.pixelSize: Style.small
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            renderType: Text.NativeRendering
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: 110
            TextArea {
                id: source
                objectName: "expressionSource"
                color: Style.text
                font.family: "monospace"
                font.pixelSize: Style.body
                wrapMode: TextArea.Wrap
                placeholderText: qsTr("value + wiggle(2, 10)")
                placeholderTextColor: Style.textFaint
                background: Rectangle { color: Style.field; border.color: dialog.error ? Style.danger : source.activeFocus ? Style.accent : Style.fieldBorder; radius: Style.radius }
            }
        }
        PComboBox {
            id: targets
            objectName: "expressionPickWhip"
            Layout.fillWidth: true
            boxed: true
            onActivated: (index) => {
                if (index <= 0)
                    return
                const link = motionTools.linkTargets(dialog.clipId)[index - 1]
                if (link)
                    source.insert(source.cursorPosition, link.expression)
                currentIndex = 0
            }
        }
        Text {
            objectName: "expressionError"
            visible: dialog.error !== ""
            text: dialog.error
            color: Style.danger
            font.pixelSize: Style.small
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            renderType: Text.NativeRendering
        }
        GridLayout {
            columns: 4
            columnSpacing: 8
            rowSpacing: 6
            Text { text: qsTr("Loop Keyframes:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox {
                id: loop
                objectName: "expressionLoop"
                Layout.columnSpan: 3
                Layout.preferredWidth: 160
                boxed: true
                model: [qsTr("Off"), qsTr("Cycle"), qsTr("Ping-Pong"), qsTr("Continue")]
            }
            Text { text: qsTr("Wiggle:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PTextField {
                id: frequency
                objectName: "wiggleFrequency"
                Layout.preferredWidth: 60
                validator: DoubleValidator { bottom: 0; top: 100 }
            }
            Text { text: qsTr("per second, amount"); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
            PTextField {
                id: amount
                objectName: "wiggleAmount"
                Layout.preferredWidth: 60
                validator: DoubleValidator {}
            }
        }
    }
    buttons: [
        PButton { text: qsTr("Remove All"); onClicked: { source.text = ""; loop.currentIndex = 0; amount.text = "0"; dialog.apply(); dialog.close() } },
        PButton { text: qsTr("Apply"); onClicked: dialog.apply() },
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { objectName: "expressionOk"; text: qsTr("OK"); primary: true; onClicked: { dialog.apply(); if (!dialog.error) dialog.close() } }
    ]
}
