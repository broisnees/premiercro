#include "ingest.h"

#include "ffmpeg.h"
#include "mediainfo.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QThread>
#include <atomic>

namespace {
std::atomic<bool> g_cancelCopy{false};
}

Ingest::Ingest(QObject *parent)
    : QObject(parent)
{
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (m_job.mode != "transcode")
            return;
        finish(code == 0 && status == QProcess::NormalExit, QString::fromLocal8Bit(m_process.readAllStandardError()).trimmed());
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && m_job.mode == "transcode")
            finish(false, tr("ffmpeg isn't installed"));
    });
    // ffmpeg -progress: out_time_us=... lines.
    connect(&m_process, &QProcess::readyReadStandardOutput, this, [this] {
        while (m_process.canReadLine()) {
            const QByteArray line = m_process.readLine().trimmed();
            if (line.startsWith("out_time_us=") && m_durationUs > 0) {
                m_progress = qBound(0.0, line.mid(12).toDouble() / double(m_durationUs), 1.0);
                emit changed();
            }
        }
    });
}

Ingest::~Ingest()
{
    cancelAll();
}

QString Ingest::targetFor(const QString &path, const QString &folder, const QString &mode, const QString &preset)
{
    const QFileInfo info(path);
    if (mode != "transcode")
        return QDir(folder).filePath(info.fileName());
    const QString suffix = preset == "h264" ? "mp4" : preset == "dnxhr" ? "mxf" : "mov";
    return QDir(folder).filePath(info.completeBaseName() + "." + suffix);
}

QStringList Ingest::ffmpegArguments(const QString &input, const QString &output, const QString &preset)
{
    QStringList args{"-hide_banner", "-loglevel", "error", "-y", "-progress", "pipe:1", "-nostats", "-i", input,
                     "-map", "0:v:0?", "-map", "0:a?", "-map_metadata", "0"};
    if (preset == "h264")
        args += {"-c:v", "libx264", "-preset", "medium", "-crf", "16", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "320k",
                 "-movflags", "+faststart", "-f", "mp4"};
    else if (preset == "dnxhr")
        args += {"-c:v", "dnxhd", "-profile:v", "dnxhr_hq", "-pix_fmt", "yuv422p", "-c:a", "pcm_s24le", "-f", "mxf"};
    else if (preset == "proresLt")
        args += ff::proresArguments("lt", "yuv422p10le") + QStringList{"-c:a", "pcm_s24le", "-f", "mov"};
    else
        args += ff::proresArguments("standard", "yuv422p10le") + QStringList{"-c:a", "pcm_s24le", "-f", "mov"};
    args += output;
    return args;
}

void Ingest::add(const QStringList &paths, const QString &mode, const QString &folder, const QString &preset)
{
    for (const QString &path : paths) {
        const QFileInfo info(path);
        if (!info.isFile())
            continue;
        // Already where it should be: nothing to copy.
        if (mode == "copy" && QDir(folder).absolutePath() == info.absolutePath())
            continue;
        m_queue.append({path, mode, folder, preset});
    }
    emit changed();
    if (m_current.isEmpty())
        next();
}

void Ingest::cancelAll()
{
    m_queue.clear();
    g_cancelCopy = true;
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(3000);
    }
}

void Ingest::next()
{
    if (m_queue.isEmpty()) {
        m_current.clear();
        emit changed();
        return;
    }
    m_job = m_queue.takeFirst();
    m_current = m_job.path;
    m_progress = 0;
    const QString target = targetFor(m_job.path, m_job.folder, m_job.mode, m_job.preset);
    if (!QDir().mkpath(m_job.folder)) {
        finish(false, tr("couldn't create %1").arg(m_job.folder));
        return;
    }
    // A file of that name already there: the same size is taken as the
    // same file (ingested before); otherwise a number is added.
    QString destination = target;
    if (m_job.mode == "copy" && QFileInfo(destination).size() == QFileInfo(m_job.path).size()) {
        emit changed();
        m_partial.clear();
        emit ingested(m_job.path, destination);
        next();
        return;
    }
    for (int i = 2; QFileInfo::exists(destination); ++i)
        destination = QDir(m_job.folder).filePath(QString("%1 %2.%3").arg(QFileInfo(target).completeBaseName()).arg(i).arg(QFileInfo(target).suffix()));
    m_partial = destination + ".partial";
    emit changed();

    if (m_job.mode == "transcode") {
        m_durationUs = MediaInfo::probe(m_job.path).durationUs;
        m_process.start("ffmpeg", ffmpegArguments(m_job.path, m_partial, m_job.preset));
        return;
    }
    // Copy in chunks on a thread, reporting progress back here.
    g_cancelCopy = false;
    QPointer<Ingest> self(this);
    const QString from = m_job.path, partial = m_partial;
    QThread *thread = QThread::create([self, from, partial] {
        QFile in(from), out(partial);
        bool ok = in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly);
        const qint64 total = qMax<qint64>(1, in.size());
        qint64 done = 0;
        QByteArray buffer(8 << 20, Qt::Uninitialized);
        while (ok && !in.atEnd()) {
            if (g_cancelCopy) {
                ok = false;
                break;
            }
            const qint64 n = in.read(buffer.data(), buffer.size());
            ok = n >= 0 && out.write(buffer.constData(), n) == n;
            done += qMax<qint64>(0, n);
            const double progress = double(done) / double(total);
            QMetaObject::invokeMethod(self, [self, progress] {
                if (self) {
                    self->m_progress = progress;
                    emit self->changed();
                }
            }, Qt::QueuedConnection);
        }
        out.close();
        QMetaObject::invokeMethod(self, [self, ok] { if (self) self->finish(ok, ok ? QString() : tr("the copy failed")); },
                                  Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void Ingest::finish(bool ok, const QString &error)
{
    const QString partial = m_partial;
    m_partial.clear();
    if (partial.isEmpty()) {
        next();
        return;
    }
    const QString destination = partial.chopped(QStringLiteral(".partial").size());
    if (ok && QFile::rename(partial, destination)) {
        emit message(tr("Ingested %1").arg(QFileInfo(destination).fileName()));
        emit ingested(m_job.path, destination);
    } else {
        QFile::remove(partial);
        emit message(tr("Couldn't ingest %1: %2").arg(QFileInfo(m_job.path).fileName(), error.isEmpty() ? tr("stopped") : error.section('\n', 0, 0)));
    }
    next();
}
