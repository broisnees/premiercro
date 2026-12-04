import QtQuick

// Program output levels, like Premiere's Audio Meters panel. The context
// menu picks the range (24 to 120 dB), Dynamic or Static peak holds,
// valleys and the color gradient, the Ballistics (Digital, PPM, VU, K-14,
// K-20) and how fast a digital meter falls; the red caps light on clipping
// and hold until clicked. S buttons under the meters solo a channel.
Rectangle {
    id: meters
    objectName: "audioMeters"
    color: Style.panel
    radius: Math.min(4, theme.radius)
    border.color: Style.border

    readonly property int range: prefs.meterRange > 0 ? prefs.meterRange : 60
    readonly property bool staticPeaks: prefs.meterPeaks === "static"
    readonly property bool showValleys: prefs.meterValleys === true
    readonly property bool showRms: prefs.meterRms === true
    readonly property bool gradientOn: prefs.meterGradient !== false
    readonly property bool soloButtons: prefs.meterSolo !== false
    readonly property string ballistics: prefs.meterBallistics || "digital"
    readonly property bool showLoudness: prefs.meterLoudness !== false
    function lufsText(v) { return v <= -70 ? "–" : v.toFixed(1) }
    // K-System meters put their 0 at -14 or -20 dBFS.
    readonly property int kOffset: ballistics === "k14" ? 14 : ballistics === "k20" ? 20 : 0
    Binding { target: program; property: "meterBallistics"; value: meters.ballistics }
    Binding { target: program; property: "meterDecay"; value: prefs.meterDecay > 0 ? prefs.meterDecay : 45 }
    // What the bars show: the stereo pair, or with a 5.1 Mix the six
    // channels before the monitor's fold to stereo (L R C LFE Ls Rs).
    readonly property bool surround: program.meterChannels === 6 && program.channelLevels.length === 6
    readonly property var levels: surround ? program.channelLevels : [program.levelLeft, program.levelRight]
    readonly property int count: surround ? 6 : 2
    readonly property var channelNames: ["L", "R", "C", "LFE", "Ls", "Rs"]
    Component.onCompleted: countChanged()
    onCountChanged: {
        peaks = new Array(count).fill(0)
        valleys = new Array(count).fill(1)
        clipped = new Array(count).fill(false)
        peakTimes = new Array(count).fill(0)
    }
    // Held peaks and valleys (linear), and whether each channel clipped.
    property var peaks: [0, 0]
    property var valleys: [1, 1]
    property var clipped: [false, false]
    property var peakTimes: [0, 0]

    // The bars grow with the panel; the scale keeps its column on the right.
    readonly property real barWidth: Math.max(surround ? 4 : 8, Math.min(28, (area.width - 22) / count - 3))
    // Master volume fader, left of the bars: +12 dB at the top down to
    // -range at the bottom (silence below that).
    readonly property int faderWidth: 12
    readonly property real masterDb: timeline.masterVolume
    function faderY(dbValue, h) { return h * (12 - Math.max(-range, Math.min(12, dbValue))) / (12 + range) }
    function faderDb(y, h) {
        const v = 12 - Math.max(0, Math.min(1, y / h)) * (12 + range)
        return v <= -range + 0.01 ? -96 : Math.round(v * 10) / 10
    }

    function db(level) { return level <= 0.000001 ? -999 : 20 * Math.log10(level) }
    function fraction(level) { return Math.max(0, Math.min(1, (db(level) + range) / range)) }
    function resetIndicators() {
        peaks = new Array(count).fill(0)
        valleys = new Array(count).fill(1)
        clipped = new Array(count).fill(false)
        program.resetLoudness()
    }
    function track(levels) {
        const now = Date.now()
        const p = peaks.slice(), v = valleys.slice(), c = clipped.slice(), t = peakTimes.slice()
        for (let i = 0; i < Math.min(levels.length, p.length); ++i) {
            const l = levels[i]
            // Dynamic peaks hold for two seconds, then follow the level.
            if (l >= p[i] || (!staticPeaks && now - t[i] > 2000)) {
                p[i] = l
                t[i] = now
            }
            if (l > 0.000001 && (l < v[i] || now - t[i] > 2000))
                v[i] = l
            if (l >= 0.999)
                c[i] = true
        }
        peaks = p
        valleys = v
        clipped = c
        peakTimes = t
    }
    Connections {
        target: program
        // Hidden, only a clip is noted (it holds until clicked).
        function onLevelsChanged() {
            const levels = meters.levels
            if (meters.visible) {
                meters.track(levels)
                return
            }
            if (!levels.some((l, i) => l >= 0.999 && !meters.clipped[i]))
                return
            meters.clipped = meters.clipped.map((c, i) => c || levels[i] >= 0.999)
        }
    }

    Item {
        id: area
        anchors { fill: parent; topMargin: 12; bottomMargin: (meters.soloButtons ? 38 : 22) + (meters.showLoudness ? (meters.width >= 90 ? 48 : 26) : 0); leftMargin: 6 + meters.faderWidth + 3; rightMargin: 6 }

        Repeater {
            model: {
                const all = meters.range > 60 ? [0, -12, -24, -36, -48, -60, -72, -84, -96, -108] : meters.range > 24 ? [0, -6, -12, -18, -24, -36, -48] : [0, -3, -6, -9, -12, -15, -18, -21]
                return all.filter(v => -v < meters.range)
            }
            Item {
                required property int modelData
                y: area.height * (-modelData / meters.range) - 5
                width: area.width
                height: 10
                Text {
                    anchors.right: parent.right
                    // On a K meter the scale reads from its reference.
                    text: meters.kOffset ? (modelData + meters.kOffset > 0 ? "+" : "") + (modelData + meters.kOffset) : modelData
                    color: Style.textFaint
                    font.pixelSize: 9
                }
            }
        }
        Row {
            anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
            spacing: 3
            // Keyed on the channel count (2, or 6 for a 5.1 mix): an array of
            // the levels here would rebuild every bar on each level update.
            Repeater {
                model: meters.levels.length
                Rectangle {
                    id: bar
                    required property int index
                    // Its own channel: L and R, or all six of a 5.1 mix.
                    readonly property real level: meters.levels[index] || 0
                    width: meters.barWidth
                    height: area.height
                    color: "#121212"
                    // Clip indicator: lit once the channel reaches 0 dBFS.
                    Rectangle {
                        objectName: "meterClip" + bar.index
                        anchors.bottom: parent.top
                        anchors.bottomMargin: 2
                        width: parent.width
                        height: 6
                        color: meters.clipped[bar.index] ? "#e5534b" : "#3a2222"
                        MouseArea { anchors.fill: parent; anchors.margins: -2; onClicked: meters.resetIndicators() }
                    }
                    Item {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: parent.height * meters.fraction(bar.level)
                        clip: true
                        Rectangle {
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: area.height
                            visible: meters.gradientOn
                            gradient: Gradient {
                                GradientStop { position: 0.0; color: "#e5534b" }
                                GradientStop { position: 0.1; color: "#e0c341" }
                                GradientStop { position: 0.3; color: "#58c26b" }
                                GradientStop { position: 1.0; color: "#2f8a45" }
                            }
                        }
                        // Without the gradient, a solid color per zone of the level.
                        Rectangle {
                            anchors.fill: parent
                            visible: !meters.gradientOn
                            color: meters.db(bar.level) > -6 ? "#e0c341" : "#58c26b"
                        }
                    }
                    // RMS (300 ms) as a brighter core inside the peak bar.
                    Rectangle {
                        objectName: "meterRms" + bar.index
                        visible: meters.showRms && !meters.surround
                        anchors.bottom: parent.bottom
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: parent.width - 4
                        height: parent.height * meters.fraction(bar.index === 0 ? program.rmsLeft : program.rmsRight)
                        color: Qt.rgba(1, 1, 1, 0.45)
                    }
                    // Peak hold.
                    Rectangle {
                        width: parent.width
                        height: 2
                        visible: meters.peaks[bar.index] > 0.000001
                        y: parent.height * (1 - meters.fraction(meters.peaks[bar.index])) - 1
                        color: meters.db(meters.peaks[bar.index]) > -0.1 ? "#e5534b" : "#e0c341"
                    }
                    // Valley.
                    Rectangle {
                        width: parent.width
                        height: 1
                        visible: meters.showValleys && meters.valleys[bar.index] < 1
                        y: parent.height * (1 - meters.fraction(meters.valleys[bar.index]))
                        color: "#7fb2ff"
                    }
                }
            }
        }
    }
    Item {
        id: fader
        objectName: "masterFader"
        x: 5
        y: area.y
        width: meters.faderWidth
        height: area.height
        // The track, and 0 dB marked across it.
        Rectangle { anchors.horizontalCenter: parent.horizontalCenter; width: 2; height: parent.height; radius: 1; color: Style.edge(0.2) }
        Rectangle { y: meters.faderY(0, fader.height); anchors.horizontalCenter: parent.horizontalCenter; width: parent.width; height: 1; color: Style.textFaint }
        Rectangle {
            id: thumb
            objectName: "masterFaderThumb"
            anchors.horizontalCenter: parent.horizontalCenter
            y: meters.faderY(faderMouse.pressed ? faderMouse.dragDb : meters.masterDb, fader.height) - height / 2
            width: parent.width
            height: 7
            radius: 2
            color: faderMouse.pressed || faderMouse.containsMouse ? Style.accent : Style.text
            border.color: Style.panel
        }
        MouseArea {
            id: faderMouse
            anchors.fill: parent
            anchors.margins: -3
            hoverEnabled: true
            cursorShape: Qt.SizeVerCursor
            property real dragDb: 0
            property real grab: 0
            function apply(dbValue) {
                dragDb = dbValue
                if (Math.abs(dbValue - meters.masterDb) > 0.05)
                    timeline.setMasterVolume(dbValue)
            }
            onPressed: (event) => {
                // On the thumb it moves from where it was grabbed; elsewhere it jumps there.
                const thumbY = meters.faderY(meters.masterDb, fader.height)
                grab = Math.abs(event.y - 3 - thumbY) <= 6 ? event.y - 3 - thumbY : 0
                dragDb = meters.masterDb
                timeline.beginGesture()
                apply(meters.faderDb(event.y - 3 - grab, fader.height))
            }
            onPositionChanged: (event) => { if (pressed) apply(meters.faderDb(event.y - 3 - grab, fader.height)) }
            onReleased: timeline.endGesture()
            onCanceled: timeline.endGesture()
            onDoubleClicked: timeline.setMasterVolume(0)
            onWheel: (wheel) => timeline.setMasterVolume(Math.max(-96, Math.min(12, (meters.masterDb <= -meters.range ? -meters.range : meters.masterDb) + (wheel.angleDelta.y > 0 ? 0.5 : -0.5))))
        }
        PTip {
            visible: faderMouse.containsMouse || faderMouse.pressed
            text: qsTr("Master volume %1 dB. Drag or scroll; double-click for 0 dB")
                  .arg((faderMouse.pressed ? faderMouse.dragDb : meters.masterDb) <= -96 ? "-∞" : (faderMouse.pressed ? faderMouse.dragDb : meters.masterDb).toFixed(1))
        }
    }
    // Loudness as Premiere lists it: momentary, short-term and integrated
    // LUFS and the highest true peak; a click resets them.
    Column {
        objectName: "meterLoudness"
        visible: meters.showLoudness
        anchors { bottom: parent.bottom; bottomMargin: meters.soloButtons ? 36 : 18; left: parent.left; leftMargin: 4; right: parent.right; rightMargin: 4 }
        spacing: 0
        readonly property bool wide: width >= 90
        // The rows are fixed and read their values themselves, so a new
        // reading updates two texts instead of rebuilding the rows.
        Repeater {
            // A count, as the bars above: the rows stay and their values move.
            model: 4
            Item {
                required property int index
                readonly property var modelData: [
                    { key: "M", name: "meterMomentary", value: program.momentaryLufs, unit: "LUFS", color: Style.textDim },
                    { key: "S", name: "meterShortTerm", value: program.shortTermLufs, unit: "LUFS", color: Style.textDim },
                    { key: "I", name: "meterIntegrated", value: program.integratedLufs, unit: "LUFS", color: Style.accent },
                    { key: "TP", name: "meterTruePeak", value: program.truePeakDb, unit: "dBTP", color: program.truePeakDb > -1 ? "#e5534b" : Style.textDim }
                ][index]
                objectName: modelData.name
                readonly property real value: modelData.key === "M" ? program.momentaryLufs : modelData.key === "S" ? program.shortTermLufs
                                            : modelData.key === "I" ? program.integratedLufs : program.truePeakDb
                readonly property color valueColor: modelData.key === "I" ? Style.accent : modelData.key === "TP" && value > -1 ? "#e5534b" : Style.textDim
                readonly property string text: modelData.key + " " + meters.lufsText(value)
                width: parent.width
                height: 11
                visible: parent.wide || modelData.key === "S" || modelData.key === "TP"
                Text { text: modelData.key; color: Style.textDim; font.pixelSize: 9 }
                Text {
                    anchors.right: parent.right
                    text: meters.lufsText(parent.value) + (parent.parent.wide ? " " + modelData.unit : "")
                    color: parent.valueColor
                    font.pixelSize: 9
                    font.features: { "tnum": 1 }
                }
            }
        }
    }
    MouseArea {
        visible: meters.showLoudness
        anchors { bottom: parent.bottom; bottomMargin: meters.soloButtons ? 36 : 18; left: parent.left; right: parent.right }
        height: meters.width >= 90 ? 46 : 24
        onClicked: program.resetLoudness()
    }
    // A 5.1 Mix names its six bars where the solo buttons go (those solo
    // the stereo monitor feed, so they stand down).
    Row {
        objectName: "meterChannelNames"
        visible: meters.surround
        anchors { bottom: parent.bottom; bottomMargin: 20; left: parent.left; leftMargin: area.x }
        spacing: 3
        Repeater {
            model: meters.channelNames
            Text {
                required property string modelData
                width: meters.barWidth
                horizontalAlignment: Text.AlignHCenter
                text: modelData
                color: Style.textDim
                font.pixelSize: 8
            }
        }
    }
    Row {
        visible: meters.soloButtons && !meters.surround
        anchors { bottom: parent.bottom; bottomMargin: 20; left: parent.left; leftMargin: area.x }
        spacing: 3
        Repeater {
            model: 2
            Rectangle {
                required property int index
                objectName: "meterSolo" + index
                readonly property bool on: program.soloChannel === index + 1
                width: meters.barWidth
                height: 12
                radius: 2
                color: on ? Style.accent : Style.panelAlt
                border.color: Style.border
                Text { anchors.centerIn: parent; text: "S"; color: parent.on ? "white" : Style.textDim; font.pixelSize: 8 }
                MouseArea { anchors.fill: parent; onClicked: program.soloChannel = parent.on ? 0 : index + 1 }
            }
        }
    }
    Text {
        anchors { bottom: parent.bottom; bottomMargin: 5; horizontalCenter: parent.horizontalCenter }
        objectName: "meterUnit"
        text: meters.ballistics === "vu" ? "VU" : meters.ballistics === "ppm" ? "PPM" : meters.kOffset ? "K-" + meters.kOffset : "dB"
        color: Style.textFaint
        font.pixelSize: 9
    }
    MouseArea {
        anchors.fill: parent
        z: -1
        acceptedButtons: Qt.RightButton
        onClicked: meterMenu.popup()
    }

    PMenu {
        id: meterMenu
        Repeater {
            model: [120, 96, 72, 60, 48, 24]
            PMenuItem {
                required property int modelData
                text: qsTr("%1 dB Range").arg(modelData)
                checkable: true
                checked: meters.range === modelData
                onTriggered: prefs.set("meterRange", modelData)
            }
        }
        PMenuSeparator {}
        PMenu {
            title: qsTr("Ballistics")
            Repeater {
                model: [["digital", qsTr("Digital Peak")], ["ppm", qsTr("PPM (IEC Type I)")], ["vu", qsTr("VU")], ["k14", qsTr("K-14")], ["k20", qsTr("K-20")]]
                PMenuItem {
                    required property var modelData
                    text: modelData[1]
                    checkable: true
                    checked: meters.ballistics === modelData[0]
                    onTriggered: prefs.set("meterBallistics", modelData[0])
                }
            }
        }
        PMenu {
            title: qsTr("Peak Decay")
            enabled: meters.ballistics === "digital"
            Repeater {
                model: [[12, qsTr("Slow (12 dB/s)")], [24, qsTr("Medium (24 dB/s)")], [45, qsTr("Fast (45 dB/s)")], [90, qsTr("Very Fast (90 dB/s)")]]
                PMenuItem {
                    required property var modelData
                    text: modelData[1]
                    checkable: true
                    checked: prefs.meterDecay === modelData[0]
                    onTriggered: prefs.set("meterDecay", modelData[0])
                }
            }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Dynamic Peaks"); checkable: true; checked: !meters.staticPeaks; onTriggered: prefs.set("meterPeaks", "dynamic") }
        PMenuItem { text: qsTr("Static Peaks"); checkable: true; checked: meters.staticPeaks; onTriggered: prefs.set("meterPeaks", "static") }
        PMenuItem { text: qsTr("Reset Indicators"); onTriggered: meters.resetIndicators() }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Show Loudness (LUFS, True Peak)"); checkable: true; checked: meters.showLoudness; onTriggered: prefs.set("meterLoudness", checked) }
        PMenuItem { text: qsTr("Show Valleys"); checkable: true; checked: meters.showValleys; onTriggered: prefs.set("meterValleys", checked) }
        PMenuItem { text: qsTr("Show RMS"); checkable: true; checked: meters.showRms; onTriggered: prefs.set("meterRms", checked) }
        PMenuItem { text: qsTr("Show Color Gradient"); checkable: true; checked: meters.gradientOn; onTriggered: prefs.set("meterGradient", checked) }
        PMenuItem { text: qsTr("Solo Buttons"); checkable: true; checked: meters.soloButtons; onTriggered: { prefs.set("meterSolo", checked); if (!checked) program.soloChannel = 0 } }
    }
}
