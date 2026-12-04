import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A Premiere dialog in a window of its own, as on macOS and Windows: the
// system draws the title bar, close button and shadow, and the window can
// leave the app's. It blocks the app while open. Put the content inside;
// put PButtons in `buttons`. Escape closes it. open() and close() and the
// aboutToShow, aboutToHide and closed signals and `opened` work as a Popup's.
Window {
    id: dialog
    default property alias content: body.data
    property alias buttons: buttonRow.data
    property alias footerLeft: footerLeftRow.data
    // A fixed content height makes the dialog resizable, its body taking
    // the extra room; otherwise it is as tall as its content.
    property real bodyHeight: -1
    property bool modal: true
    property int closePolicy: Popup.CloseOnEscape
    readonly property bool resizable: bodyHeight >= 0

    // As a Popup's: true from open() until close().
    readonly property bool opened: visible

    signal aboutToShow()
    signal aboutToHide()
    signal closed()

    flags: Qt.Dialog
    modality: modal ? Qt.ApplicationModal : Qt.NonModal
    color: Style.panel
    width: 520
    height: layout.implicitHeight
    minimumWidth: resizable ? Math.min(width, 420) : width
    maximumWidth: resizable ? 100000 : width
    minimumHeight: resizable ? Math.min(layout.implicitHeight, 300) : layout.implicitHeight
    maximumHeight: resizable ? 100000 : layout.implicitHeight

    // Centred over the window it belongs to, a little above the middle as
    // the system's own sheets sit.
    function place() {
        height = layout.implicitHeight
        const owner = transientParent
        if (owner) {
            x = owner.x + Math.round((owner.width - width) / 2)
            y = owner.y + Math.max(0, Math.round((owner.height - height) / 2.4))
        }
    }
    property bool announced: false
    function open() {
        if (visible) {
            raise()
            requestActivate()
            return
        }
        if (!transientParent && Ui.mainWindow)
            transientParent = Ui.mainWindow
        aboutToShow()
        announced = true
        place()
        visible = true
        // Qt holds a Window back until the item it is declared in has a
        // window, and a panel waiting in the pool has none: its dialogs
        // belong to the app's window, and show() puts them up regardless.
        if (!visible)
            show()
    }
    function close() {
        if (!visible)
            return
        aboutToHide()
        announced = true
        visible = false
    }
    // Subclasses and callers may also set `visible` directly; the signals,
    // placing and keyboard follow either way.
    onVisibleChanged: {
        if (visible) {
            if (!announced) {
                aboutToShow()
                place()
            }
            announced = false
            raise()
            requestActivate()
        } else {
            if (!announced)
                aboutToHide()
            announced = false
            // The keyboard goes back to the window the dialog came from.
            if (transientParent)
                transientParent.requestActivate()
            closed()
        }
    }
    // The title bar's close button goes the same way, signals and all. The
    // close is accepted, never refused: quitting asks every window that has
    // been shown to close, and one refusal (even from a hidden dialog) left
    // the app running with its main window gone.
    onClosing: dialog.close()

    // Escape reaches here from any field that doesn't take it itself.
    FocusScope {
        id: scope
        anchors.fill: parent
        focus: true
        Keys.onEscapePressed: (event) => {
            if (dialog.closePolicy & Popup.CloseOnEscape)
                dialog.close()
            else
                event.accepted = false
        }

        ColumnLayout {
            id: layout
            anchors.fill: parent
            spacing: 0

            Item {
                id: body
                Layout.fillWidth: true
                Layout.preferredHeight: dialog.resizable ? dialog.bodyHeight : childrenRect.height
                Layout.fillHeight: dialog.resizable
                Layout.leftMargin: 18
                Layout.rightMargin: 18
                Layout.topMargin: 16
                Layout.bottomMargin: 18
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Style.line; opacity: 0.6 }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 14
                Layout.rightMargin: 14
                Layout.topMargin: 12
                Layout.bottomMargin: 12
                spacing: 6
                RowLayout { id: footerLeftRow; spacing: 6 }
                Item { Layout.fillWidth: true; Layout.minimumWidth: 12 }
                RowLayout { id: buttonRow; spacing: 8 }
            }
        }
    }
}
