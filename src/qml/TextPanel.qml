import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Text panel, Captions tab: every caption on the sequence in
// time order, its text edited in place. Click a row to go to it; the row
// under the playhead is highlighted as it plays.
Item {
    id: panel
    property int editing: 0
    property alias styleEditor: styleEditor

    Connections {
        target: Ui
        function onCaptionEditRequested(id) {
            panel.tab = 1
            panel.editing = id
            const index = timeline.captions.findIndex(c => c.id === id)
            if (index >= 0)
                list.positionViewAtIndex(index, ListView.Contain)
        }
    }

    // Premiere's Text panel tabs: Transcript, then Captions.
    property int tab: 1
    SettingsTabs {
        id: tabs
        x: 8
        y: 4
        labels: [qsTr("Transcript"), qsTr("Captions")]
        current: panel.tab
        onPicked: (index) => panel.tab = index
    }

    // ---- Transcript: the sequence's speech, from Transcribe Sequence ----
    ColumnLayout {
        anchors { fill: parent; topMargin: tabs.height + 8 }
        visible: panel.tab === 0
        spacing: 0
        // Recomputed when a transcript arrives or the sequence changes.
        property int stamp: 0
        Connections { target: timeline; function onChanged() { transcriptView.stamp++ } }
        id: transcriptView
        readonly property var lines: { transcriptView.stamp; transcriber.revision; return panel.tab === 0 ? transcriber.sequenceTranscript() : [] }
        // Pauses at least this long show as […] where they fall.
        readonly property real pauseSeconds: prefs.transcriptPauseSeconds || 1
        readonly property var pauseList: { transcriptView.stamp; transcriber.revision; return panel.tab === 0 ? transcriber.pauses(pauseSeconds) : [] }
        readonly property var pauseEnds: { const m = {}; for (const p of pauseList) m[p.end] = p; return m }
        readonly property int fillerCount: lines.reduce((n, l) => n + (l.words || []).filter(w => w.filler).length, 0)
        // Filter: "" all, "fillers" lines with filler words, "pauses" lines
        // after or with a pause.
        property string filter: ""
        function hasPause(line) {
            if (pauseEnds[line.start] !== undefined)
                return true
            return (line.words || []).some(w => pauseEnds[w.start] !== undefined)
        }
        readonly property var shown: lines.filter(l => (search.text === "" || l.text.toLowerCase().includes(search.text.toLowerCase()))
                                                        && (filter === "" || (filter === "fillers" ? (l.words || []).some(w => w.filler) : hasPause(l))))
        function escaped(text) { return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;") }
        // A line as rich text: filler words marked, pauses as […].
        function richText(line) {
            const words = line.words || []
            if (words.length === 0)
                return escaped(line.text)
            const marked = filter === "fillers"
            const pauseColor = filter === "pauses" ? "#e3b65a" : Style.textFaint
            let out = ""
            for (const w of words) {
                if (pauseEnds[w.start] !== undefined)
                    out += "<font color='" + pauseColor + "'>[…]</font> "
                out += w.filler ? "<font color='" + (marked ? "#ffb347" : Style.textDim) + "'>" + (marked ? "<u>" : "") + escaped(w.text) + (marked ? "</u>" : "") + "</font> "
                                : escaped(w.text) + " "
            }
            return out.trim()
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            PTextField { id: search; Layout.fillWidth: true; placeholderText: qsTr("Search the transcript") }
            PButton {
                objectName: "transcribeSequence"
                text: transcriber.busy ? qsTr("Transcribing %1%").arg(Math.round(transcriber.progress * 100)) : qsTr("Transcribe")
                enabled: !transcriber.busy
                onClicked: Ui.run("captions.transcribe")
            }
            PButton { text: qsTr("Create Captions"); enabled: transcriptView.lines.length > 0; onClicked: { Ui.run("captions.fromTranscript"); panel.tab = 1 } }
        }
        // Text-based editing: filler words and pauses, found, shown and
        // deleted from the sequence in one go.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            Layout.bottomMargin: 4
            visible: transcriptView.lines.length > 0
            spacing: 6
            PButton {
                objectName: "fillerFilter"
                compact: true
                text: qsTr("Filler Words (%1)").arg(transcriptView.fillerCount)
                primary: transcriptView.filter === "fillers"
                onClicked: transcriptView.filter = transcriptView.filter === "fillers" ? "" : "fillers"
            }
            PButton {
                objectName: "pauseFilter"
                compact: true
                text: qsTr("Pauses (%1)").arg(transcriptView.pauseList.length)
                primary: transcriptView.filter === "pauses"
                onClicked: transcriptView.filter = transcriptView.filter === "pauses" ? "" : "pauses"
            }
            Text { text: qsTr("longer than"); color: Style.textDim; font.pixelSize: Style.small }
            PTextField {
                objectName: "pauseSeconds"
                Layout.preferredWidth: 40
                text: String(transcriptView.pauseSeconds)
                horizontalAlignment: TextInput.AlignRight
                validator: DoubleValidator { bottom: 0.1; top: 60; decimals: 1 }
                onEditingFinished: prefs.set("transcriptPauseSeconds", Math.max(0.1, Math.min(60, parseFloat(text) || 1)))
            }
            Text { text: qsTr("s"); color: Style.textDim; font.pixelSize: Style.small }
            Item { Layout.fillWidth: true }
            PButton {
                objectName: "deleteFiltered"
                visible: transcriptView.filter !== ""
                compact: true
                text: transcriptView.filter === "fillers" ? qsTr("Delete All Filler Words") : qsTr("Delete All Pauses")
                enabled: transcriptView.filter === "fillers" ? transcriptView.fillerCount > 0 : transcriptView.pauseList.length > 0
                onClicked: {
                    const n = transcriptView.filter === "fillers" ? transcriber.deleteFillerWords()
                                                                  : transcriber.deletePauses(transcriptView.pauseSeconds)
                    Ui.toast(transcriptView.filter === "fillers" ? qsTr("Deleted %n filler word(s)", "", n) : qsTr("Deleted %n pause(s)", "", n))
                }
            }
        }
        ListView {
            WheelScroller {}
            id: transcriptList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: transcriptView.shown
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: line
                required property var modelData
                required property int index
                readonly property bool live: program.position >= modelData.start && program.position < modelData.end
                width: ListView.view.width
                height: words.contentHeight + 30
                color: live ? Qt.alpha(Style.accent, 0.14) : "transparent"
                Text {
                    x: 10
                    y: 6
                    text: qsTr("Speaker %1").arg(line.modelData.speaker || 1) + "   " + timeline.timecode(line.modelData.start)
                    color: Style.textDim
                    font.pixelSize: Style.small
                    font.features: { "tnum": 1 }
                }
                Text {
                    id: words
                    x: 10
                    y: 22
                    width: parent.width - 20
                    text: transcriptView.richText(line.modelData)
                    textFormat: Text.StyledText
                    wrapMode: Text.Wrap
                    color: line.live ? Style.strong : Style.text
                    font.family: Style.font
                    font.pixelSize: Style.body + 1
                }
                MouseArea { anchors.fill: parent; onClicked: program.seek(line.modelData.start) }
            }
            Text {
                anchors.centerIn: parent
                visible: transcriptList.count === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: transcriber.busy ? qsTr("Transcribing %1…").arg(transcriber.current.split("/").pop())
                    : transcriber.engine === "" ? qsTr("Transcription runs on this computer with whisper. Install whisper.cpp (whisper-cli) or OpenAI Whisper, then press Transcribe.")
                    : search.text !== "" ? qsTr("Nothing matches.")
                    : transcriptView.filter === "fillers" ? qsTr("No filler words.")
                    : transcriptView.filter === "pauses" ? qsTr("No pauses that long.")
                    : qsTr("No transcript yet. Transcribe makes one from the sequence's audio.")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
    }

    ColumnLayout {
        anchors { fill: parent; topMargin: tabs.height + 8 }
        visible: panel.tab === 1
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 4
            Text {
                Layout.fillWidth: true
                text: qsTr("Captions  ·  %n caption(s)", "", timeline.captions.length)
                color: Style.textDim
                font.pixelSize: Style.small
            }
            PCheckBox {
                text: qsTr("Show")
                checked: timeline.showCaptions
                onToggled: timeline.showCaptions = checked
            }
            IconButton { icon: "import"; tip: qsTr("Import Captions (SRT)"); onClicked: Ui.run("captions.import") }
            IconButton { icon: "exportArrow"; tip: qsTr("Export Captions (SRT)"); enabled: timeline.captions.length > 0; onClicked: Ui.run("captions.export") }
            IconButton { icon: "plus"; tip: qsTr("Add Caption at the Playhead"); onClicked: Ui.run("captions.add") }
        }
        CaptionStylePanel { id: styleEditor; Layout.fillWidth: true; Layout.bottomMargin: 4 }
        ListView {
            WheelScroller {}
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: timeline.captions
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property bool live: program.position >= modelData.start && program.position < modelData.start + modelData.duration
                width: ListView.view.width
                height: Math.max(44, field.contentHeight + 26)
                color: Ui.selectedCaption === modelData.id ? Style.selection : live ? Qt.alpha(Style.accent, 0.12) : index % 2 ? Style.panelAlt : "transparent"
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
                Column {
                    x: 8
                    y: 6
                    spacing: 2
                    Text { text: row.modelData.timecode; color: Style.textDim; font.pixelSize: Style.small; font.features: { "tnum": 1 } }
                    Text { text: row.modelData.endTimecode; color: Style.textFaint; font.pixelSize: Style.small; font.features: { "tnum": 1 } }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        Ui.selectedCaption = row.modelData.id
                        program.seek(row.modelData.start)
                    }
                }
                TextArea {
                    id: field
                    x: 96
                    y: 4
                    width: parent.width - x - 34
                    height: parent.height - 8
                    text: row.modelData.text
                    wrapMode: TextEdit.Wrap
                    color: Style.text
                    selectionColor: Style.selection
                    font.family: Style.font
                    font.pixelSize: Style.body
                    background: Rectangle {
                        color: field.activeFocus ? Style.field : "transparent"
                        border.color: field.activeFocus ? Style.accent : "transparent"
                        radius: Style.radius
                    }
                    Component.onCompleted: if (panel.editing === row.modelData.id) { forceActiveFocus(); selectAll() }
                    onActiveFocusChanged: {
                        if (activeFocus) {
                            Ui.selectedCaption = row.modelData.id
                            program.seek(row.modelData.start)
                        } else if (text !== row.modelData.text) {
                            timeline.setCaption(row.modelData.id, row.modelData.start, row.modelData.duration, text)
                        }
                    }
                    Keys.onShortcutOverride: (event) => { if (!(event.modifiers & Qt.ControlModifier) || event.key === Qt.Key_Z) event.accepted = event.key !== Qt.Key_Z }
                    Keys.onEscapePressed: focus = false
                    Connections {
                        target: panel
                        function onEditingChanged() {
                            if (panel.editing === row.modelData.id) {
                                field.forceActiveFocus()
                                field.selectAll()
                            }
                        }
                    }
                }
                IconButton {
                    anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                    icon: "trash"
                    iconSize: 11
                    tip: qsTr("Delete Caption")
                    onClicked: timeline.removeCaption(row.modelData.id)
                }
            }
            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("No captions yet. Add one at the playhead (+), or import a caption file (.srt, .vtt, .scc, .mcc, .stl or .xml).")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
    }
}
