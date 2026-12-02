import QtQuick
import QtQuick.Layouts
import Premiercro

// Lumetri Scopes: what the Program monitor shows, measured. As in
// Premiere, the panel menu (or a right-click) turns each scope on or off,
// so several can show at once, and holds the Waveform and Parade types,
// the colorspace, the scale and Clamp Signal. The slider sets brightness.
Rectangle {
    id: panel
    color: "black"
    // The scopes showing, in Premiere's order.
    property var shown: ["waveform"]
    property string waveformType: "luma" // luma, rgb, yc, ycNoChroma
    property string paradeType: "rgb"    // rgb, yuv, rgbWhite, yuvWhite
    property string colorspace: "auto"   // auto, rec601, rec709, rec2100
    property string scale: "8bit"        // 8bit, float
    property bool clamp: false
    readonly property var kinds: [
        { id: "vectorscope", name: qsTr("Vectorscope YUV") },
        { id: "vectorscopeHls", name: qsTr("Vectorscope HLS") },
        { id: "histogram", name: qsTr("Histogram") },
        { id: "parade", name: qsTr("Parade") },
        { id: "waveform", name: qsTr("Waveform") }
    ]
    readonly property var waveformTypes: [
        { id: "rgb", name: qsTr("RGB") }, { id: "luma", name: qsTr("Luma") },
        { id: "yc", name: qsTr("YC") }, { id: "ycNoChroma", name: qsTr("YC no Chroma") }
    ]
    readonly property var paradeTypes: [
        { id: "rgb", name: qsTr("RGB") }, { id: "yuv", name: qsTr("YUV") },
        { id: "rgbWhite", name: qsTr("RGB-White") }, { id: "yuvWhite", name: qsTr("YUV-White") }
    ]
    readonly property var colorspaces: [
        { id: "auto", name: qsTr("Automatic") }, { id: "rec601", name: qsTr("Rec. 601") },
        { id: "rec709", name: qsTr("Rec. 709") }, { id: "rec2100", name: qsTr("Rec. 2100") }
    ]
    // Premiere's presets, as scope sets.
    readonly property var presets: [
        { name: qsTr("Premiere 4 Scope YUV"), shown: ["vectorscope", "histogram", "parade", "waveform"], parade: "yuv", waveform: "luma" },
        { name: qsTr("Premiere 4 Scope RGB"), shown: ["vectorscope", "histogram", "parade", "waveform"], parade: "rgb", waveform: "rgb" },
        { name: qsTr("Premiere YC Waveform"), shown: ["waveform"], waveform: "yc" },
        { name: qsTr("Premiere RGB Parade"), shown: ["parade"], parade: "rgb" },
        { name: qsTr("Premiere YUV Parade"), shown: ["parade"], parade: "yuv" },
        { name: qsTr("Vectorscope YUV"), shown: ["vectorscope"] },
        { name: qsTr("Vectorscope HLS"), shown: ["vectorscopeHls"] },
        { name: qsTr("Histogram"), shown: ["histogram"] },
        { name: qsTr("Luma Waveform"), shown: ["waveform"], waveform: "luma" }
    ]

    function toggle(id) {
        const next = shown.slice()
        const i = next.indexOf(id)
        if (i >= 0) {
            if (next.length > 1)
                next.splice(i, 1)
        } else {
            next.push(id)
        }
        shown = kinds.map(k => k.id).filter(k => next.includes(k))
    }
    function applyPreset(preset) {
        shown = preset.shown.slice()
        if (preset.parade) paradeType = preset.parade
        if (preset.waveform) waveformType = preset.waveform
    }
    // The ScopeItem mode for a shown scope.
    function modeFor(id) {
        if (id !== "waveform")
            return id
        return { luma: "waveform", rgb: "waveformRgb", yc: "waveformYc", ycNoChroma: "waveformYcNoChroma" }[waveformType]
    }
    function titleFor(id) {
        if (id === "waveform")
            return qsTr("Waveform (%1)").arg(waveformTypes.find(t => t.id === waveformType).name)
        if (id === "parade")
            return qsTr("Parade (%1)").arg(paradeTypes.find(t => t.id === paradeType).name)
        return kinds.find(k => k.id === id).name
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        GridLayout {
            id: grid
            Layout.fillWidth: true
            Layout.fillHeight: true
            columns: panel.shown.length > 1 ? 2 : 1
            rowSpacing: 1
            columnSpacing: 1
            Repeater {
                model: panel.shown
                Scope {
                    id: scope
                    required property string modelData
                    required property int index
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    // An odd one out takes the whole last row.
                    Layout.columnSpan: grid.columns === 2 && index === panel.shown.length - 1 && panel.shown.length % 2 === 1 ? 2 : 1
                    mode: panel.modeFor(modelData)
                    brightness: brightnessSlider.value
                    paradeType: panel.paradeType
                    colorspace: panel.colorspace
                    scale: panel.scale
                    clamp: panel.clamp
                    Text {
                        visible: panel.shown.length > 1
                        anchors { right: parent.right; top: parent.top; margins: 4 }
                        text: panel.titleFor(scope.modelData)
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.RightButton
                        onPressed: modeMenu.popup()
                    }
                    Text {
                        anchors.centerIn: parent
                        visible: !scope.hasFrame && scope.index === 0
                        text: qsTr("Scopes measure the Program monitor. Play or move the playhead to fill them.")
                        color: Style.textFaint
                        font.pixelSize: Style.body
                        width: parent.width - 40
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                    }
                }
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 30
            color: Style.header
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                spacing: 8
                IconButton {
                    id: menuButton
                    icon: "settings"
                    iconSize: 13
                    tip: qsTr("Scopes, types, colorspace and presets")
                    onClicked: modeMenu.popup(menuButton, 0, -modeMenu.height)
                }
                PComboBox {
                    Layout.preferredWidth: 170
                    readonly property var entries: panel.kinds.map(k => k.id)
                    model: panel.kinds.map(k => panel.titleFor(k.id))
                    // One scope picks it; several show as a preset would.
                    currentIndex: panel.shown.length === 1 ? entries.indexOf(panel.shown[0]) : -1
                    displayText: panel.shown.length === 1 ? panel.titleFor(panel.shown[0]) : qsTr("%1 scopes").arg(panel.shown.length)
                    onActivated: (index) => panel.shown = [entries[index]]
                }
                PComboBox {
                    Layout.preferredWidth: 100
                    model: panel.colorspaces.map(c => c.name)
                    currentIndex: panel.colorspaces.findIndex(c => c.id === panel.colorspace)
                    onActivated: (index) => panel.colorspace = panel.colorspaces[index].id
                }
                PCheckBox {
                    text: qsTr("Clamp")
                    checked: panel.clamp
                    onToggled: panel.clamp = checked
                    PTip { text: qsTr("Clamp Signal: cut the waveform off at 0 and 100 IRE"); visible: parent.hovered }
                }
                Item { Layout.fillWidth: true }
                Text { text: qsTr("Brightness"); color: Style.textDim; font.pixelSize: Style.small }
                PSlider {
                    id: brightnessSlider
                    Layout.preferredWidth: 100
                    from: 0.25
                    to: 4
                    value: 1
                }
            }
        }
    }
    PMenu {
        id: modeMenu
        Repeater {
            model: panel.kinds
            PMenuItem {
                required property var modelData
                text: modelData.name
                checkable: true
                checked: panel.shown.includes(modelData.id)
                onTriggered: panel.toggle(modelData.id)
            }
        }
        PMenuSeparator {}
        PMenu {
            title: qsTr("Presets")
            Repeater {
                model: panel.presets
                PMenuItem {
                    required property var modelData
                    text: modelData.name
                    onTriggered: panel.applyPreset(modelData)
                }
            }
        }
        PMenu {
            title: qsTr("Waveform Type")
            Repeater {
                model: panel.waveformTypes
                PMenuItem {
                    required property var modelData
                    text: modelData.name
                    checkable: true
                    checked: panel.waveformType === modelData.id
                    onTriggered: panel.waveformType = modelData.id
                }
            }
        }
        PMenu {
            title: qsTr("Parade Type")
            Repeater {
                model: panel.paradeTypes
                PMenuItem {
                    required property var modelData
                    text: modelData.name
                    checkable: true
                    checked: panel.paradeType === modelData.id
                    onTriggered: panel.paradeType = modelData.id
                }
            }
        }
        PMenu {
            title: qsTr("Colorspace")
            Repeater {
                model: panel.colorspaces
                PMenuItem {
                    required property var modelData
                    text: modelData.name
                    checkable: true
                    checked: panel.colorspace === modelData.id
                    onTriggered: panel.colorspace = modelData.id
                }
            }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("8 bit"); checkable: true; checked: panel.scale === "8bit"; onTriggered: panel.scale = "8bit" }
        PMenuItem { text: qsTr("Float"); checkable: true; checked: panel.scale === "float"; onTriggered: panel.scale = "float" }
        PMenuItem { text: qsTr("Clamp Signal"); checkable: true; checked: panel.clamp; onTriggered: panel.clamp = !panel.clamp }
    }
}
