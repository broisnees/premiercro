#pragma once

#include <QHash>
#include <QObject>
#include <QImage>
#include <QProcess>
#include <QStringList>

// Builds low-resolution proxies (H.264, all-intra friendly GOP) one at a
// time with ffmpeg, into the media cache. The program monitor plays them
// when Toggle Proxies is on; export always reads the originals.
class ProxyManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(int queued READ queued NOTIFY changed)

public:
    explicit ProxyManager(QObject *parent = nullptr);
    ~ProxyManager() override;

    int revision() const { return m_revision; }
    bool busy() const { return m_process.state() != QProcess::NotRunning; }
    QString current() const { return m_current; }
    double progress() const { return m_progress; }
    int queued() const { return m_queue.size(); }
    void setHeight(int height) { m_height = qBound(180, height, 1080); }
    // Ingest settings: "h264" (small, fast to make) or "prores" (ProRes 422
    // Proxy: bigger files, lighter to decode).
    void setCodec(const QString &codec) { m_codec = codec == "prores" ? codec : QStringLiteral("h264"); }
    // Burn "PROXY" into the corner of new proxies, so a render made from
    // them can't pass for the real thing.
    void setWatermark(bool on) { m_watermark = on; }
    bool watermark() const { return m_watermark; }
    // The picture laid over each proxy, for a proxy `height` lines tall.
    static QImage watermarkImage(int height);
    // Attach Proxies: use a proxy made elsewhere for `path`.
    Q_INVOKABLE bool attach(const QString &path, const QString &proxyFile);

    Q_INVOKABLE void create(const QStringList &paths);
    Q_INVOKABLE void cancelAll();
    Q_INVOKABLE QString status(const QString &path) const; // none, queued, encoding, ready
    Q_INVOKABLE QString proxyFile(const QString &path) const; // the attached proxy, or ""
    Q_INVOKABLE bool remove(const QString &path);

signals:
    void changed();
    void message(const QString &text);

private:
    void next();
    void finished(int code, QProcess::ExitStatus status);

    QProcess m_process;
    QStringList m_queue;
    QString m_current;
    QString m_partial;
    double m_progress = 0;
    qint64 m_durationUs = 0;
    int m_height = 540;
    QString m_codec = "h264";
    bool m_watermark = false;
    int m_revision = 0;
};
