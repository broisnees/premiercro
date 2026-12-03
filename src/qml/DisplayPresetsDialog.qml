import QtQuick
import QtQuick.Layouts

// Timeline Display Settings > Manage Presets: the saved looks of the
// timeline, to apply, rename or delete.
PDialog {
    id: dialog
    title: qsTr("Manage Timeline Display Presets")
    width: 420
    property int picked: -1
    readonly property var presets: { try { return JSON.parse(prefs.timelineDisplayPresets) } catch (e) { return [] } }
    // Every setting a display preset carries.
    readonly property var keys: ["timelineThumbnails", "timelineWaveforms", "timelineShowNames", "timelineBands", "timelineAudioBands",
        "timelineDuplicateFrames", "timelineThroughEdits", "timelineClipMarkers", "timelineSourceNames", "timelineRectified", "timelineShowClipping", "timelineAudioView", "spectrogramScale", "spectrogramScheme", "spectrogramRange", "spectrogramSize",
        "timelineVideoFades", "timelineAudioFades", "timelineAudioClipHeader", "timelineAudioNames", "timelineSoundBadges",
        "timelineChannelLabels", "timelineFxBadges", "timelineProxyBadges", "timelineSequenceLabel",
        "timelineLogWaveforms", "timelineDynamicWaveforms", "timelineTrimComposite", "timelineAnimateHeights",
        "timelineTrackHeight", "timelineVideoHeader", "timelineAudioHeader"]
    function capture(name) {
        const values = {}
        for (const key of keys)
            values[key] = prefs[key]
        const list = presets.filter(p => p.name !== name)
        list.push({ name: name, values: values })
        prefs.set("timelineDisplayPresets", JSON.stringify(list))
    }
    function apply(index) {
        const preset = presets[index]
        if (!preset)
            return
        for (const key in preset.values)
            if (keys.indexOf(key) >= 0)
                prefs.set(key, preset.values[key])
        toast.show(qsTr("Timeline display preset “%1” applied.").arg(preset.name))
    }
    function remove(index) {
        const list = presets.slice()
        list.splice(index, 1)
        prefs.set("timelineDisplayPresets", JSON.stringify(list))
        picked = -1
    }
    function rename(index, name) {
        if (!name || index < 0)
            return
        const list = presets.slice()
        list[index] = { name: name, values: list[index].values }
        prefs.set("timelineDisplayPresets", JSON.stringify(list))
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 200
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                WheelScroller {}
                anchors.fill: parent
                anchors.margins: 1
                clip: true
                model: dialog.presets
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    height: 24
                    color: index === dialog.picked ? Style.accent : "transparent"
                    Text {
                        x: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.name
                        color: Style.text
                        font.pixelSize: Style.body
                        renderType: Text.NativeRendering
                    }
                    MouseArea { anchors.fill: parent; onClicked: dialog.picked = index; onDoubleClicked: dialog.apply(index) }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: dialog.presets.length === 0
                text: qsTr("No presets yet: use Save Preset… in the wrench menu.")
                color: Style.textDim
                font.pixelSize: Style.small
                renderType: Text.NativeRendering
            }
        }
        RowLayout {
            PButton { text: qsTr("Apply"); enabled: dialog.picked >= 0; onClicked: dialog.apply(dialog.picked) }
            PButton {
                text: qsTr("Rename…")
                enabled: dialog.picked >= 0
                onClicked: { const i = dialog.picked; prompt.ask(qsTr("Rename Preset"), dialog.presets[i].name, (name) => dialog.rename(i, name)) }
            }
            PButton { text: qsTr("Delete"); enabled: dialog.picked >= 0; onClicked: dialog.remove(dialog.picked) }
        }
    }
    buttons: PButton { text: qsTr("Close"); primary: true; onClicked: dialog.close() }
}
