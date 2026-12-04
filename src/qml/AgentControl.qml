import QtQuick
import QtQuick.Layouts

// Attach mode in the window: hands the command list to the agent bridge,
// asks me before an agent's destructive tool runs, and says what each
// agent request did (it is one step in Edit > Undo).
Item {
    id: control
    visible: false

    // Ui.registry is set when Main.qml's command list completes.
    Connections {
        target: Ui
        function onRegistryChanged() { if (Ui.registry) agentBridge.setUiRegistry(Ui.registry) }
    }
    Component.onCompleted: if (Ui.registry) agentBridge.setUiRegistry(Ui.registry)

    Connections {
        target: agentBridge
        function onConfirmRequested(question) {
            dialog.question = question
            dialog.answered = false
            dialog.open()
        }
        function onActed(text) { Ui.toast(text) }
    }

    PDialog {
        id: dialog
        objectName: "agentConfirm"
        width: 420
        title: qsTr("Allow Agent Action?")
        property string question
        property bool answered: false
        function reply(yes) {
            answered = true
            agentBridge.answer(yes)
            close()
        }
        onClosed: if (!answered) agentBridge.answer(false)
        Text {
            width: parent.width
            text: dialog.question + "\n\n" + qsTr("This can't be undone from Edit > Undo.")
            color: Style.text
            font.pixelSize: Style.body
            wrapMode: Text.Wrap
        }
        buttons: [
            PButton { text: qsTr("Deny"); onClicked: dialog.reply(false) },
            PButton { objectName: "agentAllow"; text: qsTr("Allow"); primary: true; onClicked: dialog.reply(true) }
        ]
    }
}
