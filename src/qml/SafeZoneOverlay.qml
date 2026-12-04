import QtQuick

// View > Safe Zones: where YouTube Shorts, Instagram Reels and TikTok lay
// their buttons, captions and profile row over a vertical video. The
// covered strips are tinted and the area that stays clear is outlined, so
// text and faces can be kept inside it. The margins are fractions of the
// frame, measured from each app's own 1080 x 1920 layout.
Item {
    id: zones
    required property Item picture
    readonly property rect frame: picture.frameRect
    readonly property string platform: typeof prefs !== "undefined" ? (prefs.screenSafeZone || "") : ""
    readonly property var margins: ({
        shorts: { top: 0.12, bottom: 0.24, left: 0.05, right: 0.16, name: qsTr("YouTube Shorts") },
        reels: { top: 0.11, bottom: 0.22, left: 0.05, right: 0.12, name: qsTr("Instagram Reels") },
        tiktok: { top: 0.08, bottom: 0.25, left: 0.05, right: 0.12, name: qsTr("TikTok") }
    })
    readonly property var m: margins[platform] || null
    visible: m !== null

    readonly property rect safe: m ? Qt.rect(frame.x + m.left * frame.width, frame.y + m.top * frame.height,
                                             frame.width * (1 - m.left - m.right), frame.height * (1 - m.top - m.bottom))
                                   : Qt.rect(0, 0, 0, 0)

    Repeater {
        model: zones.m ? [
            Qt.rect(zones.frame.x, zones.frame.y, zones.frame.width, zones.safe.y - zones.frame.y),
            Qt.rect(zones.frame.x, zones.safe.y + zones.safe.height, zones.frame.width, zones.frame.y + zones.frame.height - zones.safe.y - zones.safe.height),
            Qt.rect(zones.frame.x, zones.safe.y, zones.safe.x - zones.frame.x, zones.safe.height),
            Qt.rect(zones.safe.x + zones.safe.width, zones.safe.y, zones.frame.x + zones.frame.width - zones.safe.x - zones.safe.width, zones.safe.height)
        ] : []
        Rectangle {
            required property rect modelData
            x: modelData.x; y: modelData.y
            width: Math.max(0, modelData.width); height: Math.max(0, modelData.height)
            color: Qt.rgba(0.94, 0.35, 0.32, 0.22)
        }
    }
    Rectangle {
        x: zones.safe.x; y: zones.safe.y
        width: zones.safe.width; height: zones.safe.height
        color: "transparent"
        border.color: Qt.rgba(1, 1, 1, 0.8)
        border.width: 1
    }
    Text {
        x: zones.safe.x + 4
        y: zones.safe.y + 3
        text: zones.m ? qsTr("%1 safe zone").arg(zones.m.name) : ""
        color: "white"
        style: Text.Outline
        styleColor: Qt.rgba(0, 0, 0, 0.6)
        font.family: Style.font
        font.pixelSize: Style.small
        renderType: Text.NativeRendering
    }
}
