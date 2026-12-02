import QtQuick
import QtQuick.Layouts

// Project panel > Delete Selection with Options (Ctrl+Delete): clears the
// selected items from the project and, if I want, their clips from every
// sequence and the proxies made for them.
PDialog {
    id: dialog
    title: qsTr("Delete with Options")
    width: 440
    property var keys: []
    property int uses: 0
    property int proxied: 0
    function openFor(selection) {
        keys = selection.slice()
        if (keys.length === 0)
            return
        const counts = clipOps.usageCounts()
        uses = 0
        proxied = 0
        for (const key of keys) {
            const c = counts[key]
            if (c)
                uses += c.video + c.audio
            if (!key.startsWith("bin:") && !key.startsWith("sequence://") && !key.startsWith("subclip://") && !key.startsWith("search:")
                    && proxies.status(key) === "ready")
                ++proxied
        }
        clipsBox.checked = uses > 0
        proxyBox.checked = false
        open()
    }
    function apply() {
        if (clipsBox.checked && uses > 0)
            clipOps.removeUses(keys.filter(k => !k.startsWith("bin:") && !k.startsWith("subclip://") && !k.startsWith("search:")))
        if (proxyBox.checked)
            for (const key of keys)
                if (proxies.status(key) === "ready")
                    proxies.remove(key)
        Ui.projectSelection = keys
        Ui.run("project.removeItem")
        close()
    }
    ColumnLayout {
        width: parent.width
        spacing: 10
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Delete %n item(s) from the project.", "", dialog.keys.length)
            color: Style.text
            font.pixelSize: Style.body
        }
        PCheckBox {
            id: clipsBox
            objectName: "deleteClips"
            enabled: dialog.uses > 0
            text: dialog.uses > 0 ? qsTr("Also remove their %n clip(s) from sequences", "", dialog.uses) : qsTr("None of them is used in a sequence")
        }
        PCheckBox {
            id: proxyBox
            objectName: "deleteProxies"
            enabled: dialog.proxied > 0
            text: qsTr("Delete their proxy files")
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("The media files themselves stay on disk. Undo brings back the clips but not the project items.")
            color: Style.textDim
            font.pixelSize: Style.small
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("Delete"); primary: true; onClicked: dialog.apply() }
    ]
}
