#pragma once

#include <QPainterPath>
#include <QQuickImageProvider>

// The interface's icons as images: "image://icon/<px>/<rrggbb[aa]>/<stroke
// width>/<cx>/<cy>/<fill path>/<stroke path>", the paths base64url SVG path
// data in a 24-unit box (Style.icons). Drawn once per size and colour at the
// screen's pixel density and shared by every Icon through the image cache.
//
// Icons used to be one Qt Quick Shape each: thousands of instances, each
// with its own geometry, and Shapes drew past a scrolled panel's clip (the
// usage badges of tiles scrolled out of the Project panel showed over the
// panels above it). Images clip like any item.
class IconProvider : public QQuickImageProvider {
public:
    IconProvider();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

    // SVG path data (absolute M L H V C Q A Z, as Style.icons uses) as a
    // QPainterPath; arcs become cubic curves. Public for the tests.
    static QPainterPath parsePath(const QString &data);
    static QImage render(const QString &fill, const QString &stroke, double strokeWidth, double cx, double cy,
                         int px, const QColor &color);
};
