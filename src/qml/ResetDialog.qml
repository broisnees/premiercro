import QtQuick
import QtQuick.Layouts

// Reset Options: from Edit or Preferences, and at launch when Alt is held
// (or with --reset), where it reads Continue/Quit like Premiere's.
PDialog {
    id: dialog
    title: qsTr("Reset Options")
    width: 460
    property bool atLaunch: false
    // Alt at launch ticks the preferences; Alt+Shift the media cache too.
    function openAtLaunch(both) {
        atLaunch = true
        for (const box of [prefsBox, cacheBox, proxyBox, keysBox, layoutBox])
            box.checked = false
        prefsBox.checked = true
        cacheBox.checked = both
        open()
    }
    onAboutToHide: atLaunch = false
    ColumnLayout {
        width: parent.width
        spacing: 8
        Text { text: qsTr("Select one or more options to perform:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PCheckBox { id: prefsBox; objectName: "resetPrefs"; text: qsTr("Reset app preferences (keeps custom keyboard shortcuts)") }
        PCheckBox { id: cacheBox; objectName: "resetCache"; text: qsTr("Clear media cache files") }
        PCheckBox { id: proxyBox; text: qsTr("Delete proxy files") }
        PCheckBox { id: keysBox; text: qsTr("Reset keyboard shortcuts") }
        PCheckBox { id: layoutBox; text: qsTr("Reset workspace layout") }
    }
    buttons: [
        PButton { text: dialog.atLaunch ? qsTr("Quit") : qsTr("Cancel"); onClicked: { if (dialog.atLaunch) Qt.quit(); dialog.close() } },
        PButton {
            text: dialog.atLaunch ? qsTr("Continue") : qsTr("OK")
            primary: true
            enabled: dialog.atLaunch || prefsBox.checked || cacheBox.checked || proxyBox.checked || keysBox.checked || layoutBox.checked
            onClicked: {
                const any = prefsBox.checked || cacheBox.checked || proxyBox.checked || keysBox.checked || layoutBox.checked
                if (prefsBox.checked) prefs.resetAll()
                if (cacheBox.checked || proxyBox.checked) prefs.clearCache(proxyBox.checked)
                if (keysBox.checked) keymap.resetAll()
                if (layoutBox.checked) {
                    Ui.maximizedPanel = ""
                    Ui.resetWorkspace()
                    win.applySizes()
                }
                if (any)
                    toast.show(qsTr("Reset done."))
                dialog.close()
            }
        }
    ]
}
