#include "maskshape.h"
#include "parallel.h"

#include <QPainter>
#include <QPainterPathStroker>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <vector>

namespace maskshape {

QVector<QPointF> parsePoints(const QString &text)
{
    QVector<QPointF> out;
    for (const QString &pair : text.split(';', Qt::SkipEmptyParts)) {
        const QStringList xy = pair.split(',');
        bool okX = false, okY = false;
        const double x = xy.value(0).toDouble(&okX), y = xy.value(1).toDouble(&okY);
        if (okX && okY && std::isfinite(x) && std::isfinite(y))
            out.append(QPointF(x, y));
    }
    return out;
}

QString formatPoints(const QVector<QPointF> &points)
{
    QStringList parts;
    for (const QPointF &p : points)
        parts << QString::number(p.x(), 'f', 4) + "," + QString::number(p.y(), 'f', 4);
    return parts.join(';');
}

QVector<QPointF> defaultPoints()
{
    return {QPointF(-0.5, -0.5), QPointF(0.5, -0.5), QPointF(0.5, 0.5), QPointF(-0.5, 0.5)};
}

QPainterPath path(int shape, const QRectF &box, double rotation, double expansion, const QVector<QPointF> &given)
{
    QPainterPath out;
    if (shape == Ellipse || shape == Rectangle) {
        const QRectF grown = box.adjusted(-expansion, -expansion, expansion, expansion);
        if (shape == Ellipse)
            out.addEllipse(grown);
        else
            out.addRect(grown);
    } else if (shape == Polygon || shape == Bezier) {
        const QVector<QPointF> rel = given.size() >= 3 ? given : defaultPoints();
        QVector<QPointF> pts;
        for (const QPointF &p : rel)
            pts.append(QPointF(box.center().x() + p.x() * box.width(), box.center().y() + p.y() * box.height()));
        if (shape == Polygon) {
            out.addPolygon(QPolygonF(pts));
            out.closeSubpath();
        } else {
            // A smooth closed curve through every point (Catmull-Rom as
            // cubic Beziers).
            const int n = int(pts.size());
            out.moveTo(pts[0]);
            for (int i = 0; i < n; ++i) {
                const QPointF p0 = pts[(i - 1 + n) % n], p1 = pts[i], p2 = pts[(i + 1) % n], p3 = pts[(i + 2) % n];
                out.cubicTo(p1 + (p2 - p0) / 6.0, p2 - (p3 - p1) / 6.0, p2);
            }
            out.closeSubpath();
        }
        out.setFillRule(Qt::WindingFill);
        if (std::abs(expansion) > 0.01) {
            QPainterPathStroker stroker;
            stroker.setWidth(2 * std::abs(expansion));
            stroker.setJoinStyle(Qt::RoundJoin);
            const QPainterPath edge = stroker.createStroke(out);
            out = expansion > 0 ? out.united(edge) : out.subtracted(edge);
        }
    }
    if (rotation != 0 && !out.isEmpty())
        out = QTransform().translate(box.center().x(), box.center().y()).rotate(rotation).translate(-box.center().x(), -box.center().y()).map(out);
    return out;
}

namespace {
// Three box blurs make a close Gaussian; `radius` in pixels.
void blur(QImage &image, double radius)
{
    const int r = int(std::round(radius / 1.7));
    if (r < 1)
        return;
    const int w = image.width(), h = image.height();
    // One detach, then raw rows: scanLine() per pixel was most of the time.
    uchar *bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    for (int pass = 0; pass < 3; ++pass) {
        parallelFor(h, qint64(w) * h, [&](int first, int last) {
            std::vector<int> line(static_cast<size_t>(w));
            for (int y = first; y < last; ++y) {
                uchar *row = bits + y * stride;
                for (int x = 0; x < w; ++x)
                    line[size_t(x)] = row[x];
                int sum = 0;
                for (int x = -r; x <= r; ++x)
                    sum += line[size_t(std::clamp(x, 0, w - 1))];
                for (int x = 0; x < w; ++x) {
                    row[x] = uchar(sum / (2 * r + 1));
                    sum += line[size_t(std::min(x + r + 1, w - 1))] - line[size_t(std::max(x - r, 0))];
                }
            }
        });
        parallelFor(w, qint64(w) * h, [&](int first, int last) {
            std::vector<int> line(static_cast<size_t>(h));
            for (int x = first; x < last; ++x) {
                for (int y = 0; y < h; ++y)
                    line[size_t(y)] = bits[y * stride + x];
                int sum = 0;
                for (int y = -r; y <= r; ++y)
                    sum += line[size_t(std::clamp(y, 0, h - 1))];
                for (int y = 0; y < h; ++y) {
                    bits[y * stride + x] = uchar(sum / (2 * r + 1));
                    sum += line[size_t(std::min(y + r + 1, h - 1))] - line[size_t(std::max(y - r, 0))];
                }
            }
        });
    }
}
}

QImage coverage(int shape, const QRectF &box, double rotation, double expansion, double feather, const QVector<QPointF> &points,
                QSizeF layerSize, QSize size)
{
    QImage out(size.expandedTo(QSize(1, 1)), QImage::Format_Grayscale8);
    out.fill(0);
    if (layerSize.isEmpty())
        return out;
    const double sx = size.width() / layerSize.width(), sy = size.height() / layerSize.height();
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(sx, sy);
    painter.fillPath(path(shape, box, rotation, expansion, points), Qt::white);
    painter.end();
    blur(out, feather * std::min(sx, sy));
    return out;
}

}
