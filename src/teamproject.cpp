#include "teamproject.h"

#include "project.h"
#include "teammerge.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>

namespace {

QJsonObject readJson(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool writeJson(const QString &path, const QJsonObject &json)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(json).toJson(QJsonDocument::Indented));
    return file.commit();
}

// Creates `path` only if nobody else has: two people sharing at once both
// try for the same version number, and one of them has to go again.
bool writeNew(const QString &path, const QJsonObject &json)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    const QByteArray data = QJsonDocument(json).toJson(QJsonDocument::Indented);
    const bool ok = file.write(data) == data.size();
    file.close();
    if (!ok)
        file.remove();
    return ok;
}

// What's only about this copy: the team link, the production link, open
// tabs and bin views.
QJsonObject forSharing(QJsonObject json)
{
    json.remove("team");
    json.remove("production");
    return json;
}

QJsonObject comparable(QJsonObject json)
{
    json = forSharing(json);
    for (const char *key : {"app", "version", "activeSequence", "openSequences"})
        json.remove(key);
    QJsonObject org = json.value("organization").toObject();
    org.remove("viewState");
    org.remove("freeform");
    json.insert("organization", org);
    QJsonArray media = json.value("media").toArray();
    for (int i = 0; i < media.size(); ++i) {
        QJsonObject o = media[i].toObject();
        o.remove("relative");
        media[i] = o;
    }
    json.insert("media", media);
    return json;
}

// Media paths for this machine: a file missing at its absolute path but
// found by its path relative to `from` moves there, clips with it.
QJsonObject localize(QJsonObject json, const QString &from)
{
    const QDir dir(from);
    QHash<QString, QString> moved;
    QJsonArray media = json.value("media").toArray();
    for (int i = 0; i < media.size(); ++i) {
        QJsonObject o = media[i].toObject();
        const QString path = o.value("path").toString(), relative = o.value("relative").toString();
        if (QFileInfo::exists(path) || relative.isEmpty())
            continue;
        const QString found = QFileInfo(dir.filePath(relative)).absoluteFilePath();
        if (!QFileInfo::exists(found))
            continue;
        moved.insert(path, found);
        o.insert("path", found);
        media[i] = o;
    }
    if (moved.isEmpty())
        return json;
    json.insert("media", media);
    QJsonArray sequences = json.value("sequences").toArray();
    for (int i = 0; i < sequences.size(); ++i) {
        QJsonObject entry = sequences[i].toObject();
        QJsonObject seq = entry.value("sequence").toObject();
        QJsonArray clips = seq.value("clips").toArray();
        for (int c = 0; c < clips.size(); ++c) {
            QJsonObject clip = clips[c].toObject();
            if (moved.contains(clip.value("path").toString())) {
                clip.insert("path", moved.value(clip.value("path").toString()));
                clips[c] = clip;
            }
        }
        seq.insert("clips", clips);
        entry.insert("sequence", seq);
        sequences[i] = entry;
    }
    json.insert("sequences", sequences);
    return json;
}

// Each media file's path relative to where the JSON is being written.
QJsonObject rebase(QJsonObject json, const QString &to)
{
    const QDir dir(to);
    QJsonArray media = json.value("media").toArray();
    for (int i = 0; i < media.size(); ++i) {
        QJsonObject o = media[i].toObject();
        o.insert("relative", dir.relativeFilePath(o.value("path").toString()));
        media[i] = o;
    }
    json.insert("media", media);
    return json;
}

QString userName()
{
    QString name = qEnvironmentVariable("USER");
    if (name.isEmpty())
        name = qEnvironmentVariable("USERNAME");
    return name.isEmpty() ? QStringLiteral("Editor") : name;
}

QString safeName(QString name)
{
    name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 ._-]")), "_");
    return name.trimmed().isEmpty() ? QStringLiteral("Editor") : name.trimmed();
}

} // namespace

TeamProject::TeamProject(Project *project, QObject *parent) : QObject(parent), m_project(project)
{
    m_project->addSection(
        "team",
        [this]() -> QJsonValue {
            if (!shared())
                return QJsonValue::Undefined;
            return QJsonObject{{"folder", m_folder}, {"base", m_base}};
        },
        [this](const QJsonValue &value) { loadSection(value); });
    m_poll.setInterval(4000);
    connect(&m_poll, &QTimer::timeout, this, &TeamProject::refresh);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &TeamProject::refresh);
    m_liveTimer.setSingleShot(true);
    connect(&m_liveTimer, &QTimer::timeout, this, &TeamProject::liveSave);
    connect(m_project, &Project::dirtyChanged, this, [this] {
        if (shared() && m_autoSaveSeconds > 0 && m_project->dirty() && !m_applying)
            m_liveTimer.start(m_autoSaveSeconds * 1000);
        emit stateChanged();
    });
}

QString TeamProject::versionFile(const QString &folder, int n)
{
    return QDir(folder).filePath(QString("versions/%1.a1edit").arg(n, 6, 10, QChar('0')));
}

QString TeamProject::name() const
{
    if (!shared())
        return {};
    const QString saved = readJson(QDir(m_folder).filePath("team.json")).value("name").toString();
    return saved.isEmpty() ? QFileInfo(m_folder).completeBaseName() : saved;
}

QString TeamProject::author() const
{
    return m_author.trimmed().isEmpty() ? userName() : m_author.trimmed();
}

void TeamProject::setAuthor(const QString &author)
{
    if (author == m_author)
        return;
    m_author = author;
    emit authorChanged();
}

void TeamProject::setAutoSaveSeconds(int seconds)
{
    seconds = qBound(0, seconds, 3600);
    if (seconds == m_autoSaveSeconds)
        return;
    m_autoSaveSeconds = seconds;
    if (seconds == 0)
        m_liveTimer.stop();
    emit stateChanged();
}

QStringList TeamProject::collaborators() const
{
    QStringList list;
    for (const QVariant &v : m_versions) {
        const QString who = v.toMap().value("author").toString();
        if (!who.isEmpty() && !list.contains(who))
            list.append(who);
    }
    for (const QVariant &v : m_locks) {
        const QString who = v.toMap().value("author").toString();
        if (!who.isEmpty() && !list.contains(who))
            list.append(who);
    }
    return list;
}

QJsonObject TeamProject::currentJson() const
{
    return Project::toJson(m_project->path().isEmpty() ? QStringLiteral("untitled.a1edit") : m_project->path(),
                           m_project->document());
}

QJsonObject TeamProject::versionJson(int n) const
{
    if (!shared() || n <= 0)
        return {};
    const QString file = versionFile(m_folder, n);
    return localize(readJson(file), QFileInfo(file).absolutePath());
}

bool TeamProject::outgoing() const
{
    if (!shared())
        return false;
    if (m_project->dirty())
        return true;
    return comparable(currentJson()) != comparable(versionJson(m_base));
}

QString TeamProject::lockedBy(int id) const
{
    return m_locks.value(QString::number(id)).toMap().value("author").toString();
}

void TeamProject::loadSection(const QJsonValue &value)
{
    if (m_applying)
        return;
    const QJsonObject o = value.toObject();
    m_folder = o.value("folder").toString();
    m_base = o.value("base").toInt();
    m_latest = m_base;
    m_conflicts.clear();
    emit conflictsChanged();
    watch();
    refresh();
    emit stateChanged();
}

void TeamProject::watch()
{
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    if (!shared()) {
        m_poll.stop();
        return;
    }
    QDir(m_folder).mkpath("versions");
    QDir(m_folder).mkpath("locks");
    m_watcher.addPaths({QDir(m_folder).filePath("versions"), QDir(m_folder).filePath("locks")});
    // Network and synced folders don't always report changes.
    m_poll.start();
}

void TeamProject::refresh()
{
    if (!shared())
        return;
    const QDir versionsDir(QDir(m_folder).filePath("versions"));
    int latest = 0;
    for (const QString &file : versionsDir.entryList({"*.a1edit"}, QDir::Files))
        latest = std::max(latest, QFileInfo(file).completeBaseName().toInt());
    QVariantMap locks;
    for (const QFileInfo &file : QDir(QDir(m_folder).filePath("locks")).entryInfoList({"seq-*.json"}, QDir::Files)) {
        const QJsonObject o = readJson(file.absoluteFilePath());
        locks.insert(file.completeBaseName().mid(4), o.toVariantMap());
    }
    const bool newVersions = latest != m_latest || m_versions.isEmpty();
    const bool changed = newVersions || locks != m_locks;
    m_latest = latest;
    m_locks = locks;
    if (newVersions) {
        QVariantList list;
        for (int n = latest; n >= 1; --n) {
            if (!QFileInfo::exists(versionFile(m_folder, n)))
                continue;
            QVariantMap meta = readJson(versionsDir.filePath(QString("%1.json").arg(n, 6, 10, QChar('0')))).toVariantMap();
            meta.insert("version", n);
            if (!meta.contains("author"))
                meta.insert("author", tr("Unknown"));
            meta.insert("current", n == m_base);
            list.append(meta);
        }
        m_versions = list;
        emit versionsChanged();
    }
    if (changed)
        emit stateChanged();
}

QString TeamProject::shareProject(const QString &parentFolder)
{
    if (m_project->path().isEmpty()) {
        emit message(tr("Save the project before sharing it."));
        return {};
    }
    if (parentFolder.isEmpty() || !QDir().mkpath(parentFolder)) {
        emit message(tr("Choose a team folder I can write to."));
        return {};
    }
    QString folder = QDir(parentFolder).filePath(m_project->title() + ".a1team");
    for (int i = 2; QFileInfo::exists(folder); ++i)
        folder = QDir(parentFolder).filePath(QString("%1 %2.a1team").arg(m_project->title()).arg(i));
    if (!QDir().mkpath(QDir(folder).filePath("versions")) || !QDir().mkpath(QDir(folder).filePath("locks"))) {
        emit message(tr("Couldn't make %1").arg(folder));
        return {};
    }
    writeJson(QDir(folder).filePath("team.json"),
              {{"app", "a1edit-team"}, {"name", m_project->title()}, {"created", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
               {"createdBy", author()}});
    m_folder = QFileInfo(folder).absoluteFilePath();
    m_base = 0;
    m_latest = 0;
    m_versions.clear();
    if (!publish(currentJson(), tr("Shared the project"), {})) {
        m_folder.clear();
        return {};
    }
    watch();
    refresh();
    m_project->save(); // my copy remembers the team folder
    emit stateChanged();
    emit message(tr("Shared %1 to %2").arg(m_project->title(), parentFolder));
    return m_folder;
}

bool TeamProject::join(const QString &teamFolder, const QString &localPath)
{
    QString folder = teamFolder;
    if (folder.endsWith("team.json"))
        folder = QFileInfo(folder).absolutePath();
    int latest = 0;
    for (const QString &file : QDir(QDir(folder).filePath("versions")).entryList({"*.a1edit"}, QDir::Files))
        latest = std::max(latest, QFileInfo(file).completeBaseName().toInt());
    if (latest == 0) {
        emit message(tr("%1 isn't a team project.").arg(QFileInfo(folder).fileName()));
        return false;
    }
    const QString file = versionFile(folder, latest);
    QJsonObject json = localize(readJson(file), QFileInfo(file).absolutePath());
    const QString target = Project::isProjectFile(localPath) ? localPath : localPath + ".a1edit";
    QDir().mkpath(QFileInfo(target).absolutePath());
    json.insert("team", QJsonObject{{"folder", QFileInfo(folder).absoluteFilePath()}, {"base", latest}});
    if (!writeJson(target, rebase(json, QFileInfo(target).absolutePath()))) {
        emit message(tr("Couldn't write %1").arg(target));
        return false;
    }
    return m_project->open(target);
}

void TeamProject::leave()
{
    if (!shared())
        return;
    m_folder.clear();
    m_base = m_latest = 0;
    m_versions.clear();
    m_locks.clear();
    watch();
    m_project->markChanged();
    emit versionsChanged();
    emit stateChanged();
}

bool TeamProject::apply(const QJsonObject &json)
{
    const QString path = m_project->path();
    if (path.isEmpty())
        return false;
    QJsonObject out = json;
    out.insert("team", QJsonObject{{"folder", m_folder}, {"base", m_base}});
    if (!writeJson(path, rebase(out, QFileInfo(path).absolutePath()))) {
        emit message(tr("Couldn't write %1").arg(path));
        return false;
    }
    m_applying = true;
    const bool ok = m_project->open(path);
    m_applying = false;
    return ok;
}

bool TeamProject::mergeLatest(const QHash<QString, QString> &choices)
{
    const int latest = m_pendingLatest > 0 ? m_pendingLatest : m_latest;
    const QJsonObject theirs = versionJson(latest);
    if (theirs.isEmpty()) {
        emit message(tr("Couldn't read version %1 of the team project.").arg(latest));
        return false;
    }
    const QJsonObject mine = currentJson();
    const QJsonObject base = versionJson(m_base);
    teammerge::Result result = teammerge::merge(base, mine, theirs, choices);
    if (!result.conflicts.isEmpty() && choices.isEmpty()) {
        m_pendingLatest = latest;
        QVariantList list;
        auto summary = [](const QJsonValue &v) {
            if (v.isUndefined())
                return tr("(deleted)");
            if (v.isObject()) {
                const QJsonObject o = v.toObject();
                QStringList bits;
                for (const char *key : {"name", "start", "duration", "track", "text"})
                    if (o.contains(key))
                        bits.append(QString("%1 %2").arg(key, o.value(key).isString() ? o.value(key).toString()
                                                                                  : QString::number(o.value(key).toDouble())));
                return bits.isEmpty() ? tr("changed") : bits.join(", ");
            }
            return QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact)).mid(1).chopped(1).left(80);
        };
        for (const teammerge::Conflict &c : result.conflicts)
            list.append(QVariantMap{{"path", c.path}, {"label", c.label}, {"kind", c.kind},
                                    {"mine", summary(c.mine)}, {"theirs", summary(c.theirs)}});
        m_conflicts = list;
        emit conflictsChanged();
        emit message(tr("%n change(s) conflict with version %1. Choose which to keep.", "", int(list.size())).arg(latest));
        return false;
    }
    const QStringList changes = teammerge::describeChanges(comparable(base), comparable(theirs));
    m_base = latest;
    m_pendingLatest = 0;
    if (!m_conflicts.isEmpty()) {
        m_conflicts.clear();
        emit conflictsChanged();
    }
    // Unchanged on my side: theirs as it is.
    const bool fastForward = comparable(mine) == comparable(base);
    QJsonObject merged = fastForward ? theirs : result.merged;
    merged.insert("activeSequence", mine.value("activeSequence"));
    merged.insert("openSequences", mine.value("openSequences"));
    if (mine.contains("production"))
        merged.insert("production", mine.value("production"));
    const bool keepDirty = !fastForward;
    if (!apply(merged))
        return false;
    if (keepDirty)
        m_project->markChanged();
    refresh();
    emit stateChanged();
    QString who;
    for (const QVariant &v : m_versions)
        if (v.toMap().value("version").toInt() == latest)
            who = v.toMap().value("author").toString();
    emit message(changes.isEmpty() ? tr("Got version %1 from %2").arg(latest).arg(who)
                                   : tr("Got version %1 from %2: %3").arg(latest).arg(who, changes.join("; ")));
    return true;
}

bool TeamProject::getLatest()
{
    if (!shared())
        return false;
    refresh();
    if (m_latest <= m_base) {
        emit message(tr("Already up to date (version %1).").arg(m_base));
        return true;
    }
    m_pendingLatest = 0;
    return mergeLatest({});
}

bool TeamProject::resolve(const QVariantMap &choices)
{
    if (m_conflicts.isEmpty())
        return false;
    QHash<QString, QString> map;
    for (const QVariant &v : m_conflicts) {
        const QString path = v.toMap().value("path").toString();
        map.insert(path, choices.value(path, "mine").toString());
    }
    if (!mergeLatest(map))
        return false;
    if (m_shareAfterResolve) {
        m_shareAfterResolve = false;
        return shareChanges(m_pendingComment);
    }
    return true;
}

void TeamProject::cancelResolve()
{
    m_shareAfterResolve = false;
    m_pendingLatest = 0;
    m_conflicts.clear();
    emit conflictsChanged();
}

bool TeamProject::shareChanges(const QString &comment)
{
    if (!shared())
        return false;
    refresh();
    if (m_latest > m_base) {
        m_shareAfterResolve = true;
        m_pendingComment = comment;
        m_pendingLatest = 0;
        if (!mergeLatest({}))
            return false; // the conflict dialog finishes it
        m_shareAfterResolve = false;
    }
    const QJsonObject mine = currentJson();
    const QJsonObject base = versionJson(m_base);
    if (comparable(mine) == comparable(base)) {
        if (m_project->dirty())
            m_project->save();
        emit message(tr("No changes to share."));
        return true;
    }
    for (const int id : teammerge::changedSequences(comparable(base), comparable(mine))) {
        const QString who = lockedBy(id);
        if (!who.isEmpty() && who != author()) {
            emit message(tr("%1 has locked a sequence I changed; it can't be shared until they unlock it.").arg(who));
            return false;
        }
    }
    if (!publish(mine, comment, base))
        return false;
    // My copy remembers the version it now matches.
    m_project->save();
    refresh();
    emit stateChanged();
    emit message(tr("Shared version %1").arg(m_base));
    return true;
}

bool TeamProject::publish(const QJsonObject &json, const QString &comment, const QJsonObject &previous)
{
    const QString versions = QDir(m_folder).filePath("versions");
    QDir().mkpath(versions);
    const QJsonObject shared = rebase(forSharing(json), versions);
    int n = std::max(m_latest, m_base) + 1;
    // Another copy took this number first: their version has to be merged
    // before mine can follow it.
    if (!writeNew(versionFile(m_folder, n), shared)) {
        refresh();
        emit message(tr("Someone shared at the same moment. Get Latest, then share again."));
        return false;
    }
    const QStringList changes = previous.isEmpty() ? QStringList{tr("Created the team project")}
                                                   : teammerge::describeChanges(comparable(previous), comparable(json));
    writeJson(QDir(versions).filePath(QString("%1.json").arg(n, 6, 10, QChar('0'))),
              {{"version", n}, {"author", author()}, {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
               {"comment", comment}, {"changes", QJsonArray::fromStringList(changes)}});
    m_base = n;
    m_latest = n;
    m_versions.clear(); // re-read
    return true;
}

bool TeamProject::restoreVersion(int n)
{
    const QJsonObject json = versionJson(n);
    if (json.isEmpty()) {
        emit message(tr("Couldn't read version %1.").arg(n));
        return false;
    }
    refresh();
    // Restored on top of the newest version, so sharing makes it the next.
    m_base = std::max(m_base, m_latest);
    QJsonObject restored = json;
    const QJsonObject mine = currentJson();
    restored.insert("activeSequence", mine.value("activeSequence"));
    restored.insert("openSequences", mine.value("openSequences"));
    if (mine.contains("production"))
        restored.insert("production", mine.value("production"));
    if (!apply(restored))
        return false;
    m_project->markChanged();
    emit message(tr("Restored version %1. Share My Changes to make it the newest version.").arg(n));
    emit stateChanged();
    return true;
}

bool TeamProject::lockSequence(int id)
{
    if (!shared())
        return false;
    const QString who = lockedBy(id);
    if (!who.isEmpty()) {
        if (who != author())
            emit message(tr("%1 has already locked this sequence.").arg(who));
        return who == author();
    }
    QDir(m_folder).mkpath("locks");
    const QString file = QDir(m_folder).filePath(QString("locks/seq-%1.json").arg(id));
    if (!writeNew(file, {{"author", author()}, {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}})) {
        refresh();
        return false;
    }
    refresh();
    return true;
}

bool TeamProject::unlockSequence(int id)
{
    if (!shared() || lockedBy(id).isEmpty())
        return false;
    if (lockedBy(id) != author()) {
        emit message(tr("Only %1 can unlock this sequence.").arg(lockedBy(id)));
        return false;
    }
    QFile::remove(QDir(m_folder).filePath(QString("locks/seq-%1.json").arg(id)));
    refresh();
    return true;
}

void TeamProject::liveSave()
{
    if (!shared() || !m_project->dirty() || m_project->path().isEmpty())
        return;
    // A copy of my work in progress beside the versions, so it survives
    // this machine; others see it in the history only once I share.
    const QString dir = QDir(m_folder).filePath("autosave");
    QDir().mkpath(dir);
    writeJson(QDir(dir).filePath(safeName(author()) + ".a1edit"), rebase(forSharing(currentJson()), dir));
    m_project->save();
}
