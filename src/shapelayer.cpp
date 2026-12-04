#include "shapelayer.h"

#include <QCoreApplication>
#include <QPainterPathStroker>
#include <QTransform>

#include <algorithm>
#include <cmath>

namespace shapelayer {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

// Corners rounded by cutting each one back by up to `radius` along both
// sides and joining the cuts with a curve through the old corner.
QPainterPath rounded(const QPolygonF &corners, double radius)
{
    QPainterPath path;
    const int n = corners.size();
    if (n < 3)
        return path;
    if (radius <= 0) {
        path.addPolygon(corners);
        path.closeSubpath();
        return path;
    }
    for (int i = 0; i < n; ++i) {
        const QPointF prev = corners[(i + n - 1) % n], at = corners[i], next = corners[(i + 1) % n];
        const QPointF a = prev - at, b = next - at;
        const double la = std::hypot(a.x(), a.y()), lb = std::hypot(b.x(), b.y());
        const double cut = std::min({radius, la / 2, lb / 2});
        const QPointF in = at + a / std::max(1e-9, la) * cut, out = at + b / std::max(1e-9, lb) * cut;
        if (i == 0)
            path.moveTo(in);
        else
            path.lineTo(in);
        path.quadTo(at, out);
    }
    path.closeSubpath();
    return path;
}

// A smooth pseudo-random value in -1..1 for a point along the outline and
// a moment, from a few fixed sines (no state, so any frame draws alone).
double wave(double along, double time, int channel)
{
    const double c = channel * 1.7;
    return (std::sin(along * 2.1 + time * 1.3 + c) + std::sin(along * 3.7 - time * 0.9 + c * 2.3) * 0.6
            + std::sin(along * 6.3 + time * 2.1 + c * 0.7) * 0.3)
           / 1.9;
}

}

QVector<ParamDef> params()
{
    return {{"starInner", tr("Star Inner Radius"), 50, 1, 100, 0.5, 1, " %"},
            {"roundCorners", tr("Round Corners"), 0, 0, 2000, 0.5, 1, ""},
            {"offsetPath", tr("Offset Paths"), 0, -1000, 1000, 0.5, 1, ""},
            {"wiggleSize", tr("Wiggle Size"), 0, 0, 1000, 0.5, 1, ""},
            {"wiggleDetail", tr("Wiggle Detail"), 10, 1, 100, 1, 0, ""},
            {"wiggleSpeed", tr("Wiggles/Second"), 2, 0, 30, 0.1, 1, ""},
            {"trimStart", tr("Trim Start"), 0, 0, 100, 0.1, 1, " %"},
            {"trimEnd", tr("Trim End"), 100, 0, 100, 0.1, 1, " %"},
            {"trimOffset", tr("Trim Offset"), 0, -36000, 36000, 1, 1, "°"},
            {"repeatCopies", tr("Repeater Copies"), 1, 1, 100, 1, 0, ""},
            {"repeatX", tr("Repeater Position X"), 100, -10000, 10000, 1, 1, ""},
            {"repeatY", tr("Repeater Position Y"), 0, -10000, 10000, 1, 1, ""},
            {"repeatRotation", tr("Repeater Rotation"), 0, -3600, 3600, 0.5, 1, "°"},
            {"repeatScale", tr("Repeater Scale"), 100, 1, 1000, 0.5, 1, " %"}};
}

QPainterPath regular(const Effect &e, double time, double w, double h, bool star)
{
    const int sides = std::clamp(int(std::lround(e.param("sides", time))), 3, 64);
    const double inner = std::clamp(e.param("starInner", time), 1.0, 100.0) / 100;
    QPolygonF corners;
    const int count = star ? sides * 2 : sides;
    for (int i = 0; i < count; ++i) {
        const double angle = -M_PI / 2 + 2 * M_PI * i / count;
        const double r = star && i % 2 ? inner : 1.0;
        corners << QPointF(std::cos(angle) * w / 2 * r, std::sin(angle) * h / 2 * r);
    }
    return rounded(corners, e.param("roundCorners", time));
}

QPainterPath trim(const QPainterPath &path, double start, double end, double offset)
{
    start = std::clamp(start, 0.0, 1.0);
    end = std::clamp(end, 0.0, 1.0);
    if (end < start)
        std::swap(start, end);
    if (end - start >= 1 - 1e-9 || path.isEmpty())
        return path;
    QPainterPath out;
    if (end - start <= 1e-9)
        return out;
    const double length = path.length();
    // Sampled every two units or so: smooth curves stay smooth.
    const int steps = std::clamp(int(length * (end - start) / 2), 8, 4000);
    offset -= std::floor(offset);
    bool drawing = false;
    double last = -1;
    for (int i = 0; i <= steps; ++i) {
        double t = start + (end - start) * i / steps + offset;
        t -= std::floor(t);
        if (i == steps && t == 0 && end + offset >= 1)
            t = 1;
        // Wrapping past the end starts a second piece at the beginning.
        if (drawing && t < last) {
            out.lineTo(path.pointAtPercent(1));
            out.moveTo(path.pointAtPercent(0));
        }
        const QPointF p = path.pointAtPercent(std::clamp(t, 0.0, 1.0));
        if (!drawing)
            out.moveTo(p);
        else
            out.lineTo(p);
        drawing = true;
        last = t;
    }
    return out;
}

QPainterPath operators(const QPainterPath &input, const Effect &e, double time)
{
    QPainterPath path = input;
    // Offset Paths: grown by the outline of a stroke as wide as twice the
    // offset, or shrunk by taking it away.
    if (const double offset = e.param("offsetPath", time); std::abs(offset) > 1e-3) {
        QPainterPathStroker stroker;
        stroker.setWidth(std::abs(offset) * 2);
        stroker.setJoinStyle(Qt::RoundJoin);
        const QPainterPath band = stroker.createStroke(path);
        path = offset > 0 ? path.united(band) : path.subtracted(band);
    }
    // Wiggle Paths: every point of the outline pushed along its normal by a
    // smooth wave that drifts with time.
    if (const double size = e.param("wiggleSize", time); size > 1e-3 && !path.isEmpty()) {
        const double detail = std::clamp(e.param("wiggleDetail", time), 1.0, 100.0);
        const double phase = time / 30.0 * e.param("wiggleSpeed", time) * 2 * M_PI;
        const double length = path.length();
        const int steps = std::clamp(int(length / 3), 24, 3000);
        QPainterPath wiggled;
        for (int i = 0; i <= steps; ++i) {
            const double t = double(i % steps) / steps;
            const QPointF p = path.pointAtPercent(t);
            const double angle = path.angleAtPercent(t) * M_PI / 180;
            const QPointF normal(std::sin(angle), std::cos(angle));
            const QPointF q = p + normal * size * wave(t * detail * 2 * M_PI, phase, 0);
            if (i == 0)
                wiggled.moveTo(q);
            else
                wiggled.lineTo(q);
        }
        wiggled.closeSubpath();
        path = wiggled;
    }
    // Trim Paths.
    const double start = e.param("trimStart", time) / 100, end = e.param("trimEnd", time) / 100;
    if (start > 1e-6 || end < 1 - 1e-6)
        path = trim(path, start, end, e.param("trimOffset", time) / 360);
    // Repeater: copies, each moved, turned and scaled from the one before.
    if (const int copies = std::clamp(int(std::lround(e.param("repeatCopies", time))), 1, 100); copies > 1) {
        const double dx = e.param("repeatX", time), dy = e.param("repeatY", time);
        const double rotation = e.param("repeatRotation", time), scale = e.param("repeatScale", time) / 100;
        QPainterPath all;
        all.setFillRule(Qt::WindingFill);
        QTransform step;
        step.translate(dx, dy);
        step.rotate(rotation);
        step.scale(scale, scale);
        QTransform t;
        for (int i = 0; i < copies; ++i) {
            all.addPath(t.map(path));
            t = step * t;
        }
        // Centered on the copies, so the layer's anchor stays in the middle.
        const QPointF middle = all.boundingRect().center() - path.boundingRect().center();
        path = all.translated(-middle);
    }
    return path;
}

}
