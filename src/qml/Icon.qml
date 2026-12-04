import QtQuick
import QtQuick.Shapes

Item {
    id: root
    property string name
    property color color: Style.text
    property real size: 16
    readonly property var glyph: Style.icons[name] || ({})

    implicitWidth: size
    implicitHeight: size

    // The shape is made the first time the icon shows, then kept. Most
    // icons wait hidden (rows of closed menus, unchecked marks, submenu
    // arrows, panels and dialogs not open yet); each of those now costs an
    // item and a loader instead of a shape with two paths. A dialog's own
    // window counts: its items stay "visible" while it is closed.
    readonly property bool showing: visible && Window.window !== null && Window.window.visible
    // Follows `showing` until it first changes, then stays true.
    property bool shapeMade: showing
    onShowingChanged: shapeMade = true
    // Centered, never sized: a Loader with a size resizes its item, which
    // squeezed the 24-unit drawing into the icon's box before the scale and
    // pushed every glyph down and right by a sixth of its size.
    Loader {
        anchors.centerIn: parent
        active: root.shapeMade
        sourceComponent: shape
    }
    Component {
        id: shape
        Shape {
            width: 24
            height: 24
            anchors.centerIn: parent
            // `c`: how far the drawing sits off the middle of its 24-unit box
            // (measured), taken back so every glyph is centered in its button.
            anchors.horizontalCenterOffset: -(root.glyph.c ? root.glyph.c[0] : 0) * root.size / 24
            anchors.verticalCenterOffset: -(root.glyph.c ? root.glyph.c[1] : 0) * root.size / 24
            scale: root.size / 24
            preferredRendererType: Shape.CurveRenderer

            ShapePath {
                fillColor: root.glyph.f ? root.color : "transparent"
                strokeColor: "transparent"
                strokeWidth: 0
                PathSvg { path: root.glyph.f || "M0 0" }
            }
            ShapePath {
                fillColor: "transparent"
                strokeColor: root.glyph.s ? root.color : "transparent"
                strokeWidth: root.glyph.w || 2
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin
                PathSvg { path: root.glyph.s || "M0 0" }
            }
        }
    }
}
