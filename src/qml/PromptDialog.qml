import QtQuick
import QtQuick.Layouts

// Asks for one line of text: renames and the like.
PDialog {
    id: dialog
    width: 420
    property var accept: null
    function ask(heading, value, onAccept) {
        title = heading
        field.text = value
        accept = onAccept
        open()
        field.forceActiveFocus()
        field.selectAll()
    }
    PTextField {
        id: field
        width: parent.width
        onAccepted: ok.clicked()
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { id: ok; text: qsTr("OK"); primary: true; onClicked: { dialog.close(); if (dialog.accept) dialog.accept(field.text) } }
    ]
}
