import QtQuick
import QtQuick.Layouts

// Customize Video Header / Customize Audio Header: which buttons the track
// headers carry and in what order. Tick a button to show it, move it with
// the arrows; OK keeps the row in Preferences, Reset Layout brings back
// the default one.
PDialog {
    id: dialog
    title: video ? qsTr("Customize Video Header") : qsTr("Customize Audio Header")
    width: 420
    property bool video: true
    property var draft: []   // [{id, on}] in order
    property int picked: -1
    readonly property string prefKey: video ? "timelineVideoHeader" : "timelineAudioHeader"
    readonly property var catalog: video
        ? ["syncLock", "lock", "output", "keyframes", "prevKey", "addKey", "nextKey", "name"]
        : ["syncLock", "lock", "mute", "solo", "voiceOver", "keyframes", "prevKey", "addKey", "nextKey", "name", "volume", "pan", "meter"]
    function label(id) {
        return ({ syncLock: qsTr("Toggle Sync Lock"), lock: qsTr("Toggle Track Lock"), output: qsTr("Toggle Track Output"),
                  mute: qsTr("Mute Track"), solo: qsTr("Solo Track"), voiceOver: qsTr("Voice-over Record"),
                  keyframes: qsTr("Track Keyframes"), prevKey: qsTr("Go to Previous Keyframe"), addKey: qsTr("Add-Remove Keyframe"),
                  nextKey: qsTr("Go to Next Keyframe"), name: qsTr("Track Name"), volume: qsTr("Track Volume"),
                  pan: qsTr("Left/Right Balance"), meter: qsTr("Track Meter") })[id] || id
    }
    function load(list) {
        const shown = list.filter(id => catalog.indexOf(id) >= 0)
        draft = shown.map(id => ({ id: id, on: true })).concat(catalog.filter(id => shown.indexOf(id) < 0).map(id => ({ id: id, on: false })))
        picked = -1
    }
    function openFor(isVideo) {
        video = isVideo
        load(prefs[prefKey] || [])
        open()
    }
    function toggle(index) {
        const next = draft.slice()
        next[index] = { id: next[index].id, on: !next[index].on }
        draft = next
        picked = index
    }
    function move(index, by) {
        const to = index + by
        if (index < 0 || to < 0 || to >= draft.length)
            return
        const next = draft.slice()
        const [item] = next.splice(index, 1)
        next.splice(to, 0, item)
        draft = next
        picked = to
    }
    function apply() {
        prefs.set(prefKey, draft.filter(b => b.on).map(b => b.id))
        close()
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(360, list.contentHeight + 2)
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                WheelScroller {}
                id: list
                anchors.fill: parent
                anchors.margins: 1
                clip: true
                model: dialog.draft
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    height: 26
                    color: index === dialog.picked ? Qt.alpha(Style.accent, 0.35) : "transparent"
                    PCheckBox {
                        anchors.verticalCenter: parent.verticalCenter
                        x: 6
                        checked: modelData.on
                        text: dialog.label(modelData.id)
                        onToggled: dialog.toggle(index)
                    }
                    MouseArea { anchors.fill: parent; z: -1; onClicked: dialog.picked = index }
                }
            }
        }
        RowLayout {
            PButton { text: qsTr("Move Up"); enabled: dialog.picked > 0; onClicked: dialog.move(dialog.picked, -1) }
            PButton { text: qsTr("Move Down"); enabled: dialog.picked >= 0 && dialog.picked < dialog.draft.length - 1; onClicked: dialog.move(dialog.picked, 1) }
            Item { Layout.fillWidth: true }
            PButton { text: qsTr("Reset Layout"); onClicked: dialog.load(prefs.defaultValue(dialog.prefKey)) }
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
