import QtQuick
import QtQuick.Layouts

// One frame of the workspace. Its tabs are the panels Ui.layout puts in
// this slot; the panels themselves are single Items that move between
// frames, so a monitor keeps its state wherever it docks. Drag a tab onto
// another frame to move it there, right-click a tab or use the panel menu
// to close, move or maximize it.
Rectangle {
    id: frame
    property string slot
    // The maximized view shows another frame's panels without being in the
    // layout itself.
    property string showSlot: slot
    readonly property var panels: (Ui.layout.frames || {})[showSlot] || []
    readonly property string currentId: { Ui.layout; return Ui.currentOf(showSlot) }
    readonly property string panelId: currentId
    // A floating window's frame: its tabs don't drag (the drag proxy lives
    // in the main window), the menu docks them back instead.
    readonly property bool floating: Ui.isFloating(showSlot)
    // Where a panel undocked from here opens: over the frame, in screen terms.
    function undockGeometry(offsetX, offsetY) {
        const p = frame.mapToGlobal(offsetX || 0, offsetY || 0)
        return { x: Math.round(p.x), y: Math.round(p.y), width: Math.max(320, Math.round(frame.width)), height: Math.max(240, Math.round(frame.height)) }
    }

    color: Style.panel
    radius: Style.radius
    border.width: 1
    border.color: Ui.activePanel === currentId && currentId !== "" ? Style.accent : Style.border
    clip: true

    HoverHandler {
        onHoveredChanged: if (hovered && frame.currentId !== "") Ui.hoveredPanel = frame.currentId
    }

    // ---- Owning the panel Items -------------------------------------------------
    // A visible frame takes its current panel into `holder` and returns the
    // one it showed before to the pool. Hidden frames (behind a maximized
    // panel) leave things alone.
    function claim() {
        if (!visible || !holder)
            return
        const item = Ui.panelItems[currentId]
        for (let i = holder.children.length - 1; i >= 0; --i) {
            const child = holder.children[i]
            if (child !== item && Ui.panelPool)
                child.parent = Ui.panelPool
        }
        if (item && item.parent !== holder) {
            item.parent = holder
            item.anchors.fill = holder
        }
    }
    onCurrentIdChanged: Qt.callLater(claim)
    onVisibleChanged: Qt.callLater(claim)
    Component.onCompleted: Qt.callLater(claim)
    Connections {
        target: Ui
        function onPanelItemsChanged() { Qt.callLater(frame.claim) }
        function onLayoutApplied() { Qt.callLater(frame.claim) }
    }

    Rectangle {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 1 }
        height: 28
        color: headerDrop.containsDrag ? Qt.alpha(Style.accent, 0.25) : Style.header

        // The tabs scroll sideways when they don't fit: the wheel or a
        // trackpad swipe moves them, and the current one is kept in view.
        // Each tab is as wide as its bold label, so picking one never shifts
        // its neighbours.
        Flickable {
            id: tabStrip
            anchors { left: parent.left; leftMargin: 4; top: parent.top; bottom: parent.bottom; right: tabTools.left }
            contentWidth: tabRow.width
            contentHeight: height
            flickableDirection: Flickable.HorizontalFlick
            boundsBehavior: Flickable.StopAtBounds
            interactive: false // tabs drag panels; the wheel and trackpad scroll
            clip: true
            function ensureVisible(item) {
                if (!item || contentWidth <= width)
                    return
                if (item.x < contentX)
                    scrollTo(item.x)
                else if (item.x + item.width > contentX + width)
                    scrollTo(item.x + item.width - width)
            }
            function scrollTo(x) {
                scrollAnim.stop()
                scrollAnim.to = Math.max(0, Math.min(contentWidth - width, x))
                scrollAnim.start()
            }
            NumberAnimation { id: scrollAnim; target: tabStrip; property: "contentX"; duration: 140; easing.type: Easing.OutCubic }
            onWidthChanged: if (contentX > Math.max(0, contentWidth - width)) contentX = Math.max(0, contentWidth - width)
            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: (event) => {
                    const pixel = event.pixelDelta.x !== 0 || event.pixelDelta.y !== 0
                    const d = pixel ? (Math.abs(event.pixelDelta.x) > Math.abs(event.pixelDelta.y) ? -event.pixelDelta.x : -event.pixelDelta.y)
                                    : -(Math.abs(event.angleDelta.x) > Math.abs(event.angleDelta.y) ? event.angleDelta.x : event.angleDelta.y) / 2
                    scrollAnim.stop()
                    tabStrip.contentX = Math.max(0, Math.min(tabStrip.contentWidth - tabStrip.width, tabStrip.contentX + d))
                }
            }
        Row {
            id: tabRow
            height: tabStrip.height
            spacing: 0
            Repeater {
                model: frame.panels
                Item {
                    id: tab
                    required property string modelData
                    required property int index
                    readonly property bool current: modelData === frame.currentId
                    onCurrentChanged: if (current) Qt.callLater(tabStrip.ensureVisible, tab)
                    TextMetrics { id: boldMetrics; font.family: Style.font; font.pixelSize: Style.body; font.weight: Font.DemiBold; text: tabLabel.text }
                    width: Math.ceil(boldMetrics.advanceWidth) + 22
                    height: parent.height
                    Text {
                        id: tabLabel
                        anchors.centerIn: parent
                        text: Ui.panelTitle(tab.modelData)
                        color: tab.current ? Style.strong : tabMouse.containsMouse ? Style.text : Style.textDim
                        font.family: Style.font
                        font.pixelSize: Style.body
                        font.weight: tab.current ? Font.DemiBold : Font.Normal
                        renderType: Text.NativeRendering
                    }
                    Rectangle {
                        visible: tab.current
                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 8; rightMargin: 8 }
                        height: 2
                        radius: 1
                        color: Ui.activePanel === tab.modelData ? Style.accent : Style.gray(0.55)
                    }
                    MouseArea {
                        id: tabMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        drag.target: frame.floating ? null : Ui.dragProxy
                        drag.threshold: 10
                        onPositionChanged: (event) => { if (!pressed) Ui.placeDragProxy(this, event.x, event.y) }
                        onPressed: (event) => {
                            Ui.placeDragProxy(this, event.x, event.y)
                            Ui.setCurrent(frame.showSlot, tab.modelData)
                            Ui.activePanel = tab.modelData
                            if (event.button === Qt.RightButton) {
                                frame.menuPanel = tab.modelData
                                panelMenu.popup()
                            }
                        }
                        drag.onActiveChanged: {
                            if (drag.active) {
                                Ui.dragPanel = tab.modelData
                                Ui.dragProxy.label = Ui.panelTitle(tab.modelData)
                                Ui.dragProxy.Drag.keys = ["premiercro/panel"]
                                Ui.dragProxy.Drag.active = true
                            } else if (keymap.keyboardModifiers() & Qt.ControlModifier) {
                                // Ctrl-drag: the panel floats where I let go.
                                Ui.dragProxy.Drag.cancel()
                                Ui.dragProxy.Drag.active = false
                                Ui.dragPanel = ""
                                const p = Ui.dragProxy.mapToGlobal(0, 0)
                                Ui.undockPanel(tab.modelData, { x: Math.round(p.x), y: Math.round(p.y),
                                                                width: Math.max(320, Math.round(frame.width)), height: Math.max(240, Math.round(frame.height)) })
                            } else {
                                if (Ui.dragProxy.Drag.active)
                                    Ui.dragProxy.Drag.drop()
                                Ui.dragProxy.Drag.active = false
                                Ui.dragPanel = ""
                            }
                        }
                        onDoubleClicked: if (!frame.floating) Ui.maximizedPanel = Ui.maximizedPanel === tab.modelData ? "" : tab.modelData
                    }
                }
            }
        }
        }
        // The edge fade, the >> list of every tab when some are scrolled
        // away, and the panel menu.
        Rectangle {
            visible: tabStrip.contentX > 1
            anchors { left: tabStrip.left; top: tabStrip.top; bottom: tabStrip.bottom }
            width: 18
            gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: Style.header } GradientStop { position: 1; color: Qt.alpha(Style.header, 0) } }
        }
        Rectangle {
            visible: tabStrip.contentX < tabStrip.contentWidth - tabStrip.width - 1
            anchors { right: tabStrip.right; top: tabStrip.top; bottom: tabStrip.bottom }
            width: 18
            gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: Qt.alpha(Style.header, 0) } GradientStop { position: 1; color: Style.header } }
        }
        Row {
            id: tabTools
            anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter }
            IconButton {
                objectName: "tabOverflow"
                width: 22
                implicitHeight: 22
                visible: tabStrip.contentWidth > tabStrip.width + 1
                icon: "chevronsRight"
                iconSize: 13
                tip: qsTr("All Panels in Group")
                onClicked: tabListMenu.popup(this, 0, height)
                PMenu {
                    id: tabListMenu
                    Instantiator {
                        model: frame.panels
                        onObjectAdded: (index, object) => tabListMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => tabListMenu.removeItem(object)
                        delegate: PMenuItem {
                            text: Ui.panelTitle(modelData)
                            checkable: true
                            checked: modelData === frame.currentId
                            onTriggered: { Ui.setCurrent(frame.showSlot, modelData); Ui.activePanel = modelData }
                        }
                    }
                }
            }
            IconButton {
                width: 22
                implicitHeight: 22
                icon: "hamburger"
                iconSize: 14
                visible: frame.currentId !== ""
                tip: qsTr("Panel menu")
                onClicked: {
                    frame.menuPanel = frame.currentId
                    panelMenu.popup(this, 0, height)
                }
            }
        }
        // Drop a dragged tab on the tab bar to move the panel here.
        DropArea {
            id: headerDrop
            anchors.fill: parent
            keys: ["premiercro/panel"]
            onDropped: (drop) => {
                let index = frame.panels.length
                const x = drop.x - tabStrip.x + tabStrip.contentX
                for (let i = 0; i < tabRow.children.length; ++i) {
                    const child = tabRow.children[i]
                    if (child.modelData !== undefined && x < child.x + child.width / 2) {
                        index = child.index
                        break
                    }
                }
                Ui.movePanel(Ui.dragPanel, frame.showSlot, index)
            }
        }
    }

    Item {
        id: holder
        anchors { left: parent.left; right: parent.right; top: header.bottom; bottom: parent.bottom; margins: 1 }
    }
    // Dropping a tab over the content moves it here too, highlighted.
    DropArea {
        id: bodyDrop
        anchors.fill: holder
        keys: ["premiercro/panel"]
        onDropped: Ui.movePanel(Ui.dragPanel, frame.showSlot, -1)
        Rectangle {
            anchors.fill: parent
            visible: bodyDrop.containsDrag
            color: Qt.alpha(Style.accent, 0.18)
            border.color: Style.accent
            border.width: 2
        }
    }
    Text {
        anchors.centerIn: holder
        visible: frame.panels.length === 0
        text: qsTr("Drag a panel's tab here, or open one from the Window menu.")
        color: Style.textFaint
        font.pixelSize: Style.body
        width: Math.min(260, holder.width - 20)
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
    }

    property string menuPanel: ""
    PMenu {
        id: panelMenu
        PMenuItem { text: qsTr("Close Panel"); onTriggered: Ui.closePanel(frame.menuPanel) }
        PMenuItem { text: qsTr("Undock Panel"); enabled: !frame.floating || frame.panels.length > 1; onTriggered: Ui.undockPanel(frame.menuPanel, frame.undockGeometry(24, 24)) }
        PMenuItem { text: qsTr("Undock Panel Group"); enabled: !frame.floating && frame.panels.length > 0; onTriggered: Ui.undockGroup(frame.showSlot, frame.undockGeometry(24, 24)) }
        PMenuItem { text: qsTr("Dock Panel"); visible: frame.floating; height: visible ? implicitHeight : 0; onTriggered: Ui.dockPanel(frame.menuPanel) }
        PMenuItem {
            text: qsTr("Close Panel Group")
            enabled: frame.panels.length > 0
            onTriggered: { if (frame.floating) Ui.closeFloating(frame.showSlot); else for (const id of frame.panels.slice()) Ui.closePanel(id) }
        }
        PMenuItem {
            text: Ui.maximizedPanel !== "" ? qsTr("Restore Frame Size") : qsTr("Maximize Frame")
            enabled: !frame.floating
            onTriggered: Ui.maximizedPanel = Ui.maximizedPanel !== "" ? "" : frame.menuPanel
        }
        PMenu {
            title: qsTr("Move Panel To")
            Repeater {
                model: [{ slot: "A", name: qsTr("Top Left Frame") }, { slot: "B", name: qsTr("Top Middle Frame") },
                        { slot: "C", name: qsTr("Top Right Frame") }, { slot: "D", name: qsTr("Bottom Left Frame") }]
                PMenuItem {
                    required property var modelData
                    text: modelData.name
                    enabled: modelData.slot !== frame.showSlot
                    onTriggered: Ui.movePanel(frame.menuPanel, modelData.slot, -1)
                }
            }
        }
        PMenuSeparator {}
        // The panel's own commands, as Premiere's panel menus offer.
        Repeater {
            model: ({
                project: ["project.newBin", "file.import", "project.listView", "project.iconView", "project.freeformView",
                          "project.alignToGrid", "project.resetToGrid", "file.linkMedia", "project.newSearchBin",
                          "panel.project.toggleView", "panel.project.thumbnails", "project.multicamThumbsGrid",
                          "project.multicamThumbsCamera", "panel.project.hoverScrub",
                          "panel.project.previewArea", "panel.project.refreshSort", "panel.project.metadataDisplay",
                          "panel.project.fontSmall", "panel.project.fontMedium", "panel.project.fontLarge",
                          "panel.project.fontExtraLarge", "project.automate", "project.readOnly"],
                markers: ["markers.add", "markers.clearAll"],
                program: ["view.safeMargins", "file.exportFrame", "view.rulers", "view.guides", "view.addGuide", "monitor.buttonEditor"],
                source: ["view.safeMargins", "monitor.buttonEditor"],
                effects: ["effects.importPremiere"],
                lumetri: ["lumetri.browseLook", "lumetri.saveCube"],
                effectControls: ["effectControls.timelineView", "effectControls.pinToClip", "effectControls.snap", "effectControls.audioUnits",
                                 "effectControls.loopAudio", "effectControls.audioPlayback",
                                 "effectControls.filterKeyframed", "effectControls.effectEnabled", "effectControls.removeEffects",
                                 "effectControls.removeSelectedEffect", "effectControls.savePreset"],
                history: ["edit.undo", "edit.redo"]
            })[frame.menuPanel] || []
            PMenuItem {
                required property string modelData
                command: modelData
                // Toggles (Thumbnails, Hover Scrub...) show their tick.
                readonly property var tick: Ui.commandChecked(modelData)
                checkable: tick !== undefined
                checked: tick === true
            }
        }
    }
}
