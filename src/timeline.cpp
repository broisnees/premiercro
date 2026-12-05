#include "timeline.h"

#include <QElapsedTimer>
#include <QSet>
#include <QJsonDocument>
#include <QJsonObject>

#include "captionimport.h"

#include "colormatch.h"
#include "objectmask.h"
#include "maskshape.h"
#include "masktracker.h"
#include <QPointer>
#include <QThread>
#include "videodecoder.h"

#include "avidexport.h"
#include "interchange.h"

#include <limits>
#include <QDateTime>
#include <QFileInfo>
#include <QFile>
#include <QSaveFile>

#include "mediainfo.h"
#include "audiodecoder.h"
#include "remix.h"
#include "compositor.h"
#include "parallel.h"
#include "audiorack.h"
#include "mediapool.h"
#include "ladspahost.h"

#include <QBuffer>
#include <QJSValue>
#include <QRegularExpression>
#include <cmath>

namespace {

// One undoable edit inside one sequence: its whole state before and after.
// Drags on the same value merge into one step.
class StateCommand : public QUndoCommand {
public:
    StateCommand(Timeline *timeline, int sequence, TimelineState before, TimelineState after, const QString &text,
                 const QString &mergeKey, int gesture)
        : m_timeline(timeline), m_sequence(sequence), m_before(std::move(before)), m_after(std::move(after)),
          m_mergeKey(mergeKey), m_gesture(gesture)
    {
        setText(text);
        m_clock.start();
    }

    void undo() override { m_timeline->applyState(m_sequence, m_before); }
    void redo() override { m_timeline->applyState(m_sequence, m_after); }
    int id() const override { return m_mergeKey.isEmpty() && !m_gesture ? -1 : 1; }

    // Everything one press of the mouse does (a drag of a transform, a mask
    // point, a slider) is one step, whatever values it touches and however
    // long it takes; a new press starts a new step. Outside a gesture (the
    // keyboard, typed values) edits of the same value within 1.5 s merge.
    bool mergeWith(const QUndoCommand *other) override
    {
        const auto *command = dynamic_cast<const StateCommand *>(other);
        if (!command || command->m_sequence != m_sequence)
            return false;
        if (m_gesture || command->m_gesture) {
            if (m_gesture != command->m_gesture)
                return false;
            m_after = command->m_after;
            return true;
        }
        if (command->m_mergeKey != m_mergeKey || m_clock.elapsed() > 1500)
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
    int m_gesture;
    QElapsedTimer m_clock;
};

// Master clip effects: the project's map before and after, put in every
// sequence without reloading the open one (so the selection stays).
class MasterCommand : public QUndoCommand {
public:
    using Map = QHash<QString, QVector<Effect>>;
    MasterCommand(Timeline *timeline, Map before, Map after, const QString &text, const QString &mergeKey, int gesture = 0)
        : m_timeline(timeline), m_before(std::move(before)), m_after(std::move(after)), m_mergeKey(mergeKey), m_gesture(gesture)
    {
        setText(text);
        m_clock.start();
    }
    void undo() override { m_timeline->applyMasterEffects(m_before); }
    void redo() override { m_timeline->applyMasterEffects(m_after); }
    int id() const override { return m_mergeKey.isEmpty() && !m_gesture ? -1 : 2; }
    bool mergeWith(const QUndoCommand *other) override
    {
        const auto *command = dynamic_cast<const MasterCommand *>(other);
        if (!command)
            return false;
        if (m_gesture || command->m_gesture) {
            if (m_gesture != command->m_gesture)
                return false;
            m_after = command->m_after;
            return true;
        }
        if (command->m_mergeKey != m_mergeKey || m_clock.elapsed() > 1500)
            return false;
        m_after = command->m_after;
        m_clock.restart();
        return true;
    }

private:
    Timeline *m_timeline;
    Map m_before, m_after;
    QString m_mergeKey;
    int m_gesture;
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
    // First in line, so the per-property signals go out before QML's own
    // handlers of changed() run.
    connect(this, &Timeline::changed, this, &Timeline::checkProperties);
    fixTargets();
}

void Timeline::checkProperties()
{
    Announced &a = m_announced;
    const bool all = !a.valid;
    a.valid = true;
    auto check = [all](auto &held, const auto &now, bool *moved) {
        if (all || !(held == now)) {
            held = now;
            *moved = true;
        }
    };
    bool duration = false, inOut = false, work = false, volume = false, show = false, units = false, tracks = false;
    bool markersMoved = false, captionsMoved = false, styles = false, captionStylesMoved = false;
    check(a.duration, this->duration(), &duration);
    check(a.inPoint, m_state.inPoint, &inOut);
    check(a.outPoint, m_state.outPoint, &inOut);
    check(a.workIn, m_state.workIn, &work);
    check(a.workOut, m_state.workOut, &work);
    check(a.masterVolume, m_state.masterVolume, &volume);
    check(a.showCaptions, m_state.showCaptions, &show);
    check(a.audioUnits, audioUnits(), &units);
    check(a.activeCaptionTrack, m_state.activeCaptionTrack, &tracks);
    check(a.markers, markers(), &markersMoved);
    check(a.captions, captions(), &captionsMoved);
    check(a.textStyles, textStyles(), &styles);
    check(a.captionTracks, captionTracks(), &tracks);
    check(a.captionStyles, captionStyles(), &captionStylesMoved);
    if (duration) emit durationChanged();
    if (inOut) emit inOutChanged();
    if (work) emit workAreaChanged();
    if (volume) emit masterVolumeChanged();
    if (show) emit showCaptionsChanged();
    if (units) emit audioUnitsChanged();
    if (tracks) emit captionTracksChanged();
    if (markersMoved) emit markersChanged();
    if (captionsMoved) emit captionsChanged();
    if (styles) emit textStylesChanged();
    if (captionStylesMoved) emit captionStylesChanged();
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
            {KeyframedRole, "keyframed"}, {SequenceIdRole, "sequenceId"}, {BandRole, "band"},
            {ThroughRole, "throughEdit"}, {SyncOffsetRole, "syncOffset"}, {DuplicatesRole, "duplicates"},
            {ClipMarkersRole, "clipMarkers"}, {SourceNameRole, "sourceName"},
            {LayoutRole, "layout"}, {ChannelModeRole, "channelMode"}, {SoundTypeRole, "soundType"},
            {FxStateRole, "fxState"}};
}

const Timeline::Derived &Timeline::derived(int clipId) const
{
    // While a change is being applied rows are read half-way through; they
    // get the values from before, and the ones that moved are announced at
    // the end.
    if (!m_derivedValid && !m_applying) {
        m_derived = computeDerived();
        m_derivedValid = true;
    }
    static const Derived none;
    const auto it = m_derived.constFind(clipId);
    return it == m_derived.constEnd() ? none : *it;
}

QHash<int, Timeline::Derived> Timeline::computeDerived() const
{
    const QVector<Clip> &clips = m_state.clips;
    QHash<int, Derived> out;
    out.reserve(clips.size());
    // Neighbours on a track: whatever ends where this one starts, and starts
    // where it ends (the first such clip in order, as adjacentBefore() does).
    QHash<QPair<int, qint64>, QVector<int>> byEnd, byStart;
    QHash<int, QVector<int>> byLink;
    QHash<QString, QVector<int>> videoByPath;
    for (int i = 0; i < clips.size(); ++i) {
        const Clip &c = clips[i];
        byEnd[{c.track, c.end()}].append(i);
        byStart[{c.track, c.start}].append(i);
        if (c.link)
            byLink[c.link].append(i);
        if (c.video && c.holdAt < 0)
            videoByPath[c.path].append(i);
    }
    auto first = [&](const QHash<QPair<int, qint64>, QVector<int>> &index, int track, qint64 at, int self) -> const Clip * {
        const auto it = index.constFind({track, at});
        if (it != index.constEnd())
            for (int i : *it)
                if (clips[i].id != self)
                    return &clips[i];
        return nullptr;
    };
    auto range = [](const Clip &c) {
        const double a = c.sourceAt(double(c.start)), b = c.sourceAt(double(c.end()));
        return qMakePair(qMin(a, b), qMax(a, b));
    };
    // Each clip's source range once: worked out per pair, a timeline cut
    // from one long file (250 pieces of an interview) evaluated sourceAt
    // 125,000 times on every edit.
    QVector<QPair<double, double>> ranges(clips.size());
    for (const auto &[path, members] : videoByPath.asKeyValueRange())
        for (int i : members)
            if (clips[i].kind == "media")
                ranges[i] = range(clips[i]);
    for (int self = 0; self < clips.size(); ++self) {
        const Clip &clip = clips[self];
        Derived d;
        const Clip *before = first(byEnd, clip.track, clip.start, clip.id);
        d.prev = before != nullptr;
        d.next = first(byStart, clip.track, clip.end(), clip.id) != nullptr;
        // A through edit at this clip's head: the cut Premiere marks with a dotted line.
        d.through = before && m_state.isThroughEdit(*before, clip);
        // Frames this clip has slipped against its linked partner from the
        // same media; 0 when in sync.
        if (clip.link && clip.holdAt < 0)
            for (int i : byLink.value(clip.link)) {
                const Clip &other = clips[i];
                if (other.id != clip.id && other.video != clip.video && other.path == clip.path && other.holdAt < 0
                    && std::abs(other.speed - clip.speed) < 1e-9 && other.reverse == clip.reverse) {
                    d.syncOffset = qint64(std::llround(double(clip.start) - other.frameAt(clip.sourceAt(double(clip.start)))));
                    break;
                }
            }
        // Stretches of this clip's source that another clip in the sequence
        // also shows: [{from, to (0..1 along the clip), color}]. A clip shows
        // at most 32; past that they'd be slivers on top of each other.
        if (clip.video && clip.kind == "media" && clip.holdAt < 0) {
            const auto mine = ranges[self];
            for (int i : videoByPath.value(clip.path)) {
                const Clip &other = clips[i];
                if (other.id == clip.id)
                    continue;
                const auto theirs = clips[i].kind == "media" ? ranges[i] : range(other);
                const double from = qMax(mine.first, theirs.first), to = qMin(mine.second, theirs.second);
                if (to - from < 0.5)
                    continue;
                double x0 = (clip.frameAt(from) - clip.start) / qMax<qint64>(1, clip.duration);
                double x1 = (clip.frameAt(to) - clip.start) / qMax<qint64>(1, clip.duration);
                if (x0 > x1)
                    std::swap(x0, x1);
                d.duplicates.append(QVariantMap{{"from", qBound(0.0, x0, 1.0)}, {"to", qBound(0.0, x1, 1.0)},
                                                {"color", qMin(clip.id, other.id) % 10}});
                if (d.duplicates.size() >= 32)
                    break;
            }
        }
        out.insert(clip.id, std::move(d));
    }
    return out;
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
    case PrevRole: return derived(clip.id).prev;
    case NextRole: return derived(clip.id).next;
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
    case FxStateRole: {
        // The fx badge's color, as in Premiere: 1 Motion, Opacity, Volume
        // or another fixed effect changed; 2 an effect applied; 4 the
        // master clip has effects (the red underline).
        int state = 0;
        for (const Effect &effect : clip.effects) {
            const EffectDef *def = effects::find(effect.type);
            if (!def)
                continue;
            if (!def->intrinsic) {
                state |= 2;
                continue;
            }
            if (!effect.enabled)
                state |= 1;
            for (const ParamDef &pd : def->params) {
                const auto it = effect.params.constFind(pd.key);
                if (it != effect.params.constEnd() && (it->animated() || std::abs(it->value - pd.defaultValue) > 1e-9))
                    state |= 1;
            }
        }
        if (clip.kind == "media" && m_state.masterEffects.contains(clip.path))
            state |= 4;
        return state;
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
        // The rubber band's level and keys, positioned 0..1 along the clip:
        // Opacity, Volume, or with Show Clip Keyframes > Time Remapping the Speed.
        const BandTarget target = bandTarget(clip);
        const Effect *effect = clip.effect(target.type);
        if (!effect)
            return {};
        const Param param = effect->params.value(target.key);
        QVariantList keys;
        for (const Keyframe &key : param.keys)
            keys.append(QVariantMap{{"x", (clip.frameAt(key.time) - clip.start) / qMax<qint64>(1, clip.duration)},
                                    {"y", target.toBand(key.value)},
                                    {"frame", clip.frameAt(key.time)}, {"interpolation", key.interpolation}});
        return QVariantMap{{"level", target.toBand(param.value)}, {"keys", keys},
                           {"effect", int(effect - clip.effects.constData())}, {"key", target.key}, {"kind", target.kind}};
    }
    case ThroughRole: return derived(clip.id).through;
    case SyncOffsetRole: return derived(clip.id).syncOffset;
    case DuplicatesRole: return derived(clip.id).duplicates;
    case ClipMarkersRole: {
        QVariantList list;
        for (const Marker &marker : clip.markers) {
            const double at = clip.frameAt(double(marker.frame));
            if (at < clip.start - 0.5 || at > clip.end() + 0.5)
                continue;
            list.append(QVariantMap{{"x", (at - clip.start) / qMax<qint64>(1, clip.duration)}, {"frame", marker.frame},
                                    {"name", marker.name}, {"comment", marker.comment}, {"color", marker.color}});
        }
        return list;
    }
    case SourceNameRole:
        if (clip.kind == "sequence") {
            const int i = entryIndex(clip.sequenceId);
            return i >= 0 ? m_sequences[i].name : clip.name;
        }
        return clip.path.isEmpty() ? clip.name : QFileInfo(clip.path).fileName();
    // Audio: 1 mono, 2 stereo, 6 5.1; which source channels it plays; and
    // its Essential Sound type, for the waveform lanes and the clip's badge.
    case LayoutRole:
        return clip.layout();
    case ChannelModeRole:
        return clip.channels;
    case SoundTypeRole:
        return clip.soundType;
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
            {"durationText", state.displayTime(state.duration())},
            {"multicam", state.multicam},
            {"summary", QString("%1 × %2 · %3 fps").arg(state.width).arg(state.height)
                            .arg(rate, 0, 'f', std::abs(rate - std::round(rate)) < 0.001 ? 0 : 2)}};
}

void Timeline::loadActive(const TimelineState &state)
{
    beginResetModel();
    m_state = state;
    m_state.assignMarkerIds();
    m_derivedValid = false;
    m_selection.clear();
    m_selectionUndo.clear();
    m_selectionRedo.clear();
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
    // Timeline preferences: reopen the project's sequence tabs, or just the active one.
    for (const int id : open)
        if (m_prefs.restoreOpen && entryIndex(id) >= 0 && !m_open.contains(id))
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

// The roles that differ when a clip only moved in time, or in time and
// track; empty (every role) for any other change. Band and clip markers
// are placed against the clip's start, so they go along.
QList<int> Timeline::movedRoles(const Clip &was, const Clip &now)
{
    Clip probe = was;
    probe.start = now.start;
    if (probe == now)
        return {StartRole, BandRole, ClipMarkersRole};
    probe.track = now.track;
    if (probe == now)
        return {StartRole, TrackRole, RowRole, BandRole, ClipMarkersRole};
    return {};
}

void Timeline::applyState(int sequenceId, const TimelineState &incoming)
{
    // Undo restores edits, not how tall I've made the tracks since.
    TimelineState next = incoming;
    if (sequenceId == m_active && next.tracks.size() == m_state.tracks.size())
        for (int i = 0; i < next.tracks.size(); ++i)
        {
            next.tracks[i].height = m_state.tracks[i].height;
            next.tracks[i].keyframes = m_state.tracks[i].keyframes;
        }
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
    if (!m_derivedValid) {
        m_derived = computeDerived();
        m_derivedValid = true;
    }
    m_applying = true;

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
        if (tracksDiffer) {
            m_state.clips[row] = updated;
            emit dataChanged(index(row), index(row));
        } else if (!(updated == m_state.clips[row])) {
            // A clip that only moved (a ripple shifts hundreds) announces
            // just what moved: with no roles every delegate re-read all of
            // them and re-ran every binding, over half of a ripple edit.
            const QList<int> roles = movedRoles(m_state.clips[row], updated);
            m_state.clips[row] = updated;
            emit dataChanged(index(row), index(row), roles);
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
    // Only the rows whose neighbour-dependent values changed.
    {
        QHash<int, Derived> fresh = computeDerived();
        QVector<int> moved;
        for (int row = 0; row < m_state.clips.size(); ++row) {
            const int id = m_state.clips[row].id;
            const auto was = m_derived.constFind(id);
            if (was == m_derived.constEnd() || !(*was == fresh.value(id)))
                moved.append(row);
        }
        m_derived = std::move(fresh);
        m_applying = false;
        for (int row : moved)
            emit dataChanged(index(row), index(row), {PrevRole, NextRole, ThroughRole, SyncOffsetRole, DuplicatesRole});
    }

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
    static const bool timing = qEnvironmentVariableIntValue("A1EDIT_PERF") > 1;
    QElapsedTimer clock;
    clock.start();
    emit changed();
    const qint64 a = clock.nsecsElapsed();
    emit stateChanged();
    const qint64 b = clock.nsecsElapsed();
    // The sequence list (names, sizes, lengths) rarely moves with an edit:
    // announce it only when it did, or every drag step rebuilds the bins.
    if (const QVariantList list = sequences(); list != m_announcedSequences) {
        m_announcedSequences = list;
        emit sequencesChanged();
    }
    if (timing)
        qInfo("applyState: changed %.1f ms, stateChanged %.1f ms, sequencesChanged %.1f ms", a / 1e6, (b - a) / 1e6, (clock.nsecsElapsed() - b) / 1e6);
}

template <typename Edit>
bool Timeline::edit(const QString &label, Edit &&apply, const QString &mergeKey)
{
    if (m_readOnly) {
        // Said once, not for every step of a drag.
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - m_readOnlyToldMs > 3000)
            emit message(tr("The project is read-only: turn off Project > Project Read-Only to edit."));
        m_readOnlyToldMs = now;
        return false;
    }
    TimelineState next = m_state;
    apply(next);
    next.assignMarkerIds();
    if (next == m_state)
        return false;
    m_undo.push(new StateCommand(this, m_active, m_state, next, label, mergeKey, m_gesture));
    return true;
}

// For Timeline code kept in other files, where the template isn't seen.
bool Timeline::editWith(const QString &label, const std::function<void(TimelineState &)> &apply, const QString &mergeKey)
{
    return edit(label, apply, mergeKey);
}

bool Timeline::editAllWith(const QString &label, const std::function<void(QVector<SequenceEntry> &)> &apply)
{
    const QVector<SequenceEntry> before = library();
    QVector<SequenceEntry> next = before;
    apply(next);
    for (SequenceEntry &entry : next)
        entry.state.assignMarkerIds();
    bool changed = false;
    for (int i = 0; i < next.size() && !changed; ++i)
        changed = !(next[i].state == before[i].state);
    return changed && editLibrary(label, next, m_active);
}

const TimelineState *Timeline::sequenceState(int id) const
{
    if (id == m_active)
        return &m_state;
    const int index = entryIndex(id);
    return index < 0 ? nullptr : &m_sequences[index].state;
}

bool Timeline::editLibrary(const QString &label, const QVector<SequenceEntry> &next, int active)
{
    if (m_readOnly) {
        emit message(tr("The project is read-only: turn off Project > Project Read-Only to edit."));
        return false;
    }
    // Master clip effects are the project's: every sequence gets the same.
    // A change made to all of them wins; otherwise new or copied sequences
    // take the ones the project has now.
    QVector<SequenceEntry> shared = next;
    bool allChanged = !shared.isEmpty(), consistent = true;
    for (const SequenceEntry &entry : shared) {
        allChanged &= !(entry.state.masterEffects == m_state.masterEffects);
        consistent &= entry.state.masterEffects == shared.first().state.masterEffects;
    }
    const auto masters = allChanged && consistent ? shared.first().state.masterEffects : m_state.masterEffects;
    for (SequenceEntry &entry : shared)
        entry.state.masterEffects = masters;
    m_undo.push(new LibraryCommand(this, library(), m_active, shared, active, label));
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

void Timeline::moveOpenSequence(int from, int to)
{
    if (from < 0 || from >= m_open.size() || to < 0 || to >= m_open.size() || from == to)
        return;
    m_open.move(from, to);
    emit sequencesChanged();
}

bool Timeline::renameSequence(int id, const QString &name)
{
    const int index = entryIndex(id);
    if (index < 0 || name.trimmed().isEmpty() || m_sequences[index].name == name.trimmed())
        return false;
    QVector<SequenceEntry> next = library();
    next[index].name = name.trimmed().left(80);
    return editLibrary(tr("Rename Sequence"), next, m_active);
}

bool Timeline::deleteSequence(int id)
{
    const int index = entryIndex(id);
    if (index < 0 || m_sequences.size() <= 1)
        return false;
    for (const SequenceEntry &entry : library())
        for (const Clip &clip : entry.state.clips)
            if (clip.kind == "sequence" && clip.sequenceId == id && entry.id != id) {
                emit message(tr("%1 is nested in %2; remove it there first.").arg(m_sequences[index].name, entry.name));
                return false;
            }
    QVector<SequenceEntry> next = library();
    next.removeAt(index);
    m_open.removeAll(id);
    const int active = id == m_active ? next.first().id : m_active;
    return editLibrary(tr("Delete Sequence"), next, active);
}

int Timeline::duplicateSequence(int id)
{
    const int index = entryIndex(id);
    if (index < 0)
        return 0;
    QVector<SequenceEntry> next = library();
    SequenceEntry copy = next[index];
    copy.id = m_nextSequence++;
    copy.name = tr("%1 Copy").arg(copy.name);
    next.append(copy);
    editLibrary(tr("Duplicate Sequence"), next, m_active);
    return copy.id;
}

QHash<int, int> Timeline::addSequences(const QVector<SequenceEntry> &entries, const QString &undoText)
{
    QHash<int, int> ids;
    if (entries.isEmpty())
        return ids;
    for (const SequenceEntry &entry : entries)
        ids.insert(entry.id, m_nextSequence++);
    QVector<SequenceEntry> next = library();
    QSet<QString> names;
    for (const SequenceEntry &entry : next)
        names.insert(entry.name);
    for (SequenceEntry entry : entries) {
        entry.id = ids.value(entry.id);
        // Same-named sequences get a number, as a second import would.
        const QString base = entry.name;
        for (int n = 2; names.contains(entry.name); ++n)
            entry.name = QString("%1 (%2)").arg(base).arg(n);
        names.insert(entry.name);
        for (Clip &clip : entry.state.clips)
            if (clip.kind == "sequence")
                clip.sequenceId = ids.value(clip.sequenceId, 0);
        next.append(entry);
    }
    editLibrary(undoText, next, m_active);
    return ids;
}

bool Timeline::setSequenceFormat(int width, int height, int fpsNum, int fpsDen)
{
    return edit(tr("Sequence Settings"), [&](TimelineState &state) { state.setFormat(width, height, fpsNum, fpsDen); });
}

bool Timeline::setAudioUnits(bool on)
{
    if (m_state.settings.audioSamples == on)
        return false;
    return edit(tr("Show Audio Time Units"), [&](TimelineState &state) { state.settings.audioSamples = on; });
}

QString Timeline::audioTimecode(double frame) const
{
    const bool negative = frame < 0;
    const double seconds = std::abs(frame) * m_state.fpsDen / std::max(1, m_state.fpsNum);
    const qint64 whole = qint64(std::floor(seconds + 1e-9));
    const bool ms = audioDisplayFormat() == "ms";
    const int rate = std::max(1, m_state.settings.audioRate);
    const qint64 part = ms ? std::min<qint64>(999, std::llround((seconds - whole) * 1000))
                           : std::min<qint64>(rate - 1, std::llround((seconds - whole) * rate));
    return QString("%1%2:%3:%4:%5")
        .arg(negative ? "-" : "")
        .arg(whole / 3600, 2, 10, QChar('0'))
        .arg(whole / 60 % 60, 2, 10, QChar('0'))
        .arg(whole % 60, 2, 10, QChar('0'))
        .arg(part, ms ? 3 : 5, 10, QChar('0'));
}

bool Timeline::applySequenceSettings(int width, int height, int fpsNum, int fpsDen, const QVariantMap &settings, bool scaleMotion)
{
    const bool changed = edit(tr("Sequence Settings"), [&](TimelineState &state) {
        const int oldWidth = state.width, oldHeight = state.height;
        state.setFormat(width, height, fpsNum, fpsDen);
        state.settings = SequenceSettings::fromMap(settings, state.settings);
        if (!scaleMotion || (oldWidth == state.width && oldHeight == state.height))
            return;
        // Premiere's "Scale motion effects proportionally": positions follow
        // the frame's width and height, scale the smaller change.
        const double fx = double(state.width) / qMax(1, oldWidth), fy = double(state.height) / qMax(1, oldHeight);
        const double fs = std::min(fx, fy);
        auto scaleParam = [](Param &param, double factor) {
            param.value *= factor;
            for (Keyframe &key : param.keys)
                key.value *= factor;
        };
        for (Clip &clip : state.clips) {
            if (!clip.video)
                continue;
            if (!clip.effect("motion"))
                state.addEffect(clip.id, "motion");
            Effect *motion = clip.effect("motion");
            if (!motion)
                continue;
            for (const auto &[key, factor] : {std::pair<QString, double>{"x", fx}, {"y", fy}, {"anchorX", fx}, {"anchorY", fy}})
                if (motion->params.contains(key))
                    scaleParam(motion->params[key], factor);
            if (motion->params.contains("scale"))
                scaleParam(motion->params["scale"], fs);
            else
                motion->params["scale"].value = 100 * fs;
        }
    });
    emit formatChanged();
    return changed;
}

int Timeline::newSequenceFrom(const QVariantMap &spec)
{
    const QVariantList audio = spec.value("audioTracks").toList();
    const int videoTracks = qBound(1, spec.value("videoTracks", 3).toInt(), 32);
    const int audioCount = qBound(1, audio.isEmpty() ? spec.value("audioTrackCount", 3).toInt() : int(audio.size()), 32);
    SequenceEntry entry;
    entry.id = m_nextSequence++;
    const QString name = spec.value("name").toString().trimmed();
    entry.name = name.isEmpty() ? tr("Sequence %1").arg(entry.id, 2, 10, QChar('0')) : name.left(80);
    entry.state = TimelineState::makeDefault(videoTracks, audioCount);
    entry.state.setFormat(spec.value("width", 1920).toInt(), spec.value("height", 1080).toInt(), spec.value("fpsNum", 30).toInt(),
                          qMax(1, spec.value("fpsDen", 1).toInt()));
    entry.state.settings = SequenceSettings::fromMap(spec.value("settings").toMap());
    if (spec.contains("dropFrame"))
        entry.state.dropFrame = spec.value("dropFrame").toBool();
    int audioIndex = 0;
    for (Track &track : entry.state.tracks) {
        if (track.video || audioIndex >= audio.size())
            continue;
        const QVariantMap t = audio[audioIndex++].toMap();
        track.name = t.value("name").toString().left(80);
        track.pan = qBound(-100.0, t.value("pan").toDouble(), 100.0);
        const QString kind = t.value("kind").toString();
        track.kind = QStringList{"mono", "adaptive", "5.1"}.contains(kind) ? kind : QString();
    }
    QVector<SequenceEntry> next = library();
    next.append(entry);
    m_open.append(entry.id);
    editLibrary(tr("New Sequence"), next, entry.id);
    return entry.id;
}

bool Timeline::remapMedia(const QHash<QString, QString> &moves, bool undoable)
{
    QVector<SequenceEntry> next = library();
    bool changed = false;
    for (SequenceEntry &entry : next)
        for (Clip &clip : entry.state.clips)
            if (clip.kind == "media" && moves.contains(clip.path)) {
                clip.path = moves.value(clip.path);
                changed = true;
            }
    if (!changed)
        return false;
    if (undoable)
        return editLibrary(tr("Link Media"), next, m_active);
    applyLibrary(next, m_active);
    return true;
}

void Timeline::updateSourceLength(const QString &path, qint64 durationUs)
{
    QVector<SequenceEntry> next = library();
    bool changed = false;
    for (SequenceEntry &entry : next)
        for (Clip &clip : entry.state.clips)
            if (clip.kind == "media" && clip.path == path && clip.sourceUs >= 0 && clip.sourceUs != durationUs) {
                clip.sourceUs = durationUs;
                changed = true;
            }
    if (changed)
        applyLibrary(next, m_active);
}

int Timeline::nestSelection()
{
    if (m_selection.isEmpty()) {
        emit message(tr("Select clips to nest."));
        return 0;
    }
    qint64 first = std::numeric_limits<qint64>::max(), last = 0;
    int videoTrack = -1, audioTrack = -1;
    for (const Clip &clip : m_state.clips)
        if (m_selection.contains(clip.id)) {
            first = qMin(first, clip.start);
            last = qMax(last, clip.end());
            int &track = clip.video ? videoTrack : audioTrack;
            track = track < 0 ? clip.track : qMin(track, clip.track);
        }
    SequenceEntry nested;
    nested.id = m_nextSequence++;
    nested.name = tr("Nested Sequence %1").arg(nested.id, 2, 10, QChar('0'));
    nested.state = TimelineState::makeDefault(0, 0);
    nested.state.tracks = m_state.tracks;
    for (Track &track : nested.state.tracks)
        {
        Track fresh;
        fresh.video = track.video;
        track = fresh;
    }
    nested.state.setFormat(m_state.width, m_state.height, m_state.fpsNum, m_state.fpsDen);
    nested.state.nextId = m_state.nextId;
    nested.state.nextLink = m_state.nextLink;
    for (const Clip &clip : m_state.clips)
        if (m_selection.contains(clip.id)) {
            Clip copy = clip;
            copy.start -= first;
            nested.state.clips.append(copy);
        }

    TimelineState current = m_state;
    current.remove(QList<int>(m_selection.begin(), m_selection.end()), false);
    const MediaInfo info = sequenceMedia(nested);
    const QList<int> ids = current.place(info, -1, -1, first, videoTrack >= 0 ? videoTrack : m_videoTarget,
                                         audioTrack >= 0 ? audioTrack : m_audioTarget, false, videoTrack >= 0,
                                         audioTrack >= 0);
    QVector<SequenceEntry> next = library();
    next[entryIndex(m_active)].state = current;
    next.append(nested);
    editLibrary(tr("Nest"), next, m_active);
    setSelection(QSet<int>(ids.begin(), ids.end()));
    return nested.id;
}

// The video clip a frame-hold command works on: the selected one under
// the playhead, else the one on the targeted video track.
const Clip *Timeline::holdTarget(qint64 frame) const
{
    for (const int id : m_selection)
        if (const Clip *clip = m_state.find(id); clip && clip->video && clip->start <= frame && frame < clip->end())
            return clip;
    const Clip *clip = m_state.clipAt(m_videoTarget, frame);
    return clip && clip->video ? clip : nullptr;
}

bool Timeline::addFrameHold(qint64 frame)
{
    const Clip *clip = holdTarget(frame);
    if (!clip) {
        emit message(tr("Put the playhead over a video clip to add a frame hold."));
        return false;
    }
    const int id = clip->id;
    const double hold = clip->holdAt >= 0 ? clip->holdAt : clip->sourceAt(double(frame));
    return edit(tr("Add Frame Hold"), [&](TimelineState &state) {
        // The video from the playhead on becomes a hold of that frame; the
        // sound plays on.
        int held = id;
        if (const Clip *c = state.find(id); c && c->start < frame) {
            const QList<int> made = state.split({id}, frame);
            if (made.isEmpty())
                return;
            held = made.first();
        }
        if (Clip *c = state.find(held)) {
            c->holdAt = hold;
            c->link = 0;
        }
    });
}

bool Timeline::insertFrameHold(qint64 frame, qint64 frames)
{
    const Clip *clip = holdTarget(frame);
    if (!clip) {
        emit message(tr("Put the playhead over a video clip to insert a frame hold."));
        return false;
    }
    if (frames <= 0)
        frames = qMax<qint64>(1, qRound64(2 * m_state.fps()));
    Clip segment = *clip;
    return edit(tr("Insert Frame Hold Segment"), [&](TimelineState &state) {
        // Everything after the playhead moves along; the gap on the clip's
        // track holds the playhead's frame.
        state.openGap(frame, frames, {segment.track});
        segment.holdAt = segment.holdAt >= 0 ? segment.holdAt : segment.sourceAt(double(frame));
        segment.id = state.nextId++;
        segment.start = frame;
        segment.duration = frames;
        segment.in = qint64(std::floor(segment.holdAt));
        segment.speed = 1;
        segment.reverse = false;
        segment.link = 0;
        segment.group = 0;
        segment.transIn = segment.transOut = 0;
        state.clips.append(segment);
    });
}

bool Timeline::setFrameHold(const QVariantList &ids, const QVariantList &holds, bool holdFilters)
{
    const QList<int> list = idList(ids);
    return edit(tr("Frame Hold Options"), [&](TimelineState &state) {
        for (int i = 0; i < list.size(); ++i) {
            state.setClipValue(list[i], "holdAt", i < holds.size() ? holds[i].toDouble() : -1.0);
            state.setClipValue(list[i], "holdFilters", holdFilters);
        }
    });
}

bool Timeline::setToFrameSize(const QVariantList &ids)
{
    // Set to Frame Size: the media at its own size with Motion's Scale
    // set so it fills the frame, keyframable like any scale.
    const QList<int> list = idList(ids);
    return edit(tr("Set to Frame Size"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || clip->kind != "media" || !state.editable(clip->track))
                continue;
            const QSizeF native = MediaInfo::knownDisplaySize(clip->path);
            if (native.isEmpty())
                continue;
            const double fit = qMin(state.width / native.width(), state.height / native.height());
            clip->fit = 0;
            for (int i = 0; i < clip->effects.size(); ++i)
                if (clip->effects[i].type == "motion") {
                    Param &scale = clip->effects[i].params["scale"];
                    scale.keys.clear();
                    scale.value = fit * 100;
                }
        }
    });
}

bool Timeline::setClipColor(const QVariantList &ids, const QVariantMap &values, bool allInstances)
{
    // Color Management > Sequence Clip: `values` merge into each clip's
    // settings (a null value removes that key). With allInstances, every
    // clip of the same media in the sequence gets them too.
    QList<int> list = idList(ids);
    if (allInstances) {
        QSet<QString> paths;
        for (const int id : list)
            if (const Clip *clip = m_state.find(id); clip && clip->kind == "media")
                paths.insert(clip->path);
        for (const Clip &clip : m_state.clips)
            if (clip.video && paths.contains(clip.path) && !list.contains(clip.id))
                list.append(clip.id);
    }
    return edit(allInstances ? tr("Apply Color Settings to All Instances") : tr("Clip Color Settings"), [&](TimelineState &state) {
        for (const int id : list) {
            const Clip *clip = state.find(id);
            if (!clip || !clip->video)
                continue;
            QVariantMap next = clip->colorClip;
            for (auto it = values.begin(); it != values.end(); ++it) {
                if (it.value().isNull())
                    next.remove(it.key());
                else
                    next[it.key()] = it.value();
            }
            state.setClipValue(id, "colorClip", next);
        }
    });
}

bool Timeline::fitToFrame(const QVariantList &ids, bool fill)
{
    // Fit to Frame and Fill Frame (25.x): Motion's Scale so the whole
    // picture shows (fit) or the frame has no empty edges (fill), centered.
    const QList<int> list = idList(ids);
    return edit(fill ? tr("Fill Frame") : tr("Fit to Frame"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || !state.editable(clip->track))
                continue;
            QSizeF native = clip->kind == "media" ? MediaInfo::knownDisplaySize(clip->path) : QSizeF();
            if (native.isEmpty())
                native = QSizeF(state.width, state.height);
            const double sx = state.width / native.width(), sy = state.height / native.height();
            const double scale = fill ? qMax(sx, sy) : qMin(sx, sy);
            clip->fit = 0;
            for (Effect &effect : clip->effects)
                if (effect.type == "motion") {
                    Param &s = effect.params["scale"];
                    s.keys.clear();
                    s.value = scale * 100;
                    for (const char *key : {"x", "y"}) {
                        Param &p = effect.params[key];
                        p.keys.clear();
                        p.value = 0;
                    }
                    effect.params["uniform"].value = 1;
                }
        }
    });
}

int Timeline::makeSubsequence()
{
    if (m_selection.isEmpty()) {
        emit message(tr("Select clips to make a subsequence from."));
        return 0;
    }
    qint64 first = std::numeric_limits<qint64>::max();
    for (const Clip &clip : m_state.clips)
        if (m_selection.contains(clip.id))
            first = qMin(first, clip.start);
    // A copy of the selected clips on the same tracks in a sequence of
    // their own; the open sequence keeps them, unlike Nest.
    SequenceEntry sub;
    sub.id = m_nextSequence++;
    int count = 1;
    for (const SequenceEntry &entry : m_sequences)
        if (entry.name.startsWith(activeName() + tr("_Sub_")))
            ++count;
    sub.name = activeName() + tr("_Sub_") + QString("%1").arg(count, 2, 10, QChar('0'));
    sub.state = TimelineState::makeDefault(0, 0);
    for (const Track &track : m_state.tracks) {
        Track fresh = track;
        fresh.height = 0;
        fresh.volumeAuto = Param();
        fresh.panAuto = Param();
        sub.state.tracks.append(fresh);
    }
    sub.state.setFormat(m_state.width, m_state.height, m_state.fpsNum, m_state.fpsDen);
    sub.state.dropFrame = m_state.dropFrame;
    sub.state.nextId = m_state.nextId;
    sub.state.nextLink = m_state.nextLink;
    for (const Clip &clip : m_state.clips)
        if (m_selection.contains(clip.id)) {
            Clip copy = clip;
            copy.start -= first;
            sub.state.clips.append(copy);
        }
    QVector<SequenceEntry> next = library();
    next.append(sub);
    editLibrary(tr("Make Subsequence"), next, m_active);
    emit message(tr("Made %1").arg(sub.name));
    return sub.id;
}

qint64 Timeline::reverseMatchFrame(const QString &path, qint64 sourceFrame) const
{
    // The sequence frame showing that source frame: the targeted video
    // track first, then any track, earliest use first.
    const Clip *best = nullptr;
    for (const Clip &clip : m_state.clips) {
        if (clip.path != path || clip.kind != "media")
            continue;
        const double offset = (sourceFrame - clip.in) / clip.speed;
        if (offset < 0 || offset >= clip.duration)
            continue;
        const bool targeted = clip.track == m_videoTarget || clip.track == m_audioTarget;
        const bool bestTargeted = best && (best->track == m_videoTarget || best->track == m_audioTarget);
        if (!best || (targeted && !bestTargeted) || (targeted == bestTargeted && clip.start < best->start))
            best = &clip;
    }
    if (!best)
        return -1;
    const double offset = (sourceFrame - best->in) / best->speed;
    return best->reverse ? best->end() - 1 - qint64(offset) : best->start + qint64(offset);
}

// ---- Properties ---------------------------------------------------------------------

QString Timeline::formatText() const
{
    const double rate = m_state.fps();
    return QString("%1 × %2 · %3 fps")
        .arg(m_state.width)
        .arg(m_state.height)
        .arg(rate, 0, 'f', std::abs(rate - std::round(rate)) < 0.001 ? 0 : 2);
}


// How much an insert chain delays its track (enabled effects only), in ms,
// for the mixer to show.
static double chainLatencyMs(const QVector<Effect> &chain, int rate)
{
    int samples = 0;
    for (const Effect &e : chain)
        if (e.enabled && !e.type.isEmpty())
            samples += audiorack::latency(e, 0, rate);
    return samples * 1000.0 / rate;
}

QVariantList Timeline::tracks() const
{
    QVariantList list;
    for (const int track : m_state.displayOrder()) {
        const Track &t = m_state.tracks[track];
        list.append(QVariantMap{{"index", track}, {"kind", m_state.tracks[track].kind}, {"name", m_state.trackName(track)}, {"label", m_state.trackLabel(track)},
                                {"video", t.video}, {"hidden", t.hidden}, {"muted", t.muted}, {"solo", t.solo},
                                {"locked", t.locked}, {"volume", t.volume}, {"pan", t.pan}, {"height", t.height},
                                {"surroundY", t.surroundY}, {"center", t.center}, {"lfe", t.lfe},
                                {"routes", [&t] { QVariantList r; for (int v : t.routes) r.append(v); return r; }()},
                                {"syncLock", t.syncLock}, {"keyframes", t.keyframes}, {"empty", [&] {
                                     for (const Clip &clip : m_state.clips)
                                         if (clip.track == track)
                                             return false;
                                     return true;
                                 }()},
                                {"automation", t.automation}, {"output", t.output}, {"effectCount", int(t.effects.size())},
                                {"safe", t.safe}, {"frozen", !t.frozen.isEmpty()},
                                {"effectNames", [&t] {
                                     QStringList names;
                                     for (const Effect &e : t.effects)
                                         names.append(effects::find(e.type) ? effects::find(e.type)->name : e.type);
                                     return names;
                                 }()},
                                {"effectsOn", [&t] {
                                     QVariantList on;
                                     for (const Effect &e : t.effects)
                                         on.append(e.enabled);
                                     return on;
                                 }()},
                                {"fxLatencyMs", chainLatencyMs(t.effects, m_state.sampleRate())}});
    }
    return list;
}

QVariantList Timeline::captions() const
{
    QVariantList list;
    // Over the track's standard (too many characters on a line, or lines):
    // flagged for the Text panel.
    const CaptionFormat limits = m_state.activeCaptionTrack >= 0 && m_state.activeCaptionTrack < m_state.captionTracks.size()
                                     ? captionFormat(m_state.captionTracks[m_state.activeCaptionTrack].format) : CaptionFormat();
    for (const Caption &c : m_state.captions)
        if (c.track == m_state.activeCaptionTrack) {
            const QStringList lines = c.text.split('\n');
            bool over = limits.maxLines > 0 && lines.size() > limits.maxLines;
            for (const QString &line : lines)
                over |= limits.maxChars > 0 && line.size() > limits.maxChars;
            list.append(QVariantMap{{"id", c.id}, {"start", c.start}, {"duration", c.duration}, {"text", c.text},
                                    {"timecode", m_state.displayTime(c.start)}, {"endTimecode", m_state.displayTime(c.end())},
                                    {"style", c.style}, {"overLimit", over}});
        }
    return list;
}

void Timeline::setShowCaptions(bool on)
{
    if (on != m_state.showCaptions)
        edit(on ? tr("Show Captions") : tr("Hide Captions"), [&](TimelineState &state) { state.showCaptions = on; });
}

int Timeline::addCaption(qint64 start, qint64 duration, const QString &text)
{
    int id = 0;
    edit(tr("Add Caption"), [&](TimelineState &state) { id = state.addCaption(start, duration, text); });
    return id;
}

bool Timeline::setCaption(int id, qint64 start, qint64 duration, const QString &text)
{
    return edit(tr("Edit Caption"), [&](TimelineState &state) { state.setCaption(id, start, duration, text); },
                QString("caption:%1").arg(id));
}

bool Timeline::removeCaption(int id)
{
    return edit(tr("Delete Caption"), [&](TimelineState &state) { state.removeCaption(id); });
}

std::function<QString(const QString &)> &Timeline::captionSource()
{
    static std::function<QString(const QString &)> source;
    return source;
}

std::function<QString(const QString &)> &Timeline::captionKindSource()
{
    static std::function<QString(const QString &)> source;
    return source;
}

int Timeline::addClipCaptions(int id, const QString &srt, const QString &kind)
{
    const Clip *clip = m_state.find(id);
    if (!clip || srt.isEmpty() || clip->speed != 1 || clip->reverse)
        return 0;
    const qint64 shift = clip->start - clip->in, from = clip->in, to = clip->in + clip->duration;
    int count = 0;
    edit(tr("Include Captions"), [&](TimelineState &state) {
        // Closed captions go on a track of their standard, made if need be.
        if (kind == "cea608" || kind == "cea708") {
            int index = -1;
            for (int i = 0; i < state.captionTracks.size() && index < 0; ++i)
                if (state.captionTracks[i].format == kind)
                    index = i;
            if (index < 0) {
                const bool unused = state.captionTracks.size() == 1 && state.captionTracks[0].format == "subtitle"
                                    && std::none_of(state.captions.begin(), state.captions.end(), [](const Caption &c) { return c.track == 0; });
                CaptionTrack track{kind == "cea608" ? QStringLiteral("CEA-608 CC1") : QStringLiteral("CEA-708 Service 1"), 0};
                track.format = kind;
                track.stream = captionFormat(kind).streams.value(0);
                if (unused) {
                    state.captionTracks[0] = track;
                    index = 0;
                } else {
                    state.captionTracks.append(track);
                    index = int(state.captionTracks.size()) - 1;
                }
            }
            state.activeCaptionTrack = index;
        }
        count = state.addSrt(srt, shift, from, to);
    });
    return count;
}

int Timeline::importSrt(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        emit message(tr("Couldn't read %1.").arg(QFileInfo(path).fileName()));
        return 0;
    }
    const QByteArray data = file.readAll();
    // SubRip goes straight in; every other caption format is read to cues
    // and goes in the same way.
    const QString format = captionimport::detect(path, data);
    QString text;
    if (format == "srt") {
        text = QString::fromUtf8(data);
    } else if (!format.isEmpty()) {
        const QVector<captionexport::Cue> cues = captionimport::read(data, format);
        if (!cues.isEmpty())
            text = QString::fromUtf8(captionexport::write("srt", cues, m_state.fps(), false));
    }
    int count = 0;
    if (!text.isEmpty())
        edit(tr("Import Captions"), [&](TimelineState &state) { count = state.addSrt(text); });
    emit message(count ? tr("Imported %n caption(s).", "", count) : tr("%1 has no captions this can read.").arg(QFileInfo(path).fileName()));
    return count;
}

bool Timeline::exportSrt(const QString &path) const
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(m_state.toSrt().toUtf8());
    return file.commit();
}

int Timeline::importInterchange(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        emit message(tr("Couldn't open %1.").arg(QFileInfo(path).fileName()));
        return 0;
    }
    const QByteArray bytes = file.readAll();
    const bool aaf = bytes.startsWith(QByteArray::fromHex("d0cf11e0a1b11ae1"));
    const bool xml = !aaf && bytes.trimmed().startsWith('<');
    interchange::Imported imported = aaf ? avidexport::parseAaf(bytes)
                                   : xml ? interchange::parseFcpXml(bytes)
                                         : interchange::parseEdl(QString::fromUtf8(bytes), m_state.fps());
    if (!imported.error.isEmpty()) {
        emit message(imported.error);
        return 0;
    }
    // Where each clip's media is: the named file, else the project's media
    // with that clip name (or reel name, or file name).
    QHash<QString, QString> byName;
    if (m_pool)
        for (const QString &p : m_pool->paths()) {
            const QFileInfo info(p);
            byName.insert(info.fileName().toLower(), p);
            byName.insert(info.completeBaseName().toLower(), p);
            if (const MediaInfo *media = m_pool->info(p))
                byName.insert(media->name.toLower(), p);
        }
    auto resolve = [&](const interchange::Placement &p) -> QString {
        if (!p.path.isEmpty() && QFileInfo::exists(p.path))
            return p.path;
        for (const QString &key : {QFileInfo(p.path).fileName(), p.name, QFileInfo(p.name).completeBaseName(), p.reel})
            if (!key.isEmpty() && byName.contains(key.toLower()))
                return byName.value(key.toLower());
        return {};
    };
    // The sequence's format: the list's own rate when it gives one, else
    // (an EDL) the open sequence's, or the first picture's media when
    // nothing has set one yet, the list read again at that rate.
    MediaInfo picture;
    for (const interchange::Placement &p : imported.clips) {
        const QString media = p.video ? resolve(p) : QString();
        if (media.isEmpty())
            continue;
        const MediaInfo *known = m_pool ? m_pool->info(media) : nullptr;
        picture = known ? *known : MediaInfo::probe(media);
        if (picture.valid && picture.hasVideo)
            break;
        picture = {};
    }
    int fpsNum = m_state.fpsNum, fpsDen = m_state.fpsDen;
    if (imported.fps > 0) {
        const bool whole = std::abs(imported.fps - std::round(imported.fps)) < 1e-3;
        fpsNum = whole ? int(std::lround(imported.fps)) : int(std::lround(std::ceil(imported.fps) * 1000));
        fpsDen = whole ? 1 : 1001;
    } else if (!m_state.formatSet && picture.valid) {
        TimelineState probe = TimelineState::makeDefault();
        probe.adoptFormat(picture);
        if (probe.fpsNum * qint64(fpsDen) != qint64(fpsNum) * probe.fpsDen) {
            fpsNum = probe.fpsNum;
            fpsDen = probe.fpsDen;
            imported = interchange::parseEdl(QString::fromUtf8(bytes), double(fpsNum) / fpsDen);
        }
    }
    int videoTracks = 1, audioTracks = 1;
    for (const interchange::Placement &p : imported.clips)
        (p.video ? videoTracks : audioTracks) = qMax(p.video ? videoTracks : audioTracks, p.track);
    SequenceEntry entry;
    entry.id = m_nextSequence++;
    entry.name = (imported.title.isEmpty() ? QFileInfo(path).completeBaseName() : imported.title).left(80);
    entry.state = TimelineState::makeDefault(qBound(1, qMax(3, videoTracks), 32), qBound(1, qMax(3, audioTracks), 32));
    entry.state.setFormat(!m_state.formatSet && picture.valid ? picture.width : m_state.width,
                          !m_state.formatSet && picture.valid ? picture.height : m_state.height, fpsNum, fpsDen);
    TimelineState &state = entry.state;
    int placed = 0;
    QStringList missing;
    for (const interchange::Placement &p : imported.clips) {
        const QString media = resolve(p);
        if (media.isEmpty()) {
            missing.append(p.name.isEmpty() ? p.reel : p.name);
            continue;
        }
        if (m_pool && !m_pool->info(media))
            m_pool->addNow(media);
        const MediaInfo *known = m_pool ? m_pool->info(media) : nullptr;
        const MediaInfo info = known ? *known : MediaInfo::probe(media);
        if (!info.valid || (p.video && !info.hasVideo) || (!p.video && !info.hasAudio)) {
            missing.append(QFileInfo(media).fileName());
            continue;
        }
        qint64 sourceIn = p.sourceIn;
        // EDL source times count from the file's own start timecode (an
        // AAF's from the file's start).
        if (!aaf && !info.startTimecode.isEmpty()) {
            const qint64 origin = interchange::timecodeFrames(info.startTimecode, state.fps());
            if (origin > 0 && sourceIn >= origin)
                sourceIn -= origin;
        }
        // No timecode of its own but read as one starting at an hour (as
        // most lists are): the hours go.
        const qint64 mediaFrames = state.usToFrames(info.durationUs);
        const qint64 hour = qint64(std::llround(state.fps())) * 3600;
        if (mediaFrames > 0 && sourceIn >= mediaFrames && hour > 0)
            sourceIn %= hour;
        const qint64 length = p.recordOut - p.recordIn;
        const qint64 inUs = state.framesToUs(qMax<qint64>(0, sourceIn));
        // Half a frame over, so rounding back to frames keeps the length.
        const qint64 outUs = state.framesToUs(qMax<qint64>(0, sourceIn) + qint64(std::llround(length * p.speed))) + state.framesToUs(1) / 2;
        const int track = state.trackOfKind(p.video, p.track);
        if (track < 0)
            continue;
        const QList<int> ids = state.place(info, inUs, outUs, p.recordIn, p.video ? track : -1, p.video ? -1 : track, false,
                                           p.video, !p.video);
        if (ids.isEmpty())
            continue;
        if (std::abs(p.speed - 1) > 1e-6)
            state.setSpeed(ids, p.speed, false, false);
        for (const int id : ids)
            if (Clip *clip = state.find(id)) {
                clip->link = 0;
                if (p.transIn > 0)
                    clip->transIn = qMin(p.transIn, clip->duration);
            }
        ++placed;
    }
    for (const Marker &marker : imported.markers) {
        if (state.markerAt(marker.frame) >= 0)
            continue;
        state.markers.append(marker);
    }
    if (!imported.markers.isEmpty()) {
        std::sort(state.markers.begin(), state.markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
        state.assignMarkerIds();
    }
    if (placed == 0) {
        emit message(tr("None of the clips in %1 were found among the project's media.").arg(QFileInfo(path).fileName()));
        return 0;
    }
    QVector<SequenceEntry> next = library();
    next.append(entry);
    m_open.append(entry.id);
    editLibrary(tr("Import %1").arg(aaf ? "AAF" : xml ? "XML" : "EDL"), next, entry.id);
    missing.removeDuplicates();
    emit message(missing.isEmpty() ? tr("Imported %n clip(s) into “%1”.", "", placed).arg(entry.name)
                                   : tr("Imported %n clip(s) into “%1”; not found: %2.", "", placed).arg(entry.name, missing.mid(0, 8).join(", ")));
    return entry.id;
}

bool Timeline::exportInterchange(const QString &kind, const QString &path) const
{
    QString text;
    QByteArray bytes;
    if (kind == "edl") {
        text = interchange::edl(activeName(), m_state, m_videoTarget);
    } else if (kind == "xml") {
        QHash<int, QString> names;
        for (const SequenceEntry &entry : m_sequences)
            names.insert(entry.id, entry.name);
        text = interchange::fcpXml(scene(), m_active, names);
    } else if (kind == "ale") {
        text = avidexport::ale(m_state);
    } else if (kind == "aaf") {
        bytes = avidexport::aaf(activeName(), m_state);
    } else if (kind == "markers") {
        text = path.endsWith(".html", Qt::CaseInsensitive) || path.endsWith(".htm", Qt::CaseInsensitive)
                   ? interchange::markersHtml(activeName(), m_state)
                   : interchange::markersCsv(m_state);
    } else {
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(bytes.isEmpty() ? text.toUtf8() : bytes);
    return file.commit();
}

QVariantList Timeline::clipSummaries() const
{
    QVariantList out;
    out.reserve(m_state.clips.size());
    for (const Clip &clip : m_state.clips) {
        QStringList names;
        for (const Effect &effect : clip.effects)
            if (const EffectDef *def = effects::find(effect.type); def && !def->name.isEmpty())
                names.append(def->name);
        out.append(QVariantMap{{"id", clip.id}, {"name", clip.name.isEmpty() ? QFileInfo(clip.path).fileName() : clip.name},
                               {"start", clip.start}, {"track", clip.track}, {"video", clip.video}, {"kind", clip.kind},
                               {"effects", names}});
    }
    return out;
}

QVariantList Timeline::markers() const
{
    QVariantList list;
    for (const Marker &marker : m_state.markers)
        list.append(QVariantMap{{"id", marker.id}, {"frame", marker.frame}, {"duration", marker.duration}, {"name", marker.name},
                                {"comment", marker.comment}, {"color", marker.color},
                                {"type", marker.type.isEmpty() ? QStringLiteral("Comment") : marker.type},
                                {"url", marker.url}, {"target", marker.target},
                                {"timecode", m_state.displayTime(marker.frame)}});
    return list;
}

QVariantList Timeline::selection() const
{
    QVariantList list;
    for (const Clip &clip : m_state.clips)
        if (m_selection.contains(clip.id))
            list.append(clip.id);
    return list;
}

void Timeline::setLinkedSelection(bool on)
{
    if (m_linkedSelection == on)
        return;
    m_linkedSelection = on;
    emit selectionChanged();
}

QStringList Timeline::history() const
{
    QStringList list{tr("Open")};
    for (int i = 0; i < m_undo.count(); ++i)
        list.append(m_undo.text(i));
    return list;
}

QList<int> Timeline::idList(const QVariantList &ids) const
{
    QList<int> list;
    for (const QVariant &id : ids)
        if (m_state.find(id.toInt()))
            list.append(id.toInt());
    return list;
}

QList<int> Timeline::expand(const QList<int> &ids) const
{
    // Groups always travel together; links only while Linked Selection is on.
    QList<int> result = m_state.withGroups(ids);
    if (m_linkedSelection)
        result = m_state.withGroups(m_state.withLinked(result));
    return result;
}

void Timeline::fixTargets()
{
    const int oldVideo = m_videoTarget, oldAudio = m_audioTarget;
    if (!m_state.validTrack(m_videoTarget) || !m_state.tracks[m_videoTarget].video)
        m_videoTarget = m_state.trackOfKind(true, 1);
    if (!m_state.validTrack(m_audioTarget) || m_state.tracks[m_audioTarget].video)
        m_audioTarget = m_state.trackOfKind(false, 1);
    bool pruned = false;
    for (auto it = m_extraTargets.begin(); it != m_extraTargets.end();) {
        if (!m_state.validTrack(*it) || *it == m_videoTarget || *it == m_audioTarget) {
            it = m_extraTargets.erase(it);
            pruned = true;
        } else {
            ++it;
        }
    }
    if (pruned || oldVideo != m_videoTarget || oldAudio != m_audioTarget)
        emit targetsChanged();
}

void Timeline::setTarget(int track)
{
    if (!m_state.validTrack(track))
        return;
    m_extraTargets.remove(track);
    (m_state.tracks[track].video ? m_videoTarget : m_audioTarget) = track;
    (m_state.tracks[track].video ? m_videoTargeted : m_audioTargeted) = true;
    emit targetsChanged();
}

QList<int> Timeline::targetedTracks() const
{
    QList<int> out;
    for (const bool video : {true, false}) {
        const int primary = targetOf(video);
        if (primary < 0)
            continue;
        out.append(primary);
        QList<int> extra;
        for (const int track : m_extraTargets)
            if (m_state.validTrack(track) && m_state.tracks[track].video == video && track != primary)
                extra.append(track);
        std::sort(extra.begin(), extra.end());
        out += extra;
    }
    return out;
}

QVariantList Timeline::targetedTracksVariant() const
{
    QVariantList out;
    for (const int track : targetedTracks())
        out.append(track);
    return out;
}

bool Timeline::isTrackTargeted(int track) const
{
    if (!m_state.validTrack(track))
        return false;
    const bool video = m_state.tracks[track].video;
    const int primary = targetOf(video);
    return primary >= 0 && (track == primary || m_extraTargets.contains(track));
}

void Timeline::setTrackTargeted(int track, bool on)
{
    if (!m_state.validTrack(track) || isTrackTargeted(track) == on)
        return;
    const bool video = m_state.tracks[track].video;
    if (on) {
        if (targetOf(video) < 0)
            setTarget(track);
        else {
            m_extraTargets.insert(track);
            emit targetsChanged();
        }
        return;
    }
    if (m_extraTargets.remove(track)) {
        emit targetsChanged();
        return;
    }
    // The primary goes dark: another lit track of the kind takes over.
    for (const int other : targetedTracks()) {
        if (other != track && m_state.tracks[other].video == video) {
            setTarget(other);
            return;
        }
    }
    setTargeted(video, false);
}

void Timeline::setTargeted(bool video, bool on)
{
    bool &flag = video ? m_videoTargeted : m_audioTargeted;
    if (flag == on)
        return;
    flag = on;
    if (!on) {
        for (auto it = m_extraTargets.begin(); it != m_extraTargets.end();) {
            if (m_state.validTrack(*it) && m_state.tracks[*it].video == video)
                it = m_extraTargets.erase(it);
            else
                ++it;
        }
    }
    emit targetsChanged();
}

int Timeline::targetOf(bool video) const
{
    if (!(video ? m_videoTargeted : m_audioTargeted))
        return -1;
    return video ? m_videoTarget : m_audioTarget;
}

double Timeline::keyTime(const Clip &clip, qint64 frame) const
{
    return clip.sourceAt(double(qBound(clip.start, frame, clip.end() - 1)));
}

// ---- Editing ----------------------------------------------------------------------

QVariantList Timeline::placeSequenceClips(const TimelineState &source, qint64 frame, int track, bool insert, qint64 inUs,
                                          qint64 outUs, int streams)
{
    TimelineState copy = source;
    const qint64 from = inUs >= 0 ? copy.usToFrames(inUs) : 0;
    const qint64 to = outUs > 0 ? copy.usToFrames(outUs) : copy.duration();
    if (to <= from)
        return {};
    for (int t = 0; t < copy.tracks.size(); ++t) {
        copy.clearRange(t, to, std::numeric_limits<qint64>::max() / 4);
        if (from > 0)
            copy.clearRange(t, 0, from);
    }
    // Track numbers count from the targeted (or dropped-on) tracks.
    int videoBase = 1, audioBase = 1;
    if (m_state.validTrack(track)) {
        (m_state.tracks[track].video ? videoBase : audioBase) = m_state.trackNumber(track);
    } else {
        if (m_state.validTrack(m_videoTarget))
            videoBase = m_state.trackNumber(m_videoTarget);
        if (m_state.validTrack(m_audioTarget))
            audioBase = m_state.trackNumber(m_audioTarget);
    }
    QVector<Clip> clips;
    for (Clip clip : std::as_const(copy.clips)) {
        if ((clip.video && streams == 2) || (!clip.video && streams == 1))
            continue;
        if ((clip.video && !m_videoPatched && track < 0) || (!clip.video && !m_audioPatched && track < 0))
            continue;
        clip.start -= from;
        const int number = copy.trackNumber(clip.track) + (clip.video ? videoBase : audioBase) - 1;
        clip.track = number;          // a number for now; a track below
        clips.append(clip);
    }
    if (clips.isEmpty())
        return {};
    QList<int> ids;
    edit(insert ? tr("Insert Sequence Clips") : tr("Overwrite Sequence Clips"), [&](TimelineState &state) {
        // Tracks up to the highest number needed, then numbers to tracks.
        int needVideo = 0, needAudio = 0;
        for (const Clip &c : std::as_const(clips))
            (c.video ? needVideo : needAudio) = qMax(c.video ? needVideo : needAudio, c.track);
        int haveVideo = 0, haveAudio = 0;
        for (const Track &t : std::as_const(state.tracks))
            (t.video ? haveVideo : haveAudio)++;
        if (needVideo > haveVideo)
            state.addTracks(true, needVideo - haveVideo, 999);
        if (needAudio > haveAudio)
            state.addTracks(false, needAudio - haveAudio, 999);
        QVector<Clip> placed = clips;
        for (Clip &c : placed)
            c.track = state.trackOfKind(c.video, c.track);
        ids = state.paste(placed, frame, insert);
    });
    setSelection(QSet<int>(ids.begin(), ids.end()));
    QVariantList out;
    for (const int id : std::as_const(ids))
        out.append(id);
    return out;
}

QVariantList Timeline::dropEdit(const QString &zone, const QString &path, qint64 frame, qint64 inUs, qint64 outUs, int streams)
{
    if (zone == "insert" || zone == "overwrite")
        return placeMedia(path, frame, -1, zone == "insert", inUs, outUs, 0, streams);
    if (zone == "append")
        return placeMedia(path, m_state.duration(), -1, false, inUs, outUs, 0, streams);
    if (zone != "placeOnTop" && zone != "appendAbove")
        return {};
    // Which kind of track leads: the picture, unless there's none.
    const MediaInfo *info = path.startsWith("sequence://") || !m_pool ? nullptr : m_pool->info(path);
    const bool video = streams != 2 && (!info || info->hasVideo);
    const double fps = m_state.fps();
    qint64 length = 0;
    if (info && !info->isStill && info->durationUs > 0) {
        const qint64 a = inUs >= 0 ? inUs : 0, b = outUs > a ? outUs : info->durationUs;
        length = std::max<qint64>(1, std::llround((b - a) / 1e6 * fps));
    } else {
        const double still = m_pool ? m_pool->property("stillSeconds").toDouble() : 0;
        length = std::max<qint64>(1, std::llround((still > 0 ? still : 5) * fps));
    }
    int number = 0;
    qint64 at = frame;
    if (zone == "placeOnTop") {
        // Above every clip of that kind overlapping where it would go.
        int highest = 0;
        for (const Clip &clip : std::as_const(m_state.clips))
            if (clip.video == video && clip.start < frame + length && clip.end() > frame)
                highest = std::max(highest, m_state.trackNumber(clip.track));
        number = highest > 0 ? highest + 1 : m_state.trackNumber(video ? m_videoTarget : m_audioTarget);
    } else {
        // After the topmost clip under the playhead, one track up.
        const Clip *top = nullptr;
        for (const Clip &clip : std::as_const(m_state.clips))
            if (clip.video == video && clip.start <= frame && clip.end() > frame
                && (!top || m_state.trackNumber(clip.track) > m_state.trackNumber(top->track)))
                top = &clip;
        if (!top)
            return placeMedia(path, m_state.duration(), -1, false, inUs, outUs, 0, streams);
        number = m_state.trackNumber(top->track) + 1;
        at = top->end();
    }
    number = std::max(1, number);
    // Short of tracks: add them, in the same undo step as the edit.
    beginGesture();
    int have = 0;
    for (const Track &t : std::as_const(m_state.tracks))
        have += t.video == video;
    if (have < number)
        edit(tr("Add Tracks"), [&](TimelineState &state) { state.addTracks(video, number - have, 999); });
    const QVariantList placed = placeMedia(path, at, m_state.trackOfKind(video, number), false, inUs, outUs, 0, streams);
    endGesture();
    return placed;
}

QVariantList Timeline::placeMedia(const QString &path, qint64 frame, int track, bool insert, qint64 inUs, qint64 outUs,
                                  qint64 fitLength, int streams)
{
    MediaInfo info;
    if (path.startsWith("sequence://")) {
        const int id = path.mid(11).toInt();
        const int index = entryIndex(id);
        if (index < 0)
            return {};
        // A sequence can't contain itself, directly or through another.
        std::function<bool(int, int)> contains = [&](int outer, int target) {
            if (outer == target)
                return true;
            const int i = entryIndex(outer);
            if (i < 0)
                return false;
            const TimelineState &state = outer == m_active ? m_state : m_sequences[i].state;
            for (const Clip &clip : state.clips)
                if (clip.kind == "sequence" && contains(clip.sequenceId, target))
                    return true;
            return false;
        };
        if (contains(id, m_active)) {
            emit message(tr("A sequence can't be nested inside itself."));
            return {};
        }
        SequenceEntry entry = m_sequences[index];
        if (id == m_active)
            entry.state = m_state;
        // "Insert and overwrite sequences as nests or individual clips" off:
        // the sequence's own clips (in its marked range) come in, each on the
        // track of its number counted from the target.
        if (!m_nestSequences && fitLength == 0 && id != m_active)
            return placeSequenceClips(entry.state, frame, track, insert, inUs, outUs, streams);
        info = sequenceMedia(entry);
    } else {
        const MediaInfo *found = m_pool ? m_pool->info(path) : nullptr;
        if (!found || !found->valid) {
            emit message(tr("%1 can't be placed: it isn't imported or can't be read.").arg(path));
            return {};
        }
        info = *found;
    }
    // Default Audio Tracks: stereo, 5.1 or other multichannel media as a
    // mono clip per channel, each on its own track. Clips about to break
    // out go on the target like stereo, so no 5.1 track is made for them.
    // Modify > Audio Channels on the media wins over the preference.
    const int sourceChannels = info.channels;
    const int format = m_pool && !path.startsWith("sequence://") ? m_pool->audioFormat(path) : -1;
    bool breakout = sourceChannels == 2 ? m_prefs.stereoAsMono
                  : sourceChannels == 6 ? m_prefs.surroundAsMono
                  : sourceChannels > 2 && (m_prefs.multiAsMono || m_prefs.multiAsStereo);
    bool pairs = sourceChannels > 2 && sourceChannels != 6 && m_prefs.multiAsStereo && !m_prefs.multiAsMono;
    bool monoStereo = sourceChannels == 1 && m_prefs.monoAsStereo;
    // 5.1: the first six channels as one 5.1 clip, on a 5.1 track.
    const bool surround = format == 4 && sourceChannels >= 6;
    if (format >= 0) {
        breakout = sourceChannels > 1 && (format == 1 || (format == 2 && sourceChannels > 2));
        pairs = format == 2 && sourceChannels > 2;
        monoStereo = sourceChannels == 1 && format == 3;
    }
    if (surround)
        info.channels = 6;
    if (breakout && info.channels > 2)
        info.channels = 2;
    // Mono media as Stereo: a stereo clip, the one channel on both sides,
    // that goes on stereo tracks.
    if (monoStereo)
        info.channels = 2;
    const double stillSeconds = m_pool ? m_pool->property("stillSeconds").toDouble() : 0;
    // Speed/Duration set on the master clip: placed like Fit to Fill, over
    // the marked source at that speed.
    bool masterReverse = false;
    if (m_pool && !path.startsWith("sequence://") && fitLength <= 0 && !info.isStill && info.durationUs > 0) {
        const double speed = m_pool->masterSpeed(path);
        masterReverse = m_pool->masterReverse(path);
        if (std::abs(speed - 1) > 1e-9 || masterReverse) {
            if (inUs < 0)
                inUs = 0;
            if (outUs <= inUs)
                outUs = info.durationUs;
            const qint64 natural = m_state.usToFrames(outUs) - m_state.usToFrames(inUs);
            fitLength = std::max<qint64>(1, qint64(std::llround(natural / speed)));
        }
    }
    const bool wasEmpty = m_state.clips.isEmpty();
    QList<int> ids;
    // Set to Frame Size: the scale that fits the media in the frame, put on
    // the clip's Motion > Scale with the renderer's own fitting off.
    const QSizeF display = path.startsWith("sequence://") ? QSizeF() : QSizeF(MediaInfo::knownDisplaySize(path));
    const auto setToFrame = [&](TimelineState &state, const QList<int> &placed) {
        if (!m_prefs.setToFrame || !info.hasVideo || display.isEmpty() || state.width <= 0 || state.height <= 0)
            return;
        const double fit = std::min(state.width / display.width(), state.height / display.height());
        for (const int id : placed)
            if (Clip *clip = state.find(id); clip && clip->video) {
                clip->fit = 0;
                if (Effect *motion = clip->effect("motion"))
                    motion->params["scale"].value = std::round(fit * 1000) / 10;
            }
    };
    const auto markSurround = [&](TimelineState &state, const QList<int> &placed) {
        if (!surround)
            return;
        for (const int id : placed)
            if (Clip *clip = state.find(id); clip && !clip->video) {
                clip->channels = Clip::Surround51;
                clip->sourceChannels = sourceChannels;
            }
    };
    edit(insert ? tr("Insert %1").arg(info.name) : tr("Overwrite %1").arg(info.name), [&](TimelineState &state) {
        int video = m_videoTarget, audio = m_audioTarget;
        if (state.validTrack(track)) {
            const bool onVideo = state.tracks[track].video;
            const int number = state.trackNumber(track);
            // Dropped on V3 with sound but there's no A3: add the tracks
            // up to it, as Premiere does with the preference on.
            if (m_prefs.autoTracks && (onVideo ? info.hasAudio : info.hasVideo)) {
                int have = 0;
                for (const Track &t : std::as_const(state.tracks))
                    have += t.video != onVideo;
                if (have < number)
                    state.addTracks(!onVideo, number - have, 999);
            }
            const int at = state.trackOfKind(onVideo, number);
            (onVideo ? video : audio) = at;
            (onVideo ? audio : video) = state.trackOfKind(!onVideo, number);
        }
        const bool wantVideo = (track >= 0 || m_videoPatched) && streams != 2;
        const bool wantAudio = (track >= 0 || m_audioPatched) && streams != 1;
        if (fitLength > 0 && inUs >= 0 && outUs > inUs && !info.isStill) {
            // Fit to Fill: make room for exactly fitLength frames, place no
            // more than that, then stretch the clip over the marked source.
            const qint64 natural = state.usToFrames(outUs) - state.usToFrames(inUs);
            const QSet<int> receivers{wantVideo ? video : -1, wantAudio ? audio : -1};
            if (insert)
                state.openGap(frame, fitLength, receivers);
            else
                for (const int t : receivers)
                    if (state.validTrack(t) && state.editable(t))
                        state.clearRange(t, frame, frame + fitLength);
            const qint64 placeOut = natural > fitLength ? state.framesToUs(state.usToFrames(inUs) + fitLength) : outUs;
            ids = state.place(info, inUs, placeOut, frame, video, audio, false, wantVideo, wantAudio, 5);
            for (const int id : std::as_const(ids))
                if (Clip *clip = state.find(id)) {
                    clip->speed = double(natural) / double(fitLength);
                    clip->duration = fitLength;
                    clip->reverse = masterReverse;
                }
            setToFrame(state, ids);
            markSurround(state, ids);
            return;
        }
        ids = state.place(info, inUs, outUs, frame, video, audio, insert, wantVideo, wantAudio, stillSeconds > 0 ? stillSeconds : 5);
        setToFrame(state, ids);
        markSurround(state, ids);
    });
    if (ids.isEmpty()) {
        emit message(tr("Nothing was placed: the target tracks are locked."));
        return {};
    }
    if (wasEmpty && m_prefs.mismatchWarning && m_state.formatSet && info.hasVideo && !info.isStill && info.width > 0
        && (info.width != m_state.width || info.height != m_state.height
            || (info.fpsNum > 0 && qint64(info.fpsNum) * m_state.fpsDen != qint64(m_state.fpsNum) * info.fpsDen)))
        emit clipMismatch(info.name, info.width, info.height, info.fpsNum, info.fpsDen);
    if (breakout)
        for (const int id : std::as_const(ids))
            if (!clipIsVideo(id)) {
                if (pairs)
                    breakoutToStereoPairs(id, sourceChannels);
                else
                    breakoutToMono(id, sourceChannels);
            }
    // The file's own captions (read on import) come along under the clip.
    if (captionSource() && !path.startsWith("sequence://")) {
        const QString srt = captionSource()(path);
        const QString kind = captionKindSource() ? captionKindSource()(path) : QString();
        if (!srt.isEmpty())
            for (const int id : std::as_const(ids))
                if (clipIsVideo(id) || !info.hasVideo) {
                    addClipCaptions(id, srt, kind);
                    break;
                }
    }
    setSelection(QSet<int>(ids.begin(), ids.end()));
    QVariantList result;
    for (const int id : ids)
        result.append(id);
    return result;
}

QVariantList Timeline::placePunchIn(const QString &path, int track, qint64 takeFrame, qint64 in, qint64 out, double takeSeconds)
{
    if (takeSeconds >= 0)
        out = std::min(out, takeFrame + qint64(std::floor(takeSeconds * m_state.fps() + 1e-6)));
    if (out <= in) {
        QFile::remove(path);
        emit message(tr("The punch-in stopped before the In point; nothing was recorded."));
        return {};
    }
    if (takeFrame > in || !m_state.validTrack(track) || m_state.tracks[track].video || !m_pool || !m_pool->addNow(path))
        return {};
    // The take's first sample is at takeFrame, so In is (in - takeFrame)
    // frames into the file; the handles either side stay in the media.
    const qint64 inUs = m_state.framesToUs(in - takeFrame), outUs = m_state.framesToUs(out - takeFrame);
    return placeMedia(path, in, track, false, inUs, outUs, 0, 2);
}

int Timeline::addTitle(qint64 frame, const QString &text, qint64 frames)
{
    int id = 0;
    const qint64 length = frames > 0 ? frames : std::llround(5 * m_state.fps());
    // The highest empty video track at the playhead, so titles land on top.
    int track = -1;
    for (int t = m_state.tracks.size() - 1; t >= 0; --t)
        if (m_state.tracks[t].video && m_state.editable(t)) {
            bool free = true;
            for (const Clip &clip : m_state.clips)
                if (clip.track == t && clip.start < frame + length && clip.end() > frame)
                    free = false;
            if (free) {
                track = t;
                break;
            }
        }
    if (track < 0)
        track = m_videoTarget;
    edit(tr("New Title"), [&](TimelineState &state) { id = state.placeTitle(frame, track, length, text); });
    if (id)
        setSelection({id});
    return id;
}

bool Timeline::setItemSettings(int id, const QVariantMap &item)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind == "media")
        return false;
    const QVariantMap plain = QJsonObject::fromVariantMap(item).toVariantMap();
    return edit(tr("Edit Item"), [&](TimelineState &state) {
        for (const int member : state.withLinked({id}))
            if (Clip *c = state.find(member))
                for (auto it = plain.begin(); it != plain.end(); ++it)
                    c->item.insert(it.key(), it.value());
    });
}

QVariantList Timeline::addSynthetic(const QString &kind, qint64 frame, qint64 frames, const QVariantMap &item)
{
    QList<int> ids;
    const QVariantMap plain = QJsonObject::fromVariantMap(item).toVariantMap();
    edit(tr("New Item"), [&](TimelineState &state) { ids = state.placeSynthetic(kind, frame, m_videoTarget, m_audioTarget, frames, plain); });
    setSelection(QSet<int>(ids.begin(), ids.end()));
    QVariantList list;
    for (const int id : ids)
        list.append(id);
    return list;
}

bool Timeline::slideClip(int id, qint64 delta)
{
    return edit(tr("Slide"), [&](TimelineState &state) {
        for (const int member : state.withLinked({id}))
            state.slide(member, delta);
    });
}

bool Timeline::rateStretch(int id, bool head, qint64 delta)
{
    return edit(tr("Rate Stretch"), [&](TimelineState &state) { state.rateStretch(id, head, delta); });
}

bool Timeline::setAudioLevel(const QVariantList &ids, double db, bool relative)
{
    const QList<int> list = expand(idList(ids));
    return edit(tr("Audio Gain"), [&](TimelineState &state) { state.setLevel(list, db, relative); });
}

double Timeline::peakDb(int id) const
{
    // Normalize needs the loudest sample the clip plays: decode its range
    // at a low rate, which keeps peaks close and is fast.
    const Clip *clip = m_state.find(id);
    if (!clip || clip->video || clip->kind != "media")
        return -96;
    constexpr int rate = 16000;
    AudioDecoder decoder(clip->path, rate);
    if (!decoder.isOpen())
        return -96;
    const qint64 first = qint64(m_state.framesToUs(clip->in) * rate / 1e6);
    const qint64 count = qint64(m_state.framesToUs(qint64(std::ceil(clip->duration * clip->speed))) * rate / 1e6);
    std::vector<float> buffer(8192 * 2);
    float peak = 0;
    for (qint64 at = first; at < first + count; at += 8192) {
        const int n = int(qMin<qint64>(8192, first + count - at));
        decoder.read(at, n, buffer.data());
        for (int i = 0; i < n * 2; ++i)
            peak = qMax(peak, std::abs(buffer[i]));
    }
    return peak <= 1e-6 ? -96 : 20 * std::log10(peak);
}

namespace {
// The master Amplify that Audio Gain on a master clip keeps.
int masterGainIndex(const QVector<Effect> &list)
{
    for (int i = 0; i < list.size(); ++i)
        if (list[i].type == "gain" && list[i].strings.value("masterGain").toBool())
            return i;
    return -1;
}
}

bool Timeline::setMasterAudioGain(const QStringList &paths, double db, bool relative)
{
    if (paths.isEmpty() || !std::isfinite(db))
        return false;
    if (m_readOnly) {
        emit message(tr("The project is read-only: turn off Project > Project Read-Only to edit."));
        return false;
    }
    auto next = m_state.masterEffects;
    for (const QString &path : paths) {
        if (path.isEmpty())
            continue;
        QVector<Effect> list = next.value(path);
        const int at = masterGainIndex(list);
        const double before = at >= 0 ? list[at].params.value("gain").value : 0;
        const double value = std::clamp(relative ? before + db : db, -96.0, 30.0);
        if (std::abs(value) < 0.005) {
            if (at >= 0)
                list.removeAt(at);
        } else if (at >= 0) {
            list[at].params["gain"] = Param{value, {}};
        } else {
            Effect gain = effects::make("gain");
            gain.params["gain"] = Param{value, {}};
            gain.strings["masterGain"] = true;
            gain.strings["instanceName"] = tr("Audio Gain");
            list.prepend(gain);
        }
        if (list.isEmpty())
            next.remove(path);
        else
            next.insert(path, list);
    }
    if (next == m_state.masterEffects)
        return false;
    m_undo.push(new MasterCommand(this, m_state.masterEffects, next, tr("Audio Gain"), QString(), m_gesture));
    return true;
}

double Timeline::masterAudioGain(const QString &path) const
{
    const QVector<Effect> list = m_state.masterEffects.value(path);
    const int at = masterGainIndex(list);
    return at >= 0 ? list[at].params.value("gain").value : 0;
}

double Timeline::mediaPeakDb(const QString &path) const
{
    constexpr int rate = 16000;
    AudioDecoder decoder(path, rate);
    if (!decoder.isOpen())
        return -96;
    const qint64 count = qint64(MediaInfo::probe(path).durationUs * rate / 1000000);
    std::vector<float> buffer(8192 * 2);
    float peak = 0;
    for (qint64 at = 0; at < count; at += 8192) {
        const int n = int(qMin<qint64>(8192, count - at));
        decoder.read(at, n, buffer.data());
        for (int i = 0; i < n * 2; ++i)
            peak = qMax(peak, std::abs(buffer[i]));
    }
    return peak <= 1e-6 ? -96 : 20 * std::log10(peak);
}

bool Timeline::moveClips(const QVariantList &ids, qint64 frames, int rows)
{
    const QList<int> list = idList(ids);
    return edit(tr("Move"), [&](TimelineState &state) { state.move(list, frames, rows); });
}

bool Timeline::duplicateClips(const QVariantList &ids, qint64 frames, int rows)
{
    const QList<int> list = expand(idList(ids)); // with links and groups, as a drag takes them
    if (list.isEmpty() || (frames == 0 && rows == 0))
        return false;
    QList<int> copies;
    const bool ok = edit(tr("Duplicate"), [&](TimelineState &state) {
        // Copies keep their links among themselves, under new link ids,
        // then move as the drag says, overwriting what's there.
        QHash<int, int> links;
        QVector<Clip> made;
        for (const int id : list) {
            const Clip *clip = state.find(id);
            if (!clip)
                continue;
            Clip copy = *clip;
            copy.id = state.nextId++;
            if (copy.link) {
                auto it = links.find(copy.link);
                if (it == links.end())
                    it = links.insert(copy.link, state.nextLink++);
                copy.link = it.value();
            }
            made.append(copy);
            copies.append(copy.id);
        }
        state.clips += made;
        state.move(copies, frames, rows);
    });
    if (ok) {
        m_selection = QSet<int>(copies.begin(), copies.end());
        emit selectionChanged();
    }
    return ok;
}

bool Timeline::rearrangeClips(const QVariantList &ids, qint64 frames, int rows)
{
    const QList<int> list = expand(idList(ids));
    if (list.isEmpty() || (frames == 0 && rows == 0))
        return false;
    QList<int> placed;
    const bool ok = edit(tr("Rearrange"), [&](TimelineState &state) {
        const Clip *primary = state.find(list.first());
        if (!primary)
            return;
        const bool kind = primary->video;
        const QVector<int> order = state.displayOrder();
        QVector<int> kindRows;
        for (int row = 0; row < order.size(); ++row)
            if (state.tracks[order[row]].video == kind)
                kindRows.append(row);
        qint64 earliest = std::numeric_limits<qint64>::max(), latest = 0;
        QVector<Clip> source;
        QSet<int> fromTracks;
        for (const int id : list)
            if (const Clip *clip = state.find(id)) {
                if (!state.editable(clip->track))
                    return;
                earliest = qMin(earliest, clip->start);
                latest = qMax(latest, clip->end());
                fromTracks.insert(clip->track);
                source.append(*clip);
            }
        if (source.isEmpty())
            return;
        qint64 at = qMax<qint64>(0, earliest + frames);
        for (Clip &clip : source) {
            if (clip.video == kind && rows != 0 && !kindRows.isEmpty()) {
                const int row = order.indexOf(clip.track);
                const int target = qBound(kindRows.first(), row + rows, kindRows.last());
                clip.track = order[target];
            }
            clip.start -= earliest;
        }
        // Extract: the clips go and what followed them on their tracks
        // closes up, unless something else sits in the gap.
        state.clips.removeIf([&](const Clip &clip) { return list.contains(clip.id); });
        const qint64 gap = latest - earliest;
        bool closed = true;
        for (const int track : fromTracks)
            for (const Clip &clip : state.clips)
                if (clip.track == track && clip.start < latest && clip.end() > earliest)
                    closed = false;
        if (closed) {
            for (Clip &clip : state.clips)
                if (fromTracks.contains(clip.track) && clip.start >= latest)
                    clip.start -= gap;
            // A drop past where they were moves up with what closed the gap.
            if (at >= latest)
                at -= gap;
            else if (at > earliest)
                at = earliest;
        }
        placed = state.paste(source, at, true);
    });
    if (ok && !placed.isEmpty()) {
        m_selection = QSet<int>(placed.begin(), placed.end());
        emit selectionChanged();
    }
    return ok;
}

bool Timeline::insertMoveClips(const QVariantList &ids, qint64 frames, int rows, bool copy)
{
    const QList<int> list = expand(idList(ids));
    if (list.isEmpty())
        return false;
    QList<int> placed;
    const bool ok = edit(copy ? tr("Duplicate and Insert") : tr("Insert Move"), [&](TimelineState &state) {
        const Clip *primary = state.find(list.first());
        if (!primary)
            return;
        const bool kind = primary->video;
        const QVector<int> order = state.displayOrder();
        QVector<int> kindRows;
        for (int row = 0; row < order.size(); ++row)
            if (state.tracks[order[row]].video == kind)
                kindRows.append(row);
        qint64 earliest = std::numeric_limits<qint64>::max();
        QVector<Clip> source;
        for (const int id : list)
            if (const Clip *clip = state.find(id)) {
                earliest = qMin(earliest, clip->start);
                source.append(*clip);
            }
        if (source.isEmpty())
            return;
        const qint64 at = qMax<qint64>(0, earliest + frames);
        for (Clip &clip : source) {
            if (clip.video == kind && rows != 0 && !kindRows.isEmpty()) {
                const int row = order.indexOf(clip.track);
                const int target = qBound(kindRows.first(), row + rows, kindRows.last());
                clip.track = order[target];
            }
            clip.start -= earliest;
        }
        // The originals leave a gap where they were (a plain move); the
        // insert point opens up on the tracks they land on.
        if (!copy)
            state.clips.removeIf([&](const Clip &clip) { return list.contains(clip.id); });
        placed = state.paste(source, at, true);
    });
    if (ok && !placed.isEmpty()) {
        m_selection = QSet<int>(placed.begin(), placed.end());
        emit selectionChanged();
    }
    return ok;
}

bool Timeline::nudgeSelection(qint64 frames)
{
    const QList<int> list(m_selection.begin(), m_selection.end());
    return edit(tr("Nudge"), [&](TimelineState &state) { state.nudge(list, frames); });
}

bool Timeline::trimClip(int id, bool head, qint64 delta, bool ripple)
{
    return edit(ripple ? tr("Ripple Trim") : tr("Trim"), [&](TimelineState &state) {
        if (m_linkedSelection) {
            state.trim(id, head, delta, ripple);
            return;
        }
        const int link = state.find(id) ? state.find(id)->link : 0;
        if (Clip *clip = state.find(id))
            clip->link = 0;
        state.trim(id, head, delta, ripple);
        if (Clip *clip = state.find(id))
            clip->link = link;
    });
}

bool Timeline::trimAudioToSample(int id, bool head, double sourceSec)
{
    const Clip *clip = m_state.find(id);
    const double fps = m_state.fps();
    if (!clip || clip->video || clip->reverse || std::abs(clip->speed - 1) > 1e-9 || clip->remap() || sourceSec < 0 || fps <= 0
        || !m_state.editable(clip->track))
        return false;
    // The sequence frame (fractional) the sample plays at, and the frame
    // edge it falls in: within a 1/1000 frame of an edge counts as on it.
    const double at = double(clip->start) + (sourceSec * fps - double(clip->in));
    const qint64 edge = head ? qint64(std::floor(at + 1e-3)) : qint64(std::ceil(at - 1e-3));
    const qint64 delta = edge - (head ? clip->start : clip->end());
    const bool onEdge = std::abs(at - double(edge)) < 1e-3;
    if (head ? edge >= clip->end() : edge <= clip->start)
        return false;
    bool ok = true;
    const bool changed = edit(tr("Trim to Sample"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (delta != 0) {
            const int link = c->link;
            c->link = 0;
            state.trim(id, head, delta, false);
            c = state.find(id);
            c->link = link;
            if ((head ? c->start : c->end()) != edge) {
                ok = false; // a neighbour or the media's end is in the way
                state = m_state;
                return;
            }
        }
        (head ? c->headSec : c->tailSec) = onEdge ? -1 : sourceSec;
    });
    return changed && ok;
}

bool Timeline::rollEdit(int id, bool head, qint64 delta)
{
    return edit(tr("Rolling Edit"), [&](TimelineState &state) { state.roll(id, head, delta); });
}

bool Timeline::slipClips(const QVariantList &ids, qint64 delta)
{
    const QList<int> list = idList(ids);
    return edit(tr("Slip"), [&](TimelineState &state) { state.slip(list, delta); });
}

namespace {
// The linked partner a clip's out-of-sync badge measures against.
const Clip *syncPartner(const TimelineState &state, const Clip &clip)
{
    if (!clip.link || clip.holdAt >= 0)
        return nullptr;
    for (const Clip &other : state.clips)
        if (other.link == clip.link && other.id != clip.id && other.video != clip.video && other.path == clip.path
            && other.holdAt < 0 && std::abs(other.speed - clip.speed) < 1e-9 && other.reverse == clip.reverse)
            return &other;
    return nullptr;
}
}

bool Timeline::rotateClips(const QVariantList &ids, double degrees)
{
    const QList<int> list = idList(ids);
    return edit(tr("Rotate"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || !state.editable(clip->track))
                continue;
            Effect *motion = clip->effect("motion");
            if (!motion) {
                clip->effects.prepend(effects::make("motion"));
                motion = clip->effect("motion");
            }
            Param &param = motion->params["rotation"];
            param.value += degrees;
            for (Keyframe &key : param.keys)
                key.value += degrees;
        }
    });
}

bool Timeline::kenBurns(const QVariantList &ids, const QString &style)
{
    static const QStringList styles{"zoomIn", "zoomOut", "panLeft", "panRight", "panUp", "panDown"};
    if (!styles.contains(style))
        return false;
    const QList<int> list = idList(ids);
    return edit(tr("Ken Burns"), [&](TimelineState &state) {
        // Zooms go 100 to 115 %; pans run at 120 % across most of the room
        // that leaves, so no edge of the picture comes into view.
        const double zoom = 115, panScale = 120;
        const double dx = (panScale / 100 - 1) * state.width / 2 * 0.8, dy = (panScale / 100 - 1) * state.height / 2 * 0.8;
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || !state.editable(clip->track) || clip->duration < 2)
                continue;
            Effect *motion = clip->effect("motion");
            if (!motion) {
                clip->effects.prepend(effects::make("motion"));
                motion = clip->effect("motion");
            }
            const double first = clip->sourceAt(double(clip->start)), last = clip->sourceAt(double(clip->end() - 1));
            const auto keyed = [&](const char *key, double from, double to) {
                Param &param = motion->params[QString::fromLatin1(key)];
                param.keys.clear();
                param.value = from;
                param.setKey(first, from, 0);
                param.setKey(last, to, 0);
            };
            const auto still = [&](const char *key, double value) {
                Param &param = motion->params[QString::fromLatin1(key)];
                param.keys.clear();
                param.value = value;
            };
            if (style == "zoomIn" || style == "zoomOut") {
                keyed("scale", style == "zoomIn" ? 100 : zoom, style == "zoomIn" ? zoom : 100);
                still("x", 0);
                still("y", 0);
            } else {
                still("scale", panScale);
                // The view travels one way, so the picture moves the other.
                const bool across = style == "panLeft" || style == "panRight";
                const double sign = style == "panRight" || style == "panDown" ? 1 : -1;
                keyed(across ? "x" : "y", sign * (across ? dx : dy), -sign * (across ? dx : dy));
                still(across ? "y" : "x", 0);
            }
        }
    });
}

bool Timeline::flipClips(const QVariantList &ids, bool horizontal)
{
    const QList<int> list = idList(ids);
    const QString type = horizontal ? QStringLiteral("flipH") : QStringLiteral("flipV");
    return edit(horizontal ? tr("Flip Horizontal") : tr("Flip Vertical"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || !state.editable(clip->track))
                continue;
            const int before = clip->effects.size();
            clip->effects.removeIf([&](const Effect &effect) { return effect.type == type; });
            if (clip->effects.size() == before)
                clip->effects.append(effects::make(type));
        }
    });
}

bool Timeline::moveIntoSync(int id)
{
    return edit(tr("Move into Sync"), [&](TimelineState &state) {
        const Clip *clip = state.find(id);
        const Clip *other = clip ? syncPartner(state, *clip) : nullptr;
        if (!other)
            return;
        const qint64 offset = qint64(std::llround(double(clip->start) - other->frameAt(clip->sourceAt(double(clip->start)))));
        if (offset != 0)
            state.move({id}, -offset, 0);
    });
}

bool Timeline::slipIntoSync(int id)
{
    return edit(tr("Slip into Sync"), [&](TimelineState &state) {
        Clip *clip = state.find(id);
        const Clip *other = clip ? syncPartner(state, *clip) : nullptr;
        if (!other || !state.editable(clip->track) || clip->sourceUs < 0)
            return;
        const qint64 delta = qint64(std::llround(other->sourceAt(double(clip->start)) - clip->sourceAt(double(clip->start))));
        const qint64 low = -clip->in;
        const qint64 high = state.sourceFrames(*clip) - clip->in - qint64(std::ceil(clip->duration * clip->speed));
        if (delta != 0 && low <= high)
            clip->in += qBound(low, delta, high);
    });
}

bool Timeline::splitClip(int id, qint64 frame)
{
    const QList<int> group = expand({id});
    return edit(tr("Razor"), [&](TimelineState &state) { state.split(group, frame); });
}

bool Timeline::splitClipOnly(int id, qint64 frame)
{
    if (!m_state.find(id))
        return false;
    return edit(tr("Razor"), [&](TimelineState &state) { state.split({id}, frame); });
}

bool Timeline::splitAt(qint64 frame)
{
    QList<int> ids;
    if (!m_selection.isEmpty())
        ids = QList<int>(m_selection.begin(), m_selection.end());
    else
        for (const Clip &clip : m_state.clips)
            ids.append(clip.id);
    return edit(tr("Add Edit"), [&](TimelineState &state) { state.split(ids, frame); });
}

bool Timeline::deleteSelection(bool ripple)
{
    if (m_selection.isEmpty())
        return false;
    const QList<int> ids(m_selection.begin(), m_selection.end());
    return edit(ripple ? tr("Ripple Delete") : tr("Clear"), [&](TimelineState &state) { state.remove(ids, ripple); });
}

bool Timeline::rippleDeleteGap(int track, qint64 frame)
{
    if (!m_state.editable(track) || m_state.clipAt(track, frame))
        return false;
    qint64 from = 0, to = -1;
    for (const Clip &clip : m_state.clips) {
        if (clip.track != track)
            continue;
        if (clip.end() <= frame)
            from = qMax(from, clip.end());
        if (clip.start > frame)
            to = to < 0 ? clip.start : qMin(to, clip.start);
    }
    if (to <= from)
        return false;
    // The gap's track and every sync-locked one close it together.
    auto follows = [&](const TimelineState &state, int t) {
        return state.editable(t) && (t == track || state.tracks[t].syncLock);
    };
    bool blocked = false;
    for (const Clip &clip : m_state.clips)
        if (follows(m_state, clip.track) && clip.start < to && clip.end() > from)
            blocked = true;
    if (blocked) {
        // Sync-locked tracks have clips across the gap: close it on this
        // track alone, taking linked partners along when they have room.
        const qint64 shift = to - from;
        QSet<int> moving, links;
        for (const Clip &clip : m_state.clips)
            if (clip.track == track && clip.start >= to) {
                moving.insert(clip.id);
                if (clip.link)
                    links.insert(clip.link);
            }
        QSet<int> partners;
        for (const Clip &clip : m_state.clips)
            if (clip.link && links.contains(clip.link) && !moving.contains(clip.id))
                partners.insert(clip.id);
        bool partnersFit = true;
        for (const Clip &p : m_state.clips) {
            if (!partners.contains(p.id))
                continue;
            if (!m_state.editable(p.track) || p.start - shift < 0) {
                partnersFit = false;
                break;
            }
            for (const Clip &other : m_state.clips)
                if (other.track == p.track && !partners.contains(other.id) && !moving.contains(other.id)
                    && other.start < p.end() - shift && other.end() > p.start - shift) {
                    partnersFit = false;
                    break;
                }
            if (!partnersFit)
                break;
        }
        if (partnersFit)
            moving.unite(partners);
        return edit(tr("Ripple Delete"), [&](TimelineState &state) {
            for (Clip &clip : state.clips)
                if (moving.contains(clip.id))
                    clip.start -= shift;
        });
    }
    return edit(tr("Ripple Delete"), [&](TimelineState &state) {
        for (Clip &clip : state.clips)
            if (follows(state, clip.track) && clip.start >= to)
                clip.start -= to - from;
        state.rippleMarkers(to, from - to);
    });
}

QVariantMap Timeline::gapAt(int track, qint64 frame) const
{
    if (track < 0 || m_state.clipAt(track, frame))
        return {};
    qint64 from = 0, to = -1;
    for (const Clip &clip : m_state.clips) {
        if (clip.track != track)
            continue;
        if (clip.end() <= frame)
            from = qMax(from, clip.end());
        if (clip.start > frame)
            to = to < 0 ? clip.start : qMin(to, clip.start);
    }
    if (to <= from)
        return {};
    return {{"start", from}, {"end", to}};
}

bool Timeline::liftInOut(bool extract)
{
    if (m_state.inPoint < 0 && m_state.outPoint < 0) {
        emit message(tr("Mark an In or Out point first."));
        return false;
    }
    const qint64 in = qMax<qint64>(0, m_state.inPoint);
    const qint64 end = m_state.outPoint >= 0 ? m_state.outPoint : m_state.duration();
    // What goes is copied first, as Premiere does (and Audacity's Split Cut
    // and Cut): the sequence with everything outside In..Out cleared.
    TimelineState range = m_state;
    range.lift(end, qint64(1) << 40, false);
    if (in > 0)
        range.lift(0, in, false);
    QVector<Clip> copied;
    for (const Clip &clip : std::as_const(range.clips))
        if (range.editable(clip.track) && clip.end() > in && clip.start < end) {
            copied.append(clip);
            copied.last().start -= in;
        }
    const bool done = edit(extract ? tr("Extract") : tr("Lift"), [&](TimelineState &state) { state.lift(in, end, extract); });
    if (done && !copied.isEmpty())
        m_clipboard = copied;
    return done;
}

bool Timeline::addTransition(qint64 frame, bool video, bool audio, const QString &type, qint64 frames)
{
    const qint64 length = frames > 0 ? frames : qMax<qint64>(2, std::llround(m_state.fps()));
    QList<int> candidates;
    if (!m_selection.isEmpty()) {
        candidates = QList<int>(m_selection.begin(), m_selection.end());
    } else {
        QList<int> tracks;
        for (const int track : targetedTracks())
            if (m_state.tracks[track].video ? video : audio)
                tracks.append(track);
        for (const int track : tracks) {
            int best = 0;
            qint64 bestDistance = std::numeric_limits<qint64>::max();
            for (const Clip &clip : m_state.clips) {
                if (clip.track != track)
                    continue;
                const qint64 distance = qMin(std::abs(clip.start - frame), std::abs(clip.end() - frame));
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = clip.id;
                }
            }
            if (best)
                candidates.append(best);
        }
    }
    const bool picked = !m_selection.isEmpty();
    const bool done = edit(tr("Add Transition"), [&](TimelineState &state) {
        for (const int id : candidates) {
            const Clip *clip = state.find(id);
            if (!clip || (clip->video ? !video : !audio))
                continue;
            // Selected clips get one at every cut where they meet another
            // clip (Audacity's Crossfade Clips); a clip touching none gets
            // its end nearer the playhead, as an unselected pick does.
            const bool before = picked && state.adjacentBefore(*clip), after = picked && state.adjacentAfter(*clip);
            if (before)
                state.setTransition(id, true, length, type);
            if (after)
                state.setTransition(id, false, length, type);
            if (!before && !after)
                state.setTransition(id, std::abs(clip->start - frame) <= std::abs(clip->end() - frame), length, type);
        }
    });
    if (!done)
        emit message(tr("No edit to put a transition on. Select a clip or move the playhead to a cut."));
    return done;
}

bool Timeline::applyTransitionToClip(int id, qint64 frame, const QString &type, qint64 frames)
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return false;
    const qint64 length = frames > 0 ? frames : qMax<qint64>(2, std::llround(m_state.fps()));
    const bool head = std::abs(clip->start - frame) <= std::abs(clip->end() - frame);
    return edit(tr("Apply %1").arg(effects::transitionName(type)),
                [&](TimelineState &state) { state.setTransition(id, head, length, type); });
}

bool Timeline::setClipTransition(int id, bool head, qint64 frames, const QString &type)
{
    return edit(frames > 0 ? tr("Transition Duration") : tr("Clear Transition"),
                [&](TimelineState &state) { state.setTransition(id, head, frames, type); },
                frames > 0 ? QString("trans:%1:%2").arg(id).arg(head) : QString());
}

bool Timeline::setClipTransitionSetting(int id, bool head, const QString &key, const QVariant &value)
{
    const QVariant plain = value.canConvert<QJSValue>() ? value.value<QJSValue>().toVariant() : value;
    return edit(tr("Transition Settings"),
                [&](TimelineState &state) { state.setTransitionSetting(id, head, key, plain); },
                QString("transSetting:%1:%2:%3").arg(id).arg(head).arg(key));
}

QVariantList Timeline::transitionSettings(const QString &type) const
{
    return transitions::settingsFor(type);
}

QString Timeline::transitionPreview(int id, bool head, double at, bool actual) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || !clip->video)
        return {};
    const QString type = head ? clip->transInType : clip->transOutType;
    const QVariantMap settings = head ? clip->transInSettings : clip->transOutSettings;
    const QSize size(160, qMax(1, int(std::lround(160.0 * m_state.height / qMax(1, m_state.width)))));
    QImage from, to;
    if (actual) {
        // The clips' own pictures: the transition made a two-sided one for
        // the moment, so the compositor hands both sides over separately.
        SequenceSet scene = this->scene();
        TimelineState &state = scene.sequences[scene.root];
        if (Clip *copy = state.find(id)) {
            (head ? copy->transInType : copy->transOutType) = "nonAdditive";
            const Clip *neighbor = head ? state.adjacentBefore(*copy) : state.adjacentAfter(*copy);
            if (Clip *other = neighbor ? state.find(neighbor->id) : nullptr)
                (head ? other->transOutType : other->transInType) = "nonAdditive";
            const qint64 length = qMax<qint64>(1, head ? copy->transIn : copy->transOut);
            const qint64 lead = neighbor ? ::transitionLead(*copy, head) : head ? 0 : length;
            const qint64 start = head ? copy->start - lead : copy->end() - lead;
            const qint64 frame = start + qBound<qint64>(0, std::llround(at * (length - 1)), length - 1);
            Compositor compositor(RenderOptions{false});
            const FrameLayers layers = compositor.layers(scene, frame, double(size.width()) / qMax(1, state.width));
            for (const Layer &layer : layers.layers)
                if (layer.kind == Layer::Transition && layer.from && layer.to) {
                    from = Compositor::flatten(*layer.from, size);
                    to = Compositor::flatten(*layer.to, size);
                }
        }
    }
    if (from.isNull() || to.isNull()) {
        from = transitions::letterPicture("A", QColor(52, 96, 160), size);
        to = transitions::letterPicture("B", QColor(170, 70, 60), size);
    }
    const QImage image = transitions::preview(type, settings, at, from, to);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
}

qint64 Timeline::transitionLead(int id, bool head) const
{
    const Clip *clip = m_state.find(id);
    return clip ? ::transitionLead(*clip, head) : 0;
}

bool Timeline::removeTransitions()
{
    const QList<int> ids(m_selection.begin(), m_selection.end());
    return edit(tr("Remove Transitions"), [&](TimelineState &state) {
        for (const int id : ids) {
            state.setTransition(id, true, 0);
            state.setTransition(id, false, 0);
        }
    });
}

bool Timeline::setSpeed(const QVariantList &ids, double speed, bool reverse, bool ripple)
{
    const QList<int> list = expand(idList(ids));
    const bool done = edit(tr("Speed/Duration"), [&](TimelineState &state) { state.setSpeed(list, speed, reverse, ripple); });
    if (!done && !list.isEmpty())
        emit message(tr("The speed didn't change: titles have no speed, and a clip can't run past its media."));
    return done;
}

bool Timeline::setClipValue(const QVariantList &ids, const QString &key, const QVariant &value)
{
    QList<int> list = idList(ids);
    // Ignore Transcript is the clip's, video and audio alike: it goes to
    // the linked halves too, so it reads the same from either.
    if (key == "ignoreTranscript") {
        QSet<int> links;
        for (const int id : list)
            if (const Clip *clip = m_state.find(id); clip && clip->link != 0)
                links.insert(clip->link);
        for (const Clip &clip : m_state.clips)
            if (clip.link != 0 && links.contains(clip.link) && !list.contains(clip.id))
                list.append(clip.id);
    }
    const QString label = key == "name" ? tr("Rename") : key == "label" ? tr("Label")
                        : key == "maintainPitch" ? tr("Maintain Audio Pitch")
                        : key == "stretchQuality" || key == "stretchMode" ? tr("Audio Stretching") : key == "soundType" ? tr("Audio Type") : key == "ignoreTranscript" ? tr("Ignore Transcript")
                        : key == "channels" ? tr("Audio Channels") : key == "interpolation" ? tr("Time Interpolation") : key == "fieldMode" || key == "reverseFields" || key == "fieldOptions" ? tr("Field Options")
                        : key == "fit" ? tr("Scale to Frame Size") : key == "holdAt" || key == "holdFilters" ? tr("Frame Hold Options")
                        : tr("Enable");
    return edit(label, [&](TimelineState &state) {
        for (const int id : list)
            state.setClipValue(id, key, value);
    });
}

bool Timeline::setLinked(bool linked)
{
    const QList<int> ids(m_selection.begin(), m_selection.end());
    return edit(linked ? tr("Link") : tr("Unlink"), [&](TimelineState &state) { state.link(ids, linked); });
}

bool Timeline::setTrackFlag(int track, const QString &flag, const QVariant &value)
{
    const bool continuous = flag == "volume" || flag == "pan" || flag == "surroundY" || flag == "center" || flag == "lfe";
    return edit(continuous ? tr("Track %1").arg(flag == "pan" ? tr("Pan") : tr("Volume")) : tr("Track Setting"),
                [&](TimelineState &state) { state.setTrackFlag(track, flag, value); },
                continuous ? QString("track:%1:%2").arg(track).arg(flag) : QString());
}

void Timeline::setTrackHeight(int track, int height)
{
    if (track < 0 || track >= m_state.tracks.size())
        return;
    height = height <= 0 ? 0 : std::clamp(height, 22, 400);
    if (m_state.tracks[track].height == height)
        return;
    m_state.tracks[track].height = height;
    if (const int index = entryIndex(m_active); index >= 0)
        m_sequences[index].state.tracks = m_state.tracks;
    emit tracksChanged();
    emit viewEdited();
}

QVariantList Timeline::trackEffects(int track, double frame) const
{
    QVariantList list;
    if (!m_state.bus(track))
        return list;
    const QVector<Effect> &fx = m_state.bus(track)->effects;
    for (int i = 0; i < fx.size(); ++i) {
        const EffectDef *def = effects::find(fx[i].type);
        if (!def)
            continue;
        QVariantList params;
        for (const ParamDef &p : def->params)
            params.append(QVariantMap{{"key", p.key}, {"label", p.label}, {"value", fx[i].param(p.key, frame)},
                                      {"automated", fx[i].params.value(p.key).animated()},
                                      {"defaultValue", p.defaultValue}, {"min", p.min}, {"max", p.max}, {"step", p.step},
                                      {"decimals", p.decimals}, {"suffix", p.suffix}, {"choices", p.choices},
                                      {"animatable", p.animatable}});
        QVariantList strings;
        for (const StringDef &s : def->strings)
            strings.append(QVariantMap{{"key", s.key}, {"label", s.label}, {"kind", s.kind}, {"defaultValue", s.defaultValue},
                                       {"value", fx[i].strings.value(s.key, s.defaultValue)}});
        list.append(QVariantMap{{"slot", i}, {"type", fx[i].type}, {"name", def->name}, {"enabled", fx[i].enabled},
                                {"params", params}, {"strings", strings}});
    }
    return list;
}

QVariantMap Timeline::effectChannels(int clipId, int track, int index) const
{
    // A 5.1 or Adaptive track keeps its channels only in a wider mix;
    // in a stereo one it is mixed (and its clips read) as stereo.
    const int mix = Compositor::mixChannels(m_state.settings);
    const auto busWidth = [&](const Track &t, int fallback) {
        if (t.kind == QLatin1String("mono"))
            return 1;
        if (mix > 2 && t.kind == QLatin1String("5.1"))
            return 6;
        if (mix > 2 && t.kind == QLatin1String("adaptive"))
            return t.routes.isEmpty() ? mix : int(t.routes.size());
        return fallback;
    };
    const Effect *effect = nullptr;
    int channels = 2;
    if (clipId > 0) {
        const Clip *clip = m_state.find(clipId);
        if (!clip || clip->video || index < 0 || index >= clip->effects.size())
            return {};
        effect = &clip->effects[index];
        channels = clip->layout();
        if (channels > 2 && clip->track >= 0 && clip->track < m_state.tracks.size()) {
            const int wide = busWidth(m_state.tracks[clip->track], 2);
            channels = wide > 2 ? wide : 2;
        }
    } else {
        const Track *bus = m_state.bus(track);
        if (!bus || index < 0 || index >= bus->effects.size())
            return {};
        effect = &bus->effects[index];
        channels = busWidth(*bus, track == TimelineState::kMasterBus ? mix : 2);
    }
    const audiorack::ChannelCounts counts = audiorack::channelCounts(*effect, channels);
    return {{"in", counts.in}, {"out", counts.out}};
}

bool Timeline::setTrackEffect(int track, int slot, const QString &type)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || m_state.bus(track)->video || slot < 0 || slot >= 5)
        return false;
    if (!type.isEmpty()) {
        const EffectDef *def = effects::find(type);
        if (!def || def->video || def->intrinsic)
            return false;
    }
    return edit(type.isEmpty() ? tr("Remove Track Effect") : tr("Track Effect"), [&](TimelineState &state) {
        QVector<Effect> &fx = (*state.bus(track)).effects;
        if (type.isEmpty()) {
            if (slot < fx.size())
                fx.removeAt(slot);
        } else if (slot < fx.size()) {
            fx[slot] = effects::make(type);
        } else {
            fx.append(effects::make(type));
        }
    });
}

QJsonArray Timeline::trackEffectsJson(int track) const
{
    QJsonArray list;
    if (const Track *bus = m_state.bus(track))
        for (const Effect &e : bus->effects)
            if (!e.type.isEmpty())
                list.append(effectToJson(e));
    return list;
}

QJsonArray Timeline::clipAudioEffectsJson(int id) const
{
    QJsonArray list;
    const Clip *clip = m_state.find(id);
    if (!clip || clip->video)
        return list;
    for (Effect e : clip->effects) {
        const EffectDef *def = effects::find(e.type);
        if (!def || def->video || def->intrinsic)
            continue;
        for (Param &p : e.params)
            p.keys.clear();
        list.append(effectToJson(e));
    }
    return list;
}

bool Timeline::pasteTrackEffects(int track, const QJsonArray &list, bool replace)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || m_state.bus(track)->video)
        return false;
    QVector<Effect> chain;
    for (const QJsonValue &v : list) {
        Effect e = effectFromJson(v.toObject());
        const EffectDef *def = effects::find(e.type);
        if (!def || def->video || def->intrinsic)
            continue;
        for (Param &p : e.params)
            p.keys.clear();
        chain.append(e);
    }
    if (chain.isEmpty())
        return false;
    return edit(tr("Paste Track Effects"), [&](TimelineState &state) {
        QVector<Effect> &fx = (*state.bus(track)).effects;
        if (replace)
            fx.clear();
        for (const Effect &e : std::as_const(chain))
            if (fx.size() < 5)
                fx.append(e);
    });
}

bool Timeline::setTrackEffectEnabled(int track, int slot, bool enabled)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || slot < 0 || slot >= m_state.bus(track)->effects.size())
        return false;
    return edit(tr("Track Effect"), [&](TimelineState &state) { (*state.bus(track)).effects[slot].enabled = enabled; });
}

bool Timeline::setTrackEffectParam(int track, int slot, const QString &key, double value)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || slot < 0 || slot >= m_state.bus(track)->effects.size())
        return false;
    return edit(tr("Track Effect"), [&](TimelineState &state) {
        Effect &e = (*state.bus(track)).effects[slot];
        if (const EffectDef *def = effects::find(e.type))
            for (const ParamDef &p : def->params)
                if (p.key == key)
                    e.params[key].value = qBound(p.min, value, p.max);
    }, QString("trackfx:%1:%2:%3").arg(track).arg(slot).arg(key));
}

bool Timeline::setTrackEffectParams(int track, int slot, const QVariantMap &values, const QString &undoText)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || slot < 0 || slot >= m_state.bus(track)->effects.size())
        return false;
    return edit(undoText.isEmpty() ? tr("Track Effect") : undoText, [&](TimelineState &state) {
        Effect &e = (*state.bus(track)).effects[slot];
        if (const EffectDef *def = effects::find(e.type)) {
            for (const ParamDef &p : def->params)
                if (values.contains(p.key)) {
                    Param &param = e.params[p.key];
                    param.keys.clear(); // a preset sets the value outright
                    param.value = qBound(p.min, values.value(p.key).toDouble(), p.max);
                }
            for (const StringDef &d : def->strings)
                if (values.contains(d.key))
                    e.strings[d.key] = values.value(d.key).toString();
        }
    });
}

bool Timeline::setTrackEffectString(int track, int slot, const QString &key, const QString &value)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || slot < 0 || slot >= m_state.bus(track)->effects.size())
        return false;
    return edit(tr("Track Effect"), [&](TimelineState &state) { (*state.bus(track)).effects[slot].strings[key] = value; });
}

bool Timeline::setTrackAutomation(int track, const QString &mode)
{
    if (!QStringList{"off", "read", "latch", "touch", "write"}.contains(mode))
        return false;
    if (track == TimelineState::kMasterBus)
        return edit(tr("Automation Mode"), [&](TimelineState &state) { state.masterAutomation = mode; });
    if (!m_state.bus(track))
        return false;
    return edit(tr("Automation Mode"), [&](TimelineState &state) { (*state.bus(track)).automation = mode; });
}

bool Timeline::writeTrackAutomation(int track, const QString &key, double value, qint64 frame)
{
    if (track == TimelineState::kMasterBus) {
        // The Mix track: volume only.
        if (key != "volume")
            return false;
        return edit(tr("Write Automation"), [&](TimelineState &state) {
            if (!state.masterAuto.animated())
                state.masterAuto.value = state.masterVolume;
            const double minFrames = m_thinIntervalMs > 0 ? m_thinIntervalMs / 1000.0 * state.fps() : 0;
            writeThinned(state.masterAuto, double(frame), qBound(-96.0, value, 15.0), m_thinLinear, 0.05, minFrames);
        }, QString("automation:master:volume"));
    }
    if (!m_state.bus(track) || (key != "volume" && key != "pan"))
        return false;
    return edit(tr("Write Automation"), [&](TimelineState &state) {
        Track &t = *state.bus(track);
        Param &param = key == "volume" ? t.volumeAuto : t.panAuto;
        const double bounded = key == "volume" ? qBound(-96.0, value, 15.0) : qBound(-100.0, value, 100.0);
        if (!param.animated())
            param.value = key == "volume" ? t.volume : t.pan;
        const double minFrames = m_thinIntervalMs > 0 ? m_thinIntervalMs / 1000.0 * state.fps() : 0;
        writeThinned(param, double(frame), bounded, m_thinLinear, key == "volume" ? 0.05 : 0.25, minFrames);
    }, QString("automation:%1:%2").arg(track).arg(key));
}

void Timeline::writeThinned(Param &param, double frame, double value, bool linear, double tolerance, double minFrames)
{
    // Minimum time interval: a point too soon after the last one is left out
    // (one already at this frame is still updated).
    if (minFrames > 0)
        for (const Keyframe &key : param.keys)
            if (key.time < frame - 0.5 && frame - key.time < minFrames)
                return;
    param.setKey(frame, value);
    if (!linear)
        return;
    // Linear thinning: the point before this one goes when it lies on the
    // straight line from the one before it to this one, so a steady fader
    // move leaves two points, not one per tick.
    int at = -1;
    for (int i = 0; i < param.keys.size(); ++i)
        if (std::abs(param.keys[i].time - frame) < 0.5)
            at = i;
    if (at < 2)
        return;
    const Keyframe &a = param.keys[at - 2], &b = param.keys[at - 1], &c = param.keys[at];
    if (a.interpolation != 0 || b.interpolation != 0 || c.time - a.time <= 0)
        return;
    const double expected = a.value + (c.value - a.value) * (b.time - a.time) / (c.time - a.time);
    if (std::abs(expected - b.value) <= tolerance)
        param.keys.removeAt(at - 1);
}

QVariantList Timeline::masterAutomationKeys() const
{
    QVariantList list;
    for (const Keyframe &key : m_state.masterAuto.keys)
        list.append(QVariantMap{{"frame", key.time}, {"value", key.value}});
    return list;
}

bool Timeline::clearTrackAutomation(int track, qint64 frame)
{
    if (track == TimelineState::kMasterBus)
        return edit(tr("Clear Automation"), [&](TimelineState &state) { state.masterAuto = Param{}; });
    if (!m_state.bus(track))
        return false;
    return edit(tr("Clear Automation"), [&](TimelineState &state) {
        Track &t = *state.bus(track);
        t.volumeAuto = Param{};
        t.panAuto = Param{};
        // The insert effects' parameters keep where they are now.
        for (Effect &e : t.effects)
            for (Param &p : e.params)
                if (p.animated()) {
                    p.value = p.at(double(frame));
                    p.keys.clear();
                }
    });
}

bool Timeline::writeTrackEffectAutomation(int track, int slot, const QString &key, double value, qint64 frame)
{
    const Track *t = m_state.bus(track);
    if (!t || !t->frozen.isEmpty() || slot < 0 || slot >= t->effects.size())
        return false;
    const EffectDef *def = effects::find(t->effects[slot].type);
    const ParamDef *found = nullptr;
    if (def)
        for (const ParamDef &p : def->params)
            if (p.key == key)
                found = &p;
    if (!found || !found->animatable)
        return false;
    const ParamDef p = *found;
    return edit(tr("Write Automation"), [&](TimelineState &state) {
        Effect &e = (*state.bus(track)).effects[slot];
        Param &param = e.params[key];
        if (!param.animated() && !e.params.contains(key))
            param.value = p.defaultValue;
        const double minFrames = m_thinIntervalMs > 0 ? m_thinIntervalMs / 1000.0 * state.fps() : 0;
        const double tolerance = qMax(1e-6, (p.max - p.min) * 0.0005);
        // Menus step; everything else glides between points.
        writeThinned(param, double(frame), qBound(p.min, value, p.max), m_thinLinear && p.choices.isEmpty(), tolerance, minFrames);
        if (!p.choices.isEmpty())
            for (Keyframe &k : param.keys)
                k.interpolation = 1;
    }, QString("automation:%1:fx:%2:%3").arg(track).arg(slot).arg(key));
}

bool Timeline::trackSafe(int track, const QString &id) const
{
    if (track == TimelineState::kMasterBus)
        return id == "volume" && m_state.masterSafe;
    const Track *t = m_state.bus(track);
    return t && t->safe.contains(id);
}

bool Timeline::setTrackSafe(int track, const QString &id, bool on)
{
    if (trackSafe(track, id) == on)
        return false;
    if (track == TimelineState::kMasterBus) {
        if (id != "volume")
            return false;
        return edit(tr("Safe During Write"), [&](TimelineState &state) { state.masterSafe = on; });
    }
    if (!m_state.bus(track) || id.isEmpty())
        return false;
    return edit(tr("Safe During Write"), [&](TimelineState &state) {
        QStringList &safe = (*state.bus(track)).safe;
        if (on)
            safe.append(id);
        else
            safe.removeAll(id);
    });
}

static bool effectsAutomated(const Track &t)
{
    for (const Effect &e : t.effects)
        for (const Param &p : e.params)
            if (p.animated())
                return true;
    return false;
}

QVariantList Timeline::trackValues(qint64 frame) const
{
    QVariantList list;
    for (int i = 0; i < m_state.tracks.size(); ++i) {
        const Track &t = m_state.tracks[i];
        list.append(QVariantMap{{"index", i}, {"volume", t.volumeAt(double(frame))}, {"pan", t.panAt(double(frame))},
                                {"automated", t.volumeAuto.animated() || t.panAuto.animated() || effectsAutomated(t)}});
    }
    for (int i = 0; i < m_state.submixes.size(); ++i) {
        const Track &t = m_state.submixes[i];
        list.append(QVariantMap{{"index", TimelineState::kSubmixBase + i}, {"volume", t.volumeAt(double(frame))},
                                {"pan", t.panAt(double(frame))}, {"automated", t.volumeAuto.animated() || t.panAuto.animated() || effectsAutomated(t)}});
    }
    return list;
}

QVariantList Timeline::submixes() const
{
    QVariantList list;
    for (int i = 0; i < m_state.submixes.size(); ++i) {
        const Track &t = m_state.submixes[i];
        QStringList names;
        QVariantList on;
        for (const Effect &e : t.effects) {
            names.append(effects::find(e.type) ? effects::find(e.type)->name : e.type);
            on.append(e.enabled);
        }
        list.append(QVariantMap{{"index", TimelineState::kSubmixBase + i}, {"submix", i},
                                {"name", t.name.isEmpty() ? tr("Submix %1").arg(i + 1) : t.name},
                                {"label", QString("S%1").arg(i + 1)}, {"muted", t.muted}, {"solo", t.solo}, {"kind", t.kind},
                                {"surroundY", t.surroundY}, {"center", t.center}, {"lfe", t.lfe},
                                {"volume", t.volume}, {"pan", t.pan}, {"automation", t.automation}, {"safe", t.safe},
                                {"effectCount", int(t.effects.size())}, {"effectNames", names}, {"effectsOn", on},
                                {"fxLatencyMs", chainLatencyMs(t.effects, m_state.sampleRate())}});
    }
    return list;
}

int Timeline::addSubmix()
{
    int index = -1;
    edit(tr("Add Submix Track"), [&](TimelineState &state) {
        Track submix;
        submix.video = false;
        state.submixes.append(submix);
        index = state.submixes.size() - 1;
    });
    emit tracksChanged();
    return index;
}

bool Timeline::removeSubmix(int index)
{
    if (index < 0 || index >= m_state.submixes.size())
        return false;
    const bool done = edit(tr("Delete Submix Track"), [&](TimelineState &state) {
        state.submixes.removeAt(index);
        // What fed it goes to the Mix; later submixes move down one.
        for (Track &t : state.tracks) {
            t.output = t.output == index ? -1 : t.output > index ? t.output - 1 : t.output;
            for (Send &send : t.sends)
                send.target = send.target == index ? -1 : send.target > index ? send.target - 1 : send.target;
        }
    });
    emit tracksChanged();
    return done;
}

QVariantMap Timeline::editPointAt(qint64 frame, int track) const
{
    if (track < 0)
        track = m_videoTarget;
    if (!m_state.validTrack(track))
        return {};
    qint64 best = -1, bestDistance = LLONG_MAX;
    for (const Clip &clip : m_state.clips) {
        if (clip.track != track)
            continue;
        for (const qint64 point : {clip.start, clip.end()}) {
            const qint64 d = std::abs(point - frame);
            if (d < bestDistance) {
                bestDistance = d;
                best = point;
            }
        }
    }
    if (best < 0)
        return {};
    int outgoing = 0, incoming = 0;
    for (const Clip &clip : m_state.clips) {
        if (clip.track != track)
            continue;
        if (clip.end() == best)
            outgoing = clip.id;
        if (clip.start == best)
            incoming = clip.id;
    }
    return {{"frame", best}, {"outgoing", outgoing}, {"incoming", incoming}, {"track", track}};
}

bool Timeline::trimEdit(int outgoing, int incoming, const QString &mode, qint64 delta)
{
    if (delta == 0)
        return false;
    if (mode == "roll") {
        if (outgoing)
            return rollEdit(outgoing, false, delta);
        return incoming ? rollEdit(incoming, true, delta) : false;
    }
    if (mode == "out" && outgoing)
        return trimClip(outgoing, false, delta, true);
    if (mode == "in" && incoming)
        return trimClip(incoming, true, delta, true);
    return false;
}

bool Timeline::canTrimEdit(int outgoing, int incoming, const QString &mode, qint64 delta) const
{
    if (delta == 0 || m_readOnly)
        return false;
    TimelineState next = m_state;
    if (mode == "roll" && (outgoing || incoming)) {
        next.roll(outgoing ? outgoing : incoming, !outgoing, delta);
    } else if ((mode == "out" && outgoing) || (mode == "in" && incoming)) {
        const int id = mode == "out" ? outgoing : incoming;
        const int link = next.find(id) ? next.find(id)->link : 0;
        if (!m_linkedSelection && next.find(id))
            next.find(id)->link = 0;
        next.trim(id, mode == "in", delta, true);
        if (!m_linkedSelection && next.find(id))
            next.find(id)->link = link;
    } else {
        return false;
    }
    return !(next == m_state);
}

bool Timeline::setTrackSend(int track, int slot, int target, double level, bool preFader)
{
    if (track < 0 || track >= m_state.tracks.size() || m_state.tracks[track].video || slot < 0 || slot >= 5)
        return false;
    return edit(tr("Track Send"), [&](TimelineState &state) {
        QVector<Send> &sends = state.tracks[track].sends;
        while (sends.size() <= slot)
            sends.append(Send{});
        sends[slot] = Send{target >= 0 && target < state.submixes.size() ? target : -1, qBound(-96.0, level, 15.0), preFader};
        while (!sends.isEmpty() && sends.last().target < 0)
            sends.removeLast();
    }, QString("send:%1:%2").arg(track).arg(slot));
}

QVariantList Timeline::trackSends(int track) const
{
    QVariantList list;
    if (track < 0 || track >= m_state.tracks.size())
        return list;
    for (const Send &send : m_state.tracks[track].sends)
        list.append(QVariantMap{{"target", send.target}, {"level", send.level}, {"pre", send.preFader}});
    return list;
}

namespace {

// RBJ biquad for K-weighting (high shelf +4 dB at 1.5 kHz, high-pass 38 Hz).
struct Kfilter {
    double b0, b1, b2, a1, a2, z1[2] = {0, 0}, z2[2] = {0, 0};
    double run(double x, int c)
    {
        const double y = b0 * x + z1[c];
        z1[c] = b1 * x - a1 * y + z2[c];
        z2[c] = b2 * x - a2 * y;
        return y;
    }
};
Kfilter shelf(double rate)
{
    const double A = std::pow(10.0, 4.0 / 40), w = 2 * M_PI * 1500 / rate, cw = std::cos(w), sw = std::sin(w);
    const double alpha = sw / 2 * std::sqrt(2.0), sa = 2 * std::sqrt(A) * alpha;
    const double a0 = (A + 1) - (A - 1) * cw + sa;
    return {A * ((A + 1) + (A - 1) * cw + sa) / a0, -2 * A * ((A - 1) + (A + 1) * cw) / a0,
            A * ((A + 1) + (A - 1) * cw - sa) / a0, 2 * ((A - 1) - (A + 1) * cw) / a0, ((A + 1) - (A - 1) * cw - sa) / a0};
}
Kfilter highpass(double rate)
{
    const double w = 2 * M_PI * 38 / rate, cw = std::cos(w), alpha = std::sin(w) / (2 * 0.5);
    const double a0 = 1 + alpha;
    return {(1 + cw) / 2 / a0, -(1 + cw) / a0, (1 + cw) / 2 / a0, -2 * cw / a0, (1 - alpha) / a0};
}

// A clip's sound alone, ready to measure: what soloLoudnessScene() builds.
struct LoudnessJob {
    SequenceSet set;
    qint64 from = 0, to = 0;
    int rate = 48000;
};

// Integrated loudness of the job's root sequence between its samples, from
// copies only, so it runs on any thread.
double gatedLoudness(const LoudnessJob &job)
{
    Compositor compositor;
    const int rate = job.rate;
    const int block = rate * 4 / 10;
    std::vector<float> buffer(size_t(block) * 2);
    Kfilter k1 = shelf(rate), k2 = highpass(rate);
    QVector<double> blocks;
    for (qint64 at = job.from; at + block <= job.to; at += block) {
        compositor.mixAudio(job.set, at, block, buffer.data());
        double sum = 0;
        for (int i = 0; i < block; ++i)
            for (int ch = 0; ch < 2; ++ch) {
                const double y = k2.run(k1.run(buffer[size_t(i) * 2 + ch], ch), ch);
                sum += y * y;
            }
        blocks.append(sum / block);
    }
    auto loudness = [](double meanSquare) { return -0.691 + 10 * std::log10(std::max(meanSquare, 1e-12)); };
    // Gates: absolute at -70 LUFS, then relative 10 LU under the result.
    double total = 0;
    int counted = 0;
    for (double b : blocks)
        if (loudness(b) > -70) { total += b; ++counted; }
    if (!counted)
        return -70;
    const double relative = loudness(total / counted) - 10;
    double gated = 0;
    int kept = 0;
    for (double b : blocks)
        if (loudness(b) > -70 && loudness(b) > relative) { gated += b; ++kept; }
    return kept ? loudness(gated / kept) : loudness(total / counted);
}

}

// The clip alone, at unity: its effects count, its volume and the track's
// don't, since those are what matching will set. False for a video clip or
// one that isn't there.
static bool soloLoudnessScene(const SequenceSet &scene, const TimelineState &state, int id, LoudnessJob *job)
{
    const Clip *clip = state.find(id);
    if (!clip || clip->video)
        return false;
    job->set = scene;
    TimelineState alone = state;
    alone.clips = {*clip};
    Clip &c = alone.clips.first();
    if (Effect *volume = c.effect("volume"))
        volume->params["level"] = Param{0, {}};
    for (Track &t : alone.tracks) {
        t.volume = 0;
        t.automation = "off";
        t.muted = false;
        t.solo = false;
        t.effects.clear();
        t.output = -1;
        t.sends.clear();
    }
    alone.masterVolume = 0;
    job->rate = alone.sampleRate();
    job->from = alone.framesToSamples(clip->start);
    job->to = alone.framesToSamples(clip->end());
    job->set.sequences.insert(job->set.root, alone);
    return true;
}

double Timeline::measureLoudness(int id)
{
    LoudnessJob job;
    return soloLoudnessScene(scene(), m_state, id, &job) ? gatedLoudness(job) : -70;
}

void Timeline::measureLoudnessLater(int id)
{
    const int request = ++m_loudnessRequest;
    LoudnessJob job;
    if (!soloLoudnessScene(scene(), m_state, id, &job)) {
        emit loudnessMeasured(id, -70);
        return;
    }
    QPointer<Timeline> self(this);
    backgroundPool()->start([self, request, id, job = std::move(job)] {
        becomeBackgroundThread();
        if (!self || self->m_loudnessRequest != request)
            return;
        const double lufs = gatedLoudness(job);
        QMetaObject::invokeMethod(qApp, [self, request, id, lufs] {
            if (self && self->m_loudnessRequest == request)
                emit self->loudnessMeasured(id, lufs);
        }, Qt::QueuedConnection);
    });
}

double Timeline::captureNoiseProfile(int id, int index)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->video || index < 0 || index >= clip->effects.size()
        || (clip->effects[index].type != "noiseReduction" && clip->effects[index].type != "dehummer"))
        return 0;
    const bool hum = clip->effects[index].type == "dehummer";
    // The clip alone, through the effects before this one, at unity.
    SequenceSet set = scene();
    TimelineState alone = m_state;
    alone.clips = {*clip};
    Clip &c = alone.clips.first();
    for (int i = c.effects.size() - 1; i >= index; --i) {
        const EffectDef *def = effects::find(c.effects[i].type);
        if (def && def->intrinsic)
            continue;
        c.effects.remove(i);
    }
    if (Effect *volume = c.effect("volume"))
        volume->params["level"] = Param{0, {}};
    for (Track &t : alone.tracks) {
        t.volume = 0;
        t.automation = "off";
        t.muted = false;
        t.solo = false;
        t.effects.clear();
        t.output = -1;
        t.sends.clear();
    }
    alone.masterVolume = 0;
    set.sequences.insert(set.root, alone);
    qint64 fromFrame = clip->start, toFrame = clip->end();
    if (m_state.inPoint >= 0 && m_state.outPoint > m_state.inPoint) {
        const qint64 a = std::max(fromFrame, m_state.inPoint), b = std::min(toFrame, m_state.outPoint);
        if (b - a > 0) {
            fromFrame = a;
            toFrame = b;
        }
    }
    const int rate = alone.sampleRate();
    const qint64 from = alone.framesToSamples(fromFrame), to = alone.framesToSamples(toFrame);
    const qint64 frames = std::min<qint64>(to - from, qint64(rate) * 60); // a minute is plenty
    if (frames < rate / 10)
        return 0;
    std::vector<float> buffer(size_t(frames) * 2);
    Compositor compositor;
    const int block = 4096;
    for (qint64 at = 0; at < frames; at += block)
        compositor.mixAudio(set, from + at, int(std::min<qint64>(block, frames - at)), buffer.data() + at * 2);
    if (hum) {
        // The hum's profile: 50 or 60 Hz by which family of harmonics
        // stands further above the spectrum beside it, then how many of
        // that family's harmonics stand at least 10 dB clear.
        const qint64 n = std::min<qint64>(frames, qint64(rate) * 20);
        auto power = [&](double hz) {
            const double k = 2 * std::cos(2 * M_PI * hz / rate);
            double s1 = 0, s2 = 0;
            for (qint64 i = 0; i < n; ++i) {
                const double w = 0.5 - 0.5 * std::cos(2 * M_PI * double(i) / double(n - 1));
                const double s0 = w * 0.5 * (buffer[size_t(i) * 2] + buffer[size_t(i) * 2 + 1]) + k * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            return std::max(1e-20, s1 * s1 + s2 * s2 - k * s1 * s2);
        };
        // How far harmonic h of base stands above the spectrum a quarter
        // of the base either side, in dB.
        auto clearance = [&](double base, int h) {
            const double at = power(base * h), side = 0.5 * (power(base * h - base / 4) + power(base * h + base / 4));
            return 10 * std::log10(at / side);
        };
        double score[2] = {0, 0};
        for (int b = 0; b < 2; ++b)
            for (int h = 1; h <= 4; ++h)
                score[b] += std::max(0.0, clearance(b ? 60.0 : 50.0, h));
        const int which = score[1] > score[0] ? 1 : 0;
        if (std::max(score[0], score[1]) < 10) {
            emit message(tr("No mains hum found in what was heard."));
            return 0;
        }
        const double base = which ? 60.0 : 50.0;
        int harmonics = 1;
        for (int h = 1; h <= 8; ++h)
            if (clearance(base, h) >= 10)
                harmonics = h;
        if (!edit(tr("Learn Hum"), [&](TimelineState &state) {
                if (Clip *target = state.find(id); target && index < target->effects.size()) {
                    target->effects[index].params["frequency"] = Param{double(which), {}};
                    target->effects[index].params["harmonics"] = Param{double(harmonics), {}};
                }
            }))
            return 0;
        return double(frames) / rate;
    }
    const std::vector<float> profile = noiseprofile::measure(buffer.data(), int(frames), rate);
    if (profile.empty())
        return 0;
    const QString text = noiseprofile::encode(profile, rate);
    if (!edit(tr("Get Noise Profile"), [&](TimelineState &state) {
            if (Clip *target = state.find(id); target && index < target->effects.size())
                target->effects[index].strings["profile"] = text;
        }))
        return 0;
    return double(frames) / rate;
}

int Timeline::matchLoudness(const QVariantList &ids, double target)
{
    QHash<int, double> levels;
    for (const int id : idList(ids)) {
        const double measured = measureLoudness(id);
        if (measured > -69)
            levels.insert(id, qBound(-96.0, target - measured, 15.0));
    }
    if (levels.isEmpty()) {
        emit message(tr("Nothing to match: the clips are silent."));
        return 0;
    }
    edit(tr("Match Loudness"), [&](TimelineState &state) {
        for (auto it = levels.begin(); it != levels.end(); ++it)
            if (Clip *clip = state.find(it.key()); clip && state.editable(clip->track))
                if (Effect *volume = clip->effect("volume")) {
                    Param &level = volume->params["level"];
                    // Keyframed volume keeps its shape, moved to the new level.
                    const double shift = it.value() - (level.animated() ? level.keys.first().value : level.value);
                    for (Keyframe &key : level.keys)
                        key.value = qBound(-96.0, key.value + shift, 15.0);
                    level.value = it.value();
                }
    });
    emit message(tr("Matched %n clip(s) to %1 LUFS.", "", int(levels.size())).arg(target, 0, 'f', 0));
    return int(levels.size());
}

bool Timeline::remix(int id, qint64 frames)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->video || clip->path.isEmpty() || frames <= 0)
        return false;
    if (std::abs(clip->speed - 1) > 1e-6 || clip->reverse) {
        emit message(tr("Remix works on clips at 100% speed."));
        return false;
    }
    if (frames == clip->duration)
        return false;
    const double fps = m_state.fps();
    // Room to grow: nothing on the track in the way.
    if (frames > clip->duration)
        for (const Clip &other : m_state.clips)
            if (other.track == clip->track && other.id != clip->id && other.start < clip->start + frames && other.end() > clip->end()) {
                emit message(tr("There's no room on the track to make the music that long."));
                return false;
            }
    if (frames > clip->duration * 1.8 || clip->duration < 5 * fps || frames < 3 * fps) {
        emit message(tr("Remix needs at least five seconds of music and a target between 3 seconds and nearly twice its length."));
        return false;
    }
    const remix::Jump jump = remix::find(clip->path, clip->in / fps, clip->duration / fps, frames / fps);
    if (!jump.valid()) {
        emit message(tr("Couldn't find a place to remix this music."));
        return false;
    }
    const qint64 from = std::llround(jump.from * fps), to = from + (clip->duration - frames);
    const qint64 cut = clip->start + (from - clip->in);
    const qint64 sourceEnd = clip->in + clip->duration;
    const int track = clip->track;
    const qint64 fade = std::max<qint64>(2, std::llround(fps / 4));
    return edit(tr("Remix"), [&](TimelineState &state) {
        const QList<int> created = state.split({id}, cut);
        Clip *right = nullptr;
        for (Clip &c : state.clips)
            if (c.track == track && c.start == cut && c.id != id && (created.contains(c.id) || created.isEmpty()))
                right = &c;
        if (!right)
            return;
        right->in = to;
        right->duration = sourceEnd - to;
        state.setTransition(right->id, true, fade, "constantPower");
    });
}

// The stretches of `clip` louder than `thresholdDb`, in timeline frames.
static QVector<QPair<qint64, qint64>> loudSpans(const Clip &clip, double fps, double thresholdDb)
{
    AudioDecoder decoder(clip.path, 48000);
    if (!decoder.isOpen())
        return {{clip.start, clip.end()}};
    const int perFrame = std::max(1, int(48000 / fps));
    std::vector<float> buffer(size_t(perFrame) * 2);
    const double threshold = std::pow(10.0, thresholdDb / 20);
    QVector<QPair<qint64, qint64>> spans;
    qint64 runStart = -1;
    for (qint64 f = clip.start; f <= clip.end(); ++f) {
        bool loud = false;
        if (f < clip.end()) {
            decoder.read(std::llround(clip.sourceAt(double(f)) / fps * 48000), perFrame, buffer.data());
            double sum = 0;
            for (float v : buffer)
                sum += double(v) * v;
            loud = std::sqrt(sum / buffer.size()) > threshold;
        }
        if (loud && runStart < 0)
            runStart = f;
        else if (!loud && runStart >= 0) {
            spans.append({runStart, f});
            runStart = -1;
        }
    }
    return spans;
}

// A clip's level (dBFS RMS) for each timeline frame from `from`, `count`
// of them, from the channel(s) it plays; -120 where it has no sound.
static QVector<float> clipLevels(const Clip &clip, double fps, qint64 from, qint64 count)
{
    QVector<float> levels(count, -120.0f);
    const int source = qMax(2, clip.sourceChannels);
    const bool pick = clip.channels >= Clip::PickChannel && clip.channels < Clip::PairChannel;
    const bool pair = clip.channels >= Clip::PairChannel;
    const bool raw = pick || pair;
    const int rawChannels = pick ? qMax(source, clip.channels - Clip::PickChannel + 1)
                          : pair ? qMax(source, (clip.channels - Clip::PairChannel) * 2 + 2) : 2;
    AudioDecoder decoder(clip.path, 48000, rawChannels, raw);
    if (!decoder.isOpen())
        return levels;
    const int out = decoder.outputChannels();
    const int perFrame = std::max(1, int(48000 / fps));
    std::vector<float> buffer(size_t(perFrame) * out);
    for (qint64 i = 0; i < count; ++i) {
        const qint64 f = from + i;
        if (f < clip.start || f >= clip.end())
            continue;
        decoder.read(std::llround(clip.sourceAt(double(f)) / fps * 48000), perFrame, buffer.data());
        double sum = 0;
        for (int n = 0; n < perFrame; ++n) {
            const float *x = buffer.data() + size_t(n) * out;
            double v;
            if (pick)
                v = x[clip.channels - Clip::PickChannel];
            else if (pair)
                v = 0.5 * (x[(clip.channels - Clip::PairChannel) * 2] + x[(clip.channels - Clip::PairChannel) * 2 + 1]);
            else if (clip.channels == 1)
                v = x[0];
            else if (clip.channels == 2)
                v = x[1];
            else
                v = 0.5 * (x[0] + x[1]);
            sum += v * v;
        }
        const double rms = std::sqrt(sum / perFrame);
        levels[i] = rms > 1e-6 ? float(20 * std::log10(rms)) : -120.0f;
    }
    return levels;
}

QVector<QPair<int, int>> Timeline::crosstalkSpans(const QVector<QVector<float>> &levelsDb, int index, double marginDb,
                                                  double floorDb, int minFrames, int fillFrames)
{
    if (index < 0 || index >= levelsDb.size())
        return {};
    const QVector<float> &mine = levelsDb[index];
    const int count = int(mine.size());
    std::vector<bool> dip(size_t(count), false);
    for (int f = 0; f < count; ++f) {
        float loudest = -1000;
        for (int o = 0; o < levelsDb.size(); ++o)
            if (o != index && f < levelsDb[o].size())
                loudest = std::max(loudest, levelsDb[o][f]);
        // Someone else is talking, and this mic hears them only as bleed.
        dip[size_t(f)] = loudest > floorDb && mine[f] < loudest - marginDb;
    }
    // Close short gaps (a breath in the other speaker's line), then drop
    // short runs (a word overlapping), so the dips hold steady.
    QVector<QPair<int, int>> runs;
    for (int f = 0; f < count;) {
        if (!dip[size_t(f)]) {
            ++f;
            continue;
        }
        int end = f;
        while (end < count && dip[size_t(end)])
            ++end;
        if (!runs.isEmpty() && f - runs.last().second < fillFrames)
            runs.last().second = end;
        else
            runs.append({f, end});
        f = end;
    }
    QVector<QPair<int, int>> kept;
    for (const auto &run : runs)
        if (run.second - run.first >= minFrames)
            kept.append(run);
    return kept;
}

int Timeline::separateCrosstalk(const QVariantList &ids, double reduceDb, double marginDb, int fadeFrames)
{
    QVector<Clip> mics;
    for (const int id : idList(ids))
        if (const Clip *clip = m_state.find(id); clip && !clip->video && !clip->path.isEmpty() && m_state.editable(clip->track))
            mics.append(*clip);
    // Only mics that share time with another can hear one another.
    qint64 from = std::numeric_limits<qint64>::max(), to = 0;
    for (const Clip &clip : mics) {
        from = std::min(from, clip.start);
        to = std::max(to, clip.end());
    }
    bool overlap = false;
    for (int i = 0; i < mics.size(); ++i)
        for (int j = i + 1; j < mics.size(); ++j)
            overlap |= mics[i].start < mics[j].end() && mics[j].start < mics[i].end();
    if (mics.size() < 2 || !overlap) {
        emit message(tr("Select two or more audio clips recorded at the same time (one per mic) to separate their crosstalk."));
        return 0;
    }
    const double fps = m_state.fps();
    QVector<QVector<float>> levels;
    for (const Clip &clip : mics)
        levels.append(clipLevels(clip, fps, from, to - from));
    int changed = 0;
    edit(tr("Separate Crosstalk"), [&](TimelineState &state) {
        for (int i = 0; i < mics.size(); ++i) {
            Clip *clip = state.find(mics[i].id);
            Effect *volume = clip ? clip->effect("volume") : nullptr;
            if (!volume)
                continue;
            Param &level = volume->params["level"];
            // The level under the keys, as ducking keeps it: running it
            // again replaces the dips rather than adding to them.
            const double base = level.value;
            level.keys.clear();
            level.value = base;
            bool any = false;
            auto key = [&](double frame, double value) {
                if (frame < clip->start || frame > clip->end() - 1)
                    return;
                level.setKey(clip->sourceAt(frame), value, 0);
                any = true;
            };
            for (const auto &span : crosstalkSpans(levels, i, marginDb)) {
                const qint64 a = from + span.first, b = from + span.second;
                if (b <= clip->start || a >= clip->end())
                    continue;
                // Fades sit inside the span's ends, so the speaker's own
                // first and last syllables aren't dipped.
                if (a > clip->start)
                    key(std::max<double>(clip->start, a), base);
                key(std::min<double>(b - 1, std::max<double>(clip->start, a + fadeFrames)), base - reduceDb);
                key(std::max<double>(a, std::min<double>(clip->end() - 1, b - 1 - fadeFrames)), base - reduceDb);
                if (b < clip->end())
                    key(std::min<double>(clip->end() - 1, b - 1), base);
            }
            if (any)
                ++changed;
            else
                level.keys.clear();
        }
    });
    if (changed == 0)
        emit message(tr("No crosstalk found: no mic is clearly louder than another while they overlap."));
    return changed;
}

int Timeline::followEnvelope(const QVariantList &ids, double amountDb, bool invert, int releaseFrames)
{
    const Clip *key = nullptr;
    QList<int> targets;
    for (const int id : idList(ids)) {
        const Clip *clip = m_state.find(id);
        if (!clip || clip->video || clip->kind != "media")
            continue;
        targets.append(id);
        if (!key || clip->track < key->track || (clip->track == key->track && clip->start < key->start))
            key = clip;
    }
    if (!key || targets.size() < 2) {
        emit message(tr("Select the clip to follow, on the top track, and the clips whose volume should follow it."));
        return 0;
    }
    targets.removeAll(key->id);
    qint64 from = key->start, to = key->end();
    for (const int id : std::as_const(targets)) {
        const Clip *clip = m_state.find(id);
        from = std::min(from, clip->start);
        to = std::max(to, clip->end());
    }
    // The key's loudness, 0 at -60 dBFS or quieter up to 1 at its loudest,
    // following rises at once and falls over releaseFrames.
    const QVector<float> levels = clipLevels(*key, m_state.fps(), from, to - from);
    const float loudest = levels.isEmpty() ? -120 : *std::max_element(levels.begin(), levels.end());
    if (loudest <= -60) {
        emit message(tr("The clip to follow is silent."));
        return 0;
    }
    std::vector<double> envelope(size_t(levels.size()));
    const double fall = 1.0 / std::max(1, releaseFrames);
    double held = 0;
    for (int i = 0; i < levels.size(); ++i) {
        const double v = std::clamp((levels[i] + 60.0) / (loudest + 60.0), 0.0, 1.0);
        held = v >= held ? v : std::max(v, held - fall);
        envelope[size_t(i)] = held;
    }
    amountDb = std::clamp(amountDb, 0.0, 96.0);
    int changed = 0;
    edit(invert ? tr("Volume Follows Clip") : tr("Duck Under Clip"), [&](TimelineState &state) {
        for (const int id : std::as_const(targets)) {
            Clip *clip = state.find(id);
            Effect *volume = clip && state.editable(clip->track) ? clip->effect("volume") : nullptr;
            if (!volume)
                continue;
            Param &level = volume->params["level"];
            // Following again replaces the keys rather than adding to them.
            const double base = level.value;
            level.keys.clear();
            level.value = base;
            double last = 1e9;
            for (qint64 f = clip->start; f < clip->end(); ++f) {
                const double e = envelope[size_t(f - from)];
                const double gain = std::clamp(base - amountDb * (invert ? 1 - e : e), -96.0, 15.0);
                // Keys only where the level moves, plus the last frame.
                if (std::abs(gain - last) >= 0.5 || f == clip->end() - 1) {
                    level.setKey(clip->sourceAt(double(f)), gain, 0);
                    last = gain;
                }
            }
            ++changed;
        }
    });
    return changed;
}

int Timeline::duck(const QVariantList &ids, double reduceDb, int fadeFrames, const QStringList &against, double sensitivity)
{
    const QList<int> targets = idList(ids);
    // Where the clips to duck against play (or, with a sensitivity, are
    // loud: -20 dBFS at 0 down to -60 at 10), merged.
    QVector<QPair<qint64, qint64>> talk;
    for (const Clip &clip : m_state.clips) {
        if (clip.video || targets.contains(clip.id) || !against.contains(clip.soundType) || !clip.enabled
            || (clip.track >= 0 && clip.track < m_state.tracks.size() && m_state.tracks[clip.track].muted))
            continue;
        if (sensitivity >= 0)
            talk += loudSpans(clip, m_state.fps(), -20 - std::clamp(sensitivity, 0.0, 10.0) * 4);
        else
            talk.append({clip.start, clip.end()});
    }
    std::sort(talk.begin(), talk.end());
    QVector<QPair<qint64, qint64>> merged;
    for (const auto &span : talk) {
        if (!merged.isEmpty() && span.first <= merged.last().second + fadeFrames * 2)
            merged.last().second = std::max(merged.last().second, span.second);
        else
            merged.append(span);
    }
    if (merged.isEmpty()) {
        emit message(against == QStringList{"dialogue"} ? tr("Tag some clips as Dialogue first; ducking dips under them.")
                                                         : tr("Nothing to duck against: no clips of those types play."));
        return 0;
    }
    int ducked = 0;
    edit(tr("Duck"), [&](TimelineState &state) {
        for (const int id : targets) {
            Clip *clip = state.find(id);
            if (!clip || clip->video || !state.editable(clip->track))
                continue;
            Effect *volume = clip->effect("volume");
            if (!volume)
                continue;
            Param &level = volume->params["level"];
            // The level under the keys: ducking keeps it there, so ducking
            // again replaces the dips rather than adding to them.
            const double base = level.value;
            level.keys.clear();
            level.value = base;
            bool any = false;
            auto key = [&](double frame, double value) {
                if (frame < clip->start || frame > clip->end() - 1)
                    return;
                level.setKey(clip->sourceAt(frame), value, 0);
                any = true;
            };
            for (const auto &span : merged) {
                if (span.second <= clip->start || span.first >= clip->end())
                    continue;
                // A dip already under way where the clip starts, or still
                // down where it ends, has no fade on that side.
                if (span.first > clip->start)
                    key(std::max<double>(clip->start, span.first - fadeFrames), base);
                key(std::max<double>(clip->start, span.first), base - reduceDb);
                key(std::min<double>(clip->end() - 1, span.second), base - reduceDb);
                if (span.second < clip->end() - 1)
                    key(std::min<double>(clip->end() - 1, span.second + fadeFrames), base);
            }
            if (any)
                ++ducked;
            else
                level.keys.clear();
        }
    });
    return ducked;
}

namespace {

// A loudness envelope at 100 per second over the first two minutes, for
// lining cameras up by sound.
QVector<float> envelope(const QString &path, qint64 startUs)
{
    AudioDecoder decoder(path, 48000);
    QVector<float> out;
    if (!decoder.isOpen())
        return out;
    constexpr int hop = 480;
    std::vector<float> buffer(hop * 2);
    const qint64 first = startUs * 48 / 1000;
    for (int i = 0; i < 12000; ++i) {
        decoder.read(first + qint64(i) * hop, hop, buffer.data());
        double sum = 0;
        for (float v : buffer)
            sum += double(v) * v;
        out.append(float(std::sqrt(sum / buffer.size())));
    }
    // Rises only, so a clap stands out against steady sound.
    for (int i = out.size() - 1; i > 0; --i)
        out[i] = std::max(0.0f, out[i] - out[i - 1]);
    return out;
}

// How far (in 1/100 s) `b` lags `a`, by cross-correlation within ±60 s.
int lagBetween(const QVector<float> &a, const QVector<float> &b)
{
    int best = 0;
    double bestScore = -1;
    for (int lag = -6000; lag <= 6000; ++lag) {
        double score = 0;
        for (int i = 0; i < a.size(); i += 2) {
            const int j = i + lag;
            if (j >= 0 && j < b.size())
                score += double(a[i]) * b[j];
        }
        if (score > bestScore) {
            bestScore = score;
            best = lag;
        }
    }
    return best;
}

}

int Timeline::createMulticam(const QStringList &paths, const QString &name, bool syncByAudio)
{
    QVector<MediaInfo> cameras;
    QVector<qint64> ins;
    for (const QString &path : paths)
        if (const MediaInfo *info = m_pool->info(path); info && info->valid && info->hasVideo) {
            cameras.append(*info);
            ins.append(std::max<qint64>(0, m_pool->get(path).value("inUs").toLongLong()));
        }
    if (cameras.size() < 2) {
        emit message(tr("Pick two or more video clips for a multi-camera source sequence."));
        return 0;
    }
    // Where each camera starts in the sequence, in microseconds.
    QVector<qint64> starts(cameras.size(), 0);
    if (syncByAudio) {
        const QVector<float> reference = envelope(cameras[0].path, ins[0]);
        for (int i = 1; i < cameras.size(); ++i)
            if (cameras[i].hasAudio && cameras[0].hasAudio)
                starts[i] = -qint64(lagBetween(reference, envelope(cameras[i].path, ins[i]))) * 10'000;
    }
    const qint64 earliest = *std::min_element(starts.begin(), starts.end());
    TimelineState state = TimelineState::makeDefault(int(cameras.size()), int(cameras.size()));
    state.setFormat(cameras[0].width, cameras[0].height, cameras[0].fpsNum, cameras[0].fpsDen);
    state.multicam = true;
    const QVector<int> order = state.displayOrder();
    QVector<int> videoTracks, audioTracks;
    for (int t = 0; t < state.tracks.size(); ++t)
        (state.tracks[t].video ? videoTracks : audioTracks).append(t);
    for (int i = 0; i < cameras.size(); ++i) {
        const qint64 at = state.usToFrames(starts[i] - earliest);
        state.place(cameras[i], ins[i], -1, at, videoTracks[i], audioTracks[i], false);
        state.tracks[videoTracks[i]].name = QFileInfo(cameras[i].path).completeBaseName();
        // One camera's sound, as Premiere's default "Camera 1" audio.
        if (i > 0)
            state.tracks[audioTracks[i]].muted = true;
    }
    Q_UNUSED(order)
    SequenceEntry entry;
    entry.id = m_nextSequence++;
    entry.name = name.trimmed().isEmpty() ? QFileInfo(cameras[0].path).completeBaseName() + tr(" Multicam") : name.trimmed();
    entry.state = state;
    QVector<SequenceEntry> next = library();
    next.append(entry);
    editLibrary(tr("Create Multi-Camera Source Sequence"), next, m_active);
    return entry.id;
}

int Timeline::multicamClipAt(qint64 frame) const
{
    const Clip *best = nullptr;
    for (const Clip &clip : m_state.clips) {
        if (!clip.video || clip.kind != "sequence" || clip.angle < 0 || clip.start > frame || clip.end() <= frame)
            continue;
        const int index = entryIndex(clip.sequenceId);
        if (index < 0 || !m_sequences[index].state.multicam)
            continue;
        if (!best || clip.track == m_videoTarget || (best->track != m_videoTarget && clip.track > best->track))
            best = &clip;
    }
    return best ? best->id : 0;
}

QVariantList Timeline::multicamAngles(int id, qint64 frame) const
{
    QVariantList list;
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != "sequence")
        return list;
    const int index = entryIndex(clip->sequenceId);
    if (index < 0)
        return list;
    const TimelineState &inner = m_sequences[index].state;
    const qint64 innerFrame = inner.usToFrames(m_state.framesToUs(qint64(std::floor(clip->sourceAt(double(frame))))));
    int angle = 0;
    for (int t = 0; t < inner.tracks.size(); ++t) {
        if (!inner.tracks[t].video)
            continue;
        QVariantMap entry{{"angle", angle}, {"name", inner.tracks[t].name.isEmpty() ? tr("Camera %1").arg(angle + 1) : inner.tracks[t].name},
                          {"path", QString()}, {"us", -1}};
        if (const Clip *camera = inner.clipAt(t, innerFrame); camera && camera->kind == "media") {
            entry["path"] = camera->path;
            entry["us"] = inner.framesToUs(qint64(camera->sourceAt(double(innerFrame))));
        }
        list.append(entry);
        ++angle;
    }
    return list;
}

bool Timeline::switchAngle(int id, qint64 frame, int angle)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != "sequence" || frame < clip->start || frame >= clip->end())
        return false;
    return edit(tr("Switch Camera"), [&](TimelineState &state) {
        if (frame > clip->start)
            state.split({id}, frame);
        // The part that now starts at `frame` (or the whole clip) switches.
        for (Clip &c : state.clips)
            if (c.kind == "sequence" && c.track == clip->track && c.start == frame)
                c.angle = std::max(0, angle);
    });
}

bool Timeline::isMulticamClip(int id) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != "sequence")
        return false;
    const int index = entryIndex(clip->sequenceId);
    return index >= 0 && m_sequences[index].state.multicam;
}

bool Timeline::multicamEnabled(int id) const
{
    const Clip *clip = m_state.find(id);
    return isMulticamClip(id) && clip->angle >= 0;
}

bool Timeline::setMulticamEnabled(const QVariantList &ids, bool on)
{
    QList<int> list;
    for (const int id : expand(idList(ids)))
        if (isMulticamClip(id) && multicamEnabled(id) != on)
            list.append(id);
    if (list.isEmpty())
        return false;
    return edit(on ? tr("Enable Multi-Camera") : tr("Disable Multi-Camera"), [&](TimelineState &state) {
        for (const int id : list)
            if (Clip *clip = state.find(id))
                clip->angle = -1 - clip->angle;
    });
}

int Timeline::flattenMulticam(const QVariantList &ids)
{
    QList<int> list;
    for (const int id : expand(idList(ids)))
        if (isMulticamClip(id))
            list.append(id);
    if (list.isEmpty())
        return 0;
    int made = 0;
    edit(tr("Flatten Multi-Camera"), [&](TimelineState &state) {
        QHash<int, int> newLinks; // the nest's link → the link its pieces share
        for (const int id : std::as_const(list)) {
            const Clip *found = state.find(id);
            if (!found)
                continue;
            const Clip nest = *found;
            const TimelineState &inner = m_sequences[entryIndex(nest.sequenceId)].state;
            // Inner frames per outer frame, for sequences at different rates.
            const double rate = inner.fps() / state.fps();
            // Video shows the angle's camera track; sound comes from the
            // inner audio tracks that play (camera 1's, unless changed).
            QVector<int> sources;
            int seen = 0;
            const int angle = nest.angle >= 0 ? nest.angle : -1 - nest.angle;
            for (int t = 0; t < inner.tracks.size(); ++t) {
                const Track &track = inner.tracks[t];
                if (nest.video && track.video && seen++ == angle)
                    sources.append(t);
                if (!nest.video && !track.video && !track.muted && sources.isEmpty())
                    sources.append(t);
            }
            const double from = nest.sourceAt(double(nest.start)) * rate;
            const double to = from + double(nest.duration) * nest.speed * rate;
            QVector<Clip> pieces;
            for (const Clip &c : inner.clips) {
                if (!sources.contains(c.track) || c.end() <= from || c.start >= to)
                    continue;
                const double a = qMax(double(c.start), from), b = qMin(double(c.end()), to);
                Clip piece = c;
                piece.track = nest.track;
                piece.start = nest.start + std::llround((a - from) / rate / nest.speed);
                piece.duration = qMax<qint64>(1, std::llround((b - a) / rate / nest.speed));
                piece.in = std::llround((double(c.in) + (a - c.start) * c.speed) / rate);
                piece.speed = c.speed * nest.speed;
                piece.label = nest.label;
                piece.group = nest.group;
                piece.transIn = a == double(c.start) ? c.transIn : 0;
                piece.transOut = b == double(c.end()) ? c.transOut : 0;
                // The nest's own effects (Motion, Opacity, color) carry on.
                if (!nest.effects.isEmpty())
                    piece.effects = nest.effects;
                piece.markers.clear();
                pieces.append(piece);
            }
            state.clips.removeIf([&](const Clip &c) { return c.id == id; });
            for (Clip &piece : pieces) {
                piece.id = state.nextId++;
                piece.link = 0;
                if (nest.link) {
                    if (!newLinks.contains(nest.link))
                        newLinks.insert(nest.link, state.nextLink++);
                    piece.link = newLinks.value(nest.link);
                }
                state.clips.append(piece);
                ++made;
            }
        }
    });
    return made;
}

bool Timeline::breakoutToMono(int id, int channels)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->video || (channels > 0 ? channels : clip->layout()) < 2)
        return false;
    // Stereo splits into left and right; 5.1 and multichannel media into a
    // clip per source channel. The first stays put, the rest go on the
    // audio tracks below that take mono and are free over the clip, with
    // tracks added when there aren't enough.
    const int count = channels > 0 ? channels : clip->layout();
    const bool stereo = count == 2;
    return edit(tr("Breakout to Mono"), [&](TimelineState &state) {
        Clip *original = state.find(id);
        const Clip base = *original;
        // A 5.1 or adaptive track won't hold the mono clips: they all move.
        int previous = state.kindAccepts(state.tracks[base.track].kind, 1) ? base.track : -1;
        QSet<int> used;
        auto nextTrack = [&]() {
            const QVector<int> order = state.displayOrder();
            bool seen = previous < 0;
            for (const int track : order) {
                if (track == previous) {
                    seen = true;
                    continue;
                }
                if (!seen || used.contains(track) || state.tracks[track].video || !state.editable(track)
                    || !state.kindAccepts(state.tracks[track].kind, 1))
                    continue;
                bool free = true;
                for (const Clip &other : state.clips)
                    if (other.track == track && other.id != id && other.start < base.end() && other.end() > base.start)
                        free = false;
                if (free)
                    return track;
            }
            state.addTrack(false);
            return int(state.tracks.size()) - 1;
        };
        for (int channel = 0; channel < count; ++channel) {
            Clip part = base;
            part.sourceChannels = count;
            part.channels = stereo ? channel + 1 : Clip::PickChannel + channel;
            part.name = base.name + (stereo ? (channel == 0 ? QStringLiteral(" (L)") : QStringLiteral(" (R)"))
                                            : QStringLiteral(" (%1)").arg(channel + 1));
            if (channel == 0 && previous >= 0) {
                *state.find(id) = part;
                used.insert(previous);
                continue;
            }
            const int track = nextTrack();
            used.insert(track);
            previous = track;
            if (channel == 0) {
                part.track = track;
                *state.find(id) = part;
                continue;
            }
            part.id = state.nextId++;
            part.track = track;
            state.clips.append(part);
        }
    });
}

bool Timeline::breakoutToStereoPairs(int id, int channels)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->video || channels < 3)
        return false;
    const int pairs = (channels + 1) / 2;
    return edit(tr("Breakout to Stereo Pairs"), [&](TimelineState &state) {
        const Clip base = *state.find(id);
        QSet<int> used;
        // Each pair after the first on the next audio track down that takes
        // its layout and is free over the clip; tracks are added as needed.
        auto trackFor = [&](int layout, int after) {
            const QVector<int> order = state.displayOrder();
            bool seen = after < 0;
            for (const int track : order) {
                if (track == after) {
                    seen = true;
                    continue;
                }
                if (!seen || used.contains(track) || state.tracks[track].video || !state.editable(track)
                    || !state.kindAccepts(state.tracks[track].kind, layout))
                    continue;
                bool free = true;
                for (const Clip &other : state.clips)
                    if (other.track == track && other.id != id && other.start < base.end() && other.end() > base.start)
                        free = false;
                if (free)
                    return track;
            }
            state.addTrack(false);
            return int(state.tracks.size()) - 1;
        };
        int previous = base.track;
        for (int pair = 0; pair < pairs; ++pair) {
            Clip part = base;
            part.sourceChannels = channels;
            const bool single = 2 * pair + 1 >= channels;
            part.channels = single ? Clip::PickChannel + 2 * pair : Clip::PairChannel + pair;
            part.name = base.name + (single ? QStringLiteral(" (%1)").arg(2 * pair + 1)
                                            : QStringLiteral(" (%1+%2)").arg(2 * pair + 1).arg(2 * pair + 2));
            if (pair == 0 && state.kindAccepts(state.tracks[base.track].kind, 2)) {
                *state.find(id) = part;
                used.insert(base.track);
                continue;
            }
            const int track = trackFor(single ? 1 : 2, previous);
            used.insert(track);
            previous = track;
            part.track = track;
            if (pair == 0) {
                *state.find(id) = part;
                continue;
            }
            part.id = state.nextId++;
            state.clips.append(part);
        }
    });
}

QVariantList Timeline::audioEffectCatalog() const
{
    QVariantList list;
    for (const EffectDef &def : effects::catalog())
        if (!def.video && !def.intrinsic)
            list.append(QVariantMap{{"type", def.type}, {"name", def.name},
                                    {"category", def.category.mid(QStringLiteral("Audio Effects/").size())}});
    return list;
}

void Timeline::setTrackHeights(int kind, int height)
{
    for (int track = 0; track < m_state.tracks.size(); ++track)
        if (kind == 2 || m_state.tracks[track].video == (kind == 0))
            setTrackHeight(track, height);
}

bool Timeline::setMasterVolume(double db)
{
    return edit(tr("Master Volume"), [&](TimelineState &state) { state.masterVolume = qBound(-96.0, db, 15.0); },
                "master");
}

bool Timeline::addTrack(bool video)
{
    return edit(video ? tr("Add Video Track") : tr("Add Audio Track"), [&](TimelineState &state) { state.addTrack(video); });
}

bool Timeline::removeTrack(int track)
{
    const bool done = edit(tr("Delete Track"), [&](TimelineState &state) { state.removeTrack(track); });
    if (!done)
        emit message(tr("Only an empty track can be deleted, and one of each kind stays."));
    return done;
}

bool Timeline::addTracks(int videoCount, int videoAfter, int audioCount, int audioAfter, int submixCount, const QString &audioKind,
                         int submixAfter, const QString &submixKind)
{
    const bool done = edit(tr("Add Tracks"), [&](TimelineState &state) {
        state.addTracks(true, qBound(0, videoCount, 64), videoAfter);
        state.addTracks(false, qBound(0, audioCount, 64), audioAfter, audioKind);
        const int count = std::min(qBound(0, submixCount, 16), 16 - int(state.submixes.size()));
        if (count <= 0)
            return;
        const int at = submixAfter < 0 ? int(state.submixes.size()) : std::min(submixAfter, int(state.submixes.size()));
        // Submixes after the new ones move up: outputs and sends follow them.
        const auto shift = [&](int &index) {
            if (index >= at)
                index += count;
        };
        for (Track &track : state.tracks) {
            shift(track.output);
            for (Send &send : track.sends)
                shift(send.target);
        }
        for (int i = 0; i < count; ++i) {
            Track submix;
            submix.video = false;
            submix.kind = submixKind == "mono" || submixKind == "5.1" || submixKind == "adaptive" ? submixKind : QString();
            state.submixes.insert(at + i, submix);
        }
    });
    if (done)
        fixTargets();
    return done;
}

bool Timeline::deleteTracks(const QVariantList &list)
{
    QList<int> doomed;
    for (const QVariant &v : list)
        doomed.append(v.toInt());
    return edit(tr("Delete Tracks"), [&](TimelineState &state) { state.deleteTracks(doomed); });
}

bool Timeline::deleteEmptyTracks()
{
    QList<int> empty;
    for (int t = 0; t < m_state.tracks.size(); ++t)
        if (m_state.clipsOnTrack(t).isEmpty())
            empty.append(t);
    const bool done = edit(tr("Delete Empty Tracks"), [&](TimelineState &state) { state.deleteTracks(empty); });
    if (!done)
        emit message(tr("There are no empty tracks to delete."));
    return done;
}

void Timeline::setTrackKeyframes(int track, const QString &mode)
{
    if (!m_state.validTrack(track))
        return;
    const QString value = mode == "track" || mode == "trackPan" || mode == "none" || mode == "timeRemap" ? mode : QString();
    if (m_state.tracks[track].keyframes == value)
        return;
    m_state.tracks[track].keyframes = value;
    if (const int index = entryIndex(m_active); index >= 0)
        m_sequences[index].state.tracks = m_state.tracks;
    // The bands on the track show something else now.
    for (int row = 0; row < m_state.clips.size(); ++row)
        if (m_state.clips[row].track == track)
            emit dataChanged(index(row), index(row), {BandRole});
    emit tracksChanged();
    emit viewEdited();
}

bool Timeline::setSyncLockAll(bool video, bool on)
{
    return edit(tr("Sync Lock"), [&](TimelineState &state) {
        for (Track &track : state.tracks)
            if (track.video == video)
                track.syncLock = on;
    });
}

bool Timeline::toggleTargetedFlag(bool video, const QString &flag)
{
    QList<int> tracks;
    for (const QVariant &v : targetedTracksVariant())
        if (const int t = v.toInt(); t >= 0 && t < m_state.tracks.size() && m_state.tracks[t].video == video)
            tracks.append(t);
    if (tracks.isEmpty())
        return false;
    auto has = [&](int t) {
        const Track &track = m_state.tracks[t];
        return flag == "hidden" ? track.hidden : flag == "muted" ? track.muted : flag == "solo" ? track.solo : false;
    };
    const bool on = !std::all_of(tracks.begin(), tracks.end(), has);
    return edit(tr("Track Setting"), [&](TimelineState &state) {
        for (int t : tracks)
            state.setTrackFlag(t, flag, on);
    });
}

bool Timeline::setFlagAll(bool video, const QString &flag, bool on)
{
    return edit(tr("Track Setting"), [&](TimelineState &state) {
        for (int t = 0; t < state.tracks.size(); ++t)
            if (state.tracks[t].video == video)
                state.setTrackFlag(t, flag, on);
    });
}

bool Timeline::joinThroughEdits(const QVariantList &ids)
{
    QList<int> list = idList(ids);
    if (list.isEmpty())
        for (const Clip &clip : m_state.clips)
            list.append(clip.id);
    const bool done = edit(tr("Join Through Edits"), [&](TimelineState &state) { state.joinThroughEdits(list); });
    if (!done)
        emit message(tr("There are no through edits to join."));
    return done;
}

int Timeline::throughEditCount(const QVariantList &ids) const
{
    QList<int> list = idList(ids);
    if (list.isEmpty())
        for (const Clip &clip : m_state.clips)
            list.append(clip.id);
    QSet<QPair<int, int>> found;
    for (const int id : m_state.withLinked(list)) {
        const Clip *clip = m_state.find(id);
        if (!clip)
            continue;
        if (const Clip *before = m_state.adjacentBefore(*clip); before && m_state.isThroughEdit(*before, *clip))
            found.insert({before->id, clip->id});
        if (const Clip *after = m_state.adjacentAfter(*clip); after && m_state.isThroughEdit(*clip, *after))
            found.insert({clip->id, after->id});
    }
    return int(found.size());
}

bool Timeline::setWorkArea(qint64 in, qint64 out)
{
    return edit(tr("Set Work Area"), [&](TimelineState &state) { state.setWorkArea(in, out); });
}

bool Timeline::addClipMarker(int id, qint64 frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || frame < clip->start || frame >= clip->end())
        return false;
    const qint64 at = std::llround(clip->sourceAt(double(frame)));
    return edit(tr("Add Clip Marker"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        for (const Marker &m : std::as_const(c->markers))
            if (m.frame == at)
                return;
        Marker marker;
        marker.frame = at;
        c->markers.append(marker);
        std::sort(c->markers.begin(), c->markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
    });
}

bool Timeline::removeClipMarker(int id, qint64 sourceFrame)
{
    return edit(tr("Clear Clip Marker"), [&](TimelineState &state) {
        if (Clip *c = state.find(id))
            c->markers.removeIf([&](const Marker &m) { return m.frame == sourceFrame; });
    });
}

qint64 Timeline::moveClipMarker(int id, qint64 sourceFrame, qint64 to)
{
    const Clip *clip = m_state.find(id);
    if (!clip || std::none_of(clip->markers.begin(), clip->markers.end(), [&](const Marker &m) { return m.frame == sourceFrame; }))
        return -1;
    const qint64 at = std::llround(clip->sourceAt(double(std::clamp(to, clip->start, clip->end() - 1))));
    if (at == sourceFrame)
        return at;
    // Another marker already there: stay put.
    if (std::any_of(clip->markers.begin(), clip->markers.end(), [&](const Marker &m) { return m.frame == at; }))
        return sourceFrame;
    const bool done = edit(tr("Move Clip Marker"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        for (Marker &m : c->markers)
            if (m.frame == sourceFrame)
                m.frame = at;
        std::sort(c->markers.begin(), c->markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
    }, QStringLiteral("clipMarker:%1").arg(id));
    return done ? at : -1;
}

bool Timeline::editClipMarker(int id, qint64 sourceFrame, const QString &name, const QString &comment, int color)
{
    const Clip *clip = m_state.find(id);
    if (!clip || std::none_of(clip->markers.begin(), clip->markers.end(), [&](const Marker &m) { return m.frame == sourceFrame; }))
        return false;
    return edit(tr("Edit Clip Marker"), [&](TimelineState &state) {
        for (Marker &m : state.find(id)->markers)
            if (m.frame == sourceFrame) {
                m.name = name;
                m.comment = comment;
                m.color = std::clamp(color, 0, 7);
            }
    });
}

QVariantList Timeline::clipMarkerList(int id) const
{
    QVariantList list;
    const Clip *clip = m_state.find(id);
    if (!clip)
        return list;
    for (const Marker &m : clip->markers)
        list.append(QVariantMap{{"frame", m.frame}, {"at", qint64(std::llround(clip->frameAt(double(m.frame))))}, {"name", m.name},
                                {"comment", m.comment}, {"color", m.color}});
    return list;
}

// A bus's volume or pan automation; the Mix track (kMasterBus) has volume only.
static Param *automationParam(TimelineState &state, int track, const QString &key)
{
    if (track == TimelineState::kMasterBus)
        return key == "volume" ? &state.masterAuto : nullptr;
    Track *t = state.bus(track);
    return t ? (key == "pan" ? &t->panAuto : &t->volumeAuto) : nullptr;
}

QVariantList Timeline::trackAutomationKeys(int track, const QString &key) const
{
    const Param *param = automationParam(const_cast<TimelineState &>(m_state), track, key);
    if (!param)
        return {};
    QVariantList list;
    for (const Keyframe &k : param->keys)
        list.append(QVariantMap{{"frame", k.time}, {"value", k.value}});
    return list;
}

bool Timeline::removeTrackAutomationKey(int track, const QString &key, double frame)
{
    return edit(tr("Delete Track Keyframe"), [&](TimelineState &state) {
        if (Param *param = automationParam(state, track, key))
            param->keys.removeIf([&](const Keyframe &k) { return std::abs(k.time - frame) < 0.5; });
    });
}

bool Timeline::moveTrackAutomationKey(int track, const QString &key, double fromFrame, double toFrame, double value)
{
    return edit(tr("Move Track Keyframe"), [&](TimelineState &state) {
        if (Param *param = automationParam(state, track, key))
            param->moveKey(fromFrame, qMax(0.0, toFrame), key == "pan" ? qBound(-100.0, value, 100.0) : qBound(-96.0, value, 15.0));
    }, QString("automationKey:%1:%2").arg(track).arg(key));
}

bool Timeline::toggleMarker(qint64 frame)
{
    return edit(tr("Marker"), [&](TimelineState &state) { state.toggleMarker(frame); });
}

bool Timeline::editMarker(qint64 frame, qint64 newFrame, qint64 duration, const QString &name, const QString &comment, int color)
{
    return edit(tr("Edit Marker"), [&](TimelineState &state) {
        Marker marker{newFrame, duration, name, comment, color};
        if (const int index = state.markerAt(frame); index >= 0) {
            marker.type = state.markers[index].type;
            marker.url = state.markers[index].url;
            marker.target = state.markers[index].target;
        }
        state.setMarker(frame, marker);
    }, QString("marker:%1").arg(frame));
}

bool Timeline::setMarkerType(qint64 frame, const QString &type, const QString &url, const QString &target)
{
    const int index = m_state.markerAt(frame);
    if (index < 0)
        return false;
    return edit(tr("Edit Marker"), [&](TimelineState &state) {
        Marker marker = state.markers[index];
        marker.type = type == "Comment" ? QString() : type;
        marker.url = marker.type == "Web Link" ? url : QString();
        marker.target = marker.type == "Web Link" ? target : QString();
        state.setMarker(frame, marker);
    }, QString("marker:%1").arg(frame));
}

bool Timeline::addTypedMarker(qint64 frame, const QString &type)
{
    if (m_state.markerAt(frame) < 0 && !addMarker(frame))
        return false;
    return setMarkerType(frame, type, {}, {});
}

bool Timeline::removeMarker(qint64 frame)
{
    return edit(tr("Clear Marker"), [&](TimelineState &state) { state.removeMarker(frame); });
}

bool Timeline::clearMarkers()
{
    return edit(tr("Clear All Markers"), [&](TimelineState &state) { state.markers.clear(); });
}

int Timeline::importLabels(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return 0;
    const double fps = m_state.fps();
    QVector<Marker> labels;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        // A "\\" line carries a spectral label's frequencies: not kept.
        if (line.isEmpty() || line.startsWith('\\'))
            continue;
        const QStringList parts = line.split('\t');
        bool okStart = false, okEnd = false;
        const double start = parts.value(0).toDouble(&okStart), end = parts.value(1).toDouble(&okEnd);
        if (!okStart || !okEnd || start < 0 || !std::isfinite(start) || !std::isfinite(end))
            continue;
        Marker m;
        m.frame = qint64(std::llround(start * fps));
        m.duration = std::max<qint64>(0, qint64(std::llround(end * fps)) - m.frame);
        m.name = parts.mid(2).join('\t');
        labels.append(m);
    }
    if (labels.isEmpty())
        return 0;
    const bool done = edit(tr("Import Labels"), [&](TimelineState &state) {
        for (const Marker &m : std::as_const(labels)) {
            auto at = std::lower_bound(state.markers.begin(), state.markers.end(), m.frame, [](const Marker &a, qint64 f) { return a.frame < f; });
            if (at != state.markers.end() && at->frame == m.frame) {
                at->duration = m.duration;
                at->name = m.name;
            } else {
                state.markers.insert(at, m);
            }
        }
    });
    return done ? int(labels.size()) : 0;
}

bool Timeline::addLabel(qint64 frame, qint64 duration, const QString &name)
{
    if (frame < 0 || m_state.markerAt(frame) >= 0)
        return false;
    return edit(tr("Add Label"), [&](TimelineState &state) {
        Marker m;
        m.frame = frame;
        m.duration = std::max<qint64>(0, duration);
        m.name = name;
        auto at = std::lower_bound(state.markers.begin(), state.markers.end(), frame, [](const Marker &a, qint64 f) { return a.frame < f; });
        state.markers.insert(at, m);
    });
}

bool Timeline::exportLabels(const QString &path) const
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    const double fps = m_state.fps();
    for (const Marker &m : m_state.markers) {
        const QString name = QString(m.name).replace('\t', ' ').replace('\n', ' ');
        file.write(QStringLiteral("%1\t%2\t%3\n").arg(double(m.frame) / fps, 0, 'f', 6).arg(double(m.frame + m.duration) / fps, 0, 'f', 6).arg(name).toUtf8());
    }
    return file.commit();
}

bool Timeline::addMarker(qint64 frame)
{
    if (m_state.markerAt(frame) >= 0)
        return false;
    return edit(tr("Add Marker"), [&](TimelineState &state) { state.toggleMarker(frame); });
}

int Timeline::markerIndexAt(qint64 frame) const
{
    return m_state.markerAt(frame);
}

bool Timeline::setInPoint(qint64 frame)
{
    return edit(tr("Mark In"), [&](TimelineState &state) {
        state.setInOut(frame, state.outPoint > frame ? state.outPoint : -1);
    });
}

bool Timeline::setOutPoint(qint64 frame)
{
    return edit(tr("Mark Out"), [&](TimelineState &state) {
        state.setInOut(state.inPoint >= 0 && state.inPoint < frame ? state.inPoint : -1, frame);
    });
}

bool Timeline::setInOutRange(qint64 in, qint64 out)
{
    if (in < 0 || out <= in)
        return false;
    return edit(tr("Move In/Out"), [&](TimelineState &state) { state.setInOut(in, out); });
}

bool Timeline::clearInOut()
{
    return edit(tr("Clear In and Out"), [&](TimelineState &state) { state.setInOut(-1, -1); });
}

bool Timeline::markClip(qint64 frame)
{
    const Clip *clip = m_videoTargeted ? m_state.clipAt(m_videoTarget, frame) : nullptr;
    if (!clip && m_audioTargeted)
        clip = m_state.clipAt(m_audioTarget, frame);
    if (!clip)
        return false;
    const qint64 in = clip->start, out = clip->end();
    return edit(tr("Mark Clip"), [&](TimelineState &state) { state.setInOut(in, out); });
}

// ---- Clipboard ------------------------------------------------------------------

bool Timeline::copySelection()
{
    m_effectClipboard.clear();
    QVector<Clip> clips;
    qint64 first = std::numeric_limits<qint64>::max();
    for (const Clip &clip : m_state.clips)
        if (m_selection.contains(clip.id)) {
            clips.append(clip);
            first = qMin(first, clip.start);
        }
    if (clips.isEmpty())
        return false;
    for (Clip &clip : clips)
        clip.start -= first;
    m_clipboard = clips;
    return true;
}

bool Timeline::cutSelection(bool ripple)
{
    return copySelection() && deleteSelection(ripple);
}

bool Timeline::paste(qint64 frame, bool insert, bool toTargets)
{
    if (m_clipboard.isEmpty())
        return false;
    QVector<Clip> source = m_clipboard;
    if (toTargets) {
        const QList<int> targets = targetedTracks();
        for (const bool video : {true, false}) {
            int lowestTarget = INT_MAX, lowestCopied = INT_MAX;
            for (const int track : targets)
                if (m_state.validTrack(track) && m_state.tracks[track].video == video)
                    lowestTarget = qMin(lowestTarget, m_state.trackNumber(track));
            for (const Clip &clip : source)
                if (clip.video == video)
                    lowestCopied = qMin(lowestCopied, qMax(1, m_state.trackNumber(clip.track)));
            if (lowestTarget == INT_MAX || lowestCopied == INT_MAX)
                continue;
            const int shift = lowestTarget - lowestCopied;
            for (Clip &clip : source)
                if (clip.video == video)
                    clip.track = m_state.trackOfKind(video, qMax(1, m_state.trackNumber(clip.track)) + shift);
        }
    }
    QList<int> ids;
    edit(insert ? tr("Paste Insert") : tr("Paste"), [&](TimelineState &state) { ids = state.paste(source, frame, insert); });
    setSelection(QSet<int>(ids.begin(), ids.end()));
    return !ids.isEmpty();
}

bool Timeline::pasteAttributes()
{
    if (m_clipboard.isEmpty() || m_selection.isEmpty())
        return false;
    // Motion, Opacity, Volume, Panner and every added effect from the first
    // copied clip of each kind.
    const Clip *videoSource = nullptr, *audioSource = nullptr;
    for (const Clip &clip : m_clipboard)
        (clip.video ? videoSource : audioSource) = (clip.video ? videoSource : audioSource) ? (clip.video ? videoSource : audioSource) : &clip;
    const QList<int> ids(m_selection.begin(), m_selection.end());
    return edit(tr("Paste Attributes"), [&](TimelineState &state) {
        for (const int id : ids) {
            Clip *clip = state.find(id);
            const Clip *source = clip ? (clip->video ? videoSource : audioSource) : nullptr;
            if (!clip || !source || !state.editable(clip->track))
                continue;
            QVector<Effect> effectsList;
            if (const Effect *text = clip->effect("text"))
                effectsList.append(*text);
            for (const Effect &effect : source->effects)
                if (effect.type != "text")
                    effectsList.append(effect);
            clip->effects = effectsList;
        }
    });
}

namespace {
// The first copied clip of each kind: where pasted attributes come from.
const Clip *clipboardSource(const QVector<Clip> &clipboard, bool video)
{
    for (const Clip &clip : clipboard)
        if (clip.video == video)
            return &clip;
    return nullptr;
}

// An effect moved from one clip to another: its keys keep their distance
// from the clip's start, or with `scale` their share of its length.
Effect retimed(Effect effect, const Clip &from, const Clip &to, bool scale)
{
    if (effect.type == "timeRemap")
        return effect;
    for (Param &param : effect.params)
        for (Keyframe &key : param.keys) {
            const double offset = from.frameAt(key.time) - from.start;
            const double at = scale ? offset * to.duration / qMax<qint64>(1, from.duration) : offset;
            key.time = to.sourceAt(to.start + at);
        }
    return effect;
}

// Effects put on other clips (Paste of a copied effect, or one dragged from
// Effect Controls): fixed ones (Motion, Volume...) replace the clip's own,
// added ones go after its effects. Only onto clips of the same kind.
void putEffects(TimelineState &state, const Clip &source, const QVector<Effect> &list, const QList<int> &ids)
{
    for (const int id : ids) {
        Clip *clip = state.find(id);
        if (!clip || clip->id == source.id || clip->video != source.video || !state.editable(clip->track))
            continue;
        const Clip target = *clip;
        for (const Effect &effect : list) {
            const EffectDef *def = effects::find(effect.type);
            const Effect moved = retimed(effect, source, target, false);
            Effect *mine = def && def->intrinsic ? clip->effect(effect.type) : nullptr;
            if (mine)
                *mine = moved;
            else
                clip->effects.append(moved);
        }
    }
}

const QStringList videoAttributes = {"motion", "opacity", "timeRemap"};
const QStringList audioAttributes = {"volume", "channelGain", "panner"};
}

bool Timeline::copyEffects(int clipId, const QVariantList &indices)
{
    const Clip *clip = m_state.find(clipId);
    if (!clip)
        return false;
    QVector<Effect> list;
    for (const QVariant &v : indices) {
        const int i = v.toInt();
        if (i >= 0 && i < clip->effects.size() && clip->effects[i].type != "text")
            list.append(clip->effects[i]);
    }
    if (list.isEmpty())
        return false;
    m_effectClipboard = list;
    m_effectSource = *clip;
    return true;
}

bool Timeline::pasteEffects(const QVariantList &ids)
{
    const QList<int> list = idList(ids);
    if (m_effectClipboard.isEmpty() || list.isEmpty())
        return false;
    const QVector<Effect> effectsList = m_effectClipboard;
    const Clip source = m_effectSource;
    return edit(effectsList.size() == 1 ? tr("Paste Effect") : tr("Paste Effects"),
                [&](TimelineState &state) { putEffects(state, source, effectsList, list); });
}

bool Timeline::applyEffectsFrom(int sourceId, const QVariantList &indices, const QVariantList &ids)
{
    const Clip *clip = m_state.find(sourceId);
    if (!clip)
        return false;
    const Clip source = *clip;
    QVector<Effect> effectsList;
    for (const QVariant &v : indices) {
        const int i = v.toInt();
        if (i >= 0 && i < source.effects.size() && source.effects[i].type != "text")
            effectsList.append(source.effects[i]);
    }
    const QList<int> list = idList(ids);
    if (effectsList.isEmpty() || list.isEmpty())
        return false;
    return edit(tr("Apply Effect"), [&](TimelineState &state) { putEffects(state, source, effectsList, list); });
}

QVariantList Timeline::clipboardAttributes() const
{
    QVariantList list;
    for (const bool video : {true, false}) {
        const Clip *source = clipboardSource(m_clipboard, video);
        if (!source)
            continue;
        const QString prefix = video ? QStringLiteral("v:") : QStringLiteral("a:");
        for (const QString &type : video ? videoAttributes : audioAttributes)
            if (const EffectDef *def = effects::find(type))
                list.append(QVariantMap{{"key", prefix + type}, {"name", def->name}, {"video", video}});
        for (int i = 0; i < source->effects.size(); ++i) {
            const Effect &effect = source->effects[i];
            const EffectDef *def = effects::find(effect.type);
            if (!def || def->intrinsic || effect.type == "text")
                continue;
            list.append(QVariantMap{{"key", prefix + "fx:" + QString::number(i)}, {"name", def->name}, {"video", video}});
        }
    }
    return list;
}

bool Timeline::pasteAttributesWith(const QStringList &keys, bool scaleTimes)
{
    if (m_clipboard.isEmpty() || m_selection.isEmpty() || keys.isEmpty())
        return false;
    const QList<int> ids(m_selection.begin(), m_selection.end());
    const QVector<Clip> clipboard = m_clipboard;
    return edit(tr("Paste Attributes"), [&](TimelineState &state) {
        for (const int id : ids) {
            Clip *clip = state.find(id);
            if (!clip || !state.editable(clip->track))
                continue;
            const Clip *source = clipboardSource(clipboard, clip->video);
            if (!source)
                continue;
            const QString prefix = clip->video ? QStringLiteral("v:") : QStringLiteral("a:");
            const Clip target = *clip;
            auto retime = [&](const Effect &effect) { return retimed(effect, *source, target, scaleTimes); };
            for (const QString &type : clip->video ? videoAttributes : audioAttributes) {
                if (!keys.contains(prefix + type))
                    continue;
                const Effect *from = source->effect(type);
                const Effect pasted = retime(from ? *from : effects::make(type));
                if (Effect *mine = clip->effect(type))
                    *mine = pasted;
                else
                    clip->effects.append(pasted);
            }
            for (int i = 0; i < source->effects.size(); ++i)
                if (keys.contains(prefix + "fx:" + QString::number(i)))
                    clip->effects.append(retime(source->effects[i]));
        }
    });
}

QVariantList Timeline::attributesOf(const QVariantList &ids) const
{
    // The effects Remove Attributes can take off: every added effect, and
    // the fixed ones (Motion, Opacity, Volume, Panner...) once they differ
    // from their defaults; Speed when a clip plays at another rate.
    QStringList seen;
    QVariantList list;
    auto add = [&](const QString &type, const QString &name, bool video) {
        if (seen.contains(type))
            return;
        seen.append(type);
        list.append(QVariantMap{{"type", type}, {"name", name}, {"video", video}});
    };
    for (const int id : idList(ids)) {
        const Clip *clip = m_state.find(id);
        if (!clip)
            continue;
        if (std::abs(clip->speed - 1) > 1e-6 || clip->reverse)
            add("speed", tr("Speed"), clip->video);
        for (const Effect &effect : clip->effects) {
            const EffectDef *def = effects::find(effect.type);
            if (!def || effect.type == "text")
                continue;
            if (def->intrinsic && effect.params.isEmpty() && effect.strings.isEmpty() && effect.enabled)
                continue;
            add(effect.type, def->name, clip->video);
        }
    }
    return list;
}

bool Timeline::removeAttributes(const QVariantList &ids, const QStringList &types)
{
    const QList<int> list = idList(ids);
    return edit(tr("Remove Attributes"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !state.editable(clip->track))
                continue;
            if (types.contains("speed") && (std::abs(clip->speed - 1) > 1e-6 || clip->reverse))
                state.setSpeed({id}, 1, false, false);
            QVector<Effect> kept;
            for (Effect effect : clip->effects) {
                const EffectDef *def = effects::find(effect.type);
                if (!types.contains(effect.type) || !def) {
                    kept.append(effect);
                } else if (def->intrinsic) {
                    // Fixed effects stay, back at their defaults.
                    effect.params.clear();
                    effect.strings.clear();
                    effect.enabled = true;
                    kept.append(effect);
                }
            }
            clip->effects = kept;
        }
    });
}

void Timeline::selectLabelGroup()
{
    // Every clip wearing a label one of the selected clips wears (a clip
    // without its own label wears its kind's default, told apart by -1).
    QSet<int> labels;
    for (const int id : m_selection)
        if (const Clip *clip = m_state.find(id))
            labels.insert(clip->label);
    if (labels.isEmpty())
        return;
    QSet<int> ids;
    for (const Clip &clip : m_state.clips)
        if (labels.contains(clip.label) && (clip.label >= 0 || [&] {
                for (const int id : m_selection)
                    if (const Clip *picked = m_state.find(id); picked && picked->label < 0 && picked->kind == clip.kind
                                                                && picked->video == clip.video)
                        return true;
                return false;
            }()))
            ids.insert(clip.id);
    setSelection(ids);
}

QStringList Timeline::usedMedia() const
{
    QSet<QString> used;
    for (const SequenceEntry &entry : library())
        for (const Clip &clip : entry.state.clips)
            if (!clip.path.isEmpty())
                used.insert(clip.path);
    return QStringList(used.begin(), used.end());
}

// ---- Effects ----------------------------------------------------------------------

bool Timeline::addEffect(const QVariantList &ids, const QString &type)
{
    const QList<int> list = idList(ids);
    const EffectDef *def = effects::find(type);
    if (!def)
        return false;
    const bool done = edit(tr("Apply %1").arg(def->name), [&](TimelineState &state) {
        for (const int id : list)
            state.addEffect(id, type);
    });
    if (!done)
        emit message(def->video ? tr("Select a video clip to apply %1.").arg(def->name)
                                : tr("Select an audio clip to apply %1.").arg(def->name));
    return done;
}

QVariantList Timeline::masterEffects(const QString &path) const
{
    QVariantList list;
    const QVector<Effect> effectsHere = m_state.masterEffects.value(path);
    for (int i = 0; i < effectsHere.size(); ++i) {
        const Effect &effect = effectsHere[i];
        const EffectDef *def = effects::find(effect.type);
        if (!def)
            continue;
        QVariantList params;
        for (const ParamDef &p : def->params)
            params.append(QVariantMap{{"key", p.key}, {"label", p.label}, {"value", effect.param(p.key, 0)},
                                      {"defaultValue", p.defaultValue}, {"min", p.min}, {"max", p.max}, {"step", p.step},
                                      {"decimals", p.decimals}, {"suffix", p.suffix}, {"choices", p.choices}});
        list.append(QVariantMap{{"index", i}, {"type", effect.type}, {"name", def->name}, {"enabled", effect.enabled},
                                {"video", def->video}, {"params", params}});
    }
    return list;
}

void Timeline::applyMasterEffects(const QHash<QString, QVector<Effect>> &map)
{
    m_state.masterEffects = map;
    for (SequenceEntry &entry : m_sequences)
        entry.state.masterEffects = map;
    emit changed();
    emit stateChanged();
}

bool Timeline::editMasterEffects(const QString &label, const std::function<bool(QVector<Effect> &)> &change, const QString &path,
                                 const QString &mergeKey)
{
    if (m_readOnly) {
        emit message(tr("The project is read-only: turn off Project > Project Read-Only to edit."));
        return false;
    }
    auto next = m_state.masterEffects;
    QVector<Effect> list = next.value(path);
    if (!change(list))
        return false;
    if (list.isEmpty())
        next.remove(path);
    else
        next.insert(path, list);
    if (next == m_state.masterEffects)
        return false;
    m_undo.push(new MasterCommand(this, m_state.masterEffects, next, label, mergeKey, m_gesture));
    return true;
}

bool Timeline::addMasterEffect(const QString &path, const QString &type)
{
    const EffectDef *def = effects::find(type);
    if (!def || def->intrinsic || def->layer || path.isEmpty())
        return false;
    return editMasterEffects(tr("Apply %1 to Master Clip").arg(def->name), [&](QVector<Effect> &list) {
        list.append(effects::make(type));
        return true;
    }, path);
}

bool Timeline::removeMasterEffect(const QString &path, int index)
{
    return editMasterEffects(tr("Remove Master Clip Effect"), [&](QVector<Effect> &list) {
        if (index < 0 || index >= list.size())
            return false;
        list.removeAt(index);
        return true;
    }, path);
}

bool Timeline::setMasterParam(const QString &path, int index, const QString &key, double value)
{
    return editMasterEffects(tr("Master Clip Effect"), [&](QVector<Effect> &list) {
        if (index < 0 || index >= list.size())
            return false;
        Effect &e = list[index];
        const EffectDef *def = effects::find(e.type);
        double v = value;
        for (const ParamDef &p : def ? def->params : QVector<ParamDef>{})
            if (p.key == key)
                v = qBound(p.min, value, p.max);
        e.params[key].value = v;
        e.params[key].keys.clear();
        return true;
    }, path, QString("master:%1:%2:%3").arg(path).arg(index).arg(key));
}

bool Timeline::setMasterEffectEnabled(const QString &path, int index, bool enabled)
{
    return editMasterEffects(enabled ? tr("Enable Master Clip Effect") : tr("Disable Master Clip Effect"), [&](QVector<Effect> &list) {
        if (index < 0 || index >= list.size())
            return false;
        list[index].enabled = enabled;
        return true;
    }, path);
}

bool Timeline::setMasterEffectsEnabled(const QStringList &paths, bool enabled)
{
    if (m_readOnly)
        return false;
    auto next = m_state.masterEffects;
    for (const QString &path : paths) {
        auto it = next.find(path);
        if (it != next.end())
            for (Effect &e : *it)
                e.enabled = enabled;
    }
    if (next == m_state.masterEffects)
        return false;
    m_undo.push(new MasterCommand(this, m_state.masterEffects, next,
                                  enabled ? tr("Enable Masterclip Effects") : tr("Disable Masterclip Effects"), QString()));
    return true;
}

bool Timeline::masterEffectsEnabled(const QString &path) const
{
    const QVector<Effect> list = m_state.masterEffects.value(path);
    return std::any_of(list.begin(), list.end(), [](const Effect &e) { return e.enabled; });
}

bool Timeline::removeEffect(int id, int index)
{
    return edit(tr("Remove Effect"), [&](TimelineState &state) { state.removeEffect(id, index); });
}

bool Timeline::moveEffect(int id, int index, int to)
{
    return edit(tr("Reorder Effects"), [&](TimelineState &state) { state.moveEffect(id, index, to); });
}

bool Timeline::setEffectEnabled(int id, int index, bool enabled)
{
    return edit(enabled ? tr("Enable Effect") : tr("Disable Effect"),
                [&](TimelineState &state) { state.setEffectEnabled(id, index, enabled); });
}

namespace {
bool bypassable(const Effect &e)
{
    const EffectDef *def = effects::find(e.type);
    return def && !def->video && !def->intrinsic && e.type != QLatin1String("volume") && e.type != QLatin1String("panner")
           && e.type != QLatin1String("channelGain");
}
}

bool Timeline::setAudioEffectsEnabled(const QVariantList &ids, bool enabled)
{
    bool any = false;
    for (const int id : idList(ids))
        if (const Clip *clip = m_state.find(id); clip && !clip->video)
            for (const Effect &e : clip->effects)
                any |= bypassable(e) && e.enabled != enabled;
    if (!any)
        return false;
    return edit(enabled ? tr("Enable Audio Effects") : tr("Bypass Audio Effects"), [&](TimelineState &state) {
        for (const int id : idList(ids))
            if (const Clip *clip = state.find(id); clip && !clip->video && state.editable(clip->track))
                for (int i = 0; i < clip->effects.size(); ++i)
                    if (bypassable(clip->effects[i]))
                        state.setEffectEnabled(id, i, enabled);
    });
}

bool Timeline::audioEffectsEnabled(const QVariantList &ids) const
{
    for (const int id : idList(ids))
        if (const Clip *clip = m_state.find(id); clip && !clip->video)
            for (const Effect &e : clip->effects)
                if (bypassable(e) && e.enabled)
                    return true;
    return false;
}

bool Timeline::setParam(int id, int index, const QString &key, double value, qint64 frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size())
        return false;
    const double time = keyTime(*clip, frame);
    const EffectDef *def = effects::find(clip->effects[index].type);
    return edit(def ? def->name : tr("Effect"), [&](TimelineState &state) { state.setParam(id, index, key, value, time); },
                QString("%1:%2:%3:%4").arg(id).arg(index).arg(key).arg(qint64(time)));
}

bool Timeline::setParams(int id, int index, const QVariantMap &values, qint64 frame, const QString &undoText)
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || values.isEmpty())
        return false;
    const double time = keyTime(*clip, frame);
    const EffectDef *def = effects::find(clip->effects[index].type);
    return edit(!undoText.isEmpty() ? undoText : def ? def->name : tr("Effect"), [&](TimelineState &state) {
        for (auto it = values.begin(); it != values.end(); ++it) {
            // A preset's text values (a drawn curve) are the effect's strings.
            if (it.value().typeId() == QMetaType::QString && def
                && std::any_of(def->strings.begin(), def->strings.end(), [&](const StringDef &d) { return d.key == it.key(); }))
                state.setString(id, index, it.key(), it.value().toString());
            else if (it.value().canConvert<double>())
                state.setParam(id, index, it.key(), it.value().toDouble(), time);
        }
    });
}

namespace {
// The properties the Properties panel shows of each kind of effect (all of a
// graphic layer's; of Opacity only the opacity and blend, not the mask).
bool propertyShown(const QString &type, const QString &key)
{
    if (type == "opacity")
        return key == "opacity" || key == "blend";
    if (type == "volume")
        return key == "level";
    // Color Mode's quick controls; the rest is the Color panel's.
    if (type == "colorMode")
        return QStringList{"lumOn", "contrast", "pivot", "exposure", "black", "chromaOn", "temperature", "tint",
                           "saturation", "detailOn", "texture", "sharpness"}.contains(key);
    return true;
}

int firstEffect(const Clip &clip, const QString &type)
{
    for (int i = 0; i < clip.effects.size(); ++i)
        if (clip.effects[i].type == type)
            return i;
    return -1;
}

// The effect whose mask a mask call means: `effect` when it has one, else
// the Opacity.
int maskEffect(const Clip &clip, int effect)
{
    if (effect >= 0 && effect < clip.effects.size()) {
        const EffectDef *def = effects::find(clip.effects[effect].type);
        if (def && std::any_of(def->params.begin(), def->params.end(), [](const ParamDef &p) { return p.key == "maskShape"; }))
            return effect;
    }
    return firstEffect(clip, "opacity");
}
}

QVariantList Timeline::sharedProperties(const QVariantList &ids, qint64 frame) const
{
    QVector<const Clip *> clips;
    for (const QVariant &id : ids)
        if (const Clip *clip = m_state.find(id.toInt()))
            clips.append(clip);
    if (clips.isEmpty())
        return {};
    // Every kind any of them has (linked video and audio show both), in
    // order of first appearance; each covers the clips that have it.
    QStringList types;
    for (const Clip *clip : clips)
        for (const Effect &effect : clip->effects) {
            const EffectDef *def = effects::find(effect.type);
            // Color Mode shows in Properties too (Premiere 26).
            if (def && !types.contains(effect.type) && (def->intrinsic || def->layer || effect.type == "colorMode"))
                types.append(effect.type);
        }
    // Crop always shows for video (Premiere 25's Properties): the first
    // change adds the Crop effect, so until then it reads as its defaults.
    if (std::any_of(clips.begin(), clips.end(), [](const Clip *c) { return c->video; }) && !types.contains("crop")) {
        const int after = std::max(int(types.indexOf("opacity")), int(types.indexOf("motion")));
        types.insert(after + 1, "crop");
    }
    QVariantList out;
    for (const QString &type : types) {
        const EffectDef *def = effects::find(type);
        if (!def)
            continue;
        QVector<const Clip *> having;
        for (const Clip *clip : clips)
            if (firstEffect(*clip, type) >= 0 || (type == "crop" && clip->video))
                having.append(clip);
        QVariantList params;
        for (const ParamDef &p : def->params) {
            if (!propertyShown(type, p.key))
                continue;
            double first = 0;
            bool mixed = false, animated = false;
            for (int k = 0; k < having.size(); ++k) {
                const Clip &clip = *having[k];
                const int index = firstEffect(clip, type);
                const Param param = index < 0 ? Param{p.defaultValue, {}} : clip.effects[index].params.value(p.key, Param{p.defaultValue, {}});
                const double value = param.at(keyTime(clip, qBound(clip.start, frame, clip.end() - 1)));
                animated = animated || !param.keys.isEmpty();
                if (k == 0)
                    first = value;
                else if (std::abs(value - first) > 1e-6)
                    mixed = true;
            }
            params.append(QVariantMap{{"key", p.key}, {"label", p.label}, {"value", first}, {"mixed", mixed}, {"animated", animated},
                                      {"min", p.min}, {"max", p.max}, {"step", p.step}, {"decimals", p.decimals}, {"suffix", p.suffix},
                                      {"choices", p.choices}, {"defaultValue", p.defaultValue}});
        }
        if (!params.isEmpty())
            out.append(QVariantMap{{"type", type}, {"name", def->name}, {"video", def->video}, {"clips", int(having.size())}, {"params", params},
                                   {"enabled", std::any_of(having.begin(), having.end(), [&](const Clip *c) {
                                        const int i = firstEffect(*c, type);
                                        return i < 0 || c->effects[i].enabled;
                                    })}});
    }
    return out;
}

QString Timeline::propertiesKey(const QVariantList &ids, qint64 frame) const
{
    if (ids.isEmpty())
        return {};
    QByteArray bytes = QJsonDocument(QJsonArray::fromVariantList(sharedProperties(ids, frame))).toJson(QJsonDocument::Compact);
    for (const QVariant &id : ids) {
        QVariantMap map = clip(id.toInt(), frame);
        QVariantList effects;
        for (const QVariant &value : map.take("effects").toList()) {
            const QVariantMap e = value.toMap();
            effects.append(QVariantMap{{"type", e.value("type")}, {"name", e.value("name")}, {"index", e.value("index")},
                                       {"enabled", e.value("enabled")}, {"intrinsic", e.value("intrinsic")}});
        }
        map.insert("effects", effects);
        bytes += QJsonDocument(QJsonObject::fromVariantMap(map)).toJson(QJsonDocument::Compact);
    }
    return QString::number(quint64(qHash(bytes, 0)), 16) + u'-' + QString::number(bytes.size());
}

bool Timeline::setSharedProperty(const QVariantList &ids, const QString &type, const QString &key, double value, qint64 frame)
{
    QList<int> targets;
    for (const QVariant &id : ids)
        if (const Clip *clip = m_state.find(id.toInt()); clip && (firstEffect(*clip, type) >= 0 || (type == "crop" && clip->video)))
            targets.append(clip->id);
    if (targets.isEmpty())
        return false;
    const EffectDef *def = effects::find(type);
    QString label = key;
    if (def)
        for (const ParamDef &p : def->params)
            if (p.key == key)
                label = p.label;
    return edit(targets.size() > 1 ? tr("Change %1 of %n Clips", "", int(targets.size())).arg(label) : tr("Change %1").arg(label),
                [&](TimelineState &state) {
                    for (const int id : targets) {
                        if (firstEffect(*state.find(id), type) < 0)
                            state.addEffect(id, type);
                        const Clip *clip = state.find(id);
                        const int index = firstEffect(*clip, type);
                        if (index >= 0)
                            state.setParam(id, index, key, value, keyTime(*clip, qBound(clip->start, frame, clip->end() - 1)));
                    }
                });
}

bool Timeline::setSharedEffectEnabled(const QVariantList &ids, const QString &type, bool enabled)
{
    const QList<int> list = idList(ids);
    const EffectDef *def = effects::find(type);
    if (!def)
        return false;
    return edit(enabled ? tr("Turn On %1").arg(def->name) : tr("Turn Off %1").arg(def->name), [&](TimelineState &state) {
        for (const int id : list)
            if (Clip *clip = state.find(id); clip && state.editable(clip->track))
                if (const int i = firstEffect(*clip, type); i >= 0)
                    clip->effects[i].enabled = enabled;
    });
}

bool Timeline::resetSharedProperties(const QVariantList &ids, const QString &type)
{
    // A Properties section's reset: its values back to the defaults on
    // every selected clip, keyframes cleared, as one undo step.
    const EffectDef *def = effects::find(type);
    if (!def)
        return false;
    const QList<int> list = idList(ids);
    return edit(tr("Reset %1").arg(type == "motion" ? tr("Transform") : def->name), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !state.editable(clip->track))
                continue;
            const int index = firstEffect(*clip, type);
            if (index < 0)
                continue;
            Effect &effect = clip->effects[index];
            for (const ParamDef &p : def->params)
                if (propertyShown(type, p.key))
                    effect.params[p.key] = Param{p.defaultValue, {}};
        }
    });
}

namespace {
// The mask's box in layer pixels and its turn, at `time`.
struct MaskFrame {
    QRectF box;
    double rotation = 0;
    int shape = 0;
    QVector<QPointF> points;
};
MaskFrame maskFrameOf(const Effect &op, double time, QSizeF layer, int slot = 1)
{
    const auto K = [slot](const char *suffix) { return effects::maskKey(slot, QLatin1StringView(suffix)); };
    MaskFrame m;
    m.shape = int(op.param(K("Shape"), time));
    const double w = op.param(K("Width"), time) / 100 * layer.width(), h = op.param(K("Height"), time) / 100 * layer.height();
    m.box = QRectF(op.param(K("X"), time) / 100 * layer.width() - w / 2, op.param(K("Y"), time) / 100 * layer.height() - h / 2, w, h);
    m.rotation = op.param(K("Rotation"), time);
    m.points = maskshape::parsePoints(op.strings.value(K("Points")).toString());
    if (m.points.size() < 3)
        m.points = maskshape::defaultPoints();
    return m;
}
}

QVariantMap Timeline::layerGeometry(int id, qint64 frame) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || frame < clip->start || frame >= clip->end())
        return {};
    // The Sequence Style's layer is the whole frame.
    if (id == TimelineState::kStyleClip)
        return QVariantMap{{"cx", m_state.width / 2.0}, {"cy", m_state.height / 2.0}, {"w", m_state.width}, {"h", m_state.height},
                           {"rotation", 0.0}, {"ax", 0.0}, {"ay", 0.0}};
    SequenceSet set = scene();
    TimelineState &state = set.sequences[set.root];
    state.clips.removeIf([id](const Clip &c) { return c.id != id; });
    // The Sequence Style would draw over the lone clip.
    state.style.effects.clear();
    if (Clip *copy = state.find(id))
        if (Effect *op = copy->effect("opacity"))
            for (int slot = 1; slot <= effects::kMaxMasks; ++slot)
                op->params[effects::maskKey(slot, QLatin1String("Shape"))] = Param{0, {}};
    RenderOptions options{false};
    Compositor compositor(options);
    const FrameLayers layers = compositor.layers(set, frame, 1.0);
    for (int i = layers.layers.size() - 1; i >= 0; --i) {
        const Layer &l = layers.layers[i];
        if (l.kind == Layer::Frame || l.kind == Layer::Image || l.kind == Layer::Nested)
            return QVariantMap{{"cx", l.center.x()}, {"cy", l.center.y()}, {"w", l.size.width()}, {"h", l.size.height()},
                               {"rotation", l.rotation}, {"ax", l.anchor.x()}, {"ay", l.anchor.y()}};
    }
    return {};
}

namespace {
// The points an ellipse or rectangle becomes when one of its vertices is
// edited: the rectangle's corners as a polygon, the ellipse as eight points
// of a smooth path (four would bow it in between); `shape` gets the kind.
// The vertices shown for it (Premiere's four) are `shown`'s indices.
QVector<QPointF> editablePoints(const MaskFrame &m, int *shape, QVector<int> *shown = nullptr)
{
    if (m.shape == maskshape::Rectangle) {
        *shape = maskshape::Polygon;
        if (shown)
            *shown = {0, 1, 2, 3};
        return maskshape::defaultPoints();
    }
    if (m.shape == maskshape::Ellipse) {
        *shape = maskshape::Bezier;
        if (shown)
            *shown = {0, 2, 4, 6};
        QVector<QPointF> pts;
        for (int i = 0; i < 8; ++i) {
            const double a = -M_PI / 2 + i * M_PI / 4;
            pts.append(QPointF(0.5 * std::cos(a), 0.5 * std::sin(a)));
        }
        return pts;
    }
    *shape = m.shape;
    if (shown) {
        shown->clear();
        for (int i = 0; i < m.points.size(); ++i)
            shown->append(i);
    }
    return m.points.size() >= 3 ? m.points : maskshape::defaultPoints();
}
}

QVariantMap Timeline::maskOutline(int id, qint64 frame, double w, double h, int effect, int mask) const
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return {};
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const QSizeF layer(std::max(1.0, w), std::max(1.0, h));
    const MaskFrame m = maskFrameOf(clip->effects[index], time, layer, mask);
    if (m.shape <= 0)
        return QVariantMap{{"shape", 0}};
    QVariantList outline, points;
    const QPainterPath path = maskshape::path(m.shape, m.box, m.rotation, 0, m.points);
    for (const QPolygonF &polygon : path.toFillPolygons())
        for (const QPointF &p : polygon)
            outline.append(QVariantMap{{"x", p.x() / layer.width()}, {"y", p.y() / layer.height()}});
    {
        // Every shape's vertices, an ellipse's and rectangle's too.
        int kind = 0;
        QVector<int> shown;
        const QVector<QPointF> rel = editablePoints(m, &kind, &shown);
        const QTransform turn = QTransform().translate(m.box.center().x(), m.box.center().y()).rotate(m.rotation);
        for (const int i : shown) {
            const QPointF p = turn.map(QPointF(rel[i].x() * m.box.width(), rel[i].y() * m.box.height()));
            points.append(QVariantMap{{"x", p.x() / layer.width()}, {"y", p.y() / layer.height()}});
        }
    }
    return QVariantMap{{"shape", m.shape}, {"outline", outline}, {"points", points},
                       {"center", QVariantMap{{"x", m.box.center().x() / layer.width()}, {"y", m.box.center().y() / layer.height()}}}};
}

bool Timeline::setMaskShape(int id, qint64 frame, int shape, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || shape < 0 || shape > maskshape::Bezier)
        return false;
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const bool needsPoints = shape >= maskshape::Polygon && maskshape::parsePoints(clip->effects[index].strings.value(K("Points")).toString()).size() < 3;
    return edit(shape == 0 ? tr("Remove Mask") : tr("Create Mask"), [&](TimelineState &state) {
        state.setParam(id, index, K("Shape"), shape, time);
        if (needsPoints)
            state.find(id)->effects[index].strings[K("Points")] = maskshape::formatPoints(maskshape::defaultPoints());
    });
}

bool Timeline::setMaskPoints(int id, qint64 frame, const QVariantList &list, int shape, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || list.size() < 3)
        return false;
    QVector<QPointF> points;
    for (const QVariant &v : list) {
        const QVariantMap m = v.toMap();
        points.append(QPointF(m.value("x").toDouble(), m.value("y").toDouble()));
    }
    QRectF bounds = QPolygonF(points).boundingRect();
    bounds = bounds.adjusted(0, 0, std::max(0.0, 0.001 - bounds.width()), std::max(0.0, 0.001 - bounds.height()));
    QVector<QPointF> rel;
    for (const QPointF &p : points)
        rel.append(QPointF((p.x() - bounds.center().x()) / bounds.width(), (p.y() - bounds.center().y()) / bounds.height()));
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    return edit(tr("Mask Path"), [&](TimelineState &state) {
        state.setParam(id, index, K("Shape"), shape >= maskshape::Polygon ? shape : maskshape::Bezier, time);
        state.setParam(id, index, K("X"), bounds.center().x() * 100, time);
        state.setParam(id, index, K("Y"), bounds.center().y() * 100, time);
        state.setParam(id, index, K("Width"), bounds.width() * 100, time);
        state.setParam(id, index, K("Height"), bounds.height() * 100, time);
        state.setParam(id, index, K("Rotation"), 0, time);
        state.find(id)->effects[index].strings[K("Points")] = maskshape::formatPoints(rel);
    });
}

bool Timeline::moveMaskPoint(int id, qint64 frame, int point, double u, double v, double w, double h, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return false;
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const QSizeF layer(std::max(1.0, w), std::max(1.0, h));
    const MaskFrame m = maskFrameOf(clip->effects[index], time, layer, mask);
    if (m.shape <= 0 || m.box.width() <= 0 || m.box.height() <= 0)
        return false;
    int kind = 0;
    QVector<int> shown;
    QVector<QPointF> pts = editablePoints(m, &kind, &shown);
    if (point < 0 || point >= shown.size())
        return false;
    // Back through the turn into the box's own fractions.
    const QPointF at = QTransform().rotate(-m.rotation).map(QPointF(u * layer.width(), v * layer.height()) - m.box.center());
    pts[shown[point]] = QPointF(at.x() / m.box.width(), at.y() / m.box.height());
    return edit(tr("Mask Path"), [&](TimelineState &state) {
        if (kind != m.shape)
            state.setParam(id, index, K("Shape"), kind, time);
        state.find(id)->effects[index].strings[K("Points")] = maskshape::formatPoints(pts);
    }, QStringLiteral("maskPoint:%1:%2:%3").arg(id).arg(index).arg(mask));
}

bool Timeline::insertMaskPoint(int id, qint64 frame, double u, double v, double w, double h, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return false;
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const QSizeF layer(std::max(1.0, w), std::max(1.0, h));
    const MaskFrame m = maskFrameOf(clip->effects[index], time, layer, mask);
    if (m.shape <= 0 || m.box.width() <= 0 || m.box.height() <= 0)
        return false;
    int kind = 0;
    QVector<QPointF> pts = editablePoints(m, &kind);
    const QPointF at = QTransform().rotate(-m.rotation).map(QPointF(u * layer.width(), v * layer.height()) - m.box.center());
    const QPointF rel(at.x() / m.box.width(), at.y() / m.box.height());
    // Onto the nearest side, measured in the layer's pixels.
    int best = 0;
    double bestDistance = 1e300;
    for (int i = 0; i < pts.size(); ++i) {
        const QPointF a(pts[i].x() * m.box.width(), pts[i].y() * m.box.height());
        const QPointF b(pts[(i + 1) % pts.size()].x() * m.box.width(), pts[(i + 1) % pts.size()].y() * m.box.height());
        const QPointF p(at);
        const QPointF ab = b - a;
        const double len = QPointF::dotProduct(ab, ab);
        const double t = len > 0 ? std::clamp(QPointF::dotProduct(p - a, ab) / len, 0.0, 1.0) : 0;
        const QPointF d = p - (a + ab * t);
        const double distance = QPointF::dotProduct(d, d);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = i;
        }
    }
    pts.insert(best + 1, rel);
    return edit(tr("Add Mask Vertex"), [&](TimelineState &state) {
        if (kind != m.shape)
            state.setParam(id, index, K("Shape"), kind, time);
        state.find(id)->effects[index].strings[K("Points")] = maskshape::formatPoints(pts);
    });
}

bool Timeline::removeMaskPoint(int id, qint64 frame, int point, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return false;
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const MaskFrame m = maskFrameOf(clip->effects[index], time, QSizeF(1000, 1000), mask);
    if (m.shape <= 0)
        return false;
    int kind = 0;
    QVector<int> shown;
    QVector<QPointF> pts = editablePoints(m, &kind, &shown);
    if (point < 0 || point >= shown.size() || pts.size() <= 3)
        return false;
    pts.removeAt(shown[point]);
    return edit(tr("Delete Mask Vertex"), [&](TimelineState &state) {
        if (kind != m.shape)
            state.setParam(id, index, K("Shape"), kind, time);
        state.find(id)->effects[index].strings[K("Points")] = maskshape::formatPoints(pts);
    });
}

namespace {
// A mask's keys, without "mask" and its number.
const QStringList &maskSuffixes()
{
    static const QStringList list{"Shape", "X", "Y", "Width", "Height", "Rotation", "Feather", "Opacity", "Expansion", "Invert"};
    return list;
}
bool maskUsed(const Effect &effect, int slot)
{
    return effect.param(effects::maskKey(slot, QLatin1String("Shape")), 0) >= 1;
}
int freeMask(const Effect &effect)
{
    for (int slot = 1; slot <= effects::kMaxMasks; ++slot)
        if (!maskUsed(effect, slot))
            return slot;
    return 0;
}
// Clears mask `slot` of `effect`: its values and keys go back to the defaults.
void clearMask(Effect &effect, int slot)
{
    for (const QString &suffix : maskSuffixes())
        effect.params.remove(effects::maskKey(slot, QLatin1StringView(suffix.toLatin1())));
    if (slot == 1)
        effect.params["maskShape"] = Param{0, {}};
    effect.strings.remove(effects::maskKey(slot, QLatin1String("Points")));
    effect.strings.remove(effects::maskKey(slot, QLatin1String("Name")));
}
}

int Timeline::addMask(int id, qint64 frame, int shape, int effect)
{
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || shape < 1 || shape > maskshape::Bezier)
        return 0;
    const int slot = freeMask(clip->effects[index]);
    if (slot == 0) {
        emit message(tr("This effect has %1 masks already.").arg(effects::kMaxMasks));
        return 0;
    }
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const bool done = edit(tr("Create Mask"), [&](TimelineState &state) {
        Effect &fx = state.find(id)->effects[index];
        clearMask(fx, slot);
        state.setParam(id, index, effects::maskKey(slot, QLatin1String("Shape")), shape, time);
        if (shape >= maskshape::Polygon)
            state.find(id)->effects[index].strings[effects::maskKey(slot, QLatin1String("Points"))] =
                maskshape::formatPoints(maskshape::defaultPoints());
    });
    return done ? slot : 0;
}

QVariantList Timeline::masksOf(int id, int effect) const
{
    QVariantList list;
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return list;
    for (int slot = 1; slot <= effects::kMaxMasks; ++slot)
        if (maskUsed(clip->effects[index], slot))
            list.append(slot);
    return list;
}

QString Timeline::maskName(int id, int effect, int mask) const
{
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    const QString own = index < 0 ? QString() : clip->effects[index].strings.value(effects::maskKey(mask, QLatin1String("Name"))).toString();
    return own.isEmpty() ? tr("Mask (%1)").arg(mask) : own;
}

bool Timeline::renameMask(int id, int effect, int mask, const QString &name)
{
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || mask < 1 || mask > effects::kMaxMasks)
        return false;
    const QString trimmed = name.trimmed();
    return edit(tr("Rename Mask"), [&](TimelineState &state) {
        QVariantMap &strings = state.find(id)->effects[index].strings;
        if (trimmed.isEmpty() || trimmed == tr("Mask (%1)").arg(mask))
            strings.remove(effects::maskKey(mask, QLatin1String("Name")));
        else
            strings[effects::maskKey(mask, QLatin1String("Name"))] = trimmed;
    });
}

bool Timeline::deleteMask(int id, int effect, int mask)
{
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || mask < 1 || mask > effects::kMaxMasks || !maskUsed(clip->effects[index], mask))
        return false;
    return edit(tr("Delete Mask"), [&](TimelineState &state) { clearMask(state.find(id)->effects[index], mask); });
}

bool Timeline::copyMask(int id, int effect, int mask)
{
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || mask < 1 || mask > effects::kMaxMasks || !maskUsed(clip->effects[index], mask))
        return false;
    const Effect &fx = clip->effects[index];
    m_maskClipParams.clear();
    m_maskClipStrings.clear();
    for (const QString &suffix : maskSuffixes()) {
        const QString key = effects::maskKey(mask, QLatin1StringView(suffix.toLatin1()));
        m_maskClipParams[suffix] = fx.params.contains(key) ? fx.params.value(key) : Param{fx.param(key, 0), {}};
    }
    for (const char *suffix : {"Points", "Name"})
        if (const QString key = effects::maskKey(mask, QLatin1StringView(suffix)); fx.strings.contains(key))
            m_maskClipStrings[suffix] = fx.strings.value(key);
    return true;
}

int Timeline::pasteMask(int id, int effect)
{
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || m_maskClipParams.isEmpty())
        return 0;
    const int slot = freeMask(clip->effects[index]);
    if (slot == 0) {
        emit message(tr("This effect has %1 masks already.").arg(effects::kMaxMasks));
        return 0;
    }
    const auto params = m_maskClipParams;
    const auto strings = m_maskClipStrings;
    const bool done = edit(tr("Paste Mask"), [&](TimelineState &state) {
        Effect &fx = state.find(id)->effects[index];
        clearMask(fx, slot);
        for (auto it = params.begin(); it != params.end(); ++it)
            fx.params[effects::maskKey(slot, QLatin1StringView(it.key().toLatin1()))] = it.value();
        for (auto it = strings.begin(); it != strings.end(); ++it)
            fx.strings[effects::maskKey(slot, QLatin1StringView(it.key().toLatin1()))] = it.value();
    });
    return done ? slot : 0;
}

int Timeline::duplicateMask(int id, int effect, int mask)
{
    // Through the mask clipboard, leaving what was copied there as it was.
    const auto params = m_maskClipParams;
    const auto strings = m_maskClipStrings;
    int slot = 0;
    if (copyMask(id, effect, mask)) {
        m_maskClipStrings.remove("Name");
        slot = pasteMask(id, effect);
    }
    m_maskClipParams = params;
    m_maskClipStrings = strings;
    return slot;
}

int Timeline::objectMaskTarget(qint64 frame) const
{
    int best = 0, bestTrack = -1;
    for (const Clip &clip : m_state.clips) {
        if (clip.start > frame || clip.end() <= frame || !m_state.tracks.value(clip.track).video || clip.kind == "transition")
            continue;
        if (m_selection.contains(clip.id))
            return clip.id;
        if (clip.track > bestTrack && firstEffect(clip, "opacity") >= 0) {
            best = clip.id;
            bestTrack = clip.track;
        }
    }
    return best;
}

QVariantMap Timeline::objectOutline(int id, qint64 frame, double fx, double fy)
{
    const Clip *clip = m_state.find(id);
    const bool style = id == TimelineState::kStyleClip;
    if (!clip || (!style && !m_state.tracks.value(clip->track).video) || frame < clip->start || frame >= clip->end())
        return {};
    // The clip alone, unmasked, at full opacity: what the click landed on.
    // For the Sequence Style, the whole sequence without it.
    SequenceSet set = scene();
    TimelineState &state = set.sequences[set.root];
    state.style.effects.clear();
    if (!style)
        state.clips.removeIf([id](const Clip &c) { return c.id != id; });
    if (Clip *copy = state.find(id))
        if (Effect *op = copy->effect("opacity")) {
            op->params["maskShape"] = Param{0, {}};
            op->params["opacity"] = Param{100, {}};
        }
    Compositor compositor(RenderOptions{false});
    const double scale = 480.0 / std::max(1, std::max(state.width, state.height));
    const FrameLayers layers = compositor.layers(set, frame, scale);
    const Layer *layer = nullptr;
    Layer whole;
    if (style) {
        whole.size = QSizeF(state.width, state.height);
        whole.center = QPointF(state.width / 2.0, state.height / 2.0);
        layer = &whole;
    } else {
        for (const Layer &l : layers.layers)
            if (l.kind == Layer::Frame || l.kind == Layer::Image || l.kind == Layer::Nested)
                layer = &l;
    }
    if (!layer || layer->size.isEmpty())
        return {};
    const QSize size(std::max(1, layers.width), std::max(1, layers.height));
    const QImage picture = Compositor::flatten(layers, size);
    const objectmask::Selection selection = objectmask::select(picture, QPoint(int(fx * size.width()), int(fy * size.height())));
    const int total = selection.width * selection.height;
    if (selection.area < std::max(12, total / 2000) || selection.area > total * 0.9) {
        emit message(tr("Object Mask: nothing there stands apart from its surroundings."));
        return {};
    }
    // Its outline, in the layer's own space (unturned, centered on 0), as
    // a polygon mask: the box round it, the points relative to the box.
    const double px = double(size.width()) / selection.width, py = double(size.height()) / selection.height;
    const double turn = -layer->rotation * M_PI / 180, c = std::cos(turn), sn = std::sin(turn);
    QVector<QPointF> points;
    for (const QPointF &q : objectmask::outline(selection, 64)) {
        const QPointF d = QPointF(q.x() * px, q.y() * py) - layer->center - layer->anchor;
        points.append(QPointF(c * d.x() - sn * d.y() + layer->anchor.x(), sn * d.x() + c * d.y() + layer->anchor.y()));
    }
    if (points.size() < 3) {
        emit message(tr("Object Mask: nothing there stands apart from its surroundings."));
        return {};
    }
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    for (const QPointF &q : points) {
        x0 = std::min(x0, q.x());
        y0 = std::min(y0, q.y());
        x1 = std::max(x1, q.x());
        y1 = std::max(y1, q.y());
    }
    // Half a sampled pixel out on every side: the trace runs through the
    // edge pixels' centers.
    x0 -= px / 2;
    y0 -= py / 2;
    x1 += px / 2;
    y1 += py / 2;
    const double boxW = std::max(1e-6, x1 - x0), boxH = std::max(1e-6, y1 - y0);
    const QPointF middle((x0 + x1) / 2, (y0 + y1) / 2);
    QVector<QPointF> relative;
    for (const QPointF &q : points)
        relative.append(QPointF((q.x() - middle.x()) / boxW, (q.y() - middle.y()) / boxH));
    return QVariantMap{{"maskShape", maskshape::Polygon},
                       {"maskX", std::round((middle.x() / layer->size.width() + 0.5) * 1000) / 10},
                       {"maskY", std::round((middle.y() / layer->size.height() + 0.5) * 1000) / 10},
                       {"maskWidth", std::round(boxW / layer->size.width() * 1000) / 10},
                       {"maskHeight", std::round(boxH / layer->size.height() * 1000) / 10},
                       {"maskRotation", 0.0},
                       {"maskPoints", maskshape::formatPoints(relative)}};
}

QVariantMap Timeline::objectMask(int id, qint64 frame, double fx, double fy)
{
    const Clip *clip = m_state.find(id);
    if (!clip || id == TimelineState::kStyleClip)
        return {};
    const int index = firstEffect(*clip, "opacity");
    if (index < 0)
        return {};
    QVariantMap values = objectOutline(id, frame, fx, fy);
    if (values.isEmpty())
        return {};
    const QString outline = values.take("maskPoints").toString();
    const double time = keyTime(*clip, frame);
    const bool done = edit(tr("Object Mask"), [&](TimelineState &state) {
        for (auto it = values.begin(); it != values.end(); ++it)
            state.setParam(id, index, it.key(), it.value().toDouble(), time);
        if (Clip *target = state.find(id))
            target->effects[index].strings["maskPoints"] = outline;
    });
    if (!done)
        return {};
    values.insert("maskPoints", outline);
    return values;
}

int Timeline::addColorAdjustment(int id)
{
    const Clip *clip = m_state.find(id);
    if (!clip || !clip->video)
        return -1;
    const bool style = id == TimelineState::kStyleClip;
    // The next free number: Adjust 3 after Adjust 1 and 2, whatever was removed.
    int number = 1;
    const QString prefix = style ? tr("Sequence Style %1") : tr("Adjust %1");
    for (const Effect &e : clip->effects)
        if (e.type == "colorMode")
            for (int n = number; n < 100; ++n)
                if (e.strings.value("instanceName").toString() == prefix.arg(n))
                    number = n + 1;
    const int index = int(clip->effects.size());
    const bool done = edit(style ? tr("Add Sequence Style") : tr("Add Adjustment"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        Effect adjustment = effects::make("colorMode");
        adjustment.strings["instanceName"] = prefix.arg(number);
        target->effects.append(adjustment);
    });
    return done ? index : -1;
}

bool Timeline::removeColorAdjustment(int id, int index)
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || clip->effects[index].type != "colorMode")
        return false;
    QVector<int> gone = effects::adjustmentMasks(clip->effects, index);
    gone.prepend(index);
    return edit(tr("Remove Adjustment"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        for (int i = int(gone.size()) - 1; i >= 0; --i)
            target->effects.removeAt(gone[i]);
    });
}

int Timeline::addColorMask(int id, int adjustment, int kind, qint64 frame, double fx, double fy, const QVariantMap &box)
{
    const Clip *clip = m_state.find(id);
    if (!clip || adjustment < 0 || adjustment >= clip->effects.size() || clip->effects[adjustment].type != "colorMode")
        return -1;
    const QVector<int> existing = effects::adjustmentMasks(clip->effects, adjustment);
    if (existing.size() >= layerfx::kMaxAdjustMasks) {
        emit message(tr("An Adjustment takes up to %1 masks.").arg(layerfx::kMaxAdjustMasks));
        return -1;
    }
    frame = qBound(clip->start, frame, clip->end() - 1);
    Effect mask = effects::make("colorMask");
    QString name;
    auto set = [&](const char *key, double value) { mask.params[key] = Param{value, {}}; };
    if (kind == 1 || kind == 2) {
        name = kind == 1 ? tr("Ellipse Mask") : tr("Rectangle Mask");
        set("maskShape", kind);
        if (box.contains("w") && box.value("w").toDouble() > 0.01 && box.value("h").toDouble() > 0.01) {
            set("maskX", (box.value("x").toDouble() + box.value("w").toDouble() / 2) * 100);
            set("maskY", (box.value("y").toDouble() + box.value("h").toDouble() / 2) * 100);
            set("maskWidth", box.value("w").toDouble() * 100);
            set("maskHeight", box.value("h").toDouble() * 100);
        } else if (fx >= 0 && fy >= 0) {
            set("maskX", fx * 100);
            set("maskY", fy * 100);
        }
    } else if (kind == 4) {
        // Drawn next in the Program Monitor; until then it covers nothing.
        name = tr("Pen Mask");
        set("maskShape", 0);
    } else if (kind == 5) {
        name = tr("Object Mask");
        QVariantMap values = objectOutline(id, frame, fx, fy);
        if (values.isEmpty())
            return -1;
        mask.strings["maskPoints"] = values.take("maskPoints").toString();
        for (auto it = values.begin(); it != values.end(); ++it)
            mask.params[it.key()] = Param{it.value().toDouble(), {}};
    } else if (kind == 6 || kind == 7) {
        name = kind == 6 ? tr("HSL Mask") : tr("Luminance Mask");
        set("maskKind", kind == 6 ? 1 : 2);
        set("maskShape", 0);
        // The color the Adjustment sees there: the picture without this
        // Adjustment and the ones after it.
        QColor picked;
        if (fx >= 0 && fy >= 0 && fx <= 1 && fy <= 1) {
            SequenceSet sampled = scene();
            TimelineState &state = sampled.sequences[sampled.root];
            state.style.effects.clear();
            if (Clip *copy = state.find(id)) {
                for (int i = int(copy->effects.size()) - 1; i >= adjustment; --i)
                    if (copy->effects[i].type == "colorMode" || copy->effects[i].type == "colorMask")
                        copy->effects.removeAt(i);
            }
            Compositor compositor(RenderOptions{false});
            const QSize size = QSize(state.width, state.height).scaled(480, 480, Qt::KeepAspectRatio);
            const QImage picture = Compositor::flatten(compositor.layers(sampled, frame, double(size.width()) / std::max(1, state.width)), size);
            picked = picture.pixelColor(std::clamp(int(fx * size.width()), 0, size.width() - 1),
                                        std::clamp(int(fy * size.height()), 0, size.height() - 1));
        }
        if (kind == 6) {
            // Skin tones when nothing was picked.
            const double hue = picked.isValid() && picked.hsvHueF() >= 0 ? picked.hsvHueF() * 360 : 25;
            const double sat = picked.isValid() ? picked.hsvSaturationF() * 100 : 40;
            const double lum = picked.isValid() ? (0.2126 * picked.redF() + 0.7152 * picked.greenF() + 0.0722 * picked.blueF()) * 100 : 50;
            set("hueCenter", std::round(hue));
            set("hueRange", 40);
            set("satMin", std::round(std::clamp(sat * 0.4, 0.0, 100.0)));
            set("satMax", 100);
            set("lumMin", std::round(std::clamp(lum - 40, 0.0, 100.0)));
            set("lumMax", std::round(std::clamp(lum + 40, 0.0, 100.0)));
        } else {
            // The highlights when nothing was picked.
            const double lum = picked.isValid() ? (0.2126 * picked.redF() + 0.7152 * picked.greenF() + 0.0722 * picked.blueF()) * 100 : 80;
            set("lumMin", std::round(std::clamp(lum - 15, 0.0, 100.0)));
            set("lumMax", std::round(std::clamp(lum + 15, 0.0, 100.0)));
        }
    } else {
        return -1;
    }
    int count = 0;
    for (const Effect &e : clip->effects)
        count += e.type == "colorMask";
    mask.strings["instanceName"] = QString("%1 (%2)").arg(name).arg(count + 1, 2, 10, QChar('0'));
    const int at = existing.isEmpty() ? adjustment + 1 : existing.last() + 1;
    const bool done = edit(tr("Add %1").arg(name), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        target->effects.insert(at, mask);
    });
    return done ? at : -1;
}

QVariantMap Timeline::matchColor(int id, qint64 frame, const QString &referencePath, bool faces)
{
    const QImage reference(referencePath);
    const Clip *clip = m_state.find(id);
    if (reference.isNull() || !clip)
        return {};
    // The frame as the clip would look without its wheels, so the match
    // replaces them rather than piling on.
    SequenceSet set = scene();
    TimelineState &state = set.sequences[set.root];
    if (Clip *copy = state.find(id))
        for (Effect &effect : copy->effects)
            if (effect.type == "lumetri")
                for (const char *key : {"liftX", "liftY", "liftL", "gammaX", "gammaY", "gammaL", "gainX", "gainY", "gainL"})
                    effect.params[key] = Param{0, {}};
    Compositor compositor(RenderOptions{false});
    const QSize size = QSize(state.width, state.height).scaled(480, 480, Qt::KeepAspectRatio);
    const QImage current = Compositor::flatten(compositor.layers(set, frame, double(size.width()) / std::max(1, state.width)), size);
    return colormatch::wheelsToMatch(current, reference, faces);
}

bool Timeline::trackMask(int id, qint64 frame, int direction, bool all, int method, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.find(id);
    if (m_maskTracking || !clip || clip->kind != "media" || clip->path.isEmpty())
        return false;
    const int index = maskEffect(*clip, effect);
    if (index < 0 || clip->effects[index].param(K("Shape"), 0) < 1)
        return false;
    const Effect &op = clip->effects[index];
    frame = qBound(clip->start, frame, clip->end() - 1);
    const double startTime = keyTime(*clip, frame);
    masktrack::Mask start;
    start.x = op.param(K("X"), startTime) / 100;
    start.y = op.param(K("Y"), startTime) / 100;
    start.width = op.param(K("Width"), startTime) / 100;
    start.height = op.param(K("Height"), startTime) / 100;
    start.rotation = op.param(K("Rotation"), startTime);
    // The frames to follow it through, up to the clip's edge.
    const int step = direction < 0 ? -1 : 1;
    QVector<qint64> frames;
    for (qint64 f = frame + step; f >= clip->start && f < clip->end() && frames.size() < (all ? 900 : 1); f += step)
        frames.append(f);
    if (frames.isEmpty())
        return false;
    QVector<double> times;
    for (const qint64 f : frames)
        times.append(keyTime(*clip, f));
    const QString path = clip->path;
    const double usPerFrame = 1e6 * m_state.fpsDen / m_state.fpsNum * MediaInfo::interpretation(path);
    m_maskTracking = true;
    m_maskProgress = 0;
    m_maskFrame = frame;
    m_maskCancel = std::make_shared<std::atomic<bool>>(false);
    emit maskTrackingChanged();
    QPointer<Timeline> self(this);
    const auto cancel = m_maskCancel;
    QThread *worker = QThread::create([self, cancel, id, index, path, usPerFrame, startTime, times, frames, start, method, K] {
        VideoDecoder decoder(path, false);
        const QSize size(480, 480);
        const QImage first = decoder.isOpen() ? decoder.frameAt(qint64(startTime * usPerFrame), size) : QImage();
        QVector<masktrack::Mask> found;
        if (!first.isNull())
            found = masktrack::track(first, start, [&](int i) { return decoder.frameAt(qint64(times[i] * usPerFrame), size); },
                                     int(times.size()), method, [self, cancel, frames](double value) {
                                         const qint64 reached = frames[qBound(0, int(std::lround(value * frames.size())) - 1, int(frames.size()) - 1)];
                                         QMetaObject::invokeMethod(self, [self, value, reached] {
                                             if (self) {
                                                 self->m_maskProgress = value;
                                                 self->m_maskFrame = reached;
                                                 emit self->maskTrackingChanged();
                                             }
                                         }, Qt::QueuedConnection);
                                         return !cancel->load();
                                     });
        QMetaObject::invokeMethod(self, [self, id, index, startTime, times, start, found, method, K] {
            if (!self)
                return;
            self->m_maskTracking = false;
            emit self->maskTrackingChanged();
            if (found.isEmpty() || !self->m_state.find(id))
                return;
            QStringList keys{K("X"), K("Y")};
            if (method >= masktrack::LocationScale)
                keys << K("Width") << K("Height");
            if (method >= masktrack::LocationScaleRotation)
                keys << K("Rotation");
            self->edit(tr("Track Mask"), [&](TimelineState &state) {
                for (const QString &key : keys) {
                    state.setAnimated(id, index, key, true, startTime);
                    const double value = key == K("X") ? start.x * 100 : key == K("Y") ? start.y * 100 : key == K("Width") ? start.width * 100
                                       : key == K("Height") ? start.height * 100 : start.rotation;
                    state.setParam(id, index, key, value, startTime);
                }
                for (int i = 0; i < found.size(); ++i) {
                    const masktrack::Mask &m = found[i];
                    state.setParam(id, index, K("X"), m.x * 100, times[i]);
                    state.setParam(id, index, K("Y"), m.y * 100, times[i]);
                    if (method >= masktrack::LocationScale) {
                        state.setParam(id, index, K("Width"), m.width * 100, times[i]);
                        state.setParam(id, index, K("Height"), m.height * 100, times[i]);
                    }
                    if (method >= masktrack::LocationScaleRotation)
                        state.setParam(id, index, K("Rotation"), m.rotation, times[i]);
                }
            });
            emit self->maskTracked(id, int(found.size()));
        }, Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
    return true;
}

bool Timeline::setAnimated(int id, int index, const QString &key, bool animated, qint64 frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return false;
    const double time = keyTime(*clip, frame);
    return edit(animated ? tr("Toggle Animation On") : tr("Toggle Animation Off"),
                [&](TimelineState &state) { state.setAnimated(id, index, key, animated, time); });
}

bool Timeline::toggleKey(int id, int index, const QString &key, qint64 frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return false;
    const double time = keyTime(*clip, frame);
    return edit(tr("Keyframe"), [&](TimelineState &state) { state.toggleKey(id, index, key, time); });
}

bool Timeline::setString(int id, int index, const QString &key, const QString &value)
{
    return edit(tr("Edit Text"), [&](TimelineState &state) { state.setString(id, index, key, value); },
                QString("%1:%2:%3").arg(id).arg(index).arg(key));
}

bool Timeline::setColor(int id, int index, const QString &key, const QString &value, qint64 frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !QColor::isValidColorName(value))
        return false;
    if (!clip->effects[index].colorAnimated(key))
        return setString(id, index, key, value);
    const double time = keyTime(*clip, frame);
    return edit(tr("Edit Color"), [&](TimelineState &state) {
        if (Clip *c = state.find(id))
            c->effects[index].setColorKey(key, time, QColor(value));
    }, QString("%1:%2:%3:color").arg(id).arg(index).arg(key));
}

bool Timeline::setColorAnimated(int id, int index, const QString &key, bool on, qint64 frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || clip->effects[index].colorAnimated(key) == on)
        return false;
    const double time = keyTime(*clip, frame);
    return edit(on ? tr("Animate Color") : tr("Stop Animating Color"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (!c)
            return;
        Effect &e = c->effects[index];
        const QColor now = e.colorAt(key, time);
        if (on) {
            e.setColorKey(key, time, now);
        } else {
            e.clearColorKeys(key);
            e.strings.insert(key, now.name());
        }
    });
}

bool Timeline::removeColorKey(int id, int index, const QString &key, qint64 frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !clip->effects[index].colorAnimated(key))
        return false;
    const double time = keyTime(*clip, frame);
    return edit(tr("Delete Keyframe"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (!c)
            return;
        Effect &e = c->effects[index];
        const QColor now = e.colorAt(key, time);
        for (int ch = 0; ch < 3; ++ch) {
            Param &p = e.params[Effect::colorChannel(key, ch)];
            p.keys.removeIf([&](const Keyframe &k) { return std::abs(k.time - time) < 0.5; });
        }
        // The last key gone: the color stays as it was shown, unanimated.
        if (!e.colorAnimated(key)) {
            e.clearColorKeys(key);
            e.strings.insert(key, now.name());
        }
    });
}

QJsonArray Timeline::effectsJson(int id, const QVariantList &indexes) const
{
    QJsonArray list;
    const Clip *clip = m_state.find(id);
    if (!clip)
        return list;
    for (int i = 0; i < clip->effects.size(); ++i) {
        if (!indexes.isEmpty() && !indexes.contains(i))
            continue;
        Effect effect = clip->effects[i];
        for (Param &param : effect.params)
            for (Keyframe &key : param.keys)
                key.time -= clip->in;
        list.append(effectToJson(effect));
    }
    return list;
}

bool Timeline::applyEffects(const QVariantList &ids, const QJsonArray &list, const QString &label,
                            const QString &anchor, double span)
{
    const QList<int> targets = idList(ids);
    if (targets.isEmpty() || list.isEmpty())
        return false;
    return edit(label.isEmpty() ? tr("Apply Preset") : label, [&](TimelineState &state) {
        for (const int id : targets) {
            Clip *clip = state.find(id);
            if (!clip || !state.editable(clip->track))
                continue;
            const double target = keySpan(id);
            const bool fit = span > 0 && target > 0;
            const double factor = fit && anchor == "scale" ? target / span : 1;
            const double shift = fit && anchor == "out" ? target - span : 0;
            for (const QJsonValue value : list) {
                Effect effect = effectFromJson(value.toObject());
                const EffectDef *def = effects::find(effect.type);
                if (!def || def->video != clip->video || (def->layer && clip->kind != "title"))
                    continue;
                for (Param &param : effect.params)
                    for (Keyframe &key : param.keys) {
                        key.time = key.time * factor + shift + clip->in;
                        key.inSpeed /= factor;
                        key.outSpeed /= factor;
                    }
                if (def->intrinsic) {
                    // Motion, Opacity, Volume, Panner: take over the values.
                    if (Effect *existing = clip->effect(effect.type))
                        *existing = effect;
                } else {
                    clip->effects.append(effect);
                }
            }
        }
    });
}

int Timeline::addGraphic(const QJsonArray &layers, qint64 frame, qint64 frames, const QString &name)
{
    int id = 0;
    const qint64 length = frames > 0 ? frames : std::llround(5 * m_state.fps());
    edit(tr("Insert Graphic"), [&](TimelineState &state) {
        int track = -1;
        for (int t = state.tracks.size() - 1; t >= 0; --t)
            if (state.tracks[t].video && state.editable(t)) {
                bool free = true;
                for (const Clip &clip : state.clips)
                    if (clip.track == t && clip.start < frame + length && clip.end() > frame)
                        free = false;
                if (free) {
                    track = t;
                    break;
                }
            }
        if (track < 0)
            track = m_videoTarget;
        id = state.placeTitle(frame, track, length, QString());
        Clip *clip = state.find(id);
        if (!clip)
            return;
        clip->effects.removeIf([](const Effect &e) { return effects::isLayer(e.type); });
        int at = 0;
        for (const QJsonValue value : layers) {
            Effect effect = effectFromJson(value.toObject());
            if (effects::isLayer(effect.type))
                clip->effects.insert(at++, effect);
            else if (const EffectDef *def = effects::find(effect.type); def && def->video) {
                if (def->intrinsic) {
                    if (Effect *existing = clip->effect(effect.type))
                        *existing = effect;
                } else {
                    clip->effects.append(effect);
                }
            }
        }
        if (!name.isEmpty())
            clip->name = name.left(60);
    });
    if (id)
        setSelection({id});
    return id;
}

bool Timeline::addLayer(int id, const QString &type)
{
    return edit(type == "text" ? tr("New Text Layer") : tr("New Shape Layer"),
                [&](TimelineState &state) { state.addEffect(id, type); });
}

bool Timeline::resetEffect(int id, int index)
{
    return edit(tr("Reset Effect"), [&](TimelineState &state) {
        Clip *clip = state.find(id);
        if (!clip || index < 0 || index >= clip->effects.size() || !state.editable(clip->track))
            return;
        Effect fresh = effects::make(clip->effects[index].type);
        fresh.enabled = clip->effects[index].enabled;
        const Effect &old = clip->effects[index];
        if (old.type == "text")
            fresh.strings["text"] = old.strings.value("text");
        // A renamed instance keeps its name (Adjust 1, a Lumetri's), and a
        // Color panel mask its kind and path.
        if (old.strings.contains("instanceName"))
            fresh.strings["instanceName"] = old.strings.value("instanceName");
        if (old.type == "colorMask") {
            for (const char *key : {"maskKind", "maskShape"})
                fresh.params[key] = Param{old.param(key, 0), {}};
            fresh.strings["maskPoints"] = old.strings.value("maskPoints");
        }
        clip->effects[index] = fresh;
    });
}

qint64 Timeline::nextKey(int id, qint64 frame, bool forward) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return frame;
    qint64 best = forward ? std::numeric_limits<qint64>::max() : -1;
    for (const Effect &effect : clip->effects)
        for (const Param &param : effect.params)
            for (const Keyframe &key : param.keys) {
                const double offset = (key.time - clip->in) / clip->speed;
                const qint64 at = clip->reverse ? clip->end() - 1 - std::llround(offset) : clip->start + std::llround(offset);
                if (forward ? at > frame && at < best : at < frame && at > best)
                    best = at;
            }
    return (best < 0 || best == std::numeric_limits<qint64>::max()) ? frame : best;
}

QVariantList Timeline::graphicLayers(int id, qint64 frame) const
{
    const Clip *clip = m_state.find(id);
    QVariantList list;
    if (!clip || clip->kind != "title")
        return list;
    const double time = keyTime(*clip, frame);
    const double W = m_state.width, H = m_state.height;
    const double clipScale = clip->param("motion", "scale", time, 100) / 100.0;
    const double clipRotation = clip->param("motion", "rotation", time, 0);
    const QPointF clipCenter = QPointF(W / 2 + clip->param("motion", "x", time, 0), H / 2 + clip->param("motion", "y", time, 0))
                               + Compositor::rollOffset(*clip, frame - clip->start, time, QSizeF(W, H)) * clipScale;
    QTransform motion;
    motion.translate(clipCenter.x(), clipCenter.y());
    motion.rotate(clipRotation);
    motion.scale(clipScale, clipScale);
    motion.translate(-W / 2, -H / 2);
    const QVector<Effect> pinned = Compositor::pinLayers(clip->effects, time, QSizeF(W, H));
    for (int i = 0; i < pinned.size(); ++i) {
        const Effect &e = pinned[i];
        if (!e.enabled || !effects::isLayer(e.type))
            continue;
        const QRectF box = Compositor::layerBox(e, time);
        const double layerScale = e.param("scale", time) / 100.0;
        QTransform local;
        local.translate(W / 2 + e.param("x", time), H / 2 + e.param("y", time));
        local.rotate(e.param("rotation", time));
        local.scale(layerScale, layerScale);
        const QPointF center = motion.map(local.map(box.center()));
        list.append(QVariantMap{{"index", i}, {"type", e.type}, {"text", e.strings.value("text").toString()},
                                {"cx", center.x()}, {"cy", center.y()},
                                {"w", box.width() * layerScale * clipScale}, {"h", box.height() * layerScale * clipScale},
                                {"rotation", e.param("rotation", time) + clipRotation},
                                {"fontSize", qMax(1.0, e.param("size", time)) * layerScale * clipScale},
                                {"font", e.strings.value("font", "Noto Sans").toString()},
                                {"weight", e.strings.value("weight", "Bold").toString()},
                                {"italic", e.strings.value("style").toString() == "Italic"},
                                {"align", e.strings.value("align", "Center").toString()},
                                {"color", e.strings.value("color", "#ffffff").toString()}});
    }
    return list;
}

int Timeline::pictureClipAt(qint64 frame, double x, double y, bool fitToFrame) const
{
    int best = 0, bestTrack = -1;
    for (const Clip &clip : m_state.clips) {
        if (clip.start > frame || clip.end() <= frame || clip.track <= bestTrack || clip.kind == "transition"
            || !m_state.tracks.value(clip.track).video || m_state.tracks.value(clip.track).hidden || !clip.enabled)
            continue;
        const QVariantMap b = clipBounds(clip.id, frame, fitToFrame);
        if (!b.value("valid").toBool())
            continue;
        // Into the box's own frame: about the anchor, then unturned.
        const double ax = b.value("ax").toDouble(), ay = b.value("ay").toDouble();
        const double a = qDegreesToRadians(b.value("rotation").toDouble());
        const double px = b.value("cx").toDouble() + ax, py = b.value("cy").toDouble() + ay; // the pivot
        const double dx = x - px, dy = y - py;
        const double lx = std::cos(-a) * dx - std::sin(-a) * dy + ax, ly = std::sin(-a) * dx + std::cos(-a) * dy + ay;
        if (std::abs(lx) <= b.value("w").toDouble() / 2 && std::abs(ly) <= b.value("h").toDouble() / 2) {
            best = clip.id;
            bestTrack = clip.track;
        }
    }
    return best;
}

QVariantMap Timeline::clipBounds(int id, qint64 frame, bool fitToFrame) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || !clip->video)
        return {};
    const double time = keyTime(*clip, frame);
    QSizeF native;
    if (clip->kind == "title" || clip->kind == "matte" || clip->kind == "black" || clip->kind == "bars" || clip->kind == "hdBars" || clip->kind == "leader"
        || clip->kind == "adjustment") {
        // Graphics and generated items fill the frame; Motion moves the lot.
        native = QSizeF(m_state.width, m_state.height);
        fitToFrame = false;
    } else if (clip->kind == "sequence") {
        const int index = entryIndex(clip->sequenceId);
        if (index >= 0)
            native = QSizeF(m_sequences[index].state.width, m_sequences[index].state.height);
        fitToFrame = true;
    } else {
        native = MediaInfo::knownDisplaySize(clip->path);
        if (clip->fit >= 0)
            fitToFrame = clip->fit == 1;
    }
    if (native.isEmpty())
        native = QSizeF(m_state.width, m_state.height);
    const double fit = fitToFrame ? qMin(m_state.width / native.width(), m_state.height / native.height()) : 1.0;
    const double scale = clip->param("motion", "scale", time, 100) / 100.0;
    // Uniform Scale off: Scale is the height, Scale Width the width.
    const bool uniform = clip->param("motion", "uniform", time, 1) >= 0.5;
    const double scaleWidth = uniform ? scale : clip->param("motion", "scaleWidth", time, 100) / 100.0;
    return {{"valid", true},
            {"start", clip->start},
            {"end", clip->end()},
            {"cx", m_state.width / 2.0 + clip->param("motion", "x", time, 0)},
            {"cy", m_state.height / 2.0 + clip->param("motion", "y", time, 0)},
            {"w", native.width() * fit * scaleWidth},
            {"h", native.height() * fit * scale},
            {"rotation", clip->param("motion", "rotation", time, 0)},
            {"scale", scale * 100},
            {"scaleWidth", scaleWidth * 100},
            {"uniform", uniform},
            {"x", clip->param("motion", "x", time, 0)},
            {"y", clip->param("motion", "y", time, 0)},
            {"ax", clip->param("motion", "anchorX", time, 0)},
            {"ay", clip->param("motion", "anchorY", time, 0)},
            {"motionIndex", [clip] { for (int i = 0; i < clip->effects.size(); ++i) if (clip->effects[i].type == "motion") return i; return -1; }()}};
}

QVariant Timeline::clipBoundsIfChanged(int id, qint64 frame, bool fitToFrame, const QVariantMap &previous) const
{
    const QVariantMap next = clipBounds(id, frame, fitToFrame);
    // From script, numbers come back as doubles: compare as numbers.
    bool same = next.size() == previous.size();
    for (auto it = next.cbegin(); same && it != next.cend(); ++it) {
        const auto was = previous.constFind(it.key());
        same = was != previous.cend()
               && (it->typeId() == QMetaType::Bool ? was->toBool() == it->toBool() : was->toDouble() == it->toDouble());
    }
    return same ? QVariant::fromValue(nullptr) : QVariant(next);
}

double Timeline::bandFromValue(bool video, double value)
{
    // Opacity is linear; volume maps -60..+15 dB onto the band like Premiere,
    // 0 dB sitting a little above the middle.
    return video ? qBound(0.0, value / 100.0, 1.0) : qBound(0.0, (value + 60) / 75.0, 1.0);
}

double Timeline::valueFromBand(bool video, double band)
{
    band = qBound(0.0, band, 1.0);
    if (video)
        return band * 100;
    const double db = band * 75 - 60;
    return db <= -59.5 ? -96 : db;
}

Timeline::BandTarget Timeline::bandTarget(const Clip &clip) const
{
    BandTarget t;
    if (clip.video && m_state.validTrack(clip.track) && m_state.tracks[clip.track].keyframes == "timeRemap") {
        t = {"timeRemap", "speed", "speed"};
    } else if (clip.video) {
        t = {"opacity", "opacity", "opacity"};
    } else {
        t = {"volume", "level", "volume"};
    }
    return t;
}

// Speed on the band is logarithmic: 1% at the bottom, 100% two thirds up,
// 1000% at the top.
double Timeline::BandTarget::toBand(double value) const
{
    if (kind == "speed")
        return qBound(0.0, std::log10(qMax(1.0, value)) / 3.0, 1.0);
    return bandFromValue(kind == "opacity", value);
}

double Timeline::BandTarget::fromBand(double band) const
{
    if (kind == "speed")
        return std::round(std::pow(10.0, qBound(0.0, band, 1.0) * 3.0) * 10) / 10;
    return valueFromBand(kind == "opacity", band);
}

bool Timeline::setBand(int id, double value, qint64 frame, bool addKey)
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return false;
    const BandTarget target = bandTarget(*clip);
    const QString type = target.type, key = target.key;
    int index = -1;
    for (int i = 0; i < clip->effects.size(); ++i)
        if (clip->effects[i].type == type)
            index = i;
    if (index < 0)
        return false;
    const double time = keyTime(*clip, frame);
    const double v = target.fromBand(value);
    const bool animated = clip->effects[index].params.value(key).animated();
    return edit(target.kind == "speed" ? tr("Time Remapping") : clip->video ? tr("Opacity") : tr("Volume"), [&](TimelineState &state) {
        if (addKey && !animated)
            state.setAnimated(id, index, key, true, time);
        if (addKey || animated) {
            Param &param = state.find(id)->effects[index].params[key];
            param.setKey(time, v);
        } else {
            state.setParam(id, index, key, v, time);
        }
    }, addKey ? QString() : QString("band:%1").arg(id));
}

bool Timeline::moveBandKey(int id, double fromFrame, double toFrame, double value)
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return false;
    const BandTarget target = bandTarget(*clip);
    for (int i = 0; i < clip->effects.size(); ++i)
        if (clip->effects[i].type == target.type)
            return moveKey(id, i, target.key, fromFrame, toFrame, target.fromBand(value));
    return false;
}

bool Timeline::moveKey(int id, int index, const QString &key, double fromFrame, double toFrame, double value)
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return false;
    const double from = clip->sourceAt(fromFrame);
    const double to = clip->sourceAt(qBound(double(clip->start), toFrame, double(clip->end() - 1)));
    return edit(tr("Move Keyframe"), [&](TimelineState &state) { state.moveKey(id, index, key, from, to, value); },
                QString("movekey:%1:%2:%3").arg(id).arg(index).arg(key));
}

double Timeline::moveKeys(const QVariantList &keys, double delta)
{
    struct Move { int id, index; QString key; double frame; };
    QVector<Move> moves;
    for (const QVariant &entry : keys) {
        const QVariantMap k = entry.toMap();
        const Clip *clip = m_state.find(k.value("clipId").toInt());
        if (!clip)
            continue;
        const double frame = k.value("frame").toDouble();
        delta = qBound(double(clip->start) - frame, delta, double(clip->end() - 1) - frame);
        moves.append({clip->id, k.value("index").toInt(), k.value("key").toString(), frame});
    }
    delta = std::round(delta);
    if (moves.isEmpty() || delta == 0)
        return 0;
    // Move the keys furthest along first so none lands on one still waiting.
    std::sort(moves.begin(), moves.end(), [delta](const Move &a, const Move &b) {
        return delta > 0 ? a.frame > b.frame : a.frame < b.frame;
    });
    const bool done = edit(moves.size() > 1 ? tr("Move Keyframes") : tr("Move Keyframe"), [&](TimelineState &state) {
        for (const Move &m : moves) {
            const Clip *clip = state.find(m.id);
            if (!clip || m.index < 0 || m.index >= clip->effects.size())
                continue;
            const double from = clip->sourceAt(m.frame);
            const double to = clip->sourceAt(m.frame + delta);
            const auto &params = clip->effects[m.index].params;
            if (!params.contains(m.key))
                continue;
            double value = 0;
            bool found = false;
            for (const Keyframe &key : params[m.key].keys)
                if (std::abs(key.time - from) < 0.5) {
                    value = key.value;
                    found = true;
                    break;
                }
            if (found)
                state.moveKey(m.id, m.index, m.key, from, to, value);
        }
    });
    return done ? delta : 0;
}

bool Timeline::setKeyInterpolation(int id, int index, const QString &key, double frame, int interpolation)
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return false;
    const double time = clip->sourceAt(frame);
    return edit(tr("Keyframe Interpolation"),
                [&](TimelineState &state) { state.setKeyInterpolation(id, index, key, time, interpolation); });
}

bool Timeline::pasteKeys(int id, const QVariantList &keys, qint64 atFrame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || keys.isEmpty())
        return false;
    int pasted = 0;
    const bool done = edit(tr("Paste Keyframes"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        for (const QVariant &entry : keys) {
            const QVariantMap k = entry.toMap();
            const QString type = k.value("type").toString(), key = k.value("key").toString();
            int index = k.value("index").toInt();
            if (index < 0 || index >= target->effects.size() || target->effects[index].type != type) {
                index = -1;
                for (int i = 0; i < target->effects.size(); ++i)
                    if (target->effects[i].type == type) {
                        index = i;
                        break;
                    }
            }
            if (index < 0)
                continue;
            Effect &effect = target->effects[index];
            const EffectDef *def = effects::find(effect.type);
            const ParamDef *param = nullptr;
            if (def)
                for (const ParamDef &p : def->params)
                    if (p.key == key)
                        param = &p;
            if (!param || !param->animatable)
                continue;
            const double frame = qBound(double(target->start), double(atFrame) + k.value("offset").toDouble(), double(target->end() - 1));
            const double time = target->sourceAt(frame);
            Param &value = effect.params[key];
            value.setKey(time, qBound(param->min, k.value("value").toDouble(), param->max));
            value.setInterpolation(time, k.value("interpolation").toInt());
            ++pasted;
        }
    });
    if (done && pasted == 0)
        emit message(tr("None of the copied keyframes fit this clip's effects."));
    return done && pasted > 0;
}

bool Timeline::deleteKeys(int id, const QVariantList &keys)
{
    const Clip *clip = m_state.find(id);
    if (!clip || keys.isEmpty())
        return false;
    return edit(tr("Clear Keyframes"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        for (const QVariant &entry : keys) {
            const QVariantMap k = entry.toMap();
            const int index = k.value("index").toInt();
            if (index < 0 || index >= target->effects.size())
                continue;
            auto it = target->effects[index].params.find(k.value("key").toString());
            if (it == target->effects[index].params.end())
                continue;
            const double time = target->sourceAt(k.value("frame").toDouble());
            Param &param = *it;
            for (int i = 0; i < param.keys.size(); ++i)
                if (std::abs(param.keys[i].time - time) < 0.5) {
                    const double held = param.keys[i].value;
                    param.keys.removeAt(i);
                    if (param.keys.isEmpty())
                        param.value = held;
                    break;
                }
        }
    });
}

QVariantMap Timeline::motionPath(int id) const
{
    const Clip *clip = m_state.find(id);
    const Effect *motion = clip ? clip->effect("motion") : nullptr;
    if (!motion || (!motion->params.value("x").animated() && !motion->params.value("y").animated()))
        return {};
    const Param px = motion->params.value("x"), py = motion->params.value("y");
    QVariantList points;
    const int samples = int(std::clamp<qint64>(clip->duration, 2, 240));
    for (int i = 0; i < samples; ++i) {
        const double frame = clip->start + double(i) / (samples - 1) * (clip->duration - 1);
        const double t = clip->sourceAt(frame);
        points.append(QVariantMap{{"x", m_state.width / 2.0 + px.at(t)}, {"y", m_state.height / 2.0 + py.at(t)}});
    }
    QVariantList keys;
    QList<double> times;
    for (const Keyframe &k : px.keys) times.append(k.time);
    for (const Keyframe &k : py.keys) if (!times.contains(k.time)) times.append(k.time);
    std::sort(times.begin(), times.end());
    for (const double t : times)
        keys.append(QVariantMap{{"frame", clip->frameAt(t)}, {"x", m_state.width / 2.0 + px.at(t)},
                                {"y", m_state.height / 2.0 + py.at(t)}});
    int index = 0;
    for (int i = 0; i < clip->effects.size(); ++i)
        if (clip->effects[i].type == "motion")
            index = i;
    return {{"points", points}, {"keys", keys}, {"motionIndex", index}};
}

QVariantList Timeline::effectCatalog() const
{
    return effects::catalogForQml();
}

int Timeline::scanAudioPlugins(const QStringList &extra)
{
    const int added = effects::addPlugins(ladspa::scan(ladspa::folders(extra)));
    ++m_pluginRevision;
    emit pluginsChanged();
    return added;
}

QVariantList Timeline::audioPlugins() const
{
    QVariantList list;
    for (const ladspa::Plugin &p : ladspa::known())
        list.append(QVariantMap{{"type", QStringLiteral("ladspa:%1").arg(p.id)}, {"name", p.name}, {"maker", p.maker},
                                {"file", p.file}, {"channels", p.audioIn >= 2 ? tr("Stereo") : tr("Mono (run per channel)")}});
    return list;
}

QStringList Timeline::audioPluginFolders(const QStringList &extra) const
{
    return ladspa::folders(extra);
}

// ---- Selection --------------------------------------------------------------------

void Timeline::setSelection(QSet<int> ids)
{
    if (ids == m_selection)
        return;
    const QSet<int> old = m_selection;
    if (!m_restoringSelection) {
        if (m_selectionUndo.isEmpty() || !m_selectionPushed.isValid() || m_selectionPushed.elapsed() > 400) {
            m_selectionUndo.append(old);
            if (m_selectionUndo.size() > 100)
                m_selectionUndo.removeFirst();
        }
        m_selectionPushed.start();
        m_selectionRedo.clear();
    }
    m_selection = ids;
    // Runs of rows that flipped go out as one change each.
    int runStart = -1;
    for (int row = 0; row <= m_state.clips.size(); ++row) {
        const bool flipped = row < m_state.clips.size()
                             && old.contains(m_state.clips[row].id) != ids.contains(m_state.clips[row].id);
        if (flipped && runStart < 0)
            runStart = row;
        if (!flipped && runStart >= 0) {
            emit dataChanged(index(runStart), index(row - 1), {SelectedRole});
            runStart = -1;
        }
    }
    emit selectionChanged();
}

bool Timeline::restoreSelection(QVector<QSet<int>> &from, QVector<QSet<int>> &to)
{
    QSet<int> live;
    for (const Clip &clip : m_state.clips)
        live.insert(clip.id);
    // Skip back over selections of clips that are all gone now.
    while (!from.isEmpty()) {
        QSet<int> ids = from.takeLast();
        ids.intersect(live);
        if (ids == m_selection)
            continue;
        to.append(m_selection);
        m_restoringSelection = true;
        setSelection(ids);
        m_restoringSelection = false;
        m_selectionPushed.invalidate();
        return true;
    }
    return false;
}

bool Timeline::undoSelection()
{
    return restoreSelection(m_selectionUndo, m_selectionRedo);
}

bool Timeline::redoSelection()
{
    return restoreSelection(m_selectionRedo, m_selectionUndo);
}

void Timeline::select(int id, bool additive)
{
    const QList<int> group = expand({id});
    QSet<int> next = additive ? m_selection : QSet<int>{};
    if (additive && m_selection.contains(id))
        for (const int member : group)
            next.remove(member);
    else
        for (const int member : group)
            next.insert(member);
    setSelection(next);
}

void Timeline::selectIds(const QVariantList &ids)
{
    const QList<int> list = expand(idList(ids));
    setSelection(QSet<int>(list.begin(), list.end()));
}

void Timeline::selectForward(qint64 frame, int track)
{
    QSet<int> ids;
    for (const Clip &clip : m_state.clips)
        if (clip.end() > frame && (track < 0 || clip.track == track))
            ids.insert(clip.id);
    const QList<int> list = expand(QList<int>(ids.begin(), ids.end()));
    setSelection(QSet<int>(list.begin(), list.end()));
}

void Timeline::selectBackward(qint64 frame, int track)
{
    QSet<int> ids;
    for (const Clip &clip : m_state.clips)
        if (clip.start < frame && (track < 0 || clip.track == track))
            ids.insert(clip.id);
    const QList<int> list = expand(QList<int>(ids.begin(), ids.end()));
    setSelection(QSet<int>(list.begin(), list.end()));
}

void Timeline::selectSingle(int id, bool additive)
{
    if (!m_state.find(id))
        return;
    QSet<int> next = additive ? m_selection : QSet<int>{};
    if (additive && next.contains(id))
        next.remove(id);
    else
        next.insert(id);
    setSelection(next);
}

void Timeline::selectAllMatching()
{
    // Every use of the selected clips' sources, as Premiere's Select All Matching.
    QSet<QString> sources;
    for (const int id : m_selection)
        if (const Clip *clip = m_state.find(id))
            sources.insert(clip->kind == "sequence" ? QString("seq:%1").arg(clip->sequenceId)
                           : clip->kind == "media" ? clip->path : QString());
    sources.remove(QString());
    if (sources.isEmpty())
        return;
    QSet<int> ids;
    for (const Clip &clip : m_state.clips)
        if (sources.contains(clip.kind == "sequence" ? QString("seq:%1").arg(clip.sequenceId) : clip.path))
            ids.insert(clip.id);
    setSelection(ids);
}

bool Timeline::groupSelection(bool grouped)
{
    const QList<int> ids(m_selection.begin(), m_selection.end());
    if (grouped && ids.size() < 2) {
        emit message(tr("Select two or more clips to group."));
        return false;
    }
    return edit(grouped ? tr("Group") : tr("Ungroup"), [&](TimelineState &state) { state.group(ids, grouped); });
}

bool Timeline::selectionGrouped() const
{
    for (const int id : m_selection)
        if (const Clip *clip = m_state.find(id); clip && clip->group)
            return true;
    return false;
}

bool Timeline::closeGaps()
{
    const qint64 from = qMax<qint64>(0, m_state.inPoint);
    const qint64 to = m_state.outPoint;
    TimelineState probe = m_state;
    if (!probe.closeGaps(from, to)) {
        emit message(m_state.gaps().isEmpty() ? tr("There are no gaps in this sequence.")
                                              : tr("Gaps before clips on locked tracks stay open."));
        return false;
    }
    return edit(tr("Close Gap"), [&](TimelineState &state) { state.closeGaps(from, to); });
}

qint64 Timeline::nextGap(qint64 frame) const
{
    for (const auto &gap : m_state.gaps())
        if (gap.first > frame)
            return gap.first;
    return frame;
}

qint64 Timeline::previousGap(qint64 frame) const
{
    const auto holes = m_state.gaps();
    for (auto it = holes.crbegin(); it != holes.crend(); ++it)
        if (it->first < frame)
            return it->first;
    return frame;
}

qint64 Timeline::gapOnTrack(int track, qint64 frame, bool forward) const
{
    if (!m_state.validTrack(track))
        return frame;
    // Gap starts on this track: 0 when the first clip starts late, and
    // every clip end that isn't followed straight away by another clip.
    QVector<const Clip *> list;
    for (const Clip &clip : m_state.clips)
        if (clip.track == track)
            list.append(&clip);
    std::sort(list.begin(), list.end(), [](const Clip *a, const Clip *b) { return a->start < b->start; });
    QVector<qint64> starts;
    qint64 reached = 0;
    for (const Clip *clip : list) {
        if (clip->start > reached)
            starts.append(reached);
        reached = qMax(reached, clip->end());
    }
    if (forward) {
        for (const qint64 at : starts)
            if (at > frame)
                return at;
    } else {
        for (auto it = starts.crbegin(); it != starts.crend(); ++it)
            if (*it < frame)
                return *it;
    }
    return frame;
}

bool Timeline::selectAtPlayhead(qint64 frame)
{
    QList<int> ids;
    for (const int track : targetedTracks())
        if (const Clip *clip = m_state.validTrack(track) ? m_state.clipAt(track, frame) : nullptr)
            ids.append(clip->id);
    if (ids.isEmpty())
        return false;
    const QList<int> list = expand(ids);
    setSelection(QSet<int>(list.begin(), list.end()));
    return true;
}

bool Timeline::selectAdjacent(qint64 frame, bool forward)
{
    if (m_selection.isEmpty())
        return selectAtPlayhead(frame);
    // One step per track that has a selected clip: from its last (or
    // first) selected clip to the next (or previous) clip there.
    QHash<int, const Clip *> edge;
    for (const int id : m_selection) {
        const Clip *clip = m_state.find(id);
        if (!clip)
            continue;
        const Clip *&best = edge[clip->track];
        if (!best || (forward ? clip->start > best->start : clip->start < best->start))
            best = clip;
    }
    QList<int> next;
    for (auto it = edge.cbegin(); it != edge.cend(); ++it) {
        const Clip *from = it.value(), *pick = nullptr;
        for (const Clip &clip : m_state.clips) {
            if (clip.track != from->track || clip.id == from->id)
                continue;
            if (forward ? clip.start > from->start : clip.start < from->start) {
                if (!pick || (forward ? clip.start < pick->start : clip.start > pick->start))
                    pick = &clip;
            }
        }
        if (pick)
            next.append(pick->id);
    }
    if (next.isEmpty())
        return false;
    const QList<int> list = expand(next);
    setSelection(QSet<int>(list.begin(), list.end()));
    return true;
}

qint64 Timeline::nextTargetedEdit(qint64 frame, bool forward) const
{
    qint64 best = forward ? std::numeric_limits<qint64>::max() : -1;
    // With nothing targeted, every track's edits count, as in Premiere.
    const bool any = m_videoTargeted || m_audioTargeted;
    for (const Clip &clip : m_state.clips) {
        if (any && !isTrackTargeted(clip.track))
            continue;
        for (const qint64 edge : {clip.start, clip.end()}) {
            if (forward && edge > frame)
                best = qMin(best, edge);
            else if (!forward && edge < frame)
                best = qMax(best, edge);
        }
    }
    if (forward)
        return best == std::numeric_limits<qint64>::max() ? frame : best;
    return best < 0 ? 0 : best;
}

void Timeline::selectRange(qint64 from, qint64 to, int rowFrom, int rowTo, bool additive)
{
    if (to < from)
        std::swap(from, to);
    if (rowTo < rowFrom)
        std::swap(rowFrom, rowTo);
    QSet<int> ids = additive ? m_selection : QSet<int>{};
    for (const Clip &clip : m_state.clips) {
        const int row = m_state.displayRow(clip.track);
        if (row >= rowFrom && row <= rowTo && clip.start < to && clip.end() > from)
            ids.insert(clip.id);
    }
    const QList<int> list = expand(QList<int>(ids.begin(), ids.end()));
    setSelection(QSet<int>(list.begin(), list.end()));
}

void Timeline::selectAll()
{
    QSet<int> ids;
    for (const Clip &clip : m_state.clips)
        ids.insert(clip.id);
    setSelection(ids);
}

void Timeline::clearSelection()
{
    setSelection({});
}

QVariantList Timeline::dragGroup(int id) const
{
    QList<int> ids = m_selection.contains(id) ? QList<int>(m_selection.begin(), m_selection.end()) : expand({id});
    ids.removeAll(id);
    ids.prepend(id);
    QVariantList list;
    for (const int member : ids)
        list.append(member);
    return list;
}

// ---- Queries ----------------------------------------------------------------------

QVariantMap Timeline::clip(int id, qint64 frame) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return {};
    const double time = keyTime(*clip, frame < 0 ? clip->start : frame);
    auto keyFrame = [clip](double keyTime) {
        const double offset = (keyTime - clip->in) / clip->speed;
        return clip->reverse ? double(clip->end() - 1) - offset : clip->start + offset;
    };
    QVariantList effectList;
    int adjustmentAt = -1; // the Color Mode a colorMask belongs to
    for (int i = 0; i < clip->effects.size(); ++i) {
        const Effect &effect = clip->effects[i];
        const EffectDef *def = effects::find(effect.type);
        if (!def)
            continue;
        QVariantList params;
        for (const ParamDef &p : def->params) {
            const Param param = effect.params.value(p.key, Param{p.defaultValue, {}});
            QVariantList keys;
            for (const Keyframe &key : param.keys)
                keys.append(QVariantMap{{"frame", keyFrame(key.time)}, {"value", key.value}, {"interpolation", key.interpolation}, {"spatial", key.spatial}});
            params.append(QVariantMap{{"key", p.key}, {"label", p.label}, {"value", param.at(time)},
                                      {"defaultValue", p.defaultValue}, {"min", p.min}, {"max", p.max},
                                      {"step", p.step}, {"decimals", p.decimals}, {"suffix", p.suffix},
                                      {"choices", p.choices}, {"animatable", p.animatable},
                                      {"animated", param.animated()}, {"keys", keys}});
        }
        QVariantList strings;
        for (const StringDef &s : def->strings) {
            QVariantMap entry{{"key", s.key}, {"label", s.label}, {"kind", s.kind}, {"choices", s.choices},
                              {"value", effect.strings.value(s.key, s.defaultValue)}};
            // A keyframed color: its color here and where its keys are.
            if (s.kind == QLatin1String("color") && effect.colorAnimated(s.key)) {
                entry.insert("value", effect.colorAt(s.key, time, s.defaultValue).name());
                QVariantList keys;
                for (const double t : effect.colorKeyTimes(s.key))
                    keys.append(keyFrame(t));
                entry.insert("animated", true);
                entry.insert("keys", keys);
            }
            strings.append(entry);
        }
        // A layer's Responsive Design pin: target -1 the frame, else a layer's index.
        QVariantMap pin;
        const QString pinTo = effect.strings.value("pinTo").toString();
        if (def->layer && !pinTo.isEmpty()) {
            int target = pinTo == "frame" ? -1 : -2;
            for (int j = 0; j < clip->effects.size() && target == -2; ++j)
                if (j != i && clip->effects[j].strings.value("uid").toString() == pinTo)
                    target = j;
            if (target != -2)
                pin = {{"target", target}, {"edges", effect.strings.value("pinEdges").toString()}};
        }
        // A renamed instance (Lumetri's dropdown) shows its own name; a
        // Color panel Adjustment reads "Adjustment (Adjust 1)".
        QString shown = effect.strings.value("instanceName").toString();
        if (effect.type == "colorMode") {
            adjustmentAt = i;
            if (!shown.isEmpty())
                shown = tr("Adjustment (%1)").arg(shown);
        }
        effectList.append(QVariantMap{{"index", i}, {"type", effect.type}, {"name", shown.isEmpty() ? def->name : shown},
                                      {"adjustment", effect.type == "colorMask" ? adjustmentAt : -1},
                                      {"instance", effect.strings.value("instanceName").toString()},
                                      {"enabled", effect.enabled}, {"intrinsic", def->intrinsic},
                                      {"params", params}, {"strings", strings}, {"pin", pin},
                                      {"styleId", effect.strings.value("styleId").toInt()},
                                      {"group", effect.strings.value("group").toString()}});
    }
    return {{"clipId", clip->id},          {"name", clip->name},
            {"kind", clip->kind},          {"path", clip->path},
            {"track", clip->track},        {"trackName", m_state.trackName(clip->track)},
            {"start", clip->start},        {"length", clip->duration},
            {"inPoint", clip->in},         {"isVideo", clip->video},
            {"link", clip->link}, {"group", clip->group}, {"speed", clip->speed},
            {"reverse", clip->reverse},    {"label", clip->label}, {"maintainPitch", clip->maintainPitch},
            {"headSec", clip->headSec},    {"tailSec", clip->tailSec},
            {"stretchQuality", clip->stretchQuality}, {"stretchMode", clip->stretchMode},
            {"soundType", clip->soundType}, {"ignoreTranscript", clip->ignoreTranscript}, {"channels", clip->channels}, {"sourceChannels", clip->sourceChannels}, {"layout", clip->layout()}, {"interpolation", clip->interpolation}, {"fieldMode", clip->fieldMode}, {"reverseFields", clip->reverseFields}, {"angle", clip->angle},
            {"holdAt", clip->holdAt}, {"holdFilters", clip->holdFilters}, {"fit", clip->fit}, {"colorClip", clip->colorClip},
            {"markers", [clip] {
                 QVariantList list;
                 for (const Marker &marker : clip->markers)
                     list.append(QVariantMap{{"frame", marker.frame}, {"name", marker.name}, {"at", clip->frameAt(double(marker.frame))}});
                 return list;
             }()},
            {"enabled", clip->enabled},    {"transIn", clip->transIn},
            {"transOut", clip->transOut},  {"transInType", clip->transInType},
            {"transOutType", clip->transOutType}, {"sourceUs", clip->sourceUs},
            {"transInSettings", clip->transInSettings}, {"transOutSettings", clip->transOutSettings},
            {"hasPrev", m_state.adjacentBefore(*clip) != nullptr}, {"hasNext", m_state.adjacentAfter(*clip) != nullptr},
            {"startTimecode", m_state.displayTime(clip->start)},
            {"endTimecode", m_state.displayTime(clip->end())},
            {"durationTimecode", m_state.displayTime(clip->duration)},
            {"locked", m_state.validTrack(clip->track) && m_state.tracks[clip->track].locked},
            {"item", clip->item},
            {"effects", effectList}};
}

// Compact JSON straight from variants. QJsonObject::fromVariantMap goes
// through QCbor and cost several times the clip() it serialized, on every
// slider tick. Same output: keys in map order, numbers shortest round-trip.
static void writeJson(QString &out, const QVariant &value)
{
    const auto writeString = [&out](const QString &text) {
        out += u'"';
        for (const QChar c : text) {
            switch (c.unicode()) {
            case '"': out += QLatin1String("\\\""); break;
            case '\\': out += QLatin1String("\\\\"); break;
            case '\b': out += QLatin1String("\\b"); break;
            case '\f': out += QLatin1String("\\f"); break;
            case '\n': out += QLatin1String("\\n"); break;
            case '\r': out += QLatin1String("\\r"); break;
            case '\t': out += QLatin1String("\\t"); break;
            default:
                if (c.unicode() < 0x20)
                    out += QStringLiteral("\\u%1").arg(int(c.unicode()), 4, 16, QLatin1Char('0'));
                else
                    out += c;
            }
        }
        out += u'"';
    };
    switch (value.typeId()) {
    case QMetaType::UnknownType:
    case QMetaType::Nullptr:
        out += QLatin1String("null");
        return;
    case QMetaType::Bool:
        out += value.toBool() ? QLatin1String("true") : QLatin1String("false");
        return;
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::Long:
    case QMetaType::LongLong:
    case QMetaType::Short:
        out += QString::number(value.toLongLong());
        return;
    case QMetaType::Double:
    case QMetaType::Float: {
        const double d = value.toDouble();
        if (qIsFinite(d))
            out += QString::number(d, 'g', QLocale::FloatingPointShortest);
        else
            out += QLatin1String("null");
        return;
    }
    case QMetaType::QString:
        writeString(value.toString());
        return;
    case QMetaType::QStringList: {
        out += u'[';
        bool first = true;
        for (const QString &text : value.toStringList()) {
            if (!first)
                out += u',';
            first = false;
            writeString(text);
        }
        out += u']';
        return;
    }
    case QMetaType::QVariantList: {
        out += u'[';
        bool first = true;
        for (const QVariant &item : value.toList()) {
            if (!first)
                out += u',';
            first = false;
            writeJson(out, item);
        }
        out += u']';
        return;
    }
    case QMetaType::QVariantMap: {
        out += u'{';
        const QVariantMap map = value.toMap();
        for (auto it = map.cbegin(); it != map.cend(); ++it) {
            if (it != map.cbegin())
                out += u',';
            writeString(it.key());
            out += u':';
            writeJson(out, it.value());
        }
        out += u'}';
        return;
    }
    default: {
        // Anything else (rare here) the way Qt writes it.
        const QByteArray text = QJsonDocument(QJsonArray{QJsonValue::fromVariant(value)}).toJson(QJsonDocument::Compact);
        out += QString::fromUtf8(text.mid(1, text.size() - 2));
    }
    }
}

QStringList Timeline::clipJson(int id, qint64 frame) const
{
    QVariantMap map = clip(id, frame);
    if (map.isEmpty())
        return {};
    const QVariantList effects = map.take("effects").toList();
    QStringList parts;
    parts.reserve(effects.size() + 1);
    QString text;
    writeJson(text, map);
    parts.append(text);
    for (const QVariant &effect : effects) {
        text.clear();
        writeJson(text, effect);
        parts.append(text);
    }
    return parts;
}

QVariantMap Timeline::clipParts(int id, qint64 frame, const QStringList &known) const
{
    QVariantMap map = clip(id, frame);
    if (map.isEmpty())
        return {{"count", 0}, {"at", QVariantList()}, {"texts", QStringList()}};
    const QVariantList effects = map.take("effects").toList();
    int count = 0;
    QVariantList at;
    QStringList texts;
    QString text;
    const auto add = [&](const QVariant &value) {
        text.clear();
        writeJson(text, value);
        if (count >= known.size() || known[count] != text) {
            at.append(count);
            texts.append(text);
        }
        ++count;
    };
    add(map);
    for (const QVariant &effect : effects) {
        QVariantMap head = effect.toMap();
        const QVariantList params = head.take("params").toList();
        const QVariantList strings = head.take("strings").toList();
        head.insert("paramCount", params.size());
        head.insert("stringCount", strings.size());
        add(head);
        for (const QVariant &param : params)
            add(param);
        for (const QVariant &string : strings)
            add(string);
    }
    return {{"count", count}, {"at", at}, {"texts", texts}};
}

qint64 Timeline::snap(qint64 frame, qint64 threshold, const QVariantList &exclude, qint64 playhead) const
{
    QSet<int> ids;
    for (const QVariant &id : exclude)
        ids.insert(id.toInt());
    return m_state.snap(frame, threshold, ids, playhead);
}

qint64 Timeline::nextMarker(qint64 frame) const
{
    for (const Marker &marker : m_state.markers)
        if (marker.frame > frame)
            return marker.frame;
    return frame;
}

qint64 Timeline::previousMarker(qint64 frame) const
{
    for (auto it = m_state.markers.crbegin(); it != m_state.markers.crend(); ++it)
        if (it->frame < frame)
            return it->frame;
    return frame;
}

qint64 Timeline::parseTimecode(const QString &text, qint64 fallback) const
{
    return parseTimecodeIn(text, fallback, false);
}

bool Timeline::setStartTimecode(const QString &text)
{
    const QStringList parts = text.trimmed().split(QRegularExpression("[:;.,]"), Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts.size() > 4)
        return false;
    qint64 fields[4] = {0, 0, 0, 0};
    for (int i = 0; i < parts.size(); ++i) {
        bool ok = false;
        const qint64 value = parts[i].toLongLong(&ok);
        if (!ok || value < 0)
            return false;
        fields[4 - parts.size() + i] = value;
    }
    const qint64 frames = m_state.framesFromTimecode(fields[0], fields[1], fields[2], fields[3]);
    if (frames == m_state.startTimecode)
        return true;
    return edit(tr("Start Time"), [&](TimelineState &state) { state.startTimecode = frames; });
}

qint64 Timeline::parseTimecodeIn(const QString &text, qint64 fallback, bool relative) const
{
    // 00:01:02:03 with any separators, bare digits read from the right in
    // pairs as Premiere does, or +/- a number of frames from `fallback`.
    QString digits = text.trimmed();
    if (digits.isEmpty())
        return fallback;
    // Frames or Feet + Frames (Project Settings > Display Format) read as
    // shown; timecode, relative and .N forms below still work too.
    if (!digits.startsWith('+') && !digits.startsWith('-') && !digits.startsWith('.')) {
        const qint64 shown = m_state.parseDisplay(digits);
        if (shown >= 0)
            return shown;
        if (shown == -1 && TimelineState::displayOptions().video == "frames")
            return fallback;
    }
    if (digits.startsWith('+') || digits.startsWith('-')) {
        bool ok = false;
        const qint64 delta = TimelineState::displayOptions().video == "frames" ? digits.mid(1).toLongLong(&ok)
                                                                               : parseTimecodeIn(digits.mid(1), -1, true);
        ok = delta >= 0;
        return ok ? qMax<qint64>(0, fallback + (digits.startsWith('-') ? -delta : delta)) : fallback;
    }
    // .N: an absolute frame number, as Premiere's timecode fields take it.
    if (digits.startsWith('.') && QRegularExpression("^\\.\\d{1,9}$").match(digits).hasMatch())
        return digits.mid(1).toLongLong();
    QStringList parts = digits.split(QRegularExpression("[:;.,]"), Qt::SkipEmptyParts);
    if (parts.size() == 1) {
        const QString run = parts.first();
        if (!QRegularExpression("^\\d{1,8}$").match(run).hasMatch())
            return fallback;
        parts.clear();
        for (int end = run.size(); end > 0; end -= 2)
            parts.prepend(run.mid(qMax(0, end - 2), end - qMax(0, end - 2)));
    }
    if (parts.size() > 4)
        return fallback;
    qint64 fields[4] = {0, 0, 0, 0}; // hours, minutes, seconds, frames
    for (int i = 0; i < parts.size(); ++i) {
        bool ok = false;
        const qint64 value = parts[i].toLongLong(&ok);
        if (!ok || value < 0)
            return fallback;
        fields[4 - parts.size() + i] = value;
    }
    const qint64 frames = m_state.framesFromTimecode(fields[0], fields[1], fields[2], fields[3]);
    return relative ? frames : qMax<qint64>(0, frames - m_state.startTimecode);
}

void Timeline::setDisplayOptions(const QString &video, int frameStart, const QString &audio)
{
    TimelineState::DisplayOptions &options = TimelineState::displayOptions();
    const QString format = video == "frames" || video == "feet16" || video == "feet35" ? video : QStringLiteral("timecode");
    const QString units = audio == "ms" ? QStringLiteral("ms") : QStringLiteral("samples");
    const int start = frameStart < 0 ? -1 : qBound(0, frameStart, 1);
    if (options.video == format && options.frameStart == start && options.audio == units)
        return;
    options.video = format;
    options.frameStart = start;
    options.audio = units;
    emit displayFormatChanged();
    emit stateChanged(); // lists and labels made from the state show times
}

void Timeline::setDropFrame(bool on)
{
    if (on == m_state.dropFrame)
        return;
    edit(on ? tr("Drop-Frame Timecode") : tr("Non Drop-Frame Timecode"), [&](TimelineState &state) { state.dropFrame = on; });
    emit formatChanged();
}

int Timeline::trackAtRow(int row) const
{
    const QVector<int> order = m_state.displayOrder();
    return row >= 0 && row < order.size() ? order[row] : -1;
}

int Timeline::topVideoClipAt(qint64 frame) const
{
    const Clip *best = nullptr;
    for (const Clip &clip : m_state.clips)
        if (clip.video && clip.enabled && clip.start <= frame && clip.end() > frame && (!best || clip.track > best->track))
            best = &clip;
    return best ? best->id : 0;
}

int Timeline::clipAt(int track, qint64 frame) const
{
    const Clip *clip = m_state.clipAt(track, frame);
    return clip ? clip->id : 0;
}

void Timeline::beginGesture()
{
    if (m_gestureDepth++ == 0)
        m_gesture = ++m_gestureSerial;
}

void Timeline::endGesture()
{
    if (m_gestureDepth == 0)
        return;
    if (--m_gestureDepth == 0)
        m_gesture = 0;
}
