import QtQuick
import QtQuick.Layouts

// Graphics and Titles > Replace Fonts in Projects: every font a text layer
// or caption style uses, in every sequence, and what to use instead.
PDialog {
    id: dialog
    title: qsTr("Replace Fonts in Projects")
    width: 460
    property var used: []
    readonly property var families: Qt.fontFamilies()
    function openDialog() {
        used = timeline.fontsInUse()
        if (used.length === 0) {
            Ui.toast(qsTr("No text layers or caption styles use a font yet."))
            return
        }
        fromBox.currentIndex = 0
        const current = families.indexOf(used[0])
        toBox.currentIndex = Math.max(0, current)
        open()
    }
    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 10
        Text { text: qsTr("Font in project:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox {
            id: fromBox
            objectName: "replaceFontFrom"
            Layout.fillWidth: true
            model: dialog.used.map(f => dialog.families.includes(f) ? f : f + qsTr(" (missing)"))
        }
        Text { text: qsTr("Replace with:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox {
            id: toBox
            objectName: "replaceFontTo"
            Layout.fillWidth: true
            model: dialog.families
        }
        Text {
            Layout.columnSpan: 2
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Every sequence changes, as one step you can undo.")
            color: Style.textDim
            font.pixelSize: Style.small
        }
    }
    function apply() {
        const from = used[fromBox.currentIndex], to = families[toBox.currentIndex]
        const count = timeline.replaceFont(from, to)
        Ui.toast(count > 0 ? qsTr("Replaced %1 in %n place(s)", "", count).arg(from) : qsTr("Nothing to replace."))
        close()
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
