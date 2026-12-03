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
