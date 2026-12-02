pragma Singleton
import QtQuick

// Premiere Pro's dark interface: near-black frame, charcoal panels, crisp
// light text, one blue for anything live. Brightness follows Preferences >
// Appearance; the highlight is Premiere blue or the Omarchy accent.
QtObject {
    readonly property real lift: (typeof prefs !== "undefined" ? prefs.appearanceBrightness : 0) * 0.035
    function gray(v) { const x = Math.max(0, Math.min(1, v + lift)); return Qt.rgba(x, x, x, 1) }
    // Appearance > Contrast: lines, field borders and dim text pushed away
    // from the panels (high) or toward them (low).
    readonly property real contrast: typeof prefs === "undefined" ? 0 : prefs.appearanceContrast === "high" ? 1 : prefs.appearanceContrast === "low" ? -1 : 0
    function edge(v) { return gray(v + contrast * 0.09) }
    function ink(v) { const x = Math.max(0, Math.min(1, v + contrast * (v > 0.8 ? 0.06 : 0.14))); return Qt.rgba(x, x, x, 1) }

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
    readonly property string font: "Noto Sans"
    readonly property int small: (typeof prefs !== "undefined" ? prefs.appearanceFontSize : 11) - 1
    readonly property int body: (typeof prefs !== "undefined" ? prefs.appearanceFontSize : 11)
    readonly property int title: body + 1
    readonly property int radius: Math.min(3, theme.radius)

    // Premiere's label colors, in its order.
    readonly property var builtInLabels: [
        { name: qsTr("Violet"), color: "#9b93f0" }, { name: qsTr("Iris"), color: "#7f95e8" },
        { name: qsTr("Caribbean"), color: "#3cc4b4" }, { name: qsTr("Lavender"), color: "#e08ac1" },
        { name: qsTr("Cerulean"), color: "#3ba3e6" }, { name: qsTr("Forest"), color: "#6cc08a" },
        { name: qsTr("Rose"), color: "#ef6b7f" }, { name: qsTr("Mango"), color: "#e6b35a" },
        { name: qsTr("Purple"), color: "#a65ed6" }, { name: qsTr("Blue"), color: "#4a6fe3" },
        { name: qsTr("Teal"), color: "#2a9d8f" }, { name: qsTr("Magenta"), color: "#d14ea8" },
        { name: qsTr("Tan"), color: "#c8a47e" }, { name: qsTr("Green"), color: "#4fa649" },
        { name: qsTr("Brown"), color: "#9a6b47" }, { name: qsTr("Yellow"), color: "#e4d04a" }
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
        stepBack: { f: "M17 6 L9 12 L17 18 Z M6 6 H8 V18 H6 Z" },
        stepForward: { f: "M7 6 L15 12 L7 18 Z M16 6 H18 V18 H16 Z" },
        toStart: { f: "M5 5 H7 V19 H5 Z M19 5 L9 12 L19 19 Z" },
        toEnd: { f: "M17 5 H19 V19 H17 Z M5 5 L15 12 L5 19 Z" },
        markIn: { s: "M15 4 H9 V20 H15", w: 2.4 },
        markOut: { s: "M9 4 H15 V20 H9", w: 2.4 },
        goIn: { s: "M9 4 H5 V20 H9", f: "M20 6 L11 12 L20 18 Z", w: 2.2 },
        goOut: { s: "M15 4 H19 V20 H15", f: "M4 6 L13 12 L4 18 Z", w: 2.2 },
        insert: { f: "M10 2 H14 V10 H18 L12 16 L6 10 H10 Z", s: "M2 21 H8 M16 21 H22", w: 2.4 },
        overwrite: { f: "M10 2 H14 V8 H18 L12 14 L6 8 H10 Z M3 17 H21 V22 H3 Z" },
        lift: { f: "M12 2 L18 9 H14 V15 H10 V9 H6 Z", s: "M2 20 H8 M16 20 H22", w: 2.4 },
        extract: { f: "M12 2 L18 9 H14 V15 H10 V9 H6 Z", s: "M2 20 H22 M9 17 L12 20 L15 17", w: 2.2 },
        select: { f: "M6 2.5 V19.5 L10.2 15.4 L13 21.5 L15.8 20.3 L13 14.3 L18.8 14.3 Z" },
        trackForward: { f: "M3 5 L11 12 L3 19 Z M12 5 L20 12 L12 19 Z" },
        trackBackward: { f: "M21 5 L13 12 L21 19 Z M12 5 L4 12 L12 19 Z" },
        ripple: { s: "M5 4 H9 V20 H5", f: "M11 12 L20 6 V18 Z", w: 2.2 },
        roll: { s: "M12 3 V21", f: "M3 12 L10 6.5 V17.5 Z M21 12 L14 6.5 V17.5 Z", w: 2.2 },
        razor: { f: "M2.5 17.5 L13 7 L17 11 L6.5 21.5 Z", s: "M15 4 L20 9", w: 2.4 },
        slip: { s: "M3 5 V19 M21 5 V19", f: "M5.5 12 L10.5 7 V17 Z M18.5 12 L13.5 7 V17 Z", w: 2.2 },
        hand: { f: "M8 11.5 V5.5 A1.5 1.5 0 0 1 11 5.5 V10 V4 A1.5 1.5 0 0 1 14 4 V10 V5 A1.5 1.5 0 0 1 17 5 V11 V8.5 A1.5 1.5 0 0 1 20 8.5 V14 C20 18.4 17 21.5 12.8 21.5 C9.8 21.5 8 19.8 6.4 17.2 L3.4 12.4 A1.6 1.6 0 0 1 6 10.6 Z" },
        magnet: { s: "M6 3 V11 A6 6 0 0 0 18 11 V3", w: 3.2 },
        link: { s: "M10.5 13.5 L13.5 10.5 M9 8 L11 6 A3.6 3.6 0 0 1 18 11 L16 13 M15 16 L13 18 A3.6 3.6 0 0 1 6 13 L8 11", w: 2.2 },
        marker: { f: "M6 3 H18 V14 L12 21 L6 14 Z" },
        plus: { s: "M12 5 V19 M5 12 H19", w: 2.4 },
        trash: { f: "M6 8 H18 L17 21 H7 Z M9 3 H15 V5 H20 V7 H4 V5 H9 Z" },
        list: { s: "M4 6 H20 M4 12 H20 M4 18 H20", w: 2.2 },
        grid: { f: "M4 4 H10.5 V10.5 H4 Z M13.5 4 H20 V10.5 H13.5 Z M4 13.5 H10.5 V20 H4 Z M13.5 13.5 H20 V20 H13.5 Z" },
        exportArrow: { s: "M12 15 V3 M7 8 L12 3 L17 8 M5 13 V21 H19 V13", w: 2.2 },
        eye: { s: "M2 12 C5 6.5 19 6.5 22 12 C19 17.5 5 17.5 2 12 Z", f: "M12 9 A3 3 0 1 1 11.99 9 Z", w: 1.8 },
        eyeOff: { s: "M2 12 C5 6.5 19 6.5 22 12 C19 17.5 5 17.5 2 12 Z M4 4 L20 20", w: 1.8 },
        lock: { f: "M5.5 11 H18.5 V21 H5.5 Z", s: "M8.5 11 V7.5 A3.5 3.5 0 0 1 15.5 7.5 V11", w: 2.2 },
        unlock: { f: "M5.5 11 H18.5 V21 H5.5 Z", s: "M8.5 11 V7.5 A3.5 3.5 0 0 1 15.3 6.2", w: 2.2 },
        speaker: { f: "M3 9 H7.5 L13 4.5 V19.5 L7.5 15 H3 Z", s: "M16 8.5 A5 5 0 0 1 16 15.5", w: 2 },
        camera: { f: "M3 7 H7.5 L9.5 4.5 H14.5 L16.5 7 H21 V19 H3 Z" },
        safe: { s: "M3 5 H21 V19 H3 Z M7 8.5 H17 V15.5 H7 Z", w: 1.6 },
        folder: { f: "M2.5 5 H10 L12 7.5 H21.5 V19.5 H2.5 Z" },
        search: { s: "M10 3.5 A6.5 6.5 0 1 1 9.99 3.5 Z M15 15 L21 21", w: 2.2 },
        close: { s: "M6 6 L18 18 M18 6 L6 18", w: 2.2 },
        undo: { s: "M8 13 L3.5 8.5 L8 4 M3.5 8.5 H14 A6 6 0 0 1 14 20.5 H10", w: 2.2 },
        redo: { s: "M16 13 L20.5 8.5 L16 4 M20.5 8.5 H10 A6 6 0 0 0 10 20.5 H14", w: 2.2 },
        wave: { s: "M3 12 H4.5 M7 8.5 V15.5 M10.5 5 V19 M14 8 V16 M17.5 10 V14 M21 12 H19.5", w: 2.2 },
        film: { f: "M3 4 H21 V20 H3 Z", s: "" },
        power: { s: "M12 3 V11 M7 6.2 A7.5 7.5 0 1 0 17 6.2", w: 2 },
        playInOut: { s: "M6 4 H3 V20 H6 M18 4 H21 V20 H18", f: "M9 7 L16 12 L9 17 Z", w: 1.8 },
        loop: { s: "M17 2.5 L20.5 6 L17 9.5 M3.5 12 V10 A4 4 0 0 1 7.5 6 H20 M7 21.5 L3.5 18 L7 14.5 M20.5 12 V14 A4 4 0 0 1 16.5 18 H4", w: 2 },
        wrench: { s: "M12 8.5 A3.5 3.5 0 1 1 11.99 8.5 Z M12 2 V5 M12 19 V22 M2 12 H5 M19 12 H22 M4.9 4.9 L7 7 M17 17 L19.1 19.1 M4.9 19.1 L7 17 M17 7 L19.1 4.9", w: 2 },
        chevronDown: { s: "M6 9 L12 15 L18 9", w: 2.2 },
        help: { s: "M9 9 A3 3 0 1 1 13 11.8 C12.3 12.2 12 12.8 12 13.6 V14.5 M12 18 V18.5", w: 2.4 },
        type: { f: "M5 4 H19 V8 H17 V6.5 H13.5 V18 H15.5 V20 H8.5 V18 H10.5 V6.5 H7 V8 H5 Z" },
        zoom: { s: "M10 3.5 A6.5 6.5 0 1 1 9.99 3.5 Z M15 15 L21 21 M7 10 H13 M10 7 V13", w: 2 },
        pen: { s: "M4 20 L8 19 L19 8 L16 5 L5 16 Z M14 7 L17 10", w: 1.8 },
        eyedropper: { s: "M4 20 L5 17 L13 9 L15 11 L7 19 Z M11 7 L17 13 M14 4.5 Q16 3 18 5 L19 6 Q21 8 19.5 10 L16 13 L11 8 Z", w: 1.6 },
        settings: { s: "M4 7 H20 M4 12 H20 M4 17 H20", f: "M8 5 A2 2 0 1 1 7.99 5 Z M15 10 A2 2 0 1 1 14.99 10 Z M10 15 A2 2 0 1 1 9.99 15 Z", w: 1.6 },
        fx: { s: "M9 20 C11 20 11 18 11.5 14 L12.5 6 C13 3 14 3 16 3 M8 10 H15 M14 13 L20 20 M20 13 L14 20", w: 1.8 },
        keyframe: { f: "M12 3 L21 12 L12 21 L3 12 Z" },
        stopwatch: { s: "M12 7 A7 7 0 1 1 11.99 7 Z M12 14 V10.5 M10 3 H14 M18.5 6.5 L19.8 5.2", w: 1.8 },
        chevronRight: { s: "M9 6 L15 12 L9 18", w: 2.2 },
        chevronUp: { s: "M6 15 L12 9 L18 15", w: 2.2 },
        import: { s: "M12 3 V14 M7.5 9.5 L12 14 L16.5 9.5 M4 15 V20 H20 V15", w: 1.8 },
        chevronLeft: { s: "M15 6 L9 12 L15 18", w: 2.2 },
        maximize: { s: "M4 9 V4 H9 M15 4 H20 V9 M20 15 V20 H15 M9 20 H4 V15", w: 2 },
        mixer: { s: "M6 4 V20 M12 4 V20 M18 4 V20", f: "M4 13 H8 V16 H4 Z M10 7 H14 V10 H10 Z M16 11 H20 V14 H16 Z", w: 1.8 },
        sequence: { f: "M3 5 H21 V9 H3 Z M3 11 H14 V15 H3 Z M3 17 H18 V21 H3 Z" },
        proxy: { s: "M4 6 H14 V16 H4 Z M10 10 H20 V20 H10 Z", w: 1.8 },
        record: { f: "M12 5 A7 7 0 1 1 11.99 5 Z" },
        check: { s: "M5 12.5 L10 17.5 L19 7", w: 2.4 },
        dot: { f: "M12 9 A3 3 0 1 1 11.99 9 Z" },
        slide: { s: "M3 5 V19 M21 5 V19 M8 9 H16 V15 H8 Z", w: 1.8 },
        rateStretch: { s: "M3 5 V19 M21 5 V19 M6 12 H18 M9 9 L6 12 L9 15 M15 9 L18 12 L15 15", w: 1.8 },
        ellipse: { s: "M12 5 C17 5 21 8 21 12 C21 16 17 19 12 19 C7 19 3 16 3 12 C3 8 7 5 12 5 Z", w: 1.8 },
        rectangle: { s: "M4 6 H20 V18 H4 Z", w: 1.8 },
        star: { f: "M12 3 L14.6 9 L21 9.6 L16.2 13.8 L17.6 20.2 L12 16.8 L6.4 20.2 L7.8 13.8 L3 9.6 L9.4 9 Z" },
        mic: { s: "M12 3 A3 3 0 0 1 15 6 V11 A3 3 0 0 1 9 11 V6 A3 3 0 0 1 12 3 Z M6 11 A6 6 0 0 0 18 11 M12 17 V21", w: 1.7 },
        freeform: { f: "M3 4 H10 V9 H3 Z M13 7 H21 V12 H13 Z M5 14 H12 V19 H5 Z" },
        ruler: { s: "M3 8 H21 V16 H3 Z M7 8 V11 M11 8 V12 M15 8 V11 M19 8 V12", w: 1.6 },
        keyboard: { s: "M2.5 6 H21.5 V18 H2.5 Z M6 10 H6.01 M10 10 H10.01 M14 10 H14.01 M18 10 H18.01 M7 14.5 H17", w: 1.8 },
        addMarker: { f: "M6 3 H18 V14 L12 21 L6 14 Z" },
        clearIn: { s: "M15 4 H9 V20 H15 M14 10 L20 16 M20 10 L14 16", w: 2 },
        clearOut: { s: "M9 4 H15 V20 H9 M4 10 L10 16 M10 10 L4 16", w: 2 },
        markClip: { s: "M8 4 H4 V20 H8 M16 4 H20 V20 H16", f: "M9 9 H15 V15 H9 Z", w: 2 },
        prevMarker: { f: "M16 4 H22 V11 L19 14 L16 11 Z M13 6 L4 12 L13 18 Z" },
        nextMarker: { f: "M2 4 H8 V11 L5 14 L2 11 Z M11 6 L20 12 L11 18 Z" },
        playAround: { s: "M3 7 V17 M21 7 V17", f: "M8 6 L17 12 L8 18 Z", w: 2 },
        shuttleLeft: { f: "M12 6 L4 12 L12 18 Z M20 6 L12 12 L20 18 Z" },
        shuttleRight: { f: "M4 6 L12 12 L4 18 Z M12 6 L20 12 L12 18 Z" },
        compare: { s: "M3 5 H21 V19 H3 Z M12 5 V19", w: 1.8 },
        multicam: { s: "M3 4 H11 V11 H3 Z M13 4 H21 V11 H13 Z M3 13 H11 V20 H3 Z M13 13 H21 V20 H13 Z", w: 1.6 },
        trim: { s: "M12 3 V21 M5 8 V16 M19 8 V16", f: "M6 12 L10 9 V15 Z M18 12 L14 9 V15 Z", w: 1.8 },
        spacer: { s: "M4 12 H20 M4 9 V15 M20 9 V15", w: 1.6 },
        syncLock: { s: "M4 8 H20 V18 H4 Z M8 5 V8 M16 5 V8", w: 1.7 }
    })
}
