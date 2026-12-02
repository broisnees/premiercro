import QtQuick
import QtQuick.Layouts

PDialog {
    id: dialog
    width: 460
    property string body
    property string acceptText: qsTr("OK")
    property string otherText: ""
    property var onAccept: null
    property var onOther: null
    function ask(heading, text, acceptLabel, accept, otherLabel, other) {
        title = heading
        body = text
        acceptText = acceptLabel
        onAccept = accept
        otherText = otherLabel || ""
        onOther = other || null
        open()
    }
    Text {
        width: parent.width
        text: dialog.body
        color: Style.text
        font.pixelSize: Style.body
        wrapMode: Text.Wrap
        renderType: Text.NativeRendering
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { visible: dialog.otherText !== ""; text: dialog.otherText; onClicked: { dialog.close(); if (dialog.onOther) dialog.onOther() } },
        PButton { text: dialog.acceptText; primary: true; onClicked: { dialog.close(); if (dialog.onAccept) dialog.onAccept() } }
    ]
}
