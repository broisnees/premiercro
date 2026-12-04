import QtQuick

// Premiere's blue scrubbable value: drag sideways to change it (Shift is ten
// times faster, Ctrl ten times finer), click to type a value.
Item {
    id: hot
    property real value
    property real from: -1e9
    property real to: 1e9
    property real step: 1
    property int decimals: 1
    property string suffix
    property bool editing: false
    // Several clips that differ (the Properties panel): a dash, not a number.
    property bool mixed: false
    signal edited(real value)

    implicitWidth: Math.max(40, label.implicitWidth + 4)
    implicitHeight: 20

    function commit(v) {
        if (isNaN(v))
            return
        hot.edited(Math.min(hot.to, Math.max(hot.from, v)))
    }

    Text {
        id: label
        visible: !hot.editing
        anchors.verticalCenter: parent.verticalCenter
        text: hot.mixed ? "\u2014" : hot.value.toLocaleString(Qt.locale(), 'f', hot.decimals) + hot.suffix
        color: hot.enabled ? Style.accent : Style.textFaint
        font.family: Style.font
        font.pixelSize: Style.body
        font.underline: mouse.containsMouse
        font.features: { "tnum": 1 }
        renderType: Text.NativeRendering
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        visible: !hot.editing
        hoverEnabled: true
        cursorShape: Qt.SizeHorCursor
        preventStealing: true
        property real pressX
        property real startValue
        property bool dragged
        onPressed: (event) => { pressX = event.x; startValue = hot.value; dragged = false }
        onPositionChanged: (event) => {
            if (!pressed)
                return
            const dx = event.x - pressX
            if (!dragged && Math.abs(dx) < 2)
                return
            dragged = true
            const speed = (event.modifiers & Qt.ShiftModifier) ? 10 : (event.modifiers & Qt.ControlModifier) ? 0.1 : 1
            hot.commit(startValue + dx * hot.step * speed)
        }
        onReleased: {
            if (!dragged) {
                hot.editing = true
                field.text = hot.mixed ? "" : hot.value.toFixed(hot.decimals)
                field.forceActiveFocus()
                field.selectAll()
            }
        }
    }
    PTextField {
        id: field
        visible: hot.editing
        anchors.verticalCenter: parent.verticalCenter
        width: 76
        height: 22
        onAccepted: { hot.commit(text.trim() === "" ? NaN : Number(text.replace(',', '.'))); hot.editing = false }
        // Up and Down step the value as it's typed (Shift ten steps), as in
        // Premiere; each step lands at once.
        function stepBy(n) {
            const now = Number(text.replace(',', '.'))
            const v = Math.min(hot.to, Math.max(hot.from, (isNaN(now) ? hot.value : now) + n * hot.step))
            text = v.toFixed(hot.decimals)
            hot.commit(v)
            selectAll()
        }
        Keys.onUpPressed: (event) => stepBy((event.modifiers & Qt.ShiftModifier) ? 10 : 1)
        Keys.onDownPressed: (event) => stepBy((event.modifiers & Qt.ShiftModifier) ? -10 : -1)
        // Clicking away commits, as in Premiere; Escape cancels.
        onEscaped: hot.editing = false
        onActiveFocusChanged: {
            if (!activeFocus && hot.editing) {
                hot.commit(text.trim() === "" ? NaN : Number(text.replace(',', '.')))
                hot.editing = false
            }
        }
    }
}
