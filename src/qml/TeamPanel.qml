import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Team Project: where this copy is shared, whether others have shared
// since (Get Latest) and whether I have changes to share, sequence locks,
// and the version history with who changed what, any version restorable.
Item {
    id: panel

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 8

        // Not shared yet.
        ColumnLayout {
            visible: !teamProject.shared
            Layout.fillWidth: true
            spacing: 8
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("This project isn't shared. Share it to a team folder (a shared drive, NAS, or a Dropbox or Syncthing folder) and everyone who joins it edits their own copy, sharing and getting changes as they go.")
            }
            RowLayout {
                spacing: 6
                PButton { text: qsTr("Share Project..."); primary: true; onClicked: Ui.run("team.share") }
                PButton { text: qsTr("Join Team Project..."); onClicked: Ui.run("team.join") }
            }
        }

        // Shared.
        ColumnLayout {
            visible: teamProject.shared
            Layout.fillWidth: true
            spacing: 6
            Label {
                Layout.fillWidth: true
                text: teamProject.name
                font.pixelSize: Style.body + 2
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Label {
                Layout.fillWidth: true
                text: teamProject.folder
                color: Style.textFaint
                font.pixelSize: Style.small
                elide: Text.ElideMiddle
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Rectangle {
                    width: 8; height: 8; radius: 4
                    color: teamProject.incoming ? Style.warning : Style.marker
                }
                Label {
                    objectName: "teamStatus"
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: {
                        const parts = [qsTr("Version %1 of %2").arg(teamProject.baseVersion).arg(teamProject.latestVersion)]
                        if (teamProject.incoming)
                            parts.push(qsTr("%n new version(s) to get", "", teamProject.latestVersion - teamProject.baseVersion))
                        if (teamProject.outgoing)
                            parts.push(qsTr("I have changes to share"))
                        return parts.join(". ")
                    }
                }
            }
            RowLayout {
                spacing: 6
                PButton {
                    text: qsTr("Get Latest")
                    iconName: "import"
                    primary: teamProject.incoming
                    onClicked: Ui.run("team.getLatest")
                }
                PButton {
                    text: qsTr("Share My Changes...")
                    primary: !teamProject.incoming && teamProject.outgoing
                    onClicked: Ui.run("team.shareChanges")
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Label { text: qsTr("My name") }
                PTextField {
                    Layout.fillWidth: true
                    text: prefs.collabAuthor
                    placeholderText: teamProject.author
                    onEditingFinished: prefs.set("collabAuthor", text.trim())
                }
            }
            PCheckBox {
                text: qsTr("Live save: save my copy (and a backup in the team folder) as I work")
                checked: prefs.teamAutoSaveSeconds > 0
                onToggled: prefs.set("teamAutoSaveSeconds", checked ? 20 : 0)
            }
            Label {
                visible: teamProject.collaborators.length > 0
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Style.textDim
                text: qsTr("Collaborators: %1").arg(teamProject.collaborators.join(", "))
            }
        }

        // Sequence locks.
        Label {
            visible: teamProject.shared
            text: qsTr("Sequences")
            font.weight: Font.DemiBold
        }
        Column {
            visible: teamProject.shared
            Layout.fillWidth: true
            spacing: 2
            Repeater {
                model: teamProject.shared ? timeline.sequences : []
                RowLayout {
                    required property var modelData
                    readonly property string locker: (teamProject.locks, teamProject.lockedBy(modelData.id))
                    width: parent.width
                    spacing: 6
                    Icon { name: "sequence"; size: 14; color: Style.textDim }
                    Label { Layout.fillWidth: true; text: modelData.name; elide: Text.ElideRight }
                    Label {
                        text: locker === "" ? "" : locker === teamProject.author ? qsTr("Locked by me") : qsTr("Locked by %1").arg(locker)
                        color: locker === teamProject.author ? Style.accent : Style.warning
                        font.pixelSize: Style.small
                    }
                    PButton {
                        compact: true
                        text: locker === "" ? qsTr("Lock") : qsTr("Unlock")
                        enabled: locker === "" || locker === teamProject.author
                        onClicked: locker === "" ? teamProject.lockSequence(modelData.id) : teamProject.unlockSequence(modelData.id)
                    }
                }
            }
        }

        // History.
        Label {
            visible: teamProject.shared
            text: qsTr("Version History")
            font.weight: Font.DemiBold
        }
        ListView {
            id: history
            objectName: "teamHistory"
            visible: teamProject.shared
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 2
            model: teamProject.versions
            ScrollBar.vertical: PScrollBar {}
            WheelScroller {}
            delegate: Rectangle {
                required property var modelData
                required property int index
                width: ListView.view.width
                height: info.implicitHeight + 10
                radius: 3
                color: modelData.version === teamProject.baseVersion ? Style.selection : index % 2 ? Style.panelAlt : "transparent"
                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 5
                    spacing: 8
                    ColumnLayout {
                        id: info
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.weight: Font.DemiBold
                            text: qsTr("Version %1: %2").arg(modelData.version).arg(modelData.author)
                                  + (modelData.time ? "  " + new Date(modelData.time).toLocaleString(Qt.locale(), Locale.ShortFormat) : "")
                        }
                        Label {
                            visible: !!modelData.comment
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: modelData.comment || ""
                        }
                        Label {
                            visible: !!(modelData.changes && modelData.changes.length)
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            color: Style.textDim
                            font.pixelSize: Style.small
                            text: (modelData.changes || []).join("\n")
                        }
                    }
                    PButton {
                        compact: true
                        text: qsTr("Restore")
                        onClicked: teamProject.restoreVersion(modelData.version)
                    }
                }
            }
        }
        Item { visible: !teamProject.shared; Layout.fillHeight: true }
    }

    component Label: Text {
        color: Style.text
        font.family: Style.font
        font.pixelSize: Style.body
        renderType: Text.NativeRendering
    }
}
