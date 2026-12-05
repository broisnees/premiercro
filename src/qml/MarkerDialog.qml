import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Marker dialog: name, In and duration as timecode, comments and
// the marker color. Previous and Next step through the markers without
// closing, saving the one being left.
PDialog {
    id: dialog
    title: clipId > 0 ? qsTr("Clip Marker @ %1").arg(timeline.timecode(clipAt)) : qsTr("Marker @ %1").arg(timeline.timecode(frame))
    width: 500
    property real frame: -1
    // A clip marker: its clip (0 for a sequence marker), where it sits in
    // the sequence, and `frame` is its source frame.
    property int clipId: 0
    property real clipAt: 0
    property int color: 0
    readonly property var types: ["Comment", "Chapter", "Segmentation", "Web Link", "Flash Cue"]
    function typeName(type) {
        return { "Comment": qsTr("Comment Marker"), "Chapter": qsTr("Chapter Marker"), "Segmentation": qsTr("Segmentation Marker"),
                 "Web Link": qsTr("Web Link"), "Flash Cue": qsTr("Flash Cue Point") }[type] || type
    }

    function openFor(at) {
        const marker = timeline.markers.find(m => m.frame === at)
        if (!marker)
            return
        clipId = 0
        load(marker)
        open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    function load(marker) {
        frame = marker.frame
        color = marker.color
        nameField.text = marker.name
        inField.text = timeline.timecode(marker.frame)
        durationField.text = timeline.timecode(marker.duration)
        commentField.text = marker.comment
        typeBox.currentIndex = Math.max(0, types.indexOf(marker.type || "Comment"))
        urlField.text = marker.url || ""
        targetField.text = marker.target || ""
    }
    function openForClip(id, sourceFrame) {
        const marker = timeline.clipMarkerList(id).find(m => m.frame === sourceFrame)
        if (!marker)
            return
        clipId = id
        clipAt = marker.at
        frame = marker.frame
        color = marker.color
        nameField.text = marker.name
        commentField.text = marker.comment
        open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    // Writes the fields back; returns the frame the marker now sits on.
    function save() {
        if (clipId > 0) {
            timeline.editClipMarker(clipId, frame, nameField.text, commentField.text, color)
            return frame
        }
        const at = Math.max(0, timeline.parseTimecode(inField.text, frame))
        const duration = Math.max(0, timeline.parseTimecode(durationField.text, 0))
        timeline.editMarker(frame, at, duration, nameField.text, commentField.text, color)
        timeline.setMarkerType(at, types[typeBox.currentIndex], urlField.text, targetField.text)
        return at
    }
    function step(forward) {
        const at = save()
        const next = forward ? timeline.nextMarker(at) : timeline.previousMarker(at)
        const marker = timeline.markers.find(m => m.frame === next)
        if (marker && next !== at) {
            load(marker)
            program.seek(next)
        }
    }

    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 12
        Label { text: qsTr("Name") }
        PTextField { id: nameField; Layout.fillWidth: true; implicitHeight: 26; placeholderText: qsTr("Marker name") }
        Label { text: qsTr("In"); visible: dialog.clipId === 0 }
        RowLayout {
            visible: dialog.clipId === 0
            spacing: 18
            PTextField { id: inField; Layout.preferredWidth: 104; implicitHeight: 26; font.features: { "tnum": 1 } }
            Label { text: qsTr("Duration"); Layout.preferredWidth: -1 }
            PTextField { id: durationField; Layout.preferredWidth: 104; implicitHeight: 26; font.features: { "tnum": 1 } }
            Item { Layout.fillWidth: true }
        }
        Label { text: qsTr("Comments"); Layout.alignment: Qt.AlignRight | Qt.AlignTop; Layout.topMargin: 6 }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 84
            color: Style.field
            radius: Style.radius
            border.color: commentField.activeFocus ? Style.accent : Style.fieldBorder
            ScrollView {
                WheelScroller {}
                anchors.fill: parent
                anchors.margins: 1
                TextArea {
                    id: commentField
                    wrapMode: TextEdit.Wrap
                    color: Style.text
                    selectionColor: Style.selection
                    font.family: Style.font
                    font.pixelSize: Style.body
                    leftPadding: 7
                    rightPadding: 7
                    topPadding: 5
                    background: null
                    placeholderText: qsTr("Notes for this marker")
                    placeholderTextColor: Style.textFaint
                    Keys.onEscapePressed: dialog.close()
                }
            }
        }
        Label { text: qsTr("Marker Type"); visible: dialog.clipId === 0 }
        PComboBox {
            id: typeBox
            visible: dialog.clipId === 0
            objectName: "markerType"
            Layout.preferredWidth: 200
            model: dialog.types.map(t => dialog.typeName(t))
        }
        Label { text: qsTr("URL"); visible: typeBox.currentIndex === 3 && dialog.clipId === 0 }
        PTextField { id: urlField; visible: typeBox.currentIndex === 3 && dialog.clipId === 0; Layout.fillWidth: true; implicitHeight: 26; placeholderText: "https://" }
        Label { text: qsTr("Frame Target"); visible: typeBox.currentIndex === 3 && dialog.clipId === 0 }
        PTextField { id: targetField; visible: typeBox.currentIndex === 3 && dialog.clipId === 0; Layout.fillWidth: true; implicitHeight: 26 }
        Label { text: qsTr("Color") }
        Row {
            spacing: 4
            Repeater {
                model: 8
                Item {
                    id: swatchItem
                    required property int index
                    readonly property bool chosen: dialog.color === index
                    width: 24
                    height: 24
                    // Ring around the chosen color, inset swatch inside it.
                    Rectangle {
                        anchors.fill: parent
                        radius: 5
                        color: "transparent"
                        border.width: 2
                        border.color: swatchItem.chosen ? Style.text : swatch.containsMouse ? "#5e5e5e" : "transparent"
                    }
                    Rectangle {
                        anchors.centerIn: parent
                        width: 16
                        height: 16
                        radius: 3
                        color: Style.markerColor(swatchItem.index)
                    }
                    PTip { text: Ui.markerNames()[swatchItem.index]; visible: swatch.containsMouse }
                    MouseArea { id: swatch; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: dialog.color = swatchItem.index }
                }
            }
        }
    }

    footerLeft: [
        PButton {
            text: qsTr("Delete")
            onClicked: {
                if (dialog.clipId > 0)
                    timeline.removeClipMarker(dialog.clipId, dialog.frame)
                else
                    timeline.removeMarker(dialog.frame)
                dialog.close()
            }
        },
        PButton { text: qsTr("Previous"); visible: dialog.clipId === 0; onClicked: dialog.step(false) },
        PButton { text: qsTr("Next"); visible: dialog.clipId === 0; onClicked: dialog.step(true) }
    ]
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: { dialog.save(); dialog.close() } }
    ]

    component Label: Text {
        font.family: Style.font
        font.pixelSize: Style.body
        renderType: Text.NativeRendering
        color: Style.textDim
        Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
        Layout.preferredWidth: 72
        horizontalAlignment: Text.AlignRight
    }
}
