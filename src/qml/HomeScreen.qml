import QtQuick
import QtQuick.Layouts

// Premiere's Home: new or open a project, or pick a recent one.
Rectangle {
    id: home
    color: Style.window
    signal newProject()
    signal openProject()
    signal openRecent(string path, int modifiers)

    RowLayout {
        anchors.fill: parent
        anchors.margins: 48
        spacing: 48
        ColumnLayout {
            Layout.alignment: Qt.AlignTop
            Layout.preferredWidth: 240
            Layout.maximumWidth: 240
            spacing: 12
            Image { source: "qrc:/icon.svg"; sourceSize: Qt.size(56, 56) }
            Text { text: "Premiercro"; color: "white"; font.pixelSize: 26; font.weight: Font.DemiBold; renderType: Text.NativeRendering }
            Item { height: 12 }
            PButton { Layout.preferredWidth: 220; text: qsTr("New Project"); primary: true; onClicked: home.newProject() }
            PButton { Layout.preferredWidth: 220; text: qsTr("Open Project"); onClicked: home.openProject() }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 10
            Text { text: qsTr("Recent"); color: "white"; font.pixelSize: 18; font.weight: Font.DemiBold; renderType: Text.NativeRendering }
            Rectangle { Layout.fillWidth: true; height: 1; color: Style.line }
            ListView {
                WheelScroller {}
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: prefs.recentProjects
                delegate: Rectangle {
                    required property string modelData
                    width: ListView.view.width
                    height: 46
                    color: mouse.containsMouse ? Style.hover : "transparent"
                    radius: Style.radius
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        x: 12
                        Text { text: modelData.split("/").pop(); color: prefs.fileExists(modelData) ? "white" : Style.textFaint; font.pixelSize: Style.title; renderType: Text.NativeRendering }
                        Text { text: modelData; color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                    }
                    MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; onClicked: (event) => home.openRecent(modelData, event.modifiers) }
                }
                Text {
                    visible: parent.count === 0
                    text: qsTr("No recent projects yet.")
                    color: Style.textDim
                    font.pixelSize: Style.body
                    renderType: Text.NativeRendering
                }
            }
        }
    }
}
