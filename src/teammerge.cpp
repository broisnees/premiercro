#include "teammerge.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QSet>

#include <algorithm>

namespace teammerge {
namespace {

QString tr(const char *text) { return QCoreApplication::translate("TeamMerge", text); }

// How a place in the file merges.
enum class Rule {
    Atomic,  // one value: both changing it differently is a conflict
    Object,  // key by key
    Keyed,   // an array of objects matched by a key field
    Indexed, // an array merged element by element while its length holds
    Set,     // an array of strings: additions and removals from both sides
    Mine,    // local view state (open sequences, bin view): never shared
    Max,     // id counters: the larger
};

struct Place {
    Rule rule = Rule::Atomic;
    QString key; // for Keyed
};

const QSet<QString> &keyedById()
{
    static const QSet<QString> set{"clips", "captions", "textStyles", "captionTracks", "captionStyles"};
    return set;
}

// Segments are object keys, and "#key" for an element of a keyed array.
Place placeOf(const QStringList &p)
{
    const int n = int(p.size());
    if (n == 0)
        return {Rule::Object};
    const QString &top = p[0];
    if (n == 1) {
        if (top == "app" || top == "version" || top == "activeSequence" || top == "openSequences" || top == "team"
            || top == "production")
            return {Rule::Mine};
        if (top == "media")
            return {Rule::Keyed, "path"};
        if (top == "sequences" || top == "reviewNotes")
            return {Rule::Keyed, "id"};
        if (top == "organization" || top == "settings")
            return {Rule::Object};
        return {Rule::Atomic};
    }
    if (top == "sequences") {
        if (n == 2 || (n == 3 && p[2] == "sequence"))
            return {Rule::Object};
        if (n == 4 && p[2] == "sequence") {
            const QString &k = p[3];
            if (keyedById().contains(k))
                return {Rule::Keyed, "id"};
            if (k == "markers")
                return {Rule::Keyed, "frame"};
            if (k == "tracks" || k == "submixes")
                return {Rule::Indexed};
            if (k == "nextId" || k == "nextLink")
                return {Rule::Max};
            if (k == "settings" || k == "masterEffects")
                return {Rule::Object};
        }
        return {Rule::Atomic};
    }
    if (top == "organization") {
        if (n == 2) {
            const QString &k = p[1];
            if (k == "bins" || k == "subclips")
                return {Rule::Keyed, "id"};
            if (k == "hidden" || k == "offline")
                return {Rule::Set};
            if (k == "viewState" || k == "freeform")
                return {Rule::Mine};
            return {Rule::Object};
        }
        return {Rule::Atomic};
    }
    if (top == "reviewNotes") {
        if (n == 2)
            return {Rule::Object};
        if (n == 3 && p[2] == "replies")
            return {Rule::Keyed, "id"};
        return {Rule::Atomic};
    }
    return {Rule::Atomic};
}

QString keyText(const QJsonValue &value)
{
    if (value.isString())
        return value.toString();
    if (value.isDouble())
        return QString::number(value.toDouble(), 'g', 17);
    return {};
}

QString sequenceName(const QJsonObject &root, const QString &id)
{
    for (const QJsonValue v : root.value("sequences").toArray())
        if (keyText(v.toObject().value("id")) == id)
            return v.toObject().value("name").toString();
    return id;
}

struct Merger {
    const QHash<QString, QString> &choices;
    const QJsonObject &mineRoot;
    const QJsonObject &theirsRoot;
    QVector<Conflict> conflicts;

    QString label(const QStringList &p, const QJsonValue &m, const QJsonValue &t) const
    {
        const QJsonObject any = (m.isObject() ? m : t).toObject();
        const QString name = any.value("name").toString();
        auto seq = [&] {
            const QString id = p.value(1).mid(1);
            const QString n = sequenceName(mineRoot, id);
            return n == id ? sequenceName(theirsRoot, id) : n;
        };
        if (p.value(0) == "sequences") {
            if (p.size() == 2)
                return tr("Sequence \"%1\"").arg(seq());
            if (p.size() == 3)
                return tr("Name of sequence \"%1\"").arg(seq());
            if (p.size() == 5 && p[3] == "clips")
                return tr("Clip \"%1\" in %2").arg(name.isEmpty() ? QFileInfoName(any.value("path").toString()) : name, seq());
            if (p.size() == 5 && p[3] == "captions")
                return tr("Caption \"%1\" in %2").arg(any.value("text").toString().left(40), seq());
            if (p.size() == 5 && p[3] == "markers")
                return tr("Marker \"%1\" in %2").arg(name, seq());
            if (p.size() == 5 && p[3] == "tracks")
                return tr("Track %1 in %2").arg(p[4].toInt() + 1).arg(seq());
            return tr("%1 of %2").arg(p.mid(3).join(" "), seq());
        }
        if (p.value(0) == "media")
            return tr("Media \"%1\"").arg(QFileInfoName(p.value(1).mid(1)));
        if (p.value(0) == "organization" && p.value(1) == "bins")
            return tr("Bin \"%1\"").arg(name);
        if (p.value(0) == "reviewNotes")
            return tr("Review note \"%1\"").arg((m.isObject() ? m : t).toObject().value("text").toString().left(40));
        if (p.value(0) == "settings")
            return tr("Project setting %1").arg(p.value(1));
        return p.join("/");
    }
    static QString QFileInfoName(const QString &path) { return path.section('/', -1); }

    QJsonValue conflict(const QStringList &p, const QJsonValue &b, const QJsonValue &m, const QJsonValue &t)
    {
        const QString path = p.join('/');
        Conflict c{path, label(p, m, t), m.isUndefined() ? "deletedMine" : t.isUndefined() ? "deletedTheirs" : "edit", b, m, t};
        conflicts.append(c);
        return choices.value(path) == "theirs" ? t : m;
    }

    QJsonValue value(const QStringList &p, const QJsonValue &b, const QJsonValue &m, const QJsonValue &t)
    {
        if (m == t)
            return m;
        const Place place = placeOf(p);
        if (place.rule == Rule::Mine)
            return m.isUndefined() ? t : m;
        if (place.rule == Rule::Max && m.isDouble() && t.isDouble())
            return std::max(m.toDouble(), t.toDouble());
        if (m == b)
            return t;
        if (t == b)
            return m;
        // Both changed it, differently.
        if (b.isUndefined() || m.isUndefined() || t.isUndefined())
            return conflict(p, b, m, t);
        switch (place.rule) {
        case Rule::Object:
            if (b.isObject() && m.isObject() && t.isObject())
                return object(p, b.toObject(), m.toObject(), t.toObject());
            break;
        case Rule::Keyed:
            if (b.isArray() && m.isArray() && t.isArray())
                return keyed(p, place.key, b.toArray(), m.toArray(), t.toArray());
            break;
        case Rule::Indexed:
            if (b.isArray() && m.isArray() && t.isArray() && b.toArray().size() == m.toArray().size()
                && m.toArray().size() == t.toArray().size()) {
                QJsonArray out;
                const QJsonArray ba = b.toArray(), ma = m.toArray(), ta = t.toArray();
                for (int i = 0; i < ma.size(); ++i)
                    out.append(value(p + QStringList{QString::number(i)}, ba[i], ma[i], ta[i]));
                return out;
            }
            break;
        case Rule::Set:
            if (b.isArray() && m.isArray() && t.isArray()) {
                const QStringList bs = b.toVariant().toStringList(), ms = m.toVariant().toStringList(),
                                  ts = t.toVariant().toStringList();
                QStringList out;
                for (const QString &s : ms + ts)
                    if (!out.contains(s) && !(bs.contains(s) && (!ms.contains(s) || !ts.contains(s))))
                        out.append(s);
                return QJsonArray::fromStringList(out);
            }
            break;
        default:
            break;
        }
        return conflict(p, b, m, t);
    }

    QJsonObject object(const QStringList &p, const QJsonObject &b, const QJsonObject &m, const QJsonObject &t)
    {
        QJsonObject out;
        QStringList keys = m.keys();
        for (const QString &k : t.keys())
            if (!keys.contains(k))
                keys.append(k);
        for (const QString &k : b.keys())
            if (!keys.contains(k))
                keys.append(k);
        for (const QString &k : keys) {
            const QJsonValue v = value(p + QStringList{k}, b.value(k), m.value(k), t.value(k));
            if (!v.isUndefined())
                out.insert(k, v);
        }
        return out;
    }

    QJsonArray keyed(const QStringList &p, const QString &field, const QJsonArray &b, const QJsonArray &m, const QJsonArray &t)
    {
        auto index = [&field](const QJsonArray &array, QStringList *order) {
            QHash<QString, QJsonValue> map;
            for (const QJsonValue v : array) {
                const QString key = keyText(v.toObject().value(field));
                if (map.contains(key))
                    continue;
                map.insert(key, v);
                if (order)
                    order->append(key);
            }
            return map;
        };
        QStringList order, theirsOrder;
        const QHash<QString, QJsonValue> bm = index(b, nullptr), mm = index(m, &order), tm = index(t, &theirsOrder);
        for (const QString &k : theirsOrder)
            if (!mm.contains(k))
                order.append(k);
        QJsonArray out;
        for (const QString &k : order) {
            // A missing element is undefined (deleted or never there), not null.
            const QJsonValue none(QJsonValue::Undefined);
            const QJsonValue v = value(p + QStringList{"#" + k}, bm.value(k, none), mm.value(k, none), tm.value(k, none));
            if (!v.isUndefined())
                out.append(v);
        }
        return out;
    }
};

// Ids both sides gave to different new things: theirs get fresh ones.
// Returns old to new.
QHash<int, int> renumber(QJsonArray &theirs, const QJsonArray &base, const QJsonArray &mine, int floor = 0)
{
    QSet<int> baseIds;
    QHash<int, QJsonValue> mineById;
    int next = floor;
    for (const QJsonValue v : base) {
        baseIds.insert(v.toObject().value("id").toInt());
        next = std::max(next, v.toObject().value("id").toInt());
    }
    for (const QJsonValue v : mine) {
        mineById.insert(v.toObject().value("id").toInt(), v);
        next = std::max(next, v.toObject().value("id").toInt());
    }
    for (const QJsonValue v : theirs)
        next = std::max(next, v.toObject().value("id").toInt());
    QHash<int, int> map;
    for (int i = 0; i < theirs.size(); ++i) {
        QJsonObject o = theirs[i].toObject();
        const int id = o.value("id").toInt();
        if (baseIds.contains(id) || !mineById.contains(id) || mineById.value(id) == QJsonValue(o))
            continue;
        map.insert(id, ++next);
        o.insert("id", next);
        theirs[i] = o;
    }
    return map;
}

QJsonArray arrayAt(const QJsonObject &root, const QString &key) { return root.value(key).toArray(); }

QJsonObject findById(const QJsonArray &array, int id)
{
    for (const QJsonValue v : array)
        if (v.toObject().value("id").toInt() == id)
            return v.toObject();
    return {};
}

// Link and group numbers new on both sides mean different things: theirs
// move to numbers nobody uses.
void renumberField(QJsonArray &theirClips, const QJsonArray &baseClips, const QJsonArray &mineClips, const QString &field)
{
    QSet<int> inBase, inMine, inTheirs;
    int top = 0;
    for (const QJsonValue v : baseClips)
        inBase.insert(v.toObject().value(field).toInt());
    for (const QJsonValue v : mineClips)
        inMine.insert(v.toObject().value(field).toInt());
    for (const QJsonValue v : theirClips)
        inTheirs.insert(v.toObject().value(field).toInt());
    for (const QSet<int> *set : {&inBase, &inMine, &inTheirs})
        for (const int n : *set)
            top = std::max(top, n);
    QHash<int, int> map;
    for (const int n : inTheirs)
        if (n != 0 && !inBase.contains(n) && inMine.contains(n))
            map.insert(n, ++top);
    if (map.isEmpty())
        return;
    for (int i = 0; i < theirClips.size(); ++i) {
        QJsonObject o = theirClips[i].toObject();
        const int n = o.value(field).toInt();
        if (map.contains(n)) {
            o.insert(field, map.value(n));
            theirClips[i] = o;
        }
    }
}

// Within one sequence that both sides have: new clips, captions and
// styles under the same id.
QJsonObject prepareSequence(QJsonObject theirs, const QJsonObject &base, const QJsonObject &mine)
{
    QJsonArray clips = theirs.value("clips").toArray();
    const QJsonArray baseClips = base.value("clips").toArray(), mineClips = mine.value("clips").toArray();
    renumberField(clips, baseClips, mineClips, "link");
    renumberField(clips, baseClips, mineClips, "group");
    renumber(clips, baseClips, mineClips);
    theirs.insert("clips", clips);
    for (const QString &key : {QStringLiteral("captions"), QStringLiteral("textStyles")}) {
        QJsonArray list = theirs.value(key).toArray();
        const QHash<int, int> map = renumber(list, base.value(key).toArray(), mine.value(key).toArray());
        theirs.insert(key, list);
        if (key == "textStyles" && !map.isEmpty()) {
            // Text layers name their style by id.
            QJsonArray updated = theirs.value("clips").toArray();
            for (int i = 0; i < updated.size(); ++i) {
                QJsonObject clip = updated[i].toObject();
                QJsonArray effects = clip.value("effects").toArray();
                bool changed = false;
                for (int e = 0; e < effects.size(); ++e) {
                    QJsonObject effect = effects[e].toObject();
                    QJsonObject strings = effect.value("strings").toObject();
                    const int style = strings.value("styleId").toString().toInt();
                    if (map.contains(style)) {
                        strings.insert("styleId", QString::number(map.value(style)));
                        effect.insert("strings", strings);
                        effects[e] = effect;
                        changed = true;
                    }
                }
                if (changed) {
                    clip.insert("effects", effects);
                    updated[i] = clip;
                }
            }
            theirs.insert("clips", updated);
        }
    }
    return theirs;
}

// Renumbers what both sides added under one id, on their side, before the
// merge proper.
QJsonObject prepareTheirs(QJsonObject theirs, const QJsonObject &base, const QJsonObject &mine)
{
    // Sequences, and the nested-sequence clips that point at them.
    QJsonArray sequences = arrayAt(theirs, "sequences");
    const QHash<int, int> seqMap = renumber(sequences, arrayAt(base, "sequences"), arrayAt(mine, "sequences"));
    if (!seqMap.isEmpty()) {
        for (int i = 0; i < sequences.size(); ++i) {
            QJsonObject entry = sequences[i].toObject();
            QJsonObject seq = entry.value("sequence").toObject();
            QJsonArray clips = seq.value("clips").toArray();
            for (int c = 0; c < clips.size(); ++c) {
                QJsonObject clip = clips[c].toObject();
                const int target = clip.value("sequenceId").toInt();
                if (seqMap.contains(target)) {
                    clip.insert("sequenceId", seqMap.value(target));
                    clips[c] = clip;
                }
            }
            seq.insert("clips", clips);
            entry.insert("sequence", seq);
            sequences[i] = entry;
        }
    }
    for (int i = 0; i < sequences.size(); ++i) {
        QJsonObject entry = sequences[i].toObject();
        const int id = entry.value("id").toInt();
        const QJsonObject mineEntry = findById(arrayAt(mine, "sequences"), id);
        if (mineEntry.isEmpty())
            continue;
        const QJsonObject baseEntry = findById(arrayAt(base, "sequences"), id);
        entry.insert("sequence", prepareSequence(entry.value("sequence").toObject(), baseEntry.value("sequence").toObject(),
                                                 mineEntry.value("sequence").toObject()));
        sequences[i] = entry;
    }
    theirs.insert("sequences", sequences);

    // Bins (placement values and parents point at them) and subclips
    // (placed and labelled by "subclip://id").
    QJsonObject org = theirs.value("organization").toObject();
    const QJsonObject baseOrg = base.value("organization").toObject(), mineOrg = mine.value("organization").toObject();
    QJsonArray bins = org.value("bins").toArray();
    const QHash<int, int> binMap = renumber(bins, baseOrg.value("bins").toArray(), mineOrg.value("bins").toArray());
    QJsonArray subclips = org.value("subclips").toArray();
    const QHash<int, int> subMap = renumber(subclips, baseOrg.value("subclips").toArray(), mineOrg.value("subclips").toArray());
    if (!binMap.isEmpty()) {
        for (int i = 0; i < bins.size(); ++i) {
            QJsonObject bin = bins[i].toObject();
            if (binMap.contains(bin.value("parent").toInt())) {
                bin.insert("parent", binMap.value(bin.value("parent").toInt()));
                bins[i] = bin;
            }
        }
        QJsonObject placement = org.value("placement").toObject();
        for (auto it = placement.begin(); it != placement.end(); ++it)
            if (binMap.contains(it.value().toInt()))
                it.value() = binMap.value(it.value().toInt());
        org.insert("placement", placement);
    }
    if (!subMap.isEmpty()) {
        for (const QString &section : {QStringLiteral("placement"), QStringLiteral("labels")}) {
            const QJsonObject before = org.value(section).toObject();
            QJsonObject after;
            for (auto it = before.begin(); it != before.end(); ++it) {
                QString key = it.key();
                if (key.startsWith("subclip://")) {
                    const int id = key.mid(10).toInt();
                    if (subMap.contains(id))
                        key = QString("subclip://%1").arg(subMap.value(id));
                }
                after.insert(key, it.value());
            }
            org.insert(section, after);
        }
    }
    org.insert("bins", bins);
    org.insert("subclips", subclips);
    theirs.insert("organization", org);
    return theirs;
}

// Media "relative" paths depend on where each copy of the file sits; the
// absolute path names the media.
QJsonObject withoutRelative(QJsonObject root)
{
    QJsonArray media = root.value("media").toArray();
    for (int i = 0; i < media.size(); ++i) {
        QJsonObject o = media[i].toObject();
        o.remove("relative");
        media[i] = o;
    }
    root.insert("media", media);
    return root;
}

// After the merge: id counters above every id in use.
QJsonObject fixCounters(QJsonObject root)
{
    QJsonArray sequences = root.value("sequences").toArray();
    for (int i = 0; i < sequences.size(); ++i) {
        QJsonObject entry = sequences[i].toObject();
        QJsonObject seq = entry.value("sequence").toObject();
        int nextId = seq.value("nextId").toInt(1), nextLink = seq.value("nextLink").toInt(1);
        for (const QJsonValue v : seq.value("clips").toArray()) {
            nextId = std::max(nextId, v.toObject().value("id").toInt() + 1);
            nextLink = std::max(nextLink, v.toObject().value("link").toInt() + 1);
            nextLink = std::max(nextLink, v.toObject().value("group").toInt() + 1);
        }
        if (seq.contains("nextId"))
            seq.insert("nextId", nextId);
        if (seq.contains("nextLink"))
            seq.insert("nextLink", nextLink);
        entry.insert("sequence", seq);
        sequences[i] = entry;
    }
    root.insert("sequences", sequences);
    return root;
}

} // namespace

Result merge(const QJsonObject &base, const QJsonObject &mineIn, const QJsonObject &theirsIn,
             const QHash<QString, QString> &choices)
{
    const QJsonObject b = withoutRelative(base), m = withoutRelative(mineIn);
    const QJsonObject t = prepareTheirs(withoutRelative(theirsIn), b, m);
    Merger merger{choices, m, t, {}};
    Result result;
    result.merged = fixCounters(merger.object({}, b, m, t));
    result.conflicts = merger.conflicts;
    return result;
}

namespace {

QHash<QString, QJsonObject> byKey(const QJsonArray &array, const QString &field)
{
    QHash<QString, QJsonObject> map;
    for (const QJsonValue v : array)
        map.insert(keyText(v.toObject().value(field)), v.toObject());
    return map;
}

} // namespace

QList<int> changedSequences(const QJsonObject &before, const QJsonObject &after)
{
    const auto a = byKey(before.value("sequences").toArray(), "id"), b = byKey(after.value("sequences").toArray(), "id");
    QList<int> out;
    for (auto it = b.begin(); it != b.end(); ++it)
        if (a.value(it.key()) != it.value())
            out.append(it.key().toInt());
    for (auto it = a.begin(); it != a.end(); ++it)
        if (!b.contains(it.key()))
            out.append(it.key().toInt());
    std::sort(out.begin(), out.end());
    return out;
}

QStringList describeChanges(const QJsonObject &before, const QJsonObject &after)
{
    QStringList lines;
    const auto beforeSeq = byKey(before.value("sequences").toArray(), "id");
    const auto afterSeq = byKey(after.value("sequences").toArray(), "id");
    for (auto it = afterSeq.begin(); it != afterSeq.end(); ++it) {
        const QString name = it.value().value("name").toString();
        if (!beforeSeq.contains(it.key())) {
            lines.append(tr("Added sequence %1").arg(name));
            continue;
        }
        const QJsonObject old = beforeSeq.value(it.key());
        if (old == it.value())
            continue;
        if (old.value("name") != it.value().value("name"))
            lines.append(tr("Renamed sequence %1 to %2").arg(old.value("name").toString(), name));
        const QJsonObject os = old.value("sequence").toObject(), ns = it.value().value("sequence").toObject();
        const auto oc = byKey(os.value("clips").toArray(), "id"), nc = byKey(ns.value("clips").toArray(), "id");
        int added = 0, removed = 0, changed = 0;
        for (auto c = nc.begin(); c != nc.end(); ++c) {
            if (!oc.contains(c.key()))
                ++added;
            else if (oc.value(c.key()) != c.value())
                ++changed;
        }
        for (auto c = oc.begin(); c != oc.end(); ++c)
            removed += !nc.contains(c.key());
        QStringList parts;
        if (added)
            parts.append(tr("%1 clip(s) added").arg(added));
        if (removed)
            parts.append(tr("%1 removed").arg(removed));
        if (changed)
            parts.append(tr("%1 changed").arg(changed));
        if (os.value("markers") != ns.value("markers"))
            parts.append(tr("markers"));
        if (os.value("captions") != ns.value("captions"))
            parts.append(tr("captions"));
        QJsonObject restOld = os, restNew = ns;
        for (const char *key : {"clips", "markers", "captions", "nextId", "nextLink"}) {
            restOld.remove(key);
            restNew.remove(key);
        }
        if (restOld != restNew)
            parts.append(tr("settings or tracks"));
        if (!parts.isEmpty())
            lines.append(tr("%1: %2").arg(name, parts.join(", ")));
    }
    for (auto it = beforeSeq.begin(); it != beforeSeq.end(); ++it)
        if (!afterSeq.contains(it.key()))
            lines.append(tr("Deleted sequence %1").arg(it.value().value("name").toString()));
    const auto om = byKey(before.value("media").toArray(), "path"), nm = byKey(after.value("media").toArray(), "path");
    int mediaAdded = 0, mediaRemoved = 0;
    for (auto it = nm.begin(); it != nm.end(); ++it)
        mediaAdded += !om.contains(it.key());
    for (auto it = om.begin(); it != om.end(); ++it)
        mediaRemoved += !nm.contains(it.key());
    if (mediaAdded)
        lines.append(tr("Imported %1 media file(s)").arg(mediaAdded));
    if (mediaRemoved)
        lines.append(tr("Removed %1 media file(s)").arg(mediaRemoved));
    const QJsonObject oo = before.value("organization").toObject(), no = after.value("organization").toObject();
    if (oo.value("bins") != no.value("bins") || oo.value("placement") != no.value("placement"))
        lines.append(tr("Reorganized bins"));
    const auto on = byKey(before.value("reviewNotes").toArray(), "id"), nn = byKey(after.value("reviewNotes").toArray(), "id");
    int notesAdded = 0, notesChanged = 0;
    for (auto it = nn.begin(); it != nn.end(); ++it) {
        if (!on.contains(it.key()))
            ++notesAdded;
        else if (on.value(it.key()) != it.value())
            ++notesChanged;
    }
    if (notesAdded)
        lines.append(tr("%1 review note(s) added").arg(notesAdded));
    if (notesChanged)
        lines.append(tr("%1 review note(s) updated").arg(notesChanged));
    if (before.value("settings") != after.value("settings"))
        lines.append(tr("Project settings"));
    return lines;
}

} // namespace teammerge
