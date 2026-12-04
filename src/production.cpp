#include "production.h"

#include "mediapool.h"
#include "project.h"
#include "settings.h"
#include "timeline.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSysInfo>
#include <QJsonArray>
#include <QJsonDocument>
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

QString manifestPath(const QString &folder) { return QDir(folder).filePath("production.json"); }

QString uniquePath(const QString &folder, const QString &base)
{
    QString path = QDir(folder).filePath(base + ".a1edit");
    for (int i = 2; QFileInfo::exists(path); ++i)
        path = QDir(folder).filePath(QString("%1 %2.a1edit").arg(base).arg(i));
    return path;
}

int maxId(const QJsonArray &array)
{
    int top = 0;
    for (const QJsonValue v : array)
        top = std::max(top, v.toObject().value("id").toInt());
    return top;
}

// Every media path a sequence's clips use.
QSet<QString> mediaOfSequence(const QJsonObject &entry)
{
    QSet<QString> set;
    for (const QJsonValue v : entry.value("sequence").toObject().value("clips").toArray())
        if (v.toObject().value("kind").toString() == "media" || v.toObject().value("kind").toString().isEmpty())
            if (const QString p = v.toObject().value("path").toString(); !p.isEmpty())
                set.insert(p);
    return set;
}

} // namespace

Production::Production(Project *project, Timeline *timeline, MediaPool *pool, Settings *prefs, QObject *parent)
    : QObject(parent), m_project(project), m_timeline(timeline), m_pool(pool), m_prefs(prefs)
{
    m_project->addSection(
        "production",
        [this]() -> QJsonValue {
            if (m_references.isEmpty())
                return QJsonValue::Undefined;
            return QJsonObject{{"references", m_references}};
        },
        [this](const QJsonValue &value) {
            m_references = value.toObject().value("references").toObject();
            m_seen.clear();
        });
    connect(m_project, &Project::opened, this, &Production::projectOpened);
    connect(m_project, &Project::pathChanged, this, [this] {
        if (m_project->path().isEmpty())
            projectOpened({});
    });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &Production::refresh);
    m_poll.setInterval(5000);
    connect(&m_poll, &QTimer::timeout, this, &Production::refresh);
}

Production::~Production()
{
    clearInUse();
}

bool Production::isProduction(const QString &folder)
{
    return !folder.isEmpty() && readJson(manifestPath(folder)).value("app").toString() == "a1edit-production";
}

QJsonObject Production::manifest() const
{
    return readJson(manifestPath(m_folder));
}

QString Production::name() const
{
    const QString saved = manifest().value("name").toString();
    return saved.isEmpty() ? QFileInfo(m_folder).fileName() : saved;
}

QString Production::cacheFolder() const
{
    if (!active())
        return {};
    const QString cache = manifest().value("mediaCache").toString("Media Cache");
    return QDir::isAbsolutePath(cache) ? cache : QDir(m_folder).filePath(cache);
}

QString Production::author() const
{
    if (!m_author.trimmed().isEmpty())
        return m_author.trimmed();
    const QString user = qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME"));
    return user.isEmpty() ? tr("Editor") : user;
}

void Production::setAuthor(const QString &author)
{
    if (author == m_author)
        return;
    m_author = author;
    emit changed();
}

QVariantMap Production::references() const
{
    return m_references.toVariantMap();
}

QString Production::create(const QString &parentFolder, const QString &name)
{
    const QString clean = name.trimmed().isEmpty() ? tr("Production") : name.trimmed();
    QString folder = QDir(parentFolder).filePath(clean);
    for (int i = 2; QFileInfo::exists(folder); ++i)
        folder = QDir(parentFolder).filePath(QString("%1 %2").arg(clean).arg(i));
    if (!QDir().mkpath(folder)) {
        emit message(tr("Couldn't make %1").arg(folder));
        return {};
    }
    QDir(folder).mkpath("Media Cache");
    writeJson(manifestPath(folder), {{"app", "a1edit-production"}, {"version", 1}, {"name", clean},
                                     {"mediaCache", "Media Cache"}, {"createdBy", author()}});
    const QString first = uniquePath(folder, tr("Project 01"));
    QString error;
    if (!Project::writeFile(first, {}, {}, TimelineState::makeDefault(), &error)) {
        emit message(tr("Couldn't make the first project: %1").arg(error));
        return {};
    }
    activate(folder);
    m_project->open(first);
    emit message(tr("Created production %1").arg(clean));
    return m_folder;
}

bool Production::openProduction(const QString &path)
{
    const QString folder = QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath();
    if (!isProduction(folder)) {
        emit message(tr("%1 isn't a production folder.").arg(QFileInfo(folder).fileName()));
        return false;
    }
    activate(QFileInfo(folder).absoluteFilePath());
    QFileInfo newest;
    for (const QFileInfo &file : QDir(folder).entryInfoList({"*.a1edit"}, QDir::Files))
        if (!newest.exists() || file.lastModified() > newest.lastModified())
            newest = file;
    if (newest.exists())
        return m_project->open(newest.absoluteFilePath());
    const QString first = newProject(tr("Project 01"));
    return !first.isEmpty() && m_project->open(first);
}

void Production::activate(const QString &folder)
{
    const QString absolute = QFileInfo(folder).absoluteFilePath();
    if (absolute == m_folder)
        return;
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    m_folder = absolute;
    QDir(m_folder).mkpath(".inuse");
    m_watcher.addPaths({m_folder, QDir(m_folder).filePath(".inuse")});
    m_poll.start();
    // The production's media cache, shared by its projects; my own
    // setting comes back when I leave the production.
    if (m_prefs) {
        QDir().mkpath(cacheFolder());
        if (m_prefs->get("productionSavedCache").toString().isEmpty())
            m_prefs->set("productionSavedCache", m_prefs->get("mediaCacheLocation"));
        m_prefs->set("mediaCacheLocation", cacheFolder());
    }
    refresh();
    emit changed();
}

void Production::close()
{
    if (!active())
        return;
    clearInUse();
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    m_poll.stop();
    m_folder.clear();
    m_projects.clear();
    if (m_prefs && !m_prefs->get("productionSavedCache").toString().isEmpty()) {
        m_prefs->set("mediaCacheLocation", m_prefs->get("productionSavedCache"));
        m_prefs->set("productionSavedCache", QString());
    }
    emit changed();
}

void Production::projectOpened(const QString &path)
{
    const QString folder = path.isEmpty() ? QString() : QFileInfo(path).absolutePath();
    if (isProduction(folder)) {
        activate(folder);
        markInUse(path);
        updateReferences();
        refresh();
    } else if (active()) {
        close();
    }
}

void Production::markInUse(const QString &path)
{
    clearInUse();
    const QString file = QDir(m_folder).filePath(".inuse/" + QFileInfo(path).fileName() + ".json");
    writeJson(file, {{"author", author()}, {"host", QSysInfo::machineHostName()},
                     {"pid", QCoreApplication::applicationPid()}, {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}});
    m_inUseFile = file;
}

void Production::clearInUse()
{
    if (!m_inUseFile.isEmpty())
        QFile::remove(m_inUseFile);
    m_inUseFile.clear();
}

void Production::refresh()
{
    if (!active())
        return;
    const QString current = QFileInfo(m_project->path()).absoluteFilePath();
    QVariantList list;
    for (const QFileInfo &file : QDir(m_folder).entryInfoList({"*.a1edit"}, QDir::Files, QDir::Name)) {
        const QString path = file.absoluteFilePath();
        const QJsonObject json = readJson(path);
        QVariantList sequences, bins;
        const QJsonObject refs = json.value("production").toObject().value("references").toObject();
        for (const QJsonValue v : json.value("sequences").toArray()) {
            const QJsonObject o = v.toObject();
            sequences.append(QVariantMap{{"id", o.value("id").toInt()}, {"name", o.value("name").toString()},
                                         {"referenced", refs.contains(QString::number(o.value("id").toInt()))}});
        }
        for (const QJsonValue v : json.value("organization").toObject().value("bins").toArray())
            bins.append(QVariantMap{{"id", v.toObject().value("id").toInt()}, {"name", v.toObject().value("name").toString()}});
        const QJsonObject use = readJson(QDir(m_folder).filePath(".inuse/" + file.fileName() + ".json"));
        QString inUseBy;
        if (!use.isEmpty() && path != current) {
            // A note left by a window that's gone (it crashed) on this
            // machine says nothing.
            const bool here = use.value("host").toString() == QSysInfo::machineHostName();
            if (!here || QFileInfo::exists(QString("/proc/%1").arg(use.value("pid").toInt())) || !QFileInfo::exists("/proc"))
                inUseBy = use.value("author").toString();
        }
        list.append(QVariantMap{{"name", file.completeBaseName()},
                                {"path", path},
                                {"current", path == current},
                                {"inUseBy", inUseBy},
                                {"modified", file.lastModified()},
                                {"sequences", sequences},
                                {"bins", bins},
                                {"media", json.value("media").toArray().size()}});
    }
    if (list != m_projects) {
        m_projects = list;
        emit changed();
    }
    updateReferences();
}

QString Production::newProject(const QString &name)
{
    if (!active())
        return {};
    const QString path = uniquePath(m_folder, name.trimmed().isEmpty() ? tr("Project") : name.trimmed());
    QString error;
    if (!Project::writeFile(path, {}, {}, TimelineState::makeDefault(), &error)) {
        emit message(tr("Couldn't make the project: %1").arg(error));
        return {};
    }
    refresh();
    return path;
}

QString Production::addProject(const QString &path)
{
    if (!active())
        return {};
    Project::Document doc;
    QString error;
    if (!Project::readFile(path, &doc, &error)) {
        emit message(tr("Couldn't read %1: %2").arg(QFileInfo(path).fileName(), error));
        return {};
    }
    if (QFileInfo(path).absolutePath() == m_folder)
        return path;
    const QString target = uniquePath(m_folder, QFileInfo(path).completeBaseName());
    // Written again rather than copied, so its media paths relative to
    // the project are right in the new place.
    if (!Project::writeFile(target, doc, &error)) {
        emit message(tr("Couldn't add %1: %2").arg(QFileInfo(path).fileName(), error));
        return {};
    }
    refresh();
    emit message(tr("Added %1 to the production").arg(QFileInfo(target).completeBaseName()));
    return target;
}

bool Production::removeProject(const QString &path)
{
    if (!active() || QFileInfo(path).absoluteFilePath() == QFileInfo(m_project->path()).absoluteFilePath()) {
        emit message(tr("Open another project before removing this one."));
        return false;
    }
    const QString removed = QDir(m_folder).filePath("Removed Projects");
    QDir().mkpath(removed);
    QString target = QDir(removed).filePath(QFileInfo(path).fileName());
    for (int i = 2; QFileInfo::exists(target); ++i)
        target = QDir(removed).filePath(QString("%1 %2.a1edit").arg(QFileInfo(path).completeBaseName()).arg(i));
    if (!QFile::rename(path, target)) {
        emit message(tr("Couldn't remove %1").arg(QFileInfo(path).fileName()));
        return false;
    }
    refresh();
    return true;
}

bool Production::renameProject(const QString &path, const QString &name)
{
    if (name.trimmed().isEmpty() || name.contains('/'))
        return false;
    const bool open = QFileInfo(path).absoluteFilePath() == QFileInfo(m_project->path()).absoluteFilePath();
    if (open) {
        emit message(tr("Rename a project while it's closed."));
        return false;
    }
    const QString target = QDir(QFileInfo(path).absolutePath()).filePath(name.trimmed() + ".a1edit");
    if (QFileInfo::exists(target) || !QFile::rename(path, target))
        return false;
    refresh();
    return true;
}

bool Production::openProject(const QString &path)
{
    for (const QVariant &v : m_projects) {
        const QVariantMap p = v.toMap();
        if (p.value("path").toString() == path && !p.value("inUseBy").toString().isEmpty())
            emit message(tr("%1 also has %2 open; changes made in both places overwrite each other.")
                             .arg(p.value("inUseBy").toString(), p.value("name").toString()));
    }
    return m_project->open(path);
}

QVariantList Production::mediaOf(const QString &projectPath) const
{
    QVariantList list;
    for (const QJsonValue v : readJson(projectPath).value("media").toArray()) {
        const QString path = v.toObject().value("path").toString();
        list.append(QVariantMap{{"path", path}, {"name", QFileInfo(path).fileName()}, {"online", QFileInfo::exists(path)}});
    }
    return list;
}

bool Production::importMedia(const QString &projectPath, const QString &mediaPath)
{
    Q_UNUSED(projectPath)
    if (!QFileInfo::exists(mediaPath)) {
        emit message(tr("%1 is offline.").arg(QFileInfo(mediaPath).fileName()));
        return false;
    }
    if (m_pool->paths().contains(mediaPath))
        return true;
    return m_pool->addNow(mediaPath);
}

bool Production::moveBin(int binId, const QString &targetProject)
{
    const QString currentPath = m_project->path();
    if (!active() || currentPath.isEmpty() || QFileInfo(targetProject).absoluteFilePath() == QFileInfo(currentPath).absoluteFilePath())
        return false;
    if (m_project->dirty() && !m_project->save())
        return false;
    QJsonObject cur = Project::toJson(currentPath, m_project->document());
    QJsonObject target = readJson(targetProject);
    if (target.value("app").toString() != "a1edit") {
        emit message(tr("Couldn't read %1").arg(QFileInfo(targetProject).fileName()));
        return false;
    }
    QJsonObject curOrg = cur.value("organization").toObject(), tgtOrg = target.value("organization").toObject();
    const QJsonArray curBins = curOrg.value("bins").toArray();

    // The bin and every bin inside it.
    QSet<int> moving{binId};
    for (bool grew = true; grew;) {
        grew = false;
        for (const QJsonValue v : curBins) {
            const QJsonObject b = v.toObject();
            if (moving.contains(b.value("parent").toInt()) && !moving.contains(b.value("id").toInt())) {
                moving.insert(b.value("id").toInt());
                grew = true;
            }
        }
    }
    bool found = false;
    for (const QJsonValue v : curBins)
        found |= v.toObject().value("id").toInt() == binId;
    if (!found)
        return false;

    // New bin ids in the target.
    QJsonArray tgtBins = tgtOrg.value("bins").toArray(), keepBins;
    int nextBin = maxId(tgtBins);
    QHash<int, int> binMap;
    for (const QJsonValue v : curBins)
        if (moving.contains(v.toObject().value("id").toInt()))
            binMap.insert(v.toObject().value("id").toInt(), ++nextBin);
    for (const QJsonValue v : curBins) {
        QJsonObject b = v.toObject();
        const int id = b.value("id").toInt();
        if (!moving.contains(id)) {
            keepBins.append(b);
            continue;
        }
        b.insert("id", binMap.value(id));
        b.insert("parent", id == binId ? 0 : binMap.value(b.value("parent").toInt()));
        tgtBins.append(b);
    }

    // What's in those bins.
    QJsonObject curPlacement = curOrg.value("placement").toObject(), tgtPlacement = tgtOrg.value("placement").toObject();
    QStringList keys;
    for (auto it = curPlacement.begin(); it != curPlacement.end(); ++it)
        if (moving.contains(it.value().toInt()))
            keys.append(it.key());

    // Sequences move with new ids in the target.
    QJsonArray curSeqs = cur.value("sequences").toArray(), keepSeqs, tgtSeqs = target.value("sequences").toArray();
    int nextSeq = maxId(tgtSeqs);
    QHash<int, int> seqMap;
    for (const QString &key : keys)
        if (key.startsWith("sequence:"))
            seqMap.insert(key.section(':', 1).remove('/').toInt(), 0);
    if (seqMap.size() >= curSeqs.size()) {
        emit message(tr("A project keeps at least one sequence; move the bin without its last sequence."));
        return false;
    }
    for (auto it = seqMap.begin(); it != seqMap.end(); ++it)
        it.value() = ++nextSeq;
    QSet<QString> movedMedia;
    for (const QString &key : keys)
        if (!key.startsWith("sequence:") && !key.startsWith("subclip://") && !key.startsWith("bin:"))
            movedMedia.insert(key);
    QSet<QString> neededByTarget;
    for (const QJsonValue v : curSeqs) {
        QJsonObject entry = v.toObject();
        const int id = entry.value("id").toInt();
        if (!seqMap.contains(id)) {
            keepSeqs.append(entry);
            continue;
        }
        neededByTarget += mediaOfSequence(entry);
        entry.insert("id", seqMap.value(id));
        tgtSeqs.append(entry);
    }
    // Nested sequences inside moved ones point at the new ids.
    for (int i = 0; i < tgtSeqs.size(); ++i) {
        QJsonObject entry = tgtSeqs[i].toObject();
        QJsonObject seq = entry.value("sequence").toObject();
        QJsonArray clips = seq.value("clips").toArray();
        bool touched = false;
        for (int c = 0; c < clips.size(); ++c) {
            QJsonObject clip = clips[c].toObject();
            if (seqMap.contains(clip.value("sequenceId").toInt()) && seqMap.value(clip.value("sequenceId").toInt())) {
                clip.insert("sequenceId", seqMap.value(clip.value("sequenceId").toInt()));
                clips[c] = clip;
                touched = true;
            }
        }
        if (touched) {
            seq.insert("clips", clips);
            entry.insert("sequence", seq);
            tgtSeqs[i] = entry;
        }
    }
    QSet<QString> stillUsedHere;
    for (const QJsonValue v : keepSeqs)
        stillUsedHere += mediaOfSequence(v.toObject());

    // Media: into the target (once), out of here unless still used.
    QJsonArray curMedia = cur.value("media").toArray(), keepMedia, tgtMedia = target.value("media").toArray();
    QSet<QString> inTarget;
    for (const QJsonValue v : tgtMedia)
        inTarget.insert(v.toObject().value("path").toString());
    const QDir tgtDir = QFileInfo(targetProject).absoluteDir();
    for (const QJsonValue v : curMedia) {
        QJsonObject m = v.toObject();
        const QString path = m.value("path").toString();
        const bool moved = movedMedia.contains(path);
        if ((moved || neededByTarget.contains(path)) && !inTarget.contains(path)) {
            m.insert("relative", tgtDir.relativeFilePath(path));
            tgtMedia.append(m);
            inTarget.insert(path);
        }
        if (!moved || stillUsedHere.contains(path))
            keepMedia.append(v);
    }

    // Subclips get new ids there.
    QJsonArray curSubs = curOrg.value("subclips").toArray(), keepSubs, tgtSubs = tgtOrg.value("subclips").toArray();
    int nextSub = maxId(tgtSubs);
    QHash<QString, QString> keyMap;
    for (const QJsonValue v : curSubs) {
        QJsonObject s = v.toObject();
        const QString key = QString("subclip://%1").arg(s.value("id").toInt());
        if (!keys.contains(key)) {
            keepSubs.append(s);
            continue;
        }
        s.insert("id", ++nextSub);
        keyMap.insert(key, QString("subclip://%1").arg(nextSub));
        tgtSubs.append(s);
        const QString path = s.value("path").toString();
        if (!inTarget.contains(path)) {
            for (const QJsonValue m : curMedia)
                if (m.toObject().value("path").toString() == path)
                    tgtMedia.append(m);
            inTarget.insert(path);
        }
    }
    for (auto it = seqMap.begin(); it != seqMap.end(); ++it)
        for (const QString &key : keys)
            if (key.startsWith("sequence:") && key.section(':', 1).remove('/').toInt() == it.key())
                keyMap.insert(key, key.left(key.indexOf(':') + 1) + (key.contains("://") ? "//" : "") + QString::number(it.value()));

    QJsonObject curLabels = curOrg.value("labels").toObject(), tgtLabels = tgtOrg.value("labels").toObject();
    for (const QString &key : keys) {
        const QString newKey = keyMap.value(key, key);
        tgtPlacement.insert(newKey, binMap.value(curPlacement.value(key).toInt()));
        curPlacement.remove(key);
        if (curLabels.contains(key)) {
            tgtLabels.insert(newKey, curLabels.value(key));
            curLabels.remove(key);
        }
    }
    // Media kept here (still used) stays visible at the top of the bin.
    tgtOrg.insert("bins", tgtBins);
    tgtOrg.insert("placement", tgtPlacement);
    tgtOrg.insert("labels", tgtLabels);
    tgtOrg.insert("subclips", tgtSubs);
    target.insert("organization", tgtOrg);
    target.insert("media", tgtMedia);
    target.insert("sequences", tgtSeqs);

    curOrg.insert("bins", keepBins);
    curOrg.insert("placement", curPlacement);
    curOrg.insert("labels", curLabels);
    curOrg.insert("subclips", keepSubs);
    cur.insert("organization", curOrg);
    cur.insert("media", keepMedia);
    cur.insert("sequences", keepSeqs);
    QJsonArray open;
    for (const QJsonValue v : cur.value("openSequences").toArray())
        if (!seqMap.contains(v.toInt()))
            open.append(v);
    if (open.isEmpty())
        open.append(keepSeqs.first().toObject().value("id"));
    cur.insert("openSequences", open);
    if (seqMap.contains(cur.value("activeSequence").toInt()))
        cur.insert("activeSequence", open.first());

    if (!writeJson(targetProject, target) || !writeJson(currentPath, cur)) {
        emit message(tr("Couldn't write the projects."));
        return false;
    }
    m_project->open(currentPath);
    refresh();
    emit message(tr("Moved the bin to %1").arg(QFileInfo(targetProject).completeBaseName()));
    return true;
}

int Production::referenceSequence(const QString &projectPath, int sequenceId)
{
    const QString currentPath = m_project->path();
    if (!active() || currentPath.isEmpty())
        return 0;
    if (QFileInfo(projectPath).absoluteFilePath() == QFileInfo(currentPath).absoluteFilePath()) {
        emit message(tr("That sequence is already in this project."));
        return 0;
    }
    const QJsonObject source = readJson(projectPath);
    QJsonObject entry;
    for (const QJsonValue v : source.value("sequences").toArray())
        if (v.toObject().value("id").toInt() == sequenceId)
            entry = v.toObject();
    if (entry.isEmpty())
        return 0;
    for (auto it = m_references.begin(); it != m_references.end(); ++it) {
        const QJsonObject r = it.value().toObject();
        if (r.value("project").toString() == QFileInfo(projectPath).fileName() && r.value("id").toInt() == sequenceId) {
            emit message(tr("%1 is already referenced here.").arg(entry.value("name").toString()));
            return it.key().toInt();
        }
    }
    if (m_project->dirty() && !m_project->save())
        return 0;
    QJsonObject cur = Project::toJson(currentPath, m_project->document());
    QJsonArray seqs = cur.value("sequences").toArray();
    const int id = maxId(seqs) + 1;
    entry.insert("id", id);
    seqs.append(entry);
    cur.insert("sequences", seqs);
    // Its media, the same files, in this project's bin too.
    QJsonArray media = cur.value("media").toArray();
    QSet<QString> have;
    for (const QJsonValue v : media)
        have.insert(v.toObject().value("path").toString());
    const QDir dir = QFileInfo(currentPath).absoluteDir();
    for (const QString &path : mediaOfSequence(entry))
        if (!have.contains(path)) {
            media.append(QJsonObject{{"path", path}, {"relative", dir.relativeFilePath(path)}, {"in", -1.0}, {"out", -1.0}});
            have.insert(path);
        }
    cur.insert("media", media);
    m_references.insert(QString::number(id), QJsonObject{{"project", QFileInfo(projectPath).fileName()}, {"id", sequenceId},
                                                         {"name", entry.value("name").toString()}});
    cur.insert("production", QJsonObject{{"references", m_references}});
    if (!writeJson(currentPath, cur))
        return 0;
    m_project->open(currentPath);
    refresh();
    emit message(tr("Referenced %1 from %2").arg(entry.value("name").toString(), QFileInfo(projectPath).completeBaseName()));
    return id;
}

bool Production::breakReference(int localId)
{
    if (!m_references.contains(QString::number(localId)))
        return false;
    m_references.remove(QString::number(localId));
    m_project->markChanged();
    emit changed();
    return true;
}

void Production::updateReferences()
{
    if (!active() || m_references.isEmpty())
        return;
    QVector<SequenceEntry> library = m_timeline->library();
    bool changedAny = false;
    for (auto it = m_references.begin(); it != m_references.end(); ++it) {
        const QJsonObject ref = it.value().toObject();
        const QString path = QDir(m_folder).filePath(ref.value("project").toString());
        const QFileInfo info(path);
        if (!info.exists() || m_seen.value(path) == info.lastModified())
            continue;
        const QJsonObject source = readJson(path);
        for (const QJsonValue v : source.value("sequences").toArray()) {
            const QJsonObject o = v.toObject();
            if (o.value("id").toInt() != ref.value("id").toInt())
                continue;
            QString error;
            const TimelineState state = TimelineState::fromJson(o.value("sequence").toObject(), &error);
            if (!error.isEmpty())
                break;
            for (SequenceEntry &entry : library)
                if (entry.id == it.key().toInt() && !(entry.state == state)) {
                    entry.state = state;
                    changedAny = true;
                    for (const Clip &clip : state.clips)
                        if (clip.kind == "media" && !clip.path.isEmpty() && !m_pool->paths().contains(clip.path))
                            m_pool->addNow(clip.path);
                }
        }
        m_seen.insert(path, info.lastModified());
    }
    if (changedAny) {
        m_timeline->applyLibrary(library, m_timeline->activeSequence());
        m_project->markChanged();
        emit message(tr("Updated referenced sequences from their projects."));
    }
}
