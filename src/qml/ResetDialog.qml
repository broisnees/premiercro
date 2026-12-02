import QtQuick
import QtQuick.Layouts

PDialog {
    id: dialog
    title: qsTr("Reset Options")
    width: 460
    ColumnLayout {
        width: parent.width
        spacing: 8
        Text { text: qsTr("Select one or more options to perform:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PCheckBox { id: prefsBox; text: qsTr("Reset app preferences") }
        PCheckBox { id: cacheBox; text: qsTr("Clear media cache files") }
        PCheckBox { id: proxyBox; text: qsTr("Delete proxy files") }
        PCheckBox { id: keysBox; text: qsTr("Reset keyboard shortcuts") }
        PCheckBox { id: layoutBox; text: qsTr("Reset workspace layout") }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            enabled: prefsBox.checked || cacheBox.checked || proxyBox.checked || keysBox.checked || layoutBox.checked
            onClicked: {
                if (prefsBox.checked) prefs.resetAll()
                if (cacheBox.checked || proxyBox.checked) prefs.clearCache(proxyBox.checked)
                if (keysBox.checked) keymap.resetAll()
                if (layoutBox.checked) Ui.maximizedPanel = ""
                Ui.toast(qsTr("Reset done."))
                dialog.close()
            }
        }
    ]
}
