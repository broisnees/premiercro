#include "reviewnotes.h"

#include "project.h"
#include "timeline.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>

#include <algorithm>

namespace {

QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
QString now() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODate); }

QString csvField(QString text)
{
    if (text.contains(QRegularExpression(QStringLiteral("[\",\\n\\r]"))))
        return '"' + text.replace('"', "\"\"") + '"';
    return text;
}

QList<QStringList> parseCsv(const QString &text)
{
    QList<QStringList> rows;
    QStringList row;
    QString field;
    bool quoted = false, any = false;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (quoted) {
            if (c == '"' && i + 1 < text.size() && text[i + 1] == '"') {
                field += '"';
                ++i;
            } else if (c == '"') {
                quoted = false;
            } else {
                field += c;
            }
            continue;
        }
        if (c == '"') {
            quoted = true;
            any = true;
        } else if (c == ',' || c == ';' || c == '\t') {
            // Frame.io writes commas; spreadsheets in some locales semicolons.
            if (c == ';' && !text.left(text.indexOf('\n')).contains(';'))
                field += c;
            else {
                row.append(field);
                field.clear();
                any = true;
            }
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
                ++i;
            if (any || !field.isEmpty()) {
                row.append(field);
                rows.append(row);
            }
            row.clear();
            field.clear();
            any = false;
        } else {
            field += c;
            any = true;
        }
    }
    if (any || !field.isEmpty()) {
        row.append(field);
        rows.append(row);
    }
    return rows;
}

} // namespace

ReviewNotes::ReviewNotes(Project *project, Timeline *timeline, QObject *parent)
    : QObject(parent), m_project(project), m_timeline(timeline)
{
    if (m_project)
        m_project->addSection(
            "reviewNotes",
            [this]() -> QJsonValue {
                if (m_notes.isEmpty())
                    return QJsonValue::Undefined;
                return QJsonArray::fromVariantList(m_notes);
            },
            [this](const QJsonValue &value) {
                m_notes = value.toArray().toVariantList();
                m_selected.clear();
                emit selectedChanged();
                emit changed();
            });
    if (m_timeline)
        connect(m_timeline, &Timeline::sequencesChanged, this, &ReviewNotes::changed);
}

QString ReviewNotes::author() const
{
    if (!m_author.trimmed().isEmpty())
        return m_author.trimmed();
    const QString user = qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME"));
    return user.isEmpty() ? tr("Editor") : user;
}

void ReviewNotes::setAuthor(const QString &author)
{
    if (author == m_author)
        return;
    m_author = author;
    emit authorChanged();
}

void ReviewNotes::setShowResolved(bool on)
{
    if (on == m_showResolved)
        return;
    m_showResolved = on;
    emit changed();
}

void ReviewNotes::setSelected(const QString &id)
{
    if (id == m_selected)
        return;
    m_selected = id;
    emit selectedChanged();
}

QVariantList ReviewNotes::current() const
{
    const int sequence = m_timeline ? m_timeline->activeSequence() : 1;
    QVariantList list;
    for (const QVariant &v : m_notes) {
        const QVariantMap n = v.toMap();
        if (n.value("sequence").toInt() == sequence && (m_showResolved || !n.value("resolved").toBool()))
            list.append(n);
    }
    std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("frame").toLongLong() < b.toMap().value("frame").toLongLong();
    });
    return list;
}

int ReviewNotes::indexOf(const QString &id) const
{
    for (int i = 0; i < m_notes.size(); ++i)
        if (m_notes[i].toMap().value("id").toString() == id)
            return i;
    return -1;
}

QVariantMap ReviewNotes::note(const QString &id) const
{
    const int i = indexOf(id);
    return i < 0 ? QVariantMap() : m_notes[i].toMap();
}

void ReviewNotes::edited()
{
    if (m_project)
        m_project->markChanged();
    emit changed();
}

QString ReviewNotes::add(const QString &text, qint64 frame, qint64 end)
{
    const QString id = newId();
    m_notes.append(QVariantMap{{"id", id},
                               {"sequence", m_timeline ? m_timeline->activeSequence() : 1},
                               {"frame", qMax<qint64>(0, frame)},
                               {"end", end > frame ? end : -1},
                               {"author", author()},
                               {"text", text.trimmed()},
                               {"created", now()},
                               {"resolved", false},
                               {"replies", QVariantList()}});
    m_selected = id;
    edited();
    emit selectedChanged();
    return id;
}

bool ReviewNotes::setText(const QString &id, const QString &text)
{
    const int i = indexOf(id);
    if (i < 0)
        return false;
    QVariantMap n = m_notes[i].toMap();
    if (n.value("text").toString() == text.trimmed())
        return false;
    n.insert("text", text.trimmed());
    n.insert("edited", now());
    m_notes[i] = n;
    edited();
    return true;
}

bool ReviewNotes::setResolved(const QString &id, bool resolved)
{
    const int i = indexOf(id);
    if (i < 0)
        return false;
    QVariantMap n = m_notes[i].toMap();
    if (n.value("resolved").toBool() == resolved)
        return false;
    n.insert("resolved", resolved);
    n.insert("resolvedBy", resolved ? author() : QString());
    m_notes[i] = n;
    edited();
    return true;
}

bool ReviewNotes::setRange(const QString &id, qint64 frame, qint64 end)
{
    const int i = indexOf(id);
    if (i < 0)
        return false;
    QVariantMap n = m_notes[i].toMap();
    n.insert("frame", qMax<qint64>(0, frame));
    n.insert("end", end > frame ? end : -1);
    m_notes[i] = n;
    edited();
    return true;
}

bool ReviewNotes::remove(const QString &id)
{
    const int i = indexOf(id);
    if (i < 0)
        return false;
    m_notes.removeAt(i);
    if (m_selected == id) {
        m_selected.clear();
        emit selectedChanged();
    }
    edited();
    return true;
}

bool ReviewNotes::reply(const QString &id, const QString &text)
{
    const int i = indexOf(id);
    if (i < 0 || text.trimmed().isEmpty())
        return false;
    QVariantMap n = m_notes[i].toMap();
    QVariantList replies = n.value("replies").toList();
    replies.append(QVariantMap{{"id", newId()}, {"author", author()}, {"text", text.trimmed()}, {"created", now()}});
    n.insert("replies", replies);
    m_notes[i] = n;
    edited();
    return true;
}

qint64 ReviewNotes::nextNote(qint64 frame, bool forward) const
{
    qint64 best = -1;
    for (const QVariant &v : current()) {
        const qint64 f = v.toMap().value("frame").toLongLong();
        if (forward ? (f > frame && (best < 0 || f < best)) : (f < frame && (best < 0 || f > best)))
            best = f;
    }
    return best;
}

QString ReviewNotes::timecode(qint64 frame) const
{
    return m_timeline ? m_timeline->state().timecode(frame) : QString::number(frame);
}

qint64 ReviewNotes::parseTimecode(const QString &text, const TimelineState &state)
{
    const QString t = text.trimmed();
    bool ok = false;
    const qint64 plain = t.toLongLong(&ok);
    if (ok)
        return plain; // a bare frame number
    const QRegularExpressionMatch m =
        QRegularExpression(QStringLiteral("^(\\d+)[:;.](\\d+)[:;.](\\d+)([:;.])(\\d+)$")).match(t);
    if (!m.hasMatch())
        return -1;
    const qint64 nominal = qMax<qint64>(1, std::llround(state.fps()));
    const qint64 h = m.captured(1).toLongLong(), mi = m.captured(2).toLongLong(), s = m.captured(3).toLongLong(),
                 f = m.captured(5).toLongLong();
    qint64 frame = ((h * 3600 + mi * 60 + s) * nominal) + f;
    if (state.usesDropFrame()) {
        const qint64 drop = nominal / 15, minutes = h * 60 + mi;
        frame -= drop * (minutes - minutes / 10);
    }
    return frame;
}

QString ReviewNotes::toCsv(const QVariantList &notes, const TimelineState &state)
{
    QStringList lines{QStringLiteral("#,Timecode,Timecode Out,Commenter,Comment,Resolved,Replies,Created")};
    int number = 0;
    for (const QVariant &v : notes) {
        const QVariantMap n = v.toMap();
        QStringList replies;
        for (const QVariant &r : n.value("replies").toList())
            replies.append(r.toMap().value("author").toString() + ": " + r.toMap().value("text").toString());
        const qint64 end = n.value("end").toLongLong();
        lines.append(QStringList{QString::number(++number), state.timecode(n.value("frame").toLongLong()),
                                 end >= 0 ? state.timecode(end) : QString(), csvField(n.value("author").toString()),
                                 csvField(n.value("text").toString()), n.value("resolved").toBool() ? "Yes" : "No",
                                 csvField(replies.join("\n")), n.value("created").toString()}
                         .join(','));
    }
    return lines.join("\r\n") + "\r\n";
}

QVariantList ReviewNotes::fromCsv(const QString &text, const TimelineState &state)
{
    const QList<QStringList> rows = parseCsv(text);
    if (rows.isEmpty())
        return {};
    // Columns by name, as Frame.io and other review tools title them.
    const QStringList header = rows.first();
    auto column = [&header](const QStringList &names) {
        for (int i = 0; i < header.size(); ++i)
            if (names.contains(header[i].trimmed().toLower()))
                return i;
        return -1;
    };
    const int tc = column({"timecode", "timecode in", "time", "tc", "in", "frame"});
    const int out = column({"timecode out", "out", "end", "timecode end"});
    const int who = column({"commenter", "name", "author", "user", "owner"});
    const int body = column({"comment", "text", "note", "notes", "comments"});
    const int done = column({"resolved", "completed", "complete", "status", "done"});
    const int replies = column({"replies", "reply"});
    if (tc < 0 || body < 0)
        return {};
    QVariantList notes;
    for (int r = 1; r < rows.size(); ++r) {
        const QStringList &row = rows[r];
        const qint64 frame = parseTimecode(row.value(tc), state);
        const QString comment = row.value(body).trimmed();
        if (frame < 0 || comment.isEmpty())
            continue;
        const qint64 end = out >= 0 ? parseTimecode(row.value(out), state) : -1;
        const QString status = row.value(done).trimmed().toLower();
        QVariantList replyList;
        if (replies >= 0)
            for (const QString &line : row.value(replies).split('\n', Qt::SkipEmptyParts)) {
                const int colon = line.indexOf(": ");
                replyList.append(QVariantMap{{"id", newId()},
                                             {"author", colon > 0 ? line.left(colon) : QString()},
                                             {"text", colon > 0 ? line.mid(colon + 2) : line},
                                             {"created", now()}});
            }
        notes.append(QVariantMap{{"id", newId()},
                                 {"frame", frame},
                                 {"end", end > frame ? end : -1},
                                 {"author", who >= 0 ? row.value(who).trimmed() : QString()},
                                 {"text", comment},
                                 {"created", now()},
                                 {"resolved", status == "yes" || status == "true" || status == "1" || status == "resolved"
                                                  || status == "completed" || status == "done"},
                                 {"replies", replyList}});
    }
    return notes;
}

bool ReviewNotes::exportJson(const QString &path) const
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    QVariantList list = current();
    if (!m_showResolved) // export everything on the sequence, hidden or not
        for (const QVariant &v : m_notes)
            if (v.toMap().value("resolved").toBool() && v.toMap().value("sequence").toInt() == m_timeline->activeSequence())
                list.append(v);
    const QJsonObject root{{"app", "a1edit-review"},
                           {"sequence", m_timeline ? m_timeline->activeName() : QString()},
                           {"fps", m_timeline ? m_timeline->fps() : 30.0},
                           {"notes", QJsonArray::fromVariantList(list)}};
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return file.commit();
}

bool ReviewNotes::exportCsv(const QString &path) const
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    QVariantList list;
    for (const QVariant &v : m_notes)
        if (!m_timeline || v.toMap().value("sequence").toInt() == m_timeline->activeSequence())
            list.append(v);
    std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("frame").toLongLong() < b.toMap().value("frame").toLongLong();
    });
    file.write(toCsv(list, m_timeline ? m_timeline->state() : TimelineState()).toUtf8());
    return file.commit();
}

int ReviewNotes::merge(const QVariantList &incoming)
{
    const int sequence = m_timeline ? m_timeline->activeSequence() : 1;
    int count = 0;
    for (const QVariant &v : incoming) {
        QVariantMap n = v.toMap();
        if (n.value("text").toString().isEmpty())
            continue;
        if (n.value("id").toString().isEmpty())
            n.insert("id", newId());
        n.insert("sequence", sequence);
        if (n.value("author").toString().isEmpty())
            n.insert("author", author());
        if (!n.contains("end"))
            n.insert("end", -1);
        if (!n.contains("replies"))
            n.insert("replies", QVariantList());
        const int i = indexOf(n.value("id").toString());
        if (i >= 0)
            m_notes[i] = n;
        else
            m_notes.append(n);
        ++count;
    }
    if (count)
        edited();
    return count;
}

int ReviewNotes::importFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        emit message(tr("Couldn't read %1").arg(path));
        return -1;
    }
    const QByteArray data = file.readAll();
    QVariantList incoming;
    QJsonParseError error{};
    const QJsonDocument json = QJsonDocument::fromJson(data, &error);
    if (error.error == QJsonParseError::NoError && (json.isObject() || json.isArray())) {
        incoming = json.isArray() ? json.array().toVariantList() : json.object().value("notes").toArray().toVariantList();
    } else {
        incoming = fromCsv(QString::fromUtf8(data), m_timeline ? m_timeline->state() : TimelineState());
        if (incoming.isEmpty()) {
            emit message(tr("No notes found in %1 (a CSV needs Timecode and Comment columns).").arg(path));
            return -1;
        }
    }
    const int count = merge(incoming);
    emit message(tr("Imported %n review note(s).", "", count));
    return count;
}
