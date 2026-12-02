#pragma once

#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

// Metadata that lives beside or inside media files, for Preferences > Media:
// XMP sidecars (an ID written on import, clip markers, and fields read back
// for metadata linking), iXML channel names in broadcast WAVs, Content
// Credentials (C2PA) and captions carried by the file or a sidecar.
namespace mediameta {

// The XMP sidecar for `path`: "clip.mov" -> "clip.xmp", as Adobe writes it.
QString sidecarPath(const QString &path);

struct XmpMarker {
    double startSeconds = 0;
    double durationSeconds = 0;
    QString name;
    QString comment;
};

struct Xmp {
    QString instanceId;
    QString documentId;
    QString title;
    QString description;
    QString logComment;
    QStringList keywords;
    int rating = 0;
    QVector<XmpMarker> markers;
};

// Reads the sidecar, or what an empty one would hold. `found` says if it
// existed.
Xmp readXmp(const QString &mediaPath, bool *found = nullptr);
// Writes the sidecar atomically. False if the folder can't be written.
bool writeXmp(const QString &mediaPath, const Xmp &xmp);
// Write XMP ID to files on import: gives the file a sidecar with a
// document and instance ID unless it has one already. True if one is there.
bool ensureXmpId(const QString &mediaPath);
// Write clip markers to XMP: replaces the sidecar's markers, keeping the
// rest. Skips the write when nothing changed.
bool writeMarkers(const QString &mediaPath, const QVector<XmpMarker> &markers);

// iXML track names of a WAV/BWF/RF64 file, in channel order; empty when the
// file has none.
QStringList ixmlTrackNames(const QString &path);

// Content Credentials: whether the file carries a C2PA manifest, and what
// c2patool reports about it when that's installed ({present, signer,
// generator, detail}).
QVariantMap contentCredentials(const QString &path);

// Captions that come with the file: a SubRip or WebVTT sidecar of the same
// name, or the first subtitle stream (via ffmpeg). SubRip text, or empty.
// `closed` comes back true for CEA-608 closed captions carried in the video.
QString captionsFor(const QString &path, bool *closed = nullptr);

} // namespace mediameta

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QSet>

// The QML face of the above ("mediaMeta"): answers from a cache, with the
// file reads done on a worker thread; `revision` bumps when something new
// is known, so bindings read again.
class MediaMetaService : public QObject {
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    explicit MediaMetaService(QObject *parent = nullptr);
    ~MediaMetaService() override;
    int revision() const { return m_revision; }

    // On import: an XMP ID and/or the captions that come with each file.
    Q_INVOKABLE void imported(const QStringList &paths, bool writeId, bool includeCaptions);
    // Captions read on import for `path`, as SubRip; empty when none.
    QString captions(const QString &path) const;
    // True when a file's captions are closed captions in its video stream.
    bool closedCaptions(const QString &path) const;
    // Clip markers per file, written to their sidecars off the main thread.
    void syncMarkers(const QHash<QString, QVector<mediameta::XmpMarker>> &markers);

    // XMP sidecar fields for the Metadata panel (metadata linking).
    Q_INVOKABLE QVariantMap xmp(const QString &path);
    // iXML channel names, cached.
    Q_INVOKABLE QStringList channelNames(const QString &path);
    // Content Credentials, read in the background; {} until known.
    Q_INVOKABLE QVariantMap credentials(const QString &path);
    // The camera log encoding found in the file ("S-Log3 / S-Gamut3.Cine"), or empty.
    Q_INVOKABLE QString logProfile(const QString &path) const;
    Q_INVOKABLE bool hasCaptions(const QString &path) const { return !captions(path).isEmpty(); }

signals:
    void changed();
    void captionsFound(const QString &path, int count);

private:
    void bump();
    mutable QMutex m_mutex;
    QHash<QString, QString> m_captions;
    QSet<QString> m_closedCaptions;
    QHash<QString, QVariantMap> m_credentials;
    QSet<QString> m_credentialsPending;
    QHash<QString, QStringList> m_channelNames;
    QHash<QString, QVector<mediameta::XmpMarker>> m_writtenMarkers;
    int m_revision = 0;
};
