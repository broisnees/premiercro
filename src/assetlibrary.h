#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantList>

class MediaPool;
class Timeline;

// The Libraries panel's shared asset library (Creative Cloud Libraries,
// on a folder): logos and stills, color palettes, graphics and text
// styles, one JSON file per item under items/ with its file under assets/.
// Point it at a shared folder (NAS, Dropbox, Syncthing) and everyone's
// additions show up as the folder changes; one file per item means two
// people adding at once never overwrite each other.
class AssetLibrary : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString folder READ folder WRITE setFolder NOTIFY folderChanged)
    Q_PROPERTY(QString defaultFolder READ defaultFolder CONSTANT)
    // [{id, type: image|media|colors|graphic|textStyle, name, author, created,
    //   file (image, media, graphic), colors (colors), font, size, color (textStyle)}]
    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
    Q_PROPERTY(QString author READ author WRITE setAuthor NOTIFY folderChanged)

public:
    AssetLibrary(Timeline *timeline, MediaPool *pool, QObject *parent = nullptr);

    QString folder() const { return m_folder; }
    void setFolder(const QString &folder);
    static QString defaultFolder();
    QVariantList items() const { return m_items; }
    QString author() const;
    void setAuthor(const QString &author);

    // A logo, still or other media file, copied into the library.
    Q_INVOKABLE QString addFile(const QString &path, const QString &name = {});
    Q_INVOKABLE QString addPalette(const QString &name, const QStringList &colors);
    Q_INVOKABLE bool setPaletteColors(const QString &id, const QStringList &colors);
    // A graphic clip (its layers and keyframes) or a media clip's file.
    Q_INVOKABLE QString addClip(int clipId);
    // One of the open sequence's text styles.
    Q_INVOKABLE QString addTextStyle(int styleId);
    Q_INVOKABLE bool rename(const QString &id, const QString &name);
    Q_INVOKABLE bool remove(const QString &id);
    Q_INVOKABLE QVariantMap item(const QString &id) const;

    // Onto the open sequence at `frame` (on `track`, or the targeted
    // track): a file is imported and placed, a graphic added. Returns the
    // new clip id (0 when nothing was placed).
    Q_INVOKABLE int insert(const QString &id, qint64 frame, int track = -1);
    // A library text style into the open sequence's styles (reusing one with
    // the same name and look); returns its id there.
    Q_INVOKABLE int importTextStyle(const QString &id);
    // Links text layers of a graphic to a library style and gives them its look.
    Q_INVOKABLE bool applyTextStyle(const QString &id, int clipId, const QVariantList &layers);
    // Fill color of a graphic's layer (text or shape).
    Q_INVOKABLE bool applyColor(const QString &color, int clipId, int layer);
    Q_INVOKABLE void refresh();

signals:
    void folderChanged();
    void itemsChanged();
    void message(const QString &text);

private:
    QString saveItem(QVariantMap item);
    QString itemsDir() const;
    QString assetsDir() const;

    Timeline *m_timeline;
    MediaPool *m_pool;
    QString m_folder;
    QString m_author;
    QVariantList m_items;
    QHash<QString, qint64> m_stamps;
    QFileSystemWatcher m_watcher;
    QTimer m_poll;
};
