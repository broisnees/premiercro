#pragma once

#include <QImage>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

// Opacity masks of every shape, for both renderers: Ellipse, Rectangle,
// 4-Point Polygon and Free Draw Bezier. A polygon's or path's points are
// kept relative to the mask's box (-0.5..0.5 across and down), so moving,
// sizing, turning and tracking the mask (Mask Center, Width, Height,
// Rotation, all keyframable) carries them along.
namespace maskshape {

enum Shape { None = 0, Ellipse = 1, Rectangle = 2, Polygon = 3, Bezier = 4 };

// "x,y;x,y;..." to points, and back.
QVector<QPointF> parsePoints(const QString &text);
QString formatPoints(const QVector<QPointF> &points);
// The points a new polygon or path starts with: the box's corners.
QVector<QPointF> defaultPoints();

// The mask's outline in layer pixels: `box` is the mask's box there,
// turned `rotation` degrees about its center, grown (or shrunk, negative)
// by `expansion` pixels.
QPainterPath path(int shape, const QRectF &box, double rotation, double expansion, const QVector<QPointF> &points);

// The mask as coverage (white inside) at `size`, for a layer `layerSize`
// pixels big, with its edge softened by `feather` layer pixels.
QImage coverage(int shape, const QRectF &box, double rotation, double expansion, double feather, const QVector<QPointF> &points,
                QSizeF layerSize, QSize size);

}
