#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class Exporter;
class QFileSystemWatcher;

// Watch Folders (Media Encoder's): media dropped into a watched folder is
// encoded with that folder's export preset into its Output folder, through
// the export queue. Each folder: {folder, output, presetId, presetName,
// settings, enabled}. Kept in <config>/a1edit/watchfolders.json; the files
// already handled (name, size, modified time) in <appdata>/watchfolders/.
//
// Nothing polls: the file system watcher reports a change, and only then a
// one-second timer looks at the new files until each has stopped growing
// for two looks (a copy still running isn't encoded half written). Files in
// a folder when it is added count as handled, unless encodeExisting() asks.
class WatchFolders : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList folders READ folders NOTIFY foldersChanged)
    // Files seen but not yet steady, and files queued and not finished.
    Q_PROPERTY(int pending READ pending NOTIFY activityChanged)
    Q_PROPERTY(QVariantList recent READ recent NOTIFY activityChanged)

public:
    explicit WatchFolders(Exporter *exporter, QObject *parent = nullptr);
    ~WatchFolders() override;

    QVariantList folders() const;
    int pending() const { return int(m_waiting.size() + m_queued.size()); }
    // The last few files handled: {file, output, status, message}.
    QVariantList recent() const { return m_recent; }

    // Adds a folder (the Output folder inside it unless `output` is given);
    // false if it doesn't exist or is watched already.
    Q_INVOKABLE bool add(const QString &folder, const QString &presetId, const QVariantMap &settings,
                         const QString &presetName = {}, const QString &output = {});
    Q_INVOKABLE bool remove(const QString &folder);
    Q_INVOKABLE bool setEnabled(const QString &folder, bool enabled);
    Q_INVOKABLE bool setPreset(const QString &folder, const QString &presetId, const QVariantMap &settings,
                               const QString &presetName = {});
    // Queues the media that was in the folder when it was added (skipped
    // then); what was encoded already stays done.
    Q_INVOKABLE int encodeExisting(const QString &folder);
    // Looks at every folder now (the watcher may have missed a change on a
    // network share); returns how many new files it found.
    Q_INVOKABLE int rescan();

    // Media a watch folder takes, by extension.
    static bool isMedia(const QString &path);
    // Where `file` encodes to in `output` with extension `ext`, not over an
    // existing file ("name.mp4", then "name_1.mp4"...).
    static QString outputPath(const QString &file, const QString &output, const QString &ext);
    // The config file (tests point it elsewhere through $A1EDIT_HOME).
    static QString configFile();

signals:
    void foldersChanged();
    void activityChanged();
    void encoded(const QString &file, const QString &output, bool ok, const QString &message);

private:
    struct Folder {
        QString folder, output, presetId, presetName;
        QVariantMap settings;
        bool enabled = true;
    };
    struct Seen {
        qint64 size = -1;
        QDateTime modified;
        int steady = 0;
        QString folder;
    };
    void load();
    void save() const;
    void watchAll();
    void folderChanged(const QString &folder);
    void check();
    int scan(const Folder &folder, bool queueOld);
    bool handled(const QString &file) const;
    void markHandled(const QString &file);
    void loadLedger(const QString &folder);
    void saveLedger(const QString &folder) const;
    bool queue(const Folder &folder, const QString &file);
    void finished(bool ok, const QString &path, const QString &message);
    const Folder *find(const QString &folder) const;

    QPointer<Exporter> m_exporter;
    QFileSystemWatcher *m_watcher = nullptr;
    QTimer m_settle;
    QVector<Folder> m_folders;
    QHash<QString, Seen> m_waiting;                 // file -> what it looked like
    QHash<QString, QString> m_queued;               // output path -> source file
    QHash<QString, QSet<QString>> m_ledger;         // folder -> "name|size|mtime" encoded, "skip:..." there when added
    QVariantList m_recent;
};
