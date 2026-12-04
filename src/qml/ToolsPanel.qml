import QtQuick

// Premiere's Tools panel: rounded buttons that wrap into as many columns as
// the panel is wide, the active tool filled blue. Tools that share a slot
// (Track Select Forward and Backward, Ripple, Rolling and Rate Stretch, Slip
// and Slide, the shapes, the masks, Hand and Zoom) carry a small corner
// triangle; click it, press and hold, or right-click to pick another from a
// menu with their icons, and the slot keeps showing the last one used, as in
// Premiere.
Rectangle {
    id: panel
    color: Style.panel
    radius: Style.radius
    border.color: Style.border

    readonly property var tools: ({
        select: { icon: "select", tip: qsTr("Selection Tool"), key: "V" },
        trackForward: { icon: "trackForward", tip: qsTr("Track Select Forward Tool"), key: "A" },
        trackBackward: { icon: "trackBackward", tip: qsTr("Track Select Backward Tool"), key: "Shift+A" },
        ripple: { icon: "ripple", tip: qsTr("Ripple Edit Tool"), key: "B" },
        roll: { icon: "roll", tip: qsTr("Rolling Edit Tool"), key: "N" },
        rateStretch: { icon: "rateStretch", tip: qsTr("Rate Stretch Tool"), key: "R" },
        razor: { icon: "razor", tip: qsTr("Razor Tool"), key: "C" },
        spectralRepair: { icon: "spectralRepair", tip: qsTr("Spectral Repair Tool: drag over an audio clip's spectrogram to refill that area from the sound around it"), key: "" },
        slip: { icon: "slip", tip: qsTr("Slip Tool"), key: "Y" },
        slide: { icon: "slide", tip: qsTr("Slide Tool"), key: "U" },
        pen: { icon: "pen", tip: qsTr("Pen Tool: click a rubber band to add a keyframe"), key: "P" },
        hand: { icon: "hand", tip: qsTr("Hand Tool"), key: "H" },
        zoom: { icon: "zoom", tip: qsTr("Zoom Tool: click to zoom in, Alt-click to zoom out"), key: "Z" },
        type: { icon: "type", tip: qsTr("Type Tool: click in the Program Monitor"), key: "T" },
        verticalType: { icon: "verticalType", tip: qsTr("Vertical Type Tool: click in the Program Monitor"), key: "" },
        rectangle: { icon: "rectangle", tip: qsTr("Rectangle Tool: drag in the Program Monitor"), key: "" },
        ellipse: { icon: "ellipse", tip: qsTr("Ellipse Tool: drag in the Program Monitor"), key: "" },
        polygon: { icon: "polygon", tip: qsTr("Polygon Tool: drag in the Program Monitor"), key: "" },
        objectMask: { icon: "objectMask", tip: qsTr("Object Mask Tool: click an object in the Program Monitor to mask it"), key: "" },
        // Masks on the clip's Opacity, drawn in the Program Monitor.
        opacityEllipse: { icon: "maskEllipse", tip: qsTr("Ellipse Mask Tool: drag over the clip in the Program Monitor"), key: "" },
        opacityRect: { icon: "maskRect", tip: qsTr("Rectangle Mask Tool: drag over the clip in the Program Monitor"), key: "" },
        opacityPen: { icon: "maskPen", tip: qsTr("Pen Mask Tool: click points over the clip, Enter to close"), key: "" },
        // The Color workspace's mask tools: each adds a mask to the Color
        // panel's current Adjustment.
        maskObject: { icon: "objectMask", tip: qsTr("Object Mask Tool: click an object in the Program Monitor"), key: "" },
        maskEllipse: { icon: "maskEllipse", tip: qsTr("Ellipse Mask Tool: drag in the Program Monitor"), key: "" },
        maskRect: { icon: "maskRect", tip: qsTr("Rectangle Mask Tool: drag in the Program Monitor"), key: "" },
        maskPen: { icon: "maskPen", tip: qsTr("Pen Mask Tool: click points in the Program Monitor"), key: "" },
        maskHsl: { icon: "maskHsl", tip: qsTr("HSL Mask Tool: click a color in the Program Monitor"), key: "" },
        maskLuma: { icon: "maskLuma", tip: qsTr("Luminance Mask Tool: click a brightness in the Program Monitor"), key: "" }
    })
    readonly property var groups: Ui.workspace === "color"
        ? [["select"], ["maskObject", "maskEllipse", "maskRect", "maskPen", "maskHsl", "maskLuma"], ["hand", "zoom"]]
        : [["select"], ["trackForward", "trackBackward"], ["ripple", "roll", "rateStretch"],
           ["razor", "spectralRepair"], ["slip", "slide"], ["pen"], ["rectangle", "ellipse", "polygon"],
           ["opacityEllipse", "opacityRect", "opacityPen", "objectMask"], ["hand", "zoom"], ["type", "verticalType"]]
    // The tool each grouped slot shows: the last one picked from it.
    property var shown: ({})
    function front(group) {
        if (group.indexOf(Ui.tool) >= 0)
            return Ui.tool
        return shown[group[0]] || group[0]
    }
    function pick(group, id) {
        const next = Object.assign({}, shown)
        next[group[0]] = id
        shown = next
        Ui.tool = id
    }

    readonly property int cell: 26
    readonly property int columns: Math.max(1, Math.floor((width - 8) / (cell + 4)))
    // The strip's width for a given width: just wide enough for its columns.
    function fitWidth(w) { const n = Math.max(1, Math.round((w - 10) / (cell + 4))); return n * (cell + 4) + 10 }

    Flow {
        anchors { top: parent.top; topMargin: 8; horizontalCenter: parent.horizontalCenter }
        width: panel.columns * (panel.cell + 4) - 4
        spacing: 4
        Repeater {
            model: panel.groups
            IconButton {
                id: slot
                required property var modelData
                readonly property string toolId: panel.front(modelData)
                readonly property var tool: panel.tools[toolId]
                readonly property bool active: Ui.tool === toolId
                objectName: "tool-" + modelData[0]
                width: panel.cell
                height: panel.cell
                icon: tool.icon
                iconSize: 15
                tip: tool.tip
                shortcut: tool.key
                selected: active
                onClicked: Ui.tool = toolId
                onPressAndHold: if (modelData.length > 1) groupMenu.popup(slot, slot.width, 0)
                onRightClicked: if (modelData.length > 1) groupMenu.popup(slot, slot.width, 0)
                // The corner triangle of a slot holding several tools; a click
                // on it opens the slot's menu straight away.
                Icon {
                    visible: slot.modelData.length > 1
                    anchors { right: parent.right; bottom: parent.bottom; margins: 1 }
                    name: "cornerTriangle"
                    size: 6
                    color: slot.active ? "white" : Style.textDim
                }
                MouseArea {
                    visible: slot.modelData.length > 1
                    anchors { right: parent.right; bottom: parent.bottom }
                    width: 11
                    height: 11
                    onClicked: groupMenu.popup(slot, slot.width, 0)
                }
                PMenu {
                    id: groupMenu
                    implicitWidth: 260
                    Instantiator {
                        model: slot.modelData.length > 1 ? slot.modelData : []
                        onObjectAdded: (index, object) => groupMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => groupMenu.removeItem(object)
                        delegate: PMenuItem {
                            readonly property string toolId: modelData
                            text: panel.tools[toolId].tip.split(":")[0]
                            iconName: panel.tools[toolId].icon
                            shortcut: panel.tools[toolId].key
                            checkable: true
                            bullet: true
                            checked: Ui.tool === toolId
                            onTriggered: panel.pick(slot.modelData, toolId)
                        }
                    }
                }
            }
        }
    }
}
