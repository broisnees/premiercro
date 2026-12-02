#include "facefind.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace facefind {

namespace {

bool isSkin(int r, int g, int b)
{
    const double y = 0.299 * r + 0.587 * g + 0.114 * b;
    const double cb = 128 - 0.168736 * r - 0.331264 * g + 0.5 * b;
    const double cr = 128 + 0.5 * r - 0.418688 * g - 0.081312 * b;
    return y > 45 && y < 245 && cb >= 77 && cb <= 127 && cr >= 133 && cr <= 173;
}

} // namespace

QVector<QRectF> faces(const QImage &picture)
{
    if (picture.isNull())
        return {};
    const QImage image = picture.scaled(240, 240, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    const int w = image.width(), h = image.height();
    std::vector<uint8_t> skin(size_t(w) * h, 0);
    std::vector<float> luma(size_t(w) * h, 0);
    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const int r = qRed(line[x]), g = qGreen(line[x]), b = qBlue(line[x]);
            skin[size_t(y) * w + x] = isSkin(r, g, b);
            luma[size_t(y) * w + x] = float(0.299 * r + 0.587 * g + 0.114 * b);
        }
    }
    // Close small gaps (a 3 x 3 dilation then erosion), so a face isn't cut
    // into pieces by shadows, but eyes stay open.
    auto morph = [&](const std::vector<uint8_t> &in, bool grow) {
        std::vector<uint8_t> out(in.size());
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                bool any = false, all = true;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = std::clamp(x + dx, 0, w - 1), yy = std::clamp(y + dy, 0, h - 1);
                        const bool v = in[size_t(yy) * w + xx];
                        any = any || v;
                        all = all && v;
                    }
                out[size_t(y) * w + x] = grow ? any : all;
            }
        return out;
    };
    const std::vector<uint8_t> mask = morph(morph(skin, true), false);

    // Connected regions (4-neighbour flood fill).
    std::vector<int> label(size_t(w) * h, 0);
    QVector<QRectF> found;
    int next = 0;
    std::vector<int> stack;
    for (int start = 0; start < w * h; ++start) {
        if (!mask[start] || label[start])
            continue;
        ++next;
        int area = 0, x0 = w, y0 = h, x1 = -1, y1 = -1;
        double skinLuma = 0;
        stack.assign(1, start);
        label[start] = next;
        while (!stack.empty()) {
            const int p = stack.back();
            stack.pop_back();
            const int x = p % w, y = p / w;
            ++area;
            skinLuma += luma[p];
            x0 = std::min(x0, x);
            x1 = std::max(x1, x);
            y0 = std::min(y0, y);
            y1 = std::max(y1, y);
            for (const int q : {x > 0 ? p - 1 : -1, x < w - 1 ? p + 1 : -1, y > 0 ? p - w : -1, y < h - 1 ? p + w : -1})
                if (q >= 0 && mask[q] && !label[q]) {
                    label[q] = next;
                    stack.push_back(q);
                }
        }
        const int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
        // A fair size, head-shaped (a little taller than wide, a neck
        // allowed), filling its box about as an ellipse does.
        if (area < 0.004 * w * h || bw < 10 || bh < 10)
            continue;
        const double aspect = double(bh) / bw, fill = double(area) / (double(bw) * bh);
        if (aspect < 0.75 || aspect > 2.3 || fill < 0.4 || fill > 0.97)
            continue;
        skinLuma /= area;
        // Features: pixels inside the region's span on each row, not skin
        // and clearly darker, in the eye band, on both sides of the middle.
        const int bandTop = y0 + int(bh * 0.15), bandBottom = y0 + int(std::min(bw * 1.1, double(bh)) * 0.6);
        int left = 0, right = 0;
        const int mid = (x0 + x1) / 2;
        for (int y = bandTop; y <= bandBottom && y < h; ++y) {
            int first = -1, last = -1;
            for (int x = x0; x <= x1; ++x)
                if (label[size_t(y) * w + x] == next) {
                    if (first < 0)
                        first = x;
                    last = x;
                }
            for (int x = first + 1; x < last; ++x) {
                const size_t p = size_t(y) * w + x;
                if (!skin[p] && luma[p] < skinLuma * 0.75)
                    (x < mid ? left : right)++;
            }
        }
        const double band = std::max(1, (bandBottom - bandTop + 1) * bw);
        if (left < 2 || right < 2 || (left + right) / band < 0.004)
            continue;
        found.append(QRectF(double(x0) / w, double(y0) / h, double(bw) / w, double(std::min(bh, int(bw * 1.4))) / h));
    }
    return found;
}

} // namespace facefind
