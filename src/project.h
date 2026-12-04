#pragma once

#include "timeline.h"

#include <QElapsedTimer>
#include <QLockFile>
#include <QObject>
#include <QElapsedTimer>
#include <QFuture>
#include <QTimer>
#include <functional>
#include <memory>

class MediaPool;
class Timeline;

// The document: the bin plus the sequence, saved as JSON (.a1edit). Saves are
// atomic, and an autosave every 30 seconds lets the next launch offer the
// work back if this process dies before the user saves.
class Project : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString path READ path NOTIFY pathChanged)
    Q_PROPERTY(QString title READ title NOTIFY pathChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY dirtyChanged)
    Q_PROPERTY(bool recoveryAvailable READ recoveryAvailable NOTIFY recoveryChanged)
    Q_PROPERTY(QString recoveryTime READ recoveryTime NOTIFY recoveryChanged)
    // Project Settings (General, Color, Scratch Disks, Ingest Settings),
    // saved in the project file; defaultSettings() fills what a file lacks.
    Q_PROPERTY(QVariantMap settings READ settings NOTIFY settingsChanged)

public:
    Project(MediaPool *pool, Timeline *timeline, const QString &stateDirectory = {}, QObject *parent = nullptr);
    ~Project() override;

    QString path() const { return m_path; }
    QString title() const;
    bool dirty() const;
    bool recoveryAvailable() const { return !m_recoveryFile.isEmpty(); }
    QString recoveryTime() const;

    Q_INVOKABLE bool save(const QString &path = {});
    Q_INVOKABLE bool saveCopy(const QString &path);
    Q_INVOKABLE bool open(const QString &path);
    Q_INVOKABLE void newProject();
    Q_INVOKABLE bool restoreRecovery();
    Q_INVOKABLE void discardRecovery();
    Q_INVOKABLE void openOrImport(const QVariantList &pathsOrUrls);
    // File > Import of a project: its bins, media, subclips and sequences
    // come into this one, under `bin`. With `folder` they land in a new bin
    // named after the project; without `duplicates` media already here is
    // reused rather than added again (as a full-length subclip); with
    // `hideDependent` the media only the imported sequences use is hidden.
    // Returns how many items came in, or -1 when the file can't be read.
    Q_INVOKABLE int importProject(const QString &path, int bin, bool folder, bool duplicates, bool hideDependent);
    Q_INVOKABLE static bool isProjectFile(const QString &path);
    // Link Media: looks through `folder` (and below) for offline files by
    // name, preferring the same size; returns how many were relinked.
    Q_INVOKABLE int relinkFromFolder(const QString &folder);
    Q_INVOKABLE bool relinkFile(const QString &from, const QString &to);
    // Edit > Consolidate Duplicates: items that are the same file (by its
    // real path) become one, clips moving onto the one kept; full-length
    // and identical subclips of a file go. Returns how many items went.
    Q_INVOKABLE int consolidateDuplicates();
    // Project Manager: copies the project and every file it uses into
    // `folder`, pointing the copy at the copied media. Returns a report.
    Q_INVOKABLE QString collectFiles(const QString &folder);
    // Where voice-over takes go: "Audio Recordings" beside the project, or
    // in the Music folder before the project is saved.
    Q_INVOKABLE QString recordingsFolder() const;

    QVariantMap settings() const { return m_settings; }
    Q_INVOKABLE static QVariantMap defaultSettings();
    // Changes some settings at once (the dialog's OK); one undo-free edit
    // that marks the project changed.
    Q_INVOKABLE void setSettings(const QVariantMap &values);
    // Scratch Disks: where a kind of file goes. `kind` is capturedVideo,
    // capturedAudio, videoPreviews, audioPreviews, autoSave or templates;
    // the setting is "project" (a folder beside the project), "documents",
    // "cache" (the media cache) or a folder path. Before the first save,
    // "project" falls back to the media cache.
    Q_INVOKABLE QString scratchFolder(const QString &kind) const;
    // Free space on the disk holding `folder`, in bytes (-1 unknown).
    Q_INVOKABLE static double freeSpace(const QString &folder);
    // Where Auto Save puts versions (Scratch Disks > Project Auto Save).
    Q_INVOKABLE QString versionsFolder() const;

    struct Document {
        QStringList media;
        QHash<QString, QPair<qint64, qint64>> marks;
        QVector<SequenceEntry> sequences;
        int active = 1;
        QList<int> open;
        QHash<QString, QString> relocated; // absolute paths found again next to the project
        QJsonObject organization;          // bins, bin placement and labels (MediaPool)
        QJsonObject settings;              // Project Settings
        // Top-level keys other parts of the app keep in the file (review
        // notes, team and production links), saved and read back as they are.
        QJsonObject extra;
        // The active sequence, for callers that only care about one.
        TimelineState state() const;
    };
    static bool writeFile(const QString &path, const Document &document, QString *error);
    // The file's JSON, with media also stored relative to `path`'s folder.
    static QJsonObject toJson(const QString &path, const Document &document);
    // A part of the file another object owns: `save` gives its value for
    // each save, `load` gets it back on open (undefined for a new project).
    void addSection(const QString &key, std::function<QJsonValue()> save, std::function<void(const QJsonValue &)> load);
    // Marks the project changed for edits outside the undo stack.
    Q_INVOKABLE void markChanged();
    static bool readFile(const QString &path, Document *document, QString *error);
    Document document() const;
    // Whether playback or another long action is running, for auto-save.
    void setBusyCheck(std::function<bool()> busy) { m_busy = std::move(busy); }
    // Auto-save versions: true while one is waiting for a quiet moment.
    Q_INVOKABLE bool versionPending() const { return m_pendingSince.isValid(); }
    // Writes an auto-save version now, or when it's quiet (as the timer does).
    Q_INVOKABLE void requestVersion() { saveVersion(); }
    void setAutosaveInterval(int seconds);
    // Premiere's Auto Save: numbered copies beside the project, every
    // `minutes`, keeping the newest `keep`.
    void setVersions(bool enabled, int minutes, int keep);
    // Auto Save preference: each version also saves the project itself.
    void setAutosaveProject(bool on) { m_autosaveProject = on; }
    // Auto Save > Save a backup copy: each version also goes to `folder`
    // (a synced drive, say); empty turns it off.
    void setBackupFolder(const QString &folder) { m_backupFolder = folder; }
    QStringList recentProjects() const;

    // Convenience for single-sequence callers (the command line, tests).
    static bool writeFile(const QString &path, const QStringList &media,
                          const QHash<QString, QPair<qint64, qint64>> &marks, const TimelineState &state,
                          QString *error);

signals:
    void pathChanged();
    void dirtyChanged();
    void recoveryChanged();
    void message(const QString &text);
    void opened(const QString &path);
    // Opening hit trouble: the file didn't read, or media is offline.
    // QML shows the Project Load Error dialog when Preferences asks for it.
    void loadProblems(const QString &heading, const QStringList &details, bool offline);
    void settingsChanged();

private:
    void autosave();
    void markClean();

    MediaPool *m_pool;
    Timeline *m_timeline;
    QString m_path;
    QString m_stateDirectory;
    QString m_autosaveFile;
    QString m_recoveryFile;
    bool m_mediaDirty = false;
    QTimer m_autosaveTimer;
    std::unique_ptr<QLockFile> m_lock;
    QTimer m_versionTimer;
    // Versions wait while I'm working (typing, dragging, playing) and are
    // written once things go quiet, or anyway when a whole further interval
    // has passed waiting.
    QTimer m_retryTimer;
    QElapsedTimer m_lastInput;
    QElapsedTimer m_pendingSince;
    std::function<bool()> m_busy;
    int m_keepVersions = 20;
    bool m_autosaveProject = false;
    QString m_backupFolder;
    // Auto-save and versions serialize and write on a pool thread, one at a
    // time; a save that marks the project clean meanwhile bumps the
    // generation, and the finished write then removes its auto-save.
    QFuture<void> m_background;
    int m_cleanGeneration = 0;
    void runInBackground(std::function<void()> work);
    void saveVersion();
    bool eventFilter(QObject *watched, QEvent *event) override;
    void applySettings(const QJsonObject &saved);
    void loadSections(const QJsonObject &extra);
    struct Section {
        QString key;
        std::function<QJsonValue()> save;
        std::function<void(const QJsonValue &)> load;
    };
    QVector<Section> m_sections;
    QVariantMap m_settings = defaultSettings();
};
