#include "clipops.h"
#include "mediaviews.h"
#include <QUrl>
#include <QStandardPaths>
#include <QDesktopServices>
#include "ffmpeg.h"

#include "audiodecoder.h"
#include "audiodsp.h"
#include "compositor.h"
#include "mediainfo.h"
#include "mediapool.h"
#include "timeline.h"
#include "exporter.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QPointer>
#include <QThread>
#include <QThreadPool>

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProcess>
#include <QRegularExpression>
#include <QUndoStack>
#include <QtConcurrent>
#include <cmath>

namespace {

QList<int> toIds(const QVariantList &ids)
{
    QList<int> out;
    for (const QVariant &v : ids)
        if (const int id = v.toInt(); id > 0 && !out.contains(id))
            out.append(id);
    return out;
}

// A loudness envelope at 100 per second over two minutes from `startUs`,
// rises only so a clap stands out, as the multicam sync uses.
QVector<float> envelope(const QString &path, qint64 startUs, int hops = 12000)
{
    AudioDecoder decoder(path, 48000);
    QVector<float> out;
    if (!decoder.isOpen())
        return out;
    constexpr int hop = 480;
    std::vector<float> buffer(hop * 2);
    const qint64 first = qMax<qint64>(0, startUs) * 48 / 1000;
    for (int i = 0; i < hops; ++i) {
        decoder.read(first + qint64(i) * hop, hop, buffer.data());
        double sum = 0;
        for (float v : buffer)
            sum += double(v) * v;
        out.append(float(std::sqrt(sum / buffer.size())));
    }
    for (int i = out.size() - 1; i > 0; --i)
        out[i] = std::max(0.0f, out[i] - out[i - 1]);
    return out;
}

// Where a clip's sound or picture is read from: its source time at its
// first frame, in microseconds.
qint64 clipStartUs(const TimelineState &state, const Clip &clip)
{
    return state.framesToUs(qint64(std::floor(clip.sourceAt(double(clip.start)))));
}

QString uniquePath(const QString &folder, const QString &base, const QString &suffix)
{
    QString path = QDir(folder).filePath(base + "." + suffix);
    for (int i = 2; QFileInfo::exists(path); ++i)
        path = QDir(folder).filePath(QString("%1 %2.%3").arg(base).arg(i).arg(suffix));
    return path;
}

bool writableFolder(const QString &folder)
{
    const QFileInfo info(folder);
    return info.isDir() && info.isWritable();
}

}

ClipOps::ClipOps(Timeline *timeline, MediaPool *pool, QObject *parent)
    : QObject(parent), m_timeline(timeline), m_pool(pool)
{
}

ClipOps::~ClipOps()
{
    m_queue.clear();
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(2000);
        delete m_process;
    }
}

// ---- Replace With Clip ------------------------------------------------------------

bool ClipOps::replaceWithClip(const QVariantList &ids, const QString &path, qint64 sourceUs, qint64 frame)
{
    const MediaInfo *media = m_pool->info(path);
    if (!media || !media->valid) {
        emit message(tr("Pick a clip in the Source Monitor or the Project panel to replace with."));
        return false;
    }
    const QList<int> list = toIds(ids);
    QString problem;
    const bool changed = m_timeline->editWith(tr("Replace With Clip"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !state.editable(clip->track) || (clip->video ? !media->hasVideo : !media->hasAudio))
                continue;
            if (clip->kind != "media" && clip->kind != "sequence") // titles, mattes and the like have no media
                continue;
            const qint64 at = frame >= 0 ? qBound(clip->start, frame, clip->end() - 1) : clip->start;
            // The source frame at `at`, then back to the clip's first frame.
            const double here = double(state.usToFrames(qMax<qint64>(0, sourceUs)));
            const double offset = clip->reverse ? double(clip->end() - 1 - at) * clip->speed : double(at - clip->start) * clip->speed;
            const qint64 in = qint64(std::llround(here - offset));
            const qint64 needs = qint64(std::ceil(clip->duration * clip->speed));
            const qint64 length = media->isStill ? needs + in : qMax<qint64>(1, state.usToFrames(media->durationUs));
            if (in < 0 || in + needs > length) {
                problem = tr("%1 is too short to cover %2 from there.").arg(media->name, clip->name);
                continue;
            }
            clip->kind = "media";
            clip->sequenceId = 0;
            clip->angle = 0;
            clip->path = path;
            clip->name = media->name;
            clip->in = in;
            clip->sourceUs = media->isStill ? -1 : media->durationUs;
            clip->holdAt = -1;
        }
    });
    if (!problem.isEmpty())
        emit message(problem);
    return changed;
}

// ---- Synchronize ------------------------------------------------------------------

int ClipOps::audioLag(const QString &a, qint64 aStartUs, const QString &b, qint64 bStartUs)
{
    const QVector<float> first = envelope(a, aStartUs);
    const QVector<float> second = envelope(b, bStartUs);
    if (first.isEmpty() || second.isEmpty())
        return 0;
    int best = 0;
    double bestScore = -1;
    for (int lag = -6000; lag <= 6000; ++lag) {
        double score = 0;
        for (int i = 0; i < first.size(); i += 2) {
            const int j = i + lag;
            if (j >= 0 && j < second.size())
                score += double(first[i]) * second[j];
        }
        if (score > bestScore) {
            bestScore = score;
            best = lag;
        }
    }
    return best;
}

double ClipOps::audioDrift(const QString &a, qint64 aStartUs, const QString &b, qint64 bStartUs, qint64 spanUs)
{
    // Short windows (30 s), so the lag hardly changes inside one: near the
    // start and near the end, each searched around the overall lag.
    constexpr int window = 3000;    // hops of 10 ms
    const qint64 later = spanUs - 40'000'000;
    if (later < 30'000'000)
        return 0;
    if (!MediaInfo::probe(a).hasAudio || !MediaInfo::probe(b).hasAudio)
        return 0;
    const int coarse = audioLag(a, aStartUs, b, bStartUs);
    auto lagAt = [&](qint64 offsetUs) -> double {
        const QVector<float> first = envelope(a, aStartUs + offsetUs, window);
        const QVector<float> second = envelope(b, bStartUs + offsetUs, window + 1200);
        if (first.isEmpty() || second.isEmpty())
            return 0;
        auto score = [&](int lag) {
            double sum = 0;
            for (int i = 0; i < first.size(); ++i) {
                const int j = i + lag;
                if (j >= 0 && j < second.size())
                    sum += double(first[i]) * second[j];
            }
            return sum;
        };
        int best = coarse;
        double bestScore = -1;
        for (int lag = coarse - 300; lag <= coarse + 300; ++lag)
            if (const double s = score(lag); s > bestScore) {
                bestScore = s;
                best = lag;
            }
        // Between hops: the parabola through the peak and its neighbours.
        const double l = score(best - 1), r = score(best + 1), denominator = l - 2 * bestScore + r;
        return best + (denominator < 0 ? 0.5 * (l - r) / denominator : 0.0);
    };
    const double start = lagAt(0), end = lagAt(later);
    // a[t] matches b[t + lag]: b runs (end - start) hundredths of a second
    // ahead over `later`.
    return 1.0 + (end - start) / 100.0 / (double(later) / 1e6);
}

int ClipOps::correctDrift(const QVariantList &ids)
{
    const TimelineState &now = m_timeline->state();
    QList<const Clip *> clips;
    for (const int id : toIds(ids))
        if (const Clip *clip = now.find(id))
            clips.append(clip);
    if (clips.size() < 2) {
        emit message(tr("Select two or more clips to synchronize."));
        return 0;
    }
    // The reference, as Synchronize picks it, and its sound.
    const Clip *reference = nullptr;
    for (const Clip *clip : clips)
        if (clip->video && clip->track == m_timeline->videoTarget())
            reference = clip;
    if (!reference)
        for (const Clip *clip : clips)
            if (!reference || now.displayRow(clip->track) < now.displayRow(reference->track))
                reference = clip;
    const Clip *refSound = reference;
    if (reference->video)
        for (const Clip &c : now.clips)
            if (reference->link && c.link == reference->link && !c.video)
                refSound = &c;
    if (refSound->video || refSound->kind != "media") {
        emit message(tr("The reference clip has no sound to sync by."));
        return 0;
    }
    // Measuring decodes minutes of sound: on a worker, the edit after.
    if (m_measuring)
        return 0;
    struct Job { int id; QString name, path; qint64 start; double speed; };
    QVector<Job> jobs;
    for (const Clip *clip : clips) {
        if (clip == refSound || clip == reference || clip->video || clip->kind != "media" || clip->path == refSound->path)
            continue;
        jobs.append({clip->id, clip->name, clip->path, clipStartUs(now, *clip), clip->speed});
    }
    if (jobs.isEmpty())
        return 0;
    m_measuring = true;
    m_task = tr("Correct Drift");
    emit busyChanged();
    struct Result { QHash<int, double> speeds; QStringList tooShort; };
    auto *watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, watcher, ids] {
        const Result result = watcher->result();
        watcher->deleteLater();
        m_measuring = false;
        m_task.clear();
        emit busyChanged();
        for (const QString &name : result.tooShort)
            emit message(tr("%1 is too short to measure drift (it takes over two and a half minutes).").arg(name));
        if (result.speeds.isEmpty())
            return;
        // Clips removed while measuring are left out.
        m_timeline->editWith(tr("Correct Drift"), [&](TimelineState &state) {
            for (auto it = result.speeds.cbegin(); it != result.speeds.cend(); ++it)
                if (state.find(it.key()))
                    state.setSpeed({it.key()}, it.value(), false, false);
        });
        synchronize(ids, "audio");
        emit message(tr("Corrected the drift of %n clip(s).", "", int(result.speeds.size())));
        emit finished(tr("Correct Drift"));
    });
    watcher->setFuture(QtConcurrent::run([jobs, refPath = refSound->path, refStart = clipStartUs(now, *refSound)] {
        Result result;
        const MediaInfo refInfo = MediaInfo::probe(refPath);
        for (const Job &job : jobs) {
            const MediaInfo info = MediaInfo::probe(job.path);
            const qint64 span = qMin(refInfo.durationUs - refStart, info.durationUs - job.start);
            const double rate = audioDrift(refPath, refStart, job.path, job.start, span);
            if (rate <= 0) {
                result.tooShort.append(job.name);
                continue;
            }
            if (std::abs(rate - 1.0) < 2e-5 || std::abs(rate - 1.0) > 0.01) // in step, or not the same sound
                continue;
            result.speeds.insert(job.id, job.speed * rate);
        }
        return result;
    }));
    return int(jobs.size());
}

bool ClipOps::synchronize(const QVariantList &ids, const QString &mode, const QVariantMap &timecodes)
{
    const TimelineState &now = m_timeline->state();
    QList<const Clip *> clips;
    for (const int id : toIds(ids))
        if (const Clip *clip = now.find(id))
            clips.append(clip);
    if (clips.size() < 2) {
        emit message(tr("Select two or more clips to synchronize."));
        return false;
    }
    // The reference: the clip on the targeted video track, else the one
    // highest up (video above audio).
    const Clip *reference = nullptr;
    for (const Clip *clip : clips)
        if (clip->video && clip->track == m_timeline->videoTarget())
            reference = clip;
    if (!reference)
        for (const Clip *clip : clips)
            if (!reference || now.displayRow(clip->track) < now.displayRow(reference->track))
                reference = clip;
    const double fps = now.fps();
    auto syncPoint = [&](const Clip *clip, bool *ok) -> double {
        *ok = true;
        if (mode == "end")
            return double(clip->end());
        if (mode == "marker") {
            // Clip Marker: the clip's marker with the chosen name (its first
            // marker when no name is given), where it falls in the sequence.
            const QString name = timecodes.value("marker").toString();
            for (const Marker &marker : clip->markers)
                if (name.isEmpty() || marker.name == name)
                    return clip->frameAt(double(marker.frame));
            *ok = false;
            return 0;
        }
        if (mode == "timecode") {
            // The frame where the source's timecode reads the reference's
            // first frame: sources share a clock on a multi-camera shoot.
            const QString key = clip->path;
            if (!timecodes.contains(key) || clip->kind != "media") {
                *ok = false;
                return 0;
            }
            const double sourceStart = timecodes.value(key).toDouble() * fps + clip->sourceAt(double(clip->start));
            return double(clip->start) - sourceStart;
        }
        return double(clip->start);
    };
    QHash<int, qint64> moves;
    QString problem;
    bool refOk = true;
    const double refPoint = syncPoint(reference, &refOk);
    for (const Clip *clip : clips) {
        if (clip == reference)
            continue;
        if (mode == "audio") {
            if (clip->video || reference->kind != "media" || clip->kind != "media") {
                // Video follows its linked sound, if that's in the selection.
                continue;
            }
            const Clip *refSound = reference;
            if (reference->video)
                for (const Clip &c : now.clips)
                    if (reference->link && c.link == reference->link && !c.video)
                        refSound = &c;
            if (refSound->video) {
                problem = tr("The reference clip has no sound to sync by.");
                continue;
            }
            const int lag = audioLag(refSound->path, clipStartUs(now, *refSound), clip->path, clipStartUs(now, *clip));
            moves.insert(clip->id, std::llround(double(refSound->start) - lag * fps / 100.0) - clip->start);
            continue;
        }
        bool ok = true;
        const double point = syncPoint(clip, &ok);
        if (!ok || !refOk) {
            problem = tr("Set a source timecode (Clip > Modify > Timecode) on each clip to sync by timecode.");
            continue;
        }
        moves.insert(clip->id, std::llround(refPoint - point));
    }
    // A video clip moves with its linked sound when only the sound was
    // measured (audio mode).
    if (mode == "audio")
        for (const Clip *clip : clips)
            if (clip->video && clip != reference && clip->link)
                for (const Clip *other : clips)
                    if (!other->video && other->link == clip->link && moves.contains(other->id))
                        moves.insert(clip->id, moves.value(other->id));
    if (!problem.isEmpty())
        emit message(problem);
    if (moves.isEmpty())
        return false;
    return m_timeline->editWith(tr("Synchronize"), [&](TimelineState &state) {
        for (auto it = moves.cbegin(); it != moves.cend(); ++it) {
            Clip *clip = state.find(it.key());
            if (!clip || it.value() == 0)
                continue;
            const qint64 to = qMax<qint64>(0, clip->start + it.value());
            state.clearRange(clip->track, to, to + clip->duration, {clip->id});
            clip->start = to;
        }
    });
}

// ---- Merge Clips ------------------------------------------------------------------

int ClipOps::mergeClips(const QStringList &paths, const QString &name, const QString &mode, bool removeCameraAudio)
{
    const MediaInfo *camera = nullptr;
    QVector<const MediaInfo *> sounds;
    for (const QString &path : paths) {
        const MediaInfo *info = m_pool->info(path);
        if (!info || !info->valid)
            continue;
        if (info->hasVideo && !info->isStill && !camera)
            camera = info;
        else if (info->hasAudio && !info->hasVideo)
            sounds.append(info);
    }
    if (!camera || sounds.isEmpty()) {
        emit message(tr("Merge Clips needs one video clip and one or more audio clips."));
        return 0;
    }
    // Where each file starts, in microseconds, relative to the camera.
    auto mark = [&](const MediaInfo *info, bool out) {
        const QVariantMap item = m_pool->get(info->path);
        const qint64 in = item.value("inUs").toLongLong(), outUs = item.value("outUs").toLongLong();
        return out ? (outUs > 0 ? outUs : info->durationUs) : qMax<qint64>(0, in);
    };
    QVector<qint64> starts;
    for (const MediaInfo *sound : sounds) {
        if (mode == "audio" && camera->hasAudio)
            starts.append(-qint64(audioLag(camera->path, 0, sound->path, 0)) * 10'000);
        else if (mode == "out")
            starts.append(mark(camera, true) - mark(sound, true));
        else
            starts.append(mark(camera, false) - mark(sound, false));
    }
    const qint64 earliest = qMin<qint64>(0, *std::min_element(starts.begin(), starts.end()));
    const bool cameraSound = camera->hasAudio && !removeCameraAudio;
    const int previous = m_timeline->activeSequence();
    const QString title = name.trimmed().isEmpty() ? QFileInfo(camera->path).completeBaseName() + tr(" - Merged") : name.trimmed();
    const int id = m_timeline->newSequence(title, camera->width, camera->height, camera->fpsNum, camera->fpsDen, 1,
                                           int(sounds.size()) + (cameraSound ? 1 : 0));
    if (id <= 0)
        return 0;
    m_timeline->editWith(tr("Merge Clips"), [&](TimelineState &state) {
        QVector<int> videoTracks, audioTracks;
        for (int t = 0; t < state.tracks.size(); ++t)
            (state.tracks[t].video ? videoTracks : audioTracks).append(t);
        if (videoTracks.isEmpty() || audioTracks.isEmpty())
            return;
        int next = 0;
        state.place(*camera, -1, -1, state.usToFrames(-earliest), videoTracks[0], audioTracks[0], false, true, cameraSound);
        if (cameraSound)
            ++next;
        for (int i = 0; i < sounds.size() && next < audioTracks.size(); ++i, ++next)
            state.place(*sounds[i], -1, -1, state.usToFrames(starts[i] - earliest), videoTracks[0], audioTracks[next], false, false, true);
        // The sound and picture of a merged clip move as one.
        QList<int> all;
        for (const Clip &clip : state.clips)
            all.append(clip.id);
        state.link(all, true);
    });
    if (previous != id)
        m_timeline->openSequence(previous);
    m_timeline->closeSequence(id); // a merged clip lives in the Project panel
    return id;
}

// ---- Multi-camera -----------------------------------------------------------------

bool ClipOps::isMulticam(int id) const
{
    const Clip *clip = m_timeline->state().find(id);
    if (!clip || clip->kind != "sequence")
        return false;
    const TimelineState *inner = m_timeline->sequenceState(clip->sequenceId);
    return inner && inner->multicam;
}

int ClipOps::cameraCount(int id) const
{
    if (!isMulticam(id))
        return 0;
    int cameras = 0;
    for (const Track &t : m_timeline->sequenceState(m_timeline->state().find(id)->sequenceId)->tracks)
        cameras += t.video;
    return cameras;
}

bool ClipOps::setMulticamAngle(const QVariantList &ids, int angle)
{
    const QList<int> list = toIds(ids);
    return m_timeline->editWith(tr("Switch Camera"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || clip->kind != "sequence" || !clip->video || !state.editable(clip->track))
                continue;
            const TimelineState *inner = m_timeline->sequenceState(clip->sequenceId);
            if (!inner || !inner->multicam)
                continue;
            int cameras = 0;
            for (const Track &t : inner->tracks)
                cameras += t.video;
            if (angle >= 0 && angle < cameras)
                clip->angle = angle;
        }
    });
}

// ---- Background ffmpeg jobs ----------------------------------------------------------

void ClipOps::enqueue(const QString &task, const Job &job)
{
    Job queued = job;
    const auto done = job.done;
    queued.done = [this, task, done](bool ok, const QString &output, const QByteArray &log) {
        done(ok, output, log);
        emit finished(task);
    };
    m_queue.append(queued);
    if (!m_process) {
        m_task = task;
        runNext();
    }
}

void ClipOps::runNext()
{
    if (m_queue.isEmpty()) {
        m_task.clear();
        emit busyChanged();
        return;
    }
    m_current = m_queue.takeFirst();
    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        finishJob(status == QProcess::NormalExit && code == 0);
    });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finishJob(false);
    });
    emit busyChanged();
    m_process->start(m_current.program, m_current.arguments);
}

void ClipOps::finishJob(bool ok)
{
    if (!m_process)
        return;
    QProcess *process = m_process;
    m_process = nullptr;
    const QByteArray log = process->readAllStandardError() + process->readAllStandardOutput();
    process->deleteLater();
    const Job job = m_current;
    m_current = {};
    if (job.done)
        job.done(ok, job.output, log);
    runNext();
}

void ClipOps::cancel()
{
    m_queue.clear();
    if (m_process) {
        m_process->kill();
        emit message(tr("Stopped."));
    }
}

// ---- Render and Replace -------------------------------------------------------------

bool ClipOps::isRendered(int id) const
{
    const Clip *clip = m_timeline->state().find(id);
    return clip && m_pool->viewState("renderedFrom").toMap().contains(clip->path);
}

bool ClipOps::renderAndReplace(const QVariantList &ids, const QString &folder, bool includeEffects)
{
    const TimelineState &state = m_timeline->state();
    QDir().mkpath(folder);
    int queued = 0;
    for (const int id : toIds(ids)) {
        const Clip *clip = state.find(id);
        if (!clip || clip->kind != "media" || !state.editable(clip->track) || clip->sourceUs < 0)
            continue;
        const MediaInfo *media = m_pool->info(clip->path);
        if (!media || !media->valid || (clip->video && !media->hasVideo) || (!clip->video && !media->hasAudio))
            continue;
        if (includeEffects && clip->video && bakeEffects(*clip, folder)) {
            ++queued;
            continue;
        }
        // A second of handles each side, inside the file.
        const qint64 handle = 1'000'000;
        const qint64 firstUs = qMax<qint64>(0, state.framesToUs(clip->in) - handle);
        const qint64 lastUs = qMin(media->durationUs, state.framesToUs(clip->in + qint64(std::ceil(clip->duration * clip->speed))) + handle);
        const QString base = QFileInfo(clip->path).completeBaseName() + (clip->video ? tr(" Rendered") : tr(" Audio Rendered"));
        const QString output = uniquePath(folder, base, clip->video ? "mov" : "wav");
        QStringList args{"-hide_banner", "-loglevel", "error", "-y", "-ss", QString::number(firstUs / 1e6, 'f', 6), "-i", clip->path,
                         "-t", QString::number((lastUs - firstUs) / 1e6, 'f', 6)};
        if (clip->video)
            args += QStringList{"-map", "0:v:0", "-an"} + ff::proresArguments("hq", "yuv422p10le");
        else
            args += {"-map", "0:a:0", "-vn", "-c:a", "pcm_s24le"};
        args.append(output);
        const QString original = clip->path;
        const int clipId = clip->id;
        enqueue(tr("Render and Replace"), {"ffmpeg", args, output, [this, clipId, original, firstUs](bool ok, const QString &out, const QByteArray &log) {
            if (!ok || !m_pool->addNow(out, m_pool->binOf(original))) {
                emit message(tr("Couldn't render %1: %2").arg(QFileInfo(original).fileName(), QString::fromUtf8(log).trimmed().left(200)));
                return;
            }
            QVariantMap rendered = m_pool->viewState("renderedFrom").toMap();
            rendered.insert(out, QVariantMap{{"path", original}, {"offsetUs", firstUs}});
            m_pool->setViewState("renderedFrom", rendered);
            const MediaInfo *made = m_pool->info(out);
            m_timeline->editWith(tr("Render and Replace"), [&](TimelineState &next) {
                Clip *c = next.find(clipId);
                if (!c || c->path != original)
                    return;
                c->path = out;
                c->name = made ? made->name : QFileInfo(out).fileName();
                c->in = qMax<qint64>(0, c->in - next.usToFrames(firstUs));
                c->sourceUs = made ? made->durationUs : c->sourceUs;
            });
            emit message(tr("Rendered and replaced %1").arg(QFileInfo(original).fileName()));
        }});
        ++queued;
    }
    if (queued == 0)
        emit message(tr("Select media clips to render and replace."));
    return queued > 0;
}

// Render and Replace with effects: the clip alone in a sequence of the same
// format, its effects on and its fixed ones at their defaults, handles
// included, rendered to ProRes 422 HQ on a worker thread.
bool ClipOps::bakeEffects(const Clip &stored, const QString &folder)
{
    const TimelineState &state = m_timeline->state();
    Clip masterScratch;
    const Clip &clip = state.withMasterEffects(stored, masterScratch);
    QVector<Effect> baked;
    for (const Effect &e : clip.effects)
        if (const EffectDef *def = effects::find(e.type); def && !def->intrinsic && e.enabled)
            baked.append(e);
    if (baked.isEmpty() || clip.remap() || clip.reverse || std::abs(clip.speed - 1) > 1e-9)
        return false;
    const qint64 handle = state.usToFrames(1'000'000);
    const qint64 sourceFrames = state.sourceFrames(clip);
    const qint64 first = qMax<qint64>(0, clip.in - handle);
    const qint64 last = sourceFrames > 0 ? qMin(sourceFrames, clip.in + clip.duration + handle) : clip.in + clip.duration + handle;
    if (last <= first)
        return false;

    TimelineState solo = state;
    solo.clips.clear();
    solo.markers.clear();
    solo.captions.clear();
    solo.captionTracks.clear();
    solo.masterEffects.clear();
    Clip only = clip;
    only.start = 0;
    only.in = first;
    only.duration = last - first;
    only.transIn = only.transOut = 0;
    only.link = 0;
    only.group = 0;
    only.effects.clear();
    for (const QString &type : {QStringLiteral("motion"), QStringLiteral("opacity"), QStringLiteral("timeRemap")})
        only.effects.append(effects::make(type));
    only.effects += baked;
    solo.clips.append(only);
    for (Track &t : solo.tracks)
        t.hidden = t.muted = false;
    SequenceSet scene;
    scene.root = 1;
    scene.sequences.insert(1, solo);
    for (const SequenceEntry &entry : m_timeline->library())
        if (!scene.sequences.contains(entry.id) && entry.id != 1)
            scene.sequences.insert(entry.id, entry.state);

    const QString output = uniquePath(folder, QFileInfo(clip.path).completeBaseName() + tr(" Rendered"), "mov");
    const QString original = clip.path;
    const int clipId = clip.id;
    const qint64 offsetUs = state.framesToUs(first);
    QJsonArray effectJson;
    for (const Effect &e : stored.effects)
        if (const EffectDef *def = effects::find(e.type); def && !def->intrinsic)
            effectJson.append(effectToJson(e));
    emit message(tr("Rendering %1 with its effects…").arg(QFileInfo(original).fileName()));
    QPointer<ClipOps> self(this);
    QThread *thread = QThread::create([self, scene, last, first, output, original, clipId, offsetUs, effectJson] {
        QString error;
        const bool ok = Exporter::run(scene, 0, last - first, output, "prores", [](double) { return true; }, &error, false);
        QMetaObject::invokeMethod(qApp, [self, ok, error, output, original, clipId, offsetUs, effectJson] {
            if (!self)
                return;
            if (!ok || !self->m_pool->addNow(output, self->m_pool->binOf(original))) {
                emit self->message(tr("Couldn't render %1: %2").arg(QFileInfo(original).fileName(), error.left(200)));
                return;
            }
            QVariantMap rendered = self->m_pool->viewState("renderedFrom").toMap();
            rendered.insert(output, QVariantMap{{"path", original}, {"offsetUs", offsetUs}, {"effects", effectJson.toVariantList()}});
            self->m_pool->setViewState("renderedFrom", rendered);
            const MediaInfo *made = self->m_pool->info(output);
            self->m_timeline->editWith(tr("Render and Replace"), [&](TimelineState &next) {
                Clip *c = next.find(clipId);
                if (!c || c->path != original)
                    return;
                c->path = output;
                c->name = made ? made->name : QFileInfo(output).fileName();
                c->in = qMax<qint64>(0, c->in - next.usToFrames(offsetUs));
                c->sourceUs = made ? made->durationUs : c->sourceUs;
                c->effects.removeIf([](const Effect &e) {
                    const EffectDef *def = effects::find(e.type);
                    return def && !def->intrinsic;
                });
            });
            emit self->message(tr("Rendered and replaced %1").arg(QFileInfo(original).fileName()));
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
    return true;
}

QString ClipOps::audioEditor(const QString &command)
{
    if (!command.isEmpty())
        return QStandardPaths::findExecutable(command).isEmpty() && !QFileInfo(command).isExecutable() ? QString() : command;
    for (const char *name : {"audacity", "tenacity", "ocenaudio", "audition"})
        if (!QStandardPaths::findExecutable(name).isEmpty())
            return name;
    return {};
}

bool ClipOps::editInAudioEditor(int id, const QString &folder, const QString &command)
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (!clip || clip->video || clip->kind != "media" || clip->sourceUs < 0 || !state.editable(clip->track)) {
        emit message(tr("Select an audio clip to edit in an audio editor."));
        return false;
    }
    const MediaInfo *media = m_pool->info(clip->path);
    if (!media || !media->valid || !media->hasAudio)
        return false;
    // Already an edit file: open it again as it is.
    const QVariantMap edits = m_pool->viewState("audioEdits").toMap();
    QString editor = audioEditor(command);
    auto open = [this, editor](const QString &file) {
        bool started = !editor.isEmpty() && QProcess::startDetached(editor, {file});
        if (!started)
            started = QDesktopServices::openUrl(QUrl::fromLocalFile(file));
        if (!started)
            emit message(tr("No audio editor was found to open %1. Set one in Preferences > Audio.").arg(QFileInfo(file).fileName()));
        if (!m_watcher) {
            m_watcher = new QFileSystemWatcher(this);
            m_editedTimer = new QTimer(this);
            m_editedTimer->setSingleShot(true);
            m_editedTimer->setInterval(800);
            // An editor saves by rewriting or replacing the file; once it
            // settles, the clip hears the new sound.
            connect(m_watcher, &QFileSystemWatcher::fileChanged, this, [this](const QString &path) {
                m_edited.insert(path);
                if (!m_watcher->files().contains(path) && QFileInfo::exists(path))
                    m_watcher->addPath(path);
                m_editedTimer->start();
            });
            connect(m_editedTimer, &QTimer::timeout, this, [this] {
                for (const QString &path : std::as_const(m_edited)) {
                    if (!QFileInfo::exists(path))
                        continue;
                    if (!m_watcher->files().contains(path))
                        m_watcher->addPath(path);
                    Compositor::fileChanged(path);
                    WaveformStore::instance()->forget(path);
                    m_pool->reprobe(path);
                    emit message(tr("Updated %1 from the audio editor.").arg(QFileInfo(path).fileName()));
                }
                m_edited.clear();
                m_timeline->touch();
            });
        }
        if (!m_watcher->files().contains(file))
            m_watcher->addPath(file);
    };
    if (edits.contains(clip->path)) {
        open(clip->path);
        return true;
    }
    QDir().mkpath(folder);
    const qint64 handle = 1'000'000;
    const qint64 firstUs = qMax<qint64>(0, state.framesToUs(clip->in) - handle);
    const qint64 lastUs = qMin(media->durationUs, state.framesToUs(clip->in + qint64(std::ceil(clip->duration * clip->speed))) + handle);
    const QString output = uniquePath(folder, QFileInfo(clip->path).completeBaseName() + tr(" Audio Edit"), "wav");
    const QStringList args{"-hide_banner", "-loglevel", "error", "-y", "-ss", QString::number(firstUs / 1e6, 'f', 6), "-i", clip->path,
                           "-t", QString::number((lastUs - firstUs) / 1e6, 'f', 6), "-map", "0:a:0", "-vn", "-c:a", "pcm_s24le", output};
    const QString original = clip->path;
    enqueue(tr("Edit in Audio Editor"), {"ffmpeg", args, output, [this, id, original, firstUs, open](bool ok, const QString &out, const QByteArray &log) {
        if (!ok || !m_pool->addNow(out, m_pool->binOf(original))) {
            emit message(tr("Couldn't render %1 for editing: %2").arg(QFileInfo(original).fileName(), QString::fromUtf8(log).trimmed().left(200)));
            return;
        }
        QVariantMap edits = m_pool->viewState("audioEdits").toMap();
        edits.insert(out, QVariantMap{{"path", original}, {"offsetUs", firstUs}});
        m_pool->setViewState("audioEdits", edits);
        const MediaInfo *made = m_pool->info(out);
        m_timeline->editWith(tr("Edit in Audio Editor"), [&](TimelineState &next) {
            Clip *c = next.find(id);
            if (!c || c->path != original)
                return;
            c->path = out;
            c->name = made ? made->name : QFileInfo(out).fileName();
            c->in = qMax<qint64>(0, c->in - next.usToFrames(firstUs));
            c->sourceUs = made ? made->durationUs : c->sourceUs;
        });
        open(out);
    }});
    return true;
}

int ClipOps::restoreUnrendered(const QVariantList &ids)
{
    const QVariantMap rendered = m_pool->viewState("renderedFrom").toMap();
    int restored = 0;
    const QList<int> list = toIds(ids);
    m_timeline->editWith(tr("Restore Unrendered"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !rendered.contains(clip->path) || !state.editable(clip->track))
                continue;
            const QVariantMap from = rendered.value(clip->path).toMap();
            const QString original = from.value("path").toString();
            const MediaInfo *media = m_pool->info(original);
            clip->path = original;
            clip->name = media ? media->name : QFileInfo(original).fileName();
            clip->in += state.usToFrames(from.value("offsetUs").toLongLong());
            clip->item.remove("compositorLink"); // unlinked from its comp
            if (media)
                clip->sourceUs = media->durationUs;
            if (from.contains("duration")) // Truncate Silence shortened it
                clip->duration = from.value("duration").toLongLong();
            // Effects rendered into the file come back on the clip.
            for (const QVariant &e : from.value("effects").toList())
                clip->effects.append(effectFromJson(QJsonObject::fromVariantMap(e.toMap())));
            ++restored;
        }
    });
    if (restored == 0)
        emit message(tr("Select clips that were rendered and replaced."));
    return restored;
}

// ---- Extract Audio -------------------------------------------------------------------

bool ClipOps::extractAudio(const QStringList &paths, const QString &fallbackFolder, int bin)
{
    int queued = 0;
    for (const QString &path : paths) {
        const MediaInfo *media = m_pool->info(path);
        if (!media || !media->valid || !media->hasAudio)
            continue;
        const QString beside = QFileInfo(path).absolutePath();
        const QString folder = writableFolder(beside) ? beside : fallbackFolder;
        QDir().mkpath(folder);
        const QString output = uniquePath(folder, QFileInfo(path).completeBaseName() + tr(" Extracted"), "wav");
        const QStringList args{"-hide_banner", "-loglevel", "error", "-y", "-i", path, "-map", "0:a:0", "-vn", "-c:a", "pcm_s24le", output};
        enqueue(tr("Extract Audio"), {"ffmpeg", args, output, [this, bin, path](bool ok, const QString &out, const QByteArray &log) {
            if (!ok || !m_pool->addNow(out, bin)) {
                emit message(tr("Couldn't extract the sound of %1: %2").arg(QFileInfo(path).fileName(), QString::fromUtf8(log).trimmed().left(200)));
                return;
            }
            emit message(tr("Extracted %1").arg(QFileInfo(out).fileName()));
        }});
        ++queued;
    }
    if (queued == 0)
        emit message(tr("Select project items with sound to extract it."));
    return queued > 0;
}

// ---- Scene Edit Detection ------------------------------------------------------------

namespace {

QStringList sceneArguments(const QString &path, double from, double to, double threshold)
{
    return {"-hide_banner", "-nostats", "-ss", QString::number(from, 'f', 6), "-i", path, "-t", QString::number(qMax(0.0, to - from), 'f', 6),
            "-an", "-vf", QString("scale=320:-2,select='gt(scene,%1)',showinfo").arg(qBound(0.05, threshold, 0.95)), "-f", "null", "-"};
}

QVector<double> parseScenes(const QByteArray &log, double from)
{
    QVector<double> out;
    static const QRegularExpression time("pts_time:\\s*([0-9.]+)");
    for (const QByteArray &line : log.split('\n')) {
        if (!line.contains("Parsed_showinfo"))
            continue;
        const auto match = time.match(QString::fromUtf8(line));
        if (match.hasMatch())
            out.append(from + match.captured(1).toDouble());
    }
    return out;
}

}

QVector<double> ClipOps::sceneChanges(const QString &path, double fromSeconds, double toSeconds, double threshold)
{
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start("ffmpeg", sceneArguments(path, fromSeconds, toSeconds, threshold));
    if (!process.waitForFinished(120000))
        return {};
    return parseScenes(process.readAll(), fromSeconds);
}

bool ClipOps::detectScenes(const QVariantList &ids, bool cut, bool subclips, bool markers, double threshold, int bin)
{
    const TimelineState &state = m_timeline->state();
    int queued = 0;
    for (const int id : toIds(ids)) {
        const Clip *clip = state.find(id);
        if (!clip || !clip->video || clip->kind != "media" || clip->sourceUs < 0)
            continue;
        const double from = state.framesToUs(clip->in) / 1e6;
        const double to = state.framesToUs(clip->in + qint64(std::ceil(clip->duration * clip->speed))) / 1e6;
        const QString path = clip->path;
        const int clipId = clip->id;
        Job job{"ffmpeg", sceneArguments(path, from, to, threshold), QString(), {}};
        job.done = [=, this](bool ok, const QString &, const QByteArray &log) {
            if (!ok) {
                emit message(tr("Scene Edit Detection couldn't read %1.").arg(QFileInfo(path).fileName()));
                return;
            }
            const QVector<double> scenes = parseScenes(log, from);
            const TimelineState &now = m_timeline->state();
            const Clip *c = now.find(clipId);
            if (!c || c->path != path) {
                emit message(tr("The clip changed while scenes were being detected."));
                return;
            }
            const QString clipName = c->name;
            // Source seconds to sequence frames on this clip.
            QList<qint64> frames;
            for (const double seconds : scenes) {
                const qint64 f = qint64(std::llround(c->frameAt(double(now.usToFrames(qint64(seconds * 1e6))))));
                if (f > c->start && f < c->end() && !frames.contains(f))
                    frames.append(f);
            }
            std::sort(frames.begin(), frames.end());
            if (frames.isEmpty()) {
                emit message(tr("No scene changes found in %1.").arg(c->name));
                return;
            }
            if (subclips) {
                // One subclip per scene, from the clip's In to its Out.
                QVector<double> bounds{from};
                for (const double s : scenes)
                    if (s > from && s < to)
                        bounds.append(s);
                bounds.append(to);
                const int subBin = m_pool->newBin(tr("%1 Scenes").arg(QFileInfo(path).completeBaseName()), bin);
                for (int i = 0; i + 1 < bounds.size(); ++i)
                    m_pool->makeSubclip(path, tr("%1 Scene %2").arg(QFileInfo(path).completeBaseName()).arg(i + 1),
                                        qint64(bounds[i] * 1e6), qint64(bounds[i + 1] * 1e6), subBin);
            }
            if (cut || markers)
                m_timeline->editWith(tr("Scene Edit Detection"), [&](TimelineState &next) {
                    // The clip and its linked sound, by track and span: their
                    // pieces stay inside the original span as I cut.
                    QSet<int> tracks;
                    for (const int linked : next.withLinked({clipId}))
                        if (const Clip *l = next.find(linked))
                            tracks.insert(l->track);
                    const qint64 spanFrom = c->start, spanTo = c->end();
                    for (const qint64 f : frames) {
                        if (cut) {
                            QList<int> here;
                            for (const Clip &piece : next.clips)
                                if (tracks.contains(piece.track) && piece.start >= spanFrom && piece.end() <= spanTo && piece.start < f && piece.end() > f)
                                    here.append(piece.id);
                            next.split(here, f);
                        }
                        if (markers && next.markerAt(f) < 0) {
                            Marker marker;
                            marker.frame = f;
                            marker.name = tr("Scene");
                            next.markers.append(marker);
                        }
                    }
                    std::sort(next.markers.begin(), next.markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
                });
            emit message(tr("Found %n scene change(s) in %1", "", frames.size()).arg(clipName));
        };
        enqueue(tr("Scene Edit Detection"), job);
        ++queued;
    }
    if (queued == 0)
        emit message(tr("Select video clips to detect scene edits in."));
    return queued > 0;
}

// ---- Normalize Master Track -------------------------------------------------------------

double ClipOps::mixPeakDb() const
{
    return peakOf(m_timeline->scene());
}

double ClipOps::peakOf(SequenceSet scene)
{
    auto it = scene.sequences.find(scene.root);
    if (it == scene.sequences.end())
        return -96;
    it.value().masterVolume = 0;
    const TimelineState &root = it.value();
    const qint64 total = root.framesToSamples(root.duration());
    Compositor compositor;
    constexpr int block = 4800;
    std::vector<float> buffer(block * 2);
    float peak = 0;
    for (qint64 at = 0; at < total; at += block) {
        const int n = int(qMin<qint64>(block, total - at));
        std::fill(buffer.begin(), buffer.end(), 0.0f);
        compositor.mixAudio(scene, at, n, buffer.data());
        for (int i = 0; i < n * 2; ++i)
            peak = qMax(peak, std::abs(buffer[i]));
    }
    return peak <= 1e-6f ? -96 : 20 * std::log10(peak);
}

QVariantMap ClipOps::loudnessOf(SequenceSet scene, int threads)
{
    auto it = scene.sequences.find(scene.root);
    if (it == scene.sequences.end())
        return {};
    const TimelineState &root = it.value();
    const int rate = root.sampleRate();
    const qint64 total = root.framesToSamples(root.duration());
    dsp::LoudnessMeter meter, dialogue;
    meter.setup(rate);
    dialogue.setup(rate);
    if (total <= 0)
        return {};
    // Dialogue gating: a second meter hears only the stretches where a clip
    // marked Dialogue (Essential Sound) plays on a track that sounds.
    std::vector<std::pair<qint64, qint64>> speech;
    for (const Clip &clip : root.clips)
        if (!clip.video && clip.enabled && clip.soundType == "dialogue" && root.validTrack(clip.track) && !root.tracks[clip.track].muted)
            speech.push_back({root.framesToSamples(clip.start), root.framesToSamples(clip.end())});
    std::sort(speech.begin(), speech.end());
    std::vector<std::pair<qint64, qint64>> merged; // overlapping dialogue counts once
    for (const auto &span : speech)
        if (!merged.empty() && span.first <= merged.back().second)
            merged.back().second = std::max(merged.back().second, span.second);
        else
            merged.push_back(span);
    speech = merged;
    qint64 speechSamples = 0;
    const qint64 segment = qint64(rate) * 10, preroll = qint64(rate) * 2;
    QThreadPool pool;
    pool.setMaxThreadCount(threads > 0 ? threads : std::max(1, QThread::idealThreadCount()));
    const int batch = pool.maxThreadCount();
    struct Part { qint64 from = 0, to = 0; std::vector<float> sound; };
    for (qint64 start = 0; start < total; start += segment * batch) {
        std::vector<Part> parts;
        for (int i = 0; i < batch && start + i * segment < total; ++i) {
            const qint64 from = start + i * segment;
            parts.push_back({from, std::min(total, from + segment), {}});
        }
        QtConcurrent::blockingMap(&pool, parts, [&scene, preroll](Part &part) {
            Compositor compositor;
            const qint64 warm = std::max<qint64>(0, part.from - preroll);
            std::vector<float> block(4800 * 2);
            part.sound.assign(size_t(part.to - part.from) * 2, 0.0f);
            for (qint64 at = warm; at < part.to; at += 4800) {
                const int n = int(std::min<qint64>(4800, part.to - at));
                std::fill(block.begin(), block.end(), 0.0f);
                compositor.mixAudio(scene, at, n, block.data());
                for (int i = 0; i < n; ++i)
                    if (at + i >= part.from) {
                        part.sound[size_t(at + i - part.from) * 2] = block[size_t(i) * 2];
                        part.sound[size_t(at + i - part.from) * 2 + 1] = block[size_t(i) * 2 + 1];
                    }
            }
        });
        for (const Part &part : parts) {
            meter.run(part.sound.data(), int(part.to - part.from));
            for (const auto &[a, b] : speech) {
                const qint64 from = std::max(a, part.from), to = std::min(b, part.to);
                if (to > from) {
                    dialogue.run(part.sound.data() + size_t(from - part.from) * 2, int(to - from));
                    speechSamples += to - from;
                }
            }
        }
    }
    return {{"lufs", meter.integrated()}, {"dialogueLufs", speechSamples > 0 ? dialogue.integrated() : -120.0},
            {"dialogueSeconds", double(speechSamples) / rate}, {"range", meter.range()}, {"truePeakDb", meter.truePeakDb()},
            {"maxMomentary", meter.maxMomentary()}, {"maxShortTerm", meter.maxShortTerm()}, {"seconds", meter.seconds()}};
}

bool ClipOps::analyzeSequenceLoudness()
{
    if (m_measuring || m_timeline->duration() <= 0)
        return false;
    m_measuring = true;
    m_task = tr("Analyze Loudness");
    emit busyChanged();
    auto *watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher] {
        m_lastLoudness = watcher->result();
        watcher->deleteLater();
        m_measuring = false;
        m_task.clear();
        emit busyChanged();
        const QVariantMap &r = m_lastLoudness;
        if (r.value("lufs", -120.0).toDouble() <= -69)
            emit message(tr("The sequence is silent."));
        else
            emit message(tr("Sequence loudness: %1 LUFS integrated, %2 LU range, true peak %3 dBTP (max short-term %4, max momentary %5 LUFS)")
                             .arg(r.value("lufs").toDouble(), 0, 'f', 1).arg(r.value("range").toDouble(), 0, 'f', 1)
                             .arg(r.value("truePeakDb").toDouble(), 0, 'f', 1).arg(r.value("maxShortTerm").toDouble(), 0, 'f', 1)
                             .arg(r.value("maxMomentary").toDouble(), 0, 'f', 1)
                         + (r.value("dialogueSeconds").toDouble() > 0
                                ? tr("; dialogue-gated %1 LUFS over %2 s of dialogue").arg(r.value("dialogueLufs").toDouble(), 0, 'f', 1).arg(r.value("dialogueSeconds").toDouble(), 0, 'f', 1)
                                : QString()));
        emit sequenceLoudnessReady(r);
        emit finished(tr("Analyze Loudness"));
    });
    watcher->setFuture(QtConcurrent::run([scene = m_timeline->scene()] { return ClipOps::loudnessOf(scene); }));
    return true;
}

bool ClipOps::normalizeMaster(double targetDb)
{
    if (m_measuring || m_timeline->duration() <= 0)
        return false;
    m_measuring = true;
    m_task = tr("Normalize Master Track");
    emit busyChanged();
    auto *watcher = new QFutureWatcher<double>(this);
    connect(watcher, &QFutureWatcher<double>::finished, this, [this, watcher, targetDb] {
        const double peak = watcher->result();
        watcher->deleteLater();
        m_measuring = false;
        m_task.clear();
        emit busyChanged();
        if (peak <= -95) {
            emit message(tr("The sequence is silent; there's nothing to normalize."));
            return;
        }
        m_timeline->setMasterVolume(qBound(-96.0, targetDb - peak, 15.0));
        emit message(tr("Master track set to %1 dB (the mix peaked at %2 dB)").arg(targetDb - peak, 0, 'f', 1).arg(peak, 0, 'f', 1));
        emit finished(tr("Normalize Master Track"));
    });
    watcher->setFuture(QtConcurrent::run(&ClipOps::peakOf, m_timeline->scene()));
    return true;
}

// ---- Simplify and Auto Reframe ------------------------------------------------------------

void ClipOps::simplify(TimelineState &state, bool removeDisabled, bool closeGaps, bool removeEmptyTracks, bool removeMuted)
{
    if (removeDisabled || removeMuted) {
        QList<int> drop;
        for (const Clip &clip : state.clips) {
            const Track &track = state.tracks[clip.track];
            if ((removeDisabled && !clip.enabled) || (removeMuted && (track.video ? track.hidden : track.muted)))
                drop.append(clip.id);
        }
        for (const int id : drop)
            state.clips.removeAt(state.indexOf(id));
    }
    if (closeGaps)
        state.closeGaps();
    if (removeEmptyTracks)
        for (int t = state.tracks.size() - 1; t >= 0; --t)
            state.removeTrack(t); // refuses tracks with clips and the last of a kind
}

int ClipOps::simplifySequence(bool removeDisabled, bool closeGaps, bool removeEmptyTracks, bool removeMuted)
{
    const int source = m_timeline->activeSequence();
    const QString name = m_timeline->activeName();
    const int copy = m_timeline->duplicateSequence(source);
    if (copy <= 0)
        return 0;
    m_timeline->renameSequence(copy, name + "_Simplified");
    m_timeline->openSequence(copy);
    m_timeline->editWith(tr("Simplify Sequence"), [&](TimelineState &state) {
        simplify(state, removeDisabled, closeGaps, removeEmptyTracks, removeMuted);
    });
    return copy;
}

int ClipOps::autoReframe(int width, int height, const QString &name, int motionPreset)
{
    if (width < 16 || height < 16)
        return 0;
    const int source = m_timeline->activeSequence();
    const int copy = m_timeline->duplicateSequence(source);
    if (copy <= 0)
        return 0;
    m_timeline->renameSequence(copy, name.trimmed().isEmpty() ? m_timeline->activeName() + tr(" - Auto Reframed") : name);
    m_timeline->openSequence(copy);
    const TimelineState &now = m_timeline->state();
    m_timeline->setSequenceFormat(width, height, now.fpsNum, now.fpsDen);
    m_timeline->editWith(tr("Auto Reframe Sequence"), [&](TimelineState &state) {
        for (Clip &clip : state.clips) {
            if (!clip.video || (clip.kind != "media" && clip.kind != "sequence"))
                continue;
            QSizeF native;
            if (clip.kind == "media")
                native = MediaInfo::knownDisplaySize(clip.path);
            else if (const TimelineState *inner = m_timeline->sequenceState(clip.sequenceId))
                native = QSizeF(inner->width, inner->height);
            if (native.isEmpty())
                continue;
            // Media: the Auto Reframe effect, which fills the new frame and
            // pans to follow the action (faces first), as Premiere applies.
            if (clip.kind == "media") {
                if (!clip.effect("autoReframe")) {
                    Effect reframe;
                    reframe.type = "autoReframe";
                    reframe.params["preset"] = Param{double(motionPreset), {}};
                    clip.effects.append(reframe);
                }
                continue;
            }
            // Nests: filled and centered (they have no one file to follow).
            const double cover = qMax(width / native.width(), height / native.height());
            const double fit = qMin(width / native.width(), height / native.height());
            for (Effect &effect : clip.effects)
                if (effect.type == "motion") {
                    Param &scale = effect.params["scale"];
                    scale.keys.clear();
                    scale.value = cover / fit * 100; // nests are fitted already
                }
        }
    });
    return copy;
}

QVariantMap ClipOps::usageCounts() const
{
    QHash<QString, QPair<int, int>> counts;
    for (const QVariant &v : m_timeline->sequences()) {
        const TimelineState *state = m_timeline->sequenceState(v.toMap().value("id").toInt());
        if (!state)
            continue;
        for (const Clip &clip : state->clips) {
            const QString key = clip.kind == "sequence" ? QString("sequence://%1").arg(clip.sequenceId)
                              : clip.kind == "media" ? clip.path : QString();
            if (key.isEmpty())
                continue;
            auto &count = counts[key];
            (clip.video ? count.first : count.second) += 1;
        }
    }
    QVariantMap out;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        out.insert(it.key(), QVariantMap{{"video", it->first}, {"audio", it->second}});
    return out;
}

QVariantList ClipOps::usesOf(const QString &key) const
{
    QVariantList out;
    const bool nested = key.startsWith("sequence://");
    const int nestedId = nested ? key.mid(11).toInt() : 0;
    for (const QVariant &v : m_timeline->sequences()) {
        const QVariantMap info = v.toMap();
        const TimelineState *state = m_timeline->sequenceState(info.value("id").toInt());
        if (!state)
            continue;
        QList<const Clip *> found;
        for (const Clip &clip : state->clips)
            if (nested ? (clip.kind == "sequence" && clip.sequenceId == nestedId) : (clip.kind == "media" && clip.path == key))
                found.append(&clip);
        std::sort(found.begin(), found.end(), [](const Clip *a, const Clip *b) {
            return a->start != b->start ? a->start < b->start : a->track < b->track;
        });
        for (const Clip *clip : found)
            out.append(QVariantMap{{"sequenceId", info.value("id")}, {"sequence", info.value("name")},
                                   {"frame", clip->start}, {"track", clip->track}, {"video", clip->video},
                                   {"clipId", clip->id}});
    }
    return out;
}

QVariantList ClipOps::splitEdit(const QString &path, qint64 at, bool insert, qint64 videoInUs, qint64 videoOutUs,
                                qint64 audioInUs, qint64 audioOutUs)
{
    const MediaInfo *info = m_pool->info(path);
    if (!info || !info->valid || videoOutUs <= videoInUs || audioOutUs <= audioInUs)
        return {};
    const qint64 from = qMin(videoInUs, audioInUs), to = qMax(videoOutUs, audioOutUs);
    const int videoTrack = m_timeline->videoTarget(), audioTrack = m_timeline->audioTarget();
    QList<int> made;
    m_timeline->editWith(insert ? tr("Insert %1").arg(info->name) : tr("Overwrite %1").arg(info->name), [&](TimelineState &state) {
        // The whole span goes in, then each side gives back what's outside its own marks.
        made = state.place(*info, from, to, at, videoTrack, audioTrack, insert);
        for (const int id : made) {
            Clip *clip = state.find(id);
            if (!clip)
                continue;
            const qint64 head = state.usToFrames(clip->video ? videoInUs : audioInUs) - state.usToFrames(from);
            const qint64 tail = state.usToFrames(to) - state.usToFrames(clip->video ? videoOutUs : audioOutUs);
            if (head + tail >= clip->duration)
                continue;
            clip->start += head;
            clip->in += head;
            clip->duration -= head + tail;
        }
    });
    QVariantList out;
    for (const int id : made)
        out.append(id);
    return out;
}

int ClipOps::pasteMarkers(const QVariantList &markers, qint64 at)
{
    int added = 0;
    m_timeline->editWith(tr("Paste Markers"), [&](TimelineState &state) {
        for (const QVariant &v : markers) {
            const QVariantMap m = v.toMap();
            Marker marker;
            marker.frame = qMax<qint64>(0, at + m.value("offset").toLongLong());
            if (std::any_of(state.markers.cbegin(), state.markers.cend(), [&](const Marker &o) { return o.frame == marker.frame; }))
                continue; // one marker per frame
            marker.duration = m.value("duration").toLongLong();
            marker.name = m.value("name").toString();
            marker.comment = m.value("comment").toString();
            marker.color = m.value("color").toInt();
            marker.type = m.value("type").toString() == "Comment" ? QString() : m.value("type").toString();
            marker.url = m.value("url").toString();
            marker.target = m.value("target").toString();
            state.markers.append(marker);
            ++added;
        }
        std::sort(state.markers.begin(), state.markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
    });
    return added;
}

bool ClipOps::deleteHistory(int index)
{
    QUndoStack *stack = m_timeline->undoStack();
    if (index < 1 || index > stack->count())
        return false;
    stack->setIndex(index - 1);
    // Pushing a command that's already obsolete clears the redo states
    // and leaves nothing of its own on the stack.
    auto *drop = new QUndoCommand;
    drop->setObsolete(true);
    stack->push(drop);
    emit m_timeline->historyChanged();
    return stack->count() == index - 1;
}

int ClipOps::removeUses(const QStringList &keys)
{
    int removed = 0;
    m_timeline->editAllWith(tr("Remove Clips"), [&](QVector<SequenceEntry> &entries) {
        for (SequenceEntry &entry : entries) {
            QSet<int> gone;
            for (const Clip &clip : entry.state.clips)
                if ((clip.kind == "media" && keys.contains(clip.path))
                    || (clip.kind == "sequence" && keys.contains(QString("sequence://%1").arg(clip.sequenceId))))
                    gone.insert(clip.id);
            removed += gone.size();
            entry.state.clips.erase(std::remove_if(entry.state.clips.begin(), entry.state.clips.end(),
                                                   [&](const Clip &clip) { return gone.contains(clip.id); }),
                                    entry.state.clips.end());
        }
    });
    return removed;
}

QVariantList ClipOps::automateToSequence(const QVariantList &items, const QVariantMap &options)
{
    const TimelineState &now = m_timeline->state();
    const bool markers = options.value("placement").toString() == "markers";
    const bool insert = options.value("insert").toBool();
    const qint64 overlap = qMax<qint64>(0, options.value("overlap").toLongLong());
    const qint64 stillFrames = qMax<qint64>(0, options.value("stillFrames").toLongLong());
    const bool videoTransitions = options.value("videoTransitions").toBool();
    const bool audioTransitions = options.value("audioTransitions").toBool();
    const bool wantVideo = !options.value("ignoreVideo").toBool(), wantAudio = !options.value("ignoreAudio").toBool();
    const double poolStill = m_pool->property("stillSeconds").toDouble();
    const double defaultStill = poolStill > 0 ? poolStill : 5;

    struct Piece { MediaInfo info; qint64 inUs, outUs; qint64 length; double stillSeconds; };
    QList<Piece> pieces;
    for (const QVariant &v : items) {
        const QVariantMap item = v.toMap();
        const MediaInfo *info = m_pool->info(item.value("path").toString());
        if (!info || !info->valid || !((wantVideo && info->hasVideo) || (wantAudio && info->hasAudio)))
            continue;
        pieces.append(Piece{*info, item.value("inUs", -1).toLongLong(), item.value("outUs", -1).toLongLong(), 0, defaultStill});
    }
    if (pieces.isEmpty())
        return {};

    // At markers: the unnumbered ones, in time order.
    QList<qint64> spots;
    if (markers) {
        static const QRegularExpression number(QStringLiteral("^\\s*\\d+\\s*$"));
        for (const Marker &marker : now.markers)
            if (!number.match(marker.name).hasMatch())
                spots.append(marker.frame);
        std::sort(spots.begin(), spots.end());
        if (spots.isEmpty()) {
            emit message(tr("The sequence has no unnumbered markers to place clips at."));
            return {};
        }
        while (pieces.size() > spots.size())
            pieces.removeLast();
    }

    const int videoTrack = m_timeline->videoTarget(), audioTrack = m_timeline->audioTarget();
    QList<int> made;
    m_timeline->editWith(tr("Automate to Sequence"), [&](TimelineState &state) {
        // An empty sequence takes the first clip's format, as placing it would,
        // before the lengths are counted in its frames.
        if (!state.formatSet && state.clips.isEmpty())
            for (const Piece &piece : pieces)
                if (piece.info.hasVideo && wantVideo) {
                    state.adoptFormat(piece.info);
                    break;
                }
        // Each one's length, as TimelineState::place will give it.
        for (Piece &piece : pieces) {
            if (piece.info.isStill) {
                if (stillFrames > 0) {
                    piece.inUs = piece.outUs = -1;
                    piece.stillSeconds = stillFrames / state.fps();
                    piece.length = stillFrames;
                } else {
                    piece.length = piece.inUs >= 0 && piece.outUs > piece.inUs ? state.usToFrames(piece.outUs - piece.inUs)
                                                                             : std::llround(defaultStill * state.fps());
                }
            } else {
                const qint64 source = qMax<qint64>(1, state.usToFrames(piece.info.durationUs));
                const qint64 in = qBound<qint64>(0, state.usToFrames(qMax<qint64>(0, piece.inUs)), source - 1);
                const qint64 out = piece.outUs > 0 ? qBound<qint64>(in + 1, state.usToFrames(piece.outUs), source) : source;
                piece.length = out - in;
            }
            piece.length = qMax<qint64>(1, piece.length);
        }
        // Where each one starts: one after another from `at`, each `overlap`
        // frames over the last, or at the markers.
        QList<qint64> starts = spots.mid(0, pieces.size());
        if (!markers) {
            qint64 at = qMax<qint64>(0, options.value("at").toLongLong());
            for (const Piece &piece : pieces) {
                starts.append(at);
                at += piece.length - qMin(overlap, piece.length - 1);
            }
        }
        // An insert opens the room first, so the overlaps land on the clips
        // just placed rather than splitting the ones already there.
        if (insert && !markers)
            state.openGap(starts.first(), starts.last() + pieces.last().length - starts.first());
        // At markers an insert works backwards, so the earlier markers stay put.
        QList<int> order;
        for (int i = 0; i < pieces.size(); ++i)
            order.append(i);
        if (insert && markers)
            std::reverse(order.begin(), order.end());
        for (const int i : order) {
            const Piece &piece = pieces[i];
            const QList<int> ids = state.place(piece.info, piece.inUs, piece.outUs, starts[i], videoTrack, audioTrack,
                                               insert && markers, wantVideo, wantAudio, piece.stillSeconds);
            made += ids;
            if (i == 0 || markers)
                continue;
            const qint64 length = overlap > 0 ? overlap : qMax<qint64>(2, std::llround(state.fps()));
            for (const int id : ids) {
                const Clip *clip = state.find(id);
                if (clip && (clip->video ? videoTransitions : audioTransitions))
                    state.setTransition(id, true, qMin(length, clip->duration / 2), {});
            }
        }
    });
    if (made.isEmpty()) {
        emit message(tr("Nothing was placed: the target tracks are locked or missing."));
        return {};
    }
    QVariantList out;
    for (const int id : made)
        out.append(id);
    return out;
}
