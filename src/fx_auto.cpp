#include "fx_auto.h"

#include "colorlut.h"
#include "compositor.h"
#include "effects.h"
#include "fx_stylize.h"

#include <QCoreApplication>
#include <algorithm>
#include <cmath>
#include <queue>

static QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

// Auto Color, Auto Contrast, Auto Levels, Equalize and Shadow/Highlight:
// each measures the clip's picture at this frame, then grades it with
// curves, so the result goes through the same baked color table as RGB
// Curves and looks the same on both renderers.

namespace {

struct Stats {
    // 256-bin histograms of red, green, blue and luma.
    double hist[4][256] = {};
    double total = 0;
    double midSum[3] = {};
    double midCount = 0;
    // The level `fraction` of the way up channel `c`'s pixels.
    double percentile(int c, double fraction) const
    {
        double seen = 0;
        for (int i = 0; i < 256; ++i) {
            seen += hist[c][i];
            if (seen >= fraction * total)
                return i / 255.0;
        }
        return 1;
    }
    double mean(int c) const
    {
        double sum = 0;
        for (int i = 0; i < 256; ++i)
            sum += hist[c][i] * i;
        return total > 0 ? sum / total / 255.0 : 0.5;
    }
};

bool measure(const Layer &layer, Stats *stats)
{
    QImage image;
    if (layer.kind == Layer::Frame && layer.frame)
        image = layer.frame->toImage(QSize(96, 96), layer.toneMap);
    else if (layer.kind == Layer::Image && !layer.image.isNull())
        image = layer.image.scaled(96, 96, Qt::KeepAspectRatio, Qt::FastTransformation);
    if (image.isNull())
        return false;
    image = image.convertToFormat(QImage::Format_RGBA8888);
    for (int y = 0; y < image.height(); ++y) {
        const uchar *p = image.constScanLine(y);
        for (int x = 0; x < image.width(); ++x, p += 4) {
            if (p[3] < 128)
                continue;
            const int l = qBound(0, int(std::lround(0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2])), 255);
            for (int c = 0; c < 3; ++c)
                stats->hist[c][p[c]] += 1;
            stats->hist[3][l] += 1;
            stats->total += 1;
            if (l > 64 && l < 192) {
                for (int c = 0; c < 3; ++c)
                    stats->midSum[c] += p[c] / 255.0;
                stats->midCount += 1;
            }
        }
    }
    return stats->total > 0;
}

// "x,y;..." through the points, pulled toward no change by `blend`.
QString curve(QVector<QPointF> points, double blend)
{
    std::sort(points.begin(), points.end(), [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
    QVector<QPointF> clean;
    for (QPointF p : points) {
        p.setX(qBound(0.0, p.x(), 1.0));
        p.setY(qBound(0.0, p.y() + (p.x() - p.y()) * blend, 1.0));
        if (!clean.isEmpty() && p.x() - clean.last().x() < 0.004)
            continue;
        clean.append(p);
    }
    if (clean.isEmpty() || clean.first().x() > 0.001)
        clean.prepend(QPointF(0, 0));
    if (clean.last().x() < 0.999)
        clean.append(QPointF(1, 1));
    ToneCurve tone;
    tone.points = clean;
    return tone.toString();
}

// Levels from `lo` to `hi`, with `mid` landing on `midTo` when given.
QString levelsCurve(double lo, double hi, double blend, double mid = -1, double midTo = -1)
{
    if (hi - lo < 0.02)
        hi = qMin(1.0, lo + 0.02);
    QVector<QPointF> points{{lo, 0}, {hi, 1}};
    if (mid > lo + 0.01 && mid < hi - 0.01)
        points.append({mid, qBound(0.02, midTo, 0.98)});
    return curve(points, blend);
}

}

namespace autofx {

void appendCatalog(QVector<EffectDef> &d)
{
    const QString obsolete = "Video Effects/Obsolete";
    const ParamDef blackClip{"blackClip", tr("Black Clip"), 0.1, 0, 10, 0.01, 2, " %"};
    const ParamDef whiteClip{"whiteClip", tr("White Clip"), 0.1, 0, 10, 0.01, 2, " %"};
    const ParamDef blend{"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"};
    d.append({"autoColor", tr("Auto Color"), obsolete, true, false,
              {blackClip, whiteClip, {"snapNeutral", tr("Snap Neutral Midtones"), 1, 0, 1, 1, 0, "", {}, false}, blend}, {}});
    d.append({"autoContrast", tr("Auto Contrast"), obsolete, true, false, {blackClip, whiteClip, blend}, {}});
    d.append({"autoLevels", tr("Auto Levels"), obsolete, true, false, {blackClip, whiteClip, blend}, {}});
    d.append({"equalize", tr("Equalize"), obsolete, true, false,
              {{"mode", tr("Equalize"), 0, 0, 2, 1, 0, "", {tr("RGB"), tr("Brightness"), tr("Photoshop Style")}, false},
               {"amount", tr("Amount to Equalize"), 100, 0, 100, 0.5, 1, " %"}}, {}});
    d.append({"paintBucket", tr("Paint Bucket"), obsolete, true, false,
              {{"x", tr("Fill Point X"), 0, -8000, 8000, 1, 1, ""},
               {"y", tr("Fill Point Y"), 0, -8000, 8000, 1, 1, ""},
               {"selector", tr("Fill Selector"), 0, 0, 1, 1, 0, "", {tr("Color & Alpha"), tr("Straight Color")}, false},
               {"tolerance", tr("Tolerance"), 10, 0, 100, 0.5, 1, ""},
               {"invert", tr("Invert Fill"), 0, 0, 1, 1, 0, "", {}, false},
               {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
               {"style", tr("Paint Style"), 0, 0, 1, 1, 0, "", {tr("On Original Image"), tr("On Transparent")}, false}},
              {{"color", tr("Color"), "#ff0000", "color"}}});
    d.append({"shadowHighlight", tr("Shadow/Highlight"), obsolete, true, false,
              {{"auto", tr("Auto Amounts"), 1, 0, 1, 1, 0, "", {}, false},
               {"shadow", tr("Shadow Amount"), 50, 0, 100, 0.5, 1, ""},
               {"highlight", tr("Highlight Amount"), 0, 0, 100, 0.5, 1, ""},
               blend}, {}});
}

bool handles(const QString &type)
{
    return type == "autoColor" || type == "autoContrast" || type == "autoLevels" || type == "equalize"
           || type == "shadowHighlight";
}

bool curves(const Effect &e, double time, const Layer &layer, Effect *out)
{
    Stats stats;
    if (!measure(layer, &stats))
        return false;
    *out = effects::make("rgbCurves");
    const double blend = e.param("blend", time) / 100;
    const QString &t = e.type;
    if (t == "autoLevels" || t == "autoColor" || t == "autoContrast") {
        const double black = e.param("blackClip", time) / 100, white = 1 - e.param("whiteClip", time) / 100;
        if (t == "autoContrast") {
            // One stretch for all three channels keeps the hues.
            const double lo = std::min({stats.percentile(0, black), stats.percentile(1, black), stats.percentile(2, black)});
            const double hi = std::max({stats.percentile(0, white), stats.percentile(1, white), stats.percentile(2, white)});
            out->strings["curveMaster"] = levelsCurve(lo, hi, blend);
        } else {
            const char *keys[3] = {"curveRed", "curveGreen", "curveBlue"};
            double lo[3], hi[3], mid[3];
            for (int c = 0; c < 3; ++c) {
                lo[c] = stats.percentile(c, black);
                hi[c] = stats.percentile(c, white);
                mid[c] = stats.midCount > 0 ? stats.midSum[c] / stats.midCount : 0.5;
            }
            // Auto Color also pulls the midtones' average to grey.
            const bool snap = t == "autoColor" && e.param("snapNeutral", time) >= 0.5;
            double grey = 0;
            for (int c = 0; c < 3; ++c)
                grey += (mid[c] - lo[c]) / qMax(0.02, hi[c] - lo[c]) / 3;
            for (int c = 0; c < 3; ++c)
                out->strings[keys[c]] = snap ? levelsCurve(lo[c], hi[c], blend, mid[c], grey) : levelsCurve(lo[c], hi[c], blend);
        }
    } else if (t == "equalize") {
        // The cumulative histogram, sampled at nine points, as a curve.
        const int mode = int(e.param("mode", time));
        const double amount = e.param("amount", time) / 100;
        auto cdfCurve = [&](int channel) {
            QVector<QPointF> points;
            double seen = 0;
            int next = 1;
            points.append({0, 0});
            for (int i = 0; i < 256 && next < 8; ++i) {
                seen += stats.hist[channel][i];
                while (next < 8 && i >= next * 32 - 1) {
                    points.append({next / 8.0, seen / stats.total});
                    ++next;
                }
            }
            points.append({1, 1});
            // Keep it rising, so the curve stays a curve.
            for (int i = 1; i < points.size(); ++i)
                points[i].setY(qMax(points[i].y(), points[i - 1].y() + 0.001));
            return curve(points, 1 - amount);
        };
        if (mode == 1) {
            out->strings["curveMaster"] = cdfCurve(3);
        } else {
            out->strings["curveRed"] = cdfCurve(0);
            out->strings["curveGreen"] = cdfCurve(1);
            out->strings["curveBlue"] = cdfCurve(2);
        }
    } else if (t == "shadowHighlight") {
        double shadow = e.param("shadow", time) / 100, highlight = e.param("highlight", time) / 100;
        if (e.param("auto", time) >= 0.5) {
            // Lift dark pictures' shadows, pull bright pictures' highlights.
            const double low = stats.percentile(3, 0.25), high = stats.percentile(3, 0.75);
            shadow = qBound(0.0, (0.35 - low) / 0.35, 1.0);
            highlight = qBound(0.0, (high - 0.7) / 0.3, 1.0);
        }
        QVector<QPointF> points;
        for (int i = 0; i <= 8; ++i) {
            const double x = i / 8.0;
            const double lift = shadow * 0.25 * 27.0 / 4 * x * (1 - x) * (1 - x);
            const double pull = highlight * 0.25 * 27.0 / 4 * x * x * (1 - x);
            points.append({x, x + lift - pull});
        }
        for (int i = 1; i < points.size(); ++i)
            points[i].setY(qMax(points[i].y(), points[i - 1].y() + 0.001));
        out->strings["curveMaster"] = curve(points, blend);
    }
    return true;
}

}

namespace autofx {

bool paintBucket(const Effect &e, double time, const Layer &layer, QSizeF size, StyleOp *out)
{
    // Filled on a copy no bigger than 480 pixels across, then stretched.
    QImage image;
    if (layer.kind == Layer::Frame && layer.frame)
        image = layer.frame->toImage(QSize(480, 480), layer.toneMap);
    else if (layer.kind == Layer::Image && !layer.image.isNull())
        image = layer.image.scaled(480, 480, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (image.isNull() || size.isEmpty())
        return false;
    image = image.convertToFormat(QImage::Format_RGBA8888);
    const int w = image.width(), h = image.height();
    const int sx = qBound(0, int((0.5 + e.param("x", time) / size.width()) * w), w - 1);
    const int sy = qBound(0, int((0.5 + e.param("y", time) / size.height()) * h), h - 1);
    const double tolerance = e.param("tolerance", time) / 100 * 255 * 1.5;
    const bool withAlpha = e.param("selector", time) < 0.5;
    auto at = [&](int x, int y) { return image.constScanLine(y) + x * 4; };
    const uchar *seed = at(sx, sy);
    const int sr = seed[0], sg = seed[1], sb = seed[2], sa = seed[3];
    QVector<uchar> filled(w * h, 0);
    std::queue<QPoint> todo;
    todo.push(QPoint(sx, sy));
    filled[sy * w + sx] = 1;
    while (!todo.empty()) {
        const QPoint p = todo.front();
        todo.pop();
        const QPoint next[4] = {{p.x() + 1, p.y()}, {p.x() - 1, p.y()}, {p.x(), p.y() + 1}, {p.x(), p.y() - 1}};
        for (const QPoint &n : next) {
            if (n.x() < 0 || n.y() < 0 || n.x() >= w || n.y() >= h || filled[n.y() * w + n.x()])
                continue;
            const uchar *c = at(n.x(), n.y());
            double d = std::abs(c[0] - sr) + std::abs(c[1] - sg) + std::abs(c[2] - sb);
            if (withAlpha)
                d += std::abs(c[3] - sa);
            if (d > tolerance)
                continue;
            filled[n.y() * w + n.x()] = 1;
            todo.push(n);
        }
    }
    QColor color(e.strings.value("color", "#ff0000").toString());
    color.setAlphaF(qBound(0.0, e.param("opacity", time) / 100, 1.0));
    const QRgb fill = qPremultiply(color.rgba());
    const bool invert = e.param("invert", time) >= 0.5;
    QImage paint(w, h, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(paint.scanLine(y));
        for (int x = 0; x < w; ++x)
            line[x] = (filled[y * w + x] != 0) != invert ? fill : 0;
    }
    *out = StyleOp();
    out->kind = StyleOp::WriteOn;
    out->p[0] = e.param("style", time) >= 0.5 ? 1 : 0;
    out->map = stylize::imageMap(paint, size);
    return true;
}

}
