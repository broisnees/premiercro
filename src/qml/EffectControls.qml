import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Effect Controls, as in Premiere: the selected clip's video effects, then
// its linked audio clip's, each property with a stopwatch, value, keyframe
// navigator and reset on the left and its keyframes on a lane to the right.
Item {
    id: controls
    readonly property var transitionPick: Ui.selectedTransition
    property var transitionClip: ({})
    onTransitionPickChanged: transitionClip = transitionPick ? timeline.clip(transitionPick.clipId) : ({})
    readonly property int videoId: { const s = timeline.selection; for (const id of s) if (timeline.clipIsVideo(id)) return id; return 0 }
    readonly property int audioId: { const s = timeline.selection; for (const id of s) if (!timeline.clipIsVideo(id)) return id; return 0 }
    property var videoClip: ({})
    // Channel Map: Re-map… on an audio effect.
    ChannelMapDialog { id: channelMapDialog; objectName: "channelMapDialog" }
    readonly property var channelMap: channelMapDialog
    // Play Audio: the selected clip's audio alone, from the playhead when
    // it's over the clip, else from its start; again stops it.
    function playAudio() {
        if (!audioId || prefs.ecAudioPlayback === false)
            return false
        if (program.playing && program.auditioning() === audioId) {
            program.pause()
            return true
        }
        const c = timeline.clip(audioId)
        const from = program.position >= c.start && program.position < c.start + c.length ? program.position : c.start
        program.auditionClip(audioId, from, c.start + c.length, prefs.ecLoopAudio === true)
        return true
    }
    property var audioClip: ({})
    property var collapsed: ({})
    property real split: 0.6
    // Show/Hide Timeline View: without it the properties take the width.
    property bool timelineView: true
    // The sequence markers that fall inside the clip, for the time ruler.
    readonly property var laneMarkers: timeline.markers.filter(m => m.frame >= clipStart && m.frame < clipStart + clipLength)
    // The keyframe area shows while the panel has room for it beside the
    // properties; a narrow panel gives the properties the whole width.
    // Squeezed, it pushed the property column out of sight but for its
    // reset buttons.
    readonly property bool lanesShown: timelineView && width >= 330 + 140 + 14
    readonly property real leftWidth: lanesShown ? Math.max(330, Math.min(width * split, width - 140 - 14)) : width - 14
    readonly property real laneWidth: lanesShown ? Math.max(40, width - leftWidth - 14) : 0
    readonly property var anyClip: videoId ? videoClip : audioClip
    // The Master chip: the master clip's effects (every clip of the media
    // gets them) instead of this clip's own.
    property bool masterMode: false
    readonly property string masterPath: anyClip.kind === "media" ? (anyClip.path || "") : ""
    property var masterList: []
    function refreshMaster() { masterList = masterMode && masterPath ? timeline.masterEffects(masterPath) : [] }
    onMasterModeChanged: refreshMaster()
    onMasterPathChanged: { if (!masterPath) masterMode = false; refreshMaster() }
    Connections { target: timeline; function onChanged() { if (controls.masterMode) controls.refreshMaster() } }
    // Pin to Clip (the panel menu): the lane spans the clip; unpinned, the
    // whole sequence, so keys line up with the timeline.
    property bool pinned: true
    property bool snapKeys: true
    property bool onlyKeyframed: false   // Filter Properties: keyframed only
    property bool audioUnits: false      // Show Audio Time Units
    property var expanded: ({})          // properties twirled open to their graphs
    property var selectedEffect: null    // {clipId, index}: Remove Selected Effect, Effect Enabled
    // The effect heading's right-click menu: one for every heading.
    property Item menuHeader: null
    function openEffectMenu(header) {
        menuHeader = header
        effectMenu.popup()
    }
    PMenu {
        id: effectMenu
        readonly property var fx: controls.menuHeader ? controls.menuHeader.effectData : null
        readonly property int targetClip: controls.menuHeader ? controls.menuHeader.clipId : 0
        PMenuItem {
            text: qsTr("Cut")
            enabled: !!effectMenu.fx && controls.menuHeader.removable
            onTriggered: { timeline.copyEffects(effectMenu.targetClip, [effectMenu.fx.index]); controls.menuHeader.removed() }
        }
        PMenuItem { text: qsTr("Copy"); enabled: !!effectMenu.fx; onTriggered: timeline.copyEffects(effectMenu.targetClip, [effectMenu.fx.index]) }
        PMenuItem { text: qsTr("Paste"); enabled: timeline.hasEffectClipboard() && effectMenu.targetClip > 0; onTriggered: timeline.pasteEffects([effectMenu.targetClip]) }
        PMenuItem {
            text: qsTr("Clear")
            enabled: !!effectMenu.fx && controls.menuHeader.removable
            onTriggered: controls.menuHeader.removed()
        }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Effect Enabled")
            checkable: true
            enabled: !!effectMenu.fx && controls.menuHeader.canToggle
            checked: !!effectMenu.fx && effectMenu.fx.enabled !== false
            onTriggered: timeline.setEffectEnabled(effectMenu.targetClip, effectMenu.fx.index, checked)
        }
        PMenuItem {
            objectName: "compareEffect"
            text: qsTr("Before/After This Effect")
            checkable: true
            enabled: !!effectMenu.fx && controls.menuHeader.canToggle
            checked: !!effectMenu.fx && program.compare && program.compareEffect.clip === effectMenu.targetClip
                     && program.compareEffect.index === effectMenu.fx.index
            onTriggered: {
                if (!checked) {
                    program.compare = false
                    return
                }
                program.compareEffect = { clip: effectMenu.targetClip, index: effectMenu.fx.index, name: effectMenu.fx.name || "" }
                program.compare = true
            }
        }
        PMenuItem {
            text: qsTr("Save Preset…")
            enabled: !!effectMenu.fx && controls.menuHeader.canToggle
            onTriggered: Ui.run("internal.savePreset:" + effectMenu.targetClip + ":" + controls.menuHeader.blockKey)
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Reset Effect"); enabled: !!effectMenu.fx; onTriggered: controls.menuHeader.reset() }
    }
    // Add or Remove Keyframe (the command): on the picked effect's keyframed
    // properties, else on every keyframed property of the clip, as one step.
    function toggleKeyAtPlayhead() {
        const id = selectedEffect ? selectedEffect.clipId : (videoId || timeline.selection[0] || 0)
        const clip = id ? timeline.clip(id) : null
        if (!clip)
            return false
        const effects = selectedEffect ? clip.effects.filter(e => e.index === selectedEffect.index) : clip.effects
        let any = false
        timeline.beginGesture()
        for (const fx of effects)
            for (const p of fx.params)
                if (p.animated) {
                    timeline.toggleKey(id, fx.index, p.key, program.position)
                    any = true
                }
        timeline.endGesture()
        return any
    }
    readonly property real clipStart: pinned ? (anyClip.start || 0) : 0
    readonly property real clipLength: pinned ? Math.max(1, anyClip.length || 1) : Math.max(1, timeline.duration, (anyClip.start || 0) + (anyClip.length || 1))
    readonly property var selectedFx: {
        const pick = selectedEffect
        if (!pick)
            return null
        const c = pick.clipId === videoId ? videoClip : pick.clipId === audioId ? audioClip : null
        return c && c.effects ? c.effects.find(e => e.index === pick.index) || null : null
    }
    function removeSelectedEffect() {
        const fx = selectedFx
        if (!fx || fx.intrinsic)
            return false
        timeline.removeEffect(selectedEffect.clipId, fx.index)
        selectedEffect = null
        return true
    }
    function toggleSelectedEffect() {
        const fx = selectedFx
        if (fx)
            timeline.setEffectEnabled(selectedEffect.clipId, fx.index, !fx.enabled)
    }
    function toggleExpanded(key) {
        const next = Object.assign({}, expanded)
        next[key] = !next[key]
        expanded = next
    }

    // The shown clips' data. Every row binds to it, so it's replaced only
    // when it actually changed: an edit elsewhere in the sequence, or a
    // playhead move with no keyframes, leaves the panel alone. A hidden
    // panel catches up when it's shown.
    property string videoKey: ""
    property string audioKey: ""
    property bool stale: false
    function refresh() {
        if (!controls.visible && (videoId || audioId) && videoKey !== "") {
            stale = true
            return
        }
        stale = false
        // Each assignment is skipped when nothing changed (Ui.shareClip
        // hands back the same object).
        videoClip = Ui.shareClip(videoId, program.position, videoClip)
        audioClip = Ui.shareClip(audioId, program.position, audioClip)
        videoKey = "loaded"
        audioKey = "loaded"
    }
    // The rows each block showed last, by clip and effect: a row equal to
    // last time's (same kind and label, the same value objects) is reused.
    property var rowMemo: ({})
    // Compared without Object.keys() or closures: this runs for the edited
    // effect on every drag step, and each array it made was garbage.
    function sameRow(a, b) {
        if (!a || !b)
            return false
        let count = 0
        for (const k in b) {
            ++count
            const x = a[k], y = b[k]
            if (x === y)
                continue
            if (!Array.isArray(x) || !Array.isArray(y) || x.length !== y.length)
                return false
            for (let i = 0; i < x.length; ++i)
                if (x[i] !== y[i])
                    return false
        }
        for (const k in a)
            --count
        return count === 0
    }
    // Last time's array itself when every row is the same, so the rows'
    // bindings don't fire at all.
    function reuseRows(key, rows) {
        const was = rowMemo[key] || []
        let same = was.length === rows.length
        for (let i = 0; i < rows.length; ++i) {
            if (sameRow(was[i], rows[i]))
                rows[i] = was[i]
            else
                same = false
        }
        if (same)
            return was
        rowMemo[key] = rows
        return rows
    }
    onVisibleChanged: if (visible && stale) refresh()
    onVideoIdChanged: { resetView(); refresh() }
    onAudioIdChanged: { resetView(); refresh() }
    Connections { target: timeline; function onChanged() { controls.refresh() } }
    // A property's expression, loop and wiggle (ExpressionDialog.qml).
    ExpressionDialog { id: expressionDialog }
    // Values follow the playhead (for keyframes), no faster than needed.
    Connections { target: program; function onPositionChanged() { if ((controls.videoId || controls.audioId) && !refreshTimer.running) refreshTimer.start() } }
    Timer { id: refreshTimer; interval: program.playing ? 100 : 33; onTriggered: controls.refresh() }

    // The part of the clip the lanes show, as fractions of it: the zoom
    // bar under the lanes narrows it, as in Premiere.
    property real viewStart: 0
    property real viewEnd: 1
    readonly property real viewSpan: Math.max(1e-6, viewEnd - viewStart)
    function resetView() { viewStart = 0; viewEnd = 1 }
    onPinnedChanged: resetView()
    // The first and last frame the lanes show.
    readonly property real viewFirst: clipStart + viewStart * clipLength
    readonly property real viewFrames: viewSpan * clipLength
    function laneX(frame) { return ((frame - clipStart) / clipLength - viewStart) / viewSpan * laneWidth }
    readonly property real lanePxPerFrame: laneWidth / viewFrames

    // Keyframe drag: picked keys preview at frame + keyDrag until release,
    // which moves them all as one undo step.
    property real keyDrag: 0
    property bool keyDragging: false
    property string keyHint: ""
    property point keyHintAt
    // Marquee over the lanes, in controls coordinates.
    property rect keyMarquee: Qt.rect(0, 0, 0, 0)
    signal keyMarqueeCommitted(rect area)
    // The keyframes a marquee covers, gathered here: an array handed through
    // a signal arrives as a copy, so the rows add to this one instead.
    property var marqueePicks: []
    // Every keyframe of a clip's effects, as selection entries (Select All).
    function allKeyEntries(clipId) {
        const list = []
        const clip = timeline.clip(clipId)
        for (const fx of clip.effects || [])
            for (const p of fx.params || [])
                for (const k of p.keys || [])
                    list.push({ clipId: clipId, index: fx.index, type: fx.type, key: p.key, frame: k.frame, value: k.value, interpolation: k.interpolation })
        return list
    }

    // Lands on the playhead when within 5 px of it.
    // Keyframes dragged with snapping on catch the playhead, the clip's
    // ends, the sequence In and Out, and the other (unpicked) keyframes, as
    // in Premiere, within 5 pixels.
    function snapKeyFrame(frame) {
        if (!snapKeys)
            return frame
        let best = frame, bestDistance = 5 / Math.max(1e-6, lanePxPerFrame)
        const consider = (f) => {
            const d = Math.abs(frame - f)
            if (d < bestDistance) {
                bestDistance = d
                best = f
            }
        }
        consider(program.position)
        consider(clipStart)
        consider(clipStart + clipLength)
        if (timeline.inPoint >= 0)
            consider(timeline.inPoint)
        if (timeline.outPoint >= 0)
            consider(timeline.outPoint)
        for (const pair of [[videoId, videoClip], [audioId, audioClip]]) {
            const c = pair[1]
            if (!pair[0] || !c || !c.effects)
                continue
            for (const e of c.effects)
                for (const p of e.params)
                    for (const k of p.keys || [])
                        if (!Ui.isKeySelected(pair[0], e.index, p.key, k.frame))
                            consider(k.frame)
        }
        return best
    }
    function finishKeyDrag() {
        const delta = keyDrag
        keyDrag = 0
        keyDragging = false
        keyHint = ""
        if (delta === 0 || Ui.selectedKeys.length === 0)
            return
        const applied = timeline.moveKeys(Ui.selectedKeys, delta)
        if (applied !== 0)
            Ui.selectedKeys = Ui.selectedKeys.map(k => Object.assign({}, k, { frame: k.frame + applied }))
    }
    function showKeyHint(text, item, x) {
        const p = item.mapToItem(controls, x, 0)
        keyHintAt = Qt.point(Math.max(4, Math.min(controls.width - 120, p.x + 12)), Math.max(0, p.y - 26))
        keyHint = text
    }
    function frameAtLane(x) { return Math.round(clipStart + Math.max(0, Math.min(1, viewStart + x / laneWidth * viewSpan)) * (clipLength - 1)) }
    // The playhead as the panel's time display shows it: the project's
    // display format, or with Show Audio Time Units the seconds then audio
    // samples at the sequence's rate or milliseconds (Project Settings > Audio Display
    // Format).
    function timeText(frame) {
        if (!audioUnits)
            return timeline.timecode(frame)
        const seconds = frame / timeline.fps
        const head = timeline.smpteTimecode(Math.floor(frame)).replace(/[:;]\d+$/, "")
        if (timeline.audioDisplayFormat === "ms")
            return head + "." + String(Math.round(seconds * 1000) % 1000).padStart(3, "0")
        const rate = timeline.sequenceSettings.audioRate || 48000
        return head + ":" + String(Math.round(seconds * rate) % rate).padStart(5, "0")
    }

    // A mask group's twirl key: Mask (1) keeps the key it always had.
    function maskGroupKey(clipId, index, slot) { return clipId + ":" + index + ":mask" + (slot > 1 ? slot : "") }
    // Mask heading menu: Copy / Paste and the rest, for the mask right-clicked.
    property int menuMaskClip: 0
    property int menuMaskEffect: -1
    property int menuMaskSlot: 1
    property bool menuMaskPaste: false
    function openMaskMenu(clipId, index, slot, item, x, y) {
        menuMaskClip = clipId
        menuMaskEffect = index
        menuMaskSlot = slot
        menuMaskPaste = timeline.hasCopiedMask()
        maskMenuLoader.active = true
        const p = item.mapToItem(controls, x, y)
        maskMenuLoader.item.popup(controls, p.x, p.y)
    }
    function renameMaskAt(clipId, index, slot) {
        renameMaskClip = clipId
        renameMaskEffect = index
        renameMaskSlot = slot
    }
    property int renameMaskClip: 0
    property int renameMaskEffect: -1
    property int renameMaskSlot: 0
    Loader {
        id: maskMenuLoader
        active: false
        sourceComponent: PMenu {
            objectName: "maskMenu"
            PMenuItem {
                text: qsTr("Rename")
                onTriggered: controls.renameMaskAt(controls.menuMaskClip, controls.menuMaskEffect, controls.menuMaskSlot)
            }
            PMenuItem {
                text: qsTr("Duplicate")
                onTriggered: {
                    const slot = timeline.duplicateMask(controls.menuMaskClip, controls.menuMaskEffect, controls.menuMaskSlot)
                    if (slot > 0)
                        Ui.pickMask(controls.menuMaskClip, controls.menuMaskEffect, slot)
                }
            }
            PMenuItem {
                text: qsTr("Delete")
                onTriggered: controls.deleteMask(controls.menuMaskClip, controls.menuMaskEffect, controls.menuMaskSlot)
            }
            PMenuSeparator {}
            PMenuItem {
                text: qsTr("Copy")
                onTriggered: timeline.copyMask(controls.menuMaskClip, controls.menuMaskEffect, controls.menuMaskSlot)
            }
            PMenuItem {
                text: qsTr("Paste")
                enabled: controls.menuMaskPaste
                onTriggered: {
                    const slot = timeline.pasteMask(controls.menuMaskClip, controls.menuMaskEffect)
                    if (slot > 0)
                        Ui.pickMask(controls.menuMaskClip, controls.menuMaskEffect, slot)
                }
            }
        }
    }
    function deleteMask(clipId, index, slot) {
        if (!timeline.deleteMask(clipId, index, slot))
            return false
        if (Ui.maskClip === clipId && Ui.maskEffect === index && Ui.maskSlot === slot) {
            const left = timeline.masksOf(clipId, index)
            if (left.length > 0)
                Ui.maskSlot = left[0]
            else
                Ui.pickMask(0, -1)
        }
        return true
    }
    // A new mask on the effect (the mask buttons add one, as Premiere's).
    function addMask(clipId, index, shape) {
        const slot = timeline.addMask(clipId, program.position, shape, index)
        if (slot > 0)
            Ui.pickMask(clipId, index, slot)
        return slot
    }

    // Color Mode's rows in Premiere's groups. `fx` may be another block's
    // (an Adjustment shown under its last mask), so each row names its effect.
    function colorModeRows(fx) {
        const rows = []
        const byKey = {}
        for (const p of fx.params)
            byKey[p.key] = p
        const add = (key) => {
            const p = byKey[key]
            if (p)
                rows.push({ kind: key.endsWith("On") ? "check" : "param", param: p, label: p.label, fxIndex: fx.index, fxType: fx.type })
        }
        const balance = (suffix, label) => rows.push({ kind: "pair", label: label, params: [byKey["balanceX" + suffix], byKey["balanceY" + suffix]],
                                                       offset: [0, 0], fxIndex: fx.index, fxType: fx.type })
        rows.push({ kind: "heading", label: qsTr("Color And Contrast") })
        for (const k of ["lumOn", "contrast", "pivot", "exposure", "black", "chromaOn", "temperature", "tint", "saturation"])
            add(k)
        balance("", qsTr("Balance"))
        const ranges = [["S", qsTr("Shadows")], ["M", qsTr("Midtones")], ["H", qsTr("Highlights")]]
        for (const [suffix, name] of ranges) {
            rows.push({ kind: "heading", label: name })
            for (const k of ["contrast", "exposure", "temperature", "saturation"])
                add(k + suffix)
            balance(suffix, qsTr("%1 Balance").arg(name))
        }
        rows.push({ kind: "heading", label: qsTr("Color Shift") })
        add("shiftOn")
        add("shiftCount")
        const count = byKey.shiftCount ? Math.round(byKey.shiftCount.value) : 5
        for (let i = 1; i <= count; ++i)
            for (const k of ["shiftHue", "hueShift", "satShift", "lumShift"])
                add(k + i)
        rows.push({ kind: "heading", label: qsTr("Detail") })
        for (const k of ["detailOn", "texture", "sharpness"])
            add(k)
        return rows.filter(r => r.kind === "heading" || (r.param !== undefined ? !!r.param : r.params.every(x => !!x)))
    }
    // A Color panel mask: Path (with the tracker) and Transform for a shape,
    // the key's ranges for HSL and Luminance, then how it combines. The
    // last mask of an Adjustment carries the Adjustment's own rows.
    function colorMaskRows(fx, all) {
        const rows = []
        const byKey = {}
        for (const p of fx.params)
            byKey[p.key] = p
        const add = (key, kind) => { if (byKey[key]) rows.push({ kind: kind || "param", param: byKey[key], label: byKey[key].label }) }
        const kind = byKey.maskKind ? Math.round(byKey.maskKind.value) : 0
        if (kind === 0) {
            if (byKey.maskShape.value >= 1) {
                rows.push({ kind: "maskPath", param: byKey.maskShape, label: qsTr("Path") })
                rows.push({ kind: "heading", label: qsTr("Transform") })
                rows.push({ kind: "pair", label: qsTr("Center"), params: [byKey.maskX, byKey.maskY], offset: [0, 0] })
                rows.push({ kind: "pair", label: qsTr("Size"), params: [byKey.maskWidth, byKey.maskHeight], offset: [0, 0] })
                add("maskRotation")
            }
            add("maskFeather")
            add("maskOpacity")
            add("maskExpansion")
        } else {
            for (const k of kind === 1 ? ["hueCenter", "hueRange", "satMin", "satMax", "lumMin", "lumMax", "softness"] : ["lumMin", "lumMax", "softness"])
                add(k)
            add("maskOpacity")
        }
        add("maskInvert", "check")
        add("blend", "choice")
        const siblings = all.filter(e => e.type === "colorMask" && e.adjustment === fx.adjustment)
        const owner = all.find(e => e.index === fx.adjustment)
        if (owner && siblings.length > 0 && siblings[siblings.length - 1].index === fx.index)
            return rows.concat(colorModeRows(owner))
        return rows
    }

    // The rows an effect shows. Motion groups Position and Anchor Point
    // into pairs and Uniform Scale into a checkbox, as Premiere does.
    function rowsFor(fx, all) {
        const rows = []
        const byKey = {}
        for (const p of fx.params)
            byKey[p.key] = p
        // A Color panel Adjustment with masks shows its values after its
        // masks, under the last one (colorMaskRows).
        if (fx.type === "colorMode")
            return (all || []).some(e => e.type === "colorMask" && e.adjustment === fx.index) ? [] : colorModeRows(fx)
        if (fx.type === "colorMask")
            return colorMaskRows(fx, all || [])
        if (fx.type === "motion") {
            rows.push({ kind: "pair", label: qsTr("Position"), params: [byKey.x, byKey.y], offset: [timeline.frameWidth / 2, timeline.frameHeight / 2] })
            rows.push({ kind: "param", param: byKey.scale, label: byKey.scale.label })
            rows.push({ kind: "param", param: byKey.scaleWidth, label: byKey.scaleWidth.label, disabled: byKey.uniform.value >= 0.5 })
            rows.push({ kind: "check", param: byKey.uniform, label: byKey.uniform.label })
            rows.push({ kind: "param", param: byKey.rotation, label: byKey.rotation.label })
            rows.push({ kind: "pair", label: qsTr("Anchor Point"), params: [byKey.anchorX, byKey.anchorY], offset: [0, 0] })
            if (byKey.antiFlicker)
                rows.push({ kind: "param", param: byKey.antiFlicker, label: byKey.antiFlicker.label })
            return rows
        }
        // The mask rows Opacity and Lumetri share: a group for each mask,
        // Mask (1), (2)... (their keys numbered as Ui.maskKey).
        const maskRows = () => {
            for (let k = 1; k <= Ui.maxMasks; ++k) {
                const at = (suffix) => byKey[Ui.maskKey(k, suffix)]
                const shape = at("Shape")
                if (!shape || shape.value < 1)
                    continue
                // Premiere's group: the mask's own heading, picked to show
                // and edit it in the Program Monitor, twirled shut to hide.
                const named = (fx.strings || []).find(s => s.key === Ui.maskKey(k, "Name"))
                rows.push({ kind: "maskHeader", param: shape, slot: k, invert: at("Invert"),
                            label: named && named.value ? named.value : qsTr("Mask (%1)").arg(k) })
                rows.push({ kind: "maskPath", param: shape, slot: k, label: qsTr("Mask Path") })
                rows.push({ kind: "pair", slot: k, label: qsTr("Mask Center"), params: [at("X"), at("Y")], offset: [0, 0] })
                rows.push({ kind: "pair", slot: k, label: qsTr("Mask Size"), params: [at("Width"), at("Height")], offset: [0, 0] })
                if (at("Rotation"))
                    rows.push({ kind: "param", slot: k, param: at("Rotation"), label: at("Rotation").label })
                rows.push({ kind: "param", slot: k, param: at("Feather"), label: at("Feather").label })
                if (at("Opacity"))
                    rows.push({ kind: "param", slot: k, param: at("Opacity"), label: at("Opacity").label })
                rows.push({ kind: "param", slot: k, param: at("Expansion"), label: at("Expansion").label })
                rows.push({ kind: "check", slot: k, param: at("Invert"), label: at("Invert").label })
            }
        }
        if (fx.type === "opacity") {
            // As Premiere orders it: the mask tools, the mask, then
            // Opacity and Blend Mode.
            rows.push({ kind: "maskTools", param: byKey.maskShape, label: "" })
            maskRows()
            rows.push({ kind: "param", param: byKey.opacity, label: byKey.opacity.label })
            rows.push({ kind: "choice", param: byKey.blend, label: byKey.blend.label })
            return rows
        }
        if (fx.type === "lumetri") {
            if (byKey.maskShape) {
                rows.push({ kind: "maskTools", param: byKey.maskShape, label: "" })
                maskRows()
            }
            // Premiere's Lumetri sections; curves and looks are edited in
            // the Lumetri Color panel.
            const section = (label, keys) => {
                rows.push({ kind: "heading", label: label })
                for (const k of keys) {
                    const p = byKey[k]
                    if (p)
                        rows.push({ kind: !p.animatable && p.min === 0 && p.max === 1 ? "check" : "param", param: p, label: p.label })
                }
            }
            const wheels = (label, pairs) => {
                rows.push({ kind: "heading", label: label })
                for (const w of pairs)
                    if (byKey[w[1]]) {
                        rows.push({ kind: "pair", label: w[0], params: [byKey[w[1]], byKey[w[2]]], offset: [0, 0] })
                        rows.push({ kind: "param", param: byKey[w[3]], label: w[0] + " " + qsTr("Level") })
                    }
            }
            section(qsTr("Basic Correction"), ["temperature", "tint", "exposure", "contrast", "highlights", "shadows", "whites", "blacks", "saturation", "vibrance"])
            section(qsTr("Creative"), ["lookIntensity", "fadedFilm", "creativeSharpen", "creativeVibrance", "creativeSaturation", "tintBalance"])
            rows.push({ kind: "pair", label: qsTr("Shadow Tint"), params: [byKey.shadowTintX, byKey.shadowTintY], offset: [0, 0] })
            rows.push({ kind: "pair", label: qsTr("Highlight Tint"), params: [byKey.highlightTintX, byKey.highlightTintY], offset: [0, 0] })
            wheels(qsTr("Color Wheels"), [[qsTr("Shadows"), "liftX", "liftY", "liftL"], [qsTr("Midtones"), "gammaX", "gammaY", "gammaL"],
                                          [qsTr("Highlights"), "gainX", "gainY", "gainL"]])
            section(qsTr("HSL Secondary"), ["hslOn", "hslHue", "hslRange", "hslSoftness", "hslSatMin", "hslLumMin", "hslLumMax",
                                            "hslHueShift", "hslSaturation", "hslLuminance"])
            section(qsTr("Vignette"), ["vignetteAmount", "vignetteMidpoint", "vignetteRoundness", "vignetteFeather"])
            return rows.filter(r => r.kind === "heading" || (r.param !== undefined ? !!r.param : r.params.every(x => !!x)))
        }
        // A shape shows Roundness only as a rectangle and Sides only as a polygon.
        const shapeKind = fx.type === "shape" ? ((fx.strings.find(s => s.key === "shape") || {}).value || "Rectangle") : ""
        // Effects with a mask of their own: the mask tools first, as on
        // Opacity, and the mask's rows after the effect's own.
        if (byKey.maskShape)
            rows.push({ kind: "maskTools", param: byKey.maskShape, label: "" })
        const maskKey = /^mask\d?(Shape|X|Y|Width|Height|Rotation|Feather|Opacity|Expansion|Invert)$/
        const list = fx.params.filter(p => !byKey.maskShape || !maskKey.test(p.key))
        // Dynamics Processing with a drawn curve: Threshold, Ratio and Knee
        // no longer shape it, so they show dimmed.
        const curveDrawn = fx.type === "compressor" && ((fx.strings || []).find(s => s.key === "curve") || {}).value > ""
        for (let i = 0; i < list.length; ++i) {
            const p = list[i]
            if ((p.key === "corner" && shapeKind !== "" && shapeKind !== "Rectangle")
                || (p.key === "sides" && shapeKind !== "" && shapeKind !== "Polygon" && shapeKind !== "Star")
                || (p.key === "starInner" && shapeKind !== "" && shapeKind !== "Star"))
                continue
            // A point on the picture ("Center X", "Center Y") shows as one
            // row with two numbers, as Premiere does.
            const next = list[i + 1]
            if (next && p.label.endsWith(" X") && next.label.endsWith(" Y")
                    && p.label.slice(0, -2) === next.label.slice(0, -2) && p.choices.length === 0 && next.choices.length === 0) {
                rows.push({ kind: "pair", label: p.label.slice(0, -2), params: [p, next], offset: [0, 0] })
                ++i
                continue
            }
            if (p.choices.length > 0)
                rows.push({ kind: "choice", param: p, label: p.label })
            // Bypass is a switch even where I can keyframe it (Volume).
            else if ((!p.animatable || p.key === "bypass") && p.min === 0 && p.max === 1)
                rows.push({ kind: "check", param: p, label: p.label })
            else
                rows.push({ kind: "param", param: p, label: p.label, disabled: curveDrawn && ["threshold", "ratio", "knee"].includes(p.key) })
        }
        if (byKey.maskShape)
            maskRows()
        return rows
    }

    // A picked transition: its type, duration and custom settings, as
    // Premiere shows them.
    Rectangle {
        id: transitionPanel
        visible: controls.transitionPick !== null
        anchors.fill: parent
        color: Style.panel
        z: 10
        Connections {
            target: timeline
            function onChanged() {
                if (controls.transitionPick) {
                    controls.transitionClip = timeline.clip(controls.transitionPick.clipId)
                    transitionPanel.revision++
                }
            }
        }
        // Bumped on every edit, so the A and B previews redraw.
        property int revision: 0
        property bool actualSources: false
        function preview(at) {
            return controls.transitionPick && revision >= 0 && controls.transitionClip.isVideo
                   ? timeline.transitionPreview(controls.transitionPick.clipId, head, at, actualSources) : ""
        }
        Connections {
            target: Ui
            function onTransitionGradientPicked(path) {
                if (controls.transitionPick)
                    timeline.setClipTransitionSetting(controls.transitionPick.clipId, transitionPanel.head, "gradient", path)
            }
        }
        readonly property bool head: controls.transitionPick ? controls.transitionPick.head : true
        readonly property string type: head ? (controls.transitionClip.transInType || "") : (controls.transitionClip.transOutType || "")
        readonly property real frames: head ? (controls.transitionClip.transIn || 0) : (controls.transitionClip.transOut || 0)
        readonly property var settings: type !== "" ? timeline.transitionSettings(type) : []
        readonly property var values: (head ? controls.transitionClip.transInSettings : controls.transitionClip.transOutSettings) || ({})
        function valueOf(entry) { return values[entry.key] !== undefined ? values[entry.key] : entry.defaultValue }
        function set(key, value) { timeline.setClipTransitionSetting(controls.transitionPick.clipId, head, key, value) }
        Flickable {
            WheelScroller {}
            anchors.fill: parent
            anchors.margins: 12
            contentHeight: transitionColumn.height
            clip: true
            Column {
                id: transitionColumn
                width: parent.width
                spacing: 10
                Text { text: Ui.transitionName(transitionPanel.type); color: "white"; font.pixelSize: Style.title; font.weight: Font.DemiBold }
                Text {
                    text: qsTr("On %1, at its %2").arg(controls.transitionClip.name || "").arg(transitionPanel.head ? qsTr("start") : qsTr("end"))
                    color: Style.textDim
                    font.pixelSize: Style.small
                }
                Row {
                    spacing: 10
                    Text { width: 130; text: qsTr("Duration"); color: Style.text; font.pixelSize: Style.body; anchors.verticalCenter: parent.verticalCenter }
                    HotNumber {
                        anchors.verticalCenter: parent.verticalCenter
                        value: transitionPanel.frames
                        from: 1; to: 100000; step: 0.25; decimals: 0; suffix: qsTr(" frames")
                        onEdited: (v) => timeline.setClipTransition(controls.transitionPick.clipId, transitionPanel.head, Math.round(v), transitionPanel.type)
                    }
                    Text { anchors.verticalCenter: parent.verticalCenter; text: timeline.timecode(transitionPanel.frames); color: Style.textDim; font.pixelSize: Style.small }
                }
                Row {
                    spacing: 10
                    Text { width: 130; text: qsTr("Transition"); color: Style.text; font.pixelSize: Style.body; anchors.verticalCenter: parent.verticalCenter }
                    PComboBox {
                        width: 180
                        readonly property var types: controls.transitionClip.isVideo === false ? Ui.audioTransitions : Ui.videoTransitions
                        model: types.map(t => Ui.transitionName(t))
                        currentIndex: Math.max(0, types.indexOf(transitionPanel.type))
                        onActivated: (index) => timeline.setClipTransition(controls.transitionPick.clipId, transitionPanel.head, transitionPanel.frames, types[index])
                    }
                }
                // Alignment, for a transition between two clips.
                Row {
                    id: alignmentRow
                    visible: controls.transitionClip.isVideo !== undefined && (transitionPanel.head ? controls.transitionClip.hasPrev : controls.transitionClip.hasNext) === true
                    spacing: 10
                    Text { width: 130; text: qsTr("Alignment"); color: Style.text; font.pixelSize: Style.body; anchors.verticalCenter: parent.verticalCenter }
                    PComboBox {
                        width: 180
                        model: [qsTr("Center at Cut"), qsTr("Start at Cut"), qsTr("End at Cut"), qsTr("Custom Start")]
                        currentIndex: Number(transitionPanel.values.alignment || 0)
                        onActivated: (index) => {
                            if (index === 3)
                                transitionPanel.set("lead", timeline.transitionLead(controls.transitionPick.clipId, transitionPanel.head))
                            transitionPanel.set("alignment", index)
                        }
                    }
                }
                Row {
                    visible: alignmentRow.visible && Number(transitionPanel.values.alignment || 0) === 3
                    spacing: 10
                    Text { width: 130; text: qsTr("Start Before Cut"); color: Style.text; font.pixelSize: Style.body; anchors.verticalCenter: parent.verticalCenter }
                    HotNumber {
                        anchors.verticalCenter: parent.verticalCenter
                        value: Number(transitionPanel.values.lead || 0)
                        from: 0; to: transitionPanel.frames; step: 0.25; decimals: 0; suffix: qsTr(" frames")
                        onEdited: (v) => transitionPanel.set("lead", Math.round(v))
                    }
                }
                // The A and B previews at the Start and End sliders, which
                // set how far along the transition begins and ends.
                Row {
                    visible: controls.transitionClip.isVideo === true
                    spacing: 16
                    Repeater {
                        model: [{ key: "start", label: qsTr("Start"), fallback: 0 }, { key: "end", label: qsTr("End"), fallback: 100 }]
                        delegate: Column {
                            id: previewColumn
                            required property var modelData
                            required property int index
                            readonly property real percent: transitionPanel.values[modelData.key] !== undefined
                                                            ? Number(transitionPanel.values[modelData.key]) : modelData.fallback
                            spacing: 4
                            Rectangle {
                                width: 160
                                height: 90
                                color: "black"
                                border.color: Style.border
                                Image {
                                    objectName: "transitionPreview" + previewColumn.index
                                    anchors.fill: parent
                                    anchors.margins: 1
                                    fillMode: Image.PreserveAspectFit
                                    cache: false
                                    source: transitionPanel.visible ? transitionPanel.preview(previewColumn.index) : ""
                                }
                            }
                            Row {
                                spacing: 6
                                Text { text: previewColumn.modelData.label; color: Style.text; font.pixelSize: Style.small }
                                Text { text: Math.round(previewSlider.value) + "%"; color: Style.accent; font.pixelSize: Style.small }
                            }
                            PSlider {
                                id: previewSlider
                                width: 160
                                from: 0
                                to: 100
                                value: previewColumn.percent
                                onPressedChanged: if (!pressed && Math.round(value) !== previewColumn.percent) transitionPanel.set(previewColumn.modelData.key, Math.round(value))
                            }
                        }
                    }
                }
                PCheckBox {
                    visible: controls.transitionClip.isVideo === true
                    text: qsTr("Show Actual Sources")
                    checked: transitionPanel.actualSources
                    onToggled: transitionPanel.actualSources = checked
                }
                // The transition's own settings: direction, border, reverse,
                // anti-aliasing, center and whatever else it has.
                Repeater {
                    model: transitionPanel.settings
                    delegate: Row {
                        id: settingRow
                        required property var modelData
                        readonly property var current: transitionPanel.valueOf(modelData)
                        spacing: 10
                        height: 22
                        Text { width: 130; text: settingRow.modelData.label; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight; anchors.verticalCenter: parent.verticalCenter }
                        HotNumber {
                            visible: settingRow.modelData.kind === "number"
                            anchors.verticalCenter: parent.verticalCenter
                            value: visible ? Number(settingRow.current) : 0
                            from: settingRow.modelData.min !== undefined ? settingRow.modelData.min : 0
                            to: settingRow.modelData.max !== undefined ? settingRow.modelData.max : 100
                            step: settingRow.modelData.step || 1
                            decimals: settingRow.modelData.decimals || 0
                            suffix: settingRow.modelData.suffix || ""
                            onEdited: (v) => transitionPanel.set(settingRow.modelData.key, v)
                        }
                        PComboBox {
                            visible: settingRow.modelData.kind === "choice"
                            width: 180
                            model: visible ? settingRow.modelData.choices : []
                            currentIndex: visible ? Number(settingRow.current) : 0
                            onActivated: (index) => transitionPanel.set(settingRow.modelData.key, index)
                        }
                        PCheckBox {
                            visible: settingRow.modelData.kind === "bool"
                            anchors.verticalCenter: parent.verticalCenter
                            text: ""
                            checked: settingRow.current === true || settingRow.current === "true"
                            onToggled: transitionPanel.set(settingRow.modelData.key, checked)
                        }
                        ColorSwatch {
                            visible: settingRow.modelData.kind === "color"
                            anchors.verticalCenter: parent.verticalCenter
                            value: visible ? String(settingRow.current) : "#000000"
                            dropperPurpose: visible ? "swatch:transition:" + settingRow.modelData.key : ""
                            onEdited: (v) => transitionPanel.set(settingRow.modelData.key, v)
                        }
                        Row {
                            visible: settingRow.modelData.kind === "file"
                            spacing: 6
                            anchors.verticalCenter: parent.verticalCenter
                            Text {
                                width: 110
                                anchors.verticalCenter: parent.verticalCenter
                                text: settingRow.current ? String(settingRow.current).split("/").pop() : qsTr("(built-in ramp)")
                                color: Style.textDim
                                font.pixelSize: Style.small
                                elide: Text.ElideMiddle
                            }
                            PButton { text: qsTr("Select Image…"); onClicked: win.openFiles("transitionGradient", qsTr("Select Gradient Image"), false, qsTr("Images"), ["*.png", "*.jpg", "*.jpeg", "*.bmp", "*.tif", "*.tiff"]) }
                            PButton { visible: !!settingRow.current; text: qsTr("Clear"); onClicked: transitionPanel.set(settingRow.modelData.key, undefined) }
                        }
                    }
                }
                Text {
                    visible: !alignmentRow.visible
                    width: parent.width
                    text: qsTr("At a free end the transition runs inside the clip, from or to whatever is below (or silence).")
                    color: Style.textFaint
                    font.pixelSize: Style.small
                    wrapMode: Text.Wrap
                }
                Row {
                    spacing: 8
                    PButton {
                        visible: transitionPanel.settings.length > 0
                        text: qsTr("Reset Settings")
                        onClicked: { for (const entry of transitionPanel.settings) if (transitionPanel.values[entry.key] !== undefined) transitionPanel.set(entry.key, undefined) }
                    }
                    PButton { text: qsTr("Clear Transition"); onClicked: { timeline.setClipTransition(controls.transitionPick.clipId, transitionPanel.head, 0, ""); Ui.selectedTransition = null } }
                }
            }
        }
    }

    Text {
        visible: !controls.videoId && !controls.audioId
        anchors.centerIn: parent
        text: qsTr("(no clips selected)")
        color: Style.textDim
        font.pixelSize: Style.body
    }

    ColumnLayout {
        visible: controls.videoId || controls.audioId
        anchors.fill: parent
        spacing: 0

        // Header: clip name on the left, the clip's span and playhead on the lane.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            color: Style.panelAlt
            // Premiere's two chips: the master clip (opens it in the Source
            // Monitor) and the clip in the sequence, whose effects show here.
            Row {
                x: 6
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                component Chip: Rectangle {
                    id: chip
                    property string icon
                    property string label
                    property bool current: false
                    signal clicked()
                    signal doubleClicked()
                    TextMetrics { id: chipMetrics; font.family: Style.font; font.pixelSize: Style.body; text: chip.label }
                    width: Math.min(chipMetrics.advanceWidth + 15 + 6 + 20, (controls.leftWidth - 24) / 2)
                    height: 26
                    radius: 6
                    color: current ? (chipMouse.containsMouse ? Style.strong : Style.gray(0.84)) : chipMouse.containsMouse ? Style.hover : Style.gray(0.115)
                    border.width: current ? 0 : 1
                    border.color: Style.gray(0.38)
                    readonly property color ink: current ? (Style.light ? "white" : "#1b1b1b") : Style.text
                    Row {
                        id: chipRow
                        x: 9
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 6
                        Icon { id: chipIcon; anchors.verticalCenter: parent.verticalCenter; name: chip.icon; size: 15; color: chip.ink }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            width: chip.width - 18 - chipIcon.width - 6
                            text: chip.label
                            color: chip.ink
                            font.family: Style.font
                            font.pixelSize: Style.body
                            elide: Text.ElideRight
                        }
                    }
                    MouseArea { id: chipMouse; anchors.fill: parent; hoverEnabled: true; onClicked: chip.clicked(); onDoubleClicked: chip.doubleClicked() }
                }
                Chip {
                    objectName: "ecSourceChip"
                    icon: "film"
                    current: controls.masterMode
                    label: qsTr("Master · %1").arg(controls.anyClip.name || "")
                    onClicked: if (controls.masterPath) controls.masterMode = true
                    onDoubleClicked: Ui.run("clip.openInSource")
                    PTip { visible: parent.hovered; text: qsTr("The master clip's effects, on every clip of this media (double-click opens it in the Source Monitor)") }
                    readonly property bool hovered: chipHover.hovered
                    HoverHandler { id: chipHover }
                }
                Chip {
                    objectName: "ecSequenceChip"
                    current: !controls.masterMode
                    onClicked: controls.masterMode = false
                    icon: "insertNest"
                    label: ((timeline.openSequences.find(s => s.id === timeline.activeSequence) || {}).name || qsTr("Sequence")) + " · " + (controls.anyClip.name || "")
                }
            }
            // Premiere's time ruler over the lanes: timecodes and ticks for
            // the part of the clip shown, and the playhead's blue tab.
            Item {
                id: laneHeader
                objectName: "ecRuler"
                x: controls.leftWidth
                width: controls.laneWidth
                height: parent.height
                clip: true
                readonly property real ppf: controls.lanePxPerFrame
                readonly property int nominal: Math.max(1, Math.round(timeline.fps))
                // The tick spacing: the smallest step whose labels stay apart.
                readonly property real major: {
                    const units = [1, 2, 5, 10].filter(u => u < nominal)
                    for (const sec of [1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600])
                        units.push(sec * nominal)
                    for (const u of units)
                        if (u * ppf >= 86)
                            return u
                    return units[units.length - 1]
                }
                readonly property int parts: major === 1 ? 1 : major === 2 ? 2 : (major % 5 === 0 ? 5 : 4)
                readonly property real minor: major / parts
                readonly property real firstTick: Math.floor(controls.viewFirst / major) * major
                readonly property int tickCount: Math.min(400, Math.ceil(width / Math.max(1, minor * ppf)) + parts + 1)
                // Ticks and labels in counts rounded up to 16, the spares
                // hidden: resizing the panel or zooming no longer builds and
                // drops ticks (and a label for every minor tick) each step.
                Repeater {
                    model: Math.ceil(laneHeader.tickCount / 16) * 16
                    Rectangle {
                        required property int index
                        readonly property real frame: laneHeader.firstTick + index * laneHeader.minor
                        readonly property bool isMajor: index % laneHeader.parts === 0
                        visible: index < laneHeader.tickCount
                        x: Math.round(controls.laneX(frame))
                        anchors.bottom: parent.bottom
                        width: 1
                        height: isMajor ? 9 : 4
                        color: Style.gray(0.42)
                    }
                }
                Repeater {
                    model: Math.ceil(laneHeader.tickCount / laneHeader.parts / 8) * 8
                    Text {
                        required property int index
                        readonly property real frame: laneHeader.firstTick + index * laneHeader.major
                        visible: index * laneHeader.parts < laneHeader.tickCount
                        x: Math.round(controls.laneX(frame)) + 3
                        y: laneHeader.height - 13 - 9
                        text: visible ? (controls.audioUnits ? controls.timeText(frame) : timeline.timecode(Math.round(frame))) : ""
                        color: Style.textDim
                        font.family: Style.font
                        font.pixelSize: 10
                        font.features: { "tnum": 1 }
                    }
                }
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
                Item {
                    objectName: "ecPlayhead"
                    visible: program.position >= controls.viewFirst && program.position <= controls.viewFirst + controls.viewFrames
                    x: controls.laneX(program.position)
                    height: parent.height
                    z: 3
                    Rectangle { x: -6; y: 2; width: 12; height: 8; radius: 2; color: Style.accent }
                    Rectangle { x: -3.5; y: 6.5; width: 7; height: 7; rotation: 45; color: Style.accent }
                    Rectangle { x: 0; y: 9; width: 1; height: parent.height - 9; color: Style.accent }
                }
                // Sequence markers over the clip, as in Premiere's Effect
                // Controls time ruler.
                Repeater {
                    model: controls.laneMarkers
                    Item {
                        required property var modelData
                        objectName: "ecMarker"
                        x: controls.laneX(modelData.frame) - 4
                        y: 1
                        width: Math.max(8, modelData.duration * controls.lanePxPerFrame + 8)
                        height: 8
                        z: 2
                        Rectangle { width: Math.max(0, parent.width - 8); x: 4; y: 2; height: 4; visible: modelData.duration > 0; color: Qt.alpha(Style.markerColor(modelData.color), 0.6) }
                        Rectangle { width: 7; height: 7; rotation: 45; color: Style.markerColor(modelData.color); border.color: "#111" }
                        PTip { visible: markerHover.containsMouse && text !== ""; text: modelData.name || modelData.comment || "" }
                        MouseArea { id: markerHover; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.NoButton }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    preventStealing: true
                    onPressed: (event) => program.seek(controls.frameAtLane(event.x))
                    onPositionChanged: (event) => program.seek(controls.frameAtLane(event.x))
                }
            }
        }

        Flickable {
            id: propertyFlick
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            // Drags draw marquees; the wheel and trackpad scroll.
            interactive: false
            MarqueeArea {
                x: controls.leftWidth
                width: controls.laneWidth
                height: Math.max(column.implicitHeight, propertyFlick.height)
                z: -1
            }
            // The playhead through every lane, unbroken between effects.
            Rectangle {
                objectName: "ecLanePlayhead"
                visible: controls.lanesShown && program.position >= controls.viewFirst && program.position <= controls.viewFirst + controls.viewFrames
                x: Math.round(controls.leftWidth + controls.laneX(program.position))
                y: propertyFlick.contentY
                width: 1
                height: propertyFlick.height
                color: Style.accent
                z: 5
            }
            contentHeight: column.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}

            Column {
                id: column
                width: parent.width

                // Master clip effects: plain values, no keyframes.
                Column {
                    objectName: "masterEffects"
                    visible: controls.masterMode
                    width: parent.width
                    spacing: 2
                    Text {
                        x: 8
                        width: parent.width - 16
                        visible: controls.masterList.length === 0
                        topPadding: 8
                        wrapMode: Text.Wrap
                        text: qsTr("No master clip effects. Effects added here apply to every clip of %1, in every sequence, ahead of each clip's own.").arg(controls.anyClip.name || "")
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                    Repeater {
                        model: controls.masterList
                        Column {
                            id: masterBlock
                            required property var modelData
                            width: column.width
                            Rectangle {
                                width: parent.width
                                height: 26
                                color: Style.panelAlt
                                Row {
                                    x: 6
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 8
                                    PCheckBox {
                                        objectName: "masterEnabled_" + masterBlock.modelData.index
                                        anchors.verticalCenter: parent.verticalCenter
                                        checked: masterBlock.modelData.enabled
                                        onToggled: timeline.setMasterEffectEnabled(controls.masterPath, masterBlock.modelData.index, checked)
                                    }
                                    Text { anchors.verticalCenter: parent.verticalCenter; text: masterBlock.modelData.name; color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
                                }
                                IconButton {
                                    objectName: "masterRemove_" + masterBlock.modelData.index
                                    anchors.right: parent.right
                                    anchors.rightMargin: 6
                                    anchors.verticalCenter: parent.verticalCenter
                                    icon: "trash"
                                    iconSize: 12
                                    tip: qsTr("Remove from the master clip")
                                    onClicked: timeline.removeMasterEffect(controls.masterPath, masterBlock.modelData.index)
                                }
                            }
                            Repeater {
                                model: masterBlock.modelData.params
                                RowLayout {
                                    id: masterParam
                                    required property var modelData
                                    width: column.width
                                    height: 24
                                    spacing: 8
                                    readonly property bool isChoice: (modelData.choices || []).length > 0
                                    readonly property bool isSwitch: !isChoice && modelData.min === 0 && modelData.max === 1 && modelData.step === 1
                                    Item { Layout.preferredWidth: 38; height: 1 }
                                    Text { Layout.preferredWidth: 130; text: masterParam.modelData.label; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight }
                                    HotNumber {
                                        objectName: "masterParam_" + masterBlock.modelData.index + "_" + masterParam.modelData.key
                                        visible: !masterParam.isChoice && !masterParam.isSwitch
                                        value: masterParam.modelData.value
                                        from: masterParam.modelData.min; to: masterParam.modelData.max
                                        step: masterParam.modelData.step; decimals: masterParam.modelData.decimals
                                        suffix: masterParam.modelData.suffix
                                        onEdited: (v) => timeline.setMasterParam(controls.masterPath, masterBlock.modelData.index, masterParam.modelData.key, v)
                                    }
                                    PComboBox {
                                        visible: masterParam.isChoice
                                        Layout.preferredWidth: 160
                                        model: masterParam.modelData.choices || []
                                        currentIndex: Math.round(masterParam.modelData.value)
                                        onActivated: (i) => timeline.setMasterParam(controls.masterPath, masterBlock.modelData.index, masterParam.modelData.key, i)
                                    }
                                    PCheckBox {
                                        visible: masterParam.isSwitch
                                        checked: masterParam.modelData.value >= 0.5
                                        onToggled: timeline.setMasterParam(controls.masterPath, masterBlock.modelData.index, masterParam.modelData.key, checked ? 1 : 0)
                                    }
                                    Item { Layout.fillWidth: true }
                                }
                            }
                        }
                    }
                    // Add Effect: the video or audio ones, by name.
                    RowLayout {
                        width: column.width
                        height: 34
                        spacing: 8
                        Item { Layout.preferredWidth: 2; height: 1 }
                        PComboBox {
                            id: masterAdd
                            objectName: "masterAdd"
                            Layout.preferredWidth: 240
                            boxed: true
                            readonly property var choices: controls.masterMode
                                ? timeline.effectCatalog().filter(e => !e.transition && e.video === (controls.anyClip.isVideo === true)).sort((a, b) => a.name.localeCompare(b.name))
                                : []
                            model: [qsTr("Add Effect…")].concat(choices.map(e => e.name))
                            onActivated: (i) => {
                                if (i > 0)
                                    timeline.addMasterEffect(controls.masterPath, choices[i - 1].type)
                                currentIndex = 0
                            }
                        }
                    }
                    // Or drop one from the Effects panel.
                    DropArea {
                        width: column.width
                        height: 60
                        keys: ["a1edit/effect"]
                        onDropped: (drop) => {
                            const effect = Ui.dragMedia
                            if (effect && !effect.transition && !effect.look && !effect.preset)
                                timeline.addMasterEffect(controls.masterPath, effect.type)
                            drop.accept()
                        }
                        Text { anchors.centerIn: parent; text: qsTr("Drop an effect here"); color: Style.textFaint; font.pixelSize: Style.small }
                    }
                }

                SectionHeader { visible: controls.videoId !== 0 && !controls.masterMode; text: qsTr("Video"); clipData: controls.videoId ? controls.videoClip : null }
                Repeater {
                    model: controls.videoId && !controls.masterMode ? (controls.videoClip.effects || []).length : 0
                    EffectBlock { required property int index; clipId: controls.videoId; fx: controls.videoClip.effects[index] }
                }
                SectionHeader { visible: controls.audioId !== 0 && !controls.masterMode; text: qsTr("Audio"); audio: true; clipData: controls.videoId ? null : controls.audioClip }
                Repeater {
                    model: controls.audioId && !controls.masterMode ? (controls.audioClip.effects || []).length : 0
                    EffectBlock { required property int index; clipId: controls.audioId; fx: controls.audioClip.effects[index] }
                }
                Item { width: 1; height: 24 }
            }
        }

        // Premiere's zoom bar under the lanes: drag its round ends to zoom
        // in on part of the clip, the bar between them to pan, double-click
        // to see the whole clip again.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 18
            visible: controls.lanesShown
            Rectangle { anchors.fill: parent; color: Style.panel }
            Item {
                id: ecZoomBar
                objectName: "ecZoomBar"
                x: controls.leftWidth + 2
                width: controls.laneWidth - 4
                anchors.verticalCenter: parent.verticalCenter
                height: 14
                readonly property real knob: 13
                readonly property real room: Math.max(1, width - knob)
                // At least a second, or the whole clip when shorter.
                readonly property real least: Math.min(1, timeline.fps / controls.clipLength)
                Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 8; radius: 4; color: Style.gray(0.17) }
                Rectangle {
                    id: ecThumb
                    x: controls.viewStart * ecZoomBar.room
                    width: controls.viewSpan * ecZoomBar.room + ecZoomBar.knob
                    anchors.verticalCenter: parent.verticalCenter
                    height: 12
                    radius: 6
                    color: ecThumbMouse.containsMouse || ecThumbMouse.pressed ? Style.gray(0.50) : Style.gray(0.42)
                    MouseArea {
                        id: ecThumbMouse
                        anchors { fill: parent; leftMargin: ecZoomBar.knob; rightMargin: ecZoomBar.knob }
                        hoverEnabled: true
                        preventStealing: true
                        property real pressX
                        property real startFrom
                        onPressed: (event) => { pressX = mapToItem(ecZoomBar, event.x, 0).x; startFrom = controls.viewStart }
                        onPositionChanged: (event) => {
                            if (!pressed)
                                return
                            const span = controls.viewSpan
                            const start = Math.max(0, Math.min(1 - span, startFrom + (mapToItem(ecZoomBar, event.x, 0).x - pressX) / ecZoomBar.room))
                            controls.viewStart = start
                            controls.viewEnd = start + span
                        }
                        onDoubleClicked: controls.resetView()
                    }
                }
                Repeater {
                    model: 2
                    Rectangle {
                        id: ecKnob
                        required property int index
                        objectName: index === 0 ? "ecZoomStart" : "ecZoomEnd"
                        readonly property bool first: index === 0
                        x: first ? ecThumb.x : ecThumb.x + ecThumb.width - ecZoomBar.knob
                        anchors.verticalCenter: parent.verticalCenter
                        width: ecZoomBar.knob
                        height: ecZoomBar.knob
                        radius: width / 2
                        color: Style.gray(0.13)
                        border.width: 2
                        border.color: ecKnobMouse.containsMouse || ecKnobMouse.pressed ? Style.strong : Style.text
                        MouseArea {
                            id: ecKnobMouse
                            anchors { fill: parent; margins: -3 }
                            hoverEnabled: true
                            preventStealing: true
                            cursorShape: Qt.SizeHorCursor
                            onPositionChanged: (event) => {
                                if (!pressed)
                                    return
                                const f = Math.max(0, Math.min(1, (mapToItem(ecZoomBar, event.x, 0).x - ecZoomBar.knob / 2) / ecZoomBar.room))
                                if (ecKnob.first)
                                    controls.viewStart = Math.min(f, controls.viewEnd - ecZoomBar.least)
                                else
                                    controls.viewEnd = Math.max(f, controls.viewStart + ecZoomBar.least)
                            }
                            onDoubleClicked: controls.resetView()
                        }
                    }
                }
            }
        }

        // Footer: the current time on the left; Filter Properties, Pin to
        // Clip, the timeline view, audio playback and Snap on the right.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            color: Style.panelAlt
            Rectangle { width: parent.width; height: 1; color: Style.border }
            Text {
                objectName: "ecTime"
                x: 10
                anchors.verticalCenter: parent.verticalCenter
                text: controls.timeText(program.position)
                color: Style.accent
                font.family: Style.font
                font.pixelSize: Style.body + 1
                font.features: { "tnum": 1 }
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4
                IconButton {
                    objectName: "ecFilter"
                    icon: "funnel"
                    iconSize: 13
                    checked: controls.onlyKeyframed
                    tip: qsTr("Filter Properties: show only keyframed properties")
                    onClicked: controls.onlyKeyframed = !controls.onlyKeyframed
                }
                IconButton {
                    icon: "lock"
                    iconSize: 12
                    checked: controls.pinned
                    tip: qsTr("Pin to Clip")
                    onClicked: controls.pinned = !controls.pinned
                }
                IconButton {
                    icon: "list"
                    iconSize: 12
                    checked: controls.timelineView
                    tip: qsTr("Show/Hide Timeline View")
                    onClicked: controls.timelineView = !controls.timelineView
                }
                // Play only this clip's audio, and loop it (Ctrl+L here).
                IconButton {
                    objectName: "ecPlayAudio"
                    visible: prefs.ecAudioPlayback !== false
                    icon: "speaker"
                    iconSize: 12
                    enabled: controls.audioId > 0
                    checked: program.playing && program.auditioning() === controls.audioId && controls.audioId > 0
                    tip: qsTr("Play Only the Audio for This Clip")
                    onClicked: controls.playAudio()
                }
                IconButton {
                    visible: prefs.ecAudioPlayback !== false
                    icon: "loop"
                    iconSize: 12
                    checked: prefs.ecLoopAudio === true
                    tip: qsTr("Toggle Looping Audio Playback")
                    onClicked: prefs.set("ecLoopAudio", !prefs.ecLoopAudio)
                }
                IconButton {
                    icon: "magnet"
                    iconSize: 12
                    checked: controls.snapKeys
                    tip: qsTr("Snap keyframes to the playhead")
                    onClicked: controls.snapKeys = !controls.snapKeys
                }
            }
        }
    }

    Rectangle {
        visible: controls.keyMarquee.width > 0 || controls.keyMarquee.height > 0
        x: controls.keyMarquee.x
        y: controls.keyMarquee.y
        width: controls.keyMarquee.width
        height: controls.keyMarquee.height
        color: Qt.alpha(Style.accent, 0.12)
        border.color: Style.accent
        z: 20
    }
    Rectangle {
        visible: controls.keyHint !== ""
        x: controls.keyHintAt.x
        y: controls.keyHintAt.y
        width: keyHintText.implicitWidth + 14
        height: keyHintText.implicitHeight + 8
        radius: Math.min(4, theme.radius)
        color: "#e6111111"
        border.color: "#444"
        z: 21
        Text {
            id: keyHintText
            anchors.centerIn: parent
            text: controls.keyHint
            color: "white"
            font.pixelSize: Style.small
            font.features: { "tnum": 1 }
        }
    }

    // The keyframe marquee: on an empty lane, a header row or the space
    // below, a click drops the keyframe selection and a drag picks every
    // keyframe it covers, across rows; Shift or Ctrl adds to the selection.
    component MarqueeArea: MouseArea {
        preventStealing: true
        property point start
        property bool additive
        onPressed: (event) => {
            Ui.activePanel = "effectControls"
            additive = (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0
            if (!additive)
                Ui.selectedKeys = []
            start = mapToItem(controls, event.x, event.y)
            controls.keyMarquee = Qt.rect(start.x, start.y, 0, 0)
        }
        onPositionChanged: (event) => {
            const p = mapToItem(controls, event.x, event.y)
            controls.keyMarquee = Qt.rect(Math.min(start.x, p.x), Math.min(start.y, p.y), Math.abs(p.x - start.x), Math.abs(p.y - start.y))
        }
        onReleased: {
            // A copy: a rect read from a property is a live reference in
            // Qt 6, and would read back as the cleared marquee below.
            const m = controls.keyMarquee
            const area = Qt.rect(m.x, m.y, m.width, m.height)
            controls.keyMarquee = Qt.rect(0, 0, 0, 0)
            if (area.width < 3 && area.height < 3)
                return
            controls.marqueePicks = []
            controls.keyMarqueeCommitted(area)
            const picks = controls.marqueePicks
            controls.marqueePicks = []
            const seen = additive ? Ui.selectedKeys : []
            Ui.selectedKeys = seen.concat(picks.filter(e => !seen.some(k => k.clipId === e.clipId && k.index === e.index
                                                                       && k.key === e.key && Math.abs(k.frame - e.frame) < 0.5)))
        }
        onCanceled: controls.keyMarquee = Qt.rect(0, 0, 0, 0)
    }

    // The keyframe navigator's buttons: a bare glyph, as in Premiere.
    component NavButton: Item {
        id: nav
        property string icon
        property color ink: Style.text
        property real iconSize: 14
        property string tip
        signal clicked()
        width: 19
        height: 22
        Icon { anchors.centerIn: parent; name: nav.icon; size: nav.iconSize; color: navMouse.containsMouse && nav.enabled ? Style.strong : nav.ink }
        MouseArea { id: navMouse; anchors.fill: parent; hoverEnabled: true; enabled: nav.enabled; onClicked: nav.clicked() }
        PTip { visible: navMouse.containsMouse && nav.tip !== ""; text: nav.tip }
    }

    component SectionHeader: Rectangle {
        id: section
        property alias text: label.text
        // The clip whose span the lane shows here, as Premiere's clip bar
        // under the time ruler; null for none.
        property var clipData: null
        property bool audio: false
        width: parent ? parent.width : 0
        height: 25
        color: Style.panelAlt
        Text { id: label; x: 10; anchors.verticalCenter: parent.verticalCenter; color: Style.strong; font.family: Style.font; font.pixelSize: Style.body + 1 }
        Icon { x: controls.leftWidth - 26; anchors.verticalCenter: parent.verticalCenter; name: "cornerUp"; size: 12; color: Style.text }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
        Item {
            x: controls.leftWidth
            width: controls.laneWidth
            height: parent.height
            clip: true
            visible: controls.lanesShown
            Rectangle {
                objectName: "ecClipBar"
                visible: !!section.clipData && section.clipData.length > 0
                readonly property real from: controls.laneX(section.clipData ? section.clipData.start : 0)
                readonly property real to: controls.laneX(section.clipData ? section.clipData.start + section.clipData.length : 0)
                x: Math.max(0, from)
                width: Math.max(2, Math.min(parent.width, to) - x)
                y: 2
                height: parent.height - 5
                color: section.audio ? "#1d6a45" : "#1c5b7a"
                Text {
                    x: 5
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 10
                    text: section.clipData ? (section.clipData.name || "") : ""
                    color: "white"
                    font.family: Style.font
                    font.pixelSize: Style.small + 1
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
            }
            Rectangle {
                visible: program.position >= controls.viewFirst && program.position <= controls.viewFirst + controls.viewFrames
                x: controls.laneX(program.position)
                width: 1
                height: parent.height
                color: Style.accent
                z: 2
            }
        }
    }

    component BlockHeader: Rectangle {
        id: blockHeader
        property string title
        property int indent: 0
        property bool fxEnabled: true
        property bool canToggle: true
        property bool removable: false
        property string blockKey
        property int clipId: controls.videoId
        property bool picked: false
        // The effect's keyframes, for the summary on the heading's lane.
        property var effectData: null
        readonly property bool collapsedNow: controls.collapsed[clipId + ":" + blockKey] === true
        // One entry per time any property has a key: {frame, entries}.
        readonly property var summaryKeys: {
            const fx = effectData
            if (!fx || !fx.params)
                return []
            const byFrame = {}
            for (const p of fx.params)
                for (const k of p.keys || []) {
                    const at = Math.round(k.frame * 1000) / 1000
                    if (!byFrame[at])
                        byFrame[at] = { frame: k.frame, entries: [] }
                    byFrame[at].entries.push({ clipId: clipId, index: fx.index, type: fx.type, key: p.key, frame: k.frame, value: k.value, interpolation: k.interpolation })
                }
            return Object.values(byFrame).sort((a, b) => a.frame - b.frame)
        }
        signal toggled()
        signal reset()
        signal removed()
        signal pickedRequested()
        width: parent ? parent.width : 0
        height: 28
        color: picked ? Qt.alpha(Style.accent, 0.25) : Style.panel
        // A click on the heading picks the effect for Remove Selected
        // Effect (Backspace) and Effect Enabled; dragging it onto a clip in
        // the timeline puts a copy of the effect, with its keys, there.
        MouseArea {
            id: headerMouse
            objectName: "ecEffectDrag"
            anchors.fill: parent
            // The panel scrolls (it's a Flickable): an up or down drag on a
            // heading is the effect's, to reorder it, not a scroll.
            preventStealing: true
            drag.target: blockHeader.effectData && blockHeader.effectData.type !== "text" ? Ui.dragProxy : null
            drag.threshold: 6
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onPressed: (event) => {
                Ui.activePanel = "effectControls"
                Ui.selectedKeys = []
                blockHeader.pickedRequested()
                // Right-click: Premiere's effect menu (one, shared).
                if (event.button === Qt.RightButton) {
                    controls.openEffectMenu(blockHeader)
                    return
                }
                Ui.placeDragProxy(this, event.x, event.y)
            }
            onPositionChanged: (event) => { if (pressed) Ui.followPointer(this, event.x, event.y) }
            drag.onActiveChanged: {
                if (drag.active) {
                    const fx = blockHeader.effectData
                    Ui.beginMediaDrag({ name: blockHeader.title, type: fx.type, video: blockHeader.clipId === controls.videoId,
                                        fromClip: blockHeader.clipId, fromIndex: fx.index }, ["a1edit/effect"])
                    Ui.followPointer(headerMouse, headerMouse.mouseX, headerMouse.mouseY)
                } else {
                    Ui.endMediaDrag()
                }
            }
        }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
        // Another of this clip's effects dropped on the heading moves there,
        // as dragging effects up and down does in Premiere.
        DropArea {
            id: reorderDrop
            objectName: "ecReorderDrop"
            anchors.fill: parent
            keys: ["a1edit/effect"]
            readonly property var dragged: Ui.dragMedia
            enabled: !!blockHeader.effectData && blockHeader.removable && !!dragged && dragged.fromClip === blockHeader.clipId
                     && dragged.fromIndex !== blockHeader.effectData.index
            onDropped: (drop) => {
                timeline.moveEffect(blockHeader.clipId, dragged.fromIndex, blockHeader.effectData.index)
                drop.accept()
            }
        }
        Rectangle {
            visible: reorderDrop.containsDrag
            width: parent.width
            height: 2
            y: reorderDrop.dragged && reorderDrop.dragged.fromIndex < (blockHeader.effectData ? blockHeader.effectData.index : 0) ? parent.height - 2 : 0
            color: Style.accent
        }
        Row {
            anchors.verticalCenter: parent.verticalCenter
            x: 2 + blockHeader.indent
            spacing: 0
            IconButton {
                width: 24
                icon: controls.collapsed[blockHeader.clipId + ":" + blockHeader.blockKey] ? "chevronRight" : "chevronDown"
                iconSize: 14
                onClicked: {
                    const next = Object.assign({}, controls.collapsed)
                    const key = blockHeader.clipId + ":" + blockHeader.blockKey
                    next[key] = !next[key]
                    controls.collapsed = next
                }
            }
            IconButton {
                width: 28
                icon: "fx"
                iconSize: 17
                enabled: blockHeader.canToggle
                tint: blockHeader.fxEnabled ? Style.text : Style.textFaint
                tip: qsTr("Toggle the effect on or off")
                onClicked: blockHeader.toggled()
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                leftPadding: 4
                text: blockHeader.title
                color: blockHeader.fxEnabled ? Style.strong : Style.textFaint
                font.family: Style.font
                font.pixelSize: Style.body + 1
            }
        }
        // Summary keyframes: every time the effect has a key, on its
        // heading's lane, so a collapsed effect still shows its timing.
        // Click picks all the keys there, drag moves them together,
        // double-click goes there.
        Rectangle {
            visible: controls.lanesShown && program.position >= controls.viewFirst && program.position <= controls.viewFirst + controls.viewFrames
            x: controls.leftWidth + controls.laneX(program.position)
            width: 1
            height: parent.height
            color: Style.accent
        }
        // A Behavior's block (BehaviorBlock.qml): drag to move or trim it.
        Loader {
            x: controls.leftWidth
            z: 2
            width: controls.laneWidth
            height: parent.height
            clip: true
            active: controls.lanesShown && !!blockHeader.effectData && String(blockHeader.effectData.type).startsWith("behavior")
            sourceComponent: BehaviorBlock {
                view: controls
                clipId: blockHeader.clipId
                effectIndex: blockHeader.effectData ? blockHeader.effectData.index : -1
            }
        }
        Item {
            id: summaryLane
            objectName: "summaryLane"
            x: controls.leftWidth
            width: controls.laneWidth
            height: parent.height
            clip: true
            visible: blockHeader.summaryKeys.length > 0
            Repeater {
                model: blockHeader.summaryKeys
                Item {
                    id: summaryKey
                    objectName: "summaryKey"
                    required property var modelData
                    readonly property bool picked: { Ui.selectedKeys; return modelData.entries.every(e => Ui.isKeySelected(e.clipId, e.index, e.key, e.frame)) }
                    readonly property real shownFrame: modelData.frame + (picked && controls.keyDragging ? controls.keyDrag : 0)
                    x: controls.laneX(shownFrame) - width / 2
                    width: 12
                    height: parent.height
                    // Premiere's summary mark: a small dot.
                    Rectangle {
                        anchors.centerIn: parent
                        width: summaryMouse.containsMouse || summaryMouse.pressed ? 9 : 8
                        height: width
                        radius: width / 2
                        color: summaryKey.picked ? Style.accent : summaryMouse.containsMouse ? Style.strong : Style.gray(0.62)
                        border.width: 1
                        border.color: Style.light ? "#5a5a5a" : "#111111"
                    }
                    MouseArea {
                        id: summaryMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        preventStealing: true
                        cursorShape: pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
                        property real pressFrame
                        onPressed: (event) => {
                            Ui.activePanel = "effectControls"
                            pressFrame = controls.frameAtLane(mapToItem(summaryLane, event.x, 0).x)
                            Ui.selectedKeys = (event.modifiers & Qt.ShiftModifier) ? Ui.selectedKeys.concat(summaryKey.modelData.entries) : summaryKey.modelData.entries
                        }
                        onPositionChanged: (event) => {
                            if (!pressed)
                                return
                            const at = controls.frameAtLane(mapToItem(summaryLane, event.x, 0).x)
                            if (!controls.keyDragging && Math.abs(at - pressFrame) < 1)
                                return
                            const landed = controls.snapKeyFrame(summaryKey.modelData.frame + at - pressFrame)
                            controls.keyDrag = landed - summaryKey.modelData.frame
                            controls.keyDragging = true
                        }
                        onReleased: controls.finishKeyDrag()
                        onCanceled: { controls.keyDrag = 0; controls.keyDragging = false; controls.keyHint = "" }
                        onDoubleClicked: program.seek(Math.round(summaryKey.modelData.frame))
                    }
                }
            }
        }
        Row {
            x: controls.leftWidth - width - 4
            anchors.verticalCenter: parent.verticalCenter
            IconButton { visible: blockHeader.canToggle; icon: "star"; iconSize: 14; tip: qsTr("Save Preset…"); onClicked: Ui.run("internal.savePreset:" + blockHeader.clipId + ":" + blockHeader.blockKey) }
            IconButton { visible: blockHeader.removable; icon: "trash"; iconSize: 15; tip: qsTr("Remove Effect"); onClicked: blockHeader.removed() }
            IconButton { visible: blockHeader.canToggle; icon: "resetArrow"; iconSize: 17; tip: qsTr("Reset Effect"); onClicked: blockHeader.reset() }
        }
    }

    component EffectBlock: Column {
        id: block
        property int clipId
        property var fx: ({ params: [], strings: [], index: 0, type: "" })
        // An audio effect lists Bypass, Custom Setup and Channel Map, then
        // its own parameters under Individual Parameters, as Premiere does.
        readonly property bool audioFx: clipId === controls.audioId && fx.intrinsic === false && fx.video !== true
        readonly property var bypassParam: audioFx && fx.params ? (fx.params.find(p => p.key === "bypass") || null) : null
        readonly property var rows: {
            // Only a Color panel Adjustment or mask reads the clip's other
            // effects: any other block doesn't depend on clipData, so an
            // edit to one effect doesn't rebuild every block's rows.
            const others = fx && (fx.type === "colorMode" || fx.type === "colorMask") ? clipData.effects : null
            let all = fx && fx.params ? controls.rowsFor(fx, others) : []
            // A twirled-shut mask keeps only its heading.
            const shut = (k) => controls.collapsed[controls.maskGroupKey(clipId, fx.index, k)] === true
            if (all.some(r => r.kind === "maskHeader" && shut(r.slot)))
                all = all.filter(r => r.kind === "maskHeader" || r.kind === "maskTools" || !r.slot || !shut(r.slot))
            if (bypassParam)
                all = all.filter(r => r.param !== bypassParam)
            if (!controls.onlyKeyframed)
                return controls.reuseRows(clipId + ":" + fx.index, all)
            return controls.reuseRows(clipId + ":" + fx.index + ":keyed", all.filter(r => (r.kind === "param" || r.kind === "pair" || r.kind === "check")
                                   && (r.kind === "pair" ? r.params : [r.param]).some(p => p && p.animated)))
        }
        readonly property string individualKey: clipId + ":" + fx.index + ":individual"
        // Filter Properties (keyframed only) opens the group, so its keys show.
        readonly property bool individualOpen: !audioFx || controls.onlyKeyframed || controls.expanded[individualKey] === true
        readonly property bool open: !controls.collapsed[clipId + ":" + fx.index]
        readonly property var clipData: clipId === controls.videoId ? controls.videoClip : controls.audioClip
        // The Color panel's Adjustments sit under a Color Mode Effect >
        // Clip heading, each mask under its Adjustment.
        readonly property bool adjustment: fx.type === "colorMode" && !!fx.instance
        readonly property bool firstAdjustment: adjustment && (clipData.effects || []).findIndex(e => e.type === "colorMode" && !!e.instance) === fx.index
        width: parent ? parent.width : 0
        visible: (!controls.onlyKeyframed || rows.length > 0 || (bypassParam !== null && bypassParam.animated)) && !(fx.type === "colorMask" && controls.collapsed[clipId + ":" + fx.adjustment])

        Repeater {
            model: block.firstAdjustment ? [qsTr("Color Mode Effect"), qsTr("Clip")] : []
            Rectangle {
                id: groupHeading
                required property string modelData
                required property int index
                width: block.width
                height: 24
                color: Style.panel
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
                Row {
                    x: 8 + groupHeading.index * 14
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 6
                    Icon { anchors.verticalCenter: parent.verticalCenter; name: groupHeading.index === 0 ? "fx" : "chevronDown"; size: 13; color: Style.textDim }
                    Text { anchors.verticalCenter: parent.verticalCenter; text: groupHeading.modelData; color: Style.strong; font.pixelSize: Style.body + 1 }
                }
            }
        }

        BlockHeader {
            title: block.fx.name || ""
            indent: block.fx.type === "colorMask" ? 40 : block.adjustment ? 26 : 0
            picked: controls.selectedEffect !== null && controls.selectedEffect.clipId === block.clipId && controls.selectedEffect.index === block.fx.index
            onPickedRequested: {
                controls.selectedEffect = { clipId: block.clipId, index: block.fx.index }
                // A Color panel mask shows in the Program Monitor.
                if (block.fx.type === "colorMask")
                    Ui.pickMask(block.clipId, block.fx.index)
            }
            fxEnabled: block.fx.enabled === true
            removable: !block.fx.intrinsic
            blockKey: String(block.fx.index)
            clipId: block.clipId
            effectData: block.fx
            onToggled: timeline.setEffectEnabled(block.clipId, block.fx.index, !block.fx.enabled)
            onReset: timeline.resetEffect(block.clipId, block.fx.index)
            // An Adjustment's masks go with it.
            onRemoved: block.fx.type === "colorMode" ? timeline.removeColorAdjustment(block.clipId, block.fx.index) : timeline.removeEffect(block.clipId, block.fx.index)
        }
        Column {
            visible: block.open
            width: parent.width
            topPadding: 2
            bottomPadding: 4

            // Audio effects as Premiere lists them: Bypass (a switch I can
            // keyframe), Custom Setup (the Clip Fx Editor), Channel Map, and
            // the effect's own controls folded under Individual Parameters.
            PropertyRow {
                objectName: "ecBypass"
                visible: block.bypassParam !== null && (!controls.onlyKeyframed || block.bypassParam.animated)
                height: visible ? 26 : 0
                row: block.bypassParam ? { kind: "check", param: block.bypassParam, label: qsTr("Bypass") } : ({})
                clipId: block.clipId
                effectIndex: block.fx.index
                effectType: block.fx.type
                locked: block.clipData.locked === true
            }
            Item {
                visible: block.audioFx && !controls.onlyKeyframed
                width: controls.leftWidth
                height: visible ? 26 : 0
                Text { x: 52; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Custom Setup"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body + 1 }
                PButton {
                    objectName: "customSetup"
                    x: 164
                    anchors.verticalCenter: parent.verticalCenter
                    implicitHeight: 20
                    compact: true
                    text: qsTr("Edit…")
                    onClicked: Ui.openClipFx(block.clipId, block.fx.index)
                }
            }
            Item {
                visible: block.audioFx && !controls.onlyKeyframed
                width: controls.leftWidth
                height: visible ? 26 : 0
                Text { x: 52; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Channel Map"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body + 1 }
                PButton {
                    objectName: "channelMapButton"
                    x: 164
                    anchors.verticalCenter: parent.verticalCenter
                    implicitHeight: 20
                    compact: true
                    text: qsTr("Re-map…")
                    enabled: block.clipData.locked !== true
                    onClicked: channelMapDialog.openFor(block.clipId, block.fx)
                }
            }
            Item {
                objectName: "individualParams"
                visible: block.audioFx && !controls.onlyKeyframed
                width: controls.leftWidth
                height: visible ? 26 : 0
                readonly property bool open: block.individualOpen
                function toggle() { controls.toggleExpanded(block.individualKey) }
                IconButton {
                    x: 26
                    anchors.verticalCenter: parent.verticalCenter
                    width: 20
                    icon: block.individualOpen ? "chevronDown" : "chevronRight"
                    iconSize: 13
                    tint: Style.text
                    tip: block.individualOpen ? qsTr("Hide the parameters") : qsTr("Show the parameters")
                    onClicked: parent.toggle()
                }
                Text {
                    x: 52
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Individual Parameters")
                    color: Style.text
                    font.family: Style.font
                    font.pixelSize: Style.body + 1
                }
                MouseArea { x: 52; width: 160; height: parent.height; onClicked: parent.toggle() }
            }

            Column {
                visible: block.individualOpen
                width: parent.width

                // EQs and filters draw their response under Custom Setup, live
                // as their values change (audiorack::response, as the editor uses).
                Item {
                    id: curveBox
                    readonly property bool audioFx: block.clipId === controls.audioId && block.fx.intrinsic === false
                    readonly property var hz: { const out = []; for (let i = 0; i < 96; ++i) out.push(20 * Math.pow(1000, i / 95)); return out }
                    readonly property var values: { const v = {}; for (const p of block.fx.params || []) v[p.key] = p.value; return v }
                    readonly property var db: audioFx ? audioTap.response(block.fx.type, values, hz) : []
                    objectName: "fxResponse"
                    visible: db.length > 0
                    width: controls.leftWidth
                    height: visible ? 78 : 0
                    onDbChanged: curve.requestPaint()
                    Rectangle {
                        x: 48; y: 4
                        width: parent.width - 56; height: 68
                        color: Style.panelAlt
                        border.color: Style.border
                        radius: 2
                        Canvas {
                            id: curve
                            anchors.fill: parent
                            anchors.margins: 1
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.reset()
                                const d = curveBox.db
                                if (!d.length)
                                    return
                                // ±12 dB unless the curve needs more (to ±48).
                                let most = 12
                                for (const v of d) most = Math.max(most, Math.min(48, Math.ceil(Math.abs(v) / 6) * 6))
                                const y = (v) => height / 2 - Math.max(-most, Math.min(most, v)) / most * (height / 2 - 2)
                                ctx.strokeStyle = Style.border
                                ctx.lineWidth = 1
                                for (const f of [100, 1000, 10000]) {
                                    const x = Math.log(f / 20) / Math.log(1000) * width
                                    ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                                }
                                ctx.beginPath(); ctx.moveTo(0, height / 2); ctx.lineTo(width, height / 2); ctx.stroke()
                                ctx.strokeStyle = Style.accent
                                ctx.lineWidth = 1.5
                                ctx.beginPath()
                                for (let i = 0; i < d.length; ++i) {
                                    const x = i / (d.length - 1) * width
                                    if (i === 0) ctx.moveTo(x, y(d[i])); else ctx.lineTo(x, y(d[i]))
                                }
                                ctx.stroke()
                                ctx.fillStyle = Style.textFaint
                                ctx.font = "9px '" + Style.font + "'"
                                ctx.fillText("+" + most, 2, 9)
                                ctx.fillText("-" + most, 2, height - 2)
                            }
                        }
                    }
                }

                // Built-in presets of an audio effect (Premiere's Presets menu in the header).
                RowLayout {
                    id: presetRow
                    readonly property var list: block.clipId === controls.audioId && block.fx.intrinsic === false ? audioTap.presets(block.fx.type) : []
                    visible: list.length > 0
                    width: controls.leftWidth
                    height: 26
                    spacing: 6
                    Item { Layout.preferredWidth: 40 }
                    Text { Layout.preferredWidth: 108; text: qsTr("Presets"); color: Style.text; font.pixelSize: Style.body }
                    PComboBox {
                        objectName: "effectPresetBox"
                        Layout.preferredWidth: 180
                        displayText: qsTr("Choose…")
                        model: presetRow.list.map(p => p.name)
                        onActivated: (index) => timeline.setParams(block.clipId, block.fx.index, presetRow.list[index].values, program.position, qsTr("Apply Preset"))
                    }
                    Item { Layout.fillWidth: true }
                }

                // Remove Background: the subject brushes, clean plate and analysis.
                Loader {
                    active: block.fx.type === "bgRemove"
                    visible: active
                    width: controls.leftWidth
                    sourceComponent: MatteSetup {
                        clipId: block.clipId
                        effectIndex: block.fx.index
                        fx: block.fx
                        leftWidth: controls.leftWidth
                    }
                }

                // Text, colors and choices (titles, tints, keys).
                Repeater {
                    id: stringRows
                    // Lumetri's curves and looks have their own editors in Lumetri
                    // Color; other effects' curves (Luma Curve, RGB Curves) show here.
                    readonly property var shown: block.fx.strings ? block.fx.strings.filter(s => s.kind !== "look" && s.kind !== "hidden" && (s.kind !== "curve" || block.fx.type !== "lumetri")) : []
                    model: shown.length
                    RowLayout {
                        required property int index
                        readonly property var entry: stringRows.shown[index] || ({})
                        width: controls.leftWidth
                        height: entry.kind === "text" ? 66 : entry.kind === "curve" ? 150 : 28
                        spacing: 6
                        Item {
                            Layout.preferredWidth: 44
                            Layout.preferredHeight: 22
                            Layout.alignment: Qt.AlignTop
                            // A color's stopwatch, as a number's: keys it over time.
                            IconButton {
                                objectName: "ecColorStopwatch"
                                x: 18
                                width: 24
                                visible: entry.kind === "color"
                                icon: entry.animated === true ? "stopwatchOn" : "stopwatch"
                                iconSize: 17
                                checked: entry.animated === true
                                tint: Style.text
                                tip: qsTr("Toggle animation")
                                onClicked: timeline.setColorAnimated(block.clipId, block.fx.index, entry.key, entry.animated !== true, program.position)
                            }
                        }
                        Text { Layout.preferredWidth: 110; Layout.alignment: Qt.AlignTop; Layout.topMargin: 6; text: entry.label || ""; color: Style.text; font.pixelSize: Style.body }
                        Loader {
                            Layout.fillWidth: true
                            Layout.rightMargin: 10
                            sourceComponent: entry.kind === "text" ? textEditor : entry.kind === "color" ? colorEditor : entry.kind === "font" ? fontEditor
                                           : entry.kind === "file" ? fileEditor
                                           : entry.kind === "noiseProfile" ? noiseProfileEditor
                                           : entry.kind === "curve" ? curveEditor : choiceEditor
                            onLoaded: { item.entry = Qt.binding(() => parent.entry); item.clipId = block.clipId; item.effectIndex = Qt.binding(() => block.fx.index) }
                        }
                    }
                }

                Repeater {
                    model: block.rows.length
                    Column {
                        id: rowColumn
                        required property int index
                        // A row may belong to another effect (colorModeRows).
                        readonly property var rowData: block.rows[index] || ({})
                        readonly property int fxIndex: rowData.fxIndex !== undefined ? rowData.fxIndex : block.fx.index
                        width: parent ? parent.width : 0
                        PropertyRow {
                            id: propertyRow
                            row: rowColumn.rowData
                            clipId: block.clipId
                            effectIndex: rowColumn.fxIndex
                            effectType: rowColumn.rowData.fxType || block.fx.type
                            locked: block.clipData.locked === true
                        }
                        // Twirled open: the Value and Velocity graphs.
                        Loader {
                            active: propertyRow.open && !propertyRow.animated
                            visible: active
                            width: controls.leftWidth
                            height: active ? 28 : 0
                            sourceComponent: Item {
                                readonly property var p: propertyRow.params[0]
                                PSlider {
                                    objectName: "ecSlider"
                                    x: 164
                                    width: Math.max(60, controls.leftWidth - 164 - 40)
                                    anchors.verticalCenter: parent.verticalCenter
                                    from: parent.p ? parent.p.min : 0
                                    to: parent.p ? parent.p.max : 1
                                    value: parent.p ? parent.p.value : 0
                                    centered: from < 0 && to > 0
                                    enabled: !propertyRow.locked
                                    onMoved: timeline.setParam(propertyRow.clipId, propertyRow.effectIndex, parent.p.key, value, program.position)
                                }
                            }
                        }
                        Loader {
                            active: propertyRow.open && propertyRow.animated
                            visible: active
                            width: parent.width
                            sourceComponent: KeyframeGraph {
                                clipId: block.clipId
                                effectIndex: rowColumn.fxIndex
                                paramKeys: propertyRow.params.filter(p => p && p.animated).map(p => p.key)
                                laneLeft: controls.leftWidth
                                laneWidth: controls.laneWidth
                                clipStart: controls.viewFirst
                                clipLength: controls.viewFrames
                                locked: propertyRow.locked
                            }
                        }
                    }
            }
            }
            // Premiere's footer: how many channels the effect takes in and
            // gives out on this clip (its layout and Channel Map).
            Text {
                objectName: "ecInOut"
                visible: block.audioFx && !controls.onlyKeyframed
                x: 52
                height: visible ? 22 : 0
                verticalAlignment: Text.AlignVCenter
                readonly property var io: visible ? (timeline.historyIndex, block.fx, timeline.effectChannels(block.clipId, -1, block.fx.index)) : ({})
                text: io.in !== undefined ? qsTr("In: %1 | Out: %2").arg(io.in).arg(io.out) : ""
                color: Style.textDim
                font.family: Style.font
                font.pixelSize: Style.small
            }
        }
    }

    // One property: stopwatch, label, value(s), keyframe navigator, reset;
    // its keyframes on the lane.
    component PropertyRow: Item {
        id: propertyRow
        property var row: ({})
        property int clipId
        property int effectIndex
        property string effectType
        property bool locked: false
        readonly property var params: row.kind === "pair" ? row.params : row.param ? [row.param] : []
        readonly property bool animatable: params.length > 0 && params[0] && params[0].animatable
        readonly property bool animated: params.length > 0 && params[0] && params[0].animated
        readonly property var keyFrames: {
            const frames = []
            for (const p of params)
                if (p)
                    for (const k of p.keys)
                        if (!frames.some(f => Math.abs(f.frame - k.frame) < 0.5))
                            frames.push({ frame: k.frame, interpolation: k.interpolation })
            return frames
        }
        readonly property bool onKey: keyFrames.some(k => Math.abs(k.frame - program.position) < 0.5)
        readonly property string expandKey: clipId + ":" + effectIndex + ":" + params.map(p => p ? p.key : "").join(",")
        // Twirled open: the graphs when keyframed, otherwise a slider (one value).
        readonly property bool twirls: row.kind === "param" && params.length === 1 && !!params[0] && isFinite(params[0].min) && isFinite(params[0].max) && params[0].max > params[0].min
        readonly property bool open: (animated || twirls) && controls.expanded[expandKey] === true
        width: parent ? parent.width : 0
        height: 26

        // Twirl a property open: its graphs when keyframed, else a slider.
        IconButton {
            x: 4
            anchors.verticalCenter: parent.verticalCenter
            width: 20
            visible: (propertyRow.animated && (propertyRow.row.kind === "param" || propertyRow.row.kind === "pair")) || propertyRow.twirls
            icon: propertyRow.open ? "chevronDown" : "chevronRight"
            iconSize: 13
            tint: Style.text
            tip: propertyRow.animated ? qsTr("Show the value and velocity graphs") : qsTr("Show the slider")
            onClicked: controls.toggleExpanded(propertyRow.expandKey)
        }

        function setAll(animated) {
            for (const p of params)
                timeline.setAnimated(clipId, effectIndex, p.key, animated, program.position)
        }
        function toggleKeyAll() {
            for (const p of params)
                timeline.toggleKey(clipId, effectIndex, p.key, program.position)
        }
        function signedFrames(frames) { return (frames < 0 ? "-" : "+") + timeline.timecode(Math.abs(Math.round(frames))) }
        function resetAll() {
            for (const p of params)
                timeline.setParam(clipId, effectIndex, p.key, p.defaultValue, program.position)
        }

        // Fixed columns: stopwatch, label, values, then the keyframe
        // navigator and reset pinned to the right edge of the left pane.
        IconButton {
            x: 25
            anchors.verticalCenter: parent.verticalCenter
            width: 24
            opacity: propertyRow.animatable ? 1 : 0
            enabled: propertyRow.animatable && !propertyRow.locked
            icon: propertyRow.animated ? "stopwatchOn" : "stopwatch"
            iconSize: 17
            checked: propertyRow.animated
            tint: Style.text
            tip: qsTr("Toggle animation")
            // Turning it off deletes the keyframes: Premiere asks first.
            onClicked: {
                if (!propertyRow.animated || propertyRow.keyFrames.length === 0) {
                    propertyRow.setAll(!propertyRow.animated)
                    return
                }
                const row = propertyRow
                confirm.ask(qsTr("Delete keyframes?"), qsTr("This action will delete existing keyframes. Do you want to continue?"),
                            qsTr("OK"), () => row.setAll(false))
            }
        }
        // Expression, loop or wiggle on the property: "=" before the label
        // as in After Effects, red with the error in place of the values
        // when the expression fails.
        readonly property bool modded: (timeline.historyIndex, (row.kind === "param" || row.kind === "pair")
                                        && params.some(p => p && motionTools.modified(clipId, effectIndex, p.key)))
        readonly property string modError: {
            if (!modded)
                return ""
            const at = program.position + timeline.historyIndex * 0
            for (const p of params) {
                const e = p ? motionTools.modifiers(clipId, effectIndex, p.key, at).error : ""
                if (e)
                    return e
            }
            return ""
        }
        Text {
            objectName: "expressionMark"
            x: 52
            anchors.verticalCenter: parent.verticalCenter
            visible: propertyRow.modded
            text: "="
            color: propertyRow.modError ? Style.danger : Style.accent
            font.family: Style.font
            font.pixelSize: Style.body + 1
            font.weight: Font.DemiBold
        }
        MouseArea {
            x: 52
            width: 110
            height: parent.height
            visible: propertyRow.row.kind === "param" || propertyRow.row.kind === "pair"
            acceptedButtons: Qt.RightButton
            onClicked: modMenu.createObject(propertyRow).popup()
        }
        // Made when asked for: a menu in every row, built up front and kept
        // bound to the history, cost more than the rest of the row.
        Component {
            id: modMenu
            PMenu {
                onClosed: destroy()
                Repeater {
                    model: propertyRow.params
                    PMenuItem {
                        required property var modelData
                        objectName: "editExpression"
                        text: propertyRow.params.length > 1 ? qsTr("Edit Expression: %1").arg(modelData.label) : qsTr("Edit Expression...")
                        onTriggered: expressionDialog.edit(propertyRow.clipId, propertyRow.effectIndex, modelData.key, modelData.label)
                    }
                }
                PMenu {
                    title: qsTr("Loop Keyframes")
                    enabled: propertyRow.animated
                    Repeater {
                        model: [["", qsTr("Off")], ["cycle", qsTr("Cycle")], ["pingpong", qsTr("Ping-Pong")], ["continue", qsTr("Continue")]]
                        PMenuItem {
                            required property var modelData
                            text: modelData[1]
                            checkable: true
                            checked: (timeline.historyIndex, propertyRow.params.length > 0 && !!propertyRow.params[0]
                                      && (motionTools.modifiers(propertyRow.clipId, propertyRow.effectIndex, propertyRow.params[0].key, 0).loop || "") === modelData[0])
                            onTriggered: {
                                timeline.beginGesture()
                                for (const p of propertyRow.params)
                                    motionTools.setLoop(propertyRow.clipId, propertyRow.effectIndex, p.key, modelData[0])
                                timeline.endGesture()
                            }
                        }
                    }
                }
                PMenuItem {
                    text: qsTr("Remove Expression, Loop and Wiggle")
                    enabled: propertyRow.modded
                    onTriggered: {
                        timeline.beginGesture()
                        for (const p of propertyRow.params) {
                            motionTools.setExpression(propertyRow.clipId, propertyRow.effectIndex, p.key, "")
                            motionTools.setLoop(propertyRow.clipId, propertyRow.effectIndex, p.key, "")
                            motionTools.setWiggle(propertyRow.clipId, propertyRow.effectIndex, p.key, 0, 0)
                        }
                        timeline.endGesture()
                    }
                }
            }
        }
        Text {
            objectName: "expressionError"
            x: 164
            width: Math.max(40, controls.leftWidth - 92 - 164 - 4)
            anchors.verticalCenter: parent.verticalCenter
            visible: propertyRow.modError !== ""
            text: propertyRow.modError
            color: Style.danger
            font.family: Style.font
            font.pixelSize: Style.small
            elide: Text.ElideRight
            MouseArea { id: errorHover; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.NoButton }
            PTip { visible: errorHover.containsMouse; text: propertyRow.modError }
        }
        // A mask's heading: twirl, name on a bar lit while it's picked, the
        // Inverted switch; right-click for its menu, double-click to rename.
        Rectangle {
            id: maskHeading
            objectName: "maskHeader"
            visible: propertyRow.row.kind === "maskHeader"
            readonly property int slot: propertyRow.row.slot || 1
            readonly property string key: controls.maskGroupKey(propertyRow.clipId, propertyRow.effectIndex, slot)
            readonly property bool shut: controls.collapsed[key] === true
            readonly property bool picked: Ui.maskClip === propertyRow.clipId && Ui.maskEffect === propertyRow.effectIndex && Ui.maskSlot === slot
            readonly property bool renaming: visible && controls.renameMaskClip === propertyRow.clipId
                                             && controls.renameMaskEffect === propertyRow.effectIndex && controls.renameMaskSlot === slot
            readonly property bool inverted: !!propertyRow.row.invert && propertyRow.row.invert.value >= 0.5
            x: 22
            width: Math.max(80, controls.leftWidth - 64)
            height: 20
            anchors.verticalCenter: parent.verticalCenter
            radius: 4
            color: picked ? Style.gray(0.3) : headerHover.containsMouse ? Style.hover : Style.gray(0.2)
            Icon {
                id: maskTwirl
                x: 4
                anchors.verticalCenter: parent.verticalCenter
                name: parent.shut ? "chevronRight" : "chevronDown"
                size: 12
                color: Style.textDim
            }
            Text {
                x: 22
                width: parent.width - 48
                visible: !maskHeading.renaming
                anchors.verticalCenter: parent.verticalCenter
                text: propertyRow.row.label || ""
                color: parent.picked ? Style.strong : Style.text
                font.family: Style.font
                font.pixelSize: Style.body + 1
                elide: Text.ElideRight
            }
            MouseArea {
                id: headerHover
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: (event) => {
                    const header = parent
                    if (event.button === Qt.RightButton) {
                        controls.openMaskMenu(propertyRow.clipId, propertyRow.effectIndex, header.slot, header, event.x, event.y)
                        return
                    }
                    if (event.x < 20) {
                        const next = Object.assign({}, controls.collapsed)
                        next[header.key] = !header.shut
                        controls.collapsed = next
                        return
                    }
                    // Picks the mask: its outline and handles show in the
                    // Program Monitor; click again to let it go.
                    if (header.picked)
                        Ui.pickMask(0, -1)
                    else
                        Ui.pickMask(propertyRow.clipId, propertyRow.effectIndex, header.slot)
                }
                onDoubleClicked: (event) => {
                    if (event.x >= 20)
                        controls.renameMaskAt(propertyRow.clipId, propertyRow.effectIndex, parent.slot)
                }
            }
            // Inverted, as the switch on Premiere's mask heading.
            IconButton {
                objectName: "maskInvertToggle"
                anchors.right: parent.right
                anchors.rightMargin: 2
                anchors.verticalCenter: parent.verticalCenter
                width: 18; height: 18
                icon: "invert"
                iconSize: 12
                checked: maskHeading.inverted
                tip: maskHeading.inverted ? qsTr("Inverted: the mask keeps what's outside it") : qsTr("Invert the mask")
                onClicked: timeline.setParam(propertyRow.clipId, propertyRow.effectIndex, Ui.maskKey(maskHeading.slot, "Invert"),
                                             maskHeading.inverted ? 0 : 1, program.position)
            }
            Loader {
                active: maskHeading.renaming
                x: 20
                width: parent.width - 44
                height: parent.height
                sourceComponent: TextField {
                    objectName: "maskRenameField"
                    text: propertyRow.row.label || ""
                    font.family: Style.font
                    font.pixelSize: Style.body
                    color: Style.strong
                    padding: 2
                    selectByMouse: true
                    background: Rectangle { color: Style.field; border.color: Style.accent; radius: 3 }
                    Component.onCompleted: { forceActiveFocus(); selectAll() }
                    function finish(save) {
                        if (save)
                            timeline.renameMask(propertyRow.clipId, propertyRow.effectIndex, maskHeading.slot, text)
                        controls.renameMaskClip = 0
                        controls.renameMaskSlot = 0
                    }
                    onAccepted: finish(true)
                    onActiveFocusChanged: if (!activeFocus && maskHeading.renaming) finish(true)
                    Keys.onEscapePressed: finish(false)
                }
            }
        }
        Text {
            visible: propertyRow.row.kind !== "maskHeader"
            x: propertyRow.row.kind === "heading" ? 26 : propertyRow.modded ? 62 : 52
            anchors.verticalCenter: parent.verticalCenter
            width: propertyRow.row.kind === "heading" ? 240 : propertyRow.modded ? 98 : 108
            text: propertyRow.row.label || ""
            color: propertyRow.row.kind === "heading" ? Style.textDim : propertyRow.row.disabled ? Style.textFaint : Style.text
            font.family: Style.font
            font.pixelSize: propertyRow.row.kind === "heading" ? Style.small : Style.body + 1
            font.weight: propertyRow.row.kind === "heading" ? Font.DemiBold : Font.Normal
            font.capitalization: propertyRow.row.kind === "heading" ? Font.AllUppercase : Font.MixedCase
            elide: Text.ElideRight
        }
        Row {
            x: 164
            visible: propertyRow.modError === ""
            anchors.verticalCenter: parent.verticalCenter
            spacing: 14
            Repeater {
                model: propertyRow.row.kind === "param" || propertyRow.row.kind === "pair" ? propertyRow.params.length : 0
                HotNumber {
                    required property int index
                    readonly property var p: propertyRow.params[index]
                    readonly property real offset: propertyRow.row.offset ? propertyRow.row.offset[index] : 0
                    value: p ? p.value + offset : 0
                    from: p ? p.min + offset : 0
                    to: p ? p.max + offset : 0
                    step: p ? p.step : 1
                    decimals: p ? p.decimals : 1
                    suffix: p ? p.suffix : ""
                    enabled: !propertyRow.locked && !propertyRow.row.disabled
                    onEdited: (v) => timeline.setParam(propertyRow.clipId, propertyRow.effectIndex, p.key, v - offset, program.position)
                }
            }
            Row {
                visible: propertyRow.row.kind === "maskTools"
                spacing: 2
                IconButton {
                    objectName: "maskEllipse"
                    icon: "ellipse"
                    iconSize: 14
                    tip: qsTr("Create ellipse mask")
                    onClicked: controls.addMask(propertyRow.clipId, propertyRow.effectIndex, 1)
                }
                IconButton {
                    objectName: "maskRectangle"
                    icon: "rectangle"
                    iconSize: 14
                    tip: qsTr("Create rectangle mask")
                    onClicked: controls.addMask(propertyRow.clipId, propertyRow.effectIndex, 2)
                }
                IconButton {
                    objectName: "maskPolygon"
                    icon: "polygon"
                    iconSize: 14
                    tip: qsTr("Create 4-point polygon mask (drag its points in the Program Monitor)")
                    onClicked: controls.addMask(propertyRow.clipId, propertyRow.effectIndex, 3)
                }
                IconButton {
                    objectName: "maskPen"
                    icon: "pen"
                    iconSize: 14
                    checked: Ui.maskDrawClip === propertyRow.clipId && Ui.maskEffect === propertyRow.effectIndex
                    tip: qsTr("Free draw Bezier: click points in the Program Monitor, then click the first one to close")
                    onClicked: {
                        if (Ui.maskDrawClip === propertyRow.clipId) {
                            Ui.maskDrawClip = 0
                            return
                        }
                        // The path goes into a new mask.
                        const slot = Ui.freeMaskSlot(timeline.masksOf(propertyRow.clipId, propertyRow.effectIndex))
                        if (slot === 0) {
                            Ui.toast(qsTr("This effect has %1 masks already.").arg(Ui.maxMasks))
                            return
                        }
                        Ui.pickMask(propertyRow.clipId, propertyRow.effectIndex, slot)
                        Ui.maskDrawClip = propertyRow.clipId
                    }
                }
                IconButton {
                    objectName: "maskRemove"
                    readonly property var used: propertyRow.row.kind === "maskTools"
                                                ? (timeline.historyIndex, timeline.masksOf(propertyRow.clipId, propertyRow.effectIndex)) : []
                    visible: used.length > 0
                    icon: "trash"
                    iconSize: 12
                    tip: qsTr("Remove mask")
                    // The picked mask, else the last one.
                    onClicked: {
                        const picked = Ui.maskClip === propertyRow.clipId && Ui.maskEffect === propertyRow.effectIndex && used.indexOf(Ui.maskSlot) >= 0
                        controls.deleteMask(propertyRow.clipId, propertyRow.effectIndex, picked ? Ui.maskSlot : used[used.length - 1])
                    }
                }
            }
            // Mask Path: track the mask back or forward a frame, or on to the
            // clip's edge, by the tracking method.
            Row {
                visible: propertyRow.row.kind === "maskPath"
                spacing: 2
                IconButton {
                    icon: "stepBack"; iconSize: 12; enabled: !timeline.maskTracking
                    tip: qsTr("Track selected mask backward one frame")
                    onClicked: timeline.trackMask(propertyRow.clipId, program.position, -1, false, prefs.maskTrackMethod || 0, propertyRow.effectIndex, propertyRow.row.slot || 1)
                }
                IconButton {
                    icon: "playBack"; iconSize: 12; enabled: !timeline.maskTracking
                    tip: qsTr("Track selected mask backward")
                    onClicked: timeline.trackMask(propertyRow.clipId, program.position, -1, true, prefs.maskTrackMethod || 0, propertyRow.effectIndex, propertyRow.row.slot || 1)
                }
                IconButton {
                    icon: "play"; iconSize: 12; enabled: !timeline.maskTracking
                    tip: qsTr("Track selected mask forward")
                    onClicked: timeline.trackMask(propertyRow.clipId, program.position, 1, true, prefs.maskTrackMethod || 0, propertyRow.effectIndex, propertyRow.row.slot || 1)
                }
                IconButton {
                    icon: "stepForward"; iconSize: 12; enabled: !timeline.maskTracking
                    tip: qsTr("Track selected mask forward one frame")
                    onClicked: timeline.trackMask(propertyRow.clipId, program.position, 1, false, prefs.maskTrackMethod || 0, propertyRow.effectIndex, propertyRow.row.slot || 1)
                }
                IconButton {
                    visible: timeline.maskTracking
                    icon: "close"; iconSize: 10
                    tip: qsTr("Stop tracking (%1%)").arg(Math.round(timeline.maskTrackProgress * 100))
                    onClicked: timeline.cancelMaskTracking()
                }
                PComboBox {
                    objectName: "maskTrackMethod"
                    width: 150
                    model: [qsTr("Location"), qsTr("Location and Scale"), qsTr("Location, Scale and Rotation")]
                    currentIndex: prefs.maskTrackMethod || 0
                    onActivated: (index) => prefs.set("maskTrackMethod", index)
                }
                // Preview: the Program Monitor follows the mask as it tracks.
                PCheckBox {
                    objectName: "maskTrackPreview"
                    text: qsTr("Preview")
                    checked: !!prefs.maskTrackPreview
                    onToggled: prefs.set("maskTrackPreview", checked)
                }
                Connections {
                    target: propertyRow.row.kind === "maskPath" ? timeline : null
                    function onMaskTrackingChanged() {
                        if (prefs.maskTrackPreview && timeline.maskTrackFrame >= 0 && timeline.maskTrackProgress > 0)
                            program.seek(timeline.maskTrackFrame)
                    }
                }
            }
            PCheckBox {
                visible: propertyRow.row.kind === "check"
                text: ""
                checked: propertyRow.row.param ? propertyRow.row.param.value >= 0.5 : false
                enabled: !propertyRow.locked
                onToggled: timeline.setParam(propertyRow.clipId, propertyRow.effectIndex, propertyRow.row.param.key, checked ? 1 : 0, program.position)
            }
            PComboBox {
                visible: propertyRow.row.kind === "choice"
                width: Math.min(150, controls.leftWidth - 158 - 92)
                sections: propertyRow.row.param && propertyRow.row.param.key === "blend" ? [2, 7, 12, 19, 23] : []
                model: propertyRow.row.param ? propertyRow.row.param.choices : []
                currentIndex: propertyRow.row.param ? Math.round(propertyRow.row.param.value) : 0
                enabled: !propertyRow.locked
                onActivated: (index) => timeline.setParam(propertyRow.clipId, propertyRow.effectIndex, propertyRow.row.param.key, index, program.position)
            }
        }
        // Premiere's keyframe navigator: previous, add/remove (blue on a
        // keyframe), next; the arrows dim when there's no key that way.
        Row {
            objectName: "ecKeyNavigator"
            x: controls.leftWidth - 92
            anchors.verticalCenter: parent.verticalCenter
            visible: propertyRow.animated
            spacing: 0
            readonly property bool hasPrev: propertyRow.keyFrames.some(k => k.frame < program.position - 0.5)
            readonly property bool hasNext: propertyRow.keyFrames.some(k => k.frame > program.position + 0.5)
            NavButton {
                iconSize: 17
                icon: "kfPrev"
                enabled: parent.hasPrev
                ink: enabled ? Style.gray(0.62) : Style.gray(0.3)
                tip: qsTr("Go to Previous Keyframe")
                onClicked: program.seek(timeline.nextKey(propertyRow.clipId, program.position, false))
            }
            NavButton {
                objectName: "ecAddKey"
                icon: propertyRow.onKey ? "kfLinear" : "keyframeOutline"
                iconSize: 13
                enabled: !propertyRow.locked
                ink: propertyRow.onKey ? Style.accent : Style.gray(0.62)
                tip: qsTr("Add/Remove Keyframe")
                onClicked: propertyRow.toggleKeyAll()
            }
            NavButton {
                iconSize: 17
                icon: "kfNext"
                enabled: parent.hasNext
                ink: enabled ? Style.gray(0.62) : Style.gray(0.3)
                tip: qsTr("Go to Next Keyframe")
                onClicked: program.seek(timeline.nextKey(propertyRow.clipId, program.position, true))
            }
        }
        IconButton {
            x: controls.leftWidth - 30
            anchors.verticalCenter: parent.verticalCenter
            width: 26
            visible: propertyRow.row.kind !== "maskTools" && propertyRow.row.kind !== "maskPath" && propertyRow.row.kind !== "heading" && propertyRow.row.kind !== "maskHeader"
            icon: "resetArrow"
            iconSize: 17
            tint: Style.text
            tip: qsTr("Reset Parameter")
            enabled: !propertyRow.locked
            onClicked: propertyRow.resetAll()
        }

        // The lane: keyframes as diamonds (linear), circles (Bezier),
        // half shapes (ease) or squares (hold); drag to move, right-click
        // to change interpolation.
        Item {
            id: lane
            x: controls.leftWidth
            width: controls.laneWidth
            height: parent.height
            clip: true
            // A hairline between rows, as Premiere draws its lanes.
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.gray(0.1) }
            // Empty lane: click deselects keyframes, drag draws a marquee
            // that can span rows; Shift or Ctrl adds to the selection.
            MarqueeArea { anchors.fill: parent }
            Rectangle {
                visible: program.position >= controls.viewFirst && program.position <= controls.viewFirst + controls.viewFrames
                x: controls.laneX(program.position)
                width: 1; height: parent.height
                color: Style.accent
            }
            Repeater {
                model: propertyRow.keyFrames
                Item {
                    id: keyItem
                    objectName: "ecKey"
                    required property var modelData
                    readonly property bool current: Math.abs(modelData.frame - program.position) < 0.5
                    readonly property bool picked: { Ui.selectedKeys; return propertyRow.params.some(p => p && Ui.isKeySelected(propertyRow.clipId, propertyRow.effectIndex, p.key, modelData.frame)) }
                    // This keyframe as selection entries, one per parameter keyed here.
                    function entries() {
                        const list = []
                        for (const p of propertyRow.params) {
                            const k = p ? p.keys.find(k => Math.abs(k.frame - modelData.frame) < 0.5) : null
                            if (k)
                                list.push({ clipId: propertyRow.clipId, index: propertyRow.effectIndex, type: propertyRow.effectType,
                                            key: p.key, frame: k.frame, value: k.value, interpolation: k.interpolation })
                        }
                        return list
                    }
                    readonly property real shownFrame: modelData.frame + (picked && controls.keyDragging ? controls.keyDrag : 0)
                    x: controls.laneX(shownFrame) - width / 2
                    width: 18
                    height: propertyRow.height
                    z: picked ? 2 : 1
                    Connections {
                        target: controls
                        function onKeyMarqueeCommitted(area) {
                            const c = keyItem.mapToItem(controls, keyItem.width / 2, keyItem.height / 2)
                            if (c.x >= area.x && c.x <= area.x + area.width && c.y >= area.y && c.y <= area.y + area.height)
                                controls.marqueePicks = controls.marqueePicks.concat(keyItem.entries())
                        }
                    }
                    // Premiere's shapes: a diamond for Linear, an hourglass for
                    // Bezier, Continuous Bezier and the eases, a circle for Auto
                    // Bezier, a half diamond and block for Hold. Blue when picked.
                    readonly property string shape: ["kfLinear", "kfHold", "kfBezier", "kfBezier", "kfBezier", "kfAuto", "kfBezier"][keyItem.modelData.interpolation] || "kfLinear"
                    Icon {
                        anchors.centerIn: parent
                        name: keyItem.shape + "Edge"
                        size: keyMouse.containsMouse || keyMouse.pressed ? 20 : 19
                        color: Style.light ? "#5a5a5a" : "#161616"
                    }
                    Icon {
                        anchors.centerIn: parent
                        name: keyItem.shape
                        size: keyMouse.containsMouse || keyMouse.pressed ? 20 : 19
                        color: keyItem.picked ? Style.accent : keyMouse.containsMouse ? "#ffffff" : Style.gray(0.86)
                    }
                    MouseArea {
                        id: keyMouse
                        anchors.fill: parent
                        anchors.topMargin: -2
                        anchors.bottomMargin: -2
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        preventStealing: true
                        hoverEnabled: true
                        cursorShape: pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
                        property real pressFrame
                        property bool toggled
                        onPressed: (event) => {
                            pressFrame = controls.frameAtLane(mapToItem(lane, event.x, 0).x)
                            toggled = false
                            Ui.activePanel = "effectControls"
                            // Ctrl-click flips the key between Linear and Auto Bezier.
                            if ((event.modifiers & Qt.ControlModifier) && !(event.modifiers & Qt.ShiftModifier) && event.button === Qt.LeftButton) {
                                toggled = true
                                timeline.toggleKeyLinear(propertyRow.clipId, propertyRow.effectIndex, propertyRow.params.map(p => p.key), keyItem.modelData.frame)
                                return
                            }
                            // Click picks this keyframe; Shift adds or removes it.
                            if (event.modifiers & Qt.ShiftModifier) {
                                toggled = true
                                Ui.selectedKeys = keyItem.picked
                                    ? Ui.selectedKeys.filter(k => !keyItem.entries().some(e => e.clipId === k.clipId && e.index === k.index && e.key === k.key && Math.abs(e.frame - k.frame) < 0.5))
                                    : Ui.selectedKeys.concat(keyItem.entries())
                            } else if (!keyItem.picked) {
                                Ui.selectedKeys = keyItem.entries()
                            }
                            if (event.button === Qt.RightButton) {
                                keyMenu.createObject(lane, { frame: keyItem.modelData.frame }).popup()
                            }
                        }
                        onPositionChanged: (event) => {
                            if (!pressed || (pressedButtons & Qt.RightButton) || !keyItem.picked)
                                return
                            const at = controls.frameAtLane(mapToItem(lane, event.x, 0).x)
                            if (!controls.keyDragging && Math.abs(at - pressFrame) < 1)
                                return
                            // The grabbed key snaps to the playhead; the rest follow by the same amount.
                            const landed = controls.snapKeyFrame(keyItem.modelData.frame + at - pressFrame)
                            controls.keyDrag = landed - keyItem.modelData.frame
                            controls.keyDragging = true
                            controls.showKeyHint(timeline.timecode(Math.round(landed)) + "   " + propertyRow.signedFrames(controls.keyDrag),
                                                 keyItem, keyItem.width / 2)
                        }
                        onReleased: controls.finishKeyDrag()
                        onCanceled: { controls.keyDrag = 0; controls.keyDragging = false; controls.keyHint = "" }
                        onDoubleClicked: program.seek(Math.round(keyItem.modelData.frame))
                    }
                }
            }
            // Made on right-click, as the expression menu above.
            Component {
                id: keyMenu
                PMenu {
                id: menu
                onClosed: destroy()
                    property real frame
                    // Premiere's keyframe menu acts on every selected keyframe
                    // (the clicked one is always among them).
                    readonly property var targets: Ui.selectedKeys.length > 0 ? Ui.selectedKeys
                        : propertyRow.params.map(p => ({ clipId: propertyRow.clipId, index: propertyRow.effectIndex, key: p.key, frame: menu.frame }))
                    function set(kind) {
                        for (const k of targets)
                            timeline.setKeyInterpolation(k.clipId, k.index, k.key, k.frame, kind)
                    }
                    readonly property var current: {
                        const p = propertyRow.params[0]
                        const k = p ? p.keys.find(k => Math.abs(k.frame - menu.frame) < 0.5) : null
                        return k || ({ interpolation: -1, spatial: -1 })
                    }
                    function setSpatial(kind) {
                        for (const k of targets)
                            timeline.setKeySpatial(k.clipId, k.index, k.key, k.frame, kind)
                    }
                    PMenuItem { command: "edit.undo" }
                    PMenuSeparator {}
                    PMenuItem { text: qsTr("Cut"); shortcut: keymap.shortcutText("edit.cut"); onTriggered: { Ui.activePanel = "effectControls"; Ui.run("edit.copy"); Ui.run("edit.clear") } }
                    PMenuItem { text: qsTr("Copy"); shortcut: keymap.shortcutText("edit.copy"); onTriggered: { Ui.activePanel = "effectControls"; Ui.run("edit.copy") } }
                    PMenuItem { text: qsTr("Paste"); shortcut: keymap.shortcutText("edit.paste"); enabled: Ui.keyClipboard.length > 0; onTriggered: { Ui.activePanel = "effectControls"; Ui.run("edit.paste") } }
                    // Copy keyframes relative: the move starts from where this
                    // clip's properties stand now.
                    PMenuItem {
                        objectName: "pasteKeysRelative"
                        text: qsTr("Paste Relative")
                        enabled: Ui.keyClipboard.length > 0
                        onTriggered: timeline.pasteKeys(propertyRow.clipId, motionTools.relativeKeys(propertyRow.clipId, Ui.keyClipboard, program.position), program.position)
                    }
                    PMenuItem { text: qsTr("Clear"); shortcut: keymap.shortcutText("edit.clear"); onTriggered: { Ui.activePanel = "effectControls"; Ui.run("edit.clear") } }
                    PMenuSeparator {}
                    PMenuItem { text: qsTr("Select All"); shortcut: keymap.shortcutText("edit.selectAll"); onTriggered: Ui.selectedKeys = controls.allKeyEntries(propertyRow.clipId) }
                    PMenuSeparator {}
                    // Temporal interpolation: how the value changes in time.
                    PMenu {
                        title: qsTr("Temporal Interpolation")
                        PMenuItem { text: qsTr("Linear"); checkable: true; checked: menu.current.interpolation === 0; onTriggered: menu.set(0) }
                        PMenuItem { text: qsTr("Bezier"); checkable: true; checked: menu.current.interpolation === 2; onTriggered: menu.set(2) }
                        PMenuItem { text: qsTr("Auto Bezier"); checkable: true; checked: menu.current.interpolation === 5; onTriggered: menu.set(5) }
                        PMenuItem { text: qsTr("Continuous Bezier"); checkable: true; checked: menu.current.interpolation === 6; onTriggered: menu.set(6) }
                        PMenuItem { text: qsTr("Hold"); checkable: true; checked: menu.current.interpolation === 1; onTriggered: menu.set(1) }
                        PMenuSeparator {}
                        PMenuItem { text: qsTr("Ease In"); checkable: true; checked: menu.current.interpolation === 3; onTriggered: menu.set(3) }
                        PMenuItem { text: qsTr("Ease Out"); checkable: true; checked: menu.current.interpolation === 4; onTriggered: menu.set(4) }
                    }
                    // Spatial interpolation: the shape of the motion path, for
                    // Position-like pairs.
                    PMenu {
                        title: qsTr("Spatial Interpolation")
                        enabled: propertyRow.row.kind === "pair"
                        PMenuItem { text: qsTr("Linear"); checkable: true; checked: menu.current.spatial === 0; onTriggered: menu.setSpatial(0) }
                        PMenuItem { text: qsTr("Auto Bezier"); checkable: true; checked: menu.current.spatial === 1; onTriggered: menu.setSpatial(1) }
                        PMenuItem { text: qsTr("Continuous Bezier"); checkable: true; checked: menu.current.spatial === 2; onTriggered: menu.setSpatial(2) }
                    }
                    // Curve library: an ease on the stretch to the next key,
                    // in one click (motiontools.cpp, curves.cpp).
                    PMenu {
                        title: qsTr("Curve Library")
                        Repeater {
                            model: (motionTools.curvesRevision, motionTools.curvePresets())
                            PMenuItem {
                                required property var modelData
                                objectName: "curve_" + modelData.id
                                text: modelData.name
                                onTriggered: motionTools.applyCurve(menu.targets, modelData.id)
                            }
                        }
                        PMenuSeparator {}
                        PMenuItem {
                            text: qsTr("Save Curve as Preset...")
                            onTriggered: {
                                const t = menu.targets[0]
                                prompt.ask(qsTr("Curve Preset Name"), qsTr("My Curve"), (name) => {
                                    if (!motionTools.saveCurve(t.clipId, t.index, t.key, t.frame, name))
                                        Ui.toast(qsTr("Pick a keyframe with a change to the next one to save its curve."))
                                })
                            }
                        }
                    }
                    PMenu {
                        title: qsTr("Keyframe Assistant")
                        PMenuItem { text: qsTr("Time-Reverse Keyframes"); onTriggered: motionTools.reverseKeys(menu.targets) }
                        PMenuItem { text: qsTr("Convert to Hold"); onTriggered: motionTools.holdKeys(menu.targets) }
                        PMenuItem {
                            text: qsTr("Stagger Selected Clips...")
                            enabled: timeline.selection.length > 1
                            onTriggered: prompt.ask(qsTr("Stagger Keyframes (frames between clips)"), "5", (text) => motionTools.staggerKeys(timeline.selection, parseFloat(text) || 0))
                        }
                    }
                }
            }
        }
    }

    Component {
        id: textEditor
        ScrollView {
            WheelScroller {}
            property var entry
            property int clipId
            property int effectIndex
            height: 60
            TextArea {
                text: parent.parent.entry ? parent.parent.entry.value : ""
                color: Style.text
                font.pixelSize: Style.body
                wrapMode: TextArea.Wrap
                background: Rectangle { color: Style.field; border.color: parent.activeFocus ? Style.accent : Style.fieldBorder; radius: Style.radius }
                onEditingFinished: timeline.setString(parent.parent.clipId, parent.parent.effectIndex, parent.parent.entry.key || "text", text)
                Keys.onEscapePressed: focus = false
            }
        }
    }
    // An image layer's file: its name, and Replace to pick another.
    Component {
        id: colorEditor
        Item {
            id: colorRoot
            property var entry
            property int clipId
            property int effectIndex
            height: 20
            // Keyframed (its stopwatch on): a change, picked with the
            // eyedropper or typed, keys the color at the playhead.
            readonly property bool animated: !!entry && entry.animated === true
            readonly property var keys: animated ? entry.keys : []
            readonly property bool onKey: keys.some(f => Math.abs(f - program.position) < 0.5)
            ColorSwatch {
                value: colorRoot.entry ? colorRoot.entry.value : "#ffffff"
                dropperPurpose: colorRoot.entry ? "swatch:ec:" + colorRoot.clipId + ":" + colorRoot.effectIndex + ":" + colorRoot.entry.key : ""
                onEdited: (v) => timeline.setColor(colorRoot.clipId, colorRoot.effectIndex, colorRoot.entry.key, v, program.position)
            }
            Row {
                objectName: "ecColorKeyNavigator"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: colorRoot.animated
                readonly property bool hasPrev: colorRoot.keys.some(f => f < program.position - 0.5)
                readonly property bool hasNext: colorRoot.keys.some(f => f > program.position + 0.5)
                NavButton {
                    iconSize: 17
                    icon: "kfPrev"
                    enabled: parent.hasPrev
                    ink: enabled ? Style.gray(0.62) : Style.gray(0.3)
                    tip: qsTr("Go to Previous Keyframe")
                    onClicked: program.seek(Math.max(...colorRoot.keys.filter(f => f < program.position - 0.5)))
                }
                NavButton {
                    objectName: "ecColorAddKey"
                    icon: colorRoot.onKey ? "kfLinear" : "keyframeOutline"
                    iconSize: 13
                    ink: colorRoot.onKey ? Style.accent : Style.gray(0.62)
                    tip: qsTr("Add/Remove Keyframe")
                    onClicked: colorRoot.onKey ? timeline.removeColorKey(colorRoot.clipId, colorRoot.effectIndex, colorRoot.entry.key, program.position)
                                               : timeline.setColor(colorRoot.clipId, colorRoot.effectIndex, colorRoot.entry.key, colorRoot.entry.value, program.position)
                }
                NavButton {
                    iconSize: 17
                    icon: "kfNext"
                    enabled: parent.hasNext
                    ink: enabled ? Style.gray(0.62) : Style.gray(0.3)
                    tip: qsTr("Go to Next Keyframe")
                    onClicked: program.seek(Math.min(...colorRoot.keys.filter(f => f > program.position + 0.5)))
                }
            }
        }
    }
    // A file the effect reads (Image Matte Key's matte): its name and a
    // button that opens the file picker.
    Component {
        id: curveEditor
        Item {
            id: curveRoot
            property var entry
            property int clipId
            property int effectIndex
            height: 140
            CurveEditor {
                width: Math.min(140, curveRoot.width)
                height: width
                curveKey: curveRoot.entry ? curveRoot.entry.key : ""
                // Filter Curve EQ's curve is flat (0 dB) at the middle.
                flat: curveKey === "curve"
                value: curveRoot.entry ? curveRoot.entry.value || "" : ""
                lineColor: curveKey === "curveRed" ? "#e5534b" : curveKey === "curveGreen" ? "#57c46a" : curveKey === "curveBlue" ? "#4a8ff0" : "#f0f0f0"
                onEdited: (v) => timeline.setString(curveRoot.clipId, curveRoot.effectIndex, curveKey, v)
            }
        }
    }
    Component {
        id: fontEditor
        PComboBox {
            property var entry
            property int clipId
            property int effectIndex
            model: Qt.fontFamilies()
            currentIndex: Math.max(0, Qt.fontFamilies().indexOf(entry ? entry.value : ""))
            onActivated: (index) => timeline.setString(clipId, effectIndex, "font", Qt.fontFamilies()[index])
        }
    }
    // A file the effect or layer reads: a graphic's image (replaced through
    // Essential Graphics), Convolution Reverb's impulse, or a matte image.
    // Main's picked() stores the answer.
    Component {
        id: fileEditor
        RowLayout {
            id: fileRoot
            property var entry
            property int clipId
            property int effectIndex
            readonly property string key: entry ? entry.key : ""
            height: 22
            spacing: 6
            Text {
                Layout.fillWidth: true
                text: fileRoot.entry && fileRoot.entry.value ? String(fileRoot.entry.value).split("/").pop() : qsTr("None")
                color: fileRoot.entry && fileRoot.entry.value ? Style.text : Style.textFaint
                font.pixelSize: Style.body
                elide: Text.ElideMiddle
            }
            PButton {
                implicitHeight: 20
                text: fileRoot.key === "path" ? qsTr("Replace…") : qsTr("Browse…")
                onClicked: {
                    if (fileRoot.key === "path") {
                        graphicsPanel.pendingReplace = { clipId: fileRoot.clipId, index: fileRoot.effectIndex }
                        Ui.run("graphics.newLayerFromFile")
                    } else if (fileRoot.key === "impulseFile") {
                        win.openFiles("effectFile:" + fileRoot.clipId + ":" + fileRoot.effectIndex + ":" + fileRoot.key, qsTr("Load Impulse"), false,
                                      qsTr("Audio files"), ["*.wav", "*.aif", "*.aiff", "*.flac", "*.mp3", "*.ogg"])
                    } else {
                        win.openFiles("effectFile:" + fileRoot.clipId + ":" + fileRoot.effectIndex + ":" + fileRoot.key, fileRoot.entry.label, false,
                                      qsTr("Images"), ["*.png", "*.jpg", "*.jpeg", "*.tif", "*.tiff", "*.bmp", "*.webp"])
                    }
                }
            }
        }
    }
    // Noise Reduction's profile: captured from the In/Out range (or the
    // clip), or learnt from the quietest second when there is none.
    Component {
        id: noiseProfileEditor
        RowLayout {
            id: profileRoot
            property var entry
            property int clipId
            property int effectIndex
            property string note: ""
            readonly property bool captured: !!(entry && entry.value)
            height: 22
            spacing: 6
            Text {
                Layout.fillWidth: true
                text: profileRoot.note || (profileRoot.captured ? qsTr("Captured") : qsTr("Learning from the quietest second"))
                color: profileRoot.captured ? Style.text : Style.textFaint
                font.pixelSize: Style.body
                elide: Text.ElideRight
            }
            PButton {
                objectName: "captureNoiseProfile"
                implicitHeight: 20
                text: qsTr("Get Noise Profile")
                onClicked: {
                    const seconds = timeline.captureNoiseProfile(profileRoot.clipId, profileRoot.effectIndex)
                    profileRoot.note = seconds > 0 ? qsTr("Captured from %1 s").arg(seconds.toFixed(1))
                                                   : qsTr("Nothing to learn from: set In/Out over noise alone")
                }
            }
            PButton {
                visible: profileRoot.captured
                implicitHeight: 20
                text: qsTr("Clear")
                onClicked: { timeline.setString(profileRoot.clipId, profileRoot.effectIndex, "profile", ""); profileRoot.note = "" }
            }
        }
    }
    Component {
        id: choiceEditor
        PComboBox {
            property var entry
            property int clipId
            property int effectIndex
            model: entry ? entry.choices : []
            currentIndex: entry ? Math.max(0, entry.choices.indexOf(entry.value)) : 0
            onActivated: (index) => timeline.setString(clipId, effectIndex, entry.key, entry.choices[index])
        }
    }
}
