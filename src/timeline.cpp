#include "timeline.h"
#include <QFileInfo>
#include <QFile>
#include <QSaveFile>

#include "mediainfo.h"
#include "audiodecoder.h"
#include "compositor.h"
#include "mediapool.h"

#include <QRegularExpression>
#include <cmath>

namespace {

// One undoable edit inside one sequence: its whole state before and after.
// Drags on the same value merge into one step.
class StateCommand : public QUndoCommand {
public:
    StateCommand(Timeline *timeline, int sequence, TimelineState before, TimelineState after, const QString &text,
                 const QString &mergeKey)
        : m_timeline(timeline), m_sequence(sequence), m_before(std::move(before)), m_after(std::move(after)),
          m_mergeKey(mergeKey)
    {
        setText(text);
        m_clock.start();
    }

    void undo() override { m_timeline->applyState(m_sequence, m_before); }
    void redo() override { m_timeline->applyState(m_sequence, m_after); }
    int id() const override { return m_mergeKey.isEmpty() ? -1 : 1; }

    bool mergeWith(const QUndoCommand *other) override
    {
        const auto *command = dynamic_cast<const StateCommand *>(other);
        if (!command || command->m_mergeKey != m_mergeKey || command->m_sequence != m_sequence || m_clock.elapsed() > 1500)
            return false;
        m_after = command->m_after;
        m_clock.restart();
        return true;
    }

private:
    Timeline *m_timeline;
    int m_sequence;
    TimelineState m_before;
    TimelineState m_after;
    QString m_mergeKey;
    QElapsedTimer m_clock;
};

// Adding, removing or nesting sequences: the whole set before and after.
class LibraryCommand : public QUndoCommand {
public:
    LibraryCommand(Timeline *timeline, QVector<SequenceEntry> before, int beforeActive, QVector<SequenceEntry> after,
                   int afterActive, const QString &text)
        : m_timeline(timeline), m_before(std::move(before)), m_after(std::move(after)), m_beforeActive(beforeActive),
          m_afterActive(afterActive)
    {
        setText(text);
    }
    void undo() override { m_timeline->applyLibrary(m_before, m_beforeActive); }
    void redo() override { m_timeline->applyLibrary(m_after, m_afterActive); }

private:
    Timeline *m_timeline;
    QVector<SequenceEntry> m_before;
    QVector<SequenceEntry> m_after;
    int m_beforeActive;
    int m_afterActive;
};

MediaInfo sequenceMedia(const SequenceEntry &entry)
{
    MediaInfo info;
    info.path = QString("sequence://%1").arg(entry.id);
    info.name = entry.name;
    info.valid = true;
    info.hasVideo = true;
    info.hasAudio = true;
    info.width = entry.state.width;
    info.height = entry.state.height;
    info.fpsNum = entry.state.fpsNum;
    info.fpsDen = entry.state.fpsDen;
    info.durationUs = qMax<qint64>(entry.state.framesToUs(1), entry.state.framesToUs(entry.state.duration()));
    return info;
}

}

Timeline::Timeline(MediaPool *pool, QObject *parent)
    : QAbstractListModel(parent), m_pool(pool), m_state(TimelineState::makeDefault())
{
    m_sequences.append({1, tr("Sequence 01"), m_state});
    m_open = {1};
    m_undo.setUndoLimit(500);
    connect(&m_undo, &QUndoStack::indexChanged, this, &Timeline::historyChanged);
    connect(&m_undo, &QUndoStack::cleanChanged, this, &Timeline::historyChanged);
    fixTargets();
}

// ---- Model ------------------------------------------------------------------------

int Timeline::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_state.clips.size();
}

QHash<int, QByteArray> Timeline::roleNames() const
{
    return {{IdRole, "clipId"},         {NameRole, "name"},           {PathRole, "path"},
            {KindRole, "kind"},         {TrackRole, "track"},         {RowRole, "row"},
            {StartRole, "start"},       {DurationRole, "length"},     {InRole, "inPoint"},
            {VideoRole, "isVideo"},     {LinkRole, "link"},           {SelectedRole, "selected"},
            {SourceUsRole, "sourceUs"}, {InUsRole, "inUs"},           {PrevRole, "hasPrev"},
            {NextRole, "hasNext"},      {TransInRole, "transIn"},     {TransOutRole, "transOut"},
            {TransInTypeRole, "transInType"}, {TransOutTypeRole, "transOutType"},
            {SpeedRole, "speed"},       {ReverseRole, "reverse"},     {LabelRole, "label"},
            {EnabledRole, "clipEnabled"}, {EffectCountRole, "effectCount"}, {VolumeRole, "volume"},
            {KeyframedRole, "keyframed"}, {SequenceIdRole, "sequenceId"}, {BandRole, "band"}};
}

QVariant Timeline::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_state.clips.size())
        return {};
    const Clip &clip = m_state.clips[index.row()];
    switch (role) {
    case IdRole: return clip.id;
    case NameRole: return clip.name;
    case PathRole: return clip.path;
    case KindRole: return clip.kind;
    case TrackRole: return clip.track;
    case RowRole: return m_state.displayRow(clip.track);
    case StartRole: return clip.start;
    case DurationRole: return clip.duration;
    case InRole: return clip.in;
    case VideoRole: return clip.video;
    case LinkRole: return clip.link;
    case SelectedRole: return m_selection.contains(clip.id);
    case SourceUsRole: return clip.sourceUs;
    case InUsRole: return m_state.framesToUs(clip.in);
    case PrevRole: return m_state.adjacentBefore(clip) != nullptr;
    case NextRole: return m_state.adjacentAfter(clip) != nullptr;
    case TransInRole: return clip.transIn;
    case TransOutRole: return clip.transOut;
    case TransInTypeRole: return clip.transInType;
    case TransOutTypeRole: return clip.transOutType;
    case SpeedRole: return clip.speed;
    case ReverseRole: return clip.reverse;
    case LabelRole: return clip.label;
    case EnabledRole: return clip.enabled;
    case EffectCountRole: {
        int count = 0;
        for (const Effect &effect : clip.effects)
            if (const EffectDef *def = effects::find(effect.type); def && !def->intrinsic)
                ++count;
        return count;
    }
    case VolumeRole: return clip.param("volume", "level", clip.in, 0);
    case KeyframedRole:
        for (const Effect &effect : clip.effects)
            for (const Param &param : effect.params)
                if (param.animated())
                    return true;
        return false;
    case SequenceIdRole: return clip.sequenceId;
    case BandRole: {
        // The rubber band's level and keys, positioned 0..1 along the clip.
        const Effect *effect = clip.effect(clip.video ? "opacity" : "volume");
        if (!effect)
            return {};
        const Param param = effect->params.value(clip.video ? "opacity" : "level");
        QVariantList keys;
        for (const Keyframe &key : param.keys)
            keys.append(QVariantMap{{"x", (clip.frameAt(key.time) - clip.start) / qMax<qint64>(1, clip.duration)},
                                    {"y", bandFromValue(clip.video, key.value)},
                                    {"frame", clip.frameAt(key.time)}});
        return QVariantMap{{"level", bandFromValue(clip.video, param.value)}, {"keys", keys}};
    }
    }
    return {};
}

// ---- Sequences and state ------------------------------------------------------------

int Timeline::entryIndex(int id) const
{
    for (int i = 0; i < m_sequences.size(); ++i)
        if (m_sequences[i].id == id)
            return i;
    return -1;
}

QVector<SequenceEntry> Timeline::library() const
{
    QVector<SequenceEntry> list = m_sequences;
    const int index = entryIndex(m_active);
    if (index >= 0)
        list[index].state = m_state;
    return list;
}

SequenceSet Timeline::scene() const
{
    SequenceSet set;
    set.root = m_active;
    for (const SequenceEntry &entry : m_sequences)
        set.sequences.insert(entry.id, entry.id == m_active ? m_state : entry.state);
    return set;
}

QString Timeline::activeName() const
{
    const int index = entryIndex(m_active);
    return index >= 0 ? m_sequences[index].name : QString();
}

QVariantList Timeline::sequences() const
{
    QVariantList list;
    for (const SequenceEntry &entry : library())
        list.append(sequenceInfo(entry.id));
    return list;
}

QVariantList Timeline::openSequences() const
{
    QVariantList list;
    for (const int id : m_open)
        list.append(sequenceInfo(id));
    return list;
}

QVariantMap Timeline::sequenceInfo(int id) const
{
    const int index = entryIndex(id);
    if (index < 0)
        return {};
    const SequenceEntry &entry = m_sequences[index];
    const TimelineState &state = id == m_active ? m_state : entry.state;
    const double rate = state.fps();
    return {{"id", entry.id},
            {"name", entry.name},
            {"path", QString("sequence://%1").arg(entry.id)},
            {"width", state.width},
            {"height", state.height},
            {"fps", rate},
            {"fpsNum", state.fpsNum},
            {"fpsDen", state.fpsDen},
            {"durationFrames", state.duration()},
            {"durationUs", state.framesToUs(state.duration())},
            {"durationText", state.timecode(state.duration())},
            {"multicam", state.multicam},
            {"summary", QString("%1 × %2 · %3 fps").arg(state.width).arg(state.height)
                            .arg(rate, 0, 'f', std::abs(rate - std::round(rate)) < 0.001 ? 0 : 2)}};
}

void Timeline::loadActive(const TimelineState &state)
{
    beginResetModel();
    m_state = state;
    m_selection.clear();
    endResetModel();
    fixTargets();
    emit formatChanged();
    emit tracksChanged();
    emit selectionChanged();
    emit changed();
    emit stateChanged();
    emit sequencesChanged();
}

void Timeline::switchTo(int id)
{
    if (id == m_active || entryIndex(id) < 0)
        return;
    const int current = entryIndex(m_active);
    if (current >= 0)
        m_sequences[current].state = m_state;
    m_active = id;
    if (!m_open.contains(id))
        m_open.append(id);
    loadActive(m_sequences[entryIndex(id)].state);
}

void Timeline::reset(const QVector<SequenceEntry> &sequences, int active, const QList<int> &open)
{
    m_sequences = sequences;
    if (m_sequences.isEmpty())
        m_sequences.append({1, tr("Sequence 01"), TimelineState::makeDefault()});
    int maxId = 0;
    for (const SequenceEntry &entry : m_sequences)
        maxId = qMax(maxId, entry.id);
    m_nextSequence = maxId + 1;
    m_active = entryIndex(active) >= 0 ? active : m_sequences.first().id;
    m_open.clear();
    for (const int id : open)
        if (entryIndex(id) >= 0 && !m_open.contains(id))
            m_open.append(id);
    if (!m_open.contains(m_active))
        m_open.append(m_active);
    m_undo.clear();
    m_undo.setClean();
    loadActive(m_sequences[entryIndex(m_active)].state);
    emit historyChanged();
}

void Timeline::reset(const TimelineState &state)
{
    reset({{1, tr("Sequence 01"), state}}, 1);
}

void Timeline::applyLibrary(const QVector<SequenceEntry> &sequences, int active)
{
    m_sequences = sequences;
    int maxId = 0;
    for (const SequenceEntry &entry : m_sequences)
        maxId = qMax(maxId, entry.id);
    m_nextSequence = qMax(m_nextSequence, maxId + 1);
    m_open.removeIf([this](int id) { return entryIndex(id) < 0; });
    m_active = entryIndex(active) >= 0 ? active : m_sequences.first().id;
    if (!m_open.contains(m_active))
        m_open.append(m_active);
    loadActive(m_sequences[entryIndex(m_active)].state);
}

void Timeline::applyState(int sequenceId, const TimelineState &incoming)
{
    // Undo restores edits, not how tall I've made the tracks since.
    TimelineState next = incoming;
    if (sequenceId == m_active && next.tracks.size() == m_state.tracks.size())
        for (int i = 0; i < next.tracks.size(); ++i)
            next.tracks[i].height = m_state.tracks[i].height;
    if (sequenceId != m_active) {
        // Undo reaching into a sequence that isn't open: show it, as Premiere does.
        const int index = entryIndex(sequenceId);
        if (index < 0)
            return;
        m_sequences[index].state = next;
        switchTo(sequenceId);
        return;
    }
    const bool format = next.fpsNum != m_state.fpsNum || next.fpsDen != m_state.fpsDen || next.width != m_state.width
                        || next.height != m_state.height;
    const bool tracksDiffer = next.tracks != m_state.tracks || next.submixes != m_state.submixes;

    QHash<int, int> nextRows;
    for (int i = 0; i < next.clips.size(); ++i)
        nextRows.insert(next.clips[i].id, i);

    for (int row = m_state.clips.size() - 1; row >= 0; --row)
        if (!nextRows.contains(m_state.clips[row].id)) {
            beginRemoveRows({}, row, row);
            m_state.clips.removeAt(row);
            endRemoveRows();
        }

    m_state.tracks = next.tracks;
    QSet<int> present;
    for (int row = 0; row < m_state.clips.size(); ++row) {
        const Clip &updated = next.clips[nextRows.value(m_state.clips[row].id)];
        present.insert(updated.id);
        if (!(updated == m_state.clips[row]) || tracksDiffer) {
            m_state.clips[row] = updated;
            emit dataChanged(index(row), index(row));
        }
    }
    QVector<Clip> added;
    for (const Clip &clip : next.clips)
        if (!present.contains(clip.id))
            added.append(clip);
    if (!added.isEmpty()) {
        beginInsertRows({}, m_state.clips.size(), m_state.clips.size() + added.size() - 1);
        m_state.clips += added;
        endInsertRows();
    }

    QVector<Clip> rows = m_state.clips;
    m_state = next;
    m_state.clips = rows;
    if (!m_state.clips.isEmpty())
        emit dataChanged(index(0), index(m_state.clips.size() - 1), {PrevRole, NextRole});

    QSet<int> selection = m_selection;
    selection.removeIf([&](int id) { return !nextRows.contains(id); });
    if (selection != m_selection) {
        m_selection = selection;
        emit selectionChanged();
    }
    fixTargets();
    if (format)
        emit formatChanged();
    if (tracksDiffer)
        emit tracksChanged();
    emit changed();
    emit stateChanged();
    emit sequencesChanged();
}

template <typename Edit>
bool Timeline::edit(const QString &label, Edit &&apply, const QString &mergeKey)
{
    TimelineState next = m_state;
    apply(next);
    if (next == m_state)
        return false;
    m_undo.push(new StateCommand(this, m_active, m_state, next, label, mergeKey));
    return true;
}

bool Timeline::editLibrary(const QString &label, const QVector<SequenceEntry> &next, int active)
{
    m_undo.push(new LibraryCommand(this, library(), m_active, next, active, label));
    return true;
}

int Timeline::newSequence(const QString &name, int width, int height, int fpsNum, int fpsDen, int videoTracks,
                          int audioTracks)
{
    SequenceEntry entry;
    entry.id = m_nextSequence++;
    entry.name = name.trimmed().isEmpty() ? tr("Sequence %1").arg(entry.id, 2, 10, QChar('0')) : name.trimmed().left(80);
    entry.state = TimelineState::makeDefault(qBound(1, videoTracks, 32), qBound(1, audioTracks, 32));
    entry.state.setFormat(width, height, fpsNum, fpsDen);
    QVector<SequenceEntry> next = library();
    next.append(entry);
    m_open.append(entry.id);
    editLibrary(tr("New Sequence"), next, entry.id);
    return entry.id;
}

void Timeline::openSequence(int id)
{
    if (entryIndex(id) < 0)
        return;
    if (!m_open.contains(id))
        m_open.append(id);
    switchTo(id);
    emit sequencesChanged();
}

void Timeline::closeSequence(int id)
{
    if (m_open.size() <= 1 || !m_open.contains(id))
        return;
    const int position = m_open.indexOf(id);
    m_open.removeAll(id);
    if (id == m_active)
        switchTo(m_open.value(qMin(position, int(m_open.size()) - 1)));
    emit sequencesChanged();
}
