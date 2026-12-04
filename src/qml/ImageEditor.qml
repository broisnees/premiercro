import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Image editor panel (A13): a still from the bin or a frame grabbed
// from the Program monitor, edited without touching the file. Every change
// is a step in the still's recipe (imageEditor, imageedit.h), which the
// timeline shows in place of the original; Revert drops it.
Item {
    id: panel
    // select, crop, erase, heal, clone, redact, arrow, box, text, highlight
    property string tool: "select"
    property real brushSize: 3 // % of the picture's height
    property string annotationColor: "#e8302a"
    property var cloneFrom: null // the Alt-clicked clone source, in result fractions
    property var cloneOffset: null // from the stroke's first point to that source
    readonly property var recipe: imageEditor.recipe
    readonly property var adjust: recipe.adjust || ({})
    readonly property bool hasPicture: imageEditor.path !== ""

    function aspectOf(index) { return [0, 1, 16 / 9, 9 / 16, 4 / 3, 4 / 5, 3 / 2][index] }

    component Heading: Text {
        Layout.topMargin: 6
        color: Style.text
        font.pixelSize: Style.body
        font.weight: Font.DemiBold
    }
    component Label: Text {
        Layout.preferredWidth: 92
        color: Style.textDim
        font.pixelSize: Style.small
        elide: Text.ElideRight
    }
    // One adjustment: label, slider and number. The slider only commits when
    // let go, so a drag is one undo step and one render.
    component AdjustRow: RowLayout {
        id: row
        property string key
        property alias label: name.text
        property real from: -100
        property real to: 100
        property real neutral: 0
        property int decimals: 0
        property var colors: []
        readonly property real current: panel.adjust[key] !== undefined ? panel.adjust[key] : neutral
        Layout.fillWidth: true
        spacing: 6
        Label { id: name }
        PSlider {
            objectName: "imageAdjust_" + row.key
            Layout.fillWidth: true
            enabled: panel.hasPicture
            from: row.from
            to: row.to
            value: row.current
            centered: row.neutral !== row.from
            trackColors: row.colors
            resetValue: row.neutral
            onPressedChanged: if (!pressed && Math.abs(value - row.current) > 1e-6) imageEditor.setAdjust(row.key, value)
            onMoved: if (!pressed) imageEditor.setAdjust(row.key, value)
        }
        HotNumber {
            Layout.preferredWidth: 40
            value: row.current
            from: row.from
            to: row.to
            decimals: row.decimals
            step: (row.to - row.from) / 400
            onEdited: (v) => imageEditor.setAdjust(row.key, v)
        }
    }
    component Tool: IconButton {
        property string name
        Layout.preferredWidth: 28
        Layout.preferredHeight: 28
        objectName: "imageTool_" + name
        selected: panel.tool === name
        enabled: panel.hasPicture
        onClicked: { panel.tool = name; panel.cloneFrom = null }
    }

    Connections {
        target: imageEditor
        function onOpened() { exportPath.text = panel.defaultExportPath() }
    }
    function defaultExportPath() {
        const path = imageEditor.path
        if (!path)
            return ""
        const dot = path.lastIndexOf(".")
        return (dot > path.lastIndexOf("/") ? path.slice(0, dot) : path) + "-edited." + formatBox.currentText
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6

        // Open, grab, history.
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            PComboBox {
                id: openBox
                objectName: "imageOpen"
                Layout.preferredWidth: 220
                property var items: []
                function reload() { items = imageEditor.stills() }
                model: items.length ? items.map(i => i.name) : [qsTr("No stills in the project")]
                currentIndex: Math.max(0, items.findIndex(i => i.path === imageEditor.path))
                onPressedChanged: if (pressed) reload()
                onActivated: (index) => { if (items[index]) imageEditor.open(items[index].path) }
                Component.onCompleted: reload()
                // While shown: an import's every file reloaded it, hidden.
                Connections { target: mediaPool; enabled: openBox.visible; function onCountChanged() { openBox.reload() } }
                onVisibleChanged: if (visible) reload()
            }
            PButton {
                objectName: "imageOpenSelected"
                text: qsTr("Open Selected")
                enabled: Ui.selectedMedia !== "" && !Ui.selectedMedia.startsWith("sequence://")
                onClicked: if (!imageEditor.open(Ui.selectedMedia)) Ui.toast(imageEditor.status())
            }
            PButton {
                objectName: "imageGrabFrame"
                text: qsTr("Grab Program Frame")
                onClicked: {
                    const folder = project.path ? project.path.slice(0, project.path.lastIndexOf("/")) + "/Frame Grabs" : ""
                    if (!imageEditor.grabProgramFrame(folder, Ui.projectBin))
                        Ui.toast(imageEditor.status())
                }
            }
            Item { Layout.fillWidth: true }
            Text {
                visible: imageEditor.busy
                text: qsTr("Rendering")
                color: Style.textDim
                font.pixelSize: Style.small
            }
            IconButton { objectName: "imageUndo"; icon: "undo"; tip: qsTr("Undo"); enabled: imageEditor.canUndo; onClicked: imageEditor.undo() }
            IconButton { objectName: "imageRedo"; icon: "redo"; tip: qsTr("Redo"); enabled: imageEditor.canRedo; onClicked: imageEditor.redo() }
            PButton {
                objectName: "imageRevert"
                text: qsTr("Revert")
                enabled: imageEditor.edited
                onClicked: imageEditor.revert()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 6

            // The tool strip.
            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                spacing: 2
                Tool { name: "select"; icon: "select"; tip: qsTr("Selection") }
                Tool { name: "crop"; icon: "transformBox"; tip: qsTr("Crop: drag the part to keep") }
                Tool { name: "erase"; icon: "pencil"; tip: qsTr("Object Eraser: brush over something to fill it in") }
                Tool { name: "heal"; icon: "plus"; tip: qsTr("Spot Healing: click a blemish") }
                Tool { name: "clone"; icon: "compare"; tip: qsTr("Clone Stamp: Alt-click the source, then paint") }
                Tool { name: "redact"; icon: "maskRect"; tip: qsTr("Redact: blur or pixelate what you paint") }
                Rectangle { Layout.preferredWidth: 28; Layout.preferredHeight: 1; color: Style.line }
                Tool { name: "arrow"; icon: "chevronRight"; tip: qsTr("Arrow") }
                Tool { name: "box"; icon: "rectangle"; tip: qsTr("Box") }
                Tool { name: "text"; icon: "type"; tip: qsTr("Text") }
                Tool { name: "highlight"; icon: "pen"; tip: qsTr("Highlighter") }
            }

            // The picture.
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: Style.panelAlt
                border.color: Style.border
                clip: true

                Text {
                    anchors.centerIn: parent
                    visible: !panel.hasPicture
                    width: parent.width - 40
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: qsTr("Open a still from the project, or grab the Program monitor's frame.")
                    color: Style.textDim
                    font.pixelSize: Style.body
                }
                Image {
                    id: preview
                    objectName: "imagePreview"
                    anchors.fill: parent
                    anchors.margins: 8
                    visible: panel.hasPicture
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    asynchronous: false
                    source: panel.hasPicture ? "image://imageedit/" + imageEditor.revision : ""
                    // Where the picture sits inside the Image item.
                    readonly property rect frame: Qt.rect((width - paintedWidth) / 2, (height - paintedHeight) / 2, paintedWidth, paintedHeight)
                }
                // Brushes and annotation drags, in result fractions.
                MouseArea {
                    id: brush
                    objectName: "imageBrush"
                    x: preview.x + preview.frame.x
                    y: preview.y + preview.frame.y
                    width: preview.frame.width
                    height: preview.frame.height
                    enabled: panel.hasPicture && panel.tool !== "select"
                    hoverEnabled: true
                    cursorShape: enabled ? Qt.CrossCursor : Qt.ArrowCursor
                    property var points: []
                    property point start
                    property point end
                    property bool dragging: false
                    readonly property bool painting: ["erase", "heal", "clone", "redact"].includes(panel.tool)
                    function fraction(mx, my) { return { x: Math.max(0, Math.min(1, mx / width)), y: Math.max(0, Math.min(1, my / height)) } }
                    function finish() {
                        if (painting) {
                            if (points.length)
                                imageEditor.addStroke(panel.tool, points, panel.brushSize / 100,
                                                      panel.tool === "clone" ? { from: panel.cloneOffset }
                                                                             : { mode: redactMode.currentIndex === 1 ? "pixelate" : "blur" })
                        } else if (panel.tool === "crop") {
                            // The box is of what shows, which is the current crop.
                            const c = panel.recipe.crop || [0, 0, 1, 1]
                            const x0 = Math.min(start.x, end.x), y0 = Math.min(start.y, end.y)
                            const w = Math.abs(end.x - start.x), h = Math.abs(end.y - start.y)
                            if (w > 0.01 && h > 0.01)
                                imageEditor.set("crop", [c[0] + x0 * c[2], c[1] + y0 * c[3], w * c[2], h * c[3]], qsTr("Crop"))
                        } else if (panel.tool === "text") {
                            if (annotationText.text.trim() !== "")
                                imageEditor.addAnnotation({ kind: "text", from: [start.x, start.y], to: [start.x, start.y], text: annotationText.text,
                                                            color: panel.annotationColor, size: 0.07 })
                        } else {
                            imageEditor.addAnnotation({ kind: panel.tool, from: [start.x, start.y], to: [end.x, end.y],
                                                        color: panel.tool === "highlight" ? "#ffe600" : panel.annotationColor, width: 3 })
                        }
                        points = []
                        dragging = false
                        stroke.requestPaint()
                    }
                    onPressed: (mouse) => {
                        const f = fraction(mouse.x, mouse.y)
                        if (panel.tool === "clone" && (mouse.modifiers & Qt.AltModifier)) {
                            panel.cloneFrom = f
                            return
                        }
                        if (panel.tool === "clone" && !panel.cloneFrom) {
                            Ui.toast(qsTr("Alt-click where the clone copies from first."))
                            return
                        }
                        start = Qt.point(f.x, f.y)
                        end = start
                        dragging = true
                        // A clone copies from the same offset all along the stroke.
                        if (panel.tool === "clone")
                            panel.cloneOffset = { x: panel.cloneFrom.x - f.x, y: panel.cloneFrom.y - f.y }
                        points = [f]
                        stroke.requestPaint()
                    }
                    onPositionChanged: (mouse) => {
                        if (!dragging)
                            return
                        const f = fraction(mouse.x, mouse.y)
                        end = Qt.point(f.x, f.y)
                        if (painting)
                            points = points.concat([f])
                        stroke.requestPaint()
                    }
                    onReleased: {
                        if (dragging)
                            finish()
                    }

                    Canvas {
                        id: stroke
                        anchors.fill: parent
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            if (!brush.dragging)
                                return
                            ctx.strokeStyle = panel.tool === "redact" ? "rgba(255,255,255,0.6)" : "rgba(230,60,60,0.55)"
                            ctx.lineCap = "round"
                            ctx.lineJoin = "round"
                            if (brush.painting) {
                                ctx.lineWidth = Math.max(2, panel.brushSize / 100 * height * 2)
                                ctx.beginPath()
                                brush.points.forEach((p, i) => i ? ctx.lineTo(p.x * width, p.y * height) : ctx.moveTo(p.x * width, p.y * height))
                                if (brush.points.length === 1)
                                    ctx.lineTo(brush.points[0].x * width + 0.1, brush.points[0].y * height)
                                ctx.stroke()
                            } else {
                                ctx.lineWidth = 2
                                ctx.strokeStyle = panel.tool === "crop" ? "white" : panel.annotationColor
                                const x0 = brush.start.x * width, y0 = brush.start.y * height, x1 = brush.end.x * width, y1 = brush.end.y * height
                                ctx.beginPath()
                                if (panel.tool === "arrow") { ctx.moveTo(x0, y0); ctx.lineTo(x1, y1) }
                                else ctx.rect(Math.min(x0, x1), Math.min(y0, y1), Math.abs(x1 - x0), Math.abs(y1 - y0))
                                ctx.stroke()
                            }
                        }
                    }
                }
            }

            // The settings column.
            Flickable {
                Layout.preferredWidth: 260
                Layout.fillHeight: true
                clip: true
                contentHeight: settings.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                WheelScroller {}

                ColumnLayout {
                    id: settings
                    width: parent.width - 4
                    spacing: 4
                    enabled: panel.hasPicture

                    Heading { text: qsTr("Brush and Annotation"); Layout.topMargin: 0 }
                    RowLayout {
                        spacing: 6
                        Label { text: qsTr("Brush Size") }
                        HotNumber {
                            objectName: "imageBrushSize"
                            value: panel.brushSize
                            from: 0.3
                            to: 25
                            step: 0.1
                            suffix: "%"
                            onEdited: (v) => panel.brushSize = v
                        }
                    }
                    RowLayout {
                        spacing: 6
                        Label { text: qsTr("Redact With") }
                        PComboBox { id: redactMode; objectName: "imageRedactMode"; Layout.preferredWidth: 110; model: [qsTr("Blur"), qsTr("Pixelate")] }
                    }
                    RowLayout {
                        spacing: 6
                        Label { text: qsTr("Color") }
                        Repeater {
                            model: ["#e8302a", "#ffd400", "#2fb24c", "#2f7cf6", "#ffffff", "#111111"]
                            Rectangle {
                                required property string modelData
                                width: 18; height: 18; radius: 2
                                color: modelData
                                border.color: panel.annotationColor === modelData ? Style.accent : Style.fieldBorder
                                border.width: panel.annotationColor === modelData ? 2 : 1
                                MouseArea { anchors.fill: parent; onClicked: panel.annotationColor = parent.modelData }
                            }
                        }
                    }
                    RowLayout {
                        spacing: 6
                        Label { text: qsTr("Text") }
                        PTextField { id: annotationText; objectName: "imageAnnotationText"; Layout.fillWidth: true; placeholderText: qsTr("Click the picture to place") }
                    }

                    Heading { text: qsTr("Crop and Rotate") }
                    RowLayout {
                        spacing: 2
                        IconButton { objectName: "imageRotateLeft"; icon: "undo"; tip: qsTr("Rotate 90° Counterclockwise"); onClicked: imageEditor.rotate(-1) }
                        IconButton { objectName: "imageRotateRight"; icon: "redo"; tip: qsTr("Rotate 90° Clockwise"); onClicked: imageEditor.rotate(1) }
                        PButton { objectName: "imageFlipH"; text: qsTr("Flip Horizontal"); compact: true; onClicked: imageEditor.flip(true) }
                        PButton { objectName: "imageFlipV"; text: qsTr("Flip Vertical"); compact: true; onClicked: imageEditor.flip(false) }
                    }
                    RowLayout {
                        spacing: 6
                        Label { text: qsTr("Aspect") }
                        PComboBox {
                            objectName: "imageAspect"
                            Layout.fillWidth: true
                            model: [qsTr("Original"), qsTr("Square 1:1"), qsTr("Wide 16:9"), qsTr("Vertical 9:16"), qsTr("Standard 4:3"),
                                    qsTr("Portrait 4:5"), qsTr("Photo 3:2")]
                            onActivated: (index) => imageEditor.cropToAspect(panel.aspectOf(index))
                        }
                    }
                    RowLayout {
                        spacing: 6
                        Label { text: qsTr("Straighten") }
                        PSlider {
                            objectName: "imageStraighten"
                            Layout.fillWidth: true
                            from: -45; to: 45
                            centered: true
                            resetValue: 0
                            value: panel.recipe.straighten || 0
                            onPressedChanged: if (!pressed) imageEditor.set("straighten", Math.abs(value) < 0.05 ? null : value, qsTr("Straighten"))
                            onMoved: if (!pressed) imageEditor.set("straighten", Math.abs(value) < 0.05 ? null : value, qsTr("Straighten"))
                        }
                        HotNumber {
                            Layout.preferredWidth: 40
                            value: panel.recipe.straighten || 0
                            from: -45; to: 45; step: 0.1; suffix: "°"
                            onEdited: (v) => imageEditor.set("straighten", Math.abs(v) < 0.05 ? null : v, qsTr("Straighten"))
                        }
                    }

                    Heading { text: qsTr("Adjustments") }
                    AdjustRow { key: "exposure"; label: qsTr("Exposure"); from: -5; to: 5; decimals: 1 }
                    AdjustRow { key: "contrast"; label: qsTr("Contrast") }
                    AdjustRow { key: "highlights"; label: qsTr("Highlights") }
                    AdjustRow { key: "shadows"; label: qsTr("Shadows") }
                    AdjustRow { key: "temperature"; label: qsTr("Temperature"); colors: ["#3c78d8", "#e8a33c"] }
                    AdjustRow { key: "tint"; label: qsTr("Tint"); colors: ["#3cb44b", "#c03cb4"] }
                    AdjustRow { key: "vibrance"; label: qsTr("Vibrance") }
                    AdjustRow { key: "saturation"; label: qsTr("Saturation"); from: 0; to: 200; neutral: 100 }
                    AdjustRow { key: "sharpness"; label: qsTr("Sharpness"); from: 0; to: 100 }

                    Heading { text: qsTr("Background") }
                    PCheckBox {
                        objectName: "imageRemoveBackground"
                        text: qsTr("Remove Background")
                        checked: !!panel.recipe.removeBackground
                        onToggled: imageEditor.removeBackground(checked)
                    }

                    Heading { text: qsTr("Thumbnail") }
                    RowLayout {
                        spacing: 6
                        PTextField { id: thumbText; objectName: "imageThumbnailText"; Layout.fillWidth: true; placeholderText: qsTr("Headline") }
                        PButton {
                            objectName: "imageMakeThumbnail"
                            text: qsTr("Make 1280x720")
                            compact: true
                            onClicked: imageEditor.makeThumbnail(thumbText.text)
                        }
                    }

                    Heading { text: qsTr("Size") }
                    RowLayout {
                        spacing: 6
                        Label { text: qsTr("Resize") }
                        HotNumber {
                            objectName: "imageResizeWidth"
                            value: imageEditor.resultSize.width
                            from: 1; to: 16384; decimals: 0; suffix: " px"
                            onEdited: (v) => imageEditor.set("resize", [Math.round(v), 0], qsTr("Resize"))
                        }
                        Text { text: "x"; color: Style.textDim; font.pixelSize: Style.small }
                        HotNumber {
                            objectName: "imageResizeHeight"
                            value: imageEditor.resultSize.height
                            from: 1; to: 16384; decimals: 0; suffix: " px"
                            onEdited: (v) => imageEditor.set("resize", [0, Math.round(v)], qsTr("Resize"))
                        }
                    }
                    RowLayout {
                        spacing: 6
                        Label { text: qsTr("Canvas") }
                        PComboBox {
                            objectName: "imageCanvas"
                            Layout.fillWidth: true
                            model: [qsTr("Fit Picture"), qsTr("1920x1080 Black"), qsTr("1080x1920 Black"), qsTr("1080x1080 White")]
                            onActivated: (index) => imageEditor.setValues({ canvas: [null, [1920, 1080], [1080, 1920], [1080, 1080]][index],
                                                                            canvasColor: index === 3 ? "#ffffff" : null }, qsTr("Canvas Size"))
                        }
                    }

                    Heading { text: qsTr("Export") }
                    RowLayout {
                        spacing: 6
                        Label { text: qsTr("Format") }
                        PComboBox {
                            id: formatBox
                            objectName: "imageExportFormat"
                            Layout.preferredWidth: 90
                            model: imageEditor.exportFormats()
                            onActivated: exportPath.text = panel.defaultExportPath()
                        }
                        Label { text: qsTr("Quality"); Layout.preferredWidth: 44 }
                        HotNumber { id: quality; objectName: "imageExportQuality"; value: 90; from: 1; to: 100; decimals: 0; onEdited: (v) => value = v }
                    }
                    PTextField { id: exportPath; objectName: "imageExportPath"; Layout.fillWidth: true }
                    RowLayout {
                        spacing: 6
                        PButton {
                            objectName: "imageExport"
                            primary: true
                            text: qsTr("Export")
                            onClicked: {
                                imageEditor.exportTo(exportPath.text, formatBox.currentText, quality.value)
                                Ui.toast(imageEditor.status())
                            }
                        }
                        PButton {
                            objectName: "imageApplyToSelected"
                            text: qsTr("Apply to Selected Stills")
                            onClicked: {
                                const project = Ui.panelItems.project
                                const paths = (project && project.selected ? project.selected : []).filter(p => p !== imageEditor.path
                                                    && !String(p).startsWith("sequence://") && mediaPool.get(p).isStill)
                                const count = imageEditor.applyTo(paths)
                                Ui.toast(count ? qsTr("Applied to %n stills.", "", count) : qsTr("Select other stills in the Project panel first."))
                            }
                        }
                    }
                }
            }
        }
    }
}
