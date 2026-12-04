#include "matte.h"

#include "objectmask.h"
#include "parallel.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>
#include <limits>

namespace matte {

namespace {

constexpr float kHard = 1e9f;

std::vector<float> toRgb(const QImage &image)
{
    const QImage in = image.convertToFormat(QImage::Format_RGB32);
    std::vector<float> rgb(size_t(in.width()) * in.height() * 3);
    for (int y = 0; y < in.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(in.constScanLine(y));
        for (int x = 0; x < in.width(); ++x) {
            float *p = &rgb[(size_t(y) * in.width() + x) * 3];
            p[0] = float(qRed(line[x]));
            p[1] = float(qGreen(line[x]));
            p[2] = float(qBlue(line[x]));
        }
    }
    return rgb;
}

std::vector<uint8_t> toMask(const QImage &matte, int w, int h)
{
    const QImage in = (matte.size() == QSize(w, h) ? matte : matte.scaled(w, h)).convertToFormat(QImage::Format_Grayscale8);
    std::vector<uint8_t> mask(size_t(w) * h);
    for (int y = 0; y < h; ++y) {
        const uchar *line = in.constScanLine(y);
        for (int x = 0; x < w; ++x)
            mask[size_t(y) * w + x] = line[x] >= 128 ? 1 : 0;
    }
    return mask;
}

QImage toImage(const std::vector<uint8_t> &mask, int w, int h)
{
    QImage out(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        uchar *line = out.scanLine(y);
        for (int x = 0; x < w; ++x)
            line[x] = mask[size_t(y) * w + x] ? 255 : 0;
    }
    return out;
}

std::vector<float> toFloat(const QImage &matte)
{
    const QImage in = matte.convertToFormat(QImage::Format_Grayscale8);
    std::vector<float> out(size_t(in.width()) * in.height());
    for (int y = 0; y < in.height(); ++y) {
        const uchar *line = in.constScanLine(y);
        for (int x = 0; x < in.width(); ++x)
            out[size_t(y) * in.width() + x] = line[x] / 255.0f;
    }
    return out;
}

QImage fromFloat(const std::vector<float> &values, int w, int h)
{
    QImage out(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        uchar *line = out.scanLine(y);
        for (int x = 0; x < w; ++x)
            line[x] = uchar(std::lround(std::clamp(values[size_t(y) * w + x], 0.0f, 1.0f) * 255));
    }
    return out;
}

// Distance (chamfer 3-4, in pixels) from each pixel to the nearest pixel
// whose mask value is `to`.
std::vector<float> distanceTo(const std::vector<uint8_t> &mask, int w, int h, uint8_t to)
{
    const float far = 1e6f;
    std::vector<float> d(mask.size());
    for (size_t i = 0; i < mask.size(); ++i)
        d[i] = (mask[i] != 0) == (to != 0) ? 0 : far;
    auto at = [&](int x, int y) -> float & { return d[size_t(y) * w + x]; };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float v = at(x, y);
            if (x > 0) v = std::min(v, at(x - 1, y) + 1);
            if (y > 0) {
                v = std::min(v, at(x, y - 1) + 1);
                if (x > 0) v = std::min(v, at(x - 1, y - 1) + 1.414f);
                if (x + 1 < w) v = std::min(v, at(x + 1, y - 1) + 1.414f);
            }
            at(x, y) = v;
        }
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x) {
            float v = at(x, y);
            if (x + 1 < w) v = std::min(v, at(x + 1, y) + 1);
            if (y + 1 < h) {
                v = std::min(v, at(x, y + 1) + 1);
                if (x + 1 < w) v = std::min(v, at(x + 1, y + 1) + 1.414f);
                if (x > 0) v = std::min(v, at(x - 1, y + 1) + 1.414f);
            }
            at(x, y) = v;
        }
    return d;
}

// Whatever background can't reach the picture's edge becomes subject.
void fillHoles(std::vector<uint8_t> &mask, int w, int h)
{
    std::vector<uint8_t> reached(mask.size(), 0);
    std::vector<int> stack;
    auto seed = [&](int i) {
        if (!mask[size_t(i)] && !reached[size_t(i)]) {
            reached[size_t(i)] = 1;
            stack.push_back(i);
        }
    };
    for (int x = 0; x < w; ++x) {
        seed(x);
        seed((h - 1) * w + x);
    }
    for (int y = 0; y < h; ++y) {
        seed(y * w);
        seed(y * w + w - 1);
    }
    while (!stack.empty()) {
        const int p = stack.back();
        stack.pop_back();
        const int x = p % w, y = p / w;
        if (x > 0) seed(p - 1);
        if (x + 1 < w) seed(p + 1);
        if (y > 0) seed(p - w);
        if (y + 1 < h) seed(p + w);
    }
    for (size_t i = 0; i < mask.size(); ++i)
        if (!reached[i])
            mask[i] = 1;
}

// Only the pieces of the mask that touch a seed pixel.
void keepSeeded(std::vector<uint8_t> &mask, int w, int h, const std::vector<uint8_t> &seeds)
{
    std::vector<uint8_t> keep(mask.size(), 0);
    std::vector<int> stack;
    for (size_t i = 0; i < mask.size(); ++i)
        if (seeds[i] && mask[i]) {
            keep[i] = 1;
            stack.push_back(int(i));
        }
    while (!stack.empty()) {
        const int p = stack.back();
        stack.pop_back();
        const int x = p % w, y = p / w;
        for (const int q : {x > 0 ? p - 1 : -1, x + 1 < w ? p + 1 : -1, y > 0 ? p - w : -1, y + 1 < h ? p + w : -1})
            if (q >= 0 && mask[size_t(q)] && !keep[size_t(q)]) {
                keep[size_t(q)] = 1;
                stack.push_back(q);
            }
    }
    mask.swap(keep);
}

// Drops pieces smaller than `minimum` pixels.
void dropSpecks(std::vector<uint8_t> &mask, int w, int h, int minimum)
{
    std::vector<int> label(mask.size(), -1);
    std::vector<int> stack, members;
    for (size_t start = 0; start < mask.size(); ++start) {
        if (!mask[start] || label[start] >= 0)
            continue;
        members.clear();
        stack.push_back(int(start));
        label[start] = 1;
        while (!stack.empty()) {
            const int p = stack.back();
            stack.pop_back();
            members.push_back(p);
            const int x = p % w, y = p / w;
            for (const int q : {x > 0 ? p - 1 : -1, x + 1 < w ? p + 1 : -1, y > 0 ? p - w : -1, y + 1 < h ? p + w : -1})
                if (q >= 0 && mask[size_t(q)] && label[size_t(q)] < 0) {
                    label[size_t(q)] = 1;
                    stack.push_back(q);
                }
        }
        if (int(members.size()) < minimum)
            for (const int p : members)
                mask[size_t(p)] = 0;
    }
}

// The cost of cutting between neighbors: cheap across a color edge.
void edgeWeights(const std::vector<float> &rgb, int w, int h, float gamma, std::vector<float> &right, std::vector<float> &down)
{
    auto step2 = [&](size_t a, size_t b) {
        float s = 0;
        for (int k = 0; k < 3; ++k)
            s += (rgb[a * 3 + k] - rgb[b * 3 + k]) * (rgb[a * 3 + k] - rgb[b * 3 + k]);
        return s;
    };
    double mean = 0;
    int count = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * w + x;
            if (x + 1 < w) { mean += step2(i, i + 1); ++count; }
            if (y + 1 < h) { mean += step2(i, i + size_t(w)); ++count; }
        }
    const float beta = float(1.0 / (2 * std::max(1e-6, mean / std::max(1, count))));
    right.assign(size_t(w) * h, 0);
    down.assign(size_t(w) * h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * w + x;
            if (x + 1 < w)
                right[i] = gamma * std::exp(-beta * step2(i, i + 1));
            if (y + 1 < h)
                down[i] = gamma * std::exp(-beta * step2(i, i + size_t(w)));
        }
}

bool invert3(const double m[9], double out[9], double *det)
{
    const double d = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
    if (std::abs(d) < 1e-12)
        return false;
    out[0] = (m[4] * m[8] - m[5] * m[7]) / d;
    out[1] = (m[2] * m[7] - m[1] * m[8]) / d;
    out[2] = (m[1] * m[5] - m[2] * m[4]) / d;
    out[3] = (m[5] * m[6] - m[3] * m[8]) / d;
    out[4] = (m[0] * m[8] - m[2] * m[6]) / d;
    out[5] = (m[2] * m[3] - m[0] * m[5]) / d;
    out[6] = (m[3] * m[7] - m[4] * m[6]) / d;
    out[7] = (m[1] * m[6] - m[0] * m[7]) / d;
    out[8] = (m[0] * m[4] - m[1] * m[3]) / d;
    if (det)
        *det = d;
    return true;
}

// Colors of the pixels where `pick` is true, every `stride`-th one so a
// big region doesn't slow the fit down.
std::vector<float> samples(const std::vector<float> &rgb, const std::vector<uint8_t> &pick, uint8_t value)
{
    size_t count = 0;
    for (const uint8_t p : pick)
        count += p == value;
    const size_t stride = std::max<size_t>(1, count / 12000);
    std::vector<float> out;
    out.reserve((count / stride + 1) * 3);
    size_t seen = 0;
    for (size_t i = 0; i < pick.size(); ++i)
        if (pick[i] == value && seen++ % stride == 0)
            out.insert(out.end(), &rgb[i * 3], &rgb[i * 3] + 3);
    return out;
}

// A small box blur of the colors, so noise doesn't speckle the cut.
std::vector<float> smooth(const std::vector<float> &rgb, int w, int h)
{
    std::vector<float> out(rgb.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int k = 0; k < 3; ++k) {
                float sum = 0;
                int n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = std::clamp(x + dx, 0, w - 1), yy = std::clamp(y + dy, 0, h - 1);
                        sum += rgb[(size_t(yy) * w + xx) * 3 + k];
                        ++n;
                    }
                out[(size_t(y) * w + x) * 3 + k] = sum / n;
            }
    return out;
}

// The sum over a box, from an integral image (w + 1) x (h + 1).
struct Integral {
    int w = 0, h = 0;
    std::vector<double> s;
    Integral(const std::vector<float> &v, int width, int height) : w(width), h(height), s(size_t(width + 1) * (height + 1), 0)
    {
        for (int y = 0; y < h; ++y) {
            double row = 0;
            for (int x = 0; x < w; ++x) {
                row += v[size_t(y) * w + x];
                s[size_t(y + 1) * (w + 1) + x + 1] = s[size_t(y) * (w + 1) + x + 1] + row;
            }
        }
    }
    // Mean over the box of radius r round (x, y), clipped to the picture.
    double mean(int x, int y, int r) const
    {
        const int x0 = std::max(0, x - r), y0 = std::max(0, y - r), x1 = std::min(w, x + r + 1), y1 = std::min(h, y + r + 1);
        const double sum = s[size_t(y1) * (w + 1) + x1] - s[size_t(y0) * (w + 1) + x1] - s[size_t(y1) * (w + 1) + x0] + s[size_t(y0) * (w + 1) + x0];
        return sum / std::max(1, (x1 - x0) * (y1 - y0));
    }
};

std::vector<float> boxMean(const std::vector<float> &v, int w, int h, int r)
{
    const Integral in(v, w, h);
    std::vector<float> out(v.size());
    parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y)
            for (int x = 0; x < w; ++x)
                out[size_t(y) * w + x] = float(in.mean(x, y, r));
    });
    return out;
}

// Grayscale morphology with a square of radius r, separable.
std::vector<float> extreme(const std::vector<float> &v, int w, int h, int r, bool grow)
{
    std::vector<float> tmp(v.size()), out(v.size());
    auto pick = [grow](float a, float b) { return grow ? std::max(a, b) : std::min(a, b); };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float m = v[size_t(y) * w + x];
            for (int k = std::max(0, x - r); k <= std::min(w - 1, x + r); ++k)
                m = pick(m, v[size_t(y) * w + k]);
            tmp[size_t(y) * w + x] = m;
        }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float m = tmp[size_t(y) * w + x];
            for (int k = std::max(0, y - r); k <= std::min(h - 1, y + r); ++k)
                m = pick(m, tmp[size_t(k) * w + x]);
            out[size_t(y) * w + x] = m;
        }
    return out;
}

} // namespace

// ---- Strokes ----------------------------------------------------------------------

QString strokesToJson(const QVector<KeyStrokes> &keys)
{
    QJsonArray list;
    for (const KeyStrokes &key : keys) {
        QJsonArray strokes;
        for (const Stroke &s : key.strokes) {
            QJsonArray points;
            for (const QPointF &p : s.points) {
                points.append(std::round(p.x() * 10000) / 10000);
                points.append(std::round(p.y() * 10000) / 10000);
            }
            strokes.append(QJsonObject{{"in", s.include}, {"r", std::round(s.radius * 10000) / 10000}, {"p", points}});
        }
        list.append(QJsonObject{{"t", key.time}, {"s", strokes}});
    }
    return QString::fromUtf8(QJsonDocument(list).toJson(QJsonDocument::Compact));
}

QVector<KeyStrokes> strokesFromJson(const QString &json)
{
    QVector<KeyStrokes> keys;
    const QJsonArray list = QJsonDocument::fromJson(json.toUtf8()).array();
    for (const QJsonValue &k : list) {
        const QJsonObject o = k.toObject();
        KeyStrokes key;
        key.time = o.value("t").toDouble();
        for (const QJsonValue &sv : o.value("s").toArray()) {
            const QJsonObject so = sv.toObject();
            Stroke s;
            s.include = so.value("in").toBool(true);
            s.radius = std::clamp(so.value("r").toDouble(0.02), 0.001, 0.5);
            const QJsonArray points = so.value("p").toArray();
            for (int i = 0; i + 1 < points.size(); i += 2)
                s.points.append(QPointF(points[i].toDouble(), points[i + 1].toDouble()));
            if (!s.points.isEmpty())
                key.strokes.append(s);
        }
        if (!key.strokes.isEmpty())
            keys.append(key);
    }
    std::sort(keys.begin(), keys.end(), [](const KeyStrokes &a, const KeyStrokes &b) { return a.time < b.time; });
    return keys;
}

QImage working(const QImage &picture)
{
    if (picture.isNull())
        return {};
    const double factor = double(kWorkSize) / std::max(picture.width(), picture.height());
    const QSize size(std::max(1, int(std::lround(picture.width() * factor))), std::max(1, int(std::lround(picture.height() * factor))));
    return picture.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
}

std::vector<uint8_t> paint(const QVector<Stroke> &strokes, int w, int h)
{
    // Each stroke is a chain of round-capped segments, stamped in order so
    // a later stroke wins where two overlap. Plain arithmetic rather than
    // QPainter, since this runs on analysis threads.
    std::vector<uint8_t> out(size_t(std::max(0, w)) * std::max(0, h), 0);
    for (const Stroke &s : strokes) {
        const double r = std::max(0.75, s.radius * h);
        const uint8_t value = s.include ? 1 : 2;
        for (int i = 0; i < s.points.size(); ++i) {
            const QPointF a(s.points[i].x() * w, s.points[i].y() * h);
            const QPointF b = i + 1 < s.points.size() ? QPointF(s.points[i + 1].x() * w, s.points[i + 1].y() * h) : a;
            if (i + 1 >= s.points.size() && s.points.size() > 1)
                break;
            const int x0 = std::max(0, int(std::floor(std::min(a.x(), b.x()) - r))), x1 = std::min(w - 1, int(std::ceil(std::max(a.x(), b.x()) + r)));
            const int y0 = std::max(0, int(std::floor(std::min(a.y(), b.y()) - r))), y1 = std::min(h - 1, int(std::ceil(std::max(a.y(), b.y()) + r)));
            const QPointF d = b - a;
            const double length2 = d.x() * d.x() + d.y() * d.y();
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const QPointF p(x + 0.5, y + 0.5);
                    const double t = length2 > 0 ? std::clamp(((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / length2, 0.0, 1.0) : 0;
                    const QPointF q = a + d * t;
                    if ((p.x() - q.x()) * (p.x() - q.x()) + (p.y() - q.y()) * (p.y() - q.y()) <= r * r)
                        out[size_t(y) * w + x] = value;
                }
        }
    }
    return out;
}

// ---- Color models ---------------------------------------------------------------

bool Gmm::fit(const std::vector<float> &rgb)
{
    const int n = int(rgb.size() / 3);
    used = 0;
    if (n < 8)
        return false;
    // k-means, seeded with points spread apart (each next seed the color
    // farthest from those picked), a few rounds.
    std::vector<std::array<double, 3>> centers;
    centers.push_back({rgb[0], rgb[1], rgb[2]});
    std::vector<double> nearest(size_t(n), std::numeric_limits<double>::max());
    while (int(centers.size()) < K) {
        int far = -1;
        double farthest = -1;
        const auto &c = centers.back();
        for (int i = 0; i < n; ++i) {
            const float *p = &rgb[size_t(i) * 3];
            const double d = (p[0] - c[0]) * (p[0] - c[0]) + (p[1] - c[1]) * (p[1] - c[1]) + (p[2] - c[2]) * (p[2] - c[2]);
            nearest[size_t(i)] = std::min(nearest[size_t(i)], d);
            if (nearest[size_t(i)] > farthest) {
                farthest = nearest[size_t(i)];
                far = i;
            }
        }
        if (far < 0 || farthest < 1)
            break;
        centers.push_back({rgb[size_t(far) * 3], rgb[size_t(far) * 3 + 1], rgb[size_t(far) * 3 + 2]});
    }
    const int k = int(centers.size());
    std::vector<int> owner(size_t(n), 0);
    for (int round = 0; round < 6; ++round) {
        std::vector<std::array<double, 4>> sums(size_t(k), {0, 0, 0, 0});
        for (int i = 0; i < n; ++i) {
            const float *p = &rgb[size_t(i) * 3];
            double best = std::numeric_limits<double>::max();
            for (int j = 0; j < k; ++j) {
                const auto &c = centers[size_t(j)];
                const double d = (p[0] - c[0]) * (p[0] - c[0]) + (p[1] - c[1]) * (p[1] - c[1]) + (p[2] - c[2]) * (p[2] - c[2]);
                if (d < best) {
                    best = d;
                    owner[size_t(i)] = j;
                }
            }
            auto &s = sums[size_t(owner[size_t(i)])];
            s[0] += p[0];
            s[1] += p[1];
            s[2] += p[2];
            s[3] += 1;
        }
        for (int j = 0; j < k; ++j)
            if (sums[size_t(j)][3] > 0)
                centers[size_t(j)] = {sums[size_t(j)][0] / sums[size_t(j)][3], sums[size_t(j)][1] / sums[size_t(j)][3], sums[size_t(j)][2] / sums[size_t(j)][3]};
    }
    // Each cluster's weight, mean and covariance (with a floor on the
    // variance, so a flat color doesn't make a needle).
    for (int j = 0; j < k; ++j) {
        double count = 0, mean[3] = {0, 0, 0}, cov[9] = {};
        for (int i = 0; i < n; ++i)
            if (owner[size_t(i)] == j) {
                const float *p = &rgb[size_t(i) * 3];
                for (int a = 0; a < 3; ++a)
                    mean[a] += p[a];
                count += 1;
            }
        if (count < 2)
            continue;
        for (double &m : mean)
            m /= count;
        for (int i = 0; i < n; ++i)
            if (owner[size_t(i)] == j) {
                const float *p = &rgb[size_t(i) * 3];
                for (int a = 0; a < 3; ++a)
                    for (int b = 0; b < 3; ++b)
                        cov[a * 3 + b] += (p[a] - mean[a]) * (p[b] - mean[b]);
            }
        for (double &c : cov)
            c /= count;
        for (int a = 0; a < 3; ++a)
            cov[a * 4] += 9.0;
        double inverse[9], det = 0;
        if (!invert3(cov, inverse, &det) || det <= 0)
            continue;
        Component &part = parts[size_t(used++)];
        part.weight = count / n;
        part.mean = {mean[0], mean[1], mean[2]};
        std::copy(inverse, inverse + 9, part.inverse.begin());
        part.logNorm = std::log(part.weight) - 0.5 * (3 * std::log(2 * M_PI) + std::log(det));
    }
    return used > 0;
}

double Gmm::cost(const float *c) const
{
    double terms[K];
    double top = -std::numeric_limits<double>::max();
    for (int j = 0; j < used; ++j) {
        const Component &part = parts[size_t(j)];
        const double d[3] = {c[0] - part.mean[0], c[1] - part.mean[1], c[2] - part.mean[2]};
        double q = 0;
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b)
                q += d[a] * part.inverse[size_t(a * 3 + b)] * d[b];
        terms[j] = part.logNorm - 0.5 * q;
        top = std::max(top, terms[j]);
    }
    if (used == 0)
        return 30;
    double sum = 0;
    for (int j = 0; j < used; ++j)
        sum += std::exp(terms[j] - top);
    // Capped, so one odd color can't outweigh its neighbors' edges.
    return std::min(60.0, -(top + std::log(sum)));
}

// ---- Cuts ------------------------------------------------------------------------

QImage cutKey(const QImage &pictureIn, const QVector<Stroke> &strokes, Models *models)
{
    const QImage picture = pictureIn.convertToFormat(QImage::Format_RGB32);
    const int w = picture.width(), h = picture.height();
    if (w < 4 || h < 4)
        return {};
    const std::vector<uint8_t> painted = paint(strokes, w, h);
    if (std::none_of(painted.begin(), painted.end(), [](uint8_t p) { return p == 1; }))
        return {};
    const std::vector<float> rgb = smooth(toRgb(picture), w, h);

    // The first guess: the Object Mask's region round each click, and
    // everything painted in.
    std::vector<uint8_t> label(size_t(w) * h, 0);
    for (const Stroke &s : strokes) {
        if (!s.include)
            continue;
        for (const QPointF &point : s.points) {
            const objectmask::Selection sel = objectmask::select(picture, QPoint(int(point.x() * w), int(point.y() * h)));
            if (sel.width <= 0 || sel.area > sel.width * sel.height * 0.8)
                continue;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    if (sel.inside[size_t(std::min(sel.height - 1, y * sel.height / h)) * sel.width + std::min(sel.width - 1, x * sel.width / w)])
                        label[size_t(y) * w + x] = 1;
        }
    }
    for (size_t i = 0; i < label.size(); ++i)
        if (painted[i] == 1)
            label[i] = 1;
        else if (painted[i] == 2)
            label[i] = 0;

    // Where the subject may be: a box round the guess, grown by its own
    // size each way and down to the frame's foot, since a clicked face or
    // shirt usually has a body under it. Outside is backdrop.
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (label[size_t(y) * w + x]) {
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
            }
    const int grow = std::max({x1 - x0, y1 - y0, std::max(w, h) / 12});
    x0 = std::max(0, x0 - grow);
    y0 = std::max(0, y0 - grow);
    x1 = std::min(w - 1, x1 + grow);
    y1 = std::min(h - 1, y1 + 3 * grow);
    // Painted strokes widen it too.
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (painted[size_t(y) * w + x] == 1) {
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
            }

    std::vector<float> right, down;
    edgeWeights(rgb, w, h, 50, right, down);
    std::vector<uint8_t> seeds(painted.size());
    for (size_t i = 0; i < painted.size(); ++i)
        seeds[i] = painted[i] == 1;
    Models fitted;
    std::vector<float> objectCost(label.size()), backgroundCost(label.size());
    for (int round = 0; round < 4; ++round) {
        Models next;
        next.valid = next.subject.fit(samples(rgb, label, 1)) && next.backdrop.fit(samples(rgb, label, 0));
        if (!next.valid)
            break;
        fitted = next;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = size_t(y) * w + x;
                if (painted[i] == 1) {
                    objectCost[i] = 0;
                    backgroundCost[i] = kHard;
                } else if (painted[i] == 2 || x < x0 || x > x1 || y < y0 || y > y1) {
                    objectCost[i] = kHard;
                    backgroundCost[i] = 0;
                } else {
                    objectCost[i] = float(fitted.subject.cost(&rgb[i * 3]));
                    backgroundCost[i] = float(fitted.backdrop.cost(&rgb[i * 3]));
                }
            }
        std::vector<uint8_t> cut = objectmask::cutGrid(w, h, objectCost, backgroundCost, right, down);
        keepSeeded(cut, w, h, seeds);
        fillHoles(cut, w, h);
        for (size_t i = 0; i < cut.size(); ++i)
            if (painted[i] == 2)
                cut[i] = 0;
        const bool same = cut == label;
        label.swap(cut);
        if (same)
            break;
    }
    if (models && fitted.valid)
        *models = fitted;
    return toImage(label, w, h);
}

QImage cutNext(const QImage &pictureIn, const QImage &previousPicture, const QImage &previousMatte, Models &models,
               const QVector<Stroke> &strokes)
{
    const QImage picture = pictureIn.convertToFormat(QImage::Format_RGB32);
    const int w = picture.width(), h = picture.height();
    if (w < 4 || h < 4 || previousMatte.isNull())
        return {};
    const std::vector<uint8_t> previous = toMask(previousMatte, w, h);
    const std::vector<float> rgb = smooth(toRgb(picture), w, h);
    const std::vector<float> before = smooth(toRgb(previousPicture.scaled(w, h)), w, h);
    if (std::none_of(previous.begin(), previous.end(), [](uint8_t v) { return v; }))
        return toImage(previous, w, h);

    // How the subject moved: the shift that best matches the pixels under
    // the old matte (sum of absolute differences, coarse then fine).
    const int reach = std::max(4, std::max(w, h) / 12);
    auto sad = [&](int dx, int dy, int stride) {
        double sum = 0;
        int count = 0;
        for (int y = 0; y < h; y += stride)
            for (int x = 0; x < w; x += stride) {
                const size_t i = size_t(y) * w + x;
                if (!previous[i])
                    continue;
                const int xx = x + dx, yy = y + dy;
                if (xx < 0 || yy < 0 || xx >= w || yy >= h)
                    continue;
                const size_t j = size_t(yy) * w + xx;
                sum += std::abs(before[i * 3] - rgb[j * 3]) + std::abs(before[i * 3 + 1] - rgb[j * 3 + 1]) + std::abs(before[i * 3 + 2] - rgb[j * 3 + 2]);
                ++count;
            }
        // A small pull toward no motion, so a flat subject stays put.
        return count > 0 ? sum / count + 0.05 * (std::abs(dx) + std::abs(dy)) : 1e18;
    };
    int bx = 0, by = 0;
    double best = sad(0, 0, 2);
    for (int dy = -reach; dy <= reach; dy += 2)
        for (int dx = -reach; dx <= reach; dx += 2)
            if (const double d = sad(dx, dy, 3); d < best) {
                best = d;
                bx = dx;
                by = dy;
            }
    best = sad(bx, by, 1);
    const int cx = bx, cy = by;
    for (int dy = cy - 1; dy <= cy + 1; ++dy)
        for (int dx = cx - 1; dx <= cx + 1; ++dx)
            if (const double d = sad(dx, dy, 1); d < best) {
                best = d;
                bx = dx;
                by = dy;
            }
    std::vector<uint8_t> moved(previous.size(), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int sx = x - bx, sy = y - by;
            if (sx >= 0 && sy >= 0 && sx < w && sy < h)
                moved[size_t(y) * w + x] = previous[size_t(sy) * w + sx];
        }

    // Sure subject deep inside it, sure backdrop far outside, and a band
    // round the edge left to the cut.
    const float band = float(std::max(3, std::max(w, h) / 28));
    const std::vector<float> toOutside = distanceTo(moved, w, h, 0), toInside = distanceTo(moved, w, h, 1);
    std::vector<uint8_t> zone(moved.size(), 0); // 1 sure subject, 2 sure backdrop
    for (size_t i = 0; i < moved.size(); ++i)
        zone[i] = moved[i] && toOutside[i] > band ? 1 : !moved[i] && toInside[i] > band ? 2 : 0;
    const std::vector<uint8_t> painted = paint(strokes, w, h);
    for (size_t i = 0; i < zone.size(); ++i)
        if (painted[i])
            zone[i] = painted[i];

    // The color models follow the light: refit from this frame's sure
    // parts (the backdrop from near the subject, where it matters), the
    // key frame's models when there's too little to fit.
    std::vector<uint8_t> near(zone.size(), 0);
    for (size_t i = 0; i < zone.size(); ++i)
        near[i] = zone[i] == 1 ? 1 : zone[i] == 2 && toInside[i] < band * 4 ? 2 : 0;
    Models local;
    if (local.subject.fit(samples(rgb, near, 1)) && local.backdrop.fit(samples(rgb, near, 2))) {
        local.valid = true;
        models = local;
    }

    std::vector<float> right, down;
    edgeWeights(rgb, w, h, 50, right, down);
    std::vector<float> objectCost(zone.size()), backgroundCost(zone.size());
    const float stay = 2.0f; // the pull toward last frame's label
    for (size_t i = 0; i < zone.size(); ++i) {
        if (zone[i] == 1) {
            objectCost[i] = 0;
            backgroundCost[i] = kHard;
        } else if (zone[i] == 2) {
            objectCost[i] = kHard;
            backgroundCost[i] = 0;
        } else {
            objectCost[i] = float(models.subject.cost(&rgb[i * 3])) + (moved[i] ? 0 : stay);
            backgroundCost[i] = float(models.backdrop.cost(&rgb[i * 3])) + (moved[i] ? stay : 0);
        }
    }
    std::vector<uint8_t> cut = objectmask::cutGrid(w, h, objectCost, backgroundCost, right, down);
    std::vector<uint8_t> seeds(zone.size());
    for (size_t i = 0; i < zone.size(); ++i)
        seeds[i] = zone[i] == 1;
    keepSeeded(cut, w, h, seeds);
    fillHoles(cut, w, h);
    for (size_t i = 0; i < cut.size(); ++i)
        if (painted[i] == 2)
            cut[i] = 0;
    if (std::none_of(cut.begin(), cut.end(), [](uint8_t v) { return v; }))
        return toImage(moved, w, h);
    return toImage(cut, w, h);
}

QImage difference(const QImage &pictureIn, const QImage &plateIn, double threshold, double softness)
{
    const QImage picture = pictureIn.convertToFormat(QImage::Format_RGB32);
    const int w = picture.width(), h = picture.height();
    if (w < 2 || h < 2 || plateIn.isNull())
        return {};
    const QImage plate = plateIn.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    const std::vector<float> a = smooth(toRgb(picture), w, h), b = smooth(toRgb(plate), w, h);
    const double soft = std::max(0.01, softness);
    std::vector<float> objectCost(size_t(w) * h), backgroundCost(size_t(w) * h);
    for (size_t i = 0; i < objectCost.size(); ++i) {
        const float *p = &a[i * 3], *q = &b[i * 3];
        const double d = std::sqrt((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2])) / (255 * std::sqrt(3.0));
        const double t = std::clamp((d - (threshold - soft / 2)) / soft, 0.0, 1.0);
        const double keep = std::clamp(t * t * (3 - 2 * t), 0.02, 0.98);
        objectCost[i] = float(-std::log(keep) * 6);
        backgroundCost[i] = float(-std::log(1 - keep) * 6);
    }
    std::vector<float> right, down;
    edgeWeights(a, w, h, 6, right, down);
    std::vector<uint8_t> cut = objectmask::cutGrid(w, h, objectCost, backgroundCost, right, down);
    dropSpecks(cut, w, h, std::max(4, w * h / 600));
    fillHoles(cut, w, h);
    return toImage(cut, w, h);
}

// ---- Clean-up passes ------------------------------------------------------------

QImage guided(const QImage &guide, const QImage &matte, int radius, double epsilon)
{
    if (matte.isNull() || guide.isNull())
        return matte;
    const int w = matte.width(), h = matte.height();
    const QImage g = guide.size() == matte.size() ? guide.convertToFormat(QImage::Format_RGB32)
                                                  : guide.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    const int r = std::max(1, radius);
    const size_t n = size_t(w) * h;
    std::vector<float> I[3], p = toFloat(matte);
    for (auto &c : I)
        c.resize(n);
    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(g.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            I[0][size_t(y) * w + x] = qRed(line[x]) / 255.0f;
            I[1][size_t(y) * w + x] = qGreen(line[x]) / 255.0f;
            I[2][size_t(y) * w + x] = qBlue(line[x]) / 255.0f;
        }
    }
    // The color guided filter: per window, the matte as a linear function
    // of the guide's color, a = (Sigma + eps U)^-1 cov(I, p), b = mean p - a . mean I.
    std::vector<float> meanI[3], meanIp[3], prod(n);
    for (int c = 0; c < 3; ++c) {
        meanI[c] = boxMean(I[c], w, h, r);
        for (size_t i = 0; i < n; ++i)
            prod[i] = I[c][i] * p[i];
        meanIp[c] = boxMean(prod, w, h, r);
    }
    const std::vector<float> meanP = boxMean(p, w, h, r);
    std::vector<float> var[6];
    const int pairs[6][2] = {{0, 0}, {0, 1}, {0, 2}, {1, 1}, {1, 2}, {2, 2}};
    for (int k = 0; k < 6; ++k) {
        for (size_t i = 0; i < n; ++i)
            prod[i] = I[pairs[k][0]][i] * I[pairs[k][1]][i];
        var[k] = boxMean(prod, w, h, r);
    }
    std::vector<float> A[3], B(n);
    for (auto &c : A)
        c.resize(n);
    // Rows at a time across the cores: this runs for every frame shown.
    parallelFor(h, qint64(w) * h * 8, [&](int first, int last) {
        for (size_t i = size_t(first) * w; i < size_t(last) * w; ++i) {
            const double mi[3] = {meanI[0][i], meanI[1][i], meanI[2][i]};
            const double cov[3] = {meanIp[0][i] - mi[0] * meanP[i], meanIp[1][i] - mi[1] * meanP[i], meanIp[2][i] - mi[2] * meanP[i]};
            double s[9];
            s[0] = var[0][i] - mi[0] * mi[0] + epsilon;
            s[1] = s[3] = var[1][i] - mi[0] * mi[1];
            s[2] = s[6] = var[2][i] - mi[0] * mi[2];
            s[4] = var[3][i] - mi[1] * mi[1] + epsilon;
            s[5] = s[7] = var[4][i] - mi[1] * mi[2];
            s[8] = var[5][i] - mi[2] * mi[2] + epsilon;
            double inv[9];
            double a[3] = {0, 0, 0};
            if (invert3(s, inv, nullptr))
                for (int k = 0; k < 3; ++k)
                    a[k] = inv[k * 3] * cov[0] + inv[k * 3 + 1] * cov[1] + inv[k * 3 + 2] * cov[2];
            for (int k = 0; k < 3; ++k)
                A[k][i] = float(a[k]);
            B[i] = float(meanP[i] - a[0] * mi[0] - a[1] * mi[1] - a[2] * mi[2]);
        }
    });
    for (auto &c : A)
        c = boxMean(c, w, h, r);
    B = boxMean(B, w, h, r);
    std::vector<float> q(n);
    for (size_t i = 0; i < n; ++i)
        q[i] = A[0][i] * I[0][i] + A[1][i] * I[1][i] + A[2][i] * I[2][i] + B[i];
    return fromFloat(q, w, h);
}

QImage adjust(const QImage &matte, double shift, double choke, double feather)
{
    if (matte.isNull())
        return matte;
    const int w = matte.width(), h = matte.height();
    std::vector<float> v = toFloat(matte);
    if (const int r = int(std::lround(std::abs(shift))); r > 0)
        v = extreme(v, w, h, r, shift > 0);
    if (choke > 0) {
        // Harden the soft edge inward: what was half covered or less goes.
        const float low = float(std::clamp(choke, 0.0, 1.0) * 0.5);
        for (float &a : v)
            a = std::clamp((a - low) / std::max(1e-3f, 1 - low), 0.0f, 1.0f);
    }
    if (feather > 0.3) {
        // Three box blurs come close to a Gaussian of sigma `feather` / 2.
        const int r = std::max(1, int(std::lround(feather / 2)));
        for (int pass = 0; pass < 3; ++pass)
            v = boxMean(v, w, h, r);
    }
    return fromFloat(v, w, h);
}

QImage blend(const QVector<QImage> &mattes, const QVector<double> &weights)
{
    QSize size;
    for (const QImage &m : mattes)
        if (!m.isNull()) {
            size = m.size();
            break;
        }
    if (!size.isValid())
        return {};
    const int w = size.width(), h = size.height();
    std::vector<float> sum(size_t(w) * h, 0);
    double total = 0;
    for (int k = 0; k < mattes.size(); ++k) {
        if (mattes[k].isNull())
            continue;
        const double weight = k < weights.size() ? weights[k] : 1;
        const std::vector<float> v = toFloat(mattes[k].size() == size ? mattes[k] : mattes[k].scaled(size));
        for (size_t i = 0; i < sum.size(); ++i)
            sum[i] += float(v[i] * weight);
        total += weight;
    }
    if (total <= 0)
        return {};
    for (float &s : sum)
        s = float(s / total);
    return fromFloat(sum, w, h);
}

QColor backdrop(const QImage &pictureIn, const QImage &matte)
{
    if (pictureIn.isNull() || matte.isNull())
        return QColor();
    const QImage picture = pictureIn.scaled(matte.size()).convertToFormat(QImage::Format_RGB32);
    const QImage m = matte.convertToFormat(QImage::Format_Grayscale8);
    double sum[3] = {0, 0, 0}, total = 0;
    for (int y = 0; y < m.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(picture.constScanLine(y));
        const uchar *a = m.constScanLine(y);
        for (int x = 0; x < m.width(); ++x) {
            const double weight = a[x] < 24 ? 1 : 0;
            sum[0] += qRed(line[x]) * weight;
            sum[1] += qGreen(line[x]) * weight;
            sum[2] += qBlue(line[x]) * weight;
            total += weight;
        }
    }
    if (total < 1)
        return QColor();
    return QColor(int(sum[0] / total), int(sum[1] / total), int(sum[2] / total));
}

KeySetup smartKey(const QImage &pictureIn)
{
    KeySetup setup;
    const QImage picture = working(pictureIn);
    if (picture.isNull())
        return setup;
    const int w = picture.width(), h = picture.height();
    const int bx = std::max(2, w / 12), by = std::max(2, h / 12);
    // The border's colors in a coarse histogram; the fullest bin is the
    // backdrop, refined to the mean of the colors near it.
    std::vector<QRgb> border;
    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(picture.constScanLine(y));
        for (int x = 0; x < w; ++x)
            if (x < bx || x >= w - bx || y < by || y >= h - by)
                border.push_back(line[x]);
    }
    std::vector<int> bins(512, 0);
    auto bin = [](QRgb c) { return (qRed(c) / 32) * 64 + (qGreen(c) / 32) * 8 + qBlue(c) / 32; };
    for (const QRgb c : border)
        ++bins[size_t(bin(c))];
    const int top = int(std::max_element(bins.begin(), bins.end()) - bins.begin());
    double mean[3] = {0, 0, 0};
    int count = 0;
    for (const QRgb c : border)
        if (bin(c) == top) {
            mean[0] += qRed(c);
            mean[1] += qGreen(c);
            mean[2] += qBlue(c);
            ++count;
        }
    for (double &m : mean)
        m /= std::max(1, count);
    for (int round = 0; round < 2; ++round) {
        double next[3] = {0, 0, 0};
        int n = 0;
        for (const QRgb c : border)
            if (std::hypot(qRed(c) - mean[0], qGreen(c) - mean[1], qBlue(c) - mean[2]) < 48) {
                next[0] += qRed(c);
                next[1] += qGreen(c);
                next[2] += qBlue(c);
                ++n;
            }
        if (n == 0)
            break;
        for (int k = 0; k < 3; ++k)
            mean[k] = next[k] / n;
        count = n;
    }
    setup.color = QColor(int(std::lround(mean[0])), int(std::lround(mean[1])), int(std::lround(mean[2])));
    setup.coverage = double(count) / std::max<size_t>(1, border.size());
    // Ultra Key compares chroma (Cb, Cr, doubled); the tolerance covers
    // how far the backdrop's own pixels stray from its mean, with room.
    auto chroma = [](double r, double g, double b) {
        return std::array<double, 2>{(-0.1146 * r - 0.3854 * g + 0.5 * b) / 255, (0.5 * r - 0.4542 * g - 0.0458 * b) / 255};
    };
    const auto key = chroma(mean[0], mean[1], mean[2]);
    std::vector<double> distances;
    for (const QRgb c : border)
        if (std::hypot(qRed(c) - mean[0], qGreen(c) - mean[1], qBlue(c) - mean[2]) < 64) {
            const auto k = chroma(qRed(c), qGreen(c), qBlue(c));
            distances.push_back(std::hypot(k[0] - key[0], k[1] - key[1]) * 2);
        }
    double spread = 0.05;
    if (!distances.empty()) {
        std::sort(distances.begin(), distances.end());
        spread = distances[std::min(distances.size() - 1, size_t(distances.size() * 0.95))];
    }
    setup.tolerance = std::clamp(std::round((spread + 0.04) * 1000) / 10, 5.0, 60.0);
    setup.softness = std::clamp(std::round((spread * 0.5 + 0.06) * 1000) / 10, 4.0, 30.0);
    // A saturated backdrop (a green or blue screen) spills; a grey wall doesn't.
    const double saturation = (std::max({mean[0], mean[1], mean[2]}) - std::min({mean[0], mean[1], mean[2]})) / 255;
    setup.spill = std::clamp(std::round(saturation * 120), 0.0, 80.0);
    return setup;
}

}
