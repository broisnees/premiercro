#include "iconprovider.h"

#include <QPainter>
#include <QRegularExpression>
#include <cmath>

IconProvider::IconProvider()
    : QQuickImageProvider(QQuickImageProvider::Image)
{
}

namespace {

QString fromBase64Url(const QString &text)
{
    if (text == QLatin1String("~")) // no path of this kind
        return {};
    QByteArray bytes = text.toLatin1();
    bytes.replace('-', '+').replace('_', '/');
    return QString::fromUtf8(QByteArray::fromBase64(bytes));
}

// An SVG elliptical arc from the current point to (x, y), as cubic curves of
// at most 90 degrees each (SVG 1.1 appendix F.6.5).
void arcTo(QPainterPath &path, double rx, double ry, double rotation, bool large, bool sweep, double x, double y)
{
    const QPointF from = path.currentPosition();
    if (from == QPointF(x, y))
        return;
    rx = std::abs(rx);
    ry = std::abs(ry);
    if (rx < 1e-9 || ry < 1e-9) {
        path.lineTo(x, y);
        return;
    }
    const double phi = qDegreesToRadians(rotation);
    const double cosPhi = std::cos(phi), sinPhi = std::sin(phi);
    const double dx = (from.x() - x) / 2, dy = (from.y() - y) / 2;
    const double x1 = cosPhi * dx + sinPhi * dy;
    const double y1 = -sinPhi * dx + cosPhi * dy;
    // Radii too small to reach: scale them up just enough.
    const double lambda = (x1 * x1) / (rx * rx) + (y1 * y1) / (ry * ry);
    if (lambda > 1) {
        rx *= std::sqrt(lambda);
        ry *= std::sqrt(lambda);
    }
    const double num = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1;
    const double den = rx * rx * y1 * y1 + ry * ry * x1 * x1;
    double coef = std::sqrt(std::max(0.0, num / den));
    if (large == sweep)
        coef = -coef;
    const double cx1 = coef * rx * y1 / ry;
    const double cy1 = -coef * ry * x1 / rx;
    const double cx = cosPhi * cx1 - sinPhi * cy1 + (from.x() + x) / 2;
    const double cy = sinPhi * cx1 + cosPhi * cy1 + (from.y() + y) / 2;
    auto angle = [](double ux, double uy, double vx, double vy) {
        const double a = std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
        return a;
    };
    const double theta = angle(1, 0, (x1 - cx1) / rx, (y1 - cy1) / ry);
    double delta = angle((x1 - cx1) / rx, (y1 - cy1) / ry, (-x1 - cx1) / rx, (-y1 - cy1) / ry);
    if (!sweep && delta > 0)
        delta -= 2 * M_PI;
    else if (sweep && delta < 0)
        delta += 2 * M_PI;
    const int segments = std::max(1, int(std::ceil(std::abs(delta) / (M_PI / 2) - 1e-9)));
    const double step = delta / segments;
    const double k = 4.0 / 3.0 * std::tan(step / 4);
    auto point = [&](double t) {
        return QPointF(cx + rx * std::cos(t) * cosPhi - ry * std::sin(t) * sinPhi,
                       cy + rx * std::cos(t) * sinPhi + ry * std::sin(t) * cosPhi);
    };
    auto derivative = [&](double t) {
        return QPointF(-rx * std::sin(t) * cosPhi - ry * std::cos(t) * sinPhi,
                       -rx * std::sin(t) * sinPhi + ry * std::cos(t) * cosPhi);
    };
    double t = theta;
    for (int i = 0; i < segments; ++i) {
        const double t2 = t + step;
        const QPointF p1 = point(t), p2 = point(t2);
        path.cubicTo(p1 + k * derivative(t), p2 - k * derivative(t2), i == segments - 1 ? QPointF(x, y) : p2);
        t = t2;
    }
}

}

QPainterPath IconProvider::parsePath(const QString &data)
{
    static const QRegularExpression token(QStringLiteral("[A-Za-z]|[-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?"));
    QStringList tokens;
    for (auto it = token.globalMatch(data); it.hasNext();)
        tokens.append(it.next().captured(0));
    QPainterPath path;
    int i = 0;
    QChar command;
    auto number = [&](bool *ok) -> double {
        if (i >= tokens.size() || tokens[i].at(0).isLetter()) {
            *ok = false;
            return 0;
        }
        return tokens[i++].toDouble();
    };
    QPointF start;
    while (i < tokens.size()) {
        if (tokens[i].at(0).isLetter())
            command = tokens[i++].at(0).toUpper();
        bool ok = true;
        switch (command.unicode()) {
        case 'M': {
            const double x = number(&ok), y = number(&ok);
            if (!ok)
                return path;
            path.moveTo(x, y);
            start = {x, y};
            command = 'L'; // further pairs are lines
            break;
        }
        case 'L': {
            const double x = number(&ok), y = number(&ok);
            if (!ok)
                return path;
            path.lineTo(x, y);
            break;
        }
        case 'H': {
            const double x = number(&ok);
            if (!ok)
                return path;
            path.lineTo(x, path.currentPosition().y());
            break;
        }
        case 'V': {
            const double y = number(&ok);
            if (!ok)
                return path;
            path.lineTo(path.currentPosition().x(), y);
            break;
        }
        case 'C': {
            const double a = number(&ok), b = number(&ok), c = number(&ok), d = number(&ok), e = number(&ok), f = number(&ok);
            if (!ok)
                return path;
            path.cubicTo(a, b, c, d, e, f);
            break;
        }
        case 'Q': {
            const double a = number(&ok), b = number(&ok), c = number(&ok), d = number(&ok);
            if (!ok)
                return path;
            path.quadTo(a, b, c, d);
            break;
        }
        case 'A': {
            const double rx = number(&ok), ry = number(&ok), rot = number(&ok), large = number(&ok), sweep = number(&ok),
                         x = number(&ok), y = number(&ok);
            if (!ok)
                return path;
            arcTo(path, rx, ry, rot, large != 0, sweep != 0, x, y);
            break;
        }
        case 'Z':
            path.closeSubpath();
            path.moveTo(start);
            break;
        default:
            return path; // an unknown command: draw what was understood
        }
    }
    return path;
}

// Pixel hinting, as native icon sets are drawn: at icon sizes a 24-unit
// glyph scaled by 2/3 puts most lines between two pixel rows, and
// antialiasing smears them into soft grey pairs. Straight segments snap to
// the device pixel grid (whole pixels for fills, pixel centres for strokes
// of odd width) and stroke widths round to whole pixels; curves keep their
// antialiased shape.
static QPainterPath snapped(const QPainterPath &path, const QTransform &toPixels, double offset)
{
    QPainterPath out = toPixels.map(path);
    for (int i = 0; i < out.elementCount(); ++i) {
        const QPainterPath::Element e = out.elementAt(i);
        if (e.type == QPainterPath::MoveToElement || e.type == QPainterPath::LineToElement)
            out.setElementPositionAt(i, std::round(e.x - offset) + offset, std::round(e.y - offset) + offset);
    }
    return out;
}

QImage IconProvider::render(const QString &fill, const QString &stroke, double strokeWidth, double cx, double cy,
                            int px, const QColor &color)
{
    QImage image(px, px, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const double scale = px / 24.0;
    // `c`: how far the drawing sits off the middle of its box, taken back.
    QTransform toPixels;
    toPixels.scale(scale, scale);
    toPixels.translate(-cx, -cy);
    if (!fill.isEmpty()) {
        QPainterPath path = snapped(parsePath(fill), toPixels, 0);
        path.setFillRule(Qt::WindingFill);
        painter.fillPath(path, color);
    }
    if (!stroke.isEmpty()) {
        const double width = std::max(1.0, std::round((strokeWidth > 0 ? strokeWidth : 2) * scale));
        const double offset = int(width) % 2 ? 0.5 : 0.0;
        QPen pen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter.strokePath(snapped(parsePath(stroke), toPixels, offset), pen);
    }
    return image;
}

QImage IconProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    const QStringList parts = id.split('/');
    if (parts.size() < 7) {
        if (size)
            *size = {1, 1};
        return QImage(1, 1, QImage::Format_ARGB32_Premultiplied);
    }
    int px = qBound(1, parts[0].toInt(), 1024);
    if (requestedSize.width() > 0)
        px = qBound(1, requestedSize.width(), 1024);
    // rrggbb, or aarrggbb as QML's color.toString() gives with alpha.
    const QString hex = parts[1];
    QColor color = QColor(QStringLiteral("#") + hex);
    if (!color.isValid())
        color = Qt::white;
    const QImage image = render(fromBase64Url(parts[5]), fromBase64Url(parts[6]), parts[2].toDouble(),
                                parts[3].toDouble(), parts[4].toDouble(), px, color);
    if (size)
        *size = image.size();
    return image;
}
