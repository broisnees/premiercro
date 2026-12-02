import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Effects panel: video and audio effects and transitions in Premiere's
// folders. Drag onto a clip (or a cut, for transitions) or double-click to
// apply to the selection.
Item {
    id: panel
    property string filter: ""
    property var openFolders: ({"Video Effects": true, "Video Transitions": true, "Audio Effects": true, "Audio Transitions": true, "Lumetri Presets": false})
    // Audio effects turned off in the Audio Plug-in Manager stay out.
    readonly property var catalog: { const off = Array.from(prefs.audioDisabledEffects || []); return timeline.effectCatalog().filter(e => e.video !== false || e.transition || !off.includes(e.type)) }

    // Flattened tree rows: folders then their items.
    readonly property var rows: {
        const groups = {}
        for (const item of catalog) {
            const parts = item.category.split("/")
            const top = parts[0], sub = parts[1] || ""
            groups[top] = groups[top] || {}
            groups[top][sub] = groups[top][sub] || []
            if (filter === "" || item.name.toLowerCase().indexOf(filter) >= 0)
                groups[top][sub].push(item)
        }
        const list = []
        // Presets first, as Premiere lists them.
        const presetItems = library.presets.filter(p => filter === "" || p.name.toLowerCase().indexOf(filter) >= 0)
        if (presetItems.length > 0 || filter === "") {
            list.push({ folder: true, name: "Presets", depth: 0, key: "Presets" })
            if (openFolders["Presets"] !== false || filter !== "")
                for (const p of presetItems)
                    list.push({ folder: false, depth: 1, preset: true, name: p.name, path: p.path, video: p.video,
                                transition: false, type: "", source: p.source })
        }
        // Lumetri Presets: the built-in looks in Premiere's five subfolders,
        // plus imported ones under Creative.
        const looks = library.looks.filter(l => filter === "" || l.name.toLowerCase().indexOf(filter) >= 0)
        if (looks.length > 0 || filter === "") {
            list.push({ folder: true, name: "Lumetri Presets", depth: 0, key: "Lumetri Presets" })
            if (openFolders["Lumetri Presets"] !== false || filter !== "")
                for (const sub of ["Cinematic", "Creative", "Filmstocks", "SpeedLooks", "Technical"]) {
                    const items = looks.filter(l => (l.folder || "Creative") === sub)
                    if (items.length === 0)
                        continue
                    const key = "Lumetri Presets/" + sub
                    list.push({ folder: true, name: sub, depth: 1, key: key })
                    if (openFolders[key] === false && filter === "")
                        continue
                    for (const l of items)
                        list.push({ folder: false, depth: 2, look: true, name: l.name, path: l.path, video: true,
                                    transition: false, type: "" })
                }
        }
        for (const top of ["Video Effects", "Video Transitions", "Audio Effects", "Audio Transitions"]) {
            if (!groups[top])
                continue
            list.push({ folder: true, name: top, depth: 0, key: top })
            if (!openFolders[top] && filter === "")
                continue
            for (const sub of Object.keys(groups[top]).sort()) {
                const items = groups[top][sub]
                if (items.length === 0)
                    continue
                const key = top + "/" + sub
                list.push({ folder: true, name: sub, depth: 1, key: key })
                if (openFolders[key] === false && filter === "")
                    continue
                for (const item of items)
                    list.push(Object.assign({ folder: false, depth: 2 }, item))
            }
        }
        return list
    }

    function apply(item) {
        if (item.look) {
            if (timeline.selection.length === 0)
                Ui.toast(qsTr("Select clips to apply the look to."))
            else {
                library.applyLook(item.path, timeline.selection)
                Ui.effectControlsRequested()
            }
            return
        }
        if (item.preset) {
            if (timeline.selection.length === 0)
                Ui.toast(qsTr("Select clips to apply the preset to."))
            else
                library.applyPreset(item.path, timeline.selection)
            return
        }
        if (item.transition)
            timeline.addTransition(program.position, item.video, !item.video, item.type,
                                   item.video ? prefs.timelineVideoTransitionFrames : prefs.audioTransitionFrames)
        else if (timeline.selection.length > 0) {
            timeline.addEffect(timeline.selection, item.type)
            Ui.effectControlsRequested()
        } else
            Ui.toast(qsTr("Select a clip in the timeline, or drag the effect onto one."))
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            PTextField {
                Layout.fillWidth: true
                placeholderText: qsTr("Search effects and presets")
                onTextChanged: panel.filter = text.toLowerCase()
            }
            IconButton { icon: "folder"; tip: qsTr("Import Premiere Pro presets (.prfpst)"); onClicked: Ui.run("effects.importPremiere") }
        }
        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: panel.rows
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: entry
                required property var modelData
                width: ListView.view.width
                height: 24
                color: mouse.containsMouse ? Style.hover : "transparent"
                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    x: 6 + entry.modelData.depth * 16
                    spacing: 6
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: entry.modelData.folder ? ((panel.openFolders[entry.modelData.key] !== false || panel.filter !== "") ? "chevronDown" : "chevronRight")
                                                     : entry.modelData.preset || entry.modelData.look ? "star" : entry.modelData.transition ? "roll" : "fx"
                        size: entry.modelData.folder ? 10 : 13
                        color: entry.modelData.folder ? Style.textDim : entry.modelData.video ? Style.videoClip : Style.audioClip
                    }
                    Icon {
                        visible: entry.modelData.folder
                        anchors.verticalCenter: parent.verticalCenter
                        name: "folder"
                        size: 13
                        color: "#c9a85a"
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: entry.modelData.name
                        color: Style.text
                        font.family: Style.font
                        font.pixelSize: Style.body
                        renderType: Text.NativeRendering
                    }
                }
                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    drag.target: entry.modelData.folder ? null : Ui.dragProxy
                    drag.threshold: 6
                    onPositionChanged: (event) => { if (!pressed) Ui.placeDragProxy(this, event.x, event.y) }
                    onPressed: (event) => Ui.placeDragProxy(this, event.x, event.y)
                    drag.onActiveChanged: {
                        if (drag.active)
                            Ui.beginMediaDrag(entry.modelData, ["premiercro/effect"])
                        else
                            Ui.endMediaDrag()
                    }
                    onClicked: {
                        if (!entry.modelData.folder)
                            return
                        const next = Object.assign({}, panel.openFolders)
                        next[entry.modelData.key] = panel.openFolders[entry.modelData.key] === false
                        panel.openFolders = next
                    }
                    onDoubleClicked: if (!entry.modelData.folder) panel.apply(entry.modelData)
                }
            }
        }
    }
}
