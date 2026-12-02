#include "colorlut.h"

#include "effects.h"

#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QRegularExpression>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <list>

// ---- ColorLut ------------------------------------------------------------------

void ColorLut::apply(float &r, float &g, float &b) const
{
    if (isNull())
        return;
    const int n = size;
    const float scale = float(n - 1);
    const float fr = std::clamp(r, 0.0f, 1.0f) * scale, fg = std::clamp(g, 0.0f, 1.0f) * scale,
                fb = std::clamp(b, 0.0f, 1.0f) * scale;
    const int r0 = int(fr), g0 = int(fg), b0 = int(fb);
    const int r1 = std::min(r0 + 1, n - 1), g1 = std::min(g0 + 1, n - 1), b1 = std::min(b0 + 1, n - 1);
    const float dr = fr - r0, dg = fg - g0, db = fb - b0;
    auto texel = [&](int ri, int gi, int bi, int channel) {
        return image.constScanLine(gi)[(bi * n + ri) * 4 + channel] / 255.0f;
    };
    float out[3];
    for (int c = 0; c < 3; ++c) {
        const float c00 = texel(r0, g0, b0, c) * (1 - dr) + texel(r1, g0, b0, c) * dr;
        const float c10 = texel(r0, g1, b0, c) * (1 - dr) + texel(r1, g1, b0, c) * dr;
        const float c01 = texel(r0, g0, b1, c) * (1 - dr) + texel(r1, g0, b1, c) * dr;
        const float c11 = texel(r0, g1, b1, c) * (1 - dr) + texel(r1, g1, b1, c) * dr;
        const float lower = c00 * (1 - dg) + c10 * dg, upper = c01 * (1 - dg) + c11 * dg;
        out[c] = lower * (1 - db) + upper * db;
    }
    r = out[0];
    g = out[1];
    b = out[2];
}

// ---- ToneCurve -----------------------------------------------------------------

ToneCurve ToneCurve::parse(const QString &text)
{
    ToneCurve curve;
    for (const QString &pair : text.split(';', Qt::SkipEmptyParts)) {
        const QStringList xy = pair.split(',');
        bool okX = false, okY = false;
        if (xy.size() != 2)
            continue;
        const double x = xy[0].toDouble(&okX), y = xy[1].toDouble(&okY);
        if (okX && okY && std::isfinite(x) && std::isfinite(y))
            curve.points.append({std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)});
    }
    std::sort(curve.points.begin(), curve.points.end(), [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
    // Two points can't share an x: the curve has to stay a function.
    curve.points.erase(std::unique(curve.points.begin(), curve.points.end(),
                                   [](const QPointF &a, const QPointF &b) { return std::abs(a.x() - b.x()) < 1e-4; }),
                       curve.points.end());
    return curve;
}

QString ToneCurve::toString() const
{
    QStringList parts;
    for (const QPointF &p : points)
        parts.append(QString("%1,%2").arg(p.x(), 0, 'f', 4).arg(p.y(), 0, 'f', 4));
    return parts.join(';');
}

bool ToneCurve::isIdentity() const
{
    for (const QPointF &p : points)
        if (std::abs(p.x() - p.y()) > 1e-4)
            return false;
    return true;
}

// Fritsch-Carlson monotone cubic through the points; flat beyond the ends.
static double monotone(const QVector<QPointF> &p, double x)
{
    const int n = p.size();
    if (n == 0)
        return x;
    if (n == 1)
        return p[0].y();
    if (x <= p[0].x())
        return p[0].y();
    if (x >= p[n - 1].x())
        return p[n - 1].y();
    QVector<double> slope(n - 1), tangent(n);
    for (int i = 0; i < n - 1; ++i)
        slope[i] = (p[i + 1].y() - p[i].y()) / std::max(1e-9, p[i + 1].x() - p[i].x());
    tangent[0] = slope[0];
    tangent[n - 1] = slope[n - 2];
    for (int i = 1; i < n - 1; ++i)
        tangent[i] = slope[i - 1] * slope[i] <= 0 ? 0 : (slope[i - 1] + slope[i]) / 2;
    for (int i = 0; i < n - 1; ++i) {
        if (std::abs(slope[i]) < 1e-12) {
            tangent[i] = tangent[i + 1] = 0;
            continue;
        }
        const double a = tangent[i] / slope[i], b = tangent[i + 1] / slope[i];
        const double h = a * a + b * b;
        if (h > 9) {
            const double t = 3 / std::sqrt(h);
            tangent[i] = t * a * slope[i];
            tangent[i + 1] = t * b * slope[i];
        }
    }
    int i = 0;
    while (i < n - 2 && x > p[i + 1].x())
        ++i;
    const double h = p[i + 1].x() - p[i].x();
    const double t = (x - p[i].x()) / h;
    const double t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * p[i].y() + (t3 - 2 * t2 + t) * h * tangent[i]
           + (-2 * t3 + 3 * t2) * p[i + 1].y() + (t3 - t2) * h * tangent[i + 1];
}

double ToneCurve::at(double x) const
{
    return points.size() < 2 ? x : std::clamp(monotone(points, x), 0.0, 1.0);
}

double ToneCurve::atPeriodic(double x) const
{
    if (points.isEmpty())
        return 0.5;
    if (points.size() == 1)
        return points[0].y();
    // Pad with the neighbors from the other end, shifted a turn.
    QVector<QPointF> padded;
    padded.append(points.last() - QPointF(1, 0));
    padded.append(points);
    padded.append(points.first() + QPointF(1, 0));
    return std::clamp(monotone(padded, x - std::floor(x)), 0.0, 1.0);
}

// ---- Baking ----------------------------------------------------------------------

namespace {

inline float luma(float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }

void rgbToHsv(float r, float g, float b, float &h, float &s, float &v)
{
    const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
    v = mx;
    const float d = mx - mn;
    s = mx > 0 ? d / mx : 0;
    if (d <= 1e-6f) {
        h = 0;
        return;
    }
    if (mx == r)
        h = std::fmod((g - b) / d, 6.0f);
    else if (mx == g)
        h = (b - r) / d + 2;
    else
        h = (r - g) / d + 4;
    h /= 6;
    if (h < 0)
        h += 1;
}

void hsvToRgb(float h, float s, float v, float &r, float &g, float &b)
{
    h = (h - std::floor(h)) * 6;
    const int i = int(h) % 6;
    const float f = h - std::floor(h);
    const float p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (i) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
    }
}

struct Look {
    std::shared_ptr<const ColorLut> cube;
    float intensity = 1;
    float faded = 0;
    float vibrance = 0;
    float saturation = 1;
    float shadowTint[3] = {0, 0, 0};
    float highlightTint[3] = {0, 0, 0};
    float balance = 0;
    ToneCurve master, red, green, blue, hueSat;
    float lift[3] = {0, 0, 0}, gamma[3] = {0, 0, 0}, gain[3] = {0, 0, 0};
    bool hsl = false;
    float hslHue = 0, hslRange = 30, hslSoftness = 0.3f, hslSatMin = 0.1f, hslLumMin = 0, hslLumMax = 1;
    float hslShift = 0, hslSaturation = 1, hslLuminance = 0;

    void apply(float &r, float &g, float &b) const;
};

void Look::apply(float &r, float &g, float &b) const
{
    // Creative: the look, faded film, then its own vibrance and saturation.
    if (cube && intensity > 0) {
        float lr = r, lg = g, lb = b;
        cube->apply(lr, lg, lb);
        r += (lr - r) * intensity;
        g += (lg - g) * intensity;
        b += (lb - b) * intensity;
    }
    if (faded > 0) {
        // Lifted blacks and a gentle roll-off, as worn film prints have.
        const float lift = 0.16f * faded, crush = 1 - 0.12f * faded;
        r = lift + r * (crush - lift);
        g = lift + g * (crush - lift);
        b = lift + b * (crush - lift);
    }
    float l = luma(r, g, b);
    if (std::abs(saturation - 1) > 1e-4f) {
        r = l + (r - l) * saturation;
        g = l + (g - l) * saturation;
        b = l + (b - l) * saturation;
    }
    if (vibrance != 0) {
        const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
        const float boost = 1 + vibrance * (1 - std::clamp(mx - mn, 0.0f, 1.0f));
        r = l + (r - l) * boost;
        g = l + (g - l) * boost;
        b = l + (b - l) * boost;
    }
    {
        // Tint balance moves the line between what counts as shadow and
        // what counts as highlight.
        const float pivot = std::clamp(0.5f - balance * 0.4f, 0.05f, 0.95f);
        const float t = std::clamp(l, 0.0f, 1.0f);
        const float shadowWeight = t < pivot ? 1 - t / pivot : 0;
        const float highlightWeight = t > pivot ? (t - pivot) / (1 - pivot) : 0;
        r += shadowTint[0] * shadowWeight + highlightTint[0] * highlightWeight;
        g += shadowTint[1] * shadowWeight + highlightTint[1] * highlightWeight;
        b += shadowTint[2] * shadowWeight + highlightTint[2] * highlightWeight;
    }

    // Curves: the master curve, then each channel's.
    r = float(red.at(master.at(std::clamp(r, 0.0f, 1.0f))));
    g = float(green.at(master.at(std::clamp(g, 0.0f, 1.0f))));
    b = float(blue.at(master.at(std::clamp(b, 0.0f, 1.0f))));
    if (hueSat.points.size() >= 2) {
        float h, s, v;
        rgbToHsv(r, g, b, h, s, v);
        // 0.5 on the curve leaves saturation alone; 1 doubles it, 0 removes it.
        s = std::clamp(s * float(hueSat.atPeriodic(h)) * 2, 0.0f, 1.0f);
        hsvToRgb(h, s, v, r, g, b);
    }

    // Color wheels: lift for shadows, gamma for midtones, gain for highlights.
    float rgb[3] = {r, g, b};
    for (int c = 0; c < 3; ++c) {
        float v = rgb[c];
        v = v + lift[c] * (1 - v);
        v = std::pow(std::max(v, 0.0f), 1 / std::max(0.05f, 1 + gamma[c]));
        v = v * (1 + gain[c]);
        rgb[c] = v;
    }
    r = rgb[0];
    g = rgb[1];
    b = rgb[2];

    // HSL Secondary: a soft key on hue, saturation and lightness, and a
    // correction inside it.
    if (hsl) {
        float h, s, v;
        rgbToHsv(std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f), h, s, v);
        float distance = std::abs(h * 360 - hslHue);
        distance = std::min(distance, 360 - distance);
        const float halfRange = hslRange / 2;
        const float soft = std::max(1.0f, hslRange * hslSoftness);
        float key = 1 - std::clamp((distance - halfRange) / soft, 0.0f, 1.0f);
        key *= std::clamp((s - hslSatMin) / 0.1f + 0.5f, 0.0f, 1.0f);
        const float lum = luma(r, g, b);
        key *= std::clamp((lum - hslLumMin) / 0.05f + 0.5f, 0.0f, 1.0f) * std::clamp((hslLumMax - lum) / 0.05f + 0.5f, 0.0f, 1.0f);
        if (key > 0) {
            float nr, ng, nb;
            hsvToRgb(h + hslShift / 360, std::clamp(s * hslSaturation, 0.0f, 1.0f), std::clamp(v + hslLuminance, 0.0f, 1.0f), nr, ng, nb);
            r += (nr - r) * key;
            g += (ng - g) * key;
            b += (nb - b) * key;
        }
    }
    r = std::clamp(r, 0.0f, 1.0f);
    g = std::clamp(g, 0.0f, 1.0f);
    b = std::clamp(b, 0.0f, 1.0f);
}

constexpr int kLutSize = 33;

// A small least-recently-used cache shared by every render thread.
template <typename Value>
class Cache {
public:
    explicit Cache(size_t capacity) : m_capacity(capacity) {}
    Value get(const QString &key)
    {
        QMutexLocker lock(&m_mutex);
        for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
            if (it->first == key) {
                m_entries.splice(m_entries.begin(), m_entries, it);
                return it->second;
            }
        return {};
    }
    void put(const QString &key, const Value &value)
    {
        QMutexLocker lock(&m_mutex);
        m_entries.emplace_front(key, value);
        while (m_entries.size() > m_capacity)
            m_entries.pop_back();
    }

private:
    QMutex m_mutex;
    std::list<std::pair<QString, Value>> m_entries;
    size_t m_capacity;
};

Cache<std::shared_ptr<const ColorLut>> &bakedCache()
{
    static Cache<std::shared_ptr<const ColorLut>> cache(48);
    return cache;
}

Cache<std::shared_ptr<const ColorLut>> &cubeCache()
{
    static Cache<std::shared_ptr<const ColorLut>> cache(16);
    return cache;
}

} // namespace

void lumetri::wheelColor(double x, double y, float rgb[3])
{
    const double magnitude = std::min(1.0, std::hypot(x, y));
    if (magnitude < 1e-6) {
        rgb[0] = rgb[1] = rgb[2] = 0;
        return;
    }
    // Premiere's wheels put red at the top-left, as vectorscopes do;
    // angle 0 on the right is a magenta-red.
    const double hue = std::atan2(y, x) / (2 * M_PI) + 0.95;
    float r, g, b;
    hsvToRgb(float(hue), 1, 1, r, g, b);
    const float l = luma(r, g, b);
    rgb[0] = float((r - l) * magnitude);
    rgb[1] = float((g - l) * magnitude);
    rgb[2] = float((b - l) * magnitude);
}

std::shared_ptr<const ColorLut> lumetri::loadCube(const QString &path, QString *error)
{
    const QFileInfo info(path);
    if (!info.isFile()) {
        if (error)
            *error = QCoreApplication::translate("Lumetri", "The look file is missing: %1").arg(path);
        return {};
    }
    const QString key = info.absoluteFilePath() + "@" + QString::number(info.lastModified().toMSecsSinceEpoch());
    if (auto cached = cubeCache().get(key))
        return cached;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error)
            *error = file.errorString();
        return {};
    }
    // The .cube format: optional TITLE and DOMAIN lines, LUT_3D_SIZE N,
    // then N^3 "r g b" rows with red changing fastest.
    QTextStream in(&file);
    int size = 0;
    float domainMin[3] = {0, 0, 0}, domainMax[3] = {1, 1, 1};
    QVector<float> values;
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        const QStringList parts = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
        if (parts[0] == "LUT_3D_SIZE" && parts.size() > 1) {
            size = parts[1].toInt();
            if (size < 2 || size > 128) {
                if (error)
                    *error = QCoreApplication::translate("Lumetri", "Unsupported LUT size %1.").arg(size);
                return {};
            }
            values.reserve(size * size * size * 3);
        } else if (parts[0] == "DOMAIN_MIN" && parts.size() >= 4) {
            for (int c = 0; c < 3; ++c)
                domainMin[c] = parts[c + 1].toFloat();
        } else if (parts[0] == "DOMAIN_MAX" && parts.size() >= 4) {
            for (int c = 0; c < 3; ++c)
                domainMax[c] = parts[c + 1].toFloat();
        } else if (parts[0] == "LUT_1D_SIZE") {
            if (error)
                *error = QCoreApplication::translate("Lumetri", "1D LUTs aren't supported; use a 3D .cube.");
            return {};
        } else if (parts.size() >= 3 && (parts[0][0].isDigit() || parts[0][0] == '-' || parts[0][0] == '.')) {
            for (int c = 0; c < 3; ++c)
                values.append(parts[c].toFloat());
        }
    }
    if (size == 0 || values.size() < size * size * size * 3) {
        if (error)
            *error = QCoreApplication::translate("Lumetri", "%1 isn't a complete 3D .cube LUT.").arg(info.fileName());
        return {};
    }
    auto lut = std::make_shared<ColorLut>();
    lut->size = size;
    lut->image = QImage(size * size, size, QImage::Format_RGBA8888);
    for (int bi = 0; bi < size; ++bi)
        for (int gi = 0; gi < size; ++gi)
            for (int ri = 0; ri < size; ++ri) {
                const float *v = values.constData() + ((bi * size + gi) * size + ri) * 3;
                uchar *px = lut->image.scanLine(gi) + (bi * size + ri) * 4;
                for (int c = 0; c < 3; ++c) {
                    const float normalized = (v[c] - domainMin[c]) / std::max(1e-6f, domainMax[c] - domainMin[c]);
                    px[c] = uchar(std::lround(std::clamp(normalized, 0.0f, 1.0f) * 255));
                }
                px[3] = 255;
            }
    cubeCache().put(key, lut);
    return lut;
}

// Lumetri's Creative, Curves, Wheels and HSL as a Look, and a key that
// names it; false when none of it is set.
static bool lookOf(const Effect &e, double time, Look &look, QString &key)
{
    bool any = false;
    const QString lookPath = e.strings.value("look").toString();
    if (!lookPath.isEmpty()) {
        look.cube = lumetri::loadCube(lookPath);
        look.intensity = float(e.param("lookIntensity", time) / 100);
        any |= look.cube != nullptr && look.intensity > 0;
    }
    look.faded = float(e.param("fadedFilm", time) / 100);
    look.vibrance = float(e.param("creativeVibrance", time) / 100);
    look.saturation = float(e.param("creativeSaturation", time) / 100);
    any |= look.faded > 0 || look.vibrance != 0 || std::abs(look.saturation - 1) > 1e-4f;
    const float tintScale = 0.12f;
    float tint[3];
    lumetri::wheelColor(e.param("shadowTintX", time), e.param("shadowTintY", time), tint);
    for (int c = 0; c < 3; ++c)
        look.shadowTint[c] = tint[c] * tintScale * 2;
    lumetri::wheelColor(e.param("highlightTintX", time), e.param("highlightTintY", time), tint);
    for (int c = 0; c < 3; ++c)
        look.highlightTint[c] = tint[c] * tintScale * 2;
    look.balance = float(e.param("tintBalance", time) / 100);
    for (int c = 0; c < 3; ++c)
        any |= look.shadowTint[c] != 0 || look.highlightTint[c] != 0;

    look.master = ToneCurve::parse(e.strings.value("curveMaster").toString());
    look.red = ToneCurve::parse(e.strings.value("curveRed").toString());
    look.green = ToneCurve::parse(e.strings.value("curveGreen").toString());
    look.blue = ToneCurve::parse(e.strings.value("curveBlue").toString());
    look.hueSat = ToneCurve::parse(e.strings.value("curveHueSat").toString());
    any |= !look.master.isIdentity() || !look.red.isIdentity() || !look.green.isIdentity() || !look.blue.isIdentity();
    bool flatHue = true;
    for (const QPointF &p : look.hueSat.points)
        flatHue &= std::abs(p.y() - 0.5) < 1e-4;
    if (flatHue)
        look.hueSat.points.clear();
    any |= !look.hueSat.points.isEmpty();

    struct Wheel { const char *x, *y, *l; float *out; float colorScale, lumScale; };
    const Wheel wheels[] = {{"liftX", "liftY", "liftL", look.lift, 0.25f, 0.25f},
                            {"gammaX", "gammaY", "gammaL", look.gamma, 0.5f, 0.6f},
                            {"gainX", "gainY", "gainL", look.gain, 0.5f, 0.6f}};
    for (const Wheel &wheel : wheels) {
        float color[3];
        lumetri::wheelColor(e.param(wheel.x, time), e.param(wheel.y, time), color);
        const float lum = float(e.param(wheel.l, time) / 100);
        for (int c = 0; c < 3; ++c) {
            wheel.out[c] = color[c] * wheel.colorScale + lum * wheel.lumScale;
            any |= wheel.out[c] != 0;
        }
    }

    look.hsl = e.param("hslOn", time) >= 0.5;
    if (look.hsl) {
        look.hslHue = float(e.param("hslHue", time));
        look.hslRange = float(e.param("hslRange", time));
        look.hslSoftness = float(e.param("hslSoftness", time) / 100);
        look.hslSatMin = float(e.param("hslSatMin", time) / 100);
        look.hslLumMin = float(e.param("hslLumMin", time) / 100);
        look.hslLumMax = float(e.param("hslLumMax", time) / 100);
        look.hslShift = float(e.param("hslHueShift", time));
        look.hslSaturation = float(e.param("hslSaturation", time) / 100);
        look.hslLuminance = float(e.param("hslLuminance", time) / 100);
        any |= look.hslShift != 0 || std::abs(look.hslSaturation - 1) > 1e-4f || look.hslLuminance != 0;
    }
    if (!any)
        return false;

    // The cache key is everything that went into the table.
    QTextStream keyStream(&key);
    keyStream << lookPath << '|' << look.intensity << '|' << look.faded << '|' << look.vibrance << '|' << look.saturation
              << '|' << look.balance;
    for (int c = 0; c < 3; ++c)
        keyStream << '|' << look.shadowTint[c] << '|' << look.highlightTint[c] << '|' << look.lift[c] << '|'
                  << look.gamma[c] << '|' << look.gain[c];
    keyStream << '|' << look.master.toString() << '|' << look.red.toString() << '|' << look.green.toString() << '|'
              << look.blue.toString() << '|' << look.hueSat.toString() << '|' << look.hsl << '|' << look.hslHue << '|'
              << look.hslRange << '|' << look.hslSoftness << '|' << look.hslSatMin << '|' << look.hslLumMin << '|'
              << look.hslLumMax << '|' << look.hslShift << '|' << look.hslSaturation << '|' << look.hslLuminance;
    keyStream.flush();
    return true;
}

// ---- Other color effects, folded into the same table ------------------------------

namespace {

struct ColorOp {
    enum Kind { Lumetri, Levels, Balance, ChangeColor, Posterize } kind = Lumetri;
    Look look;
    float v[12] = {};
    void apply(float &r, float &g, float &b) const;
};

void ColorOp::apply(float &r, float &g, float &b) const
{
    switch (kind) {
    case Lumetri:
        look.apply(r, g, b);
        break;
    case Levels: {
        // Input black/white, gamma, output black/white, as Premiere's Levels.
        float rgb[3] = {r, g, b};
        for (float &c : rgb) {
            c = std::clamp((c - v[0]) / std::max(1e-4f, v[1] - v[0]), 0.0f, 1.0f);
            c = std::pow(c, 1.0f / std::max(0.01f, v[2]));
            c = v[3] + c * (v[4] - v[3]);
        }
        r = rgb[0]; g = rgb[1]; b = rgb[2];
        break;
    }
    case Balance: {
        // Shadows, midtones and highlights each pushed toward red, green or
        // blue, weighted by where the pixel's lightness falls.
        const float l = luma(r, g, b);
        const float shadow = std::clamp(1 - l * 2, 0.0f, 1.0f);
        const float high = std::clamp(l * 2 - 1, 0.0f, 1.0f);
        const float mid = 1 - shadow - high;
        float rgb[3] = {r, g, b};
        for (int c = 0; c < 3; ++c)
            rgb[c] += (v[c] * shadow + v[3 + c] * mid + v[6 + c] * high) * 0.25f;
        if (v[9] > 0.5f) { // preserve luminosity
            const float shift = l - luma(rgb[0], rgb[1], rgb[2]);
            for (float &c : rgb)
                c += shift;
        }
        r = std::clamp(rgb[0], 0.0f, 1.0f); g = std::clamp(rgb[1], 0.0f, 1.0f); b = std::clamp(rgb[2], 0.0f, 1.0f);
        break;
    }
    case ChangeColor: {
        // v: from hue, to hue, to saturation, to value, tolerance, softness (0..1).
        float h, s, val;
        rgbToHsv(r, g, b, h, s, val);
        float d = std::abs(h - v[0]);
        d = std::min(d, 1 - d) * 2; // 0 same hue, 1 opposite
        const float weight = (1 - std::clamp((d - v[4]) / std::max(0.001f, v[5]), 0.0f, 1.0f)) * std::clamp(s * 4, 0.0f, 1.0f);
        if (weight > 0) {
            float nr, ng, nb;
            hsvToRgb(v[1], std::clamp(s * (v[2] / std::max(0.05f, v[6])), 0.0f, 1.0f), val, nr, ng, nb);
            r += (nr - r) * weight;
            g += (ng - g) * weight;
            b += (nb - b) * weight;
        }
        break;
    }
    case Posterize: {
        const float steps = std::max(2.0f, v[0]) - 1;
        r = std::round(r * steps) / steps;
        g = std::round(g * steps) / steps;
        b = std::round(b * steps) / steps;
        break;
    }
    }
}

std::shared_ptr<const ColorLut> bakeOps(const QVector<ColorOp> &ops)
{
    auto lut = std::make_shared<ColorLut>();
    lut->size = kLutSize;
    lut->image = QImage(kLutSize * kLutSize, kLutSize, QImage::Format_RGBA8888);
    const float step = 1.0f / (kLutSize - 1);
    for (int gi = 0; gi < kLutSize; ++gi) {
        uchar *line = lut->image.scanLine(gi);
        for (int bi = 0; bi < kLutSize; ++bi)
            for (int ri = 0; ri < kLutSize; ++ri) {
                float r = ri * step, g = gi * step, b = bi * step;
                for (const ColorOp &op : ops)
                    op.apply(r, g, b);
                uchar *px = line + (bi * kLutSize + ri) * 4;
                px[0] = uchar(std::lround(std::clamp(r, 0.0f, 1.0f) * 255));
                px[1] = uchar(std::lround(std::clamp(g, 0.0f, 1.0f) * 255));
                px[2] = uchar(std::lround(std::clamp(b, 0.0f, 1.0f) * 255));
                px[3] = 255;
            }
    }
    return lut;
}

}

bool lumetri::isColorEffect(const QString &type)
{
    return type == "lumetri" || type == "levels" || type == "colorBalance" || type == "changeColor" || type == "posterize";
}

std::shared_ptr<const ColorLut> lumetri::bakeStack(const QVector<const Effect *> &effects, double time)
{
    QVector<ColorOp> ops;
    QString key;
    for (const Effect *e : effects) {
        ColorOp op;
        QString part;
        if (e->type == "lumetri") {
            if (!lookOf(*e, time, op.look, part))
                continue;
            op.kind = ColorOp::Lumetri;
        } else if (e->type == "levels") {
            op.kind = ColorOp::Levels;
            op.v[0] = float(e->param("inBlack", time) / 255);
            op.v[1] = float(e->param("inWhite", time) / 255);
            op.v[2] = float(e->param("gamma", time) / 100);
            op.v[3] = float(e->param("outBlack", time) / 255);
            op.v[4] = float(e->param("outWhite", time) / 255);
            if (op.v[0] == 0 && op.v[1] == 1 && op.v[2] == 1 && op.v[3] == 0 && op.v[4] == 1)
                continue;
        } else if (e->type == "colorBalance") {
            op.kind = ColorOp::Balance;
            const char *keys[] = {"shadowRed", "shadowGreen", "shadowBlue", "midRed", "midGreen", "midBlue",
                                  "highRed", "highGreen", "highBlue"};
            bool any = false;
            for (int i = 0; i < 9; ++i) {
                op.v[i] = float(e->param(keys[i], time) / 100);
                any |= op.v[i] != 0;
            }
            op.v[9] = float(e->param("preserve", time));
            if (!any)
                continue;
        } else if (e->type == "changeColor") {
            op.kind = ColorOp::ChangeColor;
            float h, s, val, th, ts, tv;
            const QColor from(e->strings.value("from", "#d03030").toString()), to(e->strings.value("to", "#3060d0").toString());
            rgbToHsv(float(from.redF()), float(from.greenF()), float(from.blueF()), h, s, val);
            rgbToHsv(float(to.redF()), float(to.greenF()), float(to.blueF()), th, ts, tv);
            op.v[0] = h;
            op.v[1] = th;
            op.v[2] = ts;
            op.v[3] = tv;
            op.v[4] = float(e->param("tolerance", time) / 100);
            op.v[5] = float(e->param("softness", time) / 100);
            op.v[6] = std::max(0.05f, s);
        } else if (e->type == "posterize") {
            op.kind = ColorOp::Posterize;
            op.v[0] = float(e->param("levels", time));
        } else {
            continue;
        }
        if (part.isEmpty())
            for (float x : op.v)
                part += QString::number(x, 'g', 6) + ",";
        key += QString("%1:%2|").arg(int(op.kind)).arg(part);
        ops.append(op);
    }
    if (ops.isEmpty())
        return {};
    if (auto cached = bakedCache().get(key))
        return cached;
    auto lut = bakeOps(ops);
    bakedCache().put(key, lut);
    return lut;
}

std::shared_ptr<const ColorLut> lumetri::bake(const Effect &e, double time)
{
    return bakeStack({&e}, time);
}
