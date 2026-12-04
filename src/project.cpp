#include "project.h"
#include "apppaths.h"
#include "imageseq.h"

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
#include <QMouseEvent>
#include <QPointer>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

namespace {
constexpr int kFormatVersion = 2;
}

Project::Project(MediaPool *pool, Timeline *timeline, const QString &stateDirectory, QObject *parent)
    : QObject(parent), m_pool(pool), m_timeline(timeline),
      m_stateDirectory(!stateDirectory.isEmpty() ? stateDirectory
                       : apppaths::writable(QStandardPaths::GenericStateLocation) + "/a1edit")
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

    // Each running A1Edit holds a lock beside its autosave. An autosave
    // whose lock is free (its process is gone) is a crash to recover from;
    // QLockFile tells live from stale on Linux, macOS and Windows alike.
    QDir().mkpath(m_stateDirectory);
    const QDir directory(m_stateDirectory);
    const qint64 pid = QCoreApplication::applicationPid();
    m_lock = std::make_unique<QLockFile>(directory.filePath(QString("session-%1.lock").arg(pid)));
    m_lock->setStaleLockTime(0);
    m_lock->tryLock(0);
    QDateTime newest;
    for (const QFileInfo &file : directory.entryInfoList({"autosave-*.a1edit"}, QDir::Files)) {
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
    m_autosaveFile = directory.filePath(QString("autosave-%1.a1edit").arg(pid));

    m_retryTimer.setInterval(2000);
    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, &Project::saveVersion);
    m_autosaveTimer.setInterval(30'000);
    connect(&m_autosaveTimer, &QTimer::timeout, this, &Project::autosave);
    m_autosaveTimer.start();
}

Project::~Project()
{
    // A clean exit leaves nothing to recover, once a write in flight ends.
    m_background.waitForFinished();
    QFile::remove(m_autosaveFile);
}

void Project::runInBackground(std::function<void()> work)
{
    m_background = QtConcurrent::run(std::move(work));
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
    return path.endsWith(".a1edit", Qt::CaseInsensitive);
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
    document.settings = QJsonObject::fromVariantMap(m_settings);
    for (const Section &section : m_sections)
        if (const QJsonValue value = section.save(); !value.isUndefined() && !value.isNull())
            document.extra.insert(section.key, value);
    return document;
}

void Project::addSection(const QString &key, std::function<QJsonValue()> save, std::function<void(const QJsonValue &)> load)
{
    m_sections.append({key, std::move(save), std::move(load)});
}

void Project::loadSections(const QJsonObject &extra)
{
    for (const Section &section : m_sections)
        section.load(extra.value(section.key));
}

void Project::markChanged()
{
    const bool was = dirty();
    m_mediaDirty = true;
    if (!was)
        emit dirtyChanged();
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

QJsonObject Project::toJson(const QString &path, const Document &document)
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
    QJsonObject root{{"app", "a1edit"},
                     {"version", kFormatVersion},
                     {"media", mediaArray},
                     {"sequences", sequenceArray},
                     {"activeSequence", document.active},
                     {"openSequences", openArray},
                     {"organization", document.organization},
                     {"settings", document.settings}};
    for (auto it = document.extra.begin(); it != document.extra.end(); ++it)
        if (!root.contains(it.key()))
            root.insert(it.key(), it.value());
    return root;
}

bool Project::writeFile(const QString &path, const Document &document, QString *error)
{
    const QJsonObject root = toJson(path, document);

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
    if (parse.error != QJsonParseError::NoError || root.value("app").toString() != "a1edit") {
        if (error)
            *error = QCoreApplication::translate("Project", "This isn't a A1Edit project.");
        return false;
    }
    if (root.value("version").toInt() > kFormatVersion) {
        if (error)
            *error = QCoreApplication::translate("Project", "This project was saved by a newer A1Edit.");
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
    document->settings = root.value("settings").toObject();
    static const QSet<QString> known{"app", "version", "media", "sequences", "sequence", "activeSequence",
                                     "openSequences", "organization", "settings"};
    for (auto it = root.begin(); it != root.end(); ++it)
        if (!known.contains(it.key()))
            document->extra.insert(it.key(), it.value());
    return true;
}

QString Project::recordingsFolder() const
{
    // Scratch Disks > Captured Audio.
    const QString choice = m_settings.value("scratchCapturedAudio").toString();
    if (choice == "project" && m_path.isEmpty())
        return apppaths::writable(QStandardPaths::MusicLocation) + "/A1Edit Recordings";
    return scratchFolder("capturedAudio");
}

QVariantMap Project::defaultSettings()
{
    return {
        // General
        {"videoDisplayFormat", "timecode"}, // timecode, frames, feet16, feet35
        {"audioDisplayFormat", "samples"},  // samples, ms
        {"titleSafeH", 20.0}, {"titleSafeV", 20.0},
        {"actionSafeH", 10.0}, {"actionSafeV", 10.0},
        {"previewCache", "none"},           // none, or "memory": rendered frames kept while playing
        // Color
        {"hdrGraphicsWhite", 203},          // nits: 100, 203 or 300
        {"lutInterpolation", "tetrahedral"}, // tetrahedral or trilinear
        {"viewerGamma", 2.4},               // 2.4 broadcast, 2.2 web, 1.96 QuickTime
        {"colorManageLogRaw", false},
        {"colorSpaceAwareEffects", false},
        // Scratch Disks: "project", "documents", "cache" or a folder
        {"scratchCapturedVideo", "project"},
        {"scratchCapturedAudio", "project"},
        {"scratchVideoPreviews", "cache"},
        {"scratchAudioPreviews", "cache"},
        {"scratchAutoSave", "project"},
        {"scratchTemplates", "documents"},
        // Ingest Settings
        {"ingestEnabled", false},
        {"ingestMode", "copy"},             // copy, transcode, proxy, copyProxy
        {"ingestDestination", "project"},   // "project", "documents" or a folder
        {"ingestPreset", "prores422"},      // for Transcode: prores422, proresLt, dnxhr, h264
        // Transcription: names given to speakers ({"1": "Ana"}) and the
        // words whisper should know (names, product terms).
        {"speakerNames", QVariantMap()},
        {"transcriptVocabulary", QString()},
    };
}

void Project::applySettings(const QJsonObject &saved)
{
    QVariantMap next = defaultSettings();
    for (auto it = saved.begin(); it != saved.end(); ++it)
        if (next.contains(it.key()))
            next.insert(it.key(), it.value().toVariant());
    if (next == m_settings)
        return;
    m_settings = next;
    emit settingsChanged();
}

void Project::setSettings(const QVariantMap &values)
{
    QVariantMap next = m_settings;
    for (auto it = values.begin(); it != values.end(); ++it)
        if (next.contains(it.key()))
            next.insert(it.key(), it.value());
    if (next == m_settings)
        return;
    m_settings = next;
    emit settingsChanged();
    const bool was = dirty();
    m_mediaDirty = true;
    if (!was)
        emit dirtyChanged();
}

QString Project::scratchFolder(const QString &kind) const
{
    static const QHash<QString, QString> keys{{"capturedVideo", "scratchCapturedVideo"}, {"capturedAudio", "scratchCapturedAudio"},
                                              {"videoPreviews", "scratchVideoPreviews"}, {"audioPreviews", "scratchAudioPreviews"},
                                              {"autoSave", "scratchAutoSave"}, {"templates", "scratchTemplates"},
                                              {"ingest", "ingestDestination"}};
    static const QHash<QString, QString> names{{"capturedVideo", "Captured Video"}, {"capturedAudio", "Audio Recordings"},
                                               {"videoPreviews", "A1Edit Video Previews"}, {"audioPreviews", "A1Edit Audio Previews"},
                                               {"autoSave", "A1Edit Auto-Save"}, {"templates", "Motion Graphics Template Media"},
                                               {"ingest", "Ingested Media"}};
    const QString choice = m_settings.value(keys.value(kind)).toString();
    const QString name = names.value(kind, kind);
    const QString cache = apppaths::writable(QStandardPaths::GenericCacheLocation) + "/a1edit";
    if (choice == "documents")
        return apppaths::writable(QStandardPaths::DocumentsLocation) + "/A1Edit/" + name;
    if (choice == "cache" || choice.isEmpty() || (choice == "project" && m_path.isEmpty())) {
        // The media cache folder (Preferences) holds previews by default,
        // as it always has: previews/ for both.
        if (kind == "videoPreviews" || kind == "audioPreviews")
            return QString();
        return cache + "/" + name;
    }
    if (choice == "project")
        return QFileInfo(m_path).absoluteDir().filePath(name);
    return QDir(choice).filePath(name);
}

double Project::freeSpace(const QString &folder)
{
    QString probe = folder;
    while (!probe.isEmpty() && !QFileInfo::exists(probe))
        probe = QFileInfo(probe).absolutePath() == probe ? QString() : QFileInfo(probe).absolutePath();
    if (probe.isEmpty())
        return -1;
    const QStorageInfo storage(probe);
    return storage.isValid() ? double(storage.bytesAvailable()) : -1;
}

QString Project::versionsFolder() const
{
    if (m_settings.value("scratchAutoSave").toString() == "project" && !m_path.isEmpty())
        return QFileInfo(m_path).dir().filePath("A1Edit Auto-Save");
    return scratchFolder("autoSave");
}

bool Project::save(const QString &path)
{
    const QString target = path.isEmpty() ? m_path : path;
    if (target.isEmpty()) {
        emit message(tr("Choose where to save the project."));
        return false;
    }
    const QString finalPath = isProjectFile(target) ? target : target + ".a1edit";
    QString error;
    if (!writeFile(finalPath, document(), &error)) {
        emit message(tr("Couldn't save %1: %2").arg(QFileInfo(finalPath).fileName(), error));
        return false;
    }
    if (m_path != finalPath) {
        m_path = finalPath;
        emit pathChanged();
    }
    markClean();
    emit opened(m_path);
    emit message(tr("Saved %1").arg(QFileInfo(finalPath).fileName()));
    return true;
}

bool Project::saveCopy(const QString &path)
{
    const QString target = isProjectFile(path) ? path : path + ".a1edit";
    QString error;
    if (!writeFile(target, document(), &error)) {
        emit message(tr("Couldn't save a copy: %1").arg(error));
        return false;
    }
    emit message(tr("Saved a copy as %1").arg(QFileInfo(target).fileName()));
    return true;
}

bool Project::open(const QString &path)
{
    Document doc;
    QString error;
    if (!readFile(path, &doc, &error)) {
        emit message(tr("Couldn't open %1: %2").arg(QFileInfo(path).fileName(), error));
        emit loadProblems(tr("Couldn't open %1").arg(QFileInfo(path).fileName()), {error}, false);
        return false;
    }
    const QStringList media = doc.media;
    m_pool->load(doc.media, doc.marks);
    m_pool->setOrganization(doc.organization);
    m_timeline->reset(doc.sequences, doc.active, doc.open);
    m_path = QFileInfo(path).absoluteFilePath();
    applySettings(doc.settings);
    loadSections(doc.extra);
    emit pathChanged();
    markClean();
    emit opened(m_path);
    if (!doc.relocated.isEmpty()) {
        m_mediaDirty = true;
        emit dirtyChanged();
        emit message(tr("Relinked %n file(s) found next to the project.", "", int(doc.relocated.size())));
    }
    QStringList offline;
    for (const QString &file : media)
        if (const MediaInfo *info = m_pool->info(file); !info || !info->valid)
            offline.append(file);
    if (!offline.isEmpty()) {
        emit message(tr("%n media file(s) are offline.", "", int(offline.size())));
        emit loadProblems(tr("%n media file(s) in this project are offline.", "", int(offline.size())), offline, true);
    }
    return true;
}

void Project::newProject()
{
    m_pool->clear();
    m_timeline->reset(TimelineState::makeDefault());
    m_path.clear();
    applySettings({});
    loadSections({});
    emit pathChanged();
    markClean();
}

bool Project::restoreRecovery()
{
    if (m_recoveryFile.isEmpty())
        return false;
    const QString file = m_recoveryFile;
    Document doc;
    QString error;
    const bool ok = readFile(file, &doc, &error);
    if (ok) {
        m_pool->load(doc.media, doc.marks);
        m_pool->setOrganization(doc.organization);
        m_timeline->reset(doc.sequences, doc.active, doc.open);
        m_path.clear();
        applySettings(doc.settings);
        loadSections(doc.extra);
        emit pathChanged();
        m_mediaDirty = true;
        emit dirtyChanged();
        emit message(tr("Recovered the unsaved project. Save it to keep it."));
    } else {
        emit message(tr("Couldn't recover the project: %1").arg(error));
    }
    QFile::remove(file);
    m_recoveryFile.clear();
    emit recoveryChanged();
    return ok;
}

void Project::discardRecovery()
{
    if (m_recoveryFile.isEmpty())
        return;
    QFile::remove(m_recoveryFile);
    m_recoveryFile.clear();
    emit recoveryChanged();
}

void Project::openOrImport(const QVariantList &pathsOrUrls)
{
    QVariantList media;
    for (const QVariant &value : pathsOrUrls) {
        const QUrl url = value.toUrl();
        const QString path = url.isLocalFile() ? url.toLocalFile() : value.toString();
        if (isProjectFile(path))
            open(path);
        else
            media.append(path);
    }
    if (!media.isEmpty())
        m_pool->importFiles(media);
}

int Project::importProject(const QString &path, int bin, bool folder, bool duplicates, bool hideDependent)
{
    Document doc;
    QString error;
    if (!readFile(path, &doc, &error)) {
        emit message(tr("Couldn't import %1: %2").arg(QFileInfo(path).fileName(), error));
        return -1;
    }
    int count = 0;
    const int root = folder ? m_pool->newBin(QFileInfo(path).completeBaseName(), bin) : bin;
    // The project's bins, rebuilt under the root (parents before children).
    QHash<int, int> bins;
    QList<QJsonObject> pending;
    for (const QJsonValue value : doc.organization.value("bins").toArray())
        pending.append(value.toObject());
    for (int guard = 0; !pending.isEmpty() && guard <= pending.size() + 1; ++guard) {
        for (int i = 0; i < pending.size();) {
            const QJsonObject b = pending[i];
            const int parent = b.value("parent").toInt();
            if (parent && !bins.contains(parent)) {
                ++i;
                continue;
            }
            bins.insert(b.value("id").toInt(), m_pool->newBin(b.value("name").toString(), parent ? bins.value(parent) : root));
            pending.removeAt(i);
        }
    }
    const QJsonObject placement = doc.organization.value("placement").toObject();
    auto binFor = [&](const QString &key) { return bins.value(placement.value(key).toInt(), root); };

    // Media the imported sequences use, for Hide Dependent Clips.
    QSet<QString> used;
    for (const SequenceEntry &entry : doc.sequences)
        for (const Clip &clip : entry.state.clips)
            if (!clip.path.isEmpty())
                used.insert(clip.path);
    QStringList hide;
    for (const QString &file : doc.media) {
        if (m_pool->info(file)) {
            if (duplicates) {
                const MediaInfo *info = m_pool->info(file);
                const QString key = m_pool->makeSubclip(file, QFileInfo(file).completeBaseName(), 0,
                                                        info->durationUs > 0 ? info->durationUs : 1, binFor(file));
                if (!key.isEmpty())
                    ++count;
            }
            continue;
        }
        if (!m_pool->addNow(file, binFor(file)))
            continue;
        ++count;
        if (hideDependent && used.contains(file))
            hide.append(file);
    }
    for (const QJsonValue value : doc.organization.value("subclips").toArray()) {
        const QJsonObject o = value.toObject();
        const QString key = QString("subclip://%1").arg(o.value("id").toInt());
        if (!m_pool->makeSubclip(o.value("path").toString(), o.value("name").toString(), qint64(o.value("in").toDouble()),
                                 qint64(o.value("out").toDouble()), binFor(key)).isEmpty())
            ++count;
    }
    const QHash<int, int> ids = m_timeline->addSequences(doc.sequences, tr("Import Project"));
    for (auto it = ids.cbegin(); it != ids.cend(); ++it) {
        m_pool->moveToBin({QString("sequence://%1").arg(it.value())}, binFor(QString("sequence://%1").arg(it.key())));
        ++count;
    }
    if (!hide.isEmpty())
        m_pool->setHidden(hide, true);
    emit message(tr("Imported %n item(s) from %1.", "", count).arg(QFileInfo(path).fileName()));
    return count;
}

void Project::autosave()
{
    // Writing a big project takes long enough to hitch playback or a drag:
    // the document is copied here (its parts are shared, so that's cheap)
    // and serialized and written on a pool thread.
    if (!dirty() || m_background.isRunning())
        return;
    const QString path = m_autosaveFile;
    const int generation = m_cleanGeneration;
    QPointer<Project> self(this);
    runInBackground([doc = document(), path, generation, self] {
        QString error;
        writeFile(path, doc, &error);
        QMetaObject::invokeMethod(qApp, [self, path, generation] {
            // Saved (clean) while this was writing: nothing to recover.
            if (self && self->m_cleanGeneration != generation)
                QFile::remove(path);
        }, Qt::QueuedConnection);
    });
}

void Project::markClean()
{
    ++m_cleanGeneration;
    m_mediaDirty = false;
    m_timeline->undoStack()->setClean();
    QFile::remove(m_autosaveFile);
    emit dirtyChanged();
}

void Project::setAutosaveInterval(int seconds)
{
    m_autosaveTimer.setInterval(qBound(10, seconds, 3600) * 1000);
}

void Project::setVersions(bool enabled, int minutes, int keep)
{
    m_keepVersions = qBound(1, keep, 500);
    disconnect(&m_versionTimer, nullptr, this, nullptr);
    m_versionTimer.stop();
    if (!enabled)
        return;
    m_versionTimer.setInterval(qBound(1, minutes, 240) * 60'000);
    connect(&m_versionTimer, &QTimer::timeout, this, &Project::saveVersion);
    m_versionTimer.start();
}

bool Project::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::Wheel:
        m_lastInput.start();
        break;
    case QEvent::MouseMove:
        if (static_cast<QMouseEvent *>(event)->buttons() != Qt::NoButton)
            m_lastInput.start();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void Project::saveVersion()
{
    if (!dirty() || m_path.isEmpty()) {
        m_pendingSince.invalidate();
        return;
    }
    const bool busy = (m_busy && m_busy()) || (m_lastInput.isValid() && m_lastInput.elapsed() < 3000);
    if (!m_pendingSince.isValid())
        m_pendingSince.start();
    const bool forced = m_pendingSince.elapsed() >= m_versionTimer.interval();
    if (busy && !forced) {
        if (!m_retryTimer.isActive())
            m_retryTimer.start();
        return;
    }
    m_retryTimer.stop();
    m_pendingSince.invalidate();
    const QFileInfo info(m_path);
    const QString name = QString("%1-%2.a1edit").arg(info.completeBaseName(),
                                                   QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss"));
    // The version and its backup are serialized, written and pruned on a
    // pool thread, after any auto-save still writing.
    m_background.waitForFinished();
    runInBackground([doc = document(), folderPath = versionsFolder(), backupFolder = m_backupFolder,
                     base = info.completeBaseName(), name, keep = m_keepVersions] {
        QDir folder(folderPath);
        folder.mkpath(".");
        QString error;
        if (!writeFile(folder.filePath(name), doc, &error))
            return;
        const QFileInfoList versions = folder.entryInfoList({base + "-*.a1edit"}, QDir::Files, QDir::Time);
        for (int i = keep; i < versions.size(); ++i)
            QFile::remove(versions[i].absoluteFilePath());
        if (!backupFolder.isEmpty() && QDir().mkpath(backupFolder)) {
            QDir backups(backupFolder);
            writeFile(backups.filePath(name), doc, &error);
            const QFileInfoList old = backups.entryInfoList({base + "-*.a1edit"}, QDir::Files, QDir::Time);
            for (int i = keep; i < old.size(); ++i)
                QFile::remove(old[i].absoluteFilePath());
        }
    });
    if (m_autosaveProject)
        save();
}

// Where a relinked item now lives: an image sequence takes the run of the
// still that was picked (as MediaPool::relink does).
static QString linkedPath(const QString &from, const QString &to)
{
    if (imageseq::isPattern(from) && !imageseq::isPattern(to))
        if (const QString pattern = imageseq::patternFor(to); !pattern.isEmpty())
            return pattern;
    return to;
}

int Project::relinkFromFolder(const QString &folder)
{
    const QStringList offline = m_pool->offlinePaths();
    if (offline.isEmpty())
        return 0;
    // Index the folder once by file name.
    QHash<QString, QStringList> byName;
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo file = it.nextFileInfo();
        byName[file.fileName().toLower()].append(file.absoluteFilePath());
    }
    QHash<QString, QString> moves;
    for (const QString &path : offline) {
        QStringList candidates = byName.value(QFileInfo(path).fileName().toLower());
        // An image sequence: any still of its run, which links the run.
        if (candidates.isEmpty() && imageseq::isPattern(path))
            for (auto it = byName.cbegin(); it != byName.cend() && candidates.isEmpty(); ++it)
                for (const QString &file : it.value())
                    if (imageseq::matches(path, QFileInfo(file).fileName())) {
                        candidates.append(file);
                        break;
                    }
        if (candidates.isEmpty())
            continue;
        if (m_pool->relink(path, candidates.first()))
            moves.insert(path, linkedPath(path, candidates.first()));
    }
    if (!moves.isEmpty())
        m_timeline->remapMedia(moves, true);
    emit message(tr("Linked %1 of %2 offline files.").arg(moves.size()).arg(offline.size()));
    return int(moves.size());
}

bool Project::relinkFile(const QString &from, const QString &to)
{
    if (!m_pool->relink(from, to)) {
        emit message(tr("%1 can't be used: it isn't a readable media file.").arg(QFileInfo(to).fileName()));
        return false;
    }
    m_timeline->remapMedia({{from, linkedPath(from, to)}}, true);
    return true;
}

int Project::consolidateDuplicates()
{
    int removed = 0;
    // The same file under two paths (a symlink, a ../ spelling).
    QHash<QString, QString> keepFor, moves;
    for (const QString &path : m_pool->paths()) {
        const QString real = QFileInfo(path).canonicalFilePath();
        if (real.isEmpty())
            continue;
        if (!keepFor.contains(real))
            keepFor.insert(real, path);
        else
            moves.insert(path, keepFor.value(real));
    }
    if (!moves.isEmpty()) {
        m_timeline->remapMedia(moves, true);
        for (auto it = moves.cbegin(); it != moves.cend(); ++it) {
            if (const int bin = m_pool->binOf(it.key()); bin && !m_pool->binOf(it.value()))
                m_pool->moveToBin({it.value()}, bin);
            m_pool->remove(it.key());
            ++removed;
        }
    }
    // Subclips that duplicate the whole file or one another.
    QSet<QString> seen;
    for (const QVariant &value : m_pool->subclips()) {
        const QVariantMap sub = value.toMap();
        QString path = sub.value("path").toString();
        path = moves.value(path, path);
        const qint64 in = sub.value("inUs").toLongLong(), out = sub.value("outUs").toLongLong();
        const MediaInfo *info = m_pool->info(path);
        const bool whole = info && in <= 0 && (out >= info->durationUs || info->durationUs <= 0);
        const QString key = QString("%1|%2|%3").arg(path).arg(in).arg(out);
        if (whole || seen.contains(key)) {
            if (m_pool->removeSubclip(sub.value("key").toString()))
                ++removed;
            continue;
        }
        seen.insert(key);
    }
    emit message(removed ? tr("Consolidated %n duplicate item(s).", "", removed) : tr("No duplicates found."));
    return removed;
}

QString Project::collectFiles(const QString &folder)
{
    QDir target(folder);
    if (!target.mkpath("Media"))
        return tr("Couldn't create %1.").arg(folder);
    Document doc = document();
    QHash<QString, QString> copies;
    QStringList failed;
    for (const QString &file : doc.media) {
        // An image sequence copies every still of its run.
        if (imageseq::isPattern(file)) {
            const auto run = imageseq::scan(file);
            bool copied = !run->files.isEmpty();
            for (const QString &still : run->files) {
                const QString to = target.filePath("Media/" + QFileInfo(still).fileName());
                copied = (QFileInfo::exists(to) || QFile::copy(still, to)) && copied;
            }
            if (copied)
                copies.insert(file, target.filePath("Media/" + QFileInfo(file).fileName()));
            else
                failed.append(QFileInfo(file).fileName());
            continue;
        }
        if (!QFileInfo::exists(file)) {
            failed.append(QFileInfo(file).fileName());
            continue;
        }
        QString destination = target.filePath("Media/" + QFileInfo(file).fileName());
        for (int i = 2; QFileInfo::exists(destination) && QFileInfo(destination).size() != QFileInfo(file).size(); ++i)
            destination = target.filePath(QString("Media/%1 %2.%3").arg(QFileInfo(file).completeBaseName()).arg(i).arg(QFileInfo(file).suffix()));
        if (!QFileInfo::exists(destination) && !QFile::copy(file, destination)) {
            failed.append(QFileInfo(file).fileName());
            continue;
        }
        copies.insert(file, destination);
    }
    for (QString &file : doc.media)
        file = copies.value(file, file);
    QHash<QString, QPair<qint64, qint64>> marks;
    for (auto it = doc.marks.begin(); it != doc.marks.end(); ++it)
        marks.insert(copies.value(it.key(), it.key()), it.value());
    doc.marks = marks;
    doc.organization = MediaPool::remapOrganization(doc.organization, copies);
    for (SequenceEntry &entry : doc.sequences)
        for (Clip &clip : entry.state.clips)
            if (clip.kind == "media")
                clip.path = copies.value(clip.path, clip.path);
    const QString projectPath = target.filePath(title() + ".a1edit");
    QString error;
    if (!writeFile(projectPath, doc, &error))
        return tr("Couldn't write the project: %1").arg(error);
    QString report = tr("Collected %n file(s) into %1.", "", int(copies.size())).arg(folder);
    if (!failed.isEmpty())
        report += " " + tr("Missing or unreadable: %1.").arg(failed.join(", "));
    emit message(report);
    return report;
}
