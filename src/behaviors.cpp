#include "behaviors.h"

#include "timelinestate.h"

#include <QCoreApplication>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace behaviors {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

const QString kCategory = QStringLiteral("Video Effects/Behaviors");

// Every behavior starts with where its block sits: which end of the clip it
// counts from, how far in, and how long it lasts.
QVector<ParamDef> timing(double length, int edge)
{
    return {{"edge", tr("Anchor"), double(edge), 0, 1, 1, 0, "", {tr("Clip In"), tr("Clip Out")}, false},
            {"start", tr("Offset"), 0, 0, 3600, 0.05, 2, " s", {}, false},
            {"length", tr("Length"), length, 0.04, 3600, 0.05, 2, " s", {}, false}};
}

double clamp01(double t) { return std::clamp(t, 0.0, 1.0); }

}

double easeOutCubic(double t)
{
    t = clamp01(t);
    return 1 - std::pow(1 - t, 3);
}

double easeOutBack(double t, double overshoot)
{
    // Penner's back curve; `overshoot` 1.70158 goes about 10% past.
    t = clamp01(t);
    const double s = overshoot, u = t - 1;
    return 1 + (s + 1) * u * u * u + s * u * u;
}

double easeOutBounce(double t, int bounces)
{
    // Falls to the floor and bounces `bounces` times, each bounce a
    // quarter of the height of the one before and half as long.
    t = clamp01(t);
    bounces = std::clamp(bounces, 0, 8);
    // The fall takes one unit of time, a bounce of height h takes 2 sqrt(h).
    double total = 1, h = 1;
    for (int i = 0; i < bounces; ++i) {
        h *= 0.25;
        total += 2 * std::sqrt(h);
    }
    double x = t * total;
    if (x <= 1)
        return x * x;
    x -= 1;
    h = 1;
    for (int i = 0; i < bounces; ++i) {
        h *= 0.25;
        const double half = std::sqrt(h);
        if (x <= 2 * half) {
            const double d = x - half;
            return 1 - (h - d * d);
        }
        x -= 2 * half;
    }
    return 1;
}

double easeOutElastic(double t, double period)
{
    t = clamp01(t);
    if (t <= 0 || t >= 1)
        return t;
    const double p = std::max(0.05, period);
    return std::pow(2, -10 * t) * std::sin((t - p / 4) * (2 * M_PI) / p) + 1;
}

bool handles(const QString &type) { return type.startsWith(QLatin1String("behavior")); }

QVector<EffectDef> definitions()
{
    QVector<EffectDef> d;
    auto add = [&](const QString &type, const QString &name, QVector<ParamDef> params, double length = 0.6, int edge = 0) {
        EffectDef def;
        def.type = type;
        def.name = name;
        def.category = kCategory;
        def.params = timing(length, edge) + params;
        d.append(def);
    };
    add("behaviorFade", tr("Fade"), {});
    add("behaviorPop", tr("Pop"), {{"overshoot", tr("Overshoot"), 40, 0, 300, 1, 0, " %", {}, false}}, 0.5);
    add("behaviorSlide", tr("Slide"),
        {{"direction", tr("From"), 0, 0, 3, 1, 0, "", {tr("Left"), tr("Right"), tr("Top"), tr("Bottom")}, false},
         {"distance", tr("Distance"), 400, 0, 20000, 1, 0, " px", {}, false},
         {"fade", tr("Fade"), 1, 0, 1, 1, 0, "", {}, false}}, 0.7);
    add("behaviorBounce", tr("Bounce"),
        {{"height", tr("Drop Height"), 500, 0, 20000, 1, 0, " px", {}, false},
         {"bounces", tr("Bounces"), 3, 0, 8, 1, 0, "", {}, false}}, 1.2);
    add("behaviorSpin", tr("Spin"),
        {{"speed", tr("Speed"), 180, -36000, 36000, 1, 0, "°/s", {}, false}}, 2.0);
    add("behaviorOscillate", tr("Oscillate"),
        {{"property", tr("Property"), 0, 0, 3, 1, 0, "", {tr("Position X"), tr("Position Y"), tr("Rotation"), tr("Scale")}, false},
         {"amplitude", tr("Amplitude"), 30, 0, 20000, 0.5, 1, "", {}, false},
         {"frequency", tr("Frequency"), 1, 0.01, 60, 0.05, 2, " Hz", {}, false}}, 3.0);
    add("behaviorThrow", tr("Throw"),
        {{"angle", tr("Direction"), 45, -360, 360, 1, 0, "°", {}, false},
         {"speed", tr("Speed"), 900, 0, 100000, 1, 0, " px/s", {}, false},
         {"gravity", tr("Gravity"), 1500, -100000, 100000, 1, 0, " px/s²", {}, false},
         {"spin", tr("Spin"), 0, -36000, 36000, 1, 0, "°/s", {}, false}}, 1.5);
    return d;
}

Block block(const Effect &effect, double clipSeconds)
{
    Block b;
    b.length = std::max(0.04, effect.param("length", 0));
    const double offset = std::max(0.0, effect.param("start", 0));
    b.start = effect.param("edge", 0) >= 0.5 ? clipSeconds - offset - b.length : offset;
    return b;
}

void setBlock(Effect &effect, double from, double to, double clipSeconds)
{
    from = std::max(0.0, from);
    to = std::max(from + 0.04, to);
    effect.params["length"] = Param{to - from, {}};
    const bool fromOut = effect.param("edge", 0) >= 0.5;
    effect.params["start"] = Param{std::max(0.0, fromOut ? clipSeconds - to : from), {}};
}

Change evaluate(const Effect &effect, double seconds, double clipSeconds)
{
    Change c;
    if (!effect.enabled || !handles(effect.type))
        return c;
    const Block b = block(effect, clipSeconds);
    const double into = seconds - b.start;
    const double p = clamp01(into / b.length);
    const bool out = effect.param("edge", 0) >= 0.5;
    // Entrances run from nothing to the layer as it is; anchored at the
    // clip's Out the same move plays backwards, so the layer leaves.
    const double q = out ? 1 - p : p;
    const QString &type = effect.type;
    if (type == "behaviorFade") {
        c.opacity = q;
    } else if (type == "behaviorPop") {
        c.scale = std::max(0.0, easeOutBack(q, 1.70158 * effect.param("overshoot", 0) / 40));
        c.opacity = clamp01(q * 4);
    } else if (type == "behaviorSlide") {
        const double distance = effect.param("distance", 0) * (1 - easeOutCubic(q));
        static const QPointF from[4] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
        c.offset = from[std::clamp(int(effect.param("direction", 0)), 0, 3)] * distance;
        if (effect.param("fade", 0) >= 0.5)
            c.opacity = q;
    } else if (type == "behaviorBounce") {
        c.offset = QPointF(0, -effect.param("height", 0) * (1 - easeOutBounce(q, int(effect.param("bounces", 0)))));
    } else if (type == "behaviorSpin") {
        c.rotation = effect.param("speed", 0) * std::clamp(into, 0.0, b.length);
    } else if (type == "behaviorOscillate") {
        if (into > 0 && into < b.length) {
            // Eases in and out over the block's first and last eighth, so
            // the layer never jumps when the oscillation starts or stops.
            const double envelope = std::min({1.0, p * 8, (1 - p) * 8});
            const double wave = std::sin(2 * M_PI * effect.param("frequency", 0) * into) * effect.param("amplitude", 0) * envelope;
            switch (std::clamp(int(effect.param("property", 0)), 0, 3)) {
            case 0: c.offset.setX(wave); break;
            case 1: c.offset.setY(wave); break;
            case 2: c.rotation = wave; break;
            default: c.scale = std::max(0.0, 1 + wave / 100); break;
            }
        }
    } else if (type == "behaviorThrow") {
        // Thrown from where it stands at the block's start, it flies on a
        // parabola and stops where the block ends.
        const double t = std::clamp(into, 0.0, b.length);
        const double angle = qDegreesToRadians(effect.param("angle", 0));
        const double speed = effect.param("speed", 0), gravity = effect.param("gravity", 0);
        c.offset = QPointF(std::cos(angle) * speed * t, -std::sin(angle) * speed * t + 0.5 * gravity * t * t);
        c.rotation = effect.param("spin", 0) * t;
    }
    return c;
}

Change combined(const Clip &clip, double seconds, double clipSeconds)
{
    Change total;
    for (const Effect &effect : clip.effects) {
        if (!effect.enabled || !handles(effect.type))
            continue;
        const Change c = evaluate(effect, seconds, clipSeconds);
        total.offset += c.offset;
        total.scale *= c.scale;
        total.rotation += c.rotation;
        total.opacity *= c.opacity;
    }
    return total;
}

}
