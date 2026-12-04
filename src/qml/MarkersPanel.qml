import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import A1Edit

// Premiere's Markers panel: every sequence marker in time order, with a
// search and per-color filters. Click jumps the playhead to a marker,
// double-click opens it, Delete clears the selected one.
Item {
    id: panel
    property string query: ""
    property var hiddenColors: []
    // The selected marker's id: it stays selected when it moves.
    property int selectedId: -1
    readonly property var selectedMarker: timeline.markers.find(m => m.id === selectedId) || null
    readonly property var rows: timeline.markers.filter(m =>
        !hiddenColors.includes(m.color)
        && (query.length === 0 || (m.name + " " + m.comment).toLowerCase().includes(query.toLowerCase())))
    // Rows keyed on the marker's id: adding, moving or editing a marker
    // updates its own row and keeps every other row, with its menu and the
    // selection, instead of rebuilding the list.
    // A hidden panel only notes that it's behind and catches up when shown.
    KeyedListModel { id: rowModel; keyProperty: "id" }
    property bool stale: true
    function refresh() {
        if (!visible) {
            stale = true
            return
        }
        stale = false
        rowModel.values = rows
    }
    onRowsChanged: refresh()
    onVisibleChanged: if (visible && stale) refresh()
    Component.onCompleted: refresh()

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            PTextField {
                Layout.fillWidth: true
                placeholderText: qsTr("Search markers")
                onTextChanged: panel.query = text
            }
            Repeater {
                model: 8
                Rectangle {
                    required property int index
                    readonly property bool shown: !panel.hiddenColors.includes(index)
                    width: 12
                    height: 12
                    radius: 2
                    color: shown ? Style.markerColor(index) : "transparent"
                    border.color: Style.markerColor(index)
                    PTip { text: qsTr("Show %1 markers").arg(Ui.markerNames()[index]); visible: filterMouse.containsMouse }
                    MouseArea {
                        id: filterMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: panel.hiddenColors = parent.shown ? panel.hiddenColors.concat([index])
                                                                    : panel.hiddenColors.filter(c => c !== index)
                    }
                }
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 22
            color: Style.header
            Row {
                anchors.fill: parent
                anchors.leftMargin: 26
                Head { width: list.nameWidth; text: qsTr("Name") }
                Head { width: 84; text: qsTr("In") }
                Head { width: 84; text: qsTr("Out") }
                Head { width: 84; text: qsTr("Duration") }
                Head { width: Math.max(60, list.width - list.nameWidth - 278); text: qsTr("Comments") }
            }
        }
        ListView {
            WheelScroller {}
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            focus: true
            boundsBehavior: Flickable.StopAtBounds
            model: rowModel
            readonly property real nameWidth: Math.max(90, Math.min(220, width * 0.28))
            ScrollBar.vertical: PScrollBar {}
            Keys.onDeletePressed: if (panel.selectedMarker) timeline.removeMarker(panel.selectedMarker.frame)
            Keys.onReturnPressed: if (panel.selectedMarker) Ui.editMarker(panel.selectedMarker.frame)

            // One menu for every row, on the selected marker.
            PMenu {
                id: rowMenu
                PMenuItem { text: qsTr("Edit Marker…"); onTriggered: if (panel.selectedMarker) Ui.editMarker(panel.selectedMarker.frame) }
                PMenuItem { text: qsTr("Go to Marker"); onTriggered: if (panel.selectedMarker) program.seek(panel.selectedMarker.frame) }
                PMenuItem { text: qsTr("Clear Marker"); onTriggered: if (panel.selectedMarker) timeline.removeMarker(panel.selectedMarker.frame) }
                PMenuSeparator {}
                PMenuItem { text: qsTr("Clear All Markers"); onTriggered: timeline.clearMarkers() }
            }
            delegate: Rectangle {
                id: row
                objectName: "markerRow"
                required property var modelData
                required property int index
                readonly property bool selected: modelData.id === panel.selectedId
                readonly property bool current: program.position >= modelData.frame
                                                && program.position < modelData.frame + Math.max(1, modelData.duration)
                width: ListView.view.width
                height: 26
                color: selected ? Style.selection : rowMouse.containsMouse ? Style.hover : index % 2 ? Style.panelAlt : "transparent"
                Rectangle { x: 8; anchors.verticalCenter: parent.verticalCenter; width: 10; height: 10; radius: 2; color: Style.markerColor(row.modelData.color) }
                Row {
                    anchors.fill: parent
                    anchors.leftMargin: 26
                    Cell { width: list.nameWidth; text: row.modelData.name || qsTr("(unnamed)"); dim: !row.modelData.name; bold: row.current }
                    Cell { width: 84; text: row.modelData.timecode; mono: true }
                    Cell { width: 84; text: timeline.timecode(row.modelData.frame + row.modelData.duration); mono: true }
                    Cell { width: 84; text: timeline.timecode(row.modelData.duration); mono: true }
                    Cell { width: Math.max(60, list.width - list.nameWidth - 278); text: row.modelData.comment.replace(/\n/g, " "); dim: true }
                }
                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onPressed: (event) => {
                        list.forceActiveFocus()
                        panel.selectedId = row.modelData.id
                        if (event.button === Qt.RightButton)
                            rowMenu.popup()
                        else
                            program.seek(row.modelData.frame)
                    }
                    onDoubleClicked: Ui.editMarker(row.modelData.frame)
                }
            }

            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: timeline.markers.length === 0 ? qsTr("No markers. Press M to add one at the playhead.")
                                                    : qsTr("No markers match.")
                color: Style.textFaint
                font.pixelSize: Style.body
                renderType: Text.NativeRendering
            }
        }
    }

    component Head: Text {
        height: 22
        leftPadding: 4
        verticalAlignment: Text.AlignVCenter
        color: Style.textDim
        font.family: Style.font
        font.pixelSize: Style.small
        renderType: Text.NativeRendering
    }
    component Cell: Text {
        property bool mono: false
        property bool dim: false
        property bool bold: false
        height: 26
        leftPadding: 4
        rightPadding: 6
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        color: dim ? Style.textDim : Style.text
        font.family: Style.font
        font.pixelSize: Style.body
        font.weight: bold ? Font.DemiBold : Font.Normal
        font.features: mono ? { "tnum": 1 } : {}
        renderType: Text.NativeRendering
    }
}
