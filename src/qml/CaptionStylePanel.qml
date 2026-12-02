import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Text panel's caption controls: which caption track is active, its
// Track Style, a style for the picked caption, and the style's look (font,
// size, colors, box, outline, alignment and position). Editing the look
// edits the style in use; with none yet, it makes one for the track.
ColumnLayout {
    id: root
    spacing: 4
    property bool expanded: false
    readonly property var tracks: timeline.captionTracks
    readonly property var styles: timeline.captionStyles
    readonly property var track: tracks[timeline.activeCaptionTrack] || null
    readonly property var picked: { const list = timeline.captions; return list.find(c => c.id === Ui.selectedCaption) || null }
    // The style the editor shows: the picked caption's own, else the track's.
    readonly property int styleId: picked && picked.style ? picked.style : track ? track.style : 0
    readonly property var look: { timeline.captionStyles; Ui.selectedCaption; return timeline.captionStyleOf(picked ? picked.id : 0) }
    readonly property var families: Qt.fontFamilies()

    function edit(key, value) {
        let id = styleId
        if (!id) {
            // The default look: give the active track a style to hold the change.
            const values = Object.assign({}, look)
            delete values.id
            id = timeline.newCaptionStyle(qsTr("%1 Style").arg(track ? track.name : qsTr("Subtitle")), values)
            if (timeline.captionTracks.length === 0)
                timeline.addCaptionTrack("")
            timeline.setCaptionTrackStyle(timeline.activeCaptionTrack, id)
        }
        const change = {}
        change[key] = value
        timeline.updateCaptionStyle(id, change)
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.rightMargin: 6
        spacing: 4
        Text { text: qsTr("Track"); color: Style.textDim; font.pixelSize: Style.small }
        PComboBox {
            objectName: "captionTrackBox"
            Layout.fillWidth: true
            enabled: root.tracks.length > 0
            model: root.tracks.length ? root.tracks.map(t => t.name + "  (" + t.count + ")") : [qsTr("Subtitle")]
            currentIndex: timeline.activeCaptionTrack
            onActivated: (index) => timeline.setActiveCaptionTrack(index)
        }
        IconButton { icon: "plus"; iconSize: 11; tip: qsTr("New Captions Track"); onClicked: Ui.run("captions.newTrack") }
        IconButton {
            icon: "trash"
            iconSize: 11
            enabled: root.tracks.length > 1
            tip: qsTr("Delete Caption Track")
            onClicked: timeline.removeCaptionTrack(timeline.activeCaptionTrack)
        }
        IconButton { icon: root.expanded ? "chevronDown" : "chevronRight"; iconSize: 10; tip: qsTr("Caption Style"); onClicked: root.expanded = !root.expanded }
    }
    RowLayout {
        visible: root.expanded
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.rightMargin: 6
        spacing: 4
        Text { text: qsTr("Track Style"); color: Style.textDim; font.pixelSize: Style.small }
        PComboBox {
            objectName: "trackStyleBox"
            Layout.fillWidth: true
            model: [qsTr("None")].concat(root.styles.map(s => s.name))
            readonly property int wanted: root.track ? Math.max(0, root.styles.findIndex(s => s.id === root.track.style) + 1) : 0
            currentIndex: wanted
            // A new model resets the index, so I put the wanted one back.
            onWantedChanged: currentIndex = wanted
            onModelChanged: Qt.callLater(() => currentIndex = wanted)
            onActivated: (index) => timeline.setCaptionTrackStyle(timeline.activeCaptionTrack, index === 0 ? 0 : root.styles[index - 1].id)
        }
        IconButton {
            icon: "star"
            iconSize: 11
            tip: qsTr("Create Style from this look")
            onClicked: prompt.ask(qsTr("New Text Style"), qsTr("Caption Style %1").arg(root.styles.length + 1), (text) => {
                const values = Object.assign({}, root.look)
                delete values.id
                const id = timeline.newCaptionStyle(text, values)
                if (root.picked)
                    timeline.setCaptionsStyle([root.picked.id], id)
                else
                    timeline.setCaptionTrackStyle(timeline.activeCaptionTrack, id)
            })
        }
        IconButton { icon: "trash"; iconSize: 11; enabled: root.styleId !== 0; tip: qsTr("Delete Style"); onClicked: timeline.deleteCaptionStyle(root.styleId) }
    }
    RowLayout {
        visible: root.expanded && root.picked !== null
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.rightMargin: 6
        spacing: 4
        Text { text: qsTr("Caption Style"); color: Style.textDim; font.pixelSize: Style.small }
        PComboBox {
            objectName: "captionStyleBox"
            Layout.fillWidth: true
            model: [qsTr("Track Style")].concat(root.styles.map(s => s.name))
            readonly property int wanted: root.picked ? Math.max(0, root.styles.findIndex(s => s.id === root.picked.style) + 1) : 0
            currentIndex: wanted
            // A new model resets the index, so I put the wanted one back.
            onWantedChanged: currentIndex = wanted
            onModelChanged: Qt.callLater(() => currentIndex = wanted)
            onActivated: (index) => timeline.setCaptionsStyle([root.picked.id], index === 0 ? 0 : root.styles[index - 1].id)
        }
    }
    GridLayout {
        visible: root.expanded
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.rightMargin: 6
        columns: 4
        rowSpacing: 4
        columnSpacing: 6
        Text { text: qsTr("Font"); color: Style.text; font.pixelSize: Style.small }
        PComboBox {
            Layout.columnSpan: 3
            Layout.fillWidth: true
            // A font the system lacks still shows, first, as the one in use.
            readonly property var names: root.families.includes(root.look.font) ? root.families : [root.look.font].concat(root.families)
            model: names
            currentIndex: Math.max(0, names.indexOf(root.look.font))
            onActivated: (index) => root.edit("font", names[index])
        }
        Text { text: qsTr("Size"); color: Style.text; font.pixelSize: Style.small }
        HotNumber { value: root.look.size || 4.5; from: 1; to: 30; step: 0.1; decimals: 1; suffix: " %"; onEdited: (v) => root.edit("size", v) }
        Row {
            Layout.columnSpan: 2
            spacing: 6
            PCheckBox { text: qsTr("Bold"); checked: root.look.bold === true; onToggled: root.edit("bold", checked) }
            PCheckBox { text: qsTr("Italic"); checked: root.look.italic === true; onToggled: root.edit("italic", checked) }
        }
        Text { text: qsTr("Text"); color: Style.text; font.pixelSize: Style.small }
        ColorSwatch { value: root.look.color || "#ffffff"; onEdited: (v) => root.edit("color", v) }
        Text { text: qsTr("Outline"); color: Style.text; font.pixelSize: Style.small }
        Row {
            spacing: 6
            ColorSwatch { value: root.look.outlineColor || "#000000"; onEdited: (v) => root.edit("outlineColor", v) }
            HotNumber { value: root.look.outline || 0; from: 0; to: 50; step: 0.5; decimals: 1; suffix: " %"; onEdited: (v) => root.edit("outline", v) }
        }
        Text { text: qsTr("Background"); color: Style.text; font.pixelSize: Style.small }
        ColorSwatch { value: root.look.background || "#000000"; onEdited: (v) => root.edit("background", v) }
        Text { text: qsTr("Opacity"); color: Style.text; font.pixelSize: Style.small }
        HotNumber { value: root.look.backgroundOpacity !== undefined ? root.look.backgroundOpacity : 75; from: 0; to: 100; step: 1; decimals: 0; suffix: " %"; onEdited: (v) => root.edit("backgroundOpacity", v) }
        Text { text: qsTr("Align"); color: Style.text; font.pixelSize: Style.small }
        PComboBox {
            readonly property var values: ["Left", "Center", "Right"]
            Layout.fillWidth: true
            model: [qsTr("Left"), qsTr("Center"), qsTr("Right")]
            currentIndex: Math.max(0, values.indexOf(root.look.align))
            onActivated: (index) => root.edit("align", values[index])
        }
        Text { text: qsTr("Position"); color: Style.text; font.pixelSize: Style.small }
        PComboBox {
            readonly property var values: ["Bottom", "Top"]
            Layout.fillWidth: true
            model: [qsTr("Bottom"), qsTr("Top")]
            currentIndex: Math.max(0, values.indexOf(root.look.position))
            onActivated: (index) => root.edit("position", values[index])
        }
        Text { text: qsTr("Margin"); color: Style.text; font.pixelSize: Style.small }
        HotNumber { value: root.look.margin !== undefined ? root.look.margin : 7; from: 0; to: 45; step: 0.5; decimals: 1; suffix: " %"; onEdited: (v) => root.edit("margin", v) }
        PButton {
            Layout.columnSpan: 2
            text: qsTr("Upgrade to Graphic")
            enabled: root.picked !== null
            onClicked: Ui.run("graphics.upgradeCaption")
        }
    }
}
