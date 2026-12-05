pragma Singleton
import QtQuick

// Premiere Pro's dark interface: near-black frame, charcoal panels, crisp
// light text, one blue for anything live. Brightness follows Preferences >
// Appearance; the highlight is Premiere blue or the Omarchy accent.
QtObject {
    // Appearance > Color Theme: Darkest, Dark or Light. Light turns the gray
    // ramp over: panels go pale and text dark.
    readonly property string themeName: typeof prefs !== "undefined" ? prefs.appearanceTheme || "dark" : "dark"
    readonly property bool light: themeName === "light"
    // The system draws dialog windows' title bars (and macOS its menus) in
    // the theme's own brightness, not the desktop's.
    onLightChanged: Qt.styleHints.colorScheme = light ? Qt.Light : Qt.Dark
    Component.onCompleted: Qt.styleHints.colorScheme = light ? Qt.Light : Qt.Dark
    readonly property real lift: themeName === "darkest" ? -0.045 : (typeof prefs !== "undefined" ? prefs.appearanceBrightness : 0) * 0.035
    function gray(v) {
        const x = light ? 0.97 - v * 0.62 : Math.max(0, Math.min(1, v + lift))
        return Qt.rgba(x, x, x, 1)
    }
    // Appearance > Contrast: lines, field borders and dim text pushed away
    // from the panels (high) or toward them (low).
    readonly property real contrast: typeof prefs === "undefined" ? 0 : prefs.appearanceContrast === "high" ? 1 : prefs.appearanceContrast === "low" ? -1 : 0
    function edge(v) { return gray(v + contrast * 0.09) }
    function ink(v) {
        const pushed = v + contrast * (v > 0.8 ? 0.06 : 0.14)
        const x = Math.max(0, Math.min(1, light ? 1.02 - pushed : pushed))
        return Qt.rgba(x, x, x, 1)
    }
    // The brightest text, for headings and values ("white" in the dark themes).
    readonly property color strong: light ? "#111111" : "white"
    // Tooltips and floating badges.
    readonly property color tipBack: light ? "#fafafa" : "#2a2a2a"
    readonly property color tipBorder: light ? "#b4b4b4" : "#4a4a4a"

    readonly property color window: gray(0.071)
    readonly property color panel: gray(0.137)
    readonly property color panelAlt: gray(0.114)
    readonly property color header: gray(0.118)
    readonly property color raised: gray(0.196)
    readonly property color field: gray(0.090)
    readonly property color fieldBorder: edge(0.267)
    readonly property color border: contrast > 0 ? gray(0.0) : gray(0.035)
    readonly property color line: edge(0.220)
    readonly property color hover: gray(0.235)
    readonly property color pressed: gray(0.290)
    readonly property color menu: gray(0.165)
    // macOS's own menus, opaque: a hairline rim inside a dark outline, rows a
    // little larger than the panels' text, shortcuts and arrows in the
    // secondary label colour.
    readonly property color menuRim: light ? "#c8c8c8" : Qt.rgba(1, 1, 1, 0.14)
    readonly property color menuOutline: light ? "#33000000" : "#cc000000"
    readonly property color menuSecondary: light ? Qt.rgba(0, 0, 0, 0.5) : Qt.rgba(1, 1, 1, 0.5)
    readonly property color menuDisabled: light ? Qt.rgba(0, 0, 0, 0.26) : Qt.rgba(1, 1, 1, 0.26)
    readonly property color menuSeparator: light ? Qt.rgba(0, 0, 0, 0.1) : Qt.rgba(1, 1, 1, 0.1)
    readonly property int menuFont: body + 2
    readonly property int menuRow: 22
    readonly property int menuRadius: 10
    readonly property color text: ink(0.925)
    readonly property color textDim: ink(0.663)
    readonly property color textFaint: ink(0.431)
    readonly property color accent: (typeof prefs !== "undefined" && prefs.appearanceHighlight === "accent") ? theme.accent : "#2d8ceb"
    readonly property color accentText: (typeof prefs !== "undefined" && prefs.appearanceHighlight === "accent") ? theme.accentForeground : "white"
    readonly property color selection: Qt.alpha(accent, 0.32)
    readonly property color videoClip: "#6f9bd6"
    // Premiere's audio clips: a green name strip over a light lane with the
    // waveform drawn in green.
    readonly property color audioClip: "#1f7a4f"
    readonly property color audioClipSelected: "#2c9a66"
    readonly property color audioLane: "#c9cbc9"
    readonly property color audioLaneSelected: "#e8eae8"
    readonly property color waveform: "#1d7a4c"
    readonly property color waveformSelected: "#13623b"
    readonly property color titleClip: "#e08ac1"
    readonly property color sequenceClip: "#e6b35a"
    readonly property color marker: "#57c46a"
    // Premiere's eight marker colors, in its order.
    readonly property var markerColors: ["#4fb54e", "#e0453b", "#b25cd6", "#f08a2c", "#e9d23a", "#f2f2f2", "#3e8ee0", "#3cc7d3"]
    function markerColor(index) { return markerColors[Math.max(0, Math.min(7, index || 0))] }
    readonly property color transition: "#d9b7e3"
    readonly property color danger: "#ef5a52"
    readonly property color warning: "#e8b13c"
    // The application's font (the system's interface font: SF Pro on macOS),
    // so every Text and control matches native windows and menus.
    readonly property string font: Qt.application.font.family
    readonly property int small: (typeof prefs !== "undefined" ? prefs.appearanceFontSize : 11) - 1
    readonly property int body: (typeof prefs !== "undefined" ? prefs.appearanceFontSize : 11)
    readonly property int title: body + 1
    readonly property int radius: Math.min(3, theme.radius)

    // Premiere Pro 25's label colors, in its order.
    readonly property var builtInLabels: [
        { name: qsTr("Violet"), color: "#3a10a8" }, { name: qsTr("Iris"), color: "#1e4a65" },
        { name: qsTr("Caribbean"), color: "#355517" }, { name: qsTr("Lavender"), color: "#6b1c83" },
        { name: qsTr("Cerulean"), color: "#24545a" }, { name: qsTr("Forest"), color: "#404a12" },
        { name: qsTr("Rose"), color: "#801935" }, { name: qsTr("Mango"), color: "#7f4018" },
        { name: qsTr("Purple"), color: "#580eb0" }, { name: qsTr("Blue"), color: "#1a2c95" },
        { name: qsTr("Teal"), color: "#1f4d44" }, { name: qsTr("Magenta"), color: "#791d57" },
        { name: qsTr("Tan"), color: "#6c5c48" }, { name: qsTr("Green"), color: "#2a5c2e" },
        { name: qsTr("Brown"), color: "#583d13" }, { name: qsTr("Yellow"), color: "#6d6729" }
    ]
    // The sixteen as Preferences > Labels renames and recolors them.
    readonly property var labels: {
        const names = typeof prefs !== "undefined" ? prefs.labelNames || [] : []
        const colors = typeof prefs !== "undefined" ? prefs.labelColors || [] : []
        return builtInLabels.map((l, i) => ({ name: names[i] || l.name, color: colors[i] || l.color }))
    }
    function labelColor(index, fallback) { return index >= 0 && index < labels.length ? labels[index].color : fallback }
    // Label Defaults: the label an item of a kind shows until it gets its
    // own ("bin", "sequence", "video", "audio", "movie", "still", "title",
    // "adjustment"); -1 keeps the kind's color.
    function defaultLabel(kind) {
        if (typeof prefs === "undefined")
            return -1
        const key = "label" + kind.charAt(0).toUpperCase() + kind.slice(1)
        return prefs[key] === undefined ? -1 : prefs[key]
    }
    function itemColor(label, kind, fallback) { return labelColor(label >= 0 ? label : defaultLabel(kind), fallback) }

    // 24-unit icons: f is filled, s is stroked (w wide).
    readonly property var icons: ({
        play: { f: "M7 4.5 L19.5 12 L7 19.5 Z" },
        pause: { f: "M6 5 H10 V19 H6 Z M14 5 H18 V19 H14 Z" },
        playBack: { f: "M17 4.5 L4.5 12 L17 19.5 Z" },
        stepBack: { c: [1, 0], f: "M15.5 6 L6.5 12 L15.5 18 Z M17 6 H19.4 V18 H17 Z" },
        stepForward: { c: [-1, 0], f: "M4.6 6 H7 V18 H4.6 Z M8.5 6 L17.5 12 L8.5 18 Z" },
        toStart: { f: "M5 5 H7 V19 H5 Z M19 5 L9 12 L19 19 Z" },
        toEnd: { f: "M17 5 H19 V19 H17 Z M5 5 L15 12 L5 19 Z" },
        markIn: { s: "M15.5 3.5 C11.6 3.5 12 6 12 8.5 C12 10.6 11.2 12 8.8 12 C11.2 12 12 13.4 12 15.5 C12 18 11.6 20.5 15.5 20.5", w: 2 },
        markOut: { s: "M8.5 3.5 C12.4 3.5 12 6 12 8.5 C12 10.6 12.8 12 15.2 12 C12.8 12 12 13.4 12 15.5 C12 18 12.4 20.5 8.5 20.5", w: 2 },
        goIn: { s: "M8.5 4 C5.6 4 5.9 6.2 5.9 8.6 C5.9 10.7 5.2 12 3.4 12 C5.2 12 5.9 13.3 5.9 15.4 C5.9 17.8 5.6 20 8.5 20 M21 12 H12", f: "M10 12 L15 8 V16 Z", w: 1.9 },
        goOut: { s: "M15.5 4 C18.4 4 18.1 6.2 18.1 8.6 C18.1 10.7 18.8 12 20.6 12 C18.8 12 18.1 13.3 18.1 15.4 C18.1 17.8 18.4 20 15.5 20 M3 12 H12", f: "M14 12 L9 8 V16 Z", w: 1.9 },
        insert: { f: "M10 2 H14 V10 H18 L12 16 L6 10 H10 Z", s: "M2 21 H8 M16 21 H22", w: 2.4 },
        overwrite: { f: "M10 2 H14 V8 H18 L12 14 L6 8 H10 Z M3 17 H21 V22 H3 Z" },
        lift: { c: [0, -0.5], f: "M8 3 H16 V11 H8 Z M12 4.8 L14.4 8.6 H9.6 Z M2 13.5 H9.5 V20 H2 Z M14.5 13.5 H22 V20 H14.5 Z" },
        extract: { c: [0, -0.5], f: "M8 3 H16 V11 H8 Z M12 4.8 L14.4 8.6 H9.6 Z M2 13.5 H7.5 V20 H2 Z M16.5 13.5 H22 V20 H16.5 Z M8.5 13.8 L11.6 16.75 L8.5 19.7 Z M15.5 13.8 L12.4 16.75 L15.5 19.7 Z" },
        select: { f: "M6 2.5 V19.5 L10.2 15.4 L13 21.5 L15.8 20.3 L13 14.3 L18.8 14.3 Z" },
        trackForward: { s: "M3 4.5 H6 M9 4.5 H11 M3 19.5 H6 M9 19.5 H11 M3 7.5 V10 M3 14 V16.5", f: "M11 9 H15.5 V5.2 L22 12 L15.5 18.8 V15 H11 Z", w: 1.8 },
        trackBackward: { s: "M21 4.5 H18 M15 4.5 H13 M21 19.5 H18 M15 19.5 H13 M21 7.5 V10 M21 14 V16.5", f: "M13 9 H8.5 V5.2 L2 12 L8.5 18.8 V15 H13 Z", w: 1.8 },
        ripple: { s: "M10 3 V21 M10 3 H13 M10 21 H13", f: "M2 12 L8 7 V17 Z M22 12 L15 7 V17 Z", w: 2.2 },
        roll: { s: "M12 3 V21", f: "M2 12 L9.5 6 V18 Z M22 12 L14.5 6 V18 Z", w: 2.4 },
        razor: { c: [1, -1], f: "M2.5 15.2 L15.2 2.5 L21.5 8.8 L8.8 21.5 Z M9.6 12.6 L12.6 9.6 L14.4 11.4 L11.4 14.4 Z M15.2 2.5 L17.2 0.5 L23.5 6.8 L21.5 8.8 Z" },
        spectralRepair: { s: "M3 5 H21 M3 9.5 H21 M3 14 H21 M3 18.5 H21", f: "M8 7.5 H16 V16.5 H8 Z", w: 1.2 },
        slip: { s: "M3 4 V20 M21 4 V20 M9 12 H15", f: "M5.5 12 L10.5 7.5 V16.5 Z M18.5 12 L13.5 7.5 V16.5 Z", w: 2.2 },
        hand: { f: "M8 11.5 V5.5 A1.5 1.5 0 0 1 11 5.5 V10 V4 A1.5 1.5 0 0 1 14 4 V10 V5 A1.5 1.5 0 0 1 17 5 V11 V8.5 A1.5 1.5 0 0 1 20 8.5 V14 C20 18.4 17 21.5 12.8 21.5 C9.8 21.5 8 19.8 6.4 17.2 L3.4 12.4 A1.6 1.6 0 0 1 6 10.6 Z" },
        magnet: { c: [0, 0.88], s: "M6.5 20 V11.5 A5.5 5.5 0 0 1 17.5 11.5 V20", w: 3.6 },
        link: { f: "M2.5 4 H13.5 V10.5 H2.5 Z M10.5 13.5 H21.5 V20 H10.5 Z", s: "M18 3.5 L6 20.5", w: 2 },
        marker: { f: "M7 3.5 H17 A1.5 1.5 0 0 1 18.5 5 V13.6 L12 20.5 L5.5 13.6 V5 A1.5 1.5 0 0 1 7 3.5 Z" },
        plus: { s: "M12 5 V19 M5 12 H19", w: 2.4 },
        trash: { s: "M4 6.5 H20 M9.5 6.5 V4 H14.5 V6.5 M6 6.5 L7 20.5 H17 L18 6.5 M10 10.5 V16.5 M14 10.5 V16.5", w: 1.7 },
        list: { s: "M4 6 H20 M4 12 H20 M4 18 H20", w: 2.2 },
        grid: { f: "M4 4 H10.5 V10.5 H4 Z M13.5 4 H20 V10.5 H13.5 Z M4 13.5 H10.5 V20 H4 Z M13.5 13.5 H20 V20 H13.5 Z" },
        exportArrow: { s: "M12 15 V3 M7 8 L12 3 L17 8 M5 13 V21 H19 V13", w: 2.2 },
        eye: { s: "M2 12 C5 6 19 6 22 12 C19 18 5 18 2 12 Z", f: "M12 8.6 A3.4 3.4 0 1 1 11.99 8.6 Z", w: 1.8 },
        eyeOff: { s: "M2 12 C5 6.5 19 6.5 22 12 C19 17.5 5 17.5 2 12 Z M4 4 L20 20", w: 1.8 },
        lock: { f: "M5 10.5 H19 V21 H5 Z M11 14 H13 V18 H11 Z", s: "M8 10.5 V7.5 A4 4 0 0 1 16 7.5 V10.5", w: 2 },
        unlock: { f: "M5 10.5 H19 V21 H5 Z M11 14 H13 V18 H11 Z", s: "M8 10.5 V7.5 A4 4 0 0 1 15.8 6.3", w: 2 },
        speaker: { c: [0.5, 0], f: "M3 9 H7.5 L13 4.5 V19.5 L7.5 15 H3 Z", s: "M16 8.5 A5 5 0 0 1 16 15.5 M18.5 6 A8.5 8.5 0 0 1 18.5 18", w: 1.8 },
        speakerLow: { c: [-1, 0], f: "M3 9 H7.5 L13 4.5 V19.5 L7.5 15 H3 Z", s: "M16 8.5 A5 5 0 0 1 16 15.5", w: 1.8 },
        speakerMuted: { c: [0.5, 0], f: "M3 9 H7.5 L13 4.5 V19.5 L7.5 15 H3 Z", s: "M16 9 L21.5 14.5 M21.5 9 L16 14.5", w: 1.8 },
        camera: { f: "M2.5 8 A2 2 0 0 1 4.5 6 H7.6 L9.3 3.8 H14.7 L16.4 6 H19.5 A2 2 0 0 1 21.5 8 V18 A2 2 0 0 1 19.5 20 H4.5 A2 2 0 0 1 2.5 18 Z M12 8.6 A4.3 4.3 0 1 0 12.01 8.6 Z M12 10.8 A2.1 2.1 0 1 1 11.99 10.8 Z" },
        safe: { s: "M3 5 H21 V19 H3 Z M7 8.5 H17 V15.5 H7 Z", w: 1.6 },
        folder: { f: "M2.5 5 A1 1 0 0 1 3.5 4 H9.5 L11.5 6.5 H20.5 A1 1 0 0 1 21.5 7.5 V19 A1 1 0 0 1 20.5 20 H3.5 A1 1 0 0 1 2.5 19 Z" },
        search: { s: "M10 3.5 A6.5 6.5 0 1 1 9.99 3.5 Z M15 15 L21 21", w: 2.2 },
        close: { s: "M6 6 L18 18 M18 6 L6 18", w: 2.2 },
        undo: { s: "M8 13 L3.5 8.5 L8 4 M3.5 8.5 H14 A6 6 0 0 1 14 20.5 H10", w: 2.2 },
        redo: { s: "M16 13 L20.5 8.5 L16 4 M20.5 8.5 H10 A6 6 0 0 0 10 20.5 H14", w: 2.2 },
        wave: { s: "M3 12 H4.5 M7 8.5 V15.5 M10.5 5 V19 M14 8 V16 M17.5 10 V14 M21 12 H19.5", w: 2.2 },
        film: { s: "M4.5 4 H19.5 V20 H4.5 Z M8.5 4 V20 M15.5 4 V20 M4.5 9.3 H8.5 M4.5 14.7 H8.5 M15.5 9.3 H19.5 M15.5 14.7 H19.5", w: 1.8 },
        power: { c: [0, -0.88], s: "M12 3 V11 M7 6.2 A7.5 7.5 0 1 0 17 6.2", w: 2 },
        playInOut: { s: "M6 4 H3 V20 H6 M18 4 H21 V20 H18", f: "M9 7 L16 12 L9 17 Z", w: 1.8 },
        loop: { s: "M17 2.5 L20.5 6 L17 9.5 M3.5 12 V10 A4 4 0 0 1 7.5 6 H20 M7 21.5 L3.5 18 L7 14.5 M20.5 12 V14 A4 4 0 0 1 16.5 18 H4", w: 2 },
        wrench: { f: "M21 6.6 L17.9 9.7 L14.6 9.4 L14.3 6.1 L17.4 3 A6 6 0 0 0 9.8 10.4 L3 17.2 A2.6 2.6 0 0 0 6.8 21 L13.6 14.2 A6 6 0 0 0 21 6.6 Z" },
        chevronDown: { s: "M6 9 L12 15 L18 9", w: 2.2 },
        help: { s: "M9 9 A3 3 0 1 1 13 11.8 C12.3 12.2 12 12.8 12 13.6 V14.5 M12 18 V18.5", w: 2.4 },
        type: { f: "M4 3.5 H20 V8.5 H17.8 V6 H13.4 V18.2 H16 V20.5 H8 V18.2 H10.6 V6 H6.2 V8.5 H4 Z" },
        verticalType: { f: "M3.5 4 V20 H8.5 V17.8 H6 V13.4 H18.2 V16 H20.5 V8 H18.2 V10.6 H6 V6.2 H8.5 V4 Z" },
        polygon: { c: [0, -0.5], s: "M12 3.5 L20.5 9.6 L17.3 19.5 H6.7 L3.5 9.6 Z", w: 1.8 },
        objectMask: { s: "M4 9 V5.5 A1.5 1.5 0 0 1 5.5 4 H9 M15 4 H18.5 A1.5 1.5 0 0 1 20 5.5 V9 M20 15 V18.5 A1.5 1.5 0 0 1 18.5 20 H15 M9 20 H5.5 A1.5 1.5 0 0 1 4 18.5 V15 M9 8.5 C11 7.2 14.5 7.5 15.4 10 C16.3 12.6 14 15.8 11.4 15.6 C8.8 15.4 7.2 11 9 8.5 Z", w: 1.6 },
        zoom: { s: "M10 3.5 A6.5 6.5 0 1 1 9.99 3.5 Z M15 15 L21 21 M7 10 H13 M10 7 V13", w: 2 },
        pen: { f: "M12 2 L19.5 11 L15.6 21.5 H8.4 L4.5 11 Z M11.2 6.5 H12.8 V12.2 A1.9 1.9 0 1 1 11.2 12.2 Z" },
        eyedropper: { s: "M4 20 L5 17 L13 9 L15 11 L7 19 Z M11 7 L17 13 M14 4.5 Q16 3 18 5 L19 6 Q21 8 19.5 10 L16 13 L11 8 Z", w: 1.6 },
        settings: { s: "M4 7 H20 M4 12 H20 M4 17 H20", f: "M8 5 A2 2 0 1 1 7.99 5 Z M15 10 A2 2 0 1 1 14.99 10 Z M10 15 A2 2 0 1 1 9.99 15 Z", w: 1.6 },
        fx: { c: [2.12, 0], s: "M8.5 20.5 C10.5 20.5 10.8 18.6 11.2 15 L12.2 6.5 C12.6 3.6 13.6 3.5 15.5 3.5 M8 10 H14.5 M14.2 13 L20 20 M20 13 L14.2 20", w: 1.7 },
        keyframe: { f: "M12 3 L21 12 L12 21 L3 12 Z" },
        stopwatch: { s: "M12 7.5 A6.8 6.8 0 1 1 11.99 7.5 Z M12 14.3 L14.6 11.7 M10 3.2 H14 M12 3.2 V7.5 M18 7 L19.4 5.6", w: 1.7 },
        chevronRight: { s: "M9 6 L15 12 L9 18", w: 2.2 },
        chevronUp: { s: "M6 15 L12 9 L18 15", w: 2.2 },
        import: { c: [0, -0.5], s: "M12 3 V14 M7.5 9.5 L12 14 L16.5 9.5 M4 15 V20 H20 V15", w: 1.8 },
        chevronLeft: { s: "M15 6 L9 12 L15 18", w: 2.2 },
        maximize: { s: "M4 9 V4 H9 M15 4 H20 V9 M20 15 V20 H15 M9 20 H4 V15", w: 2 },
        mixer: { s: "M6 4 V20 M12 4 V20 M18 4 V20", f: "M4 13 H8 V16 H4 Z M10 7 H14 V10 H10 Z M16 11 H20 V14 H16 Z", w: 1.8 },
        sequence: { c: [0, 1], f: "M3 5 H21 V9 H3 Z M3 11 H14 V15 H3 Z M3 17 H18 V21 H3 Z" },
        proxy: { c: [0, 1], s: "M4 6 H14 V16 H4 Z M10 10 H20 V20 H10 Z", w: 1.8 },
        record: { f: "M12 5 A7 7 0 1 1 11.99 5 Z" },
        transition: { f: "M3 5 L12 12 L3 19 Z M21 5 L12 12 L21 19 Z" },
        stop: { f: "M8 6 H16 A2 2 0 0 1 18 8 V16 A2 2 0 0 1 16 18 H8 A2 2 0 0 1 6 16 V8 A2 2 0 0 1 8 6 Z" },
        check: { s: "M5 12.5 L10 17.5 L19 7", w: 2.4 },
        dot: { f: "M12 9 A3 3 0 1 1 11.99 9 Z" },
        slide: { s: "M3 4 V20 M21 4 V20", f: "M7 7.5 H17 V16.5 H7 Z M9.5 12 L12 9.8 V14.2 Z M14.5 12 L12 9.8 V14.2 Z", w: 2.2 },
        rateStretch: { s: "M3 5 V19 M21 5 V19 M6 12 H18 M9 9 L6 12 L9 15 M15 9 L18 12 L15 15", w: 1.8 },
        ellipse: { s: "M12 5 C17 5 21 8 21 12 C21 16 17 19 12 19 C7 19 3 16 3 12 C3 8 7 5 12 5 Z", w: 1.8 },
        rectangle: { s: "M4 6 H20 V18 H4 Z", w: 1.8 },
        star: { f: "M12 3 L14.6 9 L21 9.6 L16.2 13.8 L17.6 20.2 L12 16.8 L6.4 20.2 L7.8 13.8 L3 9.6 L9.4 9 Z" },
        // Essential Sound types, as the badges on audio clips.
        soundDialogue: { f: "M3 21 V17.5 C3 16 3.8 15 5 14.3 C4 13 3.5 11.5 3.5 10 A6.5 6.5 0 0 1 15.6 7 L17 10.6 H15.4 V13.2 A2.2 2.2 0 0 1 13.2 15.4 H11.5 V21 Z", s: "M18.6 7.2 A5 5 0 0 1 18.6 13.8 M20.8 5 A8.2 8.2 0 0 1 20.8 16", w: 1.6 },
        soundMusic: { s: "M9 18 V5.5 L19.5 3.5 V16", f: "M5.5 18 A3 2.6 0 1 0 11.5 18 A3 2.6 0 1 0 5.5 18 Z M16 16 A3 2.6 0 1 0 22 16 A3 2.6 0 1 0 16 16 Z", w: 1.8 },
        soundSfx: { f: "M12 2 L14 8.5 L20.5 6 L16.5 11.5 L22 15 L15.2 15.6 L15.5 22 L11.6 17 L7 21.5 L7.8 15.5 L2 14 L7.5 10.6 L4 4.5 L10.1 7.6 Z" },
        soundAmbience: { s: "M3 9 C6 6 9 12 12 9 C15 6 18 12 21 9 M3 15.5 C6 12.5 9 18.5 12 15.5 C15 12.5 18 18.5 21 15.5", w: 1.8 },
        mic: { s: "M12 3 A2.8 2.8 0 0 1 14.8 5.8 V11.2 A2.8 2.8 0 0 1 9.2 11.2 V5.8 A2.8 2.8 0 0 1 12 3 Z M6 11 A6 6 0 0 0 18 11 M12 17 V21 M8.5 21 H15.5", w: 1.7 },
        freeform: { c: [0, -0.5], s: "M3 4 H14 V12", f: "M6 7 H17 V15 H6 Z M9 11 H21.5 V20 H9 Z", w: 1.6 },
        ruler: { s: "M3 8 H21 V16 H3 Z M7 8 V11 M11 8 V12 M15 8 V11 M19 8 V12", w: 1.6 },
        keyboard: { s: "M2.5 6 H21.5 V18 H2.5 Z M6 10 H6.01 M10 10 H10.01 M14 10 H14.01 M18 10 H18.01 M7 14.5 H17", w: 1.8 },
        addMarker: { f: "M7 3.5 H17 A1.5 1.5 0 0 1 18.5 5 V13.6 L12 20.5 L5.5 13.6 V5 A1.5 1.5 0 0 1 7 3.5 Z" },
        clearIn: { c: [2.5, 0], s: "M15 4 H9 V20 H15 M14 10 L20 16 M20 10 L14 16", w: 2 },
        clearOut: { c: [-2.5, 0], s: "M9 4 H15 V20 H9 M4 10 L10 16 M10 10 L4 16", w: 2 },
        markClip: { s: "M8 4 H4 V20 H8 M16 4 H20 V20 H16", f: "M9 9 H15 V15 H9 Z", w: 2 },
        prevMarker: { c: [1, -1], f: "M16 4 H22 V11 L19 14 L16 11 Z M13 6 L4 12 L13 18 Z" },
        nextMarker: { c: [-1, -1], f: "M2 4 H8 V11 L5 14 L2 11 Z M11 6 L20 12 L11 18 Z" },
        playAround: { s: "M3 7 V17 M21 7 V17", f: "M8 6 L17 12 L8 18 Z", w: 2 },
        shuttleLeft: { f: "M12 6 L4 12 L12 18 Z M20 6 L12 12 L20 18 Z" },
        shuttleRight: { f: "M4 6 L12 12 L4 18 Z M12 6 L20 12 L12 18 Z" },
        compare: { s: "M3 5 H21 V19 H3 Z M12 5 V19", w: 1.8 },
        multicam: { s: "M3 4 H11 V11 H3 Z M13 4 H21 V11 H13 Z M3 13 H11 V20 H3 Z M13 13 H21 V20 H13 Z", w: 1.6 },
        trim: { s: "M12 3 V21 M5 8 V16 M19 8 V16", f: "M6 12 L10 9 V15 Z M18 12 L14 9 V15 Z", w: 1.8 },
        spacer: { s: "M4 12 H20 M4 9 V15 M20 9 V15", w: 1.6 },
        syncLock: { f: "M2.5 5 H14 V10.5 H2.5 Z M2.5 13.5 H14 V19 H2.5 Z", s: "M17 7.5 H21 V16.5 H17", w: 1.8 },
        // The playhead's head and line over the clip it picks.
        selectionFollows: { f: "M8.5 2.5 H15.5 V5.2 L12 8.2 L8.5 5.2 Z M2.5 11 H10.6 V18 H2.5 Z M13.4 11 H21.5 V18 H13.4 Z", s: "M12 7.5 V21.5", w: 1.6 },
        insertNest: { s: "M12 2.5 V21.5 M3 8 H9.5 M14.5 8 H21 M3 16 H9.5 M14.5 16 H21", f: "M3 10.5 H9.5 V13.5 H3 Z M14.5 10.5 H21 V13.5 H14.5 Z", w: 2 },
        transformBox: { f: "M3 3 H7 V7 H3 Z M17 3 H21 V7 H17 Z M3 17 H7 V21 H3 Z M17 17 H21 V21 H17 Z", s: "M8.5 5 H15.5 M8.5 19 H15.5 M5 8.5 V15.5 M19 8.5 V15.5", w: 1.5 },
        zoomPage: { c: [0.75, 0.5], s: "M13 3.5 H4 V20.5 H9 M13 3.5 L16 6.5 V8.5 M15.2 10.5 A4.3 4.3 0 1 1 15.19 10.5 Z M18.4 18.4 L21.5 21.5", w: 1.9 },
        chevronsRight: { s: "M5 6 L11 12 L5 18 M13 6 L19 12 L13 18", w: 2.4 },
        rectTool: { s: "M4 5 H20 V19 H4 Z", f: "M6 7 H18 V17 H6 Z", w: 1.6 },
        listView: { c: [0.5, 0], f: "M3 5 H7.5 V9 H3 Z M3 15 H7.5 V19 H3 Z", s: "M11 7 H21 M11 17 H21", w: 2.2 },
        iconView: { f: "M5 4 H19 V15.5 H5 Z M5 17.5 H19 V20 H5 Z" },
        sortIcon: { s: "M4 6 H20 M4 10 H17 M4 14 H13 M4 18 H17", w: 2 },
        automate: { f: "M2.5 6 H7 V18 H2.5 Z M8.5 6 H12.5 V18 H8.5 Z M14 6 H17.5 V18 H14 Z M19 6 H21.5 V18 H19 Z" },
        newBin: { f: "M2.5 5 A1 1 0 0 1 3.5 4 H9.5 L11.5 6.5 H20.5 A1 1 0 0 1 21.5 7.5 V19 A1 1 0 0 1 20.5 20 H3.5 A1 1 0 0 1 2.5 19 Z" },
        newItem: { f: "M5 4 H19 V20 H5 Z M12.5 12.5 H19 V20 H12.5 Z" },
        // A floppy disk: Save Preset.
        save: { s: "M4.5 3.5 H16.5 L20.5 7.5 V20.5 H3.5 V3.5 Z M7.5 3.5 V8.5 H15.5 V3.5 M7 20.5 V13.5 H17 V20.5", w: 1.6 },
        trashOutline: { s: "M4 6.5 H20 M9.5 6.5 V4 H14.5 V6.5 M6 6.5 L7 20.5 H17 L18 6.5 M10 10.5 V16.5 M14 10.5 V16.5", w: 1.7 },
        pencil: { f: "M3 21 L4.3 15.3 L15.6 4 A1.4 1.4 0 0 1 17.6 4 L20 6.4 A1.4 1.4 0 0 1 20 8.4 L8.7 19.7 Z" },
        resetArrow: { c: [0, 0.5], s: "M3.5 19.5 H20.5 M7 5.5 L4 8.5 L7 11.5 M4 8.5 H14.5 A4.5 4.5 0 0 1 14.5 17.5", w: 2 },
        stopwatchOn: { c: [0.62, 0], f: "M12 7.5 A6.8 6.8 0 1 1 11.99 7.5 Z M12 14.3 L14.6 11.7 L15.3 12.4 L12.7 15 Z", s: "M10 3.2 H14 M12 3.2 V7.5 M18 7 L19.4 5.6", w: 1.7 },
        keyframeOutline: { s: "M12 4 L20 12 L12 20 L4 12 Z", w: 1.6 },
        colorControls: { s: "M12 3 A9 9 0 1 1 11.99 3 Z", f: "M12 3 A9 9 0 0 1 12 21 Z", w: 1.5 },
        hamburger: { s: "M4 6.5 H20 M4 12 H20 M4 17.5 H20", w: 1.8 },
        showFx: { c: [0, -1], s: "M12 2 V7 M12 14 V20", f: "M8 3 L12 7 L16 3 Z", w: 1.4 },
        cornerTriangle: { f: "M23 9 V23 H9 Z" },
        cornerDown: { f: "M5 8 H19 L12 16 Z" },
        cornerUp: { f: "M5 16 H19 L12 8 Z" },
        // The keyframe navigator's arrows: small solid triangles.
        // A funnel: Filter Properties.
        funnel: { f: "M3.5 4.5 H20.5 L14 12.5 V19.5 L10 17.5 V12.5 Z" },
        kfPrev: { f: "M16 5 V19 L7 12 Z" },
        kfNext: { f: "M8 5 V19 L17 12 Z" },
        kfLinear: { f: "M12 4.5 L19.5 12 L12 19.5 L4.5 12 Z" },
        kfLinearEdge: { f: "M12 2.6 L21.4 12 L12 21.4 L2.6 12 Z" },
        kfBezier: { f: "M6.5 5 H17.5 L13 12 L17.5 19 H6.5 L11 12 Z" },
        kfBezierEdge: { f: "M4.6 3.6 H19.4 L14.7 12 L19.4 20.4 H4.6 L9.3 12 Z" },
        kfAuto: { f: "M12 5.5 A6.5 6.5 0 1 1 11.99 5.5 Z" },
        kfAutoEdge: { f: "M12 3.6 A8.4 8.4 0 1 1 11.99 3.6 Z" },
        kfHold: { f: "M12 4.5 L4.5 12 L12 19.5 Z M12 6 H18.5 V18 H12 Z" },
        kfHoldEdge: { f: "M13 2.6 L2.6 12 L13 21.4 V19.8 H20.2 V4.2 H13 Z" },
        sends: { c: [-1, -0.38], s: "M4 20 L13 11 M13 11 A4 4 0 1 1 18 6 M9 12 L12 15", f: "M15 4 A3 3 0 1 1 14.99 4 Z", w: 1.8 },
        // Properties panel (Premiere 25): its tabs, Clip/Source and buttons.
        ccBox: { s: "M3 6 H21 V18 H3 Z M10.5 10 A2.3 2.3 0 1 0 10.5 14 M17.5 10 A2.3 2.3 0 1 0 17.5 14", w: 1.6 },
        template: { s: "M5 3 H19 V21 H5 Z", f: "M8 14 L11 10 L13.5 13 L15 11.5 L17 14.5 V17 H8 Z M9 6 A1.6 1.6 0 1 1 8.99 6 Z", w: 1.5 },
        info: { s: "M12 2.8 A9.2 9.2 0 1 1 11.99 2.8 Z M12 11 V17", f: "M12 6.4 A1.3 1.3 0 1 1 11.99 6.4 Z", w: 1.8 },
        speedGauge: { c: [0, 0.5], s: "M3.5 17 A8.5 8.5 0 1 1 20.5 17 M12 15 L16 8", w: 1.8 },
        fillFrame: { s: "M2.5 5 H21.5 V19 H2.5 Z", f: "M4.5 7 H19.5 V17 H4.5 Z", w: 1.5 },
        fitFrame: { s: "M2.5 5 H21.5 V19 H2.5 Z", f: "M7.5 7.5 H16.5 V16.5 H7.5 Z", w: 1.5 },
        clipBars: { s: "M4 4 V20 M4 8 H13 M4 12 H20 M4 16 H11", w: 1.8 },
        sourceClip: { s: "M3 4 H17 V18 H3 Z M3 8 H17 M7 4 V8 M13 4 V8", f: "M15 14 H21 V21 H15 Z", w: 1.5 },
        more: { f: "M5 10.2 A1.8 1.8 0 1 1 4.99 10.2 Z M12 10.2 A1.8 1.8 0 1 1 11.99 10.2 Z M19 10.2 A1.8 1.8 0 1 1 18.99 10.2 Z" },
        // The Color panel: its mask tools (dashed outlines, as Premiere
        // draws them), the tonal range switches and the Detail settings.
        maskEllipse: { s: "M12 5 C17 5 21 8 21 12 M21 12 C21 16 17 19 12 19 M9 18.6 C5.5 17.8 3 15.2 3 12 M3 12 C3 8.8 5.5 6.2 9 5.4", w: 1.6 },
        maskRect: { s: "M4 6 H9 M12 6 H15 M18 6 H20 V9 M20 12 V14 M20 17 V18 H17 M14 18 H11 M8 18 H4 V15 M4 12 V10 M4 7 V6", w: 1.6 },
        maskPen: { s: "M5 19 L9 18 L19 8 L16 5 L6 15 Z M14 7 L17 10", w: 1.6 },
        maskHsl: { s: "M12 3.5 C12 3.5 6 10 6 14 A6 6 0 0 0 18 14 C18 10 12 3.5 12 3.5 Z", f: "M12 9 L15.4 14 A3.6 3.6 0 0 1 8.6 14 Z", w: 1.6 },
        maskLuma: { s: "M12 4 V6 M12 18 V20 M4 12 H6 M18 12 H20 M6.3 6.3 L7.7 7.7 M16.3 16.3 L17.7 17.7 M6.3 17.7 L7.7 16.3 M16.3 7.7 L17.7 6.3", f: "M12 8.5 A3.5 3.5 0 1 1 11.99 8.5 Z", w: 1.6 },
        globe: { s: "M12 3.5 A8.5 8.5 0 1 1 11.99 3.5 Z M3.5 12 H20.5 M12 3.5 C8.5 7 8.5 17 12 20.5 M12 3.5 C15.5 7 15.5 17 12 20.5", w: 1.5 },
        // A mask's Inverted switch: the frame filled round a hole.
        invert: { s: "M4 5 H20 V19 H4 Z", f: "M4 5 H20 V19 H4 Z M12 8 A4 4 0 1 0 12.01 8 Z", w: 1.4 },
        halfCircle: { s: "M12 4 A8 8 0 1 1 11.99 4 Z", f: "M12 4 A8 8 0 0 0 12 20 Z", w: 1.6 },
        sun: { s: "M12 2.5 V4.5 M12 19.5 V21.5 M2.5 12 H4.5 M19.5 12 H21.5 M5.3 5.3 L6.7 6.7 M17.3 17.3 L18.7 18.7 M5.3 18.7 L6.7 17.3 M17.3 6.7 L18.7 5.3", f: "M12 7.5 A4.5 4.5 0 1 1 11.99 7.5 Z", w: 1.6 },
        sliders: { s: "M5 8 H19 M5 16 H19", f: "M9 6 A2 2 0 1 1 8.99 6 Z M15 14 A2 2 0 1 1 14.99 14 Z", w: 1.6 }
    })
}
