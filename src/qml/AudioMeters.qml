import QtQuick

// Program output levels, -60 to 0 dBFS, like Premiere's Audio Meters panel.
Rectangle {
    id: meters
    color: Style.panel
    radius: Math.min(4, theme.radius)
    border.color: Style.border

    function fraction(level) {
        if (level <= 0.000001)
            return 0
        return Math.max(0, Math.min(1, (20 * Math.log10(level) + 60) / 60))
    }

    Item {
        id: area
        anchors { fill: parent; topMargin: 12; bottomMargin: 22; leftMargin: 6; rightMargin: 6 }

        Repeater {
            model: [0, -6, -12, -18, -24, -36, -48]
            Item {
                required property int modelData
                y: area.height * (-modelData / 60) - 5
                width: area.width
                height: 10
                Text {
                    anchors.right: parent.right
                    text: modelData
                    color: Style.textFaint
                    font.pixelSize: 9
                }
            }
        }
        Row {
            anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
            spacing: 3
            Repeater {
                model: [program.levelLeft, program.levelRight]
                Rectangle {
                    required property real modelData
                    width: 8
                    height: area.height
                    color: "#121212"
                    Item {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: parent.height * meters.fraction(modelData)
                        clip: true
                        Rectangle {
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: area.height
                            gradient: Gradient {
                            GradientStop { position: 0.0; color: "#e5534b" }
                            GradientStop { position: 0.1; color: "#e0c341" }
                            GradientStop { position: 0.3; color: "#58c26b" }
                            GradientStop { position: 1.0; color: "#2f8a45" }
                            }
                        }
                    }
                }
            }
        }
    }
    Text {
        anchors { bottom: parent.bottom; bottomMargin: 5; horizontalCenter: parent.horizontalCenter }
        text: "dB"
        color: Style.textFaint
        font.pixelSize: 9
    }
}
