#include "mediajobs.h"

#include "compositor.h"
#include "effects.h"
#include "facefind.h"
#include "mediainfo.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QThread>
#include <QUuid>
#include <cmath>

namespace {

// Names a cached file after what shapes it, so a changed setting or a
// changed source makes a new file and an old one is never shown by mistake.
QString cacheName(const QString &folder, const QString &source, const QString &settings, const QString &extension)
{
    const QFileInfo info(source);
    const QByteArray key = (source + QString::number(info.size()) + QString::number(info.lastModified().toMSecsSinceEpoch())
                            + "|" + settings).toUtf8();
    return Compositor::cacheDirectoryPath() + "/" + folder + "/"
           + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex().left(24)) + extension;
}

}

MediaJob MediaJob::stabilize(const QString &source, const Effect &warp)
{
    MediaJob job;
    job.kind = Stabilize;
    job.source = source;
    job.tripod = warp.param("result", 0) >= 0.5;
    // Premiere's 50% smoothness averages the camera path over about half a
    // second; vid.stab counts frames each side, so 50% is 15 of them.
    job.smoothing = job.tripod ? 0 : qBound(0, int(std::lround(warp.param("smoothness", 0) * 0.3)), 300);
    job.framing = qBound(0, int(warp.param("framing", 0)), 2);
    job.zoom = warp.param("scale", 0) - 100;
    job.analysis = cacheName("stabilize", source, QString("detect tripod=%1").arg(job.tripod), ".trf");
    job.output = cacheName("stabilize", source,
                           QString("transform %1 %2 %3 %4").arg(job.tripod).arg(job.smoothing).arg(job.framing).arg(job.zoom),
                           ".mp4");
    return job;
}

MediaJob MediaJob::opticalFlow(const QString &source, double factor, int fpsNum, int fpsDen)
{
    MediaJob job;
    job.kind = OpticalFlow;
    job.source = source;
    job.factor = factor;
    job.fpsNum = fpsNum;
    job.fpsDen = qMax(1, fpsDen);
    job.output = cacheName("opticalflow", source, QString("%1 %2/%3").arg(factor, 0, 'g', 10).arg(fpsNum).arg(fpsDen), ".mp4");
    return job;
}

namespace {

// One picture of `path` at `seconds`, fitted into width x height on black.
QImage stillAt(const QString &path, double seconds, int width, int height)
{
    QProcess ffmpeg;
    ffmpeg.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-ss", QString::number(seconds, 'f', 6), "-i", path,
                            "-frames:v", "1", "-vf",
                            QString("scale=%1:%2:force_original_aspect_ratio=decrease,pad=%1:%2:(ow-iw)/2:(oh-ih)/2,setsar=1")
                                .arg(width).arg(height),
                            "-f", "rawvideo", "-pix_fmt", "rgba", "-"});
    if (!ffmpeg.waitForFinished(60'000) || ffmpeg.exitCode() != 0)
        return {};
    const QByteArray bytes = ffmpeg.readAllStandardOutput();
    if (bytes.size() < qsizetype(width) * height * 4)
        return {};
    return QImage(reinterpret_cast<const uchar *>(bytes.constData()), width, height, width * 4, QImage::Format_RGBA8888).copy();
}

// `picture` moved by: scale `scale` about `from`, landing at `to`. Where the
// move uncovers the frame's edge, the same move zoomed in a little further
// fills it, so no black edges show (and no second copy of what moved).
QImage moved(const QImage &picture, double scale, QPointF from, QPointF to)
{
    QImage out(picture.size(), QImage::Format_RGBA8888);
    out.fill(Qt::black);
    QPainter p(&out);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    auto mapping = [&](double s) {
        QTransform t;
        t.translate(to.x(), to.y());
        t.scale(s, s);
        t.translate(-from.x(), -from.y());
        return t;
    };
    const QRectF frame(QPointF(0, 0), QSizeF(picture.size()));
    double cover = scale;
    for (int i = 0; i < 60 && !mapping(cover).mapRect(frame).contains(frame.adjusted(1, 1, -1, -1)); ++i)
        cover *= 1.03;
    if (cover != scale) {
        p.setTransform(mapping(cover));
        p.drawImage(0, 0, picture);
    }
    p.setTransform(mapping(scale));
    p.drawImage(0, 0, picture);
    return out;
}

// Morph Cut's face move: each in-between (made from the outgoing picture and
// the incoming one aligned to it) carried from the outgoing face's place and
// size to the incoming face's, smoothly, so the last is the incoming picture.
bool moveFaces(const MediaJob &job, const QString &in, const QString &out)
{
    QProcess decode;
    decode.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-i", in, "-f", "rawvideo", "-pix_fmt", "rgba", "-"});
    if (!decode.waitForFinished(300'000) || decode.exitCode() != 0)
        return false;
    const QByteArray frames = decode.readAllStandardOutput();
    const qsizetype frameBytes = qsizetype(job.width) * job.height * 4;
    const int count = int(frames.size() / frameBytes);
    if (count < 1)
        return false;
    QProcess encode;
    encode.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgba", "-s",
                            QString("%1x%2").arg(job.width).arg(job.height), "-r", QString::number(job.frames), "-i", "-",
                            "-an", "-c:v", "libx264", "-preset", "veryfast", "-crf", "12", "-g", "12", "-pix_fmt", "yuv420p",
                            "-f", "mp4", out});
    if (!encode.waitForStarted(10'000))
        return false;
    for (int k = 0; k < count; ++k) {
        const QImage frame(reinterpret_cast<const uchar *>(frames.constData() + k * frameBytes), job.width, job.height,
                           job.width * 4, QImage::Format_RGBA8888);
        const double t = count > 1 ? double(k) / (count - 1) : 1, eased = t * t * (3 - 2 * t);
        const QPointF from(job.faceAx, job.faceAy), to(job.faceAx + (job.faceBx - job.faceAx) * eased,
                                                       job.faceAy + (job.faceBy - job.faceAy) * eased);
        const QImage step = moved(frame, std::pow(job.faceScale, eased), from, to);
        encode.write(reinterpret_cast<const char *>(step.constBits()), frameBytes);
        if (!encode.waitForBytesWritten(30'000))
            return false;
    }
    encode.closeWriteChannel();
    return encode.waitForFinished(300'000) && encode.exitCode() == 0;
}

// The two stills of a Morph Cut, and with a face in both, the incoming one
// aligned to the outgoing face. False when the pictures can't be read.
bool prepareMorph(MediaJob &job, const QString &folder, const QString &tag)
{
    const QImage a = stillAt(job.source, job.fromSeconds, job.width, job.height);
    const QImage b = stillAt(job.incoming, job.toSeconds, job.width, job.height);
    if (a.isNull() || b.isNull())
        return false;
    job.stillA = QDir(folder).filePath("." + tag + "-a.png");
    job.stillB = QDir(folder).filePath("." + tag + "-b.png");
    const QVector<QRectF> facesA = facefind::faces(a), facesB = facefind::faces(b);
    QImage incoming = b;
    if (!facesA.isEmpty() && !facesB.isEmpty()) {
        // The largest face on each side (the speaker in an interview).
        const QRectF fa = facesA.first(), fb = facesB.first();
        const QPointF ca(fa.center().x() * job.width, fa.center().y() * job.height);
        const QPointF cb(fb.center().x() * job.width, fb.center().y() * job.height);
        const double scale = std::sqrt((fb.width() * fb.height()) / std::max(1e-9, fa.width() * fa.height()));
        // A plausible jump cut: the same face, not far apart or resized much.
        if (scale > 0.6 && scale < 1.6 && std::hypot(cb.x() - ca.x(), cb.y() - ca.y()) < 0.35 * std::max(job.width, job.height)) {
            job.faceAligned = true;
            job.faceScale = scale;
            job.faceAx = ca.x();
            job.faceAy = ca.y();
            job.faceBx = cb.x();
            job.faceBy = cb.y();
            incoming = moved(b, 1 / scale, cb, ca);
        }
    }
    return a.save(job.stillA) && incoming.save(job.stillB);
}

} // namespace

MediaJob MediaJob::morphCut(const QString &from, double fromSeconds, const QString &to, double toSeconds, int frames,
                            int width, int height)
{
    MediaJob job;
    job.kind = MorphCut;
    job.source = from;
    job.incoming = to;
    job.fromSeconds = fromSeconds;
    job.toSeconds = toSeconds;
    job.frames = qMax(1, frames);
    job.width = qMax(2, width & ~1);
    job.height = qMax(2, height & ~1);
    const QFileInfo other(to);
    job.output = cacheName("morphcut", from,
                           QString("faces %1 %2 %3 %4 %5 %6 %7x%8").arg(fromSeconds, 0, 'f', 6).arg(to).arg(other.size())
                               .arg(other.lastModified().toMSecsSinceEpoch()).arg(toSeconds, 0, 'f', 6).arg(job.frames)
                               .arg(job.width).arg(job.height),
                           ".mp4");
    return job;
}

QString MediaJob::label() const
{
    const QString name = QFileInfo(source).fileName();
    if (kind == MorphCut)
        return QCoreApplication::translate("MediaJobs", "Morph Cut: %1 to %2").arg(name, QFileInfo(incoming).fileName());
    return kind == Stabilize ? QCoreApplication::translate("MediaJobs", "Warp Stabilizer: %1").arg(name)
                             : QCoreApplication::translate("MediaJobs", "Optical Flow: %1").arg(name);
}

QStringList MediaJob::arguments(int step, const QString &target) const
{
    QStringList common{"-hide_banner", "-loglevel", "error", "-y", "-progress", "pipe:1", "-nostats", "-i", source, "-map", "0:v:0"};
    // A near-lossless intermediate keeps a frame index every 12 frames so
    // scrubbing it stays quick.
    const QStringList encode{"-an", "-c:v", "libx264", "-preset", "veryfast", "-crf", "12", "-g", "12",
                             "-pix_fmt", deep ? "yuv420p10le" : "yuv420p", "-f", "mp4", target};
    if (kind == MorphCut) {
        // The two pictures either side of the cut, fitted to the frame,
        // then motion-compensated in-betweens: the incoming picture is
        // repeated so minterpolate has a frame past the step it fills.
        const QString fit = QString("trim=end_frame=1,setpts=PTS-STARTPTS,scale=%1:%2:force_original_aspect_ratio=decrease,"
                                    "pad=%1:%2:(ow-iw)/2:(oh-ih)/2,setsar=1,format=yuv420p").arg(width).arg(height);
        // With stills ready (runNow() makes them), those are the inputs.
        const QStringList inputs = !stillA.isEmpty() && !stillB.isEmpty()
                                       ? QStringList{"-i", stillA, "-i", stillB}
                                       : QStringList{"-ss", QString::number(fromSeconds, 'f', 6), "-i", source,
                                                     "-ss", QString::number(toSeconds, 'f', 6), "-i", incoming};
        return QStringList{"-hide_banner", "-loglevel", "error", "-y", "-progress", "pipe:1", "-nostats"} + inputs + QStringList{
                           "-filter_complex",
                           QString("[0:v]%1[a];[1:v]%1,tpad=stop=2:stop_mode=clone[b];[a][b]concat=n=2:v=1,settb=1,setpts=N,"
                                   "minterpolate=fps=%2:mi_mode=mci:mc_mode=aobmc:me_mode=bidir:vsbmc=1,"
                                   "trim=end_frame=%3,setpts=PTS-STARTPTS[out]").arg(fit).arg(frames).arg(frames + 1),
                           "-map", "[out]", "-fps_mode", "passthrough", "-an", "-c:v", "libx264", "-preset", "veryfast",
                           "-crf", "12", "-g", "12", "-pix_fmt", "yuv420p", "-f", "mp4", target};
    }
    if (kind == OpticalFlow)
        return common + QStringList{"-vf", QString("setpts=(PTS-STARTPTS)/%1,minterpolate=fps=%2/%3:mi_mode=mci:mc_mode=aobmc:me_mode=bidir:vsbmc=1")
                                               .arg(factor, 0, 'g', 10).arg(fpsNum).arg(fpsDen)}
                      + encode;
    if (step == 0)
        return common + QStringList{"-vf", QString("vidstabdetect=shakiness=5:accuracy=15:tripod=%1:result=%2")
                                               .arg(tripod ? 1 : 0).arg(QFileInfo(target).fileName()),
                                    "-f", "null", "-"};
    // Stabilize Only leaves the moving edges black; Crop, Auto-scale zooms
    // just enough to hide them; Synthesize Edges fills them from the frames
    // before, which is what vid.stab's "keep" does.
    return common + QStringList{"-vf", QString("vidstabtransform=input=%1:smoothing=%2:tripod=%3:optzoom=%4:zoom=%5:crop=%6:interpol=bicubic")
                                           .arg(QFileInfo(analysis).fileName()).arg(smoothing).arg(tripod ? 1 : 0)
                                           .arg(framing == 1 ? 1 : 0).arg(zoom, 0, 'f', 2).arg(framing == 2 ? "keep" : "black")}
                  + encode;
}

bool MediaJobs::runNow(const MediaJob &request, const std::function<bool(double)> &progress, QString *error)
{
    MediaJob job = request;
    auto fail = [error](const QString &text) {
        if (error)
            *error = text;
        return false;
    };
    if (QFileInfo::exists(job.output))
        return true;
    const QString folder = QFileInfo(job.output).absolutePath();
    QDir().mkpath(folder);
    const MediaInfo info = MediaInfo::probe(job.source);
    const qint64 sourceUs = info.durationUs;
    job.deep = info.bitDepth > 8;
    const qint64 expectedUs = job.kind == MediaJob::OpticalFlow ? qint64(sourceUs / qMax(1e-6, job.factor))
                            : job.kind == MediaJob::MorphCut ? 1'000'000 : sourceUs;
    // Unique partial names, so the app and an export can make the same file
    // at once without writing over each other.
    const QString tag = QUuid::createUuid().toString(QUuid::Id128).left(12);
    // Morph Cut: its two pictures as stills first, aligned on a face.
    if (job.kind == MediaJob::MorphCut && !prepareMorph(job, folder, tag))
        return fail(QCoreApplication::translate("MediaJobs", "Couldn't read the frames either side of the cut."));
    const auto removeStills = [&job] {
        if (!job.stillA.isEmpty())
            QFile::remove(job.stillA);
        if (!job.stillB.isEmpty())
            QFile::remove(job.stillB);
    };
    const auto finishedStills = qScopeGuard(removeStills);
    for (int step = 0; step < job.steps(); ++step) {
        const bool analysis = job.kind == MediaJob::Stabilize && step == 0;
        const QString final = analysis ? job.analysis : job.output;
        if (analysis && QFileInfo::exists(job.analysis))
            continue;
        QString partial = final + "." + tag + (analysis ? ".partial.trf" : ".partial.mp4");
        QProcess ffmpeg;
        ffmpeg.setWorkingDirectory(folder);
        ffmpeg.setProcessChannelMode(QProcess::SeparateChannels);
        ffmpeg.start("ffmpeg", job.arguments(step, partial));
        if (!ffmpeg.waitForStarted(10'000))
            return fail(QCoreApplication::translate("MediaJobs", "Couldn't start ffmpeg: %1").arg(ffmpeg.errorString()));
        static const QRegularExpression time("out_time_us=(\\d+)");
        while (ffmpeg.state() != QProcess::NotRunning) {
            ffmpeg.waitForReadyRead(200);
            const QString output = QString::fromUtf8(ffmpeg.readAllStandardOutput());
            double fraction = -1;
            for (auto it = time.globalMatch(output); it.hasNext();)
                fraction = qBound(0.0, it.next().captured(1).toDouble() / qMax<qint64>(1, expectedUs), 1.0);
            if (!progress(fraction < 0 ? -1 : (step + fraction) / job.steps())) {
                ffmpeg.kill();
                ffmpeg.waitForFinished(5'000);
                QFile::remove(partial);
                return fail(QCoreApplication::translate("MediaJobs", "Canceled."));
            }
        }
        if (ffmpeg.exitStatus() != QProcess::NormalExit || ffmpeg.exitCode() != 0) {
            QFile::remove(partial);
            const QString log = QString::fromUtf8(ffmpeg.readAllStandardError()).trimmed().right(300);
            return fail(log.isEmpty() ? QCoreApplication::translate("MediaJobs", "ffmpeg failed.") : log);
        }
        if (job.kind == MediaJob::MorphCut && job.faceAligned) {
            // The in-betweens were made face on face; now the faces move.
            const QString moving = final + "." + tag + ".faces.mp4";
            const bool ok = moveFaces(job, partial, moving);
            QFile::remove(partial);
            if (!ok) {
                QFile::remove(moving);
                return fail(QCoreApplication::translate("MediaJobs", "Couldn't move the faces between the frames."));
            }
            partial = moving;
        }
        QFile::remove(final);
        if (!QFile::rename(partial, final)) {
            QFile::remove(partial);
            if (!QFileInfo::exists(final))
                return fail(QCoreApplication::translate("MediaJobs", "Couldn't move %1 into the cache.").arg(QFileInfo(final).fileName()));
        }
    }
    return true;
}

MediaJobs::MediaJobs()
{
    m_thread = std::thread([this] { work(); });
}

MediaJobs *MediaJobs::instance()
{
    static MediaJobs *jobs = [] {
        auto *created = new MediaJobs;
        // Signals reach QML on the main thread, whichever thread asked first.
        if (QCoreApplication *app = QCoreApplication::instance()) {
            created->moveToThread(app->thread());
            qAddPostRoutine([] { MediaJobs::instance()->shutdown(); });
        }
        return created;
    }();
    return jobs;
}

void MediaJobs::shutdown()
{
    {
        std::lock_guard lock(m_mutex);
        if (m_quit)
            return;
        m_quit = true;
        m_queue.clear();
    }
    m_cancel = true;
    m_wake.notify_all();
    if (m_thread.joinable())
        m_thread.join();
}

void MediaJobs::notify()
{
    QMetaObject::invokeMethod(this, [this] { emit changed(); }, Qt::QueuedConnection);
}

void MediaJobs::request(const MediaJob &job)
{
    if (job.output.isEmpty() || QFileInfo::exists(job.output))
        return;
    {
        std::lock_guard lock(m_mutex);
        if (m_quit || m_skip.contains(job.output) || (m_hasRunning && m_running.output == job.output))
            return;
        for (const MediaJob &queued : std::as_const(m_queue))
            if (queued.output == job.output)
                return;
        m_queue.append(job);
    }
    m_wake.notify_all();
    notify();
}

int MediaJobs::state(const QString &output, double *progress) const
{
    std::lock_guard lock(m_mutex);
    if (m_hasRunning && m_running.output == output) {
        if (progress)
            *progress = m_progress;
        return m_step;
    }
    for (const MediaJob &queued : m_queue)
        if (queued.output == output)
            return 0;
    return -1;
}

bool MediaJobs::busy() const
{
    std::lock_guard lock(m_mutex);
    return m_hasRunning || !m_queue.isEmpty();
}

double MediaJobs::progress() const
{
    std::lock_guard lock(m_mutex);
    return m_progress;
}

QString MediaJobs::current() const
{
    std::lock_guard lock(m_mutex);
    if (!m_hasRunning)
        return {};
    if (m_running.kind == MediaJob::Stabilize)
        return m_running.label() + " · "
               + (m_step <= 1 ? tr("Analyzing in background (step 1 of 2)") : tr("Stabilizing (step 2 of 2)"));
    return m_running.label();
}

int MediaJobs::queued() const
{
    std::lock_guard lock(m_mutex);
    return m_queue.size();
}

void MediaJobs::cancelAll()
{
    {
        // Stopped renders stay stopped until the next launch, rather than
        // the monitors asking for them again on the next frame.
        std::lock_guard lock(m_mutex);
        for (const MediaJob &job : std::as_const(m_queue))
            m_skip.insert(job.output);
        if (m_hasRunning)
            m_skip.insert(m_running.output);
        m_queue.clear();
    }
    m_cancel = true;
    notify();
}

void MediaJobs::work()
{
    std::unique_lock lock(m_mutex);
    while (true) {
        m_wake.wait(lock, [this] { return m_quit || !m_queue.isEmpty(); });
        if (m_quit)
            return;
        m_running = m_queue.takeFirst();
        m_hasRunning = true;
        m_step = 1;
        m_progress = 0;
        m_cancel = false;
        const MediaJob job = m_running;
        lock.unlock();
        notify();
        QString error;
        double last = 0;
        const bool ok = runNow(job, [&](double overall) {
            if (overall >= 0) {
                std::lock_guard inner(m_mutex);
                m_step = qMin(job.steps(), int(overall * job.steps()) + 1);
                m_progress = overall;
            }
            if (std::abs(overall - last) > 0.005) {
                last = overall;
                notify();
            }
            return !m_cancel.load();
        }, &error);
        lock.lock();
        m_hasRunning = false;
        m_step = 0;
        m_progress = 0;
        const QString output = job.output;
        const bool canceled = m_cancel.load();
        if (!ok)
            m_skip.insert(output); // a failure would only fail again
        lock.unlock();
        QMetaObject::invokeMethod(this, [this, ok, canceled, output, error, label = job.label()] {
            emit changed();
            if (ok)
                emit finished(output);
            else if (!canceled)
                emit message(tr("%1 failed: %2").arg(label, error));
        }, Qt::QueuedConnection);
        lock.lock();
    }
}
