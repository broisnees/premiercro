#include "generators.h"

#include "audiodecoder.h"
#include "parallel.h"
#include "timelinestate.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <memory>

namespace generators {

namespace {

// layerfx's overlay pass (its Kind Particles): the pass's image over the
// layer (p0.x 0), over black (1) or alone (2).
constexpr int kOverlay = 35;

QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

QColor colorOf(const Effect &e, const char *key, const char *fallback)
{
    const QColor c(e.strings.value(key, QString(fallback)).toString());
    return c.isValid() ? c : QColor(fallback);
}

// ---- Fractal noise ------------------------------------------------------------------

// Improved Perlin noise in 3D (Ken Perlin, 2002) on a fixed permutation, so
// the same settings always draw the same picture.
struct Perlin {
    int perm[512];
    explicit Perlin(int seed)
    {
        int p[256];
        for (int i = 0; i < 256; ++i)
            p[i] = i;
        uint32_t state = 2166136261u ^ uint32_t(seed) * 16777619u;
        for (int i = 255; i > 0; --i) {
            state = state * 1664525u + 1013904223u;
            std::swap(p[i], p[(state >> 8) % uint32_t(i + 1)]);
        }
        for (int i = 0; i < 512; ++i)
            perm[i] = p[i & 255];
    }
    static float fade(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }
    static float grad(int hash, float x, float y, float z)
    {
        const int h = hash & 15;
        const float u = h < 8 ? x : y, v = h < 4 ? y : (h == 12 || h == 14) ? x : z;
        return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
    }
    float operator()(float x, float y, float z) const
    {
        const int X = int(std::floor(x)) & 255, Y = int(std::floor(y)) & 255, Z = int(std::floor(z)) & 255;
        x -= std::floor(x);
        y -= std::floor(y);
        z -= std::floor(z);
        const float u = fade(x), v = fade(y), w = fade(z);
        const int A = perm[X] + Y, AA = perm[A] + Z, AB = perm[A + 1] + Z, B = perm[X + 1] + Y, BA = perm[B] + Z, BB = perm[B + 1] + Z;
        auto lerp = [](float t, float a, float b) { return a + t * (b - a); };
        return lerp(w,
                    lerp(v, lerp(u, grad(perm[AA], x, y, z), grad(perm[BA], x - 1, y, z)),
                         lerp(u, grad(perm[AB], x, y - 1, z), grad(perm[BB], x - 1, y - 1, z))),
                    lerp(v, lerp(u, grad(perm[AA + 1], x, y, z - 1), grad(perm[BA + 1], x - 1, y, z - 1)),
                         lerp(u, grad(perm[AB + 1], x, y - 1, z - 1), grad(perm[BB + 1], x - 1, y - 1, z - 1))));
    }
};

// ---- Audio ----------------------------------------------------------------------------

// One decoder per file, shared by every render thread one at a time.
struct Decoders {
    QMutex mutex;
    QHash<QString, std::shared_ptr<AudioDecoder>> open;
};
Decoders &decoders()
{
    static Decoders d;
    return d;
}

QVector<float> samples(const QString &path, double seconds, int count)
{
    if (path.isEmpty() || !QFileInfo::exists(path))
        return {};
    QMutexLocker lock(&decoders().mutex);
    std::shared_ptr<AudioDecoder> &decoder = decoders().open[path];
    if (!decoder) {
        if (decoders().open.size() > 8)
            decoders().open.clear();
        decoder = std::make_shared<AudioDecoder>(path, 48000, 2);
        decoders().open[path] = decoder;
    }
    if (!decoder->isOpen())
        return {};
    std::vector<float> stereo(size_t(count) * 2);
    decoder->read(qint64(std::llround(seconds * 48000)) - count / 2, count, stereo.data());
    QVector<float> mono(count);
    for (int i = 0; i < count; ++i)
        mono[i] = 0.5f * (stereo[size_t(i) * 2] + stereo[size_t(i) * 2 + 1]);
    return mono;
}

// The audio the Audiogram follows: the Audio File when set, otherwise the
// clip's own media at the clip's source time.
QString audioPath(const Effect &e, const layerfx::Context &c, double *seconds)
{
    const QString file = e.strings.value("audio").toString();
    if (!file.isEmpty()) {
        *seconds = c.seconds;
        return file;
    }
    *seconds = c.time / std::max(1.0, c.fps);
    return c.clip ? c.clip->path : QString();
}

} // namespace

QVector<float> waveform(const QString &path, double seconds) { return samples(path, seconds, 2000); }

QVector<float> spectrum(const QString &path, double seconds, int bands)
{
    const int n = 4096;
    const QVector<float> x = samples(path, seconds, n);
    if (x.isEmpty())
        return {};
    // Goertzel at each band's center frequency over a Hann window: only
    // the few frequencies the bars need, not a whole transform.
    QVector<float> out(bands);
    for (int b = 0; b < bands; ++b) {
        const double f = 50 * std::pow(12000.0 / 50, (b + 0.5) / bands);
        const double w = 2 * M_PI * f / 48000, coefficient = 2 * std::cos(w);
        double s1 = 0, s2 = 0;
        for (int i = 0; i < n; ++i) {
            const double hann = 0.5 - 0.5 * std::cos(2 * M_PI * i / (n - 1));
            const double s0 = x[i] * hann + coefficient * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = s1 * s1 + s2 * s2 - coefficient * s1 * s2;
        // A full-scale sine gives an amplitude of n / 4 through the window.
        const double amplitude = std::sqrt(std::max(0.0, power)) / (n / 4.0);
        const double db = 20 * std::log10(std::max(1e-9, amplitude));
        out[b] = float(std::clamp((db + 60) / 60, 0.0, 1.0));
    }
    return out;
}

QVector<EffectDef> effectDefs()
{
    QVector<EffectDef> d;
    d.append({"fractalNoise", tr("Fractal Noise"), "Video Effects/Generate", true, false,
              {{"fractalType", tr("Noise Type"), 0, 0, 2, 1, 0, "", {tr("Basic"), tr("Turbulent Smooth"), tr("Turbulent Sharp")}, false},
               {"invert", tr("Invert"), 0, 0, 1, 1, 0, "", {}, false},
               {"contrast", tr("Contrast"), 100, 0, 1000, 1, 1, ""},
               {"brightness", tr("Brightness"), 0, -200, 200, 1, 1, ""},
               {"scale", tr("Scale"), 100, 10, 10000, 1, 1, ""},
               {"offsetX", tr("Offset X"), 0, -100000, 100000, 1, 1, ""},
               {"offsetY", tr("Offset Y"), 0, -100000, 100000, 1, 1, ""},
               {"complexity", tr("Complexity"), 6, 1, 20, 0.1, 1, ""},
               {"subInfluence", tr("Sub Influence"), 70, 0, 100, 0.5, 1, " %"},
               {"subScaling", tr("Sub Scaling"), 56, 10, 100, 0.5, 1, " %"},
               {"evolution", tr("Evolution"), 0, -360000, 360000, 1, 1, "°"},
               {"evolutionSpeed", tr("Evolution Speed"), 0, -3600, 3600, 1, 1, "°/s"},
               {"seed", tr("Random Seed"), 0, 0, 10000, 1, 0, "", {}, false},
               {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
               {"composite", tr("Composite"), 2, 0, 2, 1, 0, "", {tr("On Original"), tr("Over Black"), tr("Noise Only")}, false}},
              {{"color", tr("Dark Color"), "#000000", "color"}, {"color2", tr("Light Color"), "#ffffff", "color"}}});
    d.append({"audiogram", tr("Audiogram"), "Video Effects/Generate", true, false,
              {{"style", tr("Style"), 0, 0, 2, 1, 0, "", {tr("Spectrum Bars"), tr("Waveform"), tr("Mirrored Bars")}, false},
               {"bands", tr("Bars"), 32, 4, 128, 1, 0, "", {}, false},
               {"centerY", tr("Position"), 80, 0, 100, 0.5, 1, " %"},
               {"width", tr("Width"), 80, 5, 100, 0.5, 1, " %"},
               {"height", tr("Height"), 20, 1, 100, 0.5, 1, " %"},
               {"gap", tr("Gap"), 30, 0, 90, 0.5, 1, " %"},
               {"sensitivity", tr("Sensitivity"), 100, 10, 400, 1, 1, " %"},
               {"roundness", tr("Roundness"), 100, 0, 100, 0.5, 1, " %"},
               {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"}},
              {{"color", tr("Color"), "#ffffff", "color"},
               {"color2", tr("Peak Color"), "#ff4f7a", "color"},
               // Another file's audio; empty follows the clip's own sound.
               {"audio", tr("Audio File"), "", "file"}}});
    d.append({"progressBar", tr("Progress Bar"), "Video Effects/Generate", true, false,
              {{"edge", tr("Edge"), 1, 0, 1, 1, 0, "", {tr("Top"), tr("Bottom")}, false},
               {"thickness", tr("Thickness"), 12, 1, 400, 0.5, 1, " px"},
               {"margin", tr("Margin"), 0, 0, 1000, 0.5, 1, " px"},
               {"mode", tr("Progress"), 0, 0, 1, 1, 0, "", {tr("Over the Clip"), tr("Manual")}, false},
               {"progress", tr("Manual Progress"), 50, 0, 100, 0.1, 1, " %"},
               {"roundness", tr("Roundness"), 0, 0, 100, 0.5, 1, " %"},
               {"trackOpacity", tr("Track Opacity"), 30, 0, 100, 0.5, 1, " %"},
               {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"}},
              {{"color", tr("Bar Color"), "#ff3b30", "color"}, {"color2", tr("Track Color"), "#ffffff", "color"}}});
    return d;
}

bool handles(const QString &type) { return type == "fractalNoise" || type == "audiogram" || type == "progressBar"; }

QImage fractalNoise(const Effect &e, const layerfx::Context &c, QSize pixels)
{
    auto p = [&](const char *key) { return e.param(key, c.time); };
    // Smooth noise loses nothing drawn at up to 960 across and stretched.
    const double shrink = std::min(1.0, 960.0 / std::max(1, pixels.width()));
    const QSize size(std::max(1, int(pixels.width() * shrink)), std::max(1, int(pixels.height() * shrink)));
    const Perlin noise(int(p("seed")));
    const int type = int(p("fractalType"));
    const bool invert = p("invert") >= 0.5;
    const double contrast = p("contrast") / 100, brightness = p("brightness") / 100;
    // Scale 100 makes a base cell an eighth of a 1080 frame tall.
    const double framePixels = std::max(1.0, c.frame.height() * c.scale * c.motionScale) * shrink;
    const double cell = std::max(1e-3, framePixels / 1080 * 135 * p("scale") / 100);
    const double ox = p("offsetX") / 1080 * framePixels / cell, oy = p("offsetY") / 1080 * framePixels / cell;
    const double complexity = std::clamp(p("complexity"), 1.0, 20.0), influence = p("subInfluence") / 100, scaling = p("subScaling") / 100;
    // Evolution: a full turn walks one cell through the noise's third axis.
    const double z = (p("evolution") + p("evolutionSpeed") * c.seconds) / 360.0;
    const QColor dark = colorOf(e, "color", "#000000"), light = colorOf(e, "color2", "#ffffff");
    const float alpha = float(std::clamp(p("opacity") / 100, 0.0, 1.0));
    QImage out(size, QImage::Format_ARGB32_Premultiplied);
    parallelFor(size.height(), qint64(size.width()) * size.height() * int(complexity), [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
            for (int x = 0; x < size.width(); ++x) {
                double fx = x / cell + ox, fy = y / cell + oy, amplitude = 1, total = 0, sum = 0;
                const int octaves = int(std::ceil(complexity));
                for (int o = 0; o < octaves; ++o) {
                    // The last octave counts by the fraction of Complexity.
                    const double weight = amplitude * std::min(1.0, complexity - o);
                    float n = noise(float(fx), float(fy), float(z + o * 17.31));
                    if (type == 1)
                        n = std::abs(n) * 2 - 1;
                    else if (type == 2)
                        n = 1 - std::abs(n) * 2;
                    sum += n * weight;
                    total += weight;
                    amplitude *= influence;
                    // Each octave rotates a little so the lattice never lines up.
                    const double rx = fx * 0.8 - fy * 0.6, ry = fx * 0.6 + fy * 0.8;
                    fx = rx / scaling + 5.2;
                    fy = ry / scaling + 1.3;
                }
                double v = total > 0 ? sum / total : 0; // about -1..1
                v = (type == 0 ? v * 0.5 * 1.6 : v * 0.5) + 0.5;
                v = (v - 0.5) * contrast + 0.5 + brightness;
                v = std::clamp(invert ? 1 - v : v, 0.0, 1.0);
                const float a = alpha;
                auto mix = [&](int lo, int hi) { return int(std::lround((lo + (hi - lo) * v) * a)); };
                line[x] = qRgba(mix(dark.red(), light.red()), mix(dark.green(), light.green()), mix(dark.blue(), light.blue()), int(std::lround(255 * a)));
            }
        }
    });
    return size == pixels ? out : out.scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QImage progressBar(const Effect &e, const layerfx::Context &c, QSize pixels)
{
    auto p = [&](const char *key) { return e.param(key, c.time); };
    QImage out(pixels, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    double progress = p("progress") / 100;
    if (p("mode") < 0.5) {
        // Over the clip: empty on its first frame, full on its last. On an
        // adjustment layer as long as the sequence, that is the sequence.
        const double frames = c.clip ? std::max<qint64>(1, c.clip->duration - 1) : 1;
        progress = c.seconds * c.fps / frames;
    }
    progress = std::clamp(progress, 0.0, 1.0);
    const double toPixels = pixels.height() / std::max(1.0, c.frame.height());
    const double thick = std::max(1.0, p("thickness") * toPixels), margin = p("margin") * toPixels;
    const double y = p("edge") >= 0.5 ? pixels.height() - margin - thick : margin;
    const QRectF track(margin, y, pixels.width() - 2 * margin, thick);
    const double radius = p("roundness") / 100 * thick / 2;
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setOpacity(std::clamp(p("opacity") / 100, 0.0, 1.0));
    QColor back = colorOf(e, "color2", "#ffffff");
    back.setAlphaF(std::clamp(p("trackOpacity") / 100, 0.0, 1.0));
    painter.setBrush(back);
    painter.drawRoundedRect(track, radius, radius);
    if (progress > 0) {
        painter.setBrush(colorOf(e, "color", "#ff3b30"));
        painter.drawRoundedRect(QRectF(track.left(), track.top(), track.width() * progress, track.height()), radius, radius);
    }
    return out;
}

QImage audiogram(const Effect &e, const layerfx::Context &c, QSize pixels)
{
    auto p = [&](const char *key) { return e.param(key, c.time); };
    QImage out(pixels, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    double seconds = 0;
    const QString path = audioPath(e, c, &seconds);
    const int style = int(p("style"));
    const double width = pixels.width() * p("width") / 100, height = pixels.height() * p("height") / 100;
    const double left = (pixels.width() - width) / 2, center = pixels.height() * p("centerY") / 100;
    const double gain = p("sensitivity") / 100;
    const QColor color = colorOf(e, "color", "#ffffff"), peak = colorOf(e, "color2", "#ff4f7a");
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(std::clamp(p("opacity") / 100, 0.0, 1.0));
    if (style == 1) {
        const QVector<float> wave = waveform(path, seconds);
        if (wave.isEmpty())
            return out;
        QPainterPath line;
        for (int i = 0; i < wave.size(); i += 4) {
            const QPointF point(left + width * i / (wave.size() - 1), center - std::clamp(wave[i] * gain, -1.0, 1.0) * height / 2);
            if (i == 0)
                line.moveTo(point);
            else
                line.lineTo(point);
        }
        painter.setPen(QPen(color, std::max(1.0, pixels.height() / 270.0), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(line);
        return out;
    }
    const int bands = std::clamp(int(p("bands")), 4, 128);
    const QVector<float> levels = spectrum(path, seconds, bands);
    if (levels.isEmpty())
        return out;
    const double slot = width / bands, bar = std::max(1.0, slot * (1 - p("gap") / 100));
    const double radius = p("roundness") / 100 * bar / 2;
    painter.setPen(Qt::NoPen);
    for (int b = 0; b < bands; ++b) {
        const double level = std::clamp(levels[b] * gain, 0.0, 1.0);
        const double h = std::max(bar, level * height);
        QColor fill = color;
        // Loud bars lean to the peak color.
        const double t = std::clamp((level - 0.6) / 0.4, 0.0, 1.0);
        fill.setRgbF(color.redF() + (peak.redF() - color.redF()) * t, color.greenF() + (peak.greenF() - color.greenF()) * t,
                     color.blueF() + (peak.blueF() - color.blueF()) * t);
        painter.setBrush(fill);
        const double x = left + b * slot + (slot - bar) / 2;
        // Mirrored bars grow both ways from the line; spectrum bars grow up.
        const QRectF rect = style == 2 ? QRectF(x, center - h / 2, bar, h) : QRectF(x, center - h, bar, h);
        painter.drawRoundedRect(rect, radius, radius);
    }
    return out;
}

void add(QVector<layerfx::Pass> &passes, const Effect &e, const layerfx::Context &c)
{
    const QSize pixels = (c.frame * c.motionScale * c.scale).toSize().expandedTo(QSize(1, 1)).boundedTo(QSize(8192, 8192));
    layerfx::Pass pass;
    pass.kind = kOverlay;
    if (e.type == "fractalNoise") {
        if (e.param("opacity", c.time) <= 0 && e.param("composite", c.time) < 0.5)
            return;
        pass.image = fractalNoise(e, c, pixels);
        pass.p[0] = float(std::clamp(int(e.param("composite", c.time)), 0, 2));
    } else if (e.type == "progressBar") {
        pass.image = progressBar(e, c, pixels);
    } else if (e.type == "audiogram") {
        pass.image = audiogram(e, c, pixels);
    } else {
        return;
    }
    // The format Particles hands the renderers.
    pass.image = pass.image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    passes.append(pass);
}

}
