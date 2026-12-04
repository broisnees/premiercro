#pragma once

#include <QFileSystemWatcher>
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <QVariantList>

class Project;

// Team Projects on a shared folder (a NAS, a synced Dropbox or Syncthing
// folder, or a local disk for several windows). The team project is a
// folder, NAME.a1team, holding every shared version as a numbered project
// file with who shared it and what changed. Each collaborator edits their
// own copy (an ordinary .a1edit that remembers the team folder and the
// version it last took). Share My Changes publishes a new version; Get
// Latest merges the newest version into my copy, three-way against the
// version I last took, so both sides' edits combine and only real
// conflicts are asked about.
class TeamProject : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shared READ shared NOTIFY stateChanged)
    Q_PROPERTY(QString folder READ folder NOTIFY stateChanged)
    Q_PROPERTY(QString name READ name NOTIFY stateChanged)
    Q_PROPERTY(int baseVersion READ baseVersion NOTIFY stateChanged)
    Q_PROPERTY(int latestVersion READ latestVersion NOTIFY stateChanged)
    Q_PROPERTY(bool incoming READ incoming NOTIFY stateChanged)
    Q_PROPERTY(bool outgoing READ outgoing NOTIFY stateChanged)
    Q_PROPERTY(QString author READ author WRITE setAuthor NOTIFY authorChanged)
    Q_PROPERTY(QVariantList versions READ versions NOTIFY versionsChanged)
    Q_PROPERTY(QVariantList conflicts READ conflicts NOTIFY conflictsChanged)
    Q_PROPERTY(QVariantMap locks READ locks NOTIFY stateChanged)
    Q_PROPERTY(QStringList collaborators READ collaborators NOTIFY stateChanged)
    // Live saving: while shared, my copy is saved (and a copy put in the
    // team folder under my name) this many seconds after an edit; 0 is off.
    Q_PROPERTY(int autoSaveSeconds READ autoSaveSeconds WRITE setAutoSaveSeconds NOTIFY stateChanged)

public:
    explicit TeamProject(Project *project, QObject *parent = nullptr);

    bool shared() const { return !m_folder.isEmpty(); }
    QString folder() const { return m_folder; }
    QString name() const;
    int baseVersion() const { return m_base; }
    int latestVersion() const { return m_latest; }
    bool incoming() const { return shared() && m_latest > m_base; }
    bool outgoing() const;
    QString author() const;
    void setAuthor(const QString &author);
    QVariantList versions() const { return m_versions; }
    QVariantList conflicts() const { return m_conflicts; }
    QVariantMap locks() const { return m_locks; }
    QStringList collaborators() const;
    int autoSaveSeconds() const { return m_autoSaveSeconds; }
    void setAutoSaveSeconds(int seconds);

    // Edit > Team Project > Share Project: makes `parentFolder`/NAME.a1team
    // from the open project (which must be saved) as version 1. Returns the
    // team folder, empty on failure.
    Q_INVOKABLE QString shareProject(const QString &parentFolder);
    // Join: copies the newest version of the team project in `teamFolder`
    // to `localPath` and opens it.
    Q_INVOKABLE bool join(const QString &teamFolder, const QString &localPath);
    // Stops sharing this copy (the team folder stays).
    Q_INVOKABLE void leave();
    // Get Latest: merges the newest version into the open project. When
    // something conflicts nothing changes yet: `conflicts` lists it and
    // resolve() finishes. Returns false on conflicts or failure.
    Q_INVOKABLE bool getLatest();
    // Share My Changes: Get Latest when someone shared since, then a new
    // version with `comment`. Refused while a sequence I changed is
    // locked by someone else.
    Q_INVOKABLE bool shareChanges(const QString &comment = {});
    // The conflict dialog's answer: path to "mine" or "theirs" (missing
    // paths keep mine). Finishes the Get Latest (and the share) that hit
    // the conflicts.
    Q_INVOKABLE bool resolve(const QVariantMap &choices);
    Q_INVOKABLE void cancelResolve();
    // Restore: version `n` becomes my working copy, to share as the next
    // version (nothing shared is lost; the history keeps every version).
    Q_INVOKABLE bool restoreVersion(int n);
    // Sequence locks: while a sequence is locked, only its locker can share
    // changes to it.
    Q_INVOKABLE bool lockSequence(int id);
    Q_INVOKABLE bool unlockSequence(int id);
    Q_INVOKABLE QString lockedBy(int id) const;
    Q_INVOKABLE void refresh();

    // The JSON of version `n` (empty when it can't be read).
    QJsonObject versionJson(int n) const;
    static QString versionFile(const QString &folder, int n);

signals:
    void stateChanged();
    void authorChanged();
    void versionsChanged();
    void conflictsChanged();
    void message(const QString &text);

private:
    QJsonObject currentJson() const;
    // Writes `json` over the open project's file and reopens it.
    bool apply(const QJsonObject &json);
    bool publish(const QJsonObject &json, const QString &comment, const QJsonObject &previous);
    bool mergeLatest(const QHash<QString, QString> &choices);
    void loadSection(const QJsonValue &value);
    void watch();
    void liveSave();

    Project *m_project;
    QString m_folder;
    int m_base = 0;
    int m_latest = 0;
    QString m_author;
    QVariantList m_versions;
    QVariantList m_conflicts;
    QVariantMap m_locks;
    bool m_shareAfterResolve = false;
    QString m_pendingComment;
    int m_pendingLatest = 0;
    QFileSystemWatcher m_watcher;
    QTimer m_poll;
    QTimer m_liveTimer;
    int m_autoSaveSeconds = 20;
    bool m_applying = false;
};
