import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Link Media: the project's offline files, found again by searching a
// folder or located one by one.
PDialog {
    id: dialog
    title: qsTr("Link Media")
    width: 640
    property var offline: []
    function refresh() { offline = mediaPool.offlinePaths() }
    onAboutToShow: refresh()
    Connections { target: mediaPool; function onDataChanged() { if (dialog.visible) dialog.refresh() } }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Text {
            Layout.fillWidth: true
            text: dialog.offline.length === 0 ? qsTr("Every file in this project is linked.")
                                              : qsTr("%n file(s) can't be found. Search a folder to link them by name, or locate each one.", "", dialog.offline.length)
            color: Style.text
            font.pixelSize: Style.body
            wrapMode: Text.Wrap
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(260, dialog.offline.length * 26 + 4)
            visible: dialog.offline.length > 0
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                WheelScroller {}
                anchors.fill: parent
                anchors.margins: 2
                clip: true
                model: dialog.offline
                delegate: RowLayout {
                    required property string modelData
                    width: ListView.view.width
                    height: 26
                    Icon { Layout.leftMargin: 6; name: "close"; size: 11; color: Style.danger }
                    Column {
                        Layout.fillWidth: true
                        Text { width: parent.width; text: modelData.split("/").pop(); color: Style.text; font.pixelSize: Style.body; elide: Text.ElideMiddle }
                        Text { width: parent.width; text: modelData; color: Style.textFaint; font.pixelSize: 9; elide: Text.ElideMiddle }
                    }
                    PButton { text: qsTr("Locate…"); onClicked: Ui.run("internal.locate:" + modelData) }
                }
            }
        }
    }
    footerLeft: PButton { visible: dialog.offline.length > 0; text: qsTr("Search Folder…"); onClicked: Ui.run("internal.relinkFolder") }
    buttons: PButton { text: dialog.offline.length > 0 ? qsTr("Offline All") : qsTr("OK"); primary: true; onClicked: dialog.close() }
}
