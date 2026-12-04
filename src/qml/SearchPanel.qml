import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import A1Edit

// Search: one field over the open project, as Premiere's Search panel.
// Media and sequences in the project, the open sequence's clips and the
// effects on them, and its markers; pick a scope to narrow it. A result
// opens where it lives: media in the Source Monitor, a sequence in the
// timeline, a clip or effect selected at the playhead, a marker jumped to.
// It searches only while shown, a moment after typing stops, and catches
// up with edits made while it was hidden.
Rectangle {
    id: panel
    color: Style.panel

    property string query: ""
    property int scope: 0 // 0 everything, 1 media, 2 sequences, 3 clips, 4 effects, 5 markers
    readonly property var scopes: [qsTr("Everything"), qsTr("Media"), qsTr("Sequences"), qsTr("Clips"), qsTr("Effects"), qsTr("Markers")]
    property var results: []
    property bool stale: false
    // A result list stays short enough to read; the field narrows it.
    readonly property int perKind: 60

    function refresh() {
        if (!visible) {
            stale = true
            return
        }
        stale = false
        const q = query.trim().toLowerCase()
        if (q === "") {
            results = []
            return
        }
        const out = []
        const has = (text) => String(text || "").toLowerCase().includes(q)
        const want = (kind) => scope === 0 || scope === kind
        if (want(1)) {
            let n = 0
            for (const item of projectPanel.allItems) {
                if (item.isBin || item.isSequence || item.isSearchBin || !has(item.name))
                    continue
                out.push({ kind: "media", icon: "film", name: item.name, detail: item.durationText || "", item: item })
                if (++n >= perKind)
                    break
            }
        }
        if (want(2)) {
            let n = 0
            for (const seq of timeline.sequences) {
                if (!has(seq.name))
                    continue
                out.push({ kind: "sequence", icon: "sequence", name: seq.name, detail: qsTr("Sequence"), id: seq.id })
                if (++n >= perKind)
                    break
            }
        }
        if (want(3) || want(4)) {
            let clips = 0, effects = 0
            for (const clip of timeline.clipSummaries()) {
                if (want(3) && clips < perKind && has(clip.name)) {
                    out.push({ kind: "clip", icon: clip.video ? "film" : "speaker", name: clip.name,
                               detail: timeline.timecode(clip.start), id: clip.id, frame: clip.start })
                    ++clips
                }
                if (want(4) && effects < perKind)
                    for (const name of clip.effects)
                        if (has(name)) {
                            out.push({ kind: "effect", icon: "fx", name: name, detail: qsTr("on %1").arg(clip.name), id: clip.id, frame: clip.start })
                            ++effects
                            break
                        }
            }
        }
        if (want(5)) {
            let n = 0
            for (const marker of timeline.markers) {
                if (!has(marker.name) && !has(marker.comment))
                    continue
                out.push({ kind: "marker", icon: "marker", name: marker.name || qsTr("Marker"), detail: marker.timecode, frame: marker.frame })
                if (++n >= perKind)
                    break
            }
        }
        results = out
    }
    function open(result) {
        if (!result)
            return
        if (result.kind === "media") {
            session.loadSource(result.item.mediaPath || result.item.path)
            Ui.activeMonitor = "source"
            Ui.showSourceTab()
        } else if (result.kind === "sequence") {
            timeline.openSequence(result.id)
            Ui.activePanel = "timeline"
        } else if (result.kind === "marker") {
            program.seek(result.frame)
            Ui.activeMonitor = "program"
        } else {
            timeline.selectIds([result.id])
            if (program.position < result.frame)
                program.seek(result.frame)
            Ui.activePanel = "timeline"
            if (result.kind === "effect")
                Ui.effectControlsRequested()
        }
    }

    function focusField() { field.forceActiveFocus(); field.selectAll() }
    Timer { id: typing; interval: 140; onTriggered: panel.refresh() }
    onQueryChanged: typing.restart()
    onScopeChanged: refresh()
    onVisibleChanged: if (visible && stale) refresh()
    Connections {
        target: timeline
        function onStateChanged() { if (panel.query !== "") typing.restart() }
        function onMarkersChanged() { if (panel.query !== "") typing.restart() }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            PComboBox {
                objectName: "searchScope"
                Layout.preferredWidth: 118
                model: panel.scopes
                onActivated: (index) => panel.scope = index
            }
            PTextField {
                id: field
                objectName: "searchField"
                Layout.fillWidth: true
                placeholderText: qsTr("Search the open project")
                leftPadding: 26
                onTextChanged: panel.query = text
                Keys.onReturnPressed: panel.open(panel.results[list.currentIndex >= 0 ? list.currentIndex : 0])
                Keys.onDownPressed: list.incrementCurrentIndex()
                Keys.onUpPressed: list.decrementCurrentIndex()
                Keys.onEscapePressed: text = ""
                Icon { x: 8; anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 13; color: Style.textDim }
            }
        }

        ListView {
            id: list
            objectName: "searchResults"
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: panel.results
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            highlightMoveDuration: 0
            section.property: "kind"
            section.delegate: Text {
                required property string section
                width: ListView.view.width
                height: 24
                verticalAlignment: Text.AlignBottom
                bottomPadding: 3
                leftPadding: 4
                text: ({ media: qsTr("Media"), sequence: qsTr("Sequences"), clip: qsTr("Clips"), effect: qsTr("Effects"), marker: qsTr("Markers") })[section] || section
                color: Style.textFaint
                font.pixelSize: Style.small
                font.weight: Font.DemiBold
            }
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                width: ListView.view.width
                height: 30
                radius: 5
                color: rowMouse.pressed ? Style.pressed : (rowMouse.containsMouse || ListView.isCurrentItem) ? Style.hover : "transparent"
                Icon { id: rowIcon; x: 8; anchors.verticalCenter: parent.verticalCenter; name: row.modelData.icon; size: 14; color: Style.textDim }
                Text {
                    anchors.left: rowIcon.right
                    anchors.leftMargin: 8
                    anchors.right: rowDetail.left
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.modelData.name
                    color: Style.strong
                    font.pixelSize: Style.body
                    elide: Text.ElideRight
                }
                Text {
                    id: rowDetail
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(implicitWidth, row.width * 0.45)
                    horizontalAlignment: Text.AlignRight
                    text: row.modelData.detail
                    color: Style.textFaint
                    font.pixelSize: Style.small
                    elide: Text.ElideLeft
                }
                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: { list.currentIndex = row.index; panel.open(row.modelData) }
                }
            }

            // Before typing, and when nothing matches.
            Column {
                anchors.centerIn: parent
                anchors.verticalCenterOffset: -parent.height * 0.1
                spacing: 8
                visible: list.count === 0
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 48; height: 48; radius: 12
                    color: Style.gray(0.15)
                    border.color: Style.gray(0.22)
                    Icon { anchors.centerIn: parent; name: "search"; size: 20; color: Style.textDim }
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: panel.query.trim() === "" ? qsTr("Search media, sequences, clips, effects and markers") : qsTr("Nothing matches “%1”.").arg(panel.query.trim())
                    color: Style.textDim
                    font.pixelSize: Style.body
                }
            }
        }
    }
}
