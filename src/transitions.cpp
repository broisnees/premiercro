#include "transitions.h"

#include "compositor.h"
#include "timelinestate.h"

#include <QCoreApplication>
#include <QHash>
#include <QMutex>
#include <QPainter>
#include <QtConcurrent/QtConcurrentMap>
#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>

namespace transitions {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

// Kinds, as the shader numbers them. 1-23 uncover the incoming clip with a
// shape; 30-37 move the pictures; 40-42 mix them; 50-57 are for 360 video.
enum Kind {
    Wipe = 1, BarnDoors, IrisRound, IrisBox, ClockWipe, IrisCross, IrisDiamond, BandWipe, CheckerWipe, CheckerBoard,
    GradientWipe, Inset, PaintSplatter, Pinwheel, RadialWipe, RandomBlocks, RandomWipe, SpiralBoxes, VenetianBlinds,
    WedgeWipe, ZigZagBlocks, PagePeel, PageTurn,
    Push = 30, Slide, BandSlide, Split, CenterSplit, Whip, CubeSpin, FlipOver,
    NonAdditive = 40, Additive, Film,
    VrIris = 50, VrGradient, VrBlocks, VrChromaLeaks, VrLightLeaks, VrLightRays, VrMobius, VrBlur
};

bool moves(int kind) { return (kind >= Push && kind <= FlipOver) || kind == PagePeel || kind == PageTurn; }

}

const QVector<Info> &all()
{
    static const QVector<Info> list{
        {"cubeSpin", QT_TRANSLATE_NOOP("Effects", "Cube Spin"), "Video Transitions/3D Motion", CubeSpin},
        {"flipOver", QT_TRANSLATE_NOOP("Effects", "Flip Over"), "Video Transitions/3D Motion", FlipOver},
        {"additive", QT_TRANSLATE_NOOP("Effects", "Additive Dissolve"), "Video Transitions/Dissolve", Additive},
        {"dissolve", QT_TRANSLATE_NOOP("Effects", "Cross Dissolve"), "Video Transitions/Dissolve", 0},
        {"dipBlack", QT_TRANSLATE_NOOP("Effects", "Dip to Black"), "Video Transitions/Dissolve", 0},
        {"dipWhite", QT_TRANSLATE_NOOP("Effects", "Dip to White"), "Video Transitions/Dissolve", 0},
        {"film", QT_TRANSLATE_NOOP("Effects", "Film Dissolve"), "Video Transitions/Dissolve", Film},
        {"morphCut", QT_TRANSLATE_NOOP("Effects", "Morph Cut"), "Video Transitions/Dissolve", 0},
        {"nonAdditive", QT_TRANSLATE_NOOP("Effects", "Non-Additive Dissolve"), "Video Transitions/Dissolve", NonAdditive},
        {"vrChromaLeaks", QT_TRANSLATE_NOOP("Effects", "VR Chroma Leaks"), "Video Transitions/Immersive Video", VrChromaLeaks},
        {"vrGradientWipe", QT_TRANSLATE_NOOP("Effects", "VR Gradient Wipe"), "Video Transitions/Immersive Video", VrGradient},
        {"vrIrisWipe", QT_TRANSLATE_NOOP("Effects", "VR Iris Wipe"), "Video Transitions/Immersive Video", VrIris},
        {"vrLightLeaks", QT_TRANSLATE_NOOP("Effects", "VR Light Leaks"), "Video Transitions/Immersive Video", VrLightLeaks},
        {"vrLightRays", QT_TRANSLATE_NOOP("Effects", "VR Light Rays"), "Video Transitions/Immersive Video", VrLightRays},
        {"vrMobiusZoom", QT_TRANSLATE_NOOP("Effects", "VR Mobius Zoom"), "Video Transitions/Immersive Video", VrMobius},
        {"vrRandomBlocks", QT_TRANSLATE_NOOP("Effects", "VR Random Blocks"), "Video Transitions/Immersive Video", VrBlocks},
        {"vrSphericalBlur", QT_TRANSLATE_NOOP("Effects", "VR Spherical Blur"), "Video Transitions/Immersive Video", VrBlur},
        {"irisBox", QT_TRANSLATE_NOOP("Effects", "Iris Box"), "Video Transitions/Iris", IrisBox},
        {"irisCross", QT_TRANSLATE_NOOP("Effects", "Iris Cross"), "Video Transitions/Iris", IrisCross},
        {"irisDiamond", QT_TRANSLATE_NOOP("Effects", "Iris Diamond"), "Video Transitions/Iris", IrisDiamond},
        {"irisRound", QT_TRANSLATE_NOOP("Effects", "Iris Round"), "Video Transitions/Iris", IrisRound},
        {"pagePeel", QT_TRANSLATE_NOOP("Effects", "Page Peel"), "Video Transitions/Page Peel", PagePeel},
        {"pageTurn", QT_TRANSLATE_NOOP("Effects", "Page Turn"), "Video Transitions/Page Peel", PageTurn},
        {"bandSlide", QT_TRANSLATE_NOOP("Effects", "Band Slide"), "Video Transitions/Slide", BandSlide},
        {"centerSplit", QT_TRANSLATE_NOOP("Effects", "Center Split"), "Video Transitions/Slide", CenterSplit},
        {"push", QT_TRANSLATE_NOOP("Effects", "Push"), "Video Transitions/Slide", Push},
        {"slide", QT_TRANSLATE_NOOP("Effects", "Slide"), "Video Transitions/Slide", Slide},
        {"split", QT_TRANSLATE_NOOP("Effects", "Split"), "Video Transitions/Slide", Split},
        {"whip", QT_TRANSLATE_NOOP("Effects", "Whip"), "Video Transitions/Slide", Whip},
        {"bandWipe", QT_TRANSLATE_NOOP("Effects", "Band Wipe"), "Video Transitions/Wipe", BandWipe},
        {"barnDoors", QT_TRANSLATE_NOOP("Effects", "Barn Doors"), "Video Transitions/Wipe", BarnDoors},
        {"checkerWipe", QT_TRANSLATE_NOOP("Effects", "Checker Wipe"), "Video Transitions/Wipe", CheckerWipe},
        {"checkerBoard", QT_TRANSLATE_NOOP("Effects", "CheckerBoard"), "Video Transitions/Wipe", CheckerBoard},
        {"clockWipe", QT_TRANSLATE_NOOP("Effects", "Clock Wipe"), "Video Transitions/Wipe", ClockWipe},
        {"gradientWipe", QT_TRANSLATE_NOOP("Effects", "Gradient Wipe"), "Video Transitions/Wipe", GradientWipe},
        {"inset", QT_TRANSLATE_NOOP("Effects", "Inset"), "Video Transitions/Wipe", Inset},
        {"paintSplatter", QT_TRANSLATE_NOOP("Effects", "Paint Splatter"), "Video Transitions/Wipe", PaintSplatter},
        {"pinwheel", QT_TRANSLATE_NOOP("Effects", "Pinwheel"), "Video Transitions/Wipe", Pinwheel},
        {"radialWipe", QT_TRANSLATE_NOOP("Effects", "Radial Wipe"), "Video Transitions/Wipe", RadialWipe},
        {"randomBlocks", QT_TRANSLATE_NOOP("Effects", "Random Blocks"), "Video Transitions/Wipe", RandomBlocks},
        {"randomWipe", QT_TRANSLATE_NOOP("Effects", "Random Wipe"), "Video Transitions/Wipe", RandomWipe},
        {"spiralBoxes", QT_TRANSLATE_NOOP("Effects", "Spiral Boxes"), "Video Transitions/Wipe", SpiralBoxes},
        {"venetianBlinds", QT_TRANSLATE_NOOP("Effects", "Venetian Blinds"), "Video Transitions/Wipe", VenetianBlinds},
        {"wedgeWipe", QT_TRANSLATE_NOOP("Effects", "Wedge Wipe"), "Video Transitions/Wipe", WedgeWipe},
        {"wipe", QT_TRANSLATE_NOOP("Effects", "Wipe"), "Video Transitions/Wipe", Wipe},
        {"zigZagBlocks", QT_TRANSLATE_NOOP("Effects", "Zig-Zag Blocks"), "Video Transitions/Wipe", ZigZagBlocks},
        {"crossZoom", QT_TRANSLATE_NOOP("Effects", "Cross Zoom"), "Video Transitions/Zoom", 0},
        // Before Wipe had a direction setting these were transitions of
        // their own; old projects still open with them.
        {"wipeLeft", QT_TRANSLATE_NOOP("Effects", "Wipe Left"), "Video Transitions/Wipe", Wipe, true, false},
        {"wipeUp", QT_TRANSLATE_NOOP("Effects", "Wipe Up"), "Video Transitions/Wipe", Wipe, true, false},
        {"wipeDown", QT_TRANSLATE_NOOP("Effects", "Wipe Down"), "Video Transitions/Wipe", Wipe, true, false},
        {"crossfade", QT_TRANSLATE_NOOP("Effects", "Constant Gain"), "Audio Transitions/Crossfade", 0, false},
        {"constantPower", QT_TRANSLATE_NOOP("Effects", "Constant Power"), "Audio Transitions/Crossfade", 0, false},
        {"exponential", QT_TRANSLATE_NOOP("Effects", "Exponential Fade"), "Audio Transitions/Crossfade", 0, false},
        {"logarithmic", QT_TRANSLATE_NOOP("Effects", "Logarithmic Fade"), "Audio Transitions/Crossfade", 0, false},
        {"sCurve", QT_TRANSLATE_NOOP("Effects", "S-Curve"), "Audio Transitions/Crossfade", 0, false},
        {"powerSCurve", QT_TRANSLATE_NOOP("Effects", "Equal Power S-Curve"), "Audio Transitions/Crossfade", 0, false}};
    return list;
}

const Info *find(const QString &type)
{
    static const QHash<QString, int> index = [] {
        QHash<QString, int> map;
        for (int i = 0; i < all().size(); ++i)
            map.insert(all()[i].type, i);
        return map;
    }();
    const auto it = index.constFind(type);
    return it == index.constEnd() ? nullptr : &all()[*it];
}

bool twoSided(const QString &type)
{
    const Info *info = find(type);
    return info && info->video && info->kind > 0;
}

// ---- Settings ----------------------------------------------------------------------

namespace {

QVariantMap number(const QString &key, const QString &label, double value, double min, double max,
                   const QString &suffix = {}, double step = 1, int decimals = 0)
{
    return {{"key", key}, {"label", label}, {"kind", "number"}, {"defaultValue", value}, {"min", min}, {"max", max},
            {"step", step}, {"decimals", decimals}, {"suffix", suffix}};
}

QVariantMap choice(const QString &key, const QString &label, const QStringList &choices, int value = 0)
{
    return {{"key", key}, {"label", label}, {"kind", "choice"}, {"defaultValue", value}, {"choices", choices}};
}

QVariantMap toggle(const QString &key, const QString &label, bool value = false)
{
    return {{"key", key}, {"label", label}, {"kind", "bool"}, {"defaultValue", value}};
}

QVariantMap color(const QString &key, const QString &label, const QString &value)
{
    return {{"key", key}, {"label", label}, {"kind", "color"}, {"defaultValue", value}};
}

QStringList corners() { return {tr("From Top Left"), tr("From Top Right"), tr("From Bottom Left"), tr("From Bottom Right")}; }
QStringList sides() { return {tr("From Right"), tr("From Left"), tr("From Bottom"), tr("From Top")}; }
QStringList axes() { return {tr("Horizontal"), tr("Vertical")}; }

// Border Width, Border Color, Reverse and Anti-aliasing Quality, which
// every shape transition has in Premiere.
QVariantList edgeSettings()
{
    return {number("border", tr("Border Width"), 0, 0, 200, " px"), color("borderColor", tr("Border Color"), "#000000"),
            toggle("reverse", tr("Reverse")),
            choice("antiAliasing", tr("Anti-aliasing Quality"), {tr("Off"), tr("Low"), tr("Medium"), tr("High")}, 1)};
}

QVariantList centerSettings()
{
    return {number("centerX", tr("Center X"), 50, 0, 100, "%"), number("centerY", tr("Center Y"), 50, 0, 100, "%")};
}

}

QVariantList settingsFor(const QString &type)
{
    const Info *info = find(type);
    if (!info || !info->video || info->kind == 0)
        return {};
    const QVariantMap reverse = toggle("reverse", tr("Reverse"));
    switch (info->kind) {
    case Wipe:
        if (type != "wipe")
            return edgeSettings();
        return QVariantList{choice("direction", tr("Direction"),
                                   {tr("Left to Right"), tr("Right to Left"), tr("Top to Bottom"), tr("Bottom to Top"),
                                    tr("Top Left to Bottom Right"), tr("Top Right to Bottom Left"),
                                    tr("Bottom Left to Top Right"), tr("Bottom Right to Top Left")})}
               + edgeSettings();
    case BarnDoors: return QVariantList{choice("direction", tr("Direction"), {tr("Vertical"), tr("Horizontal")})} + edgeSettings();
    case IrisRound: case IrisBox: case IrisCross: case IrisDiamond: case ClockWipe: case WedgeWipe:
        return centerSettings() + edgeSettings();
    case Pinwheel: return QVariantList{number("wedges", tr("Wedges"), 8, 1, 32)} + centerSettings() + edgeSettings();
    case BandWipe: return QVariantList{number("bands", tr("Bands"), 7, 1, 64), choice("direction", tr("Direction"), axes())} + edgeSettings();
    case VenetianBlinds: return QVariantList{number("bands", tr("Bands"), 8, 1, 64), choice("direction", tr("Direction"), axes())} + edgeSettings();
    case CheckerWipe: case CheckerBoard:
        return QVariantList{number("slicesX", tr("Horizontal Slices"), 8, 1, 64), number("slicesY", tr("Vertical Slices"), 8, 1, 64)}
               + edgeSettings();
    case RandomBlocks: case SpiralBoxes: case ZigZagBlocks:
        return QVariantList{number("wide", tr("Wide"), type == "randomBlocks" ? 16 : 10, 1, 100),
                            number("high", tr("High"), type == "randomBlocks" ? 10 : 6, 1, 100)} + edgeSettings();
    case RandomWipe:
        return QVariantList{number("wide", tr("Wide"), 16, 1, 100), number("high", tr("High"), 10, 1, 100),
                            choice("direction", tr("Direction"),
                                   {tr("Top to Bottom"), tr("Bottom to Top"), tr("Left to Right"), tr("Right to Left")})}
               + edgeSettings();
    case Inset: case RadialWipe: return QVariantList{choice("direction", tr("Start"), corners())} + edgeSettings();
    case PaintSplatter: return edgeSettings();
    case GradientWipe:
        return {{QVariantMap{{"key", "gradient"}, {"label", tr("Gradient Image")}, {"kind", "file"}, {"defaultValue", ""}}},
                number("softness", tr("Softness"), 10, 0, 100, "%"), reverse};
    case PagePeel: case PageTurn:
        return {choice("direction", tr("Start"), corners()), reverse,
                choice("antiAliasing", tr("Anti-aliasing Quality"), {tr("Off"), tr("Low"), tr("Medium"), tr("High")}, 1)};
    case Push: case Slide: case Whip: case CubeSpin: return {choice("direction", tr("Direction"), sides()), reverse};
    case BandSlide: return {number("bands", tr("Bands"), 7, 1, 64), choice("direction", tr("Direction"), axes()), reverse};
    case Split: return {choice("direction", tr("Direction"), axes())};
    case FlipOver:
        return {choice("direction", tr("Direction"), axes()), number("bands", tr("Bands"), 1, 1, 32),
                color("fill", tr("Fill Color"), "#808080"), reverse};
    case VrIris: return centerSettings() + QVariantList{number("feather", tr("Feather"), 10, 0, 90, "°")};
    case VrGradient: return {number("softness", tr("Transition Softness"), 20, 0, 100, "%"), toggle("invert", tr("Invert Gradient"))};
    case VrBlocks:
        return {number("wide", tr("Blocks Wide"), 24, 1, 200), number("high", tr("Blocks High"), 12, 1, 100),
                number("feather", tr("Feather"), 30, 0, 100, "%")};
    case VrChromaLeaks: case VrLightLeaks: return {number("amount", tr("Amount"), 100, 0, 200, "%")};
    case VrLightRays:
        return centerSettings() + QVariantList{number("amount", tr("Amount"), 100, 0, 200, "%"), number("rays", tr("Rays"), 12, 1, 64)};
    case VrMobius: return centerSettings() + QVariantList{number("twist", tr("Twist"), 90, -720, 720, "°")};
    case VrBlur: return {number("blur", tr("Blur Intensity"), 50, 0, 100)};
    default: return {};
    }
}

QVariant settingValue(const QString &type, const QVariantMap &settings, const QString &key)
{
    if (settings.contains(key))
        return settings.value(key);
    for (const QVariant &entry : settingsFor(type)) {
        const QVariantMap map = entry.toMap();
        if (map.value("key").toString() == key)
            return map.value("defaultValue");
    }
    return {};
}

namespace {

// Gradient Wipe pictures, loaded once per file.
QImage gradientImage(const QString &path)
{
    static QMutex mutex;
    static QHash<QString, QImage> cache;
    if (path.isEmpty())
        return {};
    QMutexLocker lock(&mutex);
    auto it = cache.find(path);
    if (it == cache.end()) {
        QImage image(path);
        if (!image.isNull())
            image = image.convertToFormat(QImage::Format_Grayscale8).convertToFormat(QImage::Format_RGBA8888);
        if (cache.size() > 16)
            cache.clear();
        it = cache.insert(path, image);
    }
    return *it;
}

}

double audioFadeGain(const QString &type, double t, bool incoming)
{
    t = std::clamp(incoming ? t : 1 - t, 0.0, 1.0);
    if (type == "constantPower")
        return std::sin(t * M_PI / 2);
    if (type == "exponential")
        return t * t; // slow start: the old Exponential Fade
    if (type == "logarithmic")
        return std::log10(1 + 9 * t); // fast start, the ear's curve reversed
    if (type == "sCurve")
        return 0.5 - 0.5 * std::cos(t * M_PI); // halves sum to one: constant gain, eased ends
    if (type == "powerSCurve")
        return std::sin(M_PI / 2 * (t * t * (3 - 2 * t))); // squares sum to one: constant power, eased ends
    return t;
}

double shapedProgress(const QVariantMap &settings, double t)
{
    const double start = qBound(0.0, settings.value("start", 0.0).toDouble() / 100, 1.0);
    const double end = qBound(0.0, settings.value("end", 100.0).toDouble() / 100, 1.0);
    return start + (end - start) * qBound(0.0, t, 1.0);
}

Params paramsFor(const QString &type, const QVariantMap &settings, double progress)
{
    Params p;
    const Info *info = find(type);
    p.kind = info ? info->kind : 0;
    p.progress = shapedProgress(settings, progress);
    auto value = [&](const char *key) { return settingValue(type, settings, key); };
    p.reverse = value("reverse").toBool();
    // Anti-aliasing Quality: Off, Low, Medium, High soften the edge over
    // that many output pixels.
    const QVariant quality = value("antiAliasing");
    p.antiAlias = quality.isValid() ? qBound(0, quality.toInt(), 3) : 1;
    p.border = qMax(0.0, value("border").toDouble());
    p.borderColor = QColor(value("borderColor").toString());
    if (!p.borderColor.isValid())
        p.borderColor = Qt::black;
    p.direction = value("direction").toInt();
    if (type == "wipeLeft") p.direction = 1;
    else if (type == "wipeUp") p.direction = 3;
    else if (type == "wipeDown") p.direction = 2;
    if (value("centerX").isValid())
        p.center = QPointF(value("centerX").toDouble() / 100, value("centerY").toDouble() / 100);
    switch (p.kind) {
    case BandWipe: case VenetianBlinds: case BandSlide: case FlipOver: p.a = value("bands").toDouble(); break;
    case Pinwheel: p.a = value("wedges").toDouble(); break;
    case CheckerWipe: case CheckerBoard: p.a = value("slicesX").toDouble(); p.b = value("slicesY").toDouble(); break;
    case RandomBlocks: case RandomWipe: case SpiralBoxes: case ZigZagBlocks:
        p.a = value("wide").toDouble(); p.b = value("high").toDouble(); break;
    case GradientWipe:
        p.a = value("softness").toDouble() / 100;
        p.gradient = gradientImage(value("gradient").toString());
        break;
    case VrIris: p.a = value("feather").toDouble(); break;
    case VrGradient: p.a = value("softness").toDouble() / 100; p.b = value("invert").toBool() ? 1 : 0; break;
    case VrBlocks: p.a = value("wide").toDouble(); p.b = value("high").toDouble(); p.c = value("feather").toDouble() / 100; break;
    case VrChromaLeaks: case VrLightLeaks: p.a = value("amount").toDouble() / 100; break;
    case VrLightRays: p.a = value("amount").toDouble() / 100; p.b = value("rays").toDouble(); break;
    case VrMobius: p.a = value("twist").toDouble(); break;
    case VrBlur: p.a = value("blur").toDouble(); break;
    default: break;
    }
    if (p.kind == FlipOver) {
        p.fill = QColor(value("fill").toString());
        if (!p.fill.isValid())
            p.fill = QColor(128, 128, 128);
    }
    return p;
}

Packed pack(const Params &p, QSizeF sequence, QSizeF output)
{
    Packed u{};
    auto put = [&](int slot, double x, double y = 0, double z = 0, double w = 0) {
        u[slot * 4] = float(x);
        u[slot * 4 + 1] = float(y);
        u[slot * 4 + 2] = float(z);
        u[slot * 4 + 3] = float(w);
    };
    const double pixels = output.width() / qMax(1.0, sequence.width());
    // The direction as flips and a turn of the frame; see toCanonical().
    bool transpose = false, flipX = false, flipY = false;
    const int d = p.direction;
    switch (p.kind) {
    case BarnDoors: case BandWipe: case VenetianBlinds: case BandSlide: case Split: case FlipOver:
        transpose = d == 1;
        break;
    case Inset: case RadialWipe: case PagePeel: case PageTurn:
        flipX = d == 1 || d == 3;
        flipY = d == 2 || d == 3;
        break;
    case Push: case Slide: case Whip: case CubeSpin:
        flipX = d == 1;
        transpose = d >= 2;
        flipY = d == 3;
        break;
    case RandomWipe:
        flipY = d == 1;
        transpose = d >= 2;
        flipX = d == 3;
        break;
    default:
        break;
    }
    if (p.reverse && moves(p.kind)) {
        // Reverse runs a moving transition the other way.
        if (transpose)
            flipY = !flipY;
        else
            flipX = !flipX;
    }
    double a = p.a, b = p.b, c = p.c;
    if (p.kind == VrBlur)
        a = p.a / 100 * 0.04 * output.width();
    put(0, p.kind, p.progress, p.reverse ? 1 : 0, p.antiAlias);
    put(1, a, b, c, p.border * pixels);
    put(2, p.borderColor.redF(), p.borderColor.greenF(), p.borderColor.blueF(), p.borderColor.alphaF());
    put(3, transpose ? 1 : 0, flipX ? 1 : 0, flipY ? 1 : 0, d);
    put(4, p.center.x(), p.center.y(), p.gradient.isNull() ? 0 : 1, 0);
    put(5, p.fill.redF(), p.fill.greenF(), p.fill.blueF(), p.fill.alphaF());
    put(6, output.width(), output.height(), 0, 0);
    return u;
}

// ---- The software path --------------------------------------------------------------
//
// shaders/transition.frag line for line, on a few GLSL-like helpers, so the
// two renderers stay in step.

namespace {

struct vec2 {
    float x = 0, y = 0;
    vec2() = default;
    vec2(float a, float b) : x(a), y(b) {}
    explicit vec2(float a) : x(a), y(a) {}
    vec2 yx() const { return {y, x}; }
};
struct vec3 {
    float x = 0, y = 0, z = 0;
    vec3() = default;
    vec3(float a, float b, float c) : x(a), y(b), z(c) {}
    explicit vec3(float a) : x(a), y(a), z(a) {}
};
struct vec4 {
    float x = 0, y = 0, z = 0, w = 0; // r, g, b, a
    vec4() = default;
    vec4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
    vec4(vec3 c, float d) : x(c.x), y(c.y), z(c.z), w(d) {}
    explicit vec4(float a) : x(a), y(a), z(a), w(a) {}
    vec3 rgb() const { return {x, y, z}; }
};

inline vec2 operator+(vec2 a, vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline vec2 operator-(vec2 a, vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline vec2 operator*(vec2 a, vec2 b) { return {a.x * b.x, a.y * b.y}; }
inline vec2 operator/(vec2 a, vec2 b) { return {a.x / b.x, a.y / b.y}; }
inline vec2 operator*(vec2 a, float s) { return {a.x * s, a.y * s}; }
inline vec2 operator*(float s, vec2 a) { return {a.x * s, a.y * s}; }
inline vec2 operator+(vec2 a, float s) { return {a.x + s, a.y + s}; }
inline vec2 operator-(vec2 a, float s) { return {a.x - s, a.y - s}; }
inline vec2 operator-(float s, vec2 a) { return {s - a.x, s - a.y}; }
inline vec3 operator+(vec3 a, vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline vec3 operator-(vec3 a, vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline vec3 operator*(vec3 a, vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline vec3 operator*(vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline vec3 operator*(float s, vec3 a) { return a * s; }
inline vec3 operator/(vec3 a, float s) { return {a.x / s, a.y / s, a.z / s}; }
inline vec3 operator+(vec3 a, float s) { return {a.x + s, a.y + s, a.z + s}; }
inline vec4 operator+(vec4 a, vec4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
inline vec4 operator*(vec4 a, vec4 b) { return {a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w}; }
inline vec4 operator*(vec4 a, float s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
inline vec4 operator/(vec4 a, float s) { return {a.x / s, a.y / s, a.z / s, a.w / s}; }

inline float dot(vec2 a, vec2 b) { return a.x * b.x + a.y * b.y; }
inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(vec2 a) { return std::sqrt(dot(a, a)); }
inline vec3 normalize(vec3 a) { return a / std::sqrt(dot(a, a)); }
inline vec2 normalize(vec2 a) { return a * (1.0f / length(a)); }
inline vec3 cross(vec3 a, vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float clamp(float v, float lo, float hi) { return std::min(std::max(v, lo), hi); }
inline vec2 clamp(vec2 v, vec2 lo, vec2 hi) { return {clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y)}; }
inline vec3 clamp(vec3 v, float lo, float hi) { return {clamp(v.x, lo, hi), clamp(v.y, lo, hi), clamp(v.z, lo, hi)}; }
inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline vec3 mix(vec3 a, vec3 b, float t) { return a + (b - a) * t; }
inline vec3 mix(vec3 a, vec3 b, vec3 t) { return a + (b - a) * t; }
inline vec4 mix(vec4 a, vec4 b, float t) { return {mix(a.x, b.x, t), mix(a.y, b.y, t), mix(a.z, b.z, t), mix(a.w, b.w, t)}; }
inline float fract(float v) { return v - std::floor(v); }
inline vec3 fract(vec3 v) { return {fract(v.x), fract(v.y), fract(v.z)}; }
inline float mod(float a, float b) { return a - b * std::floor(a / b); }
inline vec2 floor(vec2 v) { return {std::floor(v.x), std::floor(v.y)}; }
inline vec2 abs(vec2 v) { return {std::fabs(v.x), std::fabs(v.y)}; }
inline vec3 abs(vec3 v) { return {std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)}; }
inline vec2 max(vec2 a, vec2 b) { return {std::max(a.x, b.x), std::max(a.y, b.y)}; }
inline vec2 min(vec2 a, vec2 b) { return {std::min(a.x, b.x), std::min(a.y, b.y)}; }
inline vec4 max(vec4 a, vec4 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w)}; }
inline vec4 min(vec4 a, vec4 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), std::min(a.w, b.w)}; }
inline vec3 min(vec3 a, vec3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
inline vec3 pow(vec3 a, float e) { return {std::pow(a.x, e), std::pow(a.y, e), std::pow(a.z, e)}; }
inline float sign(float v) { return v > 0 ? 1.0f : v < 0 ? -1.0f : 0.0f; }
inline float smoothstep(float e0, float e1, float x)
{
    const float t = clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

constexpr float PI = 3.14159265359f;
constexpr float BIG = 100000.0f;

// A premultiplied picture read like a GPU texture: bilinear, clamped to
// its edge.
struct Picture {
    const uchar *bits = nullptr;
    qsizetype stride = 0;
    int width = 0, height = 0;
    explicit Picture(const QImage &image)
        : bits(image.constBits()), stride(image.bytesPerLine()), width(image.width()), height(image.height()) {}
    vec4 texel(int x, int y) const
    {
        const QRgb c = reinterpret_cast<const QRgb *>(bits + stride * y)[x];
        return {qRed(c) / 255.0f, qGreen(c) / 255.0f, qBlue(c) / 255.0f, qAlpha(c) / 255.0f};
    }
    vec4 sample(vec2 p) const
    {
        if (!bits || width <= 0 || height <= 0)
            return vec4(0.0f);
        const float fx = p.x * width - 0.5f, fy = p.y * height - 0.5f;
        const float x0f = std::floor(fx), y0f = std::floor(fy);
        const float ax = fx - x0f, ay = fy - y0f;
        const int x0 = std::clamp(int(x0f), 0, width - 1), x1 = std::clamp(int(x0f) + 1, 0, width - 1);
        const int y0 = std::clamp(int(y0f), 0, height - 1), y1 = std::clamp(int(y0f) + 1, 0, height - 1);
        return mix(mix(texel(x0, y0), texel(x1, y0), ax), mix(texel(x0, y1), texel(x1, y1), ax), ay);
    }
};

struct Shader {
    const Packed &u;
    Picture t0, t1, t2;
    vec4 timing, shape, borderColor, direction, center, fill, frame;

    Shader(const Packed &packed, const QImage &a, const QImage &b, const QImage &g)
        : u(packed), t0(a), t1(b), t2(g)
    {
        auto slot = [&](int i) { return vec4(u[i * 4], u[i * 4 + 1], u[i * 4 + 2], u[i * 4 + 3]); };
        timing = slot(0);
        shape = slot(1);
        borderColor = slot(2);
        direction = slot(3);
        center = slot(4);
        fill = slot(5);
        frame = slot(6);
    }

    vec2 frameSize() const { return {frame.x, frame.y}; }

    vec4 pictureA(vec2 p) const
    {
        if (p.x < 0 || p.y < 0 || p.x > 1 || p.y > 1)
            return vec4(0.0f);
        return t0.sample(p);
    }
    vec4 pictureB(vec2 p) const
    {
        if (p.x < 0 || p.y < 0 || p.x > 1 || p.y > 1)
            return vec4(0.0f);
        return t1.sample(p);
    }
    static float luma(vec3 c) { return dot(c, vec3(0.2126f, 0.7152f, 0.0722f)); }
    float gradientAt(vec2 p) const { return luma(t2.sample(p).rgb()); }

    static float hash(vec2 p)
    {
        vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031f);
        p3 = p3 + dot(p3, vec3(p3.y, p3.z, p3.x) + 33.33f);
        return fract((p3.x + p3.y) * p3.z);
    }

    vec2 toCanonical(vec2 p) const
    {
        if (direction.y > 0.5f) p.x = 1 - p.x;
        if (direction.z > 0.5f) p.y = 1 - p.y;
        if (direction.x > 0.5f) p = p.yx();
        return p;
    }
    vec2 fromCanonical(vec2 c) const
    {
        if (direction.x > 0.5f) c = c.yx();
        if (direction.z > 0.5f) c.y = 1 - c.y;
        if (direction.y > 0.5f) c.x = 1 - c.x;
        return c;
    }
    vec2 canonicalSize() const { return direction.x > 0.5f ? vec2(frame.y, frame.x) : vec2(frame.x, frame.y); }
    vec4 canonicalA(vec2 c) const { return pictureA(fromCanonical(c)); }
    vec4 canonicalB(vec2 c) const { return pictureB(fromCanonical(c)); }

    static float arcDistance(float r, float angle) { return angle < PI * 0.5f ? r * std::sin(angle) : r; }
    static float boxDistance(vec2 q, vec2 extent)
    {
        const vec2 d = abs(q) - extent;
        return length(max(d, vec2(0.0f))) + std::min(std::max(d.x, d.y), 0.0f);
    }

    static float cellOrder(int kind, float i, float j, float cols, float rows)
    {
        if (kind == 16)
            return hash(vec2(i, j) + 0.5f);
        if (kind == 17)
            return j / rows * 0.7f + hash(vec2(i, j) + 0.5f) * 0.3f;
        if (kind == 21) {
            const float index = j * cols + (mod(j, 2.0f) < 0.5f ? i : cols - 1 - i);
            return (index + 0.5f) / (cols * rows);
        }
        const float k = std::min(std::min(i, j), std::min(cols - 1 - i, rows - 1 - j));
        const float before = cols * rows - (cols - 2 * k) * (rows - 2 * k);
        const float w = cols - 2 * k, h = rows - 2 * k;
        const float x = i - k, y = j - k;
        float along;
        if (h < 1.5f) along = x;
        else if (w < 1.5f) along = y;
        else if (y < 0.5f) along = x;
        else if (x > w - 1.5f) along = (w - 1) + y;
        else if (y > h - 1.5f) along = (w - 1) + (h - 1) + (w - 1 - x);
        else along = 2 * (w - 1) + (h - 1) + (h - 1 - y);
        return (before + along + 0.5f) / (cols * rows);
    }

    float maskDistance(int kind, vec2 p, float t) const
    {
        const vec2 size = frameSize();
        const vec2 P = p * size;
        const vec2 C = vec2(center.x, center.y) * size;
        const vec2 reach = max(C, size - C);
        if (kind == 1) {
            const int index = int(direction.w + 0.5f);
            const float r = 0.7071068f;
            const vec2 u = index == 0 ? vec2(1, 0) : index == 1 ? vec2(-1, 0) : index == 2 ? vec2(0, 1)
                         : index == 3 ? vec2(0, -1) : index == 4 ? vec2(r, r) : index == 5 ? vec2(-r, r)
                         : index == 6 ? vec2(r, -r) : vec2(-r, -r);
            const float s0 = 0, s1 = dot(vec2(size.x, 0), u), s2 = dot(vec2(0, size.y), u), s3 = dot(size, u);
            const float lo = std::min(std::min(s0, s1), std::min(s2, s3)), hi = std::max(std::max(s0, s1), std::max(s2, s3));
            return dot(P, u) - (lo + t * (hi - lo));
        }
        if (kind == 3)
            return length(P - C) - t * length(reach);
        if (kind == 4)
            return boxDistance(P - C, reach * t);
        if (kind == 6) {
            const vec2 arm = reach * std::min(2 * t, 1.0f), thick = reach * (t * t);
            return std::min(boxDistance(P - C, vec2(arm.x, thick.y)), boxDistance(P - C, vec2(thick.x, arm.y)));
        }
        if (kind == 7) {
            const vec2 h = max(reach * (2 * t), vec2(0.001f));
            const vec2 q = abs(P - C);
            return (q.x / h.x + q.y / h.y - 1) * (h.x * h.y / length(h));
        }
        if (kind == 5 || kind == 14 || kind == 20) {
            const vec2 v = P - C;
            const float r = length(v);
            float a = std::atan2(v.x, -v.y);
            if (kind == 20) {
                const float diff = std::fabs(a) - t * PI;
                return sign(diff) * arcDistance(r, std::fabs(diff));
            }
            a = a < 0 ? a + 2 * PI : a;
            const float segment = kind == 14 ? 2 * PI / std::max(shape.x, 1.0f) : 2 * PI;
            const float local = mod(a, segment);
            const float sweep = t * segment;
            if (local <= sweep)
                return -arcDistance(r, std::min(local, sweep - local));
            return arcDistance(r, std::min(local - sweep, segment - local));
        }

        const vec2 cs = canonicalSize();
        const vec2 c = toCanonical(p);
        const vec2 Q = c * cs;
        if (kind == 2)
            return std::fabs(Q.x - cs.x * 0.5f) - t * cs.x * 0.5f;
        if (kind == 15) {
            const float diff = std::atan2(Q.y, std::max(Q.x, 0.0001f)) - t * PI * 0.5f;
            return sign(diff) * arcDistance(length(Q), std::fabs(diff));
        }
        if (kind == 12) {
            const vec2 q = Q - cs * t;
            return length(max(q, vec2(0.0f))) + std::min(std::max(q.x, q.y), 0.0f);
        }
        if (kind == 8) {
            const float band = std::floor(c.y * std::max(shape.x, 1.0f));
            return mod(band, 2.0f) < 0.5f ? Q.x - t * cs.x : (cs.x - Q.x) - t * cs.x;
        }
        if (kind == 19) {
            const float bandHeight = cs.y / std::max(shape.x, 1.0f);
            return mod(Q.y, bandHeight) - t * (bandHeight + 2) + 1;
        }
        if (kind == 9 || kind == 10) {
            const vec2 slices = max(vec2(shape.x, shape.y), vec2(1.0f));
            const vec2 cell = cs / slices;
            const vec2 index = min(floor(Q / cell), slices - 1.0f);
            const float parity = mod(index.x + index.y, 2.0f);
            const vec2 local = Q - index * cell;
            const float share = clamp(2 * t - parity, 0.0f, 1.0f);
            if (kind == 9)
                return local.x - (2 * t - parity) * cell.x;
            return boxDistance(local - cell * 0.5f, (cell * 0.5f + 4.0f) * share);
        }
        if (kind == 16 || kind == 17 || kind == 18 || kind == 21) {
            const vec2 grid = max(floor(vec2(shape.x, shape.y) + 0.5f), vec2(1.0f));
            const vec2 cell = cs / grid;
            const vec2 index = clamp(floor(Q / cell), vec2(0.0f), grid - 1.0f);
            const bool shown = cellOrder(kind, index.x, index.y, grid.x, grid.y) < t;
            float nearest = BIG;
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) {
                    const vec2 other = index + vec2(float(di), float(dj));
                    if ((di == 0 && dj == 0) || other.x < 0 || other.y < 0 || other.x > grid.x - 1 || other.y > grid.y - 1)
                        continue;
                    if ((cellOrder(kind, other.x, other.y, grid.x, grid.y) < t) != shown)
                        nearest = std::min(nearest, boxDistance(Q - (other + 0.5f) * cell, cell * 0.5f));
                }
            return shown ? -nearest : nearest;
        }
        if (kind == 13) {
            float best = BIG;
            const float diagonal = length(cs);
            for (int k = 0; k < 24; ++k) {
                const float fk = float(k);
                const vec2 at = vec2(hash(vec2(fk, 1.5f)), hash(vec2(fk, 7.25f))) * cs;
                const float start = hash(vec2(fk, 13.75f)) * 0.55f;
                const float grow = clamp((t - start) / (1 - start), 0.0f, 1.0f);
                const float radius = std::pow(grow, 3.0f) * diagonal * 0.7f;
                const vec2 v = Q - at;
                const float a = std::atan2(v.y, v.x);
                const float phase = hash(vec2(fk, 3.5f)) * 6.2831853f;
                const float ragged = 1 + 0.09f * (std::sin(5 * a + phase) + std::sin(9 * a + 2 * phase));
                best = std::min(best, length(v) - radius * ragged);
            }
            return best;
        }
        return -BIG;
    }

    static float coverAt(float pixels, float aa)
    {
        return aa > 0 ? clamp(0.5f + pixels / aa, 0.0f, 1.0f) : (pixels >= 0 ? 1.0f : 0.0f);
    }

    vec4 page(int kind, vec2 p, float t) const
    {
        const vec2 cs = canonicalSize();
        const vec2 c = toCanonical(p);
        const float aspect = cs.x / cs.y;
        const vec2 P(c.x * aspect, c.y);
        const vec2 n = normalize(vec2(aspect, 1));
        const float R = 0.12f;
        const float reach = t * (length(vec2(aspect, 1)) + R + 4 / cs.y);
        const float x = dot(P, n);
        const float start = x + std::max(-P.x / n.x, -P.y / n.y);
        const float aa = timing.w;
        const float rim = coverAt((x - (reach - R)) * cs.y, aa);
        const float theta = std::asin(clamp((reach - x) / R, 0.0f, 1.0f));
        vec4 color = canonicalB(c);
        const float lower = x >= reach ? x : reach - R * theta;
        vec2 q = P + n * (lower - x);
        float cover = x >= reach ? 1.0f : rim * coverAt((lower - start) * cs.y, aa);
        color = mix(color, canonicalA(vec2(q.x / aspect, q.y)) * vec4(vec3(0.7f + 0.3f * std::cos(theta)), 1), cover);
        const float upper = x >= reach ? 2 * reach - PI * R - x : reach - R * (PI - theta);
        q = P + n * (upper - x);
        cover = rim * coverAt((upper - start) * cs.y, aa);
        const float shade = x >= reach ? 0.0f : std::sin(theta);
        const vec4 back = kind == 22 ? vec4(vec3(mix(0.93f, 0.68f, shade)), 1)
                                     : canonicalA(vec2(q.x / aspect, q.y)) * vec4(vec3(mix(0.92f, 0.7f, shade)), 1);
        return mix(color, back, cover);
    }

    vec4 pushAt(vec2 c, float t) const
    {
        const float x = c.x + t;
        return x < 1 ? canonicalA(vec2(x, c.y)) : canonicalB(vec2(x - 1, c.y));
    }

    vec4 motion(int kind, vec2 p, float t) const
    {
        const vec2 c = toCanonical(p);
        const vec2 cs = canonicalSize();
        if (kind == 30)
            return pushAt(c, t);
        if (kind == 31)
            return c.x >= 1 - t ? canonicalB(vec2(c.x - 1 + t, c.y)) : canonicalA(c);
        if (kind == 32) {
            const bool fromLeft = mod(std::floor(c.y * std::max(shape.x, 1.0f)), 2.0f) > 0.5f;
            if (fromLeft)
                return c.x <= t ? canonicalB(vec2(c.x + 1 - t, c.y)) : canonicalA(c);
            return c.x >= 1 - t ? canonicalB(vec2(c.x - 1 + t, c.y)) : canonicalA(c);
        }
        if (kind == 33) {
            if (c.x < 0.5f - t * 0.5f) return canonicalA(vec2(c.x + t * 0.5f, c.y));
            if (c.x > 0.5f + t * 0.5f) return canonicalA(vec2(c.x - t * 0.5f, c.y));
            return canonicalB(c);
        }
        if (kind == 34) {
            const vec2 shift = vec2(c.x < 0.5f ? -0.5f : 0.5f, c.y < 0.5f ? -0.5f : 0.5f) * t;
            const vec2 from = c - shift;
            if ((from.x < 0.5f) == (c.x < 0.5f) && (from.y < 0.5f) == (c.y < 0.5f))
                return canonicalA(from);
            return canonicalB(c);
        }
        if (kind == 35) {
            const float eased = t * t * (3 - 2 * t);
            const float smear = 0.18f * 6 * t * (1 - t);
            vec4 sum(0.0f);
            for (int k = 0; k < 13; ++k) {
                const float x = clamp(c.x + smear * (float(k) / 12 - 0.5f), 0.0f, 1.0f);
                sum = sum + pushAt(vec2(x, c.y), eased);
            }
            return sum / 13.0f;
        }
        const float aspect = cs.x / cs.y;
        const float distance = 2.5f;
        const vec3 eye(0, 0, -distance);
        const vec3 ray((c.x - 0.5f) * aspect, c.y - 0.5f, distance);
        if (kind == 36) {
            const float h = aspect * 0.5f;
            const float angle = t * PI * 0.5f;
            const float ca = std::cos(angle), sa = std::sin(angle);
            const vec3 o = eye - vec3(0, 0, h * (ca + sa));
            const vec3 lo(o.x * ca - o.z * sa, o.y, o.x * sa + o.z * ca);
            const vec3 ld(ray.x * ca - ray.z * sa, ray.y, ray.x * sa + ray.z * ca);
            float best = BIG;
            vec4 color(0.0f);
            if (std::fabs(ld.z) > 0.00001f) {
                const float s = (-h - lo.z) / ld.z;
                const vec3 hit = lo + ld * s;
                if (s > 0 && std::fabs(hit.x) <= h && std::fabs(hit.y) <= 0.5f) {
                    best = s;
                    color = canonicalA(vec2((hit.x + h) / aspect, hit.y + 0.5f)) * vec4(vec3(1 - 0.3f * sa), 1);
                }
            }
            if (std::fabs(ld.x) > 0.00001f) {
                const float s = (h - lo.x) / ld.x;
                const vec3 hit = lo + ld * s;
                if (s > 0 && s < best && std::fabs(hit.z) <= h && std::fabs(hit.y) <= 0.5f)
                    color = canonicalB(vec2((hit.z + h) / aspect, hit.y + 0.5f)) * vec4(vec3(1 - 0.3f * ca), 1);
            }
            return color;
        }
        const float bands = std::max(std::floor(shape.x + 0.5f), 1.0f);
        const float angle = t * PI;
        const bool back = angle > PI * 0.5f;
        const float turn = back ? angle - PI : angle;
        const float ct = std::cos(turn), st = std::sin(turn);
        const vec3 normal(-st, 0, ct);
        const float halfWidth = aspect / (2 * bands);
        const float own = clamp(std::floor(c.x * bands), 0.0f, bands - 1);
        float best = BIG;
        vec4 color(fill.rgb() * fill.w, fill.w);
        for (int k = -1; k <= 1; ++k) {
            const float band = own + float(k);
            if (band < 0 || band > bands - 1)
                continue;
            const float middle = ((band + 0.5f) / bands - 0.5f) * aspect;
            const float facing = dot(normal, ray);
            if (std::fabs(facing) < 0.00001f)
                continue;
            const float s = dot(normal, vec3(middle, 0, distance)) / facing;
            const vec3 hit = eye + ray * s;
            const float u = (hit.x - middle) * ct + hit.z * st;
            if (s > 0 && s < best && std::fabs(u) <= halfWidth && std::fabs(hit.y) <= 0.5f) {
                best = s;
                const vec2 at((middle + u) / aspect + 0.5f, hit.y + 0.5f);
                color = back ? canonicalB(at) : canonicalA(at);
            }
        }
        return color;
    }

    static vec3 sphereAt(vec2 p)
    {
        const float lon = (p.x - 0.5f) * 2 * PI, lat = (0.5f - p.y) * PI;
        return {std::cos(lat) * std::sin(lon), std::sin(lat), std::cos(lat) * std::cos(lon)};
    }
    static vec2 equirectAt(vec3 d)
    {
        return {std::atan2(d.x, d.z) / (2 * PI) + 0.5f, 0.5f - std::asin(clamp(d.y, -1.0f, 1.0f)) / PI};
    }
    vec4 wrapA(vec2 p) const { return pictureA(vec2(fract(p.x), clamp(p.y, 0.0f, 1.0f))); }
    vec4 wrapB(vec2 p) const { return pictureB(vec2(fract(p.x), clamp(p.y, 0.0f, 1.0f))); }
    static vec3 hue(float h)
    {
        return clamp(abs(fract(vec3(h) + vec3(0, 2.0f / 3, 1.0f / 3)) * 6.0f + -3.0f) + -1.0f, 0.0f, 1.0f);
    }
    static vec4 addLight(vec4 base, vec3 light)
    {
        const vec3 rgb = min(base.rgb() + light, vec3(1.0f));
        return vec4(rgb, std::max(base.w, std::max(rgb.x, std::max(rgb.y, rgb.z))));
    }
    vec2 mobius(vec3 d, vec3 middle, float apart, float s, float way) const
    {
        const float zoom = 1 + 4 * s * s;
        const float twist = way * shape.x * PI / 180 * s;
        if (apart <= 0.0001f)
            return equirectAt(middle);
        vec3 side = normalize(d - middle * std::cos(apart));
        side = side * std::cos(twist) + cross(middle, side) * std::sin(twist);
        const float a = apart / zoom;
        return equirectAt(middle * std::cos(a) + side * std::sin(a));
    }

    vec4 immersive(int kind, vec2 p, float t) const
    {
        const vec3 d = sphereAt(p);
        const vec3 middle = sphereAt(vec2(center.x, center.y));
        const float apart = std::acos(clamp(dot(d, middle), -1.0f, 1.0f));
        const float blend = smoothstep(0.25f, 0.75f, t);
        if (kind == 50) {
            const float feather = shape.x * PI / 180;
            const float edge = t * (PI + feather);
            const float cover = feather > 0 ? clamp((edge - apart) / feather, 0.0f, 1.0f) : (apart < edge ? 1.0f : 0.0f);
            return mix(pictureA(p), pictureB(p), cover);
        }
        if (kind == 51) {
            const vec4 a = pictureA(p);
            float g = a.w > 0 ? luma(a.rgb() / a.w) : 0;
            if (shape.y > 0.5f) g = 1 - g;
            const float soft = shape.x;
            const float cover = soft > 0 ? clamp((t * (1 + soft) - g) / soft, 0.0f, 1.0f) : (g < t ? 1.0f : 0.0f);
            return mix(a, pictureB(p), cover);
        }
        if (kind == 52) {
            const vec2 grid = max(floor(vec2(shape.x, shape.y) + 0.5f), vec2(1.0f));
            const vec2 index = clamp(floor(p * grid), vec2(0.0f), grid - 1.0f);
            const float order = hash(index + 0.5f);
            const float soft = shape.z;
            const float cover = soft > 0 ? clamp((t * (1 + soft) - order) / soft, 0.0f, 1.0f) : (order < t ? 1.0f : 0.0f);
            return mix(pictureA(p), pictureB(p), cover);
        }
        const vec4 base = mix(pictureA(p), pictureB(p), blend);
        const float swell = std::sin(PI * t) * shape.x;
        if (kind == 53 || kind == 54) {
            const float f1 = 0.5f + 0.5f * std::sin(dot(d, vec3(3.1f, 1.7f, -2.3f)) * 2 + t * 4);
            const float f2 = 0.5f + 0.5f * std::sin(dot(d, vec3(-1.3f, 2.9f, 1.1f)) * 3 - t * 3);
            const float f = f1 * f2;
            const vec3 tint = kind == 53 ? hue(fract(f1 * 0.7f + t * 0.5f + dot(d, vec3(0.2f, 0.3f, 0.1f))))
                                         : mix(vec3(1.0f, 0.42f, 0.08f), vec3(1.0f, 0.85f, 0.5f), f2);
            return addLight(base, tint * (std::pow(f, 1.5f) * swell));
        }
        if (kind == 55) {
            const vec3 up = std::fabs(middle.y) < 0.99f ? vec3(0, 1, 0) : vec3(1, 0, 0);
            const vec3 e1 = normalize(cross(up, middle));
            const vec3 e2 = cross(middle, e1);
            const float around = std::atan2(dot(d, e2), dot(d, e1));
            const float rays = std::pow(std::fabs(std::sin(around * std::max(std::floor(shape.y + 0.5f), 1.0f) * 0.5f)), 6.0f);
            const float glow = std::exp(-apart * 1.5f);
            return addLight(base, vec3(1.0f, 0.95f, 0.85f) * ((rays * 0.7f + 0.3f) * glow * swell * 1.5f));
        }
        if (kind == 56) {
            const vec2 from = mobius(d, middle, apart, t, 1), to = mobius(d, middle, apart, 1 - t, -1);
            return mix(wrapA(from), wrapB(to), blend);
        }
        const float radius = shape.x * std::sin(PI * t);
        vec4 a(0.0f), b(0.0f);
        for (int k = 0; k < 16; ++k) {
            const float r = std::sqrt((float(k) + 0.5f) / 16) * radius;
            const float angle = float(k) * 2.39996323f;
            const vec2 at = p + vec2(std::cos(angle) * r / frame.x, std::sin(angle) * r / frame.y);
            a = a + wrapA(at);
            b = b + wrapB(at);
        }
        return mix(a / 16.0f, b / 16.0f, blend);
    }

    vec4 dissolve(int kind, vec2 p, float t) const
    {
        const vec4 a = pictureA(p), b = pictureB(p);
        const float wa = clamp(2 * (1 - t), 0.0f, 1.0f), wb = clamp(2 * t, 0.0f, 1.0f);
        if (kind == 40)
            return max(a * wa, b * wb);
        if (kind == 41)
            return min(a * wa + b * wb, vec4(1.0f));
        const vec3 la = a.w > 0 ? pow(a.rgb() / a.w, 2.2f) * a.w : vec3(0.0f);
        const vec3 lb = b.w > 0 ? pow(b.rgb() / b.w, 2.2f) * b.w : vec3(0.0f);
        const float alpha = mix(a.w, b.w, t);
        const vec3 mixed = mix(la, lb, t);
        return alpha > 0 ? vec4(pow(mixed / alpha, 1 / 2.2f) * alpha, alpha) : vec4(0.0f);
    }

    vec4 main(vec2 p) const
    {
        const int kind = int(timing.x + 0.5f);
        const float t = clamp(timing.y, 0.0f, 1.0f);
        if (kind >= 50)
            return immersive(kind, p, t);
        if (kind >= 40)
            return dissolve(kind, p, t);
        if (kind >= 30)
            return motion(kind, p, t);
        if (kind == 22 || kind == 23)
            return page(kind, p, t);
        const vec4 a = pictureA(p), b = pictureB(p);
        if (kind == 11) {
            const vec2 c = toCanonical(p);
            float g = center.z > 0.5f ? gradientAt(p) : (c.x + c.y) * 0.5f;
            if (timing.z > 0.5f) g = 1 - g;
            const float soft = shape.x;
            const float cover = soft > 0 ? clamp((t * (1 + soft) - g) / soft, 0.0f, 1.0f) : (g < t ? 1.0f : 0.0f);
            return mix(a, b, cover);
        }
        const bool reverse = timing.z > 0.5f;
        float d = maskDistance(kind, p, reverse ? 1 - t : t);
        if (reverse) d = -d;
        const float aa = timing.w;
        const float cover = aa > 0 ? clamp(0.5f - d / aa, 0.0f, 1.0f) : (d < 0 ? 1.0f : 0.0f);
        vec4 color = a;
        const float border = shape.w;
        if (border > 0) {
            const float edge = aa > 0 ? clamp(0.5f - (d - border) / aa, 0.0f, 1.0f) : (d < border ? 1.0f : 0.0f);
            color = mix(color, vec4(borderColor.rgb() * borderColor.w, borderColor.w), edge);
        }
        return mix(color, b, cover);
    }
};

}

QImage render(const QImage &from, const QImage &to, const Params &params, QSizeF sequence)
{
    const QSize size = from.size();
    const QImage a = from.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage b = to.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage g = params.gradient.isNull() ? QImage() : params.gradient.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const Packed packed = pack(params, sequence, QSizeF(size));
    const Shader shader(packed, a, b, g);
    QImage out(size, QImage::Format_ARGB32_Premultiplied);
    QVector<int> rows(size.height());
    std::iota(rows.begin(), rows.end(), 0);
    const float w = float(size.width()), h = float(size.height());
    QtConcurrent::blockingMap(rows, [&](int y) {
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < size.width(); ++x) {
            vec4 c = shader.main(vec2((x + 0.5f) / w, (y + 0.5f) / h));
            const float alpha = clamp(c.w, 0.0f, 1.0f);
            auto channel = [&](float v) { return int(std::lround(clamp(std::min(v, alpha), 0.0f, 1.0f) * 255)); };
            line[x] = qRgba(channel(c.x), channel(c.y), channel(c.z), int(std::lround(alpha * 255)));
        }
    });
    return out;
}

QImage letterPicture(const QString &letter, const QColor &ground, QSize size)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(ground);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    QFont font;
    font.setBold(true);
    font.setPixelSize(qMax(8, size.height() * 2 / 3));
    p.setFont(font);
    p.setPen(QColor(255, 255, 255, 230));
    p.drawText(image.rect(), Qt::AlignCenter, letter);
    return image;
}

QImage preview(const QString &type, const QVariantMap &settings, double progress, const QImage &from, const QImage &to)
{
    const double t = shapedProgress(settings, progress);
    const QImage a = from.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage b = to.convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(a.size());
    if (twoSided(type))
        return render(a, b, paramsFor(type, settings, progress), QSizeF(a.size()));
    // The per-clip ones, as edgeState() draws them between two clips.
    QImage out(a.size(), QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::black);
    QPainter p(&out);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    auto zoomed = [&](const QImage &image, double zoom, double opacity) {
        p.save();
        p.setOpacity(opacity);
        p.translate(a.width() / 2.0, a.height() / 2.0);
        p.scale(zoom, zoom);
        p.drawImage(QPointF(-a.width() / 2.0, -a.height() / 2.0), image);
        p.restore();
    };
    if (type == "dipBlack" || type == "dipWhite") {
        const QColor dip = type == "dipWhite" ? Qt::white : Qt::black;
        p.drawImage(0, 0, t < 0.5 ? a : b);
        p.setOpacity(t < 0.5 ? 2 * t : 2 * (1 - t));
        p.fillRect(out.rect(), dip);
    } else if (type == "crossZoom") {
        zoomed(a, 1 + 3 * t, 1);
        zoomed(b, 1 + 3 * (1 - t), qBound(0.0, (t - 0.4) / 0.2, 1.0));
    } else if (type == "morphCut") {
        const double eased = t * t * (3 - 2 * t), push = 1 + 0.04 * std::sin(t * M_PI);
        zoomed(a, push, 1);
        zoomed(b, push, eased);
    } else {
        p.drawImage(0, 0, a);
        p.setOpacity(t);
        p.drawImage(0, 0, b);
    }
    return out;
}

// ---- Pairing the clips ---------------------------------------------------------------

namespace {

struct Edge {
    bool active = false;
    bool neighbor = false;
    QString type;
    double progress = 0;
    QVariantMap settings;
};

// A clip's head (incoming) or tail (outgoing) transition at `frame`, when
// it's one drawn here; timed as edgeState() times the rest.
Edge edgeAt(const TimelineState &state, const Clip &clip, double frame, bool head)
{
    Edge e;
    const qint64 length = qMin(head ? clip.transIn : clip.transOut, clip.duration);
    const QString &type = head ? clip.transInType : clip.transOutType;
    if (length <= 0 || !clip.video || !twoSided(type))
        return e;
    e.neighbor = head ? state.adjacentBefore(clip) != nullptr : state.adjacentAfter(clip) != nullptr;
    const double from = head ? (e.neighbor ? double(clip.start - transitionLead(clip, true)) : double(clip.start))
                             : (e.neighbor ? double(clip.end() - transitionLead(clip, false)) : double(clip.end() - length));
    if (frame < from || frame >= from + length)
        return e;
    e.active = true;
    e.type = type;
    e.progress = qBound(0.0, (frame - from + 0.5) / length, 1.0);
    e.settings = head ? clip.transInSettings : clip.transOutSettings;
    return e;
}

}

void pairLayers(const TimelineState &state, double frame, const QVector<QPair<int, int>> &starts, FrameLayers *out)
{
    if (starts.isEmpty())
        return;
    QVector<Edge> heads, tails;
    bool any = false;
    for (const auto &[index, first] : starts) {
        Q_UNUSED(first)
        const Clip &clip = state.clips[index];
        heads.append(clip.enabled ? edgeAt(state, clip, frame, true) : Edge());
        tails.append(clip.enabled ? edgeAt(state, clip, frame, false) : Edge());
        any |= heads.last().active || tails.last().active;
    }
    if (!any)
        return;

    auto picture = [&](QVector<Layer> layers) {
        auto frameLayers = std::make_shared<FrameLayers>();
        frameLayers->layers = std::move(layers);
        frameLayers->width = state.width;
        frameLayers->height = state.height;
        frameLayers->frame = qint64(frame);
        frameLayers->transparent = true;
        return frameLayers;
    };
    auto transitionLayer = [&](QVector<Layer> from, QVector<Layer> to, const Edge &edge) {
        Layer layer;
        layer.kind = Layer::Transition;
        layer.size = QSizeF(state.width, state.height);
        layer.center = QPointF(state.width / 2.0, state.height / 2.0);
        layer.from = picture(std::move(from));
        layer.to = picture(std::move(to));
        layer.transition = paramsFor(edge.type, edge.settings, edge.progress);
        return layer;
    };

    const int base = starts.first().second;
    QVector<Layer> result;
    int previous = -1, previousStart = 0;
    for (int k = 0; k < starts.size(); ++k) {
        const Clip &clip = state.clips[starts[k].first];
        const int first = starts[k].second;
        const int last = k + 1 < starts.size() ? starts[k + 1].second : int(out->layers.size());
        QVector<Layer> own = out->layers.mid(first, last - first);
        int ownStart = int(result.size());
        if (heads[k].active) {
            QVector<Layer> from;
            const Clip *before = heads[k].neighbor ? state.adjacentBefore(clip) : nullptr;
            if (before && previous >= 0 && state.clips[previous].id == before->id) {
                from = result.mid(previousStart);
                result.resize(previousStart);
                ownStart = previousStart;
            }
            result.append(transitionLayer(std::move(from), std::move(own), heads[k]));
        } else {
            result += own;
        }
        if (tails[k].active && !tails[k].neighbor) {
            // A free end: the transition runs into whatever is below.
            QVector<Layer> from = result.mid(ownStart);
            result.resize(ownStart);
            result.append(transitionLayer(std::move(from), {}, tails[k]));
        }
        previous = starts[k].first;
        previousStart = ownStart;
    }
    out->layers.resize(base);
    out->layers += result;
}

}
