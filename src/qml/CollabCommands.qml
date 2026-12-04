import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Productions, Team Projects, review notes and the Libraries panel: their
// commands, joined into Main.qml's registry like ScreenCommands', their
// messages, and the Team Project conflict dialog.
Item {
    id: collab
    required property var registry
    required property var toast
    required property var host // the main window: file choosers, unsaved-changes guard
    required property var prompt
    property alias conflictDialog: conflictDialog
    Component.onCompleted: Ui.collab = collab

    function chooseFolder(heading, done) {
        // Scripts (the UI tests) answer through Ui.transitionClipboard.
        if (scripted && Ui.transitionClipboard && Ui.transitionClipboard.folder !== undefined) {
            done(Ui.transitionClipboard.folder)
            return
        }
        host.chooseFolder(heading, done)
    }
    function chooseFile(save, heading, name, filterName, patterns, done) {
        if (scripted && Ui.transitionClipboard && Ui.transitionClipboard.file !== undefined) {
            done(Ui.transitionClipboard.file)
            return
        }
        host.chooseFile(save, heading, name, filterName, patterns, done)
    }
    function ask(heading, value, done) {
        if (scripted && Ui.transitionClipboard && Ui.transitionClipboard.answer !== undefined) {
            done(Ui.transitionClipboard.answer)
            return
        }
        prompt.ask(heading, value, done)
    }

    function newProduction() {
        host.guardUnsaved(() => chooseFolder(qsTr("Where to make the production"), (folder) =>
            ask(qsTr("New Production"), qsTr("Production"), (name) => {
                if (production.create(folder, name) !== "")
                    Ui.showPanel("production")
            })))
    }
    function shareProject() {
        if (project.path === "") {
            toast.show(qsTr("Save the project first, then share it."))
            return
        }
        chooseFolder(qsTr("Team folder (shared drive, NAS or synced folder)"), (folder) => {
            if (teamProject.shareProject(folder) !== "")
                Ui.showPanel("teamProject")
        })
    }
    function joinTeamProject() {
        host.guardUnsaved(() => chooseFolder(qsTr("The team project's .a1team folder"), (folder) => {
            const name = folder.replace(/\/+$/, "").split("/").pop().replace(/\.a1team$/, "")
            chooseFile(true, qsTr("Where to keep my copy"), name + ".a1edit", qsTr("A1Edit project"), ["*.a1edit"], (local) => {
                if (teamProject.join(folder, local))
                    Ui.showPanel("teamProject")
            })
        }))
    }
    function shareChanges() {
        ask(qsTr("Share My Changes: what did I change?"), "", (comment) => teamProject.shareChanges(comment))
    }
    function addNote() {
        ask(qsTr("Review note at %1").arg(timeline.timecode(Math.round(program.position))), "", (text) => {
            if (text.trim() === "")
                return
            const range = timeline.inPoint >= 0 && timeline.outPoint > timeline.inPoint
                          && program.position >= timeline.inPoint && program.position <= timeline.outPoint
            reviewNotes.add(text, range ? timeline.inPoint : Math.round(program.position), range ? timeline.outPoint : -1)
            Ui.showPanel("review")
        })
    }
    function jumpToNote(forward) {
        const frame = reviewNotes.nextNote(Math.round(program.position), forward)
        if (frame < 0)
            return
        program.seek(frame)
        const note = reviewNotes.current.find(n => n.frame === frame)
        if (note)
            reviewNotes.selected = note.id
    }
    function addSelectionToLibrary() {
        const ids = timeline.selection
        if (ids.length === 0) {
            toast.show(qsTr("Select a graphic or clip in the timeline to add it to the library."))
            return
        }
        let added = 0
        for (const id of ids)
            if (assetLibrary.addClip(id) !== "")
                ++added
        if (added > 0)
            Ui.showPanel("libraries")
    }

    readonly property var list: [
        { id: "file.newProduction", label: qsTr("New Production..."), category: qsTr("File"), keys: [], run: () => collab.newProduction() },
        { id: "file.openProduction", label: qsTr("Open Production..."), category: qsTr("File"), keys: [],
          run: () => host.guardUnsaved(() => chooseFolder(qsTr("Open a production folder"), (folder) => {
              if (production.openProduction(folder))
                  Ui.showPanel("production")
          })) },
        { id: "file.closeProduction", label: qsTr("Close Production"), category: qsTr("File"), keys: [], enabled: () => production.active,
          run: () => host.guardUnsaved(() => { project.newProject(); production.close() }) },
        { id: "team.share", label: qsTr("Share Project to Team Folder..."), category: qsTr("Team Project"), keys: [],
          enabled: () => !teamProject.shared, run: () => collab.shareProject() },
        { id: "team.join", label: qsTr("Join Team Project..."), category: qsTr("Team Project"), keys: [], run: () => collab.joinTeamProject() },
        { id: "team.shareChanges", label: qsTr("Share My Changes..."), category: qsTr("Team Project"), keys: [],
          enabled: () => teamProject.shared, run: () => collab.shareChanges() },
        { id: "team.getLatest", label: qsTr("Get Latest Changes"), category: qsTr("Team Project"), keys: [],
          enabled: () => teamProject.shared, run: () => teamProject.getLatest() },
        { id: "team.lockSequence", label: qsTr("Lock Sequence for Me"), category: qsTr("Team Project"), keys: [],
          enabled: () => teamProject.shared && teamProject.lockedBy(timeline.activeSequence) === "",
          run: () => teamProject.lockSequence(timeline.activeSequence) },
        { id: "team.unlockSequence", label: qsTr("Unlock Sequence"), category: qsTr("Team Project"), keys: [],
          enabled: () => teamProject.shared && teamProject.lockedBy(timeline.activeSequence) === teamProject.author,
          run: () => teamProject.unlockSequence(timeline.activeSequence) },
        { id: "team.leave", label: qsTr("Stop Sharing This Copy"), category: qsTr("Team Project"), keys: [],
          enabled: () => teamProject.shared, run: () => teamProject.leave() },
        { id: "review.addNote", label: qsTr("Add Review Note at Playhead..."), category: qsTr("Markers"), keys: [], run: () => collab.addNote() },
        { id: "review.nextNote", label: qsTr("Go to Next Review Note"), category: qsTr("Markers"), keys: [], run: () => collab.jumpToNote(true) },
        { id: "review.previousNote", label: qsTr("Go to Previous Review Note"), category: qsTr("Markers"), keys: [], run: () => collab.jumpToNote(false) },
        { id: "review.import", label: qsTr("Import Review Notes..."), category: qsTr("File"), keys: [],
          run: () => chooseFile(false, qsTr("Import Review Notes"), "", qsTr("Review notes"), ["*.json", "*.csv"], (path) => reviewNotes.importFile(path)) },
        { id: "review.exportCsv", label: qsTr("Export Review Notes as CSV..."), category: qsTr("File"), keys: [], enabled: () => reviewNotes.current.length > 0,
          run: () => chooseFile(true, qsTr("Export Review Notes"), timeline.activeName + " notes.csv", qsTr("CSV"), ["*.csv"], (path) => {
              if (reviewNotes.exportCsv(path)) toast.show(qsTr("Exported the review notes"))
          }) },
        { id: "review.exportJson", label: qsTr("Export Review Notes as JSON..."), category: qsTr("File"), keys: [], enabled: () => reviewNotes.current.length > 0,
          run: () => chooseFile(true, qsTr("Export Review Notes"), timeline.activeName + " notes.json", qsTr("JSON"), ["*.json"], (path) => {
              if (reviewNotes.exportJson(path)) toast.show(qsTr("Exported the review notes"))
          }) },
        { id: "library.addSelection", label: qsTr("Add Selection to Library"), category: qsTr("Edit"), keys: [],
          enabled: () => timeline.selection.length > 0, run: () => collab.addSelectionToLibrary() },
        { id: "window.production", label: qsTr("Production"), category: qsTr("Window"), keys: [], run: () => Ui.showPanel("production") },
        { id: "window.teamProject", label: qsTr("Team Project"), category: qsTr("Window"), keys: [], run: () => Ui.showPanel("teamProject") },
        { id: "window.review", label: qsTr("Review Notes"), category: qsTr("Window"), keys: [], run: () => Ui.showPanel("review") },
        { id: "window.libraries", label: qsTr("Libraries"), category: qsTr("Window"), keys: [], run: () => Ui.showPanel("libraries") }
    ]

    Connections { target: production; function onMessage(text) { collab.toast.show(text) } }
    Connections { target: teamProject; function onMessage(text) { collab.toast.show(text) } }
    Connections { target: reviewNotes; function onMessage(text) { collab.toast.show(text) } }
    Connections { target: assetLibrary; function onMessage(text) { collab.toast.show(text) } }
    Connections {
        target: teamProject
        function onConflictsChanged() {
            if (teamProject.conflicts.length > 0)
                conflictDialog.open()
            else if (teamProject.conflicts.length === 0)
                conflictDialog.close()
        }
    }

    // Get Latest found the same things changed both here and in the shared
    // version: pick, per change, which to keep.
    PDialog {
        id: conflictDialog
        title: qsTr("Resolve Conflicts")
        width: 640
        bodyHeight: 360
        property var choices: ({})
        onAboutToShow: choices = ({})
        function choose(path, side) {
            const next = Object.assign({}, choices)
            next[path] = side
            choices = next
        }
        function chooseAll(side) {
            const next = {}
            for (const c of teamProject.conflicts)
                next[c.path] = side
            choices = next
        }
        ColumnLayout {
            anchors.fill: parent
            spacing: 8
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("These were changed both in my copy and in version %1. Everything else merged by itself.").arg(teamProject.latestVersion)
                color: Style.text
                font.family: Style.font
                font.pixelSize: Style.body
            }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 4
                model: teamProject.conflicts
                ScrollBar.vertical: PScrollBar {}
                delegate: Rectangle {
                    required property var modelData
                    readonly property string side: conflictDialog.choices[modelData.path] || "mine"
                    width: ListView.view.width
                    height: col.implicitHeight + 12
                    radius: 4
                    color: Style.panelAlt
                    ColumnLayout {
                        id: col
                        x: 8
                        y: 6
                        width: parent.width - 16
                        spacing: 4
                        Text {
                            Layout.fillWidth: true
                            text: modelData.label
                            elide: Text.ElideRight
                            color: Style.text
                            font.family: Style.font
                            font.pixelSize: Style.body
                            font.weight: Font.DemiBold
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            PRadio {
                                text: qsTr("Mine: %1").arg(modelData.mine)
                                checked: side === "mine"
                                onClicked: conflictDialog.choose(modelData.path, "mine")
                                Layout.fillWidth: true
                            }
                            PRadio {
                                text: qsTr("Theirs: %1").arg(modelData.theirs)
                                checked: side === "theirs"
                                onClicked: conflictDialog.choose(modelData.path, "theirs")
                                Layout.fillWidth: true
                            }
                        }
                    }
                }
            }
        }
        footerLeft: [
            PButton { text: qsTr("Keep All Mine"); onClicked: conflictDialog.chooseAll("mine") },
            PButton { text: qsTr("Keep All Theirs"); onClicked: conflictDialog.chooseAll("theirs") }
        ]
        buttons: [
            PButton { text: qsTr("Cancel"); onClicked: { teamProject.cancelResolve(); conflictDialog.close() } },
            PButton { text: qsTr("Merge"); primary: true; onClicked: { conflictDialog.close(); teamProject.resolve(conflictDialog.choices) } }
        ]
    }
}
