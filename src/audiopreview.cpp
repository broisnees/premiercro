#include "audiopreview.h"

#include "compositor.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <limits>
#include <vector>

AudioPreviews *AudioPreviews::instance()
{
    static AudioPreviews previews;
    return &previews;
}

namespace {

void collectNested(const SequenceSet &scene, int id, QSet<int> *into)
{
    if (into->contains(id))
        return;
    into->insert(id);
    if (const TimelineState *state = scene.find(id))
        for (const Clip &clip : state->clips)
            if (clip.kind == "sequence")
                collectNested(scene, clip.sequenceId, into);
}

}

QByteArray AudioPreviews::signature(const SequenceSet &scene, qint64 from, qint64 to)
{
    const TimelineState *state = scene.find(scene.root);
    if (!state)
        return {};
    const QJsonObject whole = state->toJson();
    QJsonArray parts;
    parts.append(QJsonArray{state->fpsNum, state->fpsDen, state->sampleRate(), double(from), double(to), state->masterVolume,
                            whole.value("masterAuto"), state->masterAutomation});
    // Tracks as they sound: their heights, names and locks don't matter.
    QJsonArray tracks;
    for (const QJsonValue value : whole.value("tracks").toArray()) {
        QJsonObject track = value.toObject();
        if (track.value("video").toBool())
            continue;
        track.remove("height");
        track.remove("name");
        track.remove("locked");
        tracks.append(track);
    }
    parts.append(tracks);
    parts.append(whole.value("submixes"));
    // The audio clips heard in the stretch, transitions included.
    QSet<int> nested;
    for (const Clip &clip : state->clips) {
        if (clip.video)
            continue;
        const ClipSpan span = clipSpan(*state, clip);
        if (span.to <= from || span.from >= to)
            continue;
        QJsonArray effects;
        for (const Effect &effect : clip.effects) {
            QJsonObject params;
            for (auto it = effect.params.begin(); it != effect.params.end(); ++it) {
                QJsonArray keys;
                for (const Keyframe &key : it.value().keys)
                    keys.append(QJsonArray{key.time, key.value, key.interpolation});
                params.insert(it.key(), QJsonArray{it.value().value, keys});
            }
            effects.append(QJsonObject{{"type", effect.type}, {"enabled", effect.enabled}, {"params", params}});
        }
        parts.append(QJsonObject{{"kind", clip.kind}, {"path", clip.path}, {"sequence", clip.sequenceId},
                                 {"track", clip.track}, {"start", double(clip.start)}, {"duration", double(clip.duration)},
                                 {"in", double(clip.in)}, {"speed", clip.speed}, {"reverse", clip.reverse},
                                 {"maintainPitch", clip.maintainPitch}, {"stretchQuality", clip.stretchQuality}, {"stretchMode", clip.stretchMode}, {"channels", clip.channels}, {"enabled", clip.enabled},
                                 {"effects", effects}, {"transIn", double(clip.transIn)}, {"transOut", double(clip.transOut)},
                                 {"transInType", clip.transInType}, {"transOutType", clip.transOutType},
                                 {"modified", QFileInfo(clip.path).lastModified().toMSecsSinceEpoch()}});
        if (clip.kind == "sequence")
            collectNested(scene, clip.sequenceId, &nested);
    }
    QList<int> ids(nested.begin(), nested.end());
    std::sort(ids.begin(), ids.end());
    for (const int id : ids)
        if (const TimelineState *inner = scene.find(id))
            parts.append(inner->toJson());
    return QCryptographicHash::hash(QJsonDocument(parts).toJson(QJsonDocument::Compact), QCryptographicHash::Sha1).toHex();
}

void AudioPreviews::loadIndex(const QString &folder)
{
    if (folder == m_folder)
        return;
    m_folder = folder;
    m_all.clear();
    QFile file(folder + "/audio.json");
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const QJsonValue value : QJsonDocument::fromJson(file.readAll()).array()) {
        const QJsonObject o = value.toObject();
        Segment s;
        s.from = qint64(o.value("from").toDouble());
        s.to = qint64(o.value("to").toDouble());
        s.first = qint64(o.value("first").toDouble());
        s.count = qint64(o.value("count").toDouble());
        s.tracks = o.value("tracks").toInt();
        s.signature = o.value("signature").toString().toLatin1();
        s.path = folder + "/" + QFileInfo(o.value("file").toString()).fileName();
        if (QFileInfo::exists(s.path))
            m_all.append(s);
    }
}

void AudioPreviews::saveIndex() const
{
    if (m_folder.isEmpty())
        return;
    QJsonArray list;
    for (const Segment &s : m_all)
        list.append(QJsonObject{{"from", double(s.from)}, {"to", double(s.to)}, {"first", double(s.first)},
                                {"count", double(s.count)}, {"tracks", s.tracks},
                                {"signature", QString::fromLatin1(s.signature)}, {"file", QFileInfo(s.path).fileName()}});
    QDir().mkpath(m_folder);
    QSaveFile file(m_folder + "/audio.json");
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void AudioPreviews::setFolder(const QString &folder)
{
    QMutexLocker lock(&m_mutex);
    m_base = folder;
}

void AudioPreviews::setScene(const SequenceSet &scene)
{
    QMutexLocker lock(&m_mutex);
    loadIndex(m_base.isEmpty() ? Compositor::cacheDirectoryPath() + "/previews" : m_base);
    m_scene = scene;
    revalidate();
}

// Under m_mutex.
void AudioPreviews::revalidate()
{
    QVector<Segment> valid;
    for (const Segment &segment : std::as_const(m_all))
        if (signature(m_scene, segment.from, segment.to) == segment.signature)
            valid.append(segment);
    m_valid = valid;
    m_validRoot = m_scene.root;
}

int AudioPreviews::validCount() const
{
    QMutexLocker lock(&m_mutex);
    return int(m_valid.size());
}

bool AudioPreviews::render(const SequenceSet &scene, qint64 from, qint64 to, const QString &folder,
                           const std::function<bool(double)> &progress)
{
    const TimelineState *state = scene.find(scene.root);
    if (!state || to <= from)
        return false;
    const QByteArray key = signature(scene, from, to);
    const QString path = folder + "/" + QString::fromLatin1(key.left(24)) + ".f32";
    const qint64 first = state->framesToSamples(from), count = state->framesToSamples(to) - first;
    {
        QMutexLocker lock(&m_mutex);
        loadIndex(folder);
        for (const Segment &s : std::as_const(m_all))
            if (s.path == path && s.signature == key && QFileInfo::exists(path))
                return true; // already rendered
    }
    // The file: the sound, then one block of meter readings per kPeakBlock.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    Compositor compositor;
    std::vector<float> chunk(size_t(kPeakBlock) * 2);
    std::vector<QVector<float>> rows;
    int tracks = 0;
    for (qint64 done = 0; done < count; done += kPeakBlock) {
        const int frames = int(std::min<qint64>(kPeakBlock, count - done));
        QVector<float> peaks;
        compositor.mixAudio(scene, first + done, frames, chunk.data(), &peaks);
        file.write(reinterpret_cast<const char *>(chunk.data()), qint64(frames) * 2 * qint64(sizeof(float)));
        tracks = std::max(tracks, int(peaks.size()));
        rows.push_back(peaks);
        if (rows.size() % 32 == 1 && !progress(double(done) / count)) {
            file.cancelWriting();
            return false;
        }
    }
    std::vector<float> table(rows.size() * size_t(tracks), 0.0f);
    for (size_t i = 0; i < rows.size(); ++i)
        for (int t = 0; t < rows[i].size(); ++t)
            table[i * size_t(tracks) + size_t(t)] = rows[i][t];
    file.write(reinterpret_cast<const char *>(table.data()), qint64(table.size() * sizeof(float)));
    if (!file.commit())
        return false;
    QMutexLocker lock(&m_mutex);
    loadIndex(folder);
    m_all.removeIf([&](const Segment &s) { return s.path == path; });
    m_all.append({from, to, first, count, tracks, key, path});
    saveIndex();
    revalidate();
    return true;
}

bool AudioPreviews::read(int root, qint64 sample, int frames, float *out, QVector<float> *trackPeaks) const
{
    QMutexLocker lock(&m_mutex);
    if (root != m_validRoot)
        return false;
    for (const Segment &s : m_valid) {
        if (sample < s.first || sample + frames > s.first + s.count)
            continue;
        QFile file(s.path);
        if (!file.open(QIODevice::ReadOnly))
            return false;
        const qint64 offset = sample - s.first;
        if (!file.seek(offset * 2 * qint64(sizeof(float)))
            || file.read(reinterpret_cast<char *>(out), qint64(frames) * 2 * sizeof(float)) != qint64(frames) * 2 * qint64(sizeof(float)))
            return false;
        if (trackPeaks) {
            // The loudest reading of the blocks this read spans.
            trackPeaks->fill(0.0f, s.tracks);
            const qint64 table = s.count * 2 * qint64(sizeof(float));
            for (qint64 block = offset / kPeakBlock; block <= (offset + frames - 1) / kPeakBlock; ++block) {
                std::vector<float> row(size_t(s.tracks));
                if (s.tracks == 0 || !file.seek(table + block * s.tracks * qint64(sizeof(float)))
                    || file.read(reinterpret_cast<char *>(row.data()), s.tracks * qint64(sizeof(float))) <= 0)
                    break;
                for (int t = 0; t < s.tracks; ++t)
                    (*trackPeaks)[t] = std::max((*trackPeaks)[t], row[size_t(t)]);
            }
        }
        return true;
    }
    return false;
}

void AudioPreviews::remove(qint64 from, qint64 to)
{
    QMutexLocker lock(&m_mutex);
    loadIndex(m_base.isEmpty() ? Compositor::cacheDirectoryPath() + "/previews" : m_base);
    m_all.removeIf([&](const Segment &s) {
        const bool overlaps = s.from < to && s.to > from;
        if (overlaps)
            QFile::remove(s.path);
        return overlaps;
    });
    saveIndex();
    revalidate();
}

void AudioPreviews::removeAll()
{
    remove(std::numeric_limits<qint64>::min(), std::numeric_limits<qint64>::max());
}
