#include "previewcache.h"

#include "audiopreview.h"
#include "compositor.h"
#include "exporter.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QThread>
#include <algorithm>

PreviewCache *PreviewCache::instance()
{
    // Render threads look previews up too; whichever thread asks first,
    // the object lives on the main thread with the interface.
    static PreviewCache *cache = [] {
        auto *created = new PreviewCache;
        if (QCoreApplication::instance())
            created->moveToThread(QCoreApplication::instance()->thread());
        return created;
    }();
    return cache;
}

PreviewCache::PreviewCache(QObject *parent)
    : QObject(parent)
{
}

PreviewCache::~PreviewCache()
{
    shutdown();
}

void PreviewCache::shutdown()
{
    m_cancel = true;
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
}

QString PreviewCache::directory() const
{
    return m_videoFolder.isEmpty() ? Compositor::cacheDirectoryPath() + "/previews" : m_videoFolder;
}

QString PreviewCache::audioDirectory() const
{
    return m_audioFolder.isEmpty() ? Compositor::cacheDirectoryPath() + "/previews" : m_audioFolder;
}

void PreviewCache::setFolders(const QString &video, const QString &audio)
{
    AudioPreviews::instance()->setFolder(audio.isEmpty() ? Compositor::cacheDirectoryPath() + "/previews" : audio);
    if (video == m_videoFolder && audio == m_audioFolder)
        return;
    m_videoFolder = video;
    m_audioFolder = audio;
    m_all.clear();
    loadIndex();
    revalidate();
    AudioPreviews::instance()->setScene(m_scene);
}

// ---- What a stretch of the sequence depends on -------------------------------------

namespace {

bool visibleVideo(const TimelineState &state, const Clip &clip)
{
    return clip.video && clip.enabled && clip.track >= 0 && clip.track < state.tracks.size()
           && state.tracks[clip.track].video && !state.tracks[clip.track].hidden;
}

void collectNested(const SequenceSet &scene, int id, QSet<int> *seen)
{
    if (seen->contains(id))
        return;
    seen->insert(id);
    if (const TimelineState *state = scene.find(id))
        for (const Clip &clip : state->clips)
            if (clip.kind == "sequence")
                collectNested(scene, clip.sequenceId, seen);
}

// Interval boundaries: every point where the set of visible clips changes.
QVector<qint64> boundaries(const TimelineState &state, qint64 from, qint64 to)
{
    QVector<qint64> points{from, to};
    for (const Clip &clip : state.clips) {
        if (!visibleVideo(state, clip))
            continue;
        const ClipSpan span = clipSpan(state, clip);
        for (const qint64 p : {span.from, span.to, clip.start + clip.transIn, clip.end() - clip.transOut})
            if (p > from && p < to)
                points.append(p);
    }
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
    return points;
}

}

QByteArray PreviewCache::signature(const SequenceSet &scene, qint64 from, qint64 to)
{
    const TimelineState *state = scene.find(scene.root);
    if (!state)
        return {};
    QJsonArray parts;
    parts.append(QJsonArray{state->width, state->height, state->fpsNum, state->fpsDen, double(from), double(to)});
    // Sequence Settings > Video Previews shape the files too.
    const SequenceSettings &look = state->settings;
    if (look.previewFormat != "auto" || look.previewWidth > 0 || look.maxBitDepth || look.maxRenderQuality)
        parts.append(QJsonArray{look.previewFormat, look.previewWidth, look.previewHeight, look.maxBitDepth, look.maxRenderQuality});
    QJsonArray tracks;
    for (const Track &track : state->tracks)
        tracks.append(track.video && !track.hidden);
    parts.append(tracks);
    QSet<int> nested;
    for (const Clip &clip : state->clips) {
        if (!visibleVideo(*state, clip))
            continue;
        const ClipSpan span = clipSpan(*state, clip);
        if (span.to <= from || span.from >= to)
            continue;
        // Names, labels and links don't change pixels; everything else does.
        QJsonArray effects;
        for (const Effect &effect : clip.effects)
            effects.append(effectToJson(effect));
        parts.append(QJsonObject{{"kind", clip.kind}, {"path", clip.path}, {"sequence", clip.sequenceId},
                                 {"track", clip.track}, {"start", double(clip.start)}, {"duration", double(clip.duration)},
                                 {"in", double(clip.in)}, {"speed", clip.speed}, {"reverse", clip.reverse}, {"interpolation", clip.interpolation}, {"holdAt", clip.holdAt}, {"holdFilters", clip.holdFilters}, {"fit", clip.fit}, {"colorClip", QJsonObject::fromVariantMap(clip.colorClip)},
                                 {"effects", effects}, {"transIn", double(clip.transIn)}, {"transOut", double(clip.transOut)},
                                 {"transInType", clip.transInType}, {"transOutType", clip.transOutType},
                                 {"transInSettings", QJsonObject::fromVariantMap(clip.transInSettings)},
                                 {"transOutSettings", QJsonObject::fromVariantMap(clip.transOutSettings)},
                                 {"modified", QFileInfo(clip.path).lastModified().toMSecsSinceEpoch()}});
        if (clip.kind == "sequence")
            collectNested(scene, clip.sequenceId, &nested);
    }
    // A nested sequence counts whole: any change inside it shows through.
    QList<int> ids(nested.begin(), nested.end());
    std::sort(ids.begin(), ids.end());
    for (const int id : ids)
        if (const TimelineState *inner = scene.find(id))
            parts.append(inner->toJson());
    return QCryptographicHash::hash(QJsonDocument(parts).toJson(QJsonDocument::Compact), QCryptographicHash::Sha1).toHex();
}

int PreviewCache::cost(const SequenceSet &scene, qint64 frame)
{
    const TimelineState *state = scene.find(scene.root);
    if (!state)
        return 0;
    int layers = 0;
    bool heavy = false, live = false;
    for (const Clip &clip : state->clips) {
        if (!visibleVideo(*state, clip) || !clipSpan(*state, clip).active(double(frame)))
            continue;
        ++layers;
        if (clip.kind == "sequence" || clip.kind == "adjustment" || clip.item.value("adjustmentLayer").toBool())
            heavy = true;
        if (clip.speed != 1.0 || clip.reverse)
            live = true;
        if (frame < clip.start + clip.transIn || frame >= clip.end() - clip.transOut)
            live = true;
        for (const Effect &effect : clip.effects) {
            if (!effect.enabled)
                continue;
            if (effect.type == "blur" && effect.param("blurriness", 0) > 0)
                heavy = true;
            else if (effect.type == "motion" || effect.type == "opacity")
                live |= effect.param("blend", 0) != 0 || effect.param("maskShape", 0) != 0;
            else if (effect.type != "volume" && effect.type != "panner" && effect.type != "channelGain" && effect.type != "timeRemap" && !effects::isLayer(effect.type))
                live = true;
        }
    }
    // The monitors composite layers on the GPU, so a few stacked clips play
    // live (yellow); red is for what really can't: nested sequences,
    // adjustment layers, blurs, or a deep stack.
    if (heavy || layers >= 5)
        return 2;
    return live || layers >= 2 ? 1 : 0;
}

// cost() at each of `points` (sorted), in one pass: each clip's own flags are
// worked out once, and only the clips under a point are looked at there.
// cost() for every interval scanned every clip each time, which on a
// 500-clip timeline cost the render bar 20 ms on every edit.
QVector<int> PreviewCache::costs(const SequenceSet &scene, const QVector<qint64> &points)
{
    QVector<int> out(points.size(), 0);
    const TimelineState *state = scene.find(scene.root);
    if (!state)
        return out;
    struct Item {
        ClipSpan span;
        qint64 transInEnd, transOutStart;
        bool heavy, live;
    };
    std::vector<Item> items;
    items.reserve(state->clips.size());
    for (const Clip &clip : state->clips) {
        if (!visibleVideo(*state, clip))
            continue;
        Item item{clipSpan(*state, clip), clip.start + clip.transIn, clip.end() - clip.transOut, false, false};
        if (item.span.to <= item.span.from)
            continue;
        if (clip.kind == "sequence" || clip.kind == "adjustment" || clip.item.value("adjustmentLayer").toBool())
            item.heavy = true;
        if (clip.speed != 1.0 || clip.reverse)
            item.live = true;
        for (const Effect &effect : clip.effects) {
            if (!effect.enabled)
                continue;
            if (effect.type == "blur" && effect.param("blurriness", 0) > 0)
                item.heavy = true;
            else if (effect.type == "motion" || effect.type == "opacity")
                item.live |= effect.param("blend", 0) != 0 || effect.param("maskShape", 0) != 0;
            else if (effect.type != "volume" && effect.type != "panner" && effect.type != "channelGain" && effect.type != "timeRemap" && !effects::isLayer(effect.type))
                item.live = true;
        }
        items.push_back(item);
    }
    std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) { return a.span.from < b.span.from; });
    std::vector<const Item *> active;
    size_t next = 0;
    for (int i = 0; i < points.size(); ++i) {
        const qint64 frame = points[i];
        while (next < items.size() && items[next].span.from <= frame)
            active.push_back(&items[next++]);
        std::erase_if(active, [frame](const Item *item) { return !item->span.active(double(frame)); });
        int layers = 0;
        bool heavy = false, live = false;
        for (const Item *item : active) {
            ++layers;
            heavy |= item->heavy;
            live |= item->live || frame < item->transInEnd || frame >= item->transOutStart;
        }
        out[i] = heavy || layers >= 5 ? 2 : live || layers >= 2 ? 1 : 0;
    }
    return out;
}

// ---- Scene and validity --------------------------------------------------------------

void PreviewCache::setScene(const SequenceSet &scene)
{
    if (!m_indexLoaded)
        loadIndex();
    m_scene = scene;
    revalidate();
    AudioPreviews::instance()->setScene(scene);
}

// The previews on disk are listed in an index beside them, so they're used
// again in the next session while their stretch is unchanged.
void PreviewCache::loadIndex()
{
    m_indexLoaded = true;
    QFile file(directory() + "/index.json");
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const QJsonValue value : QJsonDocument::fromJson(file.readAll()).array()) {
        const QJsonObject o = value.toObject();
        const QString path = directory() + "/" + QFileInfo(o.value("file").toString()).fileName();
        if (QFileInfo::exists(path))
            m_all.append({qint64(o.value("from").toDouble()), qint64(o.value("to").toDouble()),
                          o.value("signature").toString().toLatin1(), path});
    }
}

void PreviewCache::saveIndex() const
{
    QJsonArray list;
    for (const Segment &segment : m_all)
        list.append(QJsonObject{{"from", double(segment.from)}, {"to", double(segment.to)},
                                {"signature", QString::fromLatin1(segment.signature)},
                                {"file", QFileInfo(segment.path).fileName()}});
    QDir().mkpath(directory());
    QFile file(directory() + "/index.json");
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        file.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
}

void PreviewCache::revalidate()
{
    QVector<Segment> valid;
    for (const Segment &segment : std::as_const(m_all))
        if (QFileInfo::exists(segment.path) && signature(m_scene, segment.from, segment.to) == segment.signature)
            valid.append(segment);
    {
        QMutexLocker lock(&m_mutex);
        m_valid = valid;
        m_validRoot = m_scene.root;
    }

    // The render bar: cost per interval, then green over valid previews.
    QVariantList bar;
    if (const TimelineState *state = m_scene.find(m_scene.root)) {
        const QVector<qint64> points = boundaries(*state, 0, state->duration());
        const QVector<int> levels = costs(m_scene, points);
        auto push = [&](qint64 from, qint64 to, const QString &kind) {
            if (to <= from)
                return;
            if (!bar.isEmpty()) {
                QVariantMap last = bar.last().toMap();
                if (last["state"].toString() == kind && last["to"].toLongLong() == from) {
                    last["to"] = to;
                    bar.last() = last;
                    return;
                }
            }
            bar.append(QVariantMap{{"from", from}, {"to", to}, {"state", kind}});
        };
        for (int i = 0; i + 1 < points.size(); ++i) {
            qint64 from = points[i];
            const qint64 to = points[i + 1];
            const int level = levels[i];
            // Previews cut through intervals, so walk them in pieces.
            while (from < to) {
                const Segment *covering = nullptr;
                qint64 next = to;
                for (const Segment &segment : std::as_const(valid)) {
                    if (segment.from <= from && segment.to > from)
                        covering = &segment;
                    else if (segment.from > from && segment.from < next)
                        next = segment.from;
                }
                if (covering) {
                    const qint64 end = std::min(to, covering->to);
                    push(from, end, "rendered");
                    from = end;
                } else {
                    if (level > 0)
                        push(from, next, level == 2 ? "heavy" : "live");
                    from = next;
                }
            }
        }
    }
    m_bar = bar;
    emit changed();
}

QVariantList PreviewCache::renderBar() const
{
    return m_bar;
}

bool PreviewCache::lookup(int root, qint64 frame, QString *path, qint64 *us) const
{
    QMutexLocker lock(&m_mutex);
    if (root != m_validRoot)
        return false;
    for (const Segment &segment : m_valid)
        if (frame >= segment.from && frame < segment.to) {
            const TimelineState *state = m_scene.find(m_scene.root);
            if (!state)
                return false;
            *path = segment.path;
            *us = state->framesToUs(frame - segment.from);
            return true;
        }
    return false;
}

// ---- Rendering -------------------------------------------------------------------------

void PreviewCache::render(qint64 from, qint64 to, int minCost)
{
    if (m_busy)
        return;
    const TimelineState *state = m_scene.find(m_scene.root);
    if (!state)
        return;
    from = std::max<qint64>(0, from);
    to = std::min(to < 0 ? state->duration() : to, state->duration());
    // Runs of frames that need effects and have no preview yet.
    struct Run { qint64 from, to; };
    QVector<Run> runs;
    {
        QMutexLocker lock(&m_mutex);
        const QVector<qint64> points = boundaries(*state, from, to);
        const QVector<int> levels = costs(m_scene, points);
        for (int i = 0; i + 1 < points.size(); ++i) {
            const qint64 a = points[i], b = points[i + 1];
            if (levels[i] < std::max(1, minCost))
                continue;
            bool covered = false;
            for (const Segment &segment : std::as_const(m_valid))
                covered |= segment.from <= a && segment.to >= b;
            if (covered)
                continue;
            if (!runs.isEmpty() && runs.last().to == a)
                runs.last().to = b;
            else
                runs.append({a, b});
        }
    }
    if (runs.isEmpty()) {
        emit message(tr("Nothing here needs rendering."));
        return;
    }
    QDir().mkpath(directory());
    const SequenceSet scene = m_scene;
    const QString folder = directory();
    const QString audioFolder = audioDirectory();
    QDir().mkpath(audioFolder);
    // The GPU encoder first; x264 when it isn't there or refuses (NVENC has
    // a minimum frame size, for one).
    // Sequence Settings > Video Previews picks ProRes or DNxHR instead.
    const SequenceSettings look = state->settings;
    QStringList presets;
    const QString wanted = look.previewFormat == "prores" ? "prores" : look.previewFormat == "dnxhr" ? "dnxhr" : QString();
    for (const Exporter::Preset &p : Exporter::availablePresets())
        if (wanted.isEmpty() ? (p.id == "h264_nvenc" || p.id == "h264") : p.id == wanted)
            presets.append(p.id);
    if (presets.isEmpty() && !wanted.isEmpty())
        for (const Exporter::Preset &p : Exporter::availablePresets())
            if (p.id == "h264")
                presets.append(p.id);
    std::sort(presets.begin(), presets.end(), [](const QString &a, const QString &) { return a == "h264_nvenc"; });
    if (presets.isEmpty()) {
        emit message(tr("Rendering previews needs an H.264 encoder in ffmpeg."));
        return;
    }
    qint64 total = 0;
    for (const Run &run : runs)
        total += run.to - run.from;

    m_cancel = false;
    m_busy = true;
    m_progress = 0;
    emit busyChanged();
    emit progressChanged();
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
    }
    QPointer<PreviewCache> self(this);
    m_thread = QThread::create([self, this, scene, runs, folder, audioFolder, presets, total, look] {
        Exporter::Settings settings;
        settings.quality = "best";
        settings.width = look.previewWidth;
        settings.height = look.previewHeight;
        settings.maxDepth = look.maxBitDepth;
        settings.maxQuality = look.maxRenderQuality;
        settings.captions = "keep";
        settings.metadata = "none";
        qint64 done = 0;
        int rendered = 0;
        QString error;
        for (const Run &run : runs) {
            const QByteArray key = signature(scene, run.from, run.to);
            const QString path = folder + "/" + QString::fromLatin1(key.left(24)) + "." + Exporter::presetById(presets.first()).extension;
            auto report = [&](double value) {
                const double overall = (done + value * (run.to - run.from)) / double(std::max<qint64>(1, total));
                QMetaObject::invokeMethod(self, [self, overall] {
                    if (self && std::abs(overall - self->m_progress) > 0.005) {
                        self->m_progress = overall;
                        emit self->progressChanged();
                    }
                }, Qt::QueuedConnection);
                return !m_cancel.load();
            };
            bool ok = QFileInfo::exists(path);
            for (const QString &preset : presets) {
                if (ok || m_cancel)
                    break;
                error.clear();
                ok = Exporter::run(scene, run.from, run.to, path, preset, report, &error, true, {}, nullptr, settings);
            }
            if (!ok)
                break;
            // Render audio when rendering video: the stretch's mix as well.
            if (AudioPreviews::instance()->enabled()
                && !AudioPreviews::instance()->render(scene, run.from, run.to, audioFolder, [this](double) { return !m_cancel.load(); }))
                break;
            done += run.to - run.from;
            ++rendered;
            QMetaObject::invokeMethod(self, [self, run, key, path] {
                if (!self)
                    return;
                self->m_all.append({run.from, run.to, key, path});
                self->saveIndex();
                self->revalidate();
            }, Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(self, [self, rendered, error] {
            if (!self)
                return;
            self->m_busy = false;
            emit self->busyChanged();
            if (!error.isEmpty() && !self->m_cancel)
                emit self->message(tr("Rendering stopped: %1").arg(error));
            else if (rendered > 0)
                emit self->message(tr("Rendered %n preview(s).", "", rendered));
        }, Qt::QueuedConnection);
    });
    m_thread->start();
}

int PreviewCache::audioPreviewCount() const
{
    return AudioPreviews::instance()->validCount();
}

void PreviewCache::renderAudio(qint64 from, qint64 to)
{
    if (m_busy)
        return;
    const TimelineState *state = m_scene.find(m_scene.root);
    if (!state)
        return;
    from = std::max<qint64>(0, from);
    to = std::min(to < 0 ? state->duration() : to, state->duration());
    if (to <= from) {
        emit message(tr("Nothing here needs rendering."));
        return;
    }
    const SequenceSet scene = m_scene;
    const QString audioFolder = audioDirectory();
    QDir().mkpath(audioFolder);
    m_cancel = false;
    m_busy = true;
    m_progress = 0;
    emit busyChanged();
    emit progressChanged();
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
    }
    QPointer<PreviewCache> self(this);
    m_thread = QThread::create([self, this, scene, from, to, audioFolder] {
        const bool ok = AudioPreviews::instance()->render(scene, from, to, audioFolder, [self, this](double value) {
            QMetaObject::invokeMethod(self, [self, value] {
                if (self && std::abs(value - self->m_progress) > 0.005) {
                    self->m_progress = value;
                    emit self->progressChanged();
                }
            }, Qt::QueuedConnection);
            return !m_cancel.load();
        });
        QMetaObject::invokeMethod(self, [self, ok] {
            if (!self)
                return;
            self->m_busy = false;
            emit self->busyChanged();
            emit self->changed();
            if (ok)
                emit self->message(tr("Rendered the audio."));
            else if (!self->m_cancel)
                emit self->message(tr("Couldn't render the audio."));
        }, Qt::QueuedConnection);
    });
    m_thread->start();
}

void PreviewCache::deleteRange(qint64 from, qint64 to)
{
    AudioPreviews::instance()->remove(from, to);
    const qsizetype before = m_all.size();
    m_all.removeIf([&](const Segment &segment) {
        const bool overlaps = segment.from < to && segment.to > from;
        if (overlaps) {
            // Other sequences may share the file only if they match exactly,
            // so it can go.
            QFile::remove(segment.path);
        }
        return overlaps;
    });
    if (m_all.size() != before) {
        saveIndex();
        revalidate();
    }
}

void PreviewCache::deleteAll()
{
    m_cancel = true;
    AudioPreviews::instance()->removeAll();
    for (const Segment &segment : std::as_const(m_all))
        QFile::remove(segment.path);
    m_all.clear();
    QDir(directory()).removeRecursively();
    saveIndex();
    revalidate();
    emit message(tr("Deleted the render files."));
}
