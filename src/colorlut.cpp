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
#include <QSaveFile>
#include <QSet>
#include <QTextStream>
#include <QXmlStreamReader>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <list>
#include <vector>

// ---- ColorLut ------------------------------------------------------------------

colorpipe::Options &colorpipe::options()
{
    static Options options;
    return options;
}

void ColorLut::apply(float &r, float &g, float &b) const
{
    if (isNull())
        return;
    if (colorpipe::options().tetrahedral) {
        applyTetrahedral(r, g, b);
        return;
    }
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

// Tetrahedral: the cube between the eight neighbors is cut into six
// tetrahedra along its gray diagonal, and the one holding the color mixes
// four corners. Smoother than trilinear on steep looks, and exact on gray.
// Keep in step with applyLutTetra() in shaders/fx.frag.
void ColorLut::applyTetrahedral(float &r, float &g, float &b) const
{
    const int n = size;
    const float scale = float(n - 1);
    const float fr = std::clamp(r, 0.0f, 1.0f) * scale, fg = std::clamp(g, 0.0f, 1.0f) * scale,
                fb = std::clamp(b, 0.0f, 1.0f) * scale;
    const int r0 = std::min(int(fr), n - 2), g0 = std::min(int(fg), n - 2), b0 = std::min(int(fb), n - 2);
    const float x = fr - r0, y = fg - g0, z = fb - b0;
    auto at = [&](int dr, int dg, int db, int channel) {
        return image.constScanLine(g0 + dg)[((b0 + db) * n + r0 + dr) * 4 + channel] / 255.0f;
    };
    float out[3];
    for (int c = 0; c < 3; ++c) {
        const float c000 = at(0, 0, 0, c), c111 = at(1, 1, 1, c);
        if (x > y) {
            if (y > z)
                out[c] = (1 - x) * c000 + (x - y) * at(1, 0, 0, c) + (y - z) * at(1, 1, 0, c) + z * c111;
            else if (x > z)
                out[c] = (1 - x) * c000 + (x - z) * at(1, 0, 0, c) + (z - y) * at(1, 0, 1, c) + y * c111;
            else
                out[c] = (1 - z) * c000 + (z - x) * at(0, 0, 1, c) + (x - y) * at(1, 0, 1, c) + y * c111;
        } else {
            if (z > y)
                out[c] = (1 - z) * c000 + (z - y) * at(0, 0, 1, c) + (y - x) * at(0, 1, 1, c) + x * c111;
            else if (z > x)
                out[c] = (1 - y) * c000 + (y - z) * at(0, 1, 0, c) + (z - x) * at(0, 1, 1, c) + x * c111;
            else
                out[c] = (1 - y) * c000 + (y - x) * at(0, 1, 0, c) + (x - z) * at(1, 1, 0, c) + z * c111;
        }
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

double ToneCurve::atFlat(double x) const
{
    if (points.isEmpty())
        return 0.5;
    return std::clamp(monotone(points, x), 0.0, 1.0);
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
    // The other Hue Saturation Curves; each is empty when neutral.
    ToneCurve hueHue, hueLuma, lumaSat, satSat;
    float lift[3] = {0, 0, 0}, gamma[3] = {0, 0, 0}, gain[3] = {0, 0, 0};
    float wheelRange = 1; // HDR Range / 100: the level the wheels treat as their white
    bool hsl = false;
    float hslHue = 0, hslRange = 30, hslSoftness = 0.3f, hslSatMin = 0.1f, hslLumMin = 0, hslLumMax = 1;
    float hslShift = 0, hslSaturation = 1, hslLuminance = 0;
    // Its Correction: temperature, tint and contrast inside the key, a
    // color wheel (one, or three by lightness), the key turned inside out,
    // and the key previews (Color/Gray, Color/Black, White/Black).
    float hslTemperature = 0, hslTint = 0, hslContrast = 0;
    float hslLow[3] = {0, 0, 0}, hslMid[3] = {0, 0, 0}, hslHigh[3] = {0, 0, 0};
    bool hslInvert = false;
    int hslPreview = 0;
    // Refine's "inside" grade: the correction everywhere, as if all were keyed.
    bool hslForce = false;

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
    // Hue Saturation Curves, all read from the color the RGB curves left.
    // 0.5 on a curve changes nothing.
    if (!hueSat.points.isEmpty() || !hueHue.points.isEmpty() || !hueLuma.points.isEmpty() || !lumaSat.points.isEmpty()
        || !satSat.points.isEmpty()) {
        float h, s, v;
        rgbToHsv(r, g, b, h, s, v);
        const float y = luma(r, g, b);
        // Saturation: 1 on a curve doubles it, 0 removes it.
        float factor = 1;
        if (!hueSat.points.isEmpty())
            factor *= float(hueSat.atPeriodic(h)) * 2;
        if (!lumaSat.points.isEmpty())
            factor *= float(lumaSat.atFlat(y)) * 2;
        if (!satSat.points.isEmpty())
            factor *= float(satSat.atFlat(s)) * 2;
        // Hue vs Hue turns the hue up to half a turn either way.
        const float shift = hueHue.points.isEmpty() ? 0.0f : float(hueHue.atPeriodic(h)) - 0.5f;
        if (std::abs(factor - 1) > 1e-6f || shift != 0)
            hsvToRgb(h + shift, std::clamp(s * factor, 0.0f, 1.0f), v, r, g, b);
        if (!hueLuma.points.isEmpty()) {
            // Up to half the way to white or black, weighed by how much
            // color there is, so grays (which have no hue) stay put.
            const float amount = (float(hueLuma.atPeriodic(h)) - 0.5f) * s;
            if (amount >= 0) {
                r += (1 - r) * amount; g += (1 - g) * amount; b += (1 - b) * amount;
            } else {
                r *= 1 + amount; g *= 1 + amount; b *= 1 + amount;
            }
        }
    }

    // Color wheels: lift for shadows, gamma for midtones, gain for highlights.
    float rgb[3] = {r, g, b};
    for (int c = 0; c < 3; ++c) {
        float v = rgb[c] / wheelRange;
        v = v + lift[c] * (1 - v);
        v = std::pow(std::max(v, 0.0f), 1 / std::max(0.05f, 1 + gamma[c]));
        v = v * (1 + gain[c]);
        rgb[c] = v * wheelRange;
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
        if (hslInvert)
            key = 1 - key;
        if (hslForce)
            key = 1;
        if (key > 0) {
            float nr, ng, nb;
            hsvToRgb(h + hslShift / 360, std::clamp(s * hslSaturation, 0.0f, 1.0f), std::clamp(v + hslLuminance, 0.0f, 1.0f), nr, ng, nb);
            float n[3] = {nr, ng, nb};
            const float t = hslTemperature * 0.003f, ti = hslTint * 0.003f;
            n[0] += t + ti / 2;
            n[1] -= ti;
            n[2] += ti / 2 - t;
            const float l = std::clamp(luma(n[0], n[1], n[2]), 0.0f, 1.0f);
            const float low = (1 - l) * (1 - l), high = l * l, mid = std::max(0.0f, 1 - low - high);
            for (int c = 0; c < 3; ++c) {
                n[c] += hslLow[c] * low + hslMid[c] * mid + hslHigh[c] * high;
                if (hslContrast != 0)
                    n[c] = (n[c] - 0.5f) * (1 + hslContrast / 100) + 0.5f;
            }
            r += (n[0] - r) * key;
            g += (n[1] - g) * key;
            b += (n[2] - b) * key;
        }
        if (hslPreview == 1) { // Color/Gray: what's outside the key goes gray
            const float gray = luma(r, g, b);
            r = gray + (r - gray) * key;
            g = gray + (g - gray) * key;
            b = gray + (b - gray) * key;
        } else if (hslPreview == 2) { // Color/Black
            r *= key;
            g *= key;
            b *= key;
        } else if (hslPreview == 3) { // White/Black: the key itself
            r = g = b = key;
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
    int size = 0;
    float domainMin[3] = {0, 0, 0}, domainMax[3] = {1, 1, 1};
    QVector<float> values;
    // A SpeedGrade .look: XML whose <LUT> holds the size and the entries as
    // hex 32-bit floats (writeLook()).
    const bool look = info.suffix().compare("look", Qt::CaseInsensitive) == 0;
    if (look) {
        QXmlStreamReader xml(&file);
        bool inLut = false;
        QString sizeText, dataText;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name().compare(QLatin1String("LUT"), Qt::CaseInsensitive) == 0)
                inLut = true;
            else if (xml.isEndElement() && xml.name().compare(QLatin1String("LUT"), Qt::CaseInsensitive) == 0)
                inLut = false;
            else if (inLut && xml.isStartElement() && xml.name() == QLatin1String("size"))
                sizeText = xml.readElementText();
            else if (inLut && xml.isStartElement() && xml.name() == QLatin1String("data"))
                dataText = xml.readElementText();
        }
        size = sizeText.remove('"').trimmed().toInt();
        const QByteArray bytes = QByteArray::fromHex(dataText.remove('"').simplified().remove(' ').toLatin1());
        if (size < 2 || size > 128 || bytes.size() < qsizetype(size) * size * size * 3 * 4) {
            if (error)
                *error = QCoreApplication::translate("Lumetri", "%1 has no 3D LUT in it (A1Edit reads the LUT a .look carries).")
                             .arg(info.fileName());
            return {};
        }
        values.resize(size * size * size * 3);
        for (int i = 0; i < values.size(); ++i)
            values[i] = qFromLittleEndian<float>(bytes.constData() + qsizetype(i) * 4);
    }
    // The .cube format: optional TITLE and DOMAIN lines, LUT_3D_SIZE N,
    // then N^3 "r g b" rows with red changing fastest.
    QTextStream in(&file);
    while (!look && !in.atEnd()) {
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
    any |= !look.master.isIdentity() || !look.red.isIdentity() || !look.green.isIdentity() || !look.blue.isIdentity();
    // The Hue Saturation Curves are neutral at 0.5; a missing string (an
    // older project) or all points at 0.5 is no curve.
    const std::pair<const char *, ToneCurve *> hueCurves[] = {{"curveHueSat", &look.hueSat}, {"curveHueHue", &look.hueHue},
                                                              {"curveHueLuma", &look.hueLuma}, {"curveLumaSat", &look.lumaSat},
                                                              {"curveSatSat", &look.satSat}};
    for (const auto &[name, curve] : hueCurves) {
        *curve = ToneCurve::parse(e.strings.value(name).toString());
        bool flat = true;
        for (const QPointF &p : curve->points)
            flat &= std::abs(p.y() - 0.5) < 1e-4;
        if (flat)
            curve->points.clear();
        any |= !curve->points.isEmpty();
    }

    struct Wheel { const char *x, *y, *l; float *out; float colorScale, lumScale; };
    const Wheel wheels[] = {{"liftX", "liftY", "liftL", look.lift, 0.25f, 0.25f},
                            {"gammaX", "gammaY", "gammaL", look.gamma, 0.5f, 0.6f},
                            {"gainX", "gainY", "gainL", look.gain, 0.5f, 0.6f}};
    look.wheelRange = float(std::clamp(e.param("wheelHdrRange", time), 100.0, 1000.0) / 100);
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
        look.hslTemperature = float(e.param("hslTemperature", time));
        look.hslTint = float(e.param("hslTint", time));
        look.hslContrast = float(e.param("hslContrast", time));
        look.hslInvert = e.param("hslInvert", time) >= 0.5;
        look.hslPreview = int(std::lround(e.param("hslPreview", time)));
        look.hslForce = e.params.contains("hslForceKey") && e.param("hslForceKey", time) >= 0.5;
        const bool threeWay = e.param("hslWheels", time) >= 0.5;
        float color[3];
        lumetri::wheelColor(e.param("hslMidX", time), e.param("hslMidY", time), color);
        for (int c = 0; c < 3; ++c) {
            // One wheel moves every lightness; three split it.
            look.hslMid[c] = color[c] * 0.3f;
            if (!threeWay)
                look.hslLow[c] = look.hslHigh[c] = look.hslMid[c];
        }
        if (threeWay) {
            lumetri::wheelColor(e.param("hslLowX", time), e.param("hslLowY", time), color);
            for (int c = 0; c < 3; ++c)
                look.hslLow[c] = color[c] * 0.3f;
            lumetri::wheelColor(e.param("hslHighX", time), e.param("hslHighY", time), color);
            for (int c = 0; c < 3; ++c)
                look.hslHigh[c] = color[c] * 0.3f;
        }
        any |= look.hslShift != 0 || std::abs(look.hslSaturation - 1) > 1e-4f || look.hslLuminance != 0 || look.hslTemperature != 0
               || look.hslTint != 0 || look.hslContrast != 0 || look.hslPreview != 0 || look.hslForce;
        for (int c = 0; c < 3; ++c)
            any |= look.hslLow[c] != 0 || look.hslMid[c] != 0 || look.hslHigh[c] != 0;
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
              << look.blue.toString() << '|' << look.wheelRange << '|' << look.hueSat.toString() << '|' << look.hueHue.toString() << '|'
              << look.hueLuma.toString() << '|' << look.lumaSat.toString() << '|' << look.satSat.toString() << '|' << look.hsl << '|' << look.hslHue << '|'
              << look.hslRange << '|' << look.hslSoftness << '|' << look.hslSatMin << '|' << look.hslLumMin << '|'
              << look.hslLumMax << '|' << look.hslShift << '|' << look.hslSaturation << '|' << look.hslLuminance
              << '|' << look.hslTemperature << '|' << look.hslTint << '|' << look.hslContrast << '|' << look.hslInvert << '|'
              << look.hslPreview << '|' << look.hslForce;
    for (int c = 0; c < 3; ++c)
        keyStream << '|' << look.hslLow[c] << '|' << look.hslMid[c] << '|' << look.hslHigh[c];
    keyStream.flush();
    return true;
}

// ---- Other color effects, folded into the same table ------------------------------

namespace {

struct ColorOp {
    enum Kind { Lumetri, Levels, Balance, ChangeColor, Posterize, ProcAmp, Extract, AscCdl, VideoLimiter, BroadcastColors,
                ColorPass, ColorReplace, SdrConform, Cineon, ChangeColorHls, ChannelMixer, FastColor, LeaveColor,
                LumaCorrector, LumaCurve, RgbCurves, RgbCorrector, ThreeWay, Threshold, Solarize, ColorMode } kind = Lumetri;
    Look look;
    float v[24] = {};
    // Numbers past v[]: Color Mode's tonal ranges and Color Shift slots.
    std::vector<float> more;
    ToneCurve curves[4];
    void apply(float &r, float &g, float &b) const;
};

inline float smoothstep(float edge0, float edge1, float x)
{
    if (edge1 - edge0 < 1e-6f)
        return x < edge0 ? 0.0f : 1.0f;
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// Turns the color around the gray axis by `degrees`, keeping luma.
void rotateHue(float &r, float &g, float &b, float degrees)
{
    if (std::abs(degrees) < 1e-4f)
        return;
    const float y = luma(r, g, b);
    const float u = b - y, v = r - y;
    const float a = degrees * float(M_PI) / 180, c = std::cos(a), s = std::sin(a);
    const float nu = u * c - v * s, nv = u * s + v * c;
    r = y + nv;
    b = y + nu;
    g = (y - 0.2126f * r - 0.0722f * b) / 0.7152f;
}

void saturate(float &r, float &g, float &b, float amount)
{
    const float y = luma(r, g, b);
    r = y + (r - y) * amount;
    g = y + (g - y) * amount;
    b = y + (b - y) * amount;
}

// Input black, gray (gamma) and white, then output black and white, 0..1.
float levels(float c, float inBlack, float inGray, float inWhite, float outBlack, float outWhite)
{
    c = std::clamp((c - inBlack) / std::max(1e-4f, inWhite - inBlack), 0.0f, 1.0f);
    c = std::pow(c, 1.0f / std::max(0.01f, inGray));
    return outBlack + c * (outWhite - outBlack);
}

// Moves luma to `target`, scaling the color so its chroma rides along.
void setLuma(float &r, float &g, float &b, float target)
{
    const float y = luma(r, g, b);
    if (y > 0.02f) {
        const float k = target / y;
        r *= k; g *= k; b *= k;
    } else {
        r += target - y; g += target - y; b += target - y;
    }
}

// A value past `limit` eased toward it over `knee` instead of cut off.
float softLimit(float x, float limit, float knee)
{
    if (knee <= 1e-4f)
        return std::min(x, limit);
    const float start = limit - knee;
    if (x <= start)
        return x;
    return start + knee * (1 - std::exp(-(x - start) / knee));
}

// Balance as Premiere's correctors take it: an angle on the color wheel and
// a magnitude, 0..1.
void wheelPush(float angleDegrees, float magnitude, float out[3])
{
    const float a = angleDegrees * float(M_PI) / 180;
    lumetri::wheelColor(std::cos(a) * magnitude, std::sin(a) * magnitude, out);
}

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
    case ProcAmp: {
        // v: brightness (-1..1), contrast (1 is none), hue (degrees), saturation (1 is none).
        r = (r - 0.5f) * v[1] + 0.5f + v[0];
        g = (g - 0.5f) * v[1] + 0.5f + v[0];
        b = (b - 0.5f) * v[1] + 0.5f + v[0];
        rotateHue(r, g, b, v[2]);
        saturate(r, g, b, v[3]);
        break;
    }
    case Extract: {
        // White where luma falls between the black and white inputs, black
        // elsewhere, with a soft edge: a grayscale matte of the range.
        const float l = luma(r, g, b), soft = v[2] * 0.5f;
        float inside = smoothstep(v[0] - soft, v[0] + soft, l) * (1 - smoothstep(v[1] - soft, v[1] + soft, l));
        if (soft <= 1e-4f)
            inside = l >= v[0] && l <= v[1] ? 1.0f : 0.0f;
        if (v[3] > 0.5f)
            inside = 1 - inside;
        r = g = b = inside;
        break;
    }
    case AscCdl: {
        // out = (in * slope + offset) ^ power per channel, then saturation
        // around Rec.709 luma, as the ASC defines it.
        float rgb[3] = {r, g, b};
        for (int c = 0; c < 3; ++c)
            rgb[c] = std::pow(std::max(0.0f, rgb[c] * v[c * 3] + v[c * 3 + 1]), v[c * 3 + 2]);
        r = rgb[0]; g = rgb[1]; b = rgb[2];
        saturate(r, g, b, v[9]);
        break;
    }
    case VideoLimiter: {
        // v: axis (0 luma, 1 chroma, 2 both, 3 smart), luma min, luma max,
        // chroma max (fractions), method (0 highlights, 1 shadows, 2 both, 3 all).
        const int axis = int(v[0]), method = int(v[4]);
        float y = luma(r, g, b);
        float cb = (b - y) / 1.8556f, cr = (r - y) / 1.5748f;
        if (axis != 1) {
            if (method == 3) {
                y = v[1] + std::clamp(y, 0.0f, 1.0f) * (v[2] - v[1]);
            } else {
                const float knee = 0.08f;
                y = method == 1 ? std::min(y, v[2]) : softLimit(y, v[2], knee);
                y = method == 0 ? std::max(y, v[1]) : -softLimit(-y, -v[1], knee);
            }
        }
        if (axis >= 1) {
            const float limit = 0.5f * v[3], magnitude = std::hypot(cb, cr);
            if (magnitude > 1e-6f) {
                const float limited = method == 3 ? magnitude * std::min(1.0f, v[3]) : softLimit(magnitude, limit, 0.05f);
                cb *= limited / magnitude;
                cr *= limited / magnitude;
            }
        }
        r = y + 1.5748f * cr;
        b = y + 1.8556f * cb;
        g = (y - 0.2126f * r - 0.0722f * b) / 0.7152f;
        if (axis == 3) {
            // Smart Limit: also pull chroma in until every channel is legal.
            const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
            float k = 1;
            if (mx > 1 && mx - y > 1e-6f)
                k = std::min(k, (1 - y) / (mx - y));
            if (mn < 0 && y - mn > 1e-6f)
                k = std::min(k, y / (y - mn));
            k = std::max(0.0f, k);
            r = y + (r - y) * k; g = y + (g - y) * k; b = y + (b - y) * k;
        }
        break;
    }
    case BroadcastColors: {
        // A composite signal peaks at luma plus the chroma subcarrier's
        // amplitude, in IRE; NTSC sits on a 7.5 IRE setup. v: locale (0
        // NTSC, 1 PAL), method (0 luminance, 1 saturation), maximum IRE.
        const float y = luma(r, g, b);
        const float u = 0.492f * (b - y), w = 0.877f * (r - y);
        const float chroma = std::hypot(u, w);
        const float setup = v[0] < 0.5f ? 7.5f : 0.0f, scale = v[0] < 0.5f ? 92.5f : 100.0f;
        const float peak = setup + (y + chroma) * scale;
        if (peak > v[2]) {
            const float excess = (peak - v[2]) / scale;
            if (v[1] < 0.5f || chroma < 1e-5f) {
                r -= excess; g -= excess; b -= excess;
            } else {
                // Saturation first; luma only once the color is gone.
                const float k = std::max(0.0f, chroma - excess) / chroma;
                r = y + (r - y) * k; g = y + (g - y) * k; b = y + (b - y) * k;
                const float left = excess - chroma;
                if (left > 0) {
                    r -= left; g -= left; b -= left;
                }
            }
        }
        break;
    }
    case ColorPass: {
        // Gray except near the color. v: color rgb, similarity, reverse.
        const float d = std::sqrt(((r - v[0]) * (r - v[0]) + (g - v[1]) * (g - v[1]) + (b - v[2]) * (b - v[2])) / 3);
        float keep = 1 - smoothstep(v[3], v[3] + 0.08f, d);
        if (v[4] > 0.5f)
            keep = 1 - keep;
        const float y = luma(r, g, b);
        r = y + (r - y) * keep; g = y + (g - y) * keep; b = y + (b - y) * keep;
        break;
    }
    case ColorReplace: {
        // v: target rgb, replacement rgb, similarity, solid.
        const float d = std::sqrt(((r - v[0]) * (r - v[0]) + (g - v[1]) * (g - v[1]) + (b - v[2]) * (b - v[2])) / 3);
        const float weight = 1 - smoothstep(v[6] * 0.75f, v[6] + 1e-3f, d);
        if (weight <= 0)
            break;
        float nr = v[3], ng = v[4], nb = v[5];
        if (v[7] < 0.5f) {
            // Keep the pixel's own lightness and shading.
            float h, s, val, th, ts, tv;
            rgbToHsv(r, g, b, h, s, val);
            rgbToHsv(v[3], v[4], v[5], th, ts, tv);
            hsvToRgb(th, ts, val, nr, ng, nb);
        }
        r += (nr - r) * weight; g += (ng - g) * weight; b += (nb - b) * weight;
        break;
    }
    case SdrConform: {
        // v: brightness, contrast (-1..1), soft knee (0..1): bright
        // highlights roll off into white instead of clipping.
        float rgb[3] = {r, g, b};
        for (float &c : rgb) {
            c = (c - 0.5f) * (1 + v[1]) + 0.5f + v[0] * 0.5f;
            c = softLimit(c, 1.0f, 0.02f + v[2] * 0.4f);
        }
        r = rgb[0]; g = rgb[1]; b = rgb[2];
        break;
    }
    case Cineon: {
        // Kodak's printing density curve: 0.002 density per code value,
        // negative gamma 0.6. v: conversion (0 log->lin, 1 lin->log, 2
        // log->log), 10-bit black, internal black, 10-bit white, internal
        // white, gamma, highlight rolloff.
        const float black = v[1], white = std::max(v[1] + 1, v[3]);
        const float ib = v[2], iw = v[4], gamma = std::max(0.1f, v[5]);
        const float floor = std::pow(10.0f, (black - white) * 0.002f / 0.6f);
        float rgb[3] = {r, g, b};
        for (float &c : rgb) {
            if (v[0] < 0.5f) {
                const float code = c * 1023;
                float lin = (std::pow(10.0f, (code - white) * 0.002f / 0.6f) - floor) / (1 - floor);
                lin = std::pow(std::max(0.0f, lin), 1.7f / gamma);
                if (v[6] > 0)
                    lin = softLimit(lin, 1.0f, v[6] * 0.5f);
                c = ib + lin * (iw - ib);
            } else if (v[0] < 1.5f) {
                const float lin = std::clamp((c - ib) / std::max(1e-4f, iw - ib), 0.0f, 1.0f);
                const float display = std::pow(lin, gamma / 1.7f);
                const float code = white + 0.6f / 0.002f * std::log10(std::max(1e-6f, display * (1 - floor) + floor));
                c = code / 1023;
            } else {
                c = (c * 1023 - black) / (white - black) * (685.0f - 95.0f) / 1023 + 95.0f / 1023;
            }
        }
        r = rgb[0]; g = rgb[1]; b = rgb[2];
        break;
    }
    case ChangeColorHls: {
        // v: color rgb, hue (degrees), lightness, saturation (-1..1),
        // tolerance, softness, match (0 rgb, 1 hue, 2 chroma), invert.
        float d;
        if (v[9] < 0.5f) {
            d = std::sqrt(((r - v[0]) * (r - v[0]) + (g - v[1]) * (g - v[1]) + (b - v[2]) * (b - v[2])) / 3);
        } else if (v[9] < 1.5f) {
            float h, s, val, th, ts, tv;
            rgbToHsv(r, g, b, h, s, val);
            rgbToHsv(v[0], v[1], v[2], th, ts, tv);
            d = std::abs(h - th);
            d = std::min(d, 1 - d) * 2 * std::clamp(s * 4, 0.0f, 1.0f) + (1 - std::clamp(s * 4, 0.0f, 1.0f));
        } else {
            const float y = luma(r, g, b), ty = luma(v[0], v[1], v[2]);
            d = std::hypot((b - y) - (v[2] - ty), (r - y) - (v[0] - ty));
        }
        float mask = 1 - smoothstep(v[6], v[6] + v[7] + 1e-3f, d);
        if (v[10] > 0.5f)
            mask = 1 - mask;
        if (mask <= 0)
            break;
        float nr = r, ng = g, nb = b;
        rotateHue(nr, ng, nb, v[3]);
        saturate(nr, ng, nb, 1 + v[5]);
        const float y = luma(nr, ng, nb);
        setLuma(nr, ng, nb, v[4] >= 0 ? y + (1 - y) * v[4] : y * (1 + v[4]));
        r += (nr - r) * mask; g += (ng - g) * mask; b += (nb - b) * mask;
        break;
    }
    case ChannelMixer: {
        // v: three rows of red, green, blue, constant (fractions), monochrome.
        const float in[3] = {r, g, b};
        float out[3];
        for (int c = 0; c < 3; ++c)
            out[c] = v[c * 4] * in[0] + v[c * 4 + 1] * in[1] + v[c * 4 + 2] * in[2] + v[c * 4 + 3];
        if (v[12] > 0.5f)
            out[1] = out[2] = out[0];
        r = out[0]; g = out[1]; b = out[2];
        break;
    }
    case FastColor: {
        // v: hue angle, balance angle, magnitude, gain, saturation, then
        // levels (in black, gray, white, out black, white).
        rotateHue(r, g, b, v[0]);
        if (v[2] > 0) {
            float push[3];
            wheelPush(v[1], v[2], push);
            const float k = 0.25f + v[3] * 0.5f;
            r += push[0] * k; g += push[1] * k; b += push[2] * k;
        }
        saturate(r, g, b, v[4]);
        r = levels(r, v[5], v[6], v[7], v[8], v[9]);
        g = levels(g, v[5], v[6], v[7], v[8], v[9]);
        b = levels(b, v[5], v[6], v[7], v[8], v[9]);
        break;
    }
    case LeaveColor: {
        // v: color rgb, amount, tolerance, softness, match (0 rgb, 1 hue).
        float d;
        if (v[6] < 0.5f) {
            d = std::sqrt(((r - v[0]) * (r - v[0]) + (g - v[1]) * (g - v[1]) + (b - v[2]) * (b - v[2])) / 3);
        } else {
            float h, s, val, th, ts, tv;
            rgbToHsv(r, g, b, h, s, val);
            rgbToHsv(v[0], v[1], v[2], th, ts, tv);
            d = std::abs(h - th);
            d = std::min(d, 1 - d) * 2 + (1 - std::clamp(s * 4, 0.0f, 1.0f));
        }
        const float keep = 1 - smoothstep(v[4], v[4] + v[5] + 1e-3f, d);
        saturate(r, g, b, 1 - v[3] * (1 - keep));
        break;
    }
    case LumaCorrector: {
        // v: brightness, contrast (-1..1), contrast level (pivot), gamma,
        // pedestal (-1..1), gain (1 is none).
        float y = luma(r, g, b);
        float t = (y - v[2]) * (1 + v[1]) + v[2] + v[0];
        t = std::pow(std::clamp(t, 0.0f, 1.0f), 1 / std::max(0.01f, v[3]));
        t = t * v[5] + v[4];
        setLuma(r, g, b, t);
        break;
    }
    case LumaCurve:
        setLuma(r, g, b, float(curves[0].at(std::clamp(luma(r, g, b), 0.0f, 1.0f))));
        break;
    case RgbCurves:
        r = float(curves[1].at(curves[0].at(std::clamp(r, 0.0f, 1.0f))));
        g = float(curves[2].at(curves[0].at(std::clamp(g, 0.0f, 1.0f))));
        b = float(curves[3].at(curves[0].at(std::clamp(b, 0.0f, 1.0f))));
        break;
    case RgbCorrector: {
        // v: tonal range (0 master, 1 highlights, 2 midtones, 3 shadows),
        // then gamma, pedestal, gain for all and for red, green, blue.
        const float l = std::clamp(luma(r, g, b), 0.0f, 1.0f);
        const float shadow = std::clamp(1 - l * 2, 0.0f, 1.0f), high = std::clamp(l * 2 - 1, 0.0f, 1.0f);
        const int range = int(v[0]);
        const float weight = range == 1 ? high : range == 2 ? 1 - shadow - high : range == 3 ? shadow : 1.0f;
        float rgb[3] = {r, g, b};
        for (int c = 0; c < 3; ++c) {
            float x = std::max(0.0f, rgb[c]);
            x = std::pow(x, 1 / std::max(0.01f, v[1] * v[4 + c * 3]));
            x = x * v[3] * v[6 + c * 3] + v[2] + v[5 + c * 3];
            rgb[c] += (x - rgb[c]) * weight;
        }
        r = rgb[0]; g = rgb[1]; b = rgb[2];
        break;
    }
    case ThreeWay: {
        // v: shadow, midtone, highlight balance (angle, magnitude), master
        // saturation, then levels.
        const float l = std::clamp(luma(r, g, b), 0.0f, 1.0f);
        const float shadow = std::clamp(1 - l * 2, 0.0f, 1.0f), high = std::clamp(l * 2 - 1, 0.0f, 1.0f);
        const float weights[3] = {shadow, 1 - shadow - high, high};
        for (int i = 0; i < 3; ++i) {
            if (v[i * 2 + 1] <= 0)
                continue;
            float push[3];
            wheelPush(v[i * 2], v[i * 2 + 1], push);
            r += push[0] * 0.5f * weights[i]; g += push[1] * 0.5f * weights[i]; b += push[2] * 0.5f * weights[i];
        }
        saturate(r, g, b, v[6]);
        r = levels(r, v[7], v[8], v[9], v[10], v[11]);
        g = levels(g, v[7], v[8], v[9], v[10], v[11]);
        b = levels(b, v[7], v[8], v[9], v[10], v[11]);
        break;
    }
    case Threshold:
        r = g = b = luma(r, g, b) >= v[0] ? 1.0f : 0.0f;
        break;
    case Solarize:
        // Each channel above the threshold turns negative.
        if (r > v[0]) r = 1 - r;
        if (g > v[0]) g = 1 - g;
        if (b > v[0]) b = 1 - b;
        break;
    case ColorMode: {
        // Premiere 26's Color Mode: v[0..3] contrast, pivot, exposure,
        // black (Luminance); v[4..6] temperature, tint, saturation and
        // v[7..8] the Balance wheel (Chroma). Off sections come in as their
        // identity values. Values here are display-encoded: exposure works
        // in linear light (stops), contrast on the encoded values about the
        // pivot. more[] holds the Shadows, Midtones and Highlights ranges
        // (contrast, exposure, temperature, balance x and y, saturation
        // each), then Color Shift: a slot count and, per slot, its hue
        // center (degrees) and hue, saturation and luminance shifts.
        const auto at = [&](size_t i, float fallback) { return i < more.size() ? more[i] : fallback; };
        // The tonal ranges are weighed on the color as it comes in.
        const float y0 = std::clamp(luma(r, g, b), 0.0f, 1.0f);
        const float wS = 1 - smoothstep(0.0f, 0.5f, y0), wH = smoothstep(0.5f, 1.0f, y0);
        const float weights[3] = {wS, std::max(0.0f, 1 - wS - wH), wH};
        float stops = v[2], temperature = v[4], balanceX = v[7], balanceY = v[8], saturation = v[6];
        for (int k = 0; k < 3; ++k) {
            stops += weights[k] * at(k * 6 + 1, 0);
            temperature += weights[k] * at(k * 6 + 2, 0);
            balanceX += weights[k] * at(k * 6 + 3, 0);
            balanceY += weights[k] * at(k * 6 + 4, 0);
            saturation *= 1 + weights[k] * (at(k * 6 + 5, 1) - 1);
        }
        if (stops != 0) {
            const float gain = std::exp2(stops);
            const auto expose = [&](float &c) { c = std::pow(std::pow(std::max(c, 0.0f), 2.2f) * gain, 1 / 2.2f); };
            expose(r); expose(g); expose(b);
        }
        const float pivot = 0.5f + 0.4f * v[1];
        const auto con = [&](float &c) { c = pivot + (c - pivot) * v[0]; };
        con(r); con(g); con(b);
        // Each range's contrast turns about its own middle, as much as the
        // color belongs to the range.
        const float rangePivots[3] = {0.2f, 0.5f, 0.8f};
        for (int k = 0; k < 3; ++k) {
            const float amount = 1 + weights[k] * (at(k * 6, 1) - 1);
            if (amount != 1) {
                r = rangePivots[k] + (r - rangePivots[k]) * amount;
                g = rangePivots[k] + (g - rangePivots[k]) * amount;
                b = rangePivots[k] + (b - rangePivots[k]) * amount;
            }
        }
        // Black lifts (positive) or crushes (negative) the floor.
        const float k = 0.2f * v[3];
        const auto black = [&](float &c) { c = k >= 0 ? c * (1 - k) + k : (c + k) / (1 + k); };
        black(r); black(g); black(b);
        // Temperature warms (positive) or cools; tint goes magenta (positive) or green.
        r *= 1 + 0.25f * temperature + 0.1f * v[5];
        b *= 1 - 0.25f * temperature + 0.1f * v[5];
        g *= 1 - 0.2f * v[5];
        // Balance: a push toward the wheel's hue (its angle, counterclockwise
        // from red) by its distance from the middle, keeping the brightness.
        if (balanceX != 0 || balanceY != 0) {
            const float amount = std::min(1.0f, std::hypot(balanceX, balanceY));
            float hue = std::atan2(balanceY, balanceX) / (2 * float(M_PI));
            if (hue < 0)
                hue += 1;
            float hr, hg, hb;
            hsvToRgb(hue, 1, 1, hr, hg, hb);
            const float hy = luma(hr, hg, hb);
            r *= 1 + 0.6f * amount * (hr - hy);
            g *= 1 + 0.6f * amount * (hg - hy);
            b *= 1 + 0.6f * amount * (hb - hy);
        }
        const float y = luma(r, g, b);
        r = y + (r - y) * saturation;
        g = y + (g - y) * saturation;
        b = y + (b - y) * saturation;
        // Color Shift: each slot moves the colors near its hue (fading out
        // 50 degrees away, and on the grays).
        const int slotCount = int(at(18, 0));
        if (slotCount > 0) {
            float h, s, val;
            rgbToHsv(std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f), h, s, val);
            const float chroma = smoothstep(0.03f, 0.25f, s);
            float hueTurn = 0, satGain = 0, lumGain = 0;
            for (int i = 0; i < slotCount; ++i) {
                const size_t base = 19 + size_t(i) * 4;
                float d = std::fmod(std::abs(h * 360 - at(base, 0)), 360.0f);
                if (d > 180)
                    d = 360 - d;
                const float w = (1 - smoothstep(10.0f, 50.0f, d)) * chroma;
                hueTurn += w * at(base + 1, 0);
                satGain += w * at(base + 2, 0);
                lumGain += w * at(base + 3, 0);
            }
            rotateHue(r, g, b, hueTurn);
            saturate(r, g, b, std::max(0.0f, 1 + satGain));
            const float lum = std::max(0.0f, 1 + 0.5f * lumGain);
            r *= lum;
            g *= lum;
            b *= lum;
        }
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
    static const QSet<QString> types{"lumetri", "levels", "colorBalance", "changeColor", "posterize", "procAmp", "extract",
                                     "ascCdl", "videoLimiter", "broadcastColors", "colorPass", "colorReplace", "sdrConform",
                                     "cineon", "changeColorHls", "channelMixer", "fastColor", "leaveColor", "lumaCorrector",
                                     "lumaCurve", "rgbCurves", "rgbCorrector", "threeWay", "threshold", "solarize", "colorMode"};
    return types.contains(type);
}

// The color effects past the first few: fills `op` from the effect and
// says whether it changes anything.
static bool otherOp(const Effect &e, double time, ColorOp &op)
{
    const auto p = [&](const char *key) { return float(e.param(key, time)); };
    const auto color = [&](const char *key, const char *fallback, float *out) {
        const QColor c(e.strings.value(key, fallback).toString());
        out[0] = float(c.redF());
        out[1] = float(c.greenF());
        out[2] = float(c.blueF());
    };
    const QString &t = e.type;
    if (t == "procAmp") {
        op.kind = ColorOp::ProcAmp;
        op.v[0] = p("brightness") / 100;
        op.v[1] = p("contrast") / 100;
        op.v[2] = p("hue");
        op.v[3] = p("saturation") / 100;
        return op.v[0] != 0 || op.v[1] != 1 || op.v[2] != 0 || op.v[3] != 1;
    }
    if (t == "extract") {
        op.kind = ColorOp::Extract;
        op.v[0] = p("black") / 255;
        op.v[1] = p("white") / 255;
        op.v[2] = p("softness") / 100;
        op.v[3] = p("invert");
        return true;
    }
    if (t == "ascCdl") {
        op.kind = ColorOp::AscCdl;
        const char *keys[] = {"redSlope", "redOffset", "redPower", "greenSlope", "greenOffset", "greenPower",
                              "blueSlope", "blueOffset", "bluePower", "saturation"};
        const float identity[] = {1, 0, 1, 1, 0, 1, 1, 0, 1, 1};
        bool any = false;
        for (int i = 0; i < 10; ++i) {
            op.v[i] = p(keys[i]);
            any |= std::abs(op.v[i] - identity[i]) > 1e-6f;
        }
        return any;
    }
    if (t == "videoLimiter") {
        op.kind = ColorOp::VideoLimiter;
        op.v[0] = p("axis");
        op.v[1] = p("min") / 100;
        op.v[2] = p("max") / 100;
        op.v[3] = p("chroma") / 100;
        op.v[4] = p("method");
        return true;
    }
    if (t == "broadcastColors") {
        op.kind = ColorOp::BroadcastColors;
        op.v[0] = p("locale");
        op.v[1] = p("method");
        op.v[2] = p("max");
        return true;
    }
    if (t == "colorPass") {
        op.kind = ColorOp::ColorPass;
        color("color", "#d03030", op.v);
        op.v[3] = p("similarity") / 100;
        op.v[4] = p("reverse");
        return true;
    }
    if (t == "colorReplace") {
        op.kind = ColorOp::ColorReplace;
        color("target", "#d03030", op.v);
        color("replace", "#3060d0", op.v + 3);
        op.v[6] = p("similarity") / 100;
        op.v[7] = p("solid");
        return op.v[6] > 0;
    }
    if (t == "sdrConform") {
        op.kind = ColorOp::SdrConform;
        op.v[0] = p("brightness") / 100;
        op.v[1] = p("contrast") / 100;
        op.v[2] = p("softKnee") / 100;
        return true;
    }
    if (t == "cineon") {
        op.kind = ColorOp::Cineon;
        op.v[0] = p("conversion");
        op.v[1] = p("black");
        op.v[2] = p("internalBlack") / 100;
        op.v[3] = p("white");
        op.v[4] = p("internalWhite") / 100;
        op.v[5] = p("gamma");
        op.v[6] = p("rolloff") / 100;
        return true;
    }
    if (t == "changeColorHls") {
        op.kind = ColorOp::ChangeColorHls;
        color("color", "#d03030", op.v);
        op.v[3] = p("hue");
        op.v[4] = p("lightness") / 100;
        op.v[5] = p("saturation") / 100;
        op.v[6] = p("tolerance") / 100;
        op.v[7] = p("softness") / 100;
        op.v[9] = p("match");
        op.v[10] = p("invert");
        return op.v[3] != 0 || op.v[4] != 0 || op.v[5] != 0;
    }
    if (t == "channelMixer") {
        op.kind = ColorOp::ChannelMixer;
        const char *keys[] = {"rr", "rg", "rb", "rc", "gr", "gg", "gb", "gc", "br", "bg", "bb", "bc"};
        const float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        bool any = false;
        for (int i = 0; i < 12; ++i) {
            op.v[i] = p(keys[i]) / 100;
            any |= std::abs(op.v[i] - identity[i]) > 1e-6f;
        }
        op.v[12] = p("mono");
        return any || op.v[12] > 0.5f;
    }
    if (t == "fastColor" || t == "threeWay") {
        const bool fast = t == "fastColor";
        op.kind = fast ? ColorOp::FastColor : ColorOp::ThreeWay;
        int i = 0;
        if (fast) {
            op.v[i++] = p("hueAngle");
            op.v[i++] = p("balanceAngle");
            op.v[i++] = p("balanceMagnitude") / 100;
            op.v[i++] = p("balanceGain") / 100;
        } else {
            for (const char *key : {"shadowAngle", "shadowMagnitude", "midAngle", "midMagnitude", "highAngle", "highMagnitude"})
                op.v[i++] = QByteArray(key).endsWith("Magnitude") ? p(key) / 100 : p(key);
        }
        op.v[i++] = p("saturation") / 100;
        op.v[i++] = p("inBlack") / 255;
        op.v[i++] = p("inGray");
        op.v[i++] = p("inWhite") / 255;
        op.v[i++] = p("outBlack") / 255;
        op.v[i++] = p("outWhite") / 255;
        return true;
    }
    if (t == "leaveColor") {
        op.kind = ColorOp::LeaveColor;
        color("color", "#d03030", op.v);
        op.v[3] = p("amount") / 100;
        op.v[4] = p("tolerance") / 100;
        op.v[5] = p("softness") / 100;
        op.v[6] = p("match");
        return op.v[3] > 0;
    }
    if (t == "lumaCorrector") {
        op.kind = ColorOp::LumaCorrector;
        op.v[0] = p("brightness") / 100;
        op.v[1] = p("contrast") / 100;
        op.v[2] = p("contrastLevel") / 100;
        op.v[3] = p("gamma");
        op.v[4] = p("pedestal") / 100;
        op.v[5] = p("gain") / 100;
        return op.v[0] != 0 || op.v[1] != 0 || op.v[3] != 1 || op.v[4] != 0 || op.v[5] != 1;
    }
    if (t == "lumaCurve") {
        op.kind = ColorOp::LumaCurve;
        op.curves[0] = ToneCurve::parse(e.strings.value("curveLuma").toString());
        return !op.curves[0].isIdentity();
    }
    if (t == "rgbCurves") {
        op.kind = ColorOp::RgbCurves;
        const char *keys[] = {"curveMaster", "curveRed", "curveGreen", "curveBlue"};
        bool any = false;
        for (int i = 0; i < 4; ++i) {
            op.curves[i] = ToneCurve::parse(e.strings.value(keys[i]).toString());
            any |= !op.curves[i].isIdentity();
        }
        return any;
    }
    if (t == "rgbCorrector") {
        op.kind = ColorOp::RgbCorrector;
        op.v[0] = p("range");
        op.v[1] = p("gamma");
        op.v[2] = p("pedestal") / 100;
        op.v[3] = p("gain") / 100;
        const char *channels[] = {"red", "green", "blue"};
        bool any = op.v[1] != 1 || op.v[2] != 0 || op.v[3] != 1;
        for (int c = 0; c < 3; ++c) {
            const QString name = channels[c];
            op.v[4 + c * 3] = float(e.param(name + "Gamma", time));
            op.v[5 + c * 3] = float(e.param(name + "Pedestal", time) / 100);
            op.v[6 + c * 3] = float(e.param(name + "Gain", time) / 100);
            any |= op.v[4 + c * 3] != 1 || op.v[5 + c * 3] != 0 || op.v[6 + c * 3] != 1;
        }
        return any;
    }
    if (t == "threshold") {
        op.kind = ColorOp::Threshold;
        op.v[0] = p("level") / 255;
        return true;
    }
    if (t == "solarize") {
        op.kind = ColorOp::Solarize;
        op.v[0] = p("threshold") / 100;
        return true;
    }
    if (t == "colorMode") {
        op.kind = ColorOp::ColorMode;
        const bool lum = p("lumOn") >= 0.5f, chroma = p("chromaOn") >= 0.5f;
        op.v[0] = lum ? p("contrast") : 1;
        op.v[1] = lum ? p("pivot") : 0;
        op.v[2] = lum ? p("exposure") : 0;
        op.v[3] = lum ? p("black") : 0;
        op.v[4] = chroma ? p("temperature") : 0;
        op.v[5] = chroma ? p("tint") : 0;
        op.v[6] = chroma ? p("saturation") : 1;
        op.v[7] = chroma ? p("balanceX") : 0;
        op.v[8] = chroma ? p("balanceY") : 0;
        const float identity[] = {1, 0, 0, 0, 0, 0, 1, 0, 0};
        bool any = false;
        for (int i = 0; i < 9; ++i)
            any |= std::abs(op.v[i] - identity[i]) > 1e-6f;
        // Shadows, Midtones, Highlights.
        op.more.assign(19, 0.0f);
        const char *ranges[] = {"S", "M", "H"};
        for (int k = 0; k < 3; ++k) {
            const QString r = QString::fromLatin1(ranges[k]);
            const float values[6] = {lum ? float(e.param("contrast" + r, time)) : 1, lum ? float(e.param("exposure" + r, time)) : 0,
                                     chroma ? float(e.param("temperature" + r, time)) : 0, chroma ? float(e.param("balanceX" + r, time)) : 0,
                                     chroma ? float(e.param("balanceY" + r, time)) : 0, chroma ? float(e.param("saturation" + r, time)) : 1};
            const float neutral[6] = {1, 0, 0, 0, 0, 1};
            for (int j = 0; j < 6; ++j) {
                op.more[size_t(k * 6 + j)] = values[j];
                any |= std::abs(values[j] - neutral[j]) > 1e-6f;
            }
        }
        // Color Shift's slots that move anything.
        if (p("shiftOn") >= 0.5f) {
            const int count = std::clamp(int(p("shiftCount")), 0, 8);
            for (int i = 1; i <= count; ++i) {
                const QString n = QString::number(i);
                const float hue = float(e.param("hueShift" + n, time)), sat = float(e.param("satShift" + n, time)),
                            lumShift = float(e.param("lumShift" + n, time));
                if (hue == 0 && sat == 0 && lumShift == 0)
                    continue;
                op.more.insert(op.more.end(), {float(e.param("shiftHue" + n, time)), hue, sat, lumShift});
                op.more[18] += 1;
                any = true;
            }
        }
        return any;
    }
    return false;
}

// The ops that `effects` stand for at `time`, and a key naming them.
static QVector<ColorOp> opsOf(const QVector<const Effect *> &effects, double time, QString &key)
{
    QVector<ColorOp> ops;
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
        } else if (!otherOp(*e, time, op)) {
            continue;
        }
        if (part.isEmpty()) {
            for (float x : op.v)
                part += QString::number(x, 'g', 6) + ",";
            for (float x : op.more)
                part += QString::number(x, 'g', 6) + ",";
            for (const ToneCurve &curve : op.curves)
                part += curve.toString() + ",";
        }
        key += QString("%1:%2|").arg(int(op.kind)).arg(part);
        ops.append(op);
    }
    return ops;
}

std::shared_ptr<const ColorLut> lumetri::bakeStack(const QVector<const Effect *> &effects, double time)
{
    QString key;
    const QVector<ColorOp> ops = opsOf(effects, time, key);
    if (ops.isEmpty())
        return {};
    if (auto cached = bakedCache().get(key))
        return cached;
    auto lut = bakeOps(ops);
    bakedCache().put(key, lut);
    return lut;
}

std::shared_ptr<const ColorLut> lumetri::bakeWithInput(const QString &inputPath, const std::function<void(float &, float &, float &)> &middle,
                                                       const QString &middleKey, const std::shared_ptr<const ColorLut> &after)
{
    const std::shared_ptr<const ColorLut> input = loadCube(inputPath);
    if (!input)
        return after;
    const QString key = QString("input:%1|%2|%3|%4").arg(inputPath).arg(QFileInfo(inputPath).lastModified().toMSecsSinceEpoch())
                            .arg(middleKey).arg(quintptr(after.get()));
    if (auto cached = bakedCache().get(key))
        return cached;
    const bool tetra = colorpipe::options().tetrahedral;
    auto lut = std::make_shared<ColorLut>();
    lut->size = kLutSize;
    lut->image = QImage(kLutSize * kLutSize, kLutSize, QImage::Format_RGBA8888);
    const float step = 1.0f / (kLutSize - 1);
    for (int gi = 0; gi < kLutSize; ++gi) {
        uchar *line = lut->image.scanLine(gi);
        for (int bi = 0; bi < kLutSize; ++bi)
            for (int ri = 0; ri < kLutSize; ++ri) {
                float r = ri * step, g = gi * step, b = bi * step;
                tetra ? input->applyTetrahedral(r, g, b) : input->apply(r, g, b);
                if (middle)
                    middle(r, g, b);
                r = std::clamp(r, 0.0f, 1.0f);
                g = std::clamp(g, 0.0f, 1.0f);
                b = std::clamp(b, 0.0f, 1.0f);
                if (after)
                    tetra ? after->applyTetrahedral(r, g, b) : after->apply(r, g, b);
                uchar *px = line + (bi * kLutSize + ri) * 4;
                px[0] = uchar(std::lround(std::clamp(r, 0.0f, 1.0f) * 255));
                px[1] = uchar(std::lround(std::clamp(g, 0.0f, 1.0f) * 255));
                px[2] = uchar(std::lround(std::clamp(b, 0.0f, 1.0f) * 255));
                px[3] = 255;
            }
    }
    std::shared_ptr<const ColorLut> done = lut;
    bakedCache().put(key, done);
    return done;
}

std::shared_ptr<const ColorLut> lumetri::bake(const Effect &e, double time)
{
    return bakeStack({&e}, time);
}

// Every entry of the table worked out exactly, red fastest.
static QVector<float> tableOf(const QVector<const Effect *> &effects, double time,
                              const std::function<void(float &, float &, float &)> &before, int size)
{
    QString key;
    const QVector<ColorOp> ops = opsOf(effects, time, key);
    QVector<float> out;
    out.reserve(size * size * size * 3);
    const float step = 1.0f / float(size - 1);
    for (int bi = 0; bi < size; ++bi)
        for (int gi = 0; gi < size; ++gi)
            for (int ri = 0; ri < size; ++ri) {
                float r = ri * step, g = gi * step, b = bi * step;
                if (before)
                    before(r, g, b);
                for (const ColorOp &op : ops)
                    op.apply(r, g, b);
                out << std::clamp(r, 0.0f, 1.0f) << std::clamp(g, 0.0f, 1.0f) << std::clamp(b, 0.0f, 1.0f);
            }
    return out;
}

bool lumetri::writeLook(const QString &path, const QVector<const Effect *> &effects, double time,
                        const std::function<void(float &, float &, float &)> &before, int size, const QString &title,
                        QString *error)
{
    size = std::clamp(size, 2, 128);
    const QVector<float> table = tableOf(effects, time, before, size);
    QByteArray bytes(table.size() * 4, Qt::Uninitialized);
    for (int i = 0; i < table.size(); ++i)
        qToLittleEndian<float>(table[i], bytes.data() + qsizetype(i) * 4);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    // Written as SpeedGrade does, the values in literal quotes; the grade
    // travels as the baked table, so <shaders> is empty.
    const QString name = title.toHtmlEscaped().remove("--");
    QByteArray text = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<look>\n";
    text += "  <!-- Created by A1Edit" + (name.isEmpty() ? QByteArray() : ": " + name.toUtf8()) + " -->\n";
    text += "  <shaders/>\n  <LUT>\n    <size>\"" + QByteArray::number(size) + "\"</size>\n";
    text += "    <data>\"" + bytes.toHex().toUpper() + "\"</data>\n  </LUT>\n</look>\n";
    if (file.write(text) != text.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

bool lumetri::writeCube(const QString &path, const QVector<const Effect *> &effects, double time,
                        const std::function<void(float &, float &, float &)> &before, int size, const QString &title,
                        QString *error)
{
    size = std::clamp(size, 2, 128);
    QString key;
    const QVector<ColorOp> ops = opsOf(effects, time, key);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    // Every entry worked out exactly, not read back from the 33-point
    // table the renderer samples.
    QTextStream out(&file);
    out << "# Created by A1Edit\n";
    if (!title.isEmpty())
        out << "TITLE \"" << QString(title).remove('"') << "\"\n";
    out << "LUT_3D_SIZE " << size << "\n";
    out << "DOMAIN_MIN 0.0 0.0 0.0\nDOMAIN_MAX 1.0 1.0 1.0\n";
    const float step = 1.0f / float(size - 1);
    for (int bi = 0; bi < size; ++bi)
        for (int gi = 0; gi < size; ++gi)
            for (int ri = 0; ri < size; ++ri) {
                float r = ri * step, g = gi * step, b = bi * step;
                if (before)
                    before(r, g, b);
                for (const ColorOp &op : ops)
                    op.apply(r, g, b);
                out << QString::number(std::clamp(r, 0.0f, 1.0f), 'f', 6) << ' '
                    << QString::number(std::clamp(g, 0.0f, 1.0f), 'f', 6) << ' '
                    << QString::number(std::clamp(b, 0.0f, 1.0f), 'f', 6) << '\n';
            }
    out.flush();
    if (!file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

namespace colorpipe {

int logTransferFor(const QString &path)
{
    static QMutex mutex;
    static QHash<QString, int> cache;
    {
        QMutexLocker lock(&mutex);
        if (auto it = cache.constFind(path); it != cache.constEnd())
            return *it;
    }
    // Cameras write it in different places: Sony's NRT XML
    // (CaptureGammaEquation "s-log3-cine"), Panasonic's and Fujifilm's
    // metadata, ARRI's and Apple's color tags. Their text sits near the start
    // or the end of the file, so look in both.
    int found = 0;
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const qint64 window = 4 << 20;
        QByteArray bytes = file.read(window);
        if (file.size() > window) {
            file.seek(qMax(window, file.size() - window));
            bytes += file.read(window);
        }
        const QByteArray lower = bytes.toLower();
        struct Mark { const char *text; int transfer; };
        static const Mark marks[] = {
            {"s-log3", SLog3}, {"slog3", SLog3}, {"s_log3", SLog3},
            {"v-log", VLog}, {"vlog", VLog}, {"v_log", VLog},
            {"logc3", LogC3}, {"log-c", LogC3}, {"logc", LogC3}, {"arri log c", LogC3},
            {"f-log", FLog}, {"flog", FLog},
            {"apple log", AppleLog}, {"applelog", AppleLog}, {"com.apple.log", AppleLog},
        };
        for (const Mark &m : marks)
            if (lower.contains(m.text)) {
                found = m.transfer;
                break;
            }
    }
    QMutexLocker lock(&mutex);
    cache.insert(path, found);
    return found;
}

static QMutex overrideMutex;
static QHash<QString, int> overrides;
static std::atomic<int> overrideGeneration{0};

void setLogOverride(const QString &path, int transfer)
{
    QMutexLocker lock(&overrideMutex);
    if (transfer < 0)
        overrides.remove(path);
    else
        overrides.insert(path, transfer);
    ++overrideGeneration;
}

int logOverride(const QString &path)
{
    QMutexLocker lock(&overrideMutex);
    return overrides.value(path, -1);
}

int logGeneration()
{
    return overrideGeneration.load();
}

static QHash<QString, QString> inputLuts;

void setInputLut(const QString &path, const QString &lut)
{
    QMutexLocker lock(&overrideMutex);
    if (lut.isEmpty())
        inputLuts.remove(path);
    else
        inputLuts.insert(path, lut);
}

QString inputLut(const QString &path)
{
    QMutexLocker lock(&overrideMutex);
    return inputLuts.value(path);
}

QString logTransferName(int transfer)
{
    switch (transfer) {
    case SLog3: return QStringLiteral("S-Log3 / S-Gamut3.Cine");
    case VLog: return QStringLiteral("V-Log / V-Gamut");
    case LogC3: return QStringLiteral("ARRI LogC3 / Wide Gamut 3");
    case FLog: return QStringLiteral("F-Log / F-Gamut");
    case AppleLog: return QStringLiteral("Apple Log");
    }
    return {};
}

namespace {

float logToLinear(float decoded, int transfer)
{
    // The curves are written on 10-bit code values over 1023; the decoder
    // has already expanded the legal range (64-940), so put it back.
    const float x = (decoded * 876.0f + 64.0f) / 1023.0f;
    switch (transfer) {
    case SLog3: {
        const float cv = x * 1023.0f;
        return cv >= 171.2102946929f ? std::pow(10.0f, (cv - 420.0f) / 261.5f) * 0.19f - 0.01f
                                     : (cv - 95.0f) * 0.01125f / (171.2102946929f - 95.0f);
    }
    case VLog:
        return x < 0.181f ? (x - 0.125f) / 5.6f : std::pow(10.0f, (x - 0.598206f) / 0.241514f) - 0.00873f;
    case LogC3:
        return x > 5.367655f * 0.010591f + 0.092809f ? (std::pow(10.0f, (x - 0.385537f) / 0.247190f) - 0.052272f) / 5.555556f
                                                     : (x - 0.092809f) / 5.367655f;
    case FLog:
        return x >= 0.100537775f ? (std::pow(10.0f, (x - 0.790453f) / 0.344676f) - 0.009468f) / 0.555556f
                                 : (x - 0.092864f) / 8.735631f;
    case AppleLog: {
        const float r0 = -0.05641088f, rt = 0.01f, c = 47.28711236f, b = 0.00964052f, g = 0.08550479f, be = 0.69336945f;
        const float pt = c * (rt - r0) * (rt - r0);
        return x >= pt ? std::pow(2.0f, (x - be) / g) - b : x >= 0 ? std::sqrt(x / c) + r0 : r0;
    }
    }
    return x;
}

} // namespace

void logToSdr(float rgb[3], int transfer)
{
    float l[3];
    for (int i = 0; i < 3; ++i)
        l[i] = logToLinear(std::clamp(rgb[i], 0.0f, 1.0f), transfer);
    // Camera gamut to Rec. 709 primaries, in linear light.
    static const float sgamut3cine[9] = {1.6269474f, -0.5401385f, -0.0868089f, -0.1785155f, 1.4179409f, -0.2394254f, -0.0444361f, -0.1959199f, 1.2403560f};
    static const float vgamut[9] = {1.806576f, -0.695697f, -0.110879f, -0.170090f, 1.305955f, -0.135865f, -0.025206f, -0.154468f, 1.179674f};
    static const float awg3[9] = {1.617523f, -0.537287f, -0.080237f, -0.070573f, 1.334613f, -0.264040f, -0.021102f, -0.226954f, 1.248056f};
    static const float rec2020[9] = {1.6605f, -0.5876f, -0.0728f, -0.1246f, 1.1329f, -0.0083f, -0.0182f, -0.1006f, 1.1187f};
    const float *m = transfer == SLog3 ? sgamut3cine : transfer == VLog ? vgamut : transfer == LogC3 ? awg3 : rec2020;
    float c[3];
    for (int i = 0; i < 3; ++i)
        c[i] = m[i * 3] * l[0] + m[i * 3 + 1] * l[1] + m[i * 3 + 2] * l[2];
    // Scene light up to about eight times diffuse white rolls off into
    // display white, as the HDR path does.
    constexpr float knee = 0.8f, white = 8.0f;
    const float mx = std::max({c[0], c[1], c[2]});
    if (mx > knee) {
        const float u = (mx - knee) / (1.0f - knee);
        const float mapped = knee + (1.0f - knee) * u * (1.0f + u / (white * white)) / (1.0f + u);
        for (float &v : c)
            v *= mapped / mx;
    }
    for (int i = 0; i < 3; ++i)
        rgb[i] = std::pow(std::clamp(c[i], 0.0f, 1.0f), 1.0f / 2.4f);
}

} // namespace colorpipe

Effect lumetri::withSections(const Effect &e)
{
    Effect out = e;
    const EffectDef *def = effects::find("lumetri");
    if (!def)
        return out;
    auto off = [&](const char *key) {
        const auto it = e.params.constFind(key);
        return it != e.params.constEnd() && !it->animated() && it->value < 0.5;
    };
    auto neutral = [&](const QStringList &keys) {
        for (const ParamDef &p : def->params)
            if (keys.contains(p.key))
                out.params[p.key] = Param{p.defaultValue, {}};
        for (const auto &s : def->strings)
            if (keys.contains(s.key))
                out.strings[s.key] = s.defaultValue;
    };
    if (off("basicOn"))
        neutral({"exposure", "contrast", "highlights", "shadows", "whites", "blacks", "temperature", "tint", "saturation", "vibrance"});
    if (off("creativeOn"))
        neutral({"look", "lookIntensity", "fadedFilm", "creativeSharpen", "creativeVibrance", "creativeSaturation", "shadowTintX",
                 "shadowTintY", "highlightTintX", "highlightTintY", "tintBalance"});
    if (off("curvesOn"))
        neutral({"curveMaster", "curveRed", "curveGreen", "curveBlue", "curveHueSat", "curveHueHue", "curveHueLuma", "curveLumaSat",
                 "curveSatSat"});
    if (off("wheelsOn"))
        neutral({"liftX", "liftY", "liftL", "gammaX", "gammaY", "gammaL", "gainX", "gainY", "gainL"});
    if (off("vignetteOn"))
        neutral({"vignetteAmount"});
    return out;
}
