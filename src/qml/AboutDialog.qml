import QtQuick
import QtQuick.Layouts

// Help > About Premiercro.
PDialog {
    id: dialog
    title: qsTr("About Premiercro")
    width: 440
    RowLayout {
        width: parent.width
        spacing: 18
        Image {
            source: "qrc:/icon.svg"
            sourceSize: Qt.size(72, 72)
            Layout.alignment: Qt.AlignTop
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            Text {
                text: "Premiercro " + Qt.application.version
                color: Style.text
                font.pixelSize: Style.title + 4
                font.weight: Font.DemiBold
                renderType: Text.NativeRendering
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("A non-linear video editor laid out like Premiere Pro, built with Qt Quick and FFmpeg.")
                color: Style.textDim
                font.pixelSize: Style.body
                renderType: Text.NativeRendering
            }
            Text {
                text: qsTr("Qt %1 · FFmpeg · %2").arg(qtVersion).arg(platformName)
                color: Style.textFaint
                font.pixelSize: Style.small
                renderType: Text.NativeRendering
            }
        }
    }
    buttons: [
        PButton { text: qsTr("Close"); primary: true; onClicked: dialog.close() }
    ]
}
