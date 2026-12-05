pragma Singleton
import QtQuick

// What the panels share: the timeline tool, which monitor and panel the
// keyboard talks to, the panel maximized with `~`, and the media being
// dragged out of the bin.
QtObject {
    id: ui
    property string tool: "select"
    // Menus open now (PMenu counts itself): the app's shortcuts wait.
    property int openMenus: 0
    // The window's device pixel ratio, read once (Main.qml): every Icon
    // attaching Screen itself hung thousands of connections on the screen,
    // and each one unloaded (a clip leaving the view) searched them all.
    property real devicePixelRatio: 2
    // Safe Margins in the Source Monitor, apart from the Program's.
    property bool safeMarginsSource: false
    // A clip edit in progress in the timeline (move, trim, ripple, roll,
    // slip, slide): its mode, the frames it has moved and the edit point,
    // for the Program Monitor's Timecode Overlay During Edit; null when none.
    property var editFeedback: null
    property bool snapping: true
    // Sequence > Selection Follows Playhead: the clips under the playhead on
    // the targeted tracks are picked as it moves.
    property bool selectionFollowsPlayhead: false
    property bool safeMargins: false
    // The status bar's message while something is hovered or dragged;
    // empty shows what the current tool does.
    property string statusHint: ""
    // Lumetri heads-up display: the last color change and when it happened.
    property string colorHud: ""
    property real colorHudStamp: 0
    // Clip `id` at `frame` as the object panels bind to (timeline.clip()'s
    // shape), with each effect, param and string that didn't change since
    // `previous` kept as the object it was, and `previous` itself when
    // nothing changed. A binding handed the same object again doesn't fire,
    // so a drag on one value updates the controls of that value, not every
    // control of the clip. timeline.clipParts() sends only the texts that
    // changed: a drag step parses one param, not the clip.
    function shareClip(id, frame, previous) {
        const was = previous && previous.__parts
        const got = timeline.clipParts(id || 0, frame, was || [])
        const count = got.count
        let changed = !was || was.length !== count
        let texts = was
        if (changed || got.at.length) {
            // Unsent parts are the texts held.
            texts = was ? was.slice(0, count) : []
            texts.length = count
            const at = got.at, sent = got.texts
            for (let i = 0; i < at.length; ++i)
                texts[at[i]] = sent[i]
            changed = true
        }
        if (!changed)
            return previous
        const kept = (i) => was && was[i] === texts[i]
        let next = {}
        if (texts.length) {
            // The clip's own values: the same subobjects (markers) when unchanged.
            next = kept(0) ? Object.assign({}, previous) : JSON.parse(texts[0])
            const old = previous && previous.effects || []
            const oldAt = previous && previous.__at || []
            const at = []
            next.effects = []
            for (let k = 1; k < texts.length;) {
                const i = next.effects.length, o = old[i], r = oldAt[i]
                const place = o && r && r[0] === k
                let e = null, params, strings
                if (place && kept(k)) {
                    params = r[1]
                    strings = r[2]
                } else {
                    e = JSON.parse(texts[k])
                    params = e.paramCount
                    strings = e.stringCount
                    delete e.paramCount
                    delete e.stringCount
                }
                const end = k + 1 + params + strings
                const layout = place && r[1] === params && r[2] === strings
                let same = layout && e === null
                for (let j = k + 1; same && j < end; ++j)
                    same = kept(j)
                if (same) {
                    next.effects.push(o)
                } else {
                    if (e === null)
                        e = Object.assign({}, o)
                    e.params = new Array(params)
                    for (let j = 0; j < params; ++j)
                        e.params[j] = layout && kept(k + 1 + j) ? o.params[j] : JSON.parse(texts[k + 1 + j])
                    e.strings = new Array(strings)
                    for (let j = 0; j < strings; ++j)
                        e.strings[j] = layout && kept(k + 1 + params + j) ? o.strings[j] : JSON.parse(texts[k + 1 + params + j])
                    next.effects.push(e)
                }
                at.push([k, params, strings])
                k = end
            }
            Object.defineProperty(next, "__at", { value: at, enumerable: false })
        }
        Object.defineProperty(next, "__parts", { value: texts, enumerable: false })
        return next
    }
    // `list`, or the array handed out under `key` last time when it holds
    // the same objects: a Repeater given a new array rebuilds every
    // delegate even when nothing in it changed.
    property var stableLists: ({})
    function stable(key, list) {
        const was = stableLists[key]
        if (was && was.length === list.length && was.every((x, i) => x === list[i]))
            return was
        stableLists[key] = list
        return list
    }
    // Default transition length in frames (Preferences > Audio/Timeline),
    // whose unit may be seconds.
    function transitionFrames(video) {
        const value = Number(video ? prefs.timelineVideoTransitionFrames : prefs.audioTransitionFrames)
        const unit = video ? prefs.timelineVideoTransitionUnit : prefs.audioTransitionUnit
        return Math.max(1, Math.round(unit === "seconds" ? value * timeline.fps : value))
    }
    // Still Image Default Duration in frames (Preferences > Timeline),
    // given in seconds or frames.
    function stillFrames() {
        const value = Number(prefs.timelineStillSeconds)
        return Math.max(1, Math.round(prefs.timelineStillUnit === "frames" ? value : value * timeline.fps))
    }
    property string activeMonitor: "program"
    property string activePanel: "timeline"
    property string hoveredPanel: ""
    property string maximizedPanel: ""
    property real pxPerFrame: 4
    property string selectedMedia: ""
    property var projectSelection: []
    // Free Draw Bezier: the clip whose mask the Program Monitor is drawing
    // (clicks add points), or 0.
    property int maskDrawClip: 0
    // Whose mask the Program Monitor shows: the effect (index) last picked
    // in Effect Controls on that clip; otherwise the clip's Opacity.
    property int maskClip: 0
    property int maskEffect: -1
    // Which of that effect's masks (Mask (1), (2)...), and its keys:
    // mask 1 "maskX", mask 2 "mask2X" (effects::maskKey).
    property int maskSlot: 1
    function maskKey(slot, suffix) { return slot > 1 ? "mask" + slot + suffix : "mask" + suffix }
    readonly property int maxMasks: 4 // effects::kMaxMasks
    // The first mask number not in `used` (Timeline.masksOf), 0 when full.
    function freeMaskSlot(used) {
        for (let k = 1; k <= maxMasks; ++k)
            if (used.indexOf(k) < 0)
                return k
        return 0
    }
    // The Color panel (Main makes it), for the Program Monitor's mask tools.
    property var colorPanel: null
    // The templates a Browse list shows: by source (0 all, 1 built in, 2 my
    // templates, 3 local folders) and a search of names and descriptions.
    function filterTemplates(all, query, source) {
        const q = (query || "").trim().toLowerCase()
        return all.filter(t => (source === 0 || (source === 1 && t.builtIn) || (source === 2 && !t.builtIn && !t.folder) || (source === 3 && !!t.folder))
                               && (q === "" || (t.name + " " + (t.description || "")).toLowerCase().indexOf(q) >= 0))
                  .sort((a, b) => a.name.localeCompare(b.name))
    }
    function pickMask(clipId, effect, slot) { maskClip = clipId; maskEffect = effect; maskSlot = slot || 1 }
    property int projectBin: 0 // the bin open in the Project panel; imports land there  // Project panel keys: media paths, sequence://id, bin:id
    property var dragMedia: null
    // The timeline is drawing the dragged media as a ghost clip, so the
    // drag label hides, as Premiere's does.
    property bool dropPreview: false
    // The transition picked on the timeline: { clipId, head }.
    property var selectedTransition: null
    // An empty span picked in a timeline lane ({track, row, start, end});
    // Delete ripple-deletes it, as in Premiere.
    property var selectedGap: null
    property Item dragProxy: null
    // Voice-over takes (preroll, countdown, postroll) and their settings
    // dialog, set by Main.
    property Item voiceOverRecorder: null
    property var voiceOverSettings: null
    property var transitionDialog: null
    // Looked up for every transition box; built once (and again when the
    // language changes), not on each call.
    function transitionName(type) { return transitionNames[type] || type }
    readonly property var transitionNames: ({ dissolve: qsTr("Cross Dissolve"), additive: qsTr("Additive Dissolve"), film: qsTr("Film Dissolve"),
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
                        crossfade: qsTr("Constant Gain"), constantPower: qsTr("Constant Power"), exponential: qsTr("Exponential Fade"),
                        logarithmic: qsTr("Logarithmic Fade"), sCurve: qsTr("S-Curve"), powerSCurve: qsTr("Equal Power S-Curve") })
    // In the Effects panel's order; the old one-way wipes are Wipe with a direction now.
    readonly property var videoTransitions: ["cubeSpin", "flipOver", "additive", "dissolve", "dipBlack", "dipWhite", "film",
                                             "morphCut", "nonAdditive", "vrChromaLeaks", "vrGradientWipe", "vrIrisWipe",
                                             "vrLightLeaks", "vrLightRays", "vrMobiusZoom", "vrRandomBlocks", "vrSphericalBlur",
                                             "irisBox", "irisCross", "irisDiamond", "irisRound", "pagePeel", "pageTurn",
                                             "bandSlide", "centerSplit", "push", "slide", "split", "whip", "bandWipe", "barnDoors",
                                             "checkerWipe", "checkerBoard", "clockWipe", "gradientWipe", "inset", "paintSplatter",
                                             "pinwheel", "radialWipe", "randomBlocks", "randomWipe", "spiralBoxes", "venetianBlinds",
                                             "wedgeWipe", "wipe", "zigZagBlocks", "crossZoom"]
    readonly property var audioTransitions: ["crossfade", "constantPower", "exponential", "logarithmic", "sCurve", "powerSCurve"]
    property var registry: null

    // ---- Workspaces ----------------------------------------------------------------
    // Four frames hold the panels: A top left, B top middle, C top right
    // (shown only when it has panels) and D bottom left; the timeline, tools
    // and meters keep their places. A workspace says which panels sit in
    // which frame and how big the frames are; changes stick to the
    // workspace until it is reset, as in Premiere.
    readonly property var allPanels: ["source", "effectControls", "mixer", "clipMixer", "lumetri", "scopes", "program",
                                      "project", "effects", "graphics", "markers", "history", "text", "sound",
                                      "info", "metadata", "events", "progress", "browser", "reference", "timecode", "properties", "templates", "colorManagement", "audioAnalysis", "search"]
    readonly property var builtInWorkspaces: [
        { id: "editing", name: qsTr("Editing"),
          frames: { A: ["source", "effectControls", "mixer", "lumetri", "scopes"], B: ["program"], C: [],
                    D: ["project", "effects", "graphics", "markers", "history", "text"] },
          sizes: { a: 0.42, c: 0, d: 0.25, top: 0.5 } },
        { id: "assembly", name: qsTr("Assembly"),
          frames: { A: ["project", "markers"], B: ["source", "effectControls", "mixer"], C: ["program"],
                    D: ["effects", "graphics", "history", "lumetri", "scopes"] },
          sizes: { a: 0.36, c: 0.34, d: 0.22, top: 0.55 } },
        // Premiere 26's Color mode: the Program Monitor over the Color
        // panel (Main puts it where the timeline goes), the clip's panels
        // on the right.
        { id: "color", name: qsTr("Color"),
          frames: { A: [], B: ["program"], C: ["properties", "effectControls", "lumetri", "scopes", "project", "colorManagement"],
                    D: ["source", "effects", "markers", "history", "mixer", "graphics"] },
          sizes: { a: 0, c: 0.25, d: 0.24, top: 0.68 } },
        { id: "effects", name: qsTr("Effects"),
          frames: { A: ["effectControls", "source", "mixer", "lumetri", "scopes"], B: ["program"], C: ["effects", "graphics"],
                    D: ["project", "markers", "history"] },
          sizes: { a: 0.34, c: 0.22, d: 0.22, top: 0.55 } },
        { id: "audio", name: qsTr("Audio"),
          frames: { A: ["mixer", "clipMixer", "effectControls", "source"], B: ["program"], C: ["sound"],
                    D: ["project", "effects", "markers", "history", "graphics", "lumetri", "scopes"] },
          sizes: { a: 0.46, c: 0.22, d: 0.26, top: 0.55 } },
        { id: "graphics", name: qsTr("Graphics"),
          frames: { A: ["source", "effectControls", "mixer"], B: ["program"], C: ["graphics", "text", "effects", "templates", "properties"],
                    D: ["project", "markers", "history", "lumetri", "scopes"] },
          sizes: { a: 0.3, c: 0.24, d: 0.24, top: 0.55 } },
        // The rest of Premiere 25's list, after the six the old shortcuts knew.
        { id: "essentials", name: qsTr("Essentials"),
          frames: { A: ["source", "effectControls", "properties", "mixer", "metadata"], B: ["program"], C: [],
                    D: ["project", "browser", "effects", "markers", "history", "info"] },
          sizes: { a: 0.4, c: 0, d: 0.28, top: 0.52 } },
        // Starter (24.x): the first-run layout, a big Program Monitor with
        // the Project panel and Properties beside it.
        { id: "starter", name: qsTr("Starter"),
          frames: { A: ["project", "browser"], B: ["program"], C: ["properties", "effectControls"],
                    D: ["effects", "markers", "history"] },
          sizes: { a: 0.26, c: 0.24, d: 0.22, top: 0.58 } },
        { id: "vertical", name: qsTr("Vertical"),
          frames: { A: ["project", "source", "effectControls"], B: ["program"], C: ["graphics", "text", "effects"],
                    D: ["browser", "markers", "history"] },
          sizes: { a: 0.3, c: 0.3, d: 0.22, top: 0.62 } },
        { id: "learning", name: qsTr("Learning"),
          frames: { A: ["source", "effectControls", "info"], B: ["program"], C: [],
                    D: ["project", "effects", "history"] },
          sizes: { a: 0.38, c: 0, d: 0.26, top: 0.52 } },
        { id: "captions", name: qsTr("Captions and Graphics"),
          frames: { A: ["text", "source", "effectControls"], B: ["program"], C: ["graphics"],
                    D: ["project", "effects", "markers", "history"] },
          sizes: { a: 0.3, c: 0.24, d: 0.24, top: 0.56 } },
        { id: "textEditing", name: qsTr("Text-Based Editing"),
          frames: { A: ["text", "source"], B: ["program"], C: [],
                    D: ["project", "effects", "markers", "history"] },
          sizes: { a: 0.4, c: 0, d: 0.26, top: 0.58 } },
        { id: "review", name: qsTr("Review"),
          frames: { A: ["source"], B: ["program"], C: ["markers"],
                    D: ["project", "metadata", "history"] },
          sizes: { a: 0.3, c: 0.24, d: 0.26, top: 0.6 } },
        // Production: several projects open side by side (Window > Projects),
        // their bins and the media browser to hand.
        { id: "production", name: qsTr("Production"),
          frames: { A: ["project", "source", "effectControls"], B: ["program"], C: [],
                    D: ["browser", "markers", "history", "progress"] },
          sizes: { a: 0.38, c: 0, d: 0.3, top: 0.52 } },
        // Libraries: what Premiere shows next to its Creative Cloud Libraries
        // panel; the template and look collections stand in for it here.
        { id: "libraries", name: qsTr("Libraries"),
          frames: { A: ["source", "effectControls"], B: ["program"], C: ["templates", "graphics", "lumetri"],
                    D: ["project", "browser", "effects", "history"] },
          sizes: { a: 0.32, c: 0.26, d: 0.24, top: 0.55 } },
        { id: "metalogging", name: qsTr("Metalogging"),
          frames: { A: ["project"], B: ["source"], C: ["metadata"],
                    D: ["browser", "info", "markers"] },
          sizes: { a: 0.44, c: 0.26, d: 0.3, top: 0.6 } },
        { id: "allPanels", name: qsTr("All Panels"),
          frames: { A: ["source", "effectControls", "mixer", "clipMixer", "lumetri", "scopes", "metadata", "timecode", "colorManagement"],
                    B: ["program", "reference"], C: ["properties", "templates", "graphics", "sound", "text", "effects"],
                    D: ["project", "browser", "markers", "history", "info", "events", "progress"] },
          sizes: { a: 0.34, c: 0.22, d: 0.28, top: 0.52 } }
    ]
    // Edit Workspaces: the menu's order and the ones it leaves out, as ids.
    property var workspaceOrder: []
    property var hiddenWorkspaces: []
    readonly property var orderedWorkspaces: {
        const all = builtInWorkspaces.concat(customWorkspaces)
        const rank = (w) => { const i = workspaceOrder.indexOf(w.id); return i < 0 ? workspaceOrder.length + all.indexOf(w) : i }
        return all.slice().sort((a, b) => rank(a) - rank(b))
    }
    readonly property var menuWorkspaces: orderedWorkspaces.filter(w => !hiddenWorkspaces.includes(w.id))
    // Saves an arrangement from the dialog; custom ones left out of `keep` go.
    function arrangeWorkspaces(order, hidden, keep) {
        const kept = customWorkspaces.filter(w => keep.includes(w.id))
        if (kept.length !== customWorkspaces.length) {
            customWorkspaces = kept
            prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        }
        workspaceOrder = order.filter(id => builtInWorkspaces.some(w => w.id === id) || kept.some(w => w.id === id))
        hiddenWorkspaces = hidden.filter(id => workspaceOrder.includes(id))
        prefs.set("workspaceOrder", JSON.stringify(workspaceOrder))
        prefs.set("workspaceHidden", JSON.stringify(hiddenWorkspaces))
        if (!workspaceOrder.includes(workspace))
            applyWorkspace("editing")
    }
    // Import Workspace from Projects: a project remembers the workspace it
    // was saved with, and opening it brings that back when this is on.
    function projectWorkspace() {
        const w = copyLayout()
        const named = builtInWorkspaces.concat(customWorkspaces).find(o => o.id === workspace)
        return { id: workspace, name: named ? named.name : workspace, layout: w }
    }
    function adoptProjectWorkspace(saved) {
        if (!saved || !saved.layout || !saved.layout.frames)
            return false
        if (!builtInWorkspaces.concat(customWorkspaces).some(w => w.id === saved.id)) {
            const entry = JSON.parse(JSON.stringify(saved.layout))
            entry.id = saved.id
            entry.name = saved.name
            customWorkspaces = customWorkspaces.concat([entry])
            prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        }
        applyWorkspace(saved.id)
        const next = JSON.parse(JSON.stringify(saved.layout))
        next.id = saved.id
        next.name = saved.name
        commit(next)
        layoutApplied()
        return true
    }
    property string workspace: "editing"
    property var layout: workspaceById("editing")
    property var customWorkspaces: []
    property var panelItems: ({})   // panel id -> its one Item, registered by Main
    // The Source monitor's recent clips, newest first (its menu lists them).
    property var recentSources: []
    // Gang Source and Program (monitor menu).
    property bool gangMonitors: false
    property Item panelPool: null   // where panels wait while no frame shows them
    property var mainWindow: null  // the app's window, for dialogs whose panel waits in the pool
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
    // Productions, Team Projects, review notes and libraries (CollabCommands):
    // its file choosers and prompts, for their panels.
    property var collab: null
    // A copied audio effect chain (Timeline effect JSON), for mixer inserts and clips.
    property var effectChainClipboard: null
    // Trim Forward/Backward Many: Preferences > Trim > Large Trim Offset,
    // or for an edit between audio clips the Audio Large Trim Offset (audio
    // samples or milliseconds, per Project Settings > Audio Display Format),
    // rounded up to whole frames since clips sit on frame boundaries.
    function largeTrimFrames() {
        const point = timeline.editPointAt(program.position)
        const ids = [point.outgoing, point.incoming].filter(id => id > 0)
        const audioOnly = ids.length > 0 && ids.every(id => !timeline.clipIsVideo(id))
        if (!audioOnly)
            return Math.max(1, prefs.trimLargeOffset)
        const seconds = timeline.audioDisplayFormat === "ms" ? prefs.trimAudioLargeOffset / 1000 : prefs.trimAudioLargeOffset / (timeline.sequenceSettings.audioRate || 48000)
        return Math.max(1, Math.ceil(seconds * timeline.fps - 1e-6))
    }
    // Edit points picked in the timeline with the Selection tool:
    // [{clipId, head, mode}], mode "trim" (red bracket), "ripple" (yellow)
    // or "roll". Trim nudges and edge drags trim all of them.
    property var selectedEdits: []
    function editMode(clipId, head) {
        const e = selectedEdits.find(e => e.clipId === clipId && e.head === head)
        return e ? e.mode : ""
    }
    // Trims every picked edit point by `delta` frames, as one undo step.
    function trimSelectedEdits(delta) {
        let done = false
        // With linked selection a trim carries the linked clip along, so
        // a picked pair trims once.
        const seen = {}
        timeline.beginGesture()
        for (const e of selectedEdits) {
            const c = timeline.clip(e.clipId)
            if (c.start === undefined)
                continue
            const key = c.link + (e.head ? ":in" : ":out")
            if (timeline.linkedSelection && c.link !== 0 && seen[key])
                continue
            seen[key] = true
            done = (e.mode === "roll" ? timeline.rollEdit(e.clipId, e.head, delta)
                                      : timeline.trimClip(e.clipId, e.head, delta, e.mode === "ripple")) || done
        }
        timeline.endGesture()
        return done
    }
    // While the Slip or Slide tool drags a clip, the Program Monitor's
    // four-up: { clipId, frames, slide }.
    property var slipPreview: null
    function trimNudge(delta) {
        if (selectedEdits.length > 0) {
            trimSelectedEdits(delta)
            return
        }
        const point = timeline.editPointAt(program.position)
        if (!point.frame && point.frame !== 0)
            return
        if (timeline.trimEdit(point.outgoing, point.incoming, trimKind, delta))
            program.seek(point.frame + (trimKind === "in" ? 0 : delta))
    }
    // Dynamic trimming: in Trim mode, J and L play from the edit point and
    // K (or any stop) moves the edit to where playback stopped.
    property var dynamicTrim: null // the edit point being trimmed
    function shuttleTrim(direction, slow) {
        if (direction === 0) {
            program.shuttle(0)
            return
        }
        if (!dynamicTrim) {
            const point = timeline.editPointAt(program.position)
            if (!point.frame && point.frame !== 0) {
                slow ? program.shuttleSlow(direction) : program.shuttle(direction)
                return
            }
            program.seek(point.frame)
            dynamicTrim = point
        }
        slow ? program.shuttleSlow(direction) : program.shuttle(direction)
    }
    function finishDynamicTrim() {
        const point = dynamicTrim
        if (!point)
            return
        dynamicTrim = null
        // Played past what the media allows: the edit goes as far as it
        // can, and the playhead lands on where it went.
        const edge = () => {
            const out = point.outgoing ? timeline.clip(point.outgoing) : null
            const inc = point.incoming ? timeline.clip(point.incoming) : null
            return out && out.clipId ? out.start + out.length : inc && inc.clipId ? inc.start : point.frame
        }
        let delta = Math.round(program.position - point.frame)
        if (delta !== 0 && !timeline.trimEdit(point.outgoing, point.incoming, trimKind, delta)) {
            let lo = 0, hi = Math.abs(delta)
            const sign = Math.sign(delta)
            while (hi - lo > 1) {
                const mid = Math.floor((lo + hi) / 2)
                if (timeline.canTrimEdit(point.outgoing, point.incoming, trimKind, sign * mid)) lo = mid
                else hi = mid
            }
            if (lo > 0)
                timeline.trimEdit(point.outgoing, point.incoming, trimKind, sign * lo)
        }
        program.seek(trimKind === "in" ? point.frame : edge())
    }
    readonly property Connections dynamicTrimWatch: Connections {
        target: program
        function onPlayingChanged() {
            // Once the stop has settled (the player's last frame lands).
            if (!program.playing && ui.dynamicTrim)
                Qt.callLater(ui.finishDynamicTrim)
        }
    }
    onTrimModeChanged: if (!trimMode && dynamicTrim) { program.pause(); dynamicTrim = null }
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
    // A menu row right-clicked: open Keyboard Shortcuts on its command.
    signal bindCommandRequested(string command)

    function workspaceById(id) {
        const all = builtInWorkspaces.concat(customWorkspaces)
        const found = all.find(w => w.id === id) || builtInWorkspaces[0]
        return JSON.parse(JSON.stringify(found))
    }
    function panelTitle(id) {
        if (String(id).startsWith("bin:")) {
            mediaPool.bins
            const name = mediaPool.binName(Number(id.slice(4)))
            return prefs.generalProjectTabLabels ? qsTr("Bin: %1").arg(name) : name
        }
        switch (id) {
        case "source": return session.sourceName ? qsTr("Source: %1").arg(session.sourceName) : qsTr("Source: (no clips)")
        case "effectControls": return qsTr("Effect Controls")
        case "mixer": return qsTr("Audio Track Mixer: %1").arg(timeline.activeName)
        case "clipMixer": return qsTr("Audio Clip Mixer: %1").arg(timeline.activeName)
        case "lumetri": return qsTr("Lumetri Color")
        case "scopes": return qsTr("Lumetri Scopes")
        case "program": return qsTr("Program: %1").arg(timeline.activeName)
        case "project": return prefs.generalProjectTabLabels ? qsTr("Project: %1").arg(project.title) : project.title
        case "effects": return qsTr("Effects")
        case "graphics": return qsTr("Essential Graphics")
        case "markers": return qsTr("Markers")
        case "history": return qsTr("History")
        case "text": return qsTr("Text")
        case "sound": return qsTr("Essential Sound")
        case "info": return qsTr("Info")
        case "search": return qsTr("Search")
        case "metadata": return qsTr("Metadata")
        case "events": return qsTr("Events")
        case "progress": return qsTr("Progress")
        case "browser": return qsTr("Media Browser")
        case "reference": return qsTr("Reference: %1").arg(timeline.activeName)
        case "timecode": return qsTr("Timecode")
        case "properties": return qsTr("Properties")
        case "templates": return qsTr("Graphics Templates")
        case "colorManagement": return qsTr("Color Management")
        case "audioAnalysis": return qsTr("Audio Analysis")
        case "motion": return qsTr("Motion")
        case "imageEditor": return qsTr("Image Editor")
        case "production": return production.active ? qsTr("Production: %1").arg(production.name) : qsTr("Production")
        case "teamProject": return qsTr("Team Project")
        case "review": return qsTr("Review Notes")
        case "libraries": return qsTr("Libraries")
        }
        return id
    }
    // Bins opened in a tab or window of their own (Preferences > General >
    // Bins): a Project panel for that bin, made by Main on request.
    property var binPanelFactory: null
    function ensureBinPanel(binId) {
        const id = "bin:" + binId
        if (!panelItems[id] && binPanelFactory) {
            const next = Object.assign({}, panelItems)
            next[id] = binPanelFactory(binId)
            panelItems = next
        }
        return id
    }
    function openBinPanel(binId, inWindow) {
        const id = ensureBinPanel(binId)
        if (frameOf(id) !== "")
            showPanel(id)
        else if (inWindow)
            undockPanel(id, { x: -1, y: -1, width: 520, height: 420 })
        else
            movePanel(id, frameOf("project") || "D", -1)
    }
    function defaultSlot(id) {
        return ["program", "reference", "imageEditor"].includes(id) ? "B" : ["source", "effectControls", "mixer", "clipMixer", "lumetri", "scopes", "timecode", "colorManagement", "audioAnalysis"].includes(id) ? "A" : "D"
    }
    function frameOf(id) {
        for (const slot of Object.keys(layout.frames || {}))
            if ((layout.frames[slot] || []).includes(id))
                return slot
        return ""
    }
    // ---- Floating panels --------------------------------------------------------------
    // Undocked panels live in their own windows, one per "F…" slot of the
    // layout, with the window's place and size in layout.floating.
    function isFloating(slot) { return String(slot).startsWith("F") }
    readonly property var floatingSlots: Object.keys(layout.frames || {}).filter(isFloating)
    function floatPanels(ids, geometry) {
        const list = ids.filter(id => id !== "")
        if (list.length === 0)
            return ""
        const slot = "F" + Date.now() + Math.floor(Math.random() * 1000)
        const next = copyLayout()
        for (const key of Object.keys(next.frames))
            next.frames[key] = next.frames[key].filter(p => !list.includes(p))
        next.frames[slot] = list
        next.current = next.current || {}
        next.current[slot] = list[0]
        next.floating = next.floating || {}
        next.floating[slot] = geometry || { x: -1, y: -1, width: 480, height: 360 }
        if (list.includes(maximizedPanel))
            maximizedPanel = ""
        commit(next)
        return slot
    }
    function undockPanel(id, geometry) { return floatPanels([id], geometry) }
    function undockGroup(slot, geometry) { return floatPanels((layout.frames[slot] || []).slice(), geometry) }
    // Docks a floating panel back in the frame it normally lives in.
    function dockPanel(id) { movePanel(id, defaultSlot(id), -1) }
    function setFloatingGeometry(slot, geometry) {
        const old = (layout.floating || {})[slot]
        if (!layout.frames[slot] || (old && old.x === geometry.x && old.y === geometry.y && old.width === geometry.width && old.height === geometry.height))
            return
        const next = copyLayout()
        next.floating = next.floating || {}
        next.floating[slot] = geometry
        commit(next)
    }
    // Closing a floating window closes its panels, as in Premiere.
    function closeFloating(slot) {
        if (!layout.frames[slot])
            return
        const next = copyLayout()
        delete next.frames[slot]
        commit(next)
    }
    // ---- Docking zones and stacked groups ------------------------------------------
    // Dropping a tab on a frame's edge splits it: the panel docks in a new
    // frame on that side ("S…" slots, layout.splits[slot] = {slot, edge,
    // size}). A frame already split hands its old neighbour to the new one.
    function splitFrame(slot, edge, id) {
        if (!id || !["left", "right", "top", "bottom"].includes(edge) || !(layout.frames || {})[slot])
            return ""
        // A frame's only panel dropped on its own edge has nowhere to split from.
        if (frameOf(id) === slot && layout.frames[slot].length === 1 && !(layout.splits || {})[slot])
            return ""
        const from = frameOf(id)
        const next = copyLayout()
        if (from !== "")
            next.frames[from] = next.frames[from].filter(p => p !== id)
        const fresh = "S" + Date.now() + Math.floor(Math.random() * 1000)
        next.frames[fresh] = [id]
        next.current = next.current || {}
        next.current[fresh] = id
        next.splits = next.splits || {}
        const old = next.splits[slot]
        next.splits[slot] = { slot: fresh, edge: edge, size: 0.5 }
        if (old)
            next.splits[fresh] = old
        if (maximizedPanel === id)
            maximizedPanel = ""
        commit(next)
        activePanel = id
        layoutApplied()
        return fresh
    }
    function setSplitSize(slot, size) {
        const split = (layout.splits || {})[slot]
        if (!split || Math.abs(split.size - size) < 1e-4)
            return
        const next = copyLayout()
        next.splits[slot].size = Math.max(0.15, Math.min(0.85, size))
        commit(next)
    }
    function setStacked(slot, on) {
        const next = copyLayout()
        next.stacked = next.stacked || {}
        if (on)
            next.stacked[slot] = true
        else
            delete next.stacked[slot]
        commit(next)
        layoutApplied()
    }
    // An emptied split frame closes: its own split, if any, takes its place.
    // An emptied main frame (A to D) takes the panels of the one split off it.
    function collapseSplits(next) {
        const splits = next.splits || {}
        let changed = true
        while (changed) {
            changed = false
            for (const key of Object.keys(splits)) {
                const child = splits[key].slot
                if (!next.frames[key]) {
                    delete splits[key]
                    changed = true
                } else if (!next.frames[child]) {
                    delete splits[key]
                    changed = true
                } else if (next.frames[child].length === 0) {
                    if (splits[child])
                        splits[key] = splits[child]
                    else
                        delete splits[key]
                    delete splits[child]
                    delete next.frames[child]
                    changed = true
                } else if (next.frames[key].length === 0) {
                    next.frames[key] = next.frames[child]
                    next.current = next.current || {}
                    next.current[key] = (next.current || {})[child]
                    if (next.stacked && next.stacked[child])
                        next.stacked[key] = true
                    if (splits[child])
                        splits[key] = splits[child]
                    else
                        delete splits[key]
                    delete splits[child]
                    delete next.frames[child]
                    changed = true
                }
            }
        }
        // Split frames nothing points to any more go.
        const reachable = new Set(Object.values(splits).map(s => s.slot))
        for (const key of Object.keys(next.frames))
            if (String(key).startsWith("S") && !reachable.has(key)) {
                const orphan = next.frames[key]
                delete next.frames[key]
                if (orphan.length > 0)
                    next.frames.D = (next.frames.D || []).concat(orphan)
            }
        if (next.stacked)
            for (const key of Object.keys(next.stacked))
                if (!next.frames[key])
                    delete next.stacked[key]
    }
    // Each change makes a new object so bindings see it, then saves. Empty
    // floating windows go away.
    function commit(next) {
        if (next.splits || Object.keys(next.frames || {}).some(k => String(k).startsWith("S")))
            collapseSplits(next)
        for (const key of Object.keys(next.frames || {}))
            if (isFloating(key) && next.frames[key].length === 0)
                delete next.frames[key]
        if (next.floating)
            for (const key of Object.keys(next.floating))
                if (!next.frames[key])
                    delete next.floating[key]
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
        // The timeline has its own place below the frames, never a tab:
        // adding it to a frame made an empty "timeline" tab.
        if (id === "timeline") {
            activePanel = id
            if (maximizedPanel !== "" && maximizedPanel !== id)
                maximizedPanel = ""
            return
        }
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
        const extra = Object.keys(layout.frames || {}).filter(k => String(k).startsWith("S")).map(currentOf)
        const order = [currentOf("A"), currentOf("B"), currentOf("C")].concat(extra, ["timeline", currentOf("D")]).filter(p => p !== "")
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
    // Layouts saved while showPanel("timeline") could add a timeline tab
    // to a frame lose it: that tab never had anything to show.
    function withoutTimelineTab(saved) {
        if (!Object.keys(saved.frames).some(k => (saved.frames[k] || []).includes("timeline")))
            return saved
        const next = JSON.parse(JSON.stringify(saved))
        for (const k of Object.keys(next.frames))
            next.frames[k] = (next.frames[k] || []).filter(p => p !== "timeline")
        return next
    }
    function applyWorkspace(id) {
        workspace = id
        let saved = {}
        try { saved = JSON.parse(typeof prefs !== "undefined" ? prefs.workspaceLayouts : "{}") } catch (e) {}
        layout = saved[id] && saved[id].frames ? withoutTimelineTab(saved[id]) : workspaceById(id)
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
    // Export Workspace: the current layout (and its panel sizes) as a file
    // another machine can import; Import adds it as a custom workspace.
    function workspaceFile(sizes) {
        const w = projectWorkspace()
        const layout = JSON.parse(JSON.stringify(w.layout))
        if (sizes)
            layout.sizes = sizes
        return { format: "a1edit-workspace", version: 1, name: w.name, layout: layout }
    }
    function importWorkspaceFile(data) {
        if (!data || data.format !== "a1edit-workspace" || !data.layout || !data.layout.frames)
            return false
        const entry = JSON.parse(JSON.stringify(data.layout))
        entry.id = "custom-" + Date.now()
        let name = String(data.name || "Imported")
        while (builtInWorkspaces.concat(customWorkspaces).some(w => w.name === name))
            name += " " + qsTr("(Imported)")
        entry.name = name
        customWorkspaces = customWorkspaces.concat([entry])
        prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        applyWorkspace(entry.id)
        return true
    }
    function deleteWorkspace(id) {
        customWorkspaces = customWorkspaces.filter(w => w.id !== id)
        prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        if (workspace === id)
            applyWorkspace("editing")
    }
    function restoreWorkspaces() {
        try { customWorkspaces = JSON.parse(prefs.workspaceCustom || "[]") } catch (e) { customWorkspaces = [] }
        try { workspaceOrder = JSON.parse(prefs.workspaceOrder || "[]") } catch (e) { workspaceOrder = [] }
        try { hiddenWorkspaces = JSON.parse(prefs.workspaceHidden || "[]") } catch (e) { hiddenWorkspaces = [] }
        applyWorkspace(prefs.workspaceName || "editing")
    }

    // Events panel: what the app has told me, newest first.
    property var events: []
    function logEvent(text) {
        events = [{ time: new Date().toLocaleTimeString(Qt.locale(), "HH:mm:ss"), text: text }].concat(events).slice(0, 500)
    }

    signal toast(string text)
    signal sourceTabRequested()
    // The iXML track names an audio clip plays: the one it picks, a pair,
    // or all of them for the whole file ("" when the file names none).
    function ixmlChannels(clipId, path) {
        const names = mediaMeta.channelNames(path)
        if (!names || names.length === 0)
            return ""
        const c = timeline.clip(clipId).channels || 0
        if (c >= 64)
            return [names[2 * (c - 64)], names[2 * (c - 64) + 1]].filter(n => !!n).join(" + ")
        if (c >= 16)
            return names[c - 16] || ""
        if (c === 1 || c === 2)
            return names[c - 1] || ""
        return names.join(", ")
    }
    signal effectControlsRequested()
    // Double-clicking a counting leader re-opens its setup (Main's New Item dialog).
    signal leaderEditRequested(int id)
    signal markerEditRequested(real frame)
    // A clip marker's Marker dialog: the clip and the marker's source frame.
    signal clipMarkerEditRequested(int clipId, real frame)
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
    // A toggle command's state for its menu tick, or undefined for a plain one.
    function commandChecked(id) { const c = registry ? registry.byId[id] : null; return c && c.checked ? c.checked() : undefined }
    function showSourceTab() { sourceTabRequested() }

    function placeDragProxy(item, x, y) {
        if (!dragProxy || dragProxy.Drag.active)
            return
        const p = item.mapToItem(dragProxy.parent, x, y)
        dragProxy.x = p.x - dragProxy.width / 2
        dragProxy.y = p.y - dragProxy.height / 2
    }
    // While a drag is on, the proxy's centre is the pointer: MouseArea's
    // own drag only starts moving it past the threshold, which left the
    // label and the timeline's ghost clip trailing the pointer.
    function followPointer(item, x, y) {
        if (!dragProxy || !dragProxy.Drag.active)
            return
        const p = item.mapToItem(dragProxy.parent, x, y)
        dragProxy.x = p.x - dragProxy.width / 2
        dragProxy.y = p.y - dragProxy.height / 2
    }
    function beginMediaDrag(item, keys) {
        dragMedia = item
        dragProxy.label = item.name
        dragProxy.Drag.keys = keys || ["a1edit/media"]
        dragProxy.Drag.active = true
    }
    function endMediaDrag() {
        if (dragProxy && dragProxy.Drag.active)
            dragProxy.Drag.drop()
        if (dragProxy)
            dragProxy.Drag.active = false
        dragMedia = null
        dropPreview = false
    }
}
