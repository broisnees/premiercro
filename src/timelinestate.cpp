#include "timelinestate.h"

#include <limits>

#include <QRegularExpression>

#include "layerfx.h"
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
        clip.effects.append(effects::make("timeRemap"));
    } else {
        clip.effects.append(effects::make("volume"));
        clip.effects.append(effects::make("channelGain"));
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

namespace {

// Time Remapping's speed as segments of source time, each with the speed
// (a fraction, 1 is normal) at its two ends: linear between keys, held
// through Hold keys, flat before the first key and after the last.
struct RemapSegment { double from, to, v0, v1; };

QVector<RemapSegment> remapSegments(const Param &speed, double in)
{
    auto fraction = [](double percent) { return std::clamp(percent / 100.0, 0.01, 10.0); };
    QVector<RemapSegment> out;
    if (speed.keys.isEmpty()) {
        out.append({in, std::numeric_limits<double>::infinity(), fraction(speed.value), fraction(speed.value)});
        return out;
    }
    const auto &k = speed.keys;
    double at = in;
    if (k.front().time > at)
        out.append({at, k.front().time, fraction(k.front().value), fraction(k.front().value)}), at = k.front().time;
    for (int i = 0; i + 1 < k.size(); ++i) {
        if (k[i + 1].time <= at)
            continue;
        const double from = std::max(at, k[i].time), span = k[i + 1].time - k[i].time;
        auto speedAt = [&](double t) {
            if (k[i].interpolation == 1 || span <= 0)
                return fraction(k[i].value);
            return fraction(k[i].value + (k[i + 1].value - k[i].value) * (t - k[i].time) / span);
        };
        out.append({from, k[i + 1].time, speedAt(from), k[i].interpolation == 1 ? fraction(k[i].value) : fraction(k[i + 1].value)});
        at = k[i + 1].time;
    }
    out.append({std::max(at, k.back().time), std::numeric_limits<double>::infinity(), fraction(k.back().value), fraction(k.back().value)});
    return out;
}

// Timeline frames to cross a segment's first `length` source frames.
double remapTime(const RemapSegment &s, double length)
{
    const double total = s.to - s.from;
    if (!std::isfinite(total) || std::abs(s.v1 - s.v0) < 1e-9)
        return length / s.v0;
    const double b = (s.v1 - s.v0) / total;
    const double v = s.v0 + b * length;
    return std::log(v / s.v0) / b;
}

// Source frames covered in a segment after `t` timeline frames (the inverse).
double remapSource(const RemapSegment &s, double t)
{
    const double total = s.to - s.from;
    if (!std::isfinite(total) || std::abs(s.v1 - s.v0) < 1e-9)
        return t * s.v0;
    const double b = (s.v1 - s.v0) / total;
    return s.v0 * (std::exp(b * t) - 1) / b;
}

}

const Param *Clip::remap() const
{
    if (!video || reverse)
        return nullptr;
    const Effect *e = effect("timeRemap");
    if (!e || !e->enabled)
        return nullptr;
    auto it = e->params.constFind("speed");
    if (it == e->params.constEnd() || (!it->animated() && std::abs(it->value - 100) < 1e-9))
        return nullptr;
    return &*it;
}

std::pair<double, double> Clip::audioEdges(double fps) const
{
    std::pair<double, double> edges{double(start), double(end())};
    if (video || reverse || std::abs(speed - 1) > 1e-9 || remap() || fps <= 0)
        return edges;
    // Source frames map one to one onto sequence frames at normal speed.
    if (headSec >= 0) {
        const double at = double(start) + (headSec * fps - double(in));
        if (at > double(start) && at < double(start) + 1 && at < double(end()))
            edges.first = at;
    }
    if (tailSec >= 0) {
        const double at = double(start) + (tailSec * fps - double(in));
        if (at < double(end()) && at > double(end()) - 1 && at > edges.first)
            edges.second = at;
    }
    return edges;
}

double Clip::sourceAt(double frame) const
{
    if (const Param *speed = remap()) {
        double t = frame - start;
        if (t <= 0)
            return in + t * remapSegments(*speed, in).front().v0;
        for (const RemapSegment &s : remapSegments(*speed, in)) {
            const double whole = remapTime(s, s.to - s.from);
            if (t <= whole || !std::isfinite(s.to))
                return s.from + remapSource(s, t);
            t -= whole;
        }
    }
    if (reverse)
        return in + std::max(0.0, double(end()) - 1 - frame) * speed;
    return in + (frame - start) * speed;
}

const Clip &TimelineState::withMasterEffects(const Clip &stored, Clip &scratch) const
{
    if (masterEffects.isEmpty() || stored.kind != "media" || stored.item.value("masterOff").toBool())
        return stored;
    const auto it = masterEffects.constFind(stored.path);
    if (it == masterEffects.constEnd())
        return stored;
    QVector<Effect> mine;
    for (const Effect &e : it.value())
        if (const EffectDef *def = effects::find(e.type); def && def->video == stored.video)
            mine.append(e);
    if (mine.isEmpty())
        return stored;
    scratch = stored;
    int at = 0;
    while (at < scratch.effects.size()) {
        const EffectDef *def = effects::find(scratch.effects[at].type);
        if (!def || !def->intrinsic)
            break;
        ++at;
    }
    for (int i = 0; i < mine.size(); ++i)
        scratch.effects.insert(at + i, mine[i]);
    return scratch;
}

double Clip::responsiveFrames(double t) const
{
    const double intro = std::max(0.0, item.value("introFrames").toDouble());
    const double outro = std::max(0.0, item.value("outroFrames").toDouble());
    const double authored = item.value("responsiveLength").toDouble();
    const double length = double(duration);
    if ((intro <= 0 && outro <= 0) || authored <= 0 || std::abs(authored - length) < 0.5)
        return t;
    if (t < intro)
        return t;
    if (t >= length - outro)
        return authored - (length - t);
    const double middle = length - intro - outro, authoredMiddle = authored - intro - outro;
    if (middle <= 0 || authoredMiddle <= 0)
        return std::min(t, authored - outro);
    return intro + (t - intro) * authoredMiddle / middle;
}

double Clip::frameAt(double sourceTime) const
{
    if (const Param *speed = remap()) {
        const QVector<RemapSegment> segments = remapSegments(*speed, in);
        if (sourceTime <= in)
            return start + (sourceTime - in) / segments.front().v0;
        double t = 0;
        for (const RemapSegment &s : segments) {
            if (sourceTime <= s.to)
                return start + t + remapTime(s, sourceTime - s.from);
            t += remapTime(s, s.to - s.from);
        }
    }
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
int TimelineState::sampleRate() const
{
    switch (settings.audioRate) {
    case 32000: case 44100: case 48000: case 96000: return settings.audioRate;
    default: return defaultSampleRate;
    }
}
qint64 TimelineState::framesToSamples(qint64 frames) const { return frames * sampleRate() * fpsDen / fpsNum; }
double TimelineState::samplesToFrames(double samples) const { return samples * fpsNum / (double(sampleRate()) * fpsDen); }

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
    ensureCaptionTrack();
    Caption caption{id, qMax<qint64>(0, start), qMax<qint64>(1, duration), text.left(2000), activeCaptionTrack};
    // A new caption takes its time from any it overlaps on its track.
    for (Caption &other : captions) {
        if (other.track == caption.track && other.start < caption.start && other.end() > caption.start)
            other.duration = caption.start - other.start;
    }
    captions.removeIf([&](const Caption &c) { return c.track == caption.track && c.start >= caption.start && c.start < caption.end(); });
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
        if (c.track == activeCaptionTrack && frame >= c.start && frame < c.end())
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
        if (c.track == activeCaptionTrack)
            out += QString("%1\n%2 --> %3\n%4\n\n").arg(index++).arg(stamp(c.start), stamp(c.end()), c.text.trimmed());
    return out;
}

int TimelineState::addSrt(const QString &srt, qint64 shift, qint64 windowFrom, qint64 windowTo)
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
            const qint64 from = qMax(frames(m, 1), windowFrom), to = qMin(frames(m, 5), windowTo);
            const QString body = lines.mid(i + 1).join('\n').trimmed();
            if (to > from && !body.isEmpty()) {
                addCaption(from + shift, to - from, body);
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

TimelineState::DisplayOptions &TimelineState::displayOptions()
{
    static DisplayOptions options;
    return options;
}

qint64 TimelineState::timecodeNumber(qint64 frame) const
{
    if (!usesDropFrame() || frame < 0)
        return frame;
    const qint64 nominal = qMax<qint64>(1, std::llround(fps()));
    const qint64 drop = nominal / 15;
    const qint64 perMinute = nominal * 60 - drop;
    const qint64 perTenMinutes = perMinute * 10 + drop;
    const qint64 tens = frame / perTenMinutes, rest = frame % perTenMinutes;
    return frame + 9 * drop * tens + (rest < drop ? 0 : drop * ((rest - drop) / perMinute));
}

namespace {
// Film counts 16 frames to the foot in 35 mm and 40 in 16 mm.
int framesPerFoot(const QString &format) { return format == "feet16" ? 40 : 16; }
}

QString TimelineState::displayTime(qint64 frame, qint64 timecodeStart) const
{
    const DisplayOptions &options = displayOptions();
    if (options.video == "frames") {
        // Start at 0, Start at 1, or Timecode Conversion: the number the
        // timecode label carries, from the media's own start.
        const qint64 number = options.frameStart < 0 ? timecodeNumber(frame + timecodeStart + startTimecode) : frame + options.frameStart;
        return QString::number(number);
    }
    if (options.video == "feet16" || options.video == "feet35") {
        const int perFoot = framesPerFoot(options.video);
        const bool negative = frame < 0;
        const qint64 count = std::abs(frame);
        return QString("%1%2+%3").arg(negative ? "-" : "").arg(count / perFoot, 4, 10, QChar('0')).arg(count % perFoot, 2, 10, QChar('0'));
    }
    return timecode(frame + timecodeStart + startTimecode);
}

qint64 TimelineState::parseDisplay(const QString &input, qint64 timecodeStart) const
{
    const DisplayOptions &options = displayOptions();
    const QString text = input.trimmed();
    if (options.video == "frames") {
        bool ok = false;
        const qint64 number = text.toLongLong(&ok);
        if (!ok)
            return -1;
        if (options.frameStart >= 0)
            return number - options.frameStart;
        // Back from a timecode-numbered frame: the frame whose label it is.
        const qint64 nominal = qMax<qint64>(1, std::llround(fps()));
        const qint64 seconds = number / nominal;
        return framesFromTimecode(seconds / 3600, seconds / 60 % 60, seconds % 60, number % nominal) - timecodeStart - startTimecode;
    }
    if (options.video == "feet16" || options.video == "feet35") {
        static const QRegularExpression feet("^(\\d{1,7})\\+(\\d{1,2})$");
        const QRegularExpressionMatch match = feet.match(text);
        if (!match.hasMatch())
            return -1;
        return match.captured(1).toLongLong() * framesPerFoot(options.video) + match.captured(2).toLongLong();
    }
    return -2; // timecode: the caller reads it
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
    if (id == kStyleClip)
        return &style;
    const int index = indexOf(id);
    return index < 0 ? nullptr : &clips[index];
}

const Clip *TimelineState::find(int id) const
{
    if (id == kStyleClip)
        return &style;
    const int index = indexOf(id);
    return index < 0 ? nullptr : &clips[index];
}

Clip TimelineState::makeStyleClip()
{
    Clip clip;
    clip.id = kStyleClip;
    clip.kind = "adjustment";
    clip.name = QStringLiteral("Sequence Style");
    clip.track = kStyleTrack;
    clip.start = 0;
    // Long enough for any sequence (about 1,100 hours at 60 fps); keyframes
    // sit on sequence frames since it starts at 0 with In at 0.
    clip.duration = qint64(1) << 28;
    return clip;
}

bool TimelineState::hasStyle() const
{
    for (const Effect &e : style.effects)
        if (e.enabled)
            return true;
    return false;
}

TimelineState TimelineState::styled() const
{
    TimelineState out = *this;
    if (!hasStyle())
        return out;
    Track top;
    top.video = true;
    top.name = QStringLiteral("Sequence Style");
    out.tracks.append(top);
    Clip clip = style;
    clip.track = int(out.tracks.size()) - 1;
    clip.duration = std::max<qint64>(1, duration());
    out.clips.append(clip);
    out.style.effects.clear();
    return out;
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

// ---- Edits ----------------------------------------------------------------------

void TimelineState::adoptFormat(const MediaInfo &info)
{
    if (!info.hasVideo || info.isStill)
        return;
    if (info.fpsNum > 0 && info.fpsDen > 0) {
        fpsNum = info.fpsNum;
        fpsDen = info.fpsDen;
    }
    width = qBound(16, info.width & ~1, 16384);
    height = qBound(16, info.height & ~1, 16384);
    formatSet = true;
}

void TimelineState::setFormat(int w, int h, int num, int den)
{
    if (num <= 0 || den <= 0)
        return;
    width = qBound(16, w & ~1, 16384);
    height = qBound(16, h & ~1, 16384);
    formatSet = true;
    if (qint64(num) * fpsDen == qint64(fpsNum) * den)
        return;
    // Keep every edit at the same time in seconds.
    const double factor = (double(num) / den) / fps();
    auto scale = [factor](qint64 v) { return v < 0 ? v : qint64(std::llround(v * factor)); };
    for (Clip &clip : clips) {
        const qint64 end = scale(clip.end());
        clip.start = scale(clip.start);
        clip.duration = qMax<qint64>(1, end - clip.start);
        clip.in = scale(clip.in);
        clip.transIn = qMin(scale(clip.transIn), clip.duration);
        clip.transOut = qMin(scale(clip.transOut), clip.duration);
        for (Effect &effect : clip.effects)
            for (Param &param : effect.params)
                for (Keyframe &key : param.keys) {
                    key.time *= factor;
                    // Handle speeds are per frame, so they slow as frames shorten.
                    key.inSpeed /= factor;
                    key.outSpeed /= factor;
                }
    }
    for (Marker &marker : markers) {
        marker.frame = scale(marker.frame);
        marker.duration = scale(marker.duration);
    }
    for (Caption &caption : captions) {
        caption.start = scale(caption.start);
        caption.duration = qMax<qint64>(1, scale(caption.duration));
    }
    inPoint = scale(inPoint);
    outPoint = scale(outPoint);
    fpsNum = num;
    fpsDen = den;
}

void TimelineState::clearRange(int track, qint64 from, qint64 to, const QSet<int> &keep, QHash<int, int> *links)
{
    if (!validTrack(track) || to <= from)
        return;
    QVector<Clip> pieces;
    for (int i = clips.size() - 1; i >= 0; --i) {
        Clip &clip = clips[i];
        if (clip.track != track || keep.contains(clip.id) || clip.end() <= from || clip.start >= to)
            continue;
        if (clip.start >= from && clip.end() <= to) {
            clips.removeAt(i);
        } else if (clip.start < from && clip.end() > to) {
            Clip right = clip;
            right.id = nextId++;
            right.link = mapLink(*this, clip.link, links);
            applyRange(right, to, clip.end());
            right.transIn = 0;
            applyRange(clip, clip.start, from);
            clip.transOut = 0;
            pieces.append(right);
        } else if (clip.start < from) {
            applyRange(clip, clip.start, from);
            clip.transOut = 0;
        } else {
            applyRange(clip, to, clip.end());
            clip.transIn = 0;
        }
    }
    clips += pieces;
}

TimelineState::EditOptions &TimelineState::editOptions()
{
    static EditOptions options;
    return options;
}

void TimelineState::openGap(qint64 at, qint64 length, const QSet<int> &receivers)
{
    if (length <= 0)
        return;
    auto shifts = [&](int track) {
        return editable(track) && (receivers.isEmpty() || receivers.contains(track) || tracks[track].syncLock);
    };
    QHash<int, int> links;
    for (int i = clips.size() - 1; i >= 0; --i)
        if (shifts(clips[i].track) && clips[i].start < at && at < clips[i].end())
            splitClip(*this, i, at, &links);
    for (Clip &clip : clips)
        if (shifts(clip.track) && clip.start >= at)
            clip.start += length;
    rippleMarkers(at, length);
}

void TimelineState::rippleMarkers(qint64 from, qint64 delta)
{
    if (!editOptions().rippleMarkers || delta == 0)
        return;
    for (int i = markers.size() - 1; i >= 0; --i) {
        Marker &marker = markers[i];
        if (delta < 0 && marker.frame >= from + delta && marker.frame < from)
            markers.removeAt(i);
        else if (marker.frame >= from)
            marker.frame += delta;
    }
}

bool TimelineState::isThroughEdit(const Clip &left, const Clip &right) const
{
    if (left.track != right.track || left.end() != right.start || left.id == right.id)
        return false;
    if (left.kind != right.kind || left.path != right.path || left.sequenceId != right.sequenceId || left.video != right.video)
        return false;
    if (left.kind != "media" && left.kind != "sequence")
        return false;
    if (std::abs(left.speed - right.speed) > 1e-9 || left.reverse != right.reverse || left.holdAt >= 0 || right.holdAt >= 0)
        return false;
    if (left.transOut > 0 || right.transIn > 0)
        return false;
    return std::abs(left.sourceAt(double(left.end())) - right.sourceAt(double(right.start))) < 0.5;
}

bool TimelineState::joinThroughEdits(const QList<int> &ids)
{
    bool changed = false;
    QList<int> pending = withLinked(ids);
    // Each join removes the right-hand clip; keep going until nothing joins.
    for (int guard = 0; guard < 4096; ++guard) {
        bool joined = false;
        for (const int id : std::as_const(pending)) {
            const Clip *clip = find(id);
            if (!clip)
                continue;
            for (const bool head : {true, false}) {
                const Clip *other = head ? adjacentBefore(*clip) : adjacentAfter(*clip);
                if (!other)
                    continue;
                const Clip &left = head ? *other : *clip;
                const Clip &right = head ? *clip : *other;
                if (!isThroughEdit(left, right))
                    continue;
                const int leftId = left.id, rightId = right.id;
                Clip &keep = *find(leftId);
                const Clip gone = *find(rightId);
                keep.duration += gone.duration;
                keep.transOut = gone.transOut;
                keep.transOutType = gone.transOutType;
                for (const Marker &marker : gone.markers)
                    if (!keep.markers.contains(marker))
                        keep.markers.append(marker);
                clips.removeAt(indexOf(rightId));
                pending.removeAll(rightId);
                if (!pending.contains(leftId))
                    pending.append(leftId);
                joined = changed = true;
                break;
            }
            if (joined)
                break;
        }
        if (!joined)
            break;
    }
    return changed;
}

bool TimelineState::kindAccepts(const QString &kind, int layout)
{
    if (kind == "5.1")
        return layout == 6;
    if (kind == "adaptive")
        return layout != 6 && layout <= 32;
    return layout <= 2; // standard and mono
}

QString TimelineState::kindFor(int layout)
{
    return layout <= 2 ? QString() : layout == 6 ? QStringLiteral("5.1") : QStringLiteral("adaptive");
}

bool TimelineState::accepts(int track, const Clip &clip) const
{
    if (!validTrack(track) || tracks[track].video != clip.video)
        return false;
    return clip.video || kindAccepts(tracks[track].kind, clip.layout());
}

int TimelineState::compatibleAudioTrack(int preferred, int layout, qint64 from, qint64 to) const
{
    auto fits = [&](int track) {
        if (!validTrack(track) || tracks[track].video || !editable(track) || !kindAccepts(tracks[track].kind, layout))
            return false;
        for (const Clip &clip : clips)
            if (clip.track == track && clip.start < to && clip.end() > from)
                return track == preferred; // the target may be overwritten
        return true;
    };
    if (fits(preferred))
        return preferred;
    const QVector<int> order = displayOrder();
    const int at = order.indexOf(preferred);
    for (int i = qMax(0, at + 1); i < order.size(); ++i)
        if (fits(order[i]))
            return order[i];
    for (int i = 0; i < order.size(); ++i)
        if (fits(order[i]))
            return order[i];
    return -1;
}

bool TimelineState::addTracks(bool video, int count, int after, const QString &kind)
{
    count = qMin(count, 64 - int(tracks.size()));
    if (count <= 0)
        return false;
    int at = int(tracks.size());
    if (after <= 0) {
        for (int i = 0; i < tracks.size(); ++i)
            if (tracks[i].video == video) {
                at = i;
                break;
            }
    } else {
        const int last = trackOfKind(video, after);
        at = last >= 0 ? last + 1 : int(tracks.size());
    }
    for (Clip &clip : clips)
        if (clip.track >= at)
            clip.track += count;
    for (int i = 0; i < count; ++i) {
        Track track;
        track.video = video;
        if (!video)
            track.kind = kind == "mono" || kind == "5.1" || kind == "adaptive" ? kind : QString();
        tracks.insert(at, track);
    }
    return true;
}

bool TimelineState::deleteTracks(const QList<int> &list)
{
    QList<int> doomed;
    for (const int track : list)
        if (validTrack(track) && !doomed.contains(track))
            doomed.append(track);
    std::sort(doomed.begin(), doomed.end(), std::greater<int>());
    bool changed = false;
    for (const int track : std::as_const(doomed)) {
        int sameKind = 0;
        for (const Track &t : std::as_const(tracks))
            sameKind += t.video == tracks[track].video;
        if (sameKind <= 1)
            continue;
        clips.removeIf([track](const Clip &clip) { return clip.track == track; });
        tracks.removeAt(track);
        for (Clip &clip : clips)
            if (clip.track > track)
                --clip.track;
        changed = true;
    }
    if (changed) {
        // Links to clips that went with their track are gone too.
        QHash<int, int> count;
        for (const Clip &clip : std::as_const(clips))
            if (clip.link)
                ++count[clip.link];
        for (Clip &clip : clips)
            if (clip.link && count.value(clip.link) < 2)
                clip.link = 0;
    }
    return changed;
}

bool TimelineState::setWorkArea(qint64 in, qint64 out)
{
    in = in < 0 ? -1 : in;
    out = out < 0 ? -1 : out;
    if (in >= 0 && out >= 0 && out <= in)
        return false;
    if (in == workIn && out == workOut)
        return false;
    workIn = in;
    workOut = out;
    return true;
}

std::function<QVariantList(const QString &path)> TimelineState::mediaMarkers;

QList<int> TimelineState::place(const MediaInfo &info, qint64 inUs, qint64 outUs, qint64 at, int videoTrack,
                                int audioTrack, bool insert, bool wantVideo, bool wantAudio, double stillSeconds)
{
    QList<int> ids;
    const bool video = wantVideo && info.valid && info.hasVideo && editable(videoTrack) && tracks[videoTrack].video;
    bool audio = wantAudio && info.valid && info.hasAudio && editable(audioTrack) && !tracks[audioTrack].video;
    if (!video && !audio)
        return ids;
    if (video && !formatSet && clips.isEmpty())
        adoptFormat(info);

    qint64 in = 0, length = 0;
    if (info.isStill) {
        length = (inUs >= 0 && outUs > inUs) ? usToFrames(outUs - inUs) : std::llround(stillSeconds * fps());
    } else {
        const qint64 source = qMax<qint64>(1, usToFrames(info.durationUs));
        in = qBound<qint64>(0, usToFrames(qMax<qint64>(0, inUs)), source - 1);
        const qint64 out = outUs > 0 ? qBound<qint64>(in + 1, usToFrames(outUs), source) : source;
        length = out - in;
    }
    length = qMax<qint64>(1, length);
    at = qMax<qint64>(0, at);

    // The sound goes where its track type allows: the target, a free track
    // of a type that takes it, or a new one of the type it needs.
    const int layout = info.channels > 0 ? info.channels : 2;
    if (audio && !kindAccepts(tracks[audioTrack].kind, layout)) {
        const int other = compatibleAudioTrack(audioTrack, layout, at, at + length);
        if (other >= 0) {
            audioTrack = other;
        } else if (addTrack(false)) {
            audioTrack = int(tracks.size()) - 1;
            tracks[audioTrack].kind = kindFor(layout);
        } else {
            audio = false;
        }
        if (!video && !audio)
            return ids;
    }

    if (insert)
        openGap(at, length, {video ? videoTrack : -1, audio ? audioTrack : -1});
    const int link = video && audio ? nextLink++ : 0;
    const bool sequence = info.path.startsWith("sequence://");
    auto add = [&](bool isVideo, int track) {
        clearRange(track, at, at + length);
        Clip clip;
        clip.id = nextId++;
        clip.kind = sequence ? "sequence" : "media";
        clip.path = info.path;
        clip.sequenceId = sequence ? info.path.mid(11).toInt() : 0;
        clip.name = info.name;
        clip.track = track;
        clip.start = at;
        clip.duration = length;
        clip.in = in;
        clip.sourceUs = info.isStill ? -1 : info.durationUs;
        clip.video = isVideo;
        clip.sourceChannels = isVideo ? 0 : qMax(0, info.channels);
        clip.link = link;
        addDefaultEffects(clip);
        // The media's own markers come along as clip markers.
        if (!sequence && mediaMarkers)
            for (const QVariant &v : mediaMarkers(info.path)) {
                const QVariantMap m = v.toMap();
                Marker marker;
                marker.frame = std::llround(usToFramesF(m.value("us").toDouble()));
                marker.name = m.value("name").toString();
                marker.comment = m.value("comment").toString();
                marker.color = m.value("color").toInt();
                if (std::none_of(clip.markers.begin(), clip.markers.end(), [&](const Marker &o) { return o.frame == marker.frame; }))
                    clip.markers.append(marker);
            }
        clips.append(clip);
        ids.append(clip.id);
    };
    if (video)
        add(true, videoTrack);
    if (audio)
        add(false, audioTrack);
    return ids;
}

int TimelineState::placeTitle(qint64 at, int track, qint64 length, const QString &text)
{
    if (!editable(track) || !tracks[track].video)
        return 0;
    at = qMax<qint64>(0, at);
    length = qMax<qint64>(1, length);
    clearRange(track, at, at + length);
    Clip clip;
    clip.id = nextId++;
    clip.kind = "title";
    clip.name = text.isEmpty() ? QStringLiteral("Graphic") : text.left(40);
    clip.track = track;
    clip.start = at;
    clip.duration = length;
    clip.video = true;
    addDefaultEffects(clip);
    Effect title = effects::make("text");
    if (!text.isEmpty())
        title.strings["text"] = text;
    clip.effects.prepend(title);
    clips.append(clip);
    return clip.id;
}

QList<int> TimelineState::placeSynthetic(const QString &kind, qint64 at, int videoTrack, int audioTrack, qint64 length,
                                          const QVariantMap &item)
{
    QList<int> ids;
    static const QStringList kinds{"matte", "black", "transparent", "bars", "hdBars", "adjustment", "leader"};
    if (!kinds.contains(kind) || !editable(videoTrack) || !tracks[videoTrack].video)
        return ids;
    at = qMax<qint64>(0, at);
    length = qMax<qint64>(1, length);
    const bool tone = (kind == "bars" || kind == "hdBars" || kind == "leader") && editable(audioTrack) && !tracks[audioTrack].video;
    const int link = tone ? nextLink++ : 0;
    auto add = [&](bool video, int track) {
        clearRange(track, at, at + length);
        Clip clip;
        clip.id = nextId++;
        clip.kind = kind;
        clip.name = kind == "matte" ? QStringLiteral("Color Matte") : kind == "black" ? QStringLiteral("Black Video")
                  : kind == "transparent" ? QStringLiteral("Transparent Video") : kind == "bars" ? QStringLiteral("Bars and Tone") : kind == "hdBars" ? QStringLiteral("HD Bars and Tone")
                  : kind == "leader" ? QStringLiteral("Universal Counting Leader") : QStringLiteral("Adjustment Layer");
        clip.track = track;
        clip.start = at;
        clip.duration = length;
        clip.video = video;
        clip.link = link;
        clip.item = item;
        addDefaultEffects(clip);
        if (kind == "matte")
            clip.effects.prepend(effects::make("matte"));
        // The tone sits at the New Item dialog's level: 1 kHz at -12 dB
        // below full scale unless it says otherwise.
        if (!video && (kind == "bars" || kind == "hdBars"))
            clip.effect("volume")->params["level"].value = std::clamp(item.value("toneDb", -12.0).toDouble(), -96.0, 0.0);
        clips.append(clip);
        ids.append(clip.id);
    };
    add(true, videoTrack);
    if (tone)
        add(false, audioTrack);
    return ids;
}

bool TimelineState::slide(int id, qint64 delta)
{
    const Clip *clip = find(id);
    if (!clip || delta == 0 || !editable(clip->track))
        return false;
    const Clip *before = adjacentBefore(*clip), *after = adjacentAfter(*clip);
    if (!before || !after)
        return false;
    const int beforeId = before->id, afterId = after->id;
    // The clip moves; the one before grows or shrinks at its tail and the
    // one after at its head, so the total length stays.
    const qint64 low = std::max({1 - before->duration, -roomBefore(*after)});
    const qint64 high = std::min({roomAfter(*before), after->duration - 1});
    const qint64 d = qBound(low, delta, high);
    if (d == 0 || low > high)
        return false;
    Clip &b = *find(beforeId);
    applyRange(b, b.start, b.end() + d);
    find(id)->start += d;
    Clip &a = *find(afterId);
    applyRange(a, a.start + d, a.end());
    return true;
}

bool TimelineState::rateStretch(int id, bool head, qint64 delta)
{
    const QList<int> group = withLinked({id});
    if (group.isEmpty() || delta == 0)
        return false;
    for (const int member : group) {
        const Clip &clip = *find(member);
        if (!editable(clip.track) || clip.kind == "title")
            return false;
        const qint64 length = clip.duration + (head ? -delta : delta);
        if (length < 1)
            return false;
        // Neighbors stay put: the stretched clip can't run into them.
        for (const Clip &other : clips)
            if (other.track == clip.track && !group.contains(other.id)) {
                if (!head && other.start >= clip.end() && clip.start + length > other.start)
                    return false;
                if (head && other.end() <= clip.start && clip.end() - length < other.end())
                    return false;
            }
        if (head && clip.end() - length < 0)
            return false;
    }
    for (const int member : group) {
        Clip &clip = *find(member);
        const qint64 length = clip.duration + (head ? -delta : delta);
        clip.speed = qBound(0.01, clip.speed * clip.duration / double(length), 100.0);
        if (head)
            clip.start = clip.end() - length;
        clip.duration = length;
        clip.transIn = qMin(clip.transIn, length);
        clip.transOut = qMin(clip.transOut, length);
    }
    return true;
}

bool TimelineState::setLevel(const QList<int> &ids, double db, bool relative)
{
    bool changed = false;
    for (const int id : ids) {
        Clip *clip = find(id);
        if (!clip || clip->video || !editable(clip->track))
            continue;
        Param &level = clip->effect("volume")->params["level"];
        if (level.animated()) {
            for (Keyframe &key : level.keys)
                key.value = qBound(-96.0, relative ? key.value + db : db, 15.0);
        } else {
            level.value = qBound(-96.0, relative ? level.value + db : db, 15.0);
        }
        changed = true;
    }
    return changed;
}

bool TimelineState::move(const QList<int> &ids, qint64 frames, int rows)
{
    if (ids.isEmpty())
        return false;
    const Clip *primary = find(ids.first());
    if (!primary)
        return false;
    const bool kind = primary->video;

    const QVector<int> order = displayOrder();
    int firstRow = INT_MAX, lastRow = -1;
    for (int row = 0; row < order.size(); ++row)
        if (tracks[order[row]].video == kind) {
            firstRow = qMin(firstRow, row);
            lastRow = qMax(lastRow, row);
        }

    qint64 earliest = kHuge;
    int lowRow = INT_MAX, highRow = -1;
    for (const int id : ids) {
        const Clip *clip = find(id);
        if (!clip || !editable(clip->track))
            return false;
        earliest = qMin(earliest, clip->start);
        if (clip->video == kind) {
            const int row = order.indexOf(clip->track);
            lowRow = qMin(lowRow, row);
            highRow = qMax(highRow, row);
        }
    }
    frames = qMax(frames, -earliest);
    if (highRow >= 0)
        rows = qBound(firstRow - lowRow, rows, lastRow - highRow);
    if (frames == 0 && rows == 0)
        return false;

    QHash<int, int> destinations;
    for (const int id : ids) {
        const Clip *clip = find(id);
        const int track = clip->video == kind && rows ? order[order.indexOf(clip->track) + rows] : clip->track;
        if (!editable(track))
            return false;
        // A track of the wrong type (a stereo clip onto 5.1) doesn't take it.
        if (track != clip->track && !accepts(track, *clip))
            return false;
        destinations.insert(id, track);
    }

    const QSet<int> moving(ids.begin(), ids.end());
    for (const int id : ids) {
        Clip *clip = find(id);
        clip->start += frames;
        clip->track = destinations.value(id);
    }
    QHash<int, int> links;
    for (const int id : ids) {
        const Clip *clip = find(id);
        clearRange(clip->track, clip->start, clip->end(), moving, &links);
    }
    return true;
}

bool TimelineState::nudge(const QList<int> &ids, qint64 frames)
{
    return move(ids, frames, 0);
}

bool TimelineState::trim(int id, bool head, qint64 delta, bool ripple)
{
    if (!find(id) || delta == 0)
        return false;
    const QList<int> group = withLinked({id});
    const QSet<int> members(group.begin(), group.end());

    qint64 low = -kHuge, high = kHuge;
    for (const int memberId : group) {
        const Clip &clip = *find(memberId);
        if (!editable(clip.track))
            return false;
        qint64 previousEnd = 0, nextStart = kHuge;
        for (const Clip &other : clips) {
            if (other.track != clip.track || members.contains(other.id))
                continue;
            if (other.end() <= clip.start)
                previousEnd = qMax(previousEnd, other.end());
            if (other.start >= clip.end())
                nextStart = qMin(nextStart, other.start);
        }
        if (head) {
            low = qMax(low, -roomBefore(clip));
            high = qMin(high, clip.duration - 1);
            if (!ripple)
                low = qMax(low, previousEnd - clip.start);
        } else {
            low = qMax(low, 1 - clip.duration);
            high = qMin(high, roomAfter(clip));
            if (!ripple)
                high = qMin(high, nextStart - clip.end());
        }
    }
    // Sync-locked tracks outside the edit follow a ripple trim: what starts
    // after the trim point moves with it. Without Trim's "add edits", a
    // shortening can't pull their clips into the ones before.
    const EditOptions &options = editOptions();
    const qint64 point = head ? find(id)->start : find(id)->end();
    QVector<int> followers;
    if (ripple) {
        QSet<int> own;
        for (const int memberId : group)
            own.insert(find(memberId)->track);
        for (int t = 0; t < tracks.size(); ++t)
            if (!own.contains(t) && editable(t) && tracks[t].syncLock)
                followers.append(t);
    }
    auto moves = [&](const Clip &clip) {
        return clip.start >= point || (options.shiftOverlapping && clip.start < point && clip.end() > point);
    };
    for (const int t : std::as_const(followers)) {
        if (options.addEdits)
            break;
        qint64 firstMoving = kHuge, lastStill = 0;
        for (const Clip &clip : std::as_const(clips)) {
            if (clip.track != t)
                continue;
            if (moves(clip))
                firstMoving = qMin(firstMoving, clip.start);
            else
                lastStill = qMax(lastStill, clip.end());
        }
        if (firstMoving == kHuge)
            continue;
        const qint64 room = qMax<qint64>(0, firstMoving - lastStill);
        if (head)
            high = qMin(high, room);
        else
            low = qMax(low, -room);
    }
    if (low > high)
        return false;
    const qint64 d = qBound(low, delta, high);
    if (d == 0)
        return false;

    if (ripple) {
        const qint64 shift = head ? -d : d;
        // A removal takes out [from, to) on the followers; an insert opens at the point.
        const qint64 from = shift < 0 ? (head ? point : point + shift) : point;
        const qint64 to = shift < 0 ? from - shift : point;
        QHash<int, int> links;
        for (const int t : std::as_const(followers)) {
            if (options.addEdits) {
                if (shift < 0) {
                    clearRange(t, from, to, {}, &links);
                } else {
                    for (int i = clips.size() - 1; i >= 0; --i)
                        if (clips[i].track == t && clips[i].start < point && point < clips[i].end())
                            splitClip(*this, i, point, &links);
                }
            }
            for (Clip &clip : clips)
                if (clip.track == t && (options.addEdits ? clip.start >= to : moves(clip)))
                    clip.start += shift;
        }
        rippleMarkers(to, shift);
    }

    for (const int memberId : group) {
        Clip &clip = *find(memberId);
        const qint64 oldStart = clip.start, oldEnd = clip.end();
        qint64 shift = 0;
        if (head) {
            applyRange(clip, clip.start + d, clip.end());
            if (ripple) {
                clip.start = oldStart;
                shift = -d;
            }
        } else {
            applyRange(clip, clip.start, clip.end() + d);
            shift = d;
        }
        if (ripple && shift)
            for (Clip &other : clips)
                if (other.track == clip.track && !members.contains(other.id) && other.start >= oldEnd)
                    other.start += shift;
    }
    return true;
}

bool TimelineState::roll(int id, bool head, qint64 delta)
{
    if (!find(id) || delta == 0)
        return false;
    QVector<QPair<int, int>> pairs;
    for (const int memberId : withLinked({id})) {
        const Clip &clip = *find(memberId);
        const Clip *neighbor = head ? adjacentBefore(clip) : adjacentAfter(clip);
        if (!neighbor || !editable(clip.track))
            continue;
        pairs.append(head ? qMakePair(neighbor->id, clip.id) : qMakePair(clip.id, neighbor->id));
    }
    if (pairs.isEmpty())
        return false;

    qint64 low = -kHuge, high = kHuge;
    for (const auto &[leftId, rightId] : pairs) {
        const Clip &left = *find(leftId);
        const Clip &right = *find(rightId);
        low = std::max({low, 1 - left.duration, -roomBefore(right)});
        high = std::min({high, roomAfter(left), right.duration - 1});
    }
    if (low > high)
        return false;
    const qint64 d = qBound(low, delta, high);
    if (d == 0)
        return false;
    for (const auto &[leftId, rightId] : pairs) {
        Clip &left = *find(leftId);
        applyRange(left, left.start, left.end() + d);
        Clip &right = *find(rightId);
        applyRange(right, right.start + d, right.end());
    }
    return true;
}

bool TimelineState::slip(const QList<int> &ids, qint64 delta)
{
    const QList<int> group = withLinked(ids);
    if (group.isEmpty() || delta == 0)
        return false;
    qint64 low = -kHuge, high = kHuge;
    for (const int id : group) {
        const Clip &clip = *find(id);
        if (!editable(clip.track) || clip.sourceUs < 0)
            return false;
        low = qMax(low, -clip.in);
        high = qMin(high, sourceFrames(clip) - clip.in - qint64(std::ceil(clip.duration * clip.speed)));
    }
    const qint64 d = qBound(low, delta, high);
    if (d == 0 || low > high)
        return false;
    for (const int id : group)
        find(id)->in += d;
    return true;
}

QList<int> TimelineState::split(const QList<int> &ids, qint64 frame)
{
    QList<int> created;
    QHash<int, int> links;
    for (const int id : ids) {
        const int index = indexOf(id);
        if (index < 0)
            continue;
        const Clip &clip = clips[index];
        if (editable(clip.track) && clip.start < frame && frame < clip.end())
            created.append(splitClip(*this, index, frame, &links));
    }
    return created;
}

bool TimelineState::remove(const QList<int> &ids, bool ripple)
{
    QVector<Clip> removed;
    for (const int id : ids) {
        const int index = indexOf(id);
        if (index >= 0 && editable(clips[index].track)) {
            removed.append(clips[index]);
            clips.removeAt(index);
        }
    }
    if (removed.isEmpty())
        return false;
    if (ripple) {
        std::sort(removed.begin(), removed.end(), [](const Clip &a, const Clip &b) { return a.start > b.start; });
        QSet<int> touched;
        for (const Clip &gone : std::as_const(removed))
            touched.insert(gone.track);
        for (const Clip &gone : std::as_const(removed))
            for (Clip &clip : clips)
                if (clip.track == gone.track && clip.start >= gone.end())
                    clip.start -= gone.duration;
        // Sync-locked tracks with nothing removed close the same spans,
        // where those spans are empty on them; the spans merged first so
        // linked video and audio count once.
        QVector<QPair<qint64, qint64>> spans;
        for (const Clip &gone : std::as_const(removed))
            spans.append({gone.start, gone.end()});
        std::sort(spans.begin(), spans.end());
        QVector<QPair<qint64, qint64>> merged;
        for (const auto &span : std::as_const(spans)) {
            if (!merged.isEmpty() && span.first <= merged.last().second)
                merged.last().second = qMax(merged.last().second, span.second);
            else
                merged.append(span);
        }
        for (int i = merged.size() - 1; i >= 0; --i) {
            const auto [from, to] = merged[i];
            for (int t = 0; t < tracks.size(); ++t) {
                if (touched.contains(t) || !editable(t) || !tracks[t].syncLock)
                    continue;
                bool free = true;
                for (const Clip &clip : std::as_const(clips))
                    free &= !(clip.track == t && clip.start < to && clip.end() > from);
                if (!free)
                    continue;
                for (Clip &clip : clips)
                    if (clip.track == t && clip.start >= to)
                        clip.start -= to - from;
            }
            rippleMarkers(to, from - to);
        }
    }
    return true;
}

bool TimelineState::lift(qint64 from, qint64 to, bool extract)
{
    if (to <= from || from < 0)
        return false;
    const TimelineState before = *this;
    QHash<int, int> links;
    // Extract leaves tracks with Sync Lock off alone, so they keep their place.
    auto takesPart = [&](int track) { return editable(track) && (!extract || tracks[track].syncLock); };
    for (int track = 0; track < tracks.size(); ++track)
        if (takesPart(track))
            clearRange(track, from, to, {}, &links);
    if (extract) {
        for (Clip &clip : clips)
            if (takesPart(clip.track) && clip.start >= to)
                clip.start -= to - from;
        rippleMarkers(to, from - to);
    }
    return !(*this == before);
}

bool TimelineState::setSpeed(const QList<int> &ids, double speed, bool reverse, bool ripple)
{
    if (ids.isEmpty() || !std::isfinite(speed))
        return false;
    speed = qBound(0.01, speed, 100.0);
    const QSet<int> members(ids.begin(), ids.end());
    // One new length for the whole group so linked picture and sound stay in sync.
    qint64 length = kHuge;
    for (const int id : ids) {
        const Clip *clip = find(id);
        if (!clip || !editable(clip->track) || clip->kind == "title")
            return false;
        qint64 wanted = qMax<qint64>(1, std::llround(clip->duration * clip->speed / speed));
        if (clip->sourceUs >= 0)
            wanted = qMin(wanted, qMax<qint64>(1, qint64(std::floor((sourceFrames(*clip) - clip->in) / speed))));
        if (!ripple) {
            qint64 nextStart = kHuge;
            for (const Clip &other : clips)
                if (other.track == clip->track && !members.contains(other.id) && other.start >= clip->end())
                    nextStart = qMin(nextStart, other.start);
            wanted = qMin(wanted, nextStart - clip->start);
        }
        length = qMin(length, wanted);
    }
    for (const int id : ids) {
        Clip &clip = *find(id);
        const qint64 oldEnd = clip.end();
        clip.speed = speed;
        clip.reverse = reverse;
        clip.duration = length;
        clip.transIn = qMin(clip.transIn, length);
        clip.transOut = qMin(clip.transOut, length);
        const qint64 shift = clip.end() - oldEnd;
        if (ripple && shift)
            for (Clip &other : clips)
                if (other.track == clip.track && !members.contains(other.id) && other.start >= oldEnd)
                    other.start += shift;
    }
    return true;
}

bool TimelineState::setTransition(int id, bool head, qint64 frames, const QString &type)
{
    Clip *clip = find(id);
    if (!clip || !editable(clip->track))
        return false;
    frames = qBound<qint64>(0, frames, clip->duration);
    const Clip *neighbor = head ? adjacentBefore(*clip) : adjacentAfter(*clip);
    const int neighborId = neighbor ? neighbor->id : 0;
    QString kind = type;
    // No type keeps the one there, or a new transition gets the default.
    if (kind.isEmpty() && (head ? clip->transIn : clip->transOut) > 0)
        kind = head ? clip->transInType : clip->transOutType;
    if (!effects::transitionTypes(clip->video).contains(kind))
        kind = clip->video ? editOptions().videoTransition : editOptions().audioTransition;
    if (!effects::transitionTypes(clip->video).contains(kind))
        kind = clip->video ? "dissolve" : "crossfade";
    // A different transition starts from its own defaults.
    QVariantMap &settings = head ? clip->transInSettings : clip->transOutSettings;
    if (kind != (head ? clip->transInType : clip->transOutType)) {
        // Alignment belongs to the cut, not the transition.
        const QVariantMap kept{{"alignment", settings.value("alignment")}, {"lead", settings.value("lead")}};
        settings.clear();
        for (auto it = kept.begin(); it != kept.end(); ++it)
            if (it.value().isValid())
                settings.insert(it.key(), it.value());
    }
    (head ? clip->transIn : clip->transOut) = frames;
    (head ? clip->transInType : clip->transOutType) = kind;
    if (Clip *other = neighborId ? find(neighborId) : nullptr) {
        (head ? other->transOut : other->transIn) = qMin(frames, other->duration);
        (head ? other->transOutType : other->transInType) = kind;
        (head ? other->transOutSettings : other->transInSettings) = head ? find(id)->transInSettings : find(id)->transOutSettings;
    }
    return true;
}

qint64 transitionLead(const Clip &clip, bool head)
{
    const qint64 length = qMin(head ? clip.transIn : clip.transOut, clip.duration);
    const QVariantMap &settings = head ? clip.transInSettings : clip.transOutSettings;
    switch (settings.value("alignment").toInt()) {
    case 1: return 0;
    case 2: return length;
    case 3: return qBound<qint64>(0, settings.value("lead").toLongLong(), length);
    default: return length / 2;
    }
}

bool TimelineState::setTransitionSetting(int id, bool head, const QString &key, const QVariant &value)
{
    Clip *clip = find(id);
    if (!clip || !editable(clip->track) || key.isEmpty())
        return false;
    QVariantMap &settings = head ? clip->transInSettings : clip->transOutSettings;
    if (value.isValid())
        settings.insert(key, value);
    else
        settings.remove(key);
    // The clip across the cut shares the transition.
    const Clip *neighbor = head ? adjacentBefore(*clip) : adjacentAfter(*clip);
    if (Clip *other = neighbor ? find(neighbor->id) : nullptr)
        (head ? other->transOutSettings : other->transInSettings) = settings;
    return true;
}

bool TimelineState::group(const QList<int> &ids, bool grouped)
{
    if (grouped) {
        if (ids.size() < 2)
            return false;
        int next = 1;
        for (const Clip &clip : clips)
            next = qMax(next, clip.group + 1);
        for (const int id : ids)
            if (Clip *clip = find(id))
                clip->group = next;
        return true;
    }
    bool changed = false;
    for (const int id : withGroups(ids))
        if (Clip *clip = find(id); clip && clip->group) {
            clip->group = 0;
            changed = true;
        }
    return changed;
}

QList<int> TimelineState::withGroups(const QList<int> &ids) const
{
    QList<int> result;
    QSet<int> groups;
    for (const int id : ids)
        if (const Clip *clip = find(id)) {
            if (!result.contains(id))
                result.append(id);
            if (clip->group)
                groups.insert(clip->group);
        }
    if (groups.isEmpty())
        return result;
    for (const Clip &clip : clips)
        if (clip.group && groups.contains(clip.group) && !result.contains(clip.id))
            result.append(clip.id);
    return result;
}

QVector<QPair<qint64, qint64>> TimelineState::gaps() const
{
    // Merge every clip's span, then read the holes between the merged runs.
    QVector<QPair<qint64, qint64>> spans;
    for (const Clip &clip : clips)
        spans.append({clip.start, clip.end()});
    std::sort(spans.begin(), spans.end());
    QVector<QPair<qint64, qint64>> holes;
    qint64 covered = 0;
    for (const auto &span : spans) {
        if (span.first > covered)
            holes.append({covered, span.first});
        covered = qMax(covered, span.second);
    }
    return holes;
}

bool TimelineState::closeGaps(qint64 from, qint64 to)
{
    // Every track moves by the same amount, so sync between tracks holds.
    // Locked tracks keep their place, so a gap only closes when nothing on a
    // locked track sits after it.
    bool changed = false;
    QVector<QPair<qint64, qint64>> holes = gaps();
    for (int i = holes.size() - 1; i >= 0; --i) {
        const qint64 start = qMax(holes[i].first, from);
        const qint64 end = to >= 0 ? qMin(holes[i].second, to) : holes[i].second;
        if (end <= start)
            continue;
        bool blocked = false;
        for (const Clip &clip : clips)
            if (!editable(clip.track) && clip.start >= end)
                blocked = true;
        if (blocked)
            continue;
        for (Clip &clip : clips)
            if (clip.start >= end)
                clip.start -= end - start;
        for (Marker &marker : markers)
            if (marker.frame >= end)
                marker.frame -= end - start;
        changed = true;
    }
    return changed;
}

bool TimelineState::link(const QList<int> &ids, bool linked)
{
    if (linked) {
        if (ids.size() < 2)
            return false;
        const int link = nextLink++;
        for (const int id : ids)
            if (Clip *clip = find(id))
                clip->link = link;
        return true;
    }
    bool changed = false;
    for (const int id : withLinked(ids))
        if (Clip *clip = find(id); clip && clip->link) {
            clip->link = 0;
            changed = true;
        }
    return changed;
}

bool TimelineState::addTrack(bool video)
{
    if (tracks.size() >= 64)
        return false;
    Track track;
    track.video = video;
    tracks.append(track);
    return true;
}

bool TimelineState::removeTrack(int track)
{
    if (!validTrack(track))
        return false;
    int sameKind = 0;
    for (const Track &t : tracks)
        sameKind += t.video == tracks[track].video;
    if (sameKind <= 1)
        return false;
    for (const Clip &clip : clips)
        if (clip.track == track)
            return false;
    tracks.removeAt(track);
    for (Clip &clip : clips)
        if (clip.track > track)
            --clip.track;
    return true;
}

Track *TimelineState::bus(int id)
{
    if (id >= kSubmixBase)
        return id - kSubmixBase < submixes.size() ? &submixes[id - kSubmixBase] : nullptr;
    return validTrack(id) ? &tracks[id] : nullptr;
}

const Track *TimelineState::bus(int id) const
{
    return const_cast<TimelineState *>(this)->bus(id);
}

bool TimelineState::setTrackFlag(int track, const QString &flag, const QVariant &value)
{
    Track *found = bus(track);
    if (!found)
        return false;
    Track &t = *found;
    if (flag == "output") {
        const int target = value.toInt();
        t.output = target >= 0 && target < submixes.size() && track < kSubmixBase ? target : -1;
        return true;
    }
    if (flag == "volume") {
        t.volume = qBound(-96.0, value.toDouble(), 15.0);
        return true;
    }
    if (flag == "pan") {
        t.pan = qBound(-100.0, value.toDouble(), 100.0);
        return true;
    }
    if (flag == "name") {
        t.name = value.toString().left(64);
        return true;
    }
    if (flag == "surroundY") {
        t.surroundY = qBound(-100.0, value.toDouble(), 100.0);
        return true;
    }
    if (flag == "center") {
        t.center = qBound(0.0, value.toDouble(), 100.0);
        return true;
    }
    if (flag == "lfe") {
        t.lfe = qBound(-96.0, value.toDouble(), 15.0);
        return true;
    }
    if (flag == "safe") {
        QStringList ids;
        for (const QVariant &id : value.toList())
            if (!id.toString().isEmpty() && !ids.contains(id.toString()))
                ids.append(id.toString());
        if (ids == t.safe)
            return false;
        t.safe = ids;
        return true;
    }
    if (flag == "routes") {
        t.routes.clear();
        for (const QVariant &r : value.toList())
            if (t.routes.size() < 32)
                t.routes.append(qBound(-1, r.toInt(), 31));
        return true;
    }
    bool *target = flag == "hidden" ? &t.hidden : flag == "muted" ? &t.muted : flag == "solo" ? &t.solo
                 : flag == "locked" ? &t.locked : flag == "syncLock" ? &t.syncLock : nullptr;
    if (!target || *target == value.toBool())
        return false;
    *target = value.toBool();
    return true;
}

bool TimelineState::toggleMarker(qint64 frame)
{
    if (frame < 0)
        return false;
    const int index = markerAt(frame);
    if (index >= 0)
        markers.removeAt(index);
    else {
        Marker marker;
        marker.frame = frame;
        markers.append(marker);
        std::sort(markers.begin(), markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
    }
    return true;
}

int TimelineState::markerAt(qint64 frame) const
{
    for (int i = 0; i < markers.size(); ++i)
        if (markers[i].frame == frame)
            return i;
    return -1;
}

bool TimelineState::setMarker(qint64 frame, const Marker &marker)
{
    const int index = markerAt(frame);
    if (index < 0)
        return false;
    Marker next = marker;
    next.id = markers[index].id; // the same marker, wherever it moves
    next.frame = qMax<qint64>(0, next.frame);
    next.duration = qMax<qint64>(0, next.duration);
    next.color = qBound(0, next.color, 7);
    next.name = next.name.left(200);
    next.comment = next.comment.left(4000);
    markers.removeAt(index);
    markers.removeIf([&](const Marker &m) { return m.frame == next.frame; });
    markers.append(next);
    std::sort(markers.begin(), markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
    return true;
}

void TimelineState::assignMarkerIds()
{
    int top = 0;
    bool needed = false;
    QSet<int> seen;
    for (const Marker &m : std::as_const(markers)) {
        if (m.id <= 0 || seen.contains(m.id))
            needed = true;
        else
            seen.insert(m.id);
        top = qMax(top, m.id);
    }
    if (!needed)
        return;
    seen.clear();
    for (Marker &m : markers) {
        if (m.id <= 0 || seen.contains(m.id))
            m.id = ++top;
        seen.insert(m.id);
    }
}

bool TimelineState::removeMarker(qint64 frame)
{
    const int index = markerAt(frame);
    if (index < 0)
        return false;
    markers.removeAt(index);
    return true;
}

bool TimelineState::setInOut(qint64 in, qint64 out)
{
    in = in < 0 ? -1 : in;
    out = out < 0 ? -1 : out;
    if (in >= 0 && out >= 0 && out <= in)
        out = -1;
    if (in == inPoint && out == outPoint)
        return false;
    inPoint = in;
    outPoint = out;
    return true;
}

QList<int> TimelineState::paste(const QVector<Clip> &source, qint64 at, bool insert)
{
    QList<int> ids;
    if (source.isEmpty())
        return ids;
    qint64 span = 0;
    for (const Clip &clip : source)
        span = qMax(span, clip.end());
    at = qMax<qint64>(0, at);
    if (insert) {
        QSet<int> receivers;
        for (const Clip &clip : source)
            receivers.insert(validTrack(clip.track) && tracks[clip.track].video == clip.video ? clip.track : trackOfKind(clip.video, 999));
        openGap(at, span, receivers);
    }
    QHash<int, int> links;
    for (Clip clip : source) {
        // Tracks beyond this sequence fall back to its last track of the kind.
        if (!validTrack(clip.track) || tracks[clip.track].video != clip.video)
            clip.track = trackOfKind(clip.video, 999);
        if (!clip.video && !accepts(clip.track, clip)) {
            const int other = compatibleAudioTrack(clip.track, clip.layout(), clip.start + at, clip.end() + at);
            if (other < 0)
                continue;
            clip.track = other;
        }
        if (!editable(clip.track))
            continue;
        clip.id = nextId++;
        clip.link = mapLink(*this, clip.link, &links);
        clip.start += at;
        clearRange(clip.track, clip.start, clip.end());
        clips.append(clip);
        ids.append(clip.id);
    }
    return ids;
}

// ---- Effects --------------------------------------------------------------------

bool TimelineState::addEffect(int id, const QString &type)
{
    Clip *clip = find(id);
    const EffectDef *def = effects::find(type);
    if (!clip || !def || def->intrinsic || def->video != clip->video || !editable(clip->track))
        return false;
    if (def->layer) {
        // Layers belong to graphics and stack above the existing ones, below
        // Motion and the effects.
        if (clip->kind != "title")
            return false;
        int at = 0;
        for (int i = 0; i < clip->effects.size(); ++i)
            if (effects::isLayer(clip->effects[i].type))
                at = i + 1;
        clip->effects.insert(at, effects::make(type));
        return true;
    }
    Effect added = effects::make(type);
    // Points on the picture start where Premiere puts them in this frame size.
    layerfx::fitDefaults(added, QSizeF(width, height));
    clip->effects.append(added);
    return true;
}

bool TimelineState::removeEffect(int id, int index)
{
    Clip *clip = find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || intrinsic(clip->effects[index].type)
        || !editable(clip->track))
        return false;
    clip->effects.removeAt(index);
    return true;
}

bool TimelineState::moveEffect(int id, int index, int to)
{
    Clip *clip = find(id);
    if (!clip || index < 0 || to < 0 || index >= clip->effects.size() || to >= clip->effects.size() || index == to
        || intrinsic(clip->effects[index].type) || intrinsic(clip->effects[to].type))
        return false;
    clip->effects.move(index, to);
    return true;
}

bool TimelineState::setEffectEnabled(int id, int index, bool enabled)
{
    Clip *clip = find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !editable(clip->track))
        return false;
    clip->effects[index].enabled = enabled;
    return true;
}

static const ParamDef *paramDef(const QString &type, const QString &key)
{
    if (const EffectDef *def = effects::find(type))
        for (const ParamDef &p : def->params)
            if (p.key == key)
                return &p;
    return nullptr;
}

// A switch (Bypass): each key holds its state until the next, so a key
// added anywhere, even before the first, holds too.
static bool isSwitch(const ParamDef &def)
{
    return def.min == 0 && def.max == 1 && def.step == 1 && def.choices.isEmpty();
}

bool TimelineState::setParam(int id, int index, const QString &key, double value, double keyTime)
{
    Clip *clip = find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !editable(clip->track) || !std::isfinite(value))
        return false;
    Effect &effect = clip->effects[index];
    const ParamDef *def = paramDef(effect.type, key);
    if (!def)
        return false;
    value = qBound(def->min, value, def->max);
    Param &param = effect.params[key];
    if (param.animated() && def->animatable)
        param.setKey(keyTime, value, isSwitch(*def) ? 1 : -1);
    else
        param.value = value;
    return true;
}

bool TimelineState::setAnimated(int id, int index, const QString &key, bool animated, double keyTime)
{
    Clip *clip = find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !editable(clip->track))
        return false;
    Effect &effect = clip->effects[index];
    const ParamDef *def = paramDef(effect.type, key);
    if (!def || !def->animatable)
        return false;
    Param &param = effect.params[key];
    if (animated == param.animated())
        return false;
    if (animated) {
        param.keys = {{keyTime, param.value, isSwitch(*def) ? 1 : 0}};
    } else {
        param.value = param.at(keyTime);
        param.keys.clear();
    }
    return true;
}

bool TimelineState::toggleKey(int id, int index, const QString &key, double keyTime)
{
    Clip *clip = find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !editable(clip->track))
        return false;
    Effect &effect = clip->effects[index];
    const ParamDef *def = paramDef(effect.type, key);
    if (!def || !def->animatable)
        return false;
    Param &param = effect.params[key];
    for (int i = 0; i < param.keys.size(); ++i)
        if (std::abs(param.keys[i].time - keyTime) < 0.5) {
            const double held = param.keys[i].value;
            param.keys.removeAt(i);
            if (param.keys.isEmpty())
                param.value = held;
            return true;
        }
    param.setKey(keyTime, param.at(keyTime), isSwitch(*def) ? 1 : -1);
    return true;
}

bool TimelineState::moveKey(int id, int index, const QString &key, double fromTime, double toTime, double value)
{
    Clip *clip = find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !editable(clip->track))
        return false;
    Effect &effect = clip->effects[index];
    const ParamDef *def = paramDef(effect.type, key);
    if (!def || !effect.params.contains(key))
        return false;
    return effect.params[key].moveKey(fromTime, toTime, qBound(def->min, value, def->max));
}

bool TimelineState::setKeyInterpolation(int id, int index, const QString &key, double time, int interpolation)
{
    Clip *clip = find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !editable(clip->track))
        return false;
    Effect &effect = clip->effects[index];
    if (!effect.params.contains(key))
        return false;
    return effect.params[key].setInterpolation(time, interpolation);
}

bool TimelineState::setString(int id, int index, const QString &key, const QString &value)
{
    Clip *clip = find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !editable(clip->track))
        return false;
    Effect &effect = clip->effects[index];
    effect.strings[key] = value.left(4000);
    if (clip->kind == "title" && effect.type == "text" && key == "text")
        clip->name = value.simplified().left(40);
    return true;
}

bool TimelineState::setClipValue(int id, const QString &key, const QVariant &value)
{
    Clip *clip = find(id);
    if (!clip || !editable(clip->track))
        return false;
    if (key == "name")
        clip->name = value.toString().left(256);
    else if (key == "label")
        clip->label = qBound(-1, value.toInt(), 15);
    else if (key == "enabled")
        clip->enabled = value.toBool();
    else if (key == "maintainPitch")
        clip->maintainPitch = value.toBool();
    else if (key == "stretchQuality")
        clip->stretchQuality = std::clamp(value.toInt(), 0, 2);
    else if (key == "stretchMode")
        clip->stretchMode = std::clamp(value.toInt(), 0, 2);
    else if (key == "ignoreTranscript")
        clip->ignoreTranscript = value.toBool();
    else if (key == "soundType")
        clip->soundType = QStringList{"", "dialogue", "music", "sfx", "ambience"}.contains(value.toString()) ? value.toString() : QString();
    else if (key == "channels")
        clip->channels = value.toInt() >= Clip::PairChannel ? std::min(value.toInt(), Clip::PairChannel + 15)
                       : value.toInt() >= Clip::PickChannel ? std::min(value.toInt(), Clip::PickChannel + 31) : std::clamp(value.toInt(), 0, 5);
    else if (key == "interpolation")
        clip->interpolation = std::clamp(value.toInt(), 0, 2);
    else if (key == "fieldMode")
        clip->fieldMode = clip->video ? std::clamp(value.toInt(), 0, 2) : 0;
    else if (key == "reverseFields")
        clip->reverseFields = clip->video && value.toBool();
    else if (key == "fieldOptions") {
        // Both Field Options settings at once: {mode, reverse}.
        const QVariantMap map = value.toMap();
        clip->fieldMode = clip->video ? std::clamp(map.value("mode").toInt(), 0, 2) : 0;
        clip->reverseFields = clip->video && map.value("reverse").toBool();
    }
    else if (key == "holdAt")
        clip->holdAt = clip->video && value.toDouble() >= 0 ? value.toDouble() : -1;
    else if (key == "holdFilters")
        clip->holdFilters = value.toBool();
    else if (key == "fit")
        clip->fit = std::clamp(value.toInt(), -1, 1);
    else if (key == "colorClip") {
        QVariantMap out;
        const QVariantMap in = value.toMap();
        if (in.contains("gamutCompress"))
            out["gamutCompress"] = in.value("gamutCompress").toBool();
        if (in.contains("exposure"))
            out["exposure"] = std::clamp(in.value("exposure").toDouble(), -4.0, 4.0);
        if (in.contains("highlightSat"))
            out["highlightSat"] = std::clamp(in.value("highlightSat").toDouble(), 0.0, 1.0);
        if (in.contains("knee"))
            out["knee"] = std::clamp(in.value("knee").toDouble(), 0.3, 0.98);
        clip->colorClip = clip->video ? out : QVariantMap();
    }
    else
        return false;
    return true;
}

// ---- Navigation -----------------------------------------------------------------

qint64 TimelineState::snap(qint64 frame, qint64 threshold, const QSet<int> &exclude, qint64 playhead, bool *snapped) const
{
    qint64 best = frame, bestDistance = threshold + 1;
    auto consider = [&](qint64 candidate) {
        const qint64 distance = std::abs(candidate - frame);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = candidate;
        }
    };
    consider(0);
    if (playhead >= 0)
        consider(playhead);
    for (const Marker &marker : markers) {
        consider(marker.frame);
        if (marker.duration > 0)
            consider(marker.frame + marker.duration);
    }
    if (inPoint >= 0)
        consider(inPoint);
    if (outPoint >= 0)
        consider(outPoint);
    for (const Clip &clip : clips)
        if (!exclude.contains(clip.id)) {
            consider(clip.start);
            consider(clip.end());
        }
    if (snapped)
        *snapped = bestDistance <= threshold;
    return bestDistance <= threshold ? best : frame;
}

qint64 TimelineState::nextEdit(qint64 frame) const
{
    qint64 best = kHuge;
    for (const Clip &clip : clips) {
        if (clip.start > frame)
            best = qMin(best, clip.start);
        if (clip.end() > frame)
            best = qMin(best, clip.end());
    }
    return best == kHuge ? frame : best;
}

qint64 TimelineState::previousEdit(qint64 frame) const
{
    qint64 best = -1;
    for (const Clip &clip : clips) {
        if (clip.start < frame)
            best = qMax(best, clip.start);
        if (clip.end() < frame)
            best = qMax(best, clip.end());
    }
    return best < 0 ? 0 : best;
}

// ---- Files ----------------------------------------------------------------------

static QJsonObject paramToJson(const Param &param)
{
    QJsonArray keys;
    for (const Keyframe &key : param.keys)
        keys.append(keyframeToJson(key));
    return {{"value", param.value}, {"keys", keys}};
}

static Param paramFromJson(const QJsonValue &json)
{
    Param param;
    const QJsonObject object = json.toObject();
    param.value = object.value("value").toDouble();
    for (const QJsonValue key : object.value("keys").toArray()) {
        Keyframe k;
        if (keyframeFromJson(key.toArray(), k))
            param.keys.append(k);
    }
    std::sort(param.keys.begin(), param.keys.end(), [](const Keyframe &a, const Keyframe &b) { return a.time < b.time; });
    return param;
}

QJsonObject effectToJson(const Effect &effect)
{
    QJsonObject params;
    for (auto it = effect.params.begin(); it != effect.params.end(); ++it) {
        if (it->keys.isEmpty()) {
            params.insert(it.key(), it->value);
            continue;
        }
        QJsonArray keys;
        for (const Keyframe &key : it->keys)
            keys.append(keyframeToJson(key));
        params.insert(it.key(), QJsonObject{{"value", it->value}, {"keys", keys}});
    }
    return {{"type", effect.type}, {"enabled", effect.enabled}, {"params", params},
            {"strings", QJsonObject::fromVariantMap(effect.strings)}};
}

Effect effectFromJson(const QJsonObject &json)
{
    Effect effect = effects::make(json.value("type").toString());
    effect.enabled = json.value("enabled").toBool(true);
    const QJsonObject params = json.value("params").toObject();
    for (auto it = params.begin(); it != params.end(); ++it) {
        Param param;
        if (it.value().isObject()) {
            const QJsonObject object = it.value().toObject();
            param.value = object.value("value").toDouble();
            for (const QJsonValue key : object.value("keys").toArray()) {
                Keyframe k;
                if (keyframeFromJson(key.toArray(), k))
                    param.keys.append(k);
            }
            std::sort(param.keys.begin(), param.keys.end(), [](const Keyframe &a, const Keyframe &b) { return a.time < b.time; });
        } else {
            param.value = it.value().toDouble();
        }
        if (std::isfinite(param.value))
            effect.params.insert(it.key(), param);
    }
    const QVariantMap strings = json.value("strings").toObject().toVariantMap();
    for (auto it = strings.begin(); it != strings.end(); ++it)
        effect.strings.insert(it.key(), it.value().toString());
    return effect;
}

static QJsonArray markersToJson(const QVector<Marker> &list)
{
    QJsonArray array;
    for (const Marker &marker : list)
        array.append(QJsonObject{{"frame", double(marker.frame)}, {"duration", double(marker.duration)},
                                 {"name", marker.name}, {"comment", marker.comment}, {"color", marker.color},
                                 {"type", marker.type}, {"url", marker.url}, {"target", marker.target}});
    return array;
}

static Marker markerFromJson(const QJsonObject &object)
{
    Marker marker;
    marker.frame = qint64(object.value("frame").toDouble());
    marker.duration = qint64(object.value("duration").toDouble());
    marker.name = object.value("name").toString();
    marker.comment = object.value("comment").toString();
    marker.color = object.value("color").toInt();
    marker.type = object.value("type").toString();
    marker.url = object.value("url").toString();
    marker.target = object.value("target").toString();
    return marker;
}

QJsonObject TimelineState::toJson() const
{
    auto trackJson = [](const Track &track) {
        return QJsonObject{{"video", track.video}, {"hidden", track.hidden}, {"muted", track.muted},
                                      {"solo", track.solo}, {"locked", track.locked}, {"syncLock", track.syncLock},
                                      {"keyframes", track.keyframes}, {"volume", track.volume},
                                      {"pan", track.pan}, {"name", track.name}, {"height", track.height},
                                      {"automation", track.automation}, {"kind", track.kind}, {"output", track.output},
                                      {"surroundY", track.surroundY}, {"center", track.center}, {"lfe", track.lfe},
                                      {"routes", [&track] { QJsonArray a; for (int r : track.routes) a.append(r); return a; }()},
                                      {"sends", [&track] {
                                           QJsonArray list;
                                           for (const Send &send : track.sends)
                                               list.append(QJsonObject{{"target", send.target}, {"level", send.level}, {"pre", send.preFader}});
                                           return list;
                                       }()},
                                      {"volumeAuto", paramToJson(track.volumeAuto)}, {"panAuto", paramToJson(track.panAuto)},
                                      {"safe", QJsonArray::fromStringList(track.safe)}, {"frozen", track.frozen},
                                      {"effects", [&track] {
                                           QJsonArray list;
                                           for (const Effect &e : track.effects)
                                               list.append(effectToJson(e));
                                           return list;
                                       }()}};
    };
    QJsonArray trackArray, submixArray;
    for (const Track &track : tracks)
        trackArray.append(trackJson(track));
    for (const Track &track : submixes)
        submixArray.append(trackJson(track));
    QJsonArray clipArray;
    for (const Clip &clip : clips) {
        QJsonArray effectArray;
        for (const Effect &effect : clip.effects)
            effectArray.append(effectToJson(effect));
        QJsonObject clipObject{
            {"id", clip.id}, {"kind", clip.kind}, {"path", clip.path}, {"sequenceId", clip.sequenceId},
            {"name", clip.name}, {"track", clip.track}, {"start", double(clip.start)},
            {"duration", double(clip.duration)}, {"in", double(clip.in)}, {"sourceUs", double(clip.sourceUs)},
            {"speed", clip.speed}, {"reverse", clip.reverse}, {"maintainPitch", clip.maintainPitch}, {"stretchQuality", clip.stretchQuality}, {"stretchMode", clip.stretchMode}, {"soundType", clip.soundType}, {"ignoreTranscript", clip.ignoreTranscript}, {"channels", clip.channels}, {"sourceChannels", clip.sourceChannels}, {"interpolation", clip.interpolation}, {"fieldMode", clip.fieldMode}, {"reverseFields", clip.reverseFields}, {"angle", clip.angle}, {"video", clip.video},
            {"holdAt", clip.holdAt}, {"holdFilters", clip.holdFilters}, {"fit", clip.fit}, {"link", clip.link}, {"group", clip.group},
            {"colorClip", QJsonObject::fromVariantMap(clip.colorClip)},
            {"label", clip.label}, {"enabled", clip.enabled}, {"effects", effectArray},
            {"transIn", double(clip.transIn)}, {"transOut", double(clip.transOut)},
            {"transInType", clip.transInType}, {"transOutType", clip.transOutType},
            {"transInSettings", QJsonObject::fromVariantMap(clip.transInSettings)},
            {"transOutSettings", QJsonObject::fromVariantMap(clip.transOutSettings)},
            {"item", QJsonObject::fromVariantMap(clip.item)},
            {"markers", markersToJson(clip.markers)}};
        if (clip.headSec >= 0)
            clipObject.insert("headSec", clip.headSec);
        if (clip.tailSec >= 0)
            clipObject.insert("tailSec", clip.tailSec);
        clipArray.append(clipObject);
    }
    const QJsonArray markerArray = markersToJson(markers);
    return QJsonObject{{"startTimecode", double(startTimecode)},
                       {"fps", QJsonArray{fpsNum, fpsDen}},
                       {"size", QJsonArray{width, height}},
                       {"formatSet", formatSet},
                       {"dropFrame", dropFrame},
                       {"multicam", multicam},
                       {"settings", settings.toJson()},
                       {"showCaptions", showCaptions},
                       {"captions", [this] {
                            QJsonArray list;
                            for (const Caption &c : captions)
                                list.append(captionToJson(c));
                            return list;
                        }()},
                       {"captionTracks", captionTracksToJson(*this)},
                       {"activeCaptionTrack", activeCaptionTrack},
                       {"captionStyles", captionStylesToJson(*this)},
                       {"textStyles", [this] {
                            QJsonArray list;
                            for (const TextStyle &s : textStyles)
                                list.append(QJsonObject{{"id", s.id}, {"name", s.name}, {"look", effectToJson(s.look)}});
                            return list;
                        }()},
                       {"masterEffects", [this] {
                            QJsonObject map;
                            for (auto it = masterEffects.begin(); it != masterEffects.end(); ++it) {
                                QJsonArray list;
                                for (const Effect &e : it.value())
                                    list.append(effectToJson(e));
                                if (!list.isEmpty())
                                    map.insert(it.key(), list);
                            }
                            return map;
                        }()},
                       {"sequenceStyle", [this] {
                            QJsonArray list;
                            for (const Effect &e : style.effects)
                                list.append(effectToJson(e));
                            return list;
                        }()},
                       {"nextId", nextId},
                       {"nextLink", nextLink},
                       {"in", double(inPoint)},
                       {"out", double(outPoint)},
                       {"workIn", double(workIn)},
                       {"workOut", double(workOut)},
                       {"masterVolume", masterVolume}, {"masterAuto", paramToJson(masterAuto)}, {"masterAutomation", masterAutomation}, {"masterSafe", masterSafe},
                       {"markers", markerArray},
                       {"tracks", trackArray},
                       {"submixes", submixArray},
                       {"clips", clipArray}};
}

TimelineState TimelineState::fromJson(const QJsonObject &json, QString *error)
{
    TimelineState state;
    if (!json.value("tracks").isArray() || !json.value("clips").isArray()) {
        if (error)
            *error = QStringLiteral("The project has no sequence.");
        return makeDefault();
    }
    const QJsonArray fps = json.value("fps").toArray();
    state.startTimecode = json.value("startTimecode").toInteger(0);
    state.fpsNum = fps.at(0).toInt(30);
    state.fpsDen = fps.at(1).toInt(1);
    const QJsonArray size = json.value("size").toArray();
    state.width = size.at(0).toInt(1920);
    state.height = size.at(1).toInt(1080);
    state.formatSet = json.value("formatSet").toBool();
    state.dropFrame = json.value("dropFrame").toBool(true);
    state.multicam = json.value("multicam").toBool();
    state.settings = SequenceSettings::fromJson(json.value("settings").toObject());
    state.showCaptions = json.value("showCaptions").toBool(true);
    for (const QJsonValue value : json.value("captions").toArray()) {
        const QJsonObject o = value.toObject();
        Caption c{o.value("id").toInt(), qint64(o.value("start").toDouble()), qint64(o.value("duration").toDouble()),
                  o.value("text").toString(), qMax(0, o.value("track").toInt()), qMax(0, o.value("style").toInt())};
        c.words = o.value("words").toArray();
        c.place = o.value("place").toString();
        if (c.id > 0 && c.duration > 0 && c.start >= 0)
            state.captions.append(c);
    }
    captionsFromJson(state, json);
    for (const QJsonValue value : json.value("textStyles").toArray()) {
        const QJsonObject o = value.toObject();
        TimelineState::TextStyle style{o.value("id").toInt(), o.value("name").toString(), effectFromJson(o.value("look").toObject())};
        if (style.id > 0 && style.look.type == "text")
            state.textStyles.append(style);
    }
    const QJsonObject masters = json.value("masterEffects").toObject();
    for (auto it = masters.begin(); it != masters.end(); ++it) {
        QVector<Effect> list;
        for (const QJsonValue value : it.value().toArray()) {
            const Effect e = effectFromJson(value.toObject());
            if (const EffectDef *def = effects::find(e.type); def && !def->intrinsic && !def->layer)
                list.append(e);
        }
        if (!list.isEmpty())
            state.masterEffects.insert(it.key(), list);
    }
    for (const QJsonValue value : json.value("sequenceStyle").toArray()) {
        const Effect e = effectFromJson(value.toObject());
        if (const EffectDef *def = effects::find(e.type); def && def->video && !def->intrinsic && !def->layer)
            state.style.effects.append(e);
    }
    std::sort(state.captions.begin(), state.captions.end(), [](const Caption &a, const Caption &b) { return a.start < b.start; });
    state.nextId = json.value("nextId").toInt(1);
    state.nextLink = json.value("nextLink").toInt(1);
    state.inPoint = qint64(json.value("in").toDouble(-1));
    state.outPoint = qint64(json.value("out").toDouble(-1));
    state.workIn = qMax<qint64>(-1, qint64(json.value("workIn").toDouble(-1)));
    state.workOut = qMax<qint64>(-1, qint64(json.value("workOut").toDouble(-1)));
    state.masterVolume = json.value("masterVolume").toDouble(0);
    if (json.contains("masterAuto"))
        state.masterAuto = paramFromJson(json.value("masterAuto"));
    state.masterAutomation = json.value("masterAutomation").toString("read");
    state.masterSafe = json.value("masterSafe").toBool();
    if (!QStringList{"off", "read", "latch", "touch", "write"}.contains(state.masterAutomation))
        state.masterAutomation = "read";
    for (const QJsonValue value : json.value("markers").toArray()) {
        Marker marker;
        if (value.isObject()) {
            marker = markerFromJson(value.toObject());
        } else {
            marker.frame = qint64(value.toDouble()); // version 1: frames only
        }
        state.markers.append(marker);
    }
    auto readTrack = [](const QJsonObject &object) {
        Track track;
        track.video = object.value("video").toBool(true);
        track.hidden = object.value("hidden").toBool();
        track.muted = object.value("muted").toBool();
        track.solo = object.value("solo").toBool();
        track.locked = object.value("locked").toBool();
        track.syncLock = object.value("syncLock").toBool(true);
        track.frozen = object.value("frozen").toString();
        const QString keyframes = object.value("keyframes").toString();
        track.keyframes = keyframes == "track" || keyframes == "none" || keyframes == "timeRemap" ? keyframes : QString();
        track.volume = object.value("volume").toDouble(0);
        track.pan = object.value("pan").toDouble(0);
        track.name = object.value("name").toString();
        track.height = std::clamp(object.value("height").toInt(), 0, 400);
        const QString mode = object.value("automation").toString("read");
        track.automation = QStringList{"off", "read", "latch", "touch", "write"}.contains(mode) ? mode : QString("read");
        track.kind = object.value("kind").toString();
        track.surroundY = std::clamp(object.value("surroundY").toDouble(100), -100.0, 100.0);
        track.center = std::clamp(object.value("center").toDouble(0), 0.0, 100.0);
        track.lfe = std::clamp(object.value("lfe").toDouble(-96), -96.0, 15.0);
        for (const QJsonValue r : object.value("routes").toArray())
            if (track.routes.size() < 32)
                track.routes.append(std::clamp(r.toInt(-1), -1, 31));
        track.volumeAuto = paramFromJson(object.value("volumeAuto"));
        track.panAuto = paramFromJson(object.value("panAuto"));
        for (const QJsonValue id : object.value("safe").toArray())
            if (!id.toString().isEmpty() && !track.safe.contains(id.toString()))
                track.safe.append(id.toString());
        for (const QJsonValue fx : object.value("effects").toArray())
            if (track.effects.size() < 5)
                track.effects.append(effectFromJson(fx.toObject()));
        track.output = object.value("output").toInt(-1);
        for (const QJsonValue send : object.value("sends").toArray())
            if (track.sends.size() < 5) {
                const QJsonObject o = send.toObject();
                track.sends.append(Send{o.value("target").toInt(-1), std::clamp(o.value("level").toDouble(), -96.0, 15.0), o.value("pre").toBool()});
            }
        return track;
    };
    for (const QJsonValue value : json.value("tracks").toArray())
        state.tracks.append(readTrack(value.toObject()));
    for (const QJsonValue value : json.value("submixes").toArray()) {
        Track submix = readTrack(value.toObject());
        submix.video = false;
        submix.output = -1; // submixes go to the Mix
        submix.sends.clear();
        if (state.submixes.size() < 16)
            state.submixes.append(submix);
    }
    // Outputs and sends that name a submix that isn't there go to the Mix.
    for (Track &track : state.tracks) {
        if (track.output >= state.submixes.size())
            track.output = -1;
        for (Send &send : track.sends)
            if (send.target >= state.submixes.size())
                send.target = -1;
    }
    for (const QJsonValue value : json.value("clips").toArray()) {
        const QJsonObject object = value.toObject();
        Clip clip;
        clip.id = object.value("id").toInt();
        clip.kind = object.value("kind").toString("media");
        clip.path = object.value("path").toString();
        clip.sequenceId = object.value("sequenceId").toInt();
        clip.name = object.value("name").toString();
        clip.track = object.value("track").toInt(-1);
        clip.start = qint64(object.value("start").toDouble());
        clip.duration = qint64(object.value("duration").toDouble());
        clip.in = qint64(object.value("in").toDouble());
        clip.sourceUs = qint64(object.value("sourceUs").toDouble(-1));
        clip.speed = object.value("speed").toDouble(1);
        clip.reverse = object.value("reverse").toBool();
        clip.headSec = object.value("headSec").toDouble(-1);
        clip.tailSec = object.value("tailSec").toDouble(-1);
        clip.maintainPitch = object.value("maintainPitch").toBool();
        clip.stretchQuality = std::clamp(object.value("stretchQuality").toInt(), 0, 2);
        clip.stretchMode = std::clamp(object.value("stretchMode").toInt(), 0, 2);
        clip.soundType = object.value("soundType").toString();
        clip.ignoreTranscript = object.value("ignoreTranscript").toBool();
        clip.item = object.value("item").toObject().toVariantMap();
        clip.channels = object.value("channels").toInt() >= Clip::PairChannel ? std::min(object.value("channels").toInt(), Clip::PairChannel + 15)
                      : object.value("channels").toInt() >= Clip::PickChannel ? std::min(object.value("channels").toInt(), Clip::PickChannel + 31)
                                                                                : std::clamp(object.value("channels").toInt(), 0, 5);
        clip.sourceChannels = std::clamp(object.value("sourceChannels").toInt(), 0, 32);
        clip.interpolation = std::clamp(object.value("interpolation").toInt(), 0, 2);
        clip.fieldMode = std::clamp(object.value("fieldMode").toInt(), 0, 2);
        clip.reverseFields = object.value("reverseFields").toBool();
        clip.angle = std::max(-64, object.value("angle").toInt()); // below 0: Multi-Camera off, -(angle + 1)
        clip.holdAt = object.value("holdAt").toDouble(-1);
        clip.holdFilters = object.value("holdFilters").toBool();
        clip.fit = std::clamp(object.value("fit").toInt(-1), -1, 1);
        clip.colorClip = object.value("colorClip").toObject().toVariantMap();
        clip.video = object.value("video").toBool(true);
        clip.link = object.value("link").toInt();
        clip.group = qMax(0, object.value("group").toInt());
        clip.label = object.value("label").toInt(-1);
        clip.enabled = object.value("enabled").toBool(true);
        clip.transIn = qint64(object.value("transIn").toDouble());
        clip.transOut = qint64(object.value("transOut").toDouble());
        clip.transInType = object.value("transInType").toString("dissolve");
        clip.transOutType = object.value("transOutType").toString("dissolve");
        clip.transInSettings = object.value("transInSettings").toObject().toVariantMap();
        clip.transOutSettings = object.value("transOutSettings").toObject().toVariantMap();
        for (const QJsonValue marker : object.value("markers").toArray())
            if (marker.isObject())
                clip.markers.append(markerFromJson(marker.toObject()));
        if (object.contains("effects")) {
            for (const QJsonValue effect : object.value("effects").toArray())
                clip.effects.append(effectFromJson(effect.toObject()));
        } else {
            // Version 1 projects kept Motion, Opacity and Volume as fields.
            addDefaultEffects(clip);
            if (clip.video) {
                Effect *motion = clip.effect("motion");
                motion->params["x"].value = object.value("x").toDouble();
                motion->params["y"].value = object.value("y").toDouble();
                motion->params["scale"].value = object.value("scale").toDouble(1) * 100;
                motion->params["rotation"].value = object.value("rotation").toDouble();
                clip.effect("opacity")->params["opacity"].value = object.value("opacity").toDouble(1) * 100;
            } else {
                const double linear = object.value("volume").toDouble(1);
                clip.effect("volume")->params["level"].value = linear <= 0.0001 ? -96 : 20 * std::log10(linear);
            }
            if (!clip.video)
                clip.transInType = clip.transOutType = "crossfade";
        }
        state.clips.append(clip);
    }
    // Audio Invert, Channel Mixer and Echo were saved under the video
    // effects' type names; on audio they're the audio ones. (Master clip
    // effects have no side, so they go by their parameters.) An audio Echo
    // saved then carries the video Echo's parameters, so it starts over
    // from its own defaults.
    auto audioType = [](Effect &e, bool known) {
        if (e.type == QLatin1String("invert") && (known || e.params.isEmpty()))
            e.type = QStringLiteral("audioInvert");
        else if (e.type == QLatin1String("channelMixer") && (known || e.params.contains(QStringLiteral("ll"))))
            e.type = QStringLiteral("audioChannelMixer");
        else if (e.type == QLatin1String("echo") && (known || e.params.contains(QStringLiteral("delay")))) {
            const bool enabled = e.enabled;
            if (e.params.contains(QStringLiteral("delay")))
                e.type = QStringLiteral("audioEcho");
            else
                e = effects::make(QStringLiteral("audioEcho"));
            e.enabled = enabled;
        }
    };
    for (Clip &clip : state.clips)
        if (!clip.video)
            for (Effect &e : clip.effects)
                audioType(e, true);
    for (Track &track : state.tracks)
        if (!track.video)
            for (Effect &e : track.effects)
                audioType(e, true);
    for (Track &track : state.submixes)
        for (Effect &e : track.effects)
            audioType(e, true);
    for (QVector<Effect> &list : state.masterEffects)
        for (Effect &e : list)
            audioType(e, false);
    state.sanitize();
    return state;
}

void TimelineState::sanitize()
{
    if (fpsNum <= 0 || fpsDen <= 0 || fps() > 240 || fps() < 1) {
        fpsNum = 30;
        fpsDen = 1;
    }
    width = qBound(16, width & ~1, 16384);
    height = qBound(16, height & ~1, 16384);
    if (!std::isfinite(masterVolume))
        masterVolume = 0;
    masterVolume = qBound(-96.0, masterVolume, 15.0);

    bool hasVideo = false, hasAudio = false;
    for (Track &track : tracks) {
        (track.video ? hasVideo : hasAudio) = true;
        track.volume = std::isfinite(track.volume) ? qBound(-96.0, track.volume, 15.0) : 0;
        track.pan = std::isfinite(track.pan) ? qBound(-100.0, track.pan, 100.0) : 0;
    }
    if (!hasVideo)
        tracks.prepend(Track{});
    if (!hasAudio) {
        Track track;
        track.video = false;
        tracks.append(track);
    }
    while (tracks.size() > 64)
        tracks.removeLast();

    QSet<int> ids;
    int maxId = 0, maxLink = 0;
    for (int i = clips.size() - 1; i >= 0; --i) {
        Clip &clip = clips[i];
        static const QStringList synthetic{"title", "matte", "black", "transparent", "bars", "hdBars", "adjustment", "leader"};
        const bool hasSource = synthetic.contains(clip.kind) || (clip.kind == "sequence" && clip.sequenceId > 0)
                               || (clip.kind == "media" && !clip.path.isEmpty());
        if (!validTrack(clip.track) || tracks[clip.track].video != clip.video || clip.duration <= 0 || clip.start < 0
            || !hasSource || (clip.kind == "title" && !clip.video)) {
            clips.removeAt(i);
            continue;
        }
        clip.in = qMax<qint64>(0, clip.in);
        clip.speed = std::isfinite(clip.speed) ? qBound(0.01, clip.speed, 100.0) : 1;
        clip.transIn = qBound<qint64>(0, clip.transIn, clip.duration);
        clip.transOut = qBound<qint64>(0, clip.transOut, clip.duration);
        if (!effects::transitionTypes(clip.video).contains(clip.transInType))
            clip.transInType = clip.video ? "dissolve" : "crossfade";
        if (!effects::transitionTypes(clip.video).contains(clip.transOutType))
            clip.transOutType = clip.video ? "dissolve" : "crossfade";
        // Unknown or mismatched effects are dropped; the intrinsic ones are
        // always present.
        clip.effects.removeIf([&](const Effect &e) {
            const EffectDef *def = effects::find(e.type);
            return !def || def->video != clip.video;
        });
        const QStringList required = clip.video ? QStringList{"motion", "opacity"} : QStringList{"volume", "panner"};
        for (const QString &type : required)
            if (!clip.effect(type))
                clip.effects.append(effects::make(type));
        if (clip.video && !clip.effect("timeRemap")) {
            int at = 0;
            while (at < clip.effects.size() && clip.effects[at].type != "opacity")
                ++at;
            clip.effects.insert(qMin(at + 1, int(clip.effects.size())), effects::make("timeRemap"));
        }
        // Channel Volume came later: older projects get it after Volume.
        if (!clip.video && !clip.effect("channelGain")) {
            int at = 0;
            while (at < clip.effects.size() && clip.effects[at].type != "volume")
                ++at;
            clip.effects.insert(qMin(at + 1, int(clip.effects.size())), effects::make("channelGain"));
        }
        if (clip.kind != "title")
            clip.effects.removeIf([](const Effect &e) { return effects::isLayer(e.type); });
        if (clip.kind == "matte" && !clip.effect("matte"))
            clip.effects.prepend(effects::make("matte"));
        maxLink = qMax(maxLink, clip.link);
    }
    for (Clip &clip : clips) {
        if (clip.id <= 0 || ids.contains(clip.id))
            clip.id = 0;
        else
            ids.insert(clip.id);
        maxId = qMax(maxId, clip.id);
    }
    nextId = qMax(nextId, maxId + 1);
    for (Clip &clip : clips)
        if (clip.id == 0)
            clip.id = nextId++;
    nextLink = qMax(nextLink, maxLink + 1);

    markers.removeIf([](const Marker &m) { return m.frame < 0; });
    std::sort(markers.begin(), markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
    markers.erase(std::unique(markers.begin(), markers.end(), [](const Marker &a, const Marker &b) { return a.frame == b.frame; }),
                  markers.end());
    for (Marker &m : markers) {
        m.duration = qMax<qint64>(0, m.duration);
        m.color = qBound(0, m.color, 7);
    }
    assignMarkerIds();
    if (inPoint < -1) inPoint = -1;
    if (outPoint < -1 || (inPoint >= 0 && outPoint >= 0 && outPoint <= inPoint)) outPoint = -1;
}
