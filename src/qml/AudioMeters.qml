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
    // Held peaks and valleys (linear), and whether each channel clipped.
    property var peaks: [0, 0]
    property var valleys: [1, 1]
    property var clipped: [false, false]
    property var peakTimes: [0, 0]

    function db(level) { return level <= 0.000001 ? -999 : 20 * Math.log10(level) }
    function fraction(level) { return Math.max(0, Math.min(1, (db(level) + range) / range)) }
    function resetIndicators() {
        peaks = [0, 0]
        valleys = [1, 1]
        clipped = [false, false]
        program.resetLoudness()
    }
    function track(levels) {
        const now = Date.now()
        const p = peaks.slice(), v = valleys.slice(), c = clipped.slice(), t = peakTimes.slice()
        for (let i = 0; i < 2; ++i) {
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
        function onLevelsChanged() { meters.track([program.levelLeft, program.levelRight]) }
    }

    Item {
        id: area
        anchors { fill: parent; topMargin: 12; bottomMargin: (meters.soloButtons ? 38 : 22) + (meters.showLoudness ? 26 : 0); leftMargin: 6; rightMargin: 6 }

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
            Repeater {
                model: [program.levelLeft, program.levelRight]
                Rectangle {
                    id: bar
                    required property real modelData
                    required property int index
                    width: 8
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
                        height: parent.height * meters.fraction(bar.modelData)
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
                            color: meters.db(bar.modelData) > -6 ? "#e0c341" : "#58c26b"
                        }
                    }
                    // RMS (300 ms) as a brighter core inside the peak bar.
                    Rectangle {
                        objectName: "meterRms" + bar.index
                        visible: meters.showRms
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
    // Short-term loudness (LUFS) and the highest true peak; a click resets.
    Column {
        objectName: "meterLoudness"
        visible: meters.showLoudness
        anchors { bottom: parent.bottom; bottomMargin: meters.soloButtons ? 36 : 18; left: parent.left; leftMargin: 4; right: parent.right; rightMargin: 2 }
        spacing: 0
        Text {
            objectName: "meterShortTerm"
            width: parent.width
            text: "S " + meters.lufsText(program.shortTermLufs)
            color: Style.textDim
            font.pixelSize: 9
            elide: Text.ElideRight
        }
        Text {
            objectName: "meterTruePeak"
            width: parent.width
            text: "TP " + meters.lufsText(program.truePeakDb)
            color: program.truePeakDb > -1 ? "#e5534b" : Style.textDim
            font.pixelSize: 9
            elide: Text.ElideRight
        }
    }
    MouseArea {
        visible: meters.showLoudness
        anchors { bottom: parent.bottom; bottomMargin: meters.soloButtons ? 36 : 18; left: parent.left; right: parent.right }
        height: 24
        onClicked: program.resetLoudness()
    }
    Row {
        visible: meters.soloButtons
        anchors { bottom: parent.bottom; bottomMargin: 20; left: parent.left; leftMargin: 6 }
        spacing: 3
        Repeater {
            model: 2
            Rectangle {
                required property int index
                objectName: "meterSolo" + index
                readonly property bool on: program.soloChannel === index + 1
                width: 8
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
