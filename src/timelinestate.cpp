#include "timelinestate.h"

#include <QRegularExpression>

#include "mediainfo.h"

#include <QJsonArray>
#include <algorithm>
#include <climits>
#include <cmath>

namespace {

constexpr qint64 kHuge = qint64(1) << 40;

int mapLink(TimelineState &state, int link, QHash<int, int> *links)
{
    if (!link || !links)
        return 0;
    auto it = links->find(link);
    if (it == links->end())
        it = links->insert(link, state.nextLink++);
    return it.value();
}

// Narrows or widens `clip` to cover sequence frames [from, to), keeping the
// picture where it was: the in point moves with the start for forward clips
// and with the end for reversed ones.
void applyRange(Clip &clip, qint64 from, qint64 to)
{
    const double shift = clip.reverse ? double(clip.end() - to) : double(from - clip.start);
    clip.in = qMax<qint64>(0, std::llround(clip.in + shift * clip.speed));
    clip.start = from;
    clip.duration = qMax<qint64>(1, to - from);
    clip.transIn = qMin(clip.transIn, clip.duration);
    clip.transOut = qMin(clip.transOut, clip.duration);
}

int splitClip(TimelineState &state, int index, qint64 frame, QHash<int, int> *links)
{
    Clip right = state.clips[index];
    right.id = state.nextId++;
    right.link = mapLink(state, right.link, links);
    applyRange(right, frame, right.end());
    right.transIn = 0;

    Clip &left = state.clips[index];
    const QString outType = left.transOutType;
    right.transOutType = outType;
    applyRange(left, left.start, frame);
    left.transOut = 0;

    state.clips.append(right);
    return right.id;
}

void addDefaultEffects(Clip &clip)
{
    if (!clip.video)
        clip.transInType = clip.transOutType = QStringLiteral("crossfade");
    if (clip.video) {
        clip.effects.append(effects::make("motion"));
        clip.effects.append(effects::make("opacity"));
    } else {
        clip.effects.append(effects::make("volume"));
        clip.effects.append(effects::make("panner"));
    }
}

bool intrinsic(const QString &type)
{
    const EffectDef *def = effects::find(type);
    return def && def->intrinsic;
}

}

// ---- Clip -----------------------------------------------------------------------

double Clip::sourceAt(double frame) const
{
    if (reverse)
        return in + std::max(0.0, double(end()) - 1 - frame) * speed;
    return in + (frame - start) * speed;
}

double Clip::frameAt(double sourceTime) const
{
    const double offset = (sourceTime - in) / speed;
    return reverse ? double(end()) - 1 - offset : start + offset;
}

const Effect *Clip::effect(const QString &type) const
{
    for (const Effect &e : effects)
        if (e.type == type)
            return &e;
    return nullptr;
}

Effect *Clip::effect(const QString &type)
{
    for (Effect &e : effects)
        if (e.type == type)
            return &e;
    return nullptr;
}

double Clip::param(const QString &type, const QString &key, double sourceTime, double fallback) const
{
    const Effect *e = effect(type);
    return e && e->enabled ? e->param(key, sourceTime) : fallback;
}

// ---- Time -----------------------------------------------------------------------

TimelineState TimelineState::makeDefault(int videoTracks, int audioTracks)
{
    TimelineState state;
    for (int i = 0; i < videoTracks; ++i)
        state.tracks.append(Track{});
    for (int i = 0; i < audioTracks; ++i) {
        Track track;
        track.video = false;
        state.tracks.append(track);
    }
    return state;
}

qint64 TimelineState::framesToUs(qint64 frames) const { return frames * 1'000'000 * fpsDen / fpsNum; }
qint64 TimelineState::usToFrames(qint64 us) const { return us * fpsNum / (qint64(1'000'000) * fpsDen); }
double TimelineState::usToFramesF(double us) const { return us * fpsNum / (1e6 * fpsDen); }
qint64 TimelineState::framesToSamples(qint64 frames) const { return frames * sampleRate * fpsDen / fpsNum; }
double TimelineState::samplesToFrames(double samples) const { return samples * fpsNum / (double(sampleRate) * fpsDen); }

qint64 TimelineState::sourceFrames(const Clip &clip) const
{
    return clip.sourceUs < 0 ? kHuge : qMax<qint64>(1, usToFrames(clip.sourceUs));
}

qint64 TimelineState::roomBefore(const Clip &clip) const
{
    if (clip.sourceUs < 0)
        return kHuge;
    const double source = sourceFrames(clip);
    const double room = clip.reverse ? (source - clip.in) / clip.speed - clip.duration : clip.in / clip.speed;
    return qMax<qint64>(0, qint64(std::floor(room + 1e-6)));
}

qint64 TimelineState::roomAfter(const Clip &clip) const
{
    if (clip.sourceUs < 0)
        return kHuge;
    const double source = sourceFrames(clip);
    const double room = clip.reverse ? clip.in / clip.speed : (source - clip.in) / clip.speed - clip.duration;
    return qMax<qint64>(0, qint64(std::floor(room + 1e-6)));
}

qint64 TimelineState::duration() const
{
    qint64 end = 0;
    for (const Clip &clip : clips)
        end = qMax(end, clip.end());
    return end;
}

int TimelineState::addCaption(qint64 start, qint64 duration, const QString &text)
{
    int id = 1;
    for (const Caption &c : captions)
        id = qMax(id, c.id + 1);
    Caption caption{id, qMax<qint64>(0, start), qMax<qint64>(1, duration), text.left(2000)};
    // A new caption takes its time from any it overlaps.
    for (Caption &other : captions) {
        if (other.start < caption.start && other.end() > caption.start)
            other.duration = caption.start - other.start;
    }
    captions.removeIf([&](const Caption &c) { return c.start >= caption.start && c.start < caption.end(); });
    captions.append(caption);
    std::sort(captions.begin(), captions.end(), [](const Caption &a, const Caption &b) { return a.start < b.start; });
    return id;
}

bool TimelineState::setCaption(int id, qint64 start, qint64 duration, const QString &text)
{
    for (Caption &c : captions)
        if (c.id == id) {
            c.start = qMax<qint64>(0, start);
            c.duration = qMax<qint64>(1, duration);
            c.text = text.left(2000);
            std::sort(captions.begin(), captions.end(), [](const Caption &a, const Caption &b) { return a.start < b.start; });
            return true;
        }
    return false;
}

bool TimelineState::removeCaption(int id)
{
    return captions.removeIf([&](const Caption &c) { return c.id == id; }) > 0;
}

const Caption *TimelineState::captionAt(qint64 frame) const
{
    for (const Caption &c : captions)
        if (frame >= c.start && frame < c.end())
            return &c;
    return nullptr;
}
