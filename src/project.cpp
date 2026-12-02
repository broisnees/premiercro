#include "project.h"

#include "mediapool.h"
#include "timeline.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>

namespace {
constexpr int kFormatVersion = 2;
}

Project::Project(MediaPool *pool, Timeline *timeline, const QString &stateDirectory, QObject *parent)
    : QObject(parent), m_pool(pool), m_timeline(timeline),
      m_stateDirectory(!stateDirectory.isEmpty() ? stateDirectory
                       : QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + "/premiercro")
{
    connect(m_pool, &MediaPool::edited, this, [this] {
        const bool was = dirty();
        m_mediaDirty = true;
        if (!was)
            emit dirtyChanged();
    });
    connect(m_timeline->undoStack(), &QUndoStack::cleanChanged, this, &Project::dirtyChanged);
    connect(m_timeline, &Timeline::viewEdited, this, [this] {
        if (!m_mediaDirty) {
            m_mediaDirty = true;
            emit dirtyChanged();
        }
    });

    // Each running Premiercro holds a lock beside its autosave. An autosave
    // whose lock is free (its process is gone) is a crash to recover from;
    // QLockFile tells live from stale on Linux, macOS and Windows alike.
    QDir().mkpath(m_stateDirectory);
    const QDir directory(m_stateDirectory);
    const qint64 pid = QCoreApplication::applicationPid();
    m_lock = std::make_unique<QLockFile>(directory.filePath(QString("session-%1.lock").arg(pid)));
    m_lock->setStaleLockTime(0);
    m_lock->tryLock(0);
    QDateTime newest;
    for (const QFileInfo &file : directory.entryInfoList({"autosave-*.pcro"}, QDir::Files)) {
        const QString other = file.completeBaseName().section('-', 1);
        if (other.toLongLong() == pid)
            continue;
        QLockFile probe(directory.filePath(QString("session-%1.lock").arg(other)));
        probe.setStaleLockTime(0);
        if (!probe.tryLock(0))
            continue; // still running
        probe.unlock();
#ifdef Q_OS_LINUX
        if (QFileInfo::exists("/proc/" + other))
            continue; // running, even if it predates session locks
#endif
        if (!newest.isValid() || file.lastModified() > newest) {
            newest = file.lastModified();
            m_recoveryFile = file.absoluteFilePath();
        }
    }
    m_autosaveFile = directory.filePath(QString("autosave-%1.pcro").arg(pid));

    m_autosaveTimer.setInterval(30'000);
    connect(&m_autosaveTimer, &QTimer::timeout, this, &Project::autosave);
    m_autosaveTimer.start();
}

Project::~Project()
{
    // A clean exit leaves nothing to recover.
    QFile::remove(m_autosaveFile);
}

QString Project::title() const
{
    return m_path.isEmpty() ? tr("Untitled") : QFileInfo(m_path).completeBaseName();
}

bool Project::dirty() const
{
    return m_mediaDirty || !m_timeline->undoStack()->isClean();
}

QString Project::recoveryTime() const
{
    if (m_recoveryFile.isEmpty())
        return {};
    return QLocale().toString(QFileInfo(m_recoveryFile).lastModified(), QLocale::ShortFormat);
}

bool Project::isProjectFile(const QString &path)
{
    return path.endsWith(".pcro", Qt::CaseInsensitive);
}

TimelineState Project::Document::state() const
{
    for (const SequenceEntry &entry : sequences)
        if (entry.id == active)
            return entry.state;
    return sequences.isEmpty() ? TimelineState::makeDefault() : sequences.first().state;
}

Project::Document Project::document() const
{
    Document document;
    document.media = m_pool->paths();
    document.marks = m_pool->marks();
    document.sequences = m_timeline->library();
    document.active = m_timeline->activeSequence();
    document.open = m_timeline->openIds();
    document.organization = m_pool->organization();
    return document;
}

bool Project::writeFile(const QString &path, const QStringList &media,
                        const QHash<QString, QPair<qint64, qint64>> &marks, const TimelineState &state, QString *error)
{
    Document document;
    document.media = media;
    document.marks = marks;
    document.sequences = {{1, QStringLiteral("Sequence 01"), state}};
    document.active = 1;
    document.open = {1};
    return writeFile(path, document, error);
}

bool Project::writeFile(const QString &path, const Document &document, QString *error)
{
    // Each file is stored absolute and relative to the project, so moving
    // the project folder together with its media keeps everything linked.
    const QDir base = QFileInfo(path).absoluteDir();
    QJsonArray mediaArray;
    for (const QString &file : document.media) {
        const auto mark = document.marks.value(file, {-1, -1});
        mediaArray.append(QJsonObject{{"path", file}, {"relative", base.relativeFilePath(file)},
                                      {"in", double(mark.first)}, {"out", double(mark.second)}});
    }
    QJsonArray sequenceArray;
    for (const SequenceEntry &entry : document.sequences)
        sequenceArray.append(QJsonObject{{"id", entry.id}, {"name", entry.name}, {"sequence", entry.state.toJson()}});
    QJsonArray openArray;
    for (const int id : document.open)
        openArray.append(id);
    const QJsonObject root{{"app", "premiercro"},
                           {"version", kFormatVersion},
                           {"media", mediaArray},
                           {"sequences", sequenceArray},
                           {"activeSequence", document.active},
                           {"openSequences", openArray},
                           {"organization", document.organization}};

    // QSaveFile writes beside the target and renames over it, so a crash
    // mid-save never leaves half a project.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

bool Project::readFile(const QString &path, Document *document, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    if (file.size() > 256 * 1024 * 1024) {
        if (error)
            *error = QCoreApplication::translate("Project", "The file is too large to be a project.");
        return false;
    }
    QJsonParseError parse{};
    const QJsonObject root = QJsonDocument::fromJson(file.readAll(), &parse).object();
    if (parse.error != QJsonParseError::NoError || root.value("app").toString() != "premiercro") {
        if (error)
            *error = QCoreApplication::translate("Project", "This isn't a Premiercro project.");
        return false;
    }
    if (root.value("version").toInt() > kFormatVersion) {
        if (error)
            *error = QCoreApplication::translate("Project", "This project was saved by a newer Premiercro.");
        return false;
    }
    *document = Document{};
    const QDir base = QFileInfo(path).absoluteDir();
    for (const QJsonValue value : root.value("media").toArray()) {
        const QJsonObject object = value.toObject();
        QString media = object.value("path").toString();
        const QString relative = object.value("relative").toString();
        if (!QFileInfo::exists(media) && !relative.isEmpty() && QFileInfo::exists(base.filePath(relative))) {
            const QString found = QFileInfo(base.filePath(relative)).absoluteFilePath();
            document->relocated.insert(media, found);
            media = found;
        }
        if (media.isEmpty() || document->media.contains(media))
            continue;
        document->media.append(media);
        const qint64 in = qint64(object.value("in").toDouble(-1)), out = qint64(object.value("out").toDouble(-1));
        if (in >= 0 || out >= 0)
            document->marks.insert(media, {in, out});
    }
    QString sequenceError;
    if (root.contains("sequences")) {
        QSet<int> ids;
        for (const QJsonValue value : root.value("sequences").toArray()) {
            const QJsonObject object = value.toObject();
            SequenceEntry entry;
            entry.id = object.value("id").toInt();
            entry.name = object.value("name").toString().left(80);
            entry.state = TimelineState::fromJson(object.value("sequence").toObject(), &sequenceError);
            if (entry.id <= 0 || ids.contains(entry.id) || !sequenceError.isEmpty())
                continue;
            ids.insert(entry.id);
            document->sequences.append(entry);
        }
        document->active = root.value("activeSequence").toInt();
        for (const QJsonValue value : root.value("openSequences").toArray())
            document->open.append(value.toInt());
    } else {
        // Version 1: a single sequence.
        SequenceEntry entry{1, QStringLiteral("Sequence 01"),
                            TimelineState::fromJson(root.value("sequence").toObject(), &sequenceError)};
        if (sequenceError.isEmpty())
            document->sequences.append(entry);
        document->active = 1;
    }
    if (document->sequences.isEmpty()) {
        if (error)
            *error = sequenceError.isEmpty() ? QCoreApplication::translate("Project", "The project has no sequence.") : sequenceError;
        return false;
    }
    // Clips follow media found next to the project; clips whose media isn't
    // in the bin still play (or show offline), and the bin lists them.
    for (SequenceEntry &entry : document->sequences)
        for (Clip &clip : entry.state.clips) {
            if (clip.kind != "media")
                continue;
            if (document->relocated.contains(clip.path))
                clip.path = document->relocated.value(clip.path);
            if (!document->media.contains(clip.path))
                document->media.append(clip.path);
        }
    document->organization = MediaPool::remapOrganization(root.value("organization").toObject(), document->relocated);
    return true;
}
