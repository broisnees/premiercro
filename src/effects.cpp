#include "effects.h"

#include <QCoreApplication>
#include <algorithm>
#include <cmath>

static QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

namespace {
bool easesOut(int interpolation) { return interpolation == 2 || interpolation == 4; }
bool easesIn(int interpolation) { return interpolation == 2 || interpolation == 3; }
}

double Param::at(double time) const
{
    if (keys.isEmpty())
        return value;
    if (time <= keys.first().time)
        return keys.first().value;
    if (time >= keys.last().time)
        return keys.last().value;
    for (int i = 0; i + 1 < keys.size(); ++i) {
        const Keyframe &a = keys[i], &b = keys[i + 1];
        if (time < a.time || time > b.time)
            continue;
        if (a.interpolation == 1 || b.time <= a.time)
            return a.value;
        double t = (time - a.time) / (b.time - a.time);
        // Auto Bezier: a Catmull-Rom curve through the neighbors, so the
        // motion has no corner at the key.
        if (a.interpolation == 5 || b.interpolation == 5) {
            const double p0 = i > 0 ? keys[i - 1].value : a.value;
            const double p3 = i + 2 < keys.size() ? keys[i + 2].value : b.value;
            const double t2 = t * t, t3 = t2 * t;
            return 0.5 * (2 * a.value + (b.value - p0) * t + (2 * p0 - 5 * a.value + 4 * b.value - p3) * t2
                          + (3 * a.value - p0 - 3 * b.value + p3) * t3);
        }
        // Easing changes the speed along the segment, never its ends.
        const bool slowStart = easesOut(a.interpolation), slowEnd = easesIn(b.interpolation);
        if (slowStart && slowEnd)
            t = t * t * (3 - 2 * t);
        else if (slowStart)
            t = t * t;
        else if (slowEnd)
            t = 1 - (1 - t) * (1 - t);
        return a.value + (b.value - a.value) * t;
    }
    return keys.last().value;
}

void Param::setKey(double time, double v, int interpolation)
{
    for (Keyframe &key : keys)
        if (std::abs(key.time - time) < 0.5) {
            key.value = v;
            if (interpolation >= 0)
                key.interpolation = interpolation;
            return;
        }
    // A new key takes the interpolation of the key before it, so a run of
    // eased keys stays eased.
    int inherited = 0;
    for (const Keyframe &key : keys)
        if (key.time < time)
            inherited = key.interpolation;
    keys.append({time, v, interpolation >= 0 ? interpolation : inherited});
    std::sort(keys.begin(), keys.end(), [](const Keyframe &a, const Keyframe &b) { return a.time < b.time; });
}

bool Param::moveKey(double from, double to, double v)
{
    int best = -1;
    double distance = 0.5;
    for (int i = 0; i < keys.size(); ++i)
        if (std::abs(keys[i].time - from) < distance) {
            distance = std::abs(keys[i].time - from);
            best = i;
        }
    if (best < 0)
        return false;
    Keyframe key = keys[best];
    keys.removeAt(best);
    // Landing on another key replaces it.
    keys.removeIf([to](const Keyframe &k) { return std::abs(k.time - to) < 0.5; });
    key.time = to;
    key.value = v;
    keys.append(key);
    std::sort(keys.begin(), keys.end(), [](const Keyframe &a, const Keyframe &b) { return a.time < b.time; });
    return true;
}

bool Param::setInterpolation(double time, int interpolation)
{
    for (Keyframe &key : keys)
        if (std::abs(key.time - time) < 0.5) {
            key.interpolation = qBound(0, interpolation, 5);
            return true;
        }
    return false;
}

double Effect::param(const QString &key, double time) const
{
    const auto it = params.find(key);
    if (it != params.end())
        return it->at(time);
    if (const EffectDef *def = effects::find(type))
        for (const ParamDef &p : def->params)
            if (p.key == key)
                return p.defaultValue;
    return 0;
}

namespace effects {

QStringList blendModeNames()
{
    // Premiere's order; the renderer's blend codes follow it.
    return {tr("Normal"), tr("Dissolve"), tr("Darken"), tr("Multiply"), tr("Color Burn"), tr("Linear Burn"),
            tr("Darker Color"), tr("Lighten"), tr("Screen"), tr("Color Dodge"), tr("Linear Dodge (Add)"),
            tr("Lighter Color"), tr("Overlay"), tr("Soft Light"), tr("Hard Light"), tr("Vivid Light"),
            tr("Linear Light"), tr("Pin Light"), tr("Hard Mix"), tr("Difference"), tr("Exclusion"),
            tr("Subtract"), tr("Divide"), tr("Hue"), tr("Saturation"), tr("Color"), tr("Luminosity")};
}
