#include "timeline.h"

#include <algorithm>
#include <cmath>

// Effect Controls' value and velocity graphs. Keys sit on source time, so
// I turn their speeds into sequence frames here: a clip at 200% runs its
// keys twice as fast, and a reversed clip plays them backwards, which
// swaps a key's in and out sides as the graph sees them.

namespace {
// Key time per sequence frame over the clip (negative when reversed, 0 on
// a frame hold).
double keyRate(const Clip &clip)
{
    if (clip.duration < 2)
        return clip.reverse ? -clip.speed : clip.speed;
    return (clip.sourceAt(double(clip.end() - 1)) - clip.sourceAt(double(clip.start))) / double(clip.duration - 1);
}

const Param *findParam(const Clip *clip, int index, const QString &key)
{
    if (!clip || index < 0 || index >= clip->effects.size())
        return nullptr;
    const auto it = clip->effects[index].params.find(key);
    return it == clip->effects[index].params.end() ? nullptr : &*it;
}
}

QVariantMap Timeline::paramGraph(int id, int index, const QString &key, int samples) const
{
    const Clip *clip = m_state.find(id);
    const Param *param = findParam(clip, index, key);
    if (!param || !param->animated())
        return {};
    const double rate = keyRate(*clip);
    const double fps = m_state.fps();
    samples = std::clamp(samples, 2, 2000);
    QVariantList frames, values, velocities;
    double lo = std::numeric_limits<double>::max(), hi = -lo, vlo = 0, vhi = 0;
    for (int i = 0; i < samples; ++i) {
        const double frame = clip->start + double(i) / (samples - 1) * std::max<qint64>(0, clip->duration - 1);
        const double t = clip->sourceAt(frame);
        const double v = param->at(t), velocity = param->velocityAt(t) * rate * fps;
        frames.append(frame);
        values.append(v);
        velocities.append(velocity);
        lo = std::min(lo, v);
        hi = std::max(hi, v);
        vlo = std::min(vlo, velocity);
        vhi = std::max(vhi, velocity);
    }
    QVariantList keys;
    for (int i = 0; i < param->keys.size(); ++i) {
        const Keyframe &k = param->keys[i];
        Param::Handle in = param->inHandle(i), out = param->outHandle(i);
        if (rate < 0)
            std::swap(in, out);
        keys.append(QVariantMap{{"frame", clip->frameAt(k.time)}, {"value", k.value}, {"interpolation", k.interpolation},
                                {"spatial", k.spatial}, {"handles", k.inInfluence > 0 || k.outInfluence > 0},
                                {"inSpeed", in.speed * rate}, {"inInfluence", in.influence},
                                {"outSpeed", out.speed * rate}, {"outInfluence", out.influence}});
        lo = std::min(lo, k.value);
        hi = std::max(hi, k.value);
    }
    return {{"frames", frames}, {"values", values}, {"velocities", velocities}, {"keys", keys},
            {"min", lo}, {"max", hi}, {"vmin", vlo}, {"vmax", vhi}, {"rate", rate}};
}

bool Timeline::setKeyHandles(int id, int index, const QString &key, double frame, double inSpeed, double inInfluence,
                             double outSpeed, double outInfluence)
{
    const Clip *clip = m_state.find(id);
    if (!findParam(clip, index, key))
        return false;
    const double rate = keyRate(*clip);
    if (std::abs(rate) < 1e-9)
        return false;
    const double time = clip->sourceAt(frame);
    double in = inSpeed / rate, out = outSpeed / rate;
    if (rate < 0) {
        std::swap(in, out);
        std::swap(inInfluence, outInfluence);
    }
    return editWith(tr("Keyframe Velocity"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        target->effects[index].params[key].setHandles(time, in, inInfluence, out, outInfluence);
    }, QString("handles:%1:%2:%3:%4").arg(id).arg(index).arg(key).arg(frame));
}

bool Timeline::setKeySpatial(int id, int index, const QString &key, double frame, int spatial)
{
    const Clip *clip = m_state.find(id);
    if (!findParam(clip, index, key))
        return false;
    const double time = clip->sourceAt(frame);
    return editWith(tr("Spatial Interpolation"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (target && state.editable(target->track))
            target->effects[index].params[key].setSpatial(time, spatial);
    });
}

bool Timeline::toggleKeyLinear(int id, int index, const QVariantList &keys, double frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || keys.isEmpty())
        return false;
    const double time = clip->sourceAt(frame);
    const Param *first = findParam(clip, index, keys.first().toString());
    int current = 0;
    if (first)
        for (const Keyframe &k : first->keys)
            if (std::abs(k.time - time) < 0.5)
                current = k.interpolation;
    const int next = current == 0 ? 5 : 0;
    return editWith(tr("Keyframe Interpolation"), [&](TimelineState &state) {
        for (const QVariant &key : keys)
            state.setKeyInterpolation(id, index, key.toString(), time, next);
    });
}

double Timeline::keySpan(int id) const
{
    const Clip *clip = m_state.find(id);
    return clip ? std::abs(keyRate(*clip)) * double(clip->duration) : 0;
}

bool Timeline::removeAllEffects(const QVariantList &ids)
{
    const QList<int> targets = idList(ids);
    if (targets.isEmpty())
        return false;
    return editWith(tr("Remove Effects"), [&](TimelineState &state) {
        for (const int id : targets) {
            Clip *clip = state.find(id);
            if (!clip || !state.editable(clip->track))
                continue;
            clip->effects.removeIf([](const Effect &e) {
                const EffectDef *def = effects::find(e.type);
                return !def || (!def->intrinsic && !def->layer && e.type != "matte");
            });
        }
    });
}
