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

QString TimelineState::toSrt() const
{
    auto stamp = [this](qint64 frame) {
        const qint64 ms = framesToUs(frame) / 1000;
        return QString("%1:%2:%3,%4").arg(ms / 3'600'000, 2, 10, QChar('0')).arg(ms / 60'000 % 60, 2, 10, QChar('0'))
            .arg(ms / 1000 % 60, 2, 10, QChar('0')).arg(ms % 1000, 3, 10, QChar('0'));
    };
    QString out;
    int index = 1;
    for (const Caption &c : captions)
        out += QString("%1\n%2 --> %3\n%4\n\n").arg(index++).arg(stamp(c.start), stamp(c.end()), c.text.trimmed());
    return out;
}

int TimelineState::addSrt(const QString &srt)
{
    static const QRegularExpression timing(
        "(\\d+):(\\d+):(\\d+)[,.](\\d+)\\s*-->\\s*(\\d+):(\\d+):(\\d+)[,.](\\d+)");
    auto frames = [this](const QRegularExpressionMatch &m, int first) {
        const qint64 ms = m.captured(first).toLongLong() * 3'600'000 + m.captured(first + 1).toLongLong() * 60'000
                          + m.captured(first + 2).toLongLong() * 1000 + m.captured(first + 3).leftJustified(3, '0').left(3).toLongLong();
        return usToFrames(ms * 1000);
    };
    int count = 0;
    QString text = srt;
    text.replace("\r\n", "\n");
    for (const QString &block : text.split(QRegularExpression("\\n\\s*\\n"), Qt::SkipEmptyParts)) {
        const QStringList lines = block.trimmed().split('\n');
        for (int i = 0; i < lines.size(); ++i) {
            const QRegularExpressionMatch m = timing.match(lines[i]);
            if (!m.hasMatch())
                continue;
            const qint64 from = frames(m, 1), to = frames(m, 5);
            const QString body = lines.mid(i + 1).join('\n').trimmed();
            if (to > from && !body.isEmpty()) {
                addCaption(from, to - from, body);
                ++count;
            }
            break;
        }
    }
    return count;
}

bool TimelineState::usesDropFrame() const
{
    const qint64 nominal = std::llround(fps());
    return dropFrame && fpsDen == 1001 && (nominal == 30 || nominal == 60);
}

qint64 TimelineState::framesFromTimecode(qint64 hours, qint64 minutes, qint64 seconds, qint64 frames) const
{
    const qint64 nominal = qMax<qint64>(1, std::llround(fps()));
    const qint64 counted = ((hours * 60 + minutes) * 60 + seconds) * nominal + frames;
    if (!usesDropFrame())
        return counted;
    // Two frame numbers (four at 59.94) are skipped each minute, except
    // every tenth.
    const qint64 drop = nominal / 15;
    const qint64 totalMinutes = hours * 60 + minutes;
    return counted - drop * (totalMinutes - totalMinutes / 10);
}

QString TimelineState::timecode(qint64 frame) const
{
    const qint64 nominal = qMax<qint64>(1, std::llround(fps()));
    const bool negative = frame < 0;
    frame = std::abs(frame);
    if (usesDropFrame()) {
        const qint64 drop = nominal / 15;
        const qint64 perMinute = nominal * 60 - drop;
        const qint64 perTenMinutes = perMinute * 10 + drop;
        const qint64 tens = frame / perTenMinutes, rest = frame % perTenMinutes;
        const qint64 number = frame + 9 * drop * tens + (rest < drop ? 0 : drop * ((rest - drop) / perMinute));
        const qint64 seconds = number / nominal;
        return QString("%1%2:%3:%4;%5")
            .arg(negative ? "-" : "")
            .arg(seconds / 3600, 2, 10, QChar('0'))
            .arg(seconds / 60 % 60, 2, 10, QChar('0'))
            .arg(seconds % 60, 2, 10, QChar('0'))
            .arg(number % nominal, 2, 10, QChar('0'));
    }
    const qint64 seconds = frame / nominal;
    return QString("%1%2:%3:%4:%5")
        .arg(negative ? "-" : "")
        .arg(seconds / 3600, 2, 10, QChar('0'))
        .arg(seconds / 60 % 60, 2, 10, QChar('0'))
        .arg(seconds % 60, 2, 10, QChar('0'))
        .arg(frame % nominal, 2, 10, QChar('0'));
}

// ---- Lookup ---------------------------------------------------------------------

int TimelineState::indexOf(int id) const
{
    for (int i = 0; i < clips.size(); ++i)
        if (clips[i].id == id)
            return i;
    return -1;
}

Clip *TimelineState::find(int id)
{
    const int index = indexOf(id);
    return index < 0 ? nullptr : &clips[index];
}

const Clip *TimelineState::find(int id) const
{
    const int index = indexOf(id);
    return index < 0 ? nullptr : &clips[index];
}

QList<int> TimelineState::withLinked(const QList<int> &ids) const
{
    QList<int> result;
    QSet<int> links;
    for (const int id : ids)
        if (const Clip *clip = find(id)) {
            if (!result.contains(id))
                result.append(id);
            if (clip->link)
                links.insert(clip->link);
        }
    for (const Clip &clip : clips)
        if (clip.link && links.contains(clip.link) && !result.contains(clip.id))
            result.append(clip.id);
    return result;
}

QVector<int> TimelineState::clipsOnTrack(int track) const
{
    QVector<int> result;
    for (int i = 0; i < clips.size(); ++i)
        if (clips[i].track == track)
            result.append(i);
    std::sort(result.begin(), result.end(), [this](int a, int b) { return clips[a].start < clips[b].start; });
    return result;
}

const Clip *TimelineState::clipAt(int track, qint64 frame) const
{
    for (const Clip &clip : clips)
        if (clip.track == track && clip.start <= frame && frame < clip.end())
            return &clip;
    return nullptr;
}

const Clip *TimelineState::adjacentBefore(const Clip &clip) const
{
    for (const Clip &other : clips)
        if (other.track == clip.track && other.id != clip.id && other.end() == clip.start)
            return &other;
    return nullptr;
}

const Clip *TimelineState::adjacentAfter(const Clip &clip) const
{
    for (const Clip &other : clips)
        if (other.track == clip.track && other.id != clip.id && other.start == clip.end())
            return &other;
    return nullptr;
}

// ---- Tracks ---------------------------------------------------------------------

QVector<int> TimelineState::displayOrder() const
{
    QVector<int> video, audio;
    for (int i = 0; i < tracks.size(); ++i)
        (tracks[i].video ? video : audio).append(i);
    std::reverse(video.begin(), video.end());
    return video + audio;
}

int TimelineState::displayRow(int track) const { return displayOrder().indexOf(track); }

int TimelineState::trackNumber(int track) const
{
    if (!validTrack(track))
        return 0;
    int number = 0;
    for (int i = 0; i <= track; ++i)
        if (tracks[i].video == tracks[track].video)
            ++number;
    return number;
}

QString TimelineState::trackName(int track) const
{
    if (!validTrack(track))
        return {};
    return QString("%1%2").arg(tracks[track].video ? "V" : "A").arg(trackNumber(track));
}

QString TimelineState::trackLabel(int track) const
{
    if (!validTrack(track))
        return {};
    if (!tracks[track].name.isEmpty())
        return tracks[track].name;
    return QString("%1 %2").arg(tracks[track].video ? "Video" : "Audio").arg(trackNumber(track));
}

int TimelineState::trackOfKind(bool video, int number) const
{
    int count = 0, last = -1;
    for (int i = 0; i < tracks.size(); ++i)
        if (tracks[i].video == video) {
            last = i;
            if (++count == number)
                return i;
        }
    return last;
}
