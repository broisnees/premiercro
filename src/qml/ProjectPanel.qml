import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Project panel: bins, sequences and imported media as thumbnails or a
// sortable list. Double-click opens media in the Source monitor, sequences
// in the Timeline and bins in place; drag items into a sequence or a bin;
// right-click for the item menu.
Item {
    id: bin
    property bool listMode: false
    property real tileWidth: 150
    property string filter: ""
    property var menuItem: null
    // The bin being shown (0 is the project's root), and which bins are
    // expanded in the list view.
    property int currentBin: 0
    property var expanded: ({})
    property var selected: []
    property string anchorKey: ""
    property string renamingKey: ""
    property string sortKey: "name"
    property bool sortAscending: true

    function activate() { Ui.activePanel = "project" }
    function openItem(item) {
        if (item.isBin) {
            currentBin = item.binId
            selected = []
            return
        }
        if (item.isSubclip) {
            // Opens on its own stretch of the file.
            mediaPool.setMarks(item.mediaPath, item.inUs, item.outUs)
            session.loadSource(item.mediaPath)
            Ui.activeMonitor = "source"
            Ui.activePanel = "source"
            Ui.showSourceTab()
            return
        }
        if (item.isSequence) {
            timeline.openSequence(item.sequenceId)
            Ui.activePanel = "timeline"
        } else if (prefs.generalBinDoubleClick === "timeline") {
            timeline.placeMedia(item.path, program.position, -1, false, item.inUs, item.outUs)
        } else {
            session.loadSource(item.path)
            Ui.activeMonitor = "source"
            Ui.activePanel = "source"
            Ui.showSourceTab()
        }
    }
    function showMenu(item) {
        menuItem = item
        if (item && !selected.includes(item.path))
            select(item, 0)
        (item ? (item.isBin ? binMenu : item.isSequence ? sequenceMenu : mediaMenu) : emptyMenu).popup()
    }
    function setSelection(keys) {
        selected = keys
        Ui.projectSelection = keys
        const last = keys.length > 0 ? keys[keys.length - 1] : ""
        Ui.selectedMedia = last.startsWith("bin:") ? "" : last
    }
    // modifiers: 0 plain, 1 toggle (Ctrl), 2 range (Shift)
    function select(item, modifiers) {
        if (modifiers === 1) {
            setSelection(selected.includes(item.path) ? selected.filter(k => k !== item.path) : selected.concat([item.path]))
            anchorKey = item.path
        } else if (modifiers === 2 && anchorKey !== "") {
            const keys = rows.map(r => r.item.path)
            const a = keys.indexOf(anchorKey), b = keys.indexOf(item.path)
            if (a >= 0 && b >= 0)
                setSelection(keys.slice(Math.min(a, b), Math.max(a, b) + 1))
        } else {
            setSelection([item.path])
            anchorKey = item.path
        }
    }
    function newBin() {
        const parent = selected.length === 1 && selected[0].startsWith("bin:") && !listMode ? currentBin
                     : currentBin
        const id = mediaPool.newBin("", parent)
        const keys = selected.filter(k => !k.startsWith("bin:") || parseInt(k.substring(4)) !== id)
        setSelection(["bin:" + id])
        renamingKey = "bin:" + id
        return id
    }
    function finishRename(item, text) {
        renamingKey = ""
        if (text.trim() === "")
            return
        if (item.isBin)
            mediaPool.renameBin(item.binId, text)
        else if (item.isSequence)
            timeline.renameSequence(item.sequenceId, text)
        else if (item.isSubclip)
            mediaPool.renameSubclip(item.path, text)
    }
    function binPath(id) {
        const path = []
        for (let guard = 0; id !== 0 && guard < 100; ++guard) {
            path.unshift({ id: id, name: mediaPool.binName(id) })
            id = mediaPool.binParent(id)
        }
        return path
    }
    // Moves what's being dragged (the selection when the dragged item is in
    // it) into `target`.
    function dropInto(target) {
        const dragged = Ui.dragMedia ? Ui.dragMedia.path : ""
        if (dragged === "")
            return
        const keys = selected.includes(dragged) ? selected : [dragged]
        if (mediaPool.moveToBin(keys, target) && target !== currentBin && !expanded[target])
            Ui.toast(qsTr("Moved %n item(s) to %1", "", keys.length).arg(target === 0 ? project.title : mediaPool.binName(target)))
    }

    // Both kinds normalized to one shape for the delegates.
    function describe(data) {
        if (data.fpsNum !== undefined) // a sequence
            return { isBin: false, isSequence: true, sequenceId: data.id, path: data.path, name: data.name, durationText: data.durationText,
                     summary: data.summary, hasVideo: true, hasAudio: true, isStill: false, offline: false,
                     durationUs: data.durationUs, inUs: -1, outUs: -1, fps: data.fps,
                     videoInfo: data.width + " x " + data.height, audioInfo: "48000 Hz - " + qsTr("Stereo"),
                     bin: mediaPool.binOf(data.path), label: mediaPool.labelOf(data.path) }
        return { isBin: false, isSequence: false, sequenceId: 0, path: data.path, name: data.name, durationText: data.durationText,
                 summary: data.summary, hasVideo: data.hasVideo, hasAudio: data.hasAudio, isStill: data.isStill,
                 offline: data.offline, durationUs: data.durationUs, inUs: data.inUs, outUs: data.outUs,
                 fps: data.isStill || !data.hasVideo ? 0 : data.fps, videoInfo: data.videoInfo, audioInfo: data.audioInfo,
                 bin: data.bin, label: data.label }
    }
    function describeBin(b) {
        return { isBin: true, binId: b.id, path: "bin:" + b.id, name: b.name, bin: b.parent, label: mediaPool.labelOf("bin:" + b.id),
                 isSequence: false, durationText: "", summary: "", hasVideo: false, hasAudio: false, offline: false,
                 fps: 0, videoInfo: "", audioInfo: "", durationUs: -1 }
    }

    readonly property var allItems: {
        mediaPool.revision
        return timeline.sequences.map(describe).concat(mediaPool.items().map(describe)).concat(mediaPool.subclips.map(describeSubclip))
    }
    // A subclip: its own key for bins and labels, the file's path to play.
    function describeSubclip(sub) {
        const media = mediaPool.get(sub.path)
        return { isBin: false, isSequence: false, isSubclip: true, sequenceId: 0, path: sub.key, mediaPath: sub.path,
                 name: sub.name, durationText: mediaPool.formatDuration(sub.outUs - sub.inUs, media.fps || 30),
                 summary: media.summary || "", hasVideo: media.hasVideo === true, hasAudio: media.hasAudio === true,
                 isStill: media.isStill === true, offline: media.offline === true, durationUs: sub.outUs - sub.inUs,
                 inUs: sub.inUs, outUs: sub.outUs, fps: media.fps || 0, videoInfo: media.videoInfo || "",
                 audioInfo: media.audioInfo || "", bin: mediaPool.binOf(sub.key), label: mediaPool.labelOf(sub.key) }
    }
    readonly property var allBins: { mediaPool.revision; return mediaPool.bins.map(describeBin) }

    function compare(a, b) {
        const k = sortKey
        let d = 0
        if (k === "fps") d = a.fps - b.fps
        else if (k === "duration") d = a.durationUs - b.durationUs
        else if (k === "video") d = String(a.videoInfo).localeCompare(String(b.videoInfo))
        else if (k === "audio") d = String(a.audioInfo).localeCompare(String(b.audioInfo))
        if (d === 0) d = a.name.localeCompare(b.name, undefined, { numeric: true, sensitivity: "base" })
        return sortAscending ? d : -d
    }
    // The rows on screen: bins first, then items, walking into expanded
    // bins in the list view. A search lists matches from every bin.
    readonly property var rows: {
        const out = []
        if (filter !== "") {
            for (const b of allBins.concat(allItems))
                if (b.name.toLowerCase().indexOf(filter) >= 0)
                    out.push({ item: b, depth: 0 })
            out.sort((x, y) => (x.item.isBin === y.item.isBin) ? compare(x.item, y.item) : (x.item.isBin ? -1 : 1))
            return out
        }
        const walk = (id, depth) => {
            const bins = allBins.filter(b => b.bin === id).sort((x, y) => x.name.localeCompare(y.name, undefined, { numeric: true }))
            for (const b of bins) {
                out.push({ item: b, depth: depth })
                if (listMode && expanded[b.binId])
                    walk(b.binId, depth + 1)
            }
            for (const i of allItems.filter(i => i.bin === id).sort(compare))
                out.push({ item: i, depth: depth })
        }
        walk(currentBin, 0)
        return out
    }
    onCurrentBinChanged: {
        if (currentBin !== 0 && mediaPool.binName(currentBin) === "")
            currentBin = 0
        Ui.projectBin = currentBin
    }
    Connections {
        target: mediaPool
        function onOrganizationChanged() {
            if (bin.currentBin !== 0 && mediaPool.binName(bin.currentBin) === "")
                bin.currentBin = 0
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            Layout.bottomMargin: 4
            spacing: 4
            // Breadcrumbs: the project, then each bin down to the open one.
            // Each is a drop target, so dragging items onto one moves them up.
            Repeater {
                model: [{ id: 0, name: project.title + ".pcro" }].concat(bin.binPath(bin.currentBin))
                RowLayout {
                    required property var modelData
                    required property int index
                    spacing: 4
                    Icon { visible: index > 0; name: "chevronRight"; size: 9; color: Style.textFaint }
                    Text {
                        text: modelData.name
                        color: crumbMouse.containsMouse || crumbDrop.containsDrag ? Style.text : (index === 0 && bin.currentBin === 0) || modelData.id === bin.currentBin ? Style.text : Style.textDim
                        font.pixelSize: Style.small
                        font.underline: crumbDrop.containsDrag
                        elide: Text.ElideMiddle
                        Layout.maximumWidth: 160
                        MouseArea { id: crumbMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: { bin.currentBin = modelData.id; bin.setSelection([]) } }
                        DropArea { id: crumbDrop; anchors.fill: parent; anchors.margins: -4; keys: ["premiercro/media", "premiercro/bin"]; onDropped: bin.dropInto(modelData.id) }
                    }
                }
            }
            Item { Layout.fillWidth: true }
            Text {
                text: mediaPool.pending > 0 ? qsTr("Importing %1…").arg(mediaPool.pending)
                    : proxies.busy ? qsTr("Building proxy %1%").arg(Math.round(proxies.progress * 100))
                    : bin.selected.length > 1 ? qsTr("%1 of %n items selected", "", bin.rows.length).arg(bin.selected.length)
                    : qsTr("%n items", "", bin.rows.length)
                color: Style.textFaint
                font.pixelSize: Style.small
            }
        }
        PTextField {
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            placeholderText: qsTr("Search")
            onTextChanged: bin.filter = text.toLowerCase()
        }

        // Column headers for the list view; click to sort, again to reverse.
        Rectangle {
            visible: bin.listMode
            Layout.fillWidth: true
            Layout.topMargin: 6
            Layout.preferredHeight: 22
            color: Style.header
            Row {
                anchors.fill: parent
                anchors.leftMargin: 6
                Head { width: list.nameWidth; key: "name"; text: qsTr("Name") }
                Head { width: 80; key: "fps"; text: qsTr("Frame Rate") }
                Head { width: 104; key: "duration"; text: qsTr("Media Duration") }
                Head { width: 130; key: "video"; text: qsTr("Video Info") }
                Head { width: 140; key: "audio"; text: qsTr("Audio Info") }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: bin.listMode ? 0 : 6

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: (event) => {
                    bin.activate()
                    bin.setSelection([])
                    bin.renamingKey = ""
                    if (event.button === Qt.RightButton)
                        bin.showMenu(null)
                }
                onDoubleClicked: Ui.run("file.import")
            }
            // Dropping on empty space files the items in the open bin.
            DropArea {
                anchors.fill: parent
                keys: ["premiercro/media", "premiercro/bin"]
                onDropped: bin.dropInto(bin.currentBin)
            }

            Flickable {
                id: list
                anchors.fill: parent
                anchors.margins: bin.listMode ? 0 : 6
                clip: true
                contentHeight: content.implicitHeight
                contentWidth: bin.listMode ? Math.max(width, nameWidth + 454) : width
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                ScrollBar.horizontal: ScrollBar { visible: bin.listMode && list.contentWidth > list.width }
                readonly property real nameWidth: Math.max(160, width - 454)
                Flow {
                    id: content
                    width: bin.listMode ? list.contentWidth : list.width
                    spacing: bin.listMode ? 0 : 10
                    Repeater {
                        model: bin.rows
                        delegate: bin.listMode ? rowDelegate : tileDelegate
                    }
                }
            }
            Text {
                visible: bin.rows.length === 0
                anchors.centerIn: parent
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: bin.filter !== "" ? qsTr("Nothing matches.")
                    : bin.currentBin !== 0 ? qsTr("This bin is empty. Drag items here, or import into it (Ctrl+I).")
                    : qsTr("Import media to start (Ctrl+I), or drop files here.")
                color: Style.textDim
                font.pixelSize: Style.body
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 32
            color: Style.header
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 4
                anchors.rightMargin: 6
                spacing: 2
                IconButton { icon: "list"; tip: qsTr("List View (Ctrl+Page Up)"); checked: bin.listMode; onClicked: bin.listMode = true }
                IconButton { icon: "grid"; tip: qsTr("Icon View (Ctrl+Page Down)"); checked: !bin.listMode; onClicked: bin.listMode = false }
                PSlider {
                    Layout.preferredWidth: 90
                    visible: !bin.listMode
                    from: 100
                    to: 280
                    value: bin.tileWidth
                    onMoved: bin.tileWidth = value
                }
                Item { Layout.fillWidth: true }
                IconButton { icon: "folder"; tip: qsTr("New Bin (Ctrl+/)"); onClicked: bin.newBin() }
                IconButton { icon: "import"; tip: qsTr("Import (Ctrl+I)"); onClicked: Ui.run("file.import") }
                IconButton { icon: "plus"; tip: qsTr("New Item"); onClicked: newItemMenu.popup(this, 0, -newItemMenu.implicitHeight) }
                IconButton { icon: "trash"; tip: qsTr("Clear (Delete)"); enabled: bin.selected.length > 0; onClicked: Ui.run("project.removeItem") }
            }
        }
    }

    Connections {
        target: Ui
        function onNewBinRequested() { bin.newBin() }
        function onProjectViewRequested(list) { bin.listMode = list }
    }
    // Files imported while a bin is open land in it (Main passes this on).
    Component.onCompleted: Ui.projectBin = currentBin

    component Head: Item {
        property string key
        property alias text: label.text
        height: 22
        Text {
            id: label
            anchors.verticalCenter: parent.verticalCenter
            x: 4
            width: parent.width - 18
            elide: Text.ElideRight
            color: bin.sortKey === parent.key ? Style.text : Style.textDim
            font.pixelSize: Style.small
        }
        Icon {
            visible: bin.sortKey === parent.key
            anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
            name: bin.sortAscending ? "chevronUp" : "chevronDown"
            size: 8
            color: Style.textDim
        }
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height - 8; anchors.verticalCenter: parent.verticalCenter; color: Style.line }
        MouseArea {
            anchors.fill: parent
            onClicked: {
                if (bin.sortKey === parent.key)
                    bin.sortAscending = !bin.sortAscending
                else {
                    bin.sortKey = parent.key
                    bin.sortAscending = true
                }
            }
        }
    }

    component ItemMouse: MouseArea {
        required property var item
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        drag.target: Ui.dragProxy
        drag.threshold: 6
        onPositionChanged: (event) => { if (!pressed) Ui.placeDragProxy(this, event.x, event.y) }
        onPressed: (event) => {
            bin.activate()
            if (bin.renamingKey !== item.path)
                bin.renamingKey = ""
            const mods = (event.modifiers & Qt.ControlModifier) ? 1 : (event.modifiers & Qt.ShiftModifier) ? 2 : 0
            if (event.button === Qt.RightButton)
                bin.showMenu(item)
            else if (mods !== 0 || !bin.selected.includes(item.path))
                bin.select(item, mods)
            Ui.placeDragProxy(this, event.x, event.y)
        }
        onReleased: (event) => {
            // A plain click inside a multi-selection narrows it, once it's
            // clear the press didn't start a drag.
            if (!drag.active && event.button === Qt.LeftButton && !(event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier))
                    && bin.selected.length > 1)
                bin.select(item, 0)
        }
        drag.onActiveChanged: {
            if (drag.active)
                Ui.beginMediaDrag(item, item.isBin ? ["premiercro/bin"] : ["premiercro/media"])
            else
                Ui.endMediaDrag()
        }
        onDoubleClicked: bin.openItem(item)
    }

    component RenameField: PTextField {
        required property var item
        Component.onCompleted: { text = item.name; forceActiveFocus(); selectAll() }
        onAccepted: bin.finishRename(item, text)
        onActiveFocusChanged: if (!activeFocus && bin.renamingKey === item.path) bin.finishRename(item, text)
        onEscaped: bin.renamingKey = ""
    }

    Component {
        id: tileDelegate
        Item {
            id: cell
            required property var modelData
            readonly property var item: modelData.item
            readonly property bool chosen: bin.selected.includes(item.path)
            readonly property string proxyState: { proxies.revision; return item.isSequence || item.isBin || item.isSubclip ? "none" : proxies.status(item.path) }
            width: bin.tileWidth
            height: bin.tileWidth * 9 / 16 + 28

            Rectangle {
                id: thumb
                width: parent.width
                height: parent.width * 9 / 16
                radius: Style.radius
                color: cell.item.isBin ? (tileDrop.containsDrag ? Qt.alpha(Style.accent, 0.25) : "#151515") : "#0d0d0d"
                border.width: cell.chosen || tileDrop.containsDrag ? 2 : 1
                border.color: cell.chosen || tileDrop.containsDrag ? Style.accent : "#2c2c2c"
                clip: true
                Image {
                    anchors.fill: parent
                    anchors.margins: 1
                    visible: cell.item.hasVideo && !cell.item.offline && !cell.item.isSequence
                    asynchronous: true
                    fillMode: Image.PreserveAspectFit
                    sourceSize.width: 320
                    source: visible ? "image://thumb/" + Math.round(cell.item.isStill ? 0 : cell.item.isSubclip ? cell.item.inUs : Math.min(1000000, cell.item.durationUs / 10)) + "/" + encodeURIComponent(cell.item.mediaPath || cell.item.path) : ""
                }
                Icon {
                    visible: !cell.item.hasVideo || cell.item.offline || cell.item.isSequence
                    anchors.centerIn: parent
                    name: cell.item.isBin ? "folder" : cell.item.offline ? "close" : cell.item.isSequence ? "sequence" : "wave"
                    size: 30
                    color: cell.item.isBin ? "#b9a46a" : cell.item.offline ? Style.danger : cell.item.isSequence ? Style.sequenceClip : Style.audioClip
                }
                Text {
                    visible: cell.item.isBin
                    anchors { horizontalCenter: parent.horizontalCenter; top: parent.verticalCenter; topMargin: 20 }
                    text: { bin.allItems; return qsTr("%n item(s)", "", bin.allItems.filter(i => i.bin === cell.item.binId).length + bin.allBins.filter(b => b.bin === cell.item.binId).length) }
                    color: Style.textFaint
                    font.pixelSize: Style.small
                }
                Rectangle {
                    visible: cell.item.durationText !== ""
                    anchors { right: parent.right; bottom: parent.bottom; margins: 4 }
                    width: durationLabel.implicitWidth + 8
                    height: durationLabel.implicitHeight + 2
                    radius: 2
                    color: "#cc000000"
                    Text {
                        id: durationLabel
                        anchors.centerIn: parent
                        text: cell.item.durationText
                        color: "white"
                        font.pixelSize: 10
                        font.features: { "tnum": 1 }
                    }
                }
                Rectangle {
                    visible: cell.proxyState !== "none"
                    anchors { left: parent.left; bottom: parent.bottom; margins: 4 }
                    width: proxyLabel.implicitWidth + 8
                    height: proxyLabel.implicitHeight + 2
                    radius: 2
                    color: cell.proxyState === "ready" ? "#cc1f6f3a" : "#cc7a5a10"
                    Text { id: proxyLabel; anchors.centerIn: parent; text: cell.proxyState === "ready" ? qsTr("PROXY") : qsTr("…"); color: "white"; font.pixelSize: 9 }
                }
            }
            Rectangle {
                id: tileLabel
                anchors { top: thumb.bottom; topMargin: 6; left: parent.left }
                width: 9
                height: 9
                radius: 1
                color: Style.labelColor(cell.item.label, cell.item.isBin ? "#b9a46a" : cell.item.isSequence ? Style.sequenceClip : cell.item.hasVideo ? Style.videoClip : "#3aa77a")
            }
            Text {
                visible: bin.renamingKey !== cell.item.path
                anchors { top: thumb.bottom; topMargin: 4; left: tileLabel.right; leftMargin: 5; right: parent.right }
                text: cell.item.name
                color: cell.item.offline ? Style.danger : Style.text
                font.pixelSize: Style.small
                elide: Text.ElideMiddle
            }
            ItemMouse { anchors.fill: parent; item: cell.item }
            DropArea {
                id: tileDrop
                enabled: cell.item.isBin
                anchors.fill: parent
                keys: ["premiercro/media", "premiercro/bin"]
                onEntered: (drag) => { if (Ui.dragMedia && Ui.dragMedia.path === cell.item.path) drag.accepted = false }
                onDropped: bin.dropInto(cell.item.binId)
            }
            Loader {
                active: bin.renamingKey === cell.item.path
                anchors { top: thumb.bottom; topMargin: 1; left: parent.left; right: parent.right }
                sourceComponent: RenameField { item: cell.item }
            }
        }
    }

    Component {
        id: rowDelegate
        Rectangle {
            id: line
            required property var modelData
            readonly property var item: modelData.item
            readonly property bool chosen: bin.selected.includes(item.path)
            width: content.width
            height: 24
            color: rowDrop.containsDrag ? Qt.alpha(Style.accent, 0.3) : chosen ? Style.selection : rowHover.hovered ? Style.hover : "transparent"
            HoverHandler { id: rowHover }
            Row {
                anchors.fill: parent
                anchors.leftMargin: 6
                Item {
                    width: list.nameWidth
                    height: parent.height
                    Row {
                        x: line.modelData.depth * 16
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 6
                        Item {
                            width: 12
                            height: 12
                            Icon {
                                visible: line.item.isBin
                                anchors.centerIn: parent
                                name: bin.expanded[line.item.binId] ? "chevronDown" : "chevronRight"
                                size: 9
                                color: Style.textDim
                            }
                        }
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 10
                            height: 10
                            radius: 1
                            color: Style.labelColor(line.item.label, line.item.isBin ? "#b9a46a" : line.item.isSequence ? Style.sequenceClip : line.item.hasVideo ? Style.videoClip : "#3aa77a")
                        }
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: line.item.isBin ? "folder" : line.item.offline ? "close" : line.item.isSequence ? "sequence" : line.item.hasVideo ? "film" : "wave"
                            size: 12
                            color: line.item.isBin ? "#b9a46a" : line.item.offline ? Style.danger : line.item.isSequence ? Style.sequenceClip : line.item.hasVideo ? Style.videoClip : "#3aa77a"
                        }
                        Text {
                            visible: bin.renamingKey !== line.item.path
                            width: list.nameWidth - line.modelData.depth * 16 - 60
                            text: line.item.name
                            color: line.item.offline ? Style.danger : Style.text
                            font.pixelSize: Style.body
                            elide: Text.ElideMiddle
                        }
                    }
                }
                Cell { width: 80; text: line.item.fps > 0 ? (Math.round(line.item.fps * 100) / 100) + " fps" : "" }
                Cell { width: 104; text: line.item.durationText; mono: true }
                Cell { width: 130; text: line.item.videoInfo || "" }
                Cell { width: 140; text: line.item.audioInfo || "" }
            }
            ItemMouse { anchors.fill: parent; item: line.item }
            // The disclosure triangle sits above the row's mouse area.
            MouseArea {
                visible: line.item.isBin
                x: 6 + line.modelData.depth * 16 - 4
                width: 20
                height: parent.height
                onClicked: {
                    const next = Object.assign({}, bin.expanded)
                    next[line.item.binId] = !next[line.item.binId]
                    bin.expanded = next
                }
            }
            DropArea {
                id: rowDrop
                enabled: line.item.isBin
                anchors.fill: parent
                keys: ["premiercro/media", "premiercro/bin"]
                onEntered: (drag) => { if (Ui.dragMedia && Ui.dragMedia.path === line.item.path) drag.accepted = false }
                onDropped: bin.dropInto(line.item.binId)
            }
            Loader {
                active: bin.renamingKey === line.item.path
                x: 6 + line.modelData.depth * 16 + 46
                width: list.nameWidth - x
                height: parent.height
                sourceComponent: RenameField { item: line.item }
            }
        }
    }

    component Cell: Text {
        property bool mono: false
        height: 24
        leftPadding: 4
        rightPadding: 6
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        color: Style.textDim
        font.pixelSize: Style.small
        font.features: mono ? { "tnum": 1 } : {}
    }

    component LabelMenu: PMenu {
        title: qsTr("Label")
        Repeater {
            model: Style.labels
            PMenuItem {
                required property var modelData
                required property int index
                text: modelData.name
                onTriggered: mediaPool.setLabel(bin.selected, index)
            }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Default"); onTriggered: mediaPool.setLabel(bin.selected, -1) }
    }

    PMenu {
        id: binMenu
        PMenuItem { text: qsTr("Open Bin"); onTriggered: bin.openItem(bin.menuItem) }
        PMenuItem { text: qsTr("New Bin"); onTriggered: { const id = mediaPool.newBin("", bin.menuItem.binId); bin.expanded = Object.assign({}, bin.expanded, { [bin.menuItem.binId]: true }); bin.setSelection(["bin:" + id]); bin.renamingKey = "bin:" + id } }
        PMenuItem { text: qsTr("Rename"); onTriggered: bin.renamingKey = bin.menuItem.path }
        LabelMenu {}
        PMenuSeparator {}
        PMenuItem { text: qsTr("Clear"); onTriggered: Ui.run("project.removeItem") }
    }
    PMenu {
        id: mediaMenu
        PMenuItem { text: qsTr("Open in Source Monitor"); onTriggered: bin.openItem(Object.assign({}, bin.menuItem, { isSequence: false })) }
        PMenuItem { text: qsTr("Insert at Playhead"); onTriggered: timeline.placeMedia(bin.menuItem.path, program.position, -1, true, bin.menuItem.inUs, bin.menuItem.outUs) }
        PMenuItem { text: qsTr("Overwrite at Playhead"); onTriggered: timeline.placeMedia(bin.menuItem.path, program.position, -1, false, bin.menuItem.inUs, bin.menuItem.outUs) }
        PMenuItem { enabled: bin.menuItem && !bin.menuItem.isSubclip; text: qsTr("New Sequence From Clip"); onTriggered: Ui.run("internal.sequenceFromClip") }
        PMenuItem {
            enabled: bin.menuItem && !bin.menuItem.isSubclip
            text: qsTr("Make Subclip…")
            onTriggered: {
                const item = bin.menuItem
                Ui.run("internal.makeSubclip:" + item.path)
            }
        }
        PMenuItem { visible: bin.menuItem && bin.menuItem.isSubclip === true; height: visible ? implicitHeight : 0; text: qsTr("Rename"); onTriggered: bin.renamingKey = bin.menuItem.path }
        PMenuItem { command: "clip.createMulticam" }
        PMenu {
            title: qsTr("Modify")
            PMenuItem { enabled: bin.menuItem && !bin.menuItem.isSubclip; text: qsTr("Interpret Footage…"); onTriggered: Ui.run("clip.interpret") }
        }
        PMenuItem {
            enabled: bin.menuItem && !bin.menuItem.isSubclip && !bin.menuItem.offline
            text: qsTr("Make Offline")
            onTriggered: mediaPool.makeOffline(bin.selected.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")))
        }
        PMenuSeparator {}
        PMenu {
            title: qsTr("Proxy")
            PMenuItem { text: qsTr("Create Proxies"); onTriggered: proxies.create([bin.menuItem.path]) }
            PMenuItem { text: qsTr("Attach Proxy…"); onTriggered: Ui.run("internal.attachProxy:" + bin.menuItem.path) }
            PMenuItem { text: qsTr("Delete Proxy"); onTriggered: proxies.remove(bin.menuItem.path) }
        }
        PMenuItem { text: qsTr("Reveal in File Manager"); onTriggered: Qt.openUrlExternally("file://" + bin.menuItem.path.substring(0, bin.menuItem.path.lastIndexOf("/"))) }
        LabelMenu {}
        PMenuItem { text: qsTr("New Bin from Selection"); onTriggered: { const keys = bin.selected; const id = mediaPool.newBin("", bin.currentBin); mediaPool.moveToBin(keys, id); bin.setSelection(["bin:" + id]); bin.renamingKey = "bin:" + id } }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Clear"); onTriggered: Ui.run("project.removeItem") }
    }
    PMenu {
        id: sequenceMenu
        PMenuItem { text: qsTr("Open in Timeline"); onTriggered: bin.openItem(bin.menuItem) }
        PMenuItem { text: qsTr("Sequence Settings…"); onTriggered: { timeline.openSequence(bin.menuItem.sequenceId); Ui.run("sequence.settings") } }
        PMenuItem { text: qsTr("Rename"); onTriggered: bin.renamingKey = bin.menuItem.path }
        PMenuItem { text: qsTr("Duplicate"); onTriggered: timeline.duplicateSequence(bin.menuItem.sequenceId) }
        PMenuSeparator {}
        LabelMenu {}
        PMenuItem { text: qsTr("New Bin from Selection"); onTriggered: { const keys = bin.selected; const id = mediaPool.newBin("", bin.currentBin); mediaPool.moveToBin(keys, id); bin.setSelection(["bin:" + id]); bin.renamingKey = "bin:" + id } }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Delete"); enabled: timeline.sequences.length > 1; onTriggered: timeline.deleteSequence(bin.menuItem.sequenceId) }
    }
    PMenu {
        id: emptyMenu
        PMenuItem { command: "file.import" }
        PMenuItem { command: "project.newBin" }
        PMenuItem { command: "file.newSequence" }
        PMenuItem { command: "graphics.newTitle" }
        PMenu {
            title: qsTr("New Item")
            PMenuItem { command: "new.adjustment" }
            PMenuItem { command: "new.bars" }
        PMenuItem { command: "new.leader" }
            PMenuItem { command: "new.leader" }
            PMenuItem { command: "new.blackVideo" }
            PMenuItem { command: "new.colorMatte" }
            PMenuItem { command: "new.transparent" }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Create Proxies for All Media"); onTriggered: proxies.create(mediaPool.paths()) }
    }
    PMenu {
        id: newItemMenu
        PMenuItem { command: "project.newBin" }
        PMenuItem { command: "file.newSequence" }
        PMenuItem { command: "graphics.newTitle" }
        PMenuSeparator {}
        PMenuItem { command: "new.adjustment" }
        PMenuItem { command: "new.bars" }
        PMenuItem { command: "new.leader" }
        PMenuItem { command: "new.blackVideo" }
        PMenuItem { command: "new.colorMatte" }
        PMenuItem { command: "new.transparent" }
    }
}
