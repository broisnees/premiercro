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
