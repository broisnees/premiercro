#include "session.h"

#include "mediapool.h"
#include "player.h"
#include "timeline.h"

#include <QFileInfo>

Session::Session(MediaPool *pool, Timeline *timeline, Player *program, Player *source, QObject *parent)
    : QObject(parent), m_pool(pool), m_timeline(timeline), m_program(program), m_source(source)
{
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
    return m_sourcePath.isEmpty() ? QString() : QFileInfo(m_sourcePath).fileName();
}

qint64 Session::sourceIn() const
{
    const qint64 us = m_pool->get(m_sourcePath).value("inUs", -1).toLongLong();
    return us < 0 ? -1 : m_source->state().usToFrames(us);
}

qint64 Session::sourceOut() const
{
    const qint64 us = m_pool->get(m_sourcePath).value("outUs", -1).toLongLong();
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

void Session::loadSource(const QString &path)
{
    const MediaInfo *info = path.isEmpty() ? nullptr : m_pool->info(path);
    TimelineState state = TimelineState::makeDefault(1, 1);
    if (info && info->valid) {
        state.adoptFormat(*info);
        state.place(*info, -1, -1, 0, 0, 1, false);
    }
    m_source->pause();
    m_sourcePath = info && info->valid ? path : QString();
    m_source->setState(state);
    const qint64 in = sourceIn();
    m_source->seek(in >= 0 ? in : 0);
    emit sourceChanged();
    emit sourceMarksChanged();
}

void Session::markSourceIn()
{
    if (m_sourcePath.isEmpty())
        return;
    const QVariantMap item = m_pool->get(m_sourcePath);
    m_pool->setMarks(m_sourcePath, m_source->state().framesToUs(m_source->position()), item.value("outUs").toLongLong());
}

void Session::markSourceOut()
{
    if (m_sourcePath.isEmpty())
        return;
    const QVariantMap item = m_pool->get(m_sourcePath);
    // Out marks include the frame under the playhead, as in Premiere.
    m_pool->setMarks(m_sourcePath, item.value("inUs").toLongLong(),
                     m_source->state().framesToUs(m_source->position() + 1));
}

void Session::clearSourceMarks()
{
    if (!m_sourcePath.isEmpty())
        m_pool->setMarks(m_sourcePath, -1, -1);
}

bool Session::editSource(bool overwrite)
{
    if (m_sourcePath.isEmpty()) {
        emit message(tr("Open a clip in the Source monitor first: double-click it in the Project panel."));
        return false;
    }
    const QVariantMap item = m_pool->get(m_sourcePath);
    const qint64 at = m_program->position();
    const QVariantList ids = m_timeline->placeMedia(m_sourcePath, at, -1, !overwrite, item.value("inUs").toLongLong(),
                                                    item.value("outUs").toLongLong());
    if (ids.isEmpty())
        return false;
    const QVariantMap placed = m_timeline->clip(ids.first().toInt());
    m_program->seek(placed.value("start").toLongLong() + placed.value("length").toLongLong());
    emit sourceEdited();
    return true;
}
