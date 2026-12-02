import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere 25's Properties panel: the everyday properties of whatever is
// selected in the timeline (Transform, Opacity and Blend Mode, Volume and
// Pan, Speed, and a graphic's own text and appearance), editable in place.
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

    function refresh() {
        const list = ids.length ? timeline.sharedProperties(ids, program.position) : []
        const first = ids.length ? timeline.clip(ids[0], program.position) : ({})
        const speed = speedOf(ids)
        const key = JSON.stringify([list, ids, first.name, speed])
        if (key === groupsKey)
            return
        groupsKey = key
        groups = list
        clipData = first
        speedInfo = speed
    }
    onIdsChanged: refresh()
    Connections { target: timeline; function onChanged() { panel.refresh() } }
    Connections { target: program; function onPositionChanged() { if (panel.visible) panel.refresh() } }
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

    Flickable {
        WheelScroller {}
        anchors.fill: parent
        anchors.margins: 8
        visible: panel.ids.length > 0
        clip: true
        contentHeight: column.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: PScrollBar {}
        Column {
            id: column
            width: parent.width
            spacing: 2
            Text {
                objectName: "propertiesTitle"
                width: parent.width
                elide: Text.ElideRight
                text: panel.ids.length > 1 ? qsTr("%n clips selected", "", panel.ids.length) : (panel.clipData.name || "")
                color: Style.text
                font.pixelSize: Style.body
                font.weight: Font.DemiBold
            }
            Text {
                width: parent.width
                visible: panel.ids.length > 1
                wrapMode: Text.Wrap
                text: qsTr("Changes apply to every selected clip; a dash marks values that differ.")
                color: Style.textFaint
                font.pixelSize: Style.small
            }

            Repeater {
                model: panel.groups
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
                            Text {
                                Layout.preferredWidth: Math.min(130, group.width * 0.45)
                                text: prop.modelData.label + (prop.modelData.animated ? " ◆" : "")
                                color: Style.textDim
                                font.pixelSize: Style.small
                                elide: Text.ElideRight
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
                                visible: prop.isSwitch
                                Layout.fillWidth: true
                                text: prop.modelData.mixed ? "—" : ""
                                checked: !prop.modelData.mixed && prop.modelData.value >= 0.5
                                onToggled: panel.set(group.modelData.type, prop.modelData.key, checked ? 1 : 0)
                            }
                        }
                    }
                }
            }

            // Speed: the clips' own, not an effect's.
            Rectangle {
                width: parent.width
                height: 24
                visible: panel.speedInfo.any
                color: Style.panelAlt
                radius: 3
                Text { x: 6; anchors.verticalCenter: parent.verticalCenter; text: "▾ " + qsTr("Speed"); color: Style.text; font.pixelSize: Style.small; font.weight: Font.DemiBold }
            }
            RowLayout {
                width: parent.width
                height: 24
                visible: panel.speedInfo.any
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

            Item { width: 1; height: 8 }
            Flow {
                width: parent.width
                spacing: 6
                PButton { text: qsTr("Effect Controls"); onClicked: Ui.showPanel("effectControls") }
                PButton { text: qsTr("Lumetri Color"); visible: panel.clipData.isVideo === true; onClicked: Ui.showPanel("lumetri") }
                PButton { text: qsTr("Essential Sound"); visible: panel.clipData.isVideo === false; onClicked: Ui.showPanel("sound") }
            }
        }
    }
}
