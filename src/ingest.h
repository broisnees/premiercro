#pragma once

#include <QObject>
#include <QProcess>
#include <QStringList>

// Project Settings > Ingest Settings: what happens to files as they are
// imported. Copy puts each file in the destination folder, Transcode
// re-encodes it there with ffmpeg (ProRes, DNxHR or H.264 at full size);
// either way the project is relinked to the new file once it is complete,
// so editing can start on the original straight away. Proxies are handed to
// the ProxyManager. One file at a time, in the background.
class Ingest : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(int queued READ queued NOTIFY changed)

public:
    explicit Ingest(QObject *parent = nullptr);
    ~Ingest() override;

    bool busy() const { return !m_current.isEmpty(); }
    QString current() const { return m_current; }
    double progress() const { return m_progress; }
    int queued() const { return int(m_queue.size()); }

    // mode: "copy" or "transcode"; preset: prores422, proresLt, dnxhr, h264.
    Q_INVOKABLE void add(const QStringList &paths, const QString &mode, const QString &folder, const QString &preset);
    Q_INVOKABLE void cancelAll();
    // The file a transcode of `path` with `preset` writes, in `folder`.
    static QString targetFor(const QString &path, const QString &folder, const QString &mode, const QString &preset);
    static QStringList ffmpegArguments(const QString &input, const QString &output, const QString &preset);

signals:
    void changed();
    void message(const QString &text);
    // A file is in its new place; the project should use it from now on.
    void ingested(const QString &from, const QString &to);

private:
    struct Job {
        QString path, mode, folder, preset;
    };
    void next();
    void finish(bool ok, const QString &error = {});

    QList<Job> m_queue;
    Job m_job;
    QString m_current;
    QString m_partial;
    double m_progress = 0;
    qint64 m_durationUs = 0;
    QProcess m_process;
};
