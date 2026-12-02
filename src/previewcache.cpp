#include "previewcache.h"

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
    m_cancel = true;
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
    }
}

QString PreviewCache::directory() const
{
    return Compositor::cacheDirectoryPath() + "/previews";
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
                                 {"in", double(clip.in)}, {"speed", clip.speed}, {"reverse", clip.reverse},
                                 {"effects", effects}, {"transIn", double(clip.transIn)}, {"transOut", double(clip.transOut)},
                                 {"transInType", clip.transInType}, {"transOutType", clip.transOutType},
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
        if (clip.kind == "sequence" || clip.kind == "adjustment")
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
            else if (effect.type != "volume" && effect.type != "panner" && !effects::isLayer(effect.type))
                live = true;
        }
    }
    if (heavy || layers >= 3)
        return 2;
    return live || layers >= 2 ? 1 : 0;
}

// ---- Scene and validity --------------------------------------------------------------

void PreviewCache::setScene(const SequenceSet &scene)
{
    if (!m_indexLoaded)
        loadIndex();
    m_scene = scene;
    revalidate();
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
