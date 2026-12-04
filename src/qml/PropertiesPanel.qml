import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere 25's Properties panel: the everyday properties of whatever is
// selected in the timeline, editable in place. Clip shows the timeline
// clip across the Video, Audio, Effects, Captions, Templates and Info tabs;
// Source shows the master clip behind it (what every use of it shares).
// With several clips selected it edits what they share at once, one undo
// step per change, and shows a dash where their values differ.
Item {
    id: panel
    readonly property var ids: timeline.selection
    property var groups: []
    property var clipData: ({})
    property string groupsKey: ""
    // Collapsed sections, by effect type.
    property var collapsed: ({})
    // "clip" or "source"; and the tab Clip mode shows.
    property string mode: "clip"
    property string tab: "video"
    property int poolRevision: 0

    readonly property bool hasVideo: ids.some(id => timeline.clipIsVideo(id))
    readonly property bool hasAudio: ids.some(id => { const c = timeline.clip(id); return c.clipId !== undefined && !c.isVideo })
    // A tab with nothing for the selection reads dim and can't be picked.
    function tabEnabled(t) {
        if (t === "video")
            return hasVideo
        if (t === "audio")
            return hasAudio
        return true
    }
    readonly property string shownTab: tabEnabled(tab) ? tab : (hasVideo ? "video" : hasAudio ? "audio" : "effects")
    // The master clip Source mode shows: the first selected media clip's file.
    readonly property string sourcePath: clipData.kind === "media" ? (clipData.path || "") : ""

    property bool stale: false
    // The key is worked out in C++ (timeline.propertiesKey): an edit the
    // panel doesn't show, a Lumetri drag, then allocates a few bytes here
    // rather than the clip twice and its JSON (640 KB a step).
    function refresh() {
        stale = false
        const key = ids.length ? timeline.propertiesKey(ids, program.position) : ""
        if (key === groupsKey)
            return
        groupsKey = key
        groups = ids.length ? timeline.sharedProperties(ids, program.position) : []
        clipData = ids.length ? timeline.clip(ids[0], program.position) : ({})
        speedInfo = speedOf(ids)
    }
    // Hidden, a new selection waits for the panel to show: its rows are
    // thousands of items, rebuilt on every click in the timeline otherwise.
    onIdsChanged: if (visible) refresh(); else stale = true
    // Hidden, it catches up when shown (onVisibleChanged) rather than on every edit.
    Connections { target: timeline; function onChanged() { if (panel.visible || !panel.ids.length) panel.refresh(); else panel.stale = true } }
    Connections { target: program; function onPositionChanged() { if (panel.visible) panel.refresh() } }
    Connections { target: mediaPool; function onOrganizationChanged() { panel.poolRevision++ } function onRevisionChanged() { panel.poolRevision++ } }
    onVisibleChanged: if (visible) refresh()
    Component.onCompleted: refresh()

    // The speed every selected clip shares (`same` false when they differ),
    // and whether they're all reversed; set by refresh().
    property var speedInfo: ({ speed: 1, reverse: false, same: true, any: false })
    function speedOf(list) {
        let speed = -2, reverse = false, same = true
        for (const id of list) {
            const c = timeline.clip(id)
            if (!c.clipId)
                continue
            if (speed === -2) { speed = c.speed; reverse = !!c.reverse }
            else if (Math.abs(c.speed - speed) > 1e-6 || !!c.reverse !== reverse) same = false
        }
        return { speed: speed, reverse: reverse, same: same, any: speed !== -2 }
    }

    function set(type, key, value) { timeline.setSharedProperty(ids, type, key, value, program.position) }
    function setSpeed(percent) {
        if (percent > 0)
            timeline.setSpeed(ids, percent / 100, speedInfo.reverse, false)
    }
    function toggle(type) {
        const next = Object.assign({}, collapsed)
        next[type] = !next[type]
        collapsed = next
    }
    function videoIds() { return ids.filter(id => timeline.clipIsVideo(id)) }
    function adjustSpeed() {
        if (mode === "source" && sourcePath !== "")
            speedDialog.openForMedia([sourcePath])
        else
            Ui.run("clip.speed")
    }
    function resetAll() {
        for (const g of groups)
            if (shownTab === "video" ? g.video : shownTab === "audio" ? !g.video : true)
                timeline.resetSharedProperties(ids, g.type)
    }

    Text {
        objectName: "propertiesEmpty"
        anchors.centerIn: parent
        width: parent.width - 32
        visible: panel.ids.length === 0
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        text: qsTr("Select a clip in the timeline to see and edit its properties.")
        color: Style.textFaint
        font.pixelSize: Style.small
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        visible: panel.ids.length > 0
        spacing: 6

        // Name, Clip | Source, and the ⋯ menu.
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Icon { name: panel.hasVideo ? "film" : "wave"; size: 16; color: Style.accent }
            Text {
                objectName: "propertiesTitle"
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: panel.ids.length > 1 ? qsTr("%n clips selected", "", panel.ids.length) : (panel.clipData.name || "")
                color: Style.text
                font.pixelSize: Style.body
                font.weight: Font.DemiBold
            }
            IconButton {
                objectName: "propertiesClipMode"
                icon: "clipBars"; text: qsTr("Clip"); chip: true
                tip: qsTr("The selected timeline clip")
                checked: panel.mode === "clip"
                onClicked: panel.mode = "clip"
            }
            IconButton {
                objectName: "propertiesSourceMode"
                icon: "sourceClip"; text: qsTr("Source"); chip: true
                tip: qsTr("The master clip in the project, shared by every use of it")
                enabled: panel.sourcePath !== ""
                checked: panel.mode === "source"
                onClicked: panel.mode = "source"
            }
            IconButton {
                objectName: "propertiesMore"
                icon: "more"; tip: qsTr("More")
                onClicked: moreMenu.popup(this, 0, height)
            }
        }
        PMenu {
            id: moreMenu
            PMenuItem { text: qsTr("Reset All Properties"); enabled: panel.mode === "clip"; onTriggered: panel.resetAll() }
            PMenuSeparator {}
            PMenuItem { text: qsTr("Open in Effect Controls"); onTriggered: Ui.showPanel("effectControls") }
            PMenuItem { text: qsTr("Lumetri Color"); enabled: panel.hasVideo; onTriggered: Ui.showPanel("lumetri") }
            PMenuItem { text: qsTr("Essential Sound"); enabled: panel.hasAudio; onTriggered: Ui.showPanel("sound") }
            PMenuItem { command: "clip.revealInProject" }
        }

        // The tabs (Clip mode).
        Row {
            Layout.fillWidth: true
            visible: panel.mode === "clip"
            Repeater {
                model: [
                    { id: "video", label: qsTr("Video"), icon: "film" },
                    { id: "audio", label: qsTr("Audio"), icon: "wave" },
                    { id: "effects", label: qsTr("Effects"), icon: "fx" },
                    { id: "captions", label: qsTr("Captions"), icon: "ccBox" },
                    { id: "templates", label: qsTr("Templates"), icon: "template" },
                    { id: "info", label: qsTr("Info"), icon: "info" }
                ]
                delegate: Item {
                    id: tabItem
                    required property var modelData
                    readonly property bool on: panel.tabEnabled(modelData.id)
                    readonly property bool current: panel.shownTab === modelData.id
                    objectName: "propertiesTab_" + modelData.id
                    width: parent.parent.width / 6
                    height: 42
                    Icon {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 3
                        name: tabItem.modelData.icon
                        size: 16
                        color: !tabItem.on ? Style.textFaint : tabItem.current ? Style.text : Style.textDim
                    }
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 21
                        text: tabItem.modelData.label
                        color: !tabItem.on ? Style.textFaint : tabItem.current ? Style.text : Style.textDim
                        font.pixelSize: Style.small
                        width: Math.min(implicitWidth, tabItem.width - 2)
                        elide: Text.ElideRight
                    }
                    Rectangle {
                        anchors.bottom: parent.bottom
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: parent.width * 0.6
                        height: 2
                        visible: tabItem.current
                        color: Style.text
                    }
                    MouseArea { anchors.fill: parent; enabled: tabItem.on; onClicked: panel.tab = tabItem.modelData.id }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Style.border; visible: panel.mode === "clip" }

        Flickable {
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentHeight: column.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            Column {
                id: column
                width: parent.width
                spacing: 2
                Text {
                    width: parent.width
                    visible: panel.ids.length > 1 && panel.mode === "clip"
                    wrapMode: Text.Wrap
                    text: qsTr("Changes apply to every selected clip; a dash marks values that differ.")
                    color: Style.textFaint
                    font.pixelSize: Style.small
                }

                // ---- Video and Audio: the shared properties ----
                Repeater {
                    model: panel.mode === "clip" && (panel.shownTab === "video" || panel.shownTab === "audio")
                           ? panel.groups.filter(g => panel.shownTab === "video" ? g.video : !g.video) : []
                    delegate: Column {
                        id: group
                        required property var modelData
                        width: column.width
                        spacing: 2
                        readonly property bool open: !panel.collapsed[modelData.type]
                        Rectangle {
                            width: parent.width
                            height: 24
                            color: Style.panelAlt
                            radius: 3
                            Text {
                                x: 6
                                anchors.verticalCenter: parent.verticalCenter
                                text: (group.open ? "▾ " : "▸ ") + (group.modelData.type === "motion" ? qsTr("Transform") : group.modelData.name)
                                color: Style.text
                                font.pixelSize: Style.small
                                font.weight: Font.DemiBold
                            }
                            MouseArea { anchors.fill: parent; onClicked: panel.toggle(group.modelData.type) }
                            // An effect shown here (Color Mode) turns on and off as a whole.
                            PCheckBox {
                                objectName: "propertiesOn_" + group.modelData.type
                                visible: group.modelData.type === "colorMode"
                                anchors.right: groupReset.left
                                anchors.verticalCenter: parent.verticalCenter
                                checked: group.modelData.enabled !== false
                                onToggled: timeline.setSharedEffectEnabled(panel.ids, group.modelData.type, checked)
                            }
                            IconButton {
                                id: groupReset
                                objectName: "propertiesReset_" + group.modelData.type
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                icon: "resetArrow"; iconSize: 14
                                tip: qsTr("Reset %1").arg(group.modelData.type === "motion" ? qsTr("Transform") : group.modelData.name)
                                onClicked: timeline.resetSharedProperties(panel.ids, group.modelData.type)
                            }
                        }
                        // Transform's Fill and Fit.
                        Row {
                            visible: group.open && group.modelData.type === "motion"
                            spacing: 6
                            leftPadding: 4
                            IconButton {
                                objectName: "propertiesFill"
                                icon: "fillFrame"; text: qsTr("Fill"); chip: true
                                tip: qsTr("Scale to fill the frame, edges cropped")
                                onClicked: timeline.fitToFrame(panel.videoIds(), true)
                            }
                            IconButton {
                                objectName: "propertiesFit"
                                icon: "fitFrame"; text: qsTr("Fit"); chip: true
                                tip: qsTr("Scale so the whole picture shows")
                                onClicked: timeline.fitToFrame(panel.videoIds(), false)
                            }
                        }
                        Repeater {
                            model: group.open ? group.modelData.params : []
                            delegate: RowLayout {
                                id: prop
                                required property var modelData
                                width: group.width
                                height: 24
                                spacing: 8
                                readonly property bool isChoice: (modelData.choices || []).length > 0
                                readonly property bool isSwitch: !isChoice && modelData.min === 0 && modelData.max === 1 && modelData.step === 1
                                // Color Mode's Luminance, Chroma and Detail: a sub-heading
                                // with its own switch and reset.
                                readonly property bool isSection: group.modelData.type === "colorMode" && /On$/.test(modelData.key)
                                function resetSection() {
                                    // Copied first: each change rebuilds the groups, and this row with them.
                                    const owner = panel, type = group.modelData.type, params = group.modelData.params, todo = []
                                    for (let i = params.findIndex(p => p.key === prop.modelData.key) + 1; i < params.length && !/On$/.test(params[i].key); ++i)
                                        todo.push([params[i].key, params[i].defaultValue])
                                    for (const [key, value] of todo)
                                        owner.set(type, key, value)
                                }
                                Text {
                                    Layout.preferredWidth: Math.min(130, group.width * 0.45)
                                    Layout.fillWidth: prop.isSection
                                    text: prop.modelData.label + (prop.modelData.animated ? " ◆" : "")
                                    color: prop.isSection ? Style.text : Style.textDim
                                    font.pixelSize: Style.small
                                    font.weight: prop.isSection ? Font.DemiBold : Font.Normal
                                    elide: Text.ElideRight
                                }
                                IconButton {
                                    objectName: "propertiesSectionReset_" + prop.modelData.key
                                    visible: prop.isSection
                                    icon: "resetArrow"; iconSize: 13
                                    tip: qsTr("Reset %1").arg(prop.modelData.label)
                                    onClicked: prop.resetSection()
                                }
                                HotNumber {
                                    objectName: "property_" + group.modelData.type + "_" + prop.modelData.key
                                    visible: !prop.isChoice && !prop.isSwitch
                                    Layout.fillWidth: true
                                    value: prop.modelData.value
                                    mixed: prop.modelData.mixed
                                    from: prop.modelData.min
                                    to: prop.modelData.max
                                    step: prop.modelData.step
                                    decimals: prop.modelData.decimals
                                    suffix: prop.modelData.suffix
                                    onEdited: (v) => panel.set(group.modelData.type, prop.modelData.key, v)
                                }
                                PComboBox {
                                    visible: prop.isChoice
                                    Layout.fillWidth: true
                                    model: prop.isChoice ? (prop.modelData.mixed ? ["—"].concat(prop.modelData.choices) : prop.modelData.choices) : []
                                    currentIndex: prop.modelData.mixed ? 0 : Math.round(prop.modelData.value)
                                    onActivated: (index) => {
                                        const value = prop.modelData.mixed ? index - 1 : index
                                        if (value >= 0)
                                            panel.set(group.modelData.type, prop.modelData.key, value)
                                    }
                                }
                                PCheckBox {
                                    objectName: "property_" + group.modelData.type + "_" + prop.modelData.key
                                    visible: prop.isSwitch
                                    Layout.fillWidth: !prop.isSection
                                    text: prop.modelData.mixed ? "—" : ""
                                    checked: !prop.modelData.mixed && prop.modelData.value >= 0.5
                                    onToggled: panel.set(group.modelData.type, prop.modelData.key, checked ? 1 : 0)
                                }
                            }
                        }
                        PButton {
                            visible: group.open && group.modelData.type === "colorMode"
                            text: qsTr("Color Controls")
                            iconName: "colorControls"
                            onClicked: Ui.showPanel("lumetri")
                        }
                    }
                }

                // Speed: the clips' own, not an effect's.
                Rectangle {
                    width: parent.width
                    height: 24
                    visible: panel.mode === "clip" && panel.speedInfo.any && (panel.shownTab === "video" || (panel.shownTab === "audio" && !panel.hasVideo))
                    color: Style.panelAlt
                    radius: 3
                    Text { x: 6; anchors.verticalCenter: parent.verticalCenter; text: "▾ " + qsTr("Speed"); color: Style.text; font.pixelSize: Style.small; font.weight: Font.DemiBold }
                }
                RowLayout {
                    width: parent.width
                    height: 24
                    visible: panel.mode === "clip" && panel.speedInfo.any && (panel.shownTab === "video" || (panel.shownTab === "audio" && !panel.hasVideo))
                    spacing: 8
                    Text { Layout.preferredWidth: Math.min(130, parent.width * 0.45); text: qsTr("Speed"); color: Style.textDim; font.pixelSize: Style.small }
                    HotNumber {
                        objectName: "propertySpeed"
                        Layout.fillWidth: true
                        value: Math.abs(panel.speedInfo.speed) * 100
                        mixed: !panel.speedInfo.same
                        from: 1
                        to: 10000
                        decimals: 0
                        suffix: " %"
                        onEdited: (v) => panel.setSpeed(v)
                    }
                }

                // ---- Effects: what's applied to the clip, in order ----
                Column {
                    width: parent.width
                    spacing: 2
                    visible: panel.mode === "clip" && panel.shownTab === "effects"
                    readonly property var applied: (panel.clipData.effects || []).filter(e => !e.intrinsic)
                    Text {
                        width: parent.width
                        visible: parent.applied.length === 0
                        wrapMode: Text.Wrap
                        text: qsTr("No effects applied. Drag one from the Effects panel onto the clip, or add one here.")
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                    Repeater {
                        model: parent.applied
                        delegate: Rectangle {
                            id: fxRow
                            required property var modelData
                            objectName: "propertiesEffect_" + modelData.type
                            width: column.width
                            height: 26
                            radius: 3
                            color: Style.panelAlt
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 6
                                spacing: 4
                                Icon { name: "fx"; size: 13; color: fxRow.modelData.enabled ? Style.text : Style.textFaint }
                                Text {
                                    Layout.fillWidth: true
                                    text: fxRow.modelData.name
                                    elide: Text.ElideRight
                                    color: fxRow.modelData.enabled ? Style.text : Style.textFaint
                                    font.pixelSize: Style.small
                                }
                                IconButton {
                                    icon: "resetArrow"; iconSize: 13; tip: qsTr("Reset")
                                    onClicked: timeline.resetEffect(panel.ids[0], fxRow.modelData.index)
                                }
                                IconButton {
                                    objectName: "propertiesEffectOn_" + fxRow.modelData.type
                                    icon: fxRow.modelData.enabled ? "power" : "eyeOff"; iconSize: 13
                                    tip: fxRow.modelData.enabled ? qsTr("Turn off") : qsTr("Turn on")
                                    checked: fxRow.modelData.enabled
                                    onClicked: timeline.setEffectEnabled(panel.ids[0], fxRow.modelData.index, !fxRow.modelData.enabled)
                                }
                                IconButton {
                                    icon: "trash"; iconSize: 13; tip: qsTr("Remove")
                                    onClicked: timeline.removeEffect(panel.ids[0], fxRow.modelData.index)
                                }
                            }
                            TapHandler { acceptedButtons: Qt.LeftButton; onDoubleTapped: Ui.showPanel("effectControls") }
                        }
                    }
                    Flow {
                        width: parent.width
                        spacing: 6
                        topPadding: 4
                        PButton { text: qsTr("Add Effect…"); iconName: "plus"; onClicked: Ui.showPanel("effects") }
                        PButton { text: qsTr("Effect Controls"); onClicked: Ui.showPanel("effectControls") }
                    }
                }

                // ---- Captions: those over the clip on the active caption track ----
                Column {
                    width: parent.width
                    spacing: 4
                    visible: panel.mode === "clip" && panel.shownTab === "captions"
                    readonly property var over: panel.clipData.start === undefined ? []
                        : timeline.captions.filter(c => c.start < panel.clipData.start + panel.clipData.length && c.start + c.duration > panel.clipData.start)
                    Text {
                        width: parent.width
                        visible: parent.over.length === 0
                        wrapMode: Text.Wrap
                        text: qsTr("No captions over this clip on the active caption track.")
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                    Repeater {
                        model: parent.over
                        delegate: ColumnLayout {
                            id: cap
                            required property var modelData
                            width: column.width
                            spacing: 2
                            Text { text: cap.modelData.timecode + " – " + cap.modelData.endTimecode; color: Style.textDim; font.pixelSize: Style.small }
                            PTextField {
                                Layout.fillWidth: true
                                text: cap.modelData.text
                                onEditingFinished: if (text !== cap.modelData.text) timeline.setCaption(cap.modelData.id, cap.modelData.start, cap.modelData.duration, text)
                            }
                        }
                    }
                    Flow {
                        width: parent.width
                        spacing: 6
                        PButton {
                            objectName: "propertiesAddCaption"
                            text: qsTr("Add Caption"); iconName: "plus"
                            onClicked: timeline.addCaption(Math.max(panel.clipData.start, program.position < panel.clipData.start + panel.clipData.length ? program.position : panel.clipData.start),
                                                           Math.min(panel.clipData.length, Math.round(3 * timeline.fps)), "")
                        }
                        PButton { text: qsTr("Text Panel"); onClicked: Ui.showPanel("text") }
                    }
                }

                // ---- Templates ----
                Column {
                    width: parent.width
                    spacing: 6
                    visible: panel.mode === "clip" && panel.shownTab === "templates"
                    Text {
                        width: parent.width
                        wrapMode: Text.Wrap
                        text: panel.clipData.kind === "graphic" || (panel.clipData.effects || []).some(e => e.type === "text")
                              ? qsTr("This clip is a graphic: edit it in Essential Graphics, or save it as a Motion Graphics template.")
                              : qsTr("Browse Motion Graphics templates and drag one above this clip.")
                        color: Style.textDim
                        font.pixelSize: Style.small
                    }
                    Flow {
                        width: parent.width
                        spacing: 6
                        PButton { text: qsTr("Browse Templates"); iconName: "template"; onClicked: Ui.showPanel("templates") }
                        PButton { text: qsTr("Essential Graphics"); onClicked: Ui.showPanel("graphics") }
                    }
                }

                // ---- Info: the clip and its media ----
                GridLayout {
                    objectName: "propertiesInfo"
                    width: parent.width
                    columns: 2
                    columnSpacing: 10
                    rowSpacing: 3
                    visible: panel.mode === "clip" && panel.shownTab === "info"
                    readonly property var media: (panel.poolRevision, panel.sourcePath !== "" ? mediaPool.get(panel.sourcePath) : ({}))
                    readonly property var rows: [
                        [qsTr("Name"), panel.clipData.name || ""],
                        [qsTr("Track"), panel.clipData.trackName || ""],
                        [qsTr("Start"), panel.clipData.startTimecode || ""],
                        [qsTr("End"), panel.clipData.endTimecode || ""],
                        [qsTr("Duration"), panel.clipData.durationTimecode || ""],
                        [qsTr("Speed"), panel.speedInfo.any ? Math.round(Math.abs(panel.speedInfo.speed) * 10000) / 100 + " %" + (panel.speedInfo.reverse ? " " + qsTr("(reversed)") : "") : ""],
                        [qsTr("Video"), media.videoInfo || ""],
                        [qsTr("Audio"), media.audioInfo || ""],
                        [qsTr("Frame Rate"), media.fps > 0 && media.hasVideo && !media.isStill ? Math.round(media.fps * 1000) / 1000 + " fps" : ""],
                        [qsTr("Codec"), media.codec || ""],
                        [qsTr("Media Duration"), media.durationText || ""],
                        [qsTr("File"), panel.sourcePath]
                    ].filter(r => r[1] !== "")
                    Repeater {
                        model: parent.rows.length * 2
                        delegate: Text {
                            required property int index
                            readonly property var row: parent.rows[Math.floor(index / 2)]
                            Layout.fillWidth: index % 2 === 1
                            Layout.preferredWidth: index % 2 === 0 ? 96 : -1
                            text: row ? row[index % 2] : ""
                            color: index % 2 === 0 ? Style.textDim : Style.text
                            font.pixelSize: Style.small
                            wrapMode: index % 2 === 1 ? Text.WrapAnywhere : Text.NoWrap
                        }
                    }
                }

                // ---- Source: the master clip ----
                ColumnLayout {
                    objectName: "propertiesSource"
                    width: parent.width
                    spacing: 6
                    visible: panel.mode === "source"
                    readonly property var masters: (panel.groupsKey, panel.sourcePath !== "" ? timeline.masterEffects(panel.sourcePath) : [])
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Changes here apply to the master clip, so every use of %1 in every sequence.").arg(panel.sourcePath.split("/").pop())
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: panel.hasVideo
                        Text { Layout.preferredWidth: 96; text: qsTr("Input LUT"); color: Style.textDim; font.pixelSize: Style.small }
                        InputLutBox {
                            objectName: "propertiesSourceLut"
                            Layout.fillWidth: true
                            value: (panel.poolRevision, panel.sourcePath !== "" ? mediaPool.inputLut(panel.sourcePath) : "")
                            onPicked: (path) => { mediaPool.setInputLut([panel.sourcePath], path); panel.poolRevision++ }
                        }
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 6
                        PButton { text: qsTr("Speed/Duration…"); onClicked: speedDialog.openForMedia([panel.sourcePath]) }
                        PButton { text: qsTr("Audio Gain…"); visible: panel.hasAudio; onClicked: audioGainDialog.openForMedia([panel.sourcePath]) }
                        PButton { text: qsTr("Interpret Footage…"); onClicked: interpretDialog.openFor([panel.sourcePath]) }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        height: 24
                        color: Style.panelAlt
                        radius: 3
                        Text { x: 6; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Master Clip Effects"); color: Style.text; font.pixelSize: Style.small; font.weight: Font.DemiBold }
                        PCheckBox {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("On")
                            checked: (panel.groupsKey, panel.sourcePath !== "" && timeline.masterEffectsEnabled(panel.sourcePath))
                            onToggled: timeline.setMasterEffectsEnabled([panel.sourcePath], checked)
                        }
                    }
                    Text {
                        visible: parent.masters.length === 0
                        text: qsTr("None. Drop an effect on the clip in the Project panel to add one.")
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                    Repeater {
                        model: parent.masters
                        delegate: RowLayout {
                            id: master
                            required property var modelData
                            Layout.fillWidth: true
                            Text { Layout.fillWidth: true; text: master.modelData.name; color: master.modelData.enabled ? Style.text : Style.textFaint; font.pixelSize: Style.small; elide: Text.ElideRight }
                            IconButton {
                                icon: master.modelData.enabled ? "power" : "eyeOff"; iconSize: 13
                                checked: master.modelData.enabled
                                tip: master.modelData.enabled ? qsTr("Turn off") : qsTr("Turn on")
                                onClicked: timeline.setMasterEffectEnabled(panel.sourcePath, master.modelData.index, !master.modelData.enabled)
                            }
                            IconButton { icon: "trash"; iconSize: 13; tip: qsTr("Remove"); onClicked: timeline.removeMasterEffect(panel.sourcePath, master.modelData.index) }
                        }
                    }
                }
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Style.border }
        RowLayout {
            Layout.fillWidth: true
            PButton {
                objectName: "propertiesAdjustSpeed"
                text: qsTr("Adjust speed…")
                iconName: "speedGauge"
                enabled: panel.speedInfo.any
                onClicked: panel.adjustSpeed()
            }
            Item { Layout.fillWidth: true }
        }
    }
}
