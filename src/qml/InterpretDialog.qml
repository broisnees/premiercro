import QtQuick
import QtQuick.Layouts

// Modify > Interpret Footage: play a file at its own frame rate, or as if
// shot at another one (a 60 fps clip assumed at 24 plays in slow motion,
// sound included). New uses of the file in sequences pick up the length.
PDialog {
    id: dialog
    title: qsTr("Interpret Footage")
    width: 420
    property var paths: []
    property var info: ({})
    property bool assume: false
    readonly property real nativeRate: info.nativeNum ? info.nativeNum / Math.max(1, info.nativeDen) : 0

    function openFor(list) {
        paths = list
        info = mediaPool.interpretation(list[0])
        assume = info.num > 0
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
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            onClicked: {
                if (dialog.assume) {
                    const r = dialog.rateFraction(parseFloat(rateField.text) || dialog.nativeRate)
                    mediaPool.interpret(dialog.paths, r[0], r[1])
                } else {
                    mediaPool.interpret(dialog.paths, 0, 1)
                }
                dialog.close()
            }
        }
    ]
}
