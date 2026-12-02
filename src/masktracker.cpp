#include "masktracker.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace masktrack {

namespace {

struct Gray {
    int width = 0, height = 0;
    std::vector<float> pixels;
    float at(double x, double y) const
    {
        // Bilinear, edges held.
        x = std::clamp(x, 0.0, width - 1.001);
        y = std::clamp(y, 0.0, height - 1.001);
        const int ix = int(x), iy = int(y);
        const float fx = float(x - ix), fy = float(y - iy);
        const float *row = pixels.data() + size_t(iy) * width + ix;
        const float top = row[0] + (row[1] - row[0]) * fx;
        const float bottom = row[width] + (row[width + 1] - row[width]) * fx;
        return top + (bottom - top) * fy;
    }
};

Gray gray(const QImage &source)
{
    const QImage image = source.convertToFormat(QImage::Format_RGB32);
    Gray g;
    g.width = std::max(2, image.width());
    g.height = std::max(2, image.height());
    g.pixels.assign(size_t(g.width) * g.height, 0);
    for (int y = 0; y < image.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            g.pixels[size_t(y) * g.width + x] = 0.299f * qRed(line[x]) + 0.587f * qGreen(line[x]) + 0.114f * qBlue(line[x]);
    }
    return g;
}

// The area under the mask as a grid of samples around its center, in
// pixels of the picture: offsets (unrotated, unscaled) and their values.
struct Patch {
    std::vector<float> dx, dy, values;
};

Patch sample(const Gray &g, const Mask &m)
{
    Patch p;
    const double w = m.width * g.width, h = m.height * g.height;
    const double cx = m.x * g.width, cy = m.y * g.height;
    const double turn = m.rotation * M_PI / 180, c = std::cos(turn), s = std::sin(turn);
    // About 24 x 24 samples, whatever the mask's size.
    const int steps = 24;
    for (int j = 0; j < steps; ++j)
        for (int i = 0; i < steps; ++i) {
            const double u = ((i + 0.5) / steps - 0.5) * w, v = ((j + 0.5) / steps - 0.5) * h;
            p.dx.push_back(float(u));
            p.dy.push_back(float(v));
            p.values.push_back(g.at(cx + c * u - s * v, cy + s * u + c * v));
        }
    // Mean-removed, so brightness changes don't matter.
    double mean = 0;
    for (const float v : p.values)
        mean += v;
    mean /= std::max<size_t>(1, p.values.size());
    for (float &v : p.values)
        v -= float(mean);
    return p;
}

// How far `patch` is from the picture with the mask moved to (cx, cy),
// scaled and turned: the mean-removed squared difference.
double cost(const Gray &g, const Patch &patch, double cx, double cy, double scale, double turn)
{
    const double c = std::cos(turn) * scale, s = std::sin(turn) * scale;
    const size_t n = patch.values.size();
    std::vector<float> values(n);
    double mean = 0;
    for (size_t k = 0; k < n; ++k) {
        values[k] = g.at(cx + c * patch.dx[k] - s * patch.dy[k], cy + s * patch.dx[k] + c * patch.dy[k]);
        mean += values[k];
    }
    mean /= std::max<size_t>(1, n);
    double sum = 0;
    for (size_t k = 0; k < n; ++k) {
        const double d = values[k] - mean - patch.values[k];
        sum += d * d;
    }
    return sum / std::max<size_t>(1, n);
}

} // namespace

QVector<Mask> track(const QImage &first, const Mask &start, const std::function<QImage(int)> &picture, int count, int method,
                    const std::function<bool(double)> &progress)
{
    QVector<Mask> out;
    Gray previous = gray(first);
    Mask mask = start;
    for (int index = 0; index < count; ++index) {
        const QImage image = picture(index);
        if (image.isNull())
            break;
        const Gray next = gray(image);
        // The patch on its own picture, in the base orientation and size
        // (rotation and size come from the mask).
        const Patch patch = sample(previous, mask);
        const double baseTurn = mask.rotation * M_PI / 180;
        double cx = mask.x * next.width, cy = mask.y * next.height;
        double scale = 1, turn = 0;
        // Coarse to fine: where it went within an eighth of the picture.
        const double reach = std::max(next.width, next.height) / 8.0;
        double best = cost(next, patch, cx, cy, 1, baseTurn);
        for (double step = std::max(1.0, reach / 4); step >= 0.25; step /= 2) {
            bool moved = true;
            for (int round = 0; moved && round < 24; ++round) {
                moved = false;
                const double tx = cx, ty = cy;
                for (const auto &d : {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}, std::pair{-1, -1},
                                      std::pair{1, 1}, std::pair{-1, 1}, std::pair{1, -1}}) {
                    const double x = tx + d.first * step, y = ty + d.second * step;
                    if (std::abs(x - mask.x * next.width) > reach || std::abs(y - mask.y * next.height) > reach)
                        continue;
                    const double c = cost(next, patch, x, y, scale, baseTurn + turn);
                    if (c < best) {
                        best = c;
                        cx = x;
                        cy = y;
                        moved = true;
                    }
                }
            }
            // Then scale and turn, as the method allows.
            if (method >= LocationScale)
                for (const double ds : {0.97, 1.03, 0.99, 1.01}) {
                    const double c = cost(next, patch, cx, cy, scale * ds, baseTurn + turn);
                    if (c < best) {
                        best = c;
                        scale *= ds;
                    }
                }
            if (method >= LocationScaleRotation)
                for (const double dt : {-0.05, 0.05, -0.015, 0.015}) {
                    const double c = cost(next, patch, cx, cy, scale, baseTurn + turn + dt);
                    if (c < best) {
                        best = c;
                        turn += dt;
                    }
                }
        }
        mask.x = cx / next.width;
        mask.y = cy / next.height;
        mask.width *= scale;
        mask.height *= scale;
        mask.rotation += turn * 180 / M_PI;
        out.append(mask);
        previous = next;
        if (progress && !progress(double(index + 1) / count))
            break;
    }
    return out;
}

} // namespace masktrack
