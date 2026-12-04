import QtQuick
import QtQuick.Layouts

// Remove Background's setup rows in Effect Controls, above its numbers:
// the subject brushes (Select Subject and Exclude, with the brush size),
// clearing a frame's strokes, the clean plate, the smart key and the
// analysis' progress.
Column {
    id: setup
    objectName: "matteSetup"
    property int clipId
    property int effectIndex
    property var fx: ({})
    property real leftWidth: 300
    readonly property int method: {
        const m = (fx.params || []).find(p => p.key === "method")
        return m ? Math.round(m.value) : 0
    }
    readonly property bool hasSubject: ((fx.strings || []).find(s => s.key === "strokes") || {}).value ? true : false
    readonly property bool hasPlate: ((fx.strings || []).find(s => s.key === "plate") || {}).value ? true : false
    // Strokes on the frame under the playhead, refreshed as the effect changes.
    readonly property int frameStrokes: {
        setup.fx
        return matteTool.strokeCount(clipId, program.position)
    }
    width: leftWidth
    spacing: 2
    topPadding: 2
    bottomPadding: 2

    component Label: Text {
        Layout.preferredWidth: 110
        color: Style.text
        font.pixelSize: Style.body
        elide: Text.ElideRight
    }

    RowLayout {
        width: setup.leftWidth
        height: 26
        spacing: 6
        Item { Layout.preferredWidth: 44 }
        Label { text: setup.method === 0 ? qsTr("Subject") : qsTr("Clean Plate") }
        IconButton {
            objectName: "matteInclude"
            visible: setup.method === 0
            icon: "objectMask"
            iconSize: 14
            checked: Ui.tool === "matteInclude"
            tip: qsTr("Select Subject: click or paint the subject in the Program Monitor (Alt paints backdrop)")
            onClicked: Ui.tool = checked ? "select" : "matteInclude"
        }
        IconButton {
            objectName: "matteExclude"
            visible: setup.method === 0
            icon: "pencil"
            iconSize: 14
            tint: Style.danger
            checked: Ui.tool === "matteExclude"
            tip: qsTr("Exclude: paint what is not the subject")
            onClicked: Ui.tool = checked ? "select" : "matteExclude"
        }
        HotNumber {
            objectName: "matteBrushSize"
            visible: setup.method === 0
            value: prefs.matteBrushSize || 2
            from: 0.2
            to: 20
            step: 0.1
            decimals: 1
            suffix: " %"
            onEdited: (v) => prefs.set("matteBrushSize", v)
        }
        IconButton {
            visible: setup.method === 0 && setup.frameStrokes > 0
            icon: "trash"
            iconSize: 12
            tip: qsTr("Clear this frame's strokes (%1)").arg(setup.frameStrokes)
            onClicked: matteTool.clearStrokes(setup.clipId, program.position, false)
        }
        PButton {
            objectName: "matteSetPlate"
            visible: setup.method === 1
            compact: true
            implicitHeight: 20
            text: setup.hasPlate ? qsTr("Use This Frame") : qsTr("Set to This Frame")
            onClicked: matteTool.setCleanPlate(setup.clipId, program.position)
        }
        Item { Layout.fillWidth: true }
    }

    RowLayout {
        width: setup.leftWidth
        height: 26
        spacing: 6
        Item { Layout.preferredWidth: 44 }
        Label { text: qsTr("Analysis") }
        Text {
            objectName: "matteStatus"
            Layout.fillWidth: true
            color: Style.textDim
            font.pixelSize: Style.small
            elide: Text.ElideRight
            text: matteTool.busy ? qsTr("Analyzing in background (%1%)").arg(Math.round(matteTool.progress * 100))
                : setup.method === 0 ? (setup.hasSubject ? qsTr("Subject selected") : qsTr("Click the subject in the Program Monitor"))
                : (setup.hasPlate ? qsTr("Clean plate set") : qsTr("Go to a frame without the subject and set it"))
        }
        PButton {
            objectName: "matteSmartKey"
            compact: true
            implicitHeight: 20
            text: qsTr("Smart Key")
            onClicked: matteTool.smartKey(setup.clipId, program.position)
            PTip { visible: parent.hovered; text: qsTr("Sample the backdrop here and add Ultra Key tuned to it, for green and blue screens") }
        }
        PButton {
            objectName: "matteExportAlpha"
            compact: true
            implicitHeight: 20
            text: qsTr("Export Alpha")
            // ProRes 4444 with its alpha channel, the background left clear.
            onClicked: {
                exportDialog.open()
                exportDialog.presetId = "prores_4444"
                exportDialog.set("alpha", true)
                const caps = exporter.capabilities("prores_4444")
                if (caps.alphaNeedsProfile)
                    exportDialog.set("profile", caps.alphaNeedsProfile)
            }
            PTip { visible: parent.hovered; text: qsTr("Export the cut-out with transparency (set Background to Transparent)") }
        }
        IconButton {
            visible: setup.method === 0 && setup.hasSubject
            icon: "trashOutline"
            iconSize: 12
            tip: qsTr("Clear the subject on every frame")
            onClicked: matteTool.clearStrokes(setup.clipId, program.position, true)
        }
    }
}
