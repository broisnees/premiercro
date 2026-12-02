import QtQuick
import QtQuick.Layouts

// View > Add Guide…: a guide at an exact place, in pixels or percent of the
// frame, in one of a few colors.
PDialog {
    id: dialog
    title: qsTr("Add Guide")
    width: 400
    property Item guides: null
    readonly property var colors: [
        { name: qsTr("Cyan"), value: "#36c5f0" }, { name: qsTr("Magenta"), value: "#e14fbf" },
        { name: qsTr("Yellow"), value: "#f0d43a" }, { name: qsTr("Green"), value: "#4fd16b" },
        { name: qsTr("Red"), value: "#ef5a52" }, { name: qsTr("White"), value: "#f2f2f2" }
    ]
    function openFor(item) {
        guides = item
        positionField.text = String(Math.round((orientationBox.currentIndex === 0 ? timeline.frameHeight : timeline.frameWidth) / 2))
        unitBox.currentIndex = 0
        open()
        positionField.forceActiveFocus()
        positionField.selectAll()
    }
    function add() {
        if (!guides)
            return
        const vertical = orientationBox.currentIndex === 1
        const size = vertical ? timeline.frameWidth : timeline.frameHeight
        let value = parseFloat(positionField.text)
        if (isNaN(value))
            return
        if (unitBox.currentIndex === 1)
            value = value / 100 * size
        guides.addGuide(vertical ? "v" : "h", Math.max(0, Math.min(size, value)), colors[colorBox.currentIndex].value)
        if (!prefs.programGuides)
            prefs.set("programGuides", true)
        close()
    }

    GridLayout {
        width: parent.width
        columns: 2
        columnSpacing: 12
        rowSpacing: 10
        Text { text: qsTr("Orientation:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox { id: orientationBox; Layout.fillWidth: true; model: [qsTr("Horizontal"), qsTr("Vertical")] }
        Text { text: qsTr("Position:"); color: Style.text; font.pixelSize: Style.body }
        RowLayout {
            spacing: 6
            PTextField {
                id: positionField
                objectName: "guidePosition"
                Layout.preferredWidth: 90
                validator: DoubleValidator { bottom: 0 }
                onAccepted: dialog.add()
            }
            PComboBox { id: unitBox; Layout.preferredWidth: 110; model: [qsTr("Pixels"), qsTr("Percent")] }
        }
        Text { text: qsTr("Color:"); color: Style.text; font.pixelSize: Style.body }
        PComboBox { id: colorBox; Layout.fillWidth: true; model: dialog.colors.map(c => c.name) }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.add() }
    ]
}
