import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Preferences, laid out like Premiere's: categories on the left, settings
// on the right. Every control writes straight to `prefs`, which saves and
// reaches the engine at once.
PDialog {
    id: dialog
    title: qsTr("Preferences")
    width: 860
    bodyHeight: 520
    property int category: 0
    readonly property var categories: [qsTr("General"), qsTr("Appearance"), qsTr("Audio"), qsTr("Audio Hardware"),
        qsTr("Auto Save"), qsTr("Graphics"), qsTr("Labels"), qsTr("Media"), qsTr("Media Cache"), qsTr("Memory"),
        qsTr("Playback"), qsTr("Timeline"), qsTr("Trim")]
    function open(index) {
        category = index === undefined ? 0 : index
        visible = true
    }

    component Row2: RowLayout {
        property string label
        default property alias control: holder.data
        Layout.fillWidth: true
        spacing: 12
        Text {
            Layout.preferredWidth: 230
            horizontalAlignment: Text.AlignRight
            text: parent.label
            color: Style.text
            font.family: Style.font
            font.pixelSize: Style.body
            wrapMode: Text.Wrap
            renderType: Text.NativeRendering
        }
        RowLayout { id: holder; Layout.fillWidth: true; spacing: 8 }
    }
    component Check: PCheckBox {
        property string key
        checked: prefs[key] === true
        onToggled: prefs.set(key, checked)
    }
    component NumberField: RowLayout {
        id: numberRoot
        property string key
        property real from: 0
        property real to: 1000
        property int decimals: 0
        property string suffix
        spacing: 6
        PTextField {
            Layout.preferredWidth: 80
            text: Number(prefs[numberRoot.key]).toFixed(numberRoot.decimals)
            validator: DoubleValidator { bottom: numberRoot.from; top: numberRoot.to }
            onEditingFinished: {
                const v = Math.min(numberRoot.to, Math.max(numberRoot.from, Number(text)))
                if (!isNaN(v)) prefs.set(numberRoot.key, numberRoot.decimals === 0 ? Math.round(v) : v)
            }
        }
        Text { text: numberRoot.suffix; color: Style.textDim; font.pixelSize: Style.body; renderType: Text.NativeRendering }
    }
    component Choice: PComboBox {
        property string key
        property var values: []
        property var labels: []
        Layout.preferredWidth: 220
        model: labels
        currentIndex: Math.max(0, values.indexOf(prefs[key]))
        onActivated: (index) => prefs.set(key, values[index])
    }
    component Heading: Text {
        Layout.topMargin: 8
        color: "white"
        font.family: Style.font
        font.pixelSize: Style.title
        font.weight: Font.DemiBold
        renderType: Text.NativeRendering
    }
    component Note: Text {
        Layout.fillWidth: true
        Layout.leftMargin: 242
        color: Style.textDim
        font.family: Style.font
        font.pixelSize: Style.small
        wrapMode: Text.Wrap
        renderType: Text.NativeRendering
    }
