#include "facefind.h"

#include <QFile>
#include <QXmlStreamReader>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <mutex>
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

// Skin-toned, head-shaped regions with darker features: the stand-in when
// the cascade can't be read.
static QVector<QRectF> skinFaces(const QImage &picture)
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

// ---- Viola-Jones: OpenCV's frontal face Haar cascade -------------------------------

namespace {

struct HaarRect { int x, y, w, h; float weight; };
struct Feature { HaarRect rects[3]; int count = 0; };
struct Stump { int feature; float threshold, left, right; };
struct Stage { float threshold = 0; std::vector<Stump> stumps; };
struct Cascade {
    int width = 0, height = 0;
    std::vector<Stage> stages;
    std::vector<Feature> features;
    bool ok() const { return width > 0 && height > 0 && !stages.empty() && !features.empty(); }
};

// The cascade's XML (OpenCV's "new" format, as shipped in :/models).
Cascade readCascade(const QString &path)
{
    Cascade c;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return c;
    QXmlStreamReader xml(&file);
    QStringList trail; // open element names from the root
    bool inStages = false, inFeatures = false;
    Stump stump{};
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement()) {
            if (!trail.isEmpty())
                trail.removeLast();
            if (xml.name() == QLatin1String("stages"))
                inStages = false;
            else if (xml.name() == QLatin1String("features"))
                inFeatures = false;
            continue;
        }
        if (!xml.isStartElement())
            continue;
        const QString name = xml.name().toString();
        const QString parent = trail.isEmpty() ? QString() : trail.last();
        // Leaf values are read whole (readElementText ends the element).
        auto text = [&] { return xml.readElementText().simplified(); };
        if (name == "stages" && parent == "cascade") {
            inStages = true;
        } else if (name == "features" && parent == "cascade") {
            inFeatures = true;
        } else if (name == "_" && parent == "stages" && inStages) {
            c.stages.push_back({});
        } else if (name == "_" && parent == "features" && inFeatures) {
            c.features.push_back({});
        } else if (name == "width" && parent == "cascade") {
            c.width = text().toInt();
            continue;
        } else if (name == "height" && parent == "cascade") {
            c.height = text().toInt();
            continue;
        } else if (name == "stageThreshold" && inStages && !c.stages.empty()) {
            c.stages.back().threshold = text().toFloat();
            continue;
        } else if (name == "internalNodes" && inStages) {
            const QStringList v = text().split(' ');
            if (v.size() >= 4) {
                stump.feature = v[2].toInt();
                stump.threshold = v[3].toFloat();
            }
            continue;
        } else if (name == "leafValues" && inStages && !c.stages.empty()) {
            const QStringList v = text().split(' ');
            if (v.size() >= 2) {
                stump.left = v[0].toFloat();
                stump.right = v[1].toFloat();
                c.stages.back().stumps.push_back(stump);
            }
            continue;
        } else if (name == "_" && parent == "rects" && inFeatures && !c.features.empty()) {
            const QStringList v = text().split(' ');
            Feature &f = c.features.back();
            if (v.size() >= 5 && f.count < 3)
                f.rects[f.count++] = {v[0].toInt(), v[1].toInt(), v[2].toInt(), v[3].toInt(), v[4].toFloat()};
            continue;
        }
        trail << name;
    }
    if (xml.hasError())
        return {};
    for (const Stage &s : c.stages)
        for (const Stump &t : s.stumps)
            if (t.feature < 0 || t.feature >= int(c.features.size()))
                return {};
    return c;
}

const Cascade &cascade()
{
    static Cascade c;
    static std::once_flag once;
    std::call_once(once, [] { c = readCascade(QStringLiteral(":/models/haarcascade_frontalface_default.xml")); });
    return c;
}

// OpenCV's groupRectangles: windows that overlap closely make one face, kept
// when more than `neighbors` windows agree; a face inside a stronger one goes.
QVector<QRect> group(const QVector<QRect> &all, int neighbors, double eps = 0.2)
{
    const int n = all.size();
    std::vector<int> parent(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
        parent[size_t(i)] = i;
    auto root = [&](int i) {
        while (parent[size_t(i)] != i)
            i = parent[size_t(i)] = parent[size_t(parent[size_t(i)])];
        return i;
    };
    auto similar = [eps](const QRect &a, const QRect &b) {
        const double delta = eps * (std::min(a.width(), b.width()) + std::min(a.height(), b.height())) * 0.5;
        return std::abs(a.x() - b.x()) <= delta && std::abs(a.y() - b.y()) <= delta
               && std::abs(a.x() + a.width() - b.x() - b.width()) <= delta
               && std::abs(a.y() + a.height() - b.y() - b.height()) <= delta;
    };
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j)
            if (similar(all[i], all[j]))
                parent[size_t(root(i))] = root(j);
    std::map<int, std::pair<std::array<double, 4>, int>> clusters;
    for (int i = 0; i < n; ++i) {
        auto &[sum, count] = clusters[root(i)];
        sum[0] += all[i].x();
        sum[1] += all[i].y();
        sum[2] += all[i].width();
        sum[3] += all[i].height();
        ++count;
    }
    std::vector<std::pair<QRect, int>> kept;
    for (const auto &[id, cluster] : clusters) {
        const auto &[sum, count] = cluster;
        if (count <= neighbors)
            continue;
        kept.push_back({QRect(qRound(sum[0] / count), qRound(sum[1] / count), qRound(sum[2] / count), qRound(sum[3] / count)), count});
    }
    QVector<QRect> out;
    for (size_t i = 0; i < kept.size(); ++i) {
        const QRect &r = kept[i].first;
        bool inside = false;
        for (size_t j = 0; j < kept.size() && !inside; ++j) {
            if (i == j)
                continue;
            const QRect &o = kept[j].first;
            const int dx = qRound(o.width() * eps), dy = qRound(o.height() * eps);
            inside = (kept[j].second > std::max(3, kept[i].second) || kept[i].second < 3) && r.x() >= o.x() - dx
                     && r.y() >= o.y() - dy && r.right() <= o.right() + dx && r.bottom() <= o.bottom() + dy
                     && o.width() > r.width();
        }
        if (!inside)
            out.append(r);
    }
    return out;
}

// Faces in an 8-bit gray picture, in its pixels: the cascade's window slid
// over the picture shrunk step by step (1.1x), as OpenCV's detectMultiScale.
QVector<QRect> detect(const Cascade &c, const std::vector<uint8_t> &gray, int w, int h)
{
    QVector<QRect> found;
    const int W = c.width, H = c.height;
    std::vector<uint8_t> level;
    std::vector<double> sum, square;
    for (double factor = 1;; factor *= 1.1) {
        const int lw = int(w / factor), lh = int(h / factor);
        if (lw < W || lh < H)
            break;
        // Shrink (a box average of the source), then the integral images.
        level.assign(size_t(lw) * lh, 0);
        for (int y = 0; y < lh; ++y) {
            const int y0 = int(y * factor), y1 = std::max(y0 + 1, std::min(h, int((y + 1) * factor)));
            for (int x = 0; x < lw; ++x) {
                const int x0 = int(x * factor), x1 = std::max(x0 + 1, std::min(w, int((x + 1) * factor)));
                int total = 0;
                for (int yy = y0; yy < y1; ++yy)
                    for (int xx = x0; xx < x1; ++xx)
                        total += gray[size_t(yy) * w + xx];
                level[size_t(y) * lw + x] = uint8_t(total / ((y1 - y0) * (x1 - x0)));
            }
        }
        const int iw = lw + 1;
        sum.assign(size_t(iw) * (lh + 1), 0);
        square.assign(size_t(iw) * (lh + 1), 0);
        for (int y = 0; y < lh; ++y) {
            double row = 0, rowSquare = 0;
            for (int x = 0; x < lw; ++x) {
                const double v = level[size_t(y) * lw + x];
                row += v;
                rowSquare += v * v;
                sum[size_t(y + 1) * iw + x + 1] = sum[size_t(y) * iw + x + 1] + row;
                square[size_t(y + 1) * iw + x + 1] = square[size_t(y) * iw + x + 1] + rowSquare;
            }
        }
        auto box = [&](const std::vector<double> &t, int x, int y, int bw, int bh) {
            return t[size_t(y + bh) * iw + x + bw] - t[size_t(y) * iw + x + bw] - t[size_t(y + bh) * iw + x] + t[size_t(y) * iw + x];
        };
        const int step = factor > 2 ? 1 : 2;
        const double normArea = double(W - 2) * (H - 2);
        for (int y = 0; y + H <= lh; y += step)
            for (int x = 0; x + W <= lw; x += step) {
                // Each window's contrast normalizes its features.
                const double s = box(sum, x + 1, y + 1, W - 2, H - 2), sq = box(square, x + 1, y + 1, W - 2, H - 2);
                double norm = normArea * sq - s * s;
                norm = norm > 0 ? std::sqrt(norm) : 1;
                bool face = true;
                for (const Stage &stage : c.stages) {
                    double total = 0;
                    for (const Stump &t : stage.stumps) {
                        const Feature &f = c.features[size_t(t.feature)];
                        double v = 0;
                        for (int i = 0; i < f.count; ++i)
                            v += f.rects[i].weight * box(sum, x + f.rects[i].x, y + f.rects[i].y, f.rects[i].w, f.rects[i].h);
                        total += v / norm < t.threshold ? t.left : t.right;
                    }
                    if (total < stage.threshold) {
                        face = false;
                        break;
                    }
                }
                if (face)
                    found.append(QRect(qRound(x * factor), qRound(y * factor), qRound(W * factor), qRound(H * factor)));
            }
    }
    return group(found, 3);
}

} // namespace

QVector<QRectF> faces(const QImage &picture)
{
    if (picture.isNull())
        return {};
    const Cascade &c = cascade();
    if (!c.ok())
        return skinFaces(picture);
    // Up to 640 pixels across: faces down to about 4% of the picture's
    // larger side are found.
    const QImage image = (picture.width() > 640 || picture.height() > 640
                              ? picture.scaled(640, 640, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                              : picture)
                             .convertToFormat(QImage::Format_Grayscale8);
    const int w = image.width(), h = image.height();
    std::vector<uint8_t> gray(size_t(w) * h);
    for (int y = 0; y < h; ++y)
        std::copy_n(image.constScanLine(y), w, gray.begin() + qsizetype(y) * w);
    // In a color picture a face's middle is partly skin-toned; that drops
    // the cascade's odd false find on fabric or texture. Gray pictures
    // (little color anywhere) skip the check.
    const QImage color = picture.width() > 640 || picture.height() > 640
                             ? picture.scaled(w, h, Qt::IgnoreAspectRatio, Qt::FastTransformation).convertToFormat(QImage::Format_RGB32)
                             : picture.convertToFormat(QImage::Format_RGB32);
    long colorful = 0;
    for (int y = 0; y < h; y += 4) {
        const QRgb *line = reinterpret_cast<const QRgb *>(color.constScanLine(y));
        for (int x = 0; x < w; x += 4)
            colorful += std::max({qRed(line[x]), qGreen(line[x]), qBlue(line[x])}) - std::min({qRed(line[x]), qGreen(line[x]), qBlue(line[x])}) > 24;
    }
    const bool checkSkin = colorful * 16 > long(w) * h / 20; // over 5% of it has color
    QVector<QRectF> out;
    for (const QRect &r : detect(c, gray, w, h)) {
        if (checkSkin) {
            const QRect middle = QRect(r.x() + r.width() / 4, r.y() + r.height() / 4, r.width() / 2, r.height() / 2).intersected(color.rect());
            int skin = 0, total = 0;
            for (int y = middle.top(); y <= middle.bottom(); ++y) {
                const QRgb *line = reinterpret_cast<const QRgb *>(color.constScanLine(y));
                for (int x = middle.left(); x <= middle.right(); ++x, ++total)
                    skin += isSkin(qRed(line[x]), qGreen(line[x]), qBlue(line[x]));
            }
            if (total == 0 || skin * 4 < total) // under a quarter skin
                continue;
        }
        out.append(QRectF(double(r.x()) / w, double(r.y()) / h, double(r.width()) / w, double(r.height()) / h));
    }
    std::sort(out.begin(), out.end(), [](const QRectF &a, const QRectF &b) { return a.width() * a.height() > b.width() * b.height(); });
    return out;
}

bool usesCascade() { return cascade().ok(); }

} // namespace facefind
