pragma Singleton
import QtQuick

// What the panels share: the timeline tool, which monitor and panel the
// keyboard talks to, the panel maximized with `~`, and the media being
// dragged out of the bin.
QtObject {
    property string tool: "select"
    property bool snapping: true
    // Sequence > Selection Follows Playhead: the clips under the playhead on
    // the targeted tracks are picked as it moves.
    property bool selectionFollowsPlayhead: false
    property bool safeMargins: false
    property string activeMonitor: "program"
    property string activePanel: "timeline"
    property string hoveredPanel: ""
    property string maximizedPanel: ""
    property real pxPerFrame: 4
    property string selectedMedia: ""
    property var projectSelection: []
    property int projectBin: 0 // the bin open in the Project panel; imports land there  // Project panel keys: media paths, sequence://id, bin:id
    property var dragMedia: null
    // The transition picked on the timeline: { clipId, head }.
    property var selectedTransition: null
    // An empty span picked in a timeline lane ({track, row, start, end});
    // Delete ripple-deletes it, as in Premiere.
    property var selectedGap: null
    property Item dragProxy: null
    function transitionName(type) {
        const names = { dissolve: qsTr("Cross Dissolve"), additive: qsTr("Additive Dissolve"), film: qsTr("Film Dissolve"),
                        nonAdditive: qsTr("Non-Additive Dissolve"), dipBlack: qsTr("Dip to Black"), dipWhite: qsTr("Dip to White"),
                        morphCut: qsTr("Morph Cut"), cubeSpin: qsTr("Cube Spin"), flipOver: qsTr("Flip Over"),
                        wipe: qsTr("Wipe"), wipeLeft: qsTr("Wipe Left"), wipeUp: qsTr("Wipe Up"), wipeDown: qsTr("Wipe Down"),
                        barnDoors: qsTr("Barn Doors"), clockWipe: qsTr("Clock Wipe"), bandWipe: qsTr("Band Wipe"),
                        checkerWipe: qsTr("Checker Wipe"), checkerBoard: qsTr("CheckerBoard"), gradientWipe: qsTr("Gradient Wipe"),
                        inset: qsTr("Inset"), paintSplatter: qsTr("Paint Splatter"), pinwheel: qsTr("Pinwheel"),
                        radialWipe: qsTr("Radial Wipe"), randomBlocks: qsTr("Random Blocks"), randomWipe: qsTr("Random Wipe"),
                        spiralBoxes: qsTr("Spiral Boxes"), venetianBlinds: qsTr("Venetian Blinds"), wedgeWipe: qsTr("Wedge Wipe"),
                        zigZagBlocks: qsTr("Zig-Zag Blocks"), irisRound: qsTr("Iris Round"), irisBox: qsTr("Iris Box"),
                        irisCross: qsTr("Iris Cross"), irisDiamond: qsTr("Iris Diamond"), push: qsTr("Push"), slide: qsTr("Slide"),
                        bandSlide: qsTr("Band Slide"), centerSplit: qsTr("Center Split"), split: qsTr("Split"), whip: qsTr("Whip"),
                        crossZoom: qsTr("Cross Zoom"), pagePeel: qsTr("Page Peel"), pageTurn: qsTr("Page Turn"),
                        vrChromaLeaks: qsTr("VR Chroma Leaks"), vrGradientWipe: qsTr("VR Gradient Wipe"), vrIrisWipe: qsTr("VR Iris Wipe"),
                        vrLightLeaks: qsTr("VR Light Leaks"), vrLightRays: qsTr("VR Light Rays"), vrMobiusZoom: qsTr("VR Mobius Zoom"),
                        vrRandomBlocks: qsTr("VR Random Blocks"), vrSphericalBlur: qsTr("VR Spherical Blur"),
                        crossfade: qsTr("Constant Gain"), constantPower: qsTr("Constant Power"), exponential: qsTr("Exponential Fade") }
        return names[type] || type
    }
    // In the Effects panel's order; the old one-way wipes are Wipe with a direction now.
    readonly property var videoTransitions: ["cubeSpin", "flipOver", "additive", "dissolve", "dipBlack", "dipWhite", "film",
                                             "morphCut", "nonAdditive", "vrChromaLeaks", "vrGradientWipe", "vrIrisWipe",
                                             "vrLightLeaks", "vrLightRays", "vrMobiusZoom", "vrRandomBlocks", "vrSphericalBlur",
                                             "irisBox", "irisCross", "irisDiamond", "irisRound", "pagePeel", "pageTurn",
                                             "bandSlide", "centerSplit", "push", "slide", "split", "whip", "bandWipe", "barnDoors",
                                             "checkerWipe", "checkerBoard", "clockWipe", "gradientWipe", "inset", "paintSplatter",
                                             "pinwheel", "radialWipe", "randomBlocks", "randomWipe", "spiralBoxes", "venetianBlinds",
                                             "wedgeWipe", "wipe", "zigZagBlocks", "crossZoom"]
    readonly property var audioTransitions: ["crossfade", "constantPower", "exponential"]
    property var registry: null

    // ---- Workspaces ----------------------------------------------------------------
    // Four frames hold the panels: A top left, B top middle, C top right
    // (shown only when it has panels) and D bottom left; the timeline, tools
    // and meters keep their places. A workspace says which panels sit in
    // which frame and how big the frames are; changes stick to the
    // workspace until it is reset, as in Premiere.
    readonly property var allPanels: ["source", "effectControls", "mixer", "clipMixer", "lumetri", "scopes", "program",
                                      "project", "effects", "graphics", "markers", "history", "text", "sound",
                                      "info", "metadata", "events", "progress", "browser", "reference"]
    readonly property var builtInWorkspaces: [
        { id: "editing", name: qsTr("Editing"),
          frames: { A: ["source", "effectControls", "mixer", "lumetri", "scopes"], B: ["program"], C: [],
                    D: ["project", "effects", "graphics", "markers", "history", "text"] },
          sizes: { a: 0.42, c: 0, d: 0.25, top: 0.5 } },
        { id: "assembly", name: qsTr("Assembly"),
          frames: { A: ["project", "markers"], B: ["source", "effectControls", "mixer"], C: ["program"],
                    D: ["effects", "graphics", "history", "lumetri", "scopes"] },
          sizes: { a: 0.36, c: 0.34, d: 0.22, top: 0.55 } },
        { id: "color", name: qsTr("Color"),
          frames: { A: ["scopes", "source", "effectControls"], B: ["program"], C: ["lumetri"],
                    D: ["project", "effects", "markers", "history", "mixer", "graphics"] },
          sizes: { a: 0.3, c: 0.24, d: 0.24, top: 0.58 } },
        { id: "effects", name: qsTr("Effects"),
          frames: { A: ["effectControls", "source", "mixer", "lumetri", "scopes"], B: ["program"], C: ["effects", "graphics"],
                    D: ["project", "markers", "history"] },
          sizes: { a: 0.34, c: 0.22, d: 0.22, top: 0.55 } },
        { id: "audio", name: qsTr("Audio"),
          frames: { A: ["mixer", "clipMixer", "effectControls", "source"], B: ["program"], C: ["sound"],
                    D: ["project", "effects", "markers", "history", "graphics", "lumetri", "scopes"] },
          sizes: { a: 0.46, c: 0.22, d: 0.26, top: 0.55 } },
        { id: "graphics", name: qsTr("Graphics"),
          frames: { A: ["source", "effectControls", "mixer"], B: ["program"], C: ["graphics", "text", "effects"],
                    D: ["project", "markers", "history", "lumetri", "scopes"] },
          sizes: { a: 0.3, c: 0.24, d: 0.24, top: 0.55 } }
    ]
    property string workspace: "editing"
    property var layout: workspaceById("editing")
    property var customWorkspaces: []
    property var panelItems: ({})   // panel id -> its one Item, registered by Main
    property Item panelPool: null   // where panels wait while no frame shows them
    property string dragPanel: ""   // the tab being dragged to another frame
    // Keyframes picked in Effect Controls: [{clipId, index, type, key, frame, value, interpolation}],
    // and the last ones copied: [{type, index, key, offset, value, interpolation}].
    property var selectedKeys: []
    property var keyClipboard: []
    property int selectedCaption: 0      // a caption picked in the timeline
    // Trim mode in the Program Monitor (Shift+T), and what a nudge trims:
    // "roll", "out" (ripple the outgoing clip) or "in" (ripple the incoming).
    property bool trimMode: false
    property bool multicamView: false   // the Program Monitor's camera grid
    property bool comparisonView: false // a reference frame beside the program
    property string referenceFrame: ""  // its image, saved from the program
    property real referenceAt: -1
    property string trimKind: "roll"
    // The frame a timeline edge trim lands on, shown alone in the Program
    // Monitor when Composite Preview During Trim is off.
    property string trimFrame: ""
    // A cut or copied transition: { video, type, frames }.
    property var transitionClipboard: null
    function trimNudge(delta) {
        const point = timeline.editPointAt(program.position)
        if (!point.frame && point.frame !== 0)
            return
        if (timeline.trimEdit(point.outgoing, point.incoming, trimKind, delta))
            program.seek(point.frame + (trimKind === "in" ? 0 : delta))
    }
    property bool captionTrack: false    // show the caption track before any caption exists
    signal captionEditRequested(int id)
    signal trackFxRequested(int track, int slot)
    function openTrackFx(track, slot) { trackFxRequested(track, slot) }
    signal clipFxRequested(int clipId, int index) // an audio clip effect's Custom Setup
    function openClipFx(clipId, index) { clipFxRequested(clipId, index) }
    function isKeySelected(clipId, index, key, frame) {
        return selectedKeys.some(k => k.clipId === clipId && k.index === index && k.key === key && Math.abs(k.frame - frame) < 0.5)
    }
    signal layoutApplied()

    function workspaceById(id) {
        const all = builtInWorkspaces.concat(customWorkspaces)
        const found = all.find(w => w.id === id) || builtInWorkspaces[0]
        return JSON.parse(JSON.stringify(found))
    }
    function panelTitle(id) {
        switch (id) {
        case "source": return session.sourceName ? qsTr("Source: %1").arg(session.sourceName) : qsTr("Source: (no clips)")
        case "effectControls": return qsTr("Effect Controls")
        case "mixer": return qsTr("Audio Track Mixer: %1").arg(timeline.activeName)
        case "clipMixer": return qsTr("Audio Clip Mixer: %1").arg(timeline.activeName)
        case "lumetri": return qsTr("Lumetri Color")
        case "scopes": return qsTr("Lumetri Scopes")
        case "program": return qsTr("Program: %1").arg(timeline.activeName)
        case "project": return qsTr("Project: %1").arg(project.title)
        case "effects": return qsTr("Effects")
        case "graphics": return qsTr("Essential Graphics")
        case "markers": return qsTr("Markers")
        case "history": return qsTr("History")
        case "text": return qsTr("Text")
        case "sound": return qsTr("Essential Sound")
        case "info": return qsTr("Info")
        case "metadata": return qsTr("Metadata")
        case "events": return qsTr("Events")
        case "progress": return qsTr("Progress")
        case "browser": return qsTr("Media Browser")
        case "reference": return qsTr("Reference: %1").arg(timeline.activeName)
        }
        return id
    }
    function defaultSlot(id) {
        return ["program", "reference"].includes(id) ? "B" : ["source", "effectControls", "mixer", "clipMixer", "lumetri", "scopes"].includes(id) ? "A" : "D"
    }
    function frameOf(id) {
        for (const slot of ["A", "B", "C", "D"])
            if ((layout.frames[slot] || []).includes(id))
                return slot
        return ""
    }
    // Each change makes a new object so bindings see it, then saves.
    function commit(next) {
        layout = next
        if (typeof prefs === "undefined")
            return
        let saved = {}
        try { saved = JSON.parse(prefs.workspaceLayouts || "{}") } catch (e) {}
        saved[workspace] = next
        prefs.set("workspaceLayouts", JSON.stringify(saved))
    }
    function copyLayout() { return JSON.parse(JSON.stringify(layout)) }
    function currentOf(slot) {
        const list = layout.frames[slot] || []
        const wanted = (layout.current || {})[slot]
        return list.includes(wanted) ? wanted : (list[0] || "")
    }
    function setCurrent(slot, id) {
        if (currentOf(slot) === id)
            return
        const next = copyLayout()
        next.current = next.current || {}
        next.current[slot] = id
        commit(next)
    }
    function showPanel(id) {
        let slot = frameOf(id)
        if (slot === "") {
            slot = defaultSlot(id)
            const next = copyLayout()
            next.frames[slot].push(id)
            commit(next)
        }
        setCurrent(slot, id)
        activePanel = id
        if (maximizedPanel !== "" && maximizedPanel !== id)
            maximizedPanel = ""
    }
    // Ctrl+Shift+. and Ctrl+Shift+,: the panels in front of each frame, in
    // reading order with the timeline after the top row.
    function cyclePanel(step) {
        const order = [currentOf("A"), currentOf("B"), currentOf("C"), "timeline", currentOf("D")].filter(p => p !== "")
        const at = order.indexOf(activePanel)
        const next = order[((at < 0 ? 0 : at + step) % order.length + order.length) % order.length]
        activePanel = next
        if (next === "program" || next === "source")
            activeMonitor = next
    }
    function movePanel(id, slot, index) {
        const from = frameOf(id)
        const next = copyLayout()
        if (from !== "")
            next.frames[from] = next.frames[from].filter(p => p !== id)
        const list = next.frames[slot] || []
        list.splice(index === undefined || index < 0 ? list.length : Math.min(index, list.length), 0, id)
        next.frames[slot] = list
        next.current = next.current || {}
        next.current[slot] = id
        commit(next)
        activePanel = id
    }
    function closePanel(id) {
        const from = frameOf(id)
        if (from === "")
            return
        const next = copyLayout()
        next.frames[from] = next.frames[from].filter(p => p !== id)
        commit(next)
        if (maximizedPanel === id)
            maximizedPanel = ""
    }
    function applyWorkspace(id) {
        workspace = id
        let saved = {}
        try { saved = JSON.parse(typeof prefs !== "undefined" ? prefs.workspaceLayouts : "{}") } catch (e) {}
        layout = saved[id] && saved[id].frames ? saved[id] : workspaceById(id)
        maximizedPanel = ""
        if (typeof prefs !== "undefined")
            prefs.set("workspaceName", id)
        layoutApplied()
    }
    function resetWorkspace() {
        let saved = {}
        try { saved = JSON.parse(prefs.workspaceLayouts || "{}") } catch (e) {}
        delete saved[workspace]
        prefs.set("workspaceLayouts", JSON.stringify(saved))
        layout = workspaceById(workspace)
        maximizedPanel = ""
        layoutApplied()
    }
    function saveWorkspaceAs(name, sizes) {
        const id = "custom-" + Date.now()
        const entry = copyLayout()
        entry.id = id
        entry.name = name
        if (sizes)
            entry.sizes = sizes
        customWorkspaces = customWorkspaces.concat([entry])
        prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        applyWorkspace(id)
    }
    function deleteWorkspace(id) {
        customWorkspaces = customWorkspaces.filter(w => w.id !== id)
        prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        if (workspace === id)
            applyWorkspace("editing")
    }
    function restoreWorkspaces() {
        try { customWorkspaces = JSON.parse(prefs.workspaceCustom || "[]") } catch (e) { customWorkspaces = [] }
        applyWorkspace(prefs.workspaceName || "editing")
    }

    // Events panel: what the app has told me, newest first.
    property var events: []
    function logEvent(text) {
        events = [{ time: new Date().toLocaleTimeString(Qt.locale(), "HH:mm:ss"), text: text }].concat(events).slice(0, 500)
    }

    signal toast(string text)
    signal sourceTabRequested()
    signal effectControlsRequested()
    signal markerEditRequested(real frame)
    signal newBinRequested()
    // Edit > Find (Ctrl+F) and Select Find Box (Shift+F): the Project
    // panel's search field takes the keyboard.
    signal findRequested()
    signal lookImported(string path)
    signal transitionGradientPicked(string path)
    signal projectViewRequested(bool list)
    // "list", "icon" or "freeform"; and Freeform's "align" or "reset" to grid.
    signal projectViewModeRequested(string mode)
    signal freeformArrangeRequested(string how)
    // Button Editor for a monitor ("source" or "program").
    signal buttonEditorRequested(string monitor)
    // View > Add Guide… on the Program Monitor.
    signal addGuideRequested()
    function editMarker(frame) { markerEditRequested(frame) }
    function markerNames() {
        return [qsTr("Green"), qsTr("Red"), qsTr("Purple"), qsTr("Orange"), qsTr("Yellow"), qsTr("White"), qsTr("Blue"), qsTr("Cyan")]
    }

    function player() { return activeMonitor === "source" ? source : program }
    function run(id) { if (registry) registry.run(id) }
    function commandLabel(id) { return registry ? registry.label(id) : id }
    function commandEnabled(id) { return registry ? registry.enabled(id) : true }
    function showSourceTab() { sourceTabRequested() }

    function placeDragProxy(item, x, y) {
        if (!dragProxy || dragProxy.Drag.active)
            return
        const p = item.mapToItem(dragProxy.parent, x, y)
        dragProxy.x = p.x - dragProxy.width / 2
        dragProxy.y = p.y - dragProxy.height / 2
    }
    function beginMediaDrag(item, keys) {
        dragMedia = item
        dragProxy.label = item.name
        dragProxy.Drag.keys = keys || ["premiercro/media"]
        dragProxy.Drag.active = true
    }
    function endMediaDrag() {
        if (dragProxy && dragProxy.Drag.active)
            dragProxy.Drag.drop()
        if (dragProxy)
            dragProxy.Drag.active = false
        dragMedia = null
    }
}
