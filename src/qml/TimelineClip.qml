import QtQuick
import A1Edit

// One clipItem on the timeline. Drags only preview here (through the panel's
// drag state); the edit happens once, on release, in C++.
Item {
    id: clipItem
    required property int index
    required property int clipId
    required property string name
    required property string path
    required property int track
    required property int row
    required property real start
    required property real length
    required property real inPoint
    required property bool isVideo
    required property int link
    required property bool selected
    required property string kind
    required property real volume
    required property real transIn
    required property real transOut
    required property string transInType
    required property string transOutType
    required property real sourceUs
    required property real inUs
    required property int layout
    required property int channelMode
    required property string soundType
    required property int sequenceId
    // A stereo clip on a track tall enough shows its left and right
    // channels as two lanes, marked L and R, as Premiere does.
    readonly property bool splitChannels: !isVideo && kind === "media" && layout === 2 && (channelMode === 0 || channelMode === 4)
                                          && height >= 56
    readonly property bool hasPrefs: typeof prefs !== "undefined"
    // Short audio tracks drop the name row for more waveform, unless Show
    // Audio Clip Header on Small Tracks keeps it.
    readonly property bool showHeader: isVideo || kind !== "media" || height >= 34 || (hasPrefs && prefs.timelineAudioClipHeader)
    readonly property real headerHeight: showHeader ? 14 : 1
    required property bool hasPrev
    required property bool hasNext
    required property real speed
    required property bool reverse
    required property int label
    required property bool clipEnabled
    required property int effectCount
    required property bool keyframed
    required property var band
    required property bool throughEdit
    required property int syncOffset
    required property var duplicates
    required property var clipMarkers
    required property string sourceName
    required property int fxState
    // Typed, so its properties (ppf, viewLeft...) are looked up once, not by name on every zoom step.
    property Item panel // the TimelinePanel; typed as it, the panel and this file load each other in a cycle

    readonly property var trackInfo: panel.tracks[row] || ({})
    readonly property bool inGroup: panel.dragIds.indexOf(clipId) >= 0
    readonly property bool moving: inGroup && panel.dragMode === "move" && !panel.dragCopy && !panel.dragInsert
    readonly property bool trimming: (panel.dragMode === "trim" || panel.dragMode === "ripple" || panel.dragMode === "roll" || panel.dragMode === "stretch")
                                     && (panel.trimId === clipId
                                         || (panel.trimLink !== 0 && link === panel.trimLink && timeline.linkedSelection))
    readonly property real delta: panel.dragFrames
    readonly property real shownStart: start + (moving || (inGroup && panel.dragMode === "slide") ? delta : 0)
                                       + (trimming && panel.trimHead && panel.dragMode !== "ripple" ? delta : 0)
    readonly property real shownLength: length + (trimming ? (panel.trimHead ? -delta : delta) : 0)
    readonly property int shownRow: {
        if (!moving || isVideo !== panel.dragVideo)
            return row
        const target = row + panel.dragRows
        return isVideo ? Math.max(0, Math.min(panel.videoRows - 1, target))
                       : Math.max(panel.videoRows, Math.min(panel.tracks.length - 1, target))
    }
    readonly property real sourceFrames: sourceUs < 0 ? 1e12 : Math.floor(sourceUs * timeline.fps / 1e6 + 1e-6)
    readonly property real usPerFrame: 1e6 / timeline.fps
    readonly property bool modified: effectCount > 0 || keyframed
    // The file is missing or made offline: drawn red, "Media Offline".
    readonly property bool offline: kind === "media" && path !== "" && (mediaPool.offlineRevision, mediaPool.isOffline(path))
    // The clip starts at the media's first frame, or ends at its last:
    // Premiere's small corner triangles.
    readonly property bool atMediaStart: kind === "media" && sourceUs >= 0 && (reverse ? inPoint + length * speed >= sourceFrames - 0.5 : inPoint <= 0.5)
    readonly property bool atMediaEnd: kind === "media" && sourceUs >= 0 && (reverse ? inPoint <= 0.5 : inPoint + length * speed >= sourceFrames - 0.5)
    // Preferences > Media > Show iXML metadata: the recorder's channel
    // names (BOOM, LAV 1...) beside an audio clip's name.
    readonly property string ixmlName: !isVideo && kind === "media" && typeof prefs !== "undefined" && prefs.mediaShowIxml
                                       ? Ui.ixmlChannels(clipId, path) : ""
    readonly property string labelKind: kind === "title" ? "title" : kind === "sequence" ? "sequence" : kind === "adjustment" ? "adjustment"
                                        : kind !== "media" ? "video" : sourceUs < 0 ? "still" : !isVideo ? "audio" : link !== 0 ? "movie" : "video"
    // Show Sequence Label Color: a nest takes its sequence's label from the
    // Project panel.
    readonly property int sequenceLabel: kind === "sequence" && hasPrefs && prefs.timelineSequenceLabel
                                         ? (mediaPool.revision, mediaPool.labelOf("sequence://" + sequenceId)) : -1
    readonly property int shownLabel: label >= 0 ? label : sequenceLabel >= 0 ? sequenceLabel : Style.defaultLabel(labelKind)
    readonly property color baseColor: Style.labelColor(shownLabel, kind === "title" ? Style.titleClip
                                                               : kind === "sequence" ? Style.sequenceClip
                                                               : isVideo ? Style.videoClip : Style.audioClip)
    // Premiere's audio clip: a dark body in the label's shade, the waveform
    // in the label colour (light grey once picked), the name on a tab of
    // the label colour.
    readonly property bool audioLook: !isVideo && kind === "media" && !offline && shownLabel >= 0
    readonly property color audioTint: Qt.tint(Qt.lighter(baseColor, 2.3), Qt.rgba(0.82, 0.9, 0.86, 0.38))
    readonly property bool trackOff: isVideo ? trackInfo.hidden === true : trackInfo.muted === true

    x: shownStart * panel.ppf
    // Dragged over the blank space past the top (or bottom) track: on the
    // new track the drop makes.
    readonly property bool toNewTrack: moving && panel.dragZone === (isVideo ? 1 : 2)
    y: toNewTrack ? panel.newTrackRect(panel.dragZone).y : panel.rowY(shownRow) + 1
    width: Math.max(2, shownLength * panel.ppf)
    height: toNewTrack ? panel.newTrackRect(panel.dragZone).height : panel.heightOf(shownRow) - 2
    z: moving || trimming ? 20 : selected ? 2 : 1
    visible: x + width >= panel.cullLeft && x <= panel.cullRight
    // The clip marker right-clicked, for its menu (built on first use).
    property real markerMenuFrame: 0
    property real markerMenuAt: 0
    Loader {
        id: clipMarkerMenuLoader
        active: false
        sourceComponent: PMenu {
            PMenuItem { text: qsTr("Go to Clip Marker"); onTriggered: program.seek(clipItem.markerMenuAt) }
            PMenuItem { text: qsTr("Clear Clip Marker"); onTriggered: timeline.removeClipMarker(clipItem.clipId, clipItem.markerMenuFrame) }
            PMenuItem {
                text: qsTr("Clear All Clip Markers")
                onTriggered: {
                    timeline.beginGesture()
                    for (const m of clipItem.clipMarkers.slice())
                        timeline.removeClipMarker(clipItem.clipId, m.frame)
                    timeline.endGesture()
                }
            }
        }
    }
    // The content (thumbnails, waveform, badges, edges) is made when the clip
    // comes near the view and kept until the view rests with it away: a zoom
    // or scroll back and forth no longer builds and drops it at every step.
    property bool holdContent: false
    onVisibleChanged: if (visible) holdContent = true
    readonly property bool contentActive: visible || holdContent
    Connections {
        target: panel
        function onSweepContent() { if (!clipItem.visible) clipItem.holdContent = false }
    }

    // The part of the clip in view, for its thumbnails, waveform and the
    // labels that stay on screen. A hidden clip doesn't read the scroll
    // position at all, so scrolling never re-runs its bindings: they used
    // to cascade through every off-screen clip's thumbnails and waveform.
    readonly property real visLeft: visible ? Math.max(0, panel.viewLeft - x) : 0
    readonly property real visRight: visible ? Math.max(visLeft, Math.min(width, panel.viewRight - x)) : 0

    Rectangle {
        id: body
        anchors.fill: parent
        radius: Math.min(3, theme.radius)
        color: clipItem.offline ? (clipItem.selected ? "#d2463c" : "#b3322a")
               : !clipItem.isVideo && clipItem.shownLabel < 0 && clipItem.kind === "media"
               ? (clipItem.selected ? Style.audioClipSelected : Style.audioClip)
               : clipItem.audioLook ? (clipItem.selected ? Qt.lighter(clipItem.baseColor, 1.12) : clipItem.baseColor)
               : (clipItem.selected ? Qt.lighter(clipItem.baseColor, 1.18) : clipItem.baseColor)
        opacity: clipItem.trackOff || !clipItem.clipEnabled ? 0.35 : (clipItem.moving ? 0.8 : 1)
        border.width: clipItem.selected ? 2 : 1
        border.color: clipItem.selected ? "white" : Qt.darker(color, 1.5)
        clip: true

        // The body's content is made only for clips near the view: a long
        // sequence built every clip's thumbnails, waveform, header and
        // badges at load (about 0.9 ms a clip, most of opening a 500-clip
        // project) though only a screenful shows.
        Loader {
            id: bodyContent
            anchors.fill: parent
            active: clipItem.contentActive
            sourceComponent: Component {
                Item {
                // For the Spectral Repair tool, outside this component.
                readonly property Item spectrogram: spectro
                // Locked tracks show their clips hatched, as in Premiere. Made only
                // for locked tracks.
                Loader {
                    anchors.fill: parent
                    active: clipItem.trackInfo.locked === true || clipItem.trackInfo.frozen === true
                    sourceComponent: Component {
                Canvas {
                    Component.onCompleted: requestPaint()
                    onWidthChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.strokeStyle = "rgba(0,0,0,0.35)"
                        ctx.lineWidth = 1.5
                        for (let x = -height; x < width; x += 7) {
                            ctx.beginPath()
                            ctx.moveTo(x, height)
                            ctx.lineTo(x + height, 0)
                            ctx.stroke()
                        }
                    }
                }
                    }
                }
                // Video thumbnails: the head frame, head and tail, or one per
                // thumbnail width across the clip (Continuous), as the wrench says.
                Item {
                    id: thumbs
                    readonly property string mode: typeof prefs === "undefined" ? "head" : prefs.timelineThumbnails
                    // Only while the clip is near the view: Images load even when
                    // hidden, so every clip of a long sequence asked for its head
                    // frame at once (500 exact-frame 4K decodes keeping three cores
                    // busy for minutes). A clip scrolled away cancels its request.
                    readonly property bool shown: clipItem.visible && clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && clipItem.width > 30 && clipItem.height > 34 && mode !== "none"
                    readonly property real thumbHeight: parent.height - 18
                    readonly property real thumbWidth: Math.max(8, thumbHeight * 16 / 9)
                    readonly property int first: Math.floor(clipItem.visLeft / thumbWidth)
                    readonly property int last: Math.ceil(clipItem.visRight / thumbWidth)
                    function usAt(x) { return Math.round(clipItem.inUs + x / panel.ppf * clipItem.usPerFrame * clipItem.speed) }
                    function url(us) { return "image://thumb/" + us + "/" + encodeURIComponent(clipItem.path) }
                    visible: shown
                    anchors.fill: parent
                    Image {
                        visible: thumbs.mode !== "continuous"
                        x: clipItem.visLeft + 2
                        y: 16
                        height: thumbs.thumbHeight
                        width: Math.min(thumbs.thumbWidth, clipItem.visRight - clipItem.visLeft - 4)
                        fillMode: Image.PreserveAspectCrop
                        horizontalAlignment: Image.AlignLeft
                        asynchronous: true
                        sourceSize.height: 72
                        source: thumbs.shown && thumbs.mode !== "continuous" ? thumbs.url(Math.round(clipItem.inUs)) : ""
                    }
                    Image {
                        visible: thumbs.mode === "headTail" && clipItem.width > thumbs.thumbWidth * 2 + 8
                        x: clipItem.width - width - 2
                        y: 16
                        height: thumbs.thumbHeight
                        width: thumbs.thumbWidth
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize.height: 72
                        source: visible ? "image://thumb/k" + thumbs.usAt(clipItem.width - 1) + "/" + encodeURIComponent(clipItem.path) : ""
                    }
                    Repeater {
                        model: thumbs.shown && thumbs.mode === "continuous" ? Math.max(0, Math.min(200, thumbs.last - thumbs.first)) : 0
                        Image {
                            required property int index
                            readonly property real leftX: (thumbs.first + index) * thumbs.thumbWidth
                            x: leftX
                            y: 16
                            height: thumbs.thumbHeight
                            width: Math.min(thumbs.thumbWidth, clipItem.width - leftX)
                            fillMode: Image.PreserveAspectCrop
                            horizontalAlignment: Image.AlignLeft
                            asynchronous: true
                            sourceSize.height: 72
                            // The frame at each thumbnail's left edge, on a coarse
                            // grid so zooming reuses cached frames.
                            // A keyframe ("k") is enough for a tile: one decode, shared
                            // by every tile and zoom level between two keyframes.
                            source: "image://thumb/k" + Math.round(thumbs.usAt(leftX) / 1e5) * 1e5 + "/" + encodeURIComponent(clipItem.path)
                        }
                    }
                }
                Rectangle {
            visible: !clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && clipItem.shownLabel < 0 && (typeof prefs === "undefined" || prefs.timelineWaveforms)
                    x: 1
                    y: clipItem.headerHeight
                    width: parent.width - 2
                    height: parent.height - clipItem.headerHeight - 1
                    color: clipItem.selected ? Style.audioLaneSelected : Style.audioLane
                }
                // Audacity's Spectrogram view in place of the waveform, or above it
                // in Multi-view.
                Spectrogram {
                    id: spectro
                    readonly property string view: typeof prefs === "undefined" ? "waveform" : prefs.timelineAudioView
            visible: view !== "waveform" && !clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && (typeof prefs === "undefined" || prefs.timelineWaveforms)
                    x: clipItem.visLeft
                    y: clipItem.headerHeight
                    width: clipItem.visRight - clipItem.visLeft
                    height: (clipItem.height - clipItem.headerHeight - 2) / (view === "multi" ? 2 : 1)
                    path: visible ? clipItem.path : ""
                    startUs: clipItem.inUs + clipItem.visLeft / panel.ppf * clipItem.usPerFrame * clipItem.speed
                    endUs: clipItem.inUs + clipItem.visRight / panel.ppf * clipItem.usPerFrame * clipItem.speed
                    scale: typeof prefs === "undefined" ? "log" : prefs.spectrogramScale
                    scheme: typeof prefs === "undefined" ? "color" : prefs.spectrogramScheme
                    gainDb: typeof prefs === "undefined" ? 20 : prefs.spectrogramGain
                    rangeDb: typeof prefs === "undefined" ? 80 : prefs.spectrogramRange
                    minHz: typeof prefs === "undefined" ? 50 : prefs.spectrogramMinHz
                    maxHz: typeof prefs === "undefined" ? 16000 : prefs.spectrogramMaxHz
                    fftSize: typeof prefs === "undefined" ? 2048 : prefs.spectrogramSize
                }
                Repeater {
                    // One lane for the whole clip, or left and right.
                    model: clipItem.splitChannels ? 2 : 1
                    Waveform {
                        id: wave
                        required property int index
                        readonly property bool multiView: spectro.view === "multi"
                        readonly property real laneTop: multiView ? spectro.height : 0
                        readonly property real laneHeight: (clipItem.height - clipItem.headerHeight - 2 - laneTop) / (clipItem.splitChannels ? 2 : 1)
                visible: spectro.view !== "spectrogram" && !clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && (typeof prefs === "undefined" || prefs.timelineWaveforms)
                        x: clipItem.visLeft
                        y: clipItem.headerHeight + laneTop + index * laneHeight
                        width: clipItem.visRight - clipItem.visLeft
                        height: laneHeight - (clipItem.splitChannels && index === 0 ? 1 : 0)
                        // Swapped channels show the source's right on the left lane.
                        channel: !clipItem.splitChannels ? -1 : clipItem.channelMode === 4 ? 1 - index : index
                        path: clipItem.isVideo || clipItem.kind !== "media" ? "" : clipItem.path
                        startUs: clipItem.inUs + clipItem.visLeft / panel.ppf * clipItem.usPerFrame * clipItem.speed
                        endUs: clipItem.inUs + clipItem.visRight / panel.ppf * clipItem.usPerFrame * clipItem.speed
                        // Dynamic Waveforms follow the clip's volume.
                        gain: typeof prefs === "undefined" || prefs.timelineDynamicWaveforms ? Math.pow(10, clipItem.volume / 20) : 1
                        rectified: typeof prefs === "undefined" || prefs.timelineRectified
                        logarithmic: typeof prefs === "undefined" || prefs.timelineLogWaveforms
                        showClipping: typeof prefs === "undefined" || prefs.timelineShowClipping
                        // On a labeled clip the waveform is a light tint of the label.
                        // Audio Waveforms Use Label Color (the timeline's menu).
                        color: clipItem.selected && clipItem.audioLook ? "#d4d4d4"
                             : clipItem.shownLabel >= 0 && (typeof prefs === "undefined" || prefs.timelineWaveformLabelColor !== false) ? clipItem.audioTint
                             : clipItem.shownLabel >= 0 ? "#bdbdbd"
                             : clipItem.selected ? Style.waveformSelected : Style.waveform
                    // The lane's channel, in the corner, with a line between the two.
                    Rectangle {
                        visible: clipItem.splitChannels && wave.index === 0
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: -1
                        x: -wave.x
                        width: clipItem.width
                        height: 1
                        color: Qt.rgba(1, 1, 1, 0.28)
                    }
                    Rectangle {
                        visible: clipItem.splitChannels && (!clipItem.hasPrefs || prefs.timelineChannelLabels)
                        x: 2 // the lane starts at the clip's visible left edge
                        y: wave.height - height - 2
                        width: 12
                        height: 12
                        radius: 2
                        color: Qt.rgba(0, 0, 0, 0.45)
                        Text {
                            anchors.centerIn: parent
                            text: wave.index === 0 ? "L" : "R"
                            color: "white"
                            font.family: Style.font
                            font.pixelSize: Style.small - 1
                            font.weight: Font.DemiBold
                        }
                    }
                }
                }
                Row {
                    x: clipItem.visLeft + 5
                    y: 1
                    spacing: 4
                    visible: clipItem.showHeader
                    Item { width: 1; height: 1 }
                    // Out of sync: frames this side has slipped from its linked partner.
                    Rectangle {
                        visible: clipItem.syncOffset !== 0 && (typeof prefs === "undefined" || prefs.timelineOutOfSync)
                        anchors.verticalCenter: parent.verticalCenter
                        width: syncText.implicitWidth + 6
                        height: 12
                        radius: 2
                        color: "#c8322a"
                        Text {
                            id: syncText
                            anchors.centerIn: parent
                            text: (clipItem.syncOffset > 0 ? "+" : "") + clipItem.syncOffset
                            color: "white"
                            font.pixelSize: 9
                            font.bold: true
                            font.features: { "tnum": 1 }
                        }
                    }
                    Text {
                        id: clipName
                        // The audio clip's name sits on a tab of its label colour.
                        leftPadding: clipItem.audioLook ? 5 : 0
                        rightPadding: clipItem.audioLook ? 6 : 0
                        Rectangle {
                            visible: clipItem.audioLook && parent.visible && parent.text !== ""
                            z: -1
                            y: -1
                            width: Math.min(parent.width, parent.implicitWidth)
                            height: parent.height + 1
                            radius: 2
                            color: clipItem.audioTint
                        }
                        text: (typeof prefs !== "undefined" && prefs.timelineSourceNames ? clipItem.sourceName : clipItem.name)
                              + (clipItem.kind === "media" && clipItem.link !== 0 ? (clipItem.isVideo ? " [V]" : " [A]") : "")
                              + (Math.abs(clipItem.speed - 1) > 1e-6 || clipItem.reverse
                                 ? " [" + (clipItem.reverse ? "-" : "") + Math.round(clipItem.speed * 100) + "%]" : "")
                              + (clipItem.ixmlName !== "" ? " · " + clipItem.ixmlName : "")
                        color: clipItem.audioLook ? "#101410" : "#f2f4f7"
                        font.pixelSize: Style.body
                        font.weight: Font.Medium
                // Linked clips have their names underlined, as in Premiere.
                font.underline: clipItem.link !== 0
                        width: Math.max(0, clipItem.visRight - clipItem.visLeft - 30 - (clipItem.syncOffset !== 0 ? 40 : 0))
                        visible: !clipItem.hasPrefs || (clipItem.isVideo || clipItem.kind !== "media" ? prefs.timelineShowNames : prefs.timelineAudioNames)
                        elide: Text.ElideRight
                    }
                }

                // The badges at the clip's top right, each behind its Timeline
                // Display Settings toggle: proxy, Essential Sound type, fx.
                Row {
                    id: badges
                    visible: clipItem.showHeader && clipItem.visRight - clipItem.visLeft > 34
                    x: clipItem.visRight - width - 5
                    y: 2
                    height: 11
                    spacing: 4
                    // A proxy is attached: Premiere's small "P" tag.
                    Rectangle {
                        objectName: "proxyBadge"
                        visible: clipItem.hasPrefs && prefs.timelineProxyBadges && clipItem.kind === "media"
                                 && clipItem.visRight - clipItem.visLeft > 74
                                 && (proxies.revision, proxies.proxyFile(clipItem.path) !== "")
                        width: 11
                        height: 11
                        radius: 2
                        color: Qt.rgba(1, 1, 1, 0.85)
                        Text {
                            anchors.centerIn: parent
                            text: "P"
                            font.family: Style.font
                            font.pixelSize: 9
                            font.bold: true
                            color: "#1c1c1c"
                        }
                    }
                    // Essential Sound type (Dialogue, Music, SFX, Ambience), just left
                    // of the fx badge, as Premiere marks tagged clips.
                    Icon {
                        objectName: "soundBadge"
                        visible: clipItem.soundType !== "" && clipItem.visRight - clipItem.visLeft > 56
                                 && (!clipItem.hasPrefs || prefs.timelineSoundBadges)
                        anchors.verticalCenter: parent.verticalCenter
                        size: 13
                        name: ({ dialogue: "soundDialogue", music: "soundMusic", sfx: "soundSfx", ambience: "soundAmbience" })[clipItem.soundType] || ""
                        color: Qt.rgba(1, 1, 1, 0.85)
                    }
                    // The fx badge, as Premiere 25 draws it: a dim "fx" until an
                    // effect is applied, then lit (yellow on video, purple on audio),
                    // outlined while something is keyframed.
                    Rectangle {
                        id: fxBadge
                        objectName: "fxBadge"
                        visible: !clipItem.hasPrefs || prefs.timelineFxBadges
                        width: 15
                        height: 11
                        radius: 2
                // Grey: nothing changed; yellow: Motion, Opacity, Volume or
                // another fixed effect changed; purple: an effect applied;
                // green: both. A red underline: the master clip has effects.
                readonly property int lit: clipItem.fxState & 3
                color: ["transparent", "#e3c249", "#a687d8", "#5fc46a"][lit]
                        border.color: clipItem.keyframed ? "white" : "transparent"
                        Text {
                            anchors.centerIn: parent
                            text: "fx"
                            font.pixelSize: 10
                            font.italic: true
                            font.bold: true
                    color: fxBadge.lit ? "#1c1c1c" : Qt.rgba(1, 1, 1, 0.55)
                }
                Rectangle {
                    objectName: "fxMasterLine"
                    visible: (clipItem.fxState & 4) !== 0
                    anchors.top: parent.bottom
                    width: parent.width
                    height: 2
                    color: "#e0473d"
                        }
                    }
                }

        Text {
            objectName: "offlineText"
            visible: clipItem.offline && clipItem.visRight - clipItem.visLeft > 60 && clipItem.height > 24
            x: clipItem.visLeft + (clipItem.visRight - clipItem.visLeft - width) / 2
            y: clipItem.headerHeight + (parent.height - clipItem.headerHeight - height) / 2
            text: qsTr("Media Offline")
            color: "white"
            font.family: Style.font
            font.pixelSize: Style.small
            font.bold: true
        }
        // Media ends: a corner triangle where the clip reaches the media's
        // first or last frame, so there's nothing more to trim out to. A
        // square turned 45 degrees on the corner, cut by the body's clip.
        Rectangle {
            objectName: "mediaStartMark"
            visible: clipItem.atMediaStart && clipItem.width > 16
            x: -5
            y: -5
            width: 10
            height: 10
            rotation: 45
            color: Qt.rgba(1, 1, 1, 0.7)
        }
        Rectangle {
            objectName: "mediaEndMark"
            visible: clipItem.atMediaEnd && clipItem.width > 16
            x: parent.width - 5
            y: -5
            width: 10
            height: 10
            rotation: 45
            color: Qt.rgba(1, 1, 1, 0.7)
        }
                // Duplicate frame markers: a colored stripe along the bottom where
                // another clip shows the same source frames.
                Repeater {
                    model: typeof prefs !== "undefined" && prefs.timelineDuplicateFrames ? clipItem.duplicates : []
                    Rectangle {
                        required property var modelData
                        x: modelData.from * clipItem.width
                        width: Math.max(2, (modelData.to - modelData.from) * clipItem.width)
                        y: parent.height - 5
                        height: 4
                        color: ["#e04f4f", "#4fb0e0", "#e0c34f", "#7ed05a", "#c45ae0", "#e08a4f", "#4fe0c0", "#e04fa6", "#8f8fe0", "#c0e04f"][modelData.color % 10]
                    }
                }
                // Clip markers, on the media: a small flag at the top.
                Repeater {
                    model: typeof prefs === "undefined" || prefs.timelineClipMarkers ? clipItem.clipMarkers : []
                    Item {
                        id: clipMarker
                        required property var modelData
                        x: modelData.x * clipItem.width - 4
                        y: 1
                        width: 8
                        height: 10
                        Rectangle { width: 8; height: 6; color: Style.markerColor(clipMarker.modelData.color) }
                        Rectangle { x: 3.5; y: 6; width: 1; height: 4; color: Style.markerColor(clipMarker.modelData.color) }
                        MouseArea {
                            id: clipMarkerMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: (event) => {
                                if (event.button === Qt.RightButton) {
                                    // Premiere's clip marker menu, made on first use.
                                    clipItem.markerMenuFrame = clipMarker.modelData.frame
                                    clipItem.markerMenuAt = Math.round(clipItem.start + clipMarker.modelData.x * clipItem.length)
                                    clipMarkerMenuLoader.active = true
                                    clipMarkerMenuLoader.item.popup()
                                } else {
                                    program.seek(Math.round(clipItem.start + clipMarker.modelData.x * clipItem.length))
                                }
                            }
                        }
                        Loader {
                            active: clipMarkerMouse.containsMouse
                            sourceComponent: PTip {
                                visible: clipMarkerMouse.containsMouse
                                // Name, time and comment, as Premiere's marker tooltip.
                                text: (clipMarker.modelData.name || qsTr("Clip Marker")) + "  "
                                      + timeline.timecode(Math.round(clipItem.start + clipMarker.modelData.x * clipItem.length))
                                      + (clipMarker.modelData.comment ? "\n" + clipMarker.modelData.comment : "")
                            }
                        }
                    }
                }
                }
            }
        }
    }

    // A through edit at the head: a cut where the media plays straight on,
    // drawn as Premiere's dotted line with a pair of small triangles.
    Item {
        visible: clipItem.throughEdit && typeof prefs !== "undefined" && prefs.timelineThroughEdits
        x: -1
        width: 2
        height: parent.height
        z: 6
        Column {
            y: 2
            spacing: 2
            Repeater {
                model: Math.max(0, Math.floor((clipItem.height - 4) / 4))
                Rectangle { width: 2; height: 2; color: "white" }
            }
        }
        Text { x: -5; y: clipItem.height / 2 - 6; text: "◀"; color: "white"; font.pixelSize: 7 }
        Text { x: 2; y: clipItem.height / 2 - 6; text: "▶"; color: "white"; font.pixelSize: 7 }

    }

    MouseArea {
        id: bodyMouse
        anchors.fill: parent
        enabled: Ui.tool !== "hand"
        hoverEnabled: true
        preventStealing: true
        // Slip and Slide get drawn cursors (TrimCursors), so the shape is
        // set from a function rather than bound.
        readonly property string cursorTool: Ui.tool
        // The tools' own drawn pointers: blade, pen, magnifier, track select.
        readonly property var drawnCursors: ({ slip: "slip", slide: "slide", razor: "razor", pen: "pen", zoom: "zoomIn",
                                               trackForward: "trackForward", trackBackward: "trackBackward" })
        function applyCursor() {
            const drawn = drawnCursors[cursorTool]
            if (drawn && typeof trimCursors !== "undefined")
                trimCursors.apply(bodyMouse, drawn, false)
            else
                cursorShape = cursorTool === "spectralRepair" ? Qt.CrossCursor : Qt.ArrowCursor
        }
        onCursorToolChanged: applyCursor()
        Component.onCompleted: applyCursor()
        property point pressAt
        property bool dragging: false
        property point penFrom
        acceptedButtons: Qt.LeftButton | Qt.RightButton

        // A clip marker's flag under the pointer: the flags sit in the body,
        // under this area, so their clicks are taken here.
        // The clip marker being dragged (its source frame), or -1.
        property real markerDrag: -1
        property bool markerMoved: false
        function markerAt(x, y) {
            if (y > 12 || !(typeof prefs === "undefined" || prefs.timelineClipMarkers))
                return null
            for (const m of clipItem.clipMarkers)
                if (Math.abs(x - m.x * clipItem.width) <= 5)
                    return m
            return null
        }
        onPressed: (event) => {
            Ui.selectedTransition = null
            const marker = Ui.tool === "select" ? markerAt(event.x, event.y) : null
            if (marker) {
                const at = Math.round(clipItem.start + marker.x * clipItem.length)
                if (event.button === Qt.RightButton) {
                    clipItem.markerMenuFrame = marker.frame
                    clipItem.markerMenuAt = at
                    clipMarkerMenuLoader.active = true
                    clipMarkerMenuLoader.item.popup()
                } else {
                    program.seek(at)
                    // A drag from here moves the marker.
                    markerDrag = marker.frame
                    markerMoved = false
                    pressAt = mapToItem(clipItem.parent, event.x, event.y)
                }
                return
            }
            if (event.button === Qt.RightButton) {
                Ui.activePanel = "timeline"
                if (!clipItem.selected)
                    timeline.select(clipItem.clipId, false)
                panel.openClipMenu(clipItem.clipId, clipItem.syncOffset)
                return
            }
            Ui.activePanel = "timeline"
            Ui.activeMonitor = "program"
            pressAt = mapToItem(clipItem.parent, event.x, event.y)
            dragging = false
            const shift = (event.modifiers & Qt.ShiftModifier) !== 0
            if (Ui.tool === "razor") {
                const frame = panel.razorFrame(pressAt.x)
                if (shift) {
                    timeline.clearSelection()
                    timeline.splitAt(frame)
                } else if (event.modifiers & Qt.AltModifier) {
                    // Alt: only the clicked side of a linked pair, as in Premiere.
                    timeline.splitClipOnly(clipItem.clipId, frame)
                } else {
                    timeline.splitClip(clipItem.clipId, frame)
                }
                return
            }
            // Track Select picks everything forward (or back) of the click,
            // then drags it all, as in Premiere.
            if (Ui.tool === "trackForward" || Ui.tool === "trackBackward") {
                if (Ui.tool === "trackForward")
                    timeline.selectForward(clipItem.start, shift ? -1 : clipItem.track)
                else
                    timeline.selectBackward(clipItem.start + clipItem.length, shift ? -1 : clipItem.track)
                panel.dragIds = timeline.dragGroup(clipItem.clipId)
                panel.dragVideo = clipItem.isVideo
                return
            }
            if (Ui.tool === "zoom") {
                panel.zoomBy((event.modifiers & Qt.AltModifier) ? 1 / 1.6 : 1.6, pressAt.x - panel.viewLeft)
                return
            }
            if (Ui.tool === "pen" || Ui.tool === "spectralRepair") {
                // Pen: a click adds a key; a drag marquees keys. Spectral
                // Repair: a drag marks the area to refill (released below).
                penFrom = Qt.point(event.x, event.y)
                return
            }
            // A click on the clip itself lets go of picked rubber-band keys
            // and edit points.
            if (Ui.selectedKeys.some(k => k.band))
                Ui.selectedKeys = []
            Ui.selectedEdits = []
            // Alt-click picks one side of a linked or grouped clip, as in Premiere.
            if (event.modifiers & Qt.AltModifier)
                timeline.selectSingle(clipItem.clipId, shift)
            else if (!clipItem.selected || shift)
                timeline.select(clipItem.clipId, shift)
            panel.dragIds = timeline.dragGroup(clipItem.clipId)
            panel.dragVideo = clipItem.isVideo
            // Ctrl+Alt held as the drag starts: a rearrange edit.
            panel.dragRearrange = (event.modifiers & Qt.ControlModifier) !== 0 && (event.modifiers & Qt.AltModifier) !== 0
        }
        onPositionChanged: (event) => {
            const p = mapToItem(clipItem.parent, event.x, event.y)
            if (Ui.tool === "razor")
                panel.razorX = panel.razorFrame(p.x) * panel.ppf
            if (!pressed || Ui.tool === "razor")
                return
            if (markerDrag >= 0) {
                if (!markerMoved && Math.abs(p.x - pressAt.x) < 3)
                    return
                if (!markerMoved) {
                    markerMoved = true
                    timeline.beginGesture()
                }
                // An edit only when the frame under the pointer changes.
                const to = Math.round(p.x / panel.ppf)
                const moved = timeline.moveClipMarker(clipItem.clipId, markerDrag, to)
                if (moved >= 0)
                    markerDrag = moved
                panel.hint = timeline.timecode(Math.max(clipItem.start, Math.min(clipItem.start + clipItem.length - 1, to)))
                return
            }
            const dx = p.x - pressAt.x, dy = p.y - pressAt.y
            if (!dragging && Math.abs(dx) < 4 && Math.abs(dy) < 4)
                return
            dragging = true
            if (Ui.tool === "spectralRepair") {
                // The area stays inside the spectrogram.
                const spectro = bodyContent.item ? bodyContent.item.spectrogram : null
                if (!spectro || !spectro.visible || clipItem.isVideo)
                    return
                const top = spectro.mapToItem(bodyMouse, 0, 0).y, bottom = top + spectro.height
                const y0 = Math.max(top, Math.min(bottom, penFrom.y)), y1 = Math.max(top, Math.min(bottom, event.y))
                penMarquee.visible = true
                penMarquee.x = Math.max(0, Math.min(penFrom.x, event.x))
                penMarquee.width = Math.min(width, Math.max(penFrom.x, event.x)) - penMarquee.x
                penMarquee.y = Math.min(y0, y1)
                penMarquee.height = Math.abs(y1 - y0)
                return
            }
            if (Ui.tool === "pen") {
                penMarquee.visible = true
                penMarquee.x = Math.min(penFrom.x, event.x)
                penMarquee.y = Math.min(penFrom.y, event.y)
                penMarquee.width = Math.abs(event.x - penFrom.x)
                penMarquee.height = Math.abs(event.y - penFrom.y)
                return
            }
            if (Ui.tool === "slide") {
                const f = Math.round(dx / panel.ppf)
                panel.dragMode = "slide"
                panel.dragFrames = f
                Ui.slipPreview = { clipId: clipItem.clipId, frames: f, slide: true }
                panel.showHint(qsTr("Slide %1").arg(panel.signedTimecode(f)), clipItem, event.x, event.y)
                return
            }
            if (Ui.tool === "slip") {
                // A clip that already uses all of its media has nothing to slip.
                if (clipItem.sourceFrames > 0 && clipItem.sourceFrames - clipItem.length <= 0) {
                    panel.showHint(qsTr("Can't slip: the clip already uses all of its media. Trim it first."), clipItem, event.x, event.y)
                    return
                }
                const f = Math.max(-clipItem.inPoint, Math.min(clipItem.sourceFrames - clipItem.inPoint - clipItem.length, -Math.round(dx / panel.ppf)))
                panel.dragMode = "slip"
                panel.dragFrames = f
                Ui.slipPreview = { clipId: clipItem.clipId, frames: f, slide: false }
                panel.showHint(qsTr("Slip %1 · In %2").arg(panel.signedTimecode(f)).arg(timeline.timecode(clipItem.inPoint + f)), clipItem, event.x, event.y)
                return
            }
            if (Ui.tool !== "select" && Ui.tool !== "trackForward" && Ui.tool !== "trackBackward")
                return
            let f = Math.round(dx / panel.ppf)
            if (Ui.snapping) {
                const snappedStart = panel.snap(clipItem.start + f, panel.dragIds)
                if (snappedStart !== clipItem.start + f)
                    f = snappedStart - clipItem.start
                else
                    f = panel.snap(clipItem.start + clipItem.length + f, panel.dragIds) - clipItem.start - clipItem.length
            }
            // Shift locks the drag to one axis: mostly sideways pins the
            // clips to their tracks, mostly up or down keeps their time and
            // moves them between tracks.
            const shifted = (event.modifiers & Qt.ShiftModifier) !== 0
            const upDown = shifted && Math.abs(dy) > Math.abs(dx)
            if (upDown)
                f = 0
            f = Math.max(f, -clipItem.start)
            panel.dragMode = "move"
            panel.dragFrames = f
            // Premiere's modifiers while dragging: Alt duplicates, Ctrl
            // inserts; Ctrl+Alt from the start rearranges (extract, then
            // insert: dropped past a neighbor, the two swap).
            panel.dragCopy = !panel.dragRearrange && (event.modifiers & Qt.AltModifier) !== 0
            panel.dragInsert = panel.dragRearrange || (event.modifiers & Qt.ControlModifier) !== 0
            const pinned = shifted && !upDown
            // Rows can differ in height, so find the row under the clip's middle.
            panel.dragRows = pinned ? 0 : panel.rowAt(panel.rowY(clipItem.row) + panel.heightOf(clipItem.row) / 2 + dy) - clipItem.row
            // Past the top video track (or the bottom audio one): a new track.
            if (!pinned && !panel.dragInsert && !panel.dragCopy)
                panel.followDragEdge(p.y)
            const zone = pinned || panel.dragInsert || panel.dragCopy ? 0 : panel.newTrackZone(p.y)
            panel.dragZone = zone === (clipItem.isVideo ? 1 : 2) ? zone : 0
            Ui.statusHint = panel.dragRearrange ? qsTr("Rearrange: extract the clip and insert it here; drop past a neighbor to swap them.")
                          : panel.dragCopy && panel.dragInsert ? qsTr("Duplicate and insert clip. Use Shift to pin to a track.")
                          : panel.dragCopy ? qsTr("Duplicate clip. Use Shift to pin to a track.")
                          : panel.dragInsert ? qsTr("Insert clip, shifting clips after it. Use Shift to pin to a track, Alt to duplicate.")
                          : qsTr("Use Shift, Alt, and Ctrl for other options.")
            panel.showHint(panel.signedTimecode(f), clipItem, event.x, event.y)
        }
        onReleased: (event) => {
            if (event.button === Qt.RightButton)
                return
            if (markerDrag >= 0) {
                if (markerMoved)
                    timeline.endGesture()
                markerDrag = -1
                markerMoved = false
                panel.hint = ""
                return
            }
            if (Ui.tool === "spectralRepair") {
                const shown = penMarquee.visible && penMarquee.width > 2 && penMarquee.height > 2
                penMarquee.visible = false
                if (clipItem.isVideo)
                    return
                const spectro = bodyContent.item ? bodyContent.item.spectrogram : null
                if (!spectro || !spectro.visible) {
                    Ui.toast(qsTr("Spectral Repair works on the spectrogram: set the audio view to Spectrogram or Multi-view."))
                    return
                }
                if (!shown)
                    return
                const r = mapToItem(spectro, penMarquee.x, penMarquee.y)
                const secOf = x => x / panel.ppf * clipItem.usPerFrame / 1e6
                const options = { fromSec: secOf(penMarquee.x), toSec: secOf(penMarquee.x + penMarquee.width),
                                  lowHz: spectro.hzAt(r.y + penMarquee.height), highHz: spectro.hzAt(r.y) }
                const base = typeof project !== "undefined" && project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/"))
                           : typeof prefs !== "undefined" ? prefs.cacheDirectory : ""
                if (!clipOps.processAudioLater([clipItem.clipId], "spectralRepair", options, base + "/Processed Audio", qsTr("Spectral Repair")))
                    Ui.toast(qsTr("Wait for %1 to finish.").arg(clipOps.task))
                return
            }
            if (Ui.tool === "pen") {
                if (dragging) {
                    // The Pen's marquee picks the rubber-band keys inside it
                    // (Shift adds to what's picked).
                    const r = mapToItem(rubber, penMarquee.x, penMarquee.y)
                    const picked = rubber.keys.filter(k => {
                        const kx = k.x * rubber.width, ky = (1 - k.y) * rubber.height
                        return kx >= r.x && kx <= r.x + penMarquee.width && ky >= r.y && ky <= r.y + penMarquee.height
                    }).map(k => rubber.entry(k))
                    const keep = (event.modifiers & Qt.ShiftModifier) ? Ui.selectedKeys.filter(k => k.band) : []
                    Ui.selectedKeys = keep.concat(picked)
                } else {
                    panel.addBandKey(clipItem, pressAt.x, event.y)
                }
                penMarquee.visible = false
                dragging = false
                return
            }
            if (dragging) {
                const mode = panel.dragMode, ids = panel.dragIds, frames = panel.dragFrames, rows = panel.dragRows
                const copy = panel.dragCopy, insert = panel.dragInsert, zone = panel.dragZone, rearrange = panel.dragRearrange
                panel.resetDrag()
                if (mode === "move" && rearrange)
                    timeline.rearrangeClips(ids, frames, rows)
                else if (mode === "move" && zone > 0)
                    panel.moveToNewTrack(ids, frames, clipItem.row, clipItem.isVideo)
                else if (mode === "move" && insert)
                    timeline.insertMoveClips(ids, frames, rows, copy)
                else if (mode === "move" && copy && (frames !== 0 || rows !== 0))
                    timeline.duplicateClips(ids, frames, rows)
                else if (mode === "move" && (frames !== 0 || rows !== 0))
                    timeline.moveClips(ids, frames, rows)
                else if (mode === "slip" && frames !== 0)
                    timeline.slipClips(ids, frames)
                else if (mode === "slide" && frames !== 0)
                    timeline.slideClip(clipItem.clipId, frames)
            } else {
                panel.resetDrag()
                if (Ui.tool === "select" && !(event.modifiers & Qt.ShiftModifier) && timeline.selection.length > timeline.dragGroup(clipItem.clipId).length)
                    timeline.select(clipItem.clipId, false)
            }
            dragging = false
        }
        onCanceled: { panel.resetDrag(); dragging = false }
        onExited: {
            if (Ui.tool === "razor")
                panel.razorX = -1
            if (!pressed)
                Ui.statusHint = ""
        }
        onEntered: if (Ui.tool === "select") Ui.statusHint = qsTr("Click to select, or drag to move clip. Use Shift, Alt, and Ctrl for other options.")
        onDoubleClicked: (mouse) => {
            // A clip marker's flag: its Marker dialog.
            const marker = Ui.tool === "select" ? markerAt(mouse.x, mouse.y) : null
            if (marker) {
                Ui.clipMarkerEditRequested(clipItem.clipId, marker.frame)
                return
            }
            if (clipItem.kind === "leader") {
                Ui.leaderEditRequested(clipItem.clipId)
                return
            }
            // A nest opens in the timeline; with Ctrl, in the Source monitor.
            if (clipItem.kind === "sequence" && !(mouse.modifiers & Qt.ControlModifier)) {
                timeline.openSequence(parseInt(String(clipItem.path).substring(11)))
                return
            }
            win.openClipInSource(clipItem.clipId)
        }
    }

    // Hovering a clip: its name, start, end and duration, as Premiere's
    // tooltip has them; audio adds its loudness, measured once in the
    // background (clipOps.clipLoudness) and cached.
    property int loudnessRevision: 0
    Connections {
        target: bodyMouse.containsMouse && !clipItem.isVideo ? clipOps : null
        function onLoudnessMeasured() { ++clipItem.loudnessRevision }
    }
    function tipText() {
        let text = clipItem.name + "\n" + qsTr("Start: %1").arg(timeline.timecode(clipItem.start))
                 + "\n" + qsTr("End: %1").arg(timeline.timecode(clipItem.start + clipItem.length))
                 + "\n" + qsTr("Duration: %1").arg(timeline.timecode(clipItem.length))
        if (!clipItem.isVideo) {
            clipItem.loudnessRevision
            const l = clipOps.clipLoudness(clipItem.clipId)
            text += "\n" + (l.lufs === undefined ? qsTr("Loudness: measuring…")
                    : l.lufs <= -119 ? qsTr("Loudness: silent")
                    : qsTr("Loudness: %1 LUFS, peak %2 dBTP").arg(l.lufs.toFixed(1)).arg(l.truePeakDb.toFixed(1)))
        }
        return text
    }
    // Made on hover, not with every clip.
    Loader {
        active: bodyMouse.containsMouse
        sourceComponent: PTip {
            objectName: "clipTip"
            visible: bodyMouse.containsMouse && !bodyMouse.pressed && !bodyMouse.dragging && Ui.tool === "select"
            text: visible ? clipItem.tipText() : ""
        }
    }

    // Rubber band: opacity for video, volume for audio. Drag the line to set
    // the level; Ctrl-click (or the Pen tool) adds a keyframe; keys drag in
    // time and value.
    Item {
        id: rubber
        x: 0
        y: 14
        width: parent.width
        height: parent.height - 16
        // Show Video/Audio Keyframes, or a tall track; the header's keyframe
        // button can hide them or show the track's own instead.
        visible: ((typeof prefs !== "undefined" && (clipItem.isVideo ? prefs.timelineBands : prefs.timelineAudioBands)) || clipItem.height >= 60
                  || clipItem.trackInfo.keyframes === "timeRemap")
                 && clipItem.height >= 26 && clipItem.kind !== "adjustment"
                 && clipItem.trackInfo.keyframes !== "none" && clipItem.trackInfo.keyframes !== "track" && clipItem.trackInfo.keyframes !== "trackPan"
        z: 5
        readonly property var keys: clipItem.band && clipItem.band.keys ? clipItem.band.keys : []
        // The key right-clicked, and its menu (one per clip, on first use).
        property var menuKey: null
        Loader {
            id: bandKeyMenuLoader
            active: false
            sourceComponent: PMenu {
                id: bandKeyMenu
                objectName: "bandKeyMenu"
                // The picked band keys of this clip (the clicked one among them).
                readonly property var targets: Ui.selectedKeys.filter(k => k.band && k.clipId === clipItem.clipId)
                function set(kind) {
                    timeline.beginGesture()
                    for (const k of targets)
                        timeline.setKeyInterpolation(clipItem.clipId, clipItem.band.effect, clipItem.band.key, k.frame, kind)
                    timeline.endGesture()
                }
                readonly property int current: rubber.menuKey ? rubber.menuKey.interpolation : -1
                PMenuItem { text: qsTr("Linear"); checkable: true; checked: bandKeyMenu.current === 0; onTriggered: bandKeyMenu.set(0) }
                PMenuItem { text: qsTr("Bezier"); checkable: true; checked: bandKeyMenu.current === 2; onTriggered: bandKeyMenu.set(2) }
                PMenuItem { text: qsTr("Auto Bezier"); checkable: true; checked: bandKeyMenu.current === 5; onTriggered: bandKeyMenu.set(5) }
                PMenuItem { text: qsTr("Continuous Bezier"); checkable: true; checked: bandKeyMenu.current === 6; onTriggered: bandKeyMenu.set(6) }
                PMenuItem { text: qsTr("Hold"); checkable: true; checked: bandKeyMenu.current === 1; onTriggered: bandKeyMenu.set(1) }
                PMenuSeparator {}
                PMenuItem { text: qsTr("Ease In"); checkable: true; checked: bandKeyMenu.current === 3; onTriggered: bandKeyMenu.set(3) }
                PMenuItem { text: qsTr("Ease Out"); checkable: true; checked: bandKeyMenu.current === 4; onTriggered: bandKeyMenu.set(4) }
                PMenuSeparator {}
                PMenuItem {
                    objectName: "bandKeyDelete"
                    text: qsTr("Delete")
                    onTriggered: timeline.deleteKeys(clipItem.clipId, bandKeyMenu.targets.map(k => ({ index: clipItem.band.effect, key: clipItem.band.key, frame: k.frame })))
                }
            }
        }
        readonly property real level: clipItem.band ? clipItem.band.level : 1
        // How far between two keys the value has come at t (0..1), by their
        // interpolation, as the picture moves: Hold stays, Linear goes
        // straight, the Beziers and eases curve out of (and into) a key.
        function shapeAt(a, b, t) {
            if (a.interpolation === 1)
                return 0
            const outCurved = a.interpolation >= 2, inCurved = b.interpolation >= 2
            if (!outCurved && !inCurved)
                return t
            if (outCurved && inCurved)
                return t * t * (3 - 2 * t)
            return outCurved ? 1 - (1 - t) * (1 - t) : t * t
        }
        function lineAt(fx) {
            if (keys.length === 0)
                return level
            if (fx <= keys[0].x)
                return keys[0].y
            for (let i = 0; i + 1 < keys.length; ++i)
                if (fx <= keys[i + 1].x) {
                    const t = (fx - keys[i].x) / Math.max(1e-6, keys[i + 1].x - keys[i].x)
                    return keys[i].y + (keys[i + 1].y - keys[i].y) * shapeAt(keys[i], keys[i + 1], t)
                }
            return keys[keys.length - 1].y
        }
        function repaint() { if (lineLoader.item) lineLoader.item.requestPaint() }
        // A band position as the value it stands for.
        function label(v) {
            const kind = clipItem.band ? clipItem.band.kind : ""
            if (kind === "speed")
                return Math.round(Math.pow(10, Math.max(0, Math.min(1, v)) * 3)) + "%"
            return clipItem.isVideo ? Math.round(v * 100) + "%" : (v * 75 - 60).toFixed(1) + " dB"
        }
        // A key as Ui.selectedKeys holds it.
        function entry(k) { return { clipId: clipItem.clipId, index: clipItem.band.effect, key: clipItem.band.key, frame: k.frame, band: true } }
        function picked(k) { return Ui.isKeySelected(clipItem.clipId, clipItem.band.effect, clipItem.band.key, k.frame) }
        // Picked keys being dragged together: shown moved until the release
        // makes it so (an edit mid-drag would rebuild the dots under the mouse).
        property bool grouping: false
        property real groupShift: 0  // frames
        property real groupDy: 0     // band units
        onKeysChanged: repaint()
        onLevelChanged: repaint()
        onWidthChanged: repaint()
        onHeightChanged: repaint()

        // Without keyframes the line is flat: a plain rectangle, which costs
        // nothing to move or stretch. A Canvas (a bitmap to reallocate and
        // repaint on every zoom step) only for clips that have keys.
        Rectangle {
            visible: rubber.keys.length === 0
            width: parent.width
            height: 1
            y: Math.round((1 - rubber.level) * parent.height)
            color: clipItem.isVideo ? "#e6fff5c8" : "#e6143c28"
        }
        Loader {
            id: lineLoader
            anchors.fill: parent
            active: rubber.visible && rubber.keys.length > 0
            sourceComponent: Component {
            Canvas {
            id: line
            Component.onCompleted: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                // White over the clip, as Premiere draws its rubber bands.
                ctx.strokeStyle = clipItem.isVideo ? "rgba(255,245,200,0.9)" : "rgba(255,255,255,0.9)"
                ctx.lineWidth = 1
                ctx.beginPath()
                const k = rubber.keys
                if (k.length === 0) {
                    const y = Math.round((1 - rubber.level) * height) + 0.5
                    ctx.moveTo(0, y)
                    ctx.lineTo(width, y)
                } else {
                    ctx.moveTo(0, (1 - k[0].y) * height)
                    ctx.lineTo(k[0].x * width, (1 - k[0].y) * height)
                    for (let i = 0; i + 1 < k.length; ++i) {
                        const a = k[i], b = k[i + 1]
                        if (a.interpolation === 1) {
                            // Hold: flat, then a step at the next key.
                            ctx.lineTo(b.x * width, (1 - a.y) * height)
                            ctx.lineTo(b.x * width, (1 - b.y) * height)
                            continue
                        }
                        const steps = a.interpolation === 0 && b.interpolation === 0 ? 1 : Math.max(2, Math.min(24, Math.round((b.x - a.x) * width / 6)))
                        for (let j = 1; j <= steps; ++j) {
                            const t = j / steps
                            ctx.lineTo((a.x + (b.x - a.x) * t) * width, (1 - (a.y + (b.y - a.y) * rubber.shapeAt(a, b, t))) * height)
                        }
                    }
                    ctx.lineTo(width, (1 - k[k.length - 1].y) * height)
                }
                ctx.stroke()
            }
            }
            }
        }
        // Whether the pointer is on the line, from a passive hover handler:
        // a hover-enabled mouse area over the whole clip kept the trim
        // edges, edit points and the clip body under it from seeing the
        // pointer, which broke them once the lines show by default.
        HoverHandler {
            id: bandHover
            // Off the line it sets no cursor, so the tool's cursor from the
            // clip body shows through.
            cursorShape: bandMouse.onLine ? (Ui.tool === "pen" || (point.modifiers & Qt.ControlModifier) ? Qt.CrossCursor : Qt.SizeVerCursor) : undefined
            onPointChanged: bandMouse.onLine = hovered && (Ui.tool === "select" || Ui.tool === "pen")
                                               && point.position.x > bandMouse.edgeZone && point.position.x < rubber.width - bandMouse.edgeZone
                                               && Math.abs(point.position.y - (1 - rubber.lineAt(point.position.x / rubber.width)) * rubber.height) < 4
            onHoveredChanged: if (!hovered) bandMouse.onLine = false
        }
        // On the line, its value under the pointer ("Volume: -3.0 dB"), as
        // Premiere's tooltip; made only while there.
        Loader {
            active: bandMouse.onLine && !bandMouse.pressed
            sourceComponent: PTip {
                objectName: "bandTip"
                visible: true
                delay: 300
                readonly property string what: clipItem.band && clipItem.band.kind === "speed" ? qsTr("Speed")
                                               : clipItem.isVideo ? qsTr("Opacity") : qsTr("Volume")
                text: what + ": " + rubber.label(rubber.lineAt(bandHover.point.position.x / Math.max(1, rubber.width)))
            }
        }
        MouseArea {
            id: bandMouse
            anchors.fill: parent
            preventStealing: true
            property bool onLine: false
            property real startY
            property real startLevel
            // The trim edges win near the clip's ends, as in Premiere: an
            // audio clip's 0 dB line runs through the middle of its edges.
            readonly property real edgeZone: Math.min(8, width / 4)
            function near(event) {
                return event.x > edgeZone && event.x < width - edgeZone
                       && Math.abs(event.y - (1 - rubber.lineAt(event.x / width)) * height) < 4
            }
            onPositionChanged: (event) => {
                if (!pressed)
                    return
                if (rubber.keys.length > 0)
                    return
                const value = Math.max(0, Math.min(1, startLevel - (event.y - startY) / height))
                timeline.setBand(clipItem.clipId, value, panel.frameAt(clipItem.x + event.x), false)
                const shown = rubber.label(value)
                panel.showHint(shown, rubber, event.x, event.y)
            }
            onPressed: (event) => {
                if (!((Ui.tool === "select" || Ui.tool === "pen") && near(event))) {
                    event.accepted = false
                    return
                }
                Ui.activePanel = "timeline"
                const frame = panel.frameAt(clipItem.x + event.x)
                if (Ui.tool === "pen" || (event.modifiers & Qt.ControlModifier)) {
                    timeline.setBand(clipItem.clipId, rubber.lineAt(event.x / width), frame, true)
                    return
                }
                startY = event.y
                startLevel = rubber.level
            }
            onReleased: panel.hint = ""
        }
        Repeater {
            model: rubber.keys
            Rectangle {
                id: dot
                objectName: "bandKey"
                required property var modelData
                readonly property bool shifted: rubber.grouping && picked
                x: (modelData.x + (shifted ? rubber.groupShift / Math.max(1, clipItem.length) : 0)) * rubber.width - 3.5
                y: (1 - Math.max(0, Math.min(1, modelData.y + (shifted ? rubber.groupDy : 0)))) * rubber.height - 3.5
                width: 7
                height: 7
                // Round for Bezier keys, square for linear and hold.
                radius: modelData.interpolation === 0 || modelData.interpolation === 1 ? 0 : 3.5
                rotation: modelData.interpolation === 0 ? 45 : 0
                readonly property bool picked: rubber.picked(modelData)
                color: dotMouse.pressed || picked ? Style.accent : "white"
                border.color: "#202020"
                MouseArea {
                    id: dotMouse
                    anchors.fill: parent
                    anchors.margins: -3
                    cursorShape: Qt.SizeAllCursor
                    preventStealing: true
                    property real fromFrame
                    property point press
                    property real startX
                    property real startY
                    // Picked keys moving together: where each started, where each is.
                    property var group: []
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onPressed: (event) => {
                        Ui.activePanel = "timeline"
                        // Right-click: Premiere's keyframe menu (interpolation,
                        // delete), on every picked key, made on first use.
                        if (event.button === Qt.RightButton) {
                            if (!dot.picked)
                                Ui.selectedKeys = [rubber.entry(dot.modelData)]
                            rubber.menuKey = dot.modelData
                            bandKeyMenuLoader.active = true
                            bandKeyMenuLoader.item.popup()
                            return
                        }
                        // Shift-click adds the key to the picked ones, or takes it out.
                        if (event.modifiers & Qt.ShiftModifier) {
                            const e = rubber.entry(dot.modelData)
                            Ui.selectedKeys = dot.picked ? Ui.selectedKeys.filter(k => !(k.band && k.clipId === e.clipId && Math.abs(k.frame - e.frame) < 0.5))
                                                         : Ui.selectedKeys.filter(k => k.band).concat([e])
                            group = []
                            return
                        }
                        if (!dot.picked)
                            Ui.selectedKeys = [rubber.entry(dot.modelData)]
                        group = rubber.keys.filter(k => rubber.picked(k)).map(k => ({ from: Math.round(k.frame), now: Math.round(k.frame), y: k.y }))
                        // Ctrl-click flips the key between Linear and Auto Bezier.
                        if (event.modifiers & Qt.ControlModifier) {
                            timeline.setKeyInterpolation(clipItem.clipId, clipItem.band.effect, clipItem.band.key, dot.modelData.frame,
                                                         dot.modelData.interpolation === 0 ? 5 : 0)
                            return
                        }
                        fromFrame = Math.round(dot.modelData.frame)
                        press = mapToItem(rubber, event.x, event.y)
                        startX = dot.modelData.x
                        startY = dot.modelData.y
                    }
                    onPositionChanged: (event) => {
                        if (!pressed || (event.modifiers & Qt.ControlModifier) || (event.modifiers & Qt.ShiftModifier))
                            return
                        const p = mapToItem(rubber, event.x, event.y)
                        if (group.length > 0) {
                            // Every picked key (or just this one) by the same time and level.
                            const df = Math.round((p.x - press.x) / rubber.width * clipItem.length)
                            const lo = clipItem.start, hi = clipItem.start + clipItem.length - 1
                            rubber.groupShift = Math.max(lo - Math.min(...group.map(g => g.from)), Math.min(hi - Math.max(...group.map(g => g.from)), df))
                            rubber.groupDy = -(p.y - press.y) / rubber.height
                            rubber.grouping = true
                            const level = Math.max(0, Math.min(1, dot.modelData.y + rubber.groupDy))
                            panel.showHint(panel.signedTimecode(rubber.groupShift) + "  "
                                           + rubber.label(level), rubber, p.x, p.y)
                        }
                    }
                    onReleased: {
                        panel.hint = ""
                        if (rubber.grouping) {
                            // The ones furthest along the way go first.
                            const shift = rubber.groupShift, dy = rubber.groupDy
                            const moves = group.slice().sort((a, b) => shift > 0 ? b.from - a.from : a.from - b.from)
                            rubber.grouping = false
                            rubber.groupShift = 0
                            rubber.groupDy = 0
                            // In the panel: the first move rebuilds this dot.
                            panel.moveBandKeys(clipItem.clipId, clipItem.band.effect, clipItem.band.key, moves, shift, dy)
                        } else if (group.length === 1) {
                            Ui.selectedKeys = [rubber.entry(dot.modelData)]
                        }
                    }
                }
            }
        }
    }
    // The Pen's marquee over the clip's rubber band.
    Rectangle {
        id: penMarquee
        visible: false
        z: 6
        color: Qt.rgba(1, 1, 1, 0.12)
        border.color: "white"
        border.width: 1
    }

    // Effects and transitions dragged from the Effects panel.
    DropArea {
        anchors.fill: parent
        keys: ["a1edit/effect"]
        onDropped: (drop) => {
            const effect = Ui.dragMedia
            if (!effect)
                return
            if (effect.isTextStyle) {
                // A text style from the bin: every text layer of the graphic takes it.
                const layers = (timeline.clip(clipItem.clipId).effects || []).filter(e => e.type === "text").map(e => e.index)
                if (layers.length > 0)
                    timeline.setLayerTextStyle(clipItem.clipId, layers, effect.styleId)
            } else if (effect.fromClip !== undefined) {
                // An effect dragged out of Effect Controls: a copy, keys and all.
                timeline.applyEffectsFrom(effect.fromClip, [effect.fromIndex], [clipItem.clipId])
            } else if (effect.transition) {
                const frame = clipItem.start + (drop.x < clipItem.width / 2 ? 0 : clipItem.length)
                timeline.applyTransitionToClip(clipItem.clipId, frame, effect.type,
                                               Ui.transitionFrames(effect.video))
            } else if (effect.look) {
                library.applyLook(effect.path, [clipItem.clipId])
                timeline.selectIds([clipItem.clipId])
                Ui.effectControlsRequested()
            } else if (effect.preset) {
                library.applyPreset(effect.path, [clipItem.clipId])
                timeline.selectIds([clipItem.clipId])
            } else {
                timeline.addEffect([clipItem.clipId], effect.type)
                timeline.selectIds([clipItem.clipId])
                Ui.effectControlsRequested()
            }
            drop.accept()
        }
    }

    component Edge: MouseArea {
        id: edge
        required property bool head
        width: Math.max(3, Math.min(9, clipItem.width / 3))
        height: parent.height
        enabled: Ui.tool === "select" || Ui.tool === "ripple" || Ui.tool === "roll" || Ui.tool === "rateStretch"
        hoverEnabled: true
        preventStealing: true
        // Premiere's trim cursors: red bracket, yellow for ripple, a double
        // bracket for roll; Rate Stretch keeps the plain resize arrow. Under
        // Slip and Slide the edges show that tool's cursor, and under any
        // other tool none, so a disabled edge never shows a trim bracket and
        // the clip body's cursor shows through.
        readonly property string cursorKind: Ui.tool === "ripple" || Ui.tool === "roll" || Ui.tool === "slip" || Ui.tool === "slide" ? Ui.tool
                                           : Ui.tool === "rateStretch" ? "stretch" : Ui.tool === "select" ? "trim" : "none"
        function applyCursor() {
            if (cursorKind === "none")
                cursorShape = undefined
            else if (typeof trimCursors === "undefined")
                cursorShape = Qt.SizeHorCursor
            else
                trimCursors.apply(edge, cursorKind, head)
        }
        onCursorKindChanged: applyCursor()
        Component.onCompleted: applyCursor()
        property real pressX
        onEntered: Ui.statusHint = Ui.tool === "select" ? qsTr("To trim, drag edge. Use Ctrl to ripple trim, Alt to trim one side of a linked clip.") : ""
        onExited: if (!pressed) Ui.statusHint = ""

        property bool moved: false
        onPressed: (event) => {
            Ui.activePanel = "timeline"
            // Shift-click adds an edit point; the clip selection stays.
            if (!clipItem.selected && !(event.modifiers & Qt.ShiftModifier))
                timeline.select(clipItem.clipId, false)
            moved = false
            pressX = mapToItem(clipItem.parent, event.x, 0).x
            panel.trimId = clipItem.clipId
            panel.trimHead = head
            panel.trimLink = clipItem.link
            panel.dragMode = Ui.tool === "select" ? edge.selectMode(event) : Ui.tool === "rateStretch" ? "stretch" : Ui.tool
            panel.dragFrames = 0
        }
        // The Selection tool trims; Ctrl makes it a ripple. With Trim's
        // "without modifier key" preference, the outer edge of a cut between
        // two clips rolls and the rest ripples.
        function selectMode(event) {
            if (event.modifiers & Qt.ControlModifier)
                return "ripple"
            if (typeof prefs === "undefined" || !prefs.trimNoModifier)
                return "trim"
            const joined = head ? clipItem.hasPrev : clipItem.hasNext
            const outer = head ? event.x < 3 : event.x > width - 3
            return joined && outer ? "roll" : "ripple"
        }
        onPositionChanged: (event) => {
            if (!pressed)
                return
            const x = mapToItem(clipItem.parent, event.x, 0).x
            if (!moved && Math.abs(x - pressX) < 3)
                return
            moved = true
            let d = Math.round((x - pressX) / panel.ppf)
            const point = head ? clipItem.start : clipItem.start + clipItem.length
            if (Ui.snapping)
                d = panel.snap(point + d, [clipItem.clipId]) - point
            if (panel.dragMode === "stretch")
                d = head ? Math.min(clipItem.length - 1, d) : Math.max(1 - clipItem.length, d)
            else
                d = head ? Math.max(-clipItem.inPoint, Math.min(clipItem.length - 1, d))
                         : Math.max(1 - clipItem.length, Math.min(clipItem.sourceFrames - clipItem.inPoint - clipItem.length, d))
            panel.dragFrames = d
            panel.trimPreview(clipItem, head, d)
            const label = panel.dragMode === "ripple" ? qsTr("Ripple") + " " : panel.dragMode === "roll" ? qsTr("Roll") + " "
                        : panel.dragMode === "stretch" ? qsTr("Rate Stretch %1%").arg(Math.round(clipItem.speed * clipItem.length / Math.max(1, clipItem.length + (head ? -d : d)) * 100)) + " " : ""
            // Premiere's readout: the change, then the clip's new duration.
            panel.showHint(label + panel.signedTimecode(d) + "  " + qsTr("Duration: %1").arg(timeline.timecode(clipItem.length + (head ? -d : d))),
                           clipItem, edge.x + event.x, event.y)
        }
        onReleased: (event) => {
            const d = panel.dragFrames, mode = panel.dragMode
            panel.resetDrag()
            panel.endTrimPreview()
            if (!moved) {
                edge.pickEdit(event)
                return
            }
            if (d === 0)
                return
            // A picked edit point dragged: every picked one trims with it.
            if (Ui.editMode(clipItem.clipId, head) !== "" && Ui.selectedEdits.length > 1) {
                Ui.trimSelectedEdits(d)
                return
            }
            if (mode === "roll")
                timeline.rollEdit(clipItem.clipId, head, d)
            else if (mode === "stretch")
                timeline.rateStretch(clipItem.clipId, head, d)
            else
                timeline.trimClip(clipItem.clipId, head, d, mode === "ripple")
        }
        onCanceled: { panel.resetDrag(); panel.endTrimPreview() }
        // A click on the edge picks the edit point, as Premiere's Selection
        // tool does: a red bracket to trim, yellow with Ctrl to ripple (the
        // Ripple and Rolling tools pick theirs). Shift adds or removes one;
        // a linked partner cut at the same frame comes too, unless Alt.
        function pickEdit(event) {
            if (Ui.tool === "rateStretch")
                return
            const mode = Ui.tool === "ripple" ? "ripple" : Ui.tool === "roll" ? "roll"
                       : (event.modifiers & Qt.ControlModifier) ? "ripple" : "trim"
            const frame = head ? clipItem.start : clipItem.start + clipItem.length
            let ids = [clipItem.clipId]
            if (timeline.linkedSelection && !(event.modifiers & Qt.AltModifier) && clipItem.link !== 0)
                for (const id of timeline.dragGroup(clipItem.clipId)) {
                    const c = timeline.clip(id)
                    if (id !== clipItem.clipId && c.link === clipItem.link && (head ? c.start : c.start + c.length) === frame)
                        ids.push(id)
                }
            const picked = ids.map(id => ({ clipId: id, head: head, mode: mode }))
            const same = (a, b) => a.clipId === b.clipId && a.head === b.head
            if (event.modifiers & Qt.ShiftModifier) {
                const had = Ui.editMode(clipItem.clipId, head) !== ""
                const rest = Ui.selectedEdits.filter(e => !picked.some(p => same(p, e)))
                Ui.selectedEdits = had ? rest : rest.concat(picked)
            } else {
                timeline.clearSelection()
                Ui.selectedEdits = picked
            }
        }

        Rectangle {
            visible: edge.containsMouse || edge.pressed
            anchors.fill: parent
            color: Qt.alpha(Style.accent, 0.6)
            radius: 1
        }
    }
    // The trim edges, brackets and fade handles are made only for clips
    // near the view, like the body's content: six mouse areas a clip.
    Loader {
        anchors.fill: parent
        active: clipItem.contentActive
        sourceComponent: Component {
            Item {
                Edge { head: true; anchors.left: parent.left }
                Edge { head: false; anchors.right: parent.right }
            }
        }
    }

    // A picked edit point: Premiere's bracket on the clip's edge, red to
    // trim or roll, yellow to ripple.
    component Bracket: Item {
        required property bool head
        readonly property string mode: Ui.editMode(clipItem.clipId, head)
        objectName: "editBracket"
        visible: mode !== ""
        x: head ? 0 : clipItem.width - width
        width: Math.max(3, Math.min(8, clipItem.width / 2))
        height: clipItem.height
        z: 32
        readonly property color tint: mode === "ripple" ? "#f2c230" : "#e5372c"
        Rectangle { x: parent.head ? 0 : parent.width - 3; width: 3; height: parent.height; color: parent.tint }
        Rectangle { width: parent.width; height: 3; color: parent.tint }
        Rectangle { y: parent.height - 3; width: parent.width; height: 3; color: parent.tint }
    }

    // Fade handles, as Premiere 24.5 added them: a small square at the
    // clip's top corners while the pointer is over it. Dragging one inward
    // fades the clip in (or out) with the default transition, as long as
    // the drag goes; a transition already there resizes from its own box.
    HoverHandler { id: clipHover }
    readonly property bool fadeHandlesOn: hasPrefs && (isVideo ? prefs.timelineVideoFades : prefs.timelineAudioFades)
                                         && kind !== "leader" && height >= 16 && !moving && !trimming && trackInfo.locked !== true
    component FadeHandle: Item {
        id: fade
        required property bool head
        readonly property real frames: head ? clipItem.transIn : clipItem.transOut
        readonly property string defaultType: clipItem.isVideo ? prefs.transitionVideoDefault : prefs.transitionAudioDefault
        property bool dragging: false
        objectName: head ? "fadeIn" : "fadeOut"
        // The part that doesn't move with zoom is worked out once per clip
        // (fadeHandlesOn): a zoom step then re-checks only the width here,
        // for both handles of every clip.
        visible: clipItem.fadeHandlesOn && (frames <= 0 || dragging) && clipItem.width >= 24
        // Drawn while the pointer is over the clip; the corner grabs either way.
        readonly property bool shown: clipHover.hovered || area.containsMouse || dragging
        z: 31
        width: 14
        height: 14
        // Rides the fade's inner edge while dragging.
        x: Math.max(0, Math.min(clipItem.width - width, head ? frames * panel.ppf : clipItem.width - width - frames * panel.ppf))
        y: 0
        Rectangle {
            x: fade.head ? 2 : parent.width - width - 2
            y: 2
            width: 8
            height: 8
            radius: 2
            opacity: fade.shown ? 1 : 0
            color: area.containsMouse || fade.dragging ? "white" : Qt.rgba(1, 1, 1, 0.8)
            border.color: Qt.rgba(0, 0, 0, 0.6)
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.SizeHorCursor
            preventStealing: true
            property real pressX
            property string type
            onPressed: (event) => {
                pressX = mapToItem(clipItem, event.x, 0).x
                fade.dragging = true
                type = fade.defaultType
                Ui.activePanel = "timeline"
            }
            onPositionChanged: (event) => {
                if (!pressed)
                    return
                const at = mapToItem(clipItem, event.x, 0).x
                const dx = fade.head ? at - pressX : pressX - at
                const frames = Math.max(0, Math.min(clipItem.length, Math.round(dx / panel.ppf)))
                const now = fade.head ? clipItem.transIn : clipItem.transOut
                if (frames !== now)
                    timeline.setClipTransition(clipItem.clipId, fade.head, frames, frames > 0 ? type : "")
                panel.showHint((fade.head ? qsTr("Fade In %1") : qsTr("Fade Out %1")).arg(timeline.timecode(frames)), clipItem, at, 0)
            }
            onReleased: { fade.dragging = false; panel.hint = "" }
            onCanceled: { fade.dragging = false; panel.hint = "" }
        }
        Loader {
            active: area.containsMouse
            sourceComponent: PTip { visible: area.containsMouse && !area.pressed; text: fade.head ? qsTr("Drag to fade in") : qsTr("Drag to fade out") }
        }
    }
    // Above the transition boxes (30), as the brackets (32) and fade
    // handles (31) were on their own.
    Loader {
        anchors.fill: parent
        z: 31
        active: clipItem.contentActive
        sourceComponent: Component {
            Item {
                Bracket { head: true }
                Bracket { head: false }
                FadeHandle { head: true }
                FadeHandle { head: false }
            }
        }
    }

    // Transitions as Premiere draws them: a labeled box on the cut, each
    // clipItem drawing its half. Click to select, drag the outer edge to change
    // the duration, right-click for more.
    component TransitionBox: Rectangle {
        id: box
        required property bool head
        readonly property real frames: head ? clipItem.transIn : clipItem.transOut
        readonly property bool paired: head ? clipItem.hasPrev : clipItem.hasNext
        readonly property string type: head ? clipItem.transInType : clipItem.transOutType
        readonly property bool picked: Ui.selectedTransition !== null && Ui.selectedTransition.clipId === clipItem.clipId
                                       && Ui.selectedTransition.head === head
        // Frames before the cut, from the transition's Alignment.
        property real lead: Math.floor(frames / 2)
        function updateLead() { lead = paired ? timeline.transitionLead(clipItem.clipId, head) : 0 }
        onFramesChanged: updateLead()
        onPairedChanged: updateLead()
        Component.onCompleted: updateLead()
        Connections { target: timeline; function onChanged() { box.updateLead() } }
        // The cut it sits on, so either half picked lights the whole box.
        readonly property real cut: head ? clipItem.start : clipItem.start + clipItem.length
        readonly property bool lit: picked || (paired && Ui.selectedTransition !== null && Ui.selectedTransition.track === clipItem.track
                                              && Ui.selectedTransition.cut === cut && Ui.selectedTransition.head !== head)
        function pick() { Ui.selectedTransition = { clipId: clipItem.clipId, head: box.head, track: clipItem.track, cut: box.cut } }
        visible: frames > 0
        z: 30
        y: 1
        // The clip's full height, as Premiere draws it.
        height: Math.max(8, clipItem.height - 2)
        // This clip's side of the cut; the other clip draws the rest.
        width: Math.max(2, Math.min(clipItem.width, (paired ? (head ? frames - lead : lead) : frames) * panel.ppf))
        x: 0 // the Loader places it
        color: "transparent"
        clip: true
        // Both halves draw the whole box (fill, outline, the corner-to-corner
        // line and one centred name), each clipped to its side of the cut,
        // so the two read as a single block across the cut, as in Premiere.
        Item {
            id: whole
            x: box.head && box.paired ? -box.lead * panel.ppf : 0
            width: Math.max(4, box.frames * panel.ppf)
            height: box.height
            Rectangle {
                anchors.fill: parent
                radius: 3
                // An audio crossfade is Premiere's see-through box over the
                // waveforms; a video transition its lilac block.
                color: !clipItem.isVideo ? (box.lit ? Qt.rgba(0, 0, 0, 0.42) : Qt.rgba(0, 0, 0, 0.3))
                       : box.lit ? Qt.lighter(Style.transition, 1.08) : Style.transition
                border.color: !clipItem.isVideo ? (box.lit ? "white" : "#c4c4c4") : box.lit ? "white" : "#7a5a85"
                border.width: !clipItem.isVideo ? 2 : box.lit ? 2 : 1
            }
            // An audio crossfade draws its two fades, out and in, crossing
            // as its type shapes them (constant power bows out, constant gain
            // is straight), as Premiere does. A Canvas: it repaints only on a
            // new size or type.
            Canvas {
                visible: !clipItem.isVideo
                anchors.fill: parent
                anchors.margins: 2
                readonly property string kind: box.type
                onKindChanged: if (visible) requestPaint()
                onWidthChanged: if (visible) requestPaint()
                onHeightChanged: if (visible) requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    const w = width, h = height
                    // Gain of the incoming fade at t (0..1); the outgoing one mirrors it.
                    const gain = (t) => kind === "crossfade" ? t
                                      : kind === "exponential" ? t * t
                                      : kind === "logarithmic" ? Math.sqrt(t)
                                      : kind === "sCurve" ? t * t * (3 - 2 * t)
                                      : kind === "powerSCurve" ? Math.sin(Math.PI / 2 * t * t * (3 - 2 * t))
                                      : Math.sin(Math.PI / 2 * t) // constant power
                    ctx.lineWidth = 1.4
                    ctx.strokeStyle = "#d8d8d8"
                    for (const incoming of [true, false]) {
                        ctx.beginPath()
                        for (let i = 0; i <= 24; ++i) {
                            const t = i / 24
                            const g = incoming ? gain(t) : gain(1 - t)
                            const x = t * w, y = (1 - g) * h
                            if (i === 0) ctx.moveTo(x, y)
                            else ctx.lineTo(x, y)
                        }
                        ctx.stroke()
                    }
                }
            }
            // From the bottom-left corner to the top-right one.
            Rectangle {
                visible: clipItem.isVideo
                readonly property real run: Math.hypot(whole.width - 4, whole.height - 4)
                x: whole.width / 2 - width / 2
                y: whole.height / 2 - height / 2
                width: run
                height: 1.5
                antialiasing: true
                rotation: -Math.atan2(whole.height - 4, whole.width - 4) * 180 / Math.PI
                color: "#6f4c7c"
            }
            Row {
                anchors.centerIn: parent
                spacing: 3
                // Premiere names video transitions on the box; an audio
                // crossfade shows only its curves.
                visible: whole.width > 30 && clipItem.isVideo
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: label.implicitWidth + iconMark.width + 9
                    height: 13
                    radius: 3
                    color: Qt.alpha(Style.transition, 0.92)
                    Row {
                        anchors.centerIn: parent
                        spacing: 3
                        Icon { id: iconMark; anchors.verticalCenter: parent.verticalCenter; name: "transition"; size: 10; color: "#4a2f55" }
                        Text {
                            id: label
                            anchors.verticalCenter: parent.verticalCenter
                            text: Ui.transitionName(box.type)
                            color: "#2a1a30"
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                            width: Math.min(implicitWidth, whole.width - iconMark.width - 18)
                        }
                    }
                }
            }
        }
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onPressed: (event) => {
                Ui.activePanel = "timeline"
                box.pick()
                if (event.button === Qt.RightButton) {
                    transitionMenuLoader.active = true
                    transitionMenuLoader.item.popup()
                }
            }
            onDoubleClicked: {
                box.pick()
                if (Ui.transitionDialog)
                    Ui.transitionDialog.openFor(clipItem.clipId, box.head)
            }
        }
        // The far edge changes the duration.
        MouseArea {
            width: 6
            height: parent.height
            x: box.head ? parent.width - 3 : -3
            cursorShape: Qt.SizeHorCursor
            preventStealing: true
            property real pressX
            property real startFrames
            onPressed: (event) => {
                pressX = mapToItem(clipItem, event.x, 0).x
                startFrames = box.frames
                box.pick()
            }
            onPositionChanged: (event) => {
                const dx = mapToItem(clipItem, event.x, 0).x - pressX
                // Centered, the duration grows on both sides of the cut.
                const scale = box.paired && Math.abs(box.lead * 2 - box.frames) <= 1 ? 2 : 1
                const frames = Math.max(1, Math.round(startFrames + (box.head ? dx : -dx) * scale / panel.ppf))
                timeline.setClipTransition(clipItem.clipId, box.head, frames, box.type)
                panel.showHint(qsTr("Duration %1").arg(timeline.timecode(frames)), clipItem, mapToItem(clipItem, event.x, 0).x, 0)
            }
            onReleased: panel.hint = ""
        }
        // Built on the first right-click: a menu per transition up front
        // costs hundreds of items on a long timeline.
        Loader { id: transitionMenuLoader; active: false; sourceComponent: transitionMenuComponent }
        Component { id: transitionMenuComponent
        PMenu {
            id: transitionMenu
            readonly property bool isDefault: box.type === (clipItem.isVideo ? prefs.transitionVideoDefault : prefs.transitionAudioDefault)
            PMenuItem {
                text: qsTr("Set Selected as Default Transition")
                enabled: !transitionMenu.isDefault
                onTriggered: prefs.set(clipItem.isVideo ? "transitionVideoDefault" : "transitionAudioDefault", box.type)
            }
            PMenuItem { text: qsTr("Transition Settings…"); onTriggered: if (Ui.transitionDialog) Ui.transitionDialog.openFor(clipItem.clipId, box.head) }
            PMenuItem { text: qsTr("Set Duration…"); onTriggered: Ui.run("internal.transitionDuration") }
            PMenuSeparator {}
            PMenuItem {
                text: qsTr("Cut")
                onTriggered: {
                    Ui.transitionClipboard = { video: clipItem.isVideo, type: box.type, frames: box.frames }
                    timeline.setClipTransition(clipItem.clipId, box.head, 0, "")
                    Ui.selectedTransition = null
                }
            }
            PMenuItem { text: qsTr("Copy"); onTriggered: Ui.transitionClipboard = { video: clipItem.isVideo, type: box.type, frames: box.frames } }
            PMenuItem {
                text: qsTr("Paste")
                enabled: !!Ui.transitionClipboard && Ui.transitionClipboard.video === clipItem.isVideo
                onTriggered: timeline.setClipTransition(clipItem.clipId, box.head, Ui.transitionClipboard.frames, Ui.transitionClipboard.type)
            }
            PMenu {
                title: qsTr("Replace With")
                Repeater {
                    model: clipItem.isVideo ? Ui.videoTransitions : Ui.audioTransitions
                    PMenuItem {
                        required property string modelData
                        text: Ui.transitionName(modelData)
                        checkable: true
                        checked: box.type === modelData
                        onTriggered: timeline.setClipTransition(clipItem.clipId, box.head, box.frames, modelData)
                    }
                }
            }
            PMenuSeparator {}
            PMenuItem { text: qsTr("Clear"); onTriggered: { timeline.setClipTransition(clipItem.clipId, box.head, 0, ""); Ui.selectedTransition = null } }
        }
        }
    }
    // Only clips with a transition at that end make a box.
    Loader { active: clipItem.transIn > 0; z: 30; sourceComponent: Component { TransitionBox { head: true } } }
    Loader { active: clipItem.transOut > 0; z: 30; x: clipItem.width - width; sourceComponent: Component { TransitionBox { head: false } } }
    // Smart Zoom's zoom blocks (ZoomLane.qml), along the bottom of the clip.
    Loader {
        active: clipItem.isVideo && typeof screenTools !== "undefined" && (screenTools.revision, screenTools.hasZoom(clipItem.clipId))
        z: 25
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; bottomMargin: 1 }
        sourceComponent: Component { ZoomLane { host: clipItem; panel: clipItem.panel } }
    }
}
