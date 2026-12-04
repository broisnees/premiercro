import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import A1Edit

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

    // Caption rows keyed on the caption's id: editing one caption updates
    // its own row, so the others keep their text field, caret and scroll
    // position. Hidden, the list only notes that it's behind and catches up
    // when shown.
    KeyedListModel { id: captionRows; keyProperty: "id" }
    property bool captionsStale: true
    function refreshCaptions() {
        if (!list.visible) {
            captionsStale = true
            return
        }
        captionsStale = false
        captionRows.values = timeline.captions
    }
    Connections { target: timeline; function onCaptionsChanged() { panel.refreshCaptions() } }
    // Transcript lines keyed on their start frame: fixing a word or a new
    // pause updates the lines it touches instead of rebuilding the list.
    KeyedListModel { id: transcriptRows; keyProperty: "start"; values: transcriptView.shown }

    // Premiere's Text panel tabs: Transcript, then Captions.
    property int tab: 1
    // Delete in the Text panel: the transcript words picked, cut.
    function cutTranscriptSelection() { return tab === 0 && transcriptView.cutSelection() }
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
        Connections { target: timeline; function onChanged() { if (transcriptView.visible) transcriptView.stamp++ } }
        onVisibleChanged: if (visible) stamp++
        Connections { target: transcriptTools; function onSpeakersChanged() { transcriptView.stamp++ } }
        id: transcriptView
        objectName: "transcriptView"
        readonly property var lines: { transcriptView.stamp; transcriber.revision; return panel.tab === 0 ? transcriber.sequenceTranscript() : [] }
        // Pauses at least this long show as […] where they fall.
        readonly property real pauseSeconds: prefs.transcriptPauseSeconds || 1
        readonly property var pauseList: { transcriptView.stamp; transcriber.revision; return panel.tab === 0 ? transcriber.pauses(pauseSeconds) : [] }
        readonly property var pauseEnds: { const m = {}; for (const p of pauseList) m[p.end] = p; return m }
        readonly property int fillerCount: lines.reduce((n, l) => n + (l.words || []).filter(w => w.filler).length, 0)
        // Earlier takes of a sentence said again: struck through, and
        // "takes" lists only the lines they're in.
        readonly property var takes: { transcriptView.stamp; transcriber.revision; return panel.tab === 0 && lines.length ? transcriptTools.repeatedTakes(0.6) : [] }
        function inTake(frame) { return takes.some(t => frame >= t.start && frame < t.end) }
        // Words whisper wasn't sure of: underlined, click to fix.
        readonly property real unsure: 0.5
        // Filter: "" all, "fillers" lines with filler words, "pauses" lines
        // after or with a pause.
        property string filter: ""
        function hasPause(line) {
            if (pauseEnds[line.start] !== undefined)
                return true
            return (line.words || []).some(w => pauseEnds[w.start] !== undefined)
        }
        readonly property var shown: lines.filter(l => (search.text === "" || l.text.toLowerCase().includes(search.text.toLowerCase()))
                                                        && (filter === "" || (filter === "fillers" ? (l.words || []).some(w => w.filler)
                                                                             : filter === "takes" ? (l.words || []).some(w => inTake(w.start)) : hasPause(l))))
        function fixWord(link) {
            const parts = link.split(":")
            const line = lines[parseInt(parts[1])]
            const word = line ? (line.words || [])[parseInt(parts[2])] : null
            if (!word)
                return
            const all = transcriptTools.words()
            const index = all.findIndex(w => w.start === word.start && w.text === word.text)
            prompt.ask(qsTr("Fix Word"), word.text.trim(), (text) => {
                if (text.trim() !== "" && index >= 0)
                    transcriptTools.fixWord(index, text.trim())
            })
        }
        // Text-based editing: words picked in the transcript (click, drag,
        // Shift+click), by their index in transcriptTools.words(); Delete
        // ripple-cuts them from the sequence.
        readonly property var allWords: { transcriptView.stamp; transcriber.revision; return panel.tab === 0 ? transcriptTools.words() : [] }
        // "line:k" (a line's k-th word) -> index in allWords.
        readonly property var wordIndex: {
            const map = {}, seen = {}
            for (let i = 0; i < allWords.length; ++i) {
                const w = allWords[i]
                const k = seen[w.line] || 0
                seen[w.line] = k + 1
                map[w.line + ":" + k] = i
            }
            return map
        }
        property int selAnchor: -1
        property int selEnd: -1
        readonly property int selFrom: Math.min(selAnchor, selEnd)
        readonly property int selTo: Math.max(selAnchor, selEnd)
        readonly property int selCount: selAnchor < 0 ? 0 : selTo - selFrom + 1
        onAllWordsChanged: { selAnchor = -1; selEnd = -1 }
        function pickWord(index, extend) {
            if (index < 0) {
                selAnchor = selEnd = -1
                return
            }
            if (!extend || selAnchor < 0)
                selAnchor = index
            selEnd = index
        }
        function cutSelection() {
            if (selCount === 0)
                return false
            const from = selFrom, to = selTo
            selAnchor = selEnd = -1
            return transcriptTools.cutWords(from, to)
        }
        // Search scope: this sequence's lines, or every file's transcript.
        property bool searchMedia: false
        readonly property var mediaHits: { transcriber.revision; mediaPool.revision; return panel.visible && panel.tab === 0 && searchMedia && search.text.trim() !== ""
                                           ? transcriptTools.searchMedia(search.text, mediaPool.paths()) : [] }
        function openHit(hit) {
            session.loadSource(hit.path)
            Ui.activeMonitor = "source"
            Ui.activePanel = "source"
            Ui.showSourceTab()
            Qt.callLater(() => source.seek(Math.round(hit.start * (source.fps || 30))))
        }
        function escaped(text) { return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;") }
        // A line as rich text: filler words marked, pauses as […].
        function richText(line) {
            const words = line.words || []
            if (words.length === 0)
                return escaped(line.text)
            const marked = filter === "fillers"
            const pauseColor = filter === "pauses" ? "#e3b65a" : Style.textFaint
            const lineIndex = lines.findIndex(l => l.start === line.start && l.text === line.text)
            let out = ""
            for (let k = 0; k < words.length; ++k) {
                const w = words[k]
                if (pauseEnds[w.start] !== undefined)
                    out += "<font color='" + pauseColor + "'>[…]</font> "
                let text = w.filler ? "<font color='" + (marked ? "#ffb347" : Style.textDim) + "'>" + (marked ? "<u>" : "") + escaped(w.text) + (marked ? "</u>" : "") + "</font>"
                                    : escaped(w.text)
                const global = wordIndex[lineIndex + ":" + k]
                if (global !== undefined && selCount > 0 && global >= selFrom && global <= selTo)
                    text = "<font color='" + Style.accent + "'><u>" + text + "</u></font>"
                if (w.p !== undefined && w.p < unsure)
                    text = "<a href='w:" + lineIndex + ":" + k + "'><font color='#e3b65a'>" + text + "</font></a>"
                else
                    text = "<a href='s:" + lineIndex + ":" + k + "'>" + text + "</a>"
                if (takes.length && inTake(w.start))
                    text = "<s><font color='" + (filter === "takes" ? "#e5484d" : Style.textDim) + "'>" + text + "</font></s>"
                out += text + " "
            }
            return out.trim()
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            PTextField {
                id: search
                objectName: "transcriptSearch"
                Layout.fillWidth: true
                placeholderText: transcriptView.searchMedia ? qsTr("Search every clip's transcript") : qsTr("Search the transcript")
            }
            PComboBox {
                objectName: "transcriptSearchScope"
                Layout.preferredWidth: 130
                model: [qsTr("This Sequence"), qsTr("All Media")]
                currentIndex: transcriptView.searchMedia ? 1 : 0
                onActivated: (index) => transcriptView.searchMedia = index === 1
            }
            PButton {
                objectName: "transcriptCut"
                visible: transcriptView.selCount > 0
                text: qsTr("Delete %n Word(s)", "", transcriptView.selCount)
                onClicked: transcriptView.cutSelection()
            }
            PButton {
                objectName: "transcribeSequence"
                text: transcriber.busy ? qsTr("Transcribing %1%").arg(Math.round(transcriber.progress * 100)) : qsTr("Transcribe")
                enabled: !transcriber.busy
                onClicked: {
                    if (transcribeScope.currentIndex === 0)
                        Ui.run("captions.transcribe")
                    else if (transcriptTools.transcribeScope(transcribeScope.currentIndex === 1 ? "inout" : "selection") === 0)
                        Ui.toast(qsTr("Nothing new to transcribe there"))
                }
            }
            // What Transcribe covers: the sequence, In to Out, or the
            // selected clips' media.
            PComboBox {
                id: transcribeScope
                objectName: "transcribeScope"
                Layout.preferredWidth: 104
                model: [qsTr("Sequence"), qsTr("In to Out"), qsTr("Selected Clips")]
            }
            PButton { text: qsTr("Create Captions"); enabled: transcriptView.lines.length > 0; onClicked: { Ui.run("captions.fromTranscript"); panel.tab = 1 } }
            PButton { objectName: "alignScriptButton"; text: qsTr("Align Script…"); enabled: transcriptView.lines.length > 0; onClicked: Ui.run("captions.alignScript") }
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
                objectName: "takesFilter"
                compact: true
                visible: transcriptView.takes.length > 0 || transcriptView.filter === "takes"
                text: qsTr("Repeated Takes (%1)").arg(transcriptView.takes.length)
                primary: transcriptView.filter === "takes"
                onClicked: transcriptView.filter = transcriptView.filter === "takes" ? "" : "takes"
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
                text: transcriptView.filter === "fillers" ? qsTr("Delete All Filler Words")
                    : transcriptView.filter === "takes" ? qsTr("Delete Earlier Takes") : qsTr("Delete All Pauses")
                enabled: transcriptView.filter === "fillers" ? transcriptView.fillerCount > 0
                    : transcriptView.filter === "takes" ? transcriptView.takes.length > 0 : transcriptView.pauseList.length > 0
                onClicked: {
                    if (transcriptView.filter === "takes") {
                        const r = agentBridge.run("transcript.removeTakes", {})
                        Ui.toast(r.ok ? qsTr("Deleted %n take(s)", "", r.result.removed || 0) : r.error)
                        return
                    }
                    const n = transcriptView.filter === "fillers" ? transcriber.deleteFillerWords()
                                                                  : transcriber.deletePauses(transcriptView.pauseSeconds)
                    Ui.toast(transcriptView.filter === "fillers" ? qsTr("Deleted %n filler word(s)", "", n) : qsTr("Deleted %n pause(s)", "", n))
                }
            }
        }
        // Silence remover: finds quiet stretches in the mix, shows them in
        // red on the timeline, then ripple-deletes them in one undo step.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            Layout.bottomMargin: 4
            spacing: 6
            // Names and jargon whisper should spell right, saved with the project.
            PTextField {
                objectName: "transcriptVocabulary"
                Layout.preferredWidth: 150
                placeholderText: qsTr("Vocabulary: names, terms")
                text: project.settings.transcriptVocabulary || ""
                onEditingFinished: if (text !== (project.settings.transcriptVocabulary || "")) project.setSettings({ transcriptVocabulary: text })
            }
            Text { text: qsTr("Silence below"); color: Style.textDim; font.pixelSize: Style.small }
            PTextField {
                id: silenceDb
                objectName: "silenceDb"
                Layout.preferredWidth: 40
                text: "-45"
                horizontalAlignment: TextInput.AlignRight
                validator: DoubleValidator { bottom: -90; top: 0; decimals: 0 }
            }
            Text { text: qsTr("dB for"); color: Style.textDim; font.pixelSize: Style.small }
            PTextField {
                id: silenceSeconds
                objectName: "silenceSeconds"
                Layout.preferredWidth: 34
                text: "0.5"
                horizontalAlignment: TextInput.AlignRight
                validator: DoubleValidator { bottom: 0.05; top: 60; decimals: 2 }
            }
            Text { text: qsTr("s"); color: Style.textDim; font.pixelSize: Style.small }
            PButton {
                objectName: "findSilences"
                compact: true
                text: qsTr("Find Silences")
                enabled: timeline.duration > 0
                onClicked: {
                    const ranges = transcriptTools.silences(parseFloat(silenceDb.text) || -45, parseFloat(silenceSeconds.text) || 0.5, 0.1)
                    transcriptTools.setPreview(ranges, "silence")
                    if (ranges.length === 0)
                        Ui.toast(qsTr("No silences that long"))
                }
            }
            Item { Layout.fillWidth: true }
            PButton {
                objectName: "applyCutPreview"
                compact: true
                visible: (transcriptTools ? transcriptTools.previewRanges.length : 0) > 0
                text: qsTr("Delete %n Silence(s)", "", (transcriptTools ? transcriptTools.previewRanges.length : 0))
                onClicked: Ui.toast(qsTr("Deleted %n silence(s)", "", transcriptTools.applyPreview()))
            }
            IconButton {
                visible: (transcriptTools ? transcriptTools.previewRanges.length : 0) > 0
                icon: "close"
                iconSize: 10
                tip: qsTr("Clear Preview")
                onClicked: transcriptTools.clearPreview()
            }
        }
        // All Media: the lines in every clip's transcript that match; click
        // one to open its clip in the Source monitor at that moment.
        ListView {
            id: mediaHitList
            objectName: "transcriptMediaHits"
            visible: transcriptView.searchMedia && search.text.trim() !== ""
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: transcriptView.mediaHits
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width
                height: hitText.contentHeight + 30
                color: hitMouse.containsMouse ? Style.hover : "transparent"
                Text {
                    x: 10
                    y: 6
                    text: parent.modelData.path.split("/").pop() + "   " + timeline.timecode(Math.round(parent.modelData.start * timeline.fps))
                    color: Style.textDim
                    font.pixelSize: Style.small
                    font.features: { "tnum": 1 }
                }
                Text {
                    id: hitText
                    x: 10
                    y: 22
                    width: parent.width - 20
                    text: parent.modelData.text
                    wrapMode: Text.Wrap
                    color: Style.text
                    font.family: Style.font
                    font.pixelSize: Style.body + 1
                }
                MouseArea { id: hitMouse; anchors.fill: parent; hoverEnabled: true; onClicked: transcriptView.openHit(parent.modelData) }
            }
            Text {
                anchors.centerIn: parent
                visible: mediaHitList.count === 0
                text: qsTr("No transcript in the project says that.")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
        ListView {
            WheelScroller {}
            id: transcriptList
            visible: !mediaHitList.visible
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: transcriptRows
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
                    text: { transcriptView.stamp; return transcriptTools.speakerName(line.modelData.speaker || 1) + "   " + timeline.timecode(line.modelData.start) }
                    color: Style.textDim
                    // Click the name to rename the speaker everywhere.
                    MouseArea {
                        width: parent.width
                        height: parent.height
                        cursorShape: Qt.PointingHandCursor
                        onClicked: prompt.ask(qsTr("Rename Speaker"), transcriptTools.speakerName(line.modelData.speaker || 1),
                                              (text) => transcriptTools.renameSpeaker(line.modelData.speaker || 1, text.trim()))
                    }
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
                    linkColor: color
                    wrapMode: Text.Wrap
                    color: line.live ? Style.strong : Style.text
                    // Click a word to go to it and pick it, drag or
                    // Shift+click to pick more; an unsure (amber) word
                    // clicked opens Fix Word.
                    MouseArea {
                        anchors.fill: parent
                        property bool dragged: false
                        function wordAt(x, y) {
                            const link = words.linkAt(x, y)
                            if (link === "")
                                return { link: "", index: -1 }
                            const parts = link.split(":")
                            const index = transcriptView.wordIndex[parts[1] + ":" + parts[2]]
                            return { link: link, index: index === undefined ? -1 : index }
                        }
                        onPressed: (mouse) => {
                            Ui.activePanel = "text"
                            dragged = false
                            const hit = wordAt(mouse.x, mouse.y)
                            if (hit.index < 0) {
                                transcriptView.pickWord(-1, false)
                                program.seek(line.modelData.start)
                                return
                            }
                            transcriptView.pickWord(hit.index, (mouse.modifiers & Qt.ShiftModifier) !== 0)
                        }
                        onPositionChanged: (mouse) => {
                            const hit = wordAt(mouse.x, mouse.y)
                            if (pressed && hit.index >= 0 && hit.index !== transcriptView.selEnd) {
                                dragged = true
                                transcriptView.pickWord(hit.index, true)
                            }
                        }
                        onClicked: (mouse) => {
                            const hit = wordAt(mouse.x, mouse.y)
                            if (hit.index < 0 || dragged || (mouse.modifiers & Qt.ShiftModifier))
                                return
                            const w = transcriptView.allWords[hit.index]
                            if (w)
                                program.seek(w.start)
                            if (hit.link.startsWith("w:"))
                                transcriptView.fixWord(hit.link)
                        }
                    }
                    font.family: Style.font
                    font.pixelSize: Style.body + 1
                }
                MouseArea { z: -1; anchors.fill: parent; onClicked: program.seek(line.modelData.start) }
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
                    : transcriptView.filter === "takes" ? qsTr("No repeated takes.")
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
            model: captionRows
            onVisibleChanged: if (visible && panel.captionsStale) panel.refreshCaptions()
            Component.onCompleted: panel.refreshCaptions()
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
                    objectName: "captionText"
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
