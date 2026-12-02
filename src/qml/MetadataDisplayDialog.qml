import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Project panel menu > Metadata Display: which columns the List view shows.
// Name always stays; the rest come and go, in this order.
PDialog {
    id: dialog
    title: qsTr("Metadata Display")
    width: 380
    property var chosen: []
    readonly property var panel: Ui.panelItems.project
    readonly property var defs: panel ? panel.columnDefs.filter(c => c.id !== "name") : []
    onAboutToShow: chosen = panel ? panel.columns.slice() : []
    function toggle(id, on) {
        const next = chosen.filter(c => c !== id)
        if (on)
            next.push(id)
        chosen = next
    }
    function apply() {
        // Kept in the dialog's order, so the columns don't depend on clicks.
        panel.setView("columns", ["name"].concat(defs.map(c => c.id).filter(id => chosen.includes(id))))
        close()
    }
    ColumnLayout {
        width: parent.width
        spacing: 6
        Text { text: qsTr("Premiere Pro Project Metadata"); color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
        Flickable {
            WheelScroller {}
            Layout.fillWidth: true
            Layout.preferredHeight: 320
            clip: true
            contentHeight: boxes.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            Column {
                id: boxes
                width: parent.width
                PCheckBox { text: qsTr("Name"); checked: true; enabled: false }
                Repeater {
                    model: dialog.defs
                    PCheckBox {
                        required property var modelData
                        objectName: "metadataColumn_" + modelData.id
                        text: modelData.title
                        checked: dialog.chosen.includes(modelData.id)
                        onToggled: dialog.toggle(modelData.id, checked)
                    }
                }
            }
        }
    }
    footerLeft: [
        PButton { text: qsTr("Defaults"); onClicked: dialog.chosen = dialog.panel.defaultColumns.slice() }
    ]
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
