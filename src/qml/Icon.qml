import QtQuick

// A glyph from Style.icons, drawn by the icon image provider (iconprovider.h)
// once per size and colour at the screen's pixel density. Every Icon with the
// same name, size and colour shares one cached image, and images clip like any
// item: icons drawn as Shapes leaked past a scrolled panel's edge.
Item {
    id: root
    property string name
    property color color: Style.text
    property real size: 16
    readonly property var glyph: Style.icons[name] || ({})

    implicitWidth: size
    implicitHeight: size

    // The image is asked for the first time the icon shows, then kept. Most
    // icons wait hidden (rows of closed menus, unchecked marks, submenu
    // arrows, panels and dialogs not open yet). A dialog's own window counts:
    // its items stay "visible" while it is closed.
    readonly property bool showing: visible && Window.window !== null && Window.window.visible
    // Follows `showing` until it first changes, then stays true.
    property bool made: showing
    onShowingChanged: made = true

    function encode(path) {
        return path ? Qt.btoa(path).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "") : "~"
    }
    // Device pixels, so it is crisp on Retina and on 1x screens alike.
    readonly property int pixels: Math.max(1, Math.round(size * Screen.devicePixelRatio))

    Image {
        anchors.fill: parent
        visible: root.made && (root.glyph.f !== undefined || root.glyph.s !== undefined)
        asynchronous: false
        // Drawn at the exact device size: shown 1:1, never resampled (a
        // fractional position blurred every icon with smoothing on).
        smooth: false
        mipmap: false
        sourceSize: Qt.size(root.pixels, root.pixels)
        source: visible ? "image://icon/" + root.pixels + "/" + root.color.toString().substring(1) + "/"
                          + (root.glyph.w || 2) + "/" + (root.glyph.c ? root.glyph.c[0] : 0) + "/"
                          + (root.glyph.c ? root.glyph.c[1] : 0) + "/" + root.encode(root.glyph.f) + "/"
                          + root.encode(root.glyph.s)
                        : ""
    }
}
