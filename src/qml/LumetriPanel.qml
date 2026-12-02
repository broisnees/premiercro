import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Shapes

// Premiere's Lumetri Color panel. It grades the selected video clip (or the
// top clip under the playhead): Basic Correction, Creative looks, RGB and
// Hue vs Saturation curves, three color wheels, HSL Secondary and a
// vignette. The first change adds a Lumetri Color effect to the clip;
// everything after edits that effect, so it shows in Effect Controls too
// and keyframes the same way.
Item {
    id: panel

    // ---- Target ---------------------------------------------------------------
    readonly property int targetId: {
        program.position
        for (const id of timeline.selection)
            if (timeline.clipIsVideo(id))
                return id
        return timeline.topVideoClipAt(program.position)
    }
    property var target: ({})
    readonly property var effect: {
        const list = target.effects || []
        for (const e of list)
            if (e.type === "lumetri")
                return e
        return null
    }
    readonly property int effectIndex: effect ? effect.index : -1
    readonly property var values: {
        const map = {}
        if (effect)
            for (const p of effect.params)
                map[p.key] = p.value
        return map
    }
    readonly property var strings: {
        const map = {}
        if (effect)
            for (const s of effect.strings)
                map[s.key] = s.value
        return map
    }
    property var collapsed: ({ hsl: true, vignette: true })

    function refresh() { target = targetId ? timeline.clip(targetId, program.position) : ({}) }
    onTargetIdChanged: refresh()
    Connections { target: timeline; function onChanged() { panel.refresh() } }
    Connections {
        target: program
        function onPositionChanged() { if (panel.targetId && !refreshTimer.running) refreshTimer.start() }
    }
    Timer { id: refreshTimer; interval: program.playing ? 120 : 40; onTriggered: panel.refresh() }
    Connections { target: Ui; function onLookImported(path) { panel.setText("look", path) } }

    // The Lumetri effect's index, adding one when the clip has none.
    function ensure() {
        if (!targetId)
            return -1
        if (effectIndex >= 0)
            return effectIndex
        timeline.addEffect([targetId], "lumetri")
        refresh()
        return effectIndex
    }
    function value(key, fallback) { return values[key] !== undefined ? values[key] : fallback }
    function text(key, fallback) { return strings[key] !== undefined && strings[key] !== "" ? strings[key] : fallback }
    function set(key, v) {
        const index = ensure()
        if (index >= 0)
            timeline.setParam(targetId, index, key, v, program.position)
    }
    function setText(key, v) {
        const index = ensure()
        if (index >= 0)
            timeline.setString(targetId, index, key, v)
    }
    function resetKeys(keys) {
        if (effectIndex < 0)
            return
        for (const p of effect.params)
            if (keys.includes(p.key))
                timeline.setParam(targetId, effectIndex, p.key, p.defaultValue, program.position)
        for (const s of effect.strings)
            if (keys.includes(s.key))
                timeline.setString(targetId, effectIndex, s.key, s.key === "look" || s.key === "curveHueSat" ? "" : "0,0;1,1")
    }

    // ---- Layout ----------------------------------------------------------------
    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 30
            color: Style.header
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 6
                spacing: 6
                Text {
                    Layout.fillWidth: true
                    text: panel.targetId ? qsTr("%1 · %2").arg(timeline.activeName).arg(panel.target.name || "")
                                         : qsTr("No clip under the playhead")
                    color: panel.targetId ? Style.text : Style.textFaint
                    font.pixelSize: Style.body
                    elide: Text.ElideMiddle
                }
                PCheckBox {
                    visible: panel.effect !== null
                    text: qsTr("fx")
                    checked: panel.effect ? panel.effect.enabled : false
                    onToggled: timeline.setEffectEnabled(panel.targetId, panel.effectIndex, checked)
                    PTip { text: qsTr("Turn the whole Lumetri grade on or off"); visible: parent.hovered }
                }
                IconButton {
                    icon: "undo"
                    iconSize: 12
                    enabled: panel.effect !== null
                    tip: qsTr("Reset Lumetri Color")
                    onClicked: timeline.resetEffect(panel.targetId, panel.effectIndex)
                }
            }
        }

        Flickable {
            id: scroller
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            enabled: panel.targetId !== 0
            opacity: enabled ? 1 : 0.45
            contentHeight: body.implicitHeight + 20
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            Column {
                id: body
                width: scroller.width
                spacing: 0

                // ---- Basic Correction ----
                Section {
                    id: basic
                    key: "basic"
                    title: qsTr("Basic Correction")
                    resetKeys: ["temperature", "tint", "exposure", "contrast", "highlights", "shadows", "whites", "blacks", "saturation", "vibrance"]
                    Sub { text: qsTr("White Balance") }
                    LumSlider { key: "temperature"; label: qsTr("Temperature"); from: -100; to: 100; colors: ["#3f7fe0", "#d8d8d8", "#e0b03f"] }
                    LumSlider { key: "tint"; label: qsTr("Tint"); from: -100; to: 100; colors: ["#3fc05a", "#d8d8d8", "#d04fc8"] }
                    Sub { text: qsTr("Tone") }
                    LumSlider { key: "exposure"; label: qsTr("Exposure"); from: -5; to: 5; decimals: 2 }
                    LumSlider { key: "contrast"; label: qsTr("Contrast"); from: -100; to: 100 }
                    LumSlider { key: "highlights"; label: qsTr("Highlights"); from: -100; to: 100 }
                    LumSlider { key: "shadows"; label: qsTr("Shadows"); from: -100; to: 100 }
                    LumSlider { key: "whites"; label: qsTr("Whites"); from: -100; to: 100 }
                    LumSlider { key: "blacks"; label: qsTr("Blacks"); from: -100; to: 100 }
                    LumSlider { key: "saturation"; label: qsTr("Saturation"); from: 0; to: 200; fallback: 100; colors: ["#8a8a8a", "#e04f4f"] }
                    LumSlider { key: "vibrance"; label: qsTr("Vibrance"); from: -100; to: 100 }
                }

                // ---- Creative ----
                Section {
                    key: "creative"
                    title: qsTr("Creative")
                    resetKeys: ["look", "lookIntensity", "fadedFilm", "creativeSharpen", "creativeVibrance", "creativeSaturation",
                                "shadowTintX", "shadowTintY", "highlightTintX", "highlightTintY", "tintBalance"]
                    Sub { text: qsTr("Look") }
                    RowLayout {
                        width: parent.width - 24
                        x: 12
                        spacing: 6
                        PComboBox {
                            id: lookBox
                            Layout.fillWidth: true
                            boxed: true
                            readonly property var entries: [{ name: qsTr("None"), path: "" }].concat(library.looks)
                                                           .concat([{ name: qsTr("Browse…"), path: "browse" }])
                            model: entries.map(e => e.name)
                            sections: [1, entries.length - 1]
                            currentIndex: {
                                const current = panel.text("look", "")
                                const i = entries.findIndex(e => e.path === current)
                                return i >= 0 ? i : 0
                            }
                            onActivated: (index) => {
                                const entry = entries[index]
                                if (entry.path === "browse")
                                    Ui.run("lumetri.browseLook")
                                else
                                    panel.setText("look", entry.path)
                            }
                        }
                    }
                    Text {
                        x: 12
                        width: parent.width - 24
                        visible: panel.text("look", "") !== "" && lookBox.currentIndex === 0
                        text: qsTr("Using %1").arg(panel.text("look", "").split("/").pop())
                        color: Style.textDim
                        font.pixelSize: Style.small
                        elide: Text.ElideMiddle
                    }
                    LumSlider { key: "lookIntensity"; label: qsTr("Intensity"); from: 0; to: 200; fallback: 100 }
                    Sub { text: qsTr("Adjustments") }
                    LumSlider { key: "fadedFilm"; label: qsTr("Faded Film"); from: 0; to: 100 }
                    LumSlider { key: "creativeSharpen"; label: qsTr("Sharpen"); from: 0; to: 100 }
                    LumSlider { key: "creativeVibrance"; label: qsTr("Vibrance"); from: -100; to: 100 }
                    LumSlider { key: "creativeSaturation"; label: qsTr("Saturation"); from: 0; to: 200; fallback: 100; colors: ["#8a8a8a", "#e04f4f"] }
                    Row {
                        x: 12
                        spacing: 18
                        topPadding: 6
                        ColorWheel { label: qsTr("Shadow Tint"); keyX: "shadowTintX"; keyY: "shadowTintY"; diameter: 104 }
                        ColorWheel { label: qsTr("Highlight Tint"); keyX: "highlightTintX"; keyY: "highlightTintY"; diameter: 104 }
                    }
                    LumSlider { key: "tintBalance"; label: qsTr("Tint Balance"); from: -100; to: 100 }
                }

                // ---- Curves ----
                Section {
                    key: "curves"
                    title: qsTr("Curves")
                    resetKeys: ["curveMaster", "curveRed", "curveGreen", "curveBlue", "curveHueSat"]
                    Sub { text: qsTr("RGB Curves") }
                    Row {
                        x: 12
                        spacing: 8
                        Repeater {
                            model: [{ key: "curveMaster", color: "#f0f0f0", tip: qsTr("Luma (all channels)") },
                                    { key: "curveRed", color: "#e5534b", tip: qsTr("Red") },
                                    { key: "curveGreen", color: "#57c46a", tip: qsTr("Green") },
                                    { key: "curveBlue", color: "#4a8ff0", tip: qsTr("Blue") }]
                            Rectangle {
                                required property var modelData
                                width: 16
                                height: 16
                                radius: 8
                                color: modelData.color
                                border.width: rgbCurve.channel === modelData.key ? 2 : 0
                                border.color: Style.accent
                                opacity: rgbCurve.channel === modelData.key ? 1 : 0.55
                                PTip { text: modelData.tip; visible: dotMouse.containsMouse }
                                MouseArea { id: dotMouse; anchors.fill: parent; hoverEnabled: true; onClicked: rgbCurve.channel = modelData.key }
                            }
                        }
                    }
                    CurveEditor {
                        id: rgbCurve
                        x: 12
                        width: Math.min(parent.width - 24, 280)
                        height: width
                        property string channel: "curveMaster"
                        curveKey: channel
                        value: panel.text(channel, "0,0;1,1")
                        onEdited: (v) => panel.setText(channel, v)
                        lineColor: channel === "curveRed" ? "#e5534b" : channel === "curveGreen" ? "#57c46a" : channel === "curveBlue" ? "#4a8ff0" : "#f0f0f0"
                    }
                    Sub { text: qsTr("Hue Saturation Curves: Hue vs Saturation") }
                    CurveEditor {
                        x: 12
                        width: Math.min(parent.width - 24, 280)
                        height: width * 0.55
                        curveKey: "curveHueSat"
                        value: panel.text("curveHueSat", "")
                        onEdited: (v) => panel.setText("curveHueSat", v)
                        periodic: true
                        lineColor: "#f0f0f0"
                    }
                    Text {
                        x: 12
                        width: parent.width - 24
                        wrapMode: Text.WordWrap
                        text: qsTr("Click to add points, drag to shape, Ctrl-click a point to remove it, double-click to reset.")
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                }

                // ---- Color Wheels ----
                Section {
                    key: "wheels"
                    title: qsTr("Color Wheels")
                    resetKeys: ["liftX", "liftY", "liftL", "gammaX", "gammaY", "gammaL", "gainX", "gainY", "gainL"]
                    Flow {
                        x: 12
                        width: parent.width - 24
                        spacing: 14
                        topPadding: 6
                        ColorWheel { label: qsTr("Shadows"); keyX: "liftX"; keyY: "liftY"; keyL: "liftL" }
                        ColorWheel { label: qsTr("Midtones"); keyX: "gammaX"; keyY: "gammaY"; keyL: "gammaL" }
                        ColorWheel { label: qsTr("Highlights"); keyX: "gainX"; keyY: "gainY"; keyL: "gainL" }
                    }
                }

                // ---- HSL Secondary ----
                Section {
                    key: "hsl"
                    title: qsTr("HSL Secondary")
                    resetKeys: ["hslOn", "hslHue", "hslRange", "hslSoftness", "hslSatMin", "hslLumMin", "hslLumMax", "hslHueShift", "hslSaturation", "hslLuminance"]
                    PCheckBox {
                        x: 12
                        text: qsTr("Key on a color range")
                        checked: panel.value("hslOn", 0) >= 0.5
                        onToggled: panel.set("hslOn", checked ? 1 : 0)
                    }
                    // The selected hue band over a hue strip.
                    Item {
                        x: 12
                        width: parent.width - 24
                        height: 16
                        Rectangle {
                            anchors.fill: parent
                            radius: 2
                            gradient: Gradient {
                                orientation: Gradient.Horizontal
                                GradientStop { position: 0.0; color: "#ff0000" }
                                GradientStop { position: 0.17; color: "#ffff00" }
                                GradientStop { position: 0.33; color: "#00ff00" }
                                GradientStop { position: 0.5; color: "#00ffff" }
                                GradientStop { position: 0.67; color: "#0000ff" }
                                GradientStop { position: 0.83; color: "#ff00ff" }
                                GradientStop { position: 1.0; color: "#ff0000" }
                            }
                        }
                        Repeater {
                            // The band can wrap past red, so draw it at -360, 0 and +360.
                            model: [-360, 0, 360]
                            Rectangle {
                                required property real modelData
                                readonly property real center: panel.value("hslHue", 0) + modelData
                                readonly property real range: panel.value("hslRange", 40)
                                x: (center - range / 2) / 360 * parent.width
                                width: range / 360 * parent.width
                                height: parent.height
                                color: "transparent"
                                border.color: "white"
                                border.width: 2
                                visible: panel.value("hslOn", 0) >= 0.5
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            enabled: panel.value("hslOn", 0) >= 0.5
                            onPressed: (e) => panel.set("hslHue", Math.round(Math.max(0, Math.min(1, e.x / width)) * 360))
                            onPositionChanged: (e) => { if (pressed) panel.set("hslHue", Math.round(Math.max(0, Math.min(1, e.x / width)) * 360)) }
                        }
                    }
                    LumSlider { key: "hslHue"; label: qsTr("Hue"); from: 0; to: 360; decimals: 0 }
                    LumSlider { key: "hslRange"; label: qsTr("Hue Range"); from: 1; to: 180; fallback: 40; decimals: 0 }
                    LumSlider { key: "hslSatMin"; label: qsTr("Min Saturation"); from: 0; to: 100; fallback: 10 }
                    LumSlider { key: "hslLumMin"; label: qsTr("Min Lightness"); from: 0; to: 100 }
                    LumSlider { key: "hslLumMax"; label: qsTr("Max Lightness"); from: 0; to: 100; fallback: 100 }
                    LumSlider { key: "hslSoftness"; label: qsTr("Softness"); from: 0; to: 100; fallback: 30 }
                    Sub { text: qsTr("Correction") }
                    LumSlider { key: "hslHueShift"; label: qsTr("Hue Shift"); from: -180; to: 180 }
                    LumSlider { key: "hslSaturation"; label: qsTr("Saturation"); from: 0; to: 200; fallback: 100 }
                    LumSlider { key: "hslLuminance"; label: qsTr("Lightness"); from: -100; to: 100 }
                }

                // ---- Vignette ----
                Section {
                    key: "vignette"
                    title: qsTr("Vignette")
                    resetKeys: ["vignetteAmount", "vignetteMidpoint", "vignetteFeather"]
                    LumSlider { key: "vignetteAmount"; label: qsTr("Amount"); from: -3; to: 3; decimals: 2; colors: ["#101010", "#8a8a8a", "#f0f0f0"] }
                    LumSlider { key: "vignetteMidpoint"; label: qsTr("Midpoint"); from: 0; to: 100; fallback: 50 }
                    LumSlider { key: "vignetteFeather"; label: qsTr("Feather"); from: 0; to: 100; fallback: 50 }
                }
            }
        }
    }

    // ---- Pieces ------------------------------------------------------------------

    // A collapsible Lumetri section with its own reset.
    component Section: Column {
        id: section
        property string key
        property string title
        property var resetKeys: []
        default property alias content: inner.data
        width: parent ? parent.width : 0
        Rectangle {
            width: parent.width
            height: 28
            color: sectionMouse.containsMouse ? Style.hover : Style.panelAlt
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
            Icon {
                x: 8
                anchors.verticalCenter: parent.verticalCenter
                name: panel.collapsed[section.key] ? "chevronRight" : "chevronDown"
                size: 9
                color: Style.textDim
            }
            Text {
                x: 24
                anchors.verticalCenter: parent.verticalCenter
                text: section.title
                color: Style.text
                font.pixelSize: Style.body
                font.weight: Font.DemiBold
            }
            MouseArea {
                id: sectionMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: {
                    const next = Object.assign({}, panel.collapsed)
                    next[section.key] = !next[section.key]
                    panel.collapsed = next
                }
            }
            IconButton {
                anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                icon: "undo"
                iconSize: 11
                tip: qsTr("Reset %1").arg(section.title)
                enabled: panel.effect !== null
                onClicked: panel.resetKeys(section.resetKeys)
            }
        }
        Column {
            id: inner
            visible: !panel.collapsed[section.key]
            width: parent.width
            spacing: 2
            topPadding: 6
            bottomPadding: 10
        }
    }

    component Sub: Text {
        x: 12
        topPadding: 6
        bottomPadding: 2
        color: Style.textDim
        font.pixelSize: Style.small
        font.weight: Font.DemiBold
    }

    // Label, slider, value. Double-click the label or track to reset.
    component LumSlider: Item {
        id: row
        property string key
        property string label
        property real from: -100
        property real to: 100
        property real fallback: 0
        property int decimals: 1
        property var colors: []
        readonly property real current: panel.value(key, fallback)
        width: parent ? parent.width : 0
        height: 24
        Text {
            id: rowLabel
            x: 12
            width: 96
            anchors.verticalCenter: parent.verticalCenter
            text: row.label
            color: Math.abs(row.current - row.fallback) > 1e-6 ? Style.text : Style.textDim
            font.pixelSize: Style.body
            elide: Text.ElideRight
            MouseArea { anchors.fill: parent; onDoubleClicked: panel.set(row.key, row.fallback) }
        }
        Slider {
            id: track
            anchors { left: rowLabel.right; leftMargin: 6; right: number.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
            from: row.from
            to: row.to
            value: row.current
            focusPolicy: Qt.NoFocus
            onMoved: panel.set(row.key, Math.round(value * Math.pow(10, row.decimals)) / Math.pow(10, row.decimals))
            background: Rectangle {
                x: track.leftPadding
                y: track.topPadding + track.availableHeight / 2 - height / 2
                width: track.availableWidth
                height: row.colors.length > 0 ? 4 : 2
                radius: 2
                color: "#3a3a3a"
                gradient: row.colors.length > 0 ? trackGradient : null
                Gradient {
                    id: trackGradient
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: row.colors[0] || "#3a3a3a" }
                    GradientStop { position: 0.5; color: row.colors.length > 2 ? row.colors[1] : (row.colors[0] || "#3a3a3a") }
                    GradientStop { position: 1; color: row.colors[row.colors.length - 1] || "#3a3a3a" }
                }
                // The default value, as a tick.
                Rectangle {
                    x: (row.fallback - row.from) / (row.to - row.from) * parent.width - 0.5
                    y: -3
                    width: 1
                    height: parent.height + 6
                    color: Style.textFaint
                }
            }
            handle: Rectangle {
                x: track.leftPadding + track.visualPosition * (track.availableWidth - width)
                y: track.topPadding + track.availableHeight / 2 - height / 2
                width: 10
                height: 10
                radius: 5
                color: track.pressed ? "white" : "#d8d8d8"
                border.color: "#202020"
            }
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.NoButton
                onDoubleClicked: panel.set(row.key, row.fallback)
            }
            TapHandler { onDoubleTapped: panel.set(row.key, row.fallback) }
        }
        HotNumber {
            id: number
            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
            width: 44
            value: row.current
            from: row.from
            to: row.to
            decimals: row.decimals
            step: (row.to - row.from) / 400
            onEdited: (v) => panel.set(row.key, v)
        }
    }

    // A color wheel: drag the puck to push the color, double-click to
    // center it. With `keyL`, a level slider beside it.
    component ColorWheel: Column {
        id: wheel
        property string label
        property string keyX
        property string keyY
        property string keyL
        property real diameter: 116
        readonly property real vx: panel.value(keyX, 0)
        readonly property real vy: panel.value(keyY, 0)
        spacing: 4
        Text {
            text: wheel.label
            color: Style.textDim
            font.pixelSize: Style.small
            anchors.horizontalCenter: parent.horizontalCenter
        }
        Row {
            spacing: 6
            Slider {
                id: level
                visible: wheel.keyL !== ""
                orientation: Qt.Vertical
                height: wheel.diameter
                width: 14
                from: -100
                to: 100
                value: wheel.keyL ? panel.value(wheel.keyL, 0) : 0
                focusPolicy: Qt.NoFocus
                onMoved: panel.set(wheel.keyL, Math.round(value))
                background: Rectangle {
                    x: level.leftPadding + level.availableWidth / 2 - width / 2
                    y: level.topPadding
                    width: 3
                    height: level.availableHeight
                    radius: 1.5
                    gradient: Gradient {
                        GradientStop { position: 0; color: "#f0f0f0" }
                        GradientStop { position: 1; color: "#101010" }
                    }
                }
                handle: Rectangle {
                    x: level.leftPadding + level.availableWidth / 2 - width / 2
                    y: level.topPadding + level.visualPosition * (level.availableHeight - height)
                    width: 12
                    height: 6
                    radius: 2
                    color: level.pressed ? "white" : "#d8d8d8"
                    border.color: "#202020"
                }
                TapHandler { onDoubleTapped: panel.set(wheel.keyL, 0) }
            }
            Item {
                width: wheel.diameter
                height: wheel.diameter
                Shape {
                    anchors.fill: parent
                    layer.enabled: true
                    layer.samples: 4
                    ShapePath {
                        strokeColor: "#151515"
                        strokeWidth: 1
                        fillGradient: ConicalGradient {
                            centerX: wheel.diameter / 2
                            centerY: wheel.diameter / 2
                            angle: 0
                            // Hue at each angle matches lumetri::wheelColor().
                            GradientStop { position: 0.000; color: Qt.hsva(0.95, 0.75, 0.9, 1) }
                            GradientStop { position: 0.167; color: Qt.hsva(0.117, 0.75, 0.9, 1) }
                            GradientStop { position: 0.333; color: Qt.hsva(0.283, 0.75, 0.9, 1) }
                            GradientStop { position: 0.500; color: Qt.hsva(0.45, 0.75, 0.9, 1) }
                            GradientStop { position: 0.667; color: Qt.hsva(0.617, 0.75, 0.9, 1) }
                            GradientStop { position: 0.833; color: Qt.hsva(0.783, 0.75, 0.9, 1) }
                            GradientStop { position: 1.000; color: Qt.hsva(0.95, 0.75, 0.9, 1) }
                        }
                        PathAngleArc {
                            centerX: wheel.diameter / 2
                            centerY: wheel.diameter / 2
                            radiusX: wheel.diameter / 2 - 1
                            radiusY: wheel.diameter / 2 - 1
                            startAngle: 0
                            sweepAngle: 360
                        }
                    }
                    ShapePath {
                        strokeWidth: -1
                        fillGradient: RadialGradient {
                            centerX: wheel.diameter / 2
                            centerY: wheel.diameter / 2
                            centerRadius: wheel.diameter / 2
                            focalX: centerX
                            focalY: centerY
                            GradientStop { position: 0.0; color: "#ff7a7a7a" }
                            GradientStop { position: 1.0; color: "#007a7a7a" }
                        }
                        PathAngleArc {
                            centerX: wheel.diameter / 2
                            centerY: wheel.diameter / 2
                            radiusX: wheel.diameter / 2 - 1
                            radiusY: wheel.diameter / 2 - 1
                            startAngle: 0
                            sweepAngle: 360
                        }
                    }
                }
                // Crosshair at the center.
                Rectangle { anchors.centerIn: parent; width: 9; height: 1; color: "#40000000" }
                Rectangle { anchors.centerIn: parent; width: 1; height: 9; color: "#40000000" }
                Rectangle {
                    id: puck
                    width: 10
                    height: 10
                    radius: 5
                    x: wheel.diameter / 2 + wheel.vx * (wheel.diameter / 2 - 6) - width / 2
                    y: wheel.diameter / 2 - wheel.vy * (wheel.diameter / 2 - 6) - height / 2
                    color: "transparent"
                    border.color: "white"
                    border.width: 2
                    Rectangle { anchors.fill: parent; anchors.margins: -1; radius: width / 2; color: "transparent"; border.color: "#80000000" }
                }
                MouseArea {
                    anchors.fill: parent
                    preventStealing: true
                    cursorShape: Qt.CrossCursor
                    // Shift moves the puck ten times finer.
                    property real startX
                    property real startY
                    property real originX
                    property real originY
                    function place(e) {
                        const r = wheel.diameter / 2 - 6
                        let x, y
                        if (e.modifiers & Qt.ShiftModifier) {
                            x = originX + (e.x - startX) / r / 10
                            y = originY - (e.y - startY) / r / 10
                        } else {
                            x = (e.x - wheel.diameter / 2) / r
                            y = -(e.y - wheel.diameter / 2) / r
                        }
                        const length = Math.hypot(x, y)
                        if (length > 1) {
                            x /= length
                            y /= length
                        }
                        panel.set(wheel.keyX, Math.round(x * 1000) / 1000)
                        panel.set(wheel.keyY, Math.round(y * 1000) / 1000)
                    }
                    onPressed: (e) => {
                        startX = e.x
                        startY = e.y
                        originX = wheel.vx
                        originY = wheel.vy
                        if (!(e.modifiers & Qt.ShiftModifier))
                            place(e)
                    }
                    onPositionChanged: (e) => { if (pressed) place(e) }
                    onDoubleClicked: { panel.set(wheel.keyX, 0); panel.set(wheel.keyY, 0) }
                }
            }
        }
    }
}
