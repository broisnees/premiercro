#include "proxymanager.h"
#include "ffmpeg.h"

#include "compositor.h"
#include "mediainfo.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QRegularExpression>

ProxyManager::ProxyManager(QObject *parent)
    : QObject(parent)
{
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    connect(&m_process, &QProcess::finished, this, &ProxyManager::finished);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            emit message(tr("Couldn't start ffmpeg to build proxies."));
            m_queue.clear();
            m_current.clear();
            ++m_revision;
            emit changed();
        }
    });
    connect(&m_process, &QProcess::readyReadStandardOutput, this, [this] {
        // ffmpeg -progress prints key=value lines; out_time_us is where it is.
        const QString output = QString::fromUtf8(m_process.readAllStandardOutput());
        static const QRegularExpression time("out_time_us=(\\d+)");
        auto it = time.globalMatch(output);
        qint64 us = -1;
        while (it.hasNext())
            us = it.next().captured(1).toLongLong();
        if (us >= 0 && m_durationUs > 0) {
            m_progress = qBound(0.0, double(us) / m_durationUs, 1.0);
            emit changed();
        }
    });
}

ProxyManager::~ProxyManager()
{
    cancelAll();
}

QString ProxyManager::status(const QString &path) const
{
    if (path == m_current)
        return QStringLiteral("encoding");
    if (m_queue.contains(path))
        return QStringLiteral("queued");
    return QFileInfo::exists(Compositor::proxyPathFor(path)) ? QStringLiteral("ready") : QStringLiteral("none");
}

QString ProxyManager::proxyFile(const QString &path) const
{
    const QString file = Compositor::proxyPathFor(path);
    return QFileInfo::exists(file) ? file : QString();
}

void ProxyManager::create(const QStringList &paths)
{
    for (const QString &path : paths) {
        const MediaInfo info = MediaInfo::probe(path);
        if (!info.valid || !info.hasVideo || info.isStill || status(path) != "none")
            continue;
        m_queue.append(path);
    }
    ++m_revision;
    emit changed();
    if (!busy())
        next();
}

void ProxyManager::cancelAll()
{
    m_queue.clear();
    if (busy()) {
        m_process.kill();
        m_process.waitForFinished(3000);
    }
    if (!m_partial.isEmpty())
        QFile::remove(m_partial);
    m_current.clear();
    m_partial.clear();
    ++m_revision;
    emit changed();
}

bool ProxyManager::remove(const QString &path)
{
    const bool removed = QFile::remove(Compositor::proxyPathFor(path));
    ++m_revision;
    emit changed();
    return removed;
}

void ProxyManager::next()
{
    if (m_queue.isEmpty()) {
        m_current.clear();
        ++m_revision;
        emit changed();
        return;
    }
    m_current = m_queue.takeFirst();
    m_progress = 0;
    m_durationUs = MediaInfo::probe(m_current).durationUs;
    const QString target = Compositor::proxyPathFor(m_current);
    QDir().mkpath(QFileInfo(target).absolutePath());
    m_partial = target + ".partial.mp4";
    QStringList picture{"-i", m_current, "-map", "0:v:0", "-map", "0:a?", "-vf", QString("scale=-2:%1").arg(m_height)};
    if (m_watermark) {
        // The mark is a PNG made here (no font setup needed in ffmpeg),
        // laid in the bottom-right corner of every frame.
        const QString mark = QDir(Compositor::cacheDirectoryPath()).filePath(QString("proxy-watermark-%1.png").arg(m_height));
        QDir().mkpath(QFileInfo(mark).absolutePath());
        if (QFileInfo::exists(mark) || watermarkImage(m_height).save(mark))
            picture = {"-i", m_current, "-i", mark, "-filter_complex",
                       QString("[0:v:0]scale=-2:%1[v];[v][1:v]overlay=W-w-%2:H-h-%2[p]").arg(m_height).arg(m_height / 30),
                       "-map", "[p]", "-map", "0:a?"};
    }
    m_process.start("ffmpeg", QStringList{"-hide_banner", "-loglevel", "error", "-y", "-progress", "pipe:1", "-nostats"}
                              + picture
                              + (m_codec == "prores"
                                     ? ff::proresArguments("proxy", "yuv422p10le") + QStringList{"-c:a", "pcm_s16le", "-f", "mov", m_partial}
                                     : QStringList{"-c:v", "libx264", "-preset", "veryfast", "-crf", "23", "-g", "12",
                                                   "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "128k",
                                                   "-movflags", "+faststart", m_partial}));
    ++m_revision;
    emit changed();
}

bool ProxyManager::attach(const QString &path, const QString &proxyFile)
{
    const MediaInfo proxy = MediaInfo::probe(proxyFile);
    if (!proxy.valid || !proxy.hasVideo) {
        emit message(tr("%1 isn't a video file that can stand in as a proxy.").arg(QFileInfo(proxyFile).fileName()));
        return false;
    }
    const MediaInfo original = MediaInfo::probe(path);
    if (original.valid && std::abs(original.durationUs - proxy.durationUs) > 1'000'000)
        emit message(tr("%1 and its proxy differ in length; edits may not line up.").arg(original.name));
    const QString target = Compositor::proxyPathFor(path);
    QDir().mkpath(QFileInfo(target).absolutePath());
    QFile::remove(target);
    // A link keeps the proxy where it is; a copy where links aren't possible.
    if (!QFile::link(proxyFile, target) && !QFile::copy(proxyFile, target)) {
        emit message(tr("Couldn't attach %1.").arg(QFileInfo(proxyFile).fileName()));
        return false;
    }
    ++m_revision;
    emit changed();
    emit message(tr("Attached %1 as the proxy for %2.").arg(QFileInfo(proxyFile).fileName(), QFileInfo(path).fileName()));
    return true;
}

void ProxyManager::finished(int code, QProcess::ExitStatus status)
{
    const QString target = Compositor::proxyPathFor(m_current);
    if (code == 0 && status == QProcess::NormalExit && !m_current.isEmpty()) {
        QFile::remove(target);
        if (!QFile::rename(m_partial, target))
            emit message(tr("Couldn't move the proxy for %1 into the cache.").arg(QFileInfo(m_current).fileName()));
    } else if (!m_current.isEmpty()) {
        QFile::remove(m_partial);
        if (status == QProcess::NormalExit)
            emit message(tr("Proxy for %1 failed: %2").arg(QFileInfo(m_current).fileName(),
                                                             QString::fromUtf8(m_process.readAllStandardError()).trimmed().right(200)));
    }
    m_partial.clear();
    next();
}

QImage ProxyManager::watermarkImage(int height)
{
    const int h = qMax(24, height / 9);
    QFont font;
    font.setBold(true);
    font.setPixelSize(h * 6 / 10);
    font.setLetterSpacing(QFont::PercentageSpacing, 110);
    const int w = QFontMetrics(font).horizontalAdvance(QStringLiteral("PROXY")) + h;
    QImage image(w, h, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 140));
    painter.drawRoundedRect(QRectF(image.rect()), h / 6.0, h / 6.0);
    painter.setFont(font);
    painter.setPen(QColor(255, 255, 255, 220));
    painter.drawText(image.rect(), Qt::AlignCenter, QStringLiteral("PROXY"));
    return image;
}
