#include "objectmask.h"

#include <algorithm>
#include <cmath>

namespace objectmask {

Selection select(const QImage &picture, QPoint seed)
{
    Selection out;
    if (picture.isNull())
        return out;
    const double factor = std::min(1.0, 360.0 / std::max(picture.width(), picture.height()));
    const QImage image = picture.scaled(QSize(std::max(1, int(picture.width() * factor)), std::max(1, int(picture.height() * factor))),
                                        Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                             .convertToFormat(QImage::Format_RGB32);
    const int w = image.width(), h = image.height();
    out.width = w;
    out.height = h;
    out.inside.assign(size_t(w) * h, 0);
    const int sx = std::clamp(int(seed.x() * factor), 0, w - 1), sy = std::clamp(int(seed.y() * factor), 0, h - 1);
    // A little blur so noise and texture don't stop the growth.
    std::vector<float> rgb(size_t(w) * h * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float sum[3] = {0, 0, 0};
            int n = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int xx = std::clamp(x + dx, 0, w - 1), yy = std::clamp(y + dy, 0, h - 1);
                    const QRgb c = reinterpret_cast<const QRgb *>(image.constScanLine(yy))[xx];
                    sum[0] += qRed(c);
                    sum[1] += qGreen(c);
                    sum[2] += qBlue(c);
                    ++n;
                }
            for (int k = 0; k < 3; ++k)
                rgb[(size_t(y) * w + x) * 3 + k] = sum[k] / n;
        }
    auto distance = [&](size_t a, const float *b) {
        const float *p = &rgb[a * 3];
        return std::sqrt((p[0] - b[0]) * (p[0] - b[0]) + (p[1] - b[1]) * (p[1] - b[1]) + (p[2] - b[2]) * (p[2] - b[2]));
    };
    // Grow from the seed: a neighbor joins when it's near the region's
    // running color and not across a sharp step from the pixel it's
    // reached from.
    const size_t start = size_t(sy) * w + sx;
    double mean[3] = {rgb[start * 3], rgb[start * 3 + 1], rgb[start * 3 + 2]};
    std::vector<int> stack{int(start)};
    out.inside[start] = 1;
    int area = 1;
    const float near = 42, step = 22;
    while (!stack.empty()) {
        const int p = stack.back();
        stack.pop_back();
        const int x = p % w, y = p / w;
        const float m[3] = {float(mean[0]), float(mean[1]), float(mean[2])};
        for (const int q : {x > 0 ? p - 1 : -1, x < w - 1 ? p + 1 : -1, y > 0 ? p - w : -1, y < h - 1 ? p + w : -1}) {
            if (q < 0 || out.inside[q])
                continue;
            if (distance(size_t(q), m) > near || distance(size_t(q), &rgb[size_t(p) * 3]) > step)
                continue;
            out.inside[q] = 1;
            ++area;
            for (int k = 0; k < 3; ++k)
                mean[k] += (rgb[size_t(q) * 3 + k] - mean[k]) / area;
            stack.push_back(q);
        }
    }
    // Fill holes: whatever outside can't reach the picture's edge is inside.
    std::vector<uint8_t> reached(out.inside.size(), 0);
    stack.clear();
    for (int x = 0; x < w; ++x)
        for (const int y : {0, h - 1})
            if (!out.inside[size_t(y) * w + x] && !reached[size_t(y) * w + x]) {
                reached[size_t(y) * w + x] = 1;
                stack.push_back(y * w + x);
            }
    for (int y = 0; y < h; ++y)
        for (const int x : {0, w - 1})
            if (!out.inside[size_t(y) * w + x] && !reached[size_t(y) * w + x]) {
                reached[size_t(y) * w + x] = 1;
                stack.push_back(y * w + x);
            }
    while (!stack.empty()) {
        const int p = stack.back();
        stack.pop_back();
        const int x = p % w, y = p / w;
        for (const int q : {x > 0 ? p - 1 : -1, x < w - 1 ? p + 1 : -1, y > 0 ? p - w : -1, y < h - 1 ? p + w : -1})
            if (q >= 0 && !out.inside[q] && !reached[q]) {
                reached[q] = 1;
                stack.push_back(q);
            }
    }
    out.area = 0;
    for (size_t i = 0; i < out.inside.size(); ++i) {
        if (!reached[i])
            out.inside[i] = 1;
        out.area += out.inside[i];
    }
    return out;
}

} // namespace objectmask
