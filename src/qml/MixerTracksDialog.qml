import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Audio Track Mixer's Show/Hide Tracks (Ctrl+Alt+T): which strips the
// mixer shows for this sequence. A hidden track still plays; only its strip
// goes. Kept in Preferences as "sequence:label" so it lasts between runs.
PDialog {
    id: dialog
    title: qsTr("Show/Hide Tracks")
    width: 360
    bodyHeight: 340
    property var rows: []
    property var hidden: []

    function keyFor(label) { return timeline.activeSequence + ":" + label }
    function open() {
        const list = timeline.tracks.filter(t => !t.video).map(t => ({ label: t.name, text: t.name + "  " + t.label }))
        for (const s of timeline.submixes)
            list.push({ label: s.label, text: s.label + "  " + s.name })
        rows = list
        const saved = prefs.audioMixerHidden
        hidden = saved ? Array.from(saved) : []
        visible = true
    }
    function setShown(label, shown) {
        const key = keyFor(label)
        const next = hidden.filter(k => k !== key)
        if (!shown)
            next.push(key)
        hidden = next
    }
    function setAll(shown) {
        let next = hidden.filter(k => !rows.some(r => keyFor(r.label) === k))
        if (!shown)
            next = next.concat(rows.map(r => keyFor(r.label)))
        hidden = next
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 8
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                WheelScroller {}
                objectName: "mixerTrackList"
                anchors.fill: parent
                anchors.margins: 4
                clip: true
                model: dialog.rows
                ScrollBar.vertical: PScrollBar {}
                delegate: PCheckBox {
                    required property var modelData
                    height: 24
                    text: modelData.text
                    checked: !dialog.hidden.includes(dialog.keyFor(modelData.label))
                    onToggled: dialog.setShown(modelData.label, checked)
                }
            }
        }
        RowLayout {
            spacing: 8
            PButton { text: qsTr("Show All"); onClicked: dialog.setAll(true) }
            PButton { text: qsTr("Hide All"); onClicked: dialog.setAll(false) }
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { objectName: "mixerTracksOk"; text: qsTr("OK"); primary: true; onClicked: { prefs.set("audioMixerHidden", dialog.hidden); dialog.close() } }
    ]
}
