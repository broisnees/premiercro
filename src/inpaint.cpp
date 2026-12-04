#include "inpaint.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <vector>

namespace inpaint {

namespace {

constexpr int R = 3; // patches are 7 x 7

struct Level {
    int w = 0, h = 0;
    std::vector<float> rgb;    // w * h * 3
    std::vector<uint8_t> hole; // w * h
};

Level half(const Level &in)
{
    Level out;
    out.w = std::max(1, (in.w + 1) / 2);
    out.h = std::max(1, (in.h + 1) / 2);
    out.rgb.assign(size_t(out.w) * out.h * 3, 0);
    out.hole.assign(size_t(out.w) * out.h, 0);
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x) {
            float sum[3] = {0, 0, 0};
            int known = 0;
            bool hole = false;
            for (int dy = 0; dy < 2; ++dy)
                for (int dx = 0; dx < 2; ++dx) {
                    const int sx = std::min(in.w - 1, 2 * x + dx), sy = std::min(in.h - 1, 2 * y + dy);
                    const size_t i = size_t(sy) * in.w + sx;
                    if (in.hole[i]) {
                        hole = true;
                        continue;
                    }
                    for (int k = 0; k < 3; ++k)
                        sum[k] += in.rgb[i * 3 + k];
                    ++known;
                }
            const size_t o = size_t(y) * out.w + x;
            out.hole[o] = hole ? 1 : 0;
            for (int k = 0; k < 3; ++k)
                out.rgb[o * 3 + k] = known ? sum[k] / known : 0;
        }
    return out;
}

// The coarsest fill: peel the hole from its edge inward, each pixel the
// mean of its known neighbors.
void peel(Level &level)
{
    std::vector<uint8_t> unknown = level.hole;
    for (bool any = true; any;) {
        any = false;
        std::vector<uint8_t> next = unknown;
        for (int y = 0; y < level.h; ++y)
            for (int x = 0; x < level.w; ++x) {
                const size_t i = size_t(y) * level.w + x;
                if (!unknown[i])
                    continue;
                float sum[3] = {0, 0, 0};
                int n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= level.w || yy >= level.h)
                            continue;
                        const size_t j = size_t(yy) * level.w + xx;
                        if (unknown[j])
                            continue;
                        for (int k = 0; k < 3; ++k)
                            sum[k] += level.rgb[j * 3 + k];
                        ++n;
                    }
                if (n == 0)
                    continue;
                for (int k = 0; k < 3; ++k)
                    level.rgb[i * 3 + k] = sum[k] / n;
                next[i] = 0;
                any = true;
            }
        unknown.swap(next);
    }
}

struct Filler {
    Level &level;
    std::vector<uint8_t> source; // 1 where a whole patch (no hole) is centered
    std::vector<int> targets;    // pixels whose patch touches the hole
    std::vector<int> nnf;        // per pixel, the source center it maps to (or -1)
    std::vector<float> cost;
    std::mt19937 random{20260611};

    explicit Filler(Level &l) : level(l)
    {
        const int w = level.w, h = level.h;
        // Whole patches: no hole pixel within R, fully inside.
        std::vector<int> integral(size_t(w + 1) * (h + 1), 0);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                integral[size_t(y + 1) * (w + 1) + x + 1] = integral[size_t(y) * (w + 1) + x + 1] + integral[size_t(y + 1) * (w + 1) + x]
                                                            - integral[size_t(y) * (w + 1) + x] + level.hole[size_t(y) * w + x];
        auto holes = [&](int x0, int y0, int x1, int y1) {
            return integral[size_t(y1) * (w + 1) + x1] - integral[size_t(y0) * (w + 1) + x1] - integral[size_t(y1) * (w + 1) + x0]
                   + integral[size_t(y0) * (w + 1) + x0];
        };
        source.assign(size_t(w) * h, 0);
        for (int y = R; y < h - R; ++y)
            for (int x = R; x < w - R; ++x)
                source[size_t(y) * w + x] = holes(x - R, y - R, x + R + 1, y + R + 1) == 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (holes(std::max(0, x - R), std::max(0, y - R), std::min(w, x + R + 1), std::min(h, y + R + 1)) > 0)
                    targets.push_back(y * w + x);
        nnf.assign(size_t(w) * h, -1);
        cost.assign(size_t(w) * h, std::numeric_limits<float>::max());
    }
    bool anySource() const { return std::any_of(source.begin(), source.end(), [](uint8_t s) { return s; }); }

    // Squared color difference of the patches at p (target) and q (a whole
    // source patch), over the part of p's patch inside the picture; stops
    // once past `limit`.
    float distance(int p, int q, float limit) const
    {
        const int w = level.w, h = level.h;
        const int px = p % w, py = p / w, qx = q % w, qy = q / w;
        float sum = 0;
        int count = 0;
        for (int dy = -R; dy <= R; ++dy) {
            const int ty = py + dy;
            if (ty < 0 || ty >= h)
                continue;
            for (int dx = -R; dx <= R; ++dx) {
                const int tx = px + dx;
                if (tx < 0 || tx >= w)
                    continue;
                const float *a = &level.rgb[(size_t(ty) * w + tx) * 3];
                const float *b = &level.rgb[(size_t(qy + dy) * w + qx + dx) * 3];
                sum += (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
                ++count;
            }
            if (sum > limit * count / float((2 * R + 1) * (2 * R + 1)) * 4 && sum > limit)
                return std::numeric_limits<float>::max();
        }
        // Normalized to a whole patch, so border patches compare fairly.
        return count ? sum * float((2 * R + 1) * (2 * R + 1)) / count : std::numeric_limits<float>::max();
    }

    int randomSource()
    {
        std::uniform_int_distribution<int> pick(0, level.w * level.h - 1);
        for (int tries = 0; tries < 200; ++tries)
            if (const int q = pick(random); source[size_t(q)])
                return q;
        for (size_t q = 0; q < source.size(); ++q)
            if (source[q])
                return int(q);
        return -1;
    }

    void consider(int p, int q)
    {
        if (q < 0 || !source[size_t(q)] || q == nnf[size_t(p)])
            return;
        const float d = distance(p, q, cost[size_t(p)]);
        if (d < cost[size_t(p)]) {
            cost[size_t(p)] = d;
            nnf[size_t(p)] = q;
        }
    }

    void seed(const std::vector<int> *coarser, int coarserWidth, int coarserHeight)
    {
        const int w = level.w;
        for (const int p : targets) {
            int q = -1;
            if (coarser) {
                const int cx = std::min(coarserWidth - 1, (p % w) / 2), cy = std::min(coarserHeight - 1, (p / w) / 2);
                const int c = (*coarser)[size_t(cy) * coarserWidth + cx];
                if (c >= 0) {
                    const int sx = std::clamp((c % coarserWidth) * 2 + (p % w) % 2, 0, w - 1);
                    const int sy = std::clamp((c / coarserWidth) * 2 + (p / w) % 2, 0, level.h - 1);
                    if (source[size_t(sy) * w + sx])
                        q = sy * w + sx;
                }
            }
            if (q < 0)
                q = randomSource();
            nnf[size_t(p)] = q;
            cost[size_t(p)] = q >= 0 ? distance(p, q, std::numeric_limits<float>::max()) : std::numeric_limits<float>::max();
        }
    }

    void search(int rounds)
    {
        const int w = level.w, h = level.h;
        std::vector<uint8_t> isTarget(size_t(w) * h, 0);
        for (const int p : targets)
            isTarget[size_t(p)] = 1;
        for (int round = 0; round < rounds; ++round) {
            const bool forward = round % 2 == 0;
            const int step = forward ? 1 : -1;
            for (size_t k = 0; k < targets.size(); ++k) {
                const int p = targets[forward ? k : targets.size() - 1 - k];
                // Propagation: a neighbor's match, moved along by one.
                const int px = p % w, py = p / w;
                const int nx = px - step, ny = py - step;
                if (nx >= 0 && nx < w && isTarget[size_t(py) * w + nx] && nnf[size_t(py) * w + nx] >= 0) {
                    const int q = nnf[size_t(py) * w + nx] + step;
                    if (q >= 0 && q < w * h && (q % w) - (nnf[size_t(py) * w + nx] % w) == step)
                        consider(p, q);
                }
                if (ny >= 0 && ny < h && isTarget[size_t(ny) * w + px] && nnf[size_t(ny) * w + px] >= 0) {
                    const int q = nnf[size_t(ny) * w + px] + step * w;
                    if (q >= 0 && q < w * h)
                        consider(p, q);
                }
                // Random search in shrinking windows round the best so far.
                const int best = nnf[size_t(p)];
                if (best < 0)
                    continue;
                const int bx = best % w, by = best / w;
                for (int radius = std::max(w, h); radius >= 1; radius /= 2) {
                    std::uniform_int_distribution<int> off(-radius, radius);
                    const int sx = std::clamp(bx + off(random), 0, w - 1), sy = std::clamp(by + off(random), 0, h - 1);
                    consider(p, sy * w + sx);
                }
            }
        }
    }

    // Each hole pixel: the vote of the patches over it, the better matches
    // counting more.
    void vote()
    {
        const int w = level.w, h = level.h;
        std::vector<float> acc(size_t(w) * h * 3, 0), weight(size_t(w) * h, 0);
        std::vector<float> costs;
        for (const int p : targets)
            if (nnf[size_t(p)] >= 0)
                costs.push_back(cost[size_t(p)]);
        if (costs.empty())
            return;
        std::nth_element(costs.begin(), costs.begin() + costs.size() * 3 / 4, costs.end());
        const float sigma = std::max(1.0f, costs[costs.size() * 3 / 4]);
        for (const int p : targets) {
            const int q = nnf[size_t(p)];
            if (q < 0)
                continue;
            const float wgt = std::exp(-cost[size_t(p)] / (2 * sigma)) + 1e-6f;
            const int px = p % w, py = p / w, qx = q % w, qy = q / w;
            for (int dy = -R; dy <= R; ++dy)
                for (int dx = -R; dx <= R; ++dx) {
                    const int tx = px + dx, ty = py + dy;
                    if (tx < 0 || ty < 0 || tx >= w || ty >= h)
                        continue;
                    const size_t t = size_t(ty) * w + tx;
                    if (!level.hole[t])
                        continue;
                    const float *s = &level.rgb[(size_t(qy + dy) * w + qx + dx) * 3];
                    acc[t * 3] += s[0] * wgt;
                    acc[t * 3 + 1] += s[1] * wgt;
                    acc[t * 3 + 2] += s[2] * wgt;
                    weight[t] += wgt;
                }
        }
        for (size_t t = 0; t < weight.size(); ++t)
            if (level.hole[t] && weight[t] > 0)
                for (int k = 0; k < 3; ++k)
                    level.rgb[t * 3 + k] = acc[t * 3 + k] / weight[t];
    }
};

} // namespace

QImage fill(const QImage &pictureIn, const QImage &maskIn, const std::function<bool(double)> &progress)
{
    if (pictureIn.isNull() || maskIn.isNull())
        return pictureIn;
    const QImage mask = (maskIn.size() == pictureIn.size() ? maskIn : maskIn.scaled(pictureIn.size())).convertToFormat(QImage::Format_Grayscale8);
    int x0 = mask.width(), y0 = mask.height(), x1 = -1, y1 = -1;
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *line = mask.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x)
            if (line[x] >= 128) {
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
            }
    }
    if (x1 < 0)
        return pictureIn;
    // Search the neighborhood: the hole's box grown by its own size (at
    // least 32 pixels) each way.
    const int margin = std::max({32, x1 - x0 + 1, y1 - y0 + 1});
    const QRect area = QRect(QPoint(x0 - margin, y0 - margin), QPoint(x1 + margin, y1 + margin)).intersected(pictureIn.rect());
    QImage picture = pictureIn.convertToFormat(QImage::Format_ARGB32);
    Level finest;
    finest.w = area.width();
    finest.h = area.height();
    finest.rgb.resize(size_t(finest.w) * finest.h * 3);
    finest.hole.resize(size_t(finest.w) * finest.h);
    for (int y = 0; y < finest.h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(picture.constScanLine(area.y() + y)) + area.x();
        const uchar *m = mask.constScanLine(area.y() + y) + area.x();
        for (int x = 0; x < finest.w; ++x) {
            const size_t i = size_t(y) * finest.w + x;
            finest.rgb[i * 3] = float(qRed(line[x]));
            finest.rgb[i * 3 + 1] = float(qGreen(line[x]));
            finest.rgb[i * 3 + 2] = float(qBlue(line[x]));
            finest.hole[i] = m[x] >= 128;
        }
    }

    // The pyramid, down until the hole is a few patches across.
    std::vector<Level> levels{finest};
    for (;;) {
        const Level &top = levels.back();
        int hx0 = top.w, hy0 = top.h, hx1 = -1, hy1 = -1;
        for (int y = 0; y < top.h; ++y)
            for (int x = 0; x < top.w; ++x)
                if (top.hole[size_t(y) * top.w + x]) {
                    hx0 = std::min(hx0, x);
                    hy0 = std::min(hy0, y);
                    hx1 = std::max(hx1, x);
                    hy1 = std::max(hy1, y);
                }
        if (std::max(hx1 - hx0, hy1 - hy0) <= 4 * R || std::min(top.w, top.h) < 8 * R)
            break;
        levels.push_back(half(top));
    }
    peel(levels.back());

    std::vector<int> coarser;
    int coarserW = 0, coarserH = 0;
    const int count = int(levels.size());
    for (int li = count - 1; li >= 0; --li) {
        Level &level = levels[size_t(li)];
        if (li < count - 1) {
            // Start from the coarser fill, upsampled into the hole.
            const Level &up = levels[size_t(li + 1)];
            for (int y = 0; y < level.h; ++y)
                for (int x = 0; x < level.w; ++x) {
                    const size_t i = size_t(y) * level.w + x;
                    if (!level.hole[i])
                        continue;
                    const size_t j = size_t(std::min(up.h - 1, y / 2)) * up.w + std::min(up.w - 1, x / 2);
                    for (int k = 0; k < 3; ++k)
                        level.rgb[i * 3 + k] = up.rgb[j * 3 + k];
                }
        }
        Filler filler(level);
        if (!filler.anySource())
            break;
        filler.seed(coarser.empty() ? nullptr : &coarser, coarserW, coarserH);
        const int rounds = li == count - 1 ? 6 : li == 0 ? 2 : 4;
        for (int iteration = 0; iteration < rounds; ++iteration) {
            filler.search(2);
            filler.vote();
            // The costs are stale after the vote changed the hole's colors.
            for (const int p : filler.targets)
                if (filler.nnf[size_t(p)] >= 0)
                    filler.cost[size_t(p)] = filler.distance(p, filler.nnf[size_t(p)], std::numeric_limits<float>::max());
            if (progress && !progress((double(count - 1 - li) + double(iteration + 1) / rounds) / count))
                return pictureIn;
        }
        coarser = filler.nnf;
        coarserW = level.w;
        coarserH = level.h;
    }

    const Level &done = levels.front();
    for (int y = 0; y < done.h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(picture.scanLine(area.y() + y)) + area.x();
        for (int x = 0; x < done.w; ++x) {
            const size_t i = size_t(y) * done.w + x;
            if (!done.hole[i])
                continue;
            line[x] = qRgba(std::clamp(int(std::lround(done.rgb[i * 3])), 0, 255), std::clamp(int(std::lround(done.rgb[i * 3 + 1])), 0, 255),
                            std::clamp(int(std::lround(done.rgb[i * 3 + 2])), 0, 255), qAlpha(line[x]));
        }
    }
    return picture.convertToFormat(pictureIn.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32);
}

}
