#include "curves.h"

#include "behaviors.h"

#include <QCoreApplication>
#include <QHash>
#include <algorithm>
#include <cmath>

namespace curves {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("Curves", text); }

struct Preset {
    const char *id;
    const char *name;
    Bezier curve;
    int kind = 0; // 0 Bezier, 1 elastic, 2 bounce
};

// The Bezier presets are the usual easing set (easings.net's numbers).
const QVector<Preset> &table()
{
    static const QVector<Preset> list{
        {"easeInSine", QT_TRANSLATE_NOOP("Curves", "Ease In Sine"), {0.12, 0, 0.39, 0}},
        {"easeOutSine", QT_TRANSLATE_NOOP("Curves", "Ease Out Sine"), {0.61, 1, 0.88, 1}},
        {"easeInOutSine", QT_TRANSLATE_NOOP("Curves", "Ease In Out Sine"), {0.37, 0, 0.63, 1}},
        {"easeInCubic", QT_TRANSLATE_NOOP("Curves", "Ease In Cubic"), {0.32, 0, 0.67, 0}},
        {"easeOutCubic", QT_TRANSLATE_NOOP("Curves", "Ease Out Cubic"), {0.33, 1, 0.68, 1}},
        {"easeInOutCubic", QT_TRANSLATE_NOOP("Curves", "Ease In Out Cubic"), {0.65, 0, 0.35, 1}},
        {"easeInExpo", QT_TRANSLATE_NOOP("Curves", "Ease In Expo"), {0.7, 0, 0.84, 0}},
        {"easeOutExpo", QT_TRANSLATE_NOOP("Curves", "Ease Out Expo"), {0.16, 1, 0.3, 1}},
        {"easeInOutExpo", QT_TRANSLATE_NOOP("Curves", "Ease In Out Expo"), {0.87, 0, 0.13, 1}},
        {"easeInBack", QT_TRANSLATE_NOOP("Curves", "Ease In Back"), {0.36, 0, 0.66, -0.56}},
        {"easeOutBack", QT_TRANSLATE_NOOP("Curves", "Ease Out Back"), {0.34, 1.56, 0.64, 1}},
        {"easeInOutBack", QT_TRANSLATE_NOOP("Curves", "Ease In Out Back"), {0.68, -0.6, 0.32, 1.6}},
        {"elastic", QT_TRANSLATE_NOOP("Curves", "Elastic"), {}, 1},
        {"bounce", QT_TRANSLATE_NOOP("Curves", "Bounce"), {}, 2},
    };
    return list;
}

const Preset *find(const QString &id)
{
    for (const Preset &p : table())
        if (id == QLatin1String(p.id))
            return &p;
    return nullptr;
}

// Pins a key's handle on the side the preset leaves alone, so changing the
// key's interpolation to Bezier doesn't reshape the neighboring segment.
void keepIn(Param &param, int i)
{
    Keyframe &k = param.keys[i];
    if (k.inInfluence <= 0 && i > 0) {
        const Param::Handle h = param.inHandle(i);
        k.inSpeed = h.speed;
        k.inInfluence = std::max(0.01, h.influence);
    }
}
void keepOut(Param &param, int i)
{
    Keyframe &k = param.keys[i];
    if (k.outInfluence <= 0 && i + 1 < param.keys.size()) {
        const Param::Handle h = param.outHandle(i);
        k.outSpeed = h.speed;
        k.outInfluence = std::max(0.01, h.influence);
    }
}

// Sets the handles of the segment between keys i and i + 1 (j).
void shape(Param &param, int i, int j, const Bezier &c)
{
    keepIn(param, i);
    keepOut(param, j);
    Keyframe &a = param.keys[i], &b = param.keys[j];
    const double dt = std::max(1e-9, b.time - a.time), dv = b.value - a.value;
    const double x1 = std::clamp(c.x1, 0.01, 1.0), x2 = std::clamp(c.x2, 0.0, 0.99);
    a.outInfluence = x1;
    a.outSpeed = c.y1 * dv / (x1 * dt);
    b.inInfluence = 1 - x2;
    b.inSpeed = (1 - c.y2) * dv / ((1 - x2) * dt);
    a.interpolation = a.interpolation == 6 ? 6 : 2;
    b.interpolation = b.interpolation == 6 ? 6 : 2;
}

// Adds a key between i and the next one; returns its index, or -1 when it
// would land within a frame of a key already there.
int insert(Param &param, double time, double value)
{
    for (const Keyframe &k : param.keys)
        if (std::abs(k.time - time) < 1)
            return -1;
    Keyframe key{time, value, 2};
    param.keys.append(key);
    std::sort(param.keys.begin(), param.keys.end(), [](const Keyframe &x, const Keyframe &y) { return x.time < y.time; });
    for (int i = 0; i < param.keys.size(); ++i)
        if (param.keys[i].time == time)
            return i;
    return -1;
}

}

QStringList presets()
{
    QStringList ids;
    for (const Preset &p : table())
        ids.append(QLatin1String(p.id));
    return ids;
}

QString presetName(const QString &id)
{
    const Preset *p = find(id);
    return p ? tr(p->name) : QString();
}

bool bezierFor(const QString &id, Bezier *out)
{
    const Preset *p = find(id);
    if (!p || p->kind != 0)
        return false;
    *out = p->curve;
    return true;
}

bool apply(Param &param, int index, const Bezier &curve)
{
    if (index < 0 || index + 1 >= param.keys.size())
        return false;
    shape(param, index, index + 1, curve);
    return true;
}

bool apply(Param &param, int index, const QString &id)
{
    const Preset *p = find(id);
    if (!p || index < 0 || index + 1 >= param.keys.size())
        return false;
    if (p->kind == 0)
        return apply(param, index, p->curve);
    const Keyframe a = param.keys[index], b = param.keys[index + 1];
    const double dt = b.time - a.time, dv = b.value - a.value;
    if (dt < 2)
        return false;
    // Wobbles past the target, each swing smaller: a key at each turn,
    // eased there (speed 0), as a hand-keyed spring would be.
    QVector<QPair<double, double>> turns; // (fraction of the segment, fraction of the change)
    if (p->kind == 1) {
        const double period = 0.3;
        for (double u = period / 2; u < 0.98; u += period / 2)
            turns.append({u, behaviors::easeOutElastic(u, period)});
    } else {
        // Bounce: falls onto the target and hops back up, the hops a
        // quarter as high each time (behaviors::easeOutBounce's shape).
        const int bounces = 3;
        double total = 1, h = 1;
        for (int i = 0; i < bounces; ++i) {
            h *= 0.25;
            total += 2 * std::sqrt(h);
        }
        double x = 1;
        h = 1;
        turns.append({x / total, 1});
        for (int i = 0; i < bounces; ++i) {
            h *= 0.25;
            turns.append({(x + std::sqrt(h)) / total, 1 - h});
            x += 2 * std::sqrt(h);
            turns.append({x / total, 1});
        }
        turns.removeLast(); // the last landing is key b itself
    }
    QVector<double> times{a.time};
    for (const auto &[u, f] : turns)
        if (insert(param, a.time + u * dt, a.value + f * dv) >= 0)
            times.append(a.time + u * dt);
    times.append(b.time);
    // Handles: in the bounce, the fall from a turn arrives at the floor
    // twice as fast as the average, as a thrown thing does; a spring's turns
    // are smooth.
    for (int k = 0; k + 1 < times.size(); ++k) {
        int i = -1;
        for (int n = 0; n < param.keys.size(); ++n)
            if (param.keys[n].time == times[k])
                i = n;
        if (i < 0 || i + 1 >= param.keys.size())
            continue;
        Keyframe &from = param.keys[i], &to = param.keys[i + 1];
        const double span = std::max(1e-9, to.time - from.time), change = to.value - from.value;
        const bool falling = p->kind == 2 && std::abs(to.value - b.value) < 1e-9;
        const bool rising = p->kind == 2 && std::abs(from.value - b.value) < 1e-9;
        from.outInfluence = 1.0 / 3;
        from.outSpeed = rising ? 2 * change / span : (k == 0 && p->kind == 1 ? 2 * change / span : 0);
        to.inInfluence = 1.0 / 3;
        to.inSpeed = falling ? 2 * change / span : 0;
        from.interpolation = 2;
        to.interpolation = 2;
    }
    if (p->kind == 2) {
        // The first fall starts from rest.
        for (Keyframe &k : param.keys)
            if (k.time == a.time) {
                k.outSpeed = 0;
                break;
            }
    }
    return true;
}

bool read(const Param &param, int index, Bezier *out)
{
    if (index < 0 || index + 1 >= param.keys.size())
        return false;
    const Keyframe &a = param.keys[index], &b = param.keys[index + 1];
    const double dt = b.time - a.time, dv = b.value - a.value;
    if (dt <= 0 || std::abs(dv) < 1e-9)
        return false;
    const Param::Handle o = param.outHandle(index), i = param.inHandle(index + 1);
    out->x1 = o.influence;
    out->y1 = o.speed * o.influence * dt / dv;
    out->x2 = 1 - i.influence;
    out->y2 = 1 - i.speed * i.influence * dt / dv;
    return true;
}

bool reverse(Param &param, double from, double to)
{
    QVector<int> inside;
    for (int i = 0; i < param.keys.size(); ++i)
        if (param.keys[i].time >= from - 0.5 && param.keys[i].time <= to + 0.5)
            inside.append(i);
    if (inside.size() < 2)
        return false;
    const double first = param.keys[inside.first()].time, last = param.keys[inside.last()].time;
    for (const int i : inside) {
        Keyframe &k = param.keys[i];
        k.time = first + last - k.time;
        // Arriving becomes leaving: the handles swap sides and turn.
        std::swap(k.inSpeed, k.outSpeed);
        std::swap(k.inInfluence, k.outInfluence);
        k.inSpeed = -k.inSpeed;
        k.outSpeed = -k.outSpeed;
        if (k.interpolation == 3)
            k.interpolation = 4;
        else if (k.interpolation == 4)
            k.interpolation = 3;
    }
    std::sort(param.keys.begin(), param.keys.end(), [](const Keyframe &x, const Keyframe &y) { return x.time < y.time; });
    return true;
}

}
