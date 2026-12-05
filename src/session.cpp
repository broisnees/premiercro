#include "session.h"

#include "mediapool.h"
#include "player.h"
#include "timeline.h"

#include <QFileInfo>
#include <QPointer>
#include <QRegularExpression>

Session::Session(MediaPool *pool, Timeline *timeline, Player *program, Player *source, QObject *parent)
    : QObject(parent), m_pool(pool), m_timeline(timeline), m_program(program), m_source(source)
{
    // A clip edited in takes its media's markers (TimelineState::place).
    TimelineState::mediaMarkers = [guard = QPointer<MediaPool>(pool)](const QString &path) {
        return guard ? guard->markers(path) : QVariantList();
    };
    connect(m_pool, &MediaPool::markersChanged, this, &Session::sourceMarkersChanged);
    connect(this, &Session::sourceChanged, this, &Session::sourceMarkersChanged);
    connect(m_pool, &MediaPool::dataChanged, this, &Session::sourceMarksChanged);
    connect(m_pool, &MediaPool::modelReset, this, [this] {
        if (!m_pool->info(m_sourcePath))
            loadSource({});
    });
    connect(m_pool, &MediaPool::rowsRemoved, this, [this] {
        if (!m_pool->info(m_sourcePath))
            loadSource({});
    });
}

QString Session::sourceName() const
{
    if (m_sourcePath.startsWith("sequence://"))
        return m_timeline->sequenceInfo(m_sourcePath.mid(11).toInt()).value("name").toString();
    return m_sourcePath.isEmpty() ? QString() : QFileInfo(m_sourcePath).fileName();
}

qint64 Session::sourceIn() const
{
    const qint64 us = sourceItem().value("inUs", -1).toLongLong();
    return us < 0 ? -1 : m_source->state().usToFrames(us);
}

qint64 Session::sourceOut() const
{
    const qint64 us = sourceItem().value("outUs", -1).toLongLong();
    return us < 0 ? -1 : m_source->state().usToFrames(us);
}

bool Session::previewFile(const QString &path)
{
    if (m_pool->info(path)) {
        loadSource(path);
        return true;
    }
    const MediaInfo info = MediaInfo::probe(path);
    if (!info.valid)
        return false;
    TimelineState state = TimelineState::makeDefault(1, 1);
    state.adoptFormat(info);
    state.place(info, -1, -1, 0, 0, 1, false);
    m_source->pause();
    m_sourcePath = path;
    m_source->setState(state);
    m_source->seek(0);
    emit sourceChanged();
    emit sourceMarksChanged();
    return true;
}

QVariantMap Session::sourceItem() const
{
    if (!m_sourcePath.startsWith("sequence://"))
        return m_pool->get(m_sourcePath);
    const auto marks = m_sequenceMarks.value(m_sourcePath, {-1, -1});
    const TimelineState &state = m_source->state();
    return {{"inUs", marks.first}, {"outUs", marks.second}, {"durationUs", double(state.framesToUs(state.duration()))},
            {"isStill", false}};
}

void Session::setSourceMarks(qint64 inUs, qint64 outUs)
{
    if (!m_sourcePath.startsWith("sequence://")) {
        m_pool->setMarks(m_sourcePath, inUs, outUs);
        return;
    }
    m_sequenceMarks.insert(m_sourcePath, {inUs, outUs});
    emit sourceMarksChanged();
}

void Session::loadSource(const QString &path)
{
    // A nested sequence (Ctrl-double-click in the timeline): the Source
    // monitor plays that sequence, nests inside it included.
    if (path.startsWith("sequence://")) {
        SequenceSet scene = m_timeline->scene();
        const int id = path.mid(11).toInt();
        if (scene.find(id)) {
            m_source->pause();
            scene.root = id;
            m_sourcePath = path;
            m_source->setTimecodeStart(0);
            m_source->setScene(scene);
            const qint64 in = sourceIn();
            m_source->seek(in >= 0 ? in : 0);
            emit sourceChanged();
            emit sourceMarksChanged();
            return;
        }
    }
    const MediaInfo *info = path.isEmpty() ? nullptr : m_pool->info(path);
    TimelineState state = TimelineState::makeDefault(1, 1);
    if (info && info->valid) {
        state.adoptFormat(*info);
        state.place(*info, -1, -1, 0, 0, 1, false);
    }
    m_source->pause();
    m_sourcePath = info && info->valid ? path : QString();
    qint64 timecodeStart = 0;
    if (info && info->valid && m_useMediaTimecode && !info->startTimecode.isEmpty()) {
        const QStringList parts = info->startTimecode.split(QRegularExpression("[:;.]"));
        if (parts.size() == 4)
            timecodeStart = state.framesFromTimecode(parts[0].toLongLong(), parts[1].toLongLong(), parts[2].toLongLong(),
                                                     parts[3].toLongLong());
    }
    m_source->setTimecodeStart(timecodeStart);
    m_source->setState(state);
    const qint64 in = sourceIn();
    m_source->seek(in >= 0 ? in : 0);
    emit sourceChanged();
    emit sourceMarksChanged();
}

void Session::sourceGrew(const QString &path, bool resume)
{
    if (path != m_sourcePath)
        return;
    const qint64 at = m_source->position();
    const bool wasPlaying = m_source->playing();
    const bool atEnd = at >= m_source->duration() - 1;
    loadSource(path);
    m_source->seek(at);
    if (wasPlaying || (resume && atEnd))
        m_source->play();
}

bool Session::addSourceMarker()
{
    if (m_sourcePath.isEmpty() || m_sourcePath.startsWith("sequence://"))
        return false;
    return m_pool->addMarker(m_sourcePath, m_source->state().framesToUs(m_source->position()));
}

bool Session::removeSourceMarker(qint64 frame)
{
    for (const QVariant &v : m_pool->markers(m_sourcePath)) {
        const qint64 us = v.toMap().value("us").toLongLong();
        if (std::llround(m_source->state().usToFramesF(double(us))) == frame)
            return m_pool->removeMarker(m_sourcePath, us);
    }
    return false;
}

QVariantList Session::sourceMarkers() const
{
    QVariantList list;
    if (m_sourcePath.isEmpty() || m_sourcePath.startsWith("sequence://"))
        return list;
    for (const QVariant &v : m_pool->markers(m_sourcePath)) {
        QVariantMap m = v.toMap();
        m.insert("frame", std::llround(m_source->state().usToFramesF(m.value("us").toDouble())));
        m.insert("id", m.value("us")); // the scrubber keys its flags on it
        m.insert("duration", 0);
        list.append(m);
    }
    return list;
}

void Session::markSourceIn()
{
    if (m_sourcePath.isEmpty())
        return;
    const QVariantMap item = sourceItem();
    setSourceMarks(m_source->state().framesToUs(m_source->position()), item.value("outUs").toLongLong());
}

void Session::markSourceOut()
{
    if (m_sourcePath.isEmpty())
        return;
    const QVariantMap item = sourceItem();
    // Out marks include the frame under the playhead, as in Premiere.
    setSourceMarks(item.value("inUs").toLongLong(),
                     m_source->state().framesToUs(m_source->position() + 1));
}

void Session::setSourceRangeFrames(qint64 in, qint64 out)
{
    if (m_sourcePath.isEmpty())
        return;
    setSourceMarks(in >= 0 ? m_source->state().framesToUs(in) : -1, out >= 0 ? m_source->state().framesToUs(out) : -1);
}

void Session::clearSourceMarks()
{
    if (!m_sourcePath.isEmpty())
        setSourceMarks(-1, -1);
}

bool Session::editSource(bool overwrite)
{
    return editSourceFit(overwrite, {});
}

bool Session::editSourceFit(bool overwrite, const QString &fit)
{
    if (m_sourcePath.isEmpty()) {
        emit message(tr("Open a clip in the Source monitor first: double-click it in the Project panel."));
        return false;
    }
    const QVariantMap item = sourceItem();
    qint64 inUs = item.value("inUs").toLongLong(), outUs = item.value("outUs").toLongLong();
    qint64 at = m_program->position(), fitLength = 0;
    const qint64 seqIn = m_timeline->inPoint(), seqOut = m_timeline->outPoint();
    const qint64 totalUs = item.value("durationUs").toLongLong();
    const TimelineState &seq = m_timeline->state();
    if (seqIn >= 0 || seqOut >= 0) {
        // The source's marked length in sequence frames, counted the way
        // placing it will.
        const qint64 total = qMax<qint64>(1, seq.usToFrames(totalUs));
        const qint64 from = qBound<qint64>(0, seq.usToFrames(qMax<qint64>(0, inUs)), total - 1);
        const qint64 to = outUs > 0 ? qBound<qint64>(from + 1, seq.usToFrames(outUs), total) : total;
        const qint64 length = to - from;
        const bool still = item.value("isStill").toBool() || totalUs <= 0;
        if (seqIn >= 0 && seqOut > seqIn && !still) {
            const qint64 want = seqOut - seqIn;
            at = seqIn;
            if (inUs >= 0 && outUs > inUs && length != want) {
                // Four marks that disagree: the Fit Clip dialog decides.
                if (fit.isEmpty()) {
                    emit fitClipNeeded(overwrite, length, want);
                    return false;
                }
                if (fit == "speed")
                    fitLength = want;
                else if (fit == "ignoreSourceIn")
                    inUs = seq.framesToUs(qMax<qint64>(0, to - want));
                else if (fit == "ignoreSourceOut")
                    outUs = seq.framesToUs(qMin(total, from + want));
                else if (fit == "ignoreSequenceIn")
                    at = qMax<qint64>(0, seqOut - length);
            } else if (outUs > 0 && inUs < 0) {
                // Only a source Out: backtime from it.
                inUs = seq.framesToUs(qMax<qint64>(0, to - want));
            } else if (!(inUs >= 0 && outUs > inUs)) {
                // The sequence marks set the length; the source In (or its
                // start) where it begins.
                inUs = seq.framesToUs(from);
                outUs = seq.framesToUs(qMin(total, from + want));
            }
        } else if (seqIn >= 0) {
            at = seqIn;
        } else {
            // Only a sequence Out: the clip ends there.
            at = qMax<qint64>(0, seqOut - (still ? 0 : length));
        }
    }
    const QVariantList ids = m_timeline->placeMedia(m_sourcePath, at, -1, !overwrite, inUs, outUs, fitLength);
    if (ids.isEmpty())
        return false;
    const QVariantMap placed = m_timeline->clip(ids.first().toInt());
    m_program->seek(placed.value("start").toLongLong() + placed.value("length").toLongLong());
    emit sourceEdited();
    return true;
}
