import QtQuick
import QtQuick.Layouts

// Import mode (the header bar's Import tab): the Media Browser over the
// whole window with Premiere's import settings beside it: copy the media to
// a folder, put it in a new bin, and make a sequence from it. Import (or a
// double-click) brings the picked files in and goes back to editing.
Rectangle {
    id: page
    color: Style.window
    signal finished()
    property bool copyMedia: false
    property string copyFolder: project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/")) + "/Media" : ""
    property bool newBin: false
    property string binName: qsTr("Imported Media")
    property bool newSequence: false
    property string sequenceName: qsTr("Sequence 01")
    property var pending: []        // files waiting to be probed for the new sequence
    property string pendingSequence: ""
    readonly property alias browser: browserItem

    function run(paths) {
        if (paths.length === 0)
            return
        const bin = newBin && binName.trim() !== "" ? mediaPool.newBin(binName.trim(), Ui.projectBin) : Ui.projectBin
        const projects = paths.filter(p => project.isProjectFile(p))
        for (const p of projects)
            project.importProject(p, bin, prefs.mediaProjectFolder === true, prefs.mediaAllowDuplicates === true, prefs.mediaHideDependent === true)
        const media = paths.filter(p => !project.isProjectFile(p))
        if (media.length) {
            mediaPool.importFiles(media, bin)
            // Copy media to: the project uses the copies once they're written.
            if (copyMedia && copyFolder.trim() !== "")
                ingest.add(media, "copy", copyFolder.trim(), "")
            if (newSequence) {
                // With Image Sequence on, a run's stills are one item.
                const items = prefs.mediaImportImageSequence === true ? media.map(p => mediaPool.imageSequenceOf(p) || p) : media
                pending = items.filter((p, i) => items.indexOf(p) === i)
                pendingSequence = sequenceName.trim() !== "" ? sequenceName.trim() : qsTr("Sequence 01")
                makeSequence.restart()
            }
        }
        Ui.toast(qsTr("Imported %n item(s)", "", paths.length))
        browserItem.picked = []
        finished()
    }
    // A sequence of the first clip's size and rate, the clips one after another.
    Timer {
        id: makeSequence
        interval: 50
        repeat: false
        property int tries: 0
        onTriggered: {
            const infos = page.pending.map(p => mediaPool.get(p))
            if (infos.some(i => !i || !i.durationUs) && ++tries < 100) {
                restart()
                return
            }
            tries = 0
            const first = infos.find(i => i && i.mediaWidth > 0) || infos[0] || {}
            timeline.newSequence(page.pendingSequence, first.mediaWidth || 1920, first.mediaHeight || 1080, Math.round((first.fps || 30) * 1000), 1000)
            let at = 0
            for (const path of page.pending) {
                timeline.placeMedia(path, at)
                at = timeline.duration
            }
            page.pending = []
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 8
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Style.panel
            radius: Style.radius
            border.color: Style.border
            clip: true
            MediaBrowser {
                id: browserItem
                anchors.fill: parent
                anchors.margins: 1
                importHandler: (paths) => page.run(paths)
            }
        }
        Rectangle {
            Layout.preferredWidth: 300
            Layout.fillHeight: true
            color: Style.panel
            radius: Style.radius
            border.color: Style.border
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 14
                spacing: 10
                Text { text: qsTr("Import settings"); color: Style.strong; font.pixelSize: Style.body + 2; font.weight: Font.DemiBold }
                PCheckBox { objectName: "importCopyMedia"; text: qsTr("Copy media"); checked: page.copyMedia; onToggled: page.copyMedia = checked }
                PTextField {
                    Layout.fillWidth: true
                    enabled: page.copyMedia
                    text: page.copyFolder
                    placeholderText: qsTr("Folder to copy into")
                    onEditingFinished: page.copyFolder = text
                }
                // Premiere's Image Sequence option: numbered stills come in as one clip.
                PCheckBox { objectName: "importImageSequence"; text: qsTr("Image Sequence"); checked: prefs.mediaImportImageSequence === true; onToggled: prefs.set("mediaImportImageSequence", checked) }
                PCheckBox { objectName: "importNewBin"; text: qsTr("New bin"); checked: page.newBin; onToggled: page.newBin = checked }
                PTextField { Layout.fillWidth: true; enabled: page.newBin; text: page.binName; onEditingFinished: page.binName = text }
                PCheckBox { objectName: "importNewSequence"; text: qsTr("Create new sequence"); checked: page.newSequence; onToggled: page.newSequence = checked }
                PTextField { Layout.fillWidth: true; enabled: page.newSequence; text: page.sequenceName; onEditingFinished: page.sequenceName = text }
                Item { Layout.fillHeight: true }
                Text {
                    Layout.fillWidth: true
                    text: browserItem.picked.length ? qsTr("%n item(s) picked", "", browserItem.picked.length) : qsTr("Pick files on the left (Ctrl-click for more).")
                    color: Style.textDim
                    font.pixelSize: Style.small
                    wrapMode: Text.WordWrap
                }
                PButton {
                    objectName: "importModeImport"
                    Layout.fillWidth: true
                    primary: true
                    text: qsTr("Import")
                    enabled: browserItem.picked.length > 0
                    onClicked: page.run(browserItem.picked)
                }
            }
        }
    }
}
