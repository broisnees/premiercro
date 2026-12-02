import QtQuick

// Timecode ruler: ticks, In/Out range, markers, and the playhead handle.
// Dragging in it scrubs.
Item {
    id: ruler
    property real ppf: 4
    property real offset: 0
    property real fps: 30
    property real inPoint: -1
    property real outPoint: -1
    property var markers: []
    property real position: 0
    property real duration: 0
    signal scrub(real frame)

    clip: true

    Rectangle { anchors.fill: parent; color: Style.panelAlt }

    // Ticks are scene-graph items, so scrolling moves them without
    // repainting anything.
    readonly property int nominal: Math.max(1, Math.round(fps))
    readonly property real major: {
        const units = [1, 2, 5, 10].filter(u => u < nominal)
        for (const s of [1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600])
            units.push(s * nominal)
        for (const u of units)
            if (u * ppf >= 110)
                return u
        return units[units.length - 1]
    }
    readonly property int parts: major === 1 ? 1 : major === 2 ? 2 : (major % 5 === 0 ? 5 : 4)
    readonly property real minor: major / parts
    readonly property real firstTick: Math.floor(offset / ppf / major) * major
    readonly property int tickCount: Math.ceil(width / (minor * ppf)) + parts + 1

    Repeater {
        model: ruler.tickCount
        Rectangle {
            required property int index
            readonly property real frame: ruler.firstTick + index * ruler.minor
            readonly property bool isMajor: index % ruler.parts === 0
            x: Math.round(frame * ruler.ppf - ruler.offset)
            y: ruler.height - height - 3
            width: 1
            height: isMajor ? 10 : 4
            color: "#5a5a5a"
            Text {
                visible: parent.isMajor
                x: 4
                y: -12
                text: timeline.timecode(Math.round(parent.frame))
                color: Style.textDim
                font.pixelSize: 10
                font.features: { "tnum": 1 }
            }
        }
    }
