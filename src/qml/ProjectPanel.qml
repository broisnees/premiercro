import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Project panel: bins, sequences and imported media as a sortable list,
// thumbnails in a grid, or a freeform canvas where I place tiles anywhere.
// Double-click opens media in the Source monitor, sequences in the Timeline
// and bins in place; drag items into a sequence or a bin; right-click for
// the item menu.
Item {
    id: bin
    // "list", "icon" or "freeform", as Premiere's three views.
    property string viewMode: "icon"
    readonly property bool listMode: viewMode === "list"
    readonly property bool freeformMode: viewMode === "freeform"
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
        const parent = currentBin
        const id = mediaPool.newBin("", parent)
        const keys = selected.filter(k => !k.startsWith("bin:") || parseInt(k.substring(4)) !== id)
        setSelection(["bin:" + id])
        renamingKey = "bin:" + id
        return id
    }
    // Freeform View > Align to Grid snaps every tile in the bin to the grid;
    // Reset to Grid lays them out again in the current sort order.
    function alignToGrid() {
        canvas.pinAll()
        mediaPool.alignFreeformToGrid(rows.map(r => r.item.path), canvas.cellW, canvas.cellH)
    }
    function resetToGrid() {
        mediaPool.resetFreeformToGrid(rows.map(r => r.item.path), canvas.columns, canvas.cellW, canvas.cellH)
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

    // Which Label Default (Preferences > Labels) an item falls under.
    function labelKind(item) {
        return item.isBin ? "bin" : item.isSequence ? "sequence" : item.isStill ? "still"
             : item.hasVideo && item.hasAudio ? "movie" : item.hasVideo ? "video" : "audio"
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
            id: searchField
            objectName: "projectSearch"
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            placeholderText: qsTr("Search")
            onTextChanged: bin.filter = text.toLowerCase()
            Keys.onEscapePressed: { text = ""; bin.forceActiveFocus() }
            Connections {
                target: Ui
                function onFindRequested() { searchField.forceActiveFocus(); searchField.selectAll() }
            }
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
                visible: !bin.freeformMode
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
                        model: bin.freeformMode ? [] : bin.rows
                        delegate: bin.listMode ? rowDelegate : tileDelegate
                    }
                }
            }
            FreeformCanvas { id: canvas; visible: bin.freeformMode; anchors.fill: parent; anchors.margins: 6 }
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
                IconButton { icon: "list"; tip: qsTr("List View (Ctrl+Page Up)"); checked: bin.listMode; onClicked: bin.viewMode = "list" }
                IconButton { icon: "grid"; tip: qsTr("Icon View (Ctrl+Page Down)"); checked: bin.viewMode === "icon"; onClicked: bin.viewMode = "icon" }
                IconButton { objectName: "freeformButton"; icon: "freeform"; tip: qsTr("Freeform View"); checked: bin.freeformMode; onClicked: bin.viewMode = "freeform" }
                PSlider {
                    Layout.preferredWidth: 90
                    visible: !bin.listMode
                    from: bin.freeformMode ? 60 : 100
                    to: bin.freeformMode ? 400 : 280
                    // Freeform's clip size belongs to the project, as its layout does.
                    value: bin.freeformMode ? mediaPool.freeformTileSize : bin.tileWidth
                    onMoved: bin.freeformMode ? mediaPool.freeformTileSize = value : bin.tileWidth = value
                }
                IconButton {
                    visible: bin.freeformMode
                    icon: "settings"
                    tip: qsTr("Freeform View Options")
                    onClicked: freeformMenu.popup(this, 0, -freeformMenu.implicitHeight)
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
        function onProjectViewRequested(list) { bin.viewMode = list ? "list" : "icon" }
        function onProjectViewModeRequested(mode) { bin.viewMode = mode }
        function onFreeformArrangeRequested(how) {
            bin.viewMode = "freeform"
            how === "reset" ? bin.resetToGrid() : bin.alignToGrid()
        }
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
        id: itemMouse
        required property var item
        // On the freeform canvas a drag moves the tiles; it becomes a media
        // drag (to a sequence, another panel) once it leaves the canvas.
        property bool freeform: false
        property point pressPoint
        property bool moved: false
        property bool outside: false
        hoverEnabled: true
        preventStealing: freeform
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        drag.target: freeform ? null : Ui.dragProxy
        drag.threshold: 6
        onPositionChanged: (event) => {
            if (!pressed) {
                if (!freeform)
                    Ui.placeDragProxy(this, event.x, event.y)
                return
            }
            if (!freeform || !(pressedButtons & Qt.LeftButton))
                return
            const p = mapToItem(canvas.contentItem, event.x, event.y)
            const dx = p.x - pressPoint.x, dy = p.y - pressPoint.y
            if (!moved && Math.hypot(dx, dy) < 6)
                return
            moved = true
            const v = mapToItem(canvas, event.x, event.y)
            if (!outside && (v.x < 0 || v.y < 0 || v.x > canvas.width || v.y > canvas.height)) {
                outside = true
                canvas.cancelMove()
                Ui.beginMediaDrag(item, item.isBin ? ["premiercro/bin"] : ["premiercro/media"])
            }
            if (outside) {
                // Moving the proxy is what sends the drag on to drop targets.
                const q = mapToItem(Ui.dragProxy.parent, event.x, event.y)
                Ui.dragProxy.x = q.x - Ui.dragProxy.width / 2
                Ui.dragProxy.y = q.y - Ui.dragProxy.height / 2
                return
            }
            canvas.moveBy(dx, dy)
        }
        onCanceled: {
            if (outside)
                Ui.endMediaDrag()
            canvas.cancelMove()
            moved = outside = false
        }
        onPressed: (event) => {
            if (freeform) {
                pressPoint = mapToItem(canvas.contentItem, event.x, event.y)
                moved = outside = false
            }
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
            if (freeform && moved) {
                if (outside)
                    Ui.endMediaDrag()
                else
                    canvas.commitMove(event.modifiers & Qt.AltModifier)
                moved = outside = false
                return
            }
            // A plain click inside a multi-selection narrows it, once it's
            // clear the press didn't start a drag.
            if (!drag.active && event.button === Qt.LeftButton && !(event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier))
                    && bin.selected.length > 1)
                bin.select(item, 0)
        }
        drag.onActiveChanged: {
            if (freeform)
                return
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

    Component { id: tileDelegate; TileCell {} }
    // A tile on the freeform canvas: placed where I left it, and moving
    // with the rest of the selection while I drag.
    Component {
        id: freeformDelegate
        TileCell {
            id: placedCell
            freeform: true
            tileSize: canvas.tile
            readonly property var spot: canvas.placed[item.path] || ({ x: 0, y: 0 })
            x: spot.x * canvas.tile + (chosen ? canvas.dragOffset.x : 0)
            y: spot.y * canvas.tile + (chosen ? canvas.dragOffset.y : 0)
            z: chosen && canvas.moving ? 2 : 1
        }
    }
    component TileCell: Item {
            id: cell
            required property var modelData
            property real tileSize: bin.tileWidth
            property bool freeform: false
            readonly property var item: modelData.item
            readonly property bool chosen: bin.selected.includes(item.path)
            readonly property string proxyState: { proxies.revision; return item.isSequence || item.isBin || item.isSubclip ? "none" : proxies.status(item.path) }
            width: tileSize
            height: tileSize * 9 / 16 + 28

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
                color: Style.itemColor(cell.item.label, bin.labelKind(cell.item), cell.item.isBin ? "#b9a46a" : cell.item.isSequence ? Style.sequenceClip : cell.item.hasVideo ? Style.videoClip : "#3aa77a")
            }
            Text {
                visible: bin.renamingKey !== cell.item.path
                anchors { top: thumb.bottom; topMargin: 4; left: tileLabel.right; leftMargin: 5; right: parent.right }
                text: cell.item.name
                color: cell.item.offline ? Style.danger : Style.text
                font.pixelSize: Style.small
                elide: Text.ElideMiddle
            }
            ItemMouse { anchors.fill: parent; item: cell.item; freeform: cell.freeform }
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
                            color: Style.itemColor(line.item.label, bin.labelKind(line.item), line.item.isBin ? "#b9a46a" : line.item.isSequence ? Style.sequenceClip : line.item.hasVideo ? Style.videoClip : "#3aa77a")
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

    component FreeformCanvas: Flickable {
        id: area
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        ScrollBar.horizontal: ScrollBar {}
        // Positions are kept in tile widths; a cell is one tile plus its gap.
        readonly property real tile: mediaPool.freeformTileSize
        readonly property real cellW: 1 + 12 / tile
        readonly property real cellH: (tile * 9 / 16 + 28 + 12) / tile
        readonly property int columns: Math.max(1, Math.floor((width + 12) / (cellW * tile)))
        property point dragOffset: Qt.point(0, 0)
        property bool moving: false
        // Where every tile on screen sits: its saved spot, or, for one I
        // haven't placed yet, the first grid cell no placed tile covers.
        readonly property var placed: {
            mediaPool.revision
            const saved = mediaPool.freeformPositions()
            const out = {}
            const taken = []
            for (const r of bin.rows)
                if (saved[r.item.path]) {
                    out[r.item.path] = saved[r.item.path]
                    taken.push(saved[r.item.path])
                }
            let slot = 0
            for (const r of bin.rows) {
                if (out[r.item.path])
                    continue
                for (;; ++slot) {
                    const p = { x: (slot % columns) * cellW, y: Math.floor(slot / columns) * cellH }
                    if (!taken.some(t => Math.abs(t.x - p.x) < cellW * 0.75 && Math.abs(t.y - p.y) < cellH * 0.75)) {
                        out[r.item.path] = p
                        taken.push(p)
                        ++slot
                        break
                    }
                }
            }
            return out
        }
        readonly property point extent: {
            let w = 0, h = 0
            for (const key in placed) {
                w = Math.max(w, placed[key].x + 1)
                h = Math.max(h, placed[key].y + cellH)
            }
            return Qt.point(w * tile, h * tile)
        }
        contentWidth: Math.max(width, extent.x + 40)
        contentHeight: Math.max(height, extent.y + 40)

        function moveBy(dx, dy) {
            moving = true
            dragOffset = Qt.point(dx, dy)
        }
        function cancelMove() {
            moving = false
            dragOffset = Qt.point(0, 0)
        }
        // Drops the dragged tiles where they are; with Alt each one snaps to
        // the grid, as Premiere's Alt-drag does.
        function commitMove(snap) {
            const next = {}
            for (const key of bin.selected) {
                const p = placed[key]
                if (!p)
                    continue
                let x = Math.max(0, p.x + dragOffset.x / tile), y = Math.max(0, p.y + dragOffset.y / tile)
                if (snap) {
                    x = Math.round(x / cellW) * cellW
                    y = Math.round(y / cellH) * cellH
                }
                next[key] = { x: x, y: y }
            }
            cancelMove()
            pinAll()
            mediaPool.setFreeformPositions(next)
        }
        // Saves where the auto-placed tiles are, so moving one tile doesn't
        // reshuffle the ones that were only filling the grid.
        function pinAll() {
            const saved = mediaPool.freeformPositions()
            const pins = {}
            for (const key in placed)
                if (!saved[key])
                    pins[key] = placed[key]
            if (Object.keys(pins).length > 0)
                mediaPool.setFreeformPositions(pins)
        }

        WheelHandler {
            // Ctrl+wheel changes the clip size, as the zoom slider does.
            acceptedModifiers: Qt.ControlModifier
            onWheel: (event) => mediaPool.freeformTileSize = mediaPool.freeformTileSize * (event.angleDelta.y > 0 ? 1.1 : 1 / 1.1)
        }

        // Empty canvas: click clears the selection, drag draws a marquee.
        MouseArea {
            width: area.contentWidth
            height: area.contentHeight
            preventStealing: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            property point from
            property var base: []
            onPressed: (event) => {
                bin.activate()
                bin.renamingKey = ""
                from = Qt.point(event.x, event.y)
                base = (event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) ? bin.selected : []
                bin.setSelection(base)
                if (event.button === Qt.RightButton)
                    bin.showMenu(null)
            }
            onPositionChanged: (event) => {
                if (!(pressedButtons & Qt.LeftButton))
                    return
                const x0 = Math.min(from.x, event.x), x1 = Math.max(from.x, event.x)
                const y0 = Math.min(from.y, event.y), y1 = Math.max(from.y, event.y)
                marquee.x = x0; marquee.y = y0; marquee.width = x1 - x0; marquee.height = y1 - y0
                marquee.visible = true
                const hits = []
                for (const r of bin.rows) {
                    const p = area.placed[r.item.path]
                    if (!p)
                        continue
                    const tx = p.x * area.tile, ty = p.y * area.tile
                    if (tx < x1 && tx + area.tile > x0 && ty < y1 && ty + area.tile * 9 / 16 + 28 > y0 && !base.includes(r.item.path))
                        hits.push(r.item.path)
                }
                bin.setSelection(base.concat(hits))
            }
            onReleased: marquee.visible = false
            onDoubleClicked: Ui.run("file.import")
        }
        Repeater {
            model: bin.freeformMode ? bin.rows : []
            delegate: freeformDelegate
        }
        Rectangle {
            id: marquee
            visible: false
            z: 10
            color: Qt.alpha(Style.accent, 0.15)
            border.color: Style.accent
        }
    }

    PMenu {
        id: freeformMenu
        PMenuItem { command: "project.alignToGrid" }
        PMenuItem { command: "project.resetToGrid" }
        PMenuSeparator {}
        PMenu {
            title: qsTr("Clip Size")
            Repeater {
                model: [[qsTr("Small"), 100], [qsTr("Medium"), 150], [qsTr("Large"), 220], [qsTr("Extra Large"), 320]]
                PMenuItem {
                    required property var modelData
                    text: modelData[0]
                    checkable: true
                    checked: Math.abs(mediaPool.freeformTileSize - modelData[1]) < 1
                    onTriggered: mediaPool.freeformTileSize = modelData[1]
                }
            }
        }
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
        PMenuSeparator { visible: bin.freeformMode; height: visible ? implicitHeight : 0 }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; command: "project.alignToGrid" }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; command: "project.resetToGrid" }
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
