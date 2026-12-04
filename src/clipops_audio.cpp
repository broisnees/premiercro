// ClipOps' Audacity-style sound editing: process a clip's audio in place
// (rendered to a new WAV), mark what it hears, show its statistics, and
// generate tones, noise and rhythms as new media.
#include "clipops.h"
#include <QSaveFile>

#include "audiodecoder.h"
#include "audiofx.h"
#include "audiodsp.h"
#include "audioprocess.h"
#include "compositor.h"
#include "effects.h"
#include "mediainfo.h"
#include "mediapool.h"
#include "timeline.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QPointer>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QFileInfo>
#include <QJsonObject>
#include <cmath>

namespace {

QString freePath(const QString &folder, const QString &base, const QString &suffix)
{
    QString path = QDir(folder).filePath(base + '.' + suffix);
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = QDir(folder).filePath(QStringLiteral("%1 %2.%3").arg(base).arg(n).arg(suffix));
    return path;
}

audioprocess::Curve curveOf(const QVariantMap &o)
{
    return audioprocess::Curve(std::clamp(o.value("curve", 0).toInt(), 0, 4));
}

// The clip's sound from its media (folded or picked as it plays), with up
// to `handle` frames either side; `before` gets how many came first.
std::vector<float> readClip(const TimelineState &state, const Clip &clip, int64_t handle, int64_t *before, int64_t *body)
{
    const int rate = state.sampleRate();
    AudioDecoder decoder(clip.path, rate);
    if (!decoder.isOpen())
        return {};
    if (clip.channels >= Clip::PairChannel)
        decoder.setPick(2 * (clip.channels - Clip::PairChannel), 2 * (clip.channels - Clip::PairChannel) + 1);
    else
        decoder.setPick(clip.channels >= Clip::PickChannel ? clip.channels - Clip::PickChannel : -1);
    decoder.setSurround(clip.channels == Clip::Surround51);
    const int64_t start = state.framesToSamples(clip.in);
    const int64_t length = state.framesToSamples(clip.duration);
    const int64_t total = clip.sourceUs > 0 ? int64_t(double(clip.sourceUs) * rate / 1e6) : start + length + handle;
    const int64_t first = std::max<int64_t>(0, start - handle);
    const int64_t last = std::min(total, start + length + handle);
    if (last <= first)
        return {};
    std::vector<float> out(size_t(last - first) * 2);
    for (int64_t at = first; at < last; at += 8192) {
        const int n = int(std::min<int64_t>(8192, last - at));
        decoder.read(at, n, out.data() + size_t(at - first) * 2);
    }
    *before = start - first;
    *body = std::min(length, last - start);
    return out;
}

}

// What processing one batch made, worked out off the GUI thread; the
// timeline changes in applyProcessed.
struct ProcessedAudio {
    int id;
    QString original, made;
    qint64 oldIn, newIn, oldDuration, newDuration;
    QVariantList effects; // baked in
    qint64 madeUs = 0;    // the new file's length
};
struct ProcessedBatch {
    QVector<ProcessedAudio> done;
    QStringList skipped, failed;
};

namespace {

const QStringList &processOps()
{
    static const QStringList ops{"normalize", "loudness", "amplify", "reverse", "fadeIn", "fadeOut", "studioFadeOut", "adjustableFade",
                                 "silence", "repair", "clipFix", "dropouts", "removeDc", "truncateSilence", "applyEffects",
                                 "changeSpeed", "changeTempo", "changePitch", "paulstretch", "bleep", "mono", "resample", "reverseReverb", "matchEq", "spectralEdit",
                                 "wowFlutter", "spectralRepair", "drawSamples"};
    return ops;
}

// Reads, processes and writes each clip's audio; thread-safe (works on a
// copy of the state, touches no QObject). `progress` 0..1 returns false
// to stop.
ProcessedBatch processClips(const TimelineState &state, const QVariantList &ids, const QString &op, const QVariantMap &o, const QString &folder,
                            const std::function<bool(double)> &progress)
{
    namespace ap = audioprocess;
    ProcessedBatch batch;
    const int rate = state.sampleRate();
    QDir().mkpath(folder);
    using Done = ProcessedAudio;
    QVector<Done> &done = batch.done;
    QStringList &skipped = batch.skipped;
    // Match EQ: the reference clip's sound, what the others are matched to.
    const int referenceId = op == "matchEq" ? o.value("reference", -1).toInt() : -1;
    ap::Buffer reference;
    if (op == "matchEq") {
        const Clip *ref = state.find(referenceId);
        if (!ref || ref->video || ref->kind != "media")
            return batch;
        int64_t before = 0, body = 0;
        const std::vector<float> all = readClip(state, *ref, rate, &before, &body);
        if (body <= 0)
            return batch;
        reference.assign(all.begin() + ptrdiff_t(before) * 2, all.begin() + ptrdiff_t(before + body) * 2);
    }
    for (qsizetype index = 0; index < ids.size(); ++index) {
        if (progress && !progress(double(index) / double(ids.size())))
            return {};
        // Progress within this clip.
        auto within = [&](double f) { return !progress || progress((double(index) + f) / double(ids.size())); };
        const Clip *clip = state.find(ids[index].toInt());
        if (!clip || clip->video || clip->kind != "media" || !state.editable(clip->track) || clip->id == referenceId)
            continue;
        if (std::abs(clip->speed - 1) > 1e-9 || clip->reverse || std::abs(MediaInfo::interpretation(clip->path) - 1) > 1e-6) {
            skipped << clip->name;
            continue;
        }
        int64_t before = 0, body = 0;
        std::vector<float> all = readClip(state, *clip, rate, &before, &body);
        if (all.empty() || body <= 0)
            continue;
        ap::Buffer part(all.begin() + ptrdiff_t(before) * 2, all.begin() + ptrdiff_t(before + body) * 2);
        // A range inside the clip: In/Out where they cover part of it.
        int64_t from = 0, to = body;
        if (state.inPoint >= 0 && state.outPoint > state.inPoint) {
            const qint64 a = std::max(clip->start, state.inPoint), b = std::min(clip->end(), state.outPoint);
            if (b > a) {
                from = state.framesToSamples(a - clip->start);
                to = std::min(body, int64_t(state.framesToSamples(b - clip->start)));
            }
        }
        // An exact range in seconds into the clip (the Sample View's
        // selection, a Spectral Repair box) over In/Out.
        if (o.contains("fromSec")) {
            from = std::clamp<int64_t>(std::llround(o.value("fromSec").toDouble() * rate), 0, body);
            to = std::clamp<int64_t>(std::llround(o.value("toSec").toDouble() * rate), from, body);
        }
        const int64_t seconds = int64_t(o.value("seconds", 1.0).toDouble() * rate);
        QVariantList baked;
        int64_t newIn = before;
        if (op == "normalize") {
            ap::normalize(part, o.value("peak", -1.0).toDouble(), o.value("removeDc", true).toBool(), o.value("independent", false).toBool());
        } else if (op == "loudness") {
            // A standard, when chosen, sets the target: EBU R128, ATSC A/85,
            // the streaming services, podcasts, Netflix dialogue.
            static const double standards[] = {-23, -24, -14, -16, -27};
            const int standard = o.value("standard", 0).toInt();
            const double target = standard >= 1 && standard <= 5 && !o.value("rms", false).toBool() ? standards[standard - 1]
                                                                                                   : o.value("target", -23.0).toDouble();
            if (!ap::normalizeLoudness(part, rate, target, o.value("rms", false).toBool()))
                continue;
        } else if (op == "amplify") {
            ap::amplify(part, o.value("gain", 0.0).toDouble());
        } else if (op == "reverse") {
            // The whole read, handles too, so trimming still works after.
            ap::reverse(all);
            newIn = int64_t(all.size() / 2) - before - body;
            part.assign(all.begin() + ptrdiff_t(newIn) * 2, all.begin() + ptrdiff_t(newIn + body) * 2);
        } else if (op == "fadeIn") {
            ap::fade(part, 0, std::min(body, seconds), true, curveOf(o));
        } else if (op == "fadeOut") {
            ap::fade(part, std::max<int64_t>(0, body - seconds), body, false, curveOf(o));
        } else if (op == "studioFadeOut") {
            ap::studioFadeOut(part, std::max<int64_t>(0, body - seconds), body, rate);
        } else if (op == "adjustableFade") {
            ap::adjustableFade(part, from, to, o.value("start", 0.0).toDouble(), o.value("end", 100.0).toDouble(), curveOf(o));
        } else if (op == "silence") {
            ap::silence(part, from, to);
        } else if (op == "bleep") {
            ap::bleep(part, from, to, rate, o.value("hz", 1000.0).toDouble(), o.value("level", -12.0).toDouble());
        } else if (op == "mono") {
            ap::toMono(part);
        } else if (op == "matchEq") {
            ap::matchEq(part, reference, rate, o.value("amount", 100.0).toDouble(), o.value("maxDb", 12.0).toDouble());
        } else if (op == "spectralEdit") {
            ap::spectralEdit(part, rate, from, to, o.value("lowHz", 2000.0).toDouble(), o.value("highHz", 4000.0).toDouble(),
                             ap::SpectralMode(std::clamp(o.value("mode", 0).toInt(), 0, 2)), o.value("gain", -12.0).toDouble());
        } else if (op == "reverseReverb") {
            ap::reverseReverb(part, rate, o.value("roomSize", 70.0).toDouble(), o.value("decay", 2.5).toDouble(), o.value("mix", 50.0).toDouble());
        } else if (op == "resample") {
            // Nothing to change: the clip is read at the sequence's rate
            // (high-quality sinc resampling) and written at it.
        } else if (op == "repair") {
            if (to - from > rate / 2)
                to = from + rate / 2; // longer gaps don't predict well
            ap::repair(part, from, to);
        } else if (op == "clipFix") {
            ap::clipFix(part, o.value("threshold", 95.0).toDouble(), o.value("reduce", 3.0).toDouble());
        } else if (op == "dropouts") {
            if (ap::fixDropouts(part, rate) == 0)
                continue;
        } else if (op == "removeDc") {
            ap::removeDc(part);
        } else if (op == "wowFlutter") {
            ap::removeWowFlutter(part, rate, o.value("amount", 100.0).toDouble() / 100);
        } else if (op == "drawSamples") {
            // The Draw tool's samples: [[sample into the clip, left, right]].
            int64_t changed = 0;
            for (const QVariant &v : o.value("edits").toList()) {
                const QVariantList e = v.toList();
                const int64_t at = e.value(0).toLongLong();
                if (e.size() < 3 || at < 0 || at >= body)
                    continue;
                part[size_t(at) * 2] = std::clamp(e.value(1).toFloat(), -1.0f, 1.0f);
                part[size_t(at) * 2 + 1] = std::clamp(e.value(2).toFloat(), -1.0f, 1.0f);
                ++changed;
            }
            if (changed == 0)
                continue;
        } else if (op == "spectralRepair") {
            if (to <= from)
                continue;
            if (!ap::spectralRepair(part, rate, from, to, o.value("lowHz", 2000.0).toDouble(), o.value("highHz", 4000.0).toDouble(), within))
                return {};
        } else if (op == "truncateSilence") {
            part = ap::truncateSilence(part, rate, o.value("threshold", -40.0).toDouble(), o.value("minDuration", 0.5).toDouble(),
                                       o.value("mode", 0).toInt(), o.value("truncateTo", 0.5).toDouble(), o.value("compress", 50.0).toDouble());
        } else if (op == "changeSpeed") {
            part = ap::changeSpeed(part, o.value("percent", 0.0).toDouble());
        } else if (op == "changeTempo") {
            const double percent = o.value("percent", 0.0).toDouble();
            part = ap::changeTempo(part, rate, percent, o.value("endPercent", percent).toDouble());
        } else if (op == "changePitch") {
            part = ap::changePitch(part, rate, o.value("semitones", 0.0).toDouble(), o.value("formant", false).toBool());
        } else if (op == "paulstretch") {
            part = ap::paulstretch(part, rate, o.value("factor", 10.0).toDouble(), o.value("resolution", 0.25).toDouble());
        } else if (op == "applyEffects") {
            // The clip's audio effects (not Volume, Panner, Channel Volume),
            // played through and fed early by their latency so the result
            // lines up; then they come off the clip.
            QVector<Effect> chain;
            for (const Effect &e : clip->effects) {
                const EffectDef *def = effects::find(e.type);
                if (def && !def->video && !def->intrinsic && e.enabled) {
                    chain.append(e);
                    baked.append(effectToJson(e).toVariantMap());
                }
            }
            if (chain.isEmpty())
                continue;
            AudioFx fx;
            const int latency = AudioFx::latency(chain, 0, rate);
            ap::Buffer padded(part);
            padded.resize(part.size() + size_t(latency) * 2, 0.0f);
            for (int64_t at = 0; at < int64_t(padded.size() / 2); at += 1024) {
                const int n = int(std::min<int64_t>(1024, int64_t(padded.size() / 2) - at));
                const double frame = clip->in + state.samplesToFrames(double(at));
                fx.process(chain, frame, padded.data() + size_t(at) * 2, n, rate);
            }
            part.assign(padded.begin() + ptrdiff_t(latency) * 2, padded.end());
        }
        // Handles back around the processed part.
        std::vector<float> out;
        out.reserve(all.size());
        out.insert(out.end(), all.begin(), all.begin() + ptrdiff_t(newIn) * 2);
        out.insert(out.end(), part.begin(), part.end());
        out.insert(out.end(), all.begin() + ptrdiff_t(newIn + body) * 2, all.end());
        const QString name = QFileInfo(clip->path).completeBaseName() + QCoreApplication::translate("ClipOps", " Processed");
        const QString path = freePath(folder, name, "wav");
        if (!ap::writeWav(path, out, rate)) {
            batch.failed << QFileInfo(path).fileName();
            continue;
        }
        const int64_t newBody = int64_t(part.size() / 2);
        const qint64 newDuration = newBody == body ? clip->duration : std::max<qint64>(1, qint64(std::floor(state.samplesToFrames(double(newBody)))));
        done.append({clip->id, clip->path, path, clip->in, qint64(std::llround(state.samplesToFrames(double(newIn)))), clip->duration, newDuration, baked,
                     qint64(double(out.size() / 2) * 1e6 / rate)});
    }
    return batch;
}

}

int ClipOps::processAudio(const QVariantList &ids, const QString &op, const QVariantMap &o, const QString &folder)
{
    if (!processOps().contains(op))
        return 0;
    return applyProcessed(op, processClips(m_timeline->state(), ids, op, o, folder, {}));
}

bool ClipOps::processAudioLater(const QVariantList &ids, const QString &op, const QVariantMap &o, const QString &folder, const QString &name)
{
    if (m_measuring || !processOps().contains(op))
        return false;
    m_measuring = true;
    m_task = name;
    m_progress = 0;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    emit busyChanged();
    emit progressChanged();
    auto *watcher = new QFutureWatcher<ProcessedBatch>(this);
    connect(watcher, &QFutureWatcher<ProcessedBatch>::finished, this, [this, watcher, op, name] {
        ProcessedBatch batch = watcher->result();
        watcher->deleteLater();
        const bool cancelled = m_cancel && *m_cancel;
        m_measuring = false;
        m_task.clear();
        m_progress = -1;
        m_cancel.reset();
        emit busyChanged();
        emit progressChanged();
        emit audioProcessed(name, cancelled ? -1 : applyProcessed(op, std::move(batch)));
    });
    // Progress comes back at most a hundred times, not per frame.
    QPointer<ClipOps> self(this);
    auto cancel = m_cancel;
    auto last = std::make_shared<int>(-1);
    auto progress = [self, cancel, last](double f) {
        const int step = int(f * 100);
        if (step != *last) {
            *last = step;
            QMetaObject::invokeMethod(self, [self, f] {
                if (self && self->m_progress >= 0) {
                    self->m_progress = f;
                    emit self->progressChanged();
                }
            }, Qt::QueuedConnection);
        }
        return !*cancel;
    };
    watcher->setFuture(QtConcurrent::run([state = m_timeline->state(), ids, op, o, folder, progress] {
        return processClips(state, ids, op, o, folder, progress);
    }));
    return true;
}

namespace {

// Batch processing: each file as a one-clip sequence, the steps run in
// turn, each on the last one's result; the in-between files go. Returns
// the finished files (empty entries for files that failed or changed
// nothing), or nothing at all when stopped.
QStringList processFiles(const TimelineState &current, const QStringList &paths, const QVector<qint64> &durations, const QVariantList &steps,
                         const QString &folder, const QString &name, const std::function<bool(double)> &progress)
{
    TimelineState state = current;
    state.clips.clear();
    state.inPoint = state.outPoint = -1;
    int track = -1;
    for (int t = 0; t < state.tracks.size() && track < 0; ++t)
        if (!state.tracks[t].video)
            track = t;
    if (track < 0) {
        state.addTrack(false);
        track = int(state.tracks.size()) - 1;
    }
    state.tracks[track].locked = false;
    QStringList made;
    const double total = double(paths.size()) * double(std::max<qsizetype>(1, steps.size()));
    for (qsizetype i = 0; i < paths.size(); ++i) {
        Clip clip;
        clip.id = 1;
        clip.kind = "media";
        clip.video = false;
        clip.track = track;
        clip.path = paths[i];
        clip.in = 0;
        clip.sourceUs = durations[i];
        clip.duration = std::max<qint64>(1, qint64(std::ceil(double(durations[i]) * state.fps() / 1e6)));
        QString result;
        for (qsizetype s = 0; s < steps.size(); ++s) {
            const QVariantMap step = steps[s].toMap();
            const double at = double(i) * double(steps.size()) + double(s);
            state.clips = {clip};
            const ProcessedBatch batch = processClips(state, {1}, step.value("op").toString(), step.value("options").toMap(), folder,
                                                      [&](double f) { return !progress || progress((at + f) / total); });
            if (progress && !progress((at + 1) / total)) {
                if (!result.isEmpty())
                    QFile::remove(result);
                return {};
            }
            if (batch.done.isEmpty())
                continue; // the step changed nothing
            const ProcessedAudio &d = batch.done.first();
            if (!result.isEmpty())
                QFile::remove(result);
            result = d.made;
            clip.path = d.made;
            clip.in = d.newIn;
            clip.duration = d.newDuration;
            clip.sourceUs = d.madeUs;
        }
        if (!result.isEmpty()) {
            const QString final = freePath(folder, QFileInfo(paths[i]).completeBaseName() + ' ' + name, "wav");
            if (!QFile::rename(result, final))
                result.clear();
            else
                result = final;
        }
        made << result;
    }
    return made;
}

}

bool ClipOps::processFilesLater(const QStringList &paths, const QVariantList &steps, const QString &folder, const QString &name)
{
    if (m_measuring || paths.isEmpty() || steps.isEmpty())
        return false;
    for (const QVariant &v : steps)
        if (!processOps().contains(v.toMap().value("op").toString()) || v.toMap().value("op").toString() == "matchEq")
            return false;
    QStringList files;
    QVector<qint64> durations;
    for (const QString &path : paths) {
        const MediaInfo *info = m_pool->info(path);
        if (info && info->hasAudio && info->durationUs > 0) {
            files << path;
            durations << info->durationUs;
        }
    }
    if (files.isEmpty())
        return false;
    m_measuring = true;
    m_task = name;
    m_progress = 0;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    emit busyChanged();
    emit progressChanged();
    auto *watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcher<QStringList>::finished, this, [this, watcher, files, name] {
        const QStringList made = watcher->result();
        watcher->deleteLater();
        const bool cancelled = m_cancel && *m_cancel;
        m_measuring = false;
        m_task.clear();
        m_progress = -1;
        m_cancel.reset();
        emit busyChanged();
        emit progressChanged();
        int added = 0;
        for (qsizetype i = 0; i < made.size() && i < files.size(); ++i)
            if (!made[i].isEmpty() && m_pool->addNow(made[i], m_pool->binOf(files[i])))
                ++added;
        emit audioProcessed(name, cancelled ? -1 : added);
    });
    QPointer<ClipOps> self(this);
    auto cancel = m_cancel;
    auto last = std::make_shared<int>(-1);
    auto progress = [self, cancel, last](double f) {
        const int step = int(f * 100);
        if (step != *last) {
            *last = step;
            QMetaObject::invokeMethod(self, [self, f] {
                if (self && self->m_progress >= 0) {
                    self->m_progress = f;
                    emit self->progressChanged();
                }
            }, Qt::QueuedConnection);
        }
        return !*cancel;
    };
    watcher->setFuture(QtConcurrent::run([state = m_timeline->state(), files, durations, steps, folder, name, progress] {
        return processFiles(state, files, durations, steps, folder, name, progress);
    }));
    return true;
}

bool ClipOps::previewAudioLater(int id, const QString &op, const QVariantMap &o, qint64 frame, double seconds)
{
    const TimelineState &now = m_timeline->state();
    const Clip *clip = now.find(id);
    if (m_previewing || !clip || clip->video || clip->kind != "media" || !processOps().contains(op))
        return false;
    // A window of the clip from `frame` (its start if outside it), up to
    // `seconds` long; In/Out and the options' range keep their places.
    TimelineState state = now;
    Clip *c = state.find(id);
    const qint64 at = frame > c->start && frame < c->end() ? frame : c->start;
    const qint64 offset = at - c->start;
    const qint64 length = std::max<qint64>(1, std::min<qint64>(c->duration - offset, qint64(std::ceil(seconds * state.fps()))));
    QVariantMap options = o;
    if (options.contains("fromSec")) {
        const double shift = double(offset) / state.fps();
        options["fromSec"] = options.value("fromSec").toDouble() - shift;
        options["toSec"] = options.value("toSec").toDouble() - shift;
    }
    c->in += offset;
    c->start += offset;
    c->duration = length;
    // Fades and Truncate Silence work on the whole clip; the window shows
    // its start, which is what they change first.
    const QString folder = QDir(QDir::tempPath()).filePath(QStringLiteral("a1edit-preview-%1").arg(QCoreApplication::applicationPid()));
    QDir(folder).removeRecursively();
    m_previewing = true;
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher] {
        const QString path = watcher->result();
        watcher->deleteLater();
        m_previewing = false;
        emit audioPreviewReady(path);
    });
    watcher->setFuture(QtConcurrent::run([state, id, op, options, folder] {
        const ProcessedBatch batch = processClips(state, {id}, op, options, folder, {});
        if (batch.done.isEmpty())
            return QString();
        // Just the window (the render keeps handles either side), as 16-bit
        // PCM, which every sound player takes.
        const ProcessedAudio &d = batch.done.first();
        const int rate = state.sampleRate();
        const qint64 first = state.framesToSamples(d.newIn), count = state.framesToSamples(d.newDuration);
        std::vector<float> sound(size_t(count) * 2);
        {
            AudioDecoder decoder(d.made, rate);
            for (qint64 at = 0; at < count; at += 8192)
                decoder.read(first + at, int(std::min<qint64>(8192, count - at)), sound.data() + size_t(at) * 2);
        }
        QFile::remove(d.made);
        // A new name each time, so a player holding the last one reloads.
        static std::atomic<int> serial{0};
        const QString path = QDir(folder).filePath(QStringLiteral("preview-%1.wav").arg(++serial));
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return QString();
        const uint32_t bytes = uint32_t(sound.size() * 2);
        auto u32 = [&](uint32_t v) { file.write(reinterpret_cast<const char *>(&v), 4); };
        auto u16 = [&](uint16_t v) { file.write(reinterpret_cast<const char *>(&v), 2); };
        file.write("RIFF", 4);
        u32(36 + bytes);
        file.write("WAVEfmt ", 8);
        u32(16);
        u16(1);
        u16(2);
        u32(uint32_t(rate));
        u32(uint32_t(rate) * 4);
        u16(4);
        u16(16);
        file.write("data", 4);
        u32(bytes);
        std::vector<int16_t> pcm(sound.size());
        for (size_t i = 0; i < sound.size(); ++i)
            pcm[i] = int16_t(std::lround(std::clamp(sound[i], -1.0f, 1.0f) * 32767.0f));
        file.write(reinterpret_cast<const char *>(pcm.data()), qint64(bytes));
        return file.commit() ? path : QString();
    }));
    return true;
}

void ClipOps::cancelTask()
{
    if (m_cancel)
        *m_cancel = true;
}

int ClipOps::applyProcessed(const QString &op, ProcessedBatch batch)
{
    const TimelineState &state = m_timeline->state();
    if (!batch.skipped.isEmpty())
        emit message(tr("Set the speed back to 100 % to process %1.").arg(batch.skipped.join(", ")));
    QVector<ProcessedAudio> done;
    for (const ProcessedAudio &d : batch.done) {
        if (m_pool->addNow(d.made, m_pool->binOf(d.original)))
            done.append(d);
        else
            batch.failed << QFileInfo(d.made).fileName();
    }
    for (const QString &f : batch.failed)
        emit message(tr("Couldn't write %1.").arg(f));
    if (done.isEmpty())
        return 0;
    QVariantMap rendered = m_pool->viewState("renderedFrom").toMap();
    for (const ProcessedAudio &d : done) {
        // Restore Unrendered adds the offset back and puts back what changed.
        QVariantMap from{{"path", d.original}, {"offsetUs", state.framesToUs(d.oldIn - d.newIn)}, {"effects", d.effects}};
        if (d.newDuration != d.oldDuration)
            from.insert("duration", d.oldDuration);
        rendered.insert(d.made, from);
    }
    m_pool->setViewState("renderedFrom", rendered);
    static const QHash<QString, const char *> names{
        {"normalize", QT_TR_NOOP("Normalize")}, {"loudness", QT_TR_NOOP("Loudness Normalization")}, {"amplify", QT_TR_NOOP("Amplify")},
        {"reverse", QT_TR_NOOP("Reverse")}, {"fadeIn", QT_TR_NOOP("Fade In")}, {"fadeOut", QT_TR_NOOP("Fade Out")},
        {"studioFadeOut", QT_TR_NOOP("Studio Fade Out")}, {"adjustableFade", QT_TR_NOOP("Adjustable Fade")}, {"silence", QT_TR_NOOP("Silence Audio")},
        {"repair", QT_TR_NOOP("Repair")}, {"clipFix", QT_TR_NOOP("Clip Fix")}, {"dropouts", QT_TR_NOOP("Repair Dropouts")},
        {"removeDc", QT_TR_NOOP("Remove DC Offset")}, {"truncateSilence", QT_TR_NOOP("Truncate Silence")}, {"applyEffects", QT_TR_NOOP("Apply Audio Effects")},
        {"changeSpeed", QT_TR_NOOP("Change Speed")}, {"changeTempo", QT_TR_NOOP("Change Tempo")}, {"changePitch", QT_TR_NOOP("Change Pitch")},
        {"paulstretch", QT_TR_NOOP("Paulstretch")}, {"reverseReverb", QT_TR_NOOP("Reverse Reverb")}, {"matchEq", QT_TR_NOOP("Match EQ")}, {"spectralEdit", QT_TR_NOOP("Spectral Edit")}, {"bleep", QT_TR_NOOP("Bleep")}, {"wowFlutter", QT_TR_NOOP("Wow and Flutter Removal")}, {"spectralRepair", QT_TR_NOOP("Spectral Repair")}, {"drawSamples", QT_TR_NOOP("Draw Samples")},
        {"mono", QT_TR_NOOP("Mix to Mono")}, {"resample", QT_TR_NOOP("Resample")}};
    m_timeline->editWith(tr(names.value(op)), [&](TimelineState &next) {
        for (const ProcessedAudio &d : done) {
            Clip *c = next.find(d.id);
            if (!c || c->path != d.original)
                continue;
            const MediaInfo *made = m_pool->info(d.made);
            c->path = d.made;
            c->name = made ? made->name : QFileInfo(d.made).fileName();
            c->in = d.newIn;
            c->duration = d.newDuration;
            c->sourceUs = made ? made->durationUs : c->sourceUs;
            if (c->channels >= Clip::PickChannel)
                c->channels = 0; // the new file is that channel already
            if (!d.effects.isEmpty())
                c->effects.erase(std::remove_if(c->effects.begin(), c->effects.end(), [](const Effect &e) {
                                     const EffectDef *def = effects::find(e.type);
                                     return def && !def->video && !def->intrinsic && e.enabled;
                                 }),
                                 c->effects.end());
        }
    });
    return int(done.size());
}

int ClipOps::removeSilences(const QVariantList &ids, const QVariantMap &o)
{
    namespace ap = audioprocess;
    const TimelineState &state = m_timeline->state();
    const int rate = state.sampleRate();
    const double threshold = o.value("threshold", -40.0).toDouble(), minDuration = o.value("minDuration", 0.5).toDouble();
    const qint64 padding = std::max<qint64>(0, std::llround(o.value("padding", 0.1).toDouble() * state.fps()));
    const bool ripple = o.value("ripple", true).toBool();
    // Per frame: how many chosen clips cover it, and how many are silent there.
    struct Cover { qint64 from, to; QVector<QPair<qint64, qint64>> silent; };
    QVector<Cover> covers;
    qint64 lo = std::numeric_limits<qint64>::max(), hi = 0;
    for (const QVariant &v : ids) {
        const Clip *clip = state.find(v.toInt());
        if (!clip || clip->video || clip->kind != "media")
            continue;
        int64_t before = 0, body = 0;
        const std::vector<float> all = readClip(state, *clip, 0, &before, &body);
        if (all.empty())
            continue;
        const double speed = std::max(1e-6, clip->speed);
        auto frameOf = [&](int64_t sample) { return clip->start + qint64(std::llround(state.samplesToFrames(double(sample)) / speed)); };
        Cover c{clip->start, clip->end(), {}};
        for (const ap::Span &span : ap::findSilences(all, rate, threshold, minDuration)) {
            // Padding keeps a breath of the silence; not past the clip's own ends.
            const qint64 from = frameOf(span.from), to = frameOf(span.to);
            const qint64 a = from <= c.from ? c.from : from + padding, b = to >= c.to ? c.to : to - padding;
            if (b > a)
                c.silent.append({a, b});
        }
        lo = std::min(lo, c.from);
        hi = std::max(hi, c.to);
        covers.append(c);
    }
    if (covers.isEmpty() || hi <= lo)
        return 0;
    std::vector<int> cover(size_t(hi - lo), 0), silent(size_t(hi - lo), 0);
    for (const Cover &c : std::as_const(covers)) {
        for (qint64 f = c.from; f < c.to; ++f)
            ++cover[size_t(f - lo)];
        for (const auto &span : c.silent)
            for (qint64 f = span.first; f < span.second; ++f)
                ++silent[size_t(f - lo)];
    }
    QVector<QPair<qint64, qint64>> spans;
    for (qint64 f = lo; f < hi;) {
        if (cover[size_t(f - lo)] > 0 && silent[size_t(f - lo)] == cover[size_t(f - lo)]) {
            const qint64 start = f;
            while (f < hi && cover[size_t(f - lo)] > 0 && silent[size_t(f - lo)] == cover[size_t(f - lo)])
                ++f;
            spans.append({start, f});
        } else {
            ++f;
        }
    }
    if (spans.isEmpty()) {
        emit message(tr("No silences found."));
        return 0;
    }
    int removed = 0;
    m_timeline->editWith(tr("Remove Silences"), [&](TimelineState &next) {
        // From the end, so the spans still ahead keep their place.
        for (auto it = spans.crbegin(); it != spans.crend(); ++it)
            if (next.lift(it->first, it->second, ripple))
                ++removed;
    });
    return removed;
}

QVector<Marker> ClipOps::findAudioMarkers(const TimelineState &state, const QVariantList &ids, const QString &op, const QVariantMap &o)
{
    namespace ap = audioprocess;
    const int rate = state.sampleRate();
    QVector<Marker> found;
    for (const QVariant &v : ids) {
        const Clip *clip = state.find(v.toInt());
        if (!clip || clip->video || clip->kind != "media")
            continue;
        int64_t before = 0, body = 0;
        std::vector<float> all = readClip(state, *clip, 0, &before, &body);
        if (all.empty())
            continue;
        const double speed = std::max(1e-6, clip->speed);
        auto frameOf = [&](int64_t sample) { return clip->start + qint64(std::floor(state.samplesToFrames(double(sample)) / speed)); };
        auto add = [&](const ap::Span &s, const QString &name, int color) {
            Marker m;
            m.frame = frameOf(s.from);
            m.duration = std::max<qint64>(0, frameOf(s.to) - m.frame);
            m.name = name;
            m.color = color;
            found.append(m);
        };
        if (op == "clipping") {
            for (const ap::Span &s : ap::findClipping(all, o.value("startRun", 3).toInt(), o.value("stopRun", 3).toInt()))
                add(s, tr("Clipping"), 1);
        } else if (op == "sounds") {
            int n = 0;
            for (const ap::Span &s : ap::findSounds(all, rate, o.value("threshold", -30.0).toDouble(), o.value("minSilence", 1.0).toDouble(),
                                                     o.value("minSound", 0.1).toDouble()))
                add(s, tr("Sound %1").arg(++n), 0);
        } else if (op == "silences") {
            for (const ap::Span &s : ap::findSilences(all, rate, o.value("threshold", -40.0).toDouble(), o.value("minDuration", 1.0).toDouble()))
                add(s, tr("Silence"), 4);
        } else if (op == "clicks") {
            // The Automatic Click Remover's own detector (the clip's effect
            // when it has one, else its defaults), run with Output Clicks
            // Only: wherever it would repair something is a click.
            Effect declick = effects::make("declick");
            for (const Effect &e : clip->effects)
                if (e.type == "declick" && e.enabled)
                    declick = e;
            declick.params["clicksOnly"].value = 1;
            declick.params["clicksOnly"].keys.clear();
            const QVector<Effect> chain{declick};
            const int delay = AudioFx::latency(chain, 0, rate);
            std::vector<float> clicks = all;
            clicks.resize(all.size() + size_t(delay) * 2, 0.0f);
            AudioFx fx;
            for (size_t at = 0; at < clicks.size() / 2; at += 4096)
                fx.process(chain, 0, clicks.data() + at * 2, int(std::min<size_t>(4096, clicks.size() / 2 - at)), rate);
            // Repairs closer than 20 ms are one click.
            const int64_t join = rate / 50;
            int64_t from = -1, last = -1;
            for (int64_t i = delay; i < int64_t(clicks.size() / 2); ++i) {
                if (std::abs(clicks[size_t(i) * 2]) + std::abs(clicks[size_t(i) * 2 + 1]) < 1e-4f)
                    continue;
                const int64_t at = i - delay;
                // The clip's own ends (the sound cut off, then the padding
                // that flushes the detector) aren't clicks in the audio.
                if (at < rate / 100 || at >= int64_t(all.size() / 2) - rate / 100)
                    continue;
                if (from >= 0 && at - last > join) {
                    add({from, last + 1}, tr("Click"), 1);
                    from = -1;
                }
                if (from < 0)
                    from = at;
                last = at;
            }
            if (from >= 0)
                add({from, last + 1}, tr("Click"), 1);
        } else if (op == "beats") {
            for (int64_t at : ap::findBeats(all, rate, o.value("threshold", 65.0).toDouble()))
                add({at, at}, tr("Beat"), 6);
        }
    }
    return found;
}

int ClipOps::addAudioMarkers(const QVector<Marker> &found)
{
    if (found.isEmpty()) {
        emit message(tr("Nothing found."));
        return 0;
    }
    int added = 0;
    m_timeline->editWith(tr("Add Markers"), [&](TimelineState &next) {
        for (const Marker &m : std::as_const(found)) {
            if (next.markerAt(m.frame) >= 0)
                continue; // one marker per frame
            auto at = std::lower_bound(next.markers.begin(), next.markers.end(), m.frame, [](const Marker &a, qint64 f) { return a.frame < f; });
            next.markers.insert(at, m);
            ++added;
        }
    });
    return added;
}

int ClipOps::markAudio(const QVariantList &ids, const QString &op, const QVariantMap &o)
{
    return addAudioMarkers(findAudioMarkers(m_timeline->state(), ids, op, o));
}

bool ClipOps::markAudioLater(const QVariantList &ids, const QString &op, const QVariantMap &o, const QString &name)
{
    if (m_measuring)
        return false;
    m_measuring = true;
    m_task = name;
    emit busyChanged();
    auto *watcher = new QFutureWatcher<QVector<Marker>>(this);
    connect(watcher, &QFutureWatcher<QVector<Marker>>::finished, this, [this, watcher, name] {
        const QVector<Marker> found = watcher->result();
        watcher->deleteLater();
        m_measuring = false;
        m_task.clear();
        emit busyChanged();
        emit audioMarked(name, addAudioMarkers(found));
    });
    watcher->setFuture(QtConcurrent::run([state = m_timeline->state(), ids, op, o] { return findAudioMarkers(state, ids, op, o); }));
    return true;
}

QVariantList ClipOps::levelHistogram(const QVariantList &ids)
{
    const TimelineState &state = m_timeline->state();
    std::vector<qint64> counts(201, 0);
    for (const QVariant &v : ids) {
        const Clip *clip = state.find(v.toInt());
        if (!clip || clip->video || clip->kind != "media")
            continue;
        int64_t before = 0, body = 0;
        for (float sample : readClip(state, *clip, 0, &before, &body))
            ++counts[size_t(std::min(200, int(std::abs(sample) * 200)))];
    }
    QVariantList list;
    for (qint64 c : counts)
        list.append(c);
    return list;
}

QVariantMap ClipOps::audioStats(int id)
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (!clip || clip->video || clip->kind != "media")
        return {};
    int64_t before = 0, body = 0;
    const std::vector<float> all = readClip(state, *clip, 0, &before, &body);
    if (all.empty())
        return {};
    const audioprocess::Stats s = audioprocess::stats(all, state.sampleRate());
    return {{"peakDb", s.peakDb}, {"rmsDb", s.rmsDb}, {"dcLeft", s.dcLeft}, {"dcRight", s.dcRight}, {"lufs", s.lufs},
            {"truePeakDb", s.truePeakDb}, {"lra", s.lra}, {"clipped", qint64(s.clipped)}, {"seconds", double(all.size() / 2) / state.sampleRate()},
            {"centroidHz", audioprocess::spectralCentroid(all, state.sampleRate())}, {"bpm", audioprocess::estimateBpm(all, state.sampleRate())}};
}

QVariantMap ClipOps::clipLoudness(int id)
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (!clip || clip->video || clip->kind != "media")
        return {};
    const QString key = QStringLiteral("%1|%2|%3|%4").arg(clip->path).arg(clip->in).arg(clip->duration).arg(clip->channels);
    if (auto it = m_loudness.constFind(key); it != m_loudness.cend())
        return it.value();
    m_loudness.insert(key, {});
    auto *watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, key] {
        m_loudness.insert(key, watcher->result());
        watcher->deleteLater();
        emit loudnessMeasured();
    });
    watcher->setFuture(QtConcurrent::run([state, copy = *clip]() -> QVariantMap {
        int64_t before = 0, body = 0;
        const std::vector<float> all = readClip(state, copy, 0, &before, &body);
        if (all.empty())
            return {{"lufs", -120.0}, {"truePeakDb", -120.0}};
        const audioprocess::Stats s = audioprocess::stats(all, state.sampleRate());
        return {{"lufs", s.lufs}, {"truePeakDb", s.truePeakDb}};
    }));
    return {};
}

namespace {
// The clip's sound over In/Out where they cover part of it, else all of it.
audioprocess::Buffer rangeOf(const TimelineState &state, const Clip &clip, int rate)
{
    int64_t before = 0, body = 0;
    const std::vector<float> all = readClip(state, clip, rate, &before, &body);
    if (all.empty() || body <= 0)
        return {};
    int64_t from = 0, to = body;
    if (state.inPoint >= 0 && state.outPoint > state.inPoint) {
        const qint64 a = std::max(clip.start, state.inPoint), b = std::min(clip.end(), state.outPoint);
        if (b > a) {
            from = state.framesToSamples(a - clip.start);
            to = std::min(body, int64_t(state.framesToSamples(b - clip.start)));
        }
    }
    return audioprocess::Buffer(all.begin() + ptrdiff_t(before + from) * 2, all.begin() + ptrdiff_t(before + to) * 2);
}
}

int ClipOps::autoEqSpeech(const QVariantList &ids)
{
    const TimelineState &state = m_timeline->state();
    const int rate = state.sampleRate();
    QHash<int, Effect> made;
    for (const QVariant &v : ids) {
        const Clip *clip = state.find(v.toInt());
        if (!clip || clip->video || clip->kind != "media")
            continue;
        const audioprocess::Buffer part = rangeOf(state, *clip, rate);
        if (part.empty())
            continue;
        const auto moves = audioprocess::speechEqMoves(audioprocess::plotSpectrum(part, 8192, audioprocess::WindowHann), rate);
        if (moves.empty())
            continue;
        Effect eq = effects::make("parametricEq");
        for (size_t m = 0; m < moves.size() && m < 5; ++m) {
            const QString n = QString::number(m + 1);
            eq.params["band" + n].value = 1;
            eq.params["type" + n].value = 0;
            eq.params["frequency" + n].value = std::round(moves[m].hz);
            eq.params["gain" + n].value = std::round(moves[m].db * 10) / 10;
            eq.params["q" + n].value = moves[m].q;
        }
        // The other bands stay flat.
        for (size_t m = moves.size(); m < 5; ++m)
            eq.params["gain" + QString::number(m + 1)].value = 0;
        made.insert(clip->id, eq);
    }
    if (made.isEmpty()) {
        emit message(tr("No mud or boxiness to take out."));
        return 0;
    }
    m_timeline->editWith(tr("Auto EQ for Speech"), [&](TimelineState &next) {
        for (auto it = made.cbegin(); it != made.cend(); ++it)
            if (Clip *clip = next.find(it.key()))
                clip->effects.append(it.value());
    });
    return int(made.size());
}

QVariantMap ClipOps::audioSpectrum(int id, int size, int window)
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (!clip || clip->video || clip->kind != "media")
        return {};
    const int rate = state.sampleRate();
    const audioprocess::Buffer part = rangeOf(state, *clip, rate);
    if (part.empty())
        return {};
    const std::vector<double> db = audioprocess::plotSpectrum(part, size, audioprocess::SpectrumWindow(std::clamp(window, 0, 4)));
    QVariantList list;
    list.reserve(qsizetype(db.size()));
    for (double v : db)
        list.append(std::round(v * 100) / 100);
    double peakDb = 0, cents = 0;
    const double peakHz = audioprocess::spectrumPeakHz(db, rate, &peakDb);
    const QString note = audioprocess::noteName(peakHz, &cents);
    return {{"db", list}, {"binHz", double(rate) / double((db.size() - 1) * 2)}, {"rate", rate},
            {"peakHz", peakHz}, {"peakDb", peakDb}, {"note", note}, {"cents", cents}};
}

bool ClipOps::exportSpectrum(const QString &path, int id, int size, int window)
{
    const QVariantMap spectrum = audioSpectrum(id, size, window);
    const QVariantList db = spectrum.value("db").toList();
    if (db.isEmpty())
        return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    const double binHz = spectrum.value("binHz").toDouble();
    QByteArray text = "Frequency (Hz)\tLevel (dB)\n";
    for (qsizetype k = 1; k < db.size(); ++k)
        text += QByteArray::number(k * binHz, 'f', 6) + '\t' + QByteArray::number(db[k].toDouble(), 'f', 6) + '\n';
    file.write(text);
    return file.commit();
}

bool ClipOps::writeText(const QString &path, const QString &text)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    file.write(text.toUtf8());
    return file.commit();
}

QVariantMap ClipOps::audioContrast(int id)
{
    // Audacity's Contrast: the foreground (In/Out over the clip, or all of
    // it) against the background (the clip's quietest second), in RMS dB;
    // WCAG 2 (1.4.7) asks for speech 20 dB over what is behind it.
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (!clip || clip->video || clip->kind != "media")
        return {};
    const int rate = state.sampleRate();
    int64_t before = 0, body = 0;
    const std::vector<float> all = readClip(state, *clip, rate, &before, &body);
    if (all.empty() || body <= 0)
        return {};
    const audioprocess::Buffer part(all.begin() + ptrdiff_t(before) * 2, all.begin() + ptrdiff_t(before + body) * 2);
    int64_t from = 0, to = body;
    if (state.inPoint >= 0 && state.outPoint > state.inPoint) {
        const qint64 a = std::max(clip->start, state.inPoint), b = std::min(clip->end(), state.outPoint);
        if (b > a) {
            from = state.framesToSamples(a - clip->start);
            to = std::min(body, int64_t(state.framesToSamples(b - clip->start)));
        }
    }
    const int64_t quiet = audioprocess::quietest(part, rate, 1.0);
    if (quiet < 0 || to <= from)
        return {};
    const int64_t quietEnd = std::min(body, quiet + rate);
    const audioprocess::Buffer fg(part.begin() + ptrdiff_t(from) * 2, part.begin() + ptrdiff_t(to) * 2);
    const audioprocess::Buffer bg(part.begin() + ptrdiff_t(quiet) * 2, part.begin() + ptrdiff_t(quietEnd) * 2);
    auto rmsDb = [](const audioprocess::Buffer &b) {
        double sum = 0;
        for (float x : b) sum += double(x) * x;
        return 10 * std::log10(std::max(sum / double(std::max<size_t>(1, b.size())), 1e-20));
    };
    const double difference = audioprocess::contrastDb(fg, bg);
    return {{"foregroundDb", rmsDb(fg)}, {"backgroundDb", rmsDb(bg)}, {"differenceDb", difference}, {"passes", difference >= 20},
            {"backgroundStart", double(quiet) / rate}};
}

std::vector<float> ClipOps::generate(const QString &kind, const QVariantMap &o, int rate)
{
    namespace ap = audioprocess;
    const double seconds = std::clamp(o.value("seconds", 30.0).toDouble(), 0.01, 3600.0);
    const int64_t n = int64_t(seconds * rate);
    const double amplitude = std::clamp(o.value("amplitude", 0.8).toDouble(), 0.0, 1.0);
    const ap::Wave wave = ap::Wave(std::clamp(o.value("wave", 0).toInt(), 0, 6));
    // An envelope when any of its times is given (attack/decay/release in ms).
    auto shaped = [&](ap::Buffer b) {
        if (o.contains("attack") || o.contains("decay") || o.contains("release"))
            ap::applyAdsr(b, rate, o.value("attack", 0.0).toDouble(), o.value("decay", 0.0).toDouble(), o.value("sustain", 1.0).toDouble(),
                          o.value("release", 0.0).toDouble());
        return b;
    };
    if (kind == "tone")
        return shaped(ap::tone(rate, n, wave, o.value("hz", 440.0).toDouble(), amplitude));
    if (kind == "chirp")
        return shaped(ap::chirp(rate, n, wave, o.value("fromHz", 440.0).toDouble(), o.value("toHz", 1320.0).toDouble(),
                                o.value("fromAmplitude", amplitude).toDouble(), o.value("toAmplitude", amplitude).toDouble(),
                                o.value("logarithmic", false).toBool()));
    if (kind == "noise")
        return ap::noise(rate, n, ap::Noise(std::clamp(o.value("type", 0).toInt(), 0, 2)), amplitude, uint32_t(o.value("seed", 1).toUInt()));
    if (kind == "dtmf")
        return ap::dtmf(rate, o.value("digits", "0123456789").toString(), seconds, o.value("duty", 55.0).toDouble(), amplitude);
    if (kind == "rhythm")
        return ap::rhythm(rate, o.value("bpm", 120.0).toDouble(), o.value("beats", 4).toInt(), o.value("bars", 16).toInt(), o.value("sound", 0).toInt(), amplitude);
    if (kind == "pluck")
        return ap::pluck(rate, o.value("hz", 220.0).toDouble(), seconds, amplitude);
    if (kind == "risset")
        return ap::rissetDrum(rate, o.value("hz", 100.0).toDouble(), seconds, o.value("decay", 2.0).toDouble(), o.value("centerHz", 500.0).toDouble(),
                              o.value("width", 400.0).toDouble(), o.value("noiseMix", 0.25).toDouble(), amplitude);
    if (kind == "silence")
        return std::vector<float>(size_t(n) * 2, 0.0f);
    if (kind == "roomTone")
        return ap::roomTone({}, rate, n, false, o.value("level", -50.0).toDouble(), uint32_t(o.value("seed", 1).toUInt()));
    if (kind == "countdown")
        return ap::countdown(rate, o.value("seconds", 2.0).toDouble(), o.value("beeps", 1).toInt(), o.value("fps", 24.0).toDouble(),
                             o.value("hz", 1000.0).toDouble(), o.value("level", -20.0).toDouble());
    return {};
}

QString ClipOps::generateAudio(const QString &kind, const QVariantMap &options, const QString &folder, int bin)
{
    const TimelineState &state = m_timeline->state();
    const int rate = state.sampleRate();
    std::vector<float> sound;
    const Clip *source = kind == "roomTone" ? state.find(options.value("source", -1).toInt()) : nullptr;
    if (source && !source->video && source->kind == "media") {
        // Room tone from a clip's own quietest second.
        int64_t before = 0, body = 0;
        const std::vector<float> all = readClip(state, *source, rate, &before, &body);
        const audioprocess::Buffer part(all.begin() + ptrdiff_t(before) * 2, all.begin() + ptrdiff_t(before + body) * 2);
        const double seconds = std::clamp(options.value("seconds", 30.0).toDouble(), 0.01, 3600.0);
        sound = audioprocess::roomTone(part, rate, int64_t(seconds * rate), options.value("matchLevel", true).toBool(),
                                       options.value("level", -50.0).toDouble(), uint32_t(options.value("seed", 1).toUInt()));
    } else {
        sound = generate(kind, options, rate);
    }
    if (sound.empty())
        return {};
    static const QHash<QString, const char *> names{{"tone", QT_TR_NOOP("Tone")}, {"chirp", QT_TR_NOOP("Chirp")}, {"noise", QT_TR_NOOP("Noise")},
                                                     {"dtmf", QT_TR_NOOP("DTMF Tones")}, {"rhythm", QT_TR_NOOP("Rhythm Track")}, {"pluck", QT_TR_NOOP("Pluck")},
                                                     {"risset", QT_TR_NOOP("Risset Drum")}, {"silence", QT_TR_NOOP("Silence")},
                                                     {"roomTone", QT_TR_NOOP("Room Tone")}, {"countdown", QT_TR_NOOP("Countdown")}};
    QDir().mkpath(folder);
    const QString path = freePath(folder, tr(names.value(kind)), "wav");
    if (!audioprocess::writeWav(path, sound, rate) || !m_pool->addNow(path, bin)) {
        emit message(tr("Couldn't write %1.").arg(QFileInfo(path).fileName()));
        return {};
    }
    return path;
}

int ClipOps::alignClips(const QVariantList &ids, const QString &mode, qint64 cursor)
{
    static const QStringList modes{"startToZero", "startToCursor", "endToCursor", "together", "endToEnd"};
    if (!modes.contains(mode))
        return 0;
    const TimelineState &state = m_timeline->state();
    struct Block { QList<int> ids; qint64 from = std::numeric_limits<qint64>::max(), to = 0; };
    QMap<int, Block> blocks; // by display row
    const QVector<int> order = state.displayOrder();
    for (const QVariant &v : ids) {
        const Clip *clip = state.find(v.toInt());
        if (!clip || clip->video || blocks.value(order.indexOf(clip->track)).ids.contains(clip->id))
            continue;
        Block &b = blocks[order.indexOf(clip->track)];
        b.ids.append(clip->id);
        b.from = std::min(b.from, clip->start);
        b.to = std::max(b.to, clip->end());
    }
    if (blocks.isEmpty())
        return 0;
    qint64 earliest = std::numeric_limits<qint64>::max();
    for (const Block &b : std::as_const(blocks))
        earliest = std::min(earliest, b.from);
    QVector<QPair<QList<int>, qint64>> moves;
    qint64 next = earliest;
    for (const Block &b : std::as_const(blocks)) {
        qint64 to = b.from;
        if (mode == "startToZero")
            to = 0;
        else if (mode == "startToCursor")
            to = cursor;
        else if (mode == "endToCursor")
            to = cursor - (b.to - b.from);
        else if (mode == "together")
            to = earliest;
        else { // endToEnd
            to = next;
            next = to + (b.to - b.from);
        }
        to = std::max<qint64>(0, to);
        if (to != b.from)
            moves.append({b.ids, to - b.from});
    }
    if (moves.isEmpty())
        return 0;
    int moved = 0;
    m_timeline->editWith(tr("Align Tracks"), [&](TimelineState &st) {
        for (const auto &m : std::as_const(moves))
            moved += st.move(m.first, m.second, 0) ? 1 : 0;
    });
    return moved;
}

int ClipOps::trimToRange(const QVariantList &ids)
{
    const TimelineState &state = m_timeline->state();
    const qint64 from = state.inPoint, to = state.outPoint;
    if (from < 0 || to <= from) {
        emit message(tr("Set In and Out around the part to keep."));
        return 0;
    }
    QList<int> chosen;
    for (const QVariant &v : ids)
        if (const Clip *clip = state.find(v.toInt()); clip && !clip->video && !chosen.contains(clip->id))
            chosen.append(clip->id);
    int changed = 0;
    m_timeline->editWith(tr("Trim Audio"), [&](TimelineState &next) {
        QList<int> outside;
        for (const int id : std::as_const(chosen)) {
            const Clip *clip = next.find(id);
            if (!clip)
                continue;
            if (clip->end() <= from || clip->start >= to) {
                outside.append(id);
                continue;
            }
            bool did = false;
            if (clip->start < from)
                did |= next.trim(id, true, from - clip->start, false);
            clip = next.find(id);
            if (clip && clip->end() > to)
                did |= next.trim(id, false, to - clip->end(), false);
            changed += did ? 1 : 0;
        }
        if (!outside.isEmpty() && next.remove(outside, false))
            changed += int(outside.size());
    });
    return changed;
}

QVariantList ClipOps::duplicateToNewTrack(const QVariantList &ids)
{
    const TimelineState &state = m_timeline->state();
    const bool ranged = state.inPoint >= 0 && state.outPoint > state.inPoint;
    const qint64 from = ranged ? state.inPoint : std::numeric_limits<qint64>::min();
    const qint64 to = ranged ? state.outPoint : std::numeric_limits<qint64>::max();
    QMap<int, QList<int>> byTrack;
    for (const QVariant &v : ids)
        if (const Clip *clip = state.find(v.toInt()); clip && !clip->video && clip->end() > from && clip->start < to
            && !byTrack.value(clip->track).contains(clip->id))
            byTrack[clip->track].append(clip->id);
    if (byTrack.isEmpty())
        return {};
    QVariantList made;
    m_timeline->editWith(tr("Duplicate to New Track"), [&](TimelineState &next) {
        for (auto it = byTrack.cbegin(); it != byTrack.cend(); ++it) {
            if (next.tracks.size() >= 64)
                break;
            Track track = next.tracks[it.key()];
            track.solo = false;
            track.locked = false;
            if (!track.name.isEmpty())
                track.name = tr("%1 Copy").arg(track.name);
            next.tracks.append(track);
            const int index = int(next.tracks.size()) - 1;
            for (const int id : it.value()) {
                Clip copy = *next.find(id);
                copy.id = next.nextId++;
                copy.link = 0;
                copy.track = index;
                next.clips.append(copy);
                if (copy.start < from)
                    next.trim(copy.id, true, from - copy.start, false);
                if (const Clip *c = next.find(copy.id); c && c->end() > to)
                    next.trim(copy.id, false, to - c->end(), false);
            }
            made.append(index);
        }
    });
    return made;
}

bool ClipOps::crossfadeTracks(const QVariantList &ids, const QString &type)
{
    const TimelineState &state = m_timeline->state();
    QVector<const Clip *> chosen;
    for (const QVariant &v : ids)
        if (const Clip *clip = state.find(v.toInt()); clip && !clip->video && !chosen.contains(clip))
            chosen.append(clip);
    // The best overlapping pair on two tracks: the longest overlap.
    const Clip *out = nullptr, *in = nullptr;
    qint64 best = 0;
    for (const Clip *a : std::as_const(chosen))
        for (const Clip *b : std::as_const(chosen)) {
            if (a->track == b->track || a->start > b->start || (a->start == b->start && a->id > b->id))
                continue;
            const qint64 overlap = std::min(a->end(), b->end()) - b->start;
            if (overlap > best) {
                best = overlap;
                out = a;
                in = b;
            }
        }
    if (!out || !in) {
        emit message(tr("Select two audio clips on different tracks that overlap."));
        return false;
    }
    const int outId = out->id, inId = in->id;
    const qint64 length = best;
    return m_timeline->editWith(tr("Crossfade Tracks"), [&](TimelineState &next) {
        // Ends of a fade sit at the clip's ends, so the outgoing one fades
        // over its last `length` frames only when it ends inside the other.
        const Clip *a = next.find(outId);
        if (a && a->end() <= next.find(inId)->end())
            next.setTransition(outId, false, length, type);
        next.setTransition(inId, true, length, type);
    });
}

namespace {

// Freeze Track's render: the track alone, fader, pan, sends and the Mix
// flat, from the sequence start to its last clip plus a ringing tail,
// streamed to a float WAV a block at a time (memory stays one block).
QString renderFrozen(SequenceSet scene, int track, const QString &folder, const QString &base, const std::function<bool(double)> &progress)
{
    TimelineState &solo = scene.sequences[scene.root];
    qint64 end = 0;
    for (const Clip &clip : std::as_const(solo.clips))
        if (clip.track == track)
            end = std::max(end, clip.end());
    for (int t = 0; t < solo.tracks.size(); ++t) {
        Track &k = solo.tracks[t];
        k.solo = false;
        if (!k.video && t != track)
            k.muted = true;
    }
    Track &only = solo.tracks[track];
    only.muted = false;
    only.volume = 0;
    only.volumeAuto = Param();
    only.pan = 0;
    only.panAuto = Param();
    only.automation = "off";
    only.output = -1;
    only.sends.clear();
    if (only.kind == "mono")
        only.kind.clear(); // the sum to mono stays live, after the render
    solo.masterVolume = 0;
    solo.masterAutomation = "off";
    const int rate = solo.sampleRate();
    const qint64 last = solo.framesToSamples(end) + 3 * qint64(rate);
    if (end <= 0 || last > qint64(rate) * 3 * 3600)
        return {};
    // The pan law's center loss comes back out: playback pans again.
    const QString &law = solo.settings.panLaw;
    double left = 1, right = 1;
    dsp::panGains(0, law == QLatin1String("-3") ? 1 : law == QLatin1String("-4.5") ? 2 : law == QLatin1String("-6") ? 3 : 0, left, right);
    QDir().mkpath(folder);
    const QString path = freePath(folder, base, "wav");
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    const uint32_t dataBytes = uint32_t(last * 2 * qint64(sizeof(float)));
    auto u32 = [&](uint32_t v) { file.write(reinterpret_cast<const char *>(&v), 4); };
    auto u16 = [&](uint16_t v) { file.write(reinterpret_cast<const char *>(&v), 2); };
    file.write("RIFF", 4);
    u32(36 + dataBytes);
    file.write("WAVEfmt ", 8);
    u32(16);
    u16(3);
    u16(2);
    u32(uint32_t(rate));
    u32(uint32_t(rate) * 8);
    u16(8);
    u16(32);
    file.write("data", 4);
    u32(dataBytes);
    RenderOptions options;
    options.usePreviews = false;
    Compositor compositor(options);
    constexpr int block = 4800;
    std::vector<float> chunk(size_t(block) * 2);
    for (qint64 at = 0; at < last; at += block) {
        const int n = int(std::min<qint64>(block, last - at));
        std::fill(chunk.begin(), chunk.end(), 0.0f);
        compositor.mixAudio(scene, at, n, chunk.data(), nullptr, 2);
        for (int i = 0; i < n; ++i) {
            chunk[size_t(i) * 2] = left > 0 ? float(chunk[size_t(i) * 2] / left) : 0.0f;
            chunk[size_t(i) * 2 + 1] = right > 0 ? float(chunk[size_t(i) * 2 + 1] / right) : 0.0f;
        }
        file.write(reinterpret_cast<const char *>(chunk.data()), qint64(n) * 2 * qint64(sizeof(float)));
        if (progress && !progress(double(at + n) / double(last))) {
            file.cancelWriting();
            return {};
        }
    }
    return file.commit() ? path : QString();
}

}

bool ClipOps::freezeTrackLater(int track, const QString &folder)
{
    const TimelineState &state = m_timeline->state();
    if (m_measuring || !state.validTrack(track) || state.tracks[track].video || !state.tracks[track].frozen.isEmpty())
        return false;
    const Track &t = state.tracks[track];
    if (t.kind == "5.1" || t.kind == "adaptive") {
        emit message(tr("5.1 and Adaptive tracks can't be frozen."));
        return false;
    }
    if (std::none_of(state.clips.begin(), state.clips.end(), [&](const Clip &c) { return c.track == track; })) {
        emit message(tr("Nothing on %1 to freeze.").arg(state.trackName(track)));
        return false;
    }
    const QString name = tr("Freeze %1").arg(state.trackName(track));
    m_measuring = true;
    m_task = name;
    m_progress = 0;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    emit busyChanged();
    emit progressChanged();
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, track, name] {
        const QString path = watcher->result();
        watcher->deleteLater();
        const bool cancelled = m_cancel && *m_cancel;
        m_measuring = false;
        m_task.clear();
        m_progress = -1;
        m_cancel.reset();
        emit busyChanged();
        emit progressChanged();
        if (path.isEmpty()) {
            if (!cancelled)
                emit message(tr("Couldn't freeze the track."));
            emit audioProcessed(name, cancelled ? -1 : 0);
            return;
        }
        const bool done = m_timeline->editWith(tr("Freeze Track"), [&](TimelineState &next) {
            if (next.validTrack(track))
                next.tracks[track].frozen = path;
        });
        emit audioProcessed(name, done ? 1 : 0);
    });
    QPointer<ClipOps> self(this);
    auto cancel = m_cancel;
    auto last = std::make_shared<int>(-1);
    auto progress = [self, cancel, last](double f) {
        const int step = int(f * 100);
        if (step != *last) {
            *last = step;
            QMetaObject::invokeMethod(self, [self, f] {
                if (self && self->m_progress >= 0) {
                    self->m_progress = f;
                    emit self->progressChanged();
                }
            }, Qt::QueuedConnection);
        }
        return !*cancel;
    };
    const QString base = tr("%1 Frozen").arg(state.trackName(track));
    watcher->setFuture(QtConcurrent::run([scene = m_timeline->scene(), track, folder, base, progress] {
        return renderFrozen(scene, track, folder, base, progress);
    }));
    return true;
}

bool ClipOps::unfreezeTrack(int track)
{
    const TimelineState &state = m_timeline->state();
    if (!state.validTrack(track) || state.tracks[track].frozen.isEmpty())
        return false;
    return m_timeline->editWith(tr("Unfreeze Track"), [&](TimelineState &next) { next.tracks[track].frozen.clear(); });
}

int ClipOps::mixAndRender(const QVariantList &ids, const QString &folder)
{
    const TimelineState &state = m_timeline->state();
    QSet<int> tracks;
    for (const QVariant &v : ids)
        if (const Clip *clip = state.find(v.toInt()); clip && !clip->video)
            tracks.insert(clip->track);
    if (tracks.isEmpty()) {
        emit message(tr("Select audio clips on the tracks to mix."));
        return -1;
    }
    // The sequence with only those tracks sounding, the master flat.
    SequenceSet scene = m_timeline->scene();
    TimelineState &solo = scene.sequences[scene.root];
    qint64 from = std::numeric_limits<qint64>::max(), to = 0;
    QVector<Clip> kept;
    for (const Clip &clip : std::as_const(solo.clips))
        if (!clip.video && tracks.contains(clip.track)) {
            kept.append(clip);
            from = std::min(from, clip.start);
            to = std::max(to, clip.end());
        }
    solo.clips = kept;
    for (Track &t : solo.tracks)
        t.solo = false;
    solo.masterVolume = 0;
    solo.masterAutomation = "off";
    if (to <= from)
        return -1;
    const int rate = state.sampleRate();
    const qint64 first = solo.framesToSamples(from), last = solo.framesToSamples(to);
    audioprocess::Buffer sound(size_t(last - first) * 2, 0.0f);
    Compositor compositor;
    constexpr int block = 4800;
    for (qint64 at = first; at < last; at += block) {
        const int n = int(std::min<qint64>(block, last - at));
        compositor.mixAudio(scene, at, n, sound.data() + size_t(at - first) * 2);
    }
    QDir().mkpath(folder);
    const QString path = freePath(folder, tr("Mix"), "wav");
    if (!audioprocess::writeWav(path, sound, rate) || !m_pool->addNow(path, 0)) {
        emit message(tr("Couldn't write %1.").arg(QFileInfo(path).fileName()));
        return -1;
    }
    const MediaInfo *info = m_pool->info(path);
    if (!info || !info->valid)
        return -1;
    int made = -1;
    m_timeline->editWith(tr("Mix and Render"), [&](TimelineState &next) {
        if (!next.addTrack(false))
            return;
        Track &track = next.tracks.last();
        track.name = tr("Mix");
        for (const int id : next.place(*info, -1, -1, from, -1, int(next.tracks.size()) - 1, false, false, true))
            made = id;
    });
    return made;
}
