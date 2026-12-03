import QtQuick
import QtQuick.Layouts

// View > Guide Templates > Edit Guides…: every guide on the Program Monitor
// with its orientation, position and color, editable in place; templates
// applied, saved and shared from here too.
PDialog {
    id: dialog
    title: qsTr("Edit Guides")
    width: 560
    property Item guides: null
    readonly property var colors: [
        { name: qsTr("Cyan"), value: "#36c5f0" }, { name: qsTr("Magenta"), value: "#e14fbf" },
        { name: qsTr("Yellow"), value: "#f0d43a" }, { name: qsTr("Green"), value: "#4fd16b" },
        { name: qsTr("Red"), value: "#ef5a52" }, { name: qsTr("White"), value: "#f2f2f2" }
    ]
    function openFor(item) {
        guides = item
        open()
    }
    function colorIndex(value) { return Math.max(0, colors.findIndex(c => c.value.toLowerCase() === String(value).toLowerCase())) }

    ColumnLayout {
        width: parent.width
        spacing: 8
        RowLayout {
            spacing: 6
            Text { text: qsTr("Template:"); color: Style.text; font.pixelSize: Style.body }
            PComboBox {
                id: templateBox
                objectName: "guideTemplateBox"
                Layout.fillWidth: true
                model: dialog.guides ? dialog.guides.templates.map(t => t.name) : []
            }
            PButton {
                text: qsTr("Apply")
                enabled: templateBox.currentIndex >= 0
                onClicked: dialog.guides.applyTemplate(templateBox.currentText, false)
            }
            PButton {
                text: qsTr("Delete")
                enabled: !!dialog.guides && templateBox.currentIndex >= 0 && !(dialog.guides.templates[templateBox.currentIndex] || {}).builtIn
                onClicked: dialog.guides.deleteTemplate(templateBox.currentText)
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 220
            color: Style.panel
            border.color: Style.border
            ListView {
                WheelScroller {}
                id: list
                anchors.fill: parent
                anchors.margins: 4
                clip: true
                model: dialog.guides ? dialog.guides.guides : []
                spacing: 2
                delegate: RowLayout {
                    id: row
                    required property var modelData
                    required property int index
                    width: list.width
                    spacing: 6
                    PComboBox {
                        Layout.preferredWidth: 120
                        model: [qsTr("Horizontal"), qsTr("Vertical")]
                        currentIndex: row.modelData.o === "v" ? 1 : 0
                        onActivated: (i) => dialog.guides.updateGuide(row.index, { o: i === 1 ? "v" : "h" })
                    }
                    PTextField {
                        Layout.preferredWidth: 90
                        text: String(row.modelData.pos)
                        validator: DoubleValidator { bottom: 0 }
                        onEditingFinished: {
                            const v = parseFloat(text)
                            if (!isNaN(v))
                                dialog.guides.updateGuide(row.index, { pos: Math.round(v * 100) / 100 })
                        }
                    }
                    Text { text: qsTr("px"); color: Style.textDim; font.pixelSize: Style.body }
                    PComboBox {
                        Layout.preferredWidth: 110
                        model: dialog.colors.map(c => c.name)
                        currentIndex: dialog.colorIndex(row.modelData.color)
                        onActivated: (i) => dialog.guides.updateGuide(row.index, { color: dialog.colors[i].value })
                    }
                    Item { Layout.fillWidth: true }
                    PButton { text: qsTr("Remove"); onClicked: dialog.guides.removeGuide(row.index) }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                text: qsTr("No guides. Add one, or apply a template.")
                color: Style.textDim
                font.pixelSize: Style.body
            }
        }
        RowLayout {
            spacing: 6
            PButton {
                text: qsTr("Add")
                onClicked: dialog.guides.addGuide("h", Math.round(timeline.frameHeight / 2))
            }
            PButton {
                text: qsTr("Save as Template…")
                enabled: list.count > 0
                onClicked: prompt.ask(qsTr("Save Guides as Template"), qsTr("Guides %1").arg(dialog.guides.userTemplates.length + 1),
                                      (name) => dialog.guides.saveTemplate(name))
            }
            Item { Layout.fillWidth: true }
            PButton { text: qsTr("Import…"); onClicked: Ui.run("view.importGuides") }
            PButton { text: qsTr("Export…"); enabled: list.count > 0; onClicked: Ui.run("view.exportGuides") }
        }
    }
    buttons: [
        PButton { text: qsTr("Close"); primary: true; onClicked: dialog.close() }
    ]
}
