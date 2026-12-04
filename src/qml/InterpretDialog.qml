import QtQuick
import QtQuick.Layouts

// Modify > Interpret Footage: play a file at its own frame rate, or as if
// shot at another one (a 60 fps clip assumed at 24 plays in slow motion,
// sound included). New uses of the file in sequences pick up the length.
// Pixel Aspect Ratio changes how wide the picture is fitted (DV and
// anamorphic footage), and Field Order says which field comes first.
PDialog {
    id: dialog
    title: qsTr("Interpret Footage")
    width: 420
    property var paths: []
    property var info: ({})
    property bool assume: false
    readonly property real nativeRate: info.nativeNum ? info.nativeNum / Math.max(1, info.nativeDen) : 0
    // Premiere's pixel aspect presets.
    readonly property var aspects: [
        { value: 1.0, name: qsTr("Square Pixels (1.0)") },
        { value: 0.9091, name: qsTr("D1/DV NTSC (0.9091)") },
        { value: 1.2121, name: qsTr("D1/DV NTSC Widescreen 16:9 (1.2121)") },
        { value: 1.094, name: qsTr("D1/DV PAL (1.0940)") },
        { value: 1.4587, name: qsTr("D1/DV PAL Widescreen 16:9 (1.4587)") },
        { value: 2.0, name: qsTr("Anamorphic 2:1 (2.0)") },
        { value: 1.333, name: qsTr("HD Anamorphic 1080 (1.333)") },
        { value: 1.5, name: qsTr("DVCPRO HD (1.5)") }
    ]
    readonly property var fieldOrders: ["none", "upper", "lower"]
    function fieldName(order) {
        return order === "upper" ? qsTr("Upper Field First") : order === "lower" ? qsTr("Lower Field First") : qsTr("No Fields (Progressive Scan)")
    }
    property bool conformAspect: false
    // Alpha Channel: "" uses the file's, the rest reinterpret it.
    readonly property var alphaModes: ["", "premultiplied", "ignore", "invert"]
    function alphaName(mode) {
        return mode === "premultiplied" ? qsTr("Premultiplied Alpha") : mode === "ignore" ? qsTr("Ignore Alpha Channel")
             : mode === "invert" ? qsTr("Invert Alpha Channel") : qsTr("Straight Alpha (from File)")
    }
    property bool conformFields: false

    function openFor(list) {
        paths = list
        info = mediaPool.interpretation(list[0])
        assume = info.num > 0
        conformAspect = info.pixelAspect > 0
        const wanted = conformAspect ? info.pixelAspect : 1.0
        let best = 0
        for (let i = 0; i < aspects.length; ++i)
            if (Math.abs(aspects[i].value - wanted) < Math.abs(aspects[best].value - wanted))
                best = i
        aspectBox.currentIndex = best
        conformFields = info.fieldOrder !== ""
        fieldBox.currentIndex = Math.max(0, fieldOrders.indexOf(conformFields ? info.fieldOrder : "none"))
        alphaBox.currentIndex = Math.max(0, alphaModes.indexOf(info.alpha || ""))
        rateField.text = assume ? (info.num / info.den).toFixed(3).replace(/\.?0+$/, "") : (nativeRate ? nativeRate.toFixed(3).replace(/\.?0+$/, "") : "24")
        open()
    }
    // 23.976 and friends as exact NTSC fractions.
    function rateFraction(value) {
        for (const r of [[24000, 1001], [30000, 1001], [60000, 1001]])
            if (Math.abs(value - r[0] / r[1]) < 0.002)
                return r
        return [Math.round(value * 1000), 1000]
    }

    ColumnLayout {
        width: parent.width
        spacing: 10
        Text { text: qsTr("Frame Rate"); color: Style.textDim; font.pixelSize: Style.small; font.weight: Font.DemiBold }
        PCheckBox {
            text: qsTr("Use Frame Rate from File: %1 fps").arg(dialog.nativeRate ? dialog.nativeRate.toFixed(3).replace(/\.?0+$/, "") : "?")
            checked: !dialog.assume
            onToggled: dialog.assume = !checked
        }
        RowLayout {
            spacing: 8
            PCheckBox { text: qsTr("Assume this frame rate:"); checked: dialog.assume; onToggled: dialog.assume = checked }
            PTextField {
                id: rateField
                enabled: dialog.assume
                Layout.preferredWidth: 80
                validator: DoubleValidator { bottom: 1; top: 240 }
            }
            Text { text: qsTr("fps"); color: Style.textDim; font.pixelSize: Style.body }
        }
        Text {
            Layout.fillWidth: true
            visible: dialog.assume && dialog.nativeRate > 0
            wrapMode: Text.WordWrap
            text: {
                const v = parseFloat(rateField.text) || dialog.nativeRate
                const percent = Math.round(v / dialog.nativeRate * 100)
                return percent < 100 ? qsTr("Plays at %1% speed: slow motion, longer in the timeline.").arg(percent)
                                     : percent > 100 ? qsTr("Plays at %1% speed: faster, shorter in the timeline.").arg(percent)
                                     : qsTr("Plays at its own speed.")
            }
            color: Style.textFaint
            font.pixelSize: Style.small
        }

        Text { Layout.topMargin: 6; text: qsTr("Pixel Aspect Ratio"); color: Style.textDim; font.pixelSize: Style.small; font.weight: Font.DemiBold }
        PCheckBox {
            enabled: dialog.info.hasVideo === true || dialog.info.isStill === true
            text: qsTr("Use Pixel Aspect Ratio from File: %1").arg(Number(dialog.info.nativePixelAspect || 1).toFixed(4))
            checked: !dialog.conformAspect
            onToggled: dialog.conformAspect = !checked
        }
        RowLayout {
            spacing: 8
            PCheckBox {
                enabled: dialog.info.hasVideo === true || dialog.info.isStill === true
                text: qsTr("Conform to:")
                checked: dialog.conformAspect
                onToggled: dialog.conformAspect = checked
            }
            PComboBox {
                id: aspectBox
                objectName: "interpretAspect"
                enabled: dialog.conformAspect
                Layout.preferredWidth: 260
                model: dialog.aspects.map(a => a.name)
            }
        }

        Text { Layout.topMargin: 6; text: qsTr("Field Order"); color: Style.textDim; font.pixelSize: Style.small; font.weight: Font.DemiBold }
        PCheckBox {
            enabled: dialog.info.hasVideo === true
            text: qsTr("Use Field Order from File: %1").arg(dialog.fieldName(dialog.info.nativeFieldOrder || "none"))
            checked: !dialog.conformFields
            onToggled: dialog.conformFields = !checked
        }
        RowLayout {
            spacing: 8
            PCheckBox {
                enabled: dialog.info.hasVideo === true
                text: qsTr("Conform to:")
                checked: dialog.conformFields
                onToggled: dialog.conformFields = checked
            }
            PComboBox {
                id: fieldBox
                enabled: dialog.conformFields
                Layout.preferredWidth: 260
                model: dialog.fieldOrders.map(o => dialog.fieldName(o))
            }
        }

        Text { Layout.topMargin: 6; text: qsTr("Alpha Channel"); color: Style.textDim; font.pixelSize: Style.small; font.weight: Font.DemiBold }
        PComboBox {
            id: alphaBox
            objectName: "interpretAlpha"
            enabled: dialog.info.hasAlpha === true
            Layout.preferredWidth: 260
            model: dialog.alphaModes.map(m => dialog.alphaName(m))
        }
    }
    // OK applies all three; the format half also re-fits clips already in a
    // sequence, since their size comes from the file's display size.
    function apply() {
        if (assume) {
            const r = rateFraction(parseFloat(rateField.text) || nativeRate)
            mediaPool.interpret(paths, r[0], r[1])
        } else {
            mediaPool.interpret(paths, 0, 1)
        }
        mediaPool.interpretFormat(paths, conformAspect ? aspects[aspectBox.currentIndex].value : 0,
                                  conformFields ? fieldOrders[fieldBox.currentIndex] : "")
        if (info.hasAlpha === true || (info.alpha || "") !== "")
            mediaPool.interpretAlpha(paths, alphaModes[alphaBox.currentIndex])
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            onClicked: {
                dialog.apply()
                dialog.close()
            }
        }
    ]
}
