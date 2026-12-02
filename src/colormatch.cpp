#include "colormatch.h"

#include "colorlut.h"
#include "facefind.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace colormatch {

namespace {

constexpr int kPercentiles = 3;
constexpr double kAt[kPercentiles] = {0.1, 0.5, 0.9};

// A skin likelihood from Cb and Cr (the classic Chai and Ngan box, softened
// at its edges).
double skin(int r, int g, int b)
{
    const double y = 0.299 * r + 0.587 * g + 0.114 * b;
    const double cb = 128 - 0.168736 * r - 0.331264 * g + 0.5 * b;
    const double cr = 128 + 0.5 * r - 0.418688 * g - 0.081312 * b;
    if (y < 40 || y > 240)
        return 0;
    auto inside = [](double v, double low, double high) {
        const double soft = 6;
        return std::clamp(std::min(v - low, high - v) / soft + 0.5, 0.0, 1.0);
    };
    return inside(cb, 77, 127) * inside(cr, 133, 173);
}

// Each channel's percentiles, weighted: with faces found, the skin inside
// their boxes counts most; with `faces` but none found, any skin does.
std::array<std::array<double, kPercentiles>, 3> percentiles(const QImage &source, bool faces, const QVector<QRectF> &boxes = {})
{
    const QImage image = source.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    auto inBox = [&](int x, int y) {
        const QPointF p((x + 0.5) / image.width(), (y + 0.5) / image.height());
        for (const QRectF &box : boxes)
            if (box.contains(p))
                return true;
        return false;
    };
    std::array<std::array<double, 256>, 3> histogram{};
    double total = 0;
    for (int y = 0; y < image.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const int r = qRed(line[x]), g = qGreen(line[x]), b = qBlue(line[x]);
            // Faces count ten times as much as the rest (twenty inside a
            // face's box).
            const double weight = !faces ? 1 : boxes.isEmpty() ? 1 + 9 * skin(r, g, b) : 1 + (inBox(x, y) ? 19 : 0) * skin(r, g, b);
            histogram[0][r] += weight;
            histogram[1][g] += weight;
            histogram[2][b] += weight;
            total += weight;
        }
    }
    std::array<std::array<double, kPercentiles>, 3> out{};
    for (int c = 0; c < 3; ++c) {
        double sum = 0;
        int p = 0;
        for (int v = 0; v < 256 && p < kPercentiles; ++v) {
            sum += histogram[c][v];
            while (p < kPercentiles && sum >= kAt[p] * total) {
                out[c][p] = v / 255.0;
                ++p;
            }
        }
        for (; p < kPercentiles; ++p)
            out[c][p] = 1;
    }
    return out;
}

// The wheels' curve on one channel (colorlut.cpp's grade).
double curve(double v, double lift, double gamma, double gain)
{
    v = v + lift * (1 - v);
    v = std::pow(std::max(v, 0.0), 1 / std::max(0.05, 1 + gamma));
    return v * (1 + gain);
}

// Lift, gamma and gain taking `from` to `to` at the three percentiles.
std::array<double, 3> fit(const std::array<double, kPercentiles> &from, const std::array<double, kPercentiles> &to)
{
    std::array<double, 3> p{0, 0, 0};
    const std::array<double, 3> low{-0.6, -0.8, -0.8}, high{0.6, 1.5, 1.5};
    auto error = [&](const std::array<double, 3> &q) {
        double e = 0;
        for (int i = 0; i < kPercentiles; ++i) {
            const double d = curve(from[i], q[0], q[1], q[2]) - to[i];
            e += d * d;
        }
        // A little pull toward no change keeps the answer gentle.
        return e + 1e-4 * (q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
    };
    double best = error(p);
    for (double step = 0.2; step > 1e-4; step *= 0.5)
        for (int round = 0; round < 40; ++round) {
            bool moved = false;
            for (int k = 0; k < 3; ++k)
                for (const double sign : {-1.0, 1.0}) {
                    std::array<double, 3> q = p;
                    q[k] = std::clamp(q[k] + sign * step, low[k], high[k]);
                    const double e = error(q);
                    if (e < best - 1e-12) {
                        best = e;
                        p = q;
                        moved = true;
                    }
                }
            if (!moved)
                break;
        }
    return p;
}

// A wheel's per-channel amounts back to its puck (x, y) and level.
void toWheel(const double amount[3], double colorScale, double lumScale, double *x, double *y, double *level)
{
    const double lum = (0.2126 * amount[0] + 0.7152 * amount[1] + 0.0722 * amount[2]) / lumScale;
    double chroma[3];
    for (int c = 0; c < 3; ++c)
        chroma[c] = (amount[c] - lum * lumScale) / colorScale;
    double bestResidual = 0, bestM = 0, bestA = 0;
    for (const double c : chroma)
        bestResidual += c * c;
    for (int degree = 0; degree < 360; ++degree) {
        const double a = degree * M_PI / 180;
        float unit[3];
        lumetri::wheelColor(std::cos(a), std::sin(a), unit);
        double dot = 0, norm = 0;
        for (int c = 0; c < 3; ++c) {
            dot += chroma[c] * unit[c];
            norm += double(unit[c]) * unit[c];
        }
        const double m = std::clamp(dot / std::max(norm, 1e-9), 0.0, 1.0);
        double residual = 0;
        for (int c = 0; c < 3; ++c)
            residual += std::pow(chroma[c] - m * unit[c], 2);
        if (residual < bestResidual) {
            bestResidual = residual;
            bestM = m;
            bestA = a;
        }
    }
    *x = std::round(bestM * std::cos(bestA) * 1000) / 1000;
    *y = std::round(bestM * std::sin(bestA) * 1000) / 1000;
    *level = std::clamp(std::round(lum * 1000) / 10, -100.0, 100.0);
}

} // namespace

double skinShare(const QImage &source)
{
    const QImage image = source.scaled(128, 128, Qt::KeepAspectRatio).convertToFormat(QImage::Format_RGB32);
    double sum = 0;
    for (int y = 0; y < image.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            sum += skin(qRed(line[x]), qGreen(line[x]), qBlue(line[x]));
    }
    return sum / std::max(1, image.width() * image.height());
}

QVariantMap wheelsToMatch(const QImage &current, const QImage &reference, bool faces)
{
    if (current.isNull() || reference.isNull())
        return {};
    // Without skin in both pictures there are no faces to key on.
    const bool keyed = faces && skinShare(current) > 0.01 && skinShare(reference) > 0.01;
    // Faces found in both: key on them; otherwise on skin anywhere.
    QVector<QRectF> currentFaces, referenceFaces;
    if (keyed) {
        currentFaces = facefind::faces(current);
        referenceFaces = facefind::faces(reference);
        if (currentFaces.isEmpty() || referenceFaces.isEmpty())
            currentFaces.clear(), referenceFaces.clear();
    }
    const auto from = percentiles(current, keyed, currentFaces), to = percentiles(reference, keyed, referenceFaces);
    double lift[3], gamma[3], gain[3];
    for (int c = 0; c < 3; ++c) {
        const std::array<double, 3> p = fit(from[c], to[c]);
        lift[c] = p[0];
        gamma[c] = p[1];
        gain[c] = p[2];
    }
    // The scales colorlut.cpp gives each wheel.
    double x, y, level;
    QVariantMap out;
    toWheel(lift, 0.25, 0.25, &x, &y, &level);
    out["liftX"] = x;
    out["liftY"] = y;
    out["liftL"] = level;
    toWheel(gamma, 0.5, 0.6, &x, &y, &level);
    out["gammaX"] = x;
    out["gammaY"] = y;
    out["gammaL"] = level;
    toWheel(gain, 0.5, 0.6, &x, &y, &level);
    out["gainX"] = x;
    out["gainY"] = y;
    out["gainL"] = level;
    out.insert("faces", keyed);
    out.insert("faceCount", int(currentFaces.size()));
    return out;
}

} // namespace colormatch
