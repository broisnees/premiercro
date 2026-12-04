#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QPainter>
#include <QProcess>
#include <QAudioDevice>
#include <QElapsedTimer>
#include <QMediaDevices>
#include <QSemaphore>
#include <QSignalSpy>
#include <optional>
#include <QThreadPool>
#include <QImageWriter>
#include <QtEndian>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <QVector3D>
#include <atomic>
#include <cstdlib>
#include <new>

#include "audioautotag.h"
#include "keyedlistmodel.h"
#include "audiopreview.h"
#include "audiodecoder.h"
#include "conform.h"
#include "captionimport.h"
#include "audiofeed.h"
#include "audiotap.h"
#include "audiofx.h"
#include "audiorack.h"
#include "audioprocess.h"
#include "audiopresets.h"
#include "colorlut.h"
#include "previewcache.h"
#include "clipops.h"
#include "programview.h"
#include "proxymanager.h"
#include "scopes.h"
#include "colormatch.h"
#include "facefind.h"
#include "compositor.h"
#include "mediaviews.h"
#include "spectrogram.h"
#include "exporter.h"
#include "fx_reframe.h"
#include "captionexport.h"
#include "avidexport.h"
#include "p2export.h"
#include "mediainfo.h"
#include "mediajobs.h"
#include "gpurenderer.h"
#include "gpuguard.h"
#include "interchange.h"
#include "maskshape.h"
#include "objectmask.h"
#include "bgremove.h"
#include "matte.h"
#include "inpaint.h"
#include "imageedit.h"
#include "generators.h"
#include "shapelayer.h"
#include "behaviors.h"
#include "trimcursors.h"
#include <QQuickItem>
#include "motionblur.h"
#include "expressions.h"
#include "curves.h"
#include "motiontools.h"
#include "motiontrack.h"
#include "mediapool.h"
#include "imageseq.h"
#include "psd.h"
#include "presetlibrary.h"
#include "rawsdk.h"
#include "project.h"
#include "assetlibrary.h"
#include "production.h"
#include "reviewnotes.h"
#include "teammerge.h"
#include "teamproject.h"
#include "theme.h"
#include "timeline.h"
#include "transcriber.h"
#include "agentjobs.h"
#include "captionanim.h"
#include "commandregistry.h"
#include "silence.h"
#include "transcriptedit.h"
#include "session.h"
#include "remix.h"
#include "screenfx.h"
#include "screentools.h"
#include "recorder.h"
#include "mediameta.h"
#include "timelinestate.h"
#include "transitions.h"
#include "translator.h"
#include "keymap.h"
#include "settings.h"
#include "videodecoder.h"
#include "voiceover.h"
#include "audioout.h"

namespace {

// A stand-in for a probed file, so edit tests need no media on disk.
MediaInfo fakeMedia(const QString &path, qint64 seconds, bool video = true, bool audio = true)
{
    MediaInfo info;
    info.path = path;
    info.name = path;
    info.valid = true;
    info.durationUs = seconds * 1'000'000;
    info.hasVideo = video;
    info.width = 1920;
    info.height = 1080;
    info.fpsNum = 30;
    info.fpsDen = 1;
    info.hasAudio = audio;
    info.sampleRate = 48000;
    info.channels = 2;
    return info;
}

SequenceSet single(const TimelineState &state)
{
    SequenceSet set;
    set.root = 0;
    set.sequences.insert(0, state);
    return set;
}

const Clip *onTrack(const TimelineState &state, int track, qint64 frame)
{
    return state.clipAt(track, frame);
}

bool ffmpeg(const QStringList &arguments)
{
    QProcess process;
    process.start("ffmpeg", QStringList{"-hide_banner", "-loglevel", "error", "-y"} + arguments);
    return process.waitForFinished(60'000) && process.exitCode() == 0;
}

}


#ifdef Q_OS_UNIX
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <thread>

// A small FTP server on a thread of its own, enough for curl's uploads
// (USER, PASS, PWD, CWD, MKD, EPSV, TYPE, STOR), keeping what it's sent.
class TinyFtp {
public:
    TinyFtp()
    {
        m_control = listener(&m_port);
        m_thread = std::thread([this] {
            while (!m_stop) {
                const int c = accept(m_control, 2000);
                if (c >= 0) {
                    session(c);
                    ::close(c);
                }
            }
        });
    }
    ~TinyFtp()
    {
        m_stop = true;
        m_thread.join();
        ::close(m_control);
    }
    int port() const { return m_port; }
    QMap<QString, QByteArray> files() const { QMutexLocker l(&m_lock); return m_files; }
    QString login() const { QMutexLocker l(&m_lock); return m_login; }

private:
    static int listener(int *port)
    {
        const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof a;
        if (::bind(fd, reinterpret_cast<sockaddr *>(&a), size) != 0 || ::listen(fd, 4) != 0)
            return -1;
        ::getsockname(fd, reinterpret_cast<sockaddr *>(&a), &size);
        *port = ntohs(a.sin_port);
        return fd;
    }
    static bool wait(int fd, int ms)
    {
        pollfd p{fd, POLLIN, 0};
        return ::poll(&p, 1, ms) > 0;
    }
    int accept(int fd, int ms) { return fd >= 0 && wait(fd, ms) ? ::accept(fd, nullptr, nullptr) : -1; }
    void session(int c)
    {
        auto say = [c](const QString &line) { const QByteArray b = (line + "\r\n").toUtf8(); (void)!::write(c, b.data(), b.size()); };
        say("220 ready");
        QString cwd = "/", user;
        int passive = -1;
        QByteArray buffer;
        char chunk[4096];
        while (!m_stop) {
            int nl;
            while ((nl = buffer.indexOf('\n')) < 0) {
                if (!wait(c, 5000))
                    return;
                const ssize_t n = ::read(c, chunk, sizeof chunk);
                if (n <= 0)
                    return;
                buffer.append(chunk, n);
            }
            const QString line = QString::fromUtf8(buffer.left(nl)).trimmed();
            buffer.remove(0, nl + 1);
            const QString cmd = line.section(' ', 0, 0).toUpper(), arg = line.section(' ', 1);
            const QString target = QDir::cleanPath(arg.startsWith('/') ? arg : cwd + "/" + arg);
            if (cmd == "USER") {
                user = arg;
                say("331 password");
            } else if (cmd == "PASS") {
                QMutexLocker l(&m_lock);
                m_login = user + ":" + arg;
                say("230 in");
            } else if (cmd == "PWD") {
                say("257 \"" + cwd + "\"");
            } else if (cmd == "CWD") {
                QMutexLocker l(&m_lock);
                if (m_dirs.contains(target)) {
                    cwd = target;
                    say("250 ok");
                } else {
                    say("550 no such folder");
                }
            } else if (cmd == "MKD") {
                QMutexLocker l(&m_lock);
                m_dirs.insert(target);
                say("257 made");
            } else if (cmd == "EPSV") {
                int port = 0;
                if (passive >= 0)
                    ::close(passive);
                passive = listener(&port);
                say(QString("229 Entering Extended Passive Mode (|||%1|)").arg(port));
            } else if (cmd == "TYPE") {
                say("200 ok");
            } else if (cmd == "STOR" && passive >= 0) {
                say("150 send it");
                const int d = accept(passive, 5000);
                QByteArray data;
                for (ssize_t n; d >= 0 && wait(d, 5000) && (n = ::read(d, chunk, sizeof chunk)) > 0;)
                    data.append(chunk, n);
                if (d >= 0)
                    ::close(d);
                {
                    QMutexLocker l(&m_lock);
                    m_files.insert(target, data);
                }
                say("226 stored");
            } else if (cmd == "QUIT") {
                say("221 bye");
                break;
            } else {
                say("502 not here");
            }
        }
        if (passive >= 0)
            ::close(passive);
    }

    int m_control = -1, m_port = 0;
    std::atomic<bool> m_stop{false};
    std::thread m_thread;
    mutable QMutex m_lock;
    QMap<QString, QByteArray> m_files;
    QSet<QString> m_dirs{"/"};
    QString m_login;
};
#endif

// Counts heap allocations on the thread that asks (effects must not
// allocate while they run, after their first blocks).
namespace allocCount {
thread_local bool counting = false;
thread_local long count = 0;
}
void *operator new(std::size_t size)
{
    if (allocCount::counting)
        ++allocCount::count;
    if (void *p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void *operator new[](std::size_t size) { return operator new(size); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }

class A1EditTests : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_media;
    QString m_colors; // one second each of red, green, blue at 10 fps, with a 440 Hz tone
    QString m_tone;
    QString m_noise;
    // gpuPicture()'s device, made the first time it's asked for.
#if QT_CONFIG(vulkan) && defined(Q_OS_LINUX)
    std::unique_ptr<QVulkanInstance> m_vulkan;
#endif
    std::unique_ptr<QRhi> m_rhi;
    std::unique_ptr<GpuRenderer> m_gpu;

private slots:
    void initTestCase()
    {
        ff::quietLogs();
        QVERIFY(m_media.isValid());
        // The GPU crash guard keeps its notes with the tests' files.
        gpuguard::setStateFile(m_media.filePath("gpu-state.json"));
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            return;
        m_colors = m_media.filePath("colors.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=red:s=64x48:r=10:d=1", "-f", "lavfi", "-i", "color=lime:s=64x48:r=10:d=1",
                        "-f", "lavfi", "-i", "color=blue:s=64x48:r=10:d=1", "-f", "lavfi", "-i", "sine=f=440:d=3",
                        "-filter_complex", "[0][1][2]concat=n=3:v=1:a=0[v]", "-map", "[v]", "-map", "3:a",
                        "-c:v", "libx264", "-g", "5", "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", m_colors}));
        m_tone = m_media.filePath("tone.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=1000:d=2", m_tone}));
        m_noise = m_media.filePath("noise.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "anoisesrc=d=3:c=pink:a=0.3:r=48000", "-ac", "2", m_noise}));
    }

    // ---- Import: image sequences and layered PSDs ----------------------------

    void imageSequenceImportsAsOneClip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        // 1 red, 2 green, 3 missing (holds green), 4 blue; a still that isn't part of it.
        const QList<QPair<int, QColor>> stills{{1, Qt::red}, {2, Qt::green}, {4, Qt::blue}};
        for (const auto &[number, color] : stills) {
            QImage image(10, 8, QImage::Format_RGB32);
            image.fill(color);
            QVERIFY(image.save(dir.filePath(QString("shot_%1.png").arg(number, 4, 10, QChar('0')))));
        }
        QImage logo(6, 6, QImage::Format_RGB32);
        logo.fill(Qt::white);
        QVERIFY(logo.save(dir.filePath("logo.png")));
        const QString pattern = dir.filePath("shot_%04d.png");
        QCOMPARE(imageseq::patternFor(dir.filePath("shot_0002.png")), pattern);
        QVERIFY(imageseq::patternFor(dir.filePath("logo.png")).isEmpty());
        QVERIFY(imageseq::isPattern(pattern));
        const auto run = imageseq::scan(pattern);
        QCOMPARE(run->frames(), 4);
        QCOMPARE(run->fileFor(2), dir.filePath("shot_0002.png"));
        QCOMPARE(run->fileFor(3), dir.filePath("shot_0004.png"));

        MediaInfo::setIndeterminateRate(25, 1);
        auto restore = qScopeGuard([] { MediaInfo::setIndeterminateRate(30000, 1001); });
        MediaPool pool;
        pool.importFiles({dir.filePath("shot_0002.png"), dir.filePath("shot_0001.png")}, 0, 1);
        QTRY_COMPARE(pool.pending(), 0);
        QCOMPARE(pool.paths(), QStringList{pattern});
        const MediaInfo *info = pool.info(pattern);
        QVERIFY(info && info->valid);
        QVERIFY(info->hasVideo && !info->isStill && !info->hasAudio);
        QCOMPARE(info->width, 10);
        QCOMPARE(info->durationUs, qint64(160000)); // four frames at 25
        QCOMPARE(info->name, QString("shot_0001.png"));

        // Each frame is its own still; the gap holds the one before.
        VideoDecoder decoder(pattern, false);
        QVERIFY(decoder.isOpen());
        QVERIFY(!decoder.isStill());
        QCOMPARE(decoder.displaySize(), QSize(10, 8));
        auto colorAt = [&](qint64 us) { return QColor(decoder.frameAt(us).pixel(5, 4)); };
        QCOMPARE(colorAt(0), QColor(Qt::red));
        QCOMPARE(colorAt(45000), QColor(Qt::green));
        QCOMPARE(colorAt(85000), QColor(Qt::green));
        QCOMPARE(colorAt(125000), QColor(Qt::blue));
        QCOMPARE(colorAt(0), QColor(Qt::red)); // and back
        VideoFramePtr frame = decoder.frame(125000);
        QVERIFY(frame && frame->width == 10);

        // On a timeline it lasts its frames at the sequence's rate.
        Timeline timeline(&pool);
        timeline.newSequence("Seq", 10, 8, 25, 1);
        const QVariantList ids = timeline.placeMedia(pattern, 0);
        QCOMPARE(ids.size(), 1);
        QCOMPARE(timeline.state().find(ids[0].toInt())->duration, 4);

        // Interpret Footage changes its rate like any video's.
        pool.interpret({pattern}, 50, 1);
        QCOMPARE(pool.info(pattern)->durationUs, qint64(80000));
        pool.interpret({pattern}, 0, 1);

        // Off, the stills come in one by one.
        MediaPool single;
        single.importFiles({dir.filePath("shot_0001.png")}, 0, 0);
        QTRY_COMPARE(single.pending(), 0);
        QCOMPARE(single.paths(), QStringList{dir.filePath("shot_0001.png")});

        // A folder with the option on: the run as one item, the logo as a still.
        MediaPool folder;
        folder.setProperty("importImageSequence", true);
        folder.importFiles({dir.path()});
        QTRY_COMPARE(folder.pending(), 0);
        QStringList found = folder.paths();
        found.sort();
        QCOMPARE(found, (QStringList{dir.filePath("logo.png"), pattern}));
        QVERIFY(folder.binOf(pattern) > 0);

        // Saved and opened again, the pattern is the item.
        {
            Timeline saveTimeline(&pool);
            Project project(&pool, &saveTimeline, dir.path());
            QVERIFY(project.save(dir.filePath("seq.a1edit")));
            MediaPool reopenedPool;
            Timeline reopenedTimeline(&reopenedPool);
            Project reopened(&reopenedPool, &reopenedTimeline, dir.path());
            QVERIFY(reopened.open(dir.filePath("seq.a1edit")));
            QVERIFY(reopenedPool.info(pattern) && reopenedPool.info(pattern)->valid);
            QCOMPARE(reopenedPool.info(pattern)->durationUs, qint64(160000));
            // Project Manager collects every still of the run.
            project.collectFiles(dir.filePath("collected"));
            QVERIFY(QFileInfo::exists(dir.filePath("collected/Media/shot_0001.png")));
            QVERIFY(QFileInfo::exists(dir.filePath("collected/Media/shot_0004.png")));
        }

        // Relinking to a still of a moved run takes the run.
        QTemporaryDir moved;
        for (const auto &[number, color] : stills)
            QVERIFY(QFile::copy(dir.filePath(QString("shot_%1.png").arg(number, 4, 10, QChar('0'))),
                                moved.filePath(QString("shot_%1.png").arg(number, 4, 10, QChar('0')))));
        QVERIFY(pool.relink(pattern, moved.filePath("shot_0004.png")));
        QCOMPARE(pool.paths(), QStringList{moved.filePath("shot_%04d.png")});
    }

private:
    // A minimal PSD: RGB, 8 or 16 bits, the listed layers (each a solid
    // color in its rectangle) stored raw or RLE, and a flattened picture.
    struct TestLayer {
        QString name;
        QRect rect;
        QColor color;
        int opacity = 255;
        bool visible = true;
        bool rle = false;
        int section = 0; // lsct: 1 opens a folder (its record), 3 closes it
    };
    static QByteArray testPsd(QSize size, int depth, const QVector<TestLayer> &layers)
    {
        auto u8 = [](QByteArray &b, int v) { b.append(char(v)); };
        auto u16 = [](QByteArray &b, int v) { b.append(char(v >> 8)).append(char(v)); };
        auto u32 = [](QByteArray &b, quint32 v) { b.append(char(v >> 24)).append(char(v >> 16)).append(char(v >> 8)).append(char(v)); };
        const int bps = depth / 8;
        // One channel of one solid value, compressed as asked.
        auto channel = [&](int w, int h, int value, bool rle) {
            QByteArray row;
            for (int x = 0; x < w; ++x) {
                if (bps == 2)
                    u16(row, value * 257);
                else
                    u8(row, value);
            }
            QByteArray out;
            u16(out, rle ? 1 : 0);
            if (!rle) {
                for (int y = 0; y < h; ++y)
                    out.append(row);
                return out;
            }
            QByteArray packed; // literal runs of up to 128 bytes
            for (int i = 0; i < row.size(); i += 128) {
                const int n = qMin(128, int(row.size()) - i);
                u8(packed, n - 1);
                packed.append(row.mid(i, n));
            }
            for (int y = 0; y < h; ++y)
                u16(out, int(packed.size()));
            for (int y = 0; y < h; ++y)
                out.append(packed);
            return out;
        };
        QByteArray records, pixels;
        for (const TestLayer &l : layers) {
            const QRect r = l.section ? QRect() : l.rect;
            QVector<QByteArray> data;
            const int values[4] = {l.color.alpha(), l.color.red(), l.color.green(), l.color.blue()};
            for (int c = 0; c < 4; ++c)
                data.append(channel(r.width(), r.height(), values[c], l.rle));
            u32(records, quint32(r.isNull() ? 0 : r.top()));
            u32(records, quint32(r.isNull() ? 0 : r.left()));
            u32(records, quint32(r.isNull() ? 0 : r.bottom() + 1));
            u32(records, quint32(r.isNull() ? 0 : r.right() + 1));
            u16(records, 4);
            const int ids[4] = {-1, 0, 1, 2};
            for (int c = 0; c < 4; ++c) {
                u16(records, ids[c] & 0xffff);
                u32(records, quint32(data[c].size()));
            }
            records.append("8BIMnorm");
            u8(records, l.opacity);
            u8(records, 0);
            u8(records, l.visible ? 0 : 2);
            u8(records, 0);
            QByteArray extra;
            u32(extra, 0); // no mask
            u32(extra, 0); // no blending ranges
            const QByteArray latin = l.name.toLatin1();
            u8(extra, int(latin.size()));
            extra.append(latin);
            while ((1 + latin.size() + (extra.size() - 8 - 1 - latin.size())) % 4)
                u8(extra, 0);
            QByteArray luni;
            u32(luni, quint32(l.name.size()));
            for (const QChar ch : l.name)
                u16(luni, ch.unicode());
            if (luni.size() % 4)
                luni.append(QByteArray(4 - luni.size() % 4, 0));
            extra.append("8BIMluni");
            u32(extra, quint32(luni.size()));
            extra.append(luni);
            if (l.section) {
                extra.append("8BIMlsct");
                u32(extra, 4);
                u32(extra, quint32(l.section));
            }
            u32(records, quint32(extra.size()));
            records.append(extra);
            for (const QByteArray &d : data)
                pixels.append(d);
        }
        QByteArray info;
        u16(info, (-int(layers.size())) & 0xffff);
        info.append(records).append(pixels);
        if (info.size() % 2)
            u8(info, 0);
        QByteArray section;
        u32(section, quint32(info.size()));
        section.append(info);
        u32(section, 0); // global mask
        QByteArray file("8BPS");
        u16(file, 1);
        file.append(QByteArray(6, 0));
        u16(file, 4);
        u32(file, quint32(size.height()));
        u32(file, quint32(size.width()));
        u16(file, depth);
        u16(file, 3);
        u32(file, 0); // color mode data
        u32(file, 0); // image resources
        u32(file, quint32(section.size()));
        file.append(section);
        // Flattened picture: raw, mid grey, opaque.
        u16(file, 0);
        for (int c = 0; c < 4; ++c)
            for (int i = 0; i < size.width() * size.height(); ++i) {
                if (bps == 2)
                    u16(file, (c == 3 ? 255 : 128) * 257);
                else
                    u8(file, c == 3 ? 255 : 128);
            }
        return file;
    }

private slots:
    void psdReaderReadsLayers()
    {
        const QSize size(40, 30);
        // Bottom to top: a red background, a green box (RLE, half opacity),
        // a folder (hidden) holding a blue dot, and a hidden yellow layer.
        const QVector<TestLayer> layers{
            {"Background", QRect(0, 0, 40, 30), QColor(255, 0, 0), 255, true, false, 0},
            {QString::fromUtf8("Grün box"), QRect(10, 5, 12, 8), QColor(0, 255, 0), 128, true, true, 0},
            {"</Layer group>", {}, {}, 255, true, false, 3},
            {"Dot", QRect(30, 20, 4, 4), QColor(0, 0, 255), 255, true, true, 0},
            {"Group", {}, {}, 255, false, false, 1},
            {"Hidden", QRect(0, 0, 5, 5), QColor(255, 255, 0), 255, false, false, 0},
        };
        for (const int depth : {8, 16}) {
            const psd::Document doc = psd::parse(testPsd(size, depth, layers));
            QVERIFY2(doc.valid, qPrintable(doc.error));
            QCOMPARE(doc.size, size);
            QCOMPARE(doc.depth, depth);
            QCOMPARE(doc.layers.size(), 4);
            QCOMPARE(doc.layers[1].name, QString::fromUtf8("Grün box"));
            QCOMPARE(doc.layers[1].rect, QRect(10, 5, 12, 8));
            QCOMPARE(doc.layers[1].opacity, 128);
            QVERIFY(doc.layers[1].visible);
            QCOMPARE(doc.layers[2].name, QString("Dot"));
            QCOMPARE(doc.layers[2].folder, QString("Group"));
            QVERIFY(!doc.layers[2].visible); // inside a hidden folder
            QVERIFY(!doc.layers[3].visible);
            QCOMPARE(doc.composite.size(), size);
            QCOMPARE(doc.composite.pixelColor(3, 3).red(), 128);

            // A layer alone keeps the document's size and its place in it.
            const QImage box = psd::onCanvas(doc, 1);
            QCOMPARE(box.size(), size);
            QCOMPARE(box.pixelColor(0, 0).alpha(), 0);
            const QColor inside = box.pixelColor(15, 8);
            QVERIFY2(qAbs(inside.alpha() - 128) <= 1 && inside.green() == 255, qPrintable(inside.name(QColor::HexArgb)));
            QCOMPARE(box.pixelColor(22, 8).alpha(), 0); // just past its right edge
            const QImage dot = psd::onCanvas(doc, 2);
            QCOMPARE(dot.pixelColor(31, 21), QColor(0, 0, 255));

            // Merged, top over bottom with opacity.
            const QImage merged = psd::merge(doc, {0, 1});
            const QColor mix = merged.pixelColor(15, 8);
            QCOMPARE(mix.alpha(), 255);
            QVERIFY2(qAbs(mix.red() - 127) <= 2 && qAbs(mix.green() - 128) <= 2, qPrintable(mix.name()));
            QCOMPARE(merged.pixelColor(2, 2), QColor(255, 0, 0));
        }
        // Lists without pixels, and refuses what it can't read.
        const psd::Document listed = psd::parse(testPsd(size, 8, layers), false);
        QVERIFY(listed.valid && listed.layers.size() == 4 && listed.layers[0].image.isNull());
        QVERIFY(!psd::parse("8BPS\0\2garbage").valid);
        QVERIFY(!psd::parse(testPsd(size, 8, layers).left(200)).valid);
    }

    void layeredPsdImportsLayers()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString cache = Compositor::cacheDirectoryPath();
        Compositor::setCacheDirectory(dir.filePath("cache"));
        auto restore = qScopeGuard([cache] { Compositor::setCacheDirectory(cache); });
        const QString file = dir.filePath("poster.psd");
        {
            QFile out(file);
            QVERIFY(out.open(QIODevice::WriteOnly));
            out.write(testPsd(QSize(40, 30), 8, {{"Sky", QRect(0, 0, 40, 30), QColor(0, 0, 255), 255, true, false, 0},
                                                   {"Title", QRect(10, 5, 12, 8), QColor(255, 255, 255), 255, true, true, 0},
                                                   {"Title", QRect(0, 20, 4, 4), QColor(255, 0, 0), 255, false, false, 0}}));
        }
        QCOMPARE(psd::layerCount(file), 3);
        const QVariantMap listed = MediaPool::layeredFile(file);
        QVERIFY(listed.value("valid").toBool());
        QCOMPARE(listed.value("width").toInt(), 40);
        QCOMPARE(listed.value("layers").toList().size(), 3);
        QVERIFY(!listed.value("layers").toList()[2].toMap().value("visible").toBool());

        MediaPool pool;
        // Individual Layers: a bin named after the file, a document-sized still per layer.
        QVariantMap result = pool.importLayered(file, "individual", {0, 1, 2});
        QVERIFY2(!result.contains("error"), qPrintable(result.value("error").toString()));
        const QStringList stills = result.value("paths").toStringList();
        QCOMPARE(stills.size(), 3);
        QCOMPARE(QFileInfo(stills[1]).fileName(), QString("Title.png"));
        QCOMPARE(QFileInfo(stills[2]).fileName(), QString("Title 2.png")); // same name, kept apart
        const int bin = result.value("bin").toInt();
        QCOMPARE(pool.binName(bin), QString("poster"));
        for (const QString &still : stills) {
            QCOMPARE(pool.binOf(still), bin);
            QVERIFY(pool.info(still) && pool.info(still)->isStill);
            QCOMPARE(pool.info(still)->width, 40);
        }
        QImage title(stills[1]);
        QCOMPARE(title.size(), QSize(40, 30));
        QCOMPARE(title.pixelColor(15, 8), QColor(255, 255, 255));
        QCOMPARE(title.pixelColor(2, 2).alpha(), 0);

        // Merged Layers: the chosen ones as one still.
        result = pool.importLayered(file, "merged", {0, 1});
        const QString merged = result.value("paths").toStringList().value(0);
        QImage flat(merged);
        QCOMPARE(flat.pixelColor(15, 8), QColor(255, 255, 255));
        QCOMPARE(flat.pixelColor(2, 2), QColor(0, 0, 255));

        // Sequence: the stills bottom to top, and the document's size.
        result = pool.importLayered(file, "sequence", {0, 1});
        QCOMPARE(result.value("paths").toStringList().size(), 2);
        QCOMPARE(result.value("width").toInt(), 40);
        Timeline timeline(&pool);
        timeline.newSequence(result.value("name").toString(), 40, 30, 30, 1, 2, 1);
        const QStringList seqStills = result.value("paths").toStringList();
        QVariantList videoTracks;
        for (const QVariant &t : timeline.tracks())
            if (t.toMap().value("video").toBool())
                videoTracks.append(t.toMap().value("index"));
        std::sort(videoTracks.begin(), videoTracks.end(), [](const QVariant &a, const QVariant &b) { return a.toInt() < b.toInt(); });
        QCOMPARE(videoTracks.size(), 2);
        for (int i = 0; i < seqStills.size(); ++i)
            QCOMPARE(timeline.placeMedia(seqStills[i], 0, videoTracks[i].toInt(), false, -1, -1, 0, 1).size(), 1);

        // Merge All Layers: the file itself, its flattened picture.
        result = pool.importLayered(file, "document", {});
        QVERIFY(pool.info(file) && pool.info(file)->valid);

        // The project can make the stills again when the cache loses them.
        const QJsonObject organization = pool.organization();
        QVERIFY(organization.value("layered").toObject().contains(stills[1]));
        QVERIFY(QFile::remove(stills[1]));
        MediaPool reopened;
        reopened.load(pool.paths(), {});
        QVERIFY(!reopened.info(stills[1])->valid);
        reopened.setOrganization(organization);
        QVERIFY(QFileInfo::exists(stills[1]));
        QVERIFY(reopened.info(stills[1])->valid);
        QCOMPARE(QImage(stills[1]).pixelColor(15, 8), QColor(255, 255, 255));
    }

    // ---- Edits ----------------------------------------------------------------

    void placeLinksVideoAndAudio()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        QCOMPARE(ids.size(), 2);
        QCOMPARE(state.find(ids[0])->duration, 90);
        QVERIFY(state.find(ids[0])->link != 0);
        QCOMPARE(state.find(ids[0])->link, state.find(ids[1])->link);
        QVERIFY(state.formatSet);
    }

    void overwriteTrimsWhatItCovers()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        state.place(fakeMedia("b", 1), -1, -1, 30, 0, 3, false);
        QCOMPARE(onTrack(state, 0, 29)->path, QString("a"));
        QCOMPARE(onTrack(state, 0, 30)->path, QString("b"));
        QCOMPARE(onTrack(state, 0, 60)->path, QString("a"));
        QCOMPARE(onTrack(state, 0, 60)->in, 60);
        QCOMPARE(state.duration(), 90);
    }

    void insertPushesLaterClips()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        state.place(fakeMedia("b", 1), -1, -1, 30, 0, 3, true);
        QCOMPARE(state.duration(), 120);
        QCOMPARE(onTrack(state, 0, 70)->path, QString("a"));
        QCOMPARE(onTrack(state, 0, 70)->start, 60);
        QCOMPARE(onTrack(state, 0, 70)->in, 30);
        // The split halves of the original stay linked to their audio halves.
        const Clip *right = onTrack(state, 0, 70);
        QVERIFY(right->link != 0);
        QCOMPARE(onTrack(state, 3, 70)->link, right->link);
    }

    void moveCarriesLinkedClipsAndOverwrites()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 1), -1, -1, 0, 0, 3, false);
        state.place(fakeMedia("b", 2), -1, -1, 60, 0, 3, false);
        QVERIFY(state.move(state.withLinked({a[0]}), 75, 0));
        QCOMPARE(state.find(a[0])->start, 75);
        QCOMPARE(state.find(a[1])->start, 75);
        // a now covers 75..105, cutting b (60..120) in two around it.
        QCOMPARE(onTrack(state, 0, 70)->path, QString("b"));
        QCOMPARE(onTrack(state, 0, 100)->path, QString("a"));
        QCOMPARE(onTrack(state, 0, 110)->path, QString("b"));
        QCOMPARE(onTrack(state, 0, 110)->in, 45);
    }

    void moveAcrossTracksStaysWithinKind()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 1), -1, -1, 0, 0, 3, false);
        QVERIFY(state.move({a[0], a[1]}, 0, -1)); // up one row: V1 -> V2
        QCOMPARE(state.trackName(state.find(a[0])->track), QString("V2"));
        QCOMPARE(state.trackName(state.find(a[1])->track), QString("A1"));
        state.move({a[0], a[1]}, 0, -10);
        QCOMPARE(state.trackName(state.find(a[0])->track), QString("V3"));
    }

    void lockedTracksRefuseEdits()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 1), -1, -1, 0, 0, 3, false);
        state.setTrackFlag(0, "locked", true);
        QVERIFY(!state.move(state.withLinked({a[0]}), 10, 0));
        QVERIFY(state.split({a[0]}, 10).isEmpty());
        QVERIFY(!state.remove({a[0]}, false));
    }

    void trimRespectsSourceAndNeighbors()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 2), -1, -1, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 2), -1, -1, 60, 0, 3, false);
        QVERIFY(!state.trim(a[0], false, 30, false)); // b is in the way
        QVERIFY(state.trim(b[0], true, 20, false));
        QCOMPARE(state.find(b[0])->start, 80);
        QCOMPARE(state.find(b[1])->start, 80); // linked audio follows
        QCOMPARE(state.find(b[0])->in, 20);
        QVERIFY(state.trim(b[0], true, -100, false)); // only back to the source start
        QCOMPARE(state.find(b[0])->start, 60);
        QCOMPARE(state.find(b[0])->in, 0);
        QVERIFY(!state.trim(b[0], false, 500, false)); // already at the source end
        QVERIFY(state.trim(b[0], false, -20, false));
        QVERIFY(state.trim(b[0], false, 500, false)); // only back to the source end
        QCOMPARE(state.find(b[0])->duration, 60);
    }

    void rippleTrimShiftsLaterClips()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 2), -1, -1, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 2), -1, -1, 60, 0, 3, false);
        QVERIFY(state.trim(a[0], false, -15, true));
        QCOMPARE(state.find(a[0])->duration, 45);
        QCOMPARE(state.find(b[0])->start, 45);
        QCOMPARE(state.find(b[1])->start, 45);
        QVERIFY(state.trim(b[0], true, 10, true)); // head ripple keeps the start
        QCOMPARE(state.find(b[0])->start, 45);
        QCOMPARE(state.find(b[0])->in, 10);
        QCOMPARE(state.duration(), 95);
    }

    void rollMovesTheCut()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 4), 0, 2'000'000, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 4), 1'000'000, 3'000'000, 60, 0, 3, false);
        QVERIFY(state.roll(b[0], true, -10));
        QCOMPARE(onTrack(state, 0, 0)->duration, 50);
        QCOMPARE(state.find(b[0])->start, 50);
        QCOMPARE(state.find(b[0])->in, 20);
        QCOMPARE(state.duration(), 120);
    }

    void slipStaysInsideTheSource()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 3), 1'000'000, 2'000'000, 0, 0, 3, false);
        QVERIFY(state.slip({a[0]}, 100));
        QCOMPARE(state.find(a[0])->in, 60);
        QCOMPARE(state.find(a[1])->in, 60);
        QCOMPARE(state.find(a[0])->start, 0);
    }

    void splitKeepsHalvesLinked()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        const QList<int> made = state.split(a, 40);
        QCOMPARE(made.size(), 2);
        QCOMPARE(state.find(made[0])->link, state.find(made[1])->link);
        QVERIFY(state.find(made[0])->link != state.find(a[0])->link);
        QCOMPARE(state.find(made[0])->in, 40);
        QCOMPARE(state.find(a[0])->duration, 40);
    }

    void rippleDeleteClosesTheGap()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 1), -1, -1, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 1), -1, -1, 30, 0, 3, false);
        QVERIFY(state.remove(a, true));
        QCOMPARE(state.find(b[0])->start, 0);
        QCOMPARE(state.find(b[1])->start, 0);
    }

    void liftAndExtract()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        TimelineState lifted = state;
        QVERIFY(lifted.lift(30, 60, false));
        QCOMPARE(lifted.duration(), 90);
        QVERIFY(!lifted.clipAt(0, 45));
        QVERIFY(state.lift(30, 60, true));
        QCOMPARE(state.duration(), 60);
        QCOMPARE(onTrack(state, 0, 45)->in, 60);
    }

    void transitionsBlendAcrossTheCut()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 4), 0, 2'000'000, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 4), 1'000'000, 3'000'000, 60, 0, 3, false);
        QVERIFY(state.setTransition(b[0], true, 20));
        QCOMPARE(state.find(a[0])->transOut, 20);
        const ClipSpan spanA = clipSpan(state, *state.find(a[0]));
        const ClipSpan spanB = clipSpan(state, *state.find(b[0]));
        QCOMPARE(spanA.to, 70);
        QCOMPARE(spanB.from, 50);
        QVERIFY(clipStrength(state, *state.find(b[0]), 50, false) < 0.1);
        QVERIFY(clipStrength(state, *state.find(b[0]), 69, false) > 0.9);
        QCOMPARE(clipStrength(state, *state.find(a[0]), 65, false), 1.0); // outgoing picture stays solid
        // A lone edge fades to black inside the clip.
        QVERIFY(state.setTransition(b[0], false, 30));
        QVERIFY(clipStrength(state, *state.find(b[0]), 119, false) < 0.05);
    }

    void snapFindsNearbyEdges()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 1), -1, -1, 0, 0, 3, false);
        bool snapped = false;
        QCOMPARE(state.snap(33, 5, {}, -1, &snapped), 30);
        QVERIFY(snapped);
        QCOMPARE(state.snap(40, 5, {}, -1), 40);
        QCOMPARE(state.snap(52, 5, {}, 50), 50);
    }

    void jsonRoundTrips()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 1), -1, -1, 90, 1, 4, false);
        state.setParam(b[0], 1, "opacity", 50, 0);
        state.setAnimated(b[0], 0, "rotation", true, 0);
        state.setParam(b[0], 0, "rotation", 12.5, 20);
        state.addEffect(b[0], "lumetri");
        state.toggleMarker(42);
        state.setInOut(10, 80);
        const TimelineState loaded = TimelineState::fromJson(QJsonDocument::fromJson(QJsonDocument(state.toJson()).toJson()).object());
        for (int i = 0; i < state.clips.size(); ++i) {
            const Clip &a = state.clips[i], &b = loaded.clips[i];
            QCOMPARE(a.effects.size(), b.effects.size());
            for (int e = 0; e < a.effects.size(); ++e) {
                QCOMPARE(a.effects[e].type, b.effects[e].type);
                QCOMPARE(a.effects[e].params.keys(), b.effects[e].params.keys());
                QCOMPARE(a.effects[e].strings, b.effects[e].strings);
                QVERIFY2(a.effects[e].params == b.effects[e].params, qPrintable(a.effects[e].type));
            }
            QVERIFY2(a == b, qPrintable(QString::number(i)));
        }
        QCOMPARE(loaded, state);
    }

    void sanitizeDropsBrokenClips()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        QJsonObject json = state.toJson();
        QJsonArray clips = json.value("clips").toArray();
        QJsonObject bad = clips.at(0).toObject();
        bad["track"] = 99;
        clips.append(bad);
        QJsonObject wrongKind = clips.at(0).toObject();
        wrongKind["track"] = 4; // a video clip on an audio track
        wrongKind["id"] = 77;
        clips.append(wrongKind);
        json["clips"] = clips;
        json["fps"] = QJsonArray{0, 0};
        const TimelineState loaded = TimelineState::fromJson(json);
        QCOMPARE(loaded.clips.size(), 2);
        QCOMPARE(loaded.fpsNum, 30);
    }

    void keyedListModelDiffsByKey()
    {
        QJSEngine engine;
        KeyedListModel model;
        model.setKeyProperty("id");
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        QSignalSpy moves(&model, &QAbstractItemModel::rowsMoved);
        QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);
        auto set = [&](const char *js) { model.setValues(engine.evaluate(js)); };
        set("[{id:1,v:'a'},{id:2,v:'b'},{id:3,v:'c'}]");
        QCOMPARE(model.count(), 3);
        QCOMPARE(model.lastInserted(), 3);
        // The same rows rebuilt as a fresh array: nothing to do.
        set("[{id:1,v:'a'},{id:2,v:'b'},{id:3,v:'c'}]");
        QCOMPARE(model.lastInserted() + model.lastRemoved() + model.lastUpdated(), 0);
        QCOMPARE(changes.count(), 0);
        // One row changes: only it updates.
        set("[{id:1,v:'a'},{id:2,v:'B'},{id:3,v:'c'}]");
        QCOMPARE(model.lastUpdated(), 1);
        QCOMPARE(changes.count(), 1);
        QCOMPARE(changes[0][0].value<QModelIndex>().row(), 1);
        QCOMPARE(model.get(1).property("v").toString(), QString("B"));
        // A removal, an insertion and a move in one change.
        set("[{id:3,v:'c'},{id:4,v:'d'},{id:1,v:'a'}]");
        QCOMPARE(model.lastRemoved(), 1);
        QCOMPARE(model.lastInserted(), 1);
        QCOMPARE(moves.count(), 1);
        QStringList keys;
        for (int i = 0; i < model.count(); ++i)
            keys << model.get(i).property("id").toString();
        QCOMPARE(keys, QStringList({"3", "4", "1"}));
        QCOMPARE(model.data(model.index(1), KeyedListModel::ModelDataRole).value<QJSValue>().property("v").toString(), QString("d"));
        QCOMPARE(resets.count(), 0);
        // Duplicate keys can't be matched, so they reset.
        set("[{id:5},{id:5}]");
        QCOMPARE(resets.count(), 1);
        QCOMPARE(model.count(), 2);
        // Plain values key themselves.
        KeyedListModel names;
        names.setValues(engine.evaluate("['a','b']"));
        names.setValues(engine.evaluate("['b','a','c']"));
        QCOMPARE(names.lastInserted(), 1);
        QCOMPARE(names.lastRemoved(), 0);
        QCOMPARE(names.get(2).toString(), QString("c"));
        // A list from C++ (as a QVariantList property hands it to QML).
        KeyedListModel tracks;
        tracks.setKeyProperty("index");
        tracks.setValues(engine.toScriptValue(QVariantList{QVariantMap{{"index", 0}}, QVariantMap{{"index", 1}}}));
        QCOMPARE(tracks.count(), 2);
        QCOMPARE(tracks.get(1).property("index").toInt(), 1);
    }

    void mediaPoolLoadsInOrderWithOneReset()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        QSignalSpy resets(&pool, &QAbstractItemModel::modelReset);
        QSignalSpy inserts(&pool, &QAbstractItemModel::rowsInserted);
        const QString missing = m_media.filePath("missing.mp4");
        // Probed in parallel, but the rows keep the order they were given.
        pool.load({missing, m_colors}, {});
        // One for the clear, one for all the files: none per file.
        QCOMPARE(resets.count(), 2);
        QCOMPARE(inserts.count(), 0);
        QCOMPARE(pool.rowCount(), 2);
        QCOMPARE(pool.items().value(0).toMap().value("path").toString(), missing);
        QCOMPARE(pool.items().value(1).toMap().value("path").toString(), m_colors);
        QVERIFY(pool.items().value(1).toMap().value("durationUs").toLongLong() > 0);
        QVERIFY(!pool.items().value(0).toMap().value("valid").toBool());
    }

    void timelineUndoesAndRedoes()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        QSignalSpy rows(&timeline, &QAbstractItemModel::rowsInserted);
        const QVariantList ids = timeline.placeMedia(m_colors, 0);
        QCOMPARE(ids.size(), 2);
        QCOMPARE(timeline.rowCount(), 2);
        QCOMPARE(timeline.selection().size(), 2);
        QVERIFY(timeline.moveClips(timeline.dragGroup(ids[0].toInt()), 15, 0));
        QCOMPARE(timeline.clip(ids[1].toInt()).value("start").toLongLong(), 15);
        timeline.undo();
        QCOMPARE(timeline.clip(ids[0].toInt()).value("start").toLongLong(), 0);
        timeline.undo();
        QCOMPARE(timeline.rowCount(), 0);
        timeline.redo();
        QCOMPARE(timeline.rowCount(), 2);
        QCOMPARE(timeline.history().size(), 3);
    }

    void timelineMergesSliderEdits()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(m_colors, 0).first().toInt();
        for (double v = 90; v > 40; v -= 10)
            timeline.setParam(id, 1, "opacity", v, 0);
        QCOMPARE(timeline.undoStack()->count(), 2);
        timeline.undo();
        QCOMPARE(timeline.state().find(id)->param("opacity", "opacity", 0, -1), 100.0);
    }

    // The color panels read clips as JSON text on every slider tick; it has
    // to carry exactly what clip() does, escapes and keyframes included.
    void clipJsonMatchesClip()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(m_colors, 0).first().toInt();
        QVERIFY(timeline.addEffect({id}, "lumetri"));
        const QVariantList effects = timeline.clip(id).value("effects").toList();
        const int lumetri = effects.last().toMap().value("index").toInt();
        timeline.setParam(id, lumetri, "exposure", 0.1, 0);
        QVERIFY(timeline.setAnimated(id, lumetri, "exposure", true, 0));
        timeline.setParam(id, lumetri, "exposure", -1.25e-7, 10);
        QVERIFY(timeline.setString(id, lumetri, "look", QString::fromUtf8("a \"q\" \\ \n\t\x01 \xc3\xa9")));
        const auto reparse = [](const QVariantMap &map) {
            return QJsonDocument::fromJson(QJsonDocument(QJsonObject::fromVariantMap(map)).toJson()).object();
        };
        QVariantMap map = timeline.clip(id, 5);
        const QVariantList fx = map.take("effects").toList();
        const QStringList parts = timeline.clipJson(id, 5);
        QCOMPARE(parts.size(), fx.size() + 1);
        QJsonParseError error;
        QCOMPARE(QJsonDocument::fromJson(parts[0].toUtf8(), &error).object(), reparse(map));
        QCOMPARE(error.error, QJsonParseError::NoError);
        for (int i = 0; i < fx.size(); ++i)
            QCOMPARE(QJsonDocument::fromJson(parts[i + 1].toUtf8()).object(), reparse(fx[i].toMap()));
        QVERIFY(parts.last().contains("\"type\":\"lumetri\""));
        QVERIFY(timeline.clipJson(987654).isEmpty());
    }

    // A drag step in a color panel must hand the script one param's text,
    // not the clip: whole-clip texts on every step ran the garbage
    // collector mid-drag (and at its start).
    void clipPartsSendOnlyWhatChanged()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(m_colors, 0).first().toInt();
        QVERIFY(timeline.addEffect({id}, "lumetri"));
        const QVariantList effects = timeline.clip(id).value("effects").toList();
        const int lumetri = effects.last().toMap().value("index").toInt();
        const QVariantMap first = timeline.clipParts(id, 5, {});
        const QStringList all = first.value("texts").toStringList();
        // The clip, then per effect its head and one text per param and string.
        qsizetype expected = 1;
        for (const QVariant &e : effects)
            expected += 1 + e.toMap().value("params").toList().size() + e.toMap().value("strings").toList().size();
        QCOMPARE(all.size(), expected);
        QCOMPARE(first.value("count").toInt(), expected);
        QCOMPARE(first.value("at").toList().size(), expected);
        const QJsonObject head = QJsonDocument::fromJson(all[1].toUtf8()).object();
        QCOMPARE(head.value("paramCount").toInt(), effects.first().toMap().value("params").toList().size());
        QVERIFY(!head.contains("params"));
        QVERIFY(timeline.clipParts(id, 5, all).value("at").toList().isEmpty());
        timeline.setParam(id, lumetri, "exposure", 0.5, 5);
        const QVariantMap step = timeline.clipParts(id, 5, all);
        QCOMPARE(step.value("count").toInt(), expected);
        const QStringList sent = step.value("texts").toStringList();
        QCOMPARE(sent.size(), 1);
        QCOMPARE(all[step.value("at").toList().first().toInt()].contains("\"exposure\""), true);
        QVERIFY(sent.first().size() < 400);
        const QJsonObject param = QJsonDocument::fromJson(sent.first().toUtf8()).object();
        QCOMPARE(param.value("key").toString(), QStringLiteral("exposure"));
        QCOMPARE(param.value("value").toDouble(), 0.5);
        QCOMPARE(timeline.clipParts(987654, 5, all).value("count").toInt(), 0);
    }

    void fitAndFillFrame()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        timeline.newSequence("Wide", 1920, 1080, 30, 1);
        const int id = timeline.placeMedia(m_colors, 0).first().toInt();
        QCOMPARE(timeline.state().width, 1920);
        timeline.setParam(id, 0, "x", 120, 0);
        const QSize native = MediaInfo::knownDisplaySize(m_colors);
        const double sx = timeline.state().width / double(native.width());
        const double sy = timeline.state().height / double(native.height());
        QVERIFY(timeline.fitToFrame({id}, false));
        QCOMPARE(timeline.state().find(id)->fit, 0);
        QCOMPARE(timeline.state().find(id)->param("motion", "scale", 0, -1), qMin(sx, sy) * 100);
        QCOMPARE(timeline.state().find(id)->param("motion", "x", 0, -1), 0.0);
        QVERIFY(timeline.fitToFrame({id}, true));
        QCOMPARE(timeline.state().find(id)->param("motion", "scale", 0, -1), qMax(sx, sy) * 100);
        timeline.undo();
        QCOMPARE(timeline.state().find(id)->param("motion", "scale", 0, -1), qMin(sx, sy) * 100);
    }

    void parsesTimecodes()
    {
        Timeline timeline;
        QCOMPARE(timeline.parseTimecode("00:00:01:15", -1), 45);
        QCOMPARE(timeline.parseTimecode("115", -1), 45);
        QCOMPARE(timeline.parseTimecode("1:00:00:00", -1), 108000);
        QCOMPARE(timeline.parseTimecode("nope", -1), -1);
    }

    // ---- Media ------------------------------------------------------------------

    void probesMedia()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        QVERIFY2(info.valid, qPrintable(info.error));
        QVERIFY(info.hasVideo && info.hasAudio);
        QCOMPARE(info.width, 64);
        QCOMPARE(info.fps(), 10.0);
        QVERIFY(qAbs(info.durationUs - 3'000'000) < 100'000);
        QVERIFY(!MediaInfo::probe(m_media.filePath("missing.mp4")).valid);
        QFile junk(m_media.filePath("junk.mp4"));
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write(QByteArray(4096, 'x'));
        junk.close();
        QVERIFY(!MediaInfo::probe(junk.fileName()).valid);
    }

    void decodesTheRightFrameForwardAndBack()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        for (const bool hardware : {false, true}) {
            VideoDecoder decoder(m_colors, hardware);
            QVERIFY(decoder.isOpen());
            auto colorAt = [&](qint64 us) { return QColor(decoder.frameAt(us).pixel(32, 24)); };
            QVERIFY(colorAt(500'000).red() > 200);
            QVERIFY(colorAt(1'500'000).green() > 200);
            QVERIFY(colorAt(2'500'000).blue() > 200);
            QVERIFY(colorAt(200'000).red() > 200);     // backwards seek
            QVERIFY(colorAt(9'000'000).blue() > 200);  // past the end holds the last frame
            for (qint64 us = 0; us < 3'000'000; us += 100'000) // every frame in order
                QVERIFY(!decoder.frameAt(us).isNull());
            QCOMPARE(decoder.frameAt(0, QSize(32, 32)).size(), QSize(32, 24));
        }
    }

    void staleTranscriptIsNotATranscript()
    {
        // A transcript stored for an older version of a file (re-encoded or
        // replaced at the same path) mustn't stop the new one transcribing.
        QTemporaryDir dir;
        const QString media = dir.filePath("talk.wav");
        QFile(media).open(QIODevice::WriteOnly);
        Timeline timeline;
        Transcriber transcriber(&timeline);
        Transcriber::Options options;
        options.cache = "nextToMedia";
        transcriber.setOptions(options);
        QVERIFY(!transcriber.hasTranscript(media));
        QVERIFY(transcriber.replaceTranscript(media, {QVariantMap{{"start", 0.0}, {"end", 1.0}, {"text", "hello"}}}));
        QVERIFY(transcriber.hasTranscript(media));
        // The file changes under the same name, in a fresh session.
        QFile file(media);
        QVERIFY(file.open(QIODevice::ReadWrite));
        file.setFileTime(QDateTime::currentDateTime().addSecs(120), QFileDevice::FileModificationTime);
        file.close();
        Transcriber later(&timeline);
        later.setOptions(options);
        QVERIFY(!later.hasTranscript(media));
        QVERIFY(later.transcriptOf(media).isEmpty());
    }

    void draftScrubLandsOnTheKeyframe()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Red for two seconds, then green, with one keyframe at the start.
        const QString gop = m_media.filePath("longgop.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=red:s=64x48:r=10:d=2", "-f", "lavfi", "-i", "color=lime:s=64x48:r=10:d=2",
                        "-filter_complex", "[0][1]concat=n=2:v=1:a=0[v]", "-map", "[v]", "-c:v", "libx264", "-g", "100",
                        "-sc_threshold", "0", "-pix_fmt", "yuv420p", gop}));
        VideoDecoder decoder(gop, false);
        QVERIFY(decoder.isOpen());
        QCOMPARE(decoder.keyframeBefore(3'500'000), qint64(0));
        // Luma of the middle pixel: red is about 81, lime about 145.
        auto luma = [&](qint64 us) {
            const VideoFramePtr picture = decoder.frame(us);
            const AVFrame *f = picture ? picture->frame.get() : nullptr;
            return f ? int(f->data[0][24 * f->linesize[0] + 32]) : -1;
        };
        decoder.setDraft(true);
        QVERIFY(qAbs(luma(3'500'000) - 81) < 20); // a scrub shows the keyframe
        decoder.setDraft(false);
        QVERIFY(qAbs(luma(3'500'000) - 145) < 20); // at rest, the exact frame
        decoder.setDraft(true);
        QVERIFY(qAbs(luma(3'600'000) - 145) < 20); // a step ahead decodes on
    }

    void decodesAudio()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        AudioDecoder decoder(m_tone);
        QVERIFY(decoder.isOpen());
        std::vector<float> buffer(4800 * 2);
        auto peak = [&] {
            float p = 0;
            for (float v : buffer)
                p = qMax(p, std::abs(v));
            return p;
        };
        decoder.read(0, 4800, buffer.data());
        QVERIFY(peak() > 0.05);
        decoder.read(48000, 4800, buffer.data()); // a jump
        QVERIFY(peak() > 0.05);
        decoder.read(48000 * 10, 4800, buffer.data()); // past the end
        QCOMPARE(peak(), 0.0f);
        decoder.read(-4800, 4800, buffer.data()); // before the start
        QCOMPARE(peak(), 0.0f);
    }

    void decoderPicksOneSourceChannel()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString surround = m_media.filePath("center.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "aevalsrc=0|0|0.5*sin(2*PI*440*t)|0|0|0:c=5.1:s=48000:d=1", surround}));
        AudioDecoder decoder(surround);
        QVERIFY(decoder.isOpen());
        QCOMPARE(decoder.channelCount(), 6);
        std::vector<float> buffer(4800 * 2);
        auto peak = [&] {
            float p = 0;
            for (float v : buffer)
                p = qMax(p, std::abs(v));
            return p;
        };
        decoder.setPick(2); // the center
        decoder.read(0, 4800, buffer.data());
        QVERIFY(peak() > 0.45);
        QCOMPARE(buffer[100], buffer[101]); // the same on both sides
        decoder.setPick(0); // the front left is silent
        decoder.read(4800, 4800, buffer.data());
        QVERIFY(peak() < 0.01);
    }

    void audioTrackTypesTakeTheirLayouts()
    {
        QVERIFY(TimelineState::kindAccepts("", 1) && TimelineState::kindAccepts("", 2) && !TimelineState::kindAccepts("", 6));
        QVERIFY(TimelineState::kindAccepts("mono", 2) && !TimelineState::kindAccepts("mono", 6));
        QVERIFY(TimelineState::kindAccepts("5.1", 6) && !TimelineState::kindAccepts("5.1", 2));
        QVERIFY(TimelineState::kindAccepts("adaptive", 4) && TimelineState::kindAccepts("adaptive", 1)
                && !TimelineState::kindAccepts("adaptive", 6) && !TimelineState::kindAccepts("adaptive", 33));
        TimelineState state = TimelineState::makeDefault();
        const int tracks = state.tracks.size();
        MediaInfo surround = fakeMedia("s", 2, false, true);
        surround.channels = 6;
        const QList<int> ids = state.place(surround, -1, -1, 0, 0, 3, false);
        QCOMPARE(ids.size(), 1);
        const Clip *clip = state.find(ids[0]);
        QCOMPARE(clip->layout(), 6);
        QCOMPARE(state.tracks.size(), tracks + 1); // a 5.1 track made for it
        QCOMPARE(state.tracks[clip->track].kind, QString("5.1"));
        QVERIFY(!state.move(ids, 0, -1)); // not onto a standard track
        // Stereo media can't go onto that 5.1 track: the next standard one takes it.
        const QList<int> stereo = state.place(fakeMedia("t", 2, false, true), -1, -1, 0, 0, clip->track, false);
        QCOMPARE(stereo.size(), 1);
        QVERIFY(state.tracks[state.find(stereo[0])->track].kind.isEmpty());
        // A clip picking one channel is mono.
        Clip mono;
        mono.video = false;
        mono.channels = Clip::PickChannel + 3;
        mono.sourceChannels = 6;
        QCOMPARE(mono.layout(), 1);
    }

    void composesLayersWithOpacityAndDissolves()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(info, -1, -1, 0, 0, 3, false);
        QCOMPARE(state.fps(), 10.0);
        Compositor compositor(RenderOptions{false});

        QImage frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(QColor(frame.pixel(32, 24)).red() > 200);

        state.setParam(ids[0], 1, "opacity", 50, 0);
        frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(qAbs(QColor(frame.pixel(32, 24)).red() - 128) < 20);

        state.setParam(ids[0], 1, "opacity", 100, 0);
        // Red second, then the blue second, dissolving across the cut. The
        // outgoing clip plays on into its handle (green) under the blue.
        state = TimelineState::makeDefault();
        state.place(info, 0, 1'000'000, 0, 0, 3, false);
        const int second = state.place(info, 2'000'000, 3'000'000, 10, 0, 3, false).first();
        QVERIFY(state.setTransition(second, true, 6));
        frame = Compositor::flatten(compositor.layers(state, 10, 1.0), QSize(64, 48));
        const QColor mid(frame.pixel(32, 24));
        QVERIFY2(mid.green() > 60 && mid.blue() > 60 && mid.red() < 40, qPrintable(mid.name()));
        frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(QColor(frame.pixel(32, 24)).red() > 200);

        std::vector<float> audio(4800 * 2);
        compositor.mixAudio(state, 0, 4800, audio.data());
        QVERIFY(*std::max_element(audio.begin(), audio.end()) > 0.05f);
        // The fixed Channel Volume turns one side down on its own.
        int sound = 0;
        for (const Clip &c : state.clips)
            if (!c.video && c.start == 0)
                sound = c.id;
        const Clip *soundClip = state.find(sound);
        QVERIFY(soundClip && soundClip->effect("channelGain"));
        QCOMPARE(soundClip->effects[1].type, QString("channelGain"));
        const int sides = 1;
        double leftBefore = 0, rightBefore = 0;
        for (int i = 0; i < 4800; ++i) {
            leftBefore = std::max(leftBefore, double(std::abs(audio[size_t(i) * 2])));
            rightBefore = std::max(rightBefore, double(std::abs(audio[size_t(i) * 2 + 1])));
        }
        state.setParam(sound, sides, "left", -96, 0);
        compositor.mixAudio(state, 0, 4800, audio.data());
        double left = 0, right = 0;
        for (int i = 0; i < 4800; ++i) {
            left = std::max(left, double(std::abs(audio[size_t(i) * 2])));
            right = std::max(right, double(std::abs(audio[size_t(i) * 2 + 1])));
        }
        QVERIFY2(left < leftBefore * 0.01 && std::abs(right - rightBefore) < 1e-4, qPrintable(QString("%1 %2 %3 %4").arg(left).arg(leftBefore).arg(right).arg(rightBefore)));
        state.setParam(sound, sides, "left", 0, 0);
        state.setTrackFlag(3, "muted", true);
        compositor.mixAudio(state, 0, 4800, audio.data());
        QCOMPARE(*std::max_element(audio.begin(), audio.end()), 0.0f);
    }

    void inputLutRunsFirst()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // An inverting 2-point cube: red becomes cyan.
        const QString cube = m_media.filePath("invert.cube");
        write(cube, "LUT_3D_SIZE 2\n1 1 1\n0 1 1\n1 0 1\n0 0 1\n1 1 0\n0 1 0\n1 0 0\n0 0 0\n");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(info, -1, -1, 0, 0, 3, false);
        Compositor compositor(RenderOptions{false});
        auto at = [&] { return QColor(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(32, 24)); };
        QVERIFY(at().red() > 200 && at().green() < 60);
        // Lumetri's Basic Correction Input LUT.
        Effect lumetri = effects::make("lumetri");
        lumetri.strings.insert("inputLut", cube);
        state.find(ids[0])->effects.append(lumetri);
        QColor c = at();
        QVERIFY2(c.red() < 60 && c.green() > 200 && c.blue() > 200, qPrintable(c.name()));
        // The Basic numbers apply after it: Exposure down darkens the cyan.
        state.find(ids[0])->effects.last().params["exposure"] = Param{-2, {}};
        c = at();
        QVERIFY2(c.red() < 40 && c.green() < 150 && c.green() > 10, qPrintable(c.name()));
        // Basic Correction off: no input LUT either.
        state.find(ids[0])->effects.last().params["basicOn"] = Param{0, {}};
        QVERIFY(at().red() > 200);
        state.find(ids[0])->effects.removeLast();
        // The source clip's own (Color Management): every use of the file.
        colorpipe::setInputLut(m_colors, cube);
        c = at();
        colorpipe::setInputLut(m_colors, {});
        QVERIFY2(c.red() < 60 && c.green() > 200, qPrintable(c.name()));
        QVERIFY(at().red() > 200);
    }

    void ladspaPluginsHosted()
    {
        if (QStandardPaths::findExecutable("cc").isEmpty())
            QSKIP("no C compiler to build a test plug-in");
        // A LADSPA library with two plug-ins: a mono gain (run per channel)
        // and a stereo one that swaps the channels and scales the left.
        QTemporaryDir dir;
        write(dir.path() + "/test.c", R"(
#include <stdlib.h>
typedef float D;
typedef struct { int h; D lo, hi; } Hint;
typedef struct Desc {
  unsigned long id; const char *label; int props; const char *name, *maker, *copy;
  unsigned long count; const int *ports; const char *const *names; const Hint *hints; void *impl;
  void *(*inst)(const struct Desc *, unsigned long); void (*connect)(void *, unsigned long, D *);
  void (*activate)(void *); void (*run)(void *, unsigned long); void (*runAdd)(void *, unsigned long);
  void (*gain)(void *, D); void (*deact)(void *); void (*cleanup)(void *);
} Desc;
typedef struct { D *p[5]; } Inst;
static void *inst(const Desc *d, unsigned long r) { (void)d; (void)r; return calloc(1, sizeof(Inst)); }
static void con(void *h, unsigned long port, D *at) { ((Inst *)h)->p[port] = at; }
static void cleanup(void *h) { free(h); }
static void runGain(void *h, unsigned long n) { Inst *i = h; for (unsigned long k = 0; k < n; ++k) i->p[2][k] = i->p[1][k] * *i->p[0]; }
static void runSwap(void *h, unsigned long n) { Inst *i = h; for (unsigned long k = 0; k < n; ++k) { D l = i->p[1][k], r = i->p[2][k]; i->p[3][k] = r * *i->p[0]; i->p[4][k] = l; } }
static const int gainPorts[] = {4 | 1, 8 | 1, 8 | 2};
static const char *const gainNames[] = {"Gain", "In", "Out"};
static const Hint gainHints[] = {{1 | 2 | 0x240, 0, 4}, {0, 0, 0}, {0, 0, 0}};
static const int swapPorts[] = {4 | 1, 8 | 1, 8 | 1, 8 | 2, 8 | 2};
static const char *const swapNames[] = {"Level", "L in", "R in", "L out", "R out"};
static const Hint swapHints[] = {{1 | 2 | 0x240, 0, 2}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
static const Desc gain = {9901, "pcgain", 0, "Test Gain", "A1Edit Tests <t@example.com>", "None", 3, gainPorts, gainNames, gainHints, 0, inst, con, 0, runGain, 0, 0, 0, cleanup};
static const Desc swap = {9902, "pcswap", 0, "Test Swap", "A1Edit Tests", "None", 5, swapPorts, swapNames, swapHints, 0, inst, con, 0, runSwap, 0, 0, 0, cleanup};
const Desc *ladspa_descriptor(unsigned long i) { return i == 0 ? &gain : i == 1 ? &swap : 0; }
)");
        QProcess cc;
        cc.start("cc", {"-shared", "-fPIC", "-O1", "-o", dir.path() + "/a1edit-test.so", dir.path() + "/test.c"});
        QVERIFY(cc.waitForFinished(60000));
        QVERIFY2(cc.exitCode() == 0, cc.readAllStandardError().constData());
        Timeline timeline;
        QCOMPARE(timeline.scanAudioPlugins({dir.path()}), 2);
        QCOMPARE(timeline.scanAudioPlugins({dir.path()}), 0); // already known
        const EffectDef *def = effects::find("ladspa:9901");
        QVERIFY(def);
        QCOMPARE(def->name, QString("Test Gain"));
        QCOMPARE(def->category, QString("Audio Effects/Plugins/LADSPA/A1Edit Tests"));
        QVERIFY(!def->video);
        QCOMPARE(def->params.size(), 2); // Gain, then the Bypass every audio effect gets
        QCOMPARE(def->params[1].key, QString("bypass"));
        QCOMPARE(def->params[0].label, QString("Gain"));
        QCOMPARE(def->params[0].defaultValue, 1.0);
        QCOMPARE(def->params[0].max, 4.0);
        QVERIFY(timeline.audioPlugins().size() >= 2);
        // Mono plug-in: one instance per channel, the Gain parameter driven by the effect.
        Effect e = effects::make("ladspa:9901");
        e.params["p0"] = Param{0.5, {}};
        auto node = audiorack::make("ladspa:9901");
        QVERIFY(node);
        std::vector<float> buffer(3000 * 2);
        for (int i = 0; i < 3000; ++i) {
            buffer[i * 2] = 0.8f;
            buffer[i * 2 + 1] = -0.4f;
        }
        node->process(e, 0, buffer.data(), 3000, 48000);
        QCOMPARE(buffer[0], 0.4f);
        QCOMPARE(buffer[1], -0.2f);
        QCOMPARE(buffer[2999 * 2 + 1], -0.2f);
        // Stereo plug-in: one instance, channels as the plug-in wires them.
        Effect s = effects::make("ladspa:9902");
        s.params["p0"] = Param{2, {}};
        auto stereo = audiorack::make("ladspa:9902");
        QVERIFY(stereo);
        float two[4] = {0.1f, 0.3f, 0.2f, 0.4f};
        stereo->process(s, 0, two, 2, 44100);
        QCOMPARE(two[0], 0.6f);
        QCOMPARE(two[1], 0.1f);
        QCOMPARE(two[2], 0.8f);
        QCOMPARE(two[3], 0.2f);
        // Swap Channels, built in.
        auto swapNode = audiorack::make("swapChannels");
        QVERIFY(swapNode);
        float pair[2] = {0.25f, -0.5f};
        swapNode->process(effects::make("swapChannels"), 0, pair, 1, 48000);
        QCOMPARE(pair[0], -0.5f);
        QCOMPARE(pair[1], 0.25f);
    }

    void dragIsOneUndoStep()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const QVariantList placed = timeline.placeMedia(m_colors, 0);
        int video = 0;
        for (const QVariant &v : placed)
            if (timeline.state().find(v.toInt())->video)
                video = v.toInt();
        QVERIFY(video > 0);
        QUndoStack *stack = timeline.undoStack();
        const int start = stack->count();
        const QString originalName = timeline.state().find(video)->name;
        const int motion = 0;
        // One drag of the Program Monitor's handles: position, then scale,
        // then position again, with a pause past the merge window.
        timeline.beginGesture();
        for (int i = 0; i < 20; ++i)
            QVERIFY(timeline.setParam(video, motion, i % 3 == 0 ? "scale" : i % 2 ? "x" : "y", 10 + i, 0));
        QTest::qWait(1600);
        QVERIFY(timeline.setParam(video, motion, "rotation", 15, 0));
        QVERIFY(timeline.setClipValue({video}, "name", "Dragged"));
        timeline.endGesture();
        QCOMPARE(stack->count(), start + 1);
        // A second drag of the same value is a step of its own.
        timeline.beginGesture();
        QVERIFY(timeline.setParam(video, motion, "rotation", 30, 0));
        timeline.endGesture();
        QCOMPARE(stack->count(), start + 2);
        timeline.undo();
        QCOMPARE(timeline.state().find(video)->effects[motion].params.value("rotation").value, 15.0);
        timeline.undo();
        QCOMPARE(timeline.state().find(video)->name, originalName);
        QVERIFY(timeline.state().find(video)->effects[motion].params.value("rotation").value != 15.0);
        timeline.redo();
        QCOMPARE(timeline.state().find(video)->name, QString("Dragged"));
        // Outside a gesture, keyboard nudges of one value still merge as before.
        const int before = stack->index();
        QVERIFY(timeline.setParam(video, motion, "x", 1, 0));
        QVERIFY(timeline.setParam(video, motion, "x", 2, 0));
        QCOMPARE(stack->index(), before + 1);
    }

    void audioEffectLatencyIsCompensated()
    {
        if (m_noise.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Noise (not a tone, so a shift can't hide) mixed plain, then with a
        // DeNoise at Amount 0 (transparent, but 1024 samples late) on the
        // clip, then on the track: played through, all three line up.
        MediaPool pool;
        pool.load({m_noise}, {});
        Timeline timeline(&pool);
        const QVariantList ids = timeline.placeMedia(m_noise, 15);
        int audioClip = -1;
        for (const QVariant &id : ids)
            if (!timeline.state().tracks[timeline.state().find(id.toInt())->track].video)
                audioClip = id.toInt();
        QVERIFY(audioClip >= 0);
        const int audioTrack = timeline.state().find(audioClip)->track;
        auto play = [&]() {
            Compositor compositor(RenderOptions{false});
            std::vector<float> all(size_t(48000) * 2 * 2);
            for (int at = 0; at < 48000 * 2; at += 1024)
                compositor.mixAudio(timeline.state(), at, std::min(1024, 48000 * 2 - at), all.data() + size_t(at) * 2);
            return all;
        };
        const std::vector<float> plain = play();
        double energy = 0;
        for (float v : plain)
            energy += v * v;
        QVERIFY(energy > 1);
        auto sameAs = [&](const std::vector<float> &other, const char *what) {
            double worst = 0;
            for (size_t i = 0; i < plain.size(); ++i)
                worst = std::max(worst, double(std::abs(other[i] - plain[i])));
            QVERIFY2(worst < 1e-3, qPrintable(QString("%1: %2").arg(what).arg(worst)));
        };
        QVERIFY(timeline.addEffect({audioClip}, "denoise"));
        const int index = timeline.state().find(audioClip)->effects.size() - 1;
        QVERIFY(timeline.setParam(audioClip, index, "amount", 0, 0));
        sameAs(play(), "clip effect");
        timeline.undo();
        timeline.undo();
        QVERIFY(timeline.setTrackEffect(audioTrack, 0, "denoise"));
        QVERIFY(timeline.setTrackEffectParam(audioTrack, 0, "amount", 0));
        // The track's chain starts with the playback, so its first 1024
        // samples are the delay's silence; after that it matches.
        const std::vector<float> tracked = play();
        double worst = 0;
        for (size_t i = 1024 * 2; i < plain.size(); ++i)
            worst = std::max(worst, double(std::abs(tracked[i] - plain[i])));
        QVERIFY2(worst < 1e-3, qPrintable(QString::number(worst)));
    }

    void masterClipAudioGain()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_tone}, {});
        Timeline timeline(&pool);
        QVERIFY(pool.addNow(m_tone));
        timeline.placeMedia(m_tone, 0);
        timeline.placeMedia(m_tone, 90);
        Compositor compositor(RenderOptions{false});
        const auto loudest = [&](qint64 from) {
            std::vector<float> audio(4800 * 2);
            compositor.mixAudio(timeline.state(), from, 4800, audio.data());
            float peak = 0;
            for (float v : audio)
                peak = std::max(peak, std::abs(v));
            return peak;
        };
        const float before = loudest(0), laterBefore = loudest(48000LL * 3);
        QVERIFY2(before > 0.05f && laterBefore > 0.05f, qPrintable(QString("%1 %2 clips %3").arg(before).arg(laterBefore).arg(timeline.state().clips.size())));
        const double filePeak = timeline.mediaPeakDb(m_tone);
        QVERIFY2(filePeak > -30 && filePeak < -10, qPrintable(QString::number(filePeak)));
        // -6 dB on the master clip: every instance plays at half.
        QVERIFY(timeline.setMasterAudioGain({m_tone}, -6, false));
        QCOMPARE(timeline.masterAudioGain(m_tone), -6.0);
        QVERIFY2(std::abs(loudest(0) / before - 0.501f) < 0.03f, qPrintable(QString::number(loudest(0) / before)));
        QVERIFY(std::abs(loudest(48000LL * 3) / laterBefore - 0.501f) < 0.03f);
        // Adjust adds to it; one undo step back; 0 dB removes it.
        QVERIFY(timeline.setMasterAudioGain({m_tone}, 3, true));
        QCOMPARE(timeline.masterAudioGain(m_tone), -3.0);
        timeline.undo();
        QCOMPARE(timeline.masterAudioGain(m_tone), -6.0);
        QCOMPARE(timeline.state().masterEffects.value(m_tone).size(), 1);
        QVERIFY(timeline.setMasterAudioGain({m_tone}, 0, false));
        QVERIFY(!timeline.state().masterEffects.contains(m_tone));
        QVERIFY(!timeline.setMasterAudioGain({m_tone}, 0, false)); // nothing to change
    }

    void showsOfflineMedia()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("/nowhere/gone.mp4", 2), -1, -1, 0, 0, 3, false);
        Compositor compositor(RenderOptions{false});
        const FrameLayers frame = compositor.layers(state, 3, 0.25);
        QCOMPARE(frame.layers.size(), 1);
        QVERIFY(QColor(frame.layers[0].image.pixel(2, 2)).red() > 100);
    }

    void exportsAFile()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false);
        const QString out = m_media.filePath("out.mp4");
        QString error;
        const bool ok = Exporter::run(single(state), 0, state.duration(), out, "h264", [](double) { return true; }, &error);
        QVERIFY2(ok, qPrintable(error));
        const MediaInfo exported = MediaInfo::probe(out);
        QVERIFY(exported.valid && exported.hasAudio && exported.hasVideo);
        QVERIFY(qAbs(exported.durationUs - 3'000'000) < 200'000);
        QVERIFY(!QFile::exists(m_media.filePath(".out.mp4.partial")));

        QVERIFY(!Exporter::run(single(state), 0, state.duration(), out, "h264", [](double p) { return p < 0.5; }, &error));
        QVERIFY(QFile::exists(out)); // a canceled export leaves the old file alone
    }


    void gpuWorkerGivesUpOnAStuckTask()
    {
        {
            gpuguard::Worker worker;
            int value = 0;
            QVERIFY(worker.call([&value] { value = 42; }, 5'000));
            QCOMPARE(value, 42);
        }
        // A task that doesn't finish in time: the call returns on time, the
        // worker is abandoned, and dropping it doesn't wait for the task.
        QElapsedTimer clock;
        clock.start();
        {
            gpuguard::Worker worker;
            auto release = std::make_shared<std::atomic<bool>>(false);
            QVERIFY(!worker.call([release] {
                while (!release->load())
                    QThread::msleep(10);
            }, 200));
            QVERIFY(worker.abandoned());
            QVERIFY(!worker.call([] {}, 1'000)); // never waited on again
            *release = true; // lets the thread end, in the background
        }
        QVERIFY2(clock.elapsed() < 2'000, qPrintable(QString::number(clock.elapsed())));
        // A wait cut short by the caller (a canceled export).
        clock.restart();
        {
            gpuguard::Worker worker;
            QVERIFY(!worker.call([] { QThread::msleep(800); }, 60'000, [&] { return clock.elapsed() < 150; }));
        }
        QVERIFY2(clock.elapsed() < 700, qPrintable(QString::number(clock.elapsed())));
    }

    void gpuGuardRemembersCrashesAndSoftwareDevices()
    {
        QVERIFY(gpuguard::isSoftwareDevice("Microsoft Basic Render Driver", false));
        QVERIFY(gpuguard::isSoftwareDevice("llvmpipe (LLVM 20.1.2, 256 bits)", false));
        QVERIFY(gpuguard::isSoftwareDevice("SwiftShader Device (Subzero)", false));
        QVERIFY(gpuguard::isSoftwareDevice("Some GPU", true));
        QVERIFY(!gpuguard::isSoftwareDevice("NVIDIA GeForce RTX 3060", false));
        QVERIFY(!gpuguard::isSoftwareDevice("Apple M2", false));
        if (gpuguard::mode() == gpuguard::Mode::On)
            QSKIP("A1EDIT_GPU=on ignores the crash guard");

        QTemporaryDir dir;
        QString file = dir.filePath("gpu.json");
        const QString saved = gpuguard::stateFile();
        auto restore = qScopeGuard([&] { gpuguard::setStateFile(saved); });
        // A process id that is surely gone: one that has exited.
        QProcess gone;
        gone.start(QStandardPaths::findExecutable("ffmpeg").isEmpty() ? QString("true") : QString("ffmpeg"), {"-version"});
        QVERIFY(gone.waitForFinished(10'000));
        const qint64 dead = gone.processId() > 0 ? gone.processId() : 999'999'999;
        auto leaveMark = [&](const QString &step) {
            QFile f(file);
            QJsonObject state;
            if (f.open(QIODevice::ReadOnly))
                state = QJsonDocument::fromJson(f.readAll()).object();
            f.close();
            QJsonObject entry = state.value(step).toObject();
            entry["pending"] = dead;
            state[step] = entry;
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(QJsonDocument(state).toJson());
            f.close();
            gpuguard::setStateFile(file); // as a new process would see it
        };

        gpuguard::setStateFile(file);
        QVERIFY(gpuguard::begin("export"));
        gpuguard::end("export");
        // One crash in the export device blocks it.
        leaveMark("export");
        QString why;
        QVERIFY(!gpuguard::begin("export", &why));
        QVERIFY(!why.isEmpty());
        QVERIFY(gpuguard::blocked("export"));
        // The interface gets a second chance; a good start clears the count.
        leaveMark("ui");
        QVERIFY(gpuguard::begin("ui"));
        leaveMark("ui");
        QVERIFY(!gpuguard::begin("ui"));
        file = dir.filePath("other.json");
        gpuguard::setStateFile(file);
        leaveMark("ui");
        QVERIFY(gpuguard::begin("ui"));
        gpuguard::end("ui");
        leaveMark("ui");
        QVERIFY(gpuguard::begin("ui"));
        // A hang reported by the exporter blocks too.
        gpuguard::block("export", "hung");
        QVERIFY(!gpuguard::begin("export", &why));
        QCOMPARE(why, QString("hung"));
    }

#ifdef Q_OS_UNIX
    // Runs `body` with "ffmpeg" on the PATH replaced by a script that, for
    // the export's encoder (the one reading frames from pipe:0), does
    // `prelude` first and then runs the real ffmpeg.
    void withFakeEncoder(const QString &prelude, const std::function<void()> &body)
    {
        const QString real = QStandardPaths::findExecutable("ffmpeg");
        QTemporaryDir bin;
        QFile script(bin.filePath("ffmpeg"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write(QString("#!/bin/sh\ncase \" $* \" in *\" pipe:0 \"*)\n%1\n;;\nesac\nexec \"%2\" \"$@\"\n").arg(prelude, real).toUtf8());
        script.close();
        script.setPermissions(script.permissions() | QFile::ExeOwner);
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", QFile::encodeName(bin.path()) + ":" + path);
        auto restore = qScopeGuard([&] { qputenv("PATH", path); });
        body();
    }

    void exportSurvivesAnEncoderThatFloodsItsOutput()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false);
        // 16 MB on each of stderr and stdout before it reads a frame: an
        // exporter that doesn't keep reading them deadlocks with it.
        withFakeEncoder("head -c 16000000 /dev/zero | tr '\\\\0' x >&2; head -c 16000000 /dev/zero", [&] {
            const QString out = m_media.filePath("flood.mp4");
            QString error;
            QVERIFY2(Exporter::run(single(state), 0, state.duration(), out, "h264", [](double) { return true; }, &error),
                     qPrintable(error));
            QVERIFY(MediaInfo::probe(out).hasVideo);
        });
    }

    void exportCancelsWhileTheEncoderStalls()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false);
        // An encoder that never reads its frames, then one that reads them
        // all but never finishes: a cancel still ends the export at once.
        for (const QString &prelude : {QString("sleep 30; exit 1"), QString("cat >/dev/null; sleep 30; exit 1")}) {
            withFakeEncoder(prelude, [&] {
                QElapsedTimer clock;
                clock.start();
                QString error;
                QVERIFY(!Exporter::run(single(state), 0, state.duration(), m_media.filePath("stall.mp4"), "h264",
                                       [&](double) { return clock.elapsed() < 1'500; }, &error));
                QVERIFY2(clock.elapsed() < 6'000, qPrintable(QString::number(clock.elapsed())));
                QCOMPARE(error, QString("Export canceled."));
                QVERIFY(!QFile::exists(m_media.filePath(".stall.mp4.partial")));
            });
        }
    }
#endif

    void projectFilesRoundTrip()
    {
        QTemporaryDir dir;
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("/media/a.mp4", 3), -1, -1, 0, 0, 3, false);
        const QString path = dir.filePath("p.a1edit");
        QString error;
        QVERIFY(Project::writeFile(path, {"/media/a.mp4"}, {{"/media/a.mp4", {1000, 2000}}}, state, &error));
        Project::Document document;
        QVERIFY(Project::readFile(path, &document, &error));
        QCOMPARE(document.state(), state);
        QCOMPARE(document.marks.value("/media/a.mp4").second, 2000);

        QFile broken(dir.filePath("broken.a1edit"));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("{\"app\": \"something else\"}");
        broken.close();
        QVERIFY(!Project::readFile(broken.fileName(), &document, &error));
    }

    void projectOffersRecoveryAfterACrash()
    {
        QTemporaryDir dir;
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("/media/a.mp4", 3), -1, -1, 0, 0, 3, false);
        QString error;
        // pid 1 is never a dead A1Edit, so use one that can't exist.
        QVERIFY(Project::writeFile(dir.filePath("autosave-999999999.a1edit"), {}, {}, state, &error));
        MediaPool pool;
        Timeline timeline(&pool);
        Project project(&pool, &timeline, dir.path());
        QVERIFY(project.recoveryAvailable());
        QVERIFY(project.restoreRecovery());
        QCOMPARE(timeline.rowCount(), 2);
        QVERIFY(project.dirty());
        QVERIFY(!project.recoveryAvailable());
    }

    // ---- Team Projects, review notes, productions, libraries ----

    static QJsonObject teamJson(const TimelineState &state, const QString &name = QStringLiteral("Sequence 01"))
    {
        Project::Document document;
        document.sequences = {{1, name, state}};
        document.active = 1;
        document.open = {1};
        return Project::toJson(QStringLiteral("/tmp/team-test.a1edit"), document);
    }
    static TimelineState teamSequence(const QJsonObject &json, int index = 0)
    {
        QString error;
        return TimelineState::fromJson(json.value("sequences").toArray().at(index).toObject().value("sequence").toObject(), &error);
    }

    void teamMergeCombinesEditsToDifferentClips()
    {
        TimelineState base = TimelineState::makeDefault();
        const QList<int> a = base.place(fakeMedia("/m/a.mp4", 3), -1, -1, 0, 0, 3, false);
        const QList<int> b = base.place(fakeMedia("/m/b.mp4", 3), -1, -1, 100, 0, 3, false);
        TimelineState mine = base, theirs = base;
        mine.find(a[0])->label = 2;
        theirs.find(b[0])->label = 4;
        theirs.find(b[1])->enabled = false;
        const teammerge::Result result = teammerge::merge(teamJson(base), teamJson(mine), teamJson(theirs));
        QVERIFY(result.conflicts.isEmpty());
        const TimelineState merged = teamSequence(result.merged);
        QCOMPARE(merged.find(a[0])->label, 2);
        QCOMPARE(merged.find(b[0])->label, 4);
        QVERIFY(!merged.find(b[1])->enabled);
        QCOMPARE(merged.clips.size(), base.clips.size());
        QVERIFY(teammerge::describeChanges(teamJson(base), teamJson(theirs)).join(" ").contains("2 changed"));
    }

    void teamMergeSameClipIsAConflict()
    {
        TimelineState base = TimelineState::makeDefault();
        const QList<int> a = base.place(fakeMedia("/m/a.mp4", 3), -1, -1, 0, 0, 3, false);
        TimelineState mine = base, theirs = base;
        mine.find(a[0])->label = 2;
        theirs.find(a[0])->label = 6;
        theirs.markers.append(Marker{40, 0, "Theirs", {}, 1});
        teammerge::Result result = teammerge::merge(teamJson(base), teamJson(mine), teamJson(theirs));
        QCOMPARE(result.conflicts.size(), 1);
        const teammerge::Conflict conflict = result.conflicts.first();
        QCOMPARE(conflict.kind, QStringLiteral("edit"));
        QVERIFY(conflict.path.endsWith(QString("clips/#%1").arg(a[0])));
        QVERIFY(conflict.label.contains("Sequence 01"));
        // Unless told otherwise, mine stays; theirs' other change still lands.
        QCOMPARE(teamSequence(result.merged).find(a[0])->label, 2);
        QCOMPARE(teamSequence(result.merged).markers.size(), 1);
        result = teammerge::merge(teamJson(base), teamJson(mine), teamJson(theirs), {{conflict.path, "theirs"}});
        QCOMPARE(teamSequence(result.merged).find(a[0])->label, 6);
    }

    void teamMergeAddsAndDeletesOnBothSides()
    {
        TimelineState base = TimelineState::makeDefault();
        const QList<int> a = base.place(fakeMedia("/m/a.mp4", 3), -1, -1, 0, 0, 3, false);
        const QList<int> b = base.place(fakeMedia("/m/b.mp4", 3), -1, -1, 100, 0, 3, false);
        TimelineState mine = base, theirs = base;
        // Both add a linked pair: the same new ids and link on each side.
        const QList<int> c = mine.place(fakeMedia("/m/c.mp4", 2), -1, -1, 300, 0, 3, false);
        const QList<int> d = theirs.place(fakeMedia("/m/d.mp4", 2), -1, -1, 400, 0, 3, false);
        QCOMPARE(c, d);
        // I delete b's video; they didn't touch it.
        mine.clips.removeIf([&](const Clip &clip) { return clip.id == b[0]; });
        // They delete a's audio, which I changed.
        mine.find(a[1])->label = 3;
        theirs.clips.removeIf([&](const Clip &clip) { return clip.id == a[1]; });
        const teammerge::Result result = teammerge::merge(teamJson(base), teamJson(mine), teamJson(theirs));
        QCOMPARE(result.conflicts.size(), 1);
        QCOMPARE(result.conflicts.first().kind, QStringLiteral("deletedTheirs"));
        const TimelineState merged = teamSequence(result.merged);
        QVERIFY(!merged.find(b[0]));
        QVERIFY(merged.find(b[1]));
        QCOMPARE(merged.find(a[1])->label, 3); // the conflict keeps mine
        QList<const Clip *> fromC, fromD;
        QSet<int> ids;
        for (const Clip &clip : merged.clips) {
            QVERIFY(!ids.contains(clip.id));
            ids.insert(clip.id);
            if (clip.path == "/m/c.mp4")
                fromC.append(&clip);
            if (clip.path == "/m/d.mp4")
                fromD.append(&clip);
        }
        QCOMPARE(fromC.size(), 2);
        QCOMPARE(fromD.size(), 2);
        QCOMPARE(fromC[0]->link, fromC[1]->link);
        QCOMPARE(fromD[0]->link, fromD[1]->link);
        QVERIFY(fromC[0]->link != fromD[0]->link);
        QCOMPARE(fromC[0]->start, qint64(300));
        QCOMPARE(fromD[0]->start, qint64(400));
        for (const Clip &clip : merged.clips)
            QVERIFY(merged.nextId > clip.id && merged.nextLink > clip.link);
        // Deleted on their side, kept on mine.
        const teammerge::Result both = teammerge::merge(teamJson(base), teamJson(mine), teamJson(theirs),
                                                        {{result.conflicts.first().path, "theirs"}});
        QVERIFY(!teamSequence(both.merged).find(a[1]));
    }

    void teamMergeSequencesBinsAndNotes()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("/m/a.mp4", 3), -1, -1, 0, 0, 3, false);
        QJsonObject base = teamJson(state);
        base.insert("organization", QJsonObject{{"bins", QJsonArray()}, {"placement", QJsonObject()}});
        const QJsonObject note{{"id", "n1"}, {"frame", 10}, {"text", "Fix"}, {"resolved", false}, {"replies", QJsonArray()}};
        base.insert("reviewNotes", QJsonArray{note});
        QJsonObject mine = base, theirs = base;
        // I rename the sequence and add one; they add another.
        QJsonArray mineSeqs = mine.value("sequences").toArray();
        QJsonObject first = mineSeqs[0].toObject();
        first.insert("name", "Edit A");
        mineSeqs[0] = first;
        mineSeqs.append(QJsonObject{{"id", 2}, {"name", "Mine 2"}, {"sequence", TimelineState::makeDefault().toJson()}});
        mine.insert("sequences", mineSeqs);
        QJsonArray theirSeqs = theirs.value("sequences").toArray();
        theirSeqs.append(QJsonObject{{"id", 2}, {"name", "Theirs 2"}, {"sequence", TimelineState::makeDefault().toJson()}});
        theirs.insert("sequences", theirSeqs);
        // Both make bin 1, each putting a different file in it.
        mine.insert("organization", QJsonObject{{"bins", QJsonArray{QJsonObject{{"id", 1}, {"name", "Mine"}, {"parent", 0}}}},
                                                {"placement", QJsonObject{{"/m/a.mp4", 1}}}});
        theirs.insert("organization", QJsonObject{{"bins", QJsonArray{QJsonObject{{"id", 1}, {"name", "Theirs"}, {"parent", 0}}}},
                                                  {"placement", QJsonObject{{"/m/b.mp4", 1}}}});
        // The same note: I edit its text, they resolve it and reply; they add one.
        QJsonObject mineNote = note, theirNote = note;
        mineNote.insert("text", "Fix the color");
        theirNote.insert("resolved", true);
        theirNote.insert("replies", QJsonArray{QJsonObject{{"id", "r1"}, {"text", "Done"}}});
        mine.insert("reviewNotes", QJsonArray{mineNote});
        theirs.insert("reviewNotes", QJsonArray{theirNote, QJsonObject{{"id", "n2"}, {"frame", 50}, {"text", "Louder"}}});
        // Local view state never conflicts.
        theirs.insert("activeSequence", 2);

        const teammerge::Result result = teammerge::merge(base, mine, theirs);
        QVERIFY2(result.conflicts.isEmpty(), qPrintable(result.conflicts.isEmpty() ? QString() : result.conflicts.first().path));
        const QJsonArray seqs = result.merged.value("sequences").toArray();
        QCOMPARE(seqs.size(), 3);
        QCOMPARE(seqs[0].toObject().value("name").toString(), QStringLiteral("Edit A"));
        QCOMPARE(seqs[2].toObject().value("name").toString(), QStringLiteral("Theirs 2"));
        QCOMPARE(seqs[2].toObject().value("id").toInt(), 3);
        QCOMPARE(result.merged.value("activeSequence").toInt(), 1);
        const QJsonObject org = result.merged.value("organization").toObject();
        QCOMPARE(org.value("bins").toArray().size(), 2);
        QCOMPARE(org.value("placement").toObject().value("/m/a.mp4").toInt(), 1);
        QCOMPARE(org.value("placement").toObject().value("/m/b.mp4").toInt(), 2);
        const QJsonArray notes = result.merged.value("reviewNotes").toArray();
        QCOMPARE(notes.size(), 2);
        QCOMPARE(notes[0].toObject().value("text").toString(), QStringLiteral("Fix the color"));
        QVERIFY(notes[0].toObject().value("resolved").toBool());
        QCOMPARE(notes[0].toObject().value("replies").toArray().size(), 1);
        QCOMPARE(teammerge::changedSequences(base, mine), (QList<int>{1, 2}));
    }

    void teamProjectSharesAndMergesBetweenCopies()
    {
        QTemporaryDir dir;
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("/m/a.mp4", 3), -1, -1, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("/m/b.mp4", 3), -1, -1, 100, 0, 3, false);
        QDir().mkpath(dir.filePath("alice"));
        QString error;
        QVERIFY(Project::writeFile(dir.filePath("alice/Show.a1edit"), {"/m/a.mp4", "/m/b.mp4"}, {}, state, &error));

        MediaPool poolA, poolB;
        Timeline timelineA(&poolA), timelineB(&poolB);
        Project projectA(&poolA, &timelineA, dir.filePath("stateA")), projectB(&poolB, &timelineB, dir.filePath("stateB"));
        TeamProject alice(&projectA), bob(&projectB);
        alice.setAuthor("Alice");
        bob.setAuthor("Bob");
        alice.setAutoSaveSeconds(0);
        bob.setAutoSaveSeconds(0);
        QVERIFY(projectA.open(dir.filePath("alice/Show.a1edit")));
        const QString team = alice.shareProject(dir.filePath("team"));
        QVERIFY(!team.isEmpty());
        QVERIFY(QFileInfo::exists(TeamProject::versionFile(team, 1)));
        QCOMPARE(alice.latestVersion(), 1);
        QVERIFY(bob.join(team, dir.filePath("bob/Show.a1edit")));
        QVERIFY(bob.shared());
        QCOMPARE(bob.baseVersion(), 1);
        QCOMPARE(timelineB.state().clips.size(), state.clips.size());

        // Each changes a different clip; Bob shares after Alice.
        timelineA.editWith("a", [&](TimelineState &s) { s.find(a[0])->label = 3; });
        timelineB.editWith("b", [&](TimelineState &s) { s.find(b[0])->label = 5; });
        QVERIFY(alice.outgoing());
        QVERIFY(alice.shareChanges("Graded a"));
        QCOMPARE(alice.baseVersion(), 2);
        bob.refresh();
        QVERIFY(bob.incoming());
        QVERIFY(bob.shareChanges("Graded b")); // gets Alice's first
        QCOMPARE(bob.baseVersion(), 3);
        QCOMPARE(timelineB.state().find(a[0])->label, 3);
        QCOMPARE(timelineB.state().find(b[0])->label, 5);
        QVERIFY(alice.getLatest());
        QCOMPARE(timelineA.state().find(b[0])->label, 5);
        QCOMPARE(alice.baseVersion(), 3);
        QVERIFY(!alice.outgoing());

        // Who changed what.
        alice.refresh();
        QCOMPARE(alice.versions().size(), 3);
        const QVariantMap newest = alice.versions().first().toMap();
        QCOMPARE(newest.value("author").toString(), QStringLiteral("Bob"));
        QCOMPARE(newest.value("comment").toString(), QStringLiteral("Graded b"));
        QVERIFY(newest.value("changes").toStringList().join(" ").contains("1 changed"));
        QVERIFY(alice.collaborators().contains("Bob"));

        // Both change the same clip: Get Latest asks, nothing changes until resolved.
        timelineA.editWith("a", [&](TimelineState &s) { s.find(a[0])->label = 1; });
        QVERIFY(alice.shareChanges());
        timelineB.editWith("b", [&](TimelineState &s) { s.find(a[0])->label = 2; });
        QVERIFY(!bob.getLatest());
        QCOMPARE(bob.conflicts().size(), 1);
        QCOMPARE(timelineB.state().find(a[0])->label, 2);
        const QString path = bob.conflicts().first().toMap().value("path").toString();
        QVERIFY(bob.resolve({{path, "theirs"}}));
        QCOMPARE(timelineB.state().find(a[0])->label, 1);
        QVERIFY(bob.conflicts().isEmpty());
        QCOMPARE(bob.baseVersion(), 4);

        // Locks: Alice's lock keeps Bob's changes to that sequence unshared.
        QVERIFY(alice.lockSequence(1));
        bob.refresh();
        QCOMPARE(bob.lockedBy(1), QStringLiteral("Alice"));
        QVERIFY(!bob.lockSequence(1));
        timelineB.editWith("b", [&](TimelineState &s) { s.find(b[1])->label = 7; });
        QVERIFY(!bob.shareChanges());
        QVERIFY(!bob.unlockSequence(1));
        QVERIFY(alice.unlockSequence(1));
        bob.refresh();
        QVERIFY(bob.shareChanges());
        QCOMPARE(bob.baseVersion(), 5);

        // Restoring version 1 makes it my working copy, shared as version 6.
        QVERIFY(alice.restoreVersion(1));
        QCOMPARE(timelineA.state().find(a[0])->label, state.find(a[0])->label);
        QCOMPARE(timelineA.state().find(b[1])->label, state.find(b[1])->label);
        QVERIFY(alice.outgoing());
        QVERIFY(alice.shareChanges("Back to the first cut"));
        QCOMPARE(alice.baseVersion(), 6);
        QVERIFY(bob.getLatest());
        QCOMPARE(timelineB.state().find(b[1])->label, state.find(b[1])->label);

        // The copy remembers its team folder across a reopen.
        QVERIFY(projectB.save());
        projectB.newProject();
        QVERIFY(!bob.shared());
        QVERIFY(projectB.open(dir.filePath("bob/Show.a1edit")));
        QVERIFY(bob.shared());
        QCOMPARE(bob.baseVersion(), 6);
    }

    void reviewNotesCsvRoundTripAndDropFrame()
    {
        TimelineState state = TimelineState::makeDefault();
        state.fpsNum = 30000;
        state.fpsDen = 1001;
        state.dropFrame = true;
        QCOMPARE(state.timecode(1800), QStringLiteral("00:01:00;02"));
        QCOMPARE(ReviewNotes::parseTimecode("00:01:00;02", state), qint64(1800));
        QCOMPARE(ReviewNotes::parseTimecode("00:10:00;00", state), qint64(17982));
        QCOMPARE(ReviewNotes::parseTimecode("120", state), qint64(120));
        QCOMPARE(ReviewNotes::parseTimecode("soon", state), qint64(-1));
        const QVariantList notes{
            QVariantMap{{"id", "1"}, {"frame", 1800}, {"end", -1}, {"author", "Ana"}, {"text", "Cut \"here\", then fade\nslowly"},
                        {"resolved", true}, {"replies", QVariantList{QVariantMap{{"author", "Bo"}, {"text", "ok"}}}}},
            QVariantMap{{"id", "2"}, {"frame", 45}, {"end", 90}, {"author", "Bo"}, {"text", "Louder"}, {"resolved", false}}};
        const QString csv = ReviewNotes::toCsv(notes, state);
        QVERIFY(csv.startsWith("#,Timecode,Timecode Out,Commenter,Comment"));
        const QVariantList back = ReviewNotes::fromCsv(csv, state);
        QCOMPARE(back.size(), 2);
        QCOMPARE(back[0].toMap().value("frame").toLongLong(), 1800);
        QCOMPARE(back[0].toMap().value("text").toString(), QStringLiteral("Cut \"here\", then fade\nslowly"));
        QCOMPARE(back[0].toMap().value("author").toString(), QStringLiteral("Ana"));
        QVERIFY(back[0].toMap().value("resolved").toBool());
        QCOMPARE(back[0].toMap().value("replies").toList().size(), 1);
        QCOMPARE(back[1].toMap().value("end").toLongLong(), 90);
        // Frame.io's own export: other columns, other order.
        const QVariantList frameio = ReviewNotes::fromCsv(
            "Comment #,Name,Timecode,Comment,Completed\r\n1,Cam,00:00:01;00,Too dark,true\r\n2,Cam,,No time,false\r\n", state);
        QCOMPARE(frameio.size(), 1);
        QCOMPARE(frameio[0].toMap().value("frame").toLongLong(), 30);
        QCOMPARE(frameio[0].toMap().value("author").toString(), QStringLiteral("Cam"));
        QVERIFY(frameio[0].toMap().value("resolved").toBool());
    }

    void reviewNotesTravelWithTheProject()
    {
        QTemporaryDir dir;
        MediaPool pool;
        Timeline timeline(&pool);
        Project project(&pool, &timeline, dir.filePath("state"));
        ReviewNotes notes(&project, &timeline);
        notes.setAuthor("Ana");
        const QString id = notes.add("Swap this shot", 30, 60);
        QVERIFY(project.dirty());
        QVERIFY(notes.reply(id, "On it"));
        QVERIFY(notes.add("Later", 90) != id);
        QCOMPARE(notes.nextNote(31, true), qint64(90));
        QCOMPARE(notes.nextNote(90, false), qint64(30));
        QVERIFY(project.save(dir.filePath("p.a1edit")));
        project.newProject();
        QVERIFY(notes.notes().isEmpty());
        QVERIFY(project.open(dir.filePath("p.a1edit")));
        QCOMPARE(notes.current().size(), 2);
        const QVariantMap first = notes.note(id);
        QCOMPARE(first.value("author").toString(), QStringLiteral("Ana"));
        QCOMPARE(first.value("end").toLongLong(), 60);
        QCOMPARE(first.value("replies").toList().size(), 1);
        // Notes belong to their sequence.
        const int other = timeline.newSequence("Other", 1920, 1080, 30, 1);
        timeline.openSequence(other);
        QVERIFY(notes.current().isEmpty());
        // Importing the exported JSON updates rather than doubles.
        timeline.openSequence(1);
        QVERIFY(notes.exportJson(dir.filePath("notes.json")));
        QCOMPARE(notes.importFile(dir.filePath("notes.json")), 2);
        QCOMPARE(notes.current().size(), 2);
    }

    void productionMovesBinsAndReferencesSequences()
    {
        QTemporaryDir dir;
        MediaPool pool;
        Timeline timeline(&pool);
        Project project(&pool, &timeline, dir.filePath("state"));
        Production production(&project, &timeline, &pool);
        const QString folder = production.create(dir.path(), "Show");
        QVERIFY(Production::isProduction(folder));
        QVERIFY(production.active());
        QCOMPARE(production.projects().size(), 1);
        QVERIFY(project.path().startsWith(folder));

        // Episode 1: a bin holding b.mp4 and the "Selects" sequence.
        TimelineState main = TimelineState::makeDefault(), selects = TimelineState::makeDefault();
        main.place(fakeMedia("/m/a.mp4", 3), -1, -1, 0, 0, 3, false);
        main.place(fakeMedia("/m/b.mp4", 3), -1, -1, 100, 0, 3, false);
        selects.place(fakeMedia("/m/b.mp4", 3), -1, -1, 0, 0, 3, false);
        Project::Document episode;
        episode.media = {"/m/a.mp4", "/m/b.mp4"};
        episode.sequences = {{1, "Main", main}, {2, "Selects", selects}};
        episode.active = 1;
        episode.open = {1};
        episode.organization = QJsonObject{{"bins", QJsonArray{QJsonObject{{"id", 1}, {"name", "Pulls"}, {"parent", 0}}}},
                                           {"placement", QJsonObject{{"/m/b.mp4", 1}, {"sequence://2", 1}}}};
        QString error;
        const QString one = QDir(folder).filePath("Episode 1.a1edit");
        QVERIFY(Project::writeFile(one, episode, &error));
        const QString two = production.newProject("Episode 2");
        production.refresh();
        QCOMPARE(production.projects().size(), 3);
        QVERIFY(production.openProject(one));

        QVERIFY(production.moveBin(1, two));
        Project::Document here, there;
        QVERIFY(Project::readFile(one, &here, &error));
        QVERIFY(Project::readFile(two, &there, &error));
        QCOMPARE(here.sequences.size(), 1);
        QVERIFY(here.media.contains("/m/b.mp4")); // Main still uses it
        QVERIFY(!here.organization.value("placement").toObject().contains("sequence://2"));
        QCOMPARE(there.sequences.size(), 2);
        const int movedId = there.sequences.last().id;
        QCOMPARE(there.sequences.last().name, QStringLiteral("Selects"));
        QVERIFY(there.media.contains("/m/b.mp4"));
        QCOMPARE(there.organization.value("bins").toArray().size(), 1);
        QCOMPARE(there.organization.value("placement").toObject().value(QString("sequence://%1").arg(movedId)).toInt(),
                 there.organization.value("bins").toArray()[0].toObject().value("id").toInt());
        QCOMPARE(timeline.library().size(), 1);

        // Reference it back: it plays here and follows Episode 2.
        const int local = production.referenceSequence(two, movedId);
        QVERIFY(local > 0);
        QCOMPARE(timeline.library().size(), 2);
        QVERIFY(production.references().contains(QString::number(local)));
        QTest::qWait(30);
        there.sequences.last().state.clips.first().label = 4;
        QVERIFY(Project::writeFile(two, there, &error));
        production.refresh();
        bool followed = false;
        for (const SequenceEntry &entry : timeline.library())
            if (entry.id == local)
                followed = entry.state.clips.first().label == 4;
        QVERIFY(followed);
        QVERIFY(production.breakReference(local));
        QVERIFY(production.references().isEmpty());

        QVERIFY(!production.removeProject(one)); // open
        QVERIFY(production.removeProject(two));
        QVERIFY(QFileInfo::exists(QDir(folder).filePath("Removed Projects/Episode 2.a1edit")));
        project.newProject();
        QVERIFY(!production.active());
    }

    void assetLibrarySharesItemsThroughItsFolder()
    {
        QTemporaryDir dir;
        MediaPool pool;
        Timeline timeline(&pool);
        AssetLibrary library(&timeline, &pool);
        library.setFolder(dir.filePath("lib"));
        library.setAuthor("Ana");
        QVERIFY(!library.addPalette("Brand", {"#ff0000", "not a color", "#00FF00"}).isEmpty());
        QImage logo(32, 16, QImage::Format_RGB32);
        logo.fill(Qt::blue);
        QVERIFY(logo.save(dir.filePath("logo.png")));
        const QString logoId = library.addFile(dir.filePath("logo.png"));
        QVERIFY(!logoId.isEmpty());
        QCOMPARE(library.item(logoId).value("type").toString(), QStringLiteral("image"));
        QVERIFY(QFileInfo::exists(library.item(logoId).value("file").toString()));

        // A graphic and a text style from the timeline.
        QJsonObject text{{"type", "text"}, {"enabled", true}, {"strings", QJsonObject{{"text", "Hello"}, {"color", "#ffffff"}}}};
        const int graphic = timeline.addGraphic(QJsonArray{text}, 0, 60, "Lower third");
        QVERIFY(graphic > 0);
        const QString graphicId = library.addClip(graphic);
        QCOMPARE(library.item(graphicId).value("type").toString(), QStringLiteral("graphic"));
        timeline.editWith("style", [](TimelineState &s) {
            Effect look;
            look.type = "text";
            look.strings.insert("font", "Inter");
            look.strings.insert("color", "#112233");
            s.textStyles.append({7, "Title", look});
        });
        const QString styleId = library.addTextStyle(7);
        QCOMPARE(library.item(styleId).value("color").toString(), QStringLiteral("#112233"));

        // Another machine on the same folder sees all of it.
        MediaPool otherPool;
        Timeline other(&otherPool);
        AssetLibrary shared(&other, &otherPool);
        shared.setFolder(dir.filePath("lib"));
        QCOMPARE(shared.items().size(), 4);
        QVariantMap palette;
        for (const QVariant &v : shared.items())
            if (v.toMap().value("type") == "colors")
                palette = v.toMap();
        QCOMPARE(palette.value("colors").toStringList(), (QStringList{"#ff0000", "#00ff00"}));
        QCOMPARE(palette.value("author").toString(), QStringLiteral("Ana"));

        // Using items: a text style comes in once, a graphic and an image land on the timeline.
        const int style = shared.importTextStyle(styleId);
        QVERIFY(style > 0);
        QCOMPARE(shared.importTextStyle(styleId), style);
        QCOMPARE(other.state().textStyles.size(), 1);
        const int placed = shared.insert(graphicId, 30);
        QVERIFY(placed > 0);
        QCOMPARE(other.clip(placed).value("kind").toString(), QStringLiteral("title"));
        QVERIFY(!shared.applyColor("not a color", placed, 0));
        QVERIFY(shared.insert(logoId, 200) > 0);
        QVERIFY(otherPool.paths().contains(shared.item(logoId).value("file").toString()));

        QVERIFY(shared.remove(logoId));
        library.refresh();
        QCOMPARE(library.items().size(), 3);
    }

    void keyframesInterpolateOnSourceTime()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 4), -1, -1, 0, 0, 3, false);
        QVERIFY(state.setAnimated(a[0], 1, "opacity", true, 0));
        QVERIFY(state.setParam(a[0], 1, "opacity", 0, 30));
        QCOMPARE(state.find(a[0])->param("opacity", "opacity", 15, -1), 50.0);
        // Splitting keeps the animation on the content.
        const QList<int> right = state.split({a[0]}, 20);
        const Clip *piece = state.find(right[0]);
        QCOMPARE(piece->param("opacity", "opacity", piece->sourceAt(25), -1), 100.0 / 6);
        QVERIFY(state.toggleKey(a[0], 1, "opacity", 30));
        QCOMPARE(state.find(a[0])->effect("opacity")->params["opacity"].keys.size(), 1);
    }

    void speedChangesDurationAndSourceMapping()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 4), 0, 2'000'000, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 4), -1, -1, 60, 0, 3, false);
        QVERIFY(state.setSpeed(a, 2.0, false, true));
        QCOMPARE(state.find(a[0])->duration, 30);
        QCOMPARE(state.find(b[0])->start, 30); // rippled
        QCOMPARE(state.find(a[0])->sourceAt(10), 20.0);
        QVERIFY(state.setSpeed(a, 2.0, true, true));
        QCOMPARE(state.find(a[0])->sourceAt(0), 58.0);
        // Slower without ripple can't run into the neighbor.
        QVERIFY(!state.setSpeed(a, 0.5, false, false) || state.find(a[0])->duration == 30);
    }

    void titlesAndNestedSequencesRender()
    {
        TimelineState inner = TimelineState::makeDefault();
        const int title = inner.placeTitle(0, 0, 30, "Hello");
        QVERIFY(title > 0);
        QVERIFY(inner.setString(title, 0, "color", "#ff0000"));
        inner.find(title)->effect("text")->params["size"].value = 300;
        SequenceSet set;
        set.root = 1;
        set.sequences.insert(2, inner);
        TimelineState outer = TimelineState::makeDefault();
        outer.place(fakeMedia("sequence://2", 1), -1, -1, 0, 0, 3, false);
        set.sequences.insert(1, outer);
        Compositor compositor(RenderOptions{false});
        const FrameLayers frame = compositor.layers(set, 5, 0.5);
        QCOMPARE(frame.layers.size(), 1);
        QCOMPARE(frame.layers[0].kind, Layer::Nested);
        QCOMPARE(frame.layers[0].nested->layers.size(), 1);
        const QImage image = Compositor::flatten(frame, QSize(320, 180));
        bool red = false;
        for (int x = 60; x < 260 && !red; ++x)
            red = QColor(image.pixel(x, 90)).red() > 150;
        QVERIFY(red);
    }

    void copyPasteAndInsert()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const QVariantList ids = timeline.placeMedia(m_colors, 0);
        QVERIFY(timeline.addEffect(ids, "bw"));
        QVERIFY(timeline.copySelection());
        QVERIFY(timeline.paste(30, false));
        QCOMPARE(timeline.rowCount(), 4);
        QCOMPARE(timeline.duration(), 60);
        QVERIFY(timeline.paste(0, true));
        QCOMPARE(timeline.duration(), 90);
    }

    void multipleSequencesUndoAcrossTabs()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        timeline.placeMedia(m_colors, 0);
        const int second = timeline.newSequence("B", 1280, 720, 25, 1);
        QCOMPARE(timeline.activeSequence(), second);
        QCOMPARE(timeline.frameWidth(), 1280);
        QVERIFY(timeline.placeMedia(QString("sequence://%1").arg(second), 0).isEmpty()); // not inside itself
        QCOMPARE(timeline.placeMedia("sequence://1", 0).size(), 2);
        timeline.openSequence(1);
        QCOMPARE(timeline.rowCount(), 2);
        timeline.undo(); // the nest happened in B: undo shows B again
        QCOMPARE(timeline.activeSequence(), second);
        QCOMPARE(timeline.rowCount(), 0);
        QCOMPARE(timeline.scene().sequences.size(), 2);
    }

    void exportRendersEffectsOnGpuOrCpu()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(info, -1, -1, 0, 0, 3, false);
        state.addEffect(ids[0], "bw");
        const QString out = m_media.filePath("fx.mp4");
        for (const bool gpu : {true, false}) {
            QString error, renderer;
            QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, gpu, {}, &renderer),
                     qPrintable(error));
            VideoDecoder decoder(out, false);
            const QColor c(decoder.frameAt(300'000).pixel(32, 24));
            // Black & White turns pure red into a dark grey on either renderer.
            QVERIFY2(qAbs(c.red() - c.green()) < 25 && c.red() > 20 && c.red() < 120, qPrintable(c.name() + " " + renderer));
        }
    }

    void captionsBurnInAndSrt()
    {
        TimelineState state = TimelineState::makeDefault();
        // SubRip in, with Windows line ends and a comma for milliseconds.
        const QString srt = "1\r\n00:00:00,500 --> 00:00:01,500\r\nHello there\r\n\r\n"
                            "2\r\n00:00:02,000 --> 00:00:03,000\r\nTwo lines\r\nof text\r\n";
        QCOMPARE(state.addSrt(srt), 2);
        QCOMPARE(state.captions.size(), 2);
        QCOMPARE(state.captions[0].start, state.usToFrames(500'000));
        QCOMPARE(state.captions[1].text, QString("Two lines\nof text"));
        QVERIFY(state.captionAt(state.usToFrames(1'000'000)));
        QVERIFY(!state.captionAt(state.usToFrames(1'800'000)));
        // And out again, then back in, unchanged.
        TimelineState again = TimelineState::makeDefault();
        QCOMPARE(again.addSrt(state.toSrt()), 2);
        QCOMPARE(again.captions[1].text, state.captions[1].text);
        QCOMPARE(TimelineState::fromJson(state.toJson()).captions, state.captions);

        // Burned in: the bottom of a black frame gets the caption's box
        // and white text.
        const int at = int(state.usToFrames(1'000'000));
        Compositor compositor;
        const QImage frame = Compositor::flatten(compositor.layers(state, at, 1.0), QSize(320, 180));
        int bright = 0;
        for (int y = 120; y < 180; ++y)
            for (int x = 0; x < 320; ++x)
                bright += QColor(frame.pixel(x, y)).value() > 200;
        QVERIFY2(bright > 20, qPrintable(QString::number(bright)));
        state.showCaptions = false;
        const QImage hidden = Compositor::flatten(compositor.layers(state, at, 1.0), QSize(320, 180));
        QCOMPARE(QColor(hidden.pixel(160, 165)).value(), 0);
    }

    void countingLeader()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.placeSynthetic("leader", 0, 0, state.tracks.size() - 1, 8 * 30);
        QCOMPARE(ids.size(), 2); // picture and the 2-pop
        // Counting: grey with the sweep; after the 2, black.
        const QImage counting = Compositor::leaderImage(QSize(320, 180), 0.5, 30);
        QVERIFY(QColor(counting.pixel(5, 5)).value() > 50);
        QVERIFY(QColor(Compositor::leaderImage(QSize(320, 180), 7, 30).pixel(160, 90)).value() < 5);
        // The pop sounds at six seconds, for one frame, and nowhere else.
        Compositor compositor;
        std::vector<float> audio(4800 * 2);
        compositor.mixAudio(state, 6 * 48000, 1600, audio.data());
        float peak = 0;
        for (int i = 0; i < 1600 * 2; ++i)
            peak = std::max(peak, std::abs(audio[i]));
        QVERIFY(peak > 0.2f);
        compositor.mixAudio(state, 3 * 48000, 4800, audio.data());
        peak = 0;
        for (float v : audio)
            peak = std::max(peak, std::abs(v));
        QCOMPARE(peak, 0.0f);

        // An 11-second leader from New Item: the target alone for three
        // seconds, then 8 in its numeral color; blips at every second start.
        TimelineState eleven = TimelineState::makeDefault();
        const QVariantMap item{{"numeralColor", "#ff0000"}, {"backgroundColor", "#0000ff"}, {"cueBlipAllSeconds", true}};
        const QList<int> leader = eleven.placeSynthetic("leader", 0, 0, eleven.tracks.size() - 1, 11 * 30, item);
        QCOMPARE(eleven.find(leader[0])->item.value("numeralColor").toString(), QString("#ff0000"));
        const Compositor::LeaderStyle style = Compositor::LeaderStyle::from(item);
        const QImage start = Compositor::leaderImage(QSize(320, 180), 1, 30, 11, style);
        auto reds = [](const QImage &image) {
            int n = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    n += QColor(image.pixel(x, y)).red() > 200 && QColor(image.pixel(x, y)).green() < 60;
            return n;
        };
        QVERIFY(QColor(start.pixel(5, 5)).blue() > 200);
        QCOMPARE(reds(start), 0);
        QVERIFY(reds(Compositor::leaderImage(QSize(320, 180), 3.5, 30, 11, style)) > 50);
        QVERIFY(QColor(Compositor::leaderImage(QSize(320, 180), 9.5, 30, 11, style).pixel(160, 90)).value() < 5);
        auto loudAt = [&](double seconds) {
            std::vector<float> buffer(800 * 2);
            compositor.mixAudio(eleven, qint64(seconds * 48000), 800, buffer.data());
            float p = 0;
            for (float v : buffer)
                p = std::max(p, std::abs(v));
            return p;
        };
        QVERIFY(loudAt(9) > 0.2f);  // the 2-pop
        QVERIFY(loudAt(5) > 0.2f);  // a second start
        QCOMPARE(loudAt(5.5), 0.0f);
    }

    void rollingTitles()
    {
        TimelineState state = TimelineState::makeDefault();
        const int id = state.placeTitle(0, 0, 100, "Credits");
        QVERIFY(id);
        Clip *clip = state.find(id);
        clip->effects.append(effects::make("roll"));
        const QSizeF frame(state.width, state.height);
        // Roll, starting and ending off screen: below the frame at the
        // start, above it at the end, halfway through at the middle.
        const QPointF first = Compositor::rollOffset(*clip, 0, 0, frame);
        const QPointF last = Compositor::rollOffset(*clip, 100, 0, frame);
        QVERIFY2(first.y() > state.height / 2.0, qPrintable(QString("%1 %2 %3").arg(first.y()).arg(clip->effects.size()).arg(clip->effects.first().type)));
        QVERIFY(last.y() < -state.height / 2.0 + 200);
        QCOMPARE(first.x(), 0.0);
        const QPointF middle = Compositor::rollOffset(*clip, 50, 0, frame);
        QVERIFY(std::abs(middle.y() - (first.y() + last.y()) / 2) < 1);
        // Crawl left moves sideways.
        clip->effect("roll")->params["mode"] = Param{1, {}};
        QVERIFY(Compositor::rollOffset(*clip, 0, 0, frame).x() > Compositor::rollOffset(*clip, 100, 0, frame).x());
    }

    void dropFrameTimecode()
    {
        TimelineState state = TimelineState::makeDefault();
        state.setFormat(1920, 1080, 30000, 1001);
        QVERIFY(state.usesDropFrame());
        // The first minute skips ;00 and ;01; every tenth minute doesn't.
        QCOMPARE(state.timecode(1799), QString("00:00:59;29"));
        QCOMPARE(state.timecode(1800), QString("00:01:00;02"));
        QCOMPARE(state.timecode(17982), QString("00:10:00;00"));
        QCOMPARE(state.framesFromTimecode(0, 1, 0, 2), qint64(1800));
        QCOMPARE(state.framesFromTimecode(0, 10, 0, 0), qint64(17982));
        // An hour of 29.97 drop-frame is 107892 frames, exactly an hour.
        QCOMPARE(state.framesFromTimecode(1, 0, 0, 0), qint64(107892));
        state.dropFrame = false;
        QCOMPARE(state.timecode(1800), QString("00:01:00:00"));
        state.setFormat(1920, 1080, 25, 1);
        QVERIFY(!state.usesDropFrame());
    }

    void multicamSyncAndAngles()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Camera 2: the same shot with its sound half a second later.
        const QString late = m_media.filePath("late.mp4");
        QVERIFY(ffmpeg({"-i", m_colors, "-af", "adelay=500|500", "-c:v", "copy", "-c:a", "aac", late}));
        MediaPool pool;
        pool.load({m_colors, late}, {});
        Timeline timeline(&pool);
        const int id = timeline.createMulticam({m_colors, late}, "Interview", true);
        QVERIFY(id > 0);
        const TimelineState &cams = timeline.scene().sequences.value(id);
        QVERIFY(cams.multicam);
        // Lined up by sound: camera 1 starts half a second after camera 2.
        qint64 start1 = -1, start2 = -1;
        for (const Clip &c : cams.clips)
            if (c.video)
                (c.path == m_colors ? start1 : start2) = c.start;
        QVERIFY2(std::abs((start1 - start2) - cams.usToFrames(500'000)) <= 1,
                 qPrintable(QString("%1 %2").arg(start1).arg(start2)));
        // Nested, it shows one angle; switching cuts to the other.
        const QVariantList placed = timeline.placeMedia(QString("sequence://%1").arg(id), 0);
        QVERIFY(!placed.isEmpty());
        const int clip = timeline.multicamClipAt(8);
        QVERIFY(clip);
        QCOMPARE(timeline.multicamAngles(clip, 8).size(), 2);
        QVERIFY(timeline.switchAngle(clip, 8, 1));
        int angles = 0;
        for (const Clip &c : timeline.state().clips)
            if (c.kind == "sequence" && c.video)
                angles += c.angle;
        QCOMPARE(angles, 1); // split at 8: the first part on camera 1, the rest on camera 2
        // Rendering a nested multicam draws a single camera.
        Compositor compositor(RenderOptions{false});
        const FrameLayers layers = compositor.layers(timeline.scene(), 9, 1.0);
        QCOMPARE(layers.layers.size(), 1);
        QCOMPARE(layers.layers[0].nested->layers.size(), 1);
    }

    void attachAndBuildProxies()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        QTemporaryDir cache;
        Compositor::setCacheDirectory(cache.path());
        ProxyManager proxies;
        // Attach: a file made elsewhere stands in at once.
        QVERIFY(proxies.attach(m_colors, m_colors));
        QCOMPARE(proxies.status(m_colors), QString("ready"));
        QVERIFY(proxies.remove(m_colors));
        // Build as ProRes Proxy.
        proxies.setCodec("prores");
        proxies.setHeight(180);
        proxies.create({m_colors});
        QTRY_COMPARE_WITH_TIMEOUT(proxies.status(m_colors), QString("ready"), 30'000);
        QCOMPARE(MediaInfo::probe(Compositor::proxyPathFor(m_colors)).videoCodec, QString("prores"));
    }

    void frameBlending()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors); // red, then green, a second each at 10 fps
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false).first();
        QVERIFY(state.setSpeed({id}, 0.5, false, false));
        // Frame 19 at half speed is source frame 9.5: halfway from the last
        // red frame to the first green one.
        Compositor sampling(RenderOptions{false});
        const QColor sampled = Compositor::flatten(sampling.layers(state, 19, 1.0), QSize(64, 48)).pixelColor(32, 24);
        state.find(id)->interpolation = 1;
        Compositor blending(RenderOptions{false});
        const QColor blended = Compositor::flatten(blending.layers(state, 19, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(sampled.green() < 80 || sampled.red() < 80, qPrintable(sampled.name()));
        QVERIFY2(blended.red() > 70 && blended.green() > 70, qPrintable(blended.name()));
    }

    void interpretFootage()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        const MediaInfo native = MediaInfo::probe(m_colors); // 10 fps, three seconds
        pool.interpret({m_colors}, 5, 1);                     // assumed 5 fps: half speed
        const MediaInfo slow = *pool.info(m_colors);
        QCOMPARE(slow.fps(), 5.0);
        QVERIFY(std::abs(slow.durationUs - native.durationUs * 2) < 50'000);
        // Placed now, the clip is twice as long and frame 15 (1.5 s in the
        // sequence) shows what was at 0.75 s: still the red first second.
        Timeline timeline(&pool);
        timeline.placeMedia(m_colors, 0);
        Compositor compositor(RenderOptions{false});
        const int at = int(timeline.state().usToFrames(1'500'000));
        const QColor c = Compositor::flatten(compositor.layers(timeline.state(), at, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(c.red() > 150 && c.green() < 100, qPrintable(c.name()));
        // And back.
        pool.interpret({m_colors}, 0, 1);
        QCOMPARE(pool.info(m_colors)->fps(), native.fps());
        QCOMPARE(MediaInfo::interpretation(m_colors), 1.0);
    }

    void syntheticAsAdjustmentLayer()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Clip > Adjustment Layer on a Color Matte: instead of covering the
        // red clip below, its Black & White greys it.
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const QVariantList made = timeline.addSynthetic("matte", 0, 5, {});
        QVERIFY(!made.isEmpty());
        const int matte = made.first().toInt();
        const int v1 = timeline.state().find(matte)->track, v2 = timeline.state().trackOfKind(true, 2);
        int picture = 0;
        for (const QVariant &id : timeline.placeMedia(m_colors, 0, v2))
            if (timeline.state().find(id.toInt())->video)
                picture = id.toInt();
        QVERIFY(picture);
        // The matte above the picture.
        auto stacked = [&]() {
            TimelineState s = timeline.state();
            s.find(matte)->track = v2;
            s.find(picture)->track = v1;
            return s;
        };
        TimelineState state = stacked();
        Compositor compositor(RenderOptions{false});
        auto pixel = [&](const TimelineState &s) { return Compositor::flatten(compositor.layers(s, 2, 1.0), QSize(64, 48)).pixelColor(32, 24); };
        const QColor covered = pixel(state);
        QVERIFY2(covered.blue() > covered.red(), qPrintable(covered.name())); // the matte's blue
        QVERIFY(timeline.setItemSettings(matte, {{"adjustmentLayer", true}}));
        QVERIFY(timeline.addEffect({matte}, "bw"));
        const QColor grey = pixel(stacked());
        QVERIFY2(std::abs(grey.red() - grey.green()) < 12 && std::abs(grey.green() - grey.blue()) < 12 && grey.red() > 20,
                 qPrintable(grey.name()));
    }

    void subclipsAndOffline()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        const QString key = pool.makeSubclip(m_colors, "Green part", 1'000'000, 2'000'000);
        QVERIFY(key.startsWith("subclip://"));
        QCOMPARE(pool.subclips().size(), 1);
        // Placing the subclip's stretch puts green on the timeline.
        Timeline timeline(&pool);
        const QVariantMap sub = pool.subclips().first().toMap();
        const QVariantList ids = timeline.placeMedia(sub["path"].toString(), 0, -1, false, sub["inUs"].toLongLong(), sub["outUs"].toLongLong());
        QVERIFY(!ids.isEmpty());
        Compositor compositor(RenderOptions{false});
        QColor c = Compositor::flatten(compositor.layers(timeline.state(), 2, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(c.green() > 150 && c.red() < 100, qPrintable(c.name()));
        // Offline: drawn as offline (not green), and listed for linking.
        pool.makeOffline({m_colors});
        QVERIFY(pool.offlinePaths().contains(m_colors));
        Compositor fresh(RenderOptions{false});
        c = Compositor::flatten(fresh.layers(timeline.state(), 2, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(!(c.green() > 150 && c.red() < 100), qPrintable(c.name()));
        // Both survive saving the project's organization.
        const QJsonObject saved = pool.organization();
        MediaPool again;
        again.load({m_colors}, {});
        again.setOrganization(saved);
        QCOMPARE(again.subclips().size(), 1);
        QVERIFY(again.isForcedOffline(m_colors));
        again.makeOffline({});
        Compositor::setForcedOffline({});
    }

    void importFoldersAsBins()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        QTemporaryDir work;
        QDir(work.path()).mkpath("Shoot/Day 1");
        QVERIFY(QFile::copy(m_colors, work.filePath("Shoot/a.mp4")));
        QVERIFY(QFile::copy(m_tone, work.filePath("Shoot/Day 1/b.wav")));
        QFile(work.filePath("Shoot/notes.txt")).open(QIODevice::WriteOnly);
        MediaPool pool;
        pool.importFiles({work.filePath("Shoot")});
        QTRY_COMPARE_WITH_TIMEOUT(pool.count(), 2, 10'000);
        QCOMPARE(pool.bins().size(), 2);
        const int shoot = pool.binOf(work.filePath("Shoot/a.mp4"));
        QCOMPARE(pool.binName(shoot), QString("Shoot"));
        const int day = pool.binOf(work.filePath("Shoot/Day 1/b.wav"));
        QCOMPARE(pool.binName(day), QString("Day 1"));
        QCOMPARE(pool.binParent(day), shoot);
    }

    void essentialSound()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_tone}, {});
        Timeline timeline(&pool);
        const QVariantList ids = timeline.placeMedia(m_tone, 0);
        QVERIFY(!ids.isEmpty());
        int audio = 0;
        for (const QVariant &id : ids)
            if (!timeline.state().find(id.toInt())->video)
                audio = id.toInt();
        QVERIFY(audio);
        // Loudness: matching lands within a dB of the target.
        const double before = timeline.measureLoudness(audio);
        QVERIFY2(before > -40 && before < 0, qPrintable(QString::number(before)));
        // The panel's background measurement agrees, and only the latest
        // request answers.
        QSignalSpy measured(&timeline, &Timeline::loudnessMeasured);
        timeline.measureLoudnessLater(audio);
        timeline.measureLoudnessLater(audio);
        QTRY_COMPARE(measured.size(), 1);
        QCOMPARE(measured.first().at(0).toInt(), audio);
        QVERIFY(std::abs(measured.first().at(1).toDouble() - before) < 1e-9);
        QTest::qWait(200);
        QCOMPARE(measured.size(), 1);
        QCOMPARE(timeline.matchLoudness({audio}, -23), 1);
        const double level = timeline.state().find(audio)->effect("volume")->params["level"].value;
        QVERIFY2(std::abs(before + level - (-23)) < 0.01, qPrintable(QString::number(level)));

        // Ducking: a dialogue clip from frame 10 to 30 dips this one there.
        TimelineState state = timeline.state();
        Clip talk = *state.find(audio);
        QVERIFY(timeline.setClipValue({audio}, "soundType", "music"));
        QCOMPARE(timeline.state().find(audio)->soundType, QString("music"));
        // A second copy on another audio track, tagged dialogue.
        const QVariantList second = timeline.placeMedia(m_tone, 10, timeline.state().find(audio)->track + 1);
        int dialogue = 0;
        for (const QVariant &id : second)
            if (timeline.state().find(id.toInt()) && !timeline.state().find(id.toInt())->video)
                dialogue = id.toInt();
        if (dialogue) {
            QVERIFY(timeline.setClipValue({dialogue}, "soundType", "dialogue"));
            QCOMPARE(timeline.duck({audio}, 18, 5), 1);
            const Param &duckLevel = timeline.state().find(audio)->effect("volume")->params["level"];
            QVERIFY(duckLevel.keys.size() >= 2);
            const Clip *m = timeline.state().find(audio);
            QVERIFY(duckLevel.at(m->sourceAt(20)) < duckLevel.at(m->sourceAt(2)) - 10);
        }

        // Breakout to Mono: a mono tone has nothing to split; told it has
        // two channels, left stays here and right goes on the next track.
        const int clips = timeline.state().clips.size();
        QVERIFY(!timeline.breakoutToMono(audio));
        QVERIFY(timeline.breakoutToMono(audio, 2));
        QCOMPARE(timeline.state().clips.size(), clips + 1);
        QCOMPARE(timeline.state().find(audio)->channels, 1);
        QCOMPARE(timeline.state().clips.last().channels, 2);
        Q_UNUSED(talk)
    }

    void nestInSourceMonitor()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A nested sequence opened in the Source monitor: it plays there
        // with its own marks, and edits into the open sequence as a nest.
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        Player program, source;
        Session session(&pool, &timeline, &program, &source);
        const int first = timeline.activeSequence();
        QVERIFY(!timeline.placeMedia(m_colors, 0).isEmpty());
        const int length = int(timeline.state().duration());
        const int second = timeline.newSequence("Edit", timeline.state().width, timeline.state().height, timeline.state().fpsNum, timeline.state().fpsDen);
        QVERIFY(second > 0 && timeline.activeSequence() == second);
        session.loadSource(QString("sequence://%1").arg(first));
        QCOMPARE(session.sourcePath(), QString("sequence://%1").arg(first));
        QVERIFY(!session.sourceName().isEmpty());
        QCOMPARE(int(source.duration()), length);
        source.seek(2);
        session.markSourceIn();
        source.seek(length / 2);
        session.markSourceOut();
        QCOMPARE(session.sourceIn(), qint64(2));
        QCOMPARE(session.sourceOut(), qint64(length / 2 + 1));
        QVERIFY(session.editSource(false));
        bool nested = false;
        for (const Clip &c : timeline.state().clips)
            nested |= c.kind == "sequence" && c.video && c.duration == length / 2 - 1;
        QVERIFY(nested);
    }

    void sequenceAsIndividualClips()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // With nests off, a sequence placed in another brings its clips (in
        // its marked range) rather than one nested clip.
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const int first = timeline.activeSequence();
        QVERIFY(!timeline.placeMedia(m_colors, 0).isEmpty());
        const qint64 length = timeline.state().duration();
        const int second = timeline.newSequence("Edit", timeline.state().width, timeline.state().height, timeline.state().fpsNum, timeline.state().fpsDen);
        QVERIFY(second > 0);
        const QString path = QString("sequence://%1").arg(first);
        timeline.setProperty("nestSequences", false);
        const QVariantList ids = timeline.placeMedia(path, 10, -1, false, timeline.state().framesToUs(5), timeline.state().framesToUs(15));
        QCOMPARE(ids.size(), 2);
        for (const QVariant &id : ids) {
            const Clip *c = timeline.state().find(id.toInt());
            QVERIFY(c && c->kind != "sequence" && c->path == m_colors);
            QCOMPARE(c->start, qint64(10));
            QCOMPARE(c->duration, qint64(10));
            QCOMPARE(c->in, qint64(5));
        }
        // Nests on: one nested clip per stream.
        timeline.setProperty("nestSequences", true);
        const QVariantList nested = timeline.placeMedia(path, 100);
        QVERIFY(!nested.isEmpty());
        QCOMPARE(timeline.state().find(nested.first().toInt())->kind, QString("sequence"));
        QCOMPARE(timeline.state().find(nested.first().toInt())->duration, length);
    }

    void placeOneStream()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Drag Video Only / Drag Audio Only: one side of the media, on the
        // track it's dropped on or the patched one.
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        auto kinds = [&](const QVariantList &ids) {
            QPair<int, int> n{0, 0};
            for (const QVariant &id : ids)
                (timeline.state().find(id.toInt())->video ? n.first : n.second)++;
            return n;
        };
        QCOMPARE(kinds(timeline.placeMedia(m_colors, 0, -1, false, -1, -1, 0, 1)), qMakePair(1, 0));
        QCOMPARE(kinds(timeline.placeMedia(m_colors, 100, -1, false, -1, -1, 0, 2)), qMakePair(0, 1));
        const int v2 = timeline.state().trackOfKind(true, 2);
        QCOMPARE(kinds(timeline.placeMedia(m_colors, 200, v2, false, -1, -1, 0, 1)), qMakePair(1, 0));
        QCOMPARE(kinds(timeline.placeMedia(m_colors, 300)), qMakePair(1, 1));
    }

    void mediaAudioChannelFormat()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Stereo media: the preference keeps it one clip; Modify > Audio
        // Channels set to mono makes a clip per channel, and it's saved.
        const QString stereo = m_media.filePath("stereo.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=440:d=1:sample_rate=48000", "-ac", "2", stereo}));
        MediaPool pool;
        pool.load({stereo}, {});
        Timeline timeline(&pool);
        auto audioCount = [&] {
            int n = 0;
            for (const Clip &c : timeline.state().clips)
                n += !c.video;
            return n;
        };
        QVERIFY(!timeline.placeMedia(stereo, 0).isEmpty());
        QCOMPARE(audioCount(), 1);
        QCOMPARE(pool.audioFormat(stereo), -1);
        pool.setAudioFormat({stereo}, 1);
        QCOMPARE(pool.audioFormat(stereo), 1);
        QVERIFY(!timeline.placeMedia(stereo, 100).isEmpty());
        QCOMPARE(audioCount(), 3);
        const QJsonObject saved = pool.organization();
        MediaPool again;
        again.load({stereo}, {});
        again.setOrganization(saved);
        QCOMPARE(again.audioFormat(stereo), 1);
        pool.setAudioFormat({stereo}, -1);
        QCOMPARE(pool.audioFormat(stereo), -1);
    }

    void masterClipSpeed()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const QList<int> plain = [&] { QList<int> l; for (const QVariant &v : timeline.placeMedia(m_colors, 0)) l.append(v.toInt()); return l; }();
        QVERIFY(!plain.isEmpty());
        const qint64 natural = timeline.state().find(plain.first())->duration;
        // 50% on the master clip: new instances run twice as long, reversed;
        // the one already placed keeps its speed.
        pool.setMasterSpeed({m_colors}, 0.5, true);
        QCOMPARE(pool.masterSpeed(m_colors), 0.5);
        const QVariantList placed = timeline.placeMedia(m_colors, 300);
        QVERIFY(!placed.isEmpty());
        for (const QVariant &v : placed) {
            const Clip *clip = timeline.state().find(v.toInt());
            QVERIFY(std::abs(clip->speed - 0.5) < 0.01);
            QVERIFY(clip->reverse);
            QVERIFY(std::abs(clip->duration - natural * 2) <= 1);
        }
        QCOMPARE(timeline.state().find(plain.first())->speed, 1.0);
        // Saved with the project's media; 100% forward clears it.
        MediaPool again;
        again.load({m_colors}, {});
        again.setOrganization(pool.organization());
        QCOMPARE(again.masterSpeed(m_colors), 0.5);
        QVERIFY(again.masterReverse(m_colors));
        pool.setMasterSpeed({m_colors}, 1, false);
        QVERIFY(!pool.organization().value("masterSpeed").toObject().contains(m_colors));
    }

    void duckAgainstTypesAndSensitivity()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A clip that sounds for a second, falls silent for one, then sounds again.
        const QString gap = m_media.filePath("gap.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "aevalsrc=if(between(t\\,1\\,2)\\,0\\,0.5*sin(2*PI*300*t)):d=3:s=48000", gap}));
        MediaPool pool;
        pool.load({m_tone, gap}, {});
        Timeline timeline(&pool);
        auto audioOf = [&](const QVariantList &ids) {
            for (const QVariant &id : ids)
                if (const Clip *c = timeline.state().find(id.toInt()); c && !c->video)
                    return id.toInt();
            return 0;
        };
        const int music = audioOf(timeline.placeMedia(m_tone, 0));
        QVERIFY(music);
        const int sfx = audioOf(timeline.placeMedia(gap, 0, timeline.state().find(music)->track + 1));
        QVERIFY(sfx);
        QVERIFY(timeline.setClipValue({music}, "soundType", "music"));
        QVERIFY(timeline.setClipValue({sfx}, "soundType", "sfx"));
        // Against dialogue only there's nothing to duck under.
        QCOMPARE(timeline.duck({music}, 18, 3), 0);
        // Against SFX, the whole clip without a sensitivity...
        QCOMPARE(timeline.duck({music}, 18, 3, {"sfx"}), 1);
        const double fps = timeline.state().fps();
        auto levelAt = [&](double seconds) {
            const Clip *m = timeline.state().find(music);
            return m->effect("volume")->params["level"].at(m->sourceAt(seconds * fps));
        };
        QVERIFY(levelAt(1.5) < -10);
        // ...and listening, only where it sounds: up again in its silent second.
        QCOMPARE(timeline.duck({music}, 18, 3, {"sfx"}, 5), 1);
        QVERIFY2(levelAt(0.5) > -19 && levelAt(0.5) < -10 && levelAt(1.6) > -1,
                 qPrintable(QString("%1 %2").arg(levelAt(0.5)).arg(levelAt(1.6))));
    }

    void envelopeFollowerWritesVolumeKeys()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // The key sounds, falls silent for its middle second, sounds again.
        const QString gap = m_media.filePath("follow-gap.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "aevalsrc=if(between(t\\,1\\,2)\\,0\\,0.5*sin(2*PI*300*t)):d=3:s=48000", gap}));
        MediaPool pool;
        pool.load({m_tone, gap}, {});
        Timeline timeline(&pool);
        auto audioOf = [&](const QVariantList &ids) {
            for (const QVariant &id : ids)
                if (const Clip *c = timeline.state().find(id.toInt()); c && !c->video)
                    return id.toInt();
            return 0;
        };
        const int key = audioOf(timeline.placeMedia(gap, 0));
        QVERIFY(key);
        const int music = audioOf(timeline.placeMedia(m_tone, 0, timeline.state().find(key)->track + 1));
        QVERIFY(music);
        QCOMPARE(timeline.followEnvelope({music}, 12, false), 0);   // nothing to follow
        const double fps = timeline.state().fps();
        auto levelAt = [&](double seconds) {
            const Clip *m = timeline.state().find(music);
            return m->effect("volume")->params["level"].at(m->sourceAt(seconds * fps));
        };
        // Ducking: down while the key sounds, back up in its silence.
        QCOMPARE(timeline.followEnvelope({key, music}, 12, false), 1);
        QVERIFY2(levelAt(0.5) < -10 && levelAt(1.6) > -1, qPrintable(QString("%1 %2").arg(levelAt(0.5)).arg(levelAt(1.6))));
        QVERIFY(timeline.state().find(key)->effect("volume")->params["level"].keys.isEmpty());
        // Following: the other way round, and replacing the keys, not adding.
        QCOMPARE(timeline.followEnvelope({music, key}, 24, true), 1);
        QVERIFY2(levelAt(0.5) > -4 && levelAt(1.6) < -20, qPrintable(QString("%1 %2").arg(levelAt(0.5)).arg(levelAt(1.6))));
    }

    void dehummerLearnsTheHum()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // 60 Hz hum with three harmonics under some noise.
        const QString humFile = m_media.filePath("hum60.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "aevalsrc=0.2*sin(2*PI*60*t)+0.1*sin(2*PI*120*t)+0.08*sin(2*PI*180*t)+0.02*(random(0)-0.5):d=3:s=48000", humFile}));
        MediaPool pool;
        pool.load({humFile}, {});
        Timeline timeline(&pool);
        int id = 0;
        for (const QVariant &v : timeline.placeMedia(humFile, 0))
            if (const Clip *c = timeline.state().find(v.toInt()); c && !c->video)
                id = c->id;
        QVERIFY(id);
        QVERIFY(timeline.addEffect({id}, "dehummer"));
        const Clip *clip = timeline.state().find(id);
        int index = -1;
        for (int i = 0; i < clip->effects.size(); ++i)
            if (clip->effects[i].type == "dehummer")
                index = i;
        QVERIFY(index >= 0);
        QVERIFY(timeline.captureNoiseProfile(id, index) > 1);
        const Effect &fx = timeline.state().find(id)->effects[index];
        QCOMPARE(fx.params.value("frequency").value, 1.0);   // 60 Hz
        QCOMPARE(fx.params.value("harmonics").value, 3.0);
    }

    void conformedAudio()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Six channels of AAC (5.1), a different tone on each, at 44.1 kHz.
        const QString aac = m_media.filePath("conform-51.m4a");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i",
                        "aevalsrc=0.5*sin(2*PI*220*t)|0.5*sin(2*PI*330*t)|0.5*sin(2*PI*440*t)|0.2*sin(2*PI*60*t)|0.5*sin(2*PI*550*t)|0.5*sin(2*PI*660*t):d=3:s=44100:c=5.1",
                        "-c:a", "aac", aac}));
        QTemporaryDir cache;
        conform::setOptions(false, cache.path());
        const QString cfa = conform::fileFor(aac, 48000);
        QVERIFY(cfa.startsWith(cache.path() + "/conformed/"));
        QVERIFY(conform::ready(aac, 48000).isEmpty());
        {
            AudioDecoder first(aac);
            QVERIFY(first.isOpen() && !first.conformed());
        }
        conform::waitForAll();
        QCOMPARE(conform::ready(aac, 48000), cfa);
        QVERIFY(conform::ready(aac, 44100).isEmpty());

        // The .cfa plays the same audio, sample for sample, folded the same
        // way, and a single channel picked out matches too.
        AudioDecoder direct(aac), conformed(aac);
        QVERIFY(conformed.conformed());
        QCOMPARE(conformed.channelCount(), 6);
        const auto compare = [&](qint64 at) {
            std::vector<float> a(4800 * 2), b(4800 * 2);
            direct.read(at, 4800, a.data());
            conformed.read(at, 4800, b.data());
            double diff = 0, energy = 0;
            for (size_t i = 0; i < a.size(); ++i) {
                diff = std::max(diff, double(std::abs(a[i] - b[i])));
                energy += a[i] * a[i];
            }
            return std::make_pair(diff, energy);
        };
        for (qint64 at : {qint64(0), qint64(48000), qint64(96000 + 123), qint64(24000)}) {
            const auto [diff, energy] = compare(at);
            QVERIFY2(diff < 1e-4, qPrintable(QString("at %1: %2").arg(at).arg(diff)));
            QVERIFY(energy > 1);
        }
        direct.setPick(2);
        conformed.setPick(2);
        QVERIFY(compare(30000).first < 1e-4);

        // A changed original is conformed again rather than read stale.
        QFile touch(aac);
        QVERIFY(touch.open(QIODevice::ReadWrite));
        QVERIFY(touch.setFileTime(QDateTime::currentDateTime().addSecs(60), QFileDevice::FileModificationTime));
        touch.close();
        QVERIFY(conform::ready(aac, 48000).isEmpty());
        conform::setOptions(false, QString());
    }

    void responsiveTime()
    {
        Clip clip;
        clip.kind = "title";
        clip.duration = 100;
        QCOMPARE(clip.responsiveFrames(42), 42.0); // nothing set: plain time
        clip.item = {{"introFrames", 20}, {"outroFrames", 10}, {"responsiveLength", 100}, {"responsiveIn", 0}};
        QCOMPARE(clip.responsiveFrames(42), 42.0); // at the authored length nothing moves
        // Made longer: the intro holds at the start, the outro at the end,
        // and the middle stretches between them.
        clip.duration = 170;
        QCOMPARE(clip.responsiveFrames(5), 5.0);
        QCOMPARE(clip.responsiveFrames(19), 19.0);
        QCOMPARE(clip.responsiveFrames(165), 95.0);
        QCOMPARE(clip.responsiveFrames(160), 90.0);
        QCOMPARE(clip.responsiveFrames(90), 20 + 70 * 70.0 / 140.0);
        // Made shorter: the outro still ends with the clip.
        clip.duration = 50;
        QCOMPARE(clip.responsiveFrames(49), 99.0);
        QCOMPARE(clip.responsiveFrames(10), 10.0);
        QVERIFY(clip.responsiveFrames(30) >= 20 && clip.responsiveFrames(30) <= 90);
        // Shorter than intro and outro together: no middle, no jump back.
        clip.duration = 25;
        QCOMPARE(clip.responsiveFrames(24), 99.0);
        QCOMPARE(clip.responsiveFrames(10), 10.0);
    }

    void captionImportFormats()
    {
        const QVector<captionexport::Cue> cues{{1.0, 3.5, "Hello there"},
                                               {4.0, 6.0, "Café, señor ♪\nSecond line"},
                                               {8.25, 10.0, "The end"}};
        for (const QString &format : captionexport::formats()) {
            const QByteArray bytes = captionexport::write(format, cues, 25, false, "Test");
            QCOMPARE(captionimport::detect("captions." + captionexport::extension(format), bytes), format);
            QCOMPARE(captionimport::detect("unnamed", bytes), format == "srt" ? QString("srt") : format);
            const QVector<captionexport::Cue> back = captionimport::read(bytes, format);
            QVERIFY2(back.size() == cues.size(), qPrintable(format + ": " + QString::number(back.size())));
            // 608 shows each caption when it's whole, a frame or two around
            // the time; the others are exact to the frame.
            const double slack = format == "scc" || format == "mcc" ? 0.15 : 0.05;
            for (int i = 0; i < cues.size(); ++i) {
                QVERIFY2(std::abs(back[i].start - cues[i].start) < slack,
                         qPrintable(QString("%1 #%2 start %3").arg(format).arg(i).arg(back[i].start)));
                QVERIFY2(std::abs(back[i].end - cues[i].end) < slack,
                         qPrintable(QString("%1 #%2 end %3").arg(format).arg(i).arg(back[i].end)));
                QString expected = cues[i].text;
                if (format == "stl")
                    expected.replace(QChar(0x266a), '?'); // no ♪ in ISO 6937
                QCOMPARE(back[i].text, expected);
            }
        }
        // WebVTT without hours, with cue settings and tags.
        const QVector<captionexport::Cue> vtt = captionimport::read(
            "WEBVTT\n\nNOTE a comment\n\n00:01.500 --> 00:03.000 align:start\n<v Ann><i>Hi</i> you</v>\n", "vtt");
        QCOMPARE(vtt.size(), 1);
        QCOMPARE(vtt[0].text, QString("Hi you"));
        QCOMPARE(vtt[0].start, 1.5);
        // DFXP with frame and tick times and a duration.
        const QVector<captionexport::Cue> dfxp = captionimport::read(
            "<tt xmlns=\"http://www.w3.org/ns/ttml\" xmlns:ttp=\"http://www.w3.org/ns/ttml#parameter\" ttp:frameRate=\"25\" ttp:tickRate=\"10000000\">"
            "<body><div><p begin=\"00:00:02:12\" end=\"00:00:04:00\">One<br/>Two</p>"
            "<p begin=\"50000000t\" dur=\"1.5s\"><span>Three</span></p></div></body></tt>", "xml");
        QCOMPARE(dfxp.size(), 2);
        QCOMPARE(dfxp[0].start, 2.48);
        QCOMPARE(dfxp[0].text, QString("One\nTwo"));
        QCOMPARE(dfxp[1].start, 5.0);
        QCOMPARE(dfxp[1].end, 6.5);
        // Roll-up 608: each carriage return shows the lines so far.
        const QByteArray rollUp = "Scenarist_SCC V1.0\n\n00:00:01:00\t9425 9425 94ad 94ad 9470 9470 c8e9 2080\n\n"
                                  "00:00:03:00\t94ad 94ad 9470 9470 d4f7 ef80\n\n00:00:05:00\t942c 942c\n";
        const QVector<captionexport::Cue> rolled = captionimport::read(rollUp, "scc");
        QVERIFY(rolled.size() >= 2);
        QCOMPARE(rolled[0].text, QString("Hi"));
        QCOMPARE(rolled.back().text, QString("Hi\nTwo"));
        QVERIFY(std::abs(rolled.back().end - 5.0 * 1001 / 1000) < 0.1);

        // Through the timeline: an STL file with a start of programme.
        QByteArray stl = captionexport::write("stl", cues, 25, false, "T");
        stl.replace(256, 8, "00000000");
        QTemporaryDir dir;
        const QString path = dir.filePath("in.stl");
        QFile out(path);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(stl);
        out.close();
        MediaPool pool;
        Timeline timeline(&pool);
        QCOMPARE(timeline.importSrt(path), 3);
    }

    void timeRemapping()
    {
        Clip clip;
        clip.video = true;
        clip.start = 100;
        clip.in = 50;
        clip.duration = 300;
        clip.effects = {effects::make("motion"), effects::make("opacity"), effects::make("timeRemap")};
        QVERIFY(clip.effect("timeRemap"));
        // New video clips get it fixed, after Opacity.
        TimelineState state = TimelineState::makeDefault();
        const int placed = state.place(fakeMedia("/tmp/remap.mp4", 2), -1, -1, 0, 0, 3, false).first();
        QCOMPARE(state.find(placed)->effects[2].type, QString("timeRemap"));
        QVERIFY(!clip.remap());                  // 100%: plain time
        QCOMPARE(clip.sourceAt(110), 60.0);
        // A steady 50%: half a source frame a frame.
        Param &speed = clip.effect("timeRemap")->params["speed"];
        speed.value = 50;
        QVERIFY(clip.remap());
        QCOMPARE(clip.sourceAt(110), 55.0);
        QCOMPARE(clip.frameAt(55), 110.0);
        // A ramp from 100% at the In to 300% 100 source frames on, then held.
        speed.setKey(50, 100, 0);
        speed.setKey(150, 300, 0);
        double last = -1;
        for (double f = 100; f < 400; f += 7) {
            const double s = clip.sourceAt(f);
            QVERIFY2(s > last, qPrintable(QString("%1 -> %2").arg(f).arg(s)));
            QVERIFY2(std::abs(clip.frameAt(s) - f) < 1e-6, qPrintable(QString("%1 -> %2 -> %3").arg(f).arg(s).arg(clip.frameAt(s))));
            last = s;
        }
        // The ramp takes 100 ln 3 / 2 frames, about 54.9, then 3 source
        // frames a frame.
        QVERIFY(std::abs(clip.frameAt(150) - (100 + 100 * std::log(3.0) / 2)) < 1e-6);
        QVERIFY(std::abs(clip.sourceAt(clip.frameAt(150) + 10) - 180) < 1e-6);
        QVERIFY(std::abs(clip.sourceAt(101) - 51) < 0.02); // starts at normal speed
        // Hold keys step the speed.
        speed.keys.clear();
        speed.setKey(50, 100, 1);
        speed.setKey(60, 25, 1);
        QCOMPARE(clip.sourceAt(110), 60.0);
        QCOMPARE(clip.sourceAt(114), 61.0);
        // Audio and reversed clips don't remap.
        clip.reverse = true;
        QVERIFY(!clip.remap());
    }

    void masterClipEffects()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const QVariantList ids = timeline.placeMedia(m_colors, 0);
        QVERIFY(ids.size() >= 1);
        const int video = ids[0].toInt();
        const QString path = timeline.state().find(video)->path;
        QVERIFY(timeline.addMasterEffect(path, "bw"));
        QVERIFY(!timeline.addMasterEffect(path, "motion")); // fixed effects stay the clip's
        QCOMPARE(timeline.masterEffects(path).size(), 1);
        // Every clip of that media gets it ahead of its own effects.
        QVERIFY(timeline.addEffect({video}, "blur"));
        Clip scratch;
        const Clip &shown = timeline.state().withMasterEffects(*timeline.state().find(video), scratch);
        QStringList types;
        for (const Effect &e : shown.effects)
            types.append(e.type);
        QCOMPARE(types, (QStringList{"motion", "opacity", "timeRemap", "bw", "blur"}));
        // Its audio clip doesn't take a video effect.
        if (ids.size() > 1) {
            Clip audioScratch;
            const Clip *audio = timeline.state().find(ids[1].toInt());
            QCOMPARE(&timeline.state().withMasterEffects(*audio, audioScratch), audio);
        }
        // It renders: the colour bars come out gray.
        Compositor compositor(RenderOptions{false});
        QImage frame = Compositor::flatten(compositor.layers(timeline.state(), 5, 0.25), QSize(160, 90));
        const QColor c(frame.pixel(20, 45));
        QVERIFY2(std::abs(c.red() - c.green()) < 8 && std::abs(c.green() - c.blue()) < 8, qPrintable(c.name()));
        // Off for the media, and on again.
        QVERIFY(timeline.setMasterEffectsEnabled({path}, false));
        QVERIFY(!timeline.masterEffectsEnabled(path));
        frame = Compositor::flatten(compositor.layers(timeline.state(), 5, 0.25), QSize(160, 90));
        const QColor colored(frame.pixel(20, 45));
        QVERIFY2(std::abs(colored.red() - colored.blue()) > 30 || std::abs(colored.red() - colored.green()) > 30, qPrintable(colored.name()));
        QVERIFY(timeline.setMasterEffectsEnabled({path}, true));
        // Amount at 0 leaves the colour; past the range it clamps.
        QVERIFY(timeline.setMasterParam(path, 0, "amount", 0));
        frame = Compositor::flatten(compositor.layers(timeline.state(), 5, 0.25), QSize(160, 90));
        const QColor none(frame.pixel(20, 45));
        QVERIFY2(std::abs(none.red() - none.blue()) > 30 || std::abs(none.red() - none.green()) > 30, qPrintable(none.name()));
        QVERIFY(timeline.setMasterParam(path, 0, "amount", 500));
        QCOMPARE(timeline.masterEffects(path)[0].toMap().value("params").toList()[0].toMap().value("value").toDouble(), 100.0);
        // A new sequence shares them; saved and loaded they come back.
        const int second = timeline.newSequence("Two", 1920, 1080, 30, 1, 3, 3);
        QVERIFY(second > 0);
        QCOMPARE(timeline.masterEffects(path).size(), 1);
        const TimelineState loaded = TimelineState::fromJson(timeline.state().toJson());
        QCOMPARE(loaded.masterEffects.value(path).size(), 1);
        // Undo takes the effect off.
        timeline.openSequence(1);
        QVERIFY(timeline.removeMasterEffect(path, 0));
        QVERIFY(timeline.masterEffects(path).isEmpty());
        timeline.undo();
        QCOMPARE(timeline.masterEffects(path).size(), 1);
    }

    void remixMusic()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // 20 s of "music": a four-note phrase, one note a second, played five times.
        const QString song = m_media.filePath("song.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i",
                        "aevalsrc=0.4*sin(2*PI*t*(220+110*floor(mod(t\\,4))))*(0.3+0.7*exp(-4*mod(t\\,1))):d=20:s=44100", song}));
        const remix::Jump jump = remix::find(song, 0, 20, 12);
        QVERIFY(jump.valid());
        QVERIFY2(std::abs(jump.to - jump.from - 8) < 0.06, qPrintable(QString("%1 %2").arg(jump.from).arg(jump.to)));
        QVERIFY2(jump.score > 0.9, qPrintable(QString::number(jump.score)));
        // A shift that isn't a whole phrase still lands on a matching beat.
        const remix::Jump odd = remix::find(song, 0, 20, 14);
        QVERIFY(odd.valid());

        MediaPool pool;
        pool.load({song}, {});
        Timeline timeline(&pool);
        int id = 0;
        for (const QVariant &v : timeline.placeMedia(song, 0))
            if (const Clip *c = timeline.state().find(v.toInt()); c && !c->video)
                id = v.toInt();
        QVERIFY(id);
        const double fps = timeline.state().fps();
        const qint64 length = timeline.state().find(id)->duration;
        QVERIFY(std::abs(length - 20 * fps) <= 1);
        QVERIFY(timeline.remix(id, qint64(12 * fps)));
        QCOMPARE(timeline.undoText(), QString("Remix"));
        qint64 total = 0;
        int parts = 0;
        for (const Clip &c : timeline.state().clips)
            if (!c.video && c.path == song) {
                total += c.duration;
                ++parts;
            }
        QCOMPARE(parts, 2);
        QCOMPARE(total, qint64(12 * fps));
        const Clip *first = timeline.state().find(id);
        QVERIFY(first->transOut > 0);
        // Longer than it is: it jumps back and repeats a phrase.
        timeline.undo();
        QVERIFY(timeline.remix(id, qint64(28 * fps)));
        total = 0;
        for (const Clip &c : timeline.state().clips)
            if (!c.video && c.path == song)
                total += c.duration;
        QCOMPARE(total, qint64(28 * fps));
    }

    void stereoPairsFromMultichannel()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Four mono channels, each its own level: 0.1, 0.2, 0.3, 0.4.
        const QString quad = m_media.filePath("quad.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i",
                        "aevalsrc=0.1*sin(2*PI*500*t)|0.2*sin(2*PI*500*t)|0.3*sin(2*PI*500*t)|0.4*sin(2*PI*500*t):c=quad:d=1:s=48000", quad}));
        MediaPool pool;
        pool.load({quad}, {});
        Timeline timeline(&pool);
        EditPrefs prefs;
        prefs.multiAsStereo = true;
        timeline.setEditPrefs(prefs);
        QVERIFY(!timeline.placeMedia(quad, 0).isEmpty());
        QVector<const Clip *> parts;
        for (const Clip &c : timeline.state().clips)
            if (!c.video && c.path == quad)
                parts.append(&c);
        QCOMPARE(parts.size(), 2);
        QCOMPARE(parts[0]->channels, Clip::PairChannel);
        QCOMPARE(parts[1]->channels, Clip::PairChannel + 1);
        QCOMPARE(parts[1]->layout(), 2);
        QVERIFY(parts[0]->track != parts[1]->track);
        // The second pair plays channel 3 on the left and 4 on the right.
        TimelineState only = timeline.state();
        const int keep = parts[1]->id;
        only.clips.erase(std::remove_if(only.clips.begin(), only.clips.end(), [&](const Clip &c) { return c.id != keep; }), only.clips.end());
        Compositor compositor;
        std::vector<float> audio(4800 * 2);
        compositor.mixAudio(only, 4800, 4800, audio.data());
        float left = 0, right = 0;
        for (int i = 0; i < 4800; ++i) {
            left = std::max(left, std::abs(audio[i * 2]));
            right = std::max(right, std::abs(audio[i * 2 + 1]));
        }
        QVERIFY2(std::abs(left - 0.3f) < 0.06f && std::abs(right - 0.4f) < 0.06f, qPrintable(QString("%1 %2").arg(left).arg(right)));
    }

    void ixmlChannelNames()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A two-channel recording with a sound recorder's iXML at the end.
        const QString wav = m_media.filePath("ixml.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=300:d=0.5", "-ac", "2", wav}));
        QFile file(wav);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QByteArray xml = "<BWFXML><TRACK_LIST><TRACK_COUNT>2</TRACK_COUNT>"
                         "<TRACK><CHANNEL_INDEX>1</CHANNEL_INDEX><INTERLEAVE_INDEX>1</INTERLEAVE_INDEX><NAME>BOOM</NAME></TRACK>"
                         "<TRACK><CHANNEL_INDEX>2</CHANNEL_INDEX><INTERLEAVE_INDEX>2</INTERLEAVE_INDEX><NAME>LAV 1</NAME></TRACK>"
                         "</TRACK_LIST></BWFXML>";
        if (xml.size() % 2)
            xml.append(' ');
        file.seek(file.size());
        const quint32 size = quint32(xml.size());
        file.write("iXML");
        file.write(reinterpret_cast<const char *>(&size), 4);
        file.write(xml);
        const quint32 riff = quint32(file.size() - 8);
        file.seek(4);
        file.write(reinterpret_cast<const char *>(&riff), 4);
        file.close();
        QCOMPARE(mediameta::ixmlTrackNames(wav), (QStringList{"BOOM", "LAV 1"}));
        // The file still plays.
        AudioDecoder decoder(wav);
        QVERIFY(decoder.isOpen());
    }

    void submixesAndSends()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_tone);
        TimelineState state = TimelineState::makeDefault();
        int audioTrack = -1;
        for (const int id : state.place(info, -1, -1, 0, 0, 3, false))
            if (!state.find(id)->video)
                audioTrack = state.find(id)->track;
        QVERIFY(audioTrack >= 0);
        auto peak = [&](const TimelineState &s) {
            Compositor compositor;
            std::vector<float> buffer(4800 * 2);
            compositor.mixAudio(s, 9600, 4800, buffer.data());
            float p = 0;
            for (float v : buffer)
                p = std::max(p, std::abs(v));
            return p;
        };
        const float direct = peak(state);
        QVERIFY2(direct > 0.05f, qPrintable(QString::number(direct)));
        // Routed through a submix at unity: the same level.
        state.submixes.append(Track{false});
        QVERIFY(state.setTrackFlag(audioTrack, "output", 0));
        QVERIFY(std::abs(peak(state) - direct) < 0.01f);
        // Muting the submix silences what feeds it.
        state.submixes[0].muted = true;
        QCOMPARE(peak(state), 0.0f);
        // A post-fader send at unity alongside the Mix output doubles it.
        state.submixes[0].muted = false;
        QVERIFY(state.setTrackFlag(audioTrack, "output", -1));
        state.bus(audioTrack)->sends.append(Send{0, 0, false});
        QVERIFY(std::abs(peak(state) - direct * 2) < 0.02f);
        // It all survives saving.
        const TimelineState back = TimelineState::fromJson(state.toJson());
        QCOMPARE(back.submixes.size(), 1);
        QCOMPARE(back.tracks[audioTrack].sends.size(), 1);
    }

    // ---- Audio preferences and hardware ----------------------------------------------

    void outputMapping()
    {
        const float stereo[4] = {0.5f, -0.25f, 1.0f, 0.75f};
        float out[12];
        // Six channels, left on center (2) and right on rear right (5).
        AudioFeed::mapChannels(stereo, 2, out, 6, 2, 5);
        QCOMPARE(out[2], 0.5f);
        QCOMPARE(out[5], -0.25f);
        QCOMPARE(out[0], 0.0f);
        QCOMPARE(out[6 + 2], 1.0f);
        QCOMPARE(out[6 + 5], 0.75f);
        // Both on one speaker: summed at half each.
        AudioFeed::mapChannels(stereo, 2, out, 2, 0, 0);
        QCOMPARE(out[0], 0.125f);
        QCOMPARE(out[1], 0.0f);
        // None: silent.
        AudioFeed::mapChannels(stereo, 2, out, 2, -1, 1);
        QCOMPARE(out[0], 0.0f);
        QCOMPARE(out[1], -0.25f);
    }

    void masterAutomation()
    {
        // The Mix track: volume automation written, followed, moved,
        // deleted, saved, and ignored with the mode off.
        MediaPool pool;
        Timeline timeline(&pool);
        const int mix = TimelineState::kMasterBus;
        QVERIFY(timeline.setMasterVolume(-3));
        QCOMPARE(timeline.masterVolumeAt(50), -3.0);
        QVERIFY(timeline.writeTrackAutomation(mix, "volume", -12, 0));
        QVERIFY(timeline.writeTrackAutomation(mix, "volume", 0, 100));
        QVERIFY(!timeline.writeTrackAutomation(mix, "pan", 10, 0));
        QCOMPARE(timeline.trackAutomationKeys(mix, "volume").size(), 2);
        QVERIFY(std::abs(timeline.masterVolumeAt(50) - -6.0) < 1e-6);
        QVERIFY(timeline.moveTrackAutomationKey(mix, "volume", 100, 200, 0));
        QVERIFY(std::abs(timeline.masterVolumeAt(100) - -6.0) < 1e-6);
        const TimelineState loaded = TimelineState::fromJson(timeline.state().toJson());
        QCOMPARE(loaded.masterAuto.keys.size(), 2);
        QVERIFY(timeline.setTrackAutomation(mix, "off"));
        QCOMPARE(timeline.masterAutomation(), QString("off"));
        QCOMPARE(timeline.masterVolumeAt(50), -3.0);
        QVERIFY(timeline.setTrackAutomation(mix, "read"));
        QVERIFY(timeline.removeTrackAutomationKey(mix, "volume", 0));
        QCOMPARE(timeline.trackAutomationKeys(mix, "volume").size(), 1);
        QVERIFY(timeline.clearTrackAutomation(mix));
        QCOMPARE(timeline.masterVolumeAt(50), -3.0);
    }

    void effectChainsCopyBetweenTracksAndClips()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("chain.wav");
        QVERIFY(audioprocess::writeWav(path, sine(440, 0.3, 48000 * 2), 48000));
        MediaPool pool;
        pool.load({path}, {});
        Timeline timeline(&pool);
        QList<int> audio;
        for (int i = 0; i < timeline.state().tracks.size(); ++i)
            if (!timeline.state().tracks[i].video)
                audio.append(i);
        QVERIFY(audio.size() >= 2);
        const int a = audio[0], b = audio[1];
        QVERIFY(timeline.setTrackEffect(a, 0, "delay"));
        QVERIFY(timeline.setTrackEffectParam(a, 0, "time", 400));
        QVERIFY(timeline.setTrackEffect(a, 1, "compressor"));
        const QJsonArray chain = timeline.trackEffectsJson(a);
        QCOMPARE(chain.size(), 2);
        // Replace, then fill the free slots up to five.
        QVERIFY(timeline.setTrackEffect(b, 0, "reverb"));
        QVERIFY(timeline.pasteTrackEffects(b, chain, true));
        QCOMPARE(timeline.state().tracks[b].effects.size(), 2);
        QCOMPARE(timeline.state().tracks[b].effects[0].type, QString("delay"));
        QCOMPARE(timeline.state().tracks[b].effects[0].params.value("time").value, 400.0);
        QVERIFY(timeline.pasteTrackEffects(b, chain, false));
        QVERIFY(timeline.pasteTrackEffects(b, chain, false));
        QCOMPARE(timeline.state().tracks[b].effects.size(), 5);
        timeline.undo();
        QCOMPARE(timeline.state().tracks[b].effects.size(), 4);
        // A clip's chain leaves out its intrinsic effects and its keys.
        int clip = -1;
        for (const QVariant &id : timeline.placeMedia(path, 0))
            clip = id.toInt();
        QVERIFY(clip >= 0);
        QVERIFY(timeline.clipAudioEffectsJson(clip).isEmpty());
        QVERIFY(timeline.applyEffects({clip}, chain, "Paste Effect Chain"));
        const QJsonArray fromClip = timeline.clipAudioEffectsJson(clip);
        QCOMPARE(fromClip.size(), 2);
        QVERIFY(timeline.pasteTrackEffects(b, fromClip, true));
        QCOMPARE(timeline.state().tracks[b].effects.size(), 2);
        // The same chain again changes nothing.
        QVERIFY(!timeline.pasteTrackEffects(b, fromClip, true));
        // Nothing usable to paste: no change.
        QVERIFY(!timeline.pasteTrackEffects(a, QJsonArray(), true));
    }

    void safeDuringWrite()
    {
        // Safe During Write on a track's fader, pan and an insert effect's
        // parameter, and on the Mix fader: set, saved and cleared; insert
        // effect parameters take automation points that the bus follows.
        MediaPool pool;
        Timeline timeline(&pool);
        int a = -1;
        for (int i = 0; i < timeline.state().tracks.size(); ++i)
            if (!timeline.state().tracks[i].video && a < 0)
                a = i;
        QVERIFY(a >= 0);
        QVERIFY(!timeline.trackSafe(a, "volume"));
        QVERIFY(timeline.setTrackSafe(a, "volume", true));
        QVERIFY(!timeline.setTrackSafe(a, "volume", true));
        QVERIFY(timeline.setTrackSafe(a, "fx:0:mix", true));
        QVERIFY(timeline.setTrackSafe(TimelineState::kMasterBus, "volume", true));
        QVERIFY(!timeline.setTrackSafe(TimelineState::kMasterBus, "pan", true));
        const TimelineState loaded = TimelineState::fromJson(timeline.state().toJson());
        QCOMPARE(loaded.tracks[a].safe, QStringList({"volume", "fx:0:mix"}));
        QVERIFY(loaded.masterSafe);
        QVERIFY(timeline.setTrackSafe(a, "volume", false));
        QVERIFY(!timeline.trackSafe(a, "volume"));
        QVERIFY(timeline.trackSafe(a, "fx:0:mix"));

        QVERIFY(timeline.setTrackEffect(a, 0, "delay"));
        QVERIFY(timeline.writeTrackEffectAutomation(a, 0, "mix", 0, 0));
        QVERIFY(timeline.writeTrackEffectAutomation(a, 0, "mix", 100, 100));
        QVERIFY(!timeline.writeTrackEffectAutomation(a, 0, "nope", 1, 0));
        QVERIFY(!timeline.writeTrackEffectAutomation(a, 3, "mix", 1, 0));
        auto paramAt = [&](double time, const QString &key) {
            for (const QVariant &p : timeline.trackEffects(a, time).first().toMap()["params"].toList())
                if (p.toMap()["key"].toString() == key)
                    return p.toMap();
            return QVariantMap();
        };
        const QVariantMap mid = paramAt(50, "mix");
        QCOMPARE(mid["key"].toString(), QString("mix"));
        QVERIFY(mid["automated"].toBool());
        QVERIFY(std::abs(mid["value"].toDouble() - 50) < 1e-6);
        // Clearing keeps the value where the playhead is.
        QVERIFY(timeline.clearTrackAutomation(a, 25));
        const QVariantMap after = paramAt(90, "mix");
        QVERIFY(!after["automated"].toBool());
        QVERIFY(std::abs(after["value"].toDouble() - 25) < 1e-6);
    }

    void transcriptFillersAndPauses()
    {
        // Word times from whisper.cpp's full JSON (tokens) and Whisper's
        // word_timestamps; filler words; and words spread over a segment
        // when the engine gave none.
        const QByteArray cpp = R"({"transcription":[{"offsets":{"from":0,"to":3000},"text":" So um, we start.",
            "tokens":[{"text":"[_BEG_]","offsets":{"from":0,"to":0}},{"text":" So","offsets":{"from":0,"to":400}},
                      {"text":" um","offsets":{"from":500,"to":900}},{"text":",","offsets":{"from":900,"to":950}},
                      {"text":" we","offsets":{"from":1000,"to":1200}},{"text":" st","offsets":{"from":1200,"to":1400}},
                      {"text":"art.","offsets":{"from":1400,"to":1800}},{"text":"[_TT_90]","offsets":{"from":3000,"to":3000}}]}]})";
        const QVariantList parsed = Transcriber::parseWhisperCpp(cpp);
        QCOMPARE(parsed.size(), 1);
        const QVariantList words = parsed[0].toMap()["words"].toList();
        QCOMPARE(words.size(), 4);
        QCOMPARE(words[1].toMap()["text"].toString(), QString("um,"));
        QCOMPARE(words[3].toMap()["text"].toString(), QString("start."));
        QCOMPARE(words[3].toMap()["start"].toDouble(), 1.2);
        QCOMPARE(words[3].toMap()["end"].toDouble(), 1.8);
        const QVariantList py = Transcriber::parseWhisper(R"({"segments":[{"start":0,"end":2,"text":" Uh yes",
            "words":[{"word":" Uh","start":0.1,"end":0.4},{"word":" yes","start":0.6,"end":1.0}]}]})");
        QCOMPARE(py[0].toMap()["words"].toList().size(), 2);
        for (const char *filler : {"um", "Um,", "uhh", "Ummm...", "uh", "er", "erm", "ah", "hmm", "mm-hmm", "mhm"})
            QVERIFY2(Transcriber::isFiller(filler), filler);
        for (const char *word : {"umbrella", "under", "a", "her", "hum", "the", "", "..."})
            QVERIFY2(!Transcriber::isFiller(word), word);
        const QVariantList spread = Transcriber::wordsOf({{"start", 1.0}, {"end", 2.0}, {"text", "abc d"}});
        QCOMPARE(spread.size(), 2);
        QCOMPARE(spread[0].toMap()["end"].toDouble(), 1.0 + 4.0 / 6.0);
        QVERIFY(spread[1].toMap()["estimated"].toBool());

        // On a sequence: a clip of the file at 30 fps, 10 frames in, at
        // frame 100. The transcript is read from beside the media.
        QTemporaryDir dir;
        const QString media = dir.filePath("talk.wav");
        QFile file(media);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
        file.close();
        const QJsonArray segments{
            QJsonObject{{"start", 0.0}, {"end", 3.0}, {"text", "So um we start"}, {"speaker", 1},
                        {"words", QJsonArray{QJsonObject{{"start", 0.5}, {"end", 0.8}, {"text", "So"}},
                                             QJsonObject{{"start", 1.0}, {"end", 1.3}, {"text", "um"}},
                                             QJsonObject{{"start", 1.4}, {"end", 1.6}, {"text", "we"}},
                                             QJsonObject{{"start", 1.7}, {"end", 2.0}, {"text", "start"}}}}},
            QJsonObject{{"start", 4.0}, {"end", 5.0}, {"text", "Uh okay"}, {"speaker", 1},
                        {"words", QJsonArray{QJsonObject{{"start", 4.0}, {"end", 4.3}, {"text", "Uh"}},
                                             QJsonObject{{"start", 4.5}, {"end", 5.0}, {"text", "okay"}}}}}};
        QFile store(media + ".transcript.json");
        QVERIFY(store.open(QIODevice::WriteOnly));
        store.write(QJsonDocument(QJsonObject{{"media", media}, {"modified", QFileInfo(media).lastModified().toString(Qt::ISODate)},
                                              {"segments", segments}}).toJson());
        store.close();
        MediaPool pool;
        Timeline timeline(&pool);
        int a = -1, v = -1;
        for (int i = 0; i < timeline.state().tracks.size(); ++i) {
            if (!timeline.state().tracks[i].video && a < 0)
                a = i;
            if (timeline.state().tracks[i].video && v < 0)
                v = i;
        }
        QVERIFY(a >= 0 && v >= 0);
        const double fps = timeline.state().fps();
        QCOMPARE(fps, 30.0);
        QVERIFY(timeline.editWith("setup", [&](TimelineState &state) {
            for (const bool video : {false, true}) {
                Clip clip;
                clip.id = state.nextId++;
                clip.path = media;
                clip.video = video;
                clip.track = video ? v : a;
                clip.start = 100;
                clip.in = 10;
                clip.duration = 170;
                state.clips.append(clip);
            }
        }));
        Transcriber transcriber(&timeline);
        Transcriber::Options options;
        options.cache = "nextToMedia";
        transcriber.setOptions(options);
        const QVariantList lines = transcriber.sequenceTranscript();
        QCOMPARE(lines.size(), 2);
        // "um" at 1.0-1.3 s: source frames 30-39, sequence 120-129.
        const QVariantList fillers = transcriber.fillerWords();
        QCOMPARE(fillers.size(), 2);
        QCOMPARE(fillers[0].toMap()["start"].toLongLong(), 120LL);
        QCOMPARE(fillers[0].toMap()["end"].toLongLong(), 129LL);
        // Pauses of a second or more: between "start" (ends 2.0 s, frame
        // 150) and "Uh" (4.0 s, frame 210).
        const QVariantList pauses = transcriber.pauses(1.0);
        QCOMPARE(pauses.size(), 1);
        QCOMPARE(pauses[0].toMap()["start"].toLongLong(), 150LL);
        QCOMPARE(pauses[0].toMap()["end"].toLongLong(), 210LL);
        QCOMPARE(transcriber.pauses(0.25).size(), 1);
        QCOMPARE(transcriber.pauses(0.15).size(), 3); // 0.8-1.0 and 4.3-4.5 s count now; 1.3-1.4 s still not
        // Deleting the pauses (less two frames a side) ripples everything up
        // by 56 frames, picture and sound alike, as one undo.
        const qint64 before = timeline.state().duration();
        QCOMPARE(transcriber.deletePauses(1.0, 2), 1);
        QCOMPARE(timeline.state().duration(), before - 56);
        QCOMPARE(transcriber.pauses(1.0).size(), 0);
        // The filler words go the same way, both in one edit.
        QCOMPARE(transcriber.deleteFillerWords(), 2);
        QCOMPARE(transcriber.fillerWords().size(), 0);
        QCOMPARE(timeline.state().duration(), before - 56 - 9 - 9);
        int clips = 0;
        for (const Clip &clip : timeline.state().clips)
            clips += clip.video ? 1 : 0;
        QCOMPARE(clips, 4); // cut three times
        timeline.undo();
        QCOMPARE(transcriber.fillerWords().size(), 2);
    }

    void separateCrosstalk()
    {
        // The spans alone: mic 0 hears mic 1 as bleed for frames 10-29; a
        // 2-frame gap closes, a 1-frame blip goes, silence is left alone.
        QVector<float> a(60, -60.0f), b(60, -60.0f);
        for (int f = 0; f < 10; ++f)
            a[f] = -12;
        for (int f = 10; f < 30; ++f) {
            a[f] = -35;
            b[f] = f == 20 || f == 21 ? -60 : -12; // a breath in B's line
        }
        a[45] = -35;
        b[45] = -12; // one frame: too short to dip for
        const auto spans = Timeline::crosstalkSpans({a, b}, 0, 6);
        QCOMPARE(spans.size(), 1);
        QCOMPARE(spans[0].first, 10);
        QCOMPARE(spans[0].second, 30);
        const auto other = Timeline::crosstalkSpans({a, b}, 1, 6);
        QCOMPARE(other.size(), 1); // B hears A over frames 0-9
        QCOMPARE(other[0].first, 0);
        QCOMPARE(other[0].second, 10);

        // On a sequence: two mono mics, A speaking for the first second
        // and B for the next, each faint in the other's; then a quiet one.
        QTemporaryDir dir;
        auto writeMic = [&](const QString &name, bool firstSpeaks) {
            const int rate = 48000;
            QByteArray pcm;
            for (int i = 0; i < rate * 3; ++i) {
                const int second = i / rate;
                const double amp = second == 2 ? 0.0005 : (second == 0) == firstSpeaks ? 0.5 : 0.02;
                const qint16 v = qint16(std::sin(2 * M_PI * (firstSpeaks ? 220 : 330) * i / rate) * amp * 32767);
                pcm.append(reinterpret_cast<const char *>(&v), 2);
            }
            QAudioFormat format;
            format.setSampleRate(rate);
            format.setChannelCount(1);
            format.setSampleFormat(QAudioFormat::Int16);
            QFile f(dir.filePath(name));
            if (!f.open(QIODevice::WriteOnly))
                return QString();
            f.write(VoiceOver::wavHeader(format, pcm.size()));
            f.write(pcm);
            return f.fileName();
        };
        const QString micA = writeMic("a.wav", true), micB = writeMic("b.wav", false);
        MediaPool pool;
        Timeline timeline(&pool);
        QList<int> audio;
        for (int i = 0; i < timeline.state().tracks.size(); ++i)
            if (!timeline.state().tracks[i].video)
                audio.append(i);
        QVERIFY(audio.size() >= 2);
        QVariantList ids;
        QVERIFY(timeline.editWith("setup", [&](TimelineState &state) {
            for (int m = 0; m < 2; ++m) {
                Clip clip;
                clip.id = state.nextId++;
                clip.path = m == 0 ? micA : micB;
                clip.video = false;
                clip.track = audio[m];
                clip.duration = 90;
                clip.channels = 3;
                clip.effects.append(effects::make("volume"));
                state.clips.append(clip);
                ids.append(clip.id);
            }
        }));
        QCOMPARE(timeline.separateCrosstalk({ids[0]}), 0); // one mic alone: nothing to compare
        QCOMPARE(timeline.separateCrosstalk(ids, 18, 6, 2), 2);
        auto volumeAt = [&](int id, double frame) {
            const Clip *clip = timeline.state().find(id);
            return clip->effect("volume") ? const_cast<Clip *>(clip)->effect("volume")->params["level"].at(clip->sourceAt(frame)) : 999.0;
        };
        QCOMPARE(volumeAt(ids[0].toInt(), 15), 0.0);   // A speaking: as it was
        QCOMPARE(volumeAt(ids[0].toInt(), 45), -18.0); // B speaking: A dips
        QCOMPARE(volumeAt(ids[1].toInt(), 15), -18.0); // and B dips under A
        QCOMPARE(volumeAt(ids[1].toInt(), 45), 0.0);
        QCOMPARE(volumeAt(ids[0].toInt(), 75), 0.0);   // nobody talking: left alone
        QCOMPARE(volumeAt(ids[1].toInt(), 75), 0.0);
        // Again replaces the dips rather than stacking them.
        QCOMPARE(timeline.separateCrosstalk(ids, 18, 6, 2), 2);
        QCOMPARE(volumeAt(ids[0].toInt(), 45), -18.0);
    }

    void meterSolo()
    {
        // Audio Meters' Solo: the chosen channel on both sides; 0 leaves it.
        float a[4] = {0.5f, -0.25f, 1.0f, 0.75f};
        AudioFeed::applySolo(a, 2, 0);
        QCOMPARE(a[1], -0.25f);
        AudioFeed::applySolo(a, 2, 2);
        QCOMPARE(a[0], -0.25f);
        QCOMPARE(a[2], 0.75f);
        float b[2] = {0.5f, -0.25f};
        AudioFeed::applySolo(b, 1, 1);
        QCOMPARE(b[1], 0.5f);
        Player player;
        player.setSoloChannel(2);
        QCOMPARE(player.soloChannel(), 2);
        player.setSoloChannel(7);
        QCOMPARE(player.soloChannel(), 0);
    }

    void shuttleAudio()
    {
        // A 400 Hz tone; count its zero crossings in what the shuttle plays.
        auto fetch = [](qint64 from, int count, float *out) {
            for (int i = 0; i < count; ++i)
                out[i * 2] = out[i * 2 + 1] = float(std::sin(2 * M_PI * 400 * double(from + i) / 48000));
        };
        auto crossings = [&](double speed, bool keepPitch) {
            ShuttleReader reader;
            reader.reset(48000);
            std::vector<float> chunk(ShuttleReader::kChunk * 2);
            int count = 0;
            float last = 0;
            for (int c = 0; c < 20; ++c) {
                reader.next(speed, keepPitch, fetch, chunk.data());
                for (int i = c == 0 ? ShuttleReader::kChunk : 0; i < ShuttleReader::kChunk; ++i) { // skip the fade in
                    if ((chunk[i * 2] >= 0) != (last >= 0))
                        ++count;
                    last = chunk[i * 2];
                }
            }
            return std::make_pair(count, reader.position());
        };
        const auto [normal, normalAt] = crossings(1, false);
        const auto [fast, fastAt] = crossings(2, false);
        const auto [kept, keptAt] = crossings(2, true);
        const auto [back, backAt] = crossings(-4, true);
        // 19 chunks of 1024 at 400 Hz: about 324 crossings.
        QVERIFY2(std::abs(normal - 324) < 6, qPrintable(QString::number(normal)));
        QVERIFY2(std::abs(fast - 2 * normal) < 12, qPrintable(QString::number(fast)));       // varispeed: an octave up
        QVERIFY2(std::abs(kept - normal) < normal / 8, qPrintable(QString::number(kept)));   // pitch kept
        QVERIFY2(std::abs(back - normal) < normal / 8, qPrintable(QString::number(back)));
        QCOMPARE(fastAt, 48000 + 2.0 * 20 * ShuttleReader::kChunk);
        QCOMPARE(keptAt, fastAt);
        QCOMPARE(backAt, 48000 - 4.0 * 20 * ShuttleReader::kChunk);
    }

    void mixdownTypes()
    {
        AVChannelLayout surround = AV_CHANNEL_LAYOUT_5POINT1; // FL FR FC LFE SL SR
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        QVERIFY(AudioDecoder::mixdownMatrix(stereo, "all").empty());
        const std::vector<double> front = AudioDecoder::mixdownMatrix(surround, "front");
        QCOMPARE(int(front.size()), 12);
        QCOMPARE(front[3], 0.0);  // LFE left out
        QCOMPARE(front[4], 0.0);  // and the surrounds
        QVERIFY(front[0] > 0 && front[2] > 0 && front[6 + 1] > 0 && front[6 + 0] == 0);
        const std::vector<double> rear = AudioDecoder::mixdownMatrix(surround, "frontRear");
        QVERIFY(rear[4] > 0 && rear[6 + 5] > 0 && rear[5] == 0 && rear[3] == 0);
        const std::vector<double> lfe = AudioDecoder::mixdownMatrix(surround, "frontLfe");
        QVERIFY(lfe[3] > 0 && lfe[6 + 3] > 0 && lfe[4] == 0);
        const std::vector<double> all = AudioDecoder::mixdownMatrix(surround, "all");
        double sum = 0;
        for (int i = 0; i < 6; ++i)
            sum += all[size_t(i)];
        QVERIFY(sum <= 1.0001 && all[3] > 0 && all[4] > 0); // a row never adds past full scale
        // And a 5.1 file decodes through it: a tone only on the LFE is
        // silent under Front Only and heard under Front + LFE.
        const QString path = QDir(m_media.path()).filePath("lfe.wav");
        if (QProcess::execute("ffmpeg", {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "sine=f=60:d=1",
                                         "-af", "pan=5.1|LFE=c0", "-c:a", "pcm_s16le", path}) != 0)
            QSKIP("ffmpeg isn't installed");
        auto level = [&](const QString &type) {
            AudioDecoder::setMixdown(type);
            AudioDecoder decoder(path);
            std::vector<float> buffer(48000);
            decoder.read(0, 24000, buffer.data());
            float peak = 0;
            for (const float v : buffer)
                peak = std::max(peak, std::abs(v));
            return peak;
        };
        QVERIFY(level("front") < 0.001f); // ffmpeg's sine is at -18 dB
        QVERIFY(level("frontLfe") > 0.02f);
        AudioDecoder::setMixdown("all");
    }

    void automationThinning()
    {
        // A steady fader move, one point a frame: linear thinning keeps the ends.
        Param ramp;
        for (int f = 0; f <= 30; ++f)
            Timeline::writeThinned(ramp, f, -f * 0.5, true, 0.05, 0);
        QCOMPARE(ramp.keys.size(), 2);
        QCOMPARE(ramp.at(15), -7.5);
        // A bend keeps its corner.
        for (int f = 31; f <= 40; ++f)
            Timeline::writeThinned(ramp, f, -15 + (f - 30) * 1.0, true, 0.05, 0);
        QCOMPARE(ramp.keys.size(), 3);
        QCOMPARE(ramp.keys[1].time, 30.0);
        // Without it, every point stays.
        Param raw;
        for (int f = 0; f <= 30; ++f)
            Timeline::writeThinned(raw, f, -f * 0.5, false, 0.05, 0);
        QCOMPARE(raw.keys.size(), 31);
        // Minimum time interval: points closer than 3 frames are left out.
        Param spaced;
        for (int f = 0; f <= 30; ++f)
            Timeline::writeThinned(spaced, f, (f % 2) * 6.0, false, 0.05, 3);
        QCOMPARE(spaced.keys.size(), 11);
        for (int i = 1; i < spaced.keys.size(); ++i)
            QVERIFY(spaced.keys[i].time - spaced.keys[i - 1].time >= 3);
        // Through the timeline: at 30 fps, 200 ms keeps one point in six.
        MediaPool pool;
        Timeline timeline(&pool);
        const int audio = [&] { for (int i = 0; i < timeline.state().tracks.size(); ++i) if (!timeline.state().tracks[i].video) return i; return -1; }();
        QVERIFY(audio >= 0);
        timeline.setAutomationThinning(false, 200);
        for (int f = 0; f < 30; ++f)
            timeline.writeTrackAutomation(audio, "volume", (f % 2) * 6.0, f);
        QCOMPARE(timeline.state().tracks[audio].volumeAuto.keys.size(), 5);
    }

    void autoTagAudio()
    {
        constexpr int rate = 16000;
        quint32 seed = 11;
        auto noise = [&] {
            seed = seed * 1664525u + 1013904223u;
            return float(seed >> 8) / float(1u << 24) - 0.5f;
        };
        const int length = rate * 8;
        std::vector<float> speech(length), music(length), room(length), hit(rate * 2);
        // Speech: syllables four times a second, voiced (a 140 Hz voice
        // with harmonics), a little unvoiced hiss, and pauses between words.
        for (int i = 0; i < length; ++i) {
            const double t = double(i) / rate;
            const double syllable = std::fmod(t, 0.25) / 0.25;
            const bool pause = std::fmod(t, 1.5) > 1.15;
            const double envelope = pause ? 0 : std::sin(M_PI * syllable);
            double voice = 0;
            for (int h = 1; h <= 6; ++h)
                voice += std::sin(2 * M_PI * 140 * (1 + 0.1 * std::sin(2 * M_PI * 0.7 * t)) * h * t) / h;
            speech[i] = float(envelope * (0.25 * voice + 0.02 * noise()));
        }
        // Music: held chords that change twice a second, never silent.
        const double chords[4][3] = {{220, 277.2, 329.6}, {196, 246.9, 293.7}, {174.6, 220, 261.6}, {196, 246.9, 329.6}};
        for (int i = 0; i < length; ++i) {
            const double t = double(i) / rate;
            const double *chord = chords[int(t * 2) % 4];
            double v = 0;
            for (int n = 0; n < 3; ++n)
                v += std::sin(2 * M_PI * chord[n] * t) + 0.3 * std::sin(4 * M_PI * chord[n] * t);
            music[i] = float(0.12 * v * (0.85 + 0.15 * std::cos(2 * M_PI * 2 * t)));
        }
        // Room tone: steady noise.
        for (float &v : room)
            v = 0.05f * noise();
        // An effect: a bang that dies away in two seconds.
        for (int i = 0; i < int(hit.size()); ++i)
            hit[i] = float(std::exp(-double(i) / (rate * 0.15)) * noise());
        QCOMPARE(AudioAutoTagger::classify(speech.data(), length, rate), QString("dialogue"));
        QCOMPARE(AudioAutoTagger::classify(music.data(), length, rate), QString("music"));
        QCOMPARE(AudioAutoTagger::classify(room.data(), length, rate), QString("ambience"));
        QCOMPARE(AudioAutoTagger::classify(hit.data(), int(hit.size()), rate), QString("sfx"));
        std::vector<float> silence(length, 0.0f);
        QCOMPARE(AudioAutoTagger::classify(silence.data(), length, rate), QString());
        // From a file: a held tone is music, steady noise ambience.
        const QString tone = QDir(m_media.path()).filePath("tag-tone.m4a"), hiss = QDir(m_media.path()).filePath("tag-hiss.m4a");
        if (QProcess::execute("ffmpeg", {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "sine=f=330:d=6", tone}) != 0
            || QProcess::execute("ffmpeg", {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "anoisesrc=d=4:a=0.3", hiss}) != 0)
            QSKIP("ffmpeg isn't installed");
        QCOMPARE(AudioAutoTagger::classifyFile(tone, 0, 6), QString("music"));
        QCOMPARE(AudioAutoTagger::classifyFile(hiss, 0, 4), QString("ambience"));
    }

    void audioPreviews()
    {
        const QString tone = m_media.filePath("preview-tone.wav");
        if (QProcess::execute("ffmpeg", {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "sine=f=500:d=3", tone}) != 0)
            QSKIP("ffmpeg isn't installed");
        const QString previous = Compositor::cacheDirectoryPath();
        Compositor::setCacheDirectory(m_media.filePath("audiopreviews"));
        const QString folder = Compositor::cacheDirectoryPath() + "/previews";
        QDir().mkpath(folder);
        MediaPool pool;
        pool.load({tone}, {});
        Timeline timeline(&pool);
        QVERIFY(!timeline.placeMedia(tone, 0).isEmpty());
        SequenceSet scene = timeline.scene();
        AudioPreviews *previews = AudioPreviews::instance();
        previews->setScene(scene);
        QVERIFY(previews->render(scene, 0, 30, folder, [](double) { return true; }));
        QCOMPARE(previews->validCount(), 1);

        // Read back where it covers: the sound the live mix makes (within
        // the resampler's settling after a seek).
        std::vector<float> live(2048), rendered(2048);
        Compositor compositor;
        compositor.mixAudio(scene, 4800, 1024, live.data());
        QVector<float> peaks;
        QVERIFY(previews->read(scene.root, 4800, 1024, rendered.data(), &peaks));
        float difference = 0, loudest = 0;
        for (size_t i = 0; i < live.size(); ++i) {
            difference = std::max(difference, std::abs(live[i] - rendered[i]));
            loudest = std::max(loudest, std::abs(rendered[i]));
        }
        QVERIFY2(difference < 2e-3f && loudest > 0.05f, qPrintable(QString("%1 %2").arg(difference).arg(loudest)));
        QVERIFY(!peaks.isEmpty() && *std::max_element(peaks.begin(), peaks.end()) > 0.05f);
        // The program plays it; past the rendered second it mixes live.
        RenderOptions options;
        options.usePreviews = true;
        Compositor program(options);
        QVERIFY(!previews->read(scene.root, 48000 - 512, 1024, rendered.data(), nullptr));
        program.mixAudio(scene, 4800, 1024, rendered.data());
        QVERIFY(std::abs(rendered[100] - live[100]) < 2e-3f);

        // An audio edit there puts it out of date; undoing brings it back.
        const int audio = timeline.state().clips.last().id;
        QVERIFY(timeline.addEffect({audio}, "gain"));
        previews->setScene(timeline.scene());
        QCOMPARE(previews->validCount(), 0);
        timeline.undo();
        previews->setScene(timeline.scene());
        QCOMPARE(previews->validCount(), 1);
        previews->removeAll();
        QCOMPARE(previews->validCount(), 0);
        Compositor::setCacheDirectory(previous);
    }

    // ---- The rack's audio effects (audiofx_*.cpp) ----------------------------------------

    // Runs `chain` over a stereo sine and gives the output level in dB over
    // its last half second (a second and a half of tone in all).
private:
    static double toneThrough(const QVector<Effect> &chain, double hz, double amplitude = 0.25, bool right = false)
    {
        AudioFx fx;
        const int rate = 48000, frames = rate * 3 / 2;
        std::vector<float> buffer(size_t(frames) * 2);
        for (int i = 0; i < frames; ++i)
            buffer[size_t(i) * 2] = buffer[size_t(i) * 2 + 1] = float(amplitude * std::sin(2 * M_PI * hz * i / rate));
        // In chunks, as the mixer runs it.
        for (int at = 0; at < frames; at += 1024)
            fx.process(chain, 0, buffer.data() + size_t(at) * 2, std::min(1024, frames - at), rate);
        double sum = 0;
        for (int i = frames - rate / 2; i < frames; ++i)
            sum += double(buffer[size_t(i) * 2 + (right ? 1 : 0)]) * buffer[size_t(i) * 2 + (right ? 1 : 0)];
        return 10 * std::log10(std::max(sum / (rate / 2), 1e-20)) - 10 * std::log10(amplitude * amplitude / 2);
    }
    // The amplitude of `hz` in the left channel of `samples` over [from, to).
    static double amplitudeAt(const std::vector<float> &samples, int from, int to, double hz, int rate = 48000)
    {
        double re = 0, im = 0, weight = 0;
        for (int i = from; i < to; ++i) {
            const double w = 0.5 - 0.5 * std::cos(2 * M_PI * (i - from) / (to - from)); // Hann, so leakage stays low
            const double x = samples[size_t(i) * 2] * w, ph = 2 * M_PI * hz * i / rate;
            re += x * std::cos(ph);
            im += x * std::sin(ph);
            weight += w;
        }
        return 2 * std::hypot(re, im) / weight;
    }
    static std::vector<float> runThrough(const QVector<Effect> &chain, std::vector<float> buffer, int chunk = 1024, int rate = 48000)
    {
        AudioFx fx;
        const int frames = int(buffer.size() / 2);
        for (int at = 0; at < frames; at += chunk)
            fx.process(chain, 0, buffer.data() + size_t(at) * 2, std::min(chunk, frames - at), rate);
        return buffer;
    }
    static std::vector<float> sine(double hz, double amplitude, int frames, int rate = 48000)
    {
        std::vector<float> out(size_t(frames) * 2);
        for (int i = 0; i < frames; ++i)
            out[size_t(i) * 2] = out[size_t(i) * 2 + 1] = float(amplitude * std::sin(2 * M_PI * hz * i / rate));
        return out;
    }
    static Effect rackEffect(const QString &type, const QVariantMap &values = {})
    {
        Effect e = effects::make(type);
        for (auto it = values.begin(); it != values.end(); ++it)
            e.params[it.key()] = Param{it.value().toDouble(), {}};
        return e;
    }

private slots:

    void rackFiltersShapeTheSpectrum()
    {
        auto near = [](double value, double wanted, double tolerance) {
            return std::abs(value - wanted) <= tolerance;
        };
        // Bass and Treble shelve their ends and leave the other alone.
        QVector<Effect> bass{rackEffect("bass", {{"boost", 12}})};
        QVERIFY(near(toneThrough(bass, 40), 12, 1));
        QVERIFY(near(toneThrough(bass, 8000), 0, 0.5));
        QVector<Effect> treble{rackEffect("treble", {{"boost", -12}})};
        QVERIFY(near(toneThrough(treble, 15000), -12, 1));
        QVERIFY(near(toneThrough(treble, 100), 0, 0.5));
        // Bandpass keeps its center, Simple Notch takes out its own.
        QVector<Effect> band{rackEffect("bandpass", {{"center", 1000}, {"q", 2}})};
        QVERIFY(near(toneThrough(band, 1000), 0, 0.5));
        QVERIFY(toneThrough(band, 100) < -20);
        QVector<Effect> notch{rackEffect("simpleNotch", {{"center", 60}, {"q", 10}})};
        QVERIFY(toneThrough(notch, 60) < -30);
        QVERIFY(near(toneThrough(notch, 1000), 0, 0.5));
        // Notch Filter: the first notch is on at 60 Hz, -30 dB.
        QVector<Effect> notches{rackEffect("notch")};
        QVERIFY(near(toneThrough(notches, 60), -30, 2));
        QVERIFY2(near(toneThrough(notches, 120), 0, 0.5), qPrintable(QString::number(toneThrough(notches, 120))));

        // Parametric Equalizer: band 3 up 9 dB at 1 kHz, the curve the
        // editor draws agrees, and the 48 dB/octave high pass cuts deep.
        QVector<Effect> para{rackEffect("parametricEq", {{"gain3", 9}, {"q3", 4}, {"hpOn", 1}, {"hpFrequency", 400}, {"hpSlope", 5}})};
        QVERIFY(near(toneThrough(para, 1000), 9, 0.6));
        QVERIFY(toneThrough(para, 100) < -40);
        const QVariantList curve = audiorack::response("parametricEq", {{"gain3", 9}, {"q3", 4}}, {1000, 3000});
        QCOMPARE(curve.size(), 2);
        QVERIFY(near(curve[0].toDouble(), 9, 0.2));
        QVERIFY(near(curve[1].toDouble(), 0, 1));

        // Graphic Equalizers: a band moves its own center most.
        for (int count : {10, 20, 30}) {
            const QString type = QString("graphicEq%1").arg(count);
            const int band = count == 10 ? 6 : count == 20 ? 11 : 17; // 1 kHz
            QVector<Effect> graphic{rackEffect(type, {{QString("band%1").arg(band), 6}})};
            const double at = toneThrough(graphic, 1000);
            QVERIFY2(near(at, 6, 1), qPrintable(type + " " + QString::number(at)));
            QVERIFY(std::abs(toneThrough(graphic, 100)) < 0.5);
        }

        // Scientific Filter: each type's 6th order low pass at 1 kHz passes
        // 200 Hz and is far down two octaves up; the other modes do their thing.
        for (int type = 0; type < 4; ++type) {
            QVector<Effect> science{rackEffect("scientificFilter", {{"type", type}, {"order", 6}, {"cutoff", 1000}})};
            const double pass = toneThrough(science, 200), stop = toneThrough(science, 4000);
            QVERIFY2(std::abs(pass) < 1.5, qPrintable(QString("type %1 pass %2").arg(type).arg(pass)));
            QVERIFY2(stop < (type == 0 ? -25 : -50), qPrintable(QString("type %1 stop %2").arg(type).arg(stop)));
        }
        QVector<Effect> highPass{rackEffect("scientificFilter", {{"mode", 1}, {"cutoff", 1000}})};
        QVERIFY(toneThrough(highPass, 200) < -40);
        QVERIFY(std::abs(toneThrough(highPass, 5000)) < 0.5);
        QVector<Effect> bandPass{rackEffect("scientificFilter", {{"mode", 2}, {"cutoff", 1000}, {"highCutoff", 4000}})};
        QVERIFY(std::abs(toneThrough(bandPass, 2000)) < 0.5);
        QVERIFY(toneThrough(bandPass, 200) < -30);
        QVERIFY(toneThrough(bandPass, 15000) < -30);
        QVector<Effect> bandStop{rackEffect("scientificFilter", {{"mode", 3}, {"cutoff", 1000}, {"highCutoff", 4000}})};
        QVERIFY(toneThrough(bandStop, 2000) < -30);
        QVERIFY(std::abs(toneThrough(bandStop, 100)) < 0.5);

        // FFT Filter: the curve's point at 3 kHz down 40 dB.
        QVector<Effect> fft{rackEffect("fftFilter", {{"point6", -40}})};
        QVERIFY(toneThrough(fft, 3000) < -35);
        QVERIFY(std::abs(toneThrough(fft, 200)) < 0.5);
    }

    void multibandCompressorSoundsRight()
    {
        auto near = [](double value, double wanted, double tolerance) {
            return std::abs(value - wanted) <= tolerance;
        };
        // Every band bypassed and the limiter off: the crossovers sum flat,
        // at and between the crossover frequencies.
        QVariantMap flat{{"bypass1", 1}, {"bypass2", 1}, {"bypass3", 1}, {"bypass4", 1}, {"limitBypass", 1}};
        QVector<Effect> open{rackEffect("multiband", flat)};
        for (double hz : {30.0, 120.0, 400.0, 1000.0, 2500.0, 5000.0, 9000.0, 16000.0}) {
            const double at = toneThrough(open, hz);
            QVERIFY2(near(at, 0, 0.1), qPrintable(QString("%1 Hz: %2 dB").arg(hz).arg(at)));
        }
        // Band 2 (50 Hz - 4 kHz, so its neighbours' 24 dB/octave skirts
        // leak little) at -30 dB, 4:1, hard knee: a 0.5 (-6 dB) 400 Hz tone
        // comes down by 24 * 3/4 = 18 dB, in RMS and in Peak detection;
        // 12 kHz is untouched.
        QVariantMap squeeze{{"low", 50}, {"mid", 4000}, {"high", 8000}, {"thresh1", 0}, {"thresh2", -30}, {"ratio2", 4}, {"thresh3", 0}, {"thresh4", 0},
                            {"knee", 0}, {"limitBypass", 1}};
        QVector<Effect> mid{rackEffect("multiband", squeeze)};
        const double down = toneThrough(mid, 400, 0.5);
        QVERIFY2(near(down, -18, 0.5), qPrintable(QString::number(down)));
        QVERIFY(near(toneThrough(mid, 400, 0.05), -3, 0.3));
        squeeze["detect"] = 1;
        const double peakDown = toneThrough(QVector<Effect>{rackEffect("multiband", squeeze)}, 400, 0.5);
        QVERIFY2(near(peakDown, -18, 1), qPrintable(QString::number(peakDown)));
        squeeze.remove("detect");
        QVERIFY(near(toneThrough(mid, 12000, 0.5), 0, 0.3));
        // The meter reads the band's reduction.
        {
            AudioFx fx;
            std::vector<float> buffer(48000 * 2);
            for (int i = 0; i < 48000; ++i)
                buffer[size_t(i) * 2] = buffer[size_t(i) * 2 + 1] = float(0.5 * std::sin(2 * M_PI * 400 * i / 48000.0));
            for (int at = 0; at < 48000; at += 1024)
                fx.process(mid, 0, buffer.data() + size_t(at) * 2, std::min(1024, 48000 - at), 48000);
            QVERIFY2(near(fx.bandReduction[1], 18, 2), qPrintable(QString::number(fx.bandReduction[1])));
            QVERIFY(fx.bandReduction[3] < 0.5);
        }
        // Makeup gain per band and output gain add up.
        QVariantMap makeup = flat;
        makeup["gain3"] = 6;
        makeup["output"] = -3;
        makeup["low"] = 100;
        makeup["mid"] = 300;
        makeup["high"] = 18000;
        QVector<Effect> lifted{rackEffect("multiband", makeup)};
        QVERIFY(near(toneThrough(lifted, 2500), 3, 0.3));
        QVERIFY(near(toneThrough(lifted, 25), -3, 0.3));
        // Solo band 4: only the highs come through.
        QVariantMap solo = flat;
        solo["solo4"] = 1;
        QVector<Effect> highs{rackEffect("multiband", solo)};
        QVERIFY(toneThrough(highs, 300) < -40);
        QVERIFY(near(toneThrough(highs, 12000), 0, 0.5));

        // The limiter never lets a sample over its ceiling (-10 dB with
        // -0.1 margin) on loud bursts, even without Brickwall.
        QVector<Effect> limited{rackEffect("multiband", {{"bypass1", 1}, {"bypass2", 1}, {"bypass3", 1}, {"bypass4", 1},
                                                         {"brickwall", 0}, {"output", 12}})};
        AudioFx fx;
        const int rate = 48000;
        std::vector<float> burst(size_t(rate) * 2);
        for (int i = 0; i < rate; ++i) {
            const float v = (i / 2400) % 2 ? float(0.9 * std::sin(2 * M_PI * 220 * i / rate)) : 0.01f;
            burst[size_t(i) * 2] = v;
            burst[size_t(i) * 2 + 1] = -v;
        }
        for (int at = 0; at < rate; at += 512)
            fx.process(limited, 0, burst.data() + size_t(at) * 2, std::min(512, rate - at), rate);
        const float ceiling = float(std::pow(10.0, -10.1 / 20));
        float worst = 0;
        for (float v : burst)
            worst = std::max(worst, std::abs(v));
        QVERIFY2(worst <= ceiling * 1.0001f, qPrintable(QString::number(worst)));
        QVERIFY(worst > ceiling * 0.9f);

        // Silence, DC and full-scale noise stay finite, and silence stays silent.
        QVector<Effect> chain{rackEffect("multiband", {{"msMode", 1}, {"lookahead", 5}})};
        AudioFx extreme;
        std::vector<float> wild(4096 * 2);
        quint32 seed = 1;
        for (int round = 0; round < 3; ++round) {
            for (size_t i = 0; i < wild.size(); ++i) {
                seed = seed * 1664525u + 1013904223u;
                wild[i] = round == 0 ? 0.0f : round == 1 ? 1.0f : float(int(seed >> 8) % 2000 - 1000) / 1000.0f;
            }
            extreme.process(chain, 0, wild.data(), 4096, rate);
            for (float v : wild)
                QVERIFY(std::isfinite(v) && std::abs(v) < 4);
            if (round == 0)
                QCOMPARE(*std::max_element(wild.begin(), wild.end()), 0.0f);
        }
    }

    void dynamicsTransferCurveMeasuresRight()
    {
        auto near = [](double value, double wanted, double tolerance) { return std::abs(value - wanted) <= tolerance; };
        auto curved = [](const QString &curve, const QVariantMap &values = {}) {
            Effect e = rackEffect("compressor", values);
            e.strings["curve"] = curve;
            return e;
        };
        // 2:1 above -40 dB: a sine peaking at -6 dB comes out at
        // -40 + 34 / 2 = -23 dB, 17 dB down. The detector reads a sine's peak.
        const QString compress = "-100,-100;-40,-40;0,-20";
        QCOMPARE(audiorack::transferDb(curved(compress), -6), -23.0);
        QCOMPARE(audiorack::transferDb(curved(compress), -60), -60.0);
        const double loud = toneThrough({curved(compress)}, 1000, 0.5);
        QVERIFY2(near(loud, -17, 0.5), qPrintable(QString::number(loud)));
        // Under the point the segment is 1:1: nothing changes.
        const double quiet = toneThrough({curved(compress)}, 1000, 0.001);
        QVERIFY2(near(quiet, 0, 0.3), qPrintable(QString::number(quiet)));
        // The drawn curve takes over from Threshold and Ratio.
        const double ignored = toneThrough({curved(compress, {{"threshold", -60}, {"ratio", 20}})}, 1000, 0.5);
        QVERIFY2(near(ignored, -17, 0.5), qPrintable(QString::number(ignored)));
        // Make-Up Gain lifts the result.
        const double madeUp = toneThrough({curved(compress, {{"makeup", 6}})}, 1000, 0.5);
        QVERIFY2(near(madeUp, -11, 0.5), qPrintable(QString::number(madeUp)));
        QCOMPARE(audiorack::transferDb(curved(compress, {{"makeup", 6}}), -6), -17.0);

        // An expander segment: -60..-30 in maps to -80..-30 out (1:1.67),
        // so -45 dB in comes out at -55, 10 dB down.
        const QString expand = "-100,-100;-60,-80;-30,-30;0,0";
        QVERIFY(near(audiorack::transferDb(curved(expand), -45), -55, 1e-9));
        const double expanded = toneThrough({curved(expand)}, 1000, std::pow(10, -45 / 20.0));
        QVERIFY2(near(expanded, -10, 0.6), qPrintable(QString::number(expanded)));
        // Above -30 it is 1:1 again.
        QVERIFY(near(toneThrough({curved(expand)}, 1000, 0.5), 0, 0.3));

        // Spline Curves: still through every point, smooth between them
        // and never past its neighbours.
        Effect spline = curved(compress, {{"spline", 1}});
        QVERIFY(near(audiorack::transferDb(spline, -40), -40, 1e-9));
        QVERIFY(near(audiorack::transferDb(spline, 0), -20, 1e-9));
        const double bend = audiorack::transferDb(spline, -30);
        QVERIFY2(bend > -35 && bend < -30 && std::abs(bend - audiorack::transferDb(curved(compress), -30)) > 0.1, qPrintable(QString::number(bend)));
        for (double in = -100; in < 0; in += 1)
            QVERIFY(audiorack::transferDb(spline, in + 1) >= audiorack::transferDb(spline, in));

        // Unreadable or one-point text leaves Threshold and Ratio in charge.
        dsp::TransferCurve parsed;
        QVERIFY(!audiorack::parseCurve("-20,-20", false, parsed));
        QVERIFY(!audiorack::parseCurve("nonsense", false, parsed));
        QVERIFY(audiorack::parseCurve("0,-20; -100,-100 ;-40,-40", false, parsed)); // any order
        QCOMPARE(parsed.in.front(), -100.0);
        QCOMPARE(audiorack::transferDb(curved("x", {{"threshold", -20}, {"ratio", 4}, {"knee", 0}}), 0), -15.0);

        // Bypass: the sound goes through untouched.
        const double bypassed = toneThrough({curved(compress, {{"bypass", 1}})}, 1000, 0.5);
        QVERIFY2(near(bypassed, 0, 0.05), qPrintable(QString::number(bypassed)));
    }

    void audioBypassKeyframesAndLatency()
    {
        // Bypass keyed on hold: off until 10, on from 10.
        Effect amp = rackEffect("channelVolume", {{"left", 6}, {"right", 6}});
        Param &bypass = amp.params["bypass"];
        bypass.keys = {{0, 0, 1}, {10, 1, 1}};
        QVERIFY(!audiorack::bypassed(amp, 9.9));
        QVERIFY(audiorack::bypassed(amp, 10));
        QVERIFY(audiorack::bypassed(amp, 30));
        auto runAt = [&](double time) {
            AudioFx fx;
            std::vector<float> buffer = sine(1000, 0.1, 4096);
            for (int at = 0; at < 4096; at += 512)
                fx.process({amp}, time, buffer.data() + size_t(at) * 2, 512, 48000, 1.0 / 48000);
            return amplitudeAt(buffer, 2048, 4096, 1000, 48000);
        };
        QVERIFY2(std::abs(runAt(0) - 0.1 * std::pow(10, 6 / 20.0)) < 0.01, qPrintable(QString::number(runAt(0))));
        QVERIFY2(std::abs(runAt(20) - 0.1) < 0.002, qPrintable(QString::number(runAt(20))));
        // Within one block: the gain stops where the key turns Bypass on
        // (64-sample slices, so within 64 samples of it).
        {
            Effect stepped = rackEffect("channelVolume", {{"left", 6}, {"right", 6}});
            stepped.params["bypass"].keys = {{0, 0, 1}, {1000, 1, 1}};
            AudioFx fx;
            std::vector<float> dc(size_t(2048) * 2, 0.1f);
            fx.process({stepped}, 0, dc.data(), 2048, 48000, 1.0); // a key unit per sample
            QVERIFY(dc[size_t(900) * 2] > 0.15f);
            QVERIFY(std::abs(dc[size_t(1100) * 2] - 0.1f) < 1e-6f);
        }
        // An effect with latency, bypassed, still delays the sound by it,
        // so picture sync holds.
        Effect look = rackEffect("compressor", {{"lookahead", 5}, {"bypass", 1}});
        const int latency = audiorack::latency(look, 0, 48000);
        QCOMPARE(latency, 240);
        std::vector<float> click(size_t(4096) * 2, 0.0f);
        click[size_t(1000) * 2] = click[size_t(1000) * 2 + 1] = 1.0f;
        const std::vector<float> out = runThrough({look}, click, 512);
        QCOMPARE(out[size_t(1000 + latency) * 2], 1.0f);
        QCOMPARE(out[size_t(1000) * 2], 0.0f);
    }

    void volumeBypassKeyframes()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // The fixed Volume and Channel Volume: Bypass keyframes like any
        // audio effect's, held between keys, and the mix follows them.
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false);
        int sound = 0;
        for (const Clip &c : state.clips)
            if (!c.video)
                sound = c.id;
        QVERIFY(sound);
        const auto indexOf = [&](const QString &type) {
            const Clip *c = state.find(sound);
            for (int i = 0; i < c->effects.size(); ++i)
                if (c->effects[i].type == type)
                    return i;
            return -1;
        };
        const int volume = indexOf("volume"), sides = indexOf("channelGain");
        QVERIFY(volume >= 0 && sides >= 0);
        Compositor compositor(RenderOptions{false});
        const auto peaks = [&](double seconds) {
            std::vector<float> audio(4800 * 2);
            compositor.mixAudio(state, qint64(seconds * 48000), 4800, audio.data());
            double left = 0, right = 0;
            for (int i = 0; i < 4800; ++i) {
                left = std::max(left, double(std::abs(audio[size_t(i) * 2])));
                right = std::max(right, double(std::abs(audio[size_t(i) * 2 + 1])));
            }
            return std::make_pair(left, right);
        };
        // As the clip plays untouched, at 0.2 s and 1.5 s.
        const double plain = peaks(0.2).first, plainLate = peaks(1.5).first;
        QVERIFY(plain > 0.05 && plainLate > 0.05);

        // Level -20 dB, Bypass keyed off at 0 and on from frame 10 (1 s).
        QVERIFY(state.setParam(sound, volume, "level", -20, 0));
        QVERIFY(state.setAnimated(sound, volume, "bypass", true, 0));
        QVERIFY(state.setParam(sound, volume, "bypass", 1, 10));
        const Param &bypass = state.find(sound)->effects[volume].params["bypass"];
        QCOMPARE(bypass.keys.size(), 2);
        QVERIFY(bypass.keys[0].interpolation == 1 && bypass.keys[1].interpolation == 1);
        QCOMPARE(bypass.at(9.5), 0.0);
        const double quiet = peaks(0.2).first, loud = peaks(1.5).first;
        QVERIFY2(std::abs(quiet / plain - 0.1) < 0.005 && std::abs(loud - plainLate) < plainLate * 0.01,
                 qPrintable(QString("%1 %2 %3 %4").arg(plain).arg(quiet).arg(plainLate).arg(loud)));
        // A key added before the first holds too.
        QVERIFY(state.toggleKey(sound, volume, "bypass", 0.0) && state.setParam(sound, volume, "level", 0, 0));
        QVERIFY(state.setAnimated(sound, volume, "bypass", false, 0));
        QVERIFY(state.setAnimated(sound, volume, "bypass", true, 5));
        QVERIFY(state.toggleKey(sound, volume, "bypass", 2));
        QCOMPARE(state.find(sound)->effects[volume].params["bypass"].keys.first().interpolation, 1);

        // Channel Volume: left side off, Bypass on from 1 s brings it back.
        QVERIFY(state.setParam(sound, sides, "left", -96, 0));
        QVERIFY(state.setAnimated(sound, sides, "bypass", true, 0));
        QVERIFY(state.setParam(sound, sides, "bypass", 1, 10));
        QVERIFY(peaks(0.2).first < plain * 0.01);
        QVERIFY(std::abs(peaks(1.5).first - plainLate) < plainLate * 0.01);

        // Saved and loaded with the project.
        const TimelineState loaded = TimelineState::fromJson(state.toJson());
        const Clip *back = loaded.find(sound);
        QVERIFY(back);
        QCOMPARE(back->effects[sides].params.value("bypass").keys.size(), 2);
        QVERIFY(back->effects[volume].params.value("bypass").animated());
    }

    void effectChannelCounts()
    {
        // The editors' "In: | Out:" footer: the clip's or track's channels,
        // narrowed by a mono or stereo effect's Channel Map.
        Effect eq = rackEffect("parametricEq");
        const auto counts = [&](int channels) {
            const audiorack::ChannelCounts c = audiorack::channelCounts(eq, channels);
            return QString("%1/%2").arg(c.in).arg(c.out);
        };
        QCOMPARE(counts(1), QString("1/1"));
        QCOMPARE(counts(2), QString("2/2"));
        QCOMPARE(counts(6), QString("6/6"));
        eq.strings["channelMap"] = "1,0;0,1"; // swapped: still both
        QCOMPARE(counts(2), QString("2/2"));
        QCOMPARE(counts(1), QString("1/1"));
        eq.strings["channelMap"] = "0,-1;0,-1"; // the left channel alone
        QCOMPARE(counts(2), QString("1/1"));
        eq.strings["channelMap"] = "0,0;0,0"; // both inputs from left, both out to left
        QCOMPARE(counts(2), QString("2/1"));
        eq.strings["channelMap"] = "-1,-1;0,1";
        QCOMPARE(counts(1), QString("0/1"));
        QCOMPARE(counts(6), QString("6/6"));

        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A mono clip's effect reads 1, a standard track's insert 2, and a
        // map change shows at once.
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        int sound = 0;
        for (const QVariant &id : timeline.placeMedia(m_colors, 0))
            if (!timeline.state().find(id.toInt())->video)
                sound = id.toInt();
        QVERIFY(sound);
        QCOMPARE(timeline.state().find(sound)->layout(), 1);
        QVERIFY(timeline.addEffect({sound}, "parametricEq"));
        const int fx = int(timeline.state().find(sound)->effects.size()) - 1;
        QVariantMap io = timeline.effectChannels(sound, -1, fx);
        QCOMPARE(io.value("in").toInt(), 1);
        QCOMPARE(io.value("out").toInt(), 1);
        QVERIFY(timeline.setString(sound, fx, "channelMap", "-1,-1;0,1"));
        io = timeline.effectChannels(sound, -1, fx);
        QCOMPARE(io.value("in").toInt(), 0);
        const int track = timeline.state().find(sound)->track;
        QVERIFY(timeline.setTrackEffect(track, 0, "parametricEq"));
        io = timeline.effectChannels(0, track, 0);
        QCOMPARE(io.value("in").toInt(), 2);
        QCOMPARE(io.value("out").toInt(), 2);
        QVERIFY(timeline.effectChannels(0, track, 3).isEmpty());
    }

    void eyedropperPicksTheFrame()
    {
        // Zoomed in, the monitor's copy holds only the right half of the
        // frame: its left half green, its right half blue. Picks are given
        // across the whole frame and land on the right pixel; Ctrl-click's
        // 5x5 average takes in its neighbours; Lumetri's (-1) read the
        // scopes' copy as before.
        ScopeSource *source = ScopeSource::instance();
        QImage copy(100, 50, QImage::Format_ARGB32);
        for (int y = 0; y < 50; ++y)
            for (int x = 0; x < 100; ++x)
                copy.setPixelColor(x, y, x < 50 ? QColor(0, 255, 0) : QColor(0, 0, 255));
        QSignalSpy picked(source, &ScopeSource::picked);
        const auto pickAt = [&](double u, int radius) {
            source->startPick("swatch:test");
            source->deliver(copy, QRectF(0.5, 0, 0.5, 1));
            QCoreApplication::processEvents();
            source->pick(u, 0.5, radius);
            QCoreApplication::processEvents();
            return picked.isEmpty() ? QColor() : picked.takeLast().at(1).value<QColor>();
        };
        QCOMPARE(pickAt(0.7, 0).name(), QString("#00ff00"));
        QCOMPARE(pickAt(0.8, 0).name(), QString("#0000ff"));
        // The last green column (49): alone, then with two blue columns in its 5x5.
        QCOMPARE(pickAt(0.5 + 0.495 * 0.5, 0).name(), QString("#00ff00"));
        const QColor mixed = pickAt(0.5 + 0.495 * 0.5, 2);
        QVERIFY2(std::abs(mixed.greenF() - 0.6) < 0.01 && std::abs(mixed.blueF() - 0.4) < 0.01, qPrintable(mixed.name()));
        QCOMPARE(pickAt(0.6, -1).name(), QString("#00ff00"));
        QVERIFY(!source->picking());
        // A pick before any picture waits for the next one.
        source->startPick("swatch:test");
        source->pick(0.9, 0.5, 0);
        QVERIFY(source->picking() && picked.isEmpty());
        source->deliver(copy, QRectF(0.5, 0, 0.5, 1));
        QCoreApplication::processEvents();
        QVERIFY(!source->picking());
        QCOMPARE(picked.size(), 1);
        QCOMPARE(picked.takeFirst().at(1).value<QColor>().name(), QString("#0000ff"));
        // Leave the shared source without a picture, as other tests expect.
        source->deliver(QImage());
        QCoreApplication::processEvents();
        QVERIFY(!source->hasFrame());
    }

    void parametricEqPremiereOptions()
    {
        // Ultra-Quiet glides the filters every sample: the settled sound is
        // the same, a moving band gets there without 32-sample steps.
        const QVariantMap bell{{"gain3", 9}, {"frequency3", 1000}, {"q3", 2}};
        QVariantMap quiet = bell;
        quiet["ultraQuiet"] = 1;
        const double plain = toneThrough({rackEffect("parametricEq", bell)}, 1000);
        const double smooth = toneThrough({rackEffect("parametricEq", quiet)}, 1000);
        QVERIFY2(std::abs(plain - 9) < 0.3 && std::abs(smooth - plain) < 0.05, qPrintable(QString("%1 %2").arg(plain).arg(smooth)));
        // Constant Width and Range are how the editor shows the bands; the sound stays.
        QVariantMap shown = bell;
        shown["constantWidth"] = 1;
        shown["range"] = 1;
        QVERIFY(std::abs(toneThrough({rackEffect("parametricEq", shown)}, 1000) - plain) < 0.05);
    }

    void audioChannelMapRoutes()
    {
        QVERIFY(audiorack::parseChannelMap("0,1;0,1").identity);
        QVERIFY(audiorack::parseChannelMap("").identity);
        const audiorack::ChannelMap swap = audiorack::parseChannelMap("1,0;0,1");
        QVERIFY(!swap.identity);
        QCOMPARE(swap.in[0], 1);
        QCOMPARE(audiorack::parseChannelMap("0,-1;0,-1").in[1], -1);
        QCOMPARE(audiorack::parseChannelMap("9,0;0,1").in[0], 5); // clamped to a 5.1 bus's Rs
        QCOMPARE(audiorack::parseChannelMap("2,-1;2,-1").in[0], 2); // the center
        QVERIFY(effects::make("channelVolume").strings.value("channelMap").toString() == "0,1;0,1");
        QVERIFY(!effects::make("volume").strings.contains("channelMap")); // fixed effects keep none

        // A tone in the left channel only.
        const int frames = 4096;
        std::vector<float> left(size_t(frames) * 2, 0.0f);
        for (int i = 0; i < frames; ++i)
            left[size_t(i) * 2] = float(0.1 * std::sin(2 * M_PI * 1000 * i / 48000));
        auto rightOf = [&](const std::vector<float> &b) {
            std::vector<float> r(b.size());
            for (int i = 0; i < frames; ++i)
                r[size_t(i) * 2] = b[size_t(i) * 2 + 1];
            return amplitudeAt(r, 1024, frames, 1000, 48000);
        };
        Effect amp = rackEffect("channelVolume");
        // Inputs swapped: the effect's left takes the clip's right (silent),
        // its right the clip's left, and they come out where they went in.
        amp.strings["channelMap"] = "1,0;0,1";
        std::vector<float> out = runThrough({amp}, left);
        QVERIFY(amplitudeAt(out, 1024, frames, 1000, 48000) < 1e-4);
        QVERIFY(std::abs(rightOf(out) - 0.1) < 0.002);
        // Only the left through the effect (+6 dB); the right, which no
        // effect channel feeds, keeps its dry sound.
        std::vector<float> both = sine(1000, 0.1, frames);
        amp.params["left"] = Param{6, {}};
        amp.strings["channelMap"] = "0,-1;0,-1";
        out = runThrough({amp}, both);
        QVERIFY(std::abs(amplitudeAt(out, 1024, frames, 1000, 48000) - 0.1 * std::pow(10, 6 / 20.0)) < 0.01);
        QVERIFY(std::abs(rightOf(out) - 0.1) < 0.002);
        // Both effect channels into the left output: they add.
        amp.params["left"] = Param{0, {}};
        amp.strings["channelMap"] = "0,1;0,0";
        out = runThrough({amp}, both);
        QVERIFY(std::abs(amplitudeAt(out, 1024, frames, 1000, 48000) - 0.2) < 0.004);
        QVERIFY(std::abs(rightOf(out) - 0.1) < 0.002); // the right keeps its dry sound
        // On a stereo bus a 5.1 channel number is silent in and goes nowhere out.
        amp.strings["channelMap"] = "2,1;0,1";
        out = runThrough({amp}, both);
        QVERIFY(amplitudeAt(out, 1024, frames, 1000, 48000) < 1e-4);
        QVERIFY(std::abs(rightOf(out) - 0.1) < 0.002);

        // On a 5.1 bus: the effect takes the center alone (+6 dB) and puts
        // it back there; L, R, LFE and the surrounds keep their sound.
        {
            std::vector<float> bus(size_t(frames) * 6);
            for (int i = 0; i < frames; ++i)
                for (int c = 0; c < 6; ++c)
                    bus[size_t(i) * 6 + c] = float(0.1 * std::sin(2 * M_PI * 1000 * i / 48000));
            const auto channelOf = [&](const std::vector<float> &b, int c) {
                std::vector<float> one(size_t(frames) * 2);
                for (int i = 0; i < frames; ++i)
                    one[size_t(i) * 2] = b[size_t(i) * 6 + c];
                return amplitudeAt(one, 1024, frames, 1000, 48000);
            };
            Effect center = rackEffect("channelVolume", {{"left", 6}});
            center.strings["channelMap"] = "2,-1;2,-1";
            AudioFx wide;
            for (int at = 0; at < frames; at += 1024)
                wide.processWide({center}, 0, bus.data() + size_t(at) * 6, std::min(1024, frames - at), 6, 48000);
            QVERIFY2(std::abs(channelOf(bus, 2) - 0.1 * std::pow(10, 6 / 20.0)) < 0.01, qPrintable(QString::number(channelOf(bus, 2))));
            for (const int c : {0, 1, 3, 4, 5})
                QVERIFY2(std::abs(channelOf(bus, c) - 0.1) < 0.002, qPrintable(QString("%1: %2").arg(c).arg(channelOf(bus, c))));
            // The surrounds swapped through a pair effect at 0 dB.
            for (int i = 0; i < frames; ++i)
                bus[size_t(i) * 6 + 5] = 0;
            Effect swap = rackEffect("channelVolume");
            swap.strings["channelMap"] = "4,5;5,4";
            AudioFx swapper;
            for (int at = 0; at < frames; at += 1024)
                swapper.processWide({swap}, 0, bus.data() + size_t(at) * 6, std::min(1024, frames - at), 6, 48000);
            QVERIFY(channelOf(bus, 4) < 1e-4 && std::abs(channelOf(bus, 5) - 0.1) < 0.002);
        }

        // The curve and the map save, load and undo with the clip.
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_tone}, {});
        Timeline timeline(&pool);
        int clip = -1;
        for (const QVariant &id : timeline.placeMedia(m_tone, 0))
            if (!timeline.state().tracks[timeline.state().find(id.toInt())->track].video)
                clip = id.toInt();
        QVERIFY(clip >= 0);
        QVERIFY(timeline.addEffect({clip}, "compressor"));
        const int index = timeline.state().find(clip)->effects.size() - 1;
        QVERIFY(timeline.setString(clip, index, "curve", "-100,-100;-40,-40;0,-20"));
        QVERIFY(timeline.setString(clip, index, "channelMap", "1,0;0,1"));
        QVERIFY(timeline.setAnimated(clip, index, "bypass", true, 0));
        const Effect &stored = timeline.state().find(clip)->effects[index];
        QCOMPARE(stored.params.value("bypass").keys.first().interpolation, 1); // a switch holds
        const TimelineState loaded = TimelineState::fromJson(QJsonDocument::fromJson(QJsonDocument(timeline.state().toJson()).toJson()).object());
        const Effect &back = loaded.find(clip)->effects[index];
        QCOMPARE(back.strings.value("curve").toString(), QString("-100,-100;-40,-40;0,-20"));
        QCOMPARE(back.strings.value("channelMap").toString(), QString("1,0;0,1"));
        QVERIFY(back.params.value("bypass").animated());
        timeline.undo(); // the bypass keys
        timeline.undo(); // the map
        QCOMPARE(timeline.state().find(clip)->effects[index].strings.value("channelMap").toString(), QString("0,1;0,1"));
        timeline.undo();
        QVERIFY(timeline.state().find(clip)->effects[index].strings.value("curve").toString().isEmpty());
    }

    void dynamicsMeasureRight()
    {
        auto near = [](double value, double wanted, double tolerance) { return std::abs(value - wanted) <= tolerance; };
        // Dynamics Processing: -6 dB in, -20 threshold, 4:1 comes down
        // 14 * 3/4 = 10.5 dB; at the threshold a 6 dB knee takes 0.56 dB.
        QVector<Effect> comp{rackEffect("compressor", {{"threshold", -20}, {"ratio", 4}, {"knee", 0}})};
        const double hard = toneThrough(comp, 1000, 0.5);
        QVERIFY2(near(hard, -10.5, 0.5), qPrintable(QString::number(hard)));
        QVector<Effect> soft{rackEffect("compressor", {{"threshold", -20}, {"ratio", 4}, {"knee", 6}})};
        const double atKnee = toneThrough(soft, 1000, 0.1);
        QVERIFY2(near(atKnee, -0.5625, 0.25), qPrintable(QString::number(atKnee)));
        QVERIFY(near(toneThrough(soft, 1000, 0.01), 0, 0.1)); // far under
        // Auto makeup and a 50 % parallel mix both bring it back up.
        QVector<Effect> auto_{rackEffect("compressor", {{"threshold", -20}, {"ratio", 4}, {"knee", 0}, {"autoMakeup", 1}})};
        QVERIFY(near(toneThrough(auto_, 1000, 0.5), -10.5 + 7.5, 0.5));
        QVector<Effect> parallel{rackEffect("compressor", {{"threshold", -20}, {"ratio", 4}, {"knee", 0}, {"mix", 50}})};
        QVERIFY(near(toneThrough(parallel, 1000, 0.5), 20 * std::log10(0.5 + 0.5 * std::pow(10, -10.5 / 20)), 0.5));

        // Attack time: a step from quiet to loud reaches 63 % of its final
        // reduction (in dB) about one attack time later (peak detection).
        {
            QVector<Effect> timed{rackEffect("compressor", {{"threshold", -30}, {"ratio", 10}, {"knee", 0}, {"attack", 20}, {"release", 200}, {"detect", 1}})};
            AudioFx fx;
            const int rate = 48000, frames = rate;
            std::vector<float> step(size_t(frames) * 2);
            for (int i = 0; i < frames; ++i)
                step[size_t(i) * 2] = step[size_t(i) * 2 + 1] = float((i < rate / 2 ? 0.01 : 0.5) * std::sin(2 * M_PI * 1000 * i / rate));
            for (int at = 0; at < frames; at += 512)
                fx.process(timed, 0, step.data() + size_t(at) * 2, std::min(512, frames - at), rate);
            auto envelopeDb = [&](int center) {
                float peak = 0;
                for (int i = center - 24; i < center + 24; ++i)
                    peak = std::max(peak, std::abs(step[size_t(i) * 2]));
                return 20 * std::log10(peak / 0.5);
            };
            const double final = envelopeDb(rate - 100); // -(24 dB over * 0.9) = -21.6
            QVERIFY2(near(final, -21.6, 1), qPrintable(QString::number(final)));
            int crossed = -1;
            for (int i = rate / 2 + 24; i < rate - 100; i += 12)
                if (envelopeDb(i) <= final * 0.632) { crossed = i - rate / 2; break; }
            QVERIFY2(crossed > 0 && near(crossed / 48.0, 20, 6), qPrintable(QString::number(crossed / 48.0)));
        }

        // Hard Limiter: loud bursts never pass -1 dB; quiet passes untouched;
        // unlinked, a loud left doesn't duck the right.
        {
            QVector<Effect> limit{rackEffect("limiter", {{"ceiling", -1}, {"inputBoost", 6}})};
            AudioFx fx;
            const int rate = 48000;
            std::vector<float> burst(size_t(rate) * 2);
            for (int i = 0; i < rate; ++i) {
                const float v = (i / 4800) % 2 ? (i % 200 < 100 ? 0.95f : -0.95f) : float(0.2 * std::sin(2 * M_PI * 440 * i / rate));
                burst[size_t(i) * 2] = v;
                burst[size_t(i) * 2 + 1] = v * 0.5f;
            }
            for (int at = 0; at < rate; at += 777)
                fx.process(limit, 0, burst.data() + size_t(at) * 2, std::min(777, rate - at), rate);
            float worst = 0;
            for (float v : burst)
                worst = std::max(worst, std::abs(v));
            QVERIFY2(worst <= float(std::pow(10, -1.0 / 20)) + 1e-6f, qPrintable(QString::number(worst)));
            QVERIFY(near(toneThrough(QVector<Effect>{rackEffect("limiter", {{"ceiling", -1}})}, 1000, 0.1), 0, 0.1));
            QVector<Effect> apart{rackEffect("limiter", {{"ceiling", -6}, {"link", 0}})};
            AudioFx sides;
            std::vector<float> lr(size_t(rate) * 2);
            for (int i = 0; i < rate; ++i) {
                lr[size_t(i) * 2] = float(0.9 * std::sin(2 * M_PI * 300 * i / rate));
                lr[size_t(i) * 2 + 1] = float(0.1 * std::sin(2 * M_PI * 300 * i / rate));
            }
            for (int at = 0; at < rate; at += 1024)
                sides.process(apart, 0, lr.data() + size_t(at) * 2, std::min(1024, rate - at), rate);
            float right = 0;
            for (int i = rate / 2; i < rate; ++i)
                right = std::max(right, std::abs(lr[size_t(i) * 2 + 1]));
            QVERIFY2(near(right, 0.1, 0.002), qPrintable(QString::number(right)));
        }

        // Noise Gate: under the threshold it takes Level Reduction off;
        // over it, the sound passes.
        QVector<Effect> gate{rackEffect("noiseGate", {{"threshold", -30}, {"reduction", -24}})};
        QVERIFY2(near(toneThrough(gate, 1000, 0.01), -24, 0.5), qPrintable(QString::number(toneThrough(gate, 1000, 0.01))));
        QVERIFY(near(toneThrough(gate, 1000, 0.3), 0, 0.1));
        // Gating only above 2 kHz leaves a quiet 100 Hz alone.
        QVector<Effect> highGate{rackEffect("noiseGate", {{"threshold", -30}, {"reduction", -40}, {"above", 2}})};
        QVERIFY(near(toneThrough(highGate, 100, 0.01), 0, 0.3));
        QVERIFY(toneThrough(highGate, 8000, 0.01) < -35);
    }

    void moreDynamicsMeasureRight()
    {
        auto near = [](double value, double wanted, double tolerance) { return std::abs(value - wanted) <= tolerance; };
        // DeEsser: a 12 kHz "ess" at -6 dB, threshold -30, takes the full
        // 12 dB (less the low band's skirt); 500 Hz is untouched; listening
        // gives the esses band only.
        QVector<Effect> ess{rackEffect("deesser", {{"threshold", -30}, {"reduction", 12}, {"frequency", 4000}})};
        QVERIFY2(near(toneThrough(ess, 12000, 0.5), -12, 1), qPrintable(QString::number(toneThrough(ess, 12000, 0.5))));
        QVERIFY(near(toneThrough(ess, 500, 0.5), 0, 0.2));
        QVector<Effect> listen{rackEffect("deesser", {{"listen", 1}, {"frequency", 5000}})};
        QVERIFY(toneThrough(listen, 500, 0.5) < -40);
        // Upward Compressor: -40 dB under a -30 threshold at 2:1 comes up
        // 5 dB; under the noise floor nothing moves.
        QVector<Effect> up{rackEffect("upwardCompressor", {{"threshold", -30}, {"ratio", 2}, {"floor", -60}})};
        QVERIFY2(near(toneThrough(up, 1000, 0.01), 5, 0.6), qPrintable(QString::number(toneThrough(up, 1000, 0.01))));
        QVERIFY(near(toneThrough(up, 1000, 0.0001), 0, 0.2));
        QVERIFY(near(toneThrough(up, 1000, 0.5), 0, 0.2));
        // Leveler: a -30 dB tone rides up to the -18 dB target.
        QVector<Effect> level{rackEffect("leveler", {{"target", -18}, {"maxBoost", 20}, {"speed", 100}})};
        QVERIFY2(near(toneThrough(level, 1000, std::pow(10, -30 / 20.0)), 12, 0.5), qPrintable(QString::number(toneThrough(level, 1000, std::pow(10, -30 / 20.0)))));
        // Transient Shaper: steady tone unchanged; +12 dB attack makes a
        // burst's onset jump out over its body.
        QVector<Effect> shape{rackEffect("transientShaper", {{"attack", 12}})};
        QVERIFY(near(toneThrough(shape, 1000, 0.2), 0, 0.3));
        {
            std::vector<float> burst(48000 * 2, 0.0f);
            for (int i = 24000; i < 48000; ++i)
                burst[size_t(i) * 2] = burst[size_t(i) * 2 + 1] = float(0.1 * std::sin(2 * M_PI * 500 * i / 48000));
            const std::vector<float> out = runThrough(shape, burst);
            float onset = 0, body = 0;
            for (int i = 24000; i < 24000 + 480; ++i)
                onset = std::max(onset, std::abs(out[size_t(i) * 2]));
            for (int i = 40000; i < 48000; ++i)
                body = std::max(body, std::abs(out[size_t(i) * 2]));
            QVERIFY2(onset > body * 2, qPrintable(QString("%1 %2").arg(onset).arg(body)));
        }
        // Clipper: a 5 kHz sine driven 12 dB into soft clipping. With 4x
        // oversampling its 7th harmonic (35 kHz) barely folds back to 13 kHz;
        // without, it does.
        auto alias = [&](int oversample) {
            QVector<Effect> clip{rackEffect("clipper", {{"input", 12}, {"ceiling", -6}, {"oversample", oversample}})};
            const std::vector<float> out = runThrough(clip, sine(5000, 0.5, 48000));
            return 20 * std::log10(amplitudeAt(out, 24000, 48000, 13000) / amplitudeAt(out, 24000, 48000, 5000));
        };
        const double clean = alias(2), dirty = alias(0);
        QVERIFY2(clean < -70 && dirty > clean + 20, qPrintable(QString("%1 %2").arg(clean).arg(dirty)));
        // And the ceiling holds (soft shape, give or take the filter's ripple).
        const std::vector<float> loud = runThrough(QVector<Effect>{rackEffect("clipper", {{"input", 24}, {"ceiling", -6}})}, sine(200, 0.5, 48000));
        float peak = 0;
        for (size_t i = 4800; i < loud.size(); ++i)
            peak = std::max(peak, std::abs(loud[i]));
        QVERIFY2(peak < 0.5f * 1.12f, qPrintable(QString::number(peak)));
    }

    void toneEffectsMeasureRight()
    {
        auto near = [](double value, double wanted, double tolerance) { return std::abs(value - wanted) <= tolerance; };
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        // Distortion: Drive 0 soft overdrive is transparent; 4x oversampled
        // drive keeps aliases (35 kHz folded to 13 kHz) 60 dB down (40 for
        // the hard-edged shapes).
        QVERIFY(near(toneThrough(QVector<Effect>{rackEffect("distortion", {{"drive", 0}})}, 1000, 0.3), 0, 0.05));
        for (int type = 0; type <= 10; ++type) {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("distortion", {{"type", type}, {"drive", 80}})}, sine(5000, 0.5, 48000));
            const double fundamental = amplitudeAt(out, 24000, 48000, 5000), alias = amplitudeAt(out, 24000, 48000, 13000);
            // Hard edges (Hard Clipping, Hard Overdrive, Expand) have harmonics
            // strong enough that some fold back even at 4x.
            const bool hard = type == 0 || type == 4 || type == 7;
            QVERIFY2(fundamental > 0.01 && db(alias, fundamental) < (hard ? -40 : -60), qPrintable(QString("type %1: %2 dB").arg(type).arg(db(alias, fundamental))));
            for (float v : out)
                QVERIFY(std::isfinite(v));
        }
        // Even Harmonics makes a 2nd harmonic; Cubic Curve a 3rd and no 2nd.
        {
            const std::vector<float> even = runThrough(QVector<Effect>{rackEffect("distortion", {{"type", 6}, {"drive", 80}})}, sine(1000, 0.5, 48000));
            QVERIFY(db(amplitudeAt(even, 24000, 48000, 2000), amplitudeAt(even, 24000, 48000, 1000)) > -30);
            const std::vector<float> odd = runThrough(QVector<Effect>{rackEffect("distortion", {{"type", 5}, {"drive", 100}})}, sine(1000, 0.8, 48000));
            QVERIFY(db(amplitudeAt(odd, 24000, 48000, 3000), amplitudeAt(odd, 24000, 48000, 1000)) > -30);
            QVERIFY(db(amplitudeAt(odd, 24000, 48000, 2000), amplitudeAt(odd, 24000, 48000, 1000)) < -80);
        }
        // Frequency Shifter: 1 kHz up 100 Hz lands at 1.1 kHz; the mirror
        // at 900 Hz stays 30 dB under.
        {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("frequencyShifter", {{"shift", 100}})}, sine(1000, 0.3, 48000));
            const double up = amplitudeAt(out, 24000, 48000, 1100), mirror = amplitudeAt(out, 24000, 48000, 900);
            QVERIFY2(near(up, 0.3, 0.03) && db(mirror, up) < -30, qPrintable(QString("%1 %2").arg(up).arg(mirror)));
        }
        // Ring Modulator: 1 kHz x 440 Hz is 560 Hz and 1440 Hz, half each.
        {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("ringModulator", {{"frequency", 440}})}, sine(1000, 0.4, 48000));
            QVERIFY(near(amplitudeAt(out, 24000, 48000, 560), 0.2, 0.02));
            QVERIFY(near(amplitudeAt(out, 24000, 48000, 1440), 0.2, 0.02));
            QVERIFY(amplitudeAt(out, 24000, 48000, 1000) < 0.01);
        }
        // Tremolo at 100 %: the level swings from silence to full.
        {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("tremolo", {{"wet", 100}, {"frequency", 4}})}, sine(1000, 0.5, 48000));
            float lowest = 1, highest = 0;
            for (int w = 0; w < 48; ++w) {
                float peak = 0;
                for (int i = w * 1000; i < w * 1000 + 1000; ++i)
                    peak = std::max(peak, std::abs(out[size_t(i) * 2]));
                lowest = std::min(lowest, peak);
                highest = std::max(highest, peak);
            }
            QVERIFY2(lowest < 0.05f && highest > 0.45f, qPrintable(QString("%1 %2").arg(lowest).arg(highest)));
        }
        // Vibrato: 100 cents of depth moves a 1 kHz tone between about
        // 944 Hz and 1059 Hz (zero crossings over a short window).
        {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("vibrato", {{"depth", 100}, {"frequency", 2}})}, sine(1000, 0.5, 48000 * 2));
            double lowest = 1e9, highest = 0;
            for (int start = 48000; start + 960 < 96000; start += 480) {
                int crossings = 0;
                double first = -1, last = -1;
                for (int i = start; i < start + 960; ++i) {
                    const float a = out[size_t(i) * 2], b = out[size_t(i + 1) * 2];
                    if (a < 0 && b >= 0) {
                        const double at = i + a / (a - b);
                        if (first < 0) first = at;
                        last = at;
                        ++crossings;
                    }
                }
                if (crossings > 2) {
                    const double hz = (crossings - 1) / ((last - first) / 48000.0);
                    lowest = std::min(lowest, hz);
                    highest = std::max(highest, hz);
                }
            }
            QVERIFY2(near(lowest, 944, 25) && near(highest, 1059, 25), qPrintable(QString("%1 %2").arg(lowest).arg(highest)));
        }
        // Bit Crusher: 24 bits at the full rate is transparent; 4 bits is not.
        QVERIFY(near(toneThrough(QVector<Effect>{rackEffect("bitCrusher", {{"bits", 24}, {"rate", 48000}})}, 1000, 0.3), 0, 0.05));
        {
            const std::vector<float> in = sine(1000, 0.3, 48000);
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("bitCrusher", {{"bits", 4}, {"rate", 48000}})}, in);
            double noise = 0;
            for (size_t i = 0; i < in.size(); ++i)
                noise = std::max(noise, double(std::abs(out[i] - in[i])));
            QVERIFY(noise > 0.02 && noise < 0.07);
        }
        // Auto-Pan: the sound sits left, then right.
        {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("autoPan", {{"depth", 100}, {"frequency", 1}, {"wave", 4}})}, sine(500, 0.3, 48000));
            auto side = [&](int from, int c) {
                double sum = 0;
                for (int i = from; i < from + 4800; ++i)
                    sum += out[size_t(i) * 2 + c] * out[size_t(i) * 2 + c];
                return sum;
            };
            QVERIFY(side(9600, 1) > side(9600, 0) * 100); // first half of the square: right
            QVERIFY(side(33600, 0) > side(33600, 1) * 100);
        }
    }

    void audioProcessingMeasuresRight()
    {
        namespace ap = audioprocess;
        const int rate = 48000;
        auto peakOf = [](const ap::Buffer &b) { float p = 0; for (float v : b) p = std::max(p, std::abs(v)); return p; };
        // Normalize: peak lands on the target; DC goes.
        {
            ap::Buffer b = sine(440, 0.25, rate);
            for (float &v : b) v += 0.1f;
            ap::normalize(b, -1, true, false);
            QVERIFY(std::abs(20 * std::log10(peakOf(b)) + 1) < 0.1);
            const ap::Stats st = ap::stats(b, rate);
            QVERIFY(std::abs(st.dcLeft) < 1e-4 && std::abs(st.dcRight) < 1e-4);
        }
        // Loudness Normalization: integrated loudness at the target ± 0.5 LU.
        {
            ap::Buffer b = sine(1000, 0.05, rate * 5);
            QVERIFY(ap::normalizeLoudness(b, rate, -16, false));
            QVERIFY2(std::abs(ap::stats(b, rate).lufs + 16) < 0.5, qPrintable(QString::number(ap::stats(b, rate).lufs)));
            QVERIFY(ap::normalizeLoudness(b, rate, -20, true));
            QVERIFY(std::abs(ap::stats(b, rate).rmsDb + 20) < 0.05);
        }
        // Statistics on a known sine: peak -6 dB, RMS -9 dB, nothing clipped.
        {
            const ap::Stats st = ap::stats(sine(1000, 0.5, rate), rate);
            QVERIFY(std::abs(st.peakDb + 6.02) < 0.05 && std::abs(st.rmsDb + 9.03) < 0.05 && st.clipped == 0);
        }
        // Contrast: a 20 dB difference measures 20.
        QVERIFY(std::abs(ap::contrastDb(sine(500, 0.5, rate), sine(500, 0.05, rate)) - 20) < 0.01);
        // Reverse is exact (twice gives the original back).
        {
            const ap::Buffer a = sine(333, 0.4, 1001);
            ap::Buffer b = a;
            ap::reverse(b);
            QCOMPARE(b[0], a[2000]);
            ap::reverse(b);
            QVERIFY(b == a);
        }
        // Fades: start silent, end full; a fade out leaves silence after.
        for (int curve = 0; curve <= 4; ++curve) {
            QVERIFY(ap::fadeGain(ap::Curve(curve), 0) < 1e-6 && std::abs(ap::fadeGain(ap::Curve(curve), 1) - 1) < 1e-6);
            ap::Buffer b(size_t(rate) * 2, 0.5f);
            ap::fade(b, 0, rate / 2, false, ap::Curve(curve));
            QVERIFY(std::abs(b[0] - 0.5f) < 1e-3 && b[size_t(rate) * 3 / 2] == 0.0f && b[size_t(rate) - 2] < 0.01f);
        }
        // Clip Fix: a sine clipped at 50 % of its peak comes back within 2 dB.
        {
            ap::Buffer b = sine(200, 0.8, rate);
            for (float &v : b) v = std::clamp(v, -0.4f, 0.4f);
            QVERIFY(ap::clipFix(b, 95, 0) > 0);
            QVERIFY2(std::abs(20 * std::log10(peakOf(b) / 0.8)) < 2, qPrintable(QString::number(peakOf(b))));
        }
        // Repair and dropouts: a 3 ms hole in a tone is filled closely.
        {
            const ap::Buffer clean = sine(300, 0.5, rate);
            ap::Buffer b = clean;
            ap::silence(b, 10000, 10144);
            QCOMPARE(ap::fixDropouts(b, rate), 1);
            float worst = 0;
            for (size_t i = 0; i < b.size(); ++i) worst = std::max(worst, std::abs(b[i] - clean[i]));
            QVERIFY2(worst < 0.02f, qPrintable(QString::number(worst)));
        }
        // Find Clipping: three runs found, short single peaks ignored.
        {
            ap::Buffer b = sine(100, 0.5, rate);
            for (int run : {1000, 20000, 40000})
                for (int i = run; i < run + 10; ++i) b[size_t(i) * 2] = 1.0f;
            b[size_t(30000) * 2] = 1.0f; // one sample: not clipping
            const QVector<ap::Span> found = ap::findClipping(b);
            QCOMPARE(found.size(), 3);
            QCOMPARE(found[1].from, int64_t(20000));
            QCOMPARE(found[1].to, int64_t(20010));
        }
        // Label Sounds: three bursts with silence between.
        ap::Buffer bursts(size_t(rate) * 6 * 2, 0.0f);
        for (int k = 0; k < 3; ++k) {
            const ap::Buffer t = sine(800, 0.5, rate / 2);
            std::copy(t.begin(), t.end(), bursts.begin() + ptrdiff_t(k * 2 * rate) * 2);
        }
        {
            const QVector<ap::Span> sounds = ap::findSounds(bursts, rate, -30, 0.5, 0.1);
            QCOMPARE(sounds.size(), 3);
            QVERIFY(std::abs(sounds[1].from - 2 * rate) < rate / 50);
            QCOMPARE(ap::findBeats(bursts, rate, 50).size(), 3);
        }
        // Truncate Silence: three 1.5 s gaps (and the 1.5 s tail) cut to
        // 0.5 s each: 4 s shorter, within a window.
        {
            QVector<ap::Span> removed;
            const ap::Buffer out = ap::truncateSilence(bursts, rate, -40, 0.5, 0, 0.5, 50, &removed);
            QCOMPARE(removed.size(), 3);
            const double seconds = double(out.size() / 2) / rate;
            QVERIFY2(std::abs(seconds - 3.0) < 0.05, qPrintable(QString::number(seconds)));
            const ap::Buffer half = ap::truncateSilence(bursts, rate, -40, 0.5, 1, 0.1, 50);
            QVERIFY(std::abs(double(half.size() / 2) / rate - (6 - 2.25)) < 0.05);
        }
        // Generators.
        {
            const ap::Buffer t = ap::tone(rate, rate, ap::Sine, 1000, 0.5);
            QVERIFY(std::abs(amplitudeAt(t, 0, rate, 1000) - 0.5) < 0.005);
            const ap::Buffer sq = ap::tone(rate, rate, ap::SquareNoAlias, 1000, 0.5);
            QVERIFY(std::abs(amplitudeAt(sq, 0, rate, 3000) / amplitudeAt(sq, 0, rate, 1000) - 1.0 / 3) < 0.01);
            const ap::Buffer c = ap::chirp(rate, rate * 2, ap::Sine, 200, 2000, 0.5, 0.5, false);
            QVERIFY(amplitudeAt(c, 0, rate / 10, 245) > 0.3 && amplitudeAt(c, rate * 19 / 10, rate * 2, 1955) > 0.3);
            // DTMF "5": 770 + 1336 Hz, none of the other rows/columns.
            const ap::Buffer d = ap::dtmf(rate, "5", 0.5, 100, 0.8);
            QVERIFY(amplitudeAt(d, 0, rate / 2, 770) > 0.3 && amplitudeAt(d, 0, rate / 2, 1336) > 0.3);
            QVERIFY(amplitudeAt(d, 0, rate / 2, 697) < 0.02 && amplitudeAt(d, 0, rate / 2, 1209) < 0.02);
            // Pink noise falls ~3 dB per octave (between 250 Hz-1 kHz and 2-8 kHz bands).
            const ap::Buffer pink = ap::noise(rate, rate * 8, ap::Pink, 0.5);
            dsp::Stft stft;
            stft.setup(4096);
            std::vector<double> power(2049, 0.0);
            ap::Buffer copy = pink;
            stft.processStereo(copy.data(), int(copy.size() / 2), [&](std::complex<float> *l, std::complex<float> *) {
                for (int k = 0; k < 2049; ++k) power[size_t(k)] += std::norm(l[k]);
            });
            auto band = [&](double lo, double hi) {
                double sum = 0; int n = 0;
                for (int k = int(lo * 4096 / rate); k <= int(hi * 4096 / rate); ++k) { sum += power[size_t(k)]; ++n; }
                return 10 * std::log10(sum / n);
            };
            const double slope = (band(2000, 8000) - band(250, 1000)) / 3; // dB per octave
            QVERIFY2(std::abs(slope + 3) < 1, qPrintable(QString::number(slope)));
            const ap::Buffer r = ap::rhythm(rate, 120, 4, 2, 0, 0.8);
            QCOMPARE(int64_t(r.size() / 2), int64_t(rate) * 4);
            QCOMPARE(ap::findBeats(r, rate, 30).size(), 8);
            for (const QString &kind : {"pluck", "risset", "noise", "silence"}) {
                const std::vector<float> g = ClipOps::generate(kind, {{"seconds", 1}}, rate);
                QCOMPARE(int(g.size()), rate * 2);
                for (float v : g) QVERIFY(std::isfinite(v) && std::abs(v) <= 1.0f);
            }
        }
    }
    void timeAndPitchProcessingMeasureRight()
    {
        namespace ap = audioprocess;
        const int rate = 48000;
        auto seconds = [&](const ap::Buffer &b) { return double(b.size() / 2) / rate; };
        const ap::Buffer a440 = sine(440, 0.5, rate * 2);
        // Resample / Change Speed: +100 % is half as long, an octave up, and
        // what would alias (15 kHz going to 30 kHz) is filtered away.
        {
            const ap::Buffer fast = ap::changeSpeed(a440, 100);
            QVERIFY(std::abs(seconds(fast) - 1.0) < 0.001);
            QVERIFY(std::abs(amplitudeAt(fast, 4800, 43200, 880) - 0.5) < 0.01);
            const ap::Buffer high = ap::resample(sine(15000, 0.5, rate), 2);
            float most = 0;
            for (size_t i = 2000; i < high.size() - 2000; ++i) most = std::max(most, std::abs(high[i]));
            QVERIFY2(most < 0.005f, qPrintable(QString::number(most)));
            const ap::Buffer slow = ap::resample(sine(1000, 0.5, rate), 0.5);
            QVERIFY(std::abs(amplitudeAt(slow, 4800, 91200, 500) - 0.5) < 0.01);
        }
        // Change Tempo: 50 % faster is 2/3 as long, still 440 Hz, same level.
        {
            const ap::Buffer quick = ap::changeTempo(a440, rate, 50, 50);
            QVERIFY2(std::abs(seconds(quick) - 2.0 / 1.5) < 0.03, qPrintable(QString::number(seconds(quick))));
            const double kept = amplitudeAt(quick, 4800, int(quick.size() / 2) - 4800, 440);
            QVERIFY2(std::abs(20 * std::log10(kept / 0.5)) < 1, qPrintable(QString::number(kept)));
            QVERIFY(amplitudeAt(quick, 4800, int(quick.size() / 2) - 4800, 660) < 0.02);
            const ap::Buffer slower = ap::changeTempo(a440, rate, -50, -50);
            QVERIFY(std::abs(seconds(slower) - 4.0) < 0.06);
            // Sliding Stretch from 0 % to +100 %: ln 2 of the length.
            const ap::Buffer slide = ap::changeTempo(sine(440, 0.5, rate * 4), rate, 0, 100);
            QVERIFY2(std::abs(seconds(slide) - 4 * std::log(2.0)) < 0.06, qPrintable(QString::number(seconds(slide))));
        }
        // Change Pitch: +12 semitones is 880 Hz, same length.
        {
            const ap::Buffer up = ap::changePitch(a440, rate, 12, false);
            QCOMPARE(up.size(), a440.size());
            QVERIFY2(amplitudeAt(up, 9600, 86400, 880) > 0.4 && amplitudeAt(up, 9600, 86400, 440) < 0.02,
                     qPrintable(QString("%1 %2").arg(amplitudeAt(up, 9600, 86400, 880)).arg(amplitudeAt(up, 9600, 86400, 440))));
        }
        // Paulstretch: four times as long, still mostly 440 Hz.
        {
            const ap::Buffer long4 = ap::paulstretch(a440, rate, 4, 0.25);
            QVERIFY2(std::abs(seconds(long4) - 8) < 0.3, qPrintable(QString::number(seconds(long4))));
            const int mid = int(long4.size() / 4);
            QVERIFY(amplitudeAt(long4, mid - rate / 2, mid + rate / 2, 440) > 10 * amplitudeAt(long4, mid - rate / 2, mid + rate / 2, 1000));
            for (float v : long4) QVERIFY(std::isfinite(v));
        }
    }
    void creativeEffectsMeasureRight()
    {
        const int rate = 48000;
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        auto run = [&](const Effect &e, const std::vector<float> &in) { return runThrough(QVector<Effect>{e}, in); };
        // Octaver: one and two octaves down, one up.
        {
            const std::vector<float> in = sine(200, 0.5, rate);
            const auto sub1 = run(rackEffect("octaver", {{"sub1", 100}, {"dry", 0}}), in);
            QVERIFY2(amplitudeAt(sub1, 9600, 48000, 100) > 0.1, qPrintable(QString::number(amplitudeAt(sub1, 9600, 48000, 100))));
            const auto sub2 = run(rackEffect("octaver", {{"sub1", 0}, {"sub2", 100}, {"dry", 0}}), in);
            QVERIFY(amplitudeAt(sub2, 9600, 48000, 50) > 0.1);
            const auto up = run(rackEffect("octaver", {{"sub1", 0}, {"up", 100}, {"dry", 0}}), in);
            QVERIFY(amplitudeAt(up, 9600, 48000, 400) > 0.1 && amplitudeAt(up, 9600, 48000, 200) < 0.01);
        }
        // Tape Stop at half speed: an octave down.
        {
            const auto half = run(rackEffect("tapeStop", {{"speed", 50}}), sine(1000, 0.5, rate));
            QVERIFY(amplitudeAt(half, 24000, 48000, 500) > 0.4 && amplitudeAt(half, 24000, 48000, 1000) < 0.02);
        }
        // Vocoder: a 1 kHz modulator on noise keeps the noise near 1 kHz;
        // a 100 Hz sawtooth on the sidechain carries noise's shape.
        {
            const auto out = run(rackEffect("vocoder", {{"carrier", 1}}), sine(1000, 0.5, rate));
            double nearBand = 0, far = 0;
            for (int hz = 900; hz <= 1100; hz += 25) nearBand += amplitudeAt(out, 9600, 48000, hz);
            for (int hz = 3900; hz <= 4100; hz += 25) far += amplitudeAt(out, 9600, 48000, hz);
            QVERIFY2(db(nearBand, far) > 20, qPrintable(QString::number(db(nearBand, far))));
            std::vector<float> saw(size_t(rate) * 2);
            for (int i = 0; i < rate; ++i) saw[size_t(i) * 2] = saw[size_t(i) * 2 + 1] = float(2 * std::fmod(100.0 * i / rate, 1.0) - 1) * 0.3f;
            std::vector<float> mod(size_t(rate) * 2);
            uint32_t seed = 9;
            for (float &v : mod) { seed = seed * 1664525u + 1013904223u; v = float(int32_t(seed)) / 2147483648.0f * 0.3f; }
            AudioFx fx;
            const Effect voc = rackEffect("vocoder", {{"carrier", 2}, {"sidechain", 1}});
            for (int at = 0; at < rate; at += 1024) {
                fx.setSidechains({saw.data() + size_t(at) * 2});
                fx.process(QVector<Effect>{voc}, 0, mod.data() + size_t(at) * 2, std::min(1024, rate - at), rate);
            }
            QVERIFY2(db(amplitudeAt(mod, 9600, 48000, 1000), amplitudeAt(mod, 9600, 48000, 1050)) > 15,
                     qPrintable(QString::number(db(amplitudeAt(mod, 9600, 48000, 1000), amplitudeAt(mod, 9600, 48000, 1050)))));
        }
        // Comb (feedback, 200 Hz): its harmonics pass, the frequencies between sink.
        {
            const Effect comb = rackEffect("comb", {{"frequency", 200}, {"feedback", 90}});
            const double on = amplitudeAt(run(comb, sine(400, 0.3, rate)), 24000, 48000, 400);
            const double off = amplitudeAt(run(comb, sine(500, 0.3, rate)), 24000, 48000, 500);
            QVERIFY2(std::abs(db(on, 0.3)) < 1.5 && db(off, on) < -15, qPrintable(QString("%1 %2").arg(on).arg(off)));
        }
        // Formant Filter on A: the first formant (730 Hz) stands over 1.6 kHz.
        {
            const Effect a = rackEffect("formantFilter", {{"vowel", 0}});
            QVERIFY(db(amplitudeAt(run(a, sine(730, 0.3, rate)), 24000, 48000, 730), amplitudeAt(run(a, sine(1600, 0.3, rate)), 24000, 48000, 1600)) > 10);
        }
        // Phase Rotator: every level kept.
        for (int hz : {60, 150, 1000, 8000})
            QVERIFY(std::abs(db(amplitudeAt(run(rackEffect("phaseRotator", {{"stages", 8}}), sine(hz, 0.3, rate)), 24000, 48000, hz), 0.3)) < 0.1);
        // Voice Filter (Telephone): 100 Hz and 8 kHz cut, 1 kHz kept.
        {
            const Effect phone = rackEffect("voiceFilter", {{"type", 0}, {"amount", 0}});
            QVERIFY(std::abs(db(amplitudeAt(run(phone, sine(1000, 0.1, rate)), 24000, 48000, 1000), 0.1)) < 1);
            QVERIFY(db(amplitudeAt(run(phone, sine(100, 0.1, rate)), 24000, 48000, 100), 0.1) < -15);
            QVERIFY(db(amplitudeAt(run(phone, sine(8000, 0.1, rate)), 24000, 48000, 8000), 0.1) < -15);
            for (int type = 0; type <= 4; ++type)
                for (float v : run(rackEffect("voiceFilter", {{"type", type}, {"amount", 100}, {"noise", 50}}), sine(500, 0.9, rate)))
                    QVERIFY(std::isfinite(v) && std::abs(v) < 2);
        }
        // Saturation: tape makes odd harmonics, tube with bias even ones; the
        // dry path lines up with the wet (no comb at half mix); the reported
        // latency is where an impulse comes out.
        {
            const auto tape = run(rackEffect("tapeSaturation", {{"drive", 100}, {"warmth", 0}}), sine(1000, 0.5, rate));
            QVERIFY(db(amplitudeAt(tape, 24000, 48000, 3000), amplitudeAt(tape, 24000, 48000, 1000)) > -40);
            QVERIFY(db(amplitudeAt(tape, 24000, 48000, 2000), amplitudeAt(tape, 24000, 48000, 1000)) < -60);
            const auto tube = run(rackEffect("tubeSaturation", {{"drive", 100}, {"bias", 80}, {"tone", 20000}}), sine(1000, 0.5, rate));
            QVERIFY(db(amplitudeAt(tube, 24000, 48000, 2000), amplitudeAt(tube, 24000, 48000, 1000)) > -30);
            const auto half = run(rackEffect("tubeSaturation", {{"drive", 0}, {"bias", 0}, {"tone", 20000}, {"mix", 50}}), sine(5000, 0.1, rate));
            QVERIFY2(std::abs(db(amplitudeAt(half, 24000, 48000, 5000), 0.1)) < 1, qPrintable(QString::number(db(amplitudeAt(half, 24000, 48000, 5000), 0.1))));
            for (const QString &type : {"tubeSaturation", "tapeSaturation", "vocalReduction"}) {
                const Effect e = rackEffect(type, type == "tubeSaturation" ? QVariantMap{{"drive", 0}, {"bias", 0}, {"tone", 20000}} : QVariantMap{{"drive", 0}, {"warmth", 0}});
                std::vector<float> click(size_t(rate) * 2, 0.0f);
                click[size_t(10000) * 2] = 0.5f;
                click[size_t(10000) * 2 + 1] = type == "vocalReduction" ? -0.5f : 0.5f; // all side: kept
                const auto out = run(e, click);
                int at = 0;
                for (int i = 0; i < rate; ++i) if (std::abs(out[size_t(i) * 2]) > std::abs(out[size_t(at) * 2])) at = i;
                QVERIFY2(std::abs(at - 10000 - audiorack::latency(e, 0, rate)) <= 1, qPrintable(QString("%1: %2 vs %3").arg(type).arg(at - 10000).arg(audiorack::latency(e, 0, rate))));
            }
        }
        // Exciter: harmonics above 3 kHz, the lows untouched.
        {
            const Effect ex = rackEffect("exciter", {{"drive", 100}, {"amount", 100}});
            const auto high = run(ex, sine(5000, 0.3, rate));
            QVERIFY(amplitudeAt(high, 24000, 48000, 15000) > 0.003);
            QVERIFY(std::abs(db(amplitudeAt(run(ex, sine(300, 0.3, rate)), 24000, 48000, 300), 0.3)) < 0.5);
        }
        // Haas: the right side 15 ms late.
        {
            std::vector<float> click(size_t(rate) * 2, 0.0f);
            click[size_t(1000) * 2] = click[size_t(1000) * 2 + 1] = 1.0f;
            const auto out = run(rackEffect("haas", {{"delay", 15}}), click);
            QVERIFY(out[size_t(1000) * 2] > 0.99f);
            int at = 0;
            for (int i = 0; i < 4000; ++i) if (out[size_t(i) * 2 + 1] > out[size_t(at) * 2 + 1]) at = i;
            QCOMPARE(at, 1000 + 720);
        }
        // Mid/Side: encode then decode is the identity; Stereo Rotation by 90°.
        {
            std::vector<float> in = sine(440, 0.3, 4800);
            for (size_t i = 1; i < in.size(); i += 2) in[i] *= -0.5f;
            const auto back = runThrough(QVector<Effect>{rackEffect("midSide", {{"mode", 0}}), rackEffect("midSide", {{"mode", 1}})}, in);
            for (size_t i = 0; i < in.size(); ++i) QVERIFY(std::abs(back[i] - in[i]) < 1e-5f);
            const auto turned = run(rackEffect("stereoRotation", {{"angle", 90}}), in);
            for (int i = 100; i < 4800; ++i) {
                QVERIFY(std::abs(turned[size_t(i) * 2] + in[size_t(i) * 2 + 1]) < 1e-4f);
                QVERIFY(std::abs(turned[size_t(i) * 2 + 1] - in[size_t(i) * 2]) < 1e-4f);
            }
        }
        // Vocal Reduction: a centered tone goes, one all in the sides stays;
        // Isolate the other way round.
        {
            std::vector<float> in = sine(1000, 0.3, rate * 2), side = sine(2000, 0.3, rate * 2);
            for (size_t i = 0; i < in.size(); i += 2) { in[i] += side[i]; in[i + 1] -= side[i + 1]; }
            const int lag = audiorack::latency(rackEffect("vocalReduction"), 0, rate);
            auto at = [&](const std::vector<float> &v, double hz) { std::vector<float> s(v.begin() + lag * 2, v.end()); return amplitudeAt(s, 24000, 72000, hz); };
            const auto removed = run(rackEffect("vocalReduction", {{"action", 0}}), in);
            QVERIFY2(db(at(removed, 1000), 0.3) < -30 && std::abs(db(at(removed, 2000), 0.3)) < 1,
                     qPrintable(QString("%1 %2").arg(db(at(removed, 1000), 0.3)).arg(db(at(removed, 2000), 0.3))));
            const auto isolated = run(rackEffect("vocalReduction", {{"action", 1}}), in);
            QVERIFY(std::abs(db(at(isolated, 1000), 0.3)) < 1 && db(at(isolated, 2000), 0.3) < -30);
        }
    }
    void audioPresetsAreValid()
    {
        int checked = 0;
        for (const EffectDef &def : effects::catalog()) {
            if (def.video)
                continue;
            for (const QVariant &v : audiopresets::forType(def.type)) {
                const QVariantMap preset = v.toMap();
                QVERIFY(!preset.value("name").toString().isEmpty());
                const QVariantMap values = preset.value("values").toMap();
                QVERIFY(!values.isEmpty());
                QVariantMap numbers;
                QVariantMap texts;
                for (auto it = values.begin(); it != values.end(); ++it) {
                    // Text values (a drawn curve) are the effect's strings.
                    if (std::any_of(def.strings.begin(), def.strings.end(), [&](const StringDef &d) { return d.key == it.key(); })) {
                        texts.insert(it.key(), it.value());
                        continue;
                    }
                    const auto p = std::find_if(def.params.begin(), def.params.end(), [&](const ParamDef &d) { return d.key == it.key(); });
                    QVERIFY2(p != def.params.end(), qPrintable(def.type + ": " + preset.value("name").toString() + " sets unknown " + it.key()));
                    const double x = it.value().toDouble();
                    QVERIFY2(x >= p->min && x <= p->max, qPrintable(def.type + "." + it.key() + " out of range"));
                    numbers.insert(it.key(), it.value());
                }
                // And it plays: a second of noise through it stays finite.
                Effect e = rackEffect(def.type, numbers);
                for (auto it = texts.begin(); it != texts.end(); ++it)
                    e.strings[it.key()] = it.value();
                std::vector<float> in(48000 * 2);
                uint32_t seed = 4;
                for (float &x : in) { seed = seed * 1664525u + 1013904223u; x = float(int32_t(seed)) / 2147483648.0f * 0.3f; }
                for (float x : runThrough(QVector<Effect>{e}, in))
                    QVERIFY(std::isfinite(x) && std::abs(x) < 8);
                ++checked;
            }
        }
        QVERIFY(checked > 60);
        for (const char *type : {"multiband", "compressor", "limiter", "noiseGate", "deesser", "parametricEq", "graphicEq10", "pitch", "chorus", "audacityReverb", "reverb", "delay", "distortion"})
            QVERIFY2(audiopresets::has(type), type);
        // A preset on a track effect is one undo step.
        MediaPool pool;
        Timeline timeline(&pool);
        int audio = -1;
        for (int t = 0; t < timeline.state().tracks.size(); ++t)
            if (!timeline.state().tracks[t].video) { audio = t; break; }
        QVERIFY(timeline.setTrackEffect(audio, 0, "compressor"));
        const QVariantMap heavy = audiopresets::forType("compressor")[3].toMap().value("values").toMap();
        QVERIFY(timeline.setTrackEffectParams(audio, 0, heavy, "Apply Preset"));
        QCOMPARE(timeline.state().tracks[audio].effects[0].params.value("ratio").value, 10.0);
        timeline.undo();
        QCOMPARE(timeline.state().tracks[audio].effects[0].params.value("ratio").value, 4.0);
    }
    void audioEffectsHoldUpEverywhere()
    {
        const int rate = 48000;
        std::vector<float> noise(size_t(rate) * 2);
        uint32_t seed = 21;
        for (float &x : noise) { seed = seed * 1664525u + 1013904223u; x = float(int32_t(seed)) / 2147483648.0f * 0.5f; }
        QStringList loudSilence, chunkDiffer;
        for (const EffectDef &def : effects::catalog()) {
            if (def.video || def.intrinsic || def.type.startsWith("ladspa") || def.type.contains(':'))
                continue;
            // Extremes: every value at its minimum, then at its maximum.
            // Extremes may stack a lot of gain (a parametric EQ at every
            // maximum is +240 dB at 20 kHz), so the test is that the output
            // stays finite and settles, not that it stays small: an unstable
            // filter keeps growing.
            auto blowsUp = [&](const Effect &e) {
                const auto out = runThrough(QVector<Effect>{e}, noise);
                const size_t q = out.size() / 4;
                double early = 0, late = 0;
                for (size_t i = 0; i < out.size(); ++i) {
                    if (!std::isfinite(out[i]))
                        return true;
                    if (i >= q && i < 2 * q)
                        early = std::max(early, double(std::abs(out[i])));
                    if (i >= 3 * q)
                        late = std::max(late, double(std::abs(out[i])));
                }
                return late > 1e12 || late > 8 * early + 1e-3;
            };
            for (int end = 0; end < 2; ++end) {
                Effect e = effects::make(def.type);
                for (const ParamDef &p : def.params)
                    e.params[p.key] = Param{end ? p.max : p.min, {}};
                if (blowsUp(e)) {
                    // Which value alone does it, to say so.
                    QStringList culprits;
                    for (const ParamDef &p : def.params) {
                        Effect one = effects::make(def.type);
                        one.params[p.key] = Param{end ? p.max : p.min, {}};
                        if (blowsUp(one))
                            culprits << p.key;
                    }
                    QFAIL(qPrintable(def.type + (end ? " blows up at maximum: " : " blows up at minimum: ") + culprits.join(", ")));
                }
            }
            const Effect e = effects::make(def.type);
            // Silence in, silence out (no hiss, hum or offset of its own).
            const std::vector<float> quiet = runThrough(QVector<Effect>{e}, std::vector<float>(size_t(rate) * 2, 0.0f));
            float most = 0;
            for (float x : quiet) most = std::max(most, std::abs(x));
            if (most > 1e-5f)
                loudSilence << QString("%1 (%2)").arg(def.type).arg(most);
            // The same sound whatever the block size.
            // (333 is no power of two, so nothing that steps every N samples
            // from a block's start can hide.)
            const std::vector<float> small = runThrough(QVector<Effect>{e}, noise, 64), odd = runThrough(QVector<Effect>{e}, noise, 333),
                                     big = runThrough(QVector<Effect>{e}, noise, 4096);
            float worst = 0;
            for (size_t i = 0; i < small.size(); ++i) worst = std::max({worst, std::abs(small[i] - big[i]), std::abs(odd[i] - big[i])});
            if (worst > 1e-4f)
                chunkDiffer << QString("%1 (%2)").arg(def.type).arg(worst);
        }
        QVERIFY2(loudSilence.isEmpty(), qPrintable("not silent: " + loudSilence.join(", ")));
        QVERIFY2(chunkDiffer.isEmpty(), qPrintable("block size changes: " + chunkDiffer.join(", ")));
    }
    void alignTracksMovesEachTrackAsABlock()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("beep.wav");
        QVERIFY(audioprocess::writeWav(path, sine(440, 0.3, 48000), 48000));
        MediaPool pool;
        pool.load({path}, {});
        Timeline timeline(&pool);
        ClipOps ops(&timeline, &pool);
        QList<int> audioTracks;
        for (int t = 0; t < timeline.state().tracks.size(); ++t)
            if (!timeline.state().tracks[t].video)
                audioTracks.append(t);
        QVERIFY(audioTracks.size() >= 2);
        const qint64 fps = qint64(std::lround(timeline.state().fps()));
        auto put = [&](qint64 at, int track) {
            int id = -1;
            for (const QVariant &v : timeline.placeMedia(path, at, track, false, -1, -1, 0, 2))
                id = v.toInt();
            return id;
        };
        const int a = put(2 * fps, audioTracks[0]), a2 = put(4 * fps, audioTracks[0]), b = put(7 * fps, audioTracks[1]);
        QVERIFY(a >= 0 && a2 >= 0 && b >= 0);
        auto startOf = [&](int id) { return timeline.state().find(id)->start; };
        const QVariantList all{a, a2, b};
        // Start to Zero: each track's block keeps its own spacing.
        QCOMPARE(ops.alignClips(all, "startToZero", 0), 2);
        QCOMPARE(startOf(a), 0);
        QCOMPARE(startOf(a2), 2 * fps);
        QCOMPARE(startOf(b), 0);
        timeline.undo();
        QCOMPARE(startOf(b), 7 * fps);
        // Together: every block starts where the earliest does.
        QCOMPARE(ops.alignClips(all, "together", 0), 1);
        QCOMPARE(startOf(b), 2 * fps);
        timeline.undo();
        // End to Cursor: the block ends at the cursor.
        QCOMPARE(ops.alignClips({a, a2}, "endToCursor", 10 * fps), 1);
        QCOMPARE(timeline.state().find(a2)->end(), 10 * fps);
        QCOMPARE(startOf(a), 10 * fps - 3 * fps);
        timeline.undo();
        // End to End: track 2 starts where track 1's block ends.
        QCOMPARE(ops.alignClips(all, "endToEnd", 0), 1);
        QCOMPARE(startOf(b), timeline.state().find(a2)->end());
        timeline.undo();
        QCOMPARE(ops.alignClips(all, "startToCursor", 2 * fps), 1);
        QCOMPARE(startOf(b), 2 * fps);
        QCOMPARE(ops.alignClips(all, "nonsense", 0), 0);
        // The tooltip's loudness: measured in the background, then cached.
        QVERIFY(ops.clipLoudness(a).isEmpty());
        QSignalSpy measured(&ops, &ClipOps::loudnessMeasured);
        QVERIFY(measured.wait(5000));
        const QVariantMap loud = ops.clipLoudness(a);
        // A 0.3 sine in both channels: -0.691 + 10 log10(2 * 0.045), about
        // -11 LUFS (K-weighting is near flat at 440 Hz).
        QVERIFY2(std::abs(loud.value("lufs").toDouble() - -11.1) < 1, qPrintable(QString::number(loud.value("lufs").toDouble())));
        QVERIFY(loud.value("truePeakDb").toDouble() < -10 && loud.value("truePeakDb").toDouble() > -11);
        timeline.undo();
        // The whole sequence the same way, rendered in parallel segments:
        // the same 0.3 sine, so near the same loudness (the 400 ms blocks
        // straddling each one-second clip's edges pass the relative gate and
        // pull it down a little), and exactly the same whatever the threads.
        const QVariantMap one = ClipOps::loudnessOf(timeline.scene(), 1), many = ClipOps::loudnessOf(timeline.scene(), 4);
        QVERIFY2(std::abs(one.value("lufs").toDouble() - loud.value("lufs").toDouble()) < 1.5, qPrintable(QString::number(one.value("lufs").toDouble())));
        QCOMPARE(one.value("lufs").toDouble(), many.value("lufs").toDouble());
        QVERIFY(std::abs(one.value("seconds").toDouble() - 8) < 0.2); // up to b's end at 8 s
        QCOMPARE(one.value("dialogueSeconds").toDouble(), 0.0);
        // Dialogue gating: only b is dialogue, so its second is all that's
        // measured, at the sine's loudness without the gaps around it.
        QVERIFY(timeline.setClipValue({b}, "soundType", "dialogue"));
        const QVariantMap gated = ClipOps::loudnessOf(timeline.scene(), 2);
        QVERIFY(std::abs(gated.value("dialogueSeconds").toDouble() - 1) < 0.05);
        QVERIFY2(std::abs(gated.value("dialogueLufs").toDouble() - loud.value("lufs").toDouble()) < 0.5, qPrintable(QString::number(gated.value("dialogueLufs").toDouble())));
        timeline.undo();
        // Past one 10 s segment: with a clip straddling the seam, one
        // thread and four read the same.
        QVERIFY(put(9 * fps + fps / 2, audioTracks[0]) > 0);
        const QVariantMap seamOne = ClipOps::loudnessOf(timeline.scene(), 1), seamMany = ClipOps::loudnessOf(timeline.scene(), 4);
        QVERIFY(std::abs(seamOne.value("lufs").toDouble() - seamMany.value("lufs").toDouble()) < 0.05);
        QVERIFY(std::abs(seamOne.value("seconds").toDouble() - 10.5) < 0.2);
        timeline.undo();
        // Trim Audio: only In..Out stays; the clip wholly outside goes.
        QCOMPARE(ops.trimToRange(all), 0); // no In/Out yet
        timeline.setInPoint(2 * fps + fps / 2);
        timeline.setOutPoint(4 * fps + fps / 2);
        QCOMPARE(ops.trimToRange(all), 3);
        QCOMPARE(startOf(a), 2 * fps + fps / 2);
        QCOMPARE(timeline.state().find(a)->end(), 3 * fps);
        QCOMPARE(startOf(a2), 4 * fps);
        QCOMPARE(timeline.state().find(a2)->end(), 4 * fps + fps / 2);
        QVERIFY(!timeline.state().find(b));
        timeline.undo();
        QCOMPARE(timeline.state().find(a2)->end(), 5 * fps);
        // Duplicate: In..Out of track 1 onto one new track, same times.
        const int tracksBefore = int(timeline.state().tracks.size()), clipsBefore = int(timeline.state().clips.size());
        const QVariantList made = ops.duplicateToNewTrack({a, a2});
        QCOMPARE(made.size(), 1);
        QCOMPARE(int(timeline.state().tracks.size()), tracksBefore + 1);
        QVERIFY(!timeline.state().tracks.last().video);
        QCOMPARE(int(timeline.state().clips.size()), clipsBefore + 2);
        qint64 lo = std::numeric_limits<qint64>::max(), hi = 0;
        for (const Clip &c : timeline.state().clips)
            if (c.track == made[0].toInt()) {
                lo = std::min(lo, c.start);
                hi = std::max(hi, c.end());
            }
        QCOMPARE(lo, 2 * fps + fps / 2);
        QCOMPARE(hi, 4 * fps + fps / 2);
        QCOMPARE(timeline.state().find(a)->start, 2 * fps); // the originals stay whole
        timeline.undo();
        QCOMPARE(int(timeline.state().tracks.size()), tracksBefore);
        // Lift copies what it takes (Audacity's Split Cut): pasting puts
        // the 2 s of In..Out back.
        QVERIFY(!timeline.hasClipboard());
        QVERIFY(timeline.liftInOut(false));
        QVERIFY(timeline.hasClipboard());
        QVERIFY(timeline.paste(20 * fps, false));
        qint64 pasted = 0;
        for (const Clip &c : timeline.state().clips)
            if (c.start >= 20 * fps)
                pasted += c.duration;
        QCOMPARE(pasted, fps); // a's last half second and a2's first
    }

    void audioCrossfadeCurvesKeepTheirPromise()
    {
        for (const QString type : {"crossfade", "constantPower", "exponential", "logarithmic", "sCurve", "powerSCurve"}) {
            QVERIFY(transitions::find(type));
            QVERIFY2(std::abs(transitions::audioFadeGain(type, 0, true)) < 1e-9, qPrintable(type));
            QVERIFY2(std::abs(transitions::audioFadeGain(type, 1, true) - 1) < 1e-9, qPrintable(type));
            double last = -1;
            for (double t = 0; t <= 1.0001; t += 0.05) {
                const double in = transitions::audioFadeGain(type, t, true), out = transitions::audioFadeGain(type, t, false);
                QVERIFY2(in >= last - 1e-12, qPrintable(type)); // rises all the way
                last = in;
                if (type == "crossfade" || type == "sCurve")
                    QVERIFY2(std::abs(in + out - 1) < 1e-9, qPrintable(type));
                if (type == "constantPower" || type == "powerSCurve")
                    QVERIFY2(std::abs(in * in + out * out - 1) < 1e-9, qPrintable(type));
            }
        }
        // Logarithmic is up quickly, Exponential late, the S-curves ease at both ends.
        QVERIFY(transitions::audioFadeGain("logarithmic", 0.25, true) > 0.5);
        QVERIFY(transitions::audioFadeGain("exponential", 0.25, true) < 0.1);
        QVERIFY(transitions::audioFadeGain("sCurve", 0.05, true) < 0.01);
        QVERIFY(transitions::audioFadeGain("powerSCurve", 0.05, true) < transitions::audioFadeGain("constantPower", 0.05, true) / 4);
    }

    void crossfadeClipsFadesEveryCutOfTheSelection()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("beep.wav");
        QVERIFY(audioprocess::writeWav(path, sine(440, 0.3, 48000), 48000));
        MediaPool pool;
        pool.load({path}, {});
        Timeline timeline(&pool);
        int track = -1;
        for (int t = 0; t < timeline.state().tracks.size() && track < 0; ++t)
            if (!timeline.state().tracks[t].video)
                track = t;
        const qint64 fps = qint64(std::lround(timeline.state().fps()));
        QVariantList ids;
        for (int i = 0; i < 3; ++i)
            for (const QVariant &v : timeline.placeMedia(path, i * fps, track, false, -1, -1, 0, 2))
                ids.append(v);
        QCOMPARE(ids.size(), 3);
        timeline.selectIds(ids);
        QVERIFY(timeline.addTransition(0, false, true, "sCurve", 6));
        const Clip *first = timeline.state().find(ids[0].toInt()), *middle = timeline.state().find(ids[1].toInt()),
                   *last = timeline.state().find(ids[2].toInt());
        // Both cuts crossfade; the outer ends touch nothing and stay clean.
        QCOMPARE(middle->transIn, 6);
        QCOMPARE(middle->transOut, 6);
        QCOMPARE(middle->transInType, QString("sCurve"));
        QCOMPARE(first->transOut, 6);
        QCOMPARE(last->transIn, 6);
        QCOMPARE(last->transOut, 0);
        QCOMPARE(first->transIn, 0);

        // Crossfade Tracks: a clip on the next track overlapping the last
        // one's final half second; the two fade across that half second.
        int other = -1;
        for (int t = track + 1; t < timeline.state().tracks.size() && other < 0; ++t)
            if (!timeline.state().tracks[t].video)
                other = t;
        QVERIFY(other > 0);
        ClipOps ops(&timeline, &pool);
        int late = -1;
        for (const QVariant &v : timeline.placeMedia(path, 3 * fps - fps / 2, other, false, -1, -1, 0, 2))
            late = v.toInt();
        QVERIFY(late > 0);
        QVERIFY(!ops.crossfadeTracks({ids[0], late}, "constantPower")); // no overlap
        QVERIFY(ops.crossfadeTracks({ids[2], late}, "constantPower"));
        QCOMPARE(timeline.state().find(ids[2].toInt())->transOut, fps / 2);
        QCOMPARE(timeline.state().find(late)->transIn, fps / 2);
        QCOMPARE(timeline.state().find(late)->transInType, QString("constantPower"));

        // Mix and Render: both tracks into one file on a new track, from
        // the first clip's start to the last one's end; the overlap's
        // constant-power crossfade keeps the level near the clips' own.
        const int tracksBefore = int(timeline.state().tracks.size());
        const int mixed = ops.mixAndRender({ids[0], late}, dir.path());
        QVERIFY(mixed > 0);
        QCOMPARE(int(timeline.state().tracks.size()), tracksBefore + 1);
        const Clip *mix = timeline.state().find(mixed);
        QCOMPARE(mix->track, int(timeline.state().tracks.size()) - 1);
        QCOMPARE(mix->start, 0);
        QVERIFY(std::abs(mix->duration - (3 * fps + fps / 2)) <= 1);
        AudioDecoder decoder(mix->path, 48000);
        std::vector<float> got(size_t(48000 * 3.5) * 2);
        decoder.read(0, int(got.size() / 2), got.data());
        QVERIFY2(std::abs(amplitudeAt(got, 12000, 36000, 440) - 0.3) < 0.03, qPrintable(QString::number(amplitudeAt(got, 12000, 36000, 440))));
        QVERIFY(amplitudeAt(got, 48000 * 3, 48000 * 3 + 12000, 440) > 0.25); // the late clip alone
        timeline.undo();
        QCOMPARE(int(timeline.state().tracks.size()), tracksBefore);
    }

    void loopSeamFadesWithoutAGap()
    {
        // A chunk from 800 crossing the loop's end at 1000 (loop 200..1000): ones
        // fade down into the seam and back up after it, never a step.
        std::vector<float> chunk(1024 * 2, 1.0f);
        AudioFeed::loopFades(chunk.data(), 1024, 800, 200, 1000);
        QCOMPARE(chunk[0], 1.0f);            // 200 before the end: untouched
        QVERIFY(chunk[199 * 2] < 0.02f);     // the last sample before the seam
        QVERIFY(chunk[200 * 2] < 0.02f);     // the loop's first sample
        QCOMPARE(chunk[(200 + 200) * 2], 1.0f);
        for (int i = 1; i < 1024; ++i)
            QVERIFY2(std::abs(chunk[i * 2] - chunk[(i - 1) * 2]) <= 1.0f / 128 + 1e-6f, qPrintable(QString::number(i)));
        // Before the loop starts (the first pass from earlier) nothing fades.
        std::vector<float> early(64 * 2, 1.0f);
        AudioFeed::loopFades(early.data(), 64, 100, 200, 1000);
        QCOMPARE(early[63 * 2], 1.0f);
    }

    void audioEffectsDocListsEveryEffect()
    {
        // docs/audio-effects.md names every listed audio effect; with
        // A1EDIT_DUMP_EFFECTS set, the catalog goes to that file as JSON so
        // the page can be regenerated.
        QJsonArray dump;
        QStringList names;
        for (const QVariant &v : effects::catalogForQml()) {
            const QVariantMap e = v.toMap();
            if (e.value("video").toBool() || e.value("transition").toBool() || !e.value("category").toString().startsWith("Audio Effects")
                || e.value("type").toString().startsWith("ladspa:"))
                continue;
            names.append(e.value("name").toString());
            dump.append(QJsonObject::fromVariantMap(e));
        }
        if (const QByteArray out = qgetenv("A1EDIT_DUMP_EFFECTS"); !out.isEmpty()) {
            QFile f(QString::fromLocal8Bit(out));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument(dump).toJson());
        }
        QFile doc(QFINDTESTDATA("../docs/audio-effects.md"));
        // Text mode: a Windows checkout has CRLF line ends.
        if (!doc.open(QIODevice::ReadOnly | QIODevice::Text))
            QSKIP("docs/audio-effects.md isn't there");
        const QString text = QString::fromUtf8(doc.readAll());
        for (const QString &name : std::as_const(names))
            QVERIFY2(text.contains("### " + name + "\n"), qPrintable(name + " isn't in docs/audio-effects.md"));
    }

    void phaseCorrelationReadsTheStereoField()
    {
        auto sumsOf = [](const std::vector<float> &stereo) {
            double sums[3] = {0, 0, 0};
            for (size_t i = 0; i + 1 < stereo.size(); i += 2) {
                sums[0] += double(stereo[i]) * stereo[i + 1];
                sums[1] += double(stereo[i]) * stereo[i];
                sums[2] += double(stereo[i + 1]) * stereo[i + 1];
            }
            return std::array<double, 3>{sums[0], sums[1], sums[2]};
        };
        std::vector<float> mono = sine(440, 0.5, 4800), flipped = mono, wide(4800 * 2);
        for (size_t i = 0; i < flipped.size(); i += 2)
            flipped[i + 1] = -flipped[i + 1];
        uint32_t seed = 1;
        for (float &v : wide) {
            seed = seed * 1664525u + 1013904223u;
            v = float(seed >> 8) / float(1 << 24) - 0.5f;
        }
        QVERIFY(AudioFeed::correlation(sumsOf(mono).data()) > 0.99);
        QVERIFY(AudioFeed::correlation(sumsOf(flipped).data()) < -0.99);
        QVERIFY(std::abs(AudioFeed::correlation(sumsOf(wide).data())) < 0.1);
        const double silent[3] = {0, 0, 0};
        QCOMPARE(AudioFeed::correlation(silent), 0.0);
    }

    void editorMetersAreCheapEnoughForThirtyFps()
    {
        AudioTap *tap = AudioTap::instance();
        tap->setTrack(3);
        const std::vector<float> sound = sine(1000, 0.5, 4096);
        tap->push(3, sound.data(), sound.data(), 4096, {0, 0, 0, 0}, 48000);
        QElapsedTimer clock;
        clock.start();
        for (int i = 0; i < 30; ++i) {
            tap->spectrum(false, 120);
            tap->levels(true);
            tap->levels(false);
            tap->correlation(true);
            tap->correlation(false);
        }
        // A second of editor ticks costs well under a tenth of a second.
        QVERIFY2(clock.elapsed() < 100, qPrintable(QString::number(clock.elapsed())));
        QVERIFY(tap->correlation(false) > 0.99);
        QVERIFY(std::abs(tap->monoLoss(false)) < 0.01);
        std::vector<float> wide(sound);
        for (size_t i = 1; i < wide.size(); i += 2)
            wide[i] = -wide[i];
        tap->push(3, wide.data(), wide.data(), 4096, {0, 0, 0, 0}, 48000);
        QVERIFY(tap->monoLoss(false) > 40);   // opposite channels cancel
        // Opposite channels lie on the side axis of the goniometer.
        const QVariantList g = tap->goniometer(false, 256);
        QCOMPARE(g.size(), 512);
        double side = 0, mid = 0;
        for (int i = 0; i < g.size(); i += 2) {
            side = std::max(side, std::abs(g[i].toDouble()));
            mid = std::max(mid, std::abs(g[i + 1].toDouble()));
        }
        QVERIFY(side > 0.5 && mid < 1e-6);
        tap->setTrack(-1);
    }

    void noisePrintDrawsAsACurve()
    {
        // A hiss rising toward the top: its captured print reads louder at
        // 10 kHz than at 100 Hz, and an empty profile draws nothing.
        constexpr int rate = 48000, n = rate * 2;
        std::vector<float> hiss(size_t(n) * 2);
        uint32_t seed = 5;
        float last = 0;
        for (int i = 0; i < n; ++i) {
            seed = seed * 1664525u + 1013904223u;
            const float white = float(seed >> 8) / float(1 << 24) - 0.5f;
            const float bright = white - last; // first difference: rises 6 dB per octave
            last = white;
            hiss[size_t(i) * 2] = hiss[size_t(i) * 2 + 1] = bright * 0.1f;
        }
        const QString text = noiseprofile::encode(noiseprofile::measure(hiss.data(), n, rate), rate);
        const QVariantList curve = AudioTap::instance()->noiseProfileCurve(text, 31);
        QCOMPARE(curve.size(), 31);
        // Points are log-spaced over 20 Hz..20 kHz: 100 Hz near index 7, 10 kHz near 27.
        QVERIFY2(curve[27].toDouble() > curve[7].toDouble() + 20, qPrintable(QString("%1 %2").arg(curve[7].toDouble()).arg(curve[27].toDouble())));
        QVERIFY(AudioTap::instance()->noiseProfileCurve("", 31).isEmpty());
    }

    void reverbDecayCurveFollowsTheDecayTime()
    {
        // Studio Reverb's measured decay: about 60 dB down at its decay
        // time (RT60), and a longer setting decays more slowly.
        auto at = [](const QVariantList &curve, double seconds, double span) {
            return curve[int(std::lround(seconds / span * (curve.size() - 1)))].toDouble();
        };
        const QVariantList short_ = audiorack::decayCurve("reverb", {{"decay", 1.0}}, 3, 61);
        const QVariantList long_ = audiorack::decayCurve("reverb", {{"decay", 2.5}}, 3, 61);
        QCOMPARE(short_.size(), 61);
        QCOMPARE(short_[0].toDouble(), 0.0);
        QVERIFY2(at(short_, 0.5, 3) < -15 && at(short_, 0.5, 3) > -45, qPrintable(QString::number(at(short_, 0.5, 3))));
        QVERIFY2(at(long_, 0.5, 3) > at(short_, 0.5, 3) + 6, qPrintable(QString::number(at(long_, 0.5, 3))));
        for (int i = 1; i < short_.size(); ++i)
            QVERIFY(short_[i].toDouble() <= short_[i - 1].toDouble() + 1e-9); // energy only runs out
        QVERIFY(audiorack::decayCurve("nonsense", {}, 1, 10).isEmpty());
    }

    void distortionCurveMatchesWhatItPlays()
    {
        // The editor's waveshaper curve is the shape the node applies: a
        // slow sine through Distortion (no oversampling, no DC block, full
        // mix) lands on the curve sample for sample.
        Effect e = effects::make("distortion");
        e.params["type"].value = 2; // Soft Overdrive
        e.params["drive"].value = 60;
        e.params["oversample"].value = 0;
        e.params["dcBlock"].value = 0;
        e.params["mix"].value = 100;
        e.params["output"].value = 0;
        QVariantMap values;
        for (auto it = e.params.cbegin(); it != e.params.cend(); ++it)
            values.insert(it.key(), it.value().value);
        const QVariantList curve = audiorack::waveshape("distortion", values, {-1.0, -0.5, 0.0, 0.5, 1.0});
        QCOMPARE(curve.size(), 5);
        QVERIFY(std::abs(curve[2].toDouble()) < 1e-9);
        QVERIFY(curve[3].toDouble() > 0.5 && curve[3].toDouble() < 1.0); // bent up
        QVERIFY(std::abs(curve[4].toDouble() - 1) < 1e-6);
        QVERIFY(std::abs(curve[1].toDouble() + curve[3].toDouble()) < 1e-9); // symmetric
        QVERIFY(audiorack::waveshape("reverb", values, {0.5}).isEmpty());
        auto node = audiorack::make("distortion");
        std::vector<float> buf(2048 * 2, 0.5f);
        node->process(e, 0, buf.data(), 2048, 48000);
        QVERIFY2(std::abs(buf[2000 * 2] - curve[3].toDouble()) < 1e-3, qPrintable(QString::number(buf[2000 * 2])));
    }

    void removeSilencesCutsTheGaps()
    {
        // 6 s: tone, 2 s of silence, tone, a 0.3 s pause, tone.
        std::vector<float> sound = sine(440, 0.3, 48000 * 6);
        for (int i = 48000; i < 48000 * 3; ++i)
            sound[size_t(i) * 2] = sound[size_t(i) * 2 + 1] = 0;
        for (int i = 48000 * 4; i < int(48000 * 4.3); ++i)
            sound[size_t(i) * 2] = sound[size_t(i) * 2 + 1] = 0;
        QTemporaryDir dir;
        const QString path = dir.filePath("talk.wav");
        QVERIFY(audioprocess::writeWav(path, sound, 48000));
        MediaPool pool;
        pool.load({path}, {});
        Timeline timeline(&pool);
        ClipOps ops(&timeline, &pool);
        int clip = -1;
        for (const QVariant &id : timeline.placeMedia(path, 0))
            clip = id.toInt();
        QVERIFY(clip >= 0);
        const double fps = timeline.state().fps();
        const qint64 before = timeline.state().duration();
        QVERIFY(std::abs(before - 6 * fps) <= 1);
        // Leaving gaps: the 2 s silence less 0.1 s each side is cleared.
        QCOMPARE(ops.removeSilences({clip}, {{"threshold", -40.0}, {"minDuration", 0.5}, {"padding", 0.1}, {"ripple", false}}), 1);
        QCOMPARE(timeline.state().duration(), before);
        QCOMPARE(timeline.state().clips.size(), 2);
        QVERIFY(std::abs(timeline.state().clips[0].end() - 1.1 * fps) <= 1);
        timeline.undo();
        QCOMPARE(timeline.state().clips.size(), 1);
        // Rippled: the sequence closes up by 1.8 s; the short pause stays.
        QCOMPARE(ops.removeSilences({clip}, {{"threshold", -40.0}, {"minDuration", 0.5}, {"padding", 0.1}, {"ripple", true}}), 1);
        QVERIFY2(std::abs(timeline.state().duration() - (before - 1.8 * fps)) <= 1, qPrintable(QString::number(timeline.state().duration())));
        QCOMPARE(timeline.state().clips.size(), 2);
        // Nothing silent left that long.
        QCOMPARE(ops.removeSilences({timeline.state().clips[0].id, timeline.state().clips[1].id}, {{"threshold", -40.0}, {"minDuration", 0.5}}), 0);
    }

    void clipAudioProcessingRoundTrips()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_tone}, {});
        Timeline timeline(&pool);
        ClipOps ops(&timeline, &pool);
        int clip = -1;
        for (const QVariant &id : timeline.placeMedia(m_tone, 0))
            if (!timeline.state().tracks[timeline.state().find(id.toInt())->track].video)
                clip = id.toInt();
        QVERIFY(clip >= 0);
        const QVariantMap before = ops.audioStats(clip);
        QVERIFY(before.value("seconds").toDouble() > 1.9);
        const QString folder = m_media.filePath("processed");
        QCOMPARE(ops.processAudio({clip}, "normalize", {{"peak", -3.0}}, folder), 1);
        const Clip *now = timeline.state().find(clip);
        QVERIFY(now->path.startsWith(folder));
        QVERIFY(std::abs(ops.audioStats(clip).value("peakDb").toDouble() + 3) < 0.1);
        QVERIFY(ops.isRendered(clip));
        QCOMPARE(ops.restoreUnrendered({clip}), 1);
        QCOMPARE(timeline.state().find(clip)->path, m_tone);
        // Find what plays: one sound, no clipping; then stats agree.
        QCOMPARE(ops.markAudio({clip}, "sounds", {{"threshold", -40.0}}), 1);
        QCOMPARE(timeline.state().markers.size(), 1);
        QCOMPARE(ops.markAudio({clip}, "clipping", {}), 0);
        // The level histogram counts every sample once, none at full scale.
        {
            const QVariantList levels = ops.levelHistogram({clip});
            QCOMPARE(levels.size(), 201);
            qint64 total = 0;
            for (const QVariant &v : levels)
                total += v.toLongLong();
            QVERIFY(total > 48000 * 2 * 1.9);
            QCOMPARE(levels.last().toLongLong(), 0);
        }
        // Generated media land in the pool.
        const QString made = ops.generateAudio("tone", {{"seconds", 2.0}, {"hz", 440.0}}, folder, 0);
        QVERIFY(!made.isEmpty() && pool.info(made) && pool.info(made)->hasAudio);
    }
    void autoDuckFollowsTheKeyTrack()
    {
        const int rate = 48000;
        // The node: music at 0.5, a voice key from 1 s to 2 s. Down 12 dB
        // within the fade, held through the pause, back up after.
        {
            std::vector<float> music = sine(500, 0.5, rate * 4), voice(size_t(rate) * 4 * 2, 0.0f);
            for (int i = rate; i < rate * 2; ++i)
                voice[size_t(i) * 2] = voice[size_t(i) * 2 + 1] = float(0.3 * std::sin(2 * M_PI * 200 * i / rate));
            AudioFx fx;
            const Effect duck = rackEffect("autoDuck", {{"sidechain", 1}, {"amount", -12}, {"maxPause", 0.5}, {"fadeDown", 100}, {"fadeUp", 300}});
            for (int at = 0; at < rate * 4; at += 1024) {
                const int n = std::min(1024, rate * 4 - at);
                fx.setSidechains({voice.data() + size_t(at) * 2});
                fx.process(QVector<Effect>{duck}, 0, music.data() + size_t(at) * 2, n, rate);
            }
            auto level = [&](double from, double to) { return 20 * std::log10(amplitudeAt(music, int(from * rate), int(to * rate), 500) / 0.5); };
            QVERIFY2(std::abs(level(0.2, 0.9)) < 0.1, qPrintable(QString::number(level(0.2, 0.9))));
            QVERIFY2(std::abs(level(1.2, 1.9) + 12) < 0.3, qPrintable(QString::number(level(1.2, 1.9))));
            QVERIFY(std::abs(level(2.05, 2.45) + 12) < 0.3); // the pause holds it down
            QVERIFY(std::abs(level(3.2, 3.9)) < 0.1);
            // No key: nothing happens.
            std::vector<float> plain = sine(500, 0.5, rate);
            AudioFx alone;
            alone.process(QVector<Effect>{duck}, 0, plain.data(), rate, rate);
            QVERIFY(std::abs(20 * std::log10(amplitudeAt(plain, 0, rate, 500) / 0.5)) < 0.1);
        }
        // Through the mixer: tone on one audio track ducks under noise on another.
        if (m_tone.isEmpty() || m_noise.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_tone, m_noise}, {});
        Timeline timeline(&pool);
        std::vector<int> audioTracks;
        for (int t = 0; t < timeline.state().tracks.size(); ++t)
            if (!timeline.state().tracks[t].video)
                audioTracks.push_back(t);
        QVERIFY(audioTracks.size() >= 2);
        timeline.placeMedia(m_tone, 0, audioTracks[0]);
        timeline.placeMedia(m_noise, 0, audioTracks[1]);
        auto toneLevel = [&]() {
            Compositor compositor(RenderOptions{false});
            std::vector<float> all(size_t(rate) * 2);
            for (int at = 0; at < rate; at += 1024)
                compositor.mixAudio(timeline.state(), at, std::min(1024, rate - at), all.data() + size_t(at) * 2);
            return amplitudeAt(all, rate / 2, rate, 1000);
        };
        const double before = toneLevel();
        QVERIFY(before > 0.01);
        QVERIFY(timeline.setTrackEffect(audioTracks[0], 0, "autoDuck"));
        QVERIFY(timeline.setTrackEffectParam(audioTracks[0], 0, "sidechain", 2));
        QVERIFY(timeline.setTrackEffectParam(audioTracks[0], 0, "threshold", -40));
        const double ducked = toneLevel();
        QVERIFY2(std::abs(20 * std::log10(ducked / before) + 12) < 1.5, qPrintable(QString("%1 -> %2").arg(before).arg(ducked)));
        QVERIFY(timeline.setTrackEffectParam(audioTracks[0], 0, "sidechain", 0));
        QVERIFY(std::abs(20 * std::log10(toneLevel() / before)) < 0.2);
    }
    void noiseReductionMeasuresRight()
    {
        const int rate = 48000;
        uint32_t seed = 11;
        auto noise = [&] { seed = seed * 1664525u + 1013904223u; return float(int32_t(seed)) / 2147483648.0f; };
        // Four seconds: noise throughout, a 1 kHz tone in the last two.
        const int frames = rate * 4;
        std::vector<float> in(size_t(frames) * 2), noiseOnly(size_t(rate) * 2);
        for (int i = 0; i < frames; ++i)
            for (int c = 0; c < 2; ++c) {
                const float n = 0.03f * noise();
                in[size_t(i) * 2 + c] = n + (i >= rate * 2 ? float(0.3 * std::sin(2 * M_PI * 1000 * i / rate)) : 0.0f);
                if (i < rate)
                    noiseOnly[size_t(i) * 2 + c] = n;
            }
        // The profile survives its text form, and reads at another size.
        const std::vector<float> profile = noiseprofile::measure(noiseOnly.data(), rate, rate);
        QCOMPARE(int(profile.size()), noiseprofile::sizeFor(rate) / 2 + 1);
        const QString text = noiseprofile::encode(profile, rate);
        QVERIFY(text.size() < 4000);
        const std::vector<float> back = noiseprofile::decode(text, noiseprofile::sizeFor(rate), rate);
        for (size_t k = 10; k < profile.size(); k += 50)
            QVERIFY(std::abs(10 * std::log10(back[k] / (profile[k] * noiseprofile::sizeFor(rate)))) < 0.5);
        QCOMPARE(int(noiseprofile::decode(text, 4096, 96000).size()), 2049);
        QVERIFY(noiseprofile::decode(QStringLiteral("junk"), 2048, rate).empty());

        Effect nr = rackEffect("noiseReduction", {{"reduction", 24}});
        const int delay = audiorack::latency(nr, 0, rate);
        QCOMPARE(delay, 2048 + 3 * 512);
        auto energy = [&](const std::vector<float> &v, int from, int to, int shift) {
            double sum = 0;
            for (int i = from; i < to; ++i)
                sum += double(v[size_t(i + shift) * 2]) * v[size_t(i + shift) * 2];
            return sum;
        };
        auto check = [&](const Effect &effect, double wantedDb) {
            const std::vector<float> out = runThrough(QVector<Effect>{effect}, in);
            const double noiseDb = 10 * std::log10(energy(out, rate * 3 / 2, rate * 2 - 4096, delay) / energy(in, rate * 3 / 2, rate * 2 - 4096, 0));
            std::vector<float> shifted(out.begin() + ptrdiff_t(delay) * 2, out.end());
            const double tone = amplitudeAt(shifted, rate * 5 / 2, rate * 7 / 2, 1000);
            QVERIFY2(noiseDb < wantedDb && std::abs(20 * std::log10(tone / 0.3)) < 1,
                     qPrintable(QString("noise %1 dB, tone %2").arg(noiseDb).arg(tone)));
        };
        // A captured profile: the noise drops by most of the 24 dB, the tone stays.
        nr.strings["profile"] = text;
        check(nr, -18);
        // None captured: it learns from the quietest second.
        nr.strings.remove("profile");
        check(nr, -15);
        // Residue: the tone is (nearly) all kept out.
        nr.strings["profile"] = text;
        nr.params["mode"] = Param{1, {}};
        const std::vector<float> residue = runThrough(QVector<Effect>{nr}, in);
        std::vector<float> shifted(residue.begin() + ptrdiff_t(delay) * 2, residue.end());
        QVERIFY(amplitudeAt(shifted, rate * 5 / 2, rate * 7 / 2, 1000) < 0.03);

        // Get Noise Profile on the timeline stores it in the effect, undoably.
        if (m_noise.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_noise}, {});
        Timeline timeline(&pool);
        int clip = -1;
        for (const QVariant &id : timeline.placeMedia(m_noise, 0))
            if (!timeline.state().tracks[timeline.state().find(id.toInt())->track].video)
                clip = id.toInt();
        QVERIFY(clip >= 0);
        QVERIFY(timeline.addEffect({clip}, "noiseReduction"));
        const int index = timeline.state().find(clip)->effects.size() - 1;
        QVERIFY(timeline.captureNoiseProfile(clip, index) > 2.5);
        QVERIFY(timeline.state().find(clip)->effects[index].strings.value("profile").toString().startsWith("nr1:"));
        timeline.undo();
        QVERIFY(timeline.state().find(clip)->effects[index].strings.value("profile").toString().isEmpty());
        QCOMPARE(timeline.captureNoiseProfile(clip, 0), 0.0); // not a Noise Reduction
    }
    void dehummerExtrasMeasureRight()
    {
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        // Track Drift: hum at 60.7 Hz gets past a 0.5 Hz notch on 60 Hz, and
        // is caught once tracked.
        {
            constexpr int n = 48000 * 8;
            std::vector<float> in = sine(60.7, 0.2, n), h2 = sine(121.4, 0.1, n), h3 = sine(182.1, 0.05, n);
            for (size_t i = 0; i < in.size(); ++i)
                in[i] += h2[i] + h3[i];
            double level[2];
            for (int track : {0, 1}) {
                const auto out = runThrough(QVector<Effect>{rackEffect("dehummer", {{"frequency", 1}, {"width", 0.5}, {"reduction", 40}, {"track", track}})}, in);
                level[track] = db(amplitudeAt(out, n - 96000, n, 60.7), 0.2);
            }
            QVERIFY2(level[1] < -20 && level[1] < level[0] - 10, qPrintable(QStringLiteral("off %1 dB, tracked %2 dB").arg(level[0]).arg(level[1])));
        }
        // Comb: every harmonic of 50 Hz, past the Harmonics count, while a
        // tone between two of them passes.
        {
            constexpr int n = 96000;
            std::vector<float> in = sine(1025, 0.2, n);
            for (int h = 1; h <= 12; ++h) {
                const auto part = sine(50.0 * h, 0.05, n);
                for (size_t i = 0; i < in.size(); ++i)
                    in[i] += part[i];
            }
            const auto out = runThrough(QVector<Effect>{rackEffect("dehummer", {{"frequency", 0}, {"filter", 1}, {"reduction", 60}, {"harmonics", 2}})}, in);
            for (double hz : {50.0, 150.0, 550.0}) {
                const double d = db(amplitudeAt(out, 48000, n, hz), 0.05);
                QVERIFY2(d < -25, qPrintable(QStringLiteral("%1 Hz: %2 dB").arg(hz).arg(d)));
            }
            QVERIFY(std::abs(db(amplitudeAt(out, 48000, n, 1025), 0.2)) < 1);
            // Output Hum Only gives back what it took.
            const auto hum = runThrough(QVector<Effect>{rackEffect("dehummer", {{"frequency", 0}, {"filter", 1}, {"reduction", 60}, {"humOnly", 1}})}, in);
            QVERIFY(std::abs(db(amplitudeAt(hum, 48000, n, 550), 0.05)) < 1);
            QVERIFY(db(amplitudeAt(hum, 48000, n, 1025), 0.2) < -20);
        }
        // Proportional width: 3 Hz off the 5th harmonic is caught by the
        // wider notch, missed by the constant one.
        {
            constexpr int n = 96000;
            const std::vector<float> in = sine(303, 0.2, n);
            double level[2];
            for (int mode : {0, 1}) {
                const auto out = runThrough(QVector<Effect>{rackEffect("dehummer", {{"frequency", 1}, {"harmonics", 5}, {"width", 2}, {"reduction", 40}, {"widthMode", mode}})}, in);
                level[mode] = db(amplitudeAt(out, 48000, n, 303), 0.2);
            }
            QVERIFY2(level[1] < level[0] - 6, qPrintable(QStringLiteral("constant %1 dB, proportional %2 dB").arg(level[0]).arg(level[1])));
        }
    }
    void oversampledEffectsCostLittle()
    {
        // Ten seconds of stereo through each oversampled effect, timed.
        const auto in = sine(440, 0.5, 48000 * 10);
        for (const auto &[type, values] : std::vector<std::pair<QString, QVariantMap>>{
                 {"distortion", {{"oversample", 2}}}, {"distortion", {{"oversample", 3}}}, {"guitarSuite", {{"distortion", 60}}},
                 {"loudnessMaximizer", {}}, {"dynamics", {{"softClip", 1}}}}) {
            const Effect fx = rackEffect(type, values);
            auto node = audiorack::make(type);
            std::vector<float> buf = in;
            QElapsedTimer timer;
            timer.start();
            for (int at = 0; at < 48000 * 10; at += 512)
                node->process(fx, 0, buf.data() + size_t(at) * 2, std::min(512, 48000 * 10 - at), 48000);
            const double share = timer.nsecsElapsed() / 1e9 / 10 * 100;
            qInfo("%s %s: %.2f %% of a core", qPrintable(type), qPrintable(QJsonDocument(QJsonObject::fromVariantMap(values)).toJson(QJsonDocument::Compact)), share);
            // About 2 % here; a generous bound, so a slow machine doesn't fail it.
            QVERIFY2(share < 15, qPrintable(QString::number(share)));
        }
    }
    void modulationEffectsCostLittle()
    {
        // Ten seconds of stereo through each modulation effect, timed: each
        // should take about 1 % of a core (bounded at 5 % for slow machines).
        const auto in = sine(440, 0.5, 48000 * 10);
        for (const QString type : {"chorus", "flanger", "phaser", "chorusModern", "vibrato", "tremolo", "wahwah", "autoPan"}) {
            if (!effects::find(type))
                continue;
            const Effect fx = rackEffect(type);
            auto node = audiorack::make(type);
            if (!node)
                continue;
            std::vector<float> buf = in;
            QElapsedTimer timer;
            timer.start();
            for (int at = 0; at < 48000 * 10; at += 512)
                node->process(fx, 0, buf.data() + size_t(at) * 2, std::min(512, 48000 * 10 - at), 48000);
            const double share = timer.nsecsElapsed() / 1e9 / 10 * 100;
            qInfo("%s: %.2f %% of a core", qPrintable(type), share);
            QVERIFY2(share < 5, qPrintable(type + ": " + QString::number(share)));
        }
    }
    void distortionAliasingMeasuresRight()
    {
        // A 5 kHz sine driven hard: oversampled, the folded-back partials
        // (anything off the tone's harmonics) stay far below the tone.
        constexpr int n = 4800; // 10 Hz bins
        auto aliasDb = [&](const std::vector<float> &out, int from, int harmonicBins) {
            double total = 0, alias = 0;
            for (int k = 1; k < n / 2; ++k) {
                std::complex<double> acc;
                for (int i = 0; i < n; ++i)
                    acc += double(out[size_t(from + i) * 2]) * std::polar(1.0, -2 * M_PI * k * i / n);
                const double p = std::norm(acc);
                total += p;
                if (k % harmonicBins != 0)
                    alias += p;
            }
            return 10 * std::log10(alias / total);
        };
        const auto in = sine(5000, 0.5, 48000);
        double db[4] = {};
        for (int os : {0, 2, 3}) {
            const auto out = runThrough(QVector<Effect>{rackEffect("distortion", {{"type", 2}, {"drive", 100}, {"oversample", os}})}, in);
            db[os] = aliasDb(out, 24000, 500);
        }
        QVERIFY2(db[3] < -60 && db[2] < -50 && db[2] < db[0] - 30,
                 qPrintable(QStringLiteral("off %1 dB, 4x %2 dB, 8x %3 dB").arg(db[0]).arg(db[2]).arg(db[3])));
        // Guitar Suite at full drive on a guitar's top note (1210 Hz).
        const auto guitar = runThrough(QVector<Effect>{rackEffect("guitarSuite", {{"distortion", 100}, {"distortionType", 1}, {"amp", 0}, {"filter", 0},
                                                                                   {"compressor", 0}, {"mix", 100}})}, sine(1210, 0.5, 48000));
        const double guitarDb = aliasDb(guitar, 24000, 121);
        QVERIFY2(guitarDb < -50, qPrintable(QStringLiteral("guitar %1 dB").arg(guitarDb)));
        // Positive and negative curves: drive only the positive half.
        const auto lopsided = runThrough(QVector<Effect>{rackEffect("distortion", {{"type", 2}, {"drive", 60}, {"negative", 0}, {"oversample", 0}})}, sine(100, 0.5, 48000));
        float top = 0, bottom = 0;
        for (int i = 24000; i < 48000; ++i) {
            top = std::max(top, lopsided[size_t(i) * 2]);
            bottom = std::min(bottom, lopsided[size_t(i) * 2]);
        }
        QVERIFY2(top > 0.95f && std::abs(bottom + 0.5f) < 0.02f, qPrintable(QStringLiteral("%1 %2").arg(top).arg(bottom)));
    }
    void reverbExtrasTwoMeasureRight()
    {
        auto energy = [](const std::vector<float> &b, int from, int to) {
            double e = 0;
            for (int i = from; i < to; ++i)
                e += double(b[size_t(i) * 2]) * b[size_t(i) * 2] + double(b[size_t(i) * 2 + 1]) * b[size_t(i) * 2 + 1];
            return e;
        };
        constexpr int n = 48000 * 2;
        std::vector<float> click(size_t(n) * 2, 0.0f);
        for (int i = 0; i < 48; ++i)
            click[size_t(i) * 2] = click[size_t(i) * 2 + 1] = 0.8f * float(std::sin(M_PI * i / 48));
        // Studio Reverb, Early Reflections Only: nothing after 150 ms; the full reverb rings on.
        {
            const auto full = runThrough(QVector<Effect>{rackEffect("reverb", {{"mix", 100}, {"decay", 2}})}, click);
            const auto early = runThrough(QVector<Effect>{rackEffect("reverb", {{"mix", 100}, {"decay", 2}, {"output", 1}})}, click);
            const auto tail = runThrough(QVector<Effect>{rackEffect("reverb", {{"mix", 100}, {"decay", 2}, {"output", 2}})}, click);
            QVERIFY(energy(early, 7200, 48000) < 1e-6 * energy(full, 7200, 48000) + 1e-9);
            QVERIFY(energy(early, 100, 4000) > 1e-3);
            QVERIFY(energy(full, 7200, 48000) > 1e-2);
            QVERIFY(energy(tail, 7200, 48000) > 0.5 * energy(full, 7200, 48000));
        }
        // Spring Reverb: rings for about its decay, then dies away; stays bounded.
        {
            const auto out = runThrough(QVector<Effect>{rackEffect("springReverb", {{"mix", 100}, {"decay", 1}})}, click);
            const double early = energy(out, 2400, 12000), late = energy(out, 72000, 96000);
            QVERIFY2(early > 1e-3, qPrintable(QString::number(early)));
            QVERIFY2(late < early * 1e-4, qPrintable(QStringLiteral("%1 %2").arg(early).arg(late)));
            float peak = 0;
            for (float v : out)
                peak = std::max(peak, std::abs(v));
            QVERIFY(peak < 1.0f);
            // The springs disperse: a click's first echo arrives spread out
            // (lows late), not as a single click one transit later.
            int busy = 0;
            for (int i = 2160; i < 2160 + 2400; ++i)
                if (std::abs(out[size_t(i) * 2]) > 1e-3f)
                    ++busy;
            QVERIFY2(busy > 200, qPrintable(QString::number(busy)));
        }
        // Reverse Reverb: the swell comes before the sound, not after.
        {
            std::vector<float> late(size_t(n) * 2, 0.0f);
            for (int i = 0; i < 48; ++i)
                late[size_t(60000 + i) * 2] = late[size_t(60000 + i) * 2 + 1] = 0.8f * float(std::sin(M_PI * i / 48));
            audioprocess::reverseReverb(late, 48000, 70, 1.5, 100);
            const double before = energy(late, 30000, 59900), after = energy(late, 61000, 90000);
            QVERIFY2(before > 1e-2 && after < before * 1e-3, qPrintable(QStringLiteral("%1 %2").arg(before).arg(after)));
        }
    }
    void maximizerAndSoftClipMeasureRight()
    {
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        // Loudness Maximizer: louder, never past the ceiling, its latency told.
        {
            constexpr int n = 96000;
            std::vector<float> in = sine(220, 0.4, n), burst = sine(3000, 0.4, n);
            for (int i = 0; i < n; ++i)
                if ((i / 4800) % 3 == 0)
                    for (int c = 0; c < 2; ++c)
                        in[size_t(i) * 2 + c] += burst[size_t(i) * 2 + c];
            const Effect fx = rackEffect("loudnessMaximizer", {{"threshold", -12}, {"ceiling", -1}});
            const auto out = runThrough(QVector<Effect>{fx}, in);
            float peak = 0;
            double inPower = 0, outPower = 0;
            for (int i = 0; i < n * 2; ++i) {
                peak = std::max(peak, std::abs(out[size_t(i)]));
                inPower += double(in[size_t(i)]) * in[size_t(i)];
                outPower += double(out[size_t(i)]) * out[size_t(i)];
            }
            QVERIFY2(peak <= float(dsp::dbToGain(-1)) + 1e-6f, qPrintable(QString::number(peak)));
            QVERIFY2(10 * std::log10(outPower / inPower) > 3, qPrintable(QString::number(10 * std::log10(outPower / inPower))));
            const int lat = audiorack::latency(fx, 0, 48000);
            auto node = audiorack::make(QStringLiteral("loudnessMaximizer"));
            std::vector<float> block(512 * 2, 0.0f);
            node->process(fx, 0, block.data(), 512, 48000);
            QCOMPARE(node->latency(), lat);
            // A quiet sound under the threshold only gets louder, cleanly.
            const auto quiet = runThrough(QVector<Effect>{fx}, sine(1000, 0.05, n));
            QVERIFY(std::abs(db(amplitudeAt(quiet, 48000, n, 1000), 0.05) - 12) < 0.2);
        }
        // Dynamics SoftClip runs oversampled: the 5th harmonic of a hard-driven
        // 5100 Hz tone (25.5 kHz) doesn't fold back to 22.5 kHz.
        {
            constexpr int n = 48000;
            const Effect fx = rackEffect("dynamics", {{"compOn", 0}, {"softClip", 1}});
            const auto out = runThrough(QVector<Effect>{fx}, sine(5100, 3.0, n));
            const double fundamental = amplitudeAt(out, 24000, n, 5100), third = amplitudeAt(out, 24000, n, 15300);
            const double alias = amplitudeAt(out, 24000, n, 22500);
            QVERIFY2(db(third, fundamental) > -20, qPrintable(QString::number(db(third, fundamental))));
            QVERIFY2(db(alias, fundamental) < -40, qPrintable(QString::number(db(alias, fundamental))));
            auto node = audiorack::make(QStringLiteral("dynamics"));
            std::vector<float> block(512 * 2, 0.0f);
            node->process(fx, 0, block.data(), 512, 48000);
            QCOMPARE(node->latency(), audiorack::latency(fx, 0, 48000));
        }
    }
    void transferCurvesMeasureRight()
    {
        auto at = [](const char *type, const QVariantMap &values, double in) {
            return audiorack::transferDb(rackEffect(QString::fromLatin1(type), values), in);
        };
        QCOMPARE(at("compressor", {{"threshold", -20}, {"ratio", 4}, {"knee", 0}}, 0), -15.0);
        QCOMPARE(at("compressor", {{"threshold", -20}, {"ratio", 4}, {"knee", 0}, {"autoMakeup", 1}}, -40), -40 + 7.5);
        QCOMPARE(at("expander", {{"threshold", -40}, {"ratio", 2}, {"knee", 0}, {"range", 30}}, -50), -60.0);
        QCOMPARE(at("expander", {{"threshold", -40}, {"ratio", 2}, {"knee", 0}, {"range", 5}}, -50), -55.0);
        QCOMPARE(at("limiter", {{"ceiling", -3}, {"inputBoost", 6}, {"knee", 0}}, -2), -3.0);
        QCOMPARE(at("limiter", {{"ceiling", -3}, {"inputBoost", 6}, {"knee", 0}, {"makeup", 1}}, -20), -11.0);
        QCOMPARE(at("noiseGate", {{"threshold", -40}, {"reduction", -24}}, -50), -74.0);
        QCOMPARE(at("noiseGate", {{"threshold", -40}, {"reduction", -24}}, -30), -30.0);
        QCOMPARE(at("dynamics", {{"compOn", 1}, {"compThreshold", -20}, {"compRatio", 2}, {"limOn", 1}, {"limThreshold", -12}}, 0), -12.0);
        QVERIFY(std::isnan(at("parametricEq", {}, 0)));
    }
    void keyframedEffectsMoveWithinAChunk()
    {
        // Output keyed from -40 dB to 0 dB across one 4096-sample chunk (on
        // a Distortion mixed fully dry): with the time each sample moves,
        // the middle is near -20 dB, behind by the 10 ms glide, not -40.
        Effect gain = effects::make("distortion");
        gain.params["mix"] = Param{0, {}};
        Param &g = gain.params["output"];
        g.setKey(0, -40);
        g.setKey(1, 0);
        std::vector<float> dc(4096 * 2, 0.5f);
        AudioFx fx;
        fx.process({gain}, 0, dc.data(), 4096, 48000, 1.0 / 4096);
        const double middle = 20 * std::log10(std::abs(dc[2048 * 2]) / 0.5), end = 20 * std::log10(std::abs(dc[4000 * 2]) / 0.5);
        QVERIFY2(middle > -30 && middle < -12 && end > -9, qPrintable(QString("%1 %2").arg(middle).arg(end)));
    }

    void clickModelDetectorMeasuresRight()
    {
        // Small clicks on a bright tone hide from the second difference (the
        // tone's own steepness), not from the AR model's residual.
        constexpr int n = 48000;
        std::vector<float> clean = sine(9000, 0.3, n), low = sine(300, 0.2, n);
        for (size_t i = 0; i < clean.size(); ++i)
            clean[i] += low[i];
        std::vector<float> clicked = clean;
        for (int at = 6000; at < 46000; at += 4000)
            for (int c = 0; c < 2; ++c)
                clicked[size_t(at) * 2 + c] += (at / 4000) % 2 ? 0.08f : -0.08f;
        const int delay = audiorack::latency(rackEffect("declick"), 0, 48000);
        float worst[2] = {};
        for (int detector : {0, 1}) {
            const auto out = runThrough(QVector<Effect>{rackEffect("declick", {{"detector", detector}})}, clicked);
            for (int i = 5000; i + delay < n; ++i)
                worst[detector] = std::max(worst[detector], std::abs(out[size_t(i + delay) * 2] - clean[size_t(i) * 2]));
        }
        QVERIFY2(worst[0] < 0.03 && worst[1] > 0.06, qPrintable(QStringLiteral("AR model %1, difference %2").arg(worst[0]).arg(worst[1])));
        // Complexity 0 is the simplest model (order 4): two tones still fit it.
        {
            const auto simple = runThrough(QVector<Effect>{rackEffect("declick", {{"complexity", 0}})}, clicked);
            float off = 0;
            for (int i = 5000; i + delay < n; ++i)
                off = std::max(off, std::abs(simple[size_t(i + delay) * 2] - clean[size_t(i) * 2]));
            QVERIFY2(off < 0.04, qPrintable(QString::number(off)));
        }
        // and a clean bright tone comes through the model untouched.
        const auto out = runThrough(QVector<Effect>{rackEffect("declick")}, clean);
        float change = 0;
        for (int i = 5000; i + delay < n; ++i)
            change = std::max(change, std::abs(out[size_t(i + delay) * 2] - clean[size_t(i) * 2]));
        QVERIFY2(change < 1e-4, qPrintable(QString::number(change)));
    }
    void restorationMeasuresRight()
    {
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        // DeHummer: 60 Hz hum and its 3rd harmonic drop 25 dB or more, a
        // 1 kHz tone right beside keeps its level; Auto finds 60 Hz.
        for (int choice : {1, 2}) {
            std::vector<float> in = sine(60, 0.2, 96000), tone = sine(1000, 0.2, 96000), third = sine(180, 0.1, 96000);
            for (size_t i = 0; i < in.size(); ++i)
                in[i] += tone[i] + third[i];
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("dehummer", {{"frequency", choice}, {"reduction", 40}})}, in);
            QVERIFY2(db(amplitudeAt(out, 72000, 96000, 60), 0.2) < -25, qPrintable(QString::number(db(amplitudeAt(out, 72000, 96000, 60), 0.2))));
            QVERIFY(db(amplitudeAt(out, 72000, 96000, 180), 0.1) < -25);
            QVERIFY(std::abs(db(amplitudeAt(out, 72000, 96000, 1000), 0.2)) < 0.5);
        }
        // Click Remover: single-sample clicks on a tone are rebuilt to within
        // a few percent; a clean tone comes through untouched, one latency late.
        {
            const int delay = audiorack::latency(rackEffect("declick"), 0, 48000);
            const std::vector<float> clean = sine(440, 0.3, 48000);
            std::vector<float> clicked = clean;
            for (int at = 4000; at < 46000; at += 3000)
                for (int c = 0; c < 2; ++c)
                    clicked[size_t(at) * 2 + c] += (at / 3000) % 2 ? 0.5f : -0.4f;
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("declick")}, clicked);
            float worst = 0, before = 0;
            for (int i = 2000; i + delay < 48000; ++i) {
                worst = std::max(worst, std::abs(out[size_t(i + delay) * 2] - clean[size_t(i) * 2]));
                before = std::max(before, std::abs(clicked[size_t(i) * 2] - clean[size_t(i) * 2]));
            }
            QVERIFY2(before > 0.3f && worst < 0.03f, qPrintable(QString("%1 -> %2").arg(before).arg(worst)));
            const std::vector<float> untouched = runThrough(QVector<Effect>{rackEffect("declick")}, clean);
            for (int i = 0; i + delay < 48000; ++i)
                QCOMPARE(untouched[size_t(i + delay) * 2], clean[size_t(i) * 2]);
        }
        // DeReverb: noise bursts with a one-second exponential tail; the
        // tail drops 6 dB or more while the bursts lose under 3 dB.
        {
            const int rate = 48000, frames = rate * 4;
            std::vector<float> in(size_t(frames) * 2);
            uint32_t seed = 7;
            auto noise = [&] { seed = seed * 1664525u + 1013904223u; return float(int32_t(seed)) / 2147483648.0f; };
            for (int i = 0; i < frames; ++i) {
                const int into = i % (rate / 2);
                const double burst = into < rate / 20 ? 0.3 : 0.0;
                const double tail = into >= rate / 20 ? 0.3 * std::pow(10.0, -3.0 * double(into - rate / 20) / rate) : 0.0;
                const float v = float((burst + tail) * noise());
                in[size_t(i) * 2] = in[size_t(i) * 2 + 1] = v;
            }
            const int delay = audiorack::latency(rackEffect("dereverb"), 0, rate);
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("dereverb", {{"amount", 80}, {"decay", 1}})}, in);
            double burstIn = 0, burstOut = 0, tailIn = 0, tailOut = 0;
            for (int i = rate; i + delay < frames; ++i) {
                const int into = i % (rate / 2);
                const double a = in[size_t(i) * 2], b = out[size_t(i + delay) * 2];
                if (into >= rate / 200 && into < rate / 20) {
                    burstIn += a * a;
                    burstOut += b * b;
                } else if (into >= rate / 10 && into < rate * 4 / 10) {
                    tailIn += a * a;
                    tailOut += b * b;
                }
            }
            const double burstDb = 10 * std::log10(burstOut / burstIn), tailDb = 10 * std::log10(tailOut / tailIn);
            QVERIFY2(burstDb > -3 && tailDb < -6, qPrintable(QString("burst %1 dB, tail %2 dB").arg(burstDb).arg(tailDb)));
        }
    }
    void restorationExtrasMeasureRight()
    {
        const int rate = 48000;
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        uint32_t seed = 3;
        auto noise = [&] { seed = seed * 1664525u + 1013904223u; return float(int32_t(seed)) / 2147483648.0f; };
        auto rms = [](const std::vector<float> &b, int from, int to, int c = 0) {
            double sum = 0;
            for (int i = from; i < to; ++i)
                sum += double(b[size_t(i) * 2 + c]) * b[size_t(i) * 2 + c];
            return std::sqrt(sum / std::max(1, to - from));
        };
        // DeHiss: hiss over a 500 Hz tone; the hiss (seen in the second
        // difference, where the tone is 25 dB under it) drops 6 dB or more,
        // the tone keeps its level.
        {
            std::vector<float> in = sine(500, 0.3, rate * 4);
            for (float &x : in) x += 0.01f * noise();
            const Effect e = rackEffect("dehiss", {{"reduction", 12}, {"frequency", 3000}});
            const int delay = audiorack::latency(e, 0, rate);
            const std::vector<float> out = runThrough(QVector<Effect>{e}, in);
            auto hiss = [&](const std::vector<float> &b, int shift) {
                double sum = 0;
                for (int i = rate * 2; i < rate * 3; ++i) {
                    const double d = b[size_t(i + shift) * 2] - 2 * b[size_t(i + shift - 1) * 2] + b[size_t(i + shift - 2) * 2];
                    sum += d * d;
                }
                return std::sqrt(sum);
            };
            QVERIFY2(db(hiss(out, delay), hiss(in, 0)) < -6, qPrintable(QString::number(db(hiss(out, delay), hiss(in, 0)))));
            QVERIFY(std::abs(db(amplitudeAt(out, rate * 2 + delay, rate * 3 + delay, 500), 0.3)) < 1);
        }
        // Wind: an 80 Hz rumble that differs between the channels (sine and
        // cosine, uncorrelated) is turned down 5 dB or more; the same rumble
        // alike in both (a bass note) is kept; a 1 kHz tone above is kept.
        for (int alike = 0; alike < 2; ++alike) {
            std::vector<float> in(size_t(rate) * 3 * 2);
            for (int i = 0; i < rate * 3; ++i) {
                const double ph = 2 * M_PI * 80 * i / rate, tone = 0.1 * std::sin(2 * M_PI * 1000 * i / rate);
                in[size_t(i) * 2] = float(0.3 * std::sin(ph) + tone);
                in[size_t(i) * 2 + 1] = float(0.3 * (alike ? std::sin(ph) : std::cos(ph)) + tone);
            }
            const Effect e = rackEffect("windReduction");
            const int delay = audiorack::latency(e, 0, rate);
            const std::vector<float> out = runThrough(QVector<Effect>{e}, in);
            const double low = db(amplitudeAt(out, rate + delay, rate * 2 + delay, 80), 0.3);
            QVERIFY2(alike ? std::abs(low) < 1 : low < -5, qPrintable(QString("alike %1: %2 dB").arg(alike).arg(low)));
            QVERIFY(std::abs(db(amplitudeAt(out, rate + delay, rate * 2 + delay, 1000), 0.1)) < 1);
        }
        // DePlosive: a 60 ms 50 Hz burst over a 1 kHz tone comes out at
        // half its height or less; the tone around it is untouched.
        {
            std::vector<float> in = sine(1000, 0.1, rate * 3);
            const int at = rate * 2, length = rate * 6 / 100;
            for (int i = 0; i < length; ++i) {
                const float v = float(0.6 * (0.5 - 0.5 * std::cos(2 * M_PI * i / length)) * std::sin(2 * M_PI * 50 * i / rate));
                in[size_t(at + i) * 2] += v;
                in[size_t(at + i) * 2 + 1] += v;
            }
            const Effect e = rackEffect("deplosive");
            const int delay = audiorack::latency(e, 0, rate);
            const std::vector<float> out = runThrough(QVector<Effect>{e}, in);
            float peakIn = 0, peakOut = 0;
            for (int i = at; i < at + length + rate / 50; ++i) {
                peakIn = std::max(peakIn, std::abs(in[size_t(i) * 2]));
                peakOut = std::max(peakOut, std::abs(out[size_t(i + delay) * 2]));
            }
            QVERIFY2(peakOut < 0.5f * peakIn, qPrintable(QString("%1 -> %2").arg(peakIn).arg(peakOut)));
            QVERIFY(std::abs(db(amplitudeAt(out, rate + delay, rate * 3 / 2 + delay, 1000), 0.1)) < 0.5);
        }
        // DeBreath: a voiced word, a breathy hiss 25 dB under it, the word
        // again. The breath drops 9 dB or more, the words keep their level.
        {
            std::vector<float> in(size_t(rate) * 4 * 2, 0.0f);
            float last = 0;
            for (int i = 0; i < rate * 4; ++i) {
                const double t = double(i) / rate;
                float v = 0;
                if (t < 1.5 || (t >= 2.5 && t < 4)) {
                    for (int h = 1; h <= 3; ++h)
                        v += float((0.25 - 0.05 * h) * std::sin(2 * M_PI * 150 * h * t));
                } else if (t >= 1.7 && t < 2.3) {
                    const float u = noise();
                    v = 0.01f * (u - last);
                    last = u;
                }
                in[size_t(i) * 2] = in[size_t(i) * 2 + 1] = v;
            }
            const Effect e = rackEffect("debreath", {{"reduction", 12}});
            const int delay = audiorack::latency(e, 0, rate);
            const std::vector<float> out = runThrough(QVector<Effect>{e}, in);
            auto shifted = [&](int from, int to) { return rms(out, from + delay, to + delay); };
            const double breath = db(shifted(rate * 18 / 10, rate * 22 / 10), rms(in, rate * 18 / 10, rate * 22 / 10));
            const double word = db(shifted(rate * 3 / 10, rate * 13 / 10), rms(in, rate * 3 / 10, rate * 13 / 10));
            QVERIFY2(breath < -9 && std::abs(word) < 0.5, qPrintable(QString("breath %1 dB, word %2 dB").arg(breath).arg(word)));
        }
        // DeCrackle: a dense spray of small clicks on a tone; what is left
        // of them is 8 dB down or more, and a clean tone passes exactly.
        {
            const std::vector<float> clean = sine(440, 0.3, rate * 2);
            std::vector<float> crackled = clean;
            for (int at = 1000; at < rate * 2 - 10; at += 150 + int(std::abs(noise()) * 200)) {
                const float v = 0.08f * (noise() > 0 ? 1 : -1) * (0.5f + 0.5f * std::abs(noise()));
                crackled[size_t(at) * 2] += v;
                crackled[size_t(at) * 2 + 1] += v;
            }
            const Effect e = rackEffect("decrackle");
            const int delay = audiorack::latency(e, 0, rate);
            const std::vector<float> out = runThrough(QVector<Effect>{e}, crackled);
            double before = 0, after = 0;
            for (int i = rate / 2; i + delay < rate * 2; ++i) {
                before += std::pow(crackled[size_t(i) * 2] - clean[size_t(i) * 2], 2);
                after += std::pow(out[size_t(i + delay) * 2] - clean[size_t(i) * 2], 2);
            }
            QVERIFY2(10 * std::log10(after / before) < -8, qPrintable(QString::number(10 * std::log10(after / before))));
            const std::vector<float> untouched = runThrough(QVector<Effect>{e}, clean);
            for (int i = 0; i + delay < rate * 2; ++i)
                QVERIFY(std::abs(untouched[size_t(i + delay) * 2] - clean[size_t(i) * 2]) < 1e-6f);
        }
        // Mouth De-click: small ticks on a tone are rebuilt (five times
        // smaller or better).
        {
            const std::vector<float> clean = sine(220, 0.3, rate);
            std::vector<float> ticked = clean;
            for (int at = 3000; at < rate - 3000; at += 2500)
                for (int c = 0; c < 2; ++c)
                    ticked[size_t(at) * 2 + c] += 0.12f;
            const Effect e = rackEffect("mouthDeclick");
            const int delay = audiorack::latency(e, 0, rate);
            const std::vector<float> out = runThrough(QVector<Effect>{e}, ticked);
            float worst = 0;
            for (int i = 2000; i + delay < rate; ++i)
                worst = std::max(worst, std::abs(out[size_t(i + delay) * 2] - clean[size_t(i) * 2]));
            QVERIFY2(worst < 0.024f, qPrintable(QString::number(worst)));
        }
    }
    void reverbExtrasMeasureRight()
    {
        const int rate = 48000;
        auto energy = [](const std::vector<float> &b, int from, int to) {
            double sum = 0;
            for (int i = from; i < to; ++i)
                sum += double(b[size_t(i) * 2]) * b[size_t(i) * 2] + double(b[size_t(i) * 2 + 1]) * b[size_t(i) * 2 + 1];
            return sum;
        };
        // Plate: an impulse's tail falls 60 dB per Decay (2 s: 30 dB in a
        // second, within 6), and the two sides differ (a wide plate).
        {
            std::vector<float> in(size_t(rate) * 3 * 2, 0.0f);
            in[0] = in[1] = 1;
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("plateReverb", {{"decay", 2}, {"damping", 0}, {"bandwidth", 100}, {"mix", 100}})}, in);
            const double fall = 10 * std::log10(energy(out, rate * 13 / 10, rate * 14 / 10) / energy(out, rate * 3 / 10, rate * 4 / 10));
            QVERIFY2(std::abs(fall + 30) < 6, qPrintable(QString::number(fall)));
            double lr = 0, ll = 0, rr = 0;
            for (int i = rate / 10; i < rate; ++i) {
                const double l = out[size_t(i) * 2], r = out[size_t(i) * 2 + 1];
                lr += l * r;
                ll += l * l;
                rr += r * r;
            }
            QVERIFY2(std::abs(lr / std::sqrt(ll * rr)) < 0.5, qPrintable(QString::number(lr / std::sqrt(ll * rr))));
        }
        // Gated: after a 50 ms burst the 3 s room is cut off; 400 ms after
        // the burst (hold 250 + release) it is 40 dB under where it was.
        {
            std::vector<float> in(size_t(rate) * 2 * 2, 0.0f);
            uint32_t seed = 5;
            for (int i = rate / 2; i < rate / 2 + rate / 20; ++i) {
                seed = seed * 1664525u + 1013904223u;
                in[size_t(i) * 2] = in[size_t(i) * 2 + 1] = 0.5f * float(int32_t(seed)) / 2147483648.0f;
            }
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("gatedReverb", {{"decay", 3}, {"hold", 250}, {"release", 30}, {"mix", 100}})}, in);
            const int end = rate / 2 + rate / 20;
            const double cut = 10 * std::log10((energy(out, end + rate * 45 / 100, end + rate * 55 / 100) + 1e-30) / energy(out, end + rate / 20, end + rate * 15 / 100));
            QVERIFY2(cut < -40, qPrintable(QString::number(cut)));
        }
        // Shimmer: a 440 Hz note's tail grows an 880 Hz octave above it;
        // with Shimmer at 0 there is next to none.
        double octave[2] = {};
        for (int amount = 0; amount < 2; ++amount) {
            std::vector<float> in = sine(440, 0.5, rate * 3);
            std::fill(in.begin() + rate * 2, in.end(), 0.0f);
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("shimmerReverb", {{"shimmer", amount ? 60 : 0}, {"mix", 100}})}, in);
            // In short windows: the shifter restarts its phase every 60 ms,
            // which a listener hears as the octave but a long DFT averages away.
            auto level = [&](double hz) {
                double sum = 0;
                for (int at = rate * 23 / 10; at + 2048 <= rate * 29 / 10; at += 1024)
                    sum += amplitudeAt(out, at, at + 2048, hz);
                return sum;
            };
            octave[amount] = 20 * std::log10(level(880) / level(440));
        }
        QVERIFY2(octave[1] > -15 && octave[0] < -30, qPrintable(QString("%1 vs %2 dB").arg(octave[1]).arg(octave[0])));
    }
    void dynamicsExtrasMeasureRight()
    {
        const int rate = 48000;
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        // Auto Release: 150 ms after a 20 ms burst the quiet bed is back as
        // far as with a plain 50 ms release; after two loud seconds it is
        // still held 6 dB or more further down.
        auto bedAfter = [&](double loudSeconds, bool autoRelease) {
            const int loud = int(loudSeconds * rate), from = rate / 2, frames = from + loud + rate / 2;
            std::vector<float> in(size_t(frames) * 2);
            for (int i = 0; i < frames; ++i) {
                const double a = i >= from && i < from + loud ? 0.9 : 0.05;
                in[size_t(i) * 2] = in[size_t(i) * 2 + 1] = float(a * std::sin(2 * M_PI * 1000 * i / rate));
            }
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("compressor", {{"threshold", -20}, {"ratio", 10}, {"knee", 0},
                {"attack", 1}, {"release", 50}, {"autoRelease", autoRelease ? 1 : 0}})}, in);
            const int at = from + loud + rate * 15 / 100;
            return db(amplitudeAt(out, at - 480, at + 480, 1000), 0.05);
        };
        const double shortAuto = bedAfter(0.02, true), longAuto = bedAfter(2, true), longPlain = bedAfter(2, false);
        // (A burst lets go as fast as the plain release; a long stretch is held.)
        QVERIFY2(std::abs(shortAuto - longPlain) < 0.5 && longPlain > -2 && longAuto < longPlain - 6,
                 qPrintable(QString("short %1, long %2, plain %3").arg(shortAuto).arg(longAuto).arg(longPlain)));
        // Dynamics AutoGate with a Range of -20 dB: a closed gate turns
        // the sound down 20 dB, not to silence.
        {
            const std::vector<float> in = sine(1000, 0.001, rate);
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("dynamics", {{"gateOn", 1}, {"gateThreshold", -40}, {"gateRange", -20}, {"compOn", 0}})}, in);
            const double g = db(amplitudeAt(out, rate / 2, rate, 1000), 0.001);
            QVERIFY2(std::abs(g + 20) < 1, qPrintable(QString::number(g)));
        }
        // Expander 2:1 under -40 dB: -50 dB in comes out at -60; at -80 the
        // 40 dB it would take is held to the 30 dB Range.
        for (const auto &[levelDb, expect] : {std::pair{-50.0, -60.0}, std::pair{-80.0, -110.0}}) {
            const double a = std::pow(10.0, levelDb / 20);
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("expander", {{"threshold", -40}, {"ratio", 2}, {"knee", 0}, {"range", 30}, {"detect", 1}})}, sine(1000, a, rate));
            const double got = 20 * std::log10(amplitudeAt(out, rate / 2, rate, 1000));
            QVERIFY2(std::abs(got - expect) < 1, qPrintable(QString("%1 -> %2").arg(levelDb).arg(got)));
        }
        // Hard Limiter: a 6 dB soft knee bends a -3 dB sine under a -1 dB
        // ceiling (it starts 6 dB under), never past it; Apply Makeup Gain
        // brings a -6 dB ceiling's output back to 0 dB peaks.
        {
            const Effect knee = rackEffect("limiter", {{"ceiling", -1}, {"knee", 6}});
            const std::vector<float> out = runThrough(QVector<Effect>{knee}, sine(1000, 0.708, rate));
            float peak = 0;
            for (int i = rate / 2; i < rate; ++i) peak = std::max(peak, std::abs(out[size_t(i) * 2]));
            QVERIFY2(peak < 0.708f * 0.94f && peak <= float(std::pow(10.0, -1.0 / 20)) + 1e-6f, qPrintable(QString::number(peak)));
            const std::vector<float> made = runThrough(QVector<Effect>{rackEffect("limiter", {{"ceiling", -6}, {"makeup", 1}})}, sine(1000, 1.0, rate));
            float top = 0;
            for (int i = rate / 2; i < rate; ++i) top = std::max(top, std::abs(made[size_t(i) * 2]));
            QVERIFY2(top > 0.97f && top <= 1.0001f, qPrintable(QString::number(top)));
        }
        // Dynamics Limiter with lookahead: never over its -6 dB threshold,
        // and the rack reports the delay.
        {
            const Effect e = rackEffect("dynamics", {{"compOn", 0}, {"limOn", 1}, {"limThreshold", -6}, {"limLookahead", 5}});
            QCOMPARE(audiorack::latency(e, 0, rate), int(0.005 * rate) + 1);
            std::vector<float> in = sine(1000, 0.2, rate);
            for (int i = rate / 2; i < rate; ++i)
                for (int c = 0; c < 2; ++c)
                    in[size_t(i) * 2 + c] *= 5; // a sudden jump to 0 dB
            const std::vector<float> out = runThrough(QVector<Effect>{e}, in);
            float peak = 0;
            for (float x : out) peak = std::max(peak, std::abs(x));
            QVERIFY2(peak <= float(std::pow(10.0, -6.0 / 20)) + 1e-6f, qPrintable(QString::number(peak)));
        }
    }
    void modulationExtrasMeasureRight()
    {
        const int rate = 48000;
        std::vector<float> noise(size_t(rate) * 3 * 2);
        uint32_t seed = 11;
        for (float &x : noise) { seed = seed * 1664525u + 1013904223u; x = 0.3f * float(int32_t(seed)) / 2147483648.0f; }
        for (size_t i = 0; i < noise.size(); i += 2) noise[i + 1] = noise[i];
        // Short-window levels (dB) of channel `c` from 0.5 s on.
        auto levels = [&](const std::vector<float> &b, int c, int window) {
            std::vector<double> out;
            for (int at = rate / 2; at + window <= int(b.size() / 2); at += window) {
                double sum = 0;
                for (int i = at; i < at + window; ++i) sum += double(b[size_t(i) * 2 + c]) * b[size_t(i) * 2 + c];
                out.push_back(10 * std::log10(sum / window + 1e-20));
            }
            return out;
        };
        auto swing = [](const std::vector<double> &v) { return *std::max_element(v.begin(), v.end()) - *std::min_element(v.begin(), v.end()); };
        // Phaser: a 1 kHz tone rises and falls 10 dB or more as the notches sweep past it.
        {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("phaser", {{"stages", 4}, {"rate", 1}, {"depth", 100}, {"mix", 100}, {"feedback", 0}})}, sine(1000, 0.5, rate * 3));
            QVERIFY2(swing(levels(out, 0, 480)) > 10, qPrintable(QString::number(swing(levels(out, 0, 480)))));
        }
        // Chorus with Mix 0 passes the sound untouched.
        {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("chorus", {{"mix", 0}})}, noise);
            for (size_t i = 0; i < out.size(); ++i)
                QCOMPARE(out[i], noise[i]);
        }
        // Through-zero flanging nulls the whole band as the sweep crosses
        // the dry; an ordinary inverted flanger never does.
        // (Noise darkened under 2 kHz, as most sound is: within a window
        // the sweep moves a fraction of a sample, too much to null the
        // very top.)
        std::vector<float> dark = noise;
        {
            const float k = float(std::exp(-2 * M_PI * 2000.0 / rate));
            float z = 0;
            for (size_t i = 0; i < dark.size(); i += 2) {
                z = dark[i] * (1 - k) + z * k;
                dark[i] = dark[i + 1] = z;
            }
        }
        const double darkLevel = levels(dark, 0, rate)[0];
        for (int through = 0; through < 2; ++through) {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("flanger", {{"initial", 0.5}, {"final", 4}, {"rate", 1}, {"feedback", 0},
                {"inverted", 1}, {"mix", 100}, {"throughZero", through}})}, dark);
            const std::vector<double> l = levels(out, 0, 48);
            const double deepest = *std::min_element(l.begin(), l.end()) - darkLevel;
            QVERIFY2(through ? deepest < -20 : deepest > -12, qPrintable(QString("through %1: %2 dB").arg(through).arg(deepest)));
        }
        // Rotary speaker, Fast: the horn's 1 kHz throbs 3 dB or more and the
        // two microphones hear it differently.
        {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("rotary", {{"speed", 1}})}, sine(1000, 0.5, rate * 3));
            const std::vector<double> l = levels(out, 0, 240), r = levels(out, 1, 240);
            QVERIFY2(swing(l) > 3, qPrintable(QString::number(swing(l))));
            double differ = 0;
            for (size_t i = 0; i < l.size(); ++i) differ = std::max(differ, std::abs(l[i] - r[i]));
            QVERIFY(differ > 1);
        }
        // Ensemble: a mono note comes out wide (the sides differ) and about as loud.
        {
            const std::vector<float> in = sine(440, 0.3, rate * 2);
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("ensemble")}, in);
            double side = 0, all = 0;
            for (int i = rate / 2; i < rate * 2; ++i) {
                const double l = out[size_t(i) * 2], r = out[size_t(i) * 2 + 1];
                side += (l - r) * (l - r);
                all += l * l + r * r;
            }
            QVERIFY2(side / all > 0.01, qPrintable(QString::number(side / all)));
            const double level = 10 * std::log10(all / 2 / (rate * 1.5) / (0.3 * 0.3 / 2));
            QVERIFY2(std::abs(level) < 4, qPrintable(QString::number(level)));
        }
    }
    void tempoSyncAndDuckingMeasureRight()
    {
        const int rate = 48000;
        // Note values at 120 BPM: a bar is 2 s, a dotted eighth 0.375 s, an eighth triplet 1/6 s.
        QCOMPARE(audiorack::syncedSeconds(rackEffect("delay", {{"sync", 3}, {"bpm", 120}}), 0), 2.0);
        QCOMPARE(audiorack::syncedSeconds(rackEffect("delay", {{"sync", 10}, {"bpm", 120}}), 0), 0.375);
        QVERIFY(std::abs(audiorack::syncedSeconds(rackEffect("delay", {{"sync", 12}, {"bpm", 120}}), 0) - 1.0 / 6) < 1e-12);
        QCOMPARE(audiorack::syncedSeconds(rackEffect("delay"), 0), 0.0);
        // A synced Delay's first repeat lands on the dotted eighth.
        {
            std::vector<float> in(size_t(rate) * 2, 0.0f);
            in[0] = in[1] = 1;
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("delay", {{"sync", 10}, {"bpm", 120}, {"feedback", 0}, {"mix", 100}})}, in);
            int loudest = 1;
            for (int i = 1; i < rate; ++i)
                if (std::abs(out[size_t(i) * 2]) > std::abs(out[size_t(loudest) * 2]))
                    loudest = i;
            QVERIFY2(std::abs(loudest - rate * 3 / 8) <= 1, qPrintable(QString::number(loudest)));
        }
        // A Tremolo synced to quarter notes at 120 BPM is the same as one at 2 Hz.
        {
            const std::vector<float> in = sine(1000, 0.5, rate);
            const std::vector<float> synced = runThrough(QVector<Effect>{rackEffect("tremolo", {{"sync", 5}, {"bpm", 120}, {"frequency", 7}})}, in);
            const std::vector<float> plain = runThrough(QVector<Effect>{rackEffect("tremolo", {{"frequency", 2}})}, in);
            for (size_t i = 0; i < in.size(); ++i)
                QVERIFY(std::abs(synced[i] - plain[i]) < 1e-6f);
        }
        // Ducking 20 dB: repeats under a loud dry sound come out 20 dB down.
        {
            std::vector<float> in = sine(1000, 0.5, rate);
            std::fill(in.begin() + rate, in.end(), 0.0f);
            auto echo = [&](double duck) {
                const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("delay", {{"time", 250}, {"feedback", 0}, {"mix", 100}, {"duck", duck}})}, in);
                return amplitudeAt(out, rate * 3 / 10, rate * 9 / 20, 1000);
            };
            const double dip = 20 * std::log10(echo(20) / echo(0));
            QVERIFY2(std::abs(dip + 20) < 1, qPrintable(QString::number(dip)));
        }
        // Multitap: a tap panned hard left is heard on the left only.
        {
            std::vector<float> in(size_t(rate) * 2, 0.0f);
            in[0] = in[1] = 1;
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("multitapDelay", {{"delay1", 0.1}, {"level1", 0}, {"pan1", -100},
                {"level2", -96}, {"level3", -96}, {"level4", -96}, {"mix", 100}})}, in);
            float left = 0, right = 0;
            for (int i = rate / 20; i < rate / 5; ++i) {
                left = std::max(left, std::abs(out[size_t(i) * 2]));
                right = std::max(right, std::abs(out[size_t(i) * 2 + 1]));
            }
            QVERIFY2(left > 0.9f && right < 1e-6f, qPrintable(QString("%1 / %2").arg(left).arg(right)));
        }
    }
    void eqExtrasMeasureRight()
    {
        const int rate = 48000;
        auto at = [](const QString &type, const QVariantMap &values, double hz) {
            return audiorack::response(type, values, {hz}).value(0).toDouble();
        };
        // A Parametric band set to Notch cuts its frequency 30 dB or more,
        // as heard and as drawn; one set to Low Pass rolls the top off.
        {
            const QVariantMap notch{{"type2", 3}, {"frequency2", 1000}, {"q2", 4}};
            QVERIFY(at("parametricEq", notch, 1000) < -30);
            QVERIFY(std::abs(at("parametricEq", notch, 100)) < 0.5);
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("parametricEq", notch)}, sine(1000, 0.5, rate));
            QVERIFY(20 * std::log10(amplitudeAt(out, rate / 2, rate, 1000) / 0.5) < -30);
            QVERIFY(at("parametricEq", {{"type3", 4}, {"frequency3", 1000}, {"q3", 0.707}}, 8000) < -30);
        }
        // Proportional Q: at +12 dB a bell is narrower (an octave off it
        // keeps less of its gain) than at +3 dB; without, the same shape.
        {
            auto spread = [&](double db, bool prop) {
                const QVariantMap v{{"gain3", db}, {"frequency3", 1000}, {"q3", 1}, {"propQ", prop ? 1 : 0}};
                return at("parametricEq", v, 2000) / at("parametricEq", v, 1000);
            };
            QVERIFY2(spread(12, true) < spread(3, true) - 0.15, qPrintable(QString("%1 vs %2").arg(spread(12, true)).arg(spread(3, true))));
            QVERIFY(std::abs(spread(12, false) - spread(3, false)) < 0.1);
        }
        // Auto Gain: a broad +12 dB boost averages out to about nothing.
        {
            const QVariantMap boost{{"gain3", 12}, {"frequency3", 1000}, {"q3", 0.5}, {"autoGain", 1}};
            double sum = 0;
            for (int p = 0; p < 31; ++p)
                sum += at("parametricEq", boost, 40 * std::pow(300.0, p / 30.0));
            QVERIFY2(std::abs(sum / 31) < 0.5, qPrintable(QString::number(sum / 31)));
            QVERIFY(at("parametricEq", boost, 1000) < 9);
        }
        // Loudness Contour 20 dB down: lows up about 6 dB, mids alone.
        QVERIFY2(std::abs(at("loudnessContour", {{"level", 20}}, 40) - 6) < 1, qPrintable(QString::number(at("loudnessContour", {{"level", 20}}, 40))));
        QVERIFY(std::abs(at("loudnessContour", {{"level", 20}}, 1000)) < 0.6);
        // Graphic EQ: the 1 kHz slider at +12 measures +12 there.
        {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("graphicEq10", {{"band6", 12}})}, sine(1000, 0.1, rate));
            const double db = 20 * std::log10(amplitudeAt(out, rate / 2, rate, 1000) / 0.1);
            QVERIFY2(std::abs(db - 12) < 1, qPrintable(QString::number(db)));
        }
        // Auto Filter (low pass, envelope +4 octaves from 300 Hz): a loud
        // 2 kHz tone gets through 10 dB better than a quiet one.
        {
            auto through = [&](double amplitude) {
                const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("autoFilter", {{"cutoff", 300}, {"envelope", 4}, {"resonance", 0.707}})}, sine(2000, amplitude, rate));
                return 20 * std::log10(amplitudeAt(out, rate / 2, rate, 2000) / amplitude);
            };
            QVERIFY2(through(0.5) > through(0.005) + 10, qPrintable(QString("%1 vs %2").arg(through(0.5)).arg(through(0.005))));
        }
        // Bandpass and Notch at Q 100, their centre swept 100 Hz to 10 kHz
        // a block at a time, stay finite and bounded.
        for (const QString type : {"bandpass", "simpleNotch"}) {
            AudioFx fx;
            std::vector<float> noise(size_t(rate) * 2);
            uint32_t seed = 9;
            for (float &x : noise) { seed = seed * 1664525u + 1013904223u; x = 0.5f * float(int32_t(seed)) / 2147483648.0f; }
            for (int block = 0; block < rate / 256; ++block) {
                const Effect e = rackEffect(type, {{"center", 100 * std::pow(100.0, double(block) / (rate / 256))}, {"q", 100}});
                fx.process(QVector<Effect>{e}, 0, noise.data() + size_t(block) * 512, 256, rate);
            }
            for (float x : noise)
                QVERIFY(std::isfinite(x) && std::abs(x) < 10);
        }
    }
    void stereoExtrasMeasureRight()
    {
        const int rate = 48000;
        // Stereo to Mono: sides out of phase vanish in a plain sum and keep
        // their level in the phase-aligned one; in phase, both agree.
        for (int sign : {-1, 1}) {
            std::vector<float> in = sine(500, 0.5, rate * 2);
            for (size_t i = 1; i < in.size(); i += 2) in[i] *= float(sign);
            const Effect aligned = rackEffect("monoSum", {{"mode", 3}});
            const int delay = audiorack::latency(aligned, 0, rate);
            const std::vector<float> plain = runThrough(QVector<Effect>{rackEffect("monoSum", {{"mode", 0}})}, in);
            const std::vector<float> kept = runThrough(QVector<Effect>{aligned}, in);
            const double a = amplitudeAt(plain, rate / 2, rate, 500), b = amplitudeAt(kept, rate / 2 + delay, rate + delay, 500);
            QVERIFY2(sign < 0 ? a < 1e-4 : std::abs(a - 0.5) < 0.01, qPrintable(QString::number(a)));
            QVERIFY2(std::abs(20 * std::log10(b / 0.5)) < 0.5, qPrintable(QString::number(b)));
            for (int i = rate / 2; i < rate; ++i) // (the two ride one FFT: rounding apart)
                QVERIFY(std::abs(kept[size_t(i) * 2] - kept[size_t(i) * 2 + 1]) < 1e-5f);
        }
        // Polarity: by default the right side is flipped and the left kept.
        {
            const std::vector<float> in = sine(300, 0.4, 1000);
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("polarity")}, in);
            for (size_t i = 0; i < in.size(); i += 2) {
                QCOMPARE(out[i], in[i]);
                QCOMPARE(out[i + 1], -in[i + 1]);
            }
        }
        // Automatic Phase Correction: the right side 20 samples late (and,
        // the second time, flipped) comes out lined up with the left.
        for (int flipped = 0; flipped < 2; ++flipped) {
            std::vector<float> in(size_t(rate) * 2 * 2);
            uint32_t seed = 4;
            std::vector<float> mono(size_t(rate) * 2);
            for (float &x : mono) { seed = seed * 1664525u + 1013904223u; x = 0.3f * float(int32_t(seed)) / 2147483648.0f; }
            for (int i = 0; i < rate * 2; ++i) {
                in[size_t(i) * 2] = mono[size_t(i)];
                in[size_t(i) * 2 + 1] = (flipped ? -1.0f : 1.0f) * (i >= 20 ? mono[size_t(i - 20)] : 0.0f);
            }
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("phaseAlign", {{"range", 2}})}, in);
            double lr = 0, ll = 0, rr = 0;
            for (int i = rate * 3 / 2; i < rate * 2; ++i) {
                const double l = out[size_t(i) * 2], r = out[size_t(i) * 2 + 1];
                lr += l * r;
                ll += l * l;
                rr += r * r;
            }
            QVERIFY2(lr / std::sqrt(ll * rr) > 0.95, qPrintable(QString("flipped %1: %2").arg(flipped).arg(lr / std::sqrt(ll * rr))));
        }
        // Stereo Delay: left repeats at 250 ms, right at 375 ms.
        {
            std::vector<float> in(size_t(rate) * 2, 0.0f);
            in[0] = in[1] = 1;
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("stereoDelay", {{"feedback", 0}, {"mix", 100}})}, in);
            int loudest[2] = {1, 1};
            for (int i = 1; i < rate; ++i)
                for (int c = 0; c < 2; ++c)
                    if (std::abs(out[size_t(i) * 2 + c]) > std::abs(out[size_t(loudest[c]) * 2 + c]))
                        loudest[c] = i;
            QVERIFY2(std::abs(loudest[0] - rate / 4) <= 1 && std::abs(loudest[1] - rate * 3 / 8) <= 1, qPrintable(QString("%1 %2").arg(loudest[0]).arg(loudest[1])));
        }
    }
    void meterBallisticsMeasureRight()
    {
        using dsp::MeterBallistics;
        auto db = [](double x) { return 20 * std::log10(std::max(x, 1e-12)); };
        // A full-scale sine (peak 1, mean square 0.5) in 16 ms ticks.
        auto run = [](MeterBallistics &m, double peak, double meanSquare, double seconds) {
            for (double t = 0; t < seconds - 1e-9; t += 0.016)
                m.feed(peak, meanSquare, 0.016);
            return m.level();
        };
        MeterBallistics digital;
        digital.setMode(MeterBallistics::Digital, 24);
        QCOMPARE(digital.feed(1, 0.5, 0.016), 1.0); // instant rise
        // then falls 24 dB a second
        QVERIFY(std::abs(db(run(digital, 0, 0, 1.008)) + 24.2) < 0.5);
        MeterBallistics ppm;
        ppm.setMode(MeterBallistics::Ppm);
        QVERIFY(db(run(ppm, 1, 0.5, 0.016)) > -0.5);
        QVERIFY(std::abs(db(run(ppm, 0, 0, 1.696)) + 20) < 0.5); // 20 dB in 1.7 s
        // VU: a sine reads its peak once settled, and is about 99 % there at 300 ms.
        MeterBallistics vu;
        vu.setMode(MeterBallistics::Vu);
        QVERIFY(std::abs(db(run(vu, 1, 0.5, 0.304)) - 20 * std::log10(std::sqrt(0.99))) < 0.15);
        QVERIFY(std::abs(db(run(vu, 1, 0.5, 2))) < 0.01);
        // A short burst barely moves it, where a peak meter jumps.
        MeterBallistics burst;
        burst.setMode(MeterBallistics::Vu);
        QVERIFY(db(run(burst, 1, 0.5, 0.016)) < -6);
        // K: slower (600 ms to 99 %).
        MeterBallistics k;
        k.setMode(MeterBallistics::K);
        MeterBallistics vu2;
        vu2.setMode(MeterBallistics::Vu);
        QVERIFY(db(run(k, 1, 0.5, 0.304)) < db(run(vu2, 1, 0.5, 0.304)) - 0.3);
        QVERIFY(std::abs(db(run(k, 1, 0.5, 0.304)) - 20 * std::log10(std::sqrt(0.99))) < 0.15); // 608 ms in all
    }

    void spectralEditMeasuresRight()
    {
        // 500 Hz and 3 kHz together; edit the band 2-4 kHz in the middle second.
        constexpr int rate = 48000;
        audioprocess::Buffer b(size_t(rate) * 3 * 2);
        for (int i = 0; i < rate * 3; ++i)
            for (int c = 0; c < 2; ++c)
                b[size_t(i) * 2 + c] = float(0.3 * std::sin(2 * M_PI * 500 * i / rate) + 0.3 * std::sin(2 * M_PI * 3000 * i / rate + c));
        auto level = [&](const audioprocess::Buffer &x, double hz, int from, int to) {
            // Goertzel power at hz over [from, to) of the left channel.
            double s1 = 0, s2 = 0;
            const double k = 2 * std::cos(2 * M_PI * hz / rate);
            for (int i = from; i < to; ++i) {
                const double s0 = x[size_t(i) * 2] + k * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            const double p = s1 * s1 + s2 * s2 - k * s1 * s2;
            return 10 * std::log10(p / double(to - from) / double(to - from) * 4 + 1e-20);
        };
        const double before500 = level(b, 500, rate + 4800, 2 * rate - 4800), before3k = level(b, 3000, rate + 4800, 2 * rate - 4800);
        audioprocess::Buffer deleted = b;
        audioprocess::spectralEdit(deleted, rate, rate, 2 * rate, 2000, 4000, audioprocess::SpectralDelete);
        QVERIFY2(level(deleted, 3000, rate + 4800, 2 * rate - 4800) < before3k - 60, qPrintable(QString::number(level(deleted, 3000, rate + 4800, 2 * rate - 4800))));
        QVERIFY(std::abs(level(deleted, 500, rate + 4800, 2 * rate - 4800) - before500) < 0.1);
        // Outside the range, nothing changes.
        QVERIFY(std::abs(level(deleted, 3000, 4800, rate - 9600) - level(b, 3000, 4800, rate - 9600)) < 0.05);
        QCOMPARE(deleted[100], b[100]);
        QCOMPARE(deleted[size_t(rate) * 5 + 1], b[size_t(rate) * 5 + 1]);
        // Gain cuts by its amount; Keep Only keeps the band alone.
        audioprocess::Buffer cut = b;
        audioprocess::spectralEdit(cut, rate, rate, 2 * rate, 2000, 4000, audioprocess::SpectralGain, -12);
        QVERIFY2(std::abs(level(cut, 3000, rate + 4800, 2 * rate - 4800) - (before3k - 12)) < 0.2, qPrintable(QString::number(level(cut, 3000, rate + 4800, 2 * rate - 4800) - before3k)));
        audioprocess::Buffer kept = b;
        audioprocess::spectralEdit(kept, rate, rate, 2 * rate, 2000, 4000, audioprocess::SpectralKeepOnly);
        QVERIFY(level(kept, 500, rate + 4800, 2 * rate - 4800) < before500 - 60);
        QVERIFY(std::abs(level(kept, 3000, rate + 4800, 2 * rate - 4800) - before3k) < 0.1);
        // No clicks at the edges: the largest sample step stays a sine's.
        double step = 0, original = 0;
        for (int i = rate - 4800; i < rate + 4800; ++i) {
            step = std::max(step, double(std::abs(deleted[size_t(i + 1) * 2] - deleted[size_t(i) * 2])));
            original = std::max(original, double(std::abs(b[size_t(i + 1) * 2] - b[size_t(i) * 2])));
        }
        QVERIFY2(step <= original * 1.01, qPrintable(QString::number(step)));
    }

    void spectrogramMeasuresRight()
    {
        // A second of 1 kHz at -6 dB, then a second of 4 kHz at -26 dB.
        constexpr int rate = SpectrogramStore::kRate;
        std::vector<float> sound(size_t(rate) * 2 * 2);
        for (int i = 0; i < rate * 2; ++i) {
            const bool first = i < rate;
            const float v = float((first ? 0.5 : 0.05) * std::sin(2 * M_PI * (first ? 1000 : 4000) * i / rate));
            sound[size_t(i) * 2] = sound[size_t(i) * 2 + 1] = v;
        }
        const SpectrogramStore::Data data = SpectrogramStore::computeFrom(sound);
        QCOMPARE(data.frames, 100);
        auto peakRow = [&](int frame) {
            int best = 0;
            for (int r = 1; r < SpectrogramStore::kRows; ++r)
                if (data.at(frame, r) > data.at(frame, best))
                    best = r;
            return best;
        };
        const int r1 = peakRow(25), r4 = peakRow(75);
        QVERIFY2(std::abs(SpectrogramStore::rowHz(r1) / 1000 - 1) < 0.03, qPrintable(QString::number(SpectrogramStore::rowHz(r1))));
        QVERIFY2(std::abs(SpectrogramStore::rowHz(r4) / 4000 - 1) < 0.03, qPrintable(QString::number(SpectrogramStore::rowHz(r4))));
        QVERIFY2(std::abs(data.at(25, r1) + 6) <= 1.5, qPrintable(QString::number(data.at(25, r1))));
        QVERIFY2(std::abs(data.at(75, r4) + 26) <= 1.5, qPrintable(QString::number(data.at(75, r4))));
        // Far from the tone, Hann leakage is gone.
        QVERIFY(data.at(25, int(SpectrogramStore::rowOf(100))) < -80);
        // Scales map both ways, and the bottom and top are the range.
        for (const QString scale : {"linear", "log", "mel", "bark", "erb"}) {
            QVERIFY(std::abs(SpectrogramItem::position(scale, 50, 50, 16000)) < 1e-9);
            QVERIFY(std::abs(SpectrogramItem::position(scale, 16000, 50, 16000) - 1) < 1e-9);
            QVERIFY2(std::abs(SpectrogramItem::frequency(scale, SpectrogramItem::position(scale, 1234, 50, 16000), 50, 16000) - 1234) < 0.01, qPrintable(scale));
        }
        QVERIFY(SpectrogramItem::position("mel", 1000, 50, 16000) > SpectrogramItem::position("linear", 1000, 50, 16000));
        QCOMPARE(SpectrogramItem::colorFor("gray", 0), qRgb(0, 0, 0));
        QCOMPARE(SpectrogramItem::colorFor("inverse", 0), qRgb(255, 255, 255));
        // Window size: 200 and 240 Hz together blur into one hump at 1024
        // points (31 Hz bins), and stand apart at 4096 (8 Hz bins).
        {
            std::vector<float> pair(size_t(rate) * 2);
            for (int i = 0; i < rate; ++i)
                pair[size_t(i) * 2] = pair[size_t(i) * 2 + 1] = float(0.3 * std::sin(2 * M_PI * 200 * i / rate) + 0.3 * std::sin(2 * M_PI * 240 * i / rate));
            auto dip = [&](int size) {
                const SpectrogramStore::Data d = SpectrogramStore::computeFrom(pair, size);
                const double a = d.at(25, int(std::round(SpectrogramStore::rowOf(200)))), b = d.at(25, int(std::round(SpectrogramStore::rowOf(240))));
                double between = 0;
                for (int r = int(std::round(SpectrogramStore::rowOf(200))) + 1; r < int(std::round(SpectrogramStore::rowOf(240))); ++r)
                    between = std::min(between, d.at(25, r));
                return std::min(a, b) - between; // how far the gap between them falls
            };
            QVERIFY2(dip(4096) > 6, qPrintable(QString::number(dip(4096))));
            QVERIFY2(dip(1024) < dip(4096) - 3, qPrintable(QString("%1 %2").arg(dip(1024)).arg(dip(4096))));
        }
        // Through a file: the 1 kHz second lights up the 1 kHz height.
        QTemporaryDir dir;
        const QString path = dir.filePath("tones.wav");
        QVERIFY(audioprocess::writeWav(path, sound, rate));
        QSignalSpy ready(SpectrogramStore::instance(), &SpectrogramStore::ready);
        SpectrogramItem item;
        item.setPath(path);
        if (!item.ready())
            QVERIFY(ready.wait(10000));
        QVERIFY(item.ready());
        item.setStartUs(0);
        item.setEndUs(2e6);
        item.setScheme("gray");
        const QImage image = item.render(QSize(200, 100));
        const int y1 = int((1 - SpectrogramItem::position("log", 1000, 50, 16000)) * 100);
        const int y4 = int((1 - SpectrogramItem::position("log", 4000, 50, 16000)) * 100);
        QVERIFY2(qGray(image.pixel(50, y1)) > 200, qPrintable(QString::number(qGray(image.pixel(50, y1)))));
        QVERIFY(qGray(image.pixel(150, y1)) < 60);
        QVERIFY(qGray(image.pixel(150, y4)) > qGray(image.pixel(150, y1)) + 80);
        QVERIFY(qGray(image.pixel(150, y4)) < qGray(image.pixel(50, y1)));
        // Gain lifts it; a narrower range darkens the quiet tone.
        item.setGainDb(0);
        item.setRangeDb(30);
        const QImage narrow = item.render(QSize(200, 100));
        QVERIFY(qGray(narrow.pixel(150, y4)) < qGray(image.pixel(150, y4)));
    }

    void waveformShowsClippingInRed()
    {
        QTemporaryDir dir;
        // Two seconds: the first quiet, the second slammed to full scale.
        std::vector<float> sound = sine(440, 0.3, 96000);
        for (int i = 48000; i < 96000; ++i)
            for (int c = 0; c < 2; ++c)
                sound[size_t(i) * 2 + c] = std::clamp(sound[size_t(i) * 2 + c] * 10, -1.0f, 1.0f);
        const QString path = dir.filePath("clipped.wav");
        QVERIFY(audioprocess::writeWav(path, sound, 48000));
        QSignalSpy ready(WaveformStore::instance(), &WaveformStore::ready);
        WaveformItem item;
        item.setPath(path);
        if (!ready.count())
            QVERIFY(ready.wait(10000));
        item.setPath({});
        item.setPath(path); // now from the store
        item.setSize(QSizeF(200, 40));
        item.setStartUs(0);
        item.setEndUs(2e6);
        QImage image(200, 40, QImage::Format_ARGB32);
        image.fill(Qt::black);
        {
            QPainter painter(&image);
            item.paint(&painter);
        }
        QVERIFY2(item.clippedColumns() >= 95 && item.clippedColumns() <= 101, qPrintable(QString::number(item.clippedColumns())));
        QCOMPARE(image.pixelColor(150, 39), QColor("#ff4040"));
        QVERIFY(image.pixelColor(50, 39) != QColor("#ff4040"));
        // Turned off, nothing is red; turned down, nothing clips.
        item.setProperty("showClipping", false);
        {
            QPainter painter(&image);
            item.paint(&painter);
        }
        QCOMPARE(item.clippedColumns(), 0);
        item.setProperty("showClipping", true);
        item.setGain(0.5);
        {
            QPainter painter(&image);
            item.paint(&painter);
        }
        QCOMPARE(item.clippedColumns(), 0);
    }
    void stftWindowsReconstruct()
    {
        // Every window at the overlaps it suits passes sound through
        // untouched (one frame late), in both process paths.
        std::vector<float> in(size_t(48000) * 2);
        quint32 seed = 11;
        for (float &v : in) {
            seed = seed * 1664525u + 1013904223u;
            v = float(int(seed >> 9) - (1 << 22)) / float(1 << 22) * 0.5f;
        }
        const struct { dsp::Stft::Window window; int overlap; double most; } cases[] = {
            {dsp::Stft::Hann, 4, 1e-4}, {dsp::Stft::Hann, 8, 1e-4}, {dsp::Stft::Blackman, 8, 2e-3},
            {dsp::Stft::Blackman, 4, 0.05}, {dsp::Stft::SqrtHann, 2, 1e-4}, {dsp::Stft::SqrtHann, 4, 1e-4}};
        for (const auto &c : cases) {
            for (bool stereo : {false, true}) {
                dsp::Stft stft;
                stft.setup(1024, c.overlap, c.window);
                QCOMPARE(stft.window(), c.window);
                std::vector<float> out = in;
                if (stereo)
                    stft.processStereo(out.data(), 48000, [](std::complex<float> *, std::complex<float> *) {});
                else
                    stft.process(out.data(), 48000, [](int, std::complex<float> *) {});
                double worst = 0;
                for (int i = 2048; i < 48000; ++i)
                    for (int ch = 0; ch < 2; ++ch)
                        worst = std::max(worst, double(std::abs(out[size_t(i) * 2 + ch] - in[size_t(i - 1024) * 2 + ch])));
                QVERIFY2(worst < c.most, qPrintable(QString("window %1 overlap %2: %3").arg(int(c.window)).arg(c.overlap).arg(worst)));
            }
        }
    }

    void stftKeepsChannelsApart()
    {
        // Different sounds left and right through a flat FFT Filter come out
        // the same, a latency later, each on its own side.
        constexpr int n = 48000;
        std::vector<float> in(size_t(n) * 2);
        uint32_t seed = 9;
        for (int i = 0; i < n; ++i) {
            seed = seed * 1664525u + 1013904223u;
            in[size_t(i) * 2] = float(0.3 * std::sin(2 * M_PI * 440 * i / 48000.0));
            in[size_t(i) * 2 + 1] = float(int32_t(seed)) / 2147483648.0f * 0.2f;
        }
        Effect flat = rackEffect("fftFilter");
        const auto out = runThrough(QVector<Effect>{flat}, in, 333);
        const int delay = audiorack::latency(flat, 0, 48000);
        double worst = 0;
        for (int i = delay + 4096; i < n; ++i)
            for (int c = 0; c < 2; ++c)
                worst = std::max(worst, double(std::abs(out[size_t(i) * 2 + c] - in[size_t(i - delay) * 2 + c])));
        QVERIFY2(worst < 1e-4, qPrintable(QString::number(worst)));
        // A cut on one band acts on both sides alike.
        Effect cut = rackEffect("fftFilter", {{"point1", -60}, {"point2", -60}, {"point3", -60}, {"point4", -60}});
        std::vector<float> lows = sine(100, 0.3, n);
        for (int i = 0; i < n; ++i)
            lows[size_t(i) * 2 + 1] *= -1;
        const auto quiet = runThrough(QVector<Effect>{cut}, lows, 333);
        QVERIFY(amplitudeAt(quiet, n / 2, n, 100) < 0.3 * 0.01);
        std::vector<float> right(quiet.size() / 2);
        for (size_t i = 0; i < right.size(); ++i)
            right[i] = quiet[i * 2 + 1];
        double rightPeak = 0;
        for (int i = n / 2; i < n; ++i)
            rightPeak = std::max(rightPeak, double(std::abs(right[size_t(i)])));
        QVERIFY(rightPeak < 0.3 * 0.02);
    }

    void filterCurveFollowsItsPoints()
    {
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        constexpr int n = 48000 * 2;
        // RIAA playback: a gentle curve, followed within 1 dB everywhere.
        const QVariantList presets = audiopresets::forType("filterCurve");
        QVERIFY(presets.size() >= 6);
        auto preset = [&](const QString &name) {
            for (const QVariant &v : presets)
                if (v.toMap().value("name").toString() == name)
                    return v.toMap().value("values").toMap();
            return QVariantMap();
        };
        const QVariantMap riaa = preset("RIAA Playback");
        QVERIFY(!riaa.isEmpty());
        Effect e = rackEffect("filterCurve", {{"length", 1}});
        e.strings["curve"] = riaa.value("curve");
        for (double hz : {30.0, 60.0, 100.0, 250.0, 700.0, 1000.0, 3000.0, 7000.0, 15000.0}) {
            const double want = filterCurveDb(e, hz);
            const auto out = runThrough(QVector<Effect>{e}, sine(hz, 0.05, n));
            const double got = db(amplitudeAt(out, n / 2, n, hz), 0.05);
            QVERIFY2(std::abs(got - want) < 1.0, qPrintable(QString("%1 Hz: %2 dB, curve %3 dB").arg(hz).arg(got).arg(want)));
        }
        QVERIFY(std::abs(filterCurveDb(e, 20) - 19.3) < 0.1 && std::abs(filterCurveDb(e, 1000)) < 0.1);
        // Telephone: passband flat, stopbands 24 dB down.
        e.strings["curve"] = preset("Telephone").value("curve");
        for (double hz : {80.0, 1000.0, 2000.0, 9000.0}) {
            const auto out = runThrough(QVector<Effect>{e}, sine(hz, 0.05, n));
            const double got = db(amplitudeAt(out, n / 2, n, hz), 0.05);
            QVERIFY2(std::abs(got - filterCurveDb(e, hz)) < 1.0, qPrintable(QString("%1 Hz: %2 dB").arg(hz).arg(got)));
        }
        // Linear phase: a click comes out as a symmetric pulse centred on the
        // latency the rack compensates.
        std::vector<float> click(size_t(48000) * 2, 0.0f);
        click[size_t(1000) * 2] = click[size_t(1000) * 2 + 1] = 1.0f;
        const auto out = runThrough(QVector<Effect>{e}, click, 300);
        const int delay = audiorack::latency(e, 0, 48000);
        QCOMPARE(delay, 256 + 2048);
        int peak = 0;
        for (int i = 0; i < 48000; ++i)
            if (std::abs(out[size_t(i) * 2]) > std::abs(out[size_t(peak) * 2]))
                peak = i;
        QCOMPARE(peak, 1000 + delay);
        for (int k = 1; k < 500; ++k)
            QVERIFY(std::abs(out[size_t(peak + k) * 2] - out[size_t(peak - k) * 2]) < 1e-5);
        // Both channels go through it alike.
        QVERIFY(std::abs(out[size_t(peak) * 2] - out[size_t(peak) * 2 + 1]) < 1e-6);
        // FFT Filter's delay is the one it reports too.
        Effect flat = rackEffect("fftFilter");
        const auto fftOut = runThrough(QVector<Effect>{flat}, click, 300);
        int fftPeak = 0;
        for (int i = 0; i < 48000; ++i)
            if (std::abs(fftOut[size_t(i) * 2]) > std::abs(fftOut[size_t(fftPeak) * 2]))
                fftPeak = i;
        QCOMPARE(fftPeak, 1000 + audiorack::latency(flat, 0, 48000));
    }

    void parametricListenSolosABand()
    {
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        constexpr int n = 48000;
        // Listen on Band 3 (1 kHz, Q 2): 1 kHz passes, far off is gone,
        // whatever the band's gain.
        const QVariantMap listen{{"listen", 5}, {"frequency3", 1000}, {"q3", 2}, {"gain3", -12}};
        const auto on = runThrough(QVector<Effect>{rackEffect("parametricEq", listen)}, sine(1000, 0.2, n));
        const auto off = runThrough(QVector<Effect>{rackEffect("parametricEq", listen)}, sine(8000, 0.2, n));
        QVERIFY2(std::abs(db(amplitudeAt(on, n / 2, n, 1000), 0.2)) < 0.5, qPrintable(QString::number(db(amplitudeAt(on, n / 2, n, 1000), 0.2))));
        QVERIFY(db(amplitudeAt(off, n / 2, n, 8000), 0.2) < -20);
        // Off, the EQ is itself again.
        QVariantMap normal = listen;
        normal["listen"] = 0;
        const auto eq = runThrough(QVector<Effect>{rackEffect("parametricEq", normal)}, sine(1000, 0.2, n));
        QVERIFY(std::abs(db(amplitudeAt(eq, n / 2, n, 1000), 0.2) + 12) < 0.5);
    }

    void parametricDynamicAndMidSide()
    {
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        constexpr int n = 48000;
        // A dynamic cut on band 4 (3 kHz, -12 dB, threshold -30 dB): a quiet
        // note passes, a loud one is cut nearly all the way.
        const QVariantMap dynamic{{"gain4", -12}, {"frequency4", 3000}, {"q4", 2}, {"dynamic4", 1}, {"threshold4", -30}};
        const auto quiet = runThrough(QVector<Effect>{rackEffect("parametricEq", dynamic)}, sine(3000, 0.01, n));
        const auto loud = runThrough(QVector<Effect>{rackEffect("parametricEq", dynamic)}, sine(3000, 0.5, n));
        QVERIFY2(std::abs(db(amplitudeAt(quiet, 24000, n, 3000), 0.01)) < 0.5, qPrintable(QString::number(db(amplitudeAt(quiet, 24000, n, 3000), 0.01))));
        QVERIFY2(db(amplitudeAt(loud, 24000, n, 3000), 0.5) < -10, qPrintable(QString::number(db(amplitudeAt(loud, 24000, n, 3000), 0.5))));
        // Static (Dynamic off) it cuts both by 12 dB.
        QVariantMap fixed = dynamic;
        fixed["dynamic4"] = 0;
        const auto quietFixed = runThrough(QVector<Effect>{rackEffect("parametricEq", fixed)}, sine(3000, 0.01, n));
        QVERIFY(std::abs(db(amplitudeAt(quietFixed, 24000, n, 3000), 0.01) + 12) < 0.5);
        // Band 2 on Mid only (+12 dB at 1 kHz): a centred tone rises, an
        // out-of-phase one (pure side) doesn't move.
        const QVariantMap mid{{"gain2", 12}, {"frequency2", 1000}, {"channel2", 1}};
        std::vector<float> centred = sine(1000, 0.1, n), side = sine(1000, 0.1, n);
        for (int i = 0; i < n; ++i)
            side[size_t(i) * 2 + 1] = -side[size_t(i) * 2 + 1];
        const auto c = runThrough(QVector<Effect>{rackEffect("parametricEq", mid)}, centred);
        const auto s = runThrough(QVector<Effect>{rackEffect("parametricEq", mid)}, side);
        QVERIFY(std::abs(db(amplitudeAt(c, 24000, n, 1000), 0.1) - 12) < 0.3);
        QVERIFY(std::abs(db(amplitudeAt(s, 24000, n, 1000), 0.1)) < 0.3);
        // and on Side, the other way round.
        QVariantMap sideOnly = mid;
        sideOnly["channel2"] = 2;
        const auto c2 = runThrough(QVector<Effect>{rackEffect("parametricEq", sideOnly)}, centred);
        const auto s2 = runThrough(QVector<Effect>{rackEffect("parametricEq", sideOnly)}, side);
        QVERIFY(std::abs(db(amplitudeAt(c2, 24000, n, 1000), 0.1)) < 0.3);
        QVERIFY(std::abs(db(amplitudeAt(s2, 24000, n, 1000), 0.1) - 12) < 0.3);
    }
    void matchEqMeasuresRight()
    {
        namespace ap = audioprocess;
        constexpr int rate = 48000;
        // Band level (dB) around `hz`, a third of an octave wide.
        auto band = [&](const ap::Buffer &b, double hz) {
            std::vector<double> hzList, db;
            double sum = 0;
            int count = 0;
            for (double f = hz / 1.12; f <= hz * 1.12; f += hz / 200) {
                sum += amplitudeAt(b, 48000, 48000 * 4, f);
                ++count;
            }
            return 20 * std::log10(sum / count);
        };
        const ap::Buffer pink = ap::noise(rate, rate * 5, ap::Noise(1), 0.3, 7);
        ap::Buffer white = ap::noise(rate, rate * 5, ap::Noise(0), 0.3, 9);
        const double before = band(white, 200) - band(white, 5000);
        const double target = band(pink, 200) - band(pink, 5000);
        std::vector<double> curve;
        ap::Buffer matched = white;
        ap::matchEq(matched, pink, rate, 100, 24, {200, 5000}, &curve);
        const double after = band(matched, 200) - band(matched, 5000);
        QVERIFY2(std::abs(before) < 2 && target > 10 && std::abs(after - target) < 2.5,
                 qPrintable(QStringLiteral("white %1 dB, pink %2 dB, matched %3 dB").arg(before).arg(target).arg(after)));
        QVERIFY(curve.size() == 2 && curve[0] - curve[1] > 10);
        // Most Change per Band holds each band within its limit, and half the amount goes half way.
        ap::Buffer limited = white;
        ap::matchEq(limited, pink, rate, 100, 3, {200, 5000}, &curve);
        QVERIFY(std::abs(curve[0]) <= 3.001 && std::abs(curve[1]) <= 3.001);
        ap::Buffer half = white;
        ap::matchEq(half, pink, rate, 50, 24);
        const double halfway = band(half, 200) - band(half, 5000);
        QVERIFY2(std::abs(halfway - target / 2) < 2.5, qPrintable(QString::number(halfway)));
        // Silence for a reference (or to match) changes nothing.
        ap::Buffer untouched = white;
        ap::matchEq(untouched, ap::Buffer(size_t(rate) * 2, 0.0f), rate, 100, 12);
        QVERIFY(untouched == white);
    }
    void upmixMeasuresRight()
    {
        // Stereo on a 5.1 bus: a centred voice goes to C, an out-of-phase
        // part to the surrounds (late), the lows to the LFE.
        constexpr int n = 48000, ch = 6;
        const auto voice = sine(1000, 0.4, n), low = sine(60, 0.4, n), wide = sine(3000, 0.2, n);
        std::vector<float> bus(size_t(n) * ch, 0.0f);
        for (int i = 0; i < n; ++i) {
            bus[size_t(i) * ch] = voice[size_t(i) * 2] + low[size_t(i) * 2] + wide[size_t(i) * 2];
            bus[size_t(i) * ch + 1] = voice[size_t(i) * 2] + low[size_t(i) * 2] - wide[size_t(i) * 2];
        }
        auto node = audiorack::make(QStringLiteral("upmix51"));
        QVERIFY(node && node->wide() && AudioRack::isWide(QStringLiteral("upmix51")));
        const Effect fx = rackEffect("upmix51", {{"center", 100}, {"lfe", 0}, {"surround", 0}});
        for (int at = 0; at < n; at += 512)
            node->processWide(fx, 0, bus.data() + size_t(at) * ch, std::min(512, n - at), ch, 48000);
        auto channel = [&](int c) {
            std::vector<float> st(size_t(n) * 2);
            for (int i = 0; i < n; ++i)
                st[size_t(i) * 2] = st[size_t(i) * 2 + 1] = bus[size_t(i) * ch + c];
            return st;
        };
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        const auto l = channel(0), c = channel(2), lfe = channel(3), ls = channel(4);
        QVERIFY(amplitudeAt(c, 24000, n, 1000) > 0.5);              // the voice, centred
        QVERIFY(db(amplitudeAt(l, 24000, n, 1000), 0.4) < -30);      // and out of the fronts
        QVERIFY(std::abs(db(amplitudeAt(l, 24000, n, 3000), 0.2)) < 0.5); // the wide part stays in front
        QVERIFY(amplitudeAt(ls, 24000, n, 3000) > 0.15);            // and goes round
        QVERIFY(amplitudeAt(ls, 24000, n, 1000) < 1e-3);
        QVERIFY(amplitudeAt(lfe, 24000, n, 60) > 0.3 && amplitudeAt(lfe, 24000, n, 1000) < 0.01);
        // On a stereo bus it leaves the sound alone.
        std::vector<float> stereo = voice;
        node->processWide(fx, 0, stereo.data(), n, 2, 48000);
        QVERIFY(stereo == voice);
    }
    void phaserSweepsWithoutZipper()
    {
        // A fast, deep sweep on a low tone: coefficient steps every 16
        // samples would put sidebands around 3 kHz (48000 / 16 ± 200 Hz).
        constexpr int n = 48000;
        const auto out = runThrough(QVector<Effect>{rackEffect("phaser", {{"rate", 8}, {"depth", 100}, {"intensity", 100}, {"mix", 100}})}, sine(200, 0.5, n));
        double worst = 0;
        for (double hz : {2800.0, 3200.0, 5800.0, 6200.0})
            worst = std::max(worst, amplitudeAt(out, n / 4, n, hz));
        const double db = 20 * std::log10(std::max(worst, 1e-12) / 0.5);
        qInfo("phaser zipper sidebands at %.1f dB", db);
        QVERIFY2(db < -120, qPrintable(QString::number(db))); // -104 dB when it stepped
        QVERIFY(amplitudeAt(out, n / 4, n, 200) > 0.05);
    }

    void audioEffectsDontAllocateWhileRunning()
    {
        QStringList allocating;
        for (const EffectDef &def : effects::catalog()) {
            if (def.video || def.layer)
                continue;
            const QVector<Effect> chain{rackEffect(def.type)};
            AudioFx fx;
            std::vector<float> block(size_t(512) * 2);
            uint32_t seed = 3;
            auto fill = [&] { for (float &x : block) { seed = seed * 1664525u + 1013904223u; x = float(int32_t(seed)) / 2147483648.0f * 0.3f; } };
            // Settle: the first blocks may size buffers and design filters.
            for (int i = 0; i < 8; ++i) {
                fill();
                fx.process(chain, i * 512 / 48000.0, block.data(), 512, 48000);
            }
            allocCount::count = 0;
            allocCount::counting = true;
            for (int i = 8; i < 24; ++i) {
                fill();
                fx.process(chain, 0.1, block.data(), 512, 48000);
            }
            allocCount::counting = false;
            if (allocCount::count > 0)
                allocating << QString("%1 (%2)").arg(def.type).arg(allocCount::count);
        }
        qInfo("allocating: %s", qPrintable(allocating.join(", ")));
        QVERIFY2(allocating.isEmpty(), qPrintable(allocating.join(", ")));
    }

    void audioEffectsRunAtEveryRate()
    {
        // Every audio effect, at its defaults, at the common rates: noise in,
        // something finite and sensible out, and EQ corners where they are
        // set whatever the rate.
        QStringList bad;
        for (const EffectDef &def : effects::catalog()) {
            if (def.video || def.layer)
                continue;
            for (int rate : {32000, 44100, 88200, 96000, 192000}) {
                std::vector<float> in(size_t(rate / 2) * 2);
                uint32_t seed = 7;
                for (float &x : in) { seed = seed * 1664525u + 1013904223u; x = float(int32_t(seed)) / 2147483648.0f * 0.3f; }
                const auto out = runThrough(QVector<Effect>{rackEffect(def.type)}, in, 512, rate);
                double peak = 0;
                bool finite = true;
                for (float x : out) {
                    finite &= std::isfinite(x);
                    peak = std::max(peak, double(std::abs(x)));
                }
                if (!finite || peak > 20)
                    bad << QString("%1 @ %2: %3").arg(def.type).arg(rate).arg(finite ? QString::number(peak) : "NaN");
            }
        }
        QVERIFY2(bad.isEmpty(), qPrintable(bad.join(", ")));
        // A 1 kHz bell of +12 dB is +12 dB at 1 kHz at every rate.
        for (int rate : {44100, 96000, 192000}) {
            const int n = rate;
            const auto out = runThrough(QVector<Effect>{rackEffect("parametricEq", {{"gain3", 12}, {"frequency3", 1000}, {"q3", 2}})}, sine(1000, 0.05, n, rate), 512, rate);
            const double db = 20 * std::log10(amplitudeAt(out, n / 2, n, 1000, rate) / 0.05);
            QVERIFY2(std::abs(db - 12) < 0.3, qPrintable(QString("%1 Hz: %2 dB").arg(rate).arg(db)));
        }
    }

    void plotSpectrumMeasuresRight()
    {
        // 440 Hz at -6 dBFS: its bin reads -6 dB in every window, the peak
        // lands on 440 Hz between bins, and it is an A4.
        const std::vector<float> tone = sine(440, 0.5, 48000 * 2);
        for (int w = 0; w <= 4; ++w) {
            const std::vector<double> db = audioprocess::plotSpectrum(tone, 8192, audioprocess::SpectrumWindow(w));
            QCOMPARE(int(db.size()), 4097);
            double peakDb = 0;
            const double hz = audioprocess::spectrumPeakHz(db, 48000, &peakDb);
            QVERIFY2(std::abs(hz - 440) < 1.0, qPrintable(QString("window %1: %2 Hz").arg(w).arg(hz)));
            // Rectangular scallops up to 3.9 dB between bins; the others within ~1.5.
            QVERIFY2(peakDb < -5 && peakDb > (w == 4 ? -10.5 : -7.6), qPrintable(QString("window %1: %2 dB").arg(w).arg(peakDb)));
        }
        // Blackman-Harris leaks far less than Rectangular an octave away.
        const auto bh = audioprocess::plotSpectrum(tone, 8192, audioprocess::WindowBlackmanHarris);
        const auto rect = audioprocess::plotSpectrum(tone, 8192, audioprocess::WindowRectangular);
        const size_t far = size_t(880.0 / (48000.0 / 8192));
        QVERIFY(bh[far] < rect[far] - 40);
        double cents = 0;
        QCOMPARE(audioprocess::noteName(440, &cents), QStringLiteral("A4"));
        QVERIFY(std::abs(cents) < 1e-9);
        QCOMPARE(audioprocess::noteName(261.63), QStringLiteral("C4"));
        QCOMPARE(audioprocess::noteName(466.16 * 1.01, &cents), QStringLiteral("A#4"));
        QVERIFY(cents > 15 && cents < 19);
    }

    void exportLoudnessReport()
    {
        // A 1 kHz sine peaking at -17 dBFS on both channels: -20 dB RMS a
        // channel, +3 for the pair, -0.7 + K-weighting's +0.7: -17 LUFS.
        QTemporaryDir dir;
        const QString path = dir.filePath("tone.wav");
        QVERIFY(audioprocess::writeWav(path, sine(1000, std::pow(10.0, -17.0 / 20), 48000 * 5), 48000));
        const QString report = Exporter::loudnessReport(path);
        QVERIFY2(report.contains("LUFS") && report.contains("dBTP"), qPrintable(report));
        const double lufs = report.section(' ', 0, 0).toDouble();
        QVERIFY2(std::abs(lufs - -17.0) < 0.3, qPrintable(report));
        QVERIFY2(report.contains("-17.0 dBTP") || report.contains("-16.9 dBTP"), qPrintable(report));
        // Silence has nothing to report.
        const QString quiet = dir.filePath("quiet.wav");
        QVERIFY(audioprocess::writeWav(quiet, std::vector<float>(size_t(48000) * 2, 0.0f), 48000));
        QVERIFY(Exporter::loudnessReport(quiet).isEmpty());
    }

    void effectTailsRingPastTheClip()
    {
        // Half a second of tone, then nothing on the track: its Delay's
        // repeats carry on after the clip ends, until they die away.
        QTemporaryDir dir;
        const QString path = dir.filePath("tone.wav");
        QVERIFY(audioprocess::writeWav(path, sine(1000, 0.5, 24000), 48000));
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(path), -1, -1, 0, 0, 3, false).first();
        QVERIFY(state.addEffect(id, "delay"));
        const Clip *clip = state.find(id);
        const int delayIndex = int(clip->effects.size()) - 1;
        state.setParam(id, delayIndex, "time", 200, 0);
        state.setParam(id, delayIndex, "feedback", 50, 0);
        const double tail = audiorack::tailSeconds(state.find(id)->effects[delayIndex], 0);
        QVERIFY2(std::abs(tail - 0.2 * (1 + std::log(0.001) / std::log(0.5))) < 1e-6, qPrintable(QString::number(tail)));
        Compositor compositor(RenderOptions{false});
        std::vector<float> out(size_t(48000) * 4 * 2);
        for (int at = 0; at < 48000 * 4; at += 1000)
            compositor.mixAudio(state, at, 1000, out.data() + size_t(at) * 2);
        auto peak = [&](double a, double b) {
            double p = 0;
            for (int i = int(a * 48000); i < int(b * 48000); ++i)
                p = std::max(p, double(std::abs(out[size_t(i) * 2])));
            return p;
        };
        const double clipEnd = state.find(id)->end() / state.fps();
        QVERIFY(peak(0.1, clipEnd - 0.05) > 0.2);
        QVERIFY2(peak(clipEnd + 0.05, clipEnd + 0.15) > 0.05, qPrintable(QString::number(peak(clipEnd + 0.05, clipEnd + 0.15))));
        // and stop once it's 60 dB down.
        QVERIFY(peak(clipEnd + tail + 0.3, 4) < 1e-6);
        // A clip faded out to silence has no tail to hear.
        QVERIFY(state.setTransition(id, false, qint64(std::round(state.fps() * 0.1)), "crossfade"));
        std::vector<float> faded(out.size());
        Compositor fresh(RenderOptions{false});
        for (int at = 0; at < 48000 * 4; at += 1000)
            fresh.mixAudio(state, at, 1000, faded.data() + size_t(at) * 2);
        double after = 0;
        for (int i = int((clipEnd + 0.01) * 48000); i < 48000 * 4; ++i)
            after = std::max(after, double(std::abs(faded[size_t(i) * 2])));
        QVERIFY2(after < 0.02, qPrintable(QString::number(after)));
    }

    void mixerGainsRampWithoutSteps()
    {
        // Two seconds of DC at 0.5, so the mix shows the gain itself.
        QTemporaryDir dir;
        const QString path = dir.filePath("dc.wav");
        QVERIFY(audioprocess::writeWav(path, std::vector<float>(size_t(48000) * 2 * 2, 0.5f), 48000));
        const MediaInfo info = MediaInfo::probe(path);
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(info, -1, -1, 0, 0, 3, false);
        QCOMPARE(ids.size(), 1);
        const qint64 fadeFrames = qint64(std::round(state.fps() * 0.5));
        QVERIFY(state.setTransition(ids[0], true, fadeFrames, "constantPower"));
        Compositor compositor(RenderOptions{false});
        std::vector<float> audio(size_t(48000) * 2);
        for (int at = 0; at < 48000; at += 1000)
            compositor.mixAudio(state, at, 1000, audio.data() + size_t(at) * 2);
        // Constant Power: sin(t·π/2) through the fade, then full.
        const double fadeSamples = fadeFrames * 48000.0 / state.fps();
        const int mid = int(fadeSamples / 2 - 48000.0 / state.fps() / 2);
        QVERIFY2(std::abs(audio[size_t(mid) * 2] / 0.5 - std::sqrt(0.5)) < 0.01, qPrintable(QString::number(audio[size_t(mid) * 2] / 0.5)));
        QVERIFY(std::abs(audio[size_t(fadeSamples + 1000) * 2] - 0.5f) < 1e-4);
        // Sample to sample it moves smoothly: no 64-sample stairs.
        double step = 0;
        for (int i = 1; i < int(fadeSamples); ++i)
            step = std::max(step, double(std::abs(audio[size_t(i) * 2] - audio[size_t(i - 1) * 2])));
        const double slope = 0.5 * (M_PI / 2) / fadeSamples; // steepest rise of 0.5·sin
        QVERIFY2(step < slope * 2, qPrintable(QString("step %1, slope %2").arg(step).arg(slope)));
        // Volume automation too: a keyframed jump from -40 dB to 0 dB over a frame.
        TimelineState ramp = TimelineState::makeDefault();
        const int id = ramp.place(info, -1, -1, 0, 0, 3, false).first();
        const Clip *clip = ramp.find(id);
        int volume = -1;
        for (int i = 0; i < clip->effects.size(); ++i)
            if (clip->effects[i].type == "volume")
                volume = i;
        QVERIFY(volume >= 0);
        QVERIFY(ramp.setAnimated(id, volume, "level", true, 10));
        ramp.setParam(id, volume, "level", -40, 10);
        ramp.setParam(id, volume, "level", 0, 11);
        QVERIFY(ramp.find(id)->effects[volume].params["level"].keys.size() >= 2);
        std::vector<float> out(size_t(48000) * 2);
        for (int at = 0; at < 48000; at += 1000)
            compositor.mixAudio(ramp, at, 1000, out.data() + size_t(at) * 2);
        double jump = 0;
        for (int i = 1; i < 48000; ++i)
            jump = std::max(jump, double(std::abs(out[size_t(i) * 2] - out[size_t(i - 1) * 2])));
        // Stepping every 64 samples the jump would be ~ 0.5 / (1600 / 64) = 0.02.
        QVERIFY2(jump < 0.002, qPrintable(QString::number(jump)));
    }

    void panLawsMeasureRight()
    {
        double l, r;
        // Centre: 0, -3, -4.5 and -6 dB a side; hard pans are full on their side.
        const double centre[4] = {0, -3.01, -4.52, -6.02};
        for (int law = 0; law < 4; ++law) {
            dsp::panGains(0, law, l, r);
            QVERIFY2(std::abs(dsp::gainToDb(l) - centre[law]) < 0.02 && std::abs(l - r) < 1e-12, qPrintable(QString::number(dsp::gainToDb(l))));
            dsp::panGains(-1, law, l, r);
            QVERIFY(std::abs(l - 1) < 1e-12 && r < 1e-6);
            dsp::panGains(1, law, l, r);
            QVERIFY(std::abs(r - 1) < 1e-12 && l < 1e-6);
        }
        // Constant power keeps l² + r² = 1 across the sweep.
        for (double p = -1; p <= 1; p += 0.1) {
            dsp::panGains(p, 1, l, r);
            QVERIFY(std::abs(l * l + r * r - 1) < 1e-9);
        }
        // The sequence setting round-trips, and anything else stays Balance.
        SequenceSettings s = SequenceSettings::fromMap({{"panLaw", "-4.5"}});
        QCOMPARE(s.panLaw, QStringLiteral("-4.5"));
        QCOMPARE(SequenceSettings::fromMap(s.toMap()).panLaw, QStringLiteral("-4.5"));
        QCOMPARE(SequenceSettings::fromMap({{"panLaw", "-9"}}).panLaw, QStringLiteral("balance"));
    }
    void dspPiecesMeasureRight()
    {
        constexpr int rate = 48000, n = 4800; // 10 Hz bins; 3100 Hz makes 310 whole periods
        // Share of power off the harmonics of 3100 Hz: the aliases.
        auto aliasShare = [&](const std::vector<double> &x) {
            double total = 0, harmonic = 0;
            for (int k = 1; k < n / 2; ++k) {
                std::complex<double> acc;
                for (int i = 0; i < n; ++i)
                    acc += x[size_t(i)] * std::polar(1.0, -2 * M_PI * k * i / n);
                const double p = std::norm(acc);
                total += p;
                if (k % 310 == 0)
                    harmonic += p;
            }
            return (total - harmonic) / total;
        };
        std::vector<double> naive(n), blep(n), tri(n);
        dsp::BlepOscillator saw, triangle;
        for (int i = 0; i < n; ++i) {
            const double ph = std::fmod(3100.0 * i / rate, 1.0);
            naive[size_t(i)] = 2 * ph - 1;
            blep[size_t(i)] = saw.run(dsp::BlepOscillator::Saw, 3100, rate);
        }
        const double naiveDb = 10 * std::log10(aliasShare(naive)), blepDb = 10 * std::log10(aliasShare(blep));
        QVERIFY2(blepDb < naiveDb - 10, qPrintable(QStringLiteral("aliases naive %1 dB, PolyBLEP %2 dB").arg(naiveDb).arg(blepDb)));
        // The triangle settles at +-1 around zero.
        for (int i = 0; i < rate; ++i)
            triangle.run(dsp::BlepOscillator::Triangle, 440, rate);
        double lo = 1e9, hi = -1e9, mean = 0;
        for (int i = 0; i < rate / 10; ++i) {
            const double v = triangle.run(dsp::BlepOscillator::Triangle, 440, rate);
            lo = std::min(lo, v); hi = std::max(hi, v); mean += v / (rate / 10);
        }
        QVERIFY2(hi > 0.9 && hi < 1.1 && lo < -0.9 && lo > -1.1 && std::abs(mean) < 0.05,
                 qPrintable(QStringLiteral("triangle %1..%2, mean %3").arg(lo).arg(hi).arg(mean)));
        // ADSR: halfway up halfway through the attack, sustain after the decay, silent after the release.
        dsp::Adsr env;
        env.setup(10, 50, 0.5, 100, rate);
        env.gateOn();
        double v = 0;
        for (int i = 0; i < 240; ++i) v = env.run();
        QVERIFY(std::abs(v - 0.5) < 0.02);
        for (int i = 0; i < rate / 2; ++i) v = env.run();
        QVERIFY(std::abs(v - 0.5) < 1e-3 && env.stage == dsp::Adsr::Sustain);
        env.gateOff();
        for (int i = 0; i < rate; ++i) v = env.run();
        QVERIFY(v == 0 && env.stage == dsp::Adsr::Idle);
        // The fast dB conversions match the library's.
        for (double db = -239; db < 300; db += 0.37) {
            QVERIFY(std::abs(dsp::dbToGain(db) / std::pow(10.0, db / 20) - 1) < 1e-6);
            QVERIFY(std::abs(dsp::gainToDb(std::pow(10.0, db / 20)) - db) < 1e-6);
        }
        QCOMPARE(dsp::gainToDb(0), -240.0);
        QCOMPARE(dsp::dbToGain(-std::numeric_limits<double>::infinity()), 0.0);
        QVERIFY(std::isnan(dsp::gainToDb(std::nan(""))));
        // Denormals flush to zero inside the guard, and come back after it.
        {
            volatile float tiny = 1e-38f, scale = 0.001f;
            {
                const dsp::ScopedFlushDenormals flush;
                QCOMPARE(float(tiny * scale), 0.0f);
            }
            QVERIFY(float(tiny * scale) != 0.0f);
        }
        // The DC blocker takes out an offset and passes 1 kHz.
        dsp::DcBlocker dc;
        dc.setup(10, rate);
        for (int i = 0; i < rate; ++i) v = dc.run(1.0);
        QVERIFY(std::abs(v) < 1e-3);
        dc.clear();
        double peak = 0;
        for (int i = 0; i < rate; ++i) {
            const double y = dc.run(std::sin(2 * M_PI * 1000 * i / rate));
            if (i > rate / 2) peak = std::max(peak, std::abs(y));
        }
        QVERIFY(peak > 0.99 && peak < 1.01);
        // Generated tones: the envelope shapes them, and the no-alias waves are there.
        QVariantMap o{{"seconds", 1.0}, {"hz", 1000.0}, {"amplitude", 1.0}, {"attack", 100.0}, {"decay", 0.0}, {"sustain", 1.0}, {"release", 200.0}};
        const auto shaped = ClipOps::generate(QStringLiteral("tone"), o, rate);
        auto windowPeak = [&](const std::vector<float> &b, int from, int len) {
            float m = 0;
            for (int i = from; i < from + len; ++i) m = std::max(m, std::abs(b[size_t(i) * 2]));
            return m;
        };
        QVERIFY(windowPeak(shaped, 0, 480) < 0.15);
        QVERIFY(windowPeak(shaped, rate / 2, 480) > 0.98);
        QVERIFY(windowPeak(shaped, rate - 48, 48) < 0.01);
        o = {{"seconds", 0.5}, {"hz", 3100.0}, {"amplitude", 1.0}, {"wave", 5}};
        const auto bsaw = ClipOps::generate(QStringLiteral("tone"), o, rate);
        QVERIFY(bsaw.size() == size_t(rate));
        std::vector<double> gen(n);
        for (int i = 0; i < n; ++i) gen[size_t(i)] = bsaw[size_t(i) * 2];
        QVERIFY(10 * std::log10(aliasShare(gen)) < naiveDb - 10);
    }
    void generatorsAndClipOpsMeasureRight()
    {
        namespace ap = audioprocess;
        const int rate = 48000;
        auto rms = [](const ap::Buffer &b, int64_t from, int64_t to, int c) {
            double sum = 0;
            for (int64_t i = from; i < to; ++i) sum += double(b[size_t(i) * 2 + size_t(c)]) * b[size_t(i) * 2 + size_t(c)];
            return std::sqrt(sum / double(to - from));
        };
        // Bleep: the range becomes a -12 dBFS 1 kHz tone; around it, untouched.
        {
            ap::Buffer b = sine(300, 0.5, rate);
            const ap::Buffer before = b;
            ap::bleep(b, rate / 4, rate * 3 / 4, rate, 1000, -12);
            QVERIFY(std::abs(amplitudeAt(b, rate * 3 / 10, rate * 7 / 10, 1000) - std::pow(10.0, -12.0 / 20)) < 0.005);
            QVERIFY(amplitudeAt(b, rate * 3 / 10, rate * 7 / 10, 300) < 1e-3);
            for (int i = 0; i < rate / 4; ++i)
                QCOMPARE(b[size_t(i) * 2], before[size_t(i) * 2]);
        }
        // Mix Stereo Down to Mono: both sides become their average.
        {
            ap::Buffer b{0.2f, 0.6f, -0.4f, 0.0f};
            ap::toMono(b);
            QCOMPARE(b, (ap::Buffer{0.4f, 0.4f, -0.2f, -0.2f}));
        }
        // Room tone from a clip: dark noise at 0.01 RMS for a second, then
        // a loud tone; the tone made has that second's level and darkness.
        {
            ap::Buffer source(size_t(rate) * 2 * 2);
            uint32_t seed = 8;
            float z[2] = {0, 0};
            const float k = float(std::exp(-2 * M_PI * 500.0 / rate));
            for (int i = 0; i < rate * 2; ++i)
                for (int c = 0; c < 2; ++c) {
                    seed = seed * 1664525u + 1013904223u;
                    z[c] = float(int32_t(seed)) / 2147483648.0f * (1 - k) + z[c] * k;
                    source[size_t(i) * 2 + size_t(c)] = z[c];
                }
            const double raw = rms(source, 0, rate, 0);
            for (float &x : source) x *= float(0.01 / raw);
            for (int i = rate; i < rate * 2; ++i)
                for (int c = 0; c < 2; ++c)
                    source[size_t(i) * 2 + size_t(c)] += float(0.5 * std::sin(2 * M_PI * 1000 * i / rate));
            const ap::Buffer tone = ap::roomTone(source, rate, rate * 3, true, -50);
            QCOMPARE(ap::frames(tone), int64_t(rate * 3));
            QVERIFY2(std::abs(20 * std::log10(rms(tone, 0, rate * 3, 0) / rms(source, 0, rate, 0))) < 0.5, qPrintable(QString::number(rms(tone, 0, rate * 3, 0))));
            auto darkness = [&](const ap::Buffer &b, int64_t from, int64_t to) {
                double edge = 0, all = 0;
                for (int64_t i = from + 1; i < to; ++i) {
                    const double d = b[size_t(i) * 2] - b[size_t(i - 1) * 2];
                    edge += d * d;
                    all += double(b[size_t(i) * 2]) * b[size_t(i) * 2];
                }
                return 10 * std::log10(edge / all);
            };
            QVERIFY2(std::abs(darkness(tone, 0, rate * 3) - darkness(source, 0, rate)) < 3,
                     qPrintable(QString("%1 vs %2").arg(darkness(tone, 0, rate * 3)).arg(darkness(source, 0, rate))));
            // No source: soft air at the asked level.
            const ap::Buffer air = ap::roomTone({}, rate, rate * 2, false, -50);
            QVERIFY(std::abs(20 * std::log10(rms(air, 0, rate * 2, 1)) + 50) < 0.1);
        }
        // Analysis: a 1 kHz tone's brightness is 1 kHz; click tracks read
        // their tempo; the quietest second is found.
        QVERIFY(std::abs(ap::spectralCentroid(sine(1000, 0.5, rate * 2), rate) - 1000) < 30);
        QCOMPARE(ap::spectralCentroid(ap::Buffer(size_t(rate) * 2, 0.0f), rate), 0.0);
        for (double bpm : {128.0, 90.0, 174.0}) {
            const double got = ap::estimateBpm(ap::rhythm(rate, bpm, 4, 16, 1, 0.8), rate);
            QVERIFY2(std::abs(got - bpm) < 1, qPrintable(QString("%1 -> %2").arg(bpm).arg(got)));
        }
        QCOMPARE(ap::estimateBpm(sine(440, 0.5, rate * 5), rate), 0.0);
        {
            ap::Buffer b = sine(440, 0.5, rate * 4);
            for (int i = rate * 2; i < rate * 3; ++i)
                for (int c = 0; c < 2; ++c) b[size_t(i) * 2 + size_t(c)] *= 0.01f;
            QVERIFY(std::abs(ap::quietest(b, rate, 1.0) - rate * 2) <= rate / 10);
        }
        // Countdown: a 2-pop is one frame (1/24 s) of 1 kHz at -20 dBFS, then silence.
        {
            const ap::Buffer pop = ap::countdown(rate, 2, 1, 24, 1000, -20);
            QCOMPARE(ap::frames(pop), int64_t(rate * 2));
            float peak = 0, after = 0;
            for (int i = 0; i < rate * 2; ++i)
                (i < rate / 24 ? peak : after) = std::max(i < rate / 24 ? peak : after, std::abs(pop[size_t(i) * 2]));
            QVERIFY(std::abs(peak - 0.1f) < 0.002f && after == 0);
            const ap::Buffer every = ap::countdown(rate, 8, 6, 24, 1000, -20);
            QVERIFY(std::abs(every[size_t(rate * 5 + 12) * 2]) > 0);
        }
    }
    void multibandExtrasMeasureRight()
    {
        const int rate = 48000;
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        auto band2 = [&](const QVariantMap &more) {
            // (RMS detection: it reads a steady sine at its peak, without
            // the ripple a peak detector has between waveform peaks.)
            QVariantMap v{{"thresh2", -20}, {"knee", 0}, {"attack2", 1}, {"release2", 50}, {"limitBypass", 1}, {"detect", 0}};
            for (auto it = more.begin(); it != more.end(); ++it) v[it.key()] = it.value();
            return rackEffect("multiband", v);
        };
        auto gainAt = [&](const Effect &e, const std::vector<float> &in, double hz, int c = 0) {
            const int delay = audiorack::latency(e, 0, rate);
            const std::vector<float> out = runThrough(QVector<Effect>{e}, in);
            std::vector<float> a(in.size() / 2 * 2), b(in.size() / 2 * 2);
            for (size_t i = 0; i + 1 < in.size(); i += 2) { a[i] = in[i + size_t(c)]; }
            for (size_t i = 0; i + 1 < out.size(); i += 2) { b[i] = out[i + size_t(c)]; }
            return db(amplitudeAt(b, rate / 2 + delay, rate + delay, hz), amplitudeAt(a, rate / 2, rate, hz));
        };
        // (350 Hz: the middle of band 2, 120 Hz..1 kHz, where the crossovers
        // leave it whole; nearer an edge part of it is the next band's.)
        const std::vector<float> loud = sine(350, std::pow(10.0, -10.0 / 20), rate);
        // Ratio 100:1 holds a -10 dBFS tone at the -20 dB threshold; 0.5:1
        // lifts it 10 dB (upward expansion).
        QVERIFY2(std::abs(gainAt(band2({{"ratio2", 100}}), loud, 350) + 10) < 0.7, qPrintable(QString::number(gainAt(band2({{"ratio2", 100}}), loud, 350))));
        QVERIFY2(std::abs(gainAt(band2({{"ratio2", 0.5}}), loud, 350) - 10) < 0.7, qPrintable(QString::number(gainAt(band2({{"ratio2", 0.5}}), loud, 350))));
        // Auto makeup: 4:1 under -20 dB gives back half the 15 dB a full-scale
        // band would lose, so a quiet tone comes out 7.5 dB up.
        {
            const std::vector<float> quiet = sine(350, 0.01, rate);
            const double g = gainAt(band2({{"ratio2", 4}, {"autoMakeup", 1}}), quiet, 350);
            QVERIFY2(std::abs(g - 7.5) < 0.3, qPrintable(QString::number(g)));
        }
        // Stereo link: a loud left and a quiet right in the band. Unlinked,
        // the right is left alone; linked, it goes down with the left.
        {
            std::vector<float> in = loud;
            for (size_t i = 1; i < in.size(); i += 2) in[i] *= 0.01f;
            const double free = gainAt(band2({{"ratio2", 4}, {"link2", 0}}), in, 350, 1);
            const double linked = gainAt(band2({{"ratio2", 4}, {"link2", 100}}), in, 350, 1);
            QVERIFY2(std::abs(free) < 0.3 && linked < -6, qPrintable(QString("%1 / %2").arg(free).arg(linked)));
        }
        // True peak: a quarter-rate sine peaks between its samples; with
        // True Peak on, the limiter at -1 dB holds the true peak under it,
        // where sample-peak limiting lets some past.
        double tps[2] = {};
        for (int on = 0; on < 2; ++on) {
            std::vector<float> in(size_t(rate) * 2);
            for (int i = 0; i < rate; ++i)
                in[size_t(i) * 2] = in[size_t(i) * 2 + 1] = float(1.2 * std::sin(M_PI / 2 * i + M_PI / 4));
            const Effect e = rackEffect("multiband", {{"limitThresh", -1}, {"margin", 0}, {"limitAttack", 5}, {"truePeak", on}, {"bypass1", 1}, {"bypass2", 1}, {"bypass3", 1}, {"bypass4", 1}});
            const std::vector<float> out = runThrough(QVector<Effect>{e}, in);
            const std::vector<float> tail(out.begin() + rate, out.end());
            tps[on] = audioprocess::stats(tail, rate).truePeakDb;
        }
        QVERIFY2(tps[1] < -0.8 && tps[0] > tps[1] + 0.2, qPrintable(QString("true peak off %1, on %2 dBTP").arg(tps[0]).arg(tps[1])));
        // Sidechain: a loud key in band 2 turns the band down; band 3 is untouched.
        {
            std::vector<float> in = sine(350, 0.05, rate), hi = sine(3000, 0.05, rate);
            for (size_t i = 0; i < in.size(); ++i) in[i] += hi[i];
            const std::vector<float> key = sine(350, 0.8, rate);
            const Effect e = rackEffect("multiband", {{"sidechain", 1}, {"thresh2", -20}, {"ratio2", 8}, {"thresh3", -20}, {"ratio3", 8}, {"limitBypass", 1}});
            AudioFx fx;
            std::vector<float> out = in;
            for (int at = 0; at < rate; at += 1024) {
                const int n = std::min(1024, rate - at);
                fx.setSidechains({key.data() + size_t(at) * 2});
                fx.process(QVector<Effect>{e}, 0, out.data() + size_t(at) * 2, n, rate);
            }
            const double low = db(amplitudeAt(out, rate / 2, rate, 350), 0.05), high = db(amplitudeAt(out, rate / 2, rate, 3000), 0.05);
            QVERIFY2(low < -6 && std::abs(high) < 0.5, qPrintable(QString("%1 / %2").arg(low).arg(high)));
        }
    }
    void imageAndModulationMeasureRight()
    {
        // Stereo Expander: width 0 is mono; Bass Mono keeps lows centred
        // while widening the highs.
        {
            std::vector<float> in = sine(100, 0.2, 48000), hi = sine(3000, 0.2, 48000);
            for (int i = 0; i < 48000; ++i) {
                in[size_t(i) * 2] += hi[size_t(i) * 2];
                in[size_t(i) * 2 + 1] = -in[size_t(i) * 2 + 1] + hi[size_t(i) * 2]; // the 100 Hz all side
            }
            // Width 100 (and no Bass Mono) is transparent.
            const std::vector<float> same = runThrough(QVector<Effect>{rackEffect("stereo", {{"width", 100}})}, in);
            for (size_t i = 0; i < in.size(); ++i)
                QVERIFY(std::abs(same[i] - in[i]) < 1e-6f);
            const std::vector<float> mono = runThrough(QVector<Effect>{rackEffect("stereo", {{"width", 0}})}, in);
            for (int i = 24000; i < 48000; ++i)
                QVERIFY(std::abs(mono[size_t(i) * 2] - mono[size_t(i) * 2 + 1]) < 1e-4f);
            const std::vector<float> bass = runThrough(QVector<Effect>{rackEffect("stereo", {{"width", 150}, {"bassMono", 300}})}, in);
            std::vector<float> side(48000 * 2);
            for (int i = 0; i < 48000; ++i)
                side[size_t(i) * 2] = (bass[size_t(i) * 2] - bass[size_t(i) * 2 + 1]) * 0.5f;
            QVERIFY2(amplitudeAt(side, 24000, 48000, 100) < 0.01, qPrintable(QString::number(amplitudeAt(side, 24000, 48000, 100))));
        }
        // Chorus: the dry tone stays, voices spread to both sides, nothing
        // blows up with feedback; Flanger sweeps a comb (level moves).
        for (int mode : {0, 1}) {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("chorus", {{"mode", mode}, {"feedback", 80}, {"mix", 100}})}, sine(1000, 0.3, 96000));
            float peak = 0;
            for (float v : out) {
                QVERIFY(std::isfinite(v));
                peak = std::max(peak, std::abs(v));
            }
            QVERIFY2(peak > 0.1f && peak < 2.0f, qPrintable(QString::number(peak)));
            double diff = 0;
            for (int i = 48000; i < 96000; ++i)
                diff += std::abs(out[size_t(i) * 2] - out[size_t(i) * 2 + 1]);
            QVERIFY(diff / 48000 > 0.005); // the sides differ: it is wide
        }
    }
    void filtersMeasureRight()
    {
        auto near = [](double value, double wanted, double tolerance) { return std::abs(value - wanted) <= tolerance; };
        // Highpass and Lowpass slopes: an octave past the cutoff (1 kHz)
        // is down 6, 12, 18, 24, 36, 48 dB (within 1.5 dB, two octaves out
        // for the steep ones, measured per octave).
        const int slopes[6] = {6, 12, 18, 24, 36, 48};
        for (int s = 0; s < 6; ++s) {
            QVector<Effect> hp{rackEffect("highpass", {{"cutoff", 1000}, {"slope", s}})};
            // (The low pass is measured low in the band, where the bilinear
            // transform doesn't steepen it.)
            QVector<Effect> lp{rackEffect("lowpass", {{"cutoff", 250}, {"slope", s}})};
            const double hpOctave = toneThrough(hp, 125) - toneThrough(hp, 250);
            const double lpOctave = toneThrough(lp, 2000) - toneThrough(lp, 1000);
            QVERIFY2(near(hpOctave, -slopes[s], 1.5), qPrintable(QString("hp %1: %2").arg(slopes[s]).arg(hpOctave)));
            QVERIFY2(near(lpOctave, -slopes[s], 1.5), qPrintable(QString("lp %1: %2").arg(slopes[s]).arg(lpOctave)));
            QVERIFY(std::abs(toneThrough(hp, 8000)) < 0.3);
            QVERIFY(std::abs(toneThrough(lp, 30)) < 0.3);
        }
        // Resonance makes a peak at the cutoff.
        QVERIFY(toneThrough(QVector<Effect>{rackEffect("lowpass", {{"cutoff", 1000}, {"resonance", 60}})}, 1000) > 6);
        // Simple Parametric EQ: a +9 dB mid at 1 kHz; the curve agrees.
        QVector<Effect> eq{rackEffect("eq", {{"mid", 9}, {"midFrequency", 1000}, {"midQ", 2}})};
        QVERIFY(near(toneThrough(eq, 1000), 9, 0.3));
        QVERIFY(near(audiorack::response("eq", {{"mid", 9}, {"midFrequency", 1000}, {"midQ", 2}}, {1000}).value(0).toDouble(), 9, 0.1));
        // Bass and Treble: +10 dB bass lifts 40 Hz by about that, not 10 kHz.
        QVector<Effect> bt{rackEffect("bassTreble", {{"bass", 10}})};
        QVERIFY(near(toneThrough(bt, 40), 10, 1));
        QVERIFY(near(toneThrough(bt, 10000), 0, 0.5));
        QVector<Effect> linked{rackEffect("bassTreble", {{"bass", 6}, {"link", 1}, {"volume", -6}})};
        QVERIFY(near(toneThrough(linked, 15000), 0, 1));
        // Tilt: +12 tilts 50 Hz down 6 and 15 kHz up 6.
        QVector<Effect> tilt{rackEffect("tiltEq", {{"tilt", 12}})};
        QVERIFY(near(toneThrough(tilt, 30), -6, 1) && near(toneThrough(tilt, 15000), 6, 1));
        // Automating a filter across the whole range every block never blows up.
        {
            AudioFx fx;
            std::vector<float> noise(48000 * 2);
            quint32 seed = 4;
            for (float &v : noise) { seed = seed * 1664525u + 1013904223u; v = (float(seed >> 8) / float(1u << 24) - 0.5f); }
            for (int at = 0, k = 0; at < 48000; at += 256, ++k) {
                QVector<Effect> chain{rackEffect("lowpass", {{"cutoff", k % 2 ? 20 : 20000}, {"slope", 5}, {"resonance", 100}}),
                                      rackEffect("eq", {{"mid", k % 2 ? 24 : -24}, {"midFrequency", k % 2 ? 100 : 10000}, {"midQ", 10}})};
                fx.process(chain, 0, noise.data() + size_t(at) * 2, std::min(256, 48000 - at), 48000);
            }
            for (float v : noise)
                QVERIFY(std::isfinite(v) && std::abs(v) < 100);
        }
    }

    void rackDynamicsAndChannels()
    {
        // Single-band Compressor: 0.5 peak (-6 dB) at -20 threshold, 4:1,
        // comes down by 14 * 3/4 = 10.5 dB.
        QVector<Effect> single{rackEffect("singleBand", {{"threshold", -20}, {"ratio", 4}})};
        const double squeezed = toneThrough(single, 1000, 0.5);
        QVERIFY2(std::abs(squeezed + 10.5) < 1.5, qPrintable(QString::number(squeezed)));
        QVERIFY(std::abs(toneThrough(single, 1000, 0.01)) < 0.5); // under the threshold
        // A tone right at the threshold: untouched with the hard knee, down
        // by 3/4 of 24/8 = 2.25 dB in the middle of a 24 dB soft knee; the
        // RMS detector reads a sine as its peak, so the squeeze matches.
        QVERIFY(std::abs(toneThrough(single, 1000, 0.1)) < 0.5);
        const double kneed = toneThrough({rackEffect("singleBand", {{"threshold", -20}, {"ratio", 4}, {"knee", 24}})}, 1000, 0.1);
        QVERIFY2(std::abs(kneed + 2.25) < 0.75, qPrintable(QString::number(kneed)));
        const double rmsSqueezed = toneThrough({rackEffect("singleBand", {{"threshold", -20}, {"ratio", 4}, {"detector", 1}})}, 1000, 0.5);
        QVERIFY2(std::abs(rmsSqueezed + 10.5) < 1.5, qPrintable(QString::number(rmsSqueezed)));
        QVector<Effect> tube{rackEffect("tubeCompressor", {{"threshold", -30}, {"ratio", 8}})};
        QVERIFY(toneThrough(tube, 1000, 0.5) < -10);
        // Driven into the curve, a 15 kHz tone's third harmonic (45 kHz) would fold
        // back to 3 kHz; the 4x oversampled tube keeps it far down.
        {
            AudioFx fx;
            std::vector<float> hot = sine(15000, 0.9, 48000);
            const QVector<Effect> driven{rackEffect("tubeCompressor", {{"input", 6}, {"threshold", 0}, {"ratio", 1}})};
            for (int at = 0; at < 48000; at += 1024)
                fx.process(driven, 0, hot.data() + size_t(at) * 2, std::min(1024, 48000 - at), 48000);
            auto power = [&](double hz) {
                const double k = 2 * std::cos(2 * M_PI * hz / 48000);
                double s1 = 0, s2 = 0;
                for (int i = 8000; i < 48000; ++i) {
                    const double w = 0.5 - 0.5 * std::cos(2 * M_PI * (i - 8000) / 40000.0);
                    const double s0 = w * hot[size_t(i) * 2] + k * s1 - s2;
                    s2 = s1;
                    s1 = s0;
                }
                return s1 * s1 + s2 * s2 - k * s1 * s2;
            };
            const double alias = 10 * std::log10(power(3000) / power(15000));
            QVERIFY2(alias < -50, qPrintable(QString::number(alias)));
        }
        // Dynamics: the gate shuts a quiet tone, the compressor squeezes a loud one.
        QVector<Effect> gate{rackEffect("dynamics", {{"gateOn", 1}, {"gateThreshold", -30}, {"compOn", 0}})};
        QVERIFY(toneThrough(gate, 1000, 0.005) < -40);
        QVERIFY(std::abs(toneThrough(gate, 1000, 0.5)) < 0.5);
        QVector<Effect> comp{rackEffect("dynamics", {{"compThreshold", -30}, {"compRatio", 8}})};
        QVERIFY(toneThrough(comp, 1000, 0.5) < -15);
        QVector<Effect> limit{rackEffect("dynamics", {{"compOn", 0}, {"limOn", 1}, {"limThreshold", -12}})};
        QVERIFY(toneThrough(limit, 1000, 1.0) < -9);

        // Channels: a left-only signal, moved about.
        auto run = [](const QString &type, const QVariantMap &values) {
            AudioFx fx;
            QVector<Effect> chain{rackEffect(type, values)};
            std::vector<float> buffer(4800 * 2);
            for (int i = 0; i < 4800; ++i)
                buffer[size_t(i) * 2] = 0.5f;
            fx.process(chain, 0, buffer.data(), 4800, 48000);
            return std::pair<float, float>(buffer[4799 * 2], buffer[4799 * 2 + 1]);
        };
        // Obsolete Audio Effects play as their replacements.
        {
            auto noise = [](const QVector<Effect> &chain) {
                AudioFx fx;
                std::vector<float> buffer(4800 * 2);
                quint32 seed = 7;
                for (float &v : buffer)
                    v = float(int((seed = seed * 1664525u + 1013904223u) >> 16) % 2000 - 1000) / 4000.0f;
                fx.process(chain, 0, buffer.data(), 4800, 48000);
                return buffer;
            };
            QCOMPARE(noise({rackEffect("reverbLegacy", {{"size", 80}, {"absorption", 30}, {"mix", 40}})}),
                     noise({rackEffect("reverb", {{"roomSize", 80}, {"damping", 30}, {"mix", 40}})}));
            const QVariantMap squeeze{{"threshold", -30}, {"ratio", 6}, {"attack", 10}, {"release", 100}, {"makeup", 2}};
            QCOMPARE(noise({rackEffect("dynamicsLegacy", squeeze)}), noise({rackEffect("compressor", squeeze)}));
            Effect modern;
            QVERIFY(effects::modernize(rackEffect("denoiser", {{"reduction", -30}}), &modern));
            QCOMPARE(modern.type, QString("denoise"));
            QCOMPARE(modern.param("amount", 0), 75.0);
            QVERIFY(!effects::modernize(rackEffect("reverb", {}), &modern));
        }
        QCOMPARE(run("fillRight", {}), (std::pair<float, float>(0.5f, 0.5f)));
        QCOMPARE(run("fillLeft", {}), (std::pair<float, float>(0.0f, 0.0f)));
        QCOMPARE(run("audioInvert", {}), (std::pair<float, float>(-0.5f, -0.0f)));
        const auto swapped = run("audioChannelMixer", {{"ll", 0}, {"lr", 100}, {"rl", 100}, {"rr", 0}});
        QVERIFY(std::abs(swapped.first) < 1e-4 && std::abs(swapped.second - 0.5f) < 1e-4);
        const auto quieter = run("channelVolume", {{"left", -6.0206}});
        QVERIFY(std::abs(quieter.first - 0.25f) < 1e-3);
        QVERIFY(std::abs(run("channelVolume", {{"left", -20}, {"bypass", 1}}).first - 0.5f) < 1e-4);
    }

    void rackDelaysAndModulation()
    {
        // A click through a delay comes back after its time.
        auto echo = [](const Effect &effect, int frames) {
            AudioFx fx;
            QVector<Effect> chain{effect};
            std::vector<float> buffer(size_t(frames) * 2, 0.0f);
            buffer[0] = buffer[1] = 1.0f;
            for (int at = 0; at < frames; at += 512)
                fx.process(chain, 0, buffer.data() + size_t(at) * 2, std::min(512, frames - at), 48000);
            return buffer;
        };
        auto loudestAfter = [](const std::vector<float> &b, int from) {
            int at = from;
            for (int i = from; i < int(b.size() / 2); ++i)
                if (std::abs(b[size_t(i) * 2]) > std::abs(b[size_t(at) * 2]))
                    at = i;
            return at;
        };
        const std::vector<float> taps = echo(rackEffect("multitapDelay"), 48000 * 2);
        QVERIFY(std::abs(loudestAfter(taps, 100) - 24000) < 4); // Delay 1, 0.5 s, the loudest tap
        QVERIFY(std::abs(taps[size_t(48000) * 2]) > 0.01f);    // Delay 2 at 1 s
        const std::vector<float> analog = echo(rackEffect("analogDelay", {{"delay", 200}, {"mode", 2}}), 48000);
        const int repeat = loudestAfter(analog, 100);
        QVERIFY2(std::abs(repeat - 9600) < 60, qPrintable(QString::number(repeat)));

        // Phaser and Flanger comb the spectrum: some tones come through
        // much quieter than others.
        for (const QString &type : {QString("phaser"), QString("flanger")}) {
            QVector<Effect> chain{rackEffect(type, {{"rate", 0.01}, {"mix", 100}, {"depth", 0}, {"intensity", 100}})};
            double lowest = 0, highest = -100;
            for (double hz : {300.0, 700.0, 1500.0, 2200.0, 3000.0, 4500.0, 6000.0, 9000.0}) {
                const double level = toneThrough(chain, hz);
                lowest = std::min(lowest, level);
                highest = std::max(highest, level);
            }
            QVERIFY2(highest - lowest > 6, qPrintable(type + QString(" %1 %2").arg(lowest).arg(highest)));
        }
    }

    void rackReverbsAndSpecials()
    {
        // Both reverbs ring on after a click.
        for (const QString &type : {QString("convolutionReverb"), QString("surroundReverb")}) {
            AudioFx fx;
            QVector<Effect> chain{rackEffect(type)};
            std::vector<float> buffer(48000 * 2, 0.0f);
            buffer[0] = buffer[1] = 1.0f;
            for (int at = 0; at < 48000; at += 480)
                fx.process(chain, 0, buffer.data() + size_t(at) * 2, 480, 48000);
            double tail = 0;
            for (int i = 12000; i < 24000; ++i)
                tail = std::max(tail, double(std::abs(buffer[size_t(i) * 2])));
            QVERIFY2(tail > 1e-4 && tail < 1, qPrintable(type + " " + QString::number(tail)));
        }
        // Mastering's maximizer makes a quiet tone louder but holds the peak.
        QVector<Effect> master{rackEffect("mastering", {{"maximizer", 100}})};
        QVERIFY(toneThrough(master, 1000, 0.1) > 8);
        QVERIFY2(toneThrough(master, 1000, 0.9) < 1, qPrintable(QString::number(toneThrough(master, 1000, 0.9))));
        // Vocal Enhancer's high tone lifts presence over the mud.
        QVector<Effect> vocal{rackEffect("vocalEnhancer", {{"mode", 1}})};
        QVERIFY(toneThrough(vocal, 5000, 0.05) - toneThrough(vocal, 350, 0.05) > 4);
        // Guitar Suite distorts: a clean sine gains harmonics, so a notch on
        // the fundamental leaves plenty.
        QVector<Effect> guitar{rackEffect("guitarSuite", {{"amp", 0}, {"compressor", 0}, {"distortion", 80}}),
                               rackEffect("simpleNotch", {{"center", 440}, {"q", 2}})};
        QVERIFY(toneThrough(guitar, 440) > -25);
        // Adaptive Noise Reduction learns steady hiss and takes it down.
        AudioFx denoise;
        QVector<Effect> chain{rackEffect("adaptiveNoise", {{"reduce", 20}})};
        std::vector<float> hiss(48000 * 2 * 4);
        quint32 seed = 11;
        for (float &v : hiss) {
            seed = seed * 1664525u + 1013904223u;
            v = (float(seed >> 8) / float(1u << 24) - 0.5f) * 0.02f;
        }
        for (int at = 0; at < 48000 * 4; at += 1024)
            denoise.process(chain, 0, hiss.data() + size_t(at) * 2, std::min(1024, 48000 * 4 - at), 48000);
        double after = 0;
        for (size_t i = 48000 * 2 * 3; i < hiss.size(); ++i)
            after += hiss[i] * hiss[i];
        const double before = (0.02 * 0.02 / 12) * 48000 * 2;
        QVERIFY2(after < before * 0.2, qPrintable(QString("%1 %2").arg(after).arg(before)));
    }

    void binauralPlacesSources()
    {
        // Panned hard left, the left ear hears a high tone louder and sooner.
        auto ears = [](const Effect &effect, double hz) {
            AudioFx fx;
            QVector<Effect> chain{effect};
            const int frames = 24000;
            std::vector<float> buffer(size_t(frames) * 2);
            for (int i = 0; i < frames; ++i)
                buffer[size_t(i) * 2] = buffer[size_t(i) * 2 + 1] = float(0.25 * std::sin(2 * M_PI * hz * i / 48000));
            fx.process(chain, 0, buffer.data(), frames, 48000);
            double left = 0, right = 0;
            for (int i = frames / 2; i < frames; ++i) {
                left += buffer[size_t(i) * 2] * buffer[size_t(i) * 2];
                right += buffer[size_t(i) * 2 + 1] * buffer[size_t(i) * 2 + 1];
            }
            return 10 * std::log10(left / right);
        };
        const double panned = ears(rackEffect("pannerAmbisonics", {{"pan", 90}, {"spread", 0}}), 4000);
        QVERIFY2(panned > 6, qPrintable(QString::number(panned)));
        QVERIFY(ears(rackEffect("pannerAmbisonics", {{"pan", -90}, {"spread", 0}}), 4000) < -6);
        QVERIFY(std::abs(ears(rackEffect("pannerAmbisonics", {{"pan", 0}, {"spread", 0}}), 4000)) < 0.5);
        // Binauralizer turned a quarter left puts the field on the left ear.
        QVERIFY(ears(rackEffect("binauralizer", {{"pan", 90}}), 4000) > 4);
    }

    void rackEffectsStayFinite()
    {
        // Every rack effect at its defaults, every minimum and every
        // maximum: no NaNs or infinities, nothing running away.
        for (const EffectDef &def : effects::catalog()) {
            if (def.video || !audiorack::make(def.type))
                continue;
            for (int setting = 0; setting < 3; ++setting) {
                Effect e = effects::make(def.type);
                for (const ParamDef &p : def.params)
                    if (setting > 0)
                        e.params[p.key] = Param{setting == 1 ? p.min : p.max, {}};
                AudioFx fx;
                QVector<Effect> chain{e};
                std::vector<float> buffer(48000 * 2);
                quint32 seed = 3;
                for (size_t i = 0; i < buffer.size(); ++i) {
                    seed = seed * 1664525u + 1013904223u;
                    buffer[i] = float(0.5 * std::sin(2 * M_PI * 440 * double(i / 2) / 48000) + (double(seed >> 8) / (1u << 24) - 0.5) * 0.2);
                }
                for (int at = 0; at < 48000; at += 700)
                    fx.process(chain, 0, buffer.data() + size_t(at) * 2, std::min(700, 48000 - at), 48000);
                float peak = 0;
                bool finite = true;
                for (float v : buffer) {
                    finite &= std::isfinite(v);
                    peak = std::max(peak, std::abs(v));
                }
                // At every maximum the EQs stack +30 dB bands on purpose.
                QVERIFY2(finite && (setting == 2 || peak < 50), qPrintable(QString("%1 setting %2 peak %3").arg(def.type).arg(setting).arg(peak)));
            }
        }
    }

    void convolutionHasNoLatencyAndReadsFiles()
    {
        // A click through Convolution Reverb, wet only.
        auto through = [](const Effect &effect) {
            AudioFx fx;
            QVector<Effect> chain{effect};
            std::vector<float> buffer(48000 * 2, 0.0f);
            buffer[0] = buffer[1] = 1.0f;
            for (int at = 0; at < 48000; at += 333)
                fx.process(chain, 0, buffer.data() + size_t(at) * 2, std::min(333, 48000 - at), 48000);
            return buffer;
        };
        // The built-in room answers within its first reflections, well
        // before a 1024-sample block could have.
        const std::vector<float> room = through(rackEffect("convolutionReverb", {{"impulse", 0}, {"mix", 100}, {"preDelay", 0}}));
        float early = 0;
        for (int i = 0; i < 400; ++i)
            early = std::max(early, std::abs(room[size_t(i) * 2]));
        QVERIFY2(early > 1e-3f, qPrintable(QString::number(early)));

        // An impulse file with one tap 0.1 s in and one 0.5 s in: the click
        // comes back exactly there, through each of the three stages.
        QTemporaryDir dir;
        const QString path = dir.filePath("taps.wav");
        {
            const int frames = 48000;
            std::vector<qint16> pcm(size_t(frames) * 2, 0);
            pcm[size_t(30) * 2] = pcm[size_t(30) * 2 + 1] = 16000;     // the direct head
            pcm[size_t(300) * 2] = pcm[size_t(300) * 2 + 1] = 16000;   // the small partitions
            pcm[size_t(4800) * 2] = pcm[size_t(4800) * 2 + 1] = 16000; // the large ones
            pcm[size_t(24000) * 2] = pcm[size_t(24000) * 2 + 1] = 8000;
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QDataStream out(&file);
            out.setByteOrder(QDataStream::LittleEndian);
            const quint32 bytes = quint32(pcm.size() * 2);
            out.writeRawData("RIFF", 4); out << quint32(36 + bytes); out.writeRawData("WAVEfmt ", 8);
            out << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(48000 * 4) << quint16(4) << quint16(16);
            out.writeRawData("data", 4); out << bytes;
            for (qint16 v : pcm)
                out << v;
        }
        Effect custom = rackEffect("convolutionReverb", {{"impulse", 6}, {"mix", 100}, {"preDelay", 0}, {"dampHigh", 0}, {"width", 100}});
        custom.strings["impulseFile"] = path;
        const std::vector<float> taps = through(custom);
        auto loudest = [&](int from, int to) {
            int at = from;
            for (int i = from; i < to; ++i)
                if (std::abs(taps[size_t(i) * 2]) > std::abs(taps[size_t(at) * 2]))
                    at = i;
            return at;
        };
        QCOMPARE(loudest(1, 200), 30);
        QCOMPARE(loudest(200, 1000), 300);
        QCOMPARE(loudest(1000, 10000), 4800);
        QCOMPARE(loudest(10000, 48000), 24000);
        QVERIFY(std::abs(taps[size_t(4800) * 2]) > 2 * std::abs(taps[size_t(24000) * 2]) * 0.9);
    }

    void loudnessMeasuresToTheStandard()
    {
        // EBU Tech 3341: a 1 kHz stereo sine at -23 dBFS reads -23 LUFS.
        dsp::LoudnessMeter meter;
        meter.setup(48000);
        const double amplitude = std::pow(10.0, -23.0 / 20);
        std::vector<float> buffer(48000 * 2 * 20);
        for (size_t i = 0; i < buffer.size() / 2; ++i)
            buffer[i * 2] = buffer[i * 2 + 1] = float(amplitude * std::sin(2 * M_PI * 1000 * double(i) / 48000));
        meter.run(buffer.data(), int(buffer.size() / 2));
        QVERIFY2(std::abs(meter.integrated() + 23) < 0.2, qPrintable(QString::number(meter.integrated())));
        QVERIFY(std::abs(meter.momentary() + 23) < 0.2);
        QVERIFY(std::abs(meter.shortTerm() + 23) < 0.2);
        QVERIFY(meter.range() < 1);
        QVERIFY(std::abs(meter.truePeakDb() + 23) < 0.3);
        // Loudness Radar publishes through the board under its key.
        AudioFx fx;
        fx.setTag("t7");
        QVector<Effect> chain{effects::make("volume"), rackEffect("loudnessRadar")};
        fx.process(chain, 0, buffer.data(), 48000 * 5, 48000);
        const QVariantMap reading = LoudnessBoard::instance().reading("t7:1");
        QVERIFY(std::abs(reading.value("integrated").toDouble() + 23) < 0.2);
        LoudnessBoard::instance().askReset("t7:1");
        fx.process(chain, 0, buffer.data(), 4800 * 5, 48000);
        QVERIFY(LoudnessBoard::instance().reading("t7:1").value("seconds").toDouble() < 0.6);
    }

    void denoiseRemovesNoiseKeepsVoice()
    {
        // Two seconds of hiss, then two of hiss under a 1 kHz tone spoken in
        // syllables (300 ms on, 150 ms off), as a voice would.
        const int rate = 48000, frames = rate * 4;
        std::vector<float> input(size_t(frames) * 2);
        quint32 seed = 11;
        for (int i = 0; i < frames; ++i)
            for (int c = 0; c < 2; ++c) {
                seed = seed * 1664525u + 1013904223u;
                const float hiss = (float(seed >> 8) / float(1u << 24) - 0.5f) * 0.04f;
                const bool voiced = i >= rate * 2 && (i - rate * 2) % (rate * 45 / 100) < rate * 30 / 100;
                input[size_t(i) * 2 + c] = hiss + (voiced ? float(0.3 * std::sin(2 * M_PI * 1000 * i / rate)) : 0.0f);
            }
        auto run = [&](const QVariantMap &values) {
            QVector<Effect> chain{rackEffect("denoise", values)};
            AudioFx fx;
            std::vector<float> out = input;
            for (int at = 0; at < frames; at += 1024)
                fx.process(chain, 0, out.data() + size_t(at) * 2, std::min(1024, frames - at), rate);
            return out;
        };
        const std::vector<float> clean = run({{"amount", 80}});
        const int latency = 1024;
        auto power = [](const std::vector<float> &v, int from, int to) {
            double sum = 0;
            for (int i = from; i < to; ++i)
                sum += double(v[size_t(i) * 2]) * v[size_t(i) * 2];
            return sum / (to - from);
        };
        // The hiss comes down by at least 18 dB once learned (80 % = up to 24 dB).
        const double hissBefore = power(input, rate, rate * 2), hissAfter = power(clean, rate + latency, rate * 2);
        const double drop = 10 * std::log10(hissBefore / hissAfter);
        QVERIFY2(drop > 18, qPrintable(QString::number(drop)));
        // The tone keeps its level within 1 dB, in a syllable late on
        // (3.35 s to 3.65 s, trimmed for the window's edges).
        double re = 0, im = 0;
        const int from = rate * 2 + rate * 45 / 100 * 3 + rate / 20, to = from + rate * 20 / 100;
        for (int i = from; i < to; ++i) {
            const double x = clean[size_t(i + latency) * 2], ph = 2 * M_PI * 1000 * i / rate;
            re += x * std::cos(ph);
            im += x * std::sin(ph);
        }
        const double amplitude = 2 * std::hypot(re, im) / (to - from);
        QVERIFY2(std::abs(20 * std::log10(amplitude / 0.3)) < 1, qPrintable(QString::number(amplitude)));
        // Output Noise Only is exactly what was taken away.
        const std::vector<float> noise = run({{"amount", 80}, {"noiseOnly", 1}});
        double error = 0;
        for (int i = latency * 4; i < frames; ++i)
            error = std::max(error, double(std::abs(clean[size_t(i) * 2] + noise[size_t(i) * 2] - input[size_t(i - latency) * 2])));
        QVERIFY2(error < 1e-4, qPrintable(QString::number(error)));
        // Amount 0 is transparent (after the delay).
        const std::vector<float> none = run({{"amount", 0}});
        double diff = 0;
        for (int i = latency; i < frames; ++i)
            diff = std::max(diff, double(std::abs(none[size_t(i) * 2] - input[size_t(i - latency) * 2])));
        QVERIFY2(diff < 1e-4, qPrintable(QString::number(diff)));
    }

    void reverbsAndDelaysMeasureRight()
    {
        auto near = [](double value, double wanted, double tolerance) { return std::abs(value - wanted) <= tolerance; };
        const int rate = 48000;
        auto impulse = [&](int frames) {
            std::vector<float> v(size_t(frames) * 2, 0.0f);
            v[0] = v[1] = 1.0f;
            return v;
        };
        // RT60 by Schroeder backward integration: the -5 to -25 dB slope, times 3.
        auto rt60 = [&](const std::vector<float> &out) {
            const size_t n = out.size() / 2;
            std::vector<double> energy(n + 1, 0.0);
            for (size_t i = n; i-- > 0;)
                energy[i] = energy[i + 1] + double(out[i * 2]) * out[i * 2] + double(out[i * 2 + 1]) * out[i * 2 + 1];
            const double total = energy[0];
            double t5 = -1, t25 = -1;
            for (size_t i = 0; i < n; ++i) {
                const double db = 10 * std::log10(std::max(energy[i] / total, 1e-30));
                if (t5 < 0 && db <= -5) t5 = double(i) / rate;
                if (t25 < 0 && db <= -25) { t25 = double(i) / rate; break; }
            }
            return (t25 - t5) * 3;
        };
        for (double decay : {0.8, 2.0, 4.0}) {
            QVector<Effect> verb{rackEffect("reverb", {{"decay", decay}, {"mix", 100}, {"preDelay", 0}, {"damping", 0}, {"lowCut", 10}, {"highCut", 20000}})};
            std::vector<float> out = runThrough(verb, impulse(rate * 8));
            out[0] = out[1] = 0; // the dry click
            const double measured = rt60(out);
            QVERIFY2(near(measured, decay, decay * 0.25), qPrintable(QString("%1 s set, %2 s measured").arg(decay).arg(measured)));
        }
        // Audacity's Reverb: more reverberance rings longer; Wet Only has no dry.
        {
            std::vector<float> a = runThrough(QVector<Effect>{rackEffect("audacityReverb", {{"reverberance", 20}, {"wetOnly", 1}})}, impulse(rate * 6));
            std::vector<float> b = runThrough(QVector<Effect>{rackEffect("audacityReverb", {{"reverberance", 90}, {"wetOnly", 1}})}, impulse(rate * 6));
            QVERIFY(std::abs(a[0]) < 1e-3f);
            QVERIFY2(rt60(b) > rt60(a) * 2, qPrintable(QString("%1 %2").arg(rt60(a)).arg(rt60(b))));
        }
        // Freeze: once the input stops the tail holds its level.
        {
            QVector<Effect> frozen{rackEffect("reverb", {{"freeze", 1}, {"mix", 100}})};
            QVector<Effect> filling{rackEffect("reverb", {{"freeze", 0}, {"mix", 100}, {"decay", 30}})};
            AudioFx fx;
            std::vector<float> noise(size_t(rate) * 2);
            quint32 seed = 5;
            for (float &v : noise) { seed = seed * 1664525u + 1013904223u; v = (float(seed >> 8) / float(1u << 24) - 0.5f) * 0.5f; }
            fx.process(filling, 0, noise.data(), rate, rate);
            std::vector<float> silence(size_t(rate) * 2 * 3, 0.0f);
            fx.process(frozen, 0, silence.data(), rate * 3, rate);
            auto energyAt = [&](int second) {
                double e = 0;
                for (int i = second * rate; i < second * rate + rate / 2; ++i)
                    e += silence[size_t(i) * 2] * silence[size_t(i) * 2];
                return e;
            };
            QVERIFY2(energyAt(0) > 1e-3 && energyAt(2) > energyAt(0) * 0.5, qPrintable(QString("%1 %2").arg(energyAt(0)).arg(energyAt(2))));
        }
        // Echo: repeats every 0.25 s, each half the one before.
        {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("audioEcho", {{"delay", 0.25}, {"decay", 0.5}})}, impulse(rate));
            QCOMPARE(out[size_t(rate / 4) * 2], 0.5f);
            QCOMPARE(out[size_t(rate / 2) * 2], 0.25f);
            QCOMPARE(out[size_t(rate / 4 - 1) * 2], 0.0f);
        }
        // Delay: the first echo lands 250 ms later to the sample; ping-pong
        // puts the first repeat left, the second right.
        {
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("delay", {{"time", 250}, {"feedback", 50}, {"mix", 100}})}, impulse(rate));
            int loudest = 0;
            for (int i = 1; i < rate * 3 / 8; ++i)
                if (std::abs(out[size_t(i) * 2]) > std::abs(out[size_t(loudest) * 2])) loudest = i;
            QVERIFY2(std::abs(loudest - rate / 4) <= 1, qPrintable(QString::number(loudest)));
            const std::vector<float> pp = runThrough(QVector<Effect>{rackEffect("delay", {{"time", 100}, {"feedback", 80}, {"mix", 100}, {"pingPong", 1}})}, impulse(rate));
            auto around = [&](int at, int c) { float m = 0; for (int i = at - 3; i <= at + 3; ++i) m = std::max(m, std::abs(pp[size_t(i) * 2 + c])); return m; };
            QVERIFY(around(4800, 0) > 0.3f && around(4800, 1) < 0.01f);
            QVERIFY(around(9600, 1) > 0.2f && around(9600, 0) < 0.01f);
        }
    }

    void audioEffectsAreCheap()
    {
        // Every rack effect at its defaults on 4 s of 48 kHz stereo, in
        // 512-frame chunks: each must cost under 4 % of one core here, so a
        // track or two of them stays light on an old machine.
        const int rate = 48000, frames = rate * 4;
        std::vector<float> input(size_t(frames) * 2);
        quint32 seed = 9;
        for (size_t i = 0; i < input.size(); ++i) {
            seed = seed * 1664525u + 1013904223u;
            input[i] = float(0.3 * std::sin(2 * M_PI * 220 * double(i / 2) / rate) + (double(seed >> 8) / (1u << 24) - 0.5) * 0.1);
        }
        QStringList report;
        for (const EffectDef &def : effects::catalog()) {
            if (def.video || def.category.contains("Obsolete") || !audiorack::make(def.type) || def.type.startsWith("ladspa:"))
                continue;
            QVector<Effect> chain{effects::make(def.type)};
            AudioFx fx;
            std::vector<float> buffer = input;
            QElapsedTimer timer;
            timer.start();
            for (int at = 0; at < frames; at += 512)
                fx.process(chain, 0, buffer.data() + size_t(at) * 2, std::min(512, frames - at), rate);
            const double share = timer.nsecsElapsed() / 1e9 / 4.0 * 100;
            report << QString("%1 %2%").arg(def.type).arg(share, 0, 'f', 2);
            QVERIFY2(share < 4.0, qPrintable(QString("%1 costs %2 % of a core").arg(def.type).arg(share)));
        }
        qInfo().noquote() << report.join(", ");
    }

    void exciterAddsCleanHarmonics()
    {
        constexpr int n = 48000 * 2;
        auto db = [](double a, double b) { return 20 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
        Effect e = rackEffect("exciter", {{"frequency", 2000}, {"drive", 60}, {"amount", 60}, {"mode", 0}});
        const int delay = audiorack::latency(e, 0, 48000);
        QVERIFY(delay > 0);
        // Tape: odd harmonics of a 4 kHz tone, the tone itself untouched.
        auto out = runThrough(QVector<Effect>{e}, sine(4000, 0.3, n));
        QVERIFY2(std::abs(db(amplitudeAt(out, n / 2, n, 4000), 0.3)) < 0.5, qPrintable(QString::number(db(amplitudeAt(out, n / 2, n, 4000), 0.3))));
        const double third = db(amplitudeAt(out, n / 2, n, 12000), 0.3);
        QVERIFY2(third > -40 && third < -6, qPrintable(QString::number(third)));
        QVERIFY(db(amplitudeAt(out, n / 2, n, 8000), 0.3) < third - 30);
        // Tube: even ones.
        e.params["mode"] = Param{1, {}};
        out = runThrough(QVector<Effect>{e}, sine(4000, 0.3, n));
        const double second = db(amplitudeAt(out, n / 2, n, 8000), 0.3);
        QVERIFY2(second > -40, qPrintable(QString::number(second)));
        // A low tone passes untouched, aligned with the latency.
        const auto low = sine(200, 0.3, n);
        out = runThrough(QVector<Effect>{e}, low);
        double worst = 0;
        for (int i = 4800; i < n; ++i)
            worst = std::max(worst, double(std::abs(out[size_t(i) * 2] - low[size_t(i - delay) * 2])));
        QVERIFY2(worst < 0.003, qPrintable(QString::number(worst)));
        // Oversampled: 9 kHz's third (27 kHz) doesn't fold back to 21 kHz.
        e.params["mode"] = Param{0, {}};
        out = runThrough(QVector<Effect>{e}, sine(9000, 0.3, n));
        QVERIFY2(db(amplitudeAt(out, n / 2, n, 21000), 0.3) < -70, qPrintable(QString::number(db(amplitudeAt(out, n / 2, n, 21000), 0.3))));
    }

    void dopplerBendsThePitchAsItPasses()
    {
        constexpr int n = 48000 * 3;
        Effect e = rackEffect("doppler", {{"speed", 30}, {"distance", 5}, {"passAt", 1.5}});
        const auto out = runThrough(QVector<Effect>{e}, sine(1000, 0.3, n));
        auto hzAround = [&](double seconds) {
            const int from = int(seconds * 48000) - 2400, to = from + 4800;
            double first = -1, last = -1;
            int count = 0;
            for (int i = from + 1; i < to; ++i) {
                const float a = out[size_t(i - 1) * 2] + out[size_t(i - 1) * 2 + 1], b = out[size_t(i) * 2] + out[size_t(i) * 2 + 1];
                if (a < 0 && b >= 0) {
                    const double at = i - 1 + a / (a - b);
                    if (first < 0)
                        first = at;
                    else
                        ++count;
                    last = at;
                }
            }
            return count * 48000.0 / (last - first);
        };
        // Coming at 30 m/s from 15 m out (cos θ ≈ 0.95) it is heard higher,
        // c / (c - v cos θ); going away lower, c / (c + v cos θ).
        auto expect = [](double seconds, double sign) {
            const double along = 30 * std::abs(seconds - 1.5), cosine = along / std::hypot(5.0, along);
            return 1000 * 343 / (343 + sign * 30 * cosine);
        };
        const double before = hzAround(0.6), after = hzAround(2.4);
        QVERIFY2(std::abs(before - expect(0.6, -1)) < 6, qPrintable(QString::number(before)));
        QVERIFY2(std::abs(after - expect(2.4, 1)) < 6, qPrintable(QString::number(after)));
        // Louder and centred as it passes, quieter and off to one side far away.
        auto level = [&](int c, double seconds) {
            double sum = 0;
            for (int i = int(seconds * 48000) - 2400; i < int(seconds * 48000) + 2400; ++i)
                sum += out[size_t(i) * 2 + c] * out[size_t(i) * 2 + c];
            return std::sqrt(sum / 4800);
        };
        QVERIFY(level(0, 1.5) > 2 * level(0, 0.3));
        QVERIFY(level(0, 0.3) > 2 * level(1, 0.3) && level(1, 2.7) > 2 * level(0, 2.7));
        QVERIFY(std::abs(level(0, 1.5) - level(1, 1.5)) < 0.1 * level(0, 1.5));
    }

    void tapeWobblesThePitch()
    {
        constexpr int n = 48000 * 3;
        const auto in = sine(1000, 0.3, n);
        // Clean settings: just the 5 ms the rack compensates.
        Effect e = rackEffect("tape", {{"wow", 0}, {"flutter", 0}, {"drive", 0}, {"bump", 0}, {"highCut", 20000}});
        const int delay = audiorack::latency(e, 0, 48000);
        QCOMPARE(delay, 240);
        auto out = runThrough(QVector<Effect>{e}, in);
        double worst = 0;
        for (int i = 10000; i < n; ++i)
            worst = std::max(worst, double(std::abs(out[size_t(i) * 2] - in[size_t(i - delay) * 2])));
        QVERIFY2(worst < 0.01, qPrintable(QString::number(worst)));
        // Full wow: the pitch moves by under a percent, but does move; the
        // average stays put.
        auto pitchSpread = [&](const std::vector<float> &b) {
            std::vector<double> crossings;
            for (int i = 4800; i < n; ++i)
                if (b[size_t(i - 1) * 2] < 0 && b[size_t(i) * 2] >= 0)
                    crossings.push_back(i - 1 + b[size_t(i - 1) * 2] / (b[size_t(i - 1) * 2] - b[size_t(i) * 2]));
            double low = 1e9, high = 0, sum = 0;
            int count = 0;
            for (size_t j = 10; j < crossings.size(); j += 10) {
                const double hz = 10 * 48000 / (crossings[j] - crossings[j - 10]);
                low = std::min(low, hz);
                high = std::max(high, hz);
                sum += hz;
                ++count;
            }
            return std::array<double, 3>{low, high, sum / count};
        };
        e.params["wow"] = Param{100, {}};
        out = runThrough(QVector<Effect>{e}, in);
        auto spread = pitchSpread(out);
        QVERIFY2(spread[1] - spread[0] > 6 && spread[1] - spread[0] < 25, qPrintable(QString("%1..%2").arg(spread[0]).arg(spread[1])));
        QVERIFY(std::abs(spread[2] - 1000) < 1);
        // Saturation squashes a hot signal; quiet ones pass at unity.
        e = rackEffect("tape", {{"wow", 0}, {"flutter", 0}, {"drive", 100}, {"bump", 0}, {"highCut", 20000}});
        out = runThrough(QVector<Effect>{e}, sine(1000, 0.9, n));
        QVERIFY(amplitudeAt(out, n / 2, n, 1000) < 0.6);
        out = runThrough(QVector<Effect>{e}, sine(1000, 0.01, n));
        QVERIFY(std::abs(amplitudeAt(out, n / 2, n, 1000) - 0.01) < 0.0005);
        // The head bump lifts the bass, the high cut takes the top.
        e = rackEffect("tape", {{"wow", 0}, {"flutter", 0}, {"drive", 0}, {"bump", 6}, {"highCut", 5000}});
        QVERIFY(amplitudeAt(runThrough(QVector<Effect>{e}, sine(90, 0.1, n)), n / 2, n, 90) > 0.18);
        QVERIFY(amplitudeAt(runThrough(QVector<Effect>{e}, sine(12000, 0.1, n)), n / 2, n, 12000) < 0.02);
    }

    void pitchCorrectionPullsToTheScale()
    {
        constexpr int n = 48000 * 3;
        auto hzOf = [](const std::vector<float> &b, double from, double to) {
            double first = -1, last = -1;
            int count = 0;
            for (int i = int(from * 48000) + 1; i < int(to * 48000); ++i) {
                const float a = b[size_t(i - 1) * 2], c = b[size_t(i) * 2];
                if (a < 0 && c >= 0) {
                    const double at = i - 1 + a / (a - c);
                    if (first < 0)
                        first = at;
                    else
                        ++count;
                    last = at;
                }
            }
            return count * 48000.0 / (last - first);
        };
        auto corrected = [&](double hz, int scale, double amount = 100, double speed = 40) {
            Effect e = rackEffect("pitchCorrect", {{"scale", scale}, {"amount", amount}, {"speed", speed}, {"formant", 0}});
            return hzOf(runThrough(QVector<Effect>{e}, sine(hz, 0.3, n), 512), 1.5, 2.8);
        };
        QCOMPARE(audiorack::latency(rackEffect("pitchCorrect"), 0, 48000), 2048);
        // A sharp A (446 Hz, +23 cents) comes back to 440.
        double got = corrected(446, 0);
        QVERIFY2(std::abs(got - 440) < 1.5, qPrintable(QString::number(got)));
        // Flat of A♯: chromatic takes it to 466.16; C major has no A♯, so A.
        got = corrected(460, 0);
        QVERIFY2(std::abs(got - 466.16) < 1.5, qPrintable(QString::number(got)));
        got = corrected(460, 1);
        QVERIFY2(std::abs(got - 440) < 1.5, qPrintable(QString::number(got)));
        // Half the amount goes half way; none leaves it be; a hard retune
        // lands the same.
        got = corrected(446, 0, 50);
        QVERIFY2(std::abs(got - std::sqrt(440.0 * 446)) < 1, qPrintable(QString::number(got)));
        got = corrected(446, 0, 0);
        QVERIFY2(std::abs(got - 446) < 1, qPrintable(QString::number(got)));
        got = corrected(446, 0, 100, 0);
        QVERIFY2(std::abs(got - 440) < 1.5, qPrintable(QString::number(got)));
        // A low voice too (G2, 98 Hz, sung 30 cents sharp).
        got = corrected(98 * std::exp2(0.3 / 12), 0);
        QVERIFY2(std::abs(got - 98) < 0.6, qPrintable(QString::number(got)));
        // Noise isn't a note: passes without breaking up.
        std::vector<float> noise(size_t(n) * 2);
        quint32 seed = 7;
        for (float &v : noise) {
            seed = seed * 1664525u + 1013904223u;
            v = float(int(seed >> 9) - (1 << 22)) / float(1 << 22) * 0.1f;
        }
        const auto out = runThrough(QVector<Effect>{rackEffect("pitchCorrect")}, noise);
        for (float v : out)
            QVERIFY(std::isfinite(v) && std::abs(v) < 1);
    }

    void graphicEqSlidersMeanWhatTheySay()
    {
        constexpr int rate = 48000;
        auto measure = [&](const Effect &e, double hz) {
            const std::vector<float> out = runThrough(QVector<Effect>{e}, sine(hz, 0.05, rate));
            return 20 * std::log10(amplitudeAt(out, rate / 2, rate, hz) / 0.05);
        };
        for (int count : {10, 20, 30}) {
            const QString type = QString("graphicEq%1").arg(count);
            // Every slider at +6: classic bells pile up past +6 in the
            // middle; matched reads +6 at the centers.
            QVariantMap flat, zigzag;
            for (int i = 1; i <= count; ++i) {
                flat.insert(QString("band%1").arg(i), 6.0);
                zigzag.insert(QString("band%1").arg(i), i % 2 ? 6.0 : -6.0);
            }
            Effect classic = rackEffect(type, flat);
            classic.params["accuracy"] = Param{0, {}};
            const Effect matched = rackEffect(type, flat);
            QVERIFY2(measure(classic, 1000) > 7, qPrintable(type + " classic " + QString::number(measure(classic, 1000))));
            QVERIFY2(std::abs(measure(matched, 1000) - 6) < 0.3, qPrintable(type + " matched " + QString::number(measure(matched, 1000))));
            // Alternating ±6 lands each slider's own value at its center (below 16 kHz).
            const Effect zig = rackEffect(type, zigzag);
            int checked = 0;
            for (int i = 0; i < count; i += std::max(1, count / 6)) {
                const double hz = audiorack::graphicBandCenters(count)[size_t(i)];
                if (hz > 16000)
                    continue;
                const double want = (i + 1) % 2 ? 6.0 : -6.0, got = measure(zig, hz);
                QVERIFY2(std::abs(got - want) < 0.5, qPrintable(QString("%1 %2 Hz: %3").arg(type).arg(hz).arg(got)));
                ++checked;
            }
            QVERIFY(checked >= 4);
            // The editor's curve agrees with what's heard.
            QVERIFY(std::abs(audiorack::response(type, flat, {1000})[0].toDouble() - 6) < 0.3);
        }
    }

    void everyEffectTypeIsUnique()
    {
        // Two definitions under one type (the audio and video Echo were) and
        // one of them is never made: whichever comes first wins.
        QSet<QString> seen;
        QStringList twice;
        for (const EffectDef &def : effects::catalog()) {
            if (seen.contains(def.type))
                twice << def.type;
            seen.insert(def.type);
        }
        QVERIFY2(twice.isEmpty(), qPrintable(twice.join(", ")));
    }

    void audioInvertAndChannelMixerKeepTheirOwnTypes()
    {
        // The audio Invert and Channel Mixer have types of their own, so
        // they never take the video effects' definitions.
        QVERIFY(effects::find("audioInvert") && !effects::find("audioInvert")->video);
        QVERIFY(effects::find("audioChannelMixer") && !effects::find("audioChannelMixer")->video);
        QVERIFY(effects::make("audioChannelMixer").params.contains("ll"));
        QVERIFY(effects::find("invert") && effects::find("invert")->video);
        QVERIFY(effects::find("channelMixer") && effects::find("channelMixer")->video);
        // Saved under the old names on audio, they load as the audio ones;
        // video keeps its own.
        MediaPool pool;
        Timeline timeline(&pool);
        TimelineState state = timeline.state();
        int audio = -1, video = -1;
        for (int i = 0; i < state.tracks.size(); ++i)
            (state.tracks[i].video ? video : audio) = (state.tracks[i].video ? video : audio) < 0 ? i : (state.tracks[i].video ? video : audio);
        QVERIFY(audio >= 0 && video >= 0);
        Effect oldInvert;
        oldInvert.type = "invert";
        Effect oldMixer;
        oldMixer.type = "channelMixer";
        oldMixer.params["ll"] = Param{50, {}};
        state.tracks[audio].effects = {oldInvert, oldMixer};
        Clip a;
        a.id = 1; a.track = audio; a.duration = 10; a.kind = "media"; a.path = "/x.wav"; a.video = false;
        a.effects = {oldInvert};
        Clip v;
        v.id = 2; v.track = video; v.video = true; v.duration = 10; v.kind = "matte";
        Effect videoInvert = effects::make("invert");
        v.effects = {videoInvert};
        state.clips = {a, v};
        state.masterEffects["/x.wav"] = {oldMixer};
        const TimelineState loaded = TimelineState::fromJson(state.toJson());
        QCOMPARE(loaded.tracks[audio].effects[0].type, QString("audioInvert"));
        QCOMPARE(loaded.tracks[audio].effects[1].type, QString("audioChannelMixer"));
        QCOMPARE(loaded.tracks[audio].effects[1].params.value("ll").value, 50.0);
        QVERIFY(loaded.find(1) && loaded.find(2));
        auto has = [](const Clip *c, const char *type) {
            return std::any_of(c->effects.begin(), c->effects.end(), [&](const Effect &e) { return e.type == QLatin1String(type); });
        };
        QVERIFY(has(loaded.find(1), "audioInvert") && !has(loaded.find(1), "invert"));
        QVERIFY(has(loaded.find(2), "invert") && !has(loaded.find(2), "audioInvert"));
        QVERIFY(!loaded.masterEffects.value("/x.wav").isEmpty());
        QCOMPARE(loaded.masterEffects.value("/x.wav").first().type, QString("audioChannelMixer"));

        // Echo too: the audio one is its own, and an old audio "echo" (with
        // the video Echo's parameters) comes back as the audio Echo at its
        // defaults.
        QVERIFY(effects::find("audioEcho") && !effects::find("audioEcho")->video);
        QCOMPARE(effects::make("audioEcho").params.value("delay").value, 1.0);
        QVERIFY(effects::find("echo") && effects::find("echo")->video);
        TimelineState s2 = state;
        s2.clips[0].effects = {effects::make("echo")};
        s2.clips[1].effects = {effects::make("echo")};
        const TimelineState l2 = TimelineState::fromJson(s2.toJson());
        QVERIFY(has(l2.find(1), "audioEcho") && !has(l2.find(1), "echo"));
        QCOMPARE(l2.find(1)->effect("audioEcho")->params.value("decay").value, 0.5);
        QVERIFY(has(l2.find(2), "echo"));
    }

    void simpleNotchCanOutputTheNotch()
    {
        // The notch and Output Notch Only add back up to the input.
        constexpr int n = 48000;
        std::vector<float> in(size_t(n) * 2);
        quint32 seed = 3;
        for (float &v : in) {
            seed = seed * 1664525u + 1013904223u;
            v = float(int(seed >> 9) - (1 << 22)) / float(1 << 22) * 0.2f;
        }
        const auto notched = runThrough(QVector<Effect>{rackEffect("simpleNotch", {{"center", 1000}, {"q", 5}})}, in);
        const auto only = runThrough(QVector<Effect>{rackEffect("simpleNotch", {{"center", 1000}, {"q", 5}, {"notchOnly", 1}})}, in);
        double worst = 0;
        for (size_t i = 0; i < in.size(); ++i)
            worst = std::max(worst, double(std::abs(notched[i] + only[i] - in[i])));
        QVERIFY2(worst < 1e-4, qPrintable(QString::number(worst)));
        // Only the notch's frequency comes through.
        const auto tone = runThrough(QVector<Effect>{rackEffect("simpleNotch", {{"center", 1000}, {"q", 5}, {"notchOnly", 1}})}, sine(1000, 0.3, n));
        QVERIFY(std::abs(amplitudeAt(tone, n / 2, n, 1000) - 0.3) < 0.01);
        const auto away = runThrough(QVector<Effect>{rackEffect("simpleNotch", {{"center", 1000}, {"q", 5}, {"notchOnly", 1}})}, sine(4000, 0.3, n));
        QVERIFY(amplitudeAt(away, n / 2, n, 4000) < 0.03);
        QVERIFY(audiorack::response("simpleNotch", {{"center", 1000}, {"q", 5}, {"notchOnly", 1}}, {1000})[0].toDouble() > -0.1);
    }

    void parametricEqLinearPhase()
    {
        constexpr int rate = 48000, n = rate * 2;
        const QVariantMap values{{"gain3", 9}, {"q3", 2}, {"lowGain", -6}, {"hpOn", 1}, {"hpFrequency", 60}, {"hpSlope", 2}};
        Effect minimum = rackEffect("parametricEq", values), linear = minimum;
        linear.params["phase"] = Param{1, {}};
        QCOMPARE(audiorack::latency(minimum, 0, rate), 0);
        const int delay = audiorack::latency(linear, 0, rate);
        QCOMPARE(delay, 256 + 4096);
        // The same magnitudes as the minimum-phase bands.
        for (double hz : {80.0, 200.0, 1000.0, 3000.0, 10000.0}) {
            auto db = [&](const Effect &e) { return 20 * std::log10(amplitudeAt(runThrough(QVector<Effect>{e}, sine(hz, 0.1, n)), n / 2, n, hz) / 0.1); };
            QVERIFY2(std::abs(db(linear) - db(minimum)) < 0.5, qPrintable(QString("%1 Hz: %2 vs %3").arg(hz).arg(db(linear)).arg(db(minimum))));
        }
        // A click comes out symmetric about the latency: no phase shift.
        std::vector<float> click(size_t(rate) * 2, 0.0f);
        click[size_t(1000) * 2] = click[size_t(1000) * 2 + 1] = 1.0f;
        const auto out = runThrough(QVector<Effect>{linear}, click, 300);
        int peak = 0;
        for (int i = 0; i < rate; ++i)
            if (std::abs(out[size_t(i) * 2]) > std::abs(out[size_t(peak) * 2]))
                peak = i;
        QCOMPARE(peak, 1000 + delay);
        for (int k = 1; k < 2000; ++k)
            QVERIFY(std::abs(out[size_t(peak + k) * 2] - out[size_t(peak - k) * 2]) < 1e-4);
        // The editor's curve doesn't change with the phase.
        QVariantMap linearValues = values;
        linearValues.insert("phase", 1);
        QVERIFY(std::abs(audiorack::response("parametricEq", linearValues, {1000})[0].toDouble()
                         - audiorack::response("parametricEq", values, {1000})[0].toDouble()) < 1e-6);
    }

    void autoEqForSpeechCutsTheMud()
    {
        // Noise with a 7 dB bump around 250 Hz: one cut there, about 5 dB.
        constexpr int rate = 48000, n = rate * 4;
        std::vector<float> noise(size_t(n) * 2);
        quint32 seed = 5;
        for (int i = 0; i < n; ++i) {
            seed = seed * 1664525u + 1013904223u;
            noise[size_t(i) * 2] = noise[size_t(i) * 2 + 1] = float(int(seed >> 9) - (1 << 22)) / float(1 << 22) * 0.1f;
        }
        const auto flat = audioprocess::speechEqMoves(audioprocess::plotSpectrum(noise, 8192, audioprocess::WindowHann), rate);
        QVERIFY2(flat.empty(), qPrintable(QString::number(flat.size())));
        Effect bump = rackEffect("parametricEq", {{"gain1", 7}, {"frequency1", 250}, {"q1", 1.4}});
        const auto muddy = runThrough(QVector<Effect>{bump}, noise);
        const auto moves = audioprocess::speechEqMoves(audioprocess::plotSpectrum(muddy, 8192, audioprocess::WindowHann), rate);
        QCOMPARE(moves.size(), size_t(1));
        QVERIFY2(std::abs(std::log2(moves[0].hz / 250)) < 0.2, qPrintable(QString::number(moves[0].hz)));
        QVERIFY2(moves[0].db < -3 && moves[0].db >= -6, qPrintable(QString::number(moves[0].db)));
        // And a boxy one at 600 Hz too.
        Effect box = rackEffect("parametricEq", {{"gain1", 7}, {"frequency1", 200}, {"q1", 1.4}, {"gain2", 6}, {"frequency2", 600}, {"q2", 1.4}});
        const auto both = audioprocess::speechEqMoves(audioprocess::plotSpectrum(runThrough(QVector<Effect>{box}, noise), 8192, audioprocess::WindowHann), rate);
        QCOMPARE(both.size(), size_t(2));
        QVERIFY(std::abs(std::log2(both[1].hz / 600)) < 0.2);
        // On the timeline: the clip gets a Parametric Equalizer that flattens it.
        QTemporaryDir dir;
        const QString path = dir.filePath("muddy.wav");
        QVERIFY(audioprocess::writeWav(path, muddy, rate));
        MediaPool pool;
        pool.load({path}, {});
        Timeline timeline(&pool);
        ClipOps ops(&timeline, &pool);
        int clip = -1;
        for (const QVariant &id : timeline.placeMedia(path, 0))
            clip = id.toInt();
        QVERIFY(clip >= 0);
        QCOMPARE(ops.autoEqSpeech({clip}), 1);
        const Effect &eq = timeline.state().find(clip)->effects.last();
        QCOMPARE(eq.type, QString("parametricEq"));
        QVERIFY(std::abs(std::log2(eq.params.value("frequency1").value / 250)) < 0.2);
        QVERIFY(eq.params.value("gain1").value < -3);
        timeline.undo();
        QVERIFY(timeline.state().find(clip)->effects.last().type != "parametricEq");
    }

    void flangerModesAndAnalogDelayBehave()
    {
        constexpr int rate = 48000;
        std::vector<float> click(size_t(rate) * 2, 0.0f);
        click[size_t(1000) * 2] = click[size_t(1000) * 2 + 1] = 1.0f;
        // Flanger held at 1 ms (48 samples): half dry, half the delayed copy.
        auto flange = [&](double inverted, double special, double feedback) {
            return runThrough(QVector<Effect>{rackEffect("flanger", {{"initial", 1}, {"final", 1}, {"feedback", feedback}, {"mix", 100},
                                                                     {"inverted", inverted}, {"special", special}})}, click);
        };
        auto at = [&](const std::vector<float> &b, int i) { return b[size_t(1000 + i) * 2]; };
        const auto plain = flange(0, 0, 0), inverted = flange(1, 0, 0);
        QVERIFY(std::abs(at(plain, 0) - 0.5f) < 0.01f && std::abs(at(plain, 48) - 0.5f) < 0.02f);
        QVERIFY2(std::abs(at(inverted, 48) + 0.5f) < 0.02f, qPrintable(QString::number(at(inverted, 48))));
        // Feedback repeats every 48 samples; Special Effects flips them.
        const auto fed = flange(0, 0, 50), special = flange(0, 1, 50);
        QVERIFY2(std::abs(at(fed, 96) - 0.25f) < 0.02f, qPrintable(QString::number(at(fed, 96))));
        QVERIFY2(std::abs(at(special, 96) + 0.25f) < 0.02f, qPrintable(QString::number(at(special, 96))));
        // Analog Delay: past 100 % feedback the loop saturates instead of running away.
        std::vector<float> burst = sine(440, 0.5, rate * 4);
        for (size_t i = size_t(rate / 10) * 2; i < burst.size(); ++i)
            burst[i] = 0;
        for (int mode : {0, 1, 2}) {
            const auto out = runThrough(QVector<Effect>{rackEffect("analogDelay", {{"mode", mode}, {"delay", 100}, {"feedback", 180}})}, burst);
            float most = 0;
            for (float v : out)
                most = std::max(most, std::abs(v));
            QVERIFY2(std::isfinite(most) && most < 2.5f, qPrintable(QString("mode %1: %2").arg(mode).arg(most)));
            double late = 0;
            for (int i = rate * 3; i < rate * 4; ++i)
                late += out[size_t(i) * 2] * out[size_t(i) * 2];
            QVERIFY2(late > 1, qPrintable(QString("mode %1 sustains: %2").arg(mode).arg(late)));
        }
        // Trash darkens the repeats; Spread delays the right side more.
        auto repeatAt = [&](double trash, double hz) {
            const auto out = runThrough(QVector<Effect>{rackEffect("analogDelay", {{"dry", 0}, {"wet", 100}, {"delay", 200}, {"feedback", 0}, {"trash", trash}, {"mode", 2}})}, sine(hz, 0.05, rate));
            return amplitudeAt(out, rate / 2, rate, hz);
        };
        QVERIFY2(repeatAt(200, 6000) < 0.5 * repeatAt(0, 6000), qPrintable(QString("%1 vs %2").arg(repeatAt(200, 6000)).arg(repeatAt(0, 6000))));
        const auto spread = runThrough(QVector<Effect>{rackEffect("analogDelay", {{"dry", 0}, {"wet", 100}, {"delay", 100}, {"feedback", 0}, {"spread", 100}, {"mode", 2}})}, click);
        int left = 0, right = 0;
        for (int i = 0; i < rate; ++i) {
            if (std::abs(spread[size_t(i) * 2]) > std::abs(spread[size_t(left) * 2])) left = i;
            if (std::abs(spread[size_t(i) * 2 + 1]) > std::abs(spread[size_t(right) * 2 + 1])) right = i;
        }
        QVERIFY2(std::abs(left - 1000 - 4800) < 30 && std::abs(right - 1000 - 6000) < 30, qPrintable(QString("%1 %2").arg(left).arg(right)));
    }

    void audacityNamesFindTheirEffects()
    {
        // Every alias hangs off a real effect: only listed defs carry them.
        int withAliases = 0;
        for (const QVariant &v : effects::catalogForQml())
            if (!v.toMap().value("aliases").toStringList().isEmpty())
                ++withAliases;
        QVERIFY2(withAliases >= 40, qPrintable(QString::number(withAliases)));
        QVERIFY(effects::searchAliases("denoise").contains("Noise Reduction"));
        QVERIFY(effects::searchAliases("pitch").contains("Change Pitch"));
        QVERIFY(effects::searchAliases("blur").isEmpty());
    }

    // The offline effect harness: every audio effect at its defaults on a
    // 1 kHz sine, white noise, an impulse after silence and a full-scale
    // square, at 48 kHz in 512-sample chunks. Nothing may turn non-finite or
    // blow past +18 dBFS. With A1EDIT_EFFECT_REPORT set it prints each
    // effect's gain at 1 kHz, its THD and its noise gain, for listening
    // checks against Audacity's and Premiere's.
    void everyEffectSurvivesTestSignals()
    {
        constexpr int rate = 48000, n = rate, chunk = 512;
        std::vector<std::pair<QString, std::vector<float>>> tests;
        tests.push_back({"sine", sine(1000, 0.25, n)});
        std::vector<float> noise(size_t(n) * 2), impulse(size_t(n) * 2, 0.0f), square(size_t(n) * 2);
        uint32_t seed = 7;
        for (float &v : noise) {
            seed = seed * 1664525u + 1013904223u;
            v = (float(seed >> 8) / float(1 << 24) - 0.5f) * 0.2f;
        }
        impulse[size_t(n / 2) * 2] = impulse[size_t(n / 2) * 2 + 1] = 1.0f;
        for (int i = 0; i < n; ++i)
            square[size_t(i) * 2] = square[size_t(i) * 2 + 1] = (i / 24) % 2 ? 1.0f : -1.0f;
        tests.push_back({"noise", noise});
        tests.push_back({"impulse", impulse});
        tests.push_back({"square", square});
        const bool report = !qgetenv("A1EDIT_EFFECT_REPORT").isEmpty();
        QStringList wrong;
        for (const EffectDef &def : effects::catalog()) {
            if (def.video || def.type.startsWith("ladspa:"))
                continue;
            const Effect e = effects::make(def.type);
            double gainDb = 0, thd = 0, noiseDb = 0;
            for (const auto &[name, input] : tests) {
                auto node = audiorack::make(def.type);
                if (!node)
                    break;
                std::vector<float> buf = input;
                for (int at = 0; at < n; at += chunk) {
                    const int count = std::min(chunk, n - at);
                    if (node->wide()) {
                        std::vector<float> wide(size_t(count) * 6, 0.0f);
                        for (int i = 0; i < count; ++i) {
                            wide[size_t(i) * 6] = buf[size_t(at + i) * 2];
                            wide[size_t(i) * 6 + 1] = buf[size_t(at + i) * 2 + 1];
                        }
                        node->processWide(e, at / double(rate), wide.data(), count, 6, rate);
                        for (int i = 0; i < count; ++i) {
                            buf[size_t(at + i) * 2] = wide[size_t(i) * 6];
                            buf[size_t(at + i) * 2 + 1] = wide[size_t(i) * 6 + 1];
                        }
                    } else {
                        node->process(e, at / double(rate), buf.data() + size_t(at) * 2, count, rate);
                    }
                }
                float peak = 0;
                bool finite = true;
                for (float v : buf) {
                    finite = finite && std::isfinite(v);
                    peak = std::max(peak, std::abs(v));
                }
                if (!finite)
                    wrong << def.type + " (" + name + "): not finite";
                else if (peak > 8.0f)
                    wrong << QString("%1 (%2): peak %3 dBFS").arg(def.type, name).arg(20 * std::log10(peak), 0, 'f', 1);
                if (report && name == "sine") {
                    const double fundamental = amplitudeAt(buf, n / 2, n, 1000);
                    double harmonics = 0;
                    for (int h = 2; h <= 5; ++h)
                        harmonics += std::pow(amplitudeAt(buf, n / 2, n, 1000.0 * h), 2);
                    gainDb = 20 * std::log10(std::max(1e-9, fundamental / 0.25));
                    thd = fundamental > 1e-6 ? 100 * std::sqrt(harmonics) / fundamental : 0;
                }
                if (report && name == "noise") {
                    double in = 0, out = 0;
                    for (size_t i = size_t(n); i < size_t(n) * 2; ++i) {
                        in += double(input[i]) * input[i];
                        out += double(buf[i]) * buf[i];
                    }
                    noiseDb = 10 * std::log10(std::max(1e-12, out) / std::max(1e-12, in));
                }
            }
            if (report)
                qInfo().noquote() << QString("%1 | 1 kHz %2 dB | THD %3 % | noise %4 dB")
                                         .arg(def.type, -20).arg(gainDb, 6, 'f', 1).arg(thd, 6, 'f', 2).arg(noiseDb, 6, 'f', 1);
        }
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join("; ")));
    }

    void everyEffectsLatencyIsKnownToTheRack()
    {
        // What the mixer compensates (audiorack::latency, from the
        // parameters alone) is what each node says once it has run, for
        // every audio effect at its defaults, at 44.1, 48 and 96 kHz.
        QStringList wrong;
        for (const EffectDef &def : effects::catalog()) {
            if (def.video || def.category.contains("Obsolete") || def.type.startsWith("ladspa:"))
                continue;
            for (int rate : {44100, 48000, 96000}) {
                auto node = audiorack::make(def.type);
                if (!node)
                    continue;
                const Effect e = effects::make(def.type);
                std::vector<float> block(size_t(2048) * 2, 0.01f);
                if (node->wide()) {
                    std::vector<float> wide(size_t(2048) * 6, 0.01f);
                    node->processWide(e, 0, wide.data(), 2048, 6, rate);
                } else {
                    node->process(e, 0, block.data(), 2048, rate);
                }
                const int known = audiorack::latency(e, 0, rate), own = node->latency();
                if (known != own)
                    wrong << QString("%1@%2: rack %3, node %4").arg(def.type).arg(rate).arg(known).arg(own);
            }
        }
        // And the Parametric Equalizer in Linear Phase.
        for (int rate : {44100, 48000, 96000}) {
            auto node = audiorack::make("parametricEq");
            Effect e = effects::make("parametricEq");
            e.params["phase"].value = 1;
            std::vector<float> block(size_t(2048) * 2, 0.01f);
            node->process(e, 0, block.data(), 2048, rate);
            if (audiorack::latency(e, 0, rate) != node->latency())
                wrong << QString("parametricEq linear@%1: rack %2, node %3").arg(rate).arg(audiorack::latency(e, 0, rate)).arg(node->latency());
        }
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join("; ")));
    }

    void formantShifterMovesTheEnvelope()
    {
        constexpr int n = 48000 * 2;
        // A 150 Hz buzz whose harmonics peak at 750 Hz, a vowel-ish formant.
        std::vector<float> in(size_t(n) * 2);
        for (int i = 0; i < n; ++i) {
            double v = 0;
            for (int h = 1; h * 150 < 8000; ++h) {
                const double hz = h * 150.0, oct = std::log2(hz / 750);
                v += 0.05 * std::exp(-oct * oct * 4) * std::sin(2 * M_PI * hz * i / 48000);
            }
            in[size_t(i) * 2] = in[size_t(i) * 2 + 1] = float(v);
        }
        auto level = [&](const std::vector<float> &b, double hz) { return amplitudeAt(b, n / 2, n, hz); };
        Effect e = rackEffect("formantShift", {{"shift", 12}});
        QCOMPARE(audiorack::latency(e, 0, 48000), 2048);
        const auto up = runThrough(QVector<Effect>{e}, in);
        // An octave up: the peak moves to 1500 Hz and 750 Hz falls back.
        QVERIFY2(level(up, 1500) > 3 * level(up, 750), qPrintable(QString("%1 vs %2").arg(level(up, 1500)).arg(level(up, 750))));
        QVERIFY(level(in, 750) > 3 * level(in, 1500));
        // The pitch stays: no energy between the harmonics.
        QVERIFY(level(up, 1575) < 0.05 * level(up, 1500));
        // Down an octave: the peak moves to 375 Hz, so 450 Hz leads.
        e.params["shift"] = Param{-12, {}};
        const auto down = runThrough(QVector<Effect>{e}, in);
        QVERIFY2(level(down, 450) > 2 * level(down, 750) && level(down, 450) > 5 * level(down, 900), qPrintable(QString("%1 %2 %3 %4").arg(level(down, 300)).arg(level(down, 450)).arg(level(down, 750)).arg(level(down, 900))));
        // Neutral passes the signal unchanged (after the latency).
        e.params["shift"] = Param{0, {}};
        const auto same = runThrough(QVector<Effect>{e}, in);
        QVERIFY(std::abs(level(same, 750) - level(in, 750)) < 0.02 * level(in, 750));
        for (float v : up)
            QVERIFY(std::isfinite(v) && std::abs(v) < 2);
    }

    void pitchShifterMeasuresRight()
    {
        auto near = [](double value, double wanted, double tolerance) { return std::abs(value - wanted) <= tolerance; };
        const int rate = 48000;
        // The strongest frequency in [lo, hi], in 1 Hz steps.
        auto peakHz = [&](const std::vector<float> &v, double lo, double hi) {
            double best = lo, bestAmp = 0;
            for (double f = lo; f <= hi; f += 1) {
                const double a = amplitudeAt(v, rate, rate * 2, f);
                if (a > bestAmp) { bestAmp = a; best = f; }
            }
            return best;
        };
        {
            const std::vector<float> up = runThrough(QVector<Effect>{rackEffect("pitch", {{"semitones", 12}})}, sine(440, 0.3, rate * 2));
            QVERIFY2(near(peakHz(up, 850, 910), 880, 9), qPrintable(QString::number(peakHz(up, 850, 910))));
            QVERIFY2(near(amplitudeAt(up, rate, rate * 2, 880), 0.3, 0.06), qPrintable(QString::number(amplitudeAt(up, rate, rate * 2, 880))));
            QVERIFY(amplitudeAt(up, rate, rate * 2, 440) < 0.01);
            const std::vector<float> down = runThrough(QVector<Effect>{rackEffect("pitch", {{"semitones", -5}})}, sine(1000, 0.3, rate * 2));
            QVERIFY2(near(peakHz(down, 700, 800), 749.15, 8), qPrintable(QString::number(peakHz(down, 700, 800))));
        }
        // No shift: the input, 2048 samples late.
        {
            const std::vector<float> in = sine(440, 0.3, rate);
            const std::vector<float> out = runThrough(QVector<Effect>{rackEffect("pitch")}, in);
            double worst = 0;
            for (int i = 4096; i < rate; ++i)
                worst = std::max(worst, double(std::abs(out[size_t(i) * 2] - in[size_t(i - 2048) * 2])));
            QVERIFY2(worst < 1e-4, qPrintable(QString::number(worst)));
        }
        // Formants: harmonics of 100 Hz under a resonance at 1 kHz. Up an
        // octave, the strongest harmonic stays near 1 kHz with formants
        // preserved, and moves to 2 kHz without.
        {
            std::vector<float> vowel(size_t(rate) * 2 * 2, 0.0f);
            for (int h = 1; h <= 40; ++h) {
                const double f = 100.0 * h, a = 0.05 * std::exp(-std::pow((f - 1000) / 300, 2));
                for (int i = 0; i < rate * 2; ++i) {
                    const float v = float(a * std::sin(2 * M_PI * f * i / rate));
                    vowel[size_t(i) * 2] += v;
                    vowel[size_t(i) * 2 + 1] += v;
                }
            }
            auto strongest = [&](const std::vector<float> &v) {
                double best = 0, bestAmp = 0;
                for (int h = 1; h <= 20; ++h) {
                    const double a = amplitudeAt(v, rate, rate * 2, 200.0 * h);
                    if (a > bestAmp) { bestAmp = a; best = 200.0 * h; }
                }
                return best;
            };
            const double kept = strongest(runThrough(QVector<Effect>{rackEffect("pitch", {{"semitones", 12}, {"formant", 1}})}, vowel));
            const double moved = strongest(runThrough(QVector<Effect>{rackEffect("pitch", {{"semitones", 12}})}, vowel));
            QVERIFY2(near(kept, 1000, 200) && near(moved, 2000, 200), qPrintable(QString("%1 %2").arg(kept).arg(moved)));
        }
        // Every shift keeps the level (within 1 dB).
        for (double st : {7.0, 3.0, -7.0, 5.0, -12.0}) {
            const std::vector<float> o = runThrough(QVector<Effect>{rackEffect("pitch", {{"semitones", st}})}, sine(400, 0.3, rate * 2));
            const double a = amplitudeAt(o, rate, rate * 2, 400 * std::exp2(st / 12.0));
            QVERIFY2(near(20 * std::log10(a / 0.3), 0, 1), qPrintable(QString("%1: %2").arg(st).arg(a)));
        }
        // Mix 50 %: the dry and the shifted together, in step.
        {
            const std::vector<float> both = runThrough(QVector<Effect>{rackEffect("pitch", {{"semitones", 7}, {"mix", 50}})}, sine(400, 0.3, rate * 2));
            QVERIFY(near(amplitudeAt(both, rate, rate * 2, 400), 0.15, 0.03));
            QVERIFY(amplitudeAt(both, rate, rate * 2, 400 * std::exp2(7 / 12.0)) > 0.1);
        }
    }

    void reverbAndDenoise()
    {
        // Reverb: a click rings on after it.
        AudioFx reverb;
        QVector<Effect> chain{effects::make("reverb")};
        std::vector<float> buffer(48000 * 2, 0.0f);
        buffer[0] = buffer[1] = 1.0f;
        reverb.process(chain, 0, buffer.data(), 48000, 48000);
        float tail = 0;
        for (int i = 24000; i < 48000; ++i)
            tail = std::max(tail, std::abs(buffer[i * 2]));
        QVERIFY2(tail > 1e-4f, qPrintable(QString::number(tail)));

        // DeNoise: steady hiss gets quieter once the floor is learned,
        // while a loud tone passes.
        AudioFx denoise;
        QVector<Effect> clean{effects::make("denoise")};
        clean[0].params["amount"] = Param{80, {}};
        std::vector<float> hiss(48000 * 2 * 3);
        quint32 seed = 7;
        for (float &v : hiss) {
            seed = seed * 1664525u + 1013904223u;
            v = (float(seed >> 8) / float(1u << 24) - 0.5f) * 0.02f;
        }
        denoise.process(clean, 0, hiss.data(), 48000 * 3, 48000);
        double before = 0, after = 0;
        for (int i = 48000 * 2 * 2; i < 48000 * 2 * 3; ++i)
            after += hiss[i] * hiss[i];
        before = (0.02 * 0.02 / 12) * 48000 * 2; // the hiss's own energy over a second
        QVERIFY2(after < before * 0.5, qPrintable(QString("%1 %2").arg(after).arg(before)));
    }

    void copyPasteKeyframes()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const QVariantList ids = timeline.placeMedia(m_colors, 0);
        const int video = ids.first().toInt();
        QVERIFY(timeline.addEffect({video}, "bw"));
        const int index = timeline.state().find(video)->effects.size() - 1;
        QVERIFY(timeline.setAnimated(video, index, "amount", true, 2));
        QVERIFY(timeline.setParam(video, index, "amount", 20, 2));
        QVERIFY(timeline.setParam(video, index, "amount", 80, 6));
        QCOMPARE(timeline.state().find(video)->effects[index].params["amount"].keys.size(), 2);
        // Two keys four frames apart, pasted at frame 14: they land at 14 and 18.
        const QVariantList copied{QVariantMap{{"type", "bw"}, {"index", index}, {"key", "amount"}, {"offset", 0}, {"value", 20}, {"interpolation", 1}},
                                  QVariantMap{{"type", "bw"}, {"index", index}, {"key", "amount"}, {"offset", 4}, {"value", 80}, {"interpolation", 0}}};
        QVERIFY(timeline.pasteKeys(video, copied, 14));
        const Param &amount = timeline.state().find(video)->effects[index].params["amount"];
        QCOMPARE(amount.keys.size(), 4);
        QCOMPARE(amount.at(timeline.state().find(video)->sourceAt(16)), 20.0); // hold from 14
        QVERIFY(timeline.deleteKeys(video, {QVariantMap{{"index", index}, {"key", "amount"}, {"frame", 14}},
                                            QVariantMap{{"index", index}, {"key", "amount"}, {"frame", 18}}}));
        QCOMPARE(timeline.state().find(video)->effects[index].params["amount"].keys.size(), 2);
        timeline.undo();
        QCOMPARE(timeline.state().find(video)->effects[index].params["amount"].keys.size(), 4);
    }

    void maintainPitchKeepsTheTone()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // The 1 kHz tone at double speed: varispeed doubles its pitch,
        // Maintain Audio Pitch keeps it.
        const MediaInfo info = MediaInfo::probe(m_tone);
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(info, -1, -1, 0, 0, 3, false);
        int audio = 0;
        for (const int id : ids)
            if (!state.find(id)->video)
                audio = id;
        QVERIFY(audio);
        QVERIFY(state.setSpeed({audio}, 2.0, false, false));
        auto frequency = [&](const TimelineState &s) {
            Compositor compositor;
            std::vector<float> buffer(48000 / 2 * 2);
            compositor.mixAudio(s, 4800, 48000 / 2, buffer.data());
            int crossings = 0;
            for (size_t i = 2; i < buffer.size(); i += 2)
                crossings += (buffer[i - 2] < 0) != (buffer[i] < 0);
            return crossings; // per half second = Hz
        };
        const int varispeed = frequency(state);
        QVERIFY2(std::abs(varispeed - 2000) < 60, qPrintable(QString::number(varispeed)));
        state.setClipValue(audio, "maintainPitch", true);
        const int kept = frequency(state);
        QVERIFY2(std::abs(kept - 1000) < 60, qPrintable(QString::number(kept)));
        // Rendered Medium and High line the grains up with the tone, so it
        // holds a steady level where plain grains beat against each other.
        auto steadiness = [&](const TimelineState &s) {
            Compositor compositor;
            std::vector<float> buffer(48000 / 2 * 2);
            compositor.mixAudio(s, 4800, 48000 / 2, buffer.data());
            double low = 1e9, high = 0;
            for (size_t block = 0; block + 480 <= buffer.size() / 2; block += 480) {
                double sum = 0;
                for (size_t i = block; i < block + 480; ++i)
                    sum += double(buffer[i * 2]) * buffer[i * 2];
                low = std::min(low, sum);
                high = std::max(high, sum);
            }
            return std::sqrt(low / std::max(high, 1e-12));
        };
        const double legacy = steadiness(state);
        for (const int mode : {0, 1})
            for (const int quality : {1, 2}) {
                state.setClipValue(audio, "stretchQuality", quality);
                state.setClipValue(audio, "stretchMode", mode);
                const int hz = frequency(state);
                const double steady = steadiness(state);
                QVERIFY2(std::abs(hz - 1000) < 60 && steady > 0.9 && steady > legacy,
                         qPrintable(QString("quality %1 mode %2: %3 Hz, steadiness %4 (legacy %5)")
                                        .arg(quality).arg(mode).arg(hz).arg(steady).arg(legacy)));
            }
    }

    // The render bar's one-pass costs() gives what cost() gives at every
    // frame: stacked tracks, transitions, speed, effects, a disabled clip.
    void previewCostsMatchCost()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        QList<int> ids;
        for (int i = 0; i < 12; ++i)
            ids.append(state.place(info, 0, 1'000'000, i * 6, i % 3, 3, false).first());
        SequenceSet scene = single(state);
        TimelineState &s = scene.sequences[0];
        s.find(ids[1])->transIn = 4;
        s.find(ids[2])->transOut = 5;
        s.find(ids[3])->speed = 2.0;
        s.find(ids[4])->effects.append(effects::make("bw"));
        Effect blur = effects::make("blur");
        blur.params["blurriness"] = Param{20, {}};
        s.find(ids[5])->effects.append(blur);
        s.find(ids[6])->enabled = false;
        s.find(ids[7])->reverse = true;
        QVector<qint64> frames;
        for (qint64 f = 0; f <= s.duration() + 2; ++f)
            frames.append(f);
        const QVector<int> swept = PreviewCache::costs(scene, frames);
        for (int i = 0; i < frames.size(); ++i)
            QVERIFY2(swept[i] == PreviewCache::cost(scene, frames[i]),
                     qPrintable(QString("frame %1: sweep %2, cost %3").arg(frames[i]).arg(swept[i]).arg(PreviewCache::cost(scene, frames[i]))));
    }

    void renderPreviewsFollowEdits()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        Compositor::setCacheDirectory(m_media.filePath("cache"));
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const int first = state.place(info, 0, 1'000'000, 0, 0, 3, false).first();
        const int second = state.place(info, 1'000'000, 2'000'000, 10, 0, 3, false).first();
        SequenceSet scene = single(state);
        // Plain media costs nothing; an effect makes it live; a blur, heavy.
        QCOMPARE(PreviewCache::cost(scene, 5), 0);
        scene.sequences[0].find(second)->effects.append(effects::make("bw"));
        QCOMPARE(PreviewCache::cost(scene, 15), 1);
        Effect blur = effects::make("blur");
        blur.params["blurriness"] = Param{20, {}};
        scene.sequences[0].find(second)->effects.append(blur);
        QCOMPARE(PreviewCache::cost(scene, 15), 2);

        // An edit outside a stretch leaves its signature alone; inside, not.
        const QByteArray before = PreviewCache::signature(scene, 10, 20);
        SequenceSet outside = scene;
        outside.sequences[0].find(first)->effects.append(effects::make("invert"));
        QCOMPARE(PreviewCache::signature(outside, 10, 20), before);
        SequenceSet inside = scene;
        inside.sequences[0].find(second)->effects.append(effects::make("invert"));
        QVERIFY(PreviewCache::signature(inside, 10, 20) != before);

        // Render it, then the player's compositor plays the preview.
        PreviewCache *cache = PreviewCache::instance();
        cache->setScene(scene);
        QVERIFY(cache->renderBar().size() >= 1);
        QCOMPARE(cache->renderBar().last().toMap()["state"].toString(), QString("heavy"));
        QStringList messages;
        connect(cache, &PreviewCache::message, this, [&](const QString &text) { messages.append(text); });
        cache->render(0, 20);
        QTRY_VERIFY_WITH_TIMEOUT(!cache->busy(), 60'000);
        QVERIFY2(!messages.join(" ").contains("stopped"), qPrintable(messages.join(" | ")));
        QCOMPARE(cache->renderBar().last().toMap()["state"].toString(), QString("rendered"));
        QString path;
        qint64 us = 0;
        QVERIFY(cache->lookup(scene.root, 15, &path, &us));
        RenderOptions options;
        options.usePreviews = true;
        Compositor compositor(options);
        const FrameLayers layers = compositor.layers(scene, 15, 1.0);
        QCOMPARE(layers.layers.size(), 1);
        QCOMPARE(int(layers.layers[0].kind), int(Layer::Frame));
        // An edit inside puts the preview out of date.
        cache->setScene(inside);
        QVERIFY(!cache->lookup(inside.root, 15, &path, &us));
        cache->deleteAll();
    }

    // ---- Export Settings: codec, effects, captions, metadata (checked with ffprobe) ----

    void exportCodecSettingsReachTheFile()
    {
        if (m_colors.isEmpty() || QStandardPaths::findExecutable("ffprobe").isEmpty())
            QSKIP("ffmpeg isn't installed");
        auto probe = [](const QString &path, const QStringList &extra = {}) {
            QProcess process;
            process.start("ffprobe", QStringList{"-v", "error", "-print_format", "json", "-show_streams", "-show_format",
                                                 "-show_chapters"} + extra + QStringList{path});
            process.waitForFinished(30'000);
            return QJsonDocument::fromJson(process.readAllStandardOutput()).object();
        };
        auto stream = [](const QJsonObject &json, const QString &type) {
            for (const QJsonValue &s : json.value("streams").toArray())
                if (s.toObject().value("codec_type").toString() == type)
                    return s.toObject();
            return QJsonObject();
        };
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false);
        state.toggleMarker(10);
        state.setMarker(10, Marker{10, 0, "Middle", "", 0});
        QString error;
        auto run = [&](const QString &name, const QString &preset, const QVariantMap &map, qint64 to = 30) {
            const QString out = m_media.filePath(name);
            const bool ok = Exporter::run(single(state), 0, to, out, preset, [](double) { return true; }, &error, false, {}, nullptr,
                                          Exporter::Settings::fromMap(map));
            if (!ok)
                qWarning("%s: %s", qPrintable(name), qPrintable(error));
            return ok ? out : QString();
        };

        // H.264: profile, level, key frames, CBR, metadata, chapters, start timecode.
        QString out = run("cbr.mp4", "h264", {{"profile", "main"}, {"level", "4.0"}, {"keyframeDistance", 4}, {"bitrateMode", "cbr"},
                                              {"videoKbps", 900}, {"title", "Hello"}, {"author", "Me"}, {"startTimecode", "01:00:00:00"}});
        QVERIFY(!out.isEmpty());
        QJsonObject json = probe(out);
        QCOMPARE(stream(json, "video").value("profile").toString(), QString("Main"));
        QCOMPARE(stream(json, "video").value("level").toInt(), 40);
        QCOMPARE(stream(json, "video").value("color_primaries").toString(), QString("bt709"));
        QCOMPARE(json.value("format").toObject().value("tags").toObject().value("title").toString(), QString("Hello"));
        QCOMPARE(json.value("chapters").toArray().size(), 2); // the opening, then the marker
        QCOMPARE(json.value("chapters").toArray().last().toObject().value("tags").toObject().value("title").toString(), QString("Middle"));
        QVERIFY(stream(json, "data").value("tags").toObject().value("timecode").toString().startsWith("01:00:00")
                || stream(json, "video").value("tags").toObject().value("timecode").toString().startsWith("01:00:00"));
        QProcess keys;
        keys.start("ffprobe", {"-v", "error", "-select_streams", "v", "-show_entries", "frame=key_frame", "-of", "csv=p=0", out});
        keys.waitForFinished(30'000);
        // Trimmed: ffprobe ends its lines with \r\n on Windows.
        QStringList flags = QString::fromUtf8(keys.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
        for (QString &flag : flags)
            flag = flag.trimmed();
        QVERIFY2(flags.count("1") >= 7, qPrintable(QString::number(flags.count("1")))); // a key frame every 4 of 30

        // Two passes.
        QVERIFY(!run("twopass.mp4", "h264", {{"bitrateMode", "vbr2"}, {"videoKbps", 500}}).isEmpty());

        // HEVC in Rec. 2100 PQ with HDR10 metadata; the conversion needs
        // zscale, which some FFmpeg builds (Homebrew's) leave out.
        QProcess filters;
        filters.start("ffmpeg", {"-hide_banner", "-filters"});
        filters.waitForFinished(5000);
        if (filters.readAllStandardOutput().contains(" zscale ")) {
            out = run("hdr.mp4", "hevc", {{"colorSpace", "rec2100pq"}, {"hdr10", true}, {"maxCll", 800}, {"maxFall", 300}});
            QVERIFY(!out.isEmpty());
            json = probe(out, {"-show_frames", "-read_intervals", "%+#1"});
            QCOMPARE(stream(json, "video").value("pix_fmt").toString(), QString("yuv420p10le"));
            QCOMPARE(stream(json, "video").value("color_transfer").toString(), QString("smpte2084"));
            QCOMPARE(stream(json, "video").value("color_primaries").toString(), QString("bt2020"));
            const QString frames = QString::fromUtf8(QJsonDocument(json.value("frames").toArray()).toJson());
            QVERIFY2(frames.contains("Content light level metadata") && frames.contains("\"max_content\": 800"),
                     qPrintable(frames.left(400)));
        } else {
            qWarning("HDR export not checked: this ffmpeg is built without zimg (zscale)");
        }

        // ProRes 4444 keeps alpha; MPEG2 interlaced; DVD conforms its frame.
        out = run("alpha.mov", "prores", {{"profile", "4444"}, {"alpha", true}});
        QVERIFY(stream(probe(out), "video").value("pix_fmt").toString().startsWith("yuva444p"));
        out = run("fields.mpg", "mpeg2", {{"fieldOrder", "upper"}});
        QCOMPARE(stream(probe(out), "video").value("field_order").toString(), QString("tt"));
        out = run("dvd.mpg", "mpeg2_dvd", {});
        QCOMPARE(stream(probe(out), "video").value("width").toInt(), 720);
        QCOMPARE(stream(probe(out), "audio").value("codec_name").toString(), QString("ac3"));

        // Audio: codec, rate, channels; then separate streams.
        out = run("sound.mov", "prores", {{"audioCodec", "aac"}, {"sampleRate", 44100}, {"channels", 1}});
        QCOMPARE(stream(probe(out), "audio").value("codec_name").toString(), QString("aac"));
        QCOMPARE(stream(probe(out), "audio").value("sample_rate").toString(), QString("44100"));
        QCOMPARE(stream(probe(out), "audio").value("channels").toInt(), 1);
        QVERIFY(Exporter::run(single(state), 0, 30, m_media.filePath("split.mp4"), "h264", [](double) { return true; }, &error, false, {},
                              nullptr, Exporter::Settings::fromMap({{"muxer", "none"}})));
        QVERIFY(QFile::exists(m_media.filePath("split.264")) && QFile::exists(m_media.filePath("split.aac")));

        // Captions: embedded as timed text in MP4, CEA-608 in QuickTime, sidecar SCC that ffmpeg reads back.
        state.addCaption(5, 15, "Hello there");
        out = run("captions.mp4", "h264", {{"captions", "embed"}});
        QCOMPARE(stream(probe(out), "subtitle").value("codec_name").toString(), QString("mov_text"));
        out = run("captions.mov", "prores_lt", {{"captions", "embed"}});
        QCOMPARE(stream(probe(out), "subtitle").value("codec_name").toString(), QString("eia_608"));
        out = run("side.mp4", "h264", {{"captions", "sidecar"}, {"captionFormat", "scc"}});
        QProcess decode;
        decode.start("ffmpeg", {"-v", "error", "-i", m_media.filePath("side.scc"), "-f", "srt", "-"});
        decode.waitForFinished(30'000);
        QVERIFY(QString::fromUtf8(decode.readAllStandardOutput()).contains("Hello there"));

        // Time Tuner shortens by up to 10%; VR is marked spherical.
        out = run("tuned.mp4", "h264", {{"tuneSeconds", 2.8}});
        QVERIFY(std::abs(json.isEmpty() ? 0 : probe(out).value("format").toObject().value("duration").toString().toDouble() - 2.8) < 0.15);
        out = run("vr.mp4", "h264", {{"vr", true}, {"vrLayout", "overUnder"}});
        QVERIFY(QString::fromUtf8(QJsonDocument(probe(out)).toJson()).contains("Spherical"));

        // More formats.
        QVERIFY(!run("x.aif", "aiff", {}).isEmpty());
        QVERIFY(!run("x.wmv", "wmv", {}).isEmpty());
        QVERIFY(!run("x.mxf", "mxf_dnxhr", {{"width", 1280}, {"height", 720}}, 10).isEmpty());
        QVERIFY(!run("t.tif", "tiff", {}, 3).isEmpty());
        QCOMPARE(QDir(m_media.filePath("t")).entryList({"*.tif"}).size(), 3);
        QVERIFY(!run("e.exr", "exr", {}, 2).isEmpty());
        QCOMPARE(QDir(m_media.filePath("e")).entryList({"*.exr"}).size(), 2);
    }

    void exportFramingOverlaysAndLoudness()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false); // 64 × 48 red
        QString error;
        auto frame = [&](const QString &name, const QVariantMap &map) {
            const QString out = m_media.filePath(name);
            if (!Exporter::run(single(state), 0, 5, out, "png", [](double) { return true; }, &error, false, {}, nullptr,
                               Exporter::Settings::fromMap(map)))
                return QImage();
            return QImage(QDir(m_media.filePath(QFileInfo(name).completeBaseName())).filePath(QFileInfo(name).completeBaseName() + "_00001.png"));
        };
        // Fit letterboxes, Fill crops, Stretch fills.
        QImage image = frame("fit.png", {{"width", 128}, {"height", 48}});
        QVERIFY(QColor(image.pixel(2, 24)).value() < 30 && QColor(image.pixel(64, 24)).red() > 200);
        image = frame("fill.png", {{"width", 128}, {"height", 48}, {"scaling", "fill"}});
        QVERIFY(QColor(image.pixel(2, 24)).red() > 200);
        image = frame("stretch.png", {{"width", 128}, {"height", 48}, {"scaling", "stretch"}});
        QVERIFY(QColor(image.pixel(2, 24)).red() > 200);
        // Cropping the left half leaves black there... and scales the rest to fit.
        image = frame("crop.png", {{"cropLeft", 32}});
        QVERIFY(QColor(image.pixel(2, 24)).value() < 30);
        QVERIFY(QColor(image.pixel(32, 24)).red() > 200);
        // A timecode overlay puts a dark plate with white text in the corner.
        image = frame("tc.png", {{"width", 320}, {"height", 240}, {"timecodeOverlay", true}, {"timecodeSize", 10}});
        int white = 0;
        for (int y = 180; y < 240; ++y)
            for (int x = 0; x < 160; ++x)
                white += QColor(image.pixel(x, y)).lightness() > 200;
        QVERIFY2(white > 20, qPrintable(QString::number(white)));
        // A limiter keeps full red inside the legal range.
        image = frame("limited.png", {{"videoLimiter", true}});
        QVERIFY(QColor(image.pixel(32, 24)).red() <= 236);
        // Max depth renders through 16 bits a channel.
        image = frame("deep.png", {{"maxDepth", true}});
        QVERIFY(QColor(image.pixel(32, 24)).red() > 200);

        // Loudness Normalization lands the mix on the target.
        Exporter::Settings loud;
        loud.loudness = true;
        loud.loudnessTarget = -16;
        const QString out = m_media.filePath("loud.wav");
        QVERIFY2(Exporter::run(single(state), 0, 30, out, "wav", [](double) { return true; }, &error, false, {}, nullptr, loud), qPrintable(error));
        QProcess measure;
        measure.start("ffmpeg", {"-hide_banner", "-nostats", "-i", out, "-af", "ebur128", "-f", "null", "-"});
        measure.waitForFinished(30'000);
        const QString log = QString::fromUtf8(measure.readAllStandardError());
        const QRegularExpressionMatch m = QRegularExpression("I:\\s+(-?[0-9.]+) LUFS\\s+Threshold").match(log, log.lastIndexOf("Summary"));
        QVERIFY2(m.hasMatch() && std::abs(m.captured(1).toDouble() + 16) < 1.5, qPrintable(m.captured(1)));
    }

    void exportPresetsQueueAndCaptionFormats()
    {
        // Settings survive a round trip through a preset.
        QStandardPaths::setTestModeEnabled(true);
        QDir(Exporter::presetFolder()).removeRecursively();
        Exporter exporter;
        QVERIFY(exporter.savePreset("Web 720", "h264", {{"width", 1280}, {"height", 720}, {"bitrateMode", "vbr2"}, {"videoKbps", 4000}}));
        QCOMPARE(exporter.userPresets().size(), 1);
        const QVariantMap saved = exporter.userPresets().first().toMap();
        QCOMPARE(saved.value("presetId").toString(), QString("h264"));
        QCOMPARE(saved.value("settings").toMap().value("bitrateMode").toString(), QString("vbr2"));
        QVERIFY(exporter.exportPreset("Web 720", QDir::temp().filePath("a1edit-preset.json")));
        QVERIFY(exporter.deletePreset("Web 720"));
        QCOMPARE(exporter.importPreset(QDir::temp().filePath("a1edit-preset.json")), QString("Web 720"));
        QCOMPARE(exporter.userPresets().size(), 1);
        QDir(Exporter::presetFolder()).removeRecursively();
        QFile::remove(QDir::temp().filePath("a1edit-preset.json"));

        // The queue holds exports until it's started.
        exporter.setScene(single(TimelineState::makeDefault()));
        exporter.enqueue("/tmp/a.mp4", "h264", false, {}, "A");
        exporter.enqueue("/tmp/b.mp4", "h264", false, {}, "B");
        QCOMPARE(exporter.queue().size(), 2);
        exporter.removeFromQueue(0);
        QCOMPARE(exporter.queue().first().toMap().value("name").toString(), QString("B"));

        // Custom range.
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 10), -1, -1, 0, 0, 3, false);
        qint64 from = 0, to = 0;
        Exporter::range(state, false, {{"rangeIn", 30}, {"rangeOut", 90}}, &from, &to);
        QCOMPARE(from, 30);
        QCOMPARE(to, 90);

        // CEA-608: odd parity, 32-column lines, the control codes SCC players expect.
        QCOMPARE(captionexport::parity(0x14), quint8(0x94));
        QCOMPARE(captionexport::parity(0x20), quint8(0x20));
        QCOMPARE(captionexport::wrap608("one two three four five six seven eight nine ten eleven").size(), 2);
        const QByteArray scc = captionexport::write("scc", {{1.0, 2.5, "Hi"}}, 29.97, true);
        QVERIFY(scc.startsWith("Scenarist_SCC V1.0"));
        QVERIFY(scc.contains("9420 9420 94ae 94ae") && scc.contains("942f 942f") && scc.contains("942c 942c"));
        QVERIFY(scc.contains("c8e9")); // "Hi" with parity
        // EBU STL: a 1024-byte header and a 128-byte block per caption.
        const QByteArray stl = captionexport::write("stl", {{1.0, 2.0, "One"}, {3.0, 4.0, "Two"}}, 25, false, "Title");
        QCOMPARE(stl.size(), 1024 + 2 * 128);
        QCOMPARE(stl.mid(3, 8), QByteArray("STL25.01"));
        QCOMPARE(stl.mid(1024 + 16, 3), QByteArray("One"));
        QCOMPARE(int(stl[1024 + 5 + 2]), 1); // starts at 00:00:01:00
        // Timed Text and WebVTT.
        const QByteArray ttml = captionexport::write("xml", {{1.5, 2.0, "A & B"}}, 25, false);
        QVERIFY(ttml.contains("begin=\"00:00:01.500\"") && ttml.contains("A &amp; B"));
        QVERIFY(captionexport::write("vtt", {{1.5, 2.0, "x"}}, 25, false).startsWith("WEBVTT"));
        // MacCaption: a CDP a frame, at the rate asked for.
        const QByteArray mcc = captionexport::write("mcc", {{0.5, 1.0, "Hi"}}, 25, false);
        QVERIFY(mcc.contains("Time Code Rate=25\n"));
        QVERIFY(QRegularExpression("\n00:00:00:00\t6101[0-9A-F]{2}9669").match(QString::fromLatin1(mcc)).hasMatch());
    }

    void exportEveryFormat()
    {
        if (m_colors.isEmpty() || QStandardPaths::findExecutable("ffprobe").isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Every format the Format menu offers writes what it says (ffprobe's codec name).
        const QHash<QString, QString> codecs{
            {"h264", "h264"}, {"hevc", "hevc"}, {"av1", "av1"}, {"vp9", "vp9"}, {"gif", "gif"}, {"prores", "prores"},
            {"prores_lt", "prores"}, {"prores_4444", "prores"}, {"dnxhr", "dnxhd"}, {"cineform", "cfhd"}, {"qt_animation", "qtrle"},
            {"qt_png", "png"}, {"mxf_xdcam", "mpeg2video"}, {"mxf_dnxhr", "dnxhd"}, {"mxf_prores", "prores"}, {"mxf_jpeg2000", "jpeg2000"}, {"mxf_rewrap", ""},
            {"h264_bluray", "h264"}, {"mpeg2_bluray", "mpeg2video"}, {"mpeg2_dvd", "mpeg2video"}, {"mpeg2", "mpeg2video"},
            {"mpeg4", "mpeg4"}, {"wmv", "wmv2"}, {"png", "png"}, {"jpeg", "mjpeg"}, {"tiff", "tiff"}, {"targa", "targa"},
            {"bmp", "bmp"}, {"dpx", "dpx"}, {"exr", "exr"}, {"p2", "h264"}, {"wav", "pcm_"}, {"aiff", "pcm_"}, {"mp3", "mp3"}, {"aac", "aac"}};
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false);
        int tried = 0;
        for (const Exporter::Preset &preset : Exporter::availablePresets()) {
            if (preset.hardware)
                continue;
            QVERIFY2(codecs.contains(preset.id), qPrintable(preset.id));
            const QString out = m_media.filePath("every-" + preset.id + "." + preset.extension);
            QString error;
            // DNxHR needs a real frame size, SVT-AV1 at least 64 lines.
            const bool dnx = preset.id == "dnxhr" || preset.id == "mxf_dnxhr" || preset.id == "mxf_rewrap";
            const QVariantMap map{{"width", dnx ? 1280 : 128}, {"height", dnx ? 720 : 96}};
            QVERIFY2(Exporter::run(single(state), 0, 6, out, preset.id, [](double) { return true; }, &error, false, {}, nullptr,
                                   Exporter::Settings::fromMap(map)),
                     qPrintable(preset.id + ": " + error));
            QString file = out;
            if (preset.id == "p2")
                file = QDir(m_media.filePath("every-p2/CONTENTS/VIDEO")).filePath(QDir(m_media.filePath("every-p2/CONTENTS/VIDEO")).entryList(QDir::Files).value(0));
            if (preset.kind == "image") {
                const QString folder = m_media.filePath("every-" + preset.id);
                QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 6);
                file = QDir(folder).filePath(QDir(folder).entryList(QDir::Files).first());
            }
            QProcess probe;
            probe.start("ffprobe", {"-v", "error", "-select_streams", preset.kind == "audio" ? "a:0" : "v:0", "-show_entries", "stream=codec_name", "-of", "csv=p=0", file});
            probe.waitForFinished(30'000);
            const QStringList names = QString::fromUtf8(probe.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
            QVERIFY2(!names.isEmpty() && names.first().trimmed().startsWith(codecs.value(preset.id)),
                     qPrintable(preset.id + ": " + names.join(',')));
            ++tried;
        }
        QVERIFY(tried >= 30);

        // Export Frame writes one still in each still format.
        Exporter exporter;
        exporter.setScene(single(state));
        for (const QString &id : QStringList{"bmp", "dpx", "jpeg", "exr", "png", "targa", "tiff"}) {
            const QString out = m_media.filePath("still-" + id + "." + exporter.extensionFor(id));
            QVERIFY2(exporter.exportFrame(3, out, id), qPrintable(id));
            QProcess probe;
            probe.start("ffprobe", {"-v", "error", "-show_entries", "stream=codec_name,width", "-of", "csv=p=0", out});
            probe.waitForFinished(30'000);
            QCOMPARE(QString::fromUtf8(probe.readAllStandardOutput()).trimmed(), codecs.value(id) + "," + QString::number(info.width));
        }
        QVERIFY(!exporter.exportFrame(3, m_media.filePath("x.mp4"), "h264"));
    }

    void exportP2Card()
    {
        if (m_colors.isEmpty() || QStandardPaths::findExecutable("ffprobe").isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A P2 card: AVC-Intra 100 1080i, a mono MXF per channel, the clip XML.
        TimelineState state = TimelineState::makeDefault();
        state.place(MediaInfo::probe(m_colors), -1, -1, 0, 0, 3, false);
        state.fpsNum = 25; // after the first clip, which sets the sequence's rate
        state.fpsDen = 1;
        QString error;
        QVERIFY2(Exporter::run(single(state), 0, 10, m_media.filePath("card.mxf"), "p2", [](double) { return true; }, &error, false, {},
                               nullptr, Exporter::Settings::fromMap({{"startTimecode", "01:00:00:00"}})),
                 qPrintable(error));
        const QString root = m_media.filePath("card/CONTENTS");
        const QStringList clips = QDir(root + "/CLIP").entryList({"*.XML"});
        QCOMPARE(clips.size(), 1);
        const QString name = QFileInfo(clips.first()).completeBaseName();
        QVERIFY(QRegularExpression("^0001[A-Z]{2}$").match(name).hasMatch());
        auto probe = [](const QString &path) {
            QProcess process;
            process.start("ffprobe", {"-v", "error", "-show_entries", "stream=codec_name,profile,width,height,field_order,channels,sample_rate",
                                      "-of", "json", path});
            process.waitForFinished(30'000);
            return QJsonDocument::fromJson(process.readAllStandardOutput()).object().value("streams").toArray().first().toObject();
        };
        const QJsonObject video = probe(root + "/VIDEO/" + name + ".MXF");
        QCOMPARE(video.value("profile").toString(), QString("High 4:2:2 Intra"));
        QCOMPARE(video.value("width").toInt(), 1920);
        QCOMPARE(video.value("field_order").toString(), QString("tt"));
        for (int c = 0; c < 2; ++c) {
            const QJsonObject audio = probe(root + QString("/AUDIO/%1%2.MXF").arg(name).arg(c, 2, 10, QChar('0')));
            QCOMPARE(audio.value("channels").toInt(), 1);
            QCOMPARE(audio.value("sample_rate").toString(), QString("48000"));
        }
        QVERIFY(QFile::exists(root + "/ICON/" + name + ".BMP"));
        QFile xml(root + "/CLIP/" + clips.first());
        QVERIFY(xml.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(xml.readAll());
        QVERIFY(text.contains("<Duration>10</Duration>") && text.contains("<EditUnit>1/25</EditUnit>"));
        QVERIFY(text.contains("AVC-I_1080/50i") && text.contains("<StartTimecode>01:00:00:00</StartTimecode>"));
        // The essence offsets point at the MXF essence element keys.
        const p2::Range range = p2::essenceRange(root + "/VIDEO/" + name + ".MXF");
        QVERIFY(range.offset > 0 && range.size > 0 && text.contains(QString("<StartByteOffset>%1<").arg(range.offset)));
        QFile mxf(root + "/VIDEO/" + name + ".MXF");
        QVERIFY(mxf.open(QIODevice::ReadOnly) && mxf.seek(range.offset));
        QVERIFY(mxf.read(12) == QByteArray::fromHex("060e2b34010201010d010301"));
    }

    void exportToFtp()
    {
#ifndef Q_OS_UNIX
        QSKIP("the test's FTP server is POSIX");
#else
        if (m_colors.isEmpty() || QStandardPaths::findExecutable("curl").isEmpty())
            QSKIP("ffmpeg or curl isn't installed");
        // Destinations > FTP: the export, then its upload into folders the
        // server didn't have, with a login whose password needs quoting.
        TinyFtp server;
        TimelineState state = TimelineState::makeDefault();
        state.place(MediaInfo::probe(m_colors), -1, -1, 0, 0, 3, false);
        const QString out = m_media.filePath("ftp-out.mp4");
        QString error;
        const QVariantMap ftp{{"ftp", true}, {"ftpServer", "ftp://127.0.0.1"}, {"ftpPort", server.port()},
                              {"ftpDirectory", "deliveries/day 1"}, {"ftpUser", "editor"}, {"ftpPassword", "pa\"ss\\word"},
                              {"ftpRetries", 0}};
        QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, false, {}, nullptr,
                               Exporter::Settings::fromMap(ftp)),
                 qPrintable(error));
        QFile local(out);
        QVERIFY(local.open(QIODevice::ReadOnly));
        const QMap<QString, QByteArray> files = server.files();
        QCOMPARE(files.keys(), QStringList({"/deliveries/day 1/ftp-out.mp4"}));
        QVERIFY(files.first() == local.readAll());
        QCOMPARE(server.login(), QString("editor:pa\"ss\\word"));
        // A folder export (a P2 card) goes up whole, paths kept.
        QDir(m_media.filePath("ftpcard/CONTENTS/CLIP")).mkpath(".");
        QFile clip(m_media.filePath("ftpcard/CONTENTS/CLIP/0001AB.XML"));
        QVERIFY(clip.open(QIODevice::WriteOnly) && clip.write("<P2Main/>") > 0);
        clip.close();
        QVERIFY2(Exporter::ftpUpload(m_media.filePath("ftpcard.mxf"), Exporter::Settings::fromMap(ftp), {}, &error), qPrintable(error));
        QCOMPARE(server.files().value("/deliveries/day 1/ftpcard/CONTENTS/CLIP/0001AB.XML"), QByteArray("<P2Main/>"));
        // No server there: the export stands, the upload says why it failed.
        QVariantMap nowhere = ftp;
        nowhere["ftpPort"] = 1;
        QVERIFY(!Exporter::ftpUpload(out, Exporter::Settings::fromMap(nowhere), {}, &error));
        QVERIFY2(error.contains("FTP upload"), qPrintable(error));
        QVERIFY(QFile::exists(out));
#endif
    }

    void p2ClipXmlTimecode()
    {
        // NTSC rates flag drop-frame on FrameRate, as P2 cameras write it and
        // Adobe's P2 reader expects; the timecode itself keeps colons.
        p2::Clip clip;
        clip.name = "0001AB";
        clip.frames = 29;
        clip.startTimecode = "01:00:00;00";
        const QString drop = QString::fromUtf8(p2::clipXml(m_media.path(), clip, 2));
        QVERIFY(drop.contains("<Duration>29</Duration>") && drop.contains("<EditUnit>1001/30000</EditUnit>"));
        QVERIFY(drop.contains("<FrameRate DropFrameFlag=\"true\">59.94i</FrameRate>"));
        QVERIFY(drop.contains("<StartTimecode>01:00:00:00</StartTimecode>"));
        clip.startTimecode = "01:00:00:00";
        QVERIFY(QString::fromUtf8(p2::clipXml(m_media.path(), clip, 2)).contains("<FrameRate DropFrameFlag=\"false\">59.94i</FrameRate>"));
        clip.fpsNum = 25;
        clip.fpsDen = 1;
        QVERIFY(QString::fromUtf8(p2::clipXml(m_media.path(), clip, 2)).contains("<FrameRate>50i</FrameRate>"));
    }

    void avidLogExchange()
    {
        // One row per source with its tracks and the part the sequence plays.
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("/nonexistent/interview.mov", 10), 2'000'000, 5'000'000, 0, 0, 3, false);
        state.place(fakeMedia("/nonexistent/music.wav", 20, false, true), 1'000'000, 3'000'000, 90, -1, 4, false);
        state.place(fakeMedia("/nonexistent/interview.mov", 10), 7'000'000, 8'000'000, 150, 0, 3, false);
        const QStringList lines = avidexport::ale(state).split('\n');
        QCOMPARE(lines.mid(0, 5), QStringList({"Heading", "FIELD_DELIM\tTABS", "VIDEO_FORMAT\t1080", "AUDIO_FORMAT\t48khz", "FPS\t30"}));
        const int data = lines.indexOf("Data");
        QVERIFY(data > 0);
        const QStringList columns = lines[lines.indexOf("Column") + 1].split('\t');
        QCOMPARE(columns.mid(0, 7), QStringList({"Name", "Tracks", "Start", "End", "Duration", "Mark IN", "Mark OUT"}));
        const QStringList interview = lines[data + 1].split('\t'), music = lines[data + 2].split('\t');
        QCOMPARE(interview.size(), columns.size());
        QCOMPARE(interview[0], QString("interview"));
        QCOMPARE(interview[1], QString("VA1A2"));
        QCOMPARE(interview[3], QString("00:00:10:00"));
        QCOMPARE(interview[5], QString("00:00:02:00"));
        QCOMPARE(interview[6], QString("00:00:08:00"));
        QCOMPARE(music[1], QString("A1A2"));
        QCOMPARE(music[5], QString("00:00:01:00"));
        QCOMPARE(music[6], QString("00:00:03:00"));
    }

    void avidAaf()
    {
        // Two shots on V1 with a 20-frame dissolve between them, and their sound.
        TimelineState state = TimelineState::makeDefault();
        state.fpsNum = 25;
        state.place(fakeMedia("/nonexistent/a.mov", 10), 1'000'000, 5'000'000, 0, 0, 3, false);
        state.place(fakeMedia("/nonexistent/b.mov", 10), 2'000'000, 6'000'000, 100, 0, 3, false);
        for (Clip &clip : state.clips)
            if (clip.video && clip.start == 100)
                clip.transIn = 20;
        state.toggleMarker(30);
        state.setMarker(30, Marker{30, 0, "Intro", "check the mix", 0});
        const QByteArray file = avidexport::aaf("Cut", state);

        // A compound file: read its directory back and every stream by path.
        QCOMPARE(file.left(8), QByteArray::fromHex("d0cf11e0a1b11ae1"));
        QCOMPARE(file.mid(8, 16), QByteArray::fromHex("0102010d00020000060e2b3403020101")); // AAF 4K signature
        auto u32 = [&](qint64 at) { return qFromLittleEndian<quint32>(file.constData() + at); };
        const int sector = 1 << qFromLittleEndian<quint16>(file.constData() + 30);
        QCOMPARE(sector, 4096);
        QVector<quint32> fat;
        for (int i = 0; i < 109 && u32(76 + i * 4) != 0xFFFFFFFF; ++i)
            for (int e = 0; e < sector / 4; ++e)
                fat.append(u32((u32(76 + i * 4) + 1) * qint64(sector) + e * 4));
        auto chain = [&](quint32 start, const QVector<quint32> &table, int size, auto read) {
            QByteArray out;
            for (quint32 s = start; s < 0xFFFFFFF0 && out.size() < 64 * 1024 * 1024; s = table.value(s, 0xFFFFFFFE))
                out += read(s, size);
            return out;
        };
        auto bigSector = [&](quint32 s, int size) { return file.mid((s + 1) * qint64(size), size); };
        const QByteArray directory = chain(u32(48), fat, sector, bigSector);
        QVector<quint32> miniFat;
        const QByteArray miniFatBytes = chain(u32(60), fat, sector, bigSector);
        for (int i = 0; i + 4 <= miniFatBytes.size(); i += 4)
            miniFat.append(qFromLittleEndian<quint32>(miniFatBytes.constData() + i));
        auto field = [&](int entry, int offset) { return qFromLittleEndian<quint32>(directory.constData() + entry * 128 + offset); };
        const QByteArray mini = chain(field(0, 116), fat, sector, bigSector);
        QHash<QString, int> entries;
        std::function<void(quint32, const QString &)> walk = [&](quint32 node, const QString &folder) {
            if (node == 0xFFFFFFFF)
                return;
            const int length = qFromLittleEndian<quint16>(directory.constData() + node * 128 + 64) / 2 - 1;
            const QString name = QString::fromUtf16(reinterpret_cast<const char16_t *>(directory.constData() + node * 128), length);
            QVERIFY(!entries.contains(folder + name));
            entries.insert(folder + name, int(node));
            walk(field(node, 68), folder);
            walk(field(node, 72), folder);
            walk(field(node, 76), folder + name + "/");
        };
        walk(field(0, 76), "");
        auto stream = [&](const QString &path) {
            const int entry = entries.value(path, -1);
            if (entry < 0)
                return QByteArray();
            const qint64 size = qFromLittleEndian<qint64>(directory.constData() + entry * 128 + 120);
            const QByteArray data = size < 4096 ? chain(field(entry, 116), miniFat, 64, [&](quint32 s, int n) { return mini.mid(s * n, n); })
                                                : chain(field(entry, 116), fat, sector, bigSector);
            return data.left(size);
        };
        auto classOf = [&](const QString &path) { return directory.mid(entries.value(path) * 128 + 80, 16).toHex(); };

        // The object tree: one composition and, for each file, a master
        // clip over a picture and a sound source.
        QVERIFY(stream("properties").startsWith(QByteArray::fromHex("4c200200")));
        const QString mobs = "Header-2/Content-3b03/Mobs-1901";
        QCOMPARE(qFromLittleEndian<quint32>(stream(mobs + " index").constData()), quint32(7));
        QCOMPARE(classOf(mobs + "{0}"), QByteArray("0101010d01010035060e2b3402060101")); // CompositionMob
        // Timecode, V1-V3, a mono track per side of A1-A3, and the markers.
        const QString tracks = mobs + "{0}/Slots-4403";
        QCOMPARE(qFromLittleEndian<quint32>(stream(tracks + " index").constData()), quint32(11));
        QCOMPARE(classOf(tracks + "{a}"), QByteArray("0101010d01010039060e2b3402060101")); // EventMobSlot
        const QString intro = "Intro: check the mix";
        QVERIFY(stream(tracks + "{a}/Segment-4803/Components-1001{0}/properties")
                    .contains(QByteArray(reinterpret_cast<const char *>(intro.utf16()), intro.size() * 2)));
        QCOMPARE(classOf(tracks + "{0}/Segment-4803"), QByteArray("0101010d01010014060e2b3402060101")); // Timecode
        // V1 cuts from a to b through a dissolve: clip, transition, clip.
        const QString v1 = tracks + "{1}/Segment-4803/Components-1001";
        QCOMPARE(qFromLittleEndian<quint32>(stream(v1 + " index").constData()), quint32(3));
        QCOMPARE(classOf(v1 + "{0}"), QByteArray("0101010d01010011060e2b3402060101")); // SourceClip
        QCOMPARE(classOf(v1 + "{1}"), QByteArray("0101010d01010017060e2b3402060101")); // Transition
        QCOMPARE(classOf(v1 + "{1}/OperationGroup-1801"), QByteArray("0101010d0101000a060e2b3402060101"));
        // a runs 10 frames past the cut and b starts 10 early.
        auto property = [&](const QString &path, quint16 pid) {
            const QByteArray data = stream(path + "/properties");
            const int count = qFromLittleEndian<quint16>(data.constData() + 2);
            int offset = 4 + count * 6;
            for (int i = 0; i < count; ++i) {
                const int length = qFromLittleEndian<quint16>(data.constData() + 4 + i * 6 + 4);
                if (qFromLittleEndian<quint16>(data.constData() + 4 + i * 6) == pid)
                    return data.mid(offset, length);
                offset += length;
            }
            return QByteArray();
        };
        auto i64 = [](const QByteArray &data) { return qFromLittleEndian<qint64>(data.constData()); };
        QCOMPARE(i64(property(v1 + "{0}", 0x0202)), state.clips[0].duration + 10);
        QCOMPARE(i64(property(v1 + "{0}", 0x1201)), state.clips[0].in); // where a starts in its media
        QCOMPARE(i64(property(v1 + "{1}", 0x0202)), 20);
        QCOMPARE(i64(property(v1 + "{1}", 0x1802)), 10);
        QCOMPARE(i64(property(v1 + "{2}", 0x0202)), state.clips[2].duration + 10);
        QCOMPARE(i64(property(v1 + "{2}", 0x1201)), state.clips[2].in - 10);
        // The clip names a master clip by its MobID, which the set holds.
        QVERIFY(stream(mobs + " index").contains(property(v1 + "{0}", 0x1101)));
        QCOMPARE(QString::fromUtf16(reinterpret_cast<const char16_t *>(property(tracks + "{1}", 0x4802).constData())), QString("Video 1"));
        // Linked, not embedded: the source's locator is a file URL (on
        // Windows with the current drive, file:///D:/nonexistent/a.mov).
        const QString url = "/nonexistent/a.mov";
        const QByteArray utf16(reinterpret_cast<const char *>(url.utf16()), url.size() * 2);
        bool located = false;
        for (auto it = entries.cbegin(); it != entries.cend(); ++it)
            if (it.key().endsWith("Locator-2f01{0}/properties") && stream(it.key()).contains(utf16))
                located = true;
        QVERIFY(located);
    }

    void exportOverridesAndFormats()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false);
        Exporter::Settings settings;
        settings.width = 320;
        settings.height = 320; // square from a wide sequence: letterboxed
        settings.fpsNum = 15;
        settings.quality = "draft";
        const QString out = m_media.filePath("small.mp4");
        QString error, renderer;
        QVERIFY2(Exporter::run(single(state), 0, 30, out, "h264", [](double) { return true; }, &error, true, {}, &renderer, settings),
                 qPrintable(error));
        const MediaInfo result = MediaInfo::probe(out);
        QCOMPARE(result.width, 320);
        QCOMPARE(result.height, 320);
        QCOMPARE(result.fps(), 15.0);
        VideoDecoder decoder(out, false);
        const QImage frame = decoder.frameAt(100'000);
        QVERIFY2(QColor(frame.pixel(160, 10)).value() < 40, "the letterbox is black");
        QVERIFY(QColor(frame.pixel(160, 160)).red() > 150);

        // Audio only and image sequences.
        QVERIFY2(Exporter::run(single(state), 0, 30, m_media.filePath("sound.wav"), "wav", [](double) { return true; }, &error),
                 qPrintable(error));
        QVERIFY(MediaInfo::probe(m_media.filePath("sound.wav")).hasAudio);
        QVERIFY(!MediaInfo::probe(m_media.filePath("sound.wav")).hasVideo);
        settings.width = 160;
        settings.height = 90;
        QVERIFY2(Exporter::run(single(state), 0, 30, m_media.filePath("frames.png"), "png", [](double) { return true; }, &error, true, {}, nullptr, settings),
                 qPrintable(error));
        const QStringList frames = QDir(m_media.filePath("frames")).entryList({"*.png"});
        QCOMPARE(frames.size(), int(std::lround(30 / state.fps() * 15))); // 30 sequence frames, at 15 fps
        QCOMPARE(QImage(m_media.filePath("frames/") + frames.first()).size(), QSize(160, 90));

        // Bitrate replaces the quality setting in the arguments.
        Exporter::Preset x264{"h264", "", "mp4", "libx264"};
        Exporter::Settings rate;
        rate.videoKbps = 8000;
        QVERIFY(Exporter::encodeArguments(x264, rate).contains("8000k"));
        QVERIFY(!Exporter::encodeArguments(x264, rate).contains("-crf"));
    }

    void keyingAndTransitionsOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        // V1: the red second. V2: the green second, keyed out, so red shows.
        state.place(info, 0, 1'000'000, 0, 0, 3, false, true, false);
        const int green = state.place(info, 1'000'000, 2'000'000, 0, 1, 3, false, true, false).first();
        QVERIFY(state.addEffect(green, "ultraKey"));
        state.find(green)->effect("ultraKey")->strings["color"] = "#00ff00";
        Compositor compositor(RenderOptions{false});
        QImage frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(QColor(frame.pixel(32, 24)).red() > 200 && QColor(frame.pixel(32, 24)).green() < 80,
                 qPrintable(QColor(frame.pixel(32, 24)).name()));

        // Iris Round from red into blue: the middle is blue first.
        TimelineState iris = TimelineState::makeDefault();
        iris.place(info, 0, 1'000'000, 0, 0, 3, false, true, false);
        const int blue = iris.place(info, 2'000'000, 3'000'000, 10, 0, 3, false, true, false).first();
        QVERIFY(iris.setTransition(blue, true, 6, "irisRound"));
        frame = Compositor::flatten(compositor.layers(iris, 10, 1.0), QSize(64, 48));
        QVERIFY(QColor(frame.pixel(32, 24)).blue() > 150);
        QVERIFY(QColor(frame.pixel(1, 1)).blue() < 100);

        // The same frames through export, on the GPU when there is one.
        const QString out = m_media.filePath("key.mp4");
        QString error, renderer;
        QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, true, {}, &renderer),
                 qPrintable(error));
        VideoDecoder decoder(out, false);
        const QColor c(decoder.frameAt(200'000).pixel(32, 24));
        QVERIFY2(c.red() > 180 && c.green() < 90, qPrintable(c.name() + " " + renderer));
    }

    void lumetriCurvesWheelsAndLooks()
    {
        // Curves are monotone and pass through their points.
        const ToneCurve curve = ToneCurve::parse("0,0;0.5,0.8;1,1");
        QCOMPARE(curve.at(0.5), 0.8);
        QVERIFY(curve.at(0.25) > 0.25 && curve.at(0.25) < 0.8);
        QVERIFY(ToneCurve::parse("0,0;1,1").isIdentity());
        float wheel[3];
        lumetri::wheelColor(0, 0, wheel);
        QCOMPARE(wheel[0], 0.0f);
        lumetri::wheelColor(0.7, 0.2, wheel);
        QVERIFY(std::abs(0.2126f * wheel[0] + 0.7152f * wheel[1] + 0.0722f * wheel[2]) < 1e-4); // hue only

        // A look that swaps red and blue, from a .cube file.
        const QString cube = m_media.filePath("swap.cube");
        {
            QFile file(cube);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            QTextStream out(&file);
            out << "TITLE \"swap\"\nLUT_3D_SIZE 2\n";
            for (int b = 0; b < 2; ++b)
                for (int g = 0; g < 2; ++g)
                    for (int r = 0; r < 2; ++r)
                        out << b << ' ' << g << ' ' << r << '\n';
        }
        QString error;
        const auto lut = lumetri::loadCube(cube, &error);
        QVERIFY2(lut && lut->size == 2, qPrintable(error));
        float r = 1, g = 0, b = 0;
        lut->apply(r, g, b);
        QVERIFY(r < 0.01f && b > 0.99f);

        Effect plain = effects::make("lumetri");
        QVERIFY(!lumetri::bake(plain, 0)); // nothing set, nothing baked
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false).first();
        QVERIFY(state.addEffect(id, "lumetri"));
        state.find(id)->effect("lumetri")->strings["look"] = cube;
        Compositor compositor(RenderOptions{false});
        QImage frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(QColor(frame.pixel(32, 24)).blue() > 180 && QColor(frame.pixel(32, 24)).red() < 80, qPrintable(QColor(frame.pixel(32, 24)).name()));
        // The same through export, on the GPU when there is one.
        const QString out = m_media.filePath("look.mp4");
        QString renderer;
        QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, true, {}, &renderer),
                 qPrintable(error));
        VideoDecoder decoder(out, false);
        const QColor c(decoder.frameAt(200'000).pixel(32, 24));
        QVERIFY2(c.blue() > 170 && c.red() < 90, qPrintable(c.name() + " " + renderer));

        // A red curve pulled to zero takes the red out.
        state.find(id)->effect("lumetri")->strings["look"] = "";
        state.find(id)->effect("lumetri")->strings["curveRed"] = "0,0;1,0";
        frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(QColor(frame.pixel(32, 24)).red() < 30);
    }

    void colorModeEffect()
    {
        const auto run = [](const QMap<QString, double> &params, float r, float g, float b) {
            Effect e = effects::make("colorMode");
            for (auto it = params.begin(); it != params.end(); ++it)
                e.params[it.key()] = Param{it.value(), {}};
            const auto lut = lumetri::bakeStack({&e}, 0);
            if (lut)
                lut->apply(r, g, b);
            return QVector<float>{r, g, b, lut ? 1.0f : 0.0f};
        };
        QVERIFY(lumetri::isColorEffect("colorMode"));
        QCOMPARE(run({}, 0.5f, 0.5f, 0.5f)[3], 0.0f); // defaults change nothing
        QVERIFY(std::abs(run({{"exposure", 1}}, 0.25f, 0.25f, 0.25f)[0] - 0.342f) < 0.02f); // a stop brighter: 2x the light
        QVector<float> c = run({{"contrast", 1.6}}, 0.2f, 0.2f, 0.2f);
        QVERIFY2(c[0] < 0.17f, qPrintable(QString::number(c[0]))); // darks darker
        QVERIFY(run({{"contrast", 1.6}}, 0.8f, 0.8f, 0.8f)[0] > 0.83f); // brights brighter
        QVERIFY(run({{"black", 1}}, 0, 0, 0)[0] > 0.15f); // the floor lifts
        c = run({{"temperature", 1}}, 0.5f, 0.5f, 0.5f);
        QVERIFY(c[0] > c[2] + 0.1f); // warmer
        c = run({{"tint", 1}}, 0.5f, 0.5f, 0.5f);
        QVERIFY(c[1] < c[0] && c[1] < c[2]); // magenta
        c = run({{"saturation", 0}}, 1, 0, 0);
        QVERIFY(std::abs(c[0] - c[1]) < 0.02f && std::abs(c[1] - c[2]) < 0.02f); // gray
        // A section switched off leaves its values out.
        QCOMPARE(run({{"exposure", 2}, {"lumOn", 0}}, 0.5f, 0.5f, 0.5f)[3], 0.0f);
        QCOMPARE(run({{"saturation", 0}, {"chromaOn", 0}}, 1, 0, 0)[3], 0.0f);

        // Detail: Sharpness and Texture go through the renderer's sharpening.
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false).first();
        QVERIFY(state.addEffect(id, "colorMode"));
        Compositor compositor(RenderOptions{false});
        const QImage plain = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        state.find(id)->effect("colorMode")->params["sharpness"] = Param{1, {}};
        state.find(id)->effect("colorMode")->params["texture"] = Param{1, {}};
        const QImage sharp = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(sharp != plain);
        state.find(id)->effect("colorMode")->params["detailOn"] = Param{0, {}};
        QCOMPARE(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), plain);
    }

    void pointwiseColorEffects()
    {
        // Each one baked alone and read back on a few colors.
        const auto run = [](const QString &type, const QMap<QString, double> &params, const QVariantMap &strings,
                            float r, float g, float b) {
            Effect e = effects::make(type);
            for (auto it = params.begin(); it != params.end(); ++it)
                e.params[it.key()] = Param{it.value(), {}};
            for (auto it = strings.begin(); it != strings.end(); ++it)
                e.strings[it.key()] = it.value();
            const auto lut = lumetri::bakeStack({&e}, 0);
            if (lut)
                lut->apply(r, g, b);
            return QVector<float>{r, g, b, lut ? 1.0f : 0.0f};
        };
        for (const char *type : {"procAmp", "ascCdl", "channelMixer", "lumaCorrector", "lumaCurve", "rgbCurves", "rgbCorrector", "changeColorHls"})
            QVERIFY2(!lumetri::bakeStack({new Effect(effects::make(type))}, 0), type); // defaults change nothing
        QVERIFY(lumetri::isColorEffect("threeWay") && effects::find("threeWay"));

        QVector<float> c = run("procAmp", {{"saturation", 0}}, {}, 1, 0, 0);
        QVERIFY(std::abs(c[0] - c[1]) < 0.02f && std::abs(c[1] - c[2]) < 0.02f); // gray
        c = run("procAmp", {{"hue", 120}}, {}, 1, 0, 0);
        QVERIFY2(c[0] < c[1] || c[0] < c[2], "red turns toward green or blue");
        c = run("extract", {{"black", 100}, {"white", 200}}, {}, 0.6f, 0.6f, 0.6f);
        QVERIFY(c[0] > 0.95f);
        c = run("extract", {{"black", 100}, {"white", 200}}, {}, 0.1f, 0.1f, 0.1f);
        QVERIFY(c[0] < 0.05f);
        c = run("ascCdl", {{"redSlope", 0.5}}, {}, 1, 1, 1);
        QVERIFY(std::abs(c[0] - 0.5f) < 0.03f && c[1] > 0.97f);
        c = run("videoLimiter", {{"axis", 0}, {"max", 80}, {"method", 0}}, {}, 1, 1, 1);
        QVERIFY2(c[0] <= 0.81f && c[0] > 0.6f, qPrintable(QString::number(c[0])));
        c = run("broadcastColors", {}, {}, 1, 1, 0); // saturated yellow peaks past 110 IRE
        const float y = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        QVERIFY(y < 0.93f);
        c = run("colorPass", {{"similarity", 10}}, {{"color", "#ff0000"}}, 0, 0, 1);
        QVERIFY(std::abs(c[0] - c[2]) < 0.03f); // blue goes gray
        c = run("colorPass", {{"similarity", 10}}, {{"color", "#ff0000"}}, 1, 0, 0);
        QVERIFY(c[0] > 0.95f && c[2] < 0.05f); // red stays
        c = run("colorReplace", {{"similarity", 20}, {"solid", 1}}, {{"target", "#ff0000"}, {"replace", "#0000ff"}}, 1, 0, 0);
        QVERIFY(c[2] > 0.95f && c[0] < 0.05f);
        c = run("channelMixer", {{"rr", 0}, {"rb", 100}}, {}, 0, 0, 1);
        QVERIFY(c[0] > 0.95f);
        c = run("lumaCorrector", {{"gain", 50}}, {}, 0.8f, 0.8f, 0.8f);
        QVERIFY(std::abs(c[0] - 0.4f) < 0.03f);
        c = run("lumaCurve", {}, {{"curveLuma", "0,0;1,0.5"}}, 1, 1, 1);
        QVERIFY(std::abs(c[0] - 0.5f) < 0.03f);
        c = run("rgbCurves", {}, {{"curveRed", "0,0;1,0"}}, 1, 1, 1);
        QVERIFY(c[0] < 0.03f && c[1] > 0.97f);
        c = run("rgbCorrector", {{"redGain", 50}}, {}, 1, 1, 1);
        QVERIFY(std::abs(c[0] - 0.5f) < 0.03f && c[1] > 0.97f);
        c = run("fastColor", {{"saturation", 0}}, {}, 1, 0, 0);
        QVERIFY(std::abs(c[0] - c[1]) < 0.02f);
        c = run("threeWay", {{"highAngle", 0}, {"highMagnitude", 100}}, {}, 0.9f, 0.9f, 0.9f);
        QVERIFY(std::abs(c[0] - c[2]) > 0.05f); // highlights tinted
        c = run("leaveColor", {}, {{"color", "#ff0000"}}, 0, 1, 0);
        QVERIFY(std::abs(c[0] - c[1]) < 0.03f);
        c = run("changeColorHls", {{"hue", 120}, {"tolerance", 20}}, {{"color", "#ff0000"}}, 1, 0, 0);
        QVERIFY(c[0] < 0.5f);
        c = run("threshold", {{"level", 128}}, {}, 0.7f, 0.7f, 0.7f);
        QVERIFY(c[0] > 0.99f);
        c = run("solarize", {{"threshold", 50}}, {}, 0.9f, 0.2f, 0.2f);
        QVERIFY(std::abs(c[0] - 0.1f) < 0.03f && std::abs(c[1] - 0.2f) < 0.03f);
        c = run("cineon", {}, {}, 685.0f / 1023, 685.0f / 1023, 685.0f / 1023);
        QVERIFY(c[0] > 0.9f); // reference white is white (within the 33-point table)
        c = run("cineon", {}, {}, 95.0f / 1023, 95.0f / 1023, 95.0f / 1023);
        QVERIFY(c[0] < 0.03f); // and black is black
        c = run("sdrConform", {}, {}, 1, 1, 1);
        QVERIFY(c[0] <= 1.0f && c[0] > 0.8f);
    }

    void colorEffectsOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false).first();
        // Levels with the output range flipped turns red into cyan.
        Effect levels = effects::make("levels");
        levels.params["outBlack"] = Param{255, {}};
        levels.params["outWhite"] = Param{0, {}};
        state.find(id)->effects.append(levels);
        Compositor compositor(RenderOptions{false});
        const QColor cpu = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(cpu.red() < 60 && cpu.green() > 190 && cpu.blue() > 190, qPrintable(cpu.name()));
        const QString out = m_media.filePath("levels.mp4");
        QString error, renderer;
        QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, true, {}, &renderer),
                 qPrintable(error));
        const QColor gpu(VideoDecoder(out, false).frameAt(200'000).pixel(32, 24));
        QVERIFY2(gpu.red() < 70 && gpu.green() > 180 && gpu.blue() > 180, qPrintable(gpu.name() + " " + renderer));
        // Posterize to two levels leaves pure channels alone.
        state.find(id)->effects.removeLast();
        Effect poster = effects::make("posterize");
        poster.params["levels"] = Param{2, {}};
        state.find(id)->effects.append(poster);
        const QColor posterized = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(posterized.red() > 230 && posterized.green() < 25, qPrintable(posterized.name()));
    }

    // ---- Engine effects: Unsharp Mask, Drop Shadow, Track Matte, Page Peel,
    // Morph Cut, Warp Stabilizer, Optical Flow, 10-bit and HDR ----------------

    // The middle frame of an export of `state`, read back from the file.
    QImage exported(const TimelineState &state, qint64 from, qint64 to, const QString &name, QString *renderer = nullptr)
    {
        const QString out = m_media.filePath(name);
        QString error;
        if (!Exporter::run(single(state), from, to, out, "h264", [](double) { return true; }, &error, true, {}, renderer)) {
            qWarning("%s", qPrintable(error));
            return {};
        }
        const TimelineState &s = state;
        return VideoDecoder(out, false).frameAt(s.framesToUs((to - from) / 2) + 1000);
    }

    static void setScale(Clip *clip, double percent)
    {
        if (!clip->effect("motion"))
            clip->effects.prepend(effects::make("motion"));
        clip->effect("motion")->params["scale"] = Param{percent, {}};
    }

    void unsharpMaskOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Grey on the left, black on the right: sharpening brightens the
        // grey next to the edge and leaves the far side alone.
        const QString edge = m_media.filePath("edge.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=gray:s=64x48:r=10:d=1,drawbox=x=32:y=0:w=32:h=48:color=black:t=fill",
                        "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv444p", edge}));
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(edge), -1, -1, 0, 0, 3, false, true, false).first();
        Compositor compositor(RenderOptions{false});
        const int plain = QColor(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(30, 24)).red();
        QVERIFY(state.addEffect(id, "unsharpMask"));
        Effect *unsharp = state.find(id)->effect("unsharpMask");
        unsharp->params["amount"] = Param{200, {}};
        unsharp->params["radius"] = Param{2, {}};
        const QImage cpu = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(QColor(cpu.pixel(30, 24)).red() > plain + 25, qPrintable(QString::number(QColor(cpu.pixel(30, 24)).red())));
        QVERIFY(std::abs(QColor(cpu.pixel(5, 24)).red() - plain) <= 3);
        QString renderer;
        const QImage gpu = exported(state, 0, 10, "unsharp.mp4", &renderer);
        QVERIFY(!gpu.isNull());
        QVERIFY2(std::abs(QColor(gpu.pixel(30, 24)).red() - QColor(cpu.pixel(30, 24)).red()) <= 20,
                 qPrintable(QString("%1 vs %2 %3").arg(QColor(gpu.pixel(30, 24)).red()).arg(QColor(cpu.pixel(30, 24)).red()).arg(renderer)));
        // A threshold above the edge's contrast turns it off.
        unsharp->params["threshold"] = Param{255, {}};
        const QImage held = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(std::abs(QColor(held.pixel(30, 24)).red() - plain) <= 3);
    }

    // ---- Layer effects (layerfx): distortions, generators, keys, lights,
    // lens blur and Immersive Video -------------------------------------------

    // A 96 x 54 card: grey, a white box in the top-left quarter and a red
    // one in the bottom-right.
    QString layerFxCard()
    {
        const QString card = m_media.filePath("fxcard.mp4");
        if (!QFileInfo::exists(card))
            ffmpeg({"-f", "lavfi", "-i",
                    "color=gray:s=96x54:r=10:d=1,drawbox=x=0:y=0:w=48:h=27:color=white:t=fill,"
                    "drawbox=x=48:y=27:w=48:h=27:color=red:t=fill",
                    "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv444p", card});
        return card;
    }

    static double meanDifference(const QImage &a, const QImage &b)
    {
        if (a.size() != b.size())
            return 1e9;
        double sum = 0;
        for (int y = 0; y < a.height(); ++y)
            for (int x = 0; x < a.width(); ++x) {
                const QColor p(a.pixel(x, y)), q(b.pixel(x, y));
                sum += std::abs(p.red() - q.red()) + std::abs(p.green() - q.green()) + std::abs(p.blue() - q.blue());
            }
        return sum / (3.0 * a.width() * a.height());
    }

    // The card with one effect at these settings, rendered on the CPU.
    QImage layerFxCpu(const QString &type, const QVariantMap &params, const QVariantMap &strings = {}, TimelineState *out = nullptr)
    {
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(layerFxCard()), -1, -1, 0, 0, 3, false, true, false).first();
        if (!state.addEffect(id, type))
            return {};
        Effect *effect = &state.find(id)->effects.last();
        // Text values are colors and other strings.
        for (auto it = params.begin(); it != params.end(); ++it)
            if (it.value().typeId() == QMetaType::QString)
                effect->strings[it.key()] = it.value();
            else
                effect->params[it.key()] = Param{it.value().toDouble(), {}};
        for (auto it = strings.begin(); it != strings.end(); ++it)
            effect->strings[it.key()] = it.value();
        if (out)
            *out = state;
        Compositor compositor(RenderOptions{false});
        return Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(96, 54));
    }

    void layerFxPictures()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        auto at = [](const QImage &image, int x, int y) { return QColor(image.pixel(x, y)); };
        // Defaults land where Premiere puts them in this frame: Ramp runs
        // from the top middle to the bottom middle.
        TimelineState state;
        const QImage ramp = layerFxCpu("ramp", {}, {}, &state);
        const Effect &added = state.clips.first().effects.last();
        QCOMPARE(added.param("endY", 0), 54.0);
        QCOMPARE(added.param("startX", 0), 48.0);
        QVERIFY2(at(ramp, 70, 3).red() < 30 && at(ramp, 20, 50).red() > 220, qPrintable(at(ramp, 70, 3).name()));
        QVERIFY(std::abs(at(ramp, 10, 27).red() - 128) < 20);
        // Corner Pin: the upper-left corner pulled to the middle leaves the
        // top-left corner of the frame empty.
        const QImage pinned = layerFxCpu("cornerPin", {{"ulX", 40}, {"ulY", 20}});
        QVERIFY2(at(pinned, 4, 4).red() < 20, qPrintable(at(pinned, 4, 4).name()));
        QVERIFY(at(pinned, 90, 50).red() > 200 && at(pinned, 90, 50).green() < 60);
        // Offset: shifting the center to the top-left corner wraps the
        // white box into the bottom-right quarter.
        const QImage offset = layerFxCpu("offset", {{"shiftX", 0}, {"shiftY", 0}});
        QVERIFY2(at(offset, 70, 40).green() > 220, qPrintable(at(offset, 70, 40).name()));
        QVERIFY(at(offset, 20, 13).red() > 200 && at(offset, 20, 13).green() < 60);
        // Color Key takes out the white; Luma Key takes out the grey and the
        // red (dark) but leaves the white; Alpha Adjust's Invert Alpha
        // leaves nothing.
        const QImage keyed = layerFxCpu("colorKey", {{"tolerance", 40}}, {{"keyColor", "#ffffff"}});
        QVERIFY(at(keyed, 20, 13).red() < 20 && std::abs(at(keyed, 70, 13).red() - 128) < 20);
        const QImage luma = layerFxCpu("lumaKey", {{"threshold", 60}, {"cutoff", 5}});
        QVERIFY(at(luma, 20, 13).red() > 220 && at(luma, 70, 13).red() < 20);
        const QImage inverted = layerFxCpu("alphaAdjust", {{"invertAlpha", 1}});
        QVERIFY(at(inverted, 20, 13).red() < 10 && at(inverted, 70, 40).red() < 10);
        // Magnify: the white corner of the box blown up over the middle.
        const QImage magnified = layerFxCpu("magnify", {{"centerX", 44}, {"centerY", 23}, {"magnification", 400}, {"size", 15}});
        QVERIFY(at(magnified, 40, 20).green() > 220 && at(magnified, 52, 30).red() > 200);
        QVERIFY(std::abs(at(magnified, 70, 13).red() - 128) < 20);
        // Lighting Effects: the spotlight's middle is brighter than its edge.
        const QImage lit = layerFxCpu("lightingEffects", {});
        QVERIFY2(at(lit, 60, 27).red() > at(lit, 92, 5).red() + 30, qPrintable(at(lit, 60, 27).name() + at(lit, 92, 5).name()));
        // Camera Blur softens the box's edge.
        const QImage blurred = layerFxCpu("cameraBlur", {{"percent", 100}});
        QVERIFY2(at(blurred, 47, 13).red() < 240 && at(blurred, 49, 13).red() > 135, qPrintable(at(blurred, 47, 13).name() + at(blurred, 49, 13).name()));
        // VR Rotate Sphere turned half way round: the left quarter comes in
        // from the right, wrapping around the sphere's back.
        const QImage turned = layerFxCpu("vrRotateSphere", {{"pan", 180}});
        QVERIFY2(at(turned, 70, 13).green() > 220, qPrintable(at(turned, 70, 13).name()));
        // VR Blur wraps around the seam: the left edge (white at the top)
        // bleeds into the right edge's grey.
        const QImage vrBlurred = layerFxCpu("vrBlur", {{"blurriness", 12}});
        QVERIFY2(at(vrBlurred, 95, 13).red() > 135, qPrintable(at(vrBlurred, 95, 13).name()));
        // Lightning draws its bolt between its points.
        const QImage bolt = layerFxCpu("lightning", {{"startX", 10}, {"startY", 40}, {"endX", 86}, {"endY", 40}, {"amplitude", 0}, {"detailLevel", 0}, {"branching", 0}});
        QVERIFY2(at(bolt, 48, 40).blue() > 200, qPrintable(at(bolt, 48, 40).name()));
    }

    void lightingBumpLayer()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // The card on V1 lit by a directional light, the same card on a
        // hidden V2 as its bump layer: the box edges catch the light on one
        // side and fall into shade on the other.
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(layerFxCard()), -1, -1, 0, 0, 3, false, true, false).first();
        state.place(MediaInfo::probe(layerFxCard()), -1, -1, 0, 1, 3, false, true, false);
        state.tracks[1].hidden = true;
        QVERIFY(state.addEffect(id, "lightingEffects"));
        Effect *light = &state.find(id)->effects.last();
        light->params["l1Type"] = Param{1, {}};
        light->params["l1Intensity"] = Param{30, {}};
        Compositor compositor(RenderOptions{false});
        const QImage flat = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(96, 54));
        light->params["bumpLayer"] = Param{2, {}};
        light->params["bumpHeight"] = Param{10, {}};
        const QImage bumped = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(96, 54));
        // Away from edges the surface is flat and lit the same.
        QVERIFY(std::abs(QColor(flat.pixel(20, 10)).red() - QColor(bumped.pixel(20, 10)).red()) <= 2);
        // Across the box's right edge the slope faces away from the light.
        QVERIFY2(QColor(bumped.pixel(48, 10)).red() < QColor(flat.pixel(48, 10)).red() - 20,
                 qPrintable(QColor(bumped.pixel(48, 10)).name() + " " + QColor(flat.pixel(48, 10)).name()));
        const QImage gpu = exported(state, 0, 10, "fx-bump.mp4");
        QVERIFY2(meanDifference(bumped, gpu) < 8, qPrintable(QString::number(meanDifference(bumped, gpu))));
    }

    void rollingShutterMeasuresMotion()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A pan: the picture slides left 4 pixels a frame across 160.
        const QString pan = m_media.filePath("pan.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "testsrc2=s=400x180:r=30:d=1,trim=end_frame=1,loop=loop=30:size=1,crop=w=160:h=90:x='n*4':y=40", "-c:v", "libx264",
                        "-qp", "0", "-pix_fmt", "yuv444p", pan}));
        layerfx::RollingMotion motion;
        QVERIFY(layerfx::rollingMotion(pan, 30, 10, false, false, &motion));
        const double vx = motion.velocity.x(), vy = motion.velocity.y();
        // Every block of the field moves with the pan too.
        QCOMPARE(int(motion.field.size()), layerfx::kFieldColumns * layerfx::kFieldRows);
        for (const QPointF &v : motion.field)
            QVERIFY2(std::abs(v.x() + 4.0 / 160) < 0.008, qPrintable(QString::number(v.x())));
        QVERIFY2(std::abs(vx + 4.0 / 160) < 0.004 && std::abs(vy) < 0.004, qPrintable(QString("%1 %2").arg(vx).arg(vy)));
        // The repair moves the top and bottom lines opposite ways, so the
        // frame differs from the plain one; a rate of 0 leaves it alone.
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(pan), -1, -1, 0, 0, 3, false, true, false).first();
        Compositor compositor(RenderOptions{false});
        const QImage plain = Compositor::flatten(compositor.layers(state, 10, 1.0), QSize(160, 90));
        QVERIFY(state.addEffect(id, "rollingShutter"));
        Effect *repair = &state.find(id)->effects.last();
        repair->params["rate"] = Param{100, {}};
        const QImage repaired = Compositor::flatten(compositor.layers(state, 10, 1.0), QSize(160, 90));
        QVERIFY2(meanDifference(plain, repaired) > 1, qPrintable(QString::number(meanDifference(plain, repaired))));
        // Pixel Motion follows the field, which here agrees with the pan.
        repair->params["method"] = Param{1, {}};
        const QImage pixel = Compositor::flatten(compositor.layers(state, 10, 1.0), QSize(160, 90));
        QVERIFY2(meanDifference(repaired, pixel) < 1.5, qPrintable(QString::number(meanDifference(repaired, pixel))));
        // The GPU export repairs the same way, as near as the plain clip
        // comes through the encoder.
        auto gpuAt10 = [&](const QString &name) {
            return exported(state, 0, 20, name).scaled(160, 90, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        };
        repair->params["rate"] = Param{0, {}};
        const double baseline = meanDifference(plain, gpuAt10("roll-plain.mp4"));
        repair->params["rate"] = Param{100, {}};
        const double gpu = meanDifference(pixel, gpuAt10("roll-pixel.mp4"));
        QVERIFY2(gpu < baseline + 6, qPrintable(QString("%1 against %2").arg(gpu).arg(baseline)));
        repair->params["method"] = Param{0, {}};
        repair->params["rate"] = Param{0, {}};
        QVERIFY(meanDifference(plain, Compositor::flatten(compositor.layers(state, 10, 1.0), QSize(160, 90))) < 0.5);
    }

    void effectMasks()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Ramp replaces the picture; with a mask over the left half, the
        // right half stays the plain card.
        const QImage plain = layerFxCpu("vrSharpen", {{"amount", 0}});
        const QImage whole = layerFxCpu("ramp", {{"shape", 0}});
        const QVariantMap left{{"shape", 0}, {"maskShape", 2}, {"maskX", 25}, {"maskY", 50}, {"maskWidth", 50}, {"maskHeight", 100}, {"maskFeather", 0}};
        const QImage masked = layerFxCpu("ramp", left);
        const auto same = [](const QImage &a, const QImage &b, int x, int y) {
            const QColor p(a.pixel(x, y)), q(b.pixel(x, y));
            return std::abs(p.red() - q.red()) + std::abs(p.green() - q.green()) + std::abs(p.blue() - q.blue()) < 12;
        };
        QVERIFY(!same(plain, whole, 20, 27) || !same(plain, whole, 76, 27)); // the ramp changes the picture
        QVERIFY(same(masked, whole, 20, 27));
        QVERIFY(same(masked, plain, 76, 27));
        // Inverted, the other way round.
        QVariantMap inverted = left;
        inverted["maskInvert"] = 1;
        const QImage flipped = layerFxCpu("ramp", inverted);
        QVERIFY(same(flipped, plain, 20, 27));
        QVERIFY(same(flipped, whole, 76, 27));
        // The mask calls take any effect with a mask of its own.
        Timeline timeline;
        timeline.setSequenceFormat(1920, 1080, 30, 1);
        const int id = timeline.addTitle(0, "Masked", 60);
        QVERIFY(timeline.addEffect({id}, "twirl"));
        const int twirl = timeline.state().find(id)->effects.size() - 1;
        QVERIFY(timeline.setMaskShape(id, 0, 1, twirl));
        QCOMPARE(timeline.state().find(id)->effects[twirl].param("maskShape", 0), 1.0);
        QVERIFY(effects::find("twirl")->params.size() > 10);
        // A masked Gaussian Blur blurs inside the mask only.
        const QImage sharp = layerFxCpu("vrSharpen", {{"amount", 0}});
        const QImage blurred = layerFxCpu("blur", {{"blurriness", 40}, {"maskShape", 2}, {"maskX", 25}, {"maskY", 50}, {"maskWidth", 50}, {"maskHeight", 100}, {"maskFeather", 0}});
        double inside = 0, outside = 0;
        for (int y = 5; y < 49; ++y)
            for (int x = 0; x < 96; ++x) {
                const QColor a(sharp.pixel(x, y)), b(blurred.pixel(x, y));
                const int d = std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue());
                (x < 44 ? inside : x > 52 ? outside : inside) += x >= 44 && x <= 52 ? 0 : d;
            }
        QVERIFY2(inside > 2000 && outside < 200, qPrintable(QString("%1 %2").arg(inside).arg(outside)));
        // A masked color effect grades inside its mask only: the card's red
        // corner turns gray above the mask's lower edge, stays red below.
        const QImage tinted = layerFxCpu("tint", {{"amount", 100}, {"maskShape", 2}, {"maskX", 75}, {"maskY", 37.5}, {"maskWidth", 50}, {"maskHeight", 75}, {"maskFeather", 0}});
        const auto chroma = [](const QImage &image, int y0, int y1) {
            double sum = 0;
            for (int y = y0; y < y1; ++y)
                for (int x = 52; x < 94; ++x) {
                    const QColor c(image.pixel(x, y));
                    sum += std::max({c.red(), c.green(), c.blue()}) - std::min({c.red(), c.green(), c.blue()});
                }
            return sum;
        };
        QVERIFY2(chroma(tinted, 29, 38) < chroma(sharp, 29, 38) * 0.2, qPrintable(QString("%1 %2").arg(chroma(tinted, 29, 38)).arg(chroma(sharp, 29, 38))));
        QVERIFY2(std::abs(chroma(tinted, 44, 53) - chroma(sharp, 44, 53)) < chroma(sharp, 44, 53) * 0.05, qPrintable(QString("%1 %2").arg(chroma(tinted, 44, 53)).arg(chroma(sharp, 44, 53))));
        QVERIFY(effects::gradesColor("brightness") && !effects::gradesColor("twirl"));
        QVERIFY(std::any_of(effects::find("alphaAdjust")->params.begin(), effects::find("alphaAdjust")->params.end(),
                            [](const ParamDef &p) { return p.key == "maskOnly"; }));
    }

    void layerFxOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Every layer effect with settings that change the picture: the GPU
        // export must match the CPU picture as closely as the plain card does.
        TimelineState plain = TimelineState::makeDefault();
        plain.place(MediaInfo::probe(layerFxCard()), -1, -1, 0, 0, 3, false, true, false);
        Compositor compositor(RenderOptions{false});
        QString renderer;
        const double baseline = meanDifference(Compositor::flatten(compositor.layers(plain, 5, 1.0), QSize(96, 54)),
                                               exported(plain, 0, 10, "fx-plain.mp4", &renderer));
        QVERIFY2(baseline < 8, qPrintable(QString::number(baseline)));
        const QList<QPair<QString, QVariantMap>> cases{
            {"cornerPin", {{"ulX", 30}, {"ulY", 15}, {"lrX", 80}}},
            {"basic3D", {{"swivel", 30}, {"tilt", 10}, {"specular", 1}}},
            {"magnify", {{"centerX", 44}, {"centerY", 23}, {"size", 20}, {"magnification", 300}}},
            {"offset", {{"shiftX", 20}, {"shiftY", 10}}},
            {"spherize", {{"radius", 25}, {"centerX", 48}, {"centerY", 27}}},
            {"twirl", {{"angle", 180}, {"radius", 50}, {"centerX", 48}, {"centerY", 27}}},
            {"waveWarp", {{"height", 4}, {"width", 20}}},
            {"waveWarp", {{"height", 4}, {"width", 20}, {"waveType", 1}, {"antialiasing", 2}}},
            {"turbulentDisplace", {{"amount", 10}, {"size", 20}, {"complexity", 2}}},
            {"turbulentDisplace", {{"amount", 10}, {"size", 20}, {"displacement", 2}, {"antialiasing", 1}}},
            {"ramp", {{"shape", 1}}},
            {"fourColorGradient", {}},
            {"lensFlare", {{"centerX", 30}, {"centerY", 15}}},
            {"lightning", {}},
            {"alphaAdjust", {{"opacity", 50}}},
            {"colorKey", {{"tolerance", 40}, {"edgeFeather", 2}, {"keyColor", QString("#ffffff")}}},
            {"colorKey", {{"tolerance", 40}, {"edgeThin", 2}, {"keyColor", QString("#ffffff")}}},
            {"lumaKey", {{"threshold", 60}, {"cutoff", 10}}},
            {"lightingEffects", {}},
            {"cameraBlur", {{"percent", 100}}},
            {"reduceFlicker", {{"softness", 3}}},
            {"vrBlur", {{"blurriness", 4}}},
            {"vrChroma", {{"red", 50}, {"blue", -50}}},
            {"vrGradients", {}},
            {"vrDenoise", {{"amount", 50}}},
            {"vrGlitch", {{"amplitude", 2}}},
            {"vrFractalNoise", {}},
            {"vrGlow", {{"threshold", 50}, {"radius", 10}}},
            {"vrPlaneToSphere", {{"fov", 90}}},
            {"vrProjection", {{"pan", 45}, {"hfov", 180}}},
            {"vrRotateSphere", {{"pan", 90}, {"tilt", 20}}},
            {"vrSharpen", {{"amount", 50}}},
            {"rollingShutter", {}},
            // A masked effect: the ramp only over the left half.
            {"ramp", {{"shape", 1}, {"maskShape", 2}, {"maskX", 25}, {"maskWidth", 50}, {"maskHeight", 100}, {"maskFeather", 0}}}};
        for (const auto &c : cases) {
            TimelineState state;
            const QImage cpu = layerFxCpu(c.first, c.second, {}, &state);
            QVERIFY2(!cpu.isNull(), qPrintable(c.first));
            const QImage gpu = exported(state, 0, 10, "fx-" + c.first + ".mp4");
            const double difference = meanDifference(cpu, gpu);
            QVERIFY2(difference < baseline + 6, qPrintable(QString("%1: %2 against %3 (%4)").arg(c.first).arg(difference).arg(baseline).arg(renderer)));
        }
    }

    // ---- Glow and Particles ------------------------------------------------

    // A frame drawn by the GPU renderer straight into a texture and read
    // back, without an encoder in between: Vulkan, under a window system
    // only (the offscreen platform has none). Null when there's no GPU.
    QImage gpuPicture(const FrameLayers &frame, QSize size)
    {
#if QT_CONFIG(vulkan) && defined(Q_OS_LINUX)
        if (QGuiApplication::platformName() == "offscreen")
            return {};
        if (!m_vulkan) {
            m_vulkan = std::make_unique<QVulkanInstance>();
            m_vulkan->setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
            if (!m_vulkan->create())
                return {};
            QRhiVulkanInitParams params;
            params.inst = m_vulkan.get();
            m_rhi.reset(QRhi::create(QRhi::Vulkan, &params));
            if (m_rhi)
                m_gpu = std::make_unique<GpuRenderer>(m_rhi.get());
        }
        if (!m_gpu || !m_gpu->isValid())
            return {};
        std::unique_ptr<QRhiTexture> texture(m_rhi->newTexture(QRhiTexture::RGBA8, size, 1,
                                                               QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        texture->create();
        std::unique_ptr<QRhiTextureRenderTarget> target(m_rhi->newTextureRenderTarget({QRhiColorAttachment(texture.get())}));
        std::unique_ptr<QRhiRenderPassDescriptor> pass(target->newCompatibleRenderPassDescriptor());
        target->setRenderPassDescriptor(pass.get());
        target->create();
        QRhiCommandBuffer *cb = nullptr;
        if (m_rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
            return {};
        m_gpu->render(cb, target.get(), frame, QRectF(QPointF(0, 0), QSizeF(size)), Qt::black);
        QRhiReadbackResult result;
        QRhiResourceUpdateBatch *readback = m_rhi->nextResourceUpdateBatch();
        readback->readBackTexture({texture.get()}, &result);
        cb->resourceUpdate(readback);
        m_rhi->endOffscreenFrame();
        QImage image(reinterpret_cast<const uchar *>(result.data.constData()), size.width(), size.height(),
                     QImage::Format_RGBA8888_Premultiplied);
        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        return m_rhi->isYUpInFramebuffer() ? image.flipped(Qt::Vertical) : image;
#else
        Q_UNUSED(frame);
        Q_UNUSED(size);
        return {};
#endif
    }

    // A 320 x 180 night scene for Glow and Particles: a dark blue sky
    // getting lighter toward the bottom, three street lights and a lit
    // window, so there is something bright to glow and dark to snow on.
    QString nightCard()
    {
        const QString card = m_media.filePath("night.mp4");
        if (!QFileInfo::exists(card))
            ffmpeg({"-f", "lavfi", "-i",
                    "color=0x101828:s=320x180:r=10:d=2,"
                    "drawbox=x=0:y=120:w=320:h=60:color=0x2a2a30:t=fill,"
                    "drawbox=x=60:y=60:w=6:h=6:color=white:t=fill,"
                    "drawbox=x=160:y=50:w=8:h=8:color=0xffd070:t=fill,"
                    "drawbox=x=250:y=70:w=6:h=6:color=0xff4040:t=fill,"
                    "drawbox=x=200:y=130:w=30:h=20:color=0xffe8a0:t=fill",
                    "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv444p", card});
        return card;
    }

    // `type` on the night scene at these settings: the state, and its frame
    // `frame` as layers.
    TimelineState nightWith(const QString &type, const QVariantMap &params)
    {
        TimelineState state = TimelineState::makeDefault();
        state.width = 320;
        state.height = 180;
        const int id = state.place(MediaInfo::probe(nightCard()), -1, -1, 0, 0, 3, false, true, false).first();
        state.addEffect(id, type);
        Effect *effect = &state.find(id)->effects.last();
        for (auto it = params.begin(); it != params.end(); ++it)
            if (it.value().typeId() == QMetaType::QString)
                effect->strings[it.key()] = it.value();
            else
                effect->params[it.key()] = Param{it.value().toDouble(), {}};
        return state;
    }

    void glowLeavesTheDarkAlone()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // On the card (grey, a white box top-left, a red one bottom-right)
        // at 60%: grey is under the threshold, white and red's red channel
        // over it. Far from the boxes the grey stays exactly as it was; next
        // to the white box it brightens, next to the red one it reddens.
        const QImage plain = layerFxCpu("vrSharpen", {{"amount", 0}});
        const QImage glow = layerFxCpu("glow", {{"threshold", 60}, {"radius", 4}, {"intensity", 1}});
        QVERIFY(!glow.isNull());
        for (int y = 0; y < 14; ++y)
            for (int x = 70; x < 96; ++x)
                QVERIFY2(glow.pixel(x, y) == plain.pixel(x, y), qPrintable(QString("%1,%2").arg(x).arg(y)));
        for (int y = 36; y < 54; ++y)
            for (int x = 0; x < 30; ++x)
                QVERIFY2(glow.pixel(x, y) == plain.pixel(x, y), qPrintable(QString("%1,%2").arg(x).arg(y)));
        const QColor nearWhite(glow.pixel(50, 10)), wasGrey(plain.pixel(50, 10));
        QVERIFY2(nearWhite.green() > wasGrey.green() + 15, qPrintable(nearWhite.name() + " " + wasGrey.name()));
        const QColor nearRed(glow.pixel(46, 40)), alsoGrey(plain.pixel(46, 40));
        QVERIFY2(nearRed.red() > alsoGrey.red() + 15 && std::abs(nearRed.green() - alsoGrey.green()) <= 2,
                 qPrintable(nearRed.name() + " " + alsoGrey.name()));
        // Inside the boxes nothing goes darker.
        QVERIFY(QColor(glow.pixel(10, 10)).green() >= QColor(plain.pixel(10, 10)).green());
        // Glow only (None) is black where nothing glows; A & B colors tint
        // the glow; Behind changes nothing on an opaque picture.
        const QImage only = layerFxCpu("glow", {{"radius", 4}, {"composite", 2}});
        QCOMPARE(QColor(only.pixel(90, 5)).value(), 0);
        QVERIFY(QColor(only.pixel(50, 10)).value() > 20);
        const QImage tinted = layerFxCpu("glow", {{"radius", 4}, {"colors", 1}, {"colorA", QString("#00ff00")}, {"colorB", QString("#00ff00")}});
        QVERIFY2(QColor(tinted.pixel(50, 10)).green() > QColor(tinted.pixel(50, 10)).blue() + 10, qPrintable(QColor(tinted.pixel(50, 10)).name()));
        const QImage behind = layerFxCpu("glow", {{"radius", 4}, {"composite", 1}});
        QVERIFY2(meanDifference(behind, plain) < 0.01, qPrintable(QString::number(meanDifference(behind, plain))));
        // Screen brightens next to the white box too; Lighten only where the
        // glow outshines the grey, right at the edge. Neither darkens.
        for (int operation = 1; operation <= 2; ++operation) {
            const QImage other = layerFxCpu("glow", {{"radius", 4}, {"operation", operation}, {"intensity", 2}});
            const int x = operation == 1 ? 50 : 48;
            QVERIFY2(QColor(other.pixel(x, 10)).green() > QColor(plain.pixel(x, 10)).green() + 5,
                     qPrintable(QString("%1: %2").arg(operation).arg(QColor(other.pixel(x, 10)).name())));
            QVERIFY(QColor(other.pixel(52, 10)).green() >= QColor(plain.pixel(52, 10)).green());
            QVERIFY(other.pixel(90, 5) == plain.pixel(90, 5));
        }
    }

    void particlesAreTheSameEveryTime()
    {
        // Each type, drawn twice for the same moment, is the same picture;
        // a later moment or another seed is a different one.
        for (int type = 0; type <= 5; ++type) {
            Effect effect = effects::make("particles");
            effect.params["type"] = Param{double(type), {}};
            layerfx::Context context;
            context.frame = QSizeF(320, 180);
            context.seconds = 2.5;
            const QImage a = layerfx::drawParticles(effect, context, QSize(320, 180));
            const QImage b = layerfx::drawParticles(effect, context, QSize(320, 180));
            QCOMPARE(a, b);
            int lit = 0;
            for (int y = 0; y < a.height(); ++y)
                for (int x = 0; x < a.width(); ++x)
                    lit += qAlpha(a.pixel(x, y)) > 8;
            QVERIFY2(lit > 40, qPrintable(QString("type %1: %2 pixels").arg(type).arg(lit)));
            context.seconds = 2.9;
            QVERIFY2(layerfx::drawParticles(effect, context, QSize(320, 180)) != a, qPrintable(QString::number(type)));
            context.seconds = 2.5;
            effect.params["seed"] = Param{7, {}};
            QVERIFY2(layerfx::drawParticles(effect, context, QSize(320, 180)) != a, qPrintable(QString::number(type)));
        }
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Through the compositor too: the same frame twice, the same picture,
        // whatever was drawn in between.
        TimelineState state = nightWith("particles", {{"type", 0}});
        Compositor compositor(RenderOptions{false});
        const QImage first = Compositor::flatten(compositor.layers(state, 12, 1.0), QSize(320, 180));
        Compositor::flatten(compositor.layers(state, 3, 1.0), QSize(320, 180));
        QCOMPARE(Compositor::flatten(compositor.layers(state, 12, 1.0), QSize(320, 180)), first);
        // Over Black: black between the particles.
        state = nightWith("particles", {{"type", 1}, {"composite", 1}});
        const QImage black = Compositor::flatten(compositor.layers(state, 12, 1.0), QSize(320, 180));
        QCOMPARE(QColor(black.pixel(2, 2)).value() < 40, true);
        // Saved and opened again, with a keyframe, it draws the same frame.
        state = nightWith("particles", {{"type", 2}, {"seed", 3}});
        Effect *sparks = &state.clips.first().effects.last();
        sparks->params["birthRate"].keys = {Keyframe{0, 50}, Keyframe{30, 150}};
        const TimelineState reopened = TimelineState::fromJson(state.toJson());
        QCOMPARE(reopened.clips.first().effects.last().type, QString("particles"));
        QCOMPARE(Compositor::flatten(compositor.layers(reopened, 12, 1.0), QSize(320, 180)),
                 Compositor::flatten(compositor.layers(state, 12, 1.0), QSize(320, 180)));
        state = nightWith("glow", {{"radius", 20}, {"colors", 1}, {"colorB", QString("#3355ff")}});
        const TimelineState glowAgain = TimelineState::fromJson(state.toJson());
        QCOMPARE(glowAgain.clips.first().effects.last().strings.value("colorB").toString(), QString("#3355ff"));
        QCOMPARE(Compositor::flatten(compositor.layers(glowAgain, 12, 1.0), QSize(320, 180)),
                 Compositor::flatten(compositor.layers(state, 12, 1.0), QSize(320, 180)));
    }

    void glowAndParticlesOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // On the night scene, each case on the CPU and on the GPU: straight
        // from the renderer when a window system gives Vulkan (A1EDIT_DUMP
        // keeps both as PNGs), and through an export like the other layer
        // effects' checks, against the plain scene's own difference.
        const QList<QPair<QString, QVariantMap>> cases{
            {"glow", {{"radius", 12}, {"intensity", 1.5}}},
            {"glow", {{"radius", 30}, {"threshold", 40}, {"operation", 1}, {"colors", 1}}},
            {"glow", {{"radius", 8}, {"operation", 2}, {"composite", 2}}},
            {"glow", {{"radius", 10}, {"maskShape", 2}, {"maskX", 25}, {"maskWidth", 50}, {"maskHeight", 100}, {"maskFeather", 0}}},
            {"particles", {{"type", 0}}},
            {"particles", {{"type", 1}}},
            {"particles", {{"type", 2}}},
            {"particles", {{"type", 3}}},
            {"particles", {{"type", 4}}},
            {"particles", {{"type", 5}, {"composite", 1}, {"color", QString("#80ff80")}}},
            {"particles", {{"type", 0}, {"composite", 2}, {"wind", 30}}}};
        const QStringList names{"glow", "glow-ab", "glow-only", "glow-masked", "snow", "rain", "sparks", "dust", "bokeh", "custom", "snow-only"};
        const QString dump = qEnvironmentVariable("A1EDIT_DUMP");
        const QSize size(320, 180);
        Compositor compositor(RenderOptions{false});
        TimelineState plain = nightWith("vrSharpen", {{"amount", 0}});
        QString renderer;
        const double baseline = meanDifference(Compositor::flatten(compositor.layers(plain, 10, 1.0), size),
                                               exported(plain, 0, 20, "night-plain.mp4", &renderer));
        QVERIFY2(baseline < 8, qPrintable(QString::number(baseline)));
        int direct = 0;
        for (int i = 0; i < cases.size(); ++i) {
            const TimelineState state = nightWith(cases[i].first, cases[i].second);
            const FrameLayers frame = compositor.layers(state, 10, 1.0);
            const QImage cpu = Compositor::flatten(frame, size);
            if (!dump.isEmpty())
                cpu.save(dump + "/" + names[i] + "-cpu.png");
            const QImage gpu = gpuPicture(frame, size);
            if (!gpu.isNull()) {
                ++direct;
                if (!dump.isEmpty())
                    gpu.save(dump + "/" + names[i] + "-gpu.png");
                // The same math in floats on both sides: within a level or
                // two on average, plus the plain scene's own difference.
                const double plainDifference = meanDifference(Compositor::flatten(compositor.layers(plain, 10, 1.0), size),
                                                              gpuPicture(compositor.layers(plain, 10, 1.0), size));
                const double difference = meanDifference(cpu, gpu);
                QVERIFY2(difference < plainDifference + 1.5,
                         qPrintable(QString("%1: %2 against %3").arg(names[i]).arg(difference).arg(plainDifference)));
            }
            const QImage encoded = exported(state, 0, 20, "night-" + names[i] + ".mp4");
            const double difference = meanDifference(cpu, encoded);
            QVERIFY2(difference < baseline + 6, qPrintable(QString("%1: %2 against %3 (%4)").arg(names[i]).arg(difference).arg(baseline).arg(renderer)));
        }
        if (!direct)
            qInfo("no Vulkan under this platform; compared through the export (%s)", qPrintable(renderer));
    }

    void dropShadowOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString white = m_media.filePath("white.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=white:s=64x48:r=10:d=1", "-c:v", "libx264", "-pix_fmt", "yuv420p", white}));
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(white), -1, -1, 0, 0, 3, false, true, false).first();
        // Half size in the middle (16..48 by 12..36), a red shadow 8 pixels
        // down and right (Distance 16, halved by the scale like the clip).
        setScale(state.find(id), 50);
        QVERIFY(state.addEffect(id, "dropShadow"));
        Effect *shadow = state.find(id)->effect("dropShadow");
        shadow->strings["color"] = "#ff0000";
        shadow->params["opacity"] = Param{100, {}};
        shadow->params["distance"] = Param{16, {}};
        Compositor compositor(RenderOptions{false});
        auto check = [](const QImage &image, const QString &what) {
            const QColor inside(image.pixel(30, 24)), shadowed(image.pixel(50, 39)), clear(image.pixel(8, 5));
            const QString detail = what + " " + inside.name() + " " + shadowed.name() + " " + clear.name();
            QVERIFY2(inside.red() > 220 && inside.green() > 220, qPrintable(detail));
            QVERIFY2(shadowed.red() > 180 && shadowed.green() < 80, qPrintable(detail));
            QVERIFY2(clear.red() < 40, qPrintable(detail));
        };
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), "cpu");
        QString renderer;
        check(exported(state, 0, 10, "shadow.mp4", &renderer), "gpu " + renderer);
        // Shadow Only drops the clip itself; Softness spreads the shadow past
        // where its hard edge was.
        shadow->params["shadowOnly"] = Param{1, {}};
        shadow->params["softness"] = Param{6, {}};
        const QImage only = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(QColor(only.pixel(30, 24)).green() < 80 && QColor(only.pixel(30, 24)).red() > 150, qPrintable(QColor(only.pixel(30, 24)).name()));
        const QImage soft = exported(state, 0, 10, "shadow-soft.mp4");
        QVERIFY2(QColor(soft.pixel(30, 24)).green() < 80 && QColor(soft.pixel(30, 24)).red() > 150, qPrintable(QColor(soft.pixel(30, 24)).name()));
        QVERIFY2(QColor(soft.pixel(55, 41)).red() > 15, qPrintable(QColor(soft.pixel(55, 41)).name()));
    }

    // ---- Stylize, Transition and older effects (fx_stylize.cpp) ----------------

    // A test card: a red-to-blue ramp with a white box, so edges, blurs and
    // wipes all have something to show.
    QString stylizeCard()
    {
        const QString card = m_media.filePath("card.mp4");
        if (!QFileInfo::exists(card))
            ffmpeg({"-f", "lavfi", "-i", "gradients=s=64x48:r=10:d=1:c0=red:c1=blue:speed=0.0001:x0=0:y0=0:x1=63:y1=47,drawbox=x=20:y=14:w=24:h=20:color=white:t=fill",
                    "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv444p", card});
        return card;
    }

    // A 64 x 48 sequence with the card on V1 and `type` on it.
    TimelineState stylizeState(const char *type, const QMap<QString, double> &params)
    {
        TimelineState state = TimelineState::makeDefault();
        state.width = 64;
        state.height = 48;
        const int id = state.place(MediaInfo::probe(stylizeCard()), -1, -1, 0, 0, 3, false, true, false).first();
        state.addEffect(id, type);
        if (Effect *e = state.find(id)->effect(type))
            for (auto it = params.begin(); it != params.end(); ++it)
                e->params[it.key()] = Param{it.value(), {}};
        return state;
    }

    void stylizeEffectsOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        QVERIFY(QFileInfo::exists(stylizeCard()));
        struct Case { const char *type; QMap<QString, double> params; };
        const QVector<Case> cases{
            {"findEdges", {}}, {"emboss", {{"relief", 2}}}, {"colorEmboss", {{"relief", 2}}}, {"replicate", {{"count", 3}}},
            {"strobeLight", {{"duration", 5}, {"operator", 4}}}, {"brushStrokes", {{"length", 3}}},
            {"roughenEdges", {{"border", 10}}}, {"blockDissolve", {{"completion", 50}, {"width", 8}, {"height", 8}}},
            {"gradientWipe", {{"completion", 40}, {"softness", 20}}}, {"linearWipe", {{"completion", 50}, {"feather", 6}}},
            {"radialWipe", {{"completion", 30}}}, {"venetianBlinds", {{"completion", 40}, {"width", 10}}},
            {"edgeFeather", {{"amount", 10}}}, {"channelBlur", {{"red", 8}, {"blue", 3}}},
            {"convolutionKernel", {{"m11", -1}, {"m22", 3}, {"m33", -1}}}, {"median", {{"radius", 2}}},
            {"dustScratches", {{"radius", 2}, {"threshold", 10}}}, {"noiseHls", {{"hue", 30}, {"lightness", 20}, {"grain", 4}}},
            {"horizontalHold", {{"offset", 25}}}, {"verticalHold", {{"offset", 25}}},
            {"noiseHlsAuto", {{"lightness", 20}, {"grain", 4}, {"speed", 30}}}, {"bevelEdges", {}}, {"checkerboard", {{"width", 8}, {"height", 8}, {"opacity", 70}}},
            {"circle", {{"radius", 12}, {"feather", 4}}}, {"ellipse", {{"width", 40}, {"height", 30}, {"thickness", 4}}},
            {"grid", {{"width", 10}, {"height", 10}}}, {"cellPattern", {{"size", 12}}}, {"nonRedKey", {}},
            {"removeMatte", {{"matte", 1}}}, {"alphaGlow", {}}, {"bevelAlpha", {}}, {"fastBlur", {{"blurriness", 6}}},
            {"cameraView", {{"longitude", 30}, {"latitude", -15}, {"roll", 10}}}, {"noiseAlpha", {{"amount", 60}}},
            {"radialShadow", {{"x", -20}, {"y", -20}, {"distance", 30}}}, {"arithmetic", {{"operator", 0}, {"red", 128}}},
            {"solidComposite", {{"sourceOpacity", 50}}}, {"eyedropperFill", {{"radius", 6}, {"blend", 30}}},
            {"calculations", {{"input", 2}}}, {"writeOn", {{"style", 2}, {"size", 30}}}};
        Compositor compositor(RenderOptions{false});
        for (const Case &c : cases) {
            const TimelineState state = stylizeState(c.type, c.params);
            QVERIFY2(state.clips.first().effect(c.type), c.type);
            const QImage cpu = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
            QString renderer;
            const QImage gpu = exported(state, 0, 10, QString("stylize-%1.mp4").arg(c.type), &renderer);
            QVERIFY2(!gpu.isNull(), c.type);
            const double difference = meanDifference(cpu, gpu);
            // Replicate's tiny tiles are the finest detail here, and H.264
            // at 64 × 48 smears them a little more than the rest.
            const double allowed = QByteArray(c.type) == "replicate" ? 13 : 10;
            QVERIFY2(difference < allowed, qPrintable(QString("%1 differs by %2 on %3").arg(c.type).arg(difference).arg(renderer)));
        }
        // With room around the layer for a blur, and a drop shadow cast by
        // what a wipe and a color key leave.
        TimelineState state = stylizeState("linearWipe", {{"completion", 40}, {"feather", 4}});
        const int id = state.clips.first().id;
        setScale(state.find(id), 60);
        for (const char *type : {"nonRedKey", "blur", "dropShadow"})
            QVERIFY2(state.addEffect(id, type), type);
        state.find(id)->effect("blur")->params["blurriness"] = Param{4, {}};
        state.find(id)->effect("dropShadow")->params["distance"] = Param{8, {}};
        state.find(id)->effect("dropShadow")->params["opacity"] = Param{100, {}};
        const QImage cpu = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QString renderer;
        const QImage gpu = exported(state, 0, 10, "stylize-padded.mp4", &renderer);
        QVERIFY(!gpu.isNull());
        const double difference = meanDifference(cpu, gpu);
        QVERIFY2(difference < 10, qPrintable(QString("padded differs by %1 on %2").arg(difference).arg(renderer)));
    }

    void stylizeEffectsLook()
    {
        // A big picture goes through in bands, every row of it: Replicate
        // once over gives it back as it was.
        {
            QImage big(1920, 1080, QImage::Format_RGBA8888_Premultiplied);
            for (int y = 0; y < big.height(); ++y)
                for (int x = 0; x < big.width(); ++x)
                    big.setPixel(x, y, qRgba(x % 256, y % 256, (x + y) % 256, 255));
            QImage out = big;
            StyleOp once;
            once.kind = StyleOp::Replicate;
            once.p[0] = 1;
            stylize::apply(out, {once});
            QVERIFY(meanDifference(out, big) < 0.5);
            for (const int y : {0, 134, 135, 539, 540, 1079})
                QCOMPARE(QColor(out.pixel(700, y)).green(), y % 256);
        }
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        Compositor compositor(RenderOptions{false});
        auto render = [&](const char *type, const QMap<QString, double> &params, qint64 frame = 5) {
            return Compositor::flatten(compositor.layers(stylizeState(type, params), frame, 1.0), QSize(64, 48));
        };
        // Find Edges: flat areas go white, the box's outline dark.
        QImage image = render("findEdges", {});
        QVERIFY(QColor(image.pixel(30, 24)).value() > 230);
        QVERIFY(QColor(image.pixel(20, 24)).value() < 200);
        // Replicate 2: the box shows up in each quarter.
        image = render("replicate", {{"count", 2}});
        QVERIFY(QColor(image.pixel(16, 12)).value() > 230 && QColor(image.pixel(48, 36)).value() > 230);
        // Linear Wipe at 50% and 90°: the left half is gone, the right stays.
        image = render("linearWipe", {{"completion", 50}});
        QVERIFY(QColor(image.pixel(10, 5)).value() < 10);
        QVERIFY(QColor(image.pixel(54, 5)).value() > 60);
        // Block Dissolve at 100% leaves nothing; at 0% everything.
        QVERIFY(QColor(render("blockDissolve", {{"completion", 100}}).pixel(30, 24)).value() < 10);
        QVERIFY(QColor(render("blockDissolve", {{"completion", 0}}).pixel(30, 24)).value() > 230);
        // Venetian Blinds halfway: some rows gone, some kept.
        image = render("venetianBlinds", {{"completion", 50}, {"width", 8}, {"direction", 90}});
        int gone = 0;
        for (int y = 0; y < 48; ++y)
            gone += QColor(image.pixel(30, y)).value() < 10;
        QVERIFY2(gone > 16 && gone < 32, qPrintable(QString::number(gone)));
        // Edge Feather darkens the corners, not the middle.
        image = render("edgeFeather", {{"amount", 20}});
        QVERIFY(QColor(image.pixel(1, 1)).value() < 30 && QColor(image.pixel(32, 24)).value() > 230);
        // Strobe Light flashes its color during the strobe and not between.
        image = render("strobeLight", {{"duration", 0.2}, {"period", 0.5}}, 1);
        QVERIFY(QColor(image.pixel(5, 5)).value() > 230 && QColor(image.pixel(5, 5)).saturation() < 20);
        image = render("strobeLight", {{"duration", 0.2}, {"period", 0.5}}, 3);
        QVERIFY(QColor(image.pixel(5, 5)).saturation() > 100);
        QVERIFY(stylize::strobeOn(0.01, 0.1, 1, 0) && !stylize::strobeOn(0.5, 0.1, 1, 0));
        // Circle: white in the middle, the corner untouched.
        image = render("circle", {{"radius", 10}});
        QVERIFY(QColor(image.pixel(32, 24)).value() > 230 && QColor(image.pixel(2, 2)).saturation() > 100);
        // Convolution with the identity kernel changes nothing.
        const QImage plain = render("removeMatte", {});
        QVERIFY(meanDifference(render("convolutionKernel", {}), plain) < 1);
        // Horizontal Hold by half a frame moves the box to the edges.
        image = render("horizontalHold", {{"offset", 50}});
        QVERIFY(QColor(image.pixel(1, 24)).value() > 230 && QColor(image.pixel(32, 24)).value() < 230);
        // The catalog lists them where Premiere does.
        QCOMPARE(effects::find("findEdges")->category, QString("Video Effects/Stylize"));
        QCOMPARE(effects::find("linearWipe")->category, QString("Video Effects/Transition"));
        QCOMPARE(effects::find("venetianBlinds")->category, QString("Video Effects/Obsolete"));
        // Write-on on transparent: the brush's path so far, nothing else.
        {
            TimelineState state = stylizeState("writeOn", {{"style", 1}, {"size", 6}});
            Effect *write = state.find(state.clips.first().id)->effect("writeOn");
            write->params["x"].setKey(0, -24);
            write->params["x"].setKey(8, 24);
            const QImage early = Compositor::flatten(compositor.layers(state, 4, 1.0), QSize(64, 48));
            QVERIFY(QColor(early.pixel(10, 24)).value() > 200 && QColor(early.pixel(54, 24)).value() < 20);
            QVERIFY(QColor(early.pixel(32, 5)).value() < 20);
            const QImage late = Compositor::flatten(compositor.layers(state, 9, 1.0), QSize(64, 48));
            QVERIFY(QColor(late.pixel(54, 24)).value() > 200);
            QString renderer;
            const QImage gpu = exported(state, 0, 10, "write-on.mp4", &renderer);
            QVERIFY(!gpu.isNull());
            QVERIFY2(QColor(gpu.pixel(10, 24)).value() > 180 && QColor(gpu.pixel(32, 5)).value() < 40, qPrintable(renderer));
        }
        // Paint Bucket from the middle fills the white box and nothing else.
        image = render("paintBucket", {});
        QVERIFY(QColor(image.pixel(32, 24)).red() > 200 && QColor(image.pixel(32, 24)).green() < 60);
        QVERIFY(QColor(image.pixel(5, 40)).blue() > 60);
        QVERIFY(QColor(render("paintBucket", {{"invert", 1}}).pixel(32, 24)).green() > 200);
        // Camera View turned to the side narrows the picture into its frame.
        image = render("cameraView", {{"longitude", 60}});
        QVERIFY(QColor(image.pixel(1, 24)).value() < 10 && QColor(image.pixel(32, 24)).value() > 200);
        QVERIFY(meanDifference(render("cameraView", {}), plain) < 2);
        QVERIFY(stylize::handles("roughenEdges") && !stylize::handles("blur"));
    }

    void timeAndBurnInEffects()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // colors.mp4: a second each of red, green and blue.
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false, true, false).first();
        const qint64 second = std::llround(state.fps());
        Compositor compositor(RenderOptions{false});
        auto at = [&](qint64 frame) {
            return QColor(Compositor::flatten(compositor.layers(state, frame, 1.0), QSize(64, 36)).pixel(32, 18));
        };
        QVERIFY(at(second * 3 / 2).green() > 150 && at(second * 3 / 2).red() < 80);
        // Posterize Time at half a frame a second holds the first frame for two seconds.
        QVERIFY(state.addEffect(id, "posterizeTime"));
        state.find(id)->effect("posterizeTime")->params["rate"] = Param{0.5, {}};
        QColor c = at(second * 3 / 2);
        QVERIFY2(c.red() > 150 && c.green() < 80, qPrintable(c.name()));
        state.find(id)->effects.removeLast();

        // Echo, half a second back, added: green plus red is yellow.
        QVERIFY(state.addEffect(id, "echo"));
        Effect *echo = state.find(id)->effect("echo");
        echo->params["time"] = Param{-0.5, {}};
        c = at(second * 13 / 10);
        QVERIFY2(c.red() > 150 && c.green() > 150 && c.blue() < 80, qPrintable(c.name()));
        // Maximum of red and green is yellow too; Minimum is black.
        echo->params["operator"] = Param{2, {}};
        c = at(second * 13 / 10);
        QVERIFY2(c.value() < 60, qPrintable(c.name()));
        // Composite In Back shows the current frame over the echo.
        echo->params["operator"] = Param{4, {}};
        c = at(second * 13 / 10);
        QVERIFY2(c.green() > 150 && c.red() < 80, qPrintable(c.name()));
        // The GPU stacks the same frames.
        echo->params["operator"] = Param{0, {}};
        QString renderer;
        const QImage gpu = exported(state, second, second * 16 / 10, "echo.mp4", &renderer);
        QVERIFY(!gpu.isNull());
        const QColor g(gpu.pixel(gpu.width() / 2, gpu.height() / 2));
        QVERIFY2(g.red() > 150 && g.green() > 150, qPrintable(g.name() + " " + renderer));
        state.find(id)->effects.removeLast();
        QVERIFY(state.addEffect(id, "ghosting"));
        QVERIFY(at(second * 3 / 2).green() > 100);
        state.find(id)->effects.removeLast();

        // Simple Text draws its words over the clip where it's placed.
        QVERIFY(state.addEffect(id, "simpleText"));
        Effect *text = state.find(id)->effect("simpleText");
        text->strings["text"] = "WWWWWWWW";
        text->params["size"] = Param{60, {}};
        text->params["background"] = Param{100, {}};
        QImage frame = Compositor::flatten(compositor.layers(state, second / 2, 1.0), QSize(160, 90));
        // A band of rows around the middle: each system's font sets the
        // glyphs a little higher or lower.
        int dark = 0, white = 0;
        for (int y = 39; y <= 51; y += 3)
            for (int x = 40; x < 120; ++x) {
                const QColor p(frame.pixel(x, y));
                dark += p.value() < 100;
                white += p.value() > 140 && p.saturation() < 80;
            }
        QVERIFY2(dark > 2 && white > 5, qPrintable(QString("%1 %2").arg(dark).arg(white)));
        QVERIFY(QColor(frame.pixel(5, 5)).red() > 150); // the clip elsewhere
        // Timecode burn-in in its box near the bottom.
        state.find(id)->effects.removeLast();
        QVERIFY(state.addEffect(id, "timecode"));
        frame = Compositor::flatten(compositor.layers(state, second / 2, 1.0), QSize(160, 90));
        int boxed = 0;
        for (int x = 40; x < 120; ++x)
            boxed += QColor(frame.pixel(x, 76)).red() < 150;
        QVERIFY2(boxed > 10, qPrintable(QString::number(boxed)));
        QVERIFY(QColor(frame.pixel(80, 20)).red() > 150);
        QVERIFY(effects::find("metadataBurnIn") && effects::find("clipName"));
    }

    // The effects that read another track: the card on V2 over the red
    // second of colors.mp4 on V1.
    void layerEffectsOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString matte = m_media.filePath("matte.png");
        {
            QImage image(64, 48, QImage::Format_ARGB32);
            image.fill(Qt::transparent);
            QPainter(&image).fillRect(0, 0, 32, 48, Qt::white);
            QVERIFY(image.save(matte));
        }
        struct Case { const char *type; QMap<QString, double> params; QPoint point; QColor expect; };
        const QVector<Case> cases{
            // Crossfade fully to V1: red.
            {"blendLayers", {{"layer", 1}}, {10, 5}, Qt::red},
            // Copy of V1: red.
            {"compoundArithmetic", {{"layer", 1}, {"operator", 0}}, {10, 5}, Qt::red},
            // V1's green channel is empty, so the card disappears, showing V1.
            {"setMatte", {{"layer", 1}, {"channel", 1}}, {32, 24}, Qt::red},
            // Where the card matches V1 (the red corner), it's keyed out.
            {"differenceMatte", {{"layer", 1}, {"tolerance", 20}}, {32, 24}, Qt::white},
            // V1's red is darker than the gradient's midpoint: wiped first.
            {"gradientWipe", {{"layer", 1}, {"completion", 50}}, {32, 24}, Qt::red},
            {"compoundBlur", {{"layer", 1}, {"maximum", 10}}, {32, 24}, Qt::white},
            {"texturize", {{"layer", 1}}, {32, 24}, Qt::white},
            {"calculations", {{"layer", 1}, {"mode", 1}}, {32, 24}, Qt::red},
            // The still's left half keeps the card, the right shows V1.
            {"imageMatteKey", {}, {50, 24}, Qt::red},
            {"imageMatteKey", {}, {30, 24}, Qt::white}};
        Compositor compositor(RenderOptions{false});
        const MediaInfo colors = MediaInfo::probe(m_colors), card = MediaInfo::probe(stylizeCard());
        for (const Case &c : cases) {
            TimelineState state = TimelineState::makeDefault();
            state.place(colors, 0, 1'000'000, 0, 0, 3, false, true, false);
            const int id = state.place(card, -1, -1, 0, 1, 3, false, true, false).first();
            state.width = 64;
            state.height = 48;
            QVERIFY2(state.addEffect(id, c.type), c.type);
            Effect *e = state.find(id)->effect(c.type);
            for (auto it = c.params.begin(); it != c.params.end(); ++it)
                e->params[it.key()] = Param{it.value(), {}};
            e->strings["image"] = matte;
            const QColor cpu = Compositor::flatten(compositor.layers(state, 3, 1.0), QSize(64, 48)).pixelColor(c.point);
            auto near = [&](const QColor &x) {
                return std::abs(x.red() - c.expect.red()) < 70 && std::abs(x.green() - c.expect.green()) < 70
                       && std::abs(x.blue() - c.expect.blue()) < 70;
            };
            QVERIFY2(near(cpu), qPrintable(QString("%1 cpu %2").arg(c.type, cpu.name())));
            QString renderer;
            const QImage gpu = exported(state, 0, 6, QString("layer-%1.mp4").arg(c.type), &renderer);
            QVERIFY(!gpu.isNull());
            QVERIFY2(near(gpu.pixelColor(c.point)), qPrintable(QString("%1 %2 %3").arg(c.type, gpu.pixelColor(c.point).name(), renderer)));
        }
    }

    void radialShadowCastsAway()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString white = m_media.filePath("white.mp4");
        if (!QFileInfo::exists(white))
            QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=white:s=64x48:r=10:d=1", "-c:v", "libx264", "-pix_fmt", "yuv420p", white}));
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(white), -1, -1, 0, 0, 3, false, true, false).first();
        setScale(state.find(id), 50); // 16..48 by 12..36
        QVERIFY(state.addEffect(id, "radialShadow"));
        Effect *shadow = state.find(id)->effect("radialShadow");
        shadow->params["x"] = Param{-32, {}}; // the light at the top-left corner
        shadow->params["y"] = Param{-24, {}};
        shadow->params["distance"] = Param{30, {}};
        shadow->params["opacity"] = Param{100, {}};
        shadow->strings["color"] = "#ff0000";
        Compositor compositor(RenderOptions{false});
        auto check = [](const QImage &image, const QString &what) {
            const QColor away(image.pixel(50, 38)), toward(image.pixel(14, 10)), inside(image.pixel(32, 24));
            const QString detail = what + " " + away.name() + " " + toward.name() + " " + inside.name();
            QVERIFY2(away.red() > 150 && away.green() < 80, qPrintable(detail));
            QVERIFY2(toward.red() < 60, qPrintable(detail));
            QVERIFY2(inside.green() > 200, qPrintable(detail));
        };
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), "cpu");
        QString renderer;
        check(exported(state, 0, 10, "radial-shadow.mp4", &renderer), "export " + renderer);
        // A shadow takes the shape stylize passes leave: wiped away, the
        // layer casts nothing.
        QVERIFY(state.addEffect(id, "linearWipe"));
        state.find(id)->effect("linearWipe")->params["completion"] = Param{100, {}};
        auto gone = [](const QImage &image, const QString &what) {
            const QColor away(image.pixel(50, 38));
            QVERIFY2(away.red() < 60, qPrintable(what + " " + away.name()));
        };
        gone(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), "cpu");
        gone(exported(state, 0, 10, "radial-shadow-wiped.mp4", &renderer), "export " + renderer);
    }

    void autoReframeFollowsTheSubject()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A wide shot with its subject, a white square, near the right edge.
        const QString wide = m_media.filePath("wide.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=0x202020:s=128x72:r=10:d=2,drawbox=x=100:y=26:w=18:h=18:color=white:t=fill",
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", wide}));
        // Into a vertical 9:16 sequence.
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(wide), -1, -1, 0, 0, 3, false, true, false).first();
        state.width = 54;
        state.height = 96;
        QVERIFY(state.addEffect(id, "autoReframe"));
        Compositor compositor(RenderOptions{false});
        const QImage frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(54, 96));
        // Filled top to bottom, and the square in view.
        QVERIFY2(QColor(frame.pixel(27, 2)).value() > 20, qPrintable(QColor(frame.pixel(27, 2)).name()));
        int white = 0;
        for (int x = 0; x < 54; ++x)
            white += QColor(frame.pixel(x, 48)).value() > 200;
        QVERIFY2(white > 12, qPrintable(QString::number(white)));
        const QPointF point = reframe::interest(wide, 0.5, 1);
        QVERIFY2(point.x() > 0.7, qPrintable(QString::number(point.x())));
        // On the monitors it starts centered, analyzes in the background and
        // says when it's done, so they can draw it again.
        const QString copy = m_media.filePath("wide2.mp4");
        QVERIFY(QFile::copy(wide, copy));
        int analyzed = 0;
        reframe::onAnalyzed([&analyzed] { QMetaObject::invokeMethod(qApp, [&analyzed] { ++analyzed; }); });
        state.find(id)->path = copy;
        RenderOptions monitor{false};
        monitor.backgroundJobs = true;
        Compositor live(monitor);
        auto squareX = [&] {
            const QImage image = Compositor::flatten(live.layers(state, 5, 1.0), QSize(54, 96));
            int sum = 0, count = 0;
            for (int x = 0; x < 54; ++x)
                if (QColor(image.pixel(x, 48)).value() > 200)
                    sum += x, ++count;
            return count ? sum / count : -1;
        };
        QCOMPARE(squareX(), -1); // centered: the square is off to the right
        QTRY_VERIFY_WITH_TIMEOUT(analyzed > 0, 20000);
        reframe::onAnalyzed({});
        QVERIFY(squareX() > 10);
    }

    void autoCorrections()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A dull, dark, blue-cast ramp: levels from 40 to 120.
        const QString dull = m_media.filePath("dull.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "gradients=s=64x48:r=10:d=1:c0=0x282838:c1=0x606078:speed=0.0001:x0=0:y0=0:x1=63:y1=0",
                        "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv444p", dull}));
        const MediaInfo info = MediaInfo::probe(dull);
        Compositor compositor(RenderOptions{false});
        auto render = [&](const char *type, const QMap<QString, double> &params) {
            TimelineState state = TimelineState::makeDefault();
            state.width = 64;
            state.height = 48;
            const int id = state.place(info, -1, -1, 0, 0, 3, false, true, false).first();
            if (type) {
                state.addEffect(id, type);
                for (auto it = params.begin(); it != params.end(); ++it)
                    state.find(id)->effect(type)->params[it.key()] = Param{it.value(), {}};
            }
            return Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        };
        const QImage plain = render(nullptr, {});
        QVERIFY(QColor(plain.pixel(1, 24)).value() < 70 && QColor(plain.pixel(62, 24)).value() < 140);
        // Auto Levels and Auto Contrast stretch the range to black and white.
        for (const char *type : {"autoLevels", "autoContrast", "autoColor"}) {
            const QImage image = render(type, {});
            // The darkest channel reaches black and the brightest white.
            QVERIFY2(QColor(image.pixel(1, 24)).red() < 25 && QColor(image.pixel(62, 24)).blue() > 225, type);
        }
        // Auto Levels per channel takes the blue cast out; Contrast keeps it.
        const QColor levelled(render("autoLevels", {}).pixel(32, 24)), contrasted(render("autoContrast", {}).pixel(32, 24));
        QVERIFY2(std::abs(levelled.red() - levelled.blue()) < 25, qPrintable(levelled.name()));
        QVERIFY2(contrasted.blue() - contrasted.red() > 15, qPrintable(contrasted.name()));
        // Blend With Original at 100% changes nothing.
        QVERIFY(meanDifference(render("autoLevels", {{"blend", 100}}), plain) < 3);
        // Equalize spreads the ramp out too; Shadow/Highlight lifts it.
        QVERIFY(QColor(render("equalize", {}).pixel(62, 24)).value() > 200);
        QVERIFY(QColor(render("shadowHighlight", {{"auto", 0}, {"shadow", 100}}).pixel(20, 24)).value()
                > QColor(plain.pixel(20, 24)).value() + 10);
    }

    // Phone video, stored on its side and turned when shown: the passes work
    // on the picture as it's shown, on both renderers.
    void stylizeOnTurnedVideo()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString plain = m_media.filePath("quarter.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=red:s=64x48:r=10:d=1,drawbox=x=0:y=0:w=32:h=24:color=blue:t=fill",
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", plain}));
        struct Case { const char *type; QMap<QString, double> params; };
        const QVector<Case> cases{{"linearWipe", {{"completion", 40}, {"angle", 90}}},
                                  {"horizontalHold", {{"offset", 25}}},
                                  {"radialWipe", {{"completion", 30}, {"x", 10}, {"y", -8}}}};
        Compositor compositor(RenderOptions{false});
        for (const int turn : {90, 180, 270}) {
            const QString turned = m_media.filePath(QString("turned%1.mp4").arg(turn));
            QVERIFY(ffmpeg({"-display_rotation", QString::number(turn), "-i", plain, "-c", "copy", turned}));
            for (const Case &c : cases) {
                TimelineState state = TimelineState::makeDefault();
                const int id = state.place(MediaInfo::probe(turned), -1, -1, 0, 0, 3, false, true, false).first();
                QVERIFY(state.addEffect(id, c.type));
                for (auto it = c.params.begin(); it != c.params.end(); ++it)
                    state.find(id)->effect(c.type)->params[it.key()] = Param{it.value(), {}};
                const QSize size(state.width, state.height);
                const QImage cpu = Compositor::flatten(compositor.layers(state, 5, 1.0), size);
                QString renderer;
                const QImage gpu = exported(state, 0, 10, QString("turned-%1-%2.mp4").arg(turn).arg(c.type), &renderer);
                QVERIFY(!gpu.isNull());
                const double difference = meanDifference(cpu, gpu.scaled(size));
                QVERIFY2(difference < 10, qPrintable(QString("%1 turned %2 differs by %3 on %4").arg(c.type).arg(turn).arg(difference).arg(renderer)));
            }
        }
    }

    void interchangeExports()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const QList<int> first = state.place(info, 0, 1'000'000, 0, 0, 3, false, true, true);
        const QList<int> second = state.place(info, 1'000'000, 3'000'000, 10, 0, 3, false, true, true);
        QVERIFY(state.setTransition(second.first(), true, 4, "dissolve"));
        Marker chapter{5, 0, "Intro", "First, \"quoted\"", 1};
        chapter.type = "Chapter";
        state.markers.append(chapter);

        // EDL: a cut, then a dissolve centered on the cut at frame 10 (two
        // frames each side), and the sound as A events.
        const QString edl = interchange::edl("Test", state);
        QVERIFY2(edl.startsWith("TITLE: Test\nFCM: NON-DROP FRAME\n"), qPrintable(edl));
        QVERIFY2(edl.contains("001  AX       V     C        00:00:00:00 00:00:00:08 00:00:00:00 00:00:00:08"), qPrintable(edl));
        QVERIFY2(edl.contains("002  AX       V     D    004 00:00:00:08 00:00:03:00 00:00:00:08 00:00:03:00"), qPrintable(edl));
        QVERIFY2(edl.contains("003  AX       A     C"), qPrintable(edl));
        QVERIFY(edl.contains("* SOURCE FILE: " + m_colors));

        // Final Cut Pro XML: both clips on V1 and A1, linked, and the dissolve.
        const QString xml = interchange::fcpXml(SequenceSet{1, {{1, state}}}, 1, {{1, "Test"}});
        QXmlStreamReader reader(xml);
        int clipitems = 0, transitions = 0, links = 0, markers = 0;
        while (!reader.atEnd()) {
            if (reader.readNext() == QXmlStreamReader::StartElement) {
                clipitems += reader.name() == u"clipitem";
                transitions += reader.name() == u"transitionitem";
                links += reader.name() == u"link";
                markers += reader.name() == u"marker";
            }
        }
        QVERIFY2(!reader.hasError(), qPrintable(reader.errorString()));
        QCOMPARE(clipitems, 4);
        QCOMPARE(transitions, 1);
        QCOMPARE(links, 8); // each clip names both members of its link, itself included
        QCOMPARE(markers, 1);

        // Markers as CSV, with their type, and back through the project file.
        const QString csv = interchange::markersCsv(state);
        QVERIFY2(csv.contains("Intro,\"First, \"\"quoted\"\"\",00:00:00:05,00:00:00:05,00:00:00:00,Chapter"), qPrintable(csv));
        QVERIFY(interchange::markersHtml("Test", state).contains("<td>Chapter</td>"));
        QCOMPARE(TimelineState::fromJson(state.toJson()).markers.first().type, QString("Chapter"));
    }

    void frameHoldOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(m_colors), -1, -1, 0, 0, 3, false, true, false).first();
        // Frame 25 is blue; a hold on frame 5 keeps the clip red.
        QVERIFY(state.setClipValue(id, "holdAt", 5));
        Compositor compositor(RenderOptions{false});
        const QColor cpu(Compositor::flatten(compositor.layers(state, 25, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(cpu.red() > 180 && cpu.blue() < 80, qPrintable(cpu.name()));
        QString renderer;
        const QColor gpu(exported(state, 20, 30, "hold.mp4", &renderer).pixel(32, 24));
        QVERIFY2(gpu.red() > 180 && gpu.blue() < 80, qPrintable(renderer + " " + gpu.name()));
        // It saves and loads with the project.
        const TimelineState loaded = TimelineState::fromJson(state.toJson());
        QCOMPARE(loaded.find(id)->holdAt, 5.0);
        QVERIFY(state.setClipValue(id, "holdAt", -1));
        const QColor free(Compositor::flatten(compositor.layers(state, 25, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(free.blue() > 180 && free.red() < 80, qPrintable(free.name()));
    }

    void trackMatteKeyOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, 0, 1'000'000, 0, 0, 3, false, true, false);                              // red on V1
        const int green = state.place(info, 1'000'000, 2'000'000, 0, 1, 3, false, true, false).first(); // green on V2
        const int matte = state.placeSynthetic("matte", 0, 2, -1, 10).first();                       // V3
        setScale(state.find(matte), 50);
        QVERIFY(state.addEffect(green, "trackMatte"));
        Effect *key = state.find(green)->effect("trackMatte");
        key->params["matte"] = Param{3, {}};
        Compositor compositor(RenderOptions{false});
        // Green shows inside the matte, red around it; the matte's own blue
        // never shows.
        auto check = [](const QImage &image, bool reversed, const QString &what) {
            const QColor middle(image.pixel(32, 24)), corner(image.pixel(4, 4));
            const QString detail = what + " " + middle.name() + " " + corner.name();
            const QColor &greenSide = reversed ? corner : middle, &redSide = reversed ? middle : corner;
            QVERIFY2(greenSide.green() > 180 && greenSide.red() < 80 && greenSide.blue() < 80, qPrintable(detail));
            QVERIFY2(redSide.red() > 180 && redSide.green() < 80 && redSide.blue() < 80, qPrintable(detail));
        };
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), false, "cpu");
        QString renderer;
        check(exported(state, 0, 10, "matte.mp4", &renderer), false, "gpu " + renderer);
        key->params["reverse"] = Param{1, {}};
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), true, "cpu reversed");
        check(exported(state, 0, 10, "matte-reversed.mp4"), true, "gpu reversed");
        // Luma: the blue matte is dark, so little of the green gets through.
        key->params["reverse"] = Param{0, {}};
        key->params["composite"] = Param{1, {}};
        const QColor luma(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(luma.red() > 100 && luma.green() < 150, qPrintable(luma.name()));
    }

    // Every two-sided transition drawn by both renderers from the same two
    // pictures: the software path checked against what it must show, the
    // GPU (when this machine has one) against the software path.
    void videoTransitionsOnBothRenderers()
    {
        // Two busy pictures, so a move or a turn shows in the pixels.
        auto pattern = [](QColor base, QColor stripe) {
            QImage image(192, 108, QImage::Format_ARGB32_Premultiplied);
            for (int y = 0; y < 108; ++y)
                for (int x = 0; x < 192; ++x)
                    image.setPixelColor(x, y, y >= 50 && y < 56 ? stripe.darker() : x % 24 < 8 ? stripe : base);
            return image;
        };
        const QImage red = pattern(QColor(220, 40, 30), QColor(250, 200, 40));
        const QImage blue = pattern(QColor(30, 60, 220), QColor(40, 220, 230));
        auto side = [](const QImage &image) {
            auto frame = std::make_shared<FrameLayers>();
            frame->width = 192;
            frame->height = 108;
            frame->transparent = true;
            Layer layer;
            layer.kind = Layer::Image;
            layer.image = image;
            layer.size = QSizeF(192, 108);
            layer.center = QPointF(96, 54);
            frame->layers.append(layer);
            return frame;
        };
        auto frameFor = [&](const QString &type, double t, const QVariantMap &settings = {}) {
            FrameLayers frame;
            frame.width = 192;
            frame.height = 108;
            Layer layer;
            layer.kind = Layer::Transition;
            layer.size = QSizeF(192, 108);
            layer.center = QPointF(96, 54);
            layer.from = side(red);
            layer.to = side(blue);
            layer.transition = transitions::paramsFor(type, settings, t);
            frame.layers.append(layer);
            return frame;
        };
        const QSize size(192, 108);
        // The share of pixels further than `tolerance` apart in any channel.
        auto differing = [](const QImage &a, const QImage &b, int tolerance) {
            int count = 0;
            for (int y = 0; y < a.height(); ++y)
                for (int x = 0; x < a.width(); ++x) {
                    const QRgb p = a.pixel(x, y), q = b.pixel(x, y);
                    if (std::abs(qRed(p) - qRed(q)) > tolerance || std::abs(qGreen(p) - qGreen(q)) > tolerance
                        || std::abs(qBlue(p) - qBlue(q)) > tolerance)
                        ++count;
                }
            return double(count) / (a.width() * a.height());
        };

        // The GPU, offscreen, when there is one: Vulkan under a window
        // system (the offscreen platform has none, so only the CPU is checked).
#if QT_CONFIG(vulkan) && defined(Q_OS_LINUX)
        std::unique_ptr<QVulkanInstance> vulkan;
#endif
        std::unique_ptr<QRhi> rhi;
        std::unique_ptr<GpuRenderer> gpu;
#if QT_CONFIG(vulkan) && defined(Q_OS_LINUX)
        if (QGuiApplication::platformName() != "offscreen") {
            vulkan = std::make_unique<QVulkanInstance>();
            vulkan->setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
            if (vulkan->create()) {
                QRhiVulkanInitParams params;
                params.inst = vulkan.get();
                rhi.reset(QRhi::create(QRhi::Vulkan, &params));
            }
        }
#endif
        if (rhi)
            gpu = std::make_unique<GpuRenderer>(rhi.get());
        std::unique_ptr<QRhiTexture> texture;
        std::unique_ptr<QRhiTextureRenderTarget> target;
        std::unique_ptr<QRhiRenderPassDescriptor> pass;
        if (gpu && gpu->isValid()) {
            texture.reset(rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
            texture->create();
            target.reset(rhi->newTextureRenderTarget({QRhiColorAttachment(texture.get())}));
            pass.reset(target->newCompatibleRenderPassDescriptor());
            target->setRenderPassDescriptor(pass.get());
            target->create();
        }
        auto onGpu = [&](const FrameLayers &frame) {
            QRhiCommandBuffer *cb = nullptr;
            if (!target || rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
                return QImage();
            gpu->render(cb, target.get(), frame, QRectF(QPointF(0, 0), QSizeF(size)), Qt::black);
            QRhiReadbackResult result;
            QRhiResourceUpdateBatch *readback = rhi->nextResourceUpdateBatch();
            readback->readBackTexture({texture.get()}, &result);
            cb->resourceUpdate(readback);
            rhi->endOffscreenFrame();
            QImage image(reinterpret_cast<const uchar *>(result.data.constData()), size.width(), size.height(),
                         QImage::Format_RGBA8888_Premultiplied);
            image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            return rhi->isYUpInFramebuffer() ? image.flipped(Qt::Vertical) : image;
        };

        const QString dump = qEnvironmentVariable("A1EDIT_DUMP");
        int checked = 0;
        for (const transitions::Info &info : transitions::all()) {
            if (!info.video || !info.listed || info.kind == 0)
                continue;
            ++checked;
            // The software path starts on the outgoing picture, ends on the
            // incoming one and is somewhere between half way.
            const QImage start = Compositor::flatten(frameFor(info.type, 0.0), size);
            const QImage end = Compositor::flatten(frameFor(info.type, 1.0), size);
            const QImage middle = Compositor::flatten(frameFor(info.type, 0.5), size);
            if (!dump.isEmpty())
                middle.save(dump + "/" + info.type + "-cpu.png");
            QVERIFY2(differing(start, red, 24) < 0.02, qPrintable(info.type + " start " + QString::number(differing(start, red, 24))));
            QVERIFY2(differing(end, blue, 24) < 0.02, qPrintable(info.type + " end " + QString::number(differing(end, blue, 24))));
            QVERIFY2(differing(middle, red, 24) > 0.1 && differing(middle, blue, 24) > 0.1, qPrintable(info.type + " middle"));
            if (!target)
                continue;
            for (const double t : {0.3, 0.5, 0.8}) {
                const FrameLayers frame = frameFor(info.type, t, {{"border", 6}, {"borderColor", "#ffffff"}});
                const QImage cpu = Compositor::flatten(frame, size), onCard = onGpu(frame);
                QVERIFY2(!onCard.isNull(), qPrintable(info.type));
                if (!dump.isEmpty() && t == 0.5)
                    onCard.save(dump + "/" + info.type + "-gpu.png");
                const double share = differing(cpu, onCard, 40);
                QVERIFY2(share < 0.03, qPrintable(QString("%1 at %2: %3 of the pixels differ").arg(info.type).arg(t).arg(share)));
            }
        }
        QCOMPARE(checked, 42);
        target.reset();
        pass.reset();
        texture.reset();
        gpu.reset();
        rhi.reset();
    }

    // The Color panel's Adjustments: a Color Mode effect with masks of its
    // own grades as a layer pass, the same on the CPU and (when this
    // machine has one) the GPU; masks combine in order; the Sequence Style
    // grades every track; projects keep both.
    void colorAdjustmentsOnBothRenderers()
    {
        // A hue sweep across, darker toward the bottom, on a gray band.
        QImage picture(192, 108, QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < 108; ++y)
            for (int x = 0; x < 192; ++x)
                picture.setPixelColor(x, y, y >= 90 ? QColor(128, 128, 128)
                                                    : QColor::fromHsvF(x / 192.0, 0.8, 1.0 - y / 180.0));
        Effect adjust = effects::make("colorMode");
        adjust.params["exposure"] = Param{1, {}};
        adjust.params["saturation"] = Param{0.3, {}};
        adjust.params["hueShift1"] = Param{40, {}};
        adjust.params["sharpness"] = Param{0.5, {}};
        Effect ellipse = effects::make("colorMask");
        ellipse.params["maskShape"] = Param{1, {}};
        ellipse.params["maskX"] = Param{30, {}};
        ellipse.params["maskWidth"] = Param{40, {}};
        ellipse.params["maskHeight"] = Param{60, {}};
        ellipse.params["maskFeather"] = Param{0, {}};
        Effect hsl = effects::make("colorMask");
        hsl.params["maskKind"] = Param{1, {}};
        hsl.params["hueCenter"] = Param{240, {}};
        hsl.params["hueRange"] = Param{60, {}};
        Effect rect = effects::make("colorMask");
        rect.params["maskShape"] = Param{2, {}};
        rect.params["maskX"] = Param{30, {}};
        rect.params["maskY"] = Param{20, {}};
        rect.params["maskWidth"] = Param{20, {}};
        rect.params["maskHeight"] = Param{20, {}};
        rect.params["maskFeather"] = Param{0, {}};
        rect.params["blend"] = Param{1, {}}; // Subtract
        auto frameWith = [&](const QVector<const Effect *> &masks) {
            FrameLayers frame;
            frame.width = 192;
            frame.height = 108;
            Layer layer;
            layer.kind = Layer::Image;
            layer.image = picture;
            layer.size = QSizeF(192, 108);
            layer.center = QPointF(96, 54);
            layerfx::addColorAdjust(layer.fx, adjust, masks, 0, layer.size);
            frame.layers.append(layer);
            return frame;
        };
        const QSize size(192, 108);
        const FrameLayers masked = frameWith({&ellipse, &hsl, &rect});
        QCOMPARE(masked.layers.first().fx.size(), 1);
        QCOMPARE(masked.layers.first().fx.first().channels.size(), 2);
        const QImage cpu = Compositor::flatten(masked, size);
        const QImage plain = picture.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        auto changed = [&](const QImage &image, int x, int y) {
            const QRgb a = image.pixel(x, y), b = plain.pixel(x, y);
            return std::abs(qRed(a) - qRed(b)) + std::abs(qGreen(a) - qGreen(b)) + std::abs(qBlue(a) - qBlue(b)) > 30;
        };
        // Inside the ellipse (left), graded; the subtracted square in it
        // (its top) is not; the blues (hue 240, two thirds across) are by
        // the HSL key; the reds on the right outside every mask are not.
        QVERIFY(changed(cpu, 57, 60));
        QVERIFY(!changed(cpu, 57, 22));
        QVERIFY(changed(cpu, 128, 40));
        QVERIFY(!changed(cpu, 185, 40));
        // Without masks the whole picture grades.
        const QImage everywhere = Compositor::flatten(frameWith({}), size);
        QVERIFY(changed(everywhere, 185, 40) && changed(everywhere, 57, 22));

        // The GPU, offscreen, when there is one (as videoTransitionsOnBothRenderers).
#if QT_CONFIG(vulkan) && defined(Q_OS_LINUX)
        std::unique_ptr<QVulkanInstance> vulkan;
#endif
        std::unique_ptr<QRhi> rhi;
#if QT_CONFIG(vulkan) && defined(Q_OS_LINUX)
        if (QGuiApplication::platformName() != "offscreen") {
            vulkan = std::make_unique<QVulkanInstance>();
            vulkan->setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
            if (vulkan->create()) {
                QRhiVulkanInitParams params;
                params.inst = vulkan.get();
                rhi.reset(QRhi::create(QRhi::Vulkan, &params));
            }
        }
#endif
        if (rhi) {
            auto gpu = std::make_unique<GpuRenderer>(rhi.get());
            QVERIFY(gpu->isValid());
            std::unique_ptr<QRhiTexture> texture(rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
            texture->create();
            std::unique_ptr<QRhiTextureRenderTarget> target(rhi->newTextureRenderTarget({QRhiColorAttachment(texture.get())}));
            std::unique_ptr<QRhiRenderPassDescriptor> pass(target->newCompatibleRenderPassDescriptor());
            target->setRenderPassDescriptor(pass.get());
            target->create();
            auto onGpu = [&](const FrameLayers &frame) {
                QRhiCommandBuffer *cb = nullptr;
                if (rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
                    return QImage();
                gpu->render(cb, target.get(), frame, QRectF(QPointF(0, 0), QSizeF(size)), Qt::black);
                QRhiReadbackResult result;
                QRhiResourceUpdateBatch *readback = rhi->nextResourceUpdateBatch();
                readback->readBackTexture({texture.get()}, &result);
                cb->resourceUpdate(readback);
                rhi->endOffscreenFrame();
                QImage image(reinterpret_cast<const uchar *>(result.data.constData()), size.width(), size.height(),
                             QImage::Format_RGBA8888_Premultiplied);
                image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                return rhi->isYUpInFramebuffer() ? image.flipped(Qt::Vertical) : image;
            };
            auto differing = [](const QImage &a, const QImage &b, int tolerance) {
                int count = 0;
                for (int y = 0; y < a.height(); ++y)
                    for (int x = 0; x < a.width(); ++x) {
                        const QRgb p = a.pixel(x, y), q = b.pixel(x, y);
                        if (std::abs(qRed(p) - qRed(q)) > tolerance || std::abs(qGreen(p) - qGreen(q)) > tolerance
                            || std::abs(qBlue(p) - qBlue(q)) > tolerance)
                            ++count;
                    }
                return double(count) / (a.width() * a.height());
            };
            const QString dump = qEnvironmentVariable("A1EDIT_DUMP");
            for (const bool withMasks : {true, false}) {
                const FrameLayers frame = withMasks ? masked : frameWith({});
                const QImage soft = Compositor::flatten(frame, size), card = onGpu(frame);
                QVERIFY(!card.isNull());
                if (!dump.isEmpty()) {
                    soft.save(dump + QString("/adjust-%1-cpu.png").arg(withMasks));
                    card.save(dump + QString("/adjust-%1-gpu.png").arg(withMasks));
                }
                const double share = differing(soft, card, 12);
                QVERIFY2(share < 0.02, qPrintable(QString("masks %1: %2 of the pixels differ").arg(withMasks).arg(share)));
            }
            target.reset();
            pass.reset();
            texture.reset();
            gpu.reset();
            rhi.reset();
        }

        // The model: an Adjustment with a mask on a clip becomes that pass;
        // without its mask it goes into the clip's own table.
        TimelineState state = TimelineState::makeDefault();
        const int id = state.placeSynthetic("bars", 0, 0, -1, 30).value(0);
        QVERIFY(id > 0);
        state.find(id)->effects.append(adjust);
        state.find(id)->effects.append(ellipse);
        QCOMPARE(effects::adjustmentMasks(state.find(id)->effects, int(state.find(id)->effects.size()) - 2).size(), 1);
        Compositor compositor(RenderOptions{false});
        FrameLayers built = compositor.layers(state, 5, 1.0);
        QVERIFY(!built.layers.isEmpty());
        QCOMPARE(built.layers.last().fx.size(), 1);
        state.find(id)->effects.removeLast();
        built = compositor.layers(state, 5, 1.0);
        QCOMPARE(built.layers.last().fx.size(), 0);
        QVERIFY(built.layers.last().color.lut != nullptr);

        // The Sequence Style: an adjustment layer over the tracks, kept by
        // the project file, edited through the same calls as a clip.
        state.find(id)->effects.removeLast();
        QVERIFY(state.find(TimelineState::kStyleClip) == &state.style);
        QVERIFY(state.addEffect(TimelineState::kStyleClip, "colorMode"));
        QVERIFY(state.setParam(TimelineState::kStyleClip, 0, "saturation", 0, 0));
        const FrameLayers styledFrame = compositor.layers(state, 5, 1.0);
        QVERIFY(styledFrame.layers.size() >= 2);
        QCOMPARE(styledFrame.layers.last().kind, Layer::Nested);
        const QImage gray = Compositor::flatten(styledFrame, QSize(64, 36));
        const QColor middle(gray.pixel(32, 18));
        QVERIFY2(std::abs(middle.red() - middle.blue()) < 6 && std::abs(middle.red() - middle.green()) < 6, qPrintable(middle.name()));
        const TimelineState loaded = TimelineState::fromJson(state.toJson());
        QCOMPARE(loaded.style.effects.size(), 1);
        QCOMPARE(loaded.style.effects.first().param("saturation", 0), 0.0);
        QVERIFY(loaded.style == state.style);
    }

    // The dissolves' promises, from two solid pictures: Non-Additive never
    // brightens past the brighter side, Additive adds and clips, Film mixes
    // in linear light.
    void dissolveSemantics()
    {
        auto solid = [](QColor color) {
            QImage image(8, 8, QImage::Format_ARGB32_Premultiplied);
            image.fill(color);
            return image;
        };
        const QImage a = solid(QColor(200, 40, 120)), b = solid(QColor(60, 180, 120));
        auto at = [&](const QString &type, double t, const QImage &from, const QImage &to) {
            return QColor(transitions::render(from, to, transitions::paramsFor(type, {}, t), QSizeF(8, 8)).pixel(4, 4));
        };
        for (const double t : {0.1, 0.3, 0.5, 0.7, 0.9}) {
            const QColor c = at("nonAdditive", t, a, b);
            QVERIFY2(c.red() <= 200 && c.green() <= 180 && c.blue() <= 120, qPrintable(c.name()));
        }
        // Start and End: a transition can begin part done and end early.
        QCOMPARE(transitions::shapedProgress({{"start", 40}}, 0), 0.4);
        QCOMPARE(transitions::shapedProgress({{"start", 40}, {"end", 60}}, 0.5), 0.5);
        QCOMPARE(transitions::paramsFor("wipe", {{"end", 50}}, 1).progress, 0.5);
        // The previews draw the per-clip dissolves too.
        const QColor mixed(transitions::preview("dissolve", {}, 0.5, solid(Qt::black), solid(Qt::white)).pixel(4, 4));
        QVERIFY(std::abs(mixed.red() - 128) <= 2);
        const QColor dipped(transitions::preview("dipWhite", {}, 0.5, a, b).pixel(4, 4));
        QCOMPARE(dipped, QColor(Qt::white));
        // Half way both sides are at full strength: the brighter of each.
        QCOMPARE(at("nonAdditive", 0.5, a, b), QColor(200, 180, 120));
        QCOMPARE(at("additive", 0.5, a, b), QColor(255, 220, 240));
        const QColor quarter = at("additive", 0.25, a, b); // all of A, half of B
        QVERIFY(std::abs(quarter.red() - 230) <= 1 && std::abs(quarter.green() - 130) <= 1);
        // Film Dissolve: black to white half way is 0.5 in linear light,
        // which is lighter than the 128 a gamma-space mix gives.
        const QColor film = at("film", 0.5, solid(Qt::black), solid(Qt::white));
        QVERIFY2(std::abs(film.red() - 186) <= 2, qPrintable(film.name()));
    }

    // Two-sided transitions on the timeline: the clips either side fold into
    // one layer, the settings steer it, a free end runs into what's below,
    // and the settings survive saving.
    void transitionsOnTheTimeline()
    {
        TimelineState state = TimelineState::makeDefault();
        const int red = state.placeSynthetic("matte", 0, 0, -1, 10).first();
        const int blue = state.placeSynthetic("matte", 10, 0, -1, 10).first();
        state.find(red)->effect("matte")->strings["color"] = "#ff0000";
        state.find(blue)->effect("matte")->strings["color"] = "#0000ff";
        QVERIFY(state.setTransition(blue, true, 6, "push"));
        QCOMPARE(state.find(red)->transOutType, QString("push"));
        Compositor compositor(RenderOptions{false});
        FrameLayers layers = compositor.layers(state, 10, 1.0);
        QCOMPARE(layers.layers.size(), 1);
        QCOMPARE(int(layers.layers[0].kind), int(Layer::Transition));
        QCOMPARE(layers.layers[0].from->layers.size(), 1);
        QCOMPARE(layers.layers[0].to->layers.size(), 1);
        // Frame 10 of a push from the right centered on the cut: 58% done.
        auto colorAt = [&](int x) { return QColor(Compositor::flatten(compositor.layers(state, 10, 1.0), QSize(64, 48)).pixel(x, 24)); };
        QVERIFY(colorAt(5).red() > 200 && colorAt(60).blue() > 200);
        QVERIFY(state.setTransitionSetting(blue, true, "direction", 1)); // from the left
        QCOMPARE(state.find(red)->transOutSettings.value("direction").toInt(), 1);
        QVERIFY(colorAt(5).blue() > 200 && colorAt(60).red() > 200);
        QVERIFY(state.setTransitionSetting(blue, true, "reverse", true)); // back to the right
        QVERIFY(colorAt(5).red() > 200 && colorAt(60).blue() > 200);
        // Outside the transition each clip draws as itself.
        QCOMPARE(int(compositor.layers(state, 2, 1.0).layers[0].kind), int(Layer::Solid));

        // Alignment: centered the push starts 3 frames before the cut; at
        // Start at Cut it starts on the cut, at End at Cut it ends there.
        QCOMPARE(clipSpan(state, *state.find(blue)).from, qint64(7));
        QVERIFY(state.setTransitionSetting(blue, true, "alignment", 1));
        QCOMPARE(clipSpan(state, *state.find(blue)).from, qint64(10));
        QCOMPARE(clipSpan(state, *state.find(red)).to, qint64(16));
        QCOMPARE(int(compositor.layers(state, 9, 1.0).layers[0].kind), int(Layer::Solid));
        QCOMPARE(int(compositor.layers(state, 15, 1.0).layers[0].kind), int(Layer::Transition));
        QVERIFY(state.setTransitionSetting(blue, true, "alignment", 2));
        QCOMPARE(clipSpan(state, *state.find(blue)).from, qint64(4));
        QCOMPARE(int(compositor.layers(state, 10, 1.0).layers[0].kind), int(Layer::Solid));
        QVERIFY(state.setTransitionSetting(blue, true, "alignment", 3));
        QVERIFY(state.setTransitionSetting(blue, true, "lead", 2));
        QCOMPARE(transitionLead(*state.find(red), false), qint64(2));
        QCOMPARE(clipSpan(state, *state.find(blue)).from, qint64(8));

        // Saved and opened again with its settings.
        const TimelineState reopened = TimelineState::fromJson(state.toJson());
        QCOMPARE(reopened.find(blue)->transInSettings.value("direction").toInt(), 1);
        QCOMPARE(reopened.find(blue)->transInSettings.value("reverse").toBool(), true);
        // Another transition starts from its defaults, on the same alignment.
        QVERIFY(state.setTransition(blue, true, 6, "irisRound"));
        QCOMPARE(state.find(blue)->transInSettings.keys(), QStringList({"alignment", "lead"}));
        QCOMPARE(state.find(red)->transOutSettings.keys(), QStringList({"alignment", "lead"}));
        QCOMPARE(QColor(Compositor::flatten(compositor.layers(state, 10, 1.0), QSize(64, 48)).pixel(32, 24)).blue(), 255);

        // A free end on V2 runs into V1 below: an iris closing on the
        // white matte shows the red underneath at the edges.
        QVERIFY(state.setTransition(blue, true, 0));
        const int top = state.placeSynthetic("matte", 0, 1, -1, 10).first();
        state.find(top)->effect("matte")->strings["color"] = "#ffffff";
        QVERIFY(state.setTransition(top, false, 6, "irisRound"));
        QVERIFY(state.setTransitionSetting(top, false, "reverse", true));
        const QImage closing = Compositor::flatten(compositor.layers(state, 7, 1.0), QSize(64, 48));
        QCOMPARE(QColor(closing.pixel(32, 24)), QColor(Qt::white));
        QVERIFY(QColor(closing.pixel(1, 1)).red() == 255 && QColor(closing.pixel(1, 1)).green() == 0);

        // Dip to Black on an upper track darkens the tracks below too.
        TimelineState dip = TimelineState::makeDefault();
        const int under = dip.placeSynthetic("matte", 0, 0, -1, 20).first();
        dip.find(under)->effect("matte")->strings["color"] = "#ffffff";
        const int over = dip.placeSynthetic("matte", 10, 1, -1, 10).first();
        QVERIFY(dip.setTransition(over, true, 6, "dipBlack"));
        const QColor dark(Compositor::flatten(compositor.layers(dip, 11, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(dark.value() < 120, qPrintable(dark.name()));
    }

    void morphCutRendersInBetweens()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString previous = Compositor::cacheDirectoryPath();
        Compositor::setCacheDirectory(m_media.filePath("morphcache"));
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.width = 64;
        state.height = 48;
        state.place(info, 0, 500'000, 0, 0, 3, false, true, false);
        const int blue = state.place(info, 2'500'000, 3'000'000, 5, 0, 3, false, true, false).first();
        QVERIFY(state.setTransition(blue, true, 6, "morphCut"));
        // Not made yet: the held frames cross-fade, and the job is listed
        // for export.
        QVector<MediaJob> missing = Compositor::missingJobs(single(state), 0, state.duration());
        QCOMPARE(missing.size(), 1);
        QCOMPARE(missing[0].kind, MediaJob::MorphCut);
        QCOMPARE(missing[0].frames, 5);
        QCOMPARE(missing[0].width, 64);
        Compositor compositor(RenderOptions{false});
        QVERIFY(compositor.layers(state, 5, 1.0).layers[1].opacity < 0.9);
        QString error;
        QVERIFY2(MediaJobs::runNow(missing[0], [](double) { return true; }, &error), qPrintable(error));
        QVERIFY(Compositor::missingJobs(single(state), 0, state.duration()).isEmpty());
        // Six pictures (the clip is five frames long, so the transition is too), red to blue.
        VideoDecoder render(missing[0].output, false);
        const QColor first(render.frameAt(25'000).pixel(32, 24)), last(render.frameAt(1'000'000 + 25'000).pixel(32, 24));
        QVERIFY2(first.red() > 180 && first.blue() < 80, qPrintable(first.name()));
        QVERIFY2(last.blue() > 180 && last.red() < 80, qPrintable(last.name()));
        // Now the incoming side shows them at full strength over the
        // outgoing one: red-ish early on, blue by the end.
        const FrameLayers early = compositor.layers(state, 3, 1.0);
        QCOMPARE(early.layers.size(), 2);
        QCOMPARE(early.layers[1].opacity, 1.0);
        const QColor a(Compositor::flatten(early, QSize(64, 48)).pixel(32, 24));
        const QColor b(Compositor::flatten(compositor.layers(state, 7, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(a.red() > b.red() && b.blue() > a.blue() && b.blue() > 150, qPrintable(a.name() + " " + b.name()));
        Compositor::setCacheDirectory(previous);
    }

    // Morph Cut tracks the face: a jump cut where the speaker's face moves
    // and shrinks shows one face gliding between the two places, not two
    // ghosts cross-fading.
    void morphCutFollowsFaces()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString previous = Compositor::cacheDirectoryPath();
        Compositor::setCacheDirectory(m_media.filePath("morphfaces"));
        const QImage crew(QFINDTESTDATA("data/apollo11-crew.jpg"));
        QVERIFY(!crew.isNull());
        auto shot = [&](const QRect &where, const QString &name) {
            QImage frame(640, 360, QImage::Format_RGB32);
            frame.fill(QColor(30, 30, 36));
            QPainter p(&frame);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(where, crew, QRect(190, 30, 110, 134));
            p.end();
            const QString png = m_media.filePath(name + ".png"), video = m_media.filePath(name + ".mp4");
            return frame.save(png) && ffmpeg({"-loop", "1", "-i", png, "-t", "1", "-r", "10", "-c:v", "libx264", "-pix_fmt", "yuv420p", video})
                       ? video : QString();
        };
        const QString a = shot(QRect(110, 60, 180, 220), "speaker-a"), b = shot(QRect(250, 80, 160, 196), "speaker-b");
        QVERIFY(!a.isEmpty() && !b.isEmpty());
        const MediaJob job = MediaJob::morphCut(a, 0.5, b, 0.0, 8, 640, 360);
        QString error;
        QVERIFY2(MediaJobs::runNow(job, [](double) { return true; }, &error), qPrintable(error));
        VideoDecoder render(job.output, false);
        auto faceAt = [&](int k) {
            const QVector<QRectF> found = facefind::faces(render.frameAt(qint64(k) * 125'000 + 10'000));
            return found;
        };
        const QVector<QRectF> first = faceAt(0), middle = faceAt(4), last = faceAt(8);
        QVERIFY(first.size() == 1 && last.size() == 1);
        QVERIFY2(std::abs(first[0].center().x() - 200.0 / 640) < 0.05, qPrintable(QString::number(first[0].center().x())));
        QVERIFY2(std::abs(last[0].center().x() - 330.0 / 640) < 0.05, qPrintable(QString::number(last[0].center().x())));
        QVERIFY2(middle.size() == 1, qPrintable(QString::number(middle.size())));
        const double mid = middle[0].center().x(), halfway = (first[0].center().x() + last[0].center().x()) / 2;
        QVERIFY2(std::abs(mid - halfway) < 0.06, qPrintable(QString("%1 %2").arg(mid).arg(halfway)));
        Compositor::setCacheDirectory(previous);
    }

    void pagePeelAndMorphCut()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        QVERIFY(effects::transitionTypes(true).contains("pagePeel"));
        QVERIFY(effects::transitionTypes(true).contains("morphCut"));
        QCOMPARE(effects::transitionName("pagePeel"), QString("Page Peel"));
        QCOMPARE(effects::transitionCategory("morphCut"), QString("Video Transitions/Dissolve"));
        const MediaInfo info = MediaInfo::probe(m_colors);
        // Red until frame 5, then blue, with handles of their own color.
        TimelineState state = TimelineState::makeDefault();
        state.place(info, 0, 500'000, 0, 0, 3, false, true, false);
        const int blue = state.place(info, 2'500'000, 3'000'000, 5, 0, 3, false, true, false).first();
        QVERIFY(state.setTransition(blue, true, 6, "pagePeel"));
        Compositor compositor(RenderOptions{false});
        // Frame 5 of a peel centered on the cut (five frames long, as long
        // as the clip): the corner it started from shows blue, the
        // top-right is still red and past the middle of the diagonal lies
        // the back of the curled page (sampled well inside it, where 4:2:0
        // chroma doesn't bleed red into it).
        auto check = [](const QImage &image, const QString &what) {
            const QColor uncovered(image.pixel(1, 1)), still(image.pixel(62, 1)), flap(image.pixel(46, 34));
            const QString detail = what + " " + uncovered.name() + " " + still.name() + " " + flap.name();
            QVERIFY2(uncovered.blue() > 180 && uncovered.red() < 80, qPrintable(detail));
            QVERIFY2(still.red() > 180 && still.blue() < 80, qPrintable(detail));
            QVERIFY2(flap.red() > 140 && flap.red() < 245 && std::abs(flap.red() - flap.blue()) < 30, qPrintable(detail));
        };
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), "cpu");
        QString renderer;
        const QString out = m_media.filePath("peel.mp4");
        QString error;
        QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, true, {}, &renderer),
                 qPrintable(error));
        check(VideoDecoder(out, false).frameAt(state.framesToUs(5) + 1000), "gpu " + renderer);

        // Morph Cut holds the frames either side of the cut and eases
        // between them with a slight push in.
        QVERIFY(state.setTransition(blue, true, 6, "morphCut"));
        const Clip &incoming = *state.find(blue);
        const Clip &outgoing = *state.adjacentBefore(incoming);
        const EdgeState in = edgeState(state, incoming, 5, false), out2 = edgeState(state, outgoing, 5, false);
        QCOMPARE(in.hold, double(incoming.start));
        QCOMPARE(out2.hold, double(outgoing.end() - 1));
        QVERIFY(in.zoom > 1.0 && out2.zoom > 1.0);
        QVERIFY(in.opacity > 0.3 && in.opacity < 0.9);
        const QColor mid(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(mid.red() > 40 && mid.blue() > 40, qPrintable(mid.name()));
    }

    void opticalFlowRendersInBackground()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString previous = Compositor::cacheDirectoryPath();
        Compositor::setCacheDirectory(m_media.filePath("flowcache"));
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false, true, false).first();
        QVERIFY(state.setSpeed({id}, 0.5, false, true));
        QVERIFY(state.setClipValue(id, "interpolation", 2));
        QCOMPARE(state.find(id)->interpolation, 2);
        // Not made yet: Frame Blending stands in, and the job is listed.
        QVector<MediaJob> missing = Compositor::missingJobs(single(state), 0, state.duration());
        QCOMPARE(missing.size(), 1);
        QCOMPARE(missing[0].kind, MediaJob::OpticalFlow);
        Compositor compositor(RenderOptions{false});
        QVERIFY(compositor.layers(state, 21, 1.0).layers.size() >= 1);
        QString error;
        QVERIFY2(MediaJobs::runNow(missing[0], [](double) { return true; }, &error), qPrintable(error));
        QVERIFY(Compositor::missingJobs(single(state), 0, state.duration()).isEmpty());
        // The render runs at the sequence rate for the slowed-down length.
        const MediaInfo flow = MediaInfo::probe(missing[0].output);
        QVERIFY(flow.valid);
        QVERIFY2(std::abs(flow.durationUs - 2 * info.durationUs) < 400'000, qPrintable(QString::number(flow.durationUs)));
        const Compositor::MediaSource source = Compositor::mediaSource(state, *state.find(id));
        QCOMPARE(source.path, missing[0].output);
        QCOMPARE(source.flowFactor, 0.5);
        // Now one picture per frame, red at the start and blue near the end.
        const FrameLayers start = compositor.layers(state, 2, 1.0);
        QCOMPARE(start.layers.size(), 1);
        const QColor red(Compositor::flatten(start, QSize(64, 48)).pixel(32, 24));
        QVERIFY2(red.red() > 180 && red.green() < 80, qPrintable(red.name()));
        const QColor blue(Compositor::flatten(compositor.layers(state, 56, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(blue.blue() > 180 && blue.red() < 80, qPrintable(blue.name()));
        // Export makes what's missing first.
        QFile::remove(missing[0].output);
        QVERIFY(!exported(state, 0, 10, "flow.mp4").isNull());
        QVERIFY(QFileInfo::exists(missing[0].output));
        Compositor::setCacheDirectory(previous);
    }

    void warpStabilizerAnalyzesInBackground()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString previous = Compositor::cacheDirectoryPath();
        Compositor::setCacheDirectory(m_media.filePath("stabcache"));
        // A test pattern seen through a window that wobbles around.
        const QString shaky = m_media.filePath("shaky.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "testsrc=s=320x240:r=10:d=2",
                        "-vf", "crop=160:120:x='80+30*sin(n*1.7)':y='60+25*cos(n*2.3)'",
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", shaky}));
        const MediaInfo info = MediaInfo::probe(shaky);
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false, true, false).first();
        QVERIFY(state.addEffect(id, "warpStabilizer"));
        QVector<MediaJob> missing = Compositor::missingJobs(single(state), 0, state.duration());
        QCOMPARE(missing.size(), 1);
        QCOMPARE(missing[0].kind, MediaJob::Stabilize);
        QCOMPARE(missing[0].smoothing, 15);
        QVERIFY(missing[0].arguments(1, "x.mp4").join(' ').contains("optzoom=1"));
        // The monitors show the clip with Premiere's banner while it works;
        // export (no background jobs) shows just the clip.
        RenderOptions monitor{false};
        monitor.backgroundJobs = true;
        Compositor live(monitor);
        const FrameLayers analyzing = live.layers(state, 5, 1.0);
        QCOMPARE(analyzing.layers.size(), 2);
        QCOMPARE(analyzing.layers.last().kind, Layer::Image);
        Compositor offline(RenderOptions{false});
        QCOMPARE(offline.layers(state, 5, 1.0).layers.size(), 1);
        QString error;
        QProcess filters;
        filters.start("ffmpeg", {"-hide_banner", "-filters"});
        filters.waitForFinished(5000);
        if (!filters.readAllStandardOutput().contains("vidstabdetect"))
            QSKIP("this ffmpeg is built without vid.stab");
        QVERIFY2(MediaJobs::runNow(missing[0], [](double) { return true; }, &error), qPrintable(error));
        QVERIFY(QFileInfo::exists(missing[0].analysis));
        const MediaInfo stabilized = MediaInfo::probe(missing[0].output);
        QVERIFY(stabilized.valid);
        QVERIFY(std::abs(stabilized.durationUs - info.durationUs) < 300'000);
        QCOMPARE(Compositor::mediaSource(state, *state.find(id)).path, missing[0].output);
        QCOMPARE(live.layers(state, 5, 1.0).layers.size(), 1);
        // Changing the smoothness keeps the analysis and makes a new render.
        state.find(id)->effect("warpStabilizer")->params["smoothness"] = Param{10, {}};
        const QVector<MediaJob> again = Compositor::missingJobs(single(state), 0, state.duration());
        QCOMPARE(again.size(), 1);
        QCOMPARE(again[0].analysis, missing[0].analysis);
        QVERIFY(again[0].output != missing[0].output);
        Compositor::setCacheDirectory(previous);
    }

    void tenBitAndHdrSources()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // 10-bit limited range: 64 is black and 940 white.
        const QMatrix4x4 m = GpuRenderer::yuvMatrix(709, false, 10);
        QVERIFY(std::abs((m * QVector4D(64 / 1023.0f, 512 / 1023.0f, 512 / 1023.0f, 1)).x()) < 0.002f);
        QVERIFY(std::abs((m * QVector4D(940 / 1023.0f, 512 / 1023.0f, 512 / 1023.0f, 1)).y() - 1) < 0.002f);

        // One flat 10-bit grey frame, tagged PQ, HLG or not at all.
        const int code = 600;
        QByteArray raw;
        auto plane = [&raw](int count, quint16 value) {
            for (int i = 0; i < count; ++i)
                raw.append(char(value & 0xff)).append(char(value >> 8));
        };
        for (int frame = 0; frame < 10; ++frame) {
            plane(64 * 48, code);
            plane(32 * 24, 512);
            plane(32 * 24, 512);
        }
        const QString yuv = m_media.filePath("grey10.yuv");
        QFile file(yuv);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(raw);
        file.close();
        const float e = (code - 64) / 876.0f;
        for (const QString &trc : {QString("smpte2084"), QString("arib-std-b67"), QString("bt709")}) {
            const QString clip = m_media.filePath("grey10-" + trc + ".mkv");
            // The tags go on the raw input; ffv1 passes them on from there.
            QVERIFY(ffmpeg({"-f", "rawvideo", "-pix_fmt", "yuv420p10le", "-s", "64x48", "-r", "10", "-color_range", "tv",
                            "-color_primaries", trc == "bt709" ? "bt709" : "bt2020", "-color_trc", trc,
                            "-colorspace", trc == "bt709" ? "bt709" : "bt2020nc", "-i", yuv, "-c:v", "ffv1", clip}));
            const MediaInfo info = MediaInfo::probe(clip);
            QCOMPARE(info.bitDepth, 10);
            QCOMPARE(info.hdr, trc == "smpte2084" ? QString("PQ") : trc == "bt709" ? QString() : QString("HLG"));
            VideoDecoder decoder(clip, false);
            const VideoFramePtr frame = decoder.frame(0);
            QVERIFY(frame);
            QCOMPARE(int(frame->format), int(VideoFrame::YUV420P16));
            QCOMPARE(frame->bits, 10);
            const int transfer = trc == "smpte2084" ? VideoFrame::Pq : trc == "bt709" ? VideoFrame::Sdr : VideoFrame::Hlg;
            QCOMPARE(frame->transfer, transfer);
            float rgb[3] = {e, e, e};
            if (transfer != VideoFrame::Sdr)
                hdr::toSdr(rgb, transfer);
            const int expected = int(std::lround(rgb[0] * 255));
            TimelineState state = TimelineState::makeDefault();
            state.place(info, -1, -1, 0, 0, 3, false, true, false);
            Compositor compositor(RenderOptions{false});
            const QColor cpu(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(32, 24));
            QVERIFY2(std::abs(cpu.green() - expected) <= 4, qPrintable(trc + QString(" cpu %1 expected %2").arg(cpu.green()).arg(expected)));
            QString renderer;
            const QColor gpu(exported(state, 0, 10, "hdr-" + trc + ".mp4", &renderer).pixel(32, 24));
            QVERIFY2(std::abs(gpu.green() - expected) <= 6,
                     qPrintable(trc + QString(" gpu %1 expected %2 ").arg(gpu.green()).arg(expected) + renderer));
        }
        // Auto Tone Map Media and its methods. This grey is about 290 nits,
        // past SDR white: off (clip) it's cut at white, Neutral rolls it off
        // below, Filmic curves it lower still.
        {
            const QString clip = m_media.filePath("grey10-smpte2084.mkv");
            TimelineState state = TimelineState::makeDefault();
            state.place(MediaInfo::probe(clip), -1, -1, 0, 0, 3, false, true, false);
            auto cpuGreen = [&](const RenderOptions &options) {
                Compositor compositor(options);
                return QColor(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(32, 24)).green();
            };
            const int neutral = cpuGreen(RenderOptions{false});
            state.settings.toneMapMethod = "filmic";
            const int filmic = cpuGreen(RenderOptions{false});
            state.settings.toneMapMethod = "neutral";
            state.settings.autoToneMap = false;
            const int clipped = cpuGreen(RenderOptions{false});
            QVERIFY2(clipped >= 254 && neutral < clipped - 4 && filmic < neutral - 4,
                     qPrintable(QString("clip %1 neutral %2 filmic %3").arg(clipped).arg(neutral).arg(filmic)));
            // The export's Tone Mapping and SDR Conform replace the sequence's.
            RenderOptions conform{false};
            conform.toneMap = hdr::ToneMap{hdr::ToneMap::Neutral, 0.5f, 0, 0.8f};
            const int darker = cpuGreen(conform);
            QVERIFY2(darker < neutral - 20, qPrintable(QString("conform %1 neutral %2").arg(darker).arg(neutral)));
            Exporter::Settings settings;
            settings.effects = true;
            settings.toneMapping = "filmic";
            const QString out = m_media.filePath("hdr-filmic.mp4");
            QString error;
            QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, true, {}, nullptr, settings),
                     qPrintable(error));
            const int gpu = QColor(VideoDecoder(out, false).frameAt(state.framesToUs(5) + 1000).pixel(32, 24)).green();
            QVERIFY2(std::abs(gpu - filmic) <= 6, qPrintable(QString("export filmic %1 cpu %2").arg(gpu).arg(filmic)));
        }
        // PQ reference white lands near SDR white; the 1000 nit peak at it.
        float white[3] = {0.5807f, 0.5807f, 0.5807f};
        hdr::toSdr(white, VideoFrame::Pq);
        QVERIFY2(white[0] > 0.9f && white[0] < 0.99f, qPrintable(QString::number(white[0])));
        float peak[3] = {0.7518f, 0.7518f, 0.7518f};
        hdr::toSdr(peak, VideoFrame::Pq);
        QVERIFY(peak[0] > 0.99f);
    }

    // Audio Hardware > Device Class: ALSA and JACK outputs beside Qt's.
    void nativeAudioOutputs()
    {
        const QVariantList classes = AudioOut::classes();
        QCOMPARE(classes.size(), 3);
        QCOMPARE(classes[0].toMap()["id"].toString(), QString("pulse"));
        QCOMPARE(classes[1].toMap()["id"].toString(), QString("alsa"));
        QCOMPARE(classes[2].toMap()["id"].toString(), QString("jack"));
        QString error;
        // An unknown class doesn't open.
        QVERIFY(!AudioOut::open("oss", "", 48000, 2, 80, &error));
        QVERIFY(!error.isEmpty());
        if (classes[1].toMap()["available"].toBool()) {
            QVERIFY(!AudioOut::devices("alsa").isEmpty());
            // ALSA's null device swallows frames at the asked rate.
            error.clear();
            auto out = AudioOut::open("alsa", "null", 48000, 2, 80, &error);
            QVERIFY2(out, qPrintable(error));
            QCOMPARE(out->sampleRate(), 48000);
            QCOMPARE(out->channels(), 2);
            QByteArray tone(48000 * 2 * 4, 0);
            QBuffer feed(&tone);
            feed.open(QIODevice::ReadOnly);
            QVERIFY(out->start(&feed));
            QVERIFY(out->active());
            QTRY_VERIFY_WITH_TIMEOUT(out->processedUSecs() > 50'000, 3000);
            out->stop();
            QVERIFY(!out->active());
            // A device that doesn't exist reports why.
            error.clear();
            QVERIFY(!AudioOut::open("alsa", "no_such_device_xyz", 48000, 2, 80, &error));
            QVERIFY(!error.isEmpty());
        }
        if (classes[2].toMap()["available"].toBool() && qEnvironmentVariableIsEmpty("JACK_DEFAULT_SERVER")) {
            // Without a running JACK server, opening fails cleanly (no server is started).
            error.clear();
            auto jack = AudioOut::open("jack", "system", 48000, 2, 80, &error);
            if (!jack)
                QVERIFY(!error.isEmpty());
        }
    }

    // Sequence Settings > Audio > Sample Rate: the sequence mixes at it.
    void sequenceSampleRate()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString path = m_media.filePath("khz.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=1000:d=2:sample_rate=48000", "-ac", "2", path}));
        // Zero crossings in one second of the mix: 2000 for 1 kHz at any rate.
        const auto crossings = [](const std::vector<float> &buffer) {
            int n = 0;
            for (size_t i = 2; i < buffer.size(); i += 2)
                n += (buffer[i - 2] < 0) != (buffer[i] < 0);
            return n;
        };
        for (const int rate : {32000, 44100, 48000, 96000}) {
            TimelineState state = TimelineState::makeDefault();
            state.settings.audioRate = rate;
            QCOMPARE(state.sampleRate(), rate);
            QCOMPARE(state.framesToSamples(state.fpsNum / state.fpsDen), qint64(rate));
            QVERIFY(!state.place(MediaInfo::probe(path), -1, -1, 0, 0, 3, false).isEmpty());
            Compositor compositor(RenderOptions{false});
            std::vector<float> second(size_t(rate) * 2);
            compositor.mixAudio(single(state), rate / 4, rate, second.data());
            const int n = crossings(second);
            QVERIFY2(std::abs(n - 2000) <= 4, qPrintable(QString("%1 Hz: %2 crossings").arg(rate).arg(n)));
        }
        // Anything else mixes at 48 kHz.
        TimelineState odd = TimelineState::makeDefault();
        odd.settings.audioRate = 22050;
        QCOMPARE(odd.sampleRate(), 48000);
    }

    // Modify > Audio Channels > 5.1: an 8-channel file (7.1, with 5.1 on
    // channels 1-6) comes in as one 5.1 clip, its first six channels as L R
    // C LFE Ls Rs; the 5.1 Mix meters see each channel before the fold.
    void surroundInterpretAndMeters()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A tone on channel 3 (C) and channel 5 (7.1's back left, 5.1's Ls),
        // and on channel 7 (side left), which 5.1 leaves out.
        const QString eight = m_media.filePath("eight.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=440:d=1:sample_rate=48000", "-filter_complex", "[0]pan=7.1|FC=c0|BL=c0|SL=c0[a]", "-map", "[a]", eight}));
        MediaPool pool;
        pool.load({eight}, {});
        Timeline timeline(&pool);
        const auto audioClip = [&](const QVariantList &ids) {
            for (const QVariant &id : ids)
                if (const Clip *c = timeline.state().find(id.toInt()); c && !c->video)
                    return id.toInt();
            return -1;
        };
        // As it is, 7.1 goes on an Adaptive track.
        int clip = audioClip(timeline.placeMedia(eight, 0));
        QVERIFY(clip >= 0);
        QCOMPARE(timeline.state().find(clip)->layout(), 8);
        timeline.undo();
        pool.setAudioFormat({eight}, 4);
        QCOMPARE(pool.audioFormat(eight), 4);
        clip = audioClip(timeline.placeMedia(eight, 0));
        QVERIFY(clip >= 0);
        const Clip *placed = timeline.state().find(clip);
        QCOMPARE(placed->channels, int(Clip::Surround51));
        QCOMPARE(placed->sourceChannels, 8);
        QCOMPARE(placed->layout(), 6);
        QCOMPARE(timeline.state().tracks[placed->track].kind, QString("5.1"));

        const auto energy = [](const std::vector<float> &buffer, int channels, int channel) {
            double sum = 0;
            for (size_t i = channel; i < buffer.size(); i += channels)
                sum += double(buffer[i]) * buffer[i];
            return sum;
        };
        TimelineState wide = timeline.state();
        wide.settings.audioMix = "5.1";
        Compositor compositor(RenderOptions{false});
        std::vector<float> six(4800 * 6);
        compositor.mixAudio(single(wide), 4800, 4800, six.data(), nullptr, 6);
        QVERIFY2(energy(six, 6, 2) > 10 && energy(six, 6, 4) > 10, qPrintable(QString("%1 %2").arg(energy(six, 6, 2)).arg(energy(six, 6, 4))));
        for (const int c : {0, 1, 3, 5})
            QVERIFY2(energy(six, 6, c) < 1e-3, qPrintable(QString("%1: %2").arg(c).arg(energy(six, 6, c))));
        // Monitored in stereo: the meters still see the six channels.
        std::vector<float> two(4800 * 2);
        compositor.mixAudio(single(wide), 4800, 4800, two.data(), nullptr, 2);
        QCOMPARE(compositor.masterChannels(), 6);
        QVERIFY(compositor.masterPeak(2) > 0.05 && compositor.masterPeak(4) > 0.05);
        QVERIFY(compositor.masterPeak(0) < 1e-3 && compositor.masterPeak(5) < 1e-3);
        // The fold: C into both sides, Ls into the left only (ITU).
        QVERIFY(energy(two, 2, 0) > energy(two, 2, 1) * 1.5 && energy(two, 2, 1) > 1);
        // In a stereo sequence the clip folds by the 5.1 Mixdown Type
        // ("all" by default): the center on both sides, Ls on the left.
        std::vector<float> stereo(4800 * 2);
        compositor.mixAudio(single(timeline.state()), 4800, 4800, stereo.data(), nullptr, 2);
        QCOMPARE(compositor.masterChannels(), 2);
        QVERIFY(energy(stereo, 2, 0) > energy(stereo, 2, 1) * 1.5 && energy(stereo, 2, 1) > 1);

        // Saved and loaded, then undone.
        const TimelineState loaded = TimelineState::fromJson(QJsonDocument::fromJson(QJsonDocument(timeline.state().toJson()).toJson()).object());
        QCOMPARE(loaded.find(clip)->channels, int(Clip::Surround51));
        QCOMPARE(loaded.find(clip)->layout(), 6);
        timeline.undo();
        QVERIFY(!timeline.state().find(clip));
        // Media with fewer than six channels can't take 5.1.
        pool.setAudioFormat({eight}, -1);
    }

    void surroundMix()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A 5.1 file with a tone on its center channel only, and a stereo one.
        const QString center = m_media.filePath("center51.wav"), stereo = m_media.filePath("front.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=440:d=1:sample_rate=48000", "-filter_complex", "[0]pan=5.1|FC=c0[a]", "-map", "[a]", center}));
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=440:d=1:sample_rate=48000", "-ac", "2", stereo}));
        const auto energy = [](const std::vector<float> &buffer, int channels, int channel) {
            double sum = 0;
            for (size_t i = channel; i < buffer.size(); i += channels)
                sum += double(buffer[i]) * buffer[i];
            return sum;
        };
        TimelineState state = TimelineState::makeDefault();
        state.settings.audioMix = "5.1";
        QCOMPARE(Compositor::mixChannels(state.settings), 6);
        const QList<int> placed = state.place(MediaInfo::probe(center), -1, -1, 0, 0, 3, false);
        QVERIFY(!placed.isEmpty());
        const Clip *clip = state.find(placed.last());
        QCOMPARE(state.tracks[clip->track].kind, QString("5.1"));
        Compositor compositor(RenderOptions{false});
        std::vector<float> six(4800 * 6);
        compositor.mixAudio(single(state), 4800, 4800, six.data(), nullptr, 6);
        QVERIFY2(energy(six, 6, 2) > 10, qPrintable(QString::number(energy(six, 6, 2))));
        QVERIFY(energy(six, 6, 0) < 1e-3 && energy(six, 6, 1) < 1e-3 && energy(six, 6, 4) < 1e-3);
        // Asked for stereo, the center folds into both sides at -3 dB.
        std::vector<float> two(4800 * 2);
        compositor.mixAudio(single(state), 4800, 4800, two.data(), nullptr, 2);
        QVERIFY(std::abs(energy(two, 2, 0) / energy(six, 6, 2) - 0.5) < 0.05);

        // A stereo clip on a standard track: the surround panner moves it.
        TimelineState pan = TimelineState::makeDefault();
        pan.settings.audioMix = "5.1";
        const int id = pan.place(MediaInfo::probe(stereo), -1, -1, 0, 0, 3, false).last();
        const int track = pan.find(id)->track;
        QVERIFY(pan.tracks[track].kind.isEmpty());
        compositor.mixAudio(single(pan), 4800, 4800, six.data(), nullptr, 6);
        QVERIFY(energy(six, 6, 0) > 10 && energy(six, 6, 4) < 1e-3); // front by default
        pan.setTrackFlag(track, "surroundY", -100);
        compositor.mixAudio(single(pan), 4800, 4800, six.data(), nullptr, 6);
        QVERIFY(energy(six, 6, 0) < 1e-3 && energy(six, 6, 4) > 10 && energy(six, 6, 5) > 10); // rear
        pan.setTrackFlag(track, "surroundY", 100);
        pan.setTrackFlag(track, "center", 100);
        pan.setTrackFlag(track, "lfe", 0);
        compositor.mixAudio(single(pan), 4800, 4800, six.data(), nullptr, 6);
        QVERIFY(energy(six, 6, 0) < 1e-3 && energy(six, 6, 2) > 10 && energy(six, 6, 3) > 0.3); // center, and some LFE
        // Saved with the project.
        const TimelineState loaded = TimelineState::fromJson(pan.toJson());
        QCOMPARE(loaded.tracks[track].center, 100.0);
        QCOMPARE(loaded.tracks[track].lfe, 0.0);

        // A 5.1 submix: a stereo track sent into it lands on its front
        // pair, and its Surround Reverb rings in the surrounds.
        {
            MediaPool pool;
            Timeline timeline(&pool);
            timeline.state();
            QVERIFY(timeline.addTracks(0, 0, 0, 0, 1, QString(), -1, "5.1"));
            QCOMPARE(timeline.state().submixes.size(), 1);
            QCOMPARE(timeline.state().submixes[0].kind, QString("5.1"));
            // A second, placed before it: the first moves to index 1, and an
            // output pointing at it follows.
            const int audioTrack = int(std::find_if(timeline.state().tracks.begin(), timeline.state().tracks.end(), [](const Track &t) { return !t.video; })
                                       - timeline.state().tracks.begin());
            QVERIFY(timeline.setTrackFlag(audioTrack, "output", 0));
            QVERIFY(timeline.addTracks(0, 0, 0, 0, 1, QString(), 0, QString()));
            QCOMPARE(timeline.state().submixes[1].kind, QString("5.1"));
            QCOMPARE(timeline.state().tracks[audioTrack].output, 1);
        }
        pan.setTrackFlag(track, "center", 0);
        pan.setTrackFlag(track, "lfe", -96);
        Track surroundSubmix;
        surroundSubmix.video = false;
        surroundSubmix.kind = "5.1";
        Effect reverb = effects::make("surroundReverb");
        reverb.params["wet"] = Param{100, {}};
        surroundSubmix.effects.append(reverb);
        pan.submixes.append(surroundSubmix);
        pan.setTrackFlag(track, "output", 0);
        compositor.mixAudio(single(pan), 4800, 4800, six.data(), nullptr, 6);
        QVERIFY2(energy(six, 6, 0) > 10 && energy(six, 6, 4) > 0.01, qPrintable(QString("%1 %2").arg(energy(six, 6, 0)).arg(energy(six, 6, 4))));
        pan.submixes.clear();
        pan.setTrackFlag(track, "output", -1);

        // Multichannel: an Adaptive track routes each source channel.
        const QString quad = m_media.filePath("quad.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=440:d=1:sample_rate=48000", "-filter_complex", "[0]pan=4.0|FL=c0[a]", "-map", "[a]", quad}));
        TimelineState multi = TimelineState::makeDefault();
        multi.settings.audioMix = "multichannel";
        multi.settings.audioChannels = 4;
        const int q = multi.place(MediaInfo::probe(quad), -1, -1, 0, 0, 3, false).last();
        const int qt = multi.find(q)->track;
        QCOMPARE(multi.tracks[qt].kind, QString("adaptive"));
        std::vector<float> four(4800 * 4);
        compositor.mixAudio(single(multi), 4800, 4800, four.data(), nullptr, 4);
        QVERIFY(energy(four, 4, 0) > 10 && energy(four, 4, 3) < 1e-3);
        multi.setTrackFlag(qt, "routes", QVariantList{3, 1, 2, 0});
        compositor.mixAudio(single(multi), 4800, 4800, four.data(), nullptr, 4);
        QVERIFY(energy(four, 4, 0) < 1e-3 && energy(four, 4, 3) > 10);

        // A 5.1 export writes all six channels.
        const QString out = m_media.filePath("surround.wav");
        Exporter::Settings settings;
        settings.channels = 6;
        QString error;
        QVERIFY2(Exporter::run(single(state), 0, 20, out, "wav", [](double) { return true; }, &error, false, {}, nullptr, settings),
                 qPrintable(error));
        QCOMPARE(MediaInfo::probe(out).channels, 6);
        AudioDecoder decoder(out, 48000, 6);
        std::vector<float> back(4800 * 6);
        decoder.read(4800, 4800, back.data());
        QVERIFY(energy(back, 6, 2) > 10 && energy(back, 6, 0) < 1e-2);
    }

    void wideAudioEffects()
    {
        const auto energy = [](const std::vector<float> &buffer, int channels, int channel) {
            double sum = 0;
            for (size_t i = channel; i < buffer.size(); i += channels)
                sum += double(buffer[i]) * buffer[i];
            return sum;
        };
        const int frames = 9600, rate = 48000;
        // Panner - Ambisonics encodes the pair into W, Y, Z, X: hard left
        // (Pan 90°, no spread) puts Y equal to W and X at zero.
        {
            auto node = audiorack::make("pannerAmbisonics");
            QVERIFY(node && node->wide());
            Effect e = effects::make("pannerAmbisonics");
            e.params["pan"] = Param{90, {}};
            e.params["spread"] = Param{0, {}};
            std::vector<float> bus(size_t(frames) * 4);
            for (int i = 0; i < frames; ++i)
                bus[size_t(i) * 4] = bus[size_t(i) * 4 + 1] = float(0.3 * std::sin(2 * M_PI * 440 * i / rate));
            node->processWide(e, 0, bus.data(), frames, 4, rate);
            QVERIFY(std::abs(energy(bus, 4, 1) / energy(bus, 4, 0) - 1) < 0.01);
            QVERIFY(energy(bus, 4, 3) < 1e-6 * energy(bus, 4, 0));
        }
        // Binauralizer decodes it: a source on the left is louder in the
        // left ear, and Pan 180° turns it to the right.
        const auto decode = [&](double pan) {
            auto node = audiorack::make("binauralizer");
            Effect e = effects::make("binauralizer");
            e.params["pan"] = Param{pan, {}};
            std::vector<float> bus(size_t(frames) * 4);
            for (int i = 0; i < frames; ++i) {
                const float v = float(0.3 * std::sin(2 * M_PI * 4000 * i / rate)); // where the head shadows
                bus[size_t(i) * 4] = v;     // W
                bus[size_t(i) * 4 + 1] = v; // Y: left
            }
            node->processWide(e, 0, bus.data(), frames, 4, rate);
            return std::pair<double, double>{energy(bus, 4, 0), energy(bus, 4, 1)};
        };
        const auto left = decode(0), turned = decode(180);
        QVERIFY2(left.first > left.second * 2, qPrintable(QString("%1 %2").arg(left.first).arg(left.second)));
        QVERIFY(turned.second > turned.first * 2);
        // Surround Reverb on a 5.1 bus: sound in the left surround rings in
        // both surrounds and reaches the front; the LFE stays as it was.
        {
            auto node = audiorack::make("surroundReverb");
            Effect e = effects::make("surroundReverb");
            std::vector<float> bus(size_t(frames) * 6);
            for (int i = 0; i < 480; ++i)
                bus[size_t(i) * 6 + 4] = float(0.5 * std::sin(2 * M_PI * 440 * i / rate));
            node->processWide(e, 0, bus.data(), frames, 6, rate);
            QVERIFY(energy(bus, 6, 5) > 1e-3 && energy(bus, 6, 0) > 1e-4 && energy(bus, 6, 3) == 0);
        }
    }

    void sequenceClipColorSettings()
    {
        // Input Gamut Compression: a Rec. 2020 green past Rec. 709 keeps
        // some red and blue instead of cutting them at zero.
        float cut[3] = {0.3f, 0.58f, 0.3f}, kept[3] = {0.3f, 0.58f, 0.3f};
        hdr::toSdr(cut, VideoFrame::Pq);
        hdr::ToneMap compress;
        compress.gamutCompress = true;
        hdr::toSdr(kept, VideoFrame::Pq, compress);
        QVERIFY2(cut[0] < 0.01f && kept[0] > 0.05f, qPrintable(QString("%1 %2").arg(cut[0]).arg(kept[0])));
        // Highlight Saturation 0: a bright color rolls off toward white.
        float bright[3] = {0.75f, 0.6f, 0.6f}, pale[3] = {0.75f, 0.6f, 0.6f};
        hdr::toSdr(bright, VideoFrame::Pq);
        hdr::ToneMap desat;
        desat.highlightSat = 0;
        hdr::toSdr(pale, VideoFrame::Pq, desat);
        QVERIFY2(pale[0] - pale[1] < (bright[0] - bright[1]) * 0.6f, qPrintable(QString("%1 %2").arg(pale[0] - pale[1]).arg(bright[0] - bright[1])));

        // Per clip, and on every instance of the media at once; saved.
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const int a = timeline.placeMedia(m_colors, 0).first().toInt();
        const int b = timeline.placeMedia(m_colors, 200).first().toInt();
        QVERIFY(timeline.setClipColor({a}, {{"exposure", 1.0}, {"gamutCompress", true}}, false));
        QCOMPARE(timeline.clip(a).value("colorClip").toMap().value("exposure").toDouble(), 1.0);
        QVERIFY(timeline.clip(b).value("colorClip").toMap().isEmpty());
        QVERIFY(timeline.setClipColor({a}, {{"knee", 0.6}}, true));
        QCOMPARE(timeline.clip(b).value("colorClip").toMap().value("knee").toDouble(), 0.6);
        QVERIFY(!timeline.clip(b).value("colorClip").toMap().contains("exposure"));
        QVERIFY(timeline.clip(a).value("colorClip").toMap().value("gamutCompress").toBool());
        const TimelineState loaded = TimelineState::fromJson(QJsonDocument::fromJson(QJsonDocument(timeline.state().toJson()).toJson()).object());
        QCOMPARE(loaded.find(a)->colorClip.value("exposure").toDouble(), 1.0);
        timeline.undo();
        QVERIFY(timeline.clip(b).value("colorClip").toMap().isEmpty());
    }

    void findFaces()
    {
        // The cascade loads, and finds the three astronauts' faces where
        // they are (heads at about 24%, 48% and 73% across).
        QVERIFY(facefind::usesCascade());
        const QString crewPath = QFINDTESTDATA("data/apollo11-crew.jpg");
        const QImage crew(crewPath);
        QVERIFY(!crew.isNull());
        QVector<QRectF> found = facefind::faces(crew);
        auto boxes = [&] {
            QStringList out;
            for (const QRectF &r : found)
                out << QString("(%1 %2 %3 %4)").arg(r.x(), 0, 'f', 2).arg(r.y(), 0, 'f', 2).arg(r.width(), 0, 'f', 2).arg(r.height(), 0, 'f', 2);
            return out.join(' ');
        };
        QVERIFY2(found.size() == 3, qPrintable(boxes()));
        for (const QPointF head : {QPointF(0.24, 0.40), QPointF(0.48, 0.23), QPointF(0.73, 0.40)})
            QVERIFY2(std::any_of(found.begin(), found.end(), [&](const QRectF &r) { return r.contains(head); }), qPrintable(boxes()));
        // A black-and-white print: the cascade alone, still every face.
        found = facefind::faces(crew.convertToFormat(QImage::Format_Grayscale8));
        for (const QPointF head : {QPointF(0.24, 0.40), QPointF(0.48, 0.23), QPointF(0.73, 0.40)})
            QVERIFY2(std::any_of(found.begin(), found.end(), [&](const QRectF &r) { return r.contains(head); }), qPrintable(boxes()));
        // At HD size too (scaled down inside), and nothing in plain pictures.
        found = facefind::faces(crew.scaled(1920, 1509));
        QVERIFY2(found.size() == 3, qPrintable(boxes()));
        QImage wall(640, 360, QImage::Format_RGB32);
        wall.fill(QColor(224, 172, 140));
        QVERIFY(facefind::faces(wall).isEmpty());
        QImage sky(640, 360, QImage::Format_RGB32);
        sky.fill(QColor(90, 140, 220));
        QVERIFY(facefind::faces(sky).isEmpty());
        // The moon behind them alone (the left edge, no one in it) has none.
        QVERIFY(facefind::faces(crew.copy(0, 0, 60, 120)).isEmpty());
        const QImage face = crew;

        // Edit > Find Faces picks the media with faces out of the project.
        const QString withFace = m_media.filePath("face.png"), without = m_media.filePath("noface.png");
        QVERIFY(face.save(withFace));
        QVERIFY(sky.save(without));
        MediaPool pool;
        QVERIFY(pool.addNow(withFace));
        QVERIFY(pool.addNow(without));
        QSignalSpy spy(&pool, &MediaPool::facesFound);
        QVERIFY(pool.findFaces());
        QVERIFY(pool.findingFaces());
        QVERIFY(spy.wait(20000));
        QCOMPARE(spy.first().at(0).toStringList(), QStringList{withFace});
        QCOMPARE(spy.first().at(1).toInt(), 2);
        QVERIFY(!pool.findingFaces());

        // Lumetri's Face Detection keys Apply Match on the faces found.
        const QImage reference = crew.flipped(Qt::Horizontal);
        const QVariantMap keyed = colormatch::wheelsToMatch(face, reference, true);
        QCOMPARE(keyed.value("faces").toBool(), true);
        QCOMPARE(keyed.value("faceCount").toInt(), 3);
        QCOMPARE(colormatch::wheelsToMatch(face, reference, false).value("faceCount").toInt(), 0);
    }

    void objectMaskTool()
    {
        // A turned orange bar and a green disc on a soft grey gradient.
        QImage picture(640, 360, QImage::Format_RGB32);
        for (int y = 0; y < 360; ++y)
            for (int x = 0; x < 640; ++x)
                picture.setPixel(x, y, qRgb(100 + x / 16, 104 + x / 16, 110 + y / 12));
        {
            QPainter p(&picture);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(235, 140, 40));
            p.save();
            p.translate(200, 180);
            p.rotate(30);
            p.drawRect(QRectF(-80, -35, 160, 70));
            p.restore();
            p.setBrush(QColor(60, 190, 90));
            p.drawEllipse(QPointF(480, 180), 60, 60);
        }
        const QString still = m_media.filePath("objects.png");
        QVERIFY(picture.save(still));
        MediaPool pool;
        pool.load({still}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(still, 0).first().toInt();
        QVERIFY(id);
        const TimelineState &state = timeline.state();
        // The bar: its outline, a turned four-sided polygon.
        QVariantMap mask = timeline.objectMask(id, 5, 200.0 / 640, 180.0 / 360);
        QVERIFY2(!mask.isEmpty(), "nothing masked");
        QCOMPARE(timeline.undoText(), QString("Object Mask"));
        QCOMPARE(mask.value("maskShape").toInt(), int(maskshape::Polygon));
        const QVector<QPointF> barOutline = maskshape::parsePoints(mask.value("maskPoints").toString());
        QVERIFY2(barOutline.size() >= 4 && barOutline.size() <= 12, qPrintable(mask.value("maskPoints").toString()));
        QCOMPARE(state.find(id)->effect("opacity")->strings.value("maskPoints").toString(), mask.value("maskPoints").toString());
        QVERIFY2(std::abs(mask.value("maskX").toDouble() - 31.25) < 2 && std::abs(mask.value("maskY").toDouble() - 50) < 3,
                 qPrintable(QString("%1 %2").arg(mask.value("maskX").toDouble()).arg(mask.value("maskY").toDouble())));
        Compositor compositor(RenderOptions{false});
        QImage out = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(state.width, state.height) / 2);
        auto at = [&](double x, double y) { return QColor(out.pixel(int(x / 640 * out.width()), int(y / 360 * out.height()))); };
        QVERIFY(at(200, 180).red() > 180);       // the bar stays, end to end
        QVERIFY(at(200 + 60 * 0.866, 180 + 60 * 0.5).red() > 180);
        QVERIFY(at(480, 180).green() < 30);      // the disc is masked away
        QVERIFY(at(40, 40).red() < 30);          // and so is the background
        // Its box's corners aren't the bar (a box mask would keep them).
        QVERIFY2(at(140, 230).red() < 30 && at(260, 130).red() < 30,
                 qPrintable(QString("%1 %2").arg(at(140, 230).red()).arg(at(260, 130).red())));
        // The disc: a round outline, its box's corners left out.
        timeline.undo();
        QVERIFY(state.find(id)->effect("opacity")->strings.value("maskPoints").toString().isEmpty());
        mask = timeline.objectMask(id, 5, 470.0 / 640, 175.0 / 360);
        QCOMPARE(mask.value("maskShape").toInt(), int(maskshape::Polygon));
        QVERIFY2(std::abs(mask.value("maskX").toDouble() - 75) < 2 && std::abs(mask.value("maskWidth").toDouble() - 18.75) < 3
                     && std::abs(mask.value("maskHeight").toDouble() - 33.3) < 5,
                 qPrintable(QString("%1 %2 %3").arg(mask.value("maskX").toDouble()).arg(mask.value("maskWidth").toDouble()).arg(mask.value("maskHeight").toDouble())));
        out = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(state.width, state.height) / 2);
        QVERIFY(at(480, 180).green() > 150 && at(480, 128).green() > 150 && at(532, 180).green() > 150);
        QVERIFY(at(200, 180).red() < 30);
        QVERIFY2(at(530, 230).green() < 60 && at(430, 130).green() < 60, qPrintable(QString::number(at(530, 230).green())));
        // In a photo: the moon behind the Apollo 11 crew, the astronauts
        // in front of it left out.
        {
            const QImage crew(QFINDTESTDATA("data/apollo11-crew.jpg"));
            const objectmask::Selection moon = objectmask::select(crew, QPoint(150, 60));
            const double fx = double(moon.width) / crew.width(), fy = double(moon.height) / crew.height();
            auto picked = [&](int x, int y) { return moon.inside[size_t(int(y * fy)) * moon.width + int(x * fx)] != 0; };
            QVERIFY(picked(150, 60) && picked(330, 50) && picked(100, 120)); // the moon, both sides of Collins
            QVERIFY(!picked(240, 90) && !picked(120, 160));                     // not Collins's or Armstrong's face
            QVERIFY(!picked(20, 20) && !picked(480, 30));                       // nor the dark backdrop
        }
        // A click on the plain background finds nothing to mask.
        QVERIFY(timeline.objectMask(id, 5, 0.02, 0.5).isEmpty() || timeline.objectMask(id, 5, 0.02, 0.5).value("maskWidth").toDouble() > 50);
    }

    // Camera RAW through the vendors' SDKs: run by bin/test-rawsdk, which
    // builds against stand-ins for them (tests/fakesdk).
    void cameraRawSdks()
    {
        if (!rawsdk::built(rawsdk::Braw) || !rawsdk::built(rawsdk::R3d)) {
            // Without the SDKs the files say what they need.
            QFile file(m_media.filePath("a.braw"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("FAKEBRAW 640 360 24 48\n");
            file.close();
            const MediaInfo info = MediaInfo::probe(file.fileName());
            QVERIFY(!info.valid);
            QVERIFY2(info.error.contains("BRAW_SDK_DIR"), qPrintable(info.error));
            QSKIP("built without camera RAW SDKs (bin/test-rawsdk builds with stand-ins)");
        }
        // Not found until the library folder is named.
        rawsdk::setLibraryPath(rawsdk::Braw, m_media.filePath("nowhere"));
        rawsdk::setLibraryPath(rawsdk::R3d, m_media.filePath("nowhere"));
        QString error;
        QVERIFY(!rawsdk::load(rawsdk::R3d, &error));
        QVERIFY2(error.contains("REDR3D"), qPrintable(error));
        rawsdk::setLibraryPath(rawsdk::Braw, qEnvironmentVariable("A1EDIT_TEST_BRAW_LIBS"));
        rawsdk::setLibraryPath(rawsdk::R3d, qEnvironmentVariable("A1EDIT_TEST_R3D_LIBS"));
        QVERIFY2(rawsdk::load(rawsdk::Braw, &error), qPrintable(error));
        QVERIFY2(rawsdk::load(rawsdk::R3d, &error), qPrintable(error));

        for (const auto &[name, header, codec] : {std::tuple{"clip.braw", "FAKEBRAW", "braw"}, std::tuple{"clip.R3D", "FAKER3D", "r3d"}}) {
            const QString path = m_media.filePath(name);
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QByteArray(header) + " 640 360 23.976 48\n");
            file.close();
            // Probed through the SDK: size, the exact NTSC rate, length.
            const MediaInfo info = MediaInfo::probe(path);
            QVERIFY2(info.valid, qPrintable(info.error));
            QCOMPARE(info.width, 640);
            QCOMPARE(info.height, 360);
            QCOMPARE(info.fpsNum, 24000);
            QCOMPARE(info.fpsDen, 1001);
            QCOMPARE(info.videoCodec, QString(codec));
            QVERIFY(std::abs(info.durationUs - 2'002'000) < 1000);
            // Decoded frames: the right one (red counts frames), at the scale
            // asked for.
            VideoDecoder decoder(path);
            QVERIFY2(decoder.isOpen(), qPrintable(decoder.error()));
            QCOMPARE(decoder.displaySize(), QSize(640, 360));
            const QImage small = decoder.frameAt(qint64(10 * 1001000.0 / 24 + 100), QSize(160, 90));
            QCOMPARE(small.size(), QSize(160, 90));
            QVERIFY2(std::abs(qRed(small.pixel(80, 45)) - 80) <= 2, qPrintable(QString::number(qRed(small.pixel(80, 45)))));
            QVERIFY(qGreen(small.pixel(159, 45)) > 240 && qGreen(small.pixel(0, 45)) < 10);
            const VideoFramePtr full = decoder.frame(qint64(3 * 1001000.0 / 24 + 100));
            QVERIFY(full);
            QCOMPARE(full->format, VideoFrame::RGBA);
            QCOMPARE(QSize(full->width, full->height), QSize(640, 360));
            QVERIFY(std::abs(qRed(full->toImage().pixel(320, 180)) - 24) <= 2);
            // And it composites like any clip.
            TimelineState state = TimelineState::makeDefault();
            state.place(info, -1, -1, 0, 0, 3, false);
            Compositor compositor(RenderOptions{false});
            const QImage frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(160, 90));
            QVERIFY2(std::abs(qRed(frame.pixel(80, 45)) - 40) <= 3, qPrintable(QString::number(qRed(frame.pixel(80, 45)))));
        }
    }

    void autoReframeFollowsFaces()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A face on the right (one astronaut's head and shoulders from the
        // crew photo), and a bright, busier block on the left that would
        // draw the eye of plain saliency.
        QImage still(640, 360, QImage::Format_RGB32);
        still.fill(QColor(40, 40, 46));
        {
            const QImage crew(QFINDTESTDATA("data/apollo11-crew.jpg"));
            QVERIFY(!crew.isNull());
            QPainter p(&still);
            p.drawImage(QRect(380, 40, 180, 220), crew, QRect(190, 30, 110, 134));
            p.fillRect(QRect(30, 100, 160, 160), Qt::white);
            p.fillRect(QRect(60, 130, 100, 100), Qt::black);
        }
        QCOMPARE(facefind::faces(still).size(), 1);
        const QString png = m_media.filePath("reframe-face.png"), video = m_media.filePath("reframe-face.mp4");
        QVERIFY(still.save(png));
        QVERIFY(ffmpeg({"-loop", "1", "-i", png, "-t", "1", "-r", "10", "-c:v", "libx264", "-pix_fmt", "yuv420p", video}));
        QVERIFY(reframe::ready(video, true));
        const QPointF point = reframe::interest(video, 0.5, 1);
        QVERIFY2(std::abs(point.x() - 470.0 / 640) < 0.05 && std::abs(point.y() - 0.4) < 0.12,
                 qPrintable(QString("%1, %2").arg(point.x()).arg(point.y())));
    }

    void polygonAndPathMasks()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Points round trip, relative to the mask's box.
        const QVector<QPointF> triangle{QPointF(0, -0.5), QPointF(0.5, 0.5), QPointF(-0.5, 0.5)};
        QCOMPARE(maskshape::parsePoints(maskshape::formatPoints(triangle)), triangle);
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(MediaInfo::probe(m_colors), -1, -1, 0, 0, 3, false);
        Clip *clip = state.find(ids.first());
        Effect *op = clip->effect("opacity");
        QVERIFY(op);
        // A triangle pointing up, over the middle half of the picture.
        for (const auto &[key, value] : std::initializer_list<std::pair<const char *, double>>{
                 {"maskShape", 3}, {"maskWidth", 50}, {"maskHeight", 50}, {"maskFeather", 0}})
            op->params[key] = Param{value, {}};
        op->strings["maskPoints"] = maskshape::formatPoints(triangle);
        Compositor compositor(RenderOptions{false});
        const QImage cpu = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        auto lit = [](const QImage &image, int x, int y) { return QColor(image.pixel(x, y)).red() > 100; };
        QVERIFY(lit(cpu, 32, 30));   // inside, low in the middle
        QVERIFY(!lit(cpu, 19, 15));  // the box's top left corner is outside the triangle
        QVERIFY(!lit(cpu, 45, 15));
        QVERIFY(!lit(cpu, 2, 2));
        // Free Draw Bezier: the same points, smoothed into a rounded shape
        // that bulges past the straight edges.
        op->params["maskShape"] = Param{4, {}};
        const QImage smooth = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        int straight = 0, curved = 0;
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x) {
                straight += lit(cpu, x, y);
                curved += lit(smooth, x, y);
            }
        QVERIFY2(curved > straight, qPrintable(QString("%1 %2").arg(curved).arg(straight)));
        // The GPU draws the same masks.
        QString renderer;
        const QImage gpu = exported(state, 0, 10, "mask-path.mp4", &renderer);
        if (renderer != "GPU")
            return;
        int differ = 0;
        for (int y = 2; y < 46; y += 4)
            for (int x = 2; x < 62; x += 4)
                differ += lit(gpu, x, y) != lit(smooth, x, y);
        QVERIFY2(differ <= 6, qPrintable(QString::number(differ)));
    }

    void hslSecondaryCorrection()
    {
        Effect e = effects::make("lumetri");
        e.params["hslOn"] = Param{1, {}};
        e.params["hslHue"] = Param{0, {}};
        e.params["hslRange"] = Param{40, {}};
        e.params["hslPreview"] = Param{3, {}};
        auto run = [&](float r, float g, float b) {
            const auto lut = lumetri::bake(e, 0);
            if (lut)
                lut->apply(r, g, b);
            return QVector3D(r, g, b);
        };
        // White/Black shows the key: red is in it, blue isn't.
        QVERIFY(run(0.9f, 0.1f, 0.1f).x() > 0.9f);
        QVERIFY(run(0.1f, 0.1f, 0.9f).x() < 0.1f);
        e.params["hslInvert"] = Param{1, {}};
        QVERIFY(run(0.9f, 0.1f, 0.1f).x() < 0.1f);
        QVERIFY(run(0.1f, 0.1f, 0.9f).x() > 0.9f);
        e.params["hslInvert"] = Param{0, {}};
        // Color/Gray keeps red and grays blue.
        e.params["hslPreview"] = Param{1, {}};
        const QVector3D grayBlue = run(0.1f, 0.1f, 0.9f);
        QVERIFY(std::abs(grayBlue.x() - grayBlue.z()) < 0.03f);
        QVERIFY(run(0.9f, 0.1f, 0.1f).x() > 0.8f);
        // Correction only inside the key: cooler red, blue untouched.
        e.params["hslPreview"] = Param{0, {}};
        e.params["hslTemperature"] = Param{-100, {}};
        const QVector3D red = run(0.8f, 0.2f, 0.2f);
        QVERIFY2(red.z() > 0.35f && red.x() < 0.65f, qPrintable(QString("%1 %2 %3").arg(red.x()).arg(red.y()).arg(red.z())));
        const QVector3D blue = run(0.2f, 0.2f, 0.8f);
        QVERIFY(std::abs(blue.z() - 0.8f) < 0.02f && std::abs(blue.x() - 0.2f) < 0.02f);
        // Three-way: the shadow wheel moves a dark red more than a bright one.
        e.params["hslTemperature"] = Param{0, {}};
        e.params["hslWheels"] = Param{1, {}};
        e.params["hslLowX"] = Param{0, {}};
        e.params["hslLowY"] = Param{-0.8, {}};
        e.params["hslLumMin"] = Param{0, {}};
        e.params["hslSatMin"] = Param{0, {}};
        const QVector3D dark = run(0.3f, 0.05f, 0.05f), bright = run(1.0f, 0.75f, 0.75f);
        QVERIFY(std::abs(dark.y() - 0.05f) + std::abs(dark.z() - 0.05f) + std::abs(dark.x() - 0.3f)
                > std::abs(bright.y() - 0.75f) + std::abs(bright.z() - 0.75f) + std::abs(bright.x() - 1.0f));
    }

    // Color Wheels & Match > HDR Range: the level the wheels span.
    void lumetriWheelHdrRange()
    {
        Effect e = effects::make("lumetri");
        QCOMPARE(e.param("wheelHdrRange", 0), 100.0);
        e.params["gammaL"] = Param{30, {}};
        auto run = [&](double range, float v) {
            e.params["wheelHdrRange"] = Param{range, {}};
            const auto lut = lumetri::bake(e, 0);
            float r = v, g = v, b = v;
            if (lut)
                lut->apply(r, g, b);
            return r;
        };
        // At 100 the midtones wheel pivots on SDR white; at 400 on a level
        // four times higher, so the same push lifts a midtone further.
        const float sdr = run(100, 0.25f), hdr = run(400, 0.25f);
        QVERIFY2(sdr > 0.27f && hdr > sdr + 0.05f, qPrintable(QString("%1 %2").arg(sdr).arg(hdr)));
        // With no wheel moved, the range alone changes nothing.
        e.params["gammaL"] = Param{0, {}};
        QVERIFY(std::abs(run(400, 0.4f) - 0.4f) < 0.01f);
    }

    void lumetriSectionSwitches()
    {
        Effect lumetri = effects::make("lumetri");
        lumetri.params["exposure"] = Param{-2, {}};
        lumetri.params["liftL"] = Param{30, {}};
        lumetri.params["vignetteAmount"] = Param{1, {}};
        lumetri.strings["curveMaster"] = "0,0;0.5,0.8;1,1";
        QCOMPARE(lumetri::withSections(lumetri), lumetri);
        lumetri.params["basicOn"] = Param{0, {}};
        lumetri.params["curvesOn"] = Param{0, {}};
        const Effect off = lumetri::withSections(lumetri);
        QCOMPARE(off.param("exposure", 0), 0.0);
        QCOMPARE(off.strings.value("curveMaster").toString(), QString("0,0;1,1"));
        QCOMPARE(off.param("liftL", 0), 30.0);
        QCOMPARE(off.param("vignetteAmount", 0), 1.0);
        // The compositor reads it that way: Basic Correction off leaves
        // the picture as bright as without the grade.
        if (m_colors.isEmpty())
            return;
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(MediaInfo::probe(m_colors), -1, -1, 0, 0, 3, false);
        Compositor compositor(RenderOptions{false});
        const QImage plain = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(32, 24));
        QVERIFY(state.addEffect(ids.first(), "lumetri"));
        Effect *e = state.find(ids.first())->effect("lumetri");
        e->params["exposure"] = Param{-2, {}};
        const QImage dark = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(32, 24));
        e->params["basicOn"] = Param{0, {}};
        const QImage off2 = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(32, 24));
        QVERIFY(QColor(dark.pixel(16, 12)).valueF() < QColor(plain.pixel(16, 12)).valueF() * 0.6);
        QVERIFY(std::abs(QColor(off2.pixel(16, 12)).valueF() - QColor(plain.pixel(16, 12)).valueF()) < 0.02);
    }

    void lumetriMask()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(MediaInfo::probe(m_colors), -1, -1, 0, 0, 3, false);
        Compositor compositor(RenderOptions{false});
        const QImage plain = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(state.addEffect(ids.first(), "lumetri"));
        Clip *clip = state.find(ids.first());
        Effect *lumetri = clip->effect("lumetri");
        QVERIFY(lumetri);
        // Darker by two stops, but only inside a centered ellipse.
        for (const auto &[key, value] : std::initializer_list<std::pair<const char *, double>>{
                 {"exposure", -2}, {"maskShape", 1}, {"maskWidth", 50}, {"maskHeight", 50}, {"maskFeather", 0}})
            lumetri->params[key] = Param{value, {}};
        auto brightness = [](const QImage &image, int x, int y) { return QColor(image.pixel(x, y)).valueF(); };
        const QImage cpu = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(brightness(cpu, 32, 24) < brightness(plain, 32, 24) * 0.6, qPrintable(QString("%1 %2").arg(brightness(cpu, 32, 24)).arg(brightness(plain, 32, 24))));
        QVERIFY(std::abs(brightness(cpu, 3, 3) - brightness(plain, 3, 3)) < 0.03);
        QVERIFY(std::abs(brightness(cpu, 60, 44) - brightness(plain, 60, 44)) < 0.03);
        // Inverted: the outside darkens instead.
        lumetri->params["maskInvert"] = Param{1, {}};
        const QImage inverted = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(std::abs(brightness(inverted, 32, 24) - brightness(plain, 32, 24)) < 0.03);
        QVERIFY(brightness(inverted, 3, 3) < brightness(plain, 3, 3) * 0.6 || brightness(plain, 3, 3) < 0.05);
        lumetri->params["maskInvert"] = Param{0, {}};
        // The GPU agrees.
        QString renderer;
        const QImage gpu = exported(state, 0, 10, "lumetri-mask.mp4", &renderer);
        if (renderer != "GPU")
            return;
        for (const QPoint p : {QPoint(32, 24), QPoint(3, 3), QPoint(60, 44), QPoint(20, 24)})
            QVERIFY2(std::abs(brightness(gpu, p.x(), p.y()) - brightness(cpu, p.x(), p.y())) < 0.12,
                     qPrintable(QString("(%1, %2) gpu %3 cpu %4").arg(p.x()).arg(p.y()).arg(brightness(gpu, p.x(), p.y())).arg(brightness(cpu, p.x(), p.y()))));
    }

    // HSL Secondary > Refine: Denoise drops specks from the key, Blur
    // softens its edge.
    void lumetriHslRefine()
    {
        QImage picture(200, 200, QImage::Format_RGB32);
        picture.fill(QColor(0, 0, 200));
        for (int y = 60; y < 140; ++y)
            for (int x = 60; x < 140; ++x)
                picture.setPixelColor(x, y, QColor(220, 20, 20));
        for (const QPoint p : {QPoint(20, 20), QPoint(30, 170), QPoint(170, 30)})
            picture.setPixelColor(p, QColor(220, 20, 20));
        const QString path = m_media.filePath("specks.png");
        QVERIFY(picture.save(path));
        TimelineState state = TimelineState::makeDefault();
        state.width = 200;
        state.height = 200;
        const QList<int> ids = state.place(MediaInfo::probe(path), -1, -1, 0, 0, 3, false);
        QVERIFY(!ids.isEmpty());
        QVERIFY(state.addEffect(ids.first(), "lumetri"));
        Effect *lumetri = state.find(ids.first())->effect("lumetri");
        // Red, keyed and made gray.
        for (const auto &[key, value] : std::initializer_list<std::pair<const char *, double>>{
                 {"hslOn", 1}, {"hslHue", 0}, {"hslRange", 30}, {"hslSoftness", 0}, {"hslSaturation", 0}})
            lumetri->params[key] = Param{value, {}};
        Compositor compositor(RenderOptions{false});
        auto render = [&] { return Compositor::flatten(compositor.layers(state, 1, 1.0), QSize(200, 200)); };
        auto chroma = [](const QImage &image, int x, int y) {
            const QColor c = image.pixelColor(x, y);
            return std::max({c.red(), c.green(), c.blue()}) - std::min({c.red(), c.green(), c.blue()});
        };
        const QImage plain = render();
        QVERIFY2(chroma(plain, 100, 100) < 40, qPrintable(QString::number(chroma(plain, 100, 100)))); // the block goes gray
        QVERIFY(chroma(plain, 20, 20) < 40);                                                          // and so do the specks
        QVERIFY(chroma(plain, 146, 100) > 150);                                                       // blue stays blue
        lumetri->params["hslDenoise"] = Param{100, {}};
        const QImage denoised = render();
        QVERIFY2(chroma(denoised, 20, 20) > 120, qPrintable(QString::number(chroma(denoised, 20, 20)))); // specks drop out of the key
        QVERIFY(chroma(denoised, 170, 30) > 120);
        QVERIFY2(chroma(denoised, 100, 100) < 40, qPrintable(QString::number(chroma(denoised, 100, 100)))); // the block stays keyed
        lumetri->params["hslDenoise"] = Param{0, {}};
        lumetri->params["hslBlur"] = Param{60, {}};
        const QImage blurred = render();
        // The key's edge spreads: blue just outside the block grays a little.
        QVERIFY2(chroma(blurred, 143, 100) < chroma(plain, 143, 100) - 10,
                 qPrintable(QString("%1 %2").arg(chroma(blurred, 143, 100)).arg(chroma(plain, 143, 100))));
        QVERIFY(chroma(blurred, 100, 100) < 40);
    }

    void maskOpacityAndRotation()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(MediaInfo::probe(m_colors), -1, -1, 0, 0, 3, false);
        Clip *clip = state.find(ids.first());
        Effect *op = clip->effect("opacity");
        QVERIFY(op);
        for (const auto &[key, value] : std::initializer_list<std::pair<const char *, double>>{
                 {"maskShape", 2}, {"maskWidth", 50}, {"maskHeight", 50}, {"maskFeather", 0}, {"maskOpacity", 50}, {"maskRotation", 45}})
            op->params[key] = Param{value, {}};
        // Software: the masked area at half strength, turned 45 degrees.
        Compositor compositor(RenderOptions{false});
        const QImage cpu = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(std::abs(QColor(cpu.pixel(32, 24)).red() - 128) < 25, qPrintable(QColor(cpu.pixel(32, 24)).name()));
        QVERIFY(QColor(cpu.pixel(17, 13)).red() < 30);  // an unturned corner, outside once turned
        QVERIFY(QColor(cpu.pixel(2, 2)).red() < 30);
        // The GPU agrees.
        QString renderer;
        const QImage gpu = exported(state, 0, 10, "mask-turned.mp4", &renderer);
        if (renderer != "GPU")
            return;
        for (const QPoint p : {QPoint(32, 24), QPoint(17, 13), QPoint(2, 2), QPoint(44, 24)})
            QVERIFY2(std::abs(QColor(gpu.pixel(p)).red() - QColor(cpu.pixel(p)).red()) < 40,
                     qPrintable(QString("(%1, %2) gpu %3 cpu %4").arg(p.x()).arg(p.y()).arg(QColor(gpu.pixel(p)).red()).arg(QColor(cpu.pixel(p)).red())));
    }

    void mxfMatchSourceRewrap()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString source = m_media.filePath("dnx.mxf");
        if (!ffmpeg({"-f", "lavfi", "-i", "testsrc=s=256x144:r=25:d=2", "-f", "lavfi", "-i", "sine=d=2:sample_rate=48000",
                     "-c:v", "dnxhd", "-profile:v", "dnxhr_lb", "-pix_fmt", "yuv422p", "-c:a", "pcm_s16le", "-f", "mxf", source}))
            QSKIP("this ffmpeg can't write DNxHR MXF");
        const MediaInfo info = MediaInfo::probe(source);
        TimelineState state = TimelineState::makeDefault();
        state.width = 256;
        state.height = 144;
        state.fpsNum = 25;
        state.fpsDen = 1;
        const QList<int> ids = state.place(info, -1, -1, 0, 0, 3, false);
        // One untouched clip: its frames are copied, not encoded.
        double start = -1;
        QCOMPARE(Exporter::rewrapSource(single(state), 5, 30, &start), source);
        QVERIFY(std::abs(start - 0.2) < 1e-6);
        const QString out = m_media.filePath("rewrap.mxf");
        QString renderer, error;
        QVERIFY2(Exporter::run(single(state), 5, 30, out, "mxf_rewrap", [](double) { return true; }, &error, false, {}, &renderer,
                               Exporter::Settings()), qPrintable(error));
        QCOMPARE(renderer, QString("rewrap"));
        const MediaInfo copied = MediaInfo::probe(out);
        QCOMPARE(copied.videoCodec, QString("dnxhd"));
        QVERIFY2(std::abs(copied.durationUs - 1'000'000) < 50'000, qPrintable(QString::number(copied.durationUs)));
        // An effect means encoding, in the source's codec.
        state.find(ids.first())->effects.append(effects::make("bw"));
        QVERIFY(Exporter::rewrapSource(single(state), 5, 30).isEmpty());
        QVERIFY2(Exporter::run(single(state), 5, 30, out, "mxf_rewrap", [](double) { return true; }, &error, false, {}, &renderer,
                               Exporter::Settings()), qPrintable(error));
        QVERIFY(renderer != "rewrap");
        QCOMPARE(MediaInfo::probe(out).videoCodec, QString("dnxhd"));
    }

    void compositeInLinearColor()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Red at 50% opacity over black: half of the gamma-encoded value
        // normally, half of the light (about 73% encoded) in linear light.
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(MediaInfo::probe(m_colors), -1, -1, 0, 0, 3, false);
        state.setParam(ids[0], 1, "opacity", 50, 0);
        QString renderer;
        const int gamma = QColor(exported(state, 0, 10, "linear-off.mp4", &renderer).pixel(32, 24)).red();
        if (renderer != "GPU")
            QSKIP("Composite in Linear Color needs the GPU renderer");
        state.settings.compositeLinear = true;
        const int linear = QColor(exported(state, 0, 10, "linear-on.mp4", &renderer).pixel(32, 24)).red();
        QVERIFY2(std::abs(gamma - 128) < 20 && std::abs(linear - 186) < 20,
                 qPrintable(QString("gamma %1 linear %2").arg(gamma).arg(linear)));
        // Full opacity looks the same either way.
        state.setParam(ids[0], 1, "opacity", 100, 0);
        const int full = QColor(exported(state, 0, 10, "linear-full.mp4", &renderer).pixel(32, 24)).red();
        QVERIFY2(full > 225, qPrintable(QString::number(full)));
    }

    void multicamSequenceThumbnails()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Camera 1 red (the first second), camera 2 blue (the third).
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.multicam = true;
        state.place(info, 0, 1'000'000, 0, 0, -1, false);
        state.place(info, 2'000'000, 3'000'000, 0, 1, -1, false);
        SequenceSet scene;
        scene.root = 7;
        scene.sequences.insert(7, state);
        SequenceThumbProvider::setScene(scene);
        const QImage grid = SequenceThumbProvider::render(7, 200'000, "grid", QSize(160, 0));
        QCOMPARE(grid.width(), 160);
        const QColor left(grid.pixel(30, grid.height() / 4)), right(grid.pixel(130, grid.height() / 4));
        QVERIFY2(left.red() > 150 && left.blue() < 80 && right.blue() > 150 && right.red() < 80,
                 qPrintable(left.name() + " " + right.name()));
        const QImage one = SequenceThumbProvider::render(7, 200'000, "camera1", QSize(160, 0));
        const QColor whole(one.pixel(130, one.height() / 2));
        QVERIFY2(whole.red() > 150 && whole.blue() < 80, qPrintable(whole.name()));
        // A plain sequence shows its top track as usual.
        scene.sequences[7].multicam = false;
        SequenceThumbProvider::setScene(scene);
        const QColor top(SequenceThumbProvider::render(7, 200'000, "grid", QSize(160, 0)).pixel(80, 45));
        QVERIFY2(top.blue() > 150 && top.red() < 80, qPrintable(top.name()));
        SequenceThumbProvider::setScene({});
    }

    void scopesMeasureFrames()
    {
        // Left half pure red, right half mid grey.
        QImage frame(64, 32, QImage::Format_RGBA8888);
        frame.fill(QColor(128, 128, 128));
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                frame.setPixelColor(x, y, Qt::red);
        const QVector<int> red = ScopeItem::histogram(frame, 0);
        QCOMPARE(red[255], 32 * 32);
        QCOMPARE(red[128], 32 * 32);
        const QVector<int> luma = ScopeItem::histogram(frame, 3);
        QCOMPARE(luma[54], 32 * 32); // Rec. 709 luma of pure red
        // Luma waveform: the red columns light up at 54, the grey ones at 128.
        const QImage wave = ScopeItem::waveform(frame, false, 1);
        QCOMPARE(wave.size(), QSize(64, 256));
        QVERIFY(qGreen(wave.pixel(10, 255 - 54)) > 100);
        QVERIFY(qGreen(wave.pixel(10, 255 - 128)) == 0);
        QVERIFY(qGreen(wave.pixel(50, 255 - 128)) > 100);
        // Vectorscope: grey sits in the middle; red up and to the left of
        // it, toward the R target.
        const QImage vector = ScopeItem::vectorscope(frame, 1);
        QVERIFY(qGreen(vector.pixel(128, 128)) > 100);
        const int rx = int(128 - 0.1146f * 254), ry = int(128 - 0.5f * 254);
        QVERIFY(qGreen(vector.pixel(std::clamp(rx, 0, 255), std::clamp(ry, 0, 255))) > 100);
        // Parade: three columns, red's at the top for the red half.
        const QImage parade = ScopeItem::parade(frame, 1);
        QCOMPARE(parade.width(), 64 * 3);
        QVERIFY(qRed(parade.pixel(10, 0)) > 100);
    }

    void scopesBuildOffTheGuiThread()
    {
        // A known frame: a horizontal ramp with a red block and a blue
        // block, so every scope has structure to compare.
        QImage frame(96, 54, QImage::Format_RGBA8888);
        for (int y = 0; y < 54; ++y)
            for (int x = 0; x < 96; ++x)
                frame.setPixelColor(x, y, x < 20 && y < 20 ? QColor(220, 30, 20)
                                          : x > 70 && y > 30 ? QColor(20, 40, 200) : QColor(x * 2, x * 2 + 30, 255 - x * 2));
        ScopeItem::Options options;
        options.clamp = false;
        options.brightness = 1.5;
        options.colorspace = "rec709";
        options.paradeType = "rgb";
        // The worker's plots match what the GUI thread built before, mode by mode.
        QStringList onGui;
        const auto built = [&](const QString &mode, const ScopeItem::Options &opts) -> ScopeItem::Plot {
            std::optional<ScopeItem::Plot> got;
            ScopeItem::Plotter plotter([&](ScopeItem::Plot &&plot) { got = std::move(plot); });
            plotter.request(frame, mode, opts);
            if (!QTest::qWaitFor([&] { return got.has_value(); }, 5000)) {
                onGui << mode + " never came";
                return {};
            }
            if (!got->thread || got->thread == QThread::currentThread())
                onGui << mode;
            return *got;
        };
        QCOMPARE(built("waveform", options).image, ScopeItem::waveform(frame, "luma", options));
        QCOMPARE(built("waveformRgb", options).image, ScopeItem::waveform(frame, "rgb", options));
        QCOMPARE(built("waveformYc", options).image, ScopeItem::waveform(frame, "yc", options));
        QCOMPARE(built("parade", options).image, ScopeItem::parade(frame, options));
        ScopeItem::Options yuv = options;
        yuv.paradeType = "yuv";
        // The monitor's YCbCr Parade builds YUV whatever the panel's type,
        // and keeps the options it was asked with for the labels.
        const ScopeItem::Plot paradeYuv = built("paradeYuv", options);
        QCOMPARE(paradeYuv.image, ScopeItem::parade(frame, yuv));
        QCOMPARE(paradeYuv.options.paradeType, QString("rgb"));
        QCOMPARE(built("vectorscope", options).image, ScopeItem::vectorscope(frame, false, options));
        QCOMPARE(built("vectorscopeHls", options).image, ScopeItem::vectorscope(frame, true, options));
        const ScopeItem::Plot histogram = built("histogram", options);
        for (int c = 0; c < 4; ++c)
            QCOMPARE(histogram.hist[c], ScopeItem::histogram(frame, c, options.colorspace));
        QVERIFY2(onGui.isEmpty(), qPrintable(onGui.join(", ")));
        // Requests made while one builds don't queue up: the one running
        // finishes, then only the newest is built.
        QVector<ScopeItem::Plot> plots;
        {
            ScopeItem::Plotter plotter([&](ScopeItem::Plot &&plot) { plots.append(std::move(plot)); });
            for (int i = 0; i < 20; ++i) {
                ScopeItem::Options o = options;
                o.brightness = 1 + i * 0.1;
                plotter.request(frame, "parade", o);
            }
            QTRY_VERIFY(!plotter.busy());
            QCoreApplication::processEvents();
        }
        QCOMPARE(plots.size(), 2);
        QCOMPARE(plots.first().options.brightness, 1.0);
        QVERIFY(qFuzzyCompare(plots.last().options.brightness, 1 + 19 * 0.1));
        ScopeItem::Options last = options;
        last.brightness = 1 + 19 * 0.1;
        QCOMPARE(plots.last().image, ScopeItem::parade(frame, last));
        // With how the item paints, the worker also draws the finished
        // picture, the same pixels as drawing the plot on the spot.
        {
            ScopeItem::Request request{frame, "parade", options};
            request.scale = "float";
            request.size = QSizeF(210, 160);
            request.devicePixelRatio = 1.5;
            request.device = QSize(315, 240);
            request.hints = QPainter::Antialiasing | QPainter::TextAntialiasing;
            std::optional<ScopeItem::Plot> got;
            ScopeItem::Plotter plotter([&](ScopeItem::Plot &&plot) { got = std::move(plot); });
            plotter.request(request);
            QVERIFY(QTest::qWaitFor([&] { return got.has_value(); }, 5000));
            QImage direct(request.device, QImage::Format_ARGB32_Premultiplied);
            direct.setDevicePixelRatio(request.devicePixelRatio);
            direct.fill(Qt::black);
            QPainter painter(&direct);
            painter.setRenderHints(request.hints);
            painter.setFont(request.font);
            ScopeItem::draw(&painter, QRectF(QPointF(0, 0), request.size), ScopeItem::compute(frame, "parade", options), "float");
            painter.end();
            QCOMPARE(got->view.size(), request.device);
            QCOMPARE(got->view, direct);
            QVERIFY(got->drawn.frame.isNull());
        }
        // A Plotter gone before its plot lands drops it.
        bool late = false;
        {
            ScopeItem::Plotter plotter([&](ScopeItem::Plot &&) { late = true; });
            plotter.request(frame, "vectorscope", options);
        }
        QThreadPool *pool = ScopeSource::pool();
        QVERIFY(pool->waitForDone(5000));
        QCoreApplication::processEvents();
        QVERIFY(!late);
        // The readback's hand-off: work queued while one job runs replaces
        // what waits, and the source ends up with the newest picture.
        ScopeSource *source = ScopeSource::instance();
        std::atomic<int> ran{0};
        QSemaphore hold;
        QThread *worker = nullptr;
        source->deliverLater([&] { worker = QThread::currentThread(); hold.acquire(); ++ran; });
        for (int i = 1; i <= 5; ++i) {
            QImage solid(40, 20, QImage::Format_RGBA8888);
            solid.fill(QColor(i * 40, 0, 0));
            source->deliverLater([&, solid] { ++ran; source->deliver(solid); });
        }
        hold.release();
        QVERIFY(pool->waitForDone(5000));
        QCOMPARE(ran.load(), 2);
        QVERIFY(worker && worker != QThread::currentThread());
        QTRY_VERIFY(source->hasFrame());
        QCOMPARE(QColor(source->frame().pixel(5, 5)).red(), 200);
        // Hand-offs from another thread (the render thread's) while jobs
        // run never leave the feed stuck: the next one still runs.
        std::atomic<int> handed{0};
        std::thread render([&] {
            for (int i = 0; i < 500; ++i)
                source->deliverLater([&] { ++handed; });
        });
        render.join();
        QVERIFY(pool->waitForDone(5000));
        QVERIFY(handed.load() >= 1 && handed.load() <= 500);
        std::atomic<bool> after{false};
        source->deliverLater([&] { after = true; });
        QVERIFY(pool->waitForDone(5000));
        QVERIFY(after.load());
        source->deliver(QImage());
        QCoreApplication::processEvents();
        QVERIFY(!source->hasFrame());
    }

    void blendModesOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, 0, 1'000'000, 0, 0, 3, false, true, false);                           // red on V1
        const int top = state.place(info, 1'000'000, 2'000'000, 0, 1, 3, false, true, false).first(); // green on V2
        QVERIFY(state.setParam(top, 1, "blend", effects::Difference, 0));
        Compositor compositor(RenderOptions{false});
        const QColor cpu(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(cpu.red() > 200 && cpu.green() > 200 && cpu.blue() < 60, qPrintable(cpu.name()));

        const QString out = m_media.filePath("blend.mp4");
        QString error, renderer;
        QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, true, {}, &renderer),
                 qPrintable(error));
        VideoDecoder decoder(out, false);
        const QColor gpu(decoder.frameAt(200'000).pixel(32, 24));
        QVERIFY2(gpu.red() > 190 && gpu.green() > 190 && gpu.blue() < 70, qPrintable(gpu.name() + " " + renderer));
    }

    void templatesAndPresets()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        QTemporaryDir data;
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        PresetLibrary library(&timeline, data.path());
        QVERIFY(library.templates().size() >= 5);
        QString lowerThird;
        for (const QVariant &t : library.templates())
            if (t.toMap().value("name") == "Lower Third")
                lowerThird = t.toMap().value("path").toString();
        QVERIFY(!lowerThird.isEmpty());
        const int graphic = library.insertTemplate(lowerThird, 0);
        QVERIFY(graphic > 0);
        const Clip *clip = timeline.state().find(graphic);
        QCOMPARE(clip->kind, QString("title"));
        int layers = 0;
        for (const Effect &e : clip->effects)
            layers += effects::isLayer(e.type);
        QCOMPARE(layers, 4);
        // The slide-in keyframe at 0.5 s lands on frame 15 at 30 fps.
        QCOMPARE(clip->effects[0].params["x"].keys.last().time, 15.0);
        // It renders.
        Compositor compositor(RenderOptions{false});
        QCOMPARE(compositor.layers(timeline.state(), 30, 0.25).layers.size(), 1);

        const QVariantList ids = timeline.placeMedia(m_colors, 200);
        QVERIFY(timeline.addEffect({ids[0]}, "blur"));
        QVERIFY(library.savePreset("Soft", ids[0].toInt(), {int(timeline.state().find(ids[0].toInt())->effects.size()) - 1}));
        QCOMPARE(library.presets().size(), 1);
        const QVariantList other = timeline.placeMedia(m_colors, 400);
        QVERIFY(library.applyPreset(library.presets().first().toMap().value("path").toString(), {other[0]}));
        QVERIFY(timeline.state().find(other[0].toInt())->effect("blur"));

        // The built-in audio chains sit apart from mine, and apply whole.
        QCOMPARE(library.builtInPresets().size(), 5);
        QCOMPARE(library.presets().size(), 1);
        int audio = 0;
        for (const QVariant &id : other)
            if (!timeline.state().find(id.toInt())->video)
                audio = id.toInt();
        QVERIFY(audio);
        {
            QVERIFY(library.applyPreset(QStringLiteral("builtin:enhanceSpeech"), {audio}));
            const Clip *c = timeline.state().find(audio);
            QStringList types;
            for (const Effect &e : c->effects)
                types << e.type;
            for (const char *type : {"highpass", "denoise", "deesser", "compressor", "limiter"})
                QVERIFY2(types.contains(QLatin1String(type)), type);
            QCOMPARE(c->effect("compressor")->param("ratio", 0), 3.0);
            QCOMPARE(c->effect("highpass")->param("cutoff", 0), 80.0);
        }
        QVERIFY(!library.applyPreset(QStringLiteral("builtin:nothing"), {other[0]}));
    }

    void importsPremierePresets()
    {
        // The shape of a Premiere .prfpst: presets reference components,
        // components reference params by ObjectRef.
        const QByteArray xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<PremiereData Version="3">
 <PresetFilterPresetItem ObjectID="1" ClassID="a" Version="1" PresetName="Dreamy Blur">
  <FilterPreset Version="1"><Component ObjectRef="2"/><Component ObjectRef="5"/><Component ObjectRef="7"/></FilterPreset>
 </PresetFilterPresetItem>
 <VideoFilterComponent ObjectID="2" ClassID="b" Version="9">
  <Component Version="7"><Params Version="1"><Param Index="0" ObjectRef="3"/></Params><DisplayName>Gaussian Blur</DisplayName></Component>
  <MatchName>AE.ADBE Gaussian Blur 2</MatchName>
 </VideoFilterComponent>
 <VideoComponentParam ObjectID="3" ClassID="c" Version="10">
  <Name>Blurriness</Name>
  <StartKeyframe>-91445760000000000,15.,0,0,0,0,0,0</StartKeyframe>
  <Keyframes>0,10.,0,0;254016000000,40.,0,0;</Keyframes>
 </VideoComponentParam>
 <VideoFilterComponent ObjectID="5" ClassID="b" Version="9">
  <Component Version="7"><Params Version="1"><Param Index="0" ObjectRef="6"/></Params><DisplayName>Tint</DisplayName></Component>
  <MatchName>AE.ADBE Tint</MatchName>
 </VideoFilterComponent>
 <VideoComponentParam ObjectID="6" ClassID="c" Version="10"><Name>Amount to Tint</Name><StartKeyframe>-1,60.,0</StartKeyframe></VideoComponentParam>
 <VideoFilterComponent ObjectID="7" ClassID="b" Version="9">
  <Component Version="7"><DisplayName>Warp Stabilizer</DisplayName></Component>
  <MatchName>AE.ADBE SubspaceStabilizer</MatchName>
 </VideoFilterComponent>
</PremiereData>)";
        const auto presets = PresetLibrary::parsePremierePresets(xml, 30);
        QCOMPARE(presets.size(), 1);
        QCOMPARE(presets[0].name, QString("Dreamy Blur"));
        QCOMPARE(presets[0].effects.size(), 2);
        const Effect blur = effectFromJson(presets[0].effects[0].toObject());
        QCOMPARE(blur.type, QString("blur"));
        QCOMPARE(blur.params["blurriness"].keys.size(), 2);
        QCOMPARE(blur.params["blurriness"].keys[1].time, 30.0); // one second at 30 fps
        QCOMPARE(blur.params["blurriness"].keys[1].value, 40.0);
        QCOMPARE(effectFromJson(presets[0].effects[1].toObject()).params["amount"].value, 60.0);
        QCOMPARE(presets[0].skipped, QStringList{"Warp Stabilizer"});
    }

    void markersKeepTheirIdWhenMoved()
    {
        // Lists key markers on the id, so a moved or edited marker keeps its
        // row, tag and selection.
        TimelineState state = TimelineState::makeDefault();
        QVERIFY(state.toggleMarker(30));
        QVERIFY(state.toggleMarker(90));
        state.assignMarkerIds();
        const int first = state.markers[0].id, second = state.markers[1].id;
        QVERIFY(first > 0 && second > 0 && first != second);
        QVERIFY(state.setMarker(30, Marker{120, 0, "Moved", {}, 2}));
        state.assignMarkerIds();
        QCOMPARE(state.markers[1].frame, 120);
        QCOMPARE(state.markers[1].id, first);
        QCOMPARE(state.markers[0].id, second);
        QVERIFY(state.toggleMarker(10));
        state.assignMarkerIds();
        QCOMPARE(state.markers[0].frame, 10);
        QVERIFY(state.markers[0].id != first && state.markers[0].id != second);
        // Duplicates (a merge, a paste) get fresh ids.
        state.markers[2].id = state.markers[1].id;
        state.assignMarkerIds();
        QVERIFY(state.markers[2].id != state.markers[1].id);
        // A loaded project numbers its markers.
        const TimelineState back = TimelineState::fromJson(state.toJson());
        QVERIFY(back.markers[0].id > 0 && back.markers[0].id != back.markers[1].id);
    }

    void markersCarryNameColorAndMigrate()
    {
        TimelineState state = TimelineState::makeDefault();
        QVERIFY(state.toggleMarker(30));
        Marker edited{45, 15, "Intro", "cold open", 3};
        QVERIFY(state.setMarker(30, edited));
        QCOMPARE(state.markers.size(), 1);
        const TimelineState back = TimelineState::fromJson(state.toJson());
        QCOMPARE(back.markers[0], edited);
        QJsonObject old = state.toJson();
        old["markers"] = QJsonArray{12, 60};
        const TimelineState v1 = TimelineState::fromJson(old);
        QCOMPARE(v1.markers.size(), 2);
        QCOMPARE(v1.markers[1].frame, 60);
        QCOMPARE(v1.markers[1].color, 0);
        QVERIFY(state.removeMarker(45));
        QVERIFY(state.markers.isEmpty());
    }

    void syncLockFollowsInsertsAndRipples()
    {
        TimelineState::editOptions() = {};
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        const QList<int> music = state.place(fakeMedia("m", 2, false, true), -1, -1, 120, 0, 4, false);
        const QList<int> title = {state.placeTitle(150, 1, 30, "T")};
        // Insert on V1/A1: V2 and A2 are sync-locked and move along.
        state.place(fakeMedia("b", 1), -1, -1, 30, 0, 3, true);
        QCOMPARE(state.find(music[0])->start, 150);
        QCOMPARE(state.find(title[0])->start, 180);
        state.setTrackFlag(4, "syncLock", false);
        state.place(fakeMedia("c", 1), -1, -1, 0, 0, 3, true);
        QCOMPARE(state.find(music[0])->start, 150); // A2 stays put with Sync Lock off
        QCOMPARE(state.find(title[0])->start, 210);
        QVERIFY(TimelineState::fromJson(state.toJson()).tracks[4].syncLock == false);

        // Ripple trim of V1/A1's last clip: V2's title after it follows.
        const int last = onTrack(state, 0, 100)->id;
        QCOMPARE(onTrack(state, 0, 100)->start, 90);
        QVERIFY(state.trim(last, false, -30, true));
        QCOMPARE(state.find(last)->end(), 120);
        QCOMPARE(state.find(title[0])->start, 180);
        QCOMPARE(state.find(music[0])->start, 150);

        // Ripple delete closes the span on empty sync-locked tracks only.
        TimelineState s2 = TimelineState::makeDefault();
        const QList<int> x = s2.place(fakeMedia("x", 2), -1, -1, 0, 0, 3, false);
        const QList<int> y = s2.place(fakeMedia("y", 2), -1, -1, 60, 0, 3, false);
        const int t2 = s2.placeTitle(150, 1, 10, "T2");
        s2.markers.append(Marker{100, 0, {}, {}, 0, {}, {}, {}});
        s2.markers.append(Marker{150, 0, {}, {}, 0, {}, {}, {}});
        TimelineState::editOptions().rippleMarkers = true;
        QVERIFY(s2.remove(x, true));
        QCOMPARE(s2.find(y[0])->start, 0);
        QCOMPARE(s2.find(t2)->start, 90);
        QCOMPARE(s2.markers.size(), 2);
        QCOMPARE(s2.markers[0].frame, 40);
        TimelineState::editOptions() = {};

        // Extract: a sync-locked music bed closes up with the rest; with
        // Sync Lock off it keeps its place (and its sound under the cut).
        for (const bool locked : {true, false}) {
            TimelineState s3 = TimelineState::makeDefault();
            s3.place(fakeMedia("v", 4), -1, -1, 0, 0, 3, false);
            const int bed = s3.place(fakeMedia("m", 2, false, true), -1, -1, 180, 0, 4, false)[0];
            s3.setTrackFlag(4, "syncLock", locked);
            QVERIFY(s3.lift(30, 60, true));
            QCOMPARE(s3.find(bed)->start, locked ? 150 : 180);
        }
    }

    void rippleTrimAddsEditsOnSyncLockedTracks()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 4), -1, -1, 0, 0, 3, false);
        const int bed = state.place(fakeMedia("m", 10, false, true), -1, -1, 0, 0, 4, false)[0];
        state.place(fakeMedia("n", 1, false, true), -1, -1, 300, 0, 4, false);
        // Without options the straddling music bed blocks a shortening: the
        // clip after it can't move into it.
        QVERIFY(!state.trim(a[0], false, -30, true));
        TimelineState::editOptions().addEdits = true;
        QVERIFY(state.trim(a[0], false, -30, true));
        QCOMPARE(state.find(a[0])->duration, 90);
        QCOMPARE(state.clipsOnTrack(4).size(), 3); // the bed was cut and closed up
        QCOMPARE(state.find(bed)->end(), 90);
        QCOMPARE(onTrack(state, 4, 280)->start, 270);
        TimelineState::editOptions() = {};
        TimelineState::editOptions().shiftOverlapping = true;
        TimelineState s2 = TimelineState::makeDefault();
        const QList<int> b = s2.place(fakeMedia("b", 4), 0, 3'000'000, 0, 0, 3, false);
        const int t = s2.placeTitle(80, 1, 60, "T");
        QVERIFY(s2.trim(b[0], false, 20, true));
        QCOMPARE(s2.find(t)->start, 100); // it straddled the trim point and moved
        TimelineState::editOptions() = {};
    }

    void throughEditsJoinAndTracksComeAndGo()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 4), -1, -1, 0, 0, 3, false);
        const QList<int> pieces = state.split(a, 50);
        QCOMPARE(pieces.size(), 2);
        const Clip *right = onTrack(state, 0, 60);
        QVERIFY(state.isThroughEdit(*state.find(a[0]), *right));
        state.find(right->id)->in += 1; // a different frame: a real cut
        QVERIFY(!state.isThroughEdit(*state.find(a[0]), *onTrack(state, 0, 60)));
        state.find(onTrack(state, 0, 60)->id)->in -= 1;
        QVERIFY(state.joinThroughEdits({a[0]}));
        QCOMPARE(state.clips.size(), 2);
        QCOMPARE(state.find(a[0])->duration, 120);
        QCOMPARE(state.find(a[1])->duration, 120);

        QVERIFY(state.addTracks(true, 2, 0)); // before V1
        QCOMPARE(state.tracks.size(), 8);
        QCOMPARE(state.find(a[0])->track, 2);
        QCOMPARE(state.find(a[1])->track, 5);
        QVERIFY(state.addTracks(false, 1, 1)); // after A1
        QCOMPARE(state.find(a[1])->track, 5);
        QCOMPARE(state.trackName(6), QString("A2"));
        QVERIFY(state.deleteTracks({2}));
        QCOMPARE(state.clips.size(), 1);
        QCOMPARE(state.clips[0].link, 0);
        QVERIFY(state.setWorkArea(10, 90));
        QVERIFY(!state.setWorkArea(50, 20));
        const TimelineState loaded = TimelineState::fromJson(state.toJson());
        QCOMPARE(loaded.workIn, 10);
        QCOMPARE(loaded.workOut, 90);
        Clip &clip = state.clips[0];
        clip.markers.append(Marker{12, 0, "m", {}, 3, {}, {}, {}});
        QCOMPARE(TimelineState::fromJson(state.toJson()).clips[0].markers.value(0).color, 3);
    }

    void mediaCacheManagementAndLabelPresets()
    {
        QTemporaryDir dir;
        Settings prefs(dir.path() + "/preferences.json");
        prefs.set("mediaCacheLocation", dir.path() + "/cache");
        QDir().mkpath(dir.path() + "/cache/waveforms");
        QDir().mkpath(dir.path() + "/cache/proxies");
        auto write = [&](const QString &name, int daysOld) {
            QFile file(dir.path() + "/cache/" + name);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QByteArray(1000, 'x'));
            file.flush();
            file.setFileTime(QDateTime::currentDateTime().addDays(-daysOld), QFileDevice::FileModificationTime);
        };
        write("waveforms/old.pk", 40);
        write("waveforms/new.pk", 1);
        write("proxies/old.mp4", 400);
        prefs.set("mediaCacheManage", "never");
        QCOMPARE(prefs.pruneCache(), 0);
        prefs.set("mediaCacheManage", "age");
        prefs.set("mediaCacheMaxDays", 30);
        QCOMPARE(prefs.pruneCache(), 1);
        QVERIFY(QFile::exists(dir.path() + "/cache/waveforms/new.pk"));
        QVERIFY(QFile::exists(dir.path() + "/cache/proxies/old.mp4"));
        prefs.set("mediaCacheManage", "size");
        QCOMPARE(prefs.pruneCache(), 0); // 2 KB is under the 20 GB default

        prefs.set("labelNames", QStringList{"Iris", "Plum"});
        prefs.set("labelBin", 4);
        QVERIFY(prefs.saveLabelPreset("Mine/Two"));
        QCOMPARE(prefs.labelPresets(), QStringList{"Mine-Two"});
        prefs.resetKeys({"labelNames", "labelBin"});
        QCOMPARE(prefs.get("labelBin").toInt(), 7); // Premiere: bins are Mango
        QVERIFY(prefs.loadLabelPreset("Mine-Two"));
        QCOMPARE(prefs.get("labelNames").toStringList().value(1), QString("Plum"));
        QCOMPARE(prefs.get("labelBin").toInt(), 4);
        QVERIFY(!prefs.loadLabelPreset(dir.path() + "/preferences.json"));
    }

    void continuousBezierAndDefaultTransitions()
    {
        // 0 → 10 → 10: Auto Bezier overshoots past 10 between the last two
        // keys; Continuous Bezier stays flat there and smooth before.
        Param param;
        param.keys = {{0, 0, 5}, {10, 10, 5}, {20, 10, 5}};
        QVERIFY(param.at(15) > 10.01);
        for (Keyframe &key : param.keys)
            key.interpolation = 6;
        QCOMPARE(param.at(15), 10.0);
        QVERIFY(param.at(5) > 0 && param.at(5) < 10);
        QVERIFY(std::abs(param.at(9.9) - 10) < 0.1);

        TimelineState state = TimelineState::makeDefault();
        Clip a;
        a.id = 1;
        a.track = 0;
        a.start = 0;
        a.duration = 60;
        a.video = true;
        a.path = "a.mp4";
        a.sourceUs = 10'000'000;
        Clip b = a;
        b.id = 2;
        b.start = 60;
        state.clips = {a, b};
        TimelineState::EditOptions saved = TimelineState::editOptions();
        TimelineState::editOptions().videoTransition = "wipe";
        QVERIFY(state.setTransition(2, true, 20, ""));
        QCOMPARE(state.find(2)->transInType, QString("wipe"));
        QVERIFY(state.setTransition(2, true, 10, ""));
        QCOMPARE(state.find(2)->transInType, QString("wipe")); // kept, not reset
        TimelineState::editOptions().videoTransition = "nonsense";
        QVERIFY(state.setTransition(1, false, 0, ""));
        QVERIFY(state.setTransition(1, true, 10, ""));
        QCOMPARE(state.find(1)->transInType, QString("dissolve"));
        TimelineState::editOptions() = saved;
        QVERIFY(Exporter::Settings::fromMap({{"usePreviews", true}}).usePreviews);

        // The playhead field's shorthand.
        Timeline timeline;
        QCOMPARE(timeline.parseTimecode("1:2", -1), 32);          // omitted leading zeros
        QCOMPARE(timeline.parseTimecode("10000", -1), 1800);      // omitted separators: 1:00:00
        QCOMPARE(timeline.parseTimecode("00:00:00:45", -1), 45);  // overflowing frames
        QCOMPARE(timeline.parseTimecode("90:00", -1), 2700);      // overflowing seconds
        QCOMPARE(timeline.parseTimecode("+15", 100), 115);        // relative
        QCOMPARE(timeline.parseTimecode("-100", 100), 70);
        QCOMPARE(timeline.parseTimecode(".150", 7), 150);         // absolute frame
        QCOMPARE(timeline.parseTimecode(".x", 7), 7);

        // Media > Timecode: Use Media Source reads the file's own start.
        if (!m_colors.isEmpty()) {
            const QString stamped = m_media.filePath("stamped.mov");
            QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=gray:s=64x48:r=25:d=1", "-c:v", "mpeg4", "-timecode", "01:00:10:05", stamped}));
            const MediaInfo info = MediaInfo::probe(stamped);
            QCOMPARE(info.startTimecode, QString("01:00:10:05"));
            QVERIFY(MediaInfo::probe(m_colors).startTimecode.isEmpty());
        }
    }

    void graphicsPreferences()
    {
        effects::GraphicsOptions &options = effects::graphicsOptions();
        const effects::GraphicsOptions saved = options;
        options.smartQuotes = true;
        options.hindiDigits = true;
        QCOMPARE(effects::shapeText("\"Hi\" it's 42"), QString::fromUtf8("“Hi” it’s ٤٢"));
        options.smartQuotes = options.hindiDigits = false;
        QCOMPARE(effects::shapeText("\"7\""), QString("\"7\""));
        options.defaultFont = "DejaVu Sans";
        QCOMPARE(effects::make("text").strings.value("font").toString(), QString("DejaVu Sans"));

        // Per-line backgrounds leave the corner beside a short line empty.
        Effect text = effects::make("text");
        text.strings["text"] = "WWWWWWWW\nW";
        text.params["bgOpacity"].value = 100;
        auto corner = [&] {
            const QImage image = Compositor::renderGraphic({text}, 0, 0.25, QSize(1920, 1080));
            // Just inside the block's bottom-left corner.
            const QRect box = [&] {
                QRect r;
                for (int y = 0; y < image.height(); ++y)
                    for (int x = 0; x < image.width(); ++x)
                        if (qAlpha(image.pixel(x, y)) > 200)
                            r = r.united(QRect(x, y, 1, 1));
                return r;
            }();
            return qAlpha(image.pixel(box.left() + 1, box.bottom() - 1));
        };
        options.backgroundPerLine = false;
        QVERIFY(corner() > 200);
        options.backgroundPerLine = true;
        QCOMPARE(corner(), 0);
        options = saved;

        // Growing files: a longer file is probed again and reported.
        if (!m_tone.isEmpty()) {
            const QString growing = m_media.filePath("growing.wav");
            QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=500:d=1", growing}));
            MediaPool pool;
            QVERIFY(pool.addNow(growing));
            QCOMPARE(pool.refreshGrowing(), 0); // the first pass only notes sizes
            QSignalSpy grown(&pool, &MediaPool::grown);
            QVERIFY(ffmpeg({"-y", "-f", "lavfi", "-i", "sine=f=500:d=3", growing}));
            QCOMPARE(pool.refreshGrowing(), 1);
            QCOMPARE(grown.size(), 1);
            QVERIFY(pool.info(growing)->durationUs > 2'500'000);
        }
        QVERIFY(!Exporter::Settings::fromMap({}).usePreviews);
    }

    void groupsAndCloseGap()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 1), -1, -1, 150, 0, 3, false);
        QVERIFY(state.group({a[0], b[0]}, true));
        QCOMPARE(state.withGroups({a[0]}).size(), 2);
        QCOMPARE(TimelineState::fromJson(state.toJson()).withGroups({b[0]}).size(), 2);
        QCOMPARE(state.gaps().size(), 1);
        QCOMPARE(state.gaps()[0], qMakePair(qint64(90), qint64(150)));
        state.toggleMarker(160);
        QVERIFY(state.closeGaps());
        QCOMPARE(state.find(b[0])->start, 90);
        QCOMPARE(state.find(b[1])->start, 90); // its audio stays in sync
        QCOMPARE(state.markers[0].frame, 100);
        QVERIFY(state.gaps().isEmpty());
        QVERIFY(state.group({a[0]}, false));
        QCOMPARE(state.withGroups({a[0]}).size(), 1);
    }

    void lumetriHueSaturationCurves()
    {
        const auto run = [](const QVariantMap &strings, float r, float g, float b) {
            Effect e = effects::make("lumetri");
            for (auto it = strings.begin(); it != strings.end(); ++it)
                e.strings[it.key()] = it.value();
            const auto lut = lumetri::bake(e, 0);
            if (lut)
                lut->apply(r, g, b);
            return QVector<float>{r, g, b, lut ? 1.0f : 0.0f};
        };
        // Missing (an older project), empty or flat at 0.5: no curve.
        Effect old = effects::make("lumetri");
        for (const char *key : {"curveHueHue", "curveHueLuma", "curveLumaSat", "curveSatSat"}) {
            QVERIFY(old.strings.contains(key));
            old.strings.remove(key);
        }
        QVERIFY(!lumetri::bake(old, 0));
        for (const char *key : {"curveHueSat", "curveHueHue", "curveHueLuma", "curveLumaSat", "curveSatSat"})
            QVERIFY2(run({{key, "0.2,0.5;0.6,0.5"}}, 1, 0, 0)[3] == 0, key);
        QCOMPARE(ToneCurve().atFlat(0.3), 0.5);
        QCOMPARE(ToneCurve::parse("0,0.2;1,0.2").atFlat(0.7), 0.2);

        // Hue vs Hue: red pulled a third of a turn becomes green; blue,
        // away from the points, stays.
        const QString redToGreen = "0,0.8333;0.1,0.5;0.9,0.5";
        QVector<float> c = run({{"curveHueHue", redToGreen}}, 1, 0, 0);
        QVERIFY2(c[1] > 0.9f && c[0] < 0.1f, qPrintable(QString("%1 %2 %3").arg(c[0]).arg(c[1]).arg(c[2])));
        c = run({{"curveHueHue", redToGreen}}, 0, 0, 1);
        QVERIFY(c[2] > 0.95f && c[0] < 0.05f && c[1] < 0.05f);
        c = run({{"curveHueHue", redToGreen}}, 0.5f, 0.5f, 0.5f);
        QVERIFY(std::abs(c[0] - 0.5f) < 0.01f && std::abs(c[1] - 0.5f) < 0.01f); // gray has no hue

        // Hue vs Luma: blue brightens, gray doesn't.
        const QString brightBlue = "0.567,0.5;0.667,1;0.767,0.5";
        c = run({{"curveHueLuma", brightBlue}}, 0, 0, 0.8f);
        QVERIFY(0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2] > 0.0722f * 0.8f + 0.2f);
        c = run({{"curveHueLuma", brightBlue}}, 0.4f, 0.4f, 0.4f);
        QVERIFY(std::abs(c[0] - 0.4f) < 0.01f && std::abs(c[2] - 0.4f) < 0.01f);

        // Luma vs Saturation: highlights lose their color, shadows keep it.
        const QString paleHighlights = "0,0.5;0.5,0.5;1,0";
        c = run({{"curveLumaSat", paleHighlights}}, 1, 1, 0.1f); // yellow, luma 0.93
        QVERIFY2(c[2] > 0.6f, qPrintable(QString::number(c[2])));
        c = run({{"curveLumaSat", paleHighlights}}, 0.4f, 0, 0); // dark red, luma 0.09
        QVERIFY(c[0] > 0.38f && c[1] < 0.02f);

        // Saturation vs Saturation: full color drops, muted color stays.
        const QString tameVivid = "0,0.5;0.5,0.5;1,0.1";
        c = run({{"curveSatSat", tameVivid}}, 1, 0, 0);
        QVERIFY(c[1] > 0.6f);
        c = run({{"curveSatSat", tameVivid}}, 0.6f, 0.5f, 0.5f);
        QVERIFY(std::abs(c[0] - 0.6f) < 0.01f && std::abs(c[1] - 0.5f) < 0.01f);

        // Hue vs Saturation still works as it did.
        c = run({{"curveHueSat", "0,0;0.1,0.5;0.9,0.5"}}, 1, 0, 0);
        QVERIFY(std::abs(c[0] - c[1]) < 0.05f);
    }

    void lumetriSavesCube()
    {
        // The grade written out reads back as a look that does the same.
        Effect e = effects::make("lumetri");
        e.strings["curveHueHue"] = "0,0.8333;0.1,0.5;0.9,0.5";
        e.strings["curveRed"] = "0,0;0.5,0.6;1,1";
        const QString path = m_media.filePath("grade.cube");
        QString error;
        QVERIFY2(lumetri::writeCube(path, {&e}, 0, {}, 17, "grade", &error), qPrintable(error));
        const auto cube = lumetri::loadCube(path, &error);
        QVERIFY2(cube && cube->size == 17, qPrintable(error));
        const auto baked = lumetri::bake(e, 0);
        QVERIFY(baked);
        for (const QVector<float> &color : {QVector<float>{1, 0, 0}, QVector<float>{0.3f, 0.6f, 0.2f}, QVector<float>{0.5f, 0.5f, 0.5f}}) {
            float r1 = color[0], g1 = color[1], b1 = color[2], r2 = r1, g2 = g1, b2 = b1;
            cube->apply(r1, g1, b1);
            baked->apply(r2, g2, b2);
            QVERIFY2(std::abs(r1 - r2) < 0.04f && std::abs(g1 - g2) < 0.04f && std::abs(b1 - b2) < 0.04f,
                     qPrintable(QString("%1 %2 %3 / %4 %5 %6").arg(r1).arg(g1).arg(b1).arg(r2).arg(g2).arg(b2)));
        }
        // Basic Correction goes first: one stop of exposure doubles a gray.
        ColorParams basic;
        basic.exposure = 1;
        const QString exposed = m_media.filePath("exposed.cube");
        QVERIFY(lumetri::writeCube(exposed, {}, 0, [&](float &r, float &g, float &b) { gradeColor(r, g, b, basic); }, 33, {}, &error));
        const auto bright = lumetri::loadCube(exposed, &error);
        QVERIFY(bright);
        float r = 0.25f, g = 0.25f, b = 0.25f;
        bright->apply(r, g, b);
        QVERIFY2(std::abs(r - 0.5f) < 0.02f, qPrintable(QString::number(r)));
        QVERIFY(!lumetri::writeCube("/nonexistent-dir/x.cube", {&e}, 0, {}, 33, {}, &error));
    }

    // Save .look: SpeedGrade's XML with the table, read back the same as
    // the .cube of the grade.
    void lumetriSavesLook()
    {
        Effect e = effects::make("lumetri");
        e.strings["curveRed"] = "0,0;0.5,0.7;1,1";
        e.params["gammaL"] = Param{-20, {}};
        const QString cubePath = m_media.filePath("same.cube"), lookPath = m_media.filePath("same.look");
        QString error;
        QVERIFY2(lumetri::writeLook(lookPath, {&e}, 0, {}, 17, "same", &error), qPrintable(error));
        QVERIFY(lumetri::writeCube(cubePath, {&e}, 0, {}, 17, "same", &error));
        QFile file(lookPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray text = file.readAll();
        QVERIFY(text.contains("<look>") && text.contains("<LUT>") && text.contains("<size>\"17\"</size>"));
        const auto look = lumetri::loadCube(lookPath, &error), cube = lumetri::loadCube(cubePath, &error);
        QVERIFY2(look && cube && look->size == 17, qPrintable(error));
        QCOMPARE(look->image, cube->image);
        // A .look without a table says so.
        const QString empty = m_media.filePath("empty.look");
        QFile bare(empty);
        QVERIFY(bare.open(QIODevice::WriteOnly));
        bare.write("<?xml version=\"1.0\"?><look><shaders/></look>");
        bare.close();
        QVERIFY(!lumetri::loadCube(empty, &error));
        QVERIFY(error.contains("empty.look"));
    }

    void scopeVariantsAndEyedropper()
    {
        // Left half pure red, right half mid grey.
        QImage frame(64, 32, QImage::Format_RGBA8888);
        frame.fill(QColor(128, 128, 128));
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                frame.setPixelColor(x, y, Qt::red);
        ScopeItem::Options options;
        // Rec. 601 weighs red more than Rec. 709: 76 against 54.
        options.colorspace = "rec601";
        QCOMPARE(ScopeItem::histogram(frame, 3, "rec601")[76], 32 * 32);
        QCOMPARE(ScopeItem::histogram(frame, 3, "rec709")[54], 32 * 32);
        QImage wave = ScopeItem::waveform(frame, "luma", options);
        QVERIFY(qGreen(wave.pixel(10, 255 - 76)) > 100);
        // Unclamped, the plot runs -20 to 120 IRE over 358 rows.
        options.colorspace = "rec709";
        options.clamp = false;
        wave = ScopeItem::waveform(frame, "luma", options);
        QCOMPARE(wave.height(), 358);
        const auto row = [](double level) { return int(std::lround((1.2 - level) / 1.4 * 357)); };
        QVERIFY(qGreen(wave.pixel(50, row(128 / 255.0))) > 100);
        // YC: red's chroma swings its composite well above and below its
        // luma; grey has none.
        wave = ScopeItem::waveform(frame, "yc", options);
        const double redLuma = 0.2126, swing = std::hypot(0.492 * -redLuma, 0.877 * (1 - redLuma));
        QVERIFY(qBlue(wave.pixel(10, row(redLuma + swing))) > 100);
        QVERIFY(qBlue(wave.pixel(10, row(std::max(-0.2, redLuma - swing)))) > 100); // past -20 IRE, on the edge
        QVERIFY(qBlue(wave.pixel(50, row(redLuma + swing))) == 0);
        options.clamp = true;
        wave = ScopeItem::waveform(frame, "yc", options);
        QVERIFY(qBlue(wave.pixel(10, 255)) > 100); // cut off at 0 IRE
        // YUV parade: grey's Cb and Cr sit in the middle; red's Cr is at the top.
        options.paradeType = "yuv";
        const QImage parade = ScopeItem::parade(frame, options);
        QCOMPARE(parade.width(), 64 * 3);
        QVERIFY(qBlue(parade.pixel(64 + 50, 128)) > 100);
        QVERIFY(qRed(parade.pixel(128 + 10, 0)) > 100);
        // HLS vectorscope: red at the edge where the YUV scope's R target is.
        const QImage hls = ScopeItem::vectorscope(frame, true, options);
        QVERIFY(qGreen(hls.pixel(128, 128)) > 100);
        const double angle = std::atan2(0.5, -0.2126 / (2 * (1 - 0.0722)));
        const int hx = std::clamp(int(128 + std::cos(angle) * 0.5 * 254), 0, 255), hy = std::clamp(int(128 - std::sin(angle) * 0.5 * 254), 0, 255);
        QVERIFY(qGreen(hls.pixel(hx, hy)) > 100);

        // The eyedropper averages a small square; Auto reads the levels.
        QCOMPARE(ScopeSource::sample(frame, 0.1, 0.5, 2), QColor(Qt::red));
        QCOMPARE(ScopeSource::sample(frame, 0.9, 0.5, 2), QColor(128, 128, 128));
        QVERIFY(!ScopeSource::sample(QImage(), 0.5, 0.5, 2).isValid());
        const QVariantMap levels = ScopeSource::levelsOf(frame);
        QVERIFY(std::abs(levels.value("low").toDouble() - 54 / 255.0) < 0.01);
        QVERIFY(std::abs(levels.value("high").toDouble() - 128 / 255.0) < 0.01);
        QVERIFY(ScopeSource::levelsOf(QImage()).isEmpty());
        // Picking waits for a frame, then answers once.
        ScopeSource *source = ScopeSource::instance();
        QSignalSpy picked(source, &ScopeSource::picked);
        source->startPick("wb");
        QVERIFY(source->picking() && source->wanted());
        source->cancelPick();
        QVERIFY(!source->picking() && !source->wanted());
        source->startPick("wb");
        source->deliver(frame);
        QTRY_VERIFY(source->hasFrame());
        source->pick(0.1, 0.5);
        QCOMPARE(picked.size(), 1);
        QCOMPARE(picked[0][0].toString(), QString("wb"));
        QCOMPARE(picked[0][1].value<QColor>(), QColor(Qt::red));
        QVERIFY(!source->picking() && !source->wanted());
    }

    void keyframeBezierHandles()
    {
        // Eased keys are a smoothstep; dragging a handle bends the curve.
        Param p;
        p.keys = {{0, 0, 2}, {30, 100, 2}};
        QVERIFY(std::abs(p.at(15) - 50) < 1e-6);
        QVERIFY(std::abs(p.velocityAt(0.5)) < 1);
        QCOMPARE(p.outHandle(0).speed, 0.0);
        QVERIFY(p.setHandles(0, 0, 0.33, 10, 0.5));
        QVERIFY(p.at(5) > 30);                 // leaves fast now
        QCOMPARE(p.at(30), 100.0);             // ends stay put
        QVERIFY(std::abs(p.velocityAt(0.2) - 10) < 0.5);
        // Auto Bezier becomes Continuous when its handles move.
        Param a;
        a.keys = {{0, 0, 5}, {10, 50, 5}, {20, 0, 5}};
        QVERIFY(a.setHandles(10, 2, 0.4, 2, 0.4));
        QCOMPARE(a.keys[1].interpolation, 6);
        // Picking an interpolation drops the dragged handles.
        QVERIFY(a.setInterpolation(10, 0));
        QCOMPARE(a.keys[1].outInfluence, 0.0);
        QVERIFY(a.setInterpolation(0, 0));
        QCOMPARE(a.at(5), 25.0);
        // A curved spatial path passes through the keys but bows between them.
        Param x;
        x.keys = {{0, 0, 0}, {10, 100, 0}, {20, 100, 0}};
        const double straight = x.at(15);
        for (Keyframe &k : x.keys)
            k.spatial = 1;
        QCOMPARE(x.at(10), 100.0);
        QVERIFY(x.at(15) != straight);
        // Auto Bezier overshoots the held key at 100; Continuous Bezier doesn't.
        double peak = 0;
        for (double t = 10; t <= 20; t += 0.5)
            peak = std::max(peak, x.at(t));
        QVERIFY(peak > 100.5);
        for (Keyframe &k : x.keys)
            k.spatial = 2;
        peak = 0;
        for (double t = 0; t <= 20; t += 0.5)
            peak = std::max(peak, x.at(t));
        QVERIFY2(peak <= 100.0 + 1e-9, qPrintable(QString::number(peak)));
        QCOMPARE(x.at(10), 100.0);
        QVERIFY(x.at(5) > 0 && x.at(5) < 100);
        // Handles and spatial survive JSON; old three-number keys still read.
        Keyframe back;
        QVERIFY(keyframeFromJson(keyframeToJson(p.keys[0]), back));
        QCOMPARE(back, p.keys[0]);
        QCOMPARE(keyframeToJson(Keyframe{5, 1, 0}).size(), 3);
        QVERIFY(keyframeFromJson(QJsonArray{4, 2, 3}, back));
        QCOMPARE(back.interpolation, 3);
        QCOMPARE(back.outInfluence, 0.0);
    }

    void graphicLayersArrangeAndAlign()
    {
        Timeline timeline;
        const int id = timeline.addTitle(0, "Back", 60);
        QVERIFY(id);
        QVERIFY(timeline.addLayer(id, "shape"));
        QVERIFY(timeline.addLayer(id, "text"));
        auto layers = [&] {
            QStringList types;
            for (const Effect &e : timeline.state().find(id)->effects)
                if (effects::isLayer(e.type))
                    types << e.type + ":" + e.strings.value("text", "").toString();
            return types;
        };
        auto indexOf = [&](const QString &type, int nth = 0) {
            const auto &list = timeline.state().find(id)->effects;
            for (int i = 0; i < list.size(); ++i)
                if (list[i].type == type && nth-- == 0)
                    return i;
            return -1;
        };
        // The first text layer goes to the front (the end of the list).
        const int back = indexOf("text");
        const int front = timeline.arrangeLayer(id, back, "front");
        QVERIFY(front > back);
        QCOMPARE(layers().last(), QString("text:Back"));
        QCOMPARE(timeline.arrangeLayer(id, front, "front"), front); // already there
        const int moved = timeline.arrangeLayer(id, front, "backward");
        QVERIFY(moved < front);
        QVERIFY(timeline.arrangeLayer(id, moved, "back") >= 0);
        QCOMPARE(layers().first(), QString("text:Back"));
        // Align one layer to the frame's left edge, then several to each other.
        const int shape = indexOf("shape");
        QVERIFY(timeline.alignLayers(id, {shape}, "left", 0));
        const Effect &s = timeline.state().find(id)->effects[shape];
        QVERIFY(std::abs(s.param("x", 0) - (-1920 / 2.0 + 300)) < 0.11); // 600 wide by default
        QVERIFY(timeline.alignLayers(id, {shape}, "bottom", 0));
        QVERIFY(std::abs(timeline.state().find(id)->effects[shape].param("y", 0) - (1080 / 2.0 - 60)) < 0.11);
        QVERIFY(!timeline.alignLayers(id, {shape, indexOf("text")}, "distributeH", 0)); // needs three
        QVERIFY(timeline.addLayer(id, "shape"));
        const int a = indexOf("shape", 0), b = indexOf("shape", 1);
        timeline.setParam(id, a, "x", -600, 0);
        timeline.setParam(id, b, "x", 600, 0);
        timeline.setParam(id, b, "width", 200, 0);
        const int t = indexOf("text", 1);
        timeline.setParam(id, t, "x", 500, 0);
        QVERIFY(timeline.alignLayers(id, {a, b, t}, "distributeH", 0));
        // Even gaps: what's between the outer two splits in half around the middle one.
        const auto &fx = timeline.state().find(id)->effects;
        const QRectF ra = Compositor::layerBox(fx[a], 0).translated(fx[a].param("x", 0), 0);
        const QRectF rb = Compositor::layerBox(fx[b], 0).translated(fx[b].param("x", 0), 0);
        const QRectF rt = Compositor::layerBox(fx[t], 0).translated(fx[t].param("x", 0), 0);
        QVERIFY2(std::abs((rt.left() - ra.right()) - (rb.left() - rt.right())) < 0.5,
                 qPrintable(QString("%1 %2").arg(rt.left() - ra.right()).arg(rb.left() - rt.right())));
        // Replace Fonts reaches every text layer, as one undo step.
        QVERIFY(timeline.fontsInUse().contains("Noto Sans"));
        QCOMPARE(timeline.replaceFont("Noto Sans", "DejaVu Serif"), 2);
        QVERIFY(!timeline.fontsInUse().contains("Noto Sans"));
        timeline.undo();
        QVERIFY(timeline.fontsInUse().contains("Noto Sans"));
    }

    void textLayerControls()
    {
        Effect text = effects::make("text");
        text.strings["text"] = "Tall\nline";
        const QRectF plain = Compositor::layerBox(text, 0);
        Effect vertical = text;
        vertical.strings["orientation"] = "Vertical";
        QVERIFY(Compositor::layerBox(vertical, 0).height() > plain.height());
        Effect tsume = text;
        tsume.params["tsume"].value = 100;
        QVERIFY(Compositor::layerBox(tsume, 0).width() < plain.width());
        Effect small = text;
        small.strings["caps"] = "Small Caps";
        QVERIFY(Compositor::layerBox(small, 0).width() != plain.width());
        // Justified lines fill the block; every alignment draws something.
        for (const char *align : {"Left", "Right", "Justify Left", "Justify All", "Justify Center"}) {
            Effect e = text;
            e.strings["text"] = "a few words here\nshort";
            e.strings["align"] = align;
            e.params["underline"].value = 1;
            e.params["fauxItalic"].value = 1;
            e.params["fauxBold"].value = 1;
            e.strings["script"] = "Superscript";
            const QImage image = Compositor::renderGraphic({e}, 0, 0.25, QSize(1920, 1080));
            QVERIFY2(!image.isNull() && image.pixelColor(image.width() / 2, image.height() / 2).alpha() >= 0, align);
        }
        // A polygon is a closed shape with its corners on the box.
        Effect polygon = effects::make("shape");
        polygon.strings["shape"] = "Polygon";
        polygon.params["sides"].value = 3;
        polygon.params["width"].value = 400;
        polygon.params["height"].value = 400;
        const QRectF box = Compositor::layerBox(polygon, 0);
        QVERIFY(std::abs(box.top() + 200) < 0.5 && box.bottom() < 200); // point up, base above the box's floor
        // Mask with Text cuts the text out of the shape under it.
        Effect under = effects::make("shape");
        under.params["width"].value = 1920;
        under.params["height"].value = 1080;
        Effect mask = effects::make("text");
        mask.strings["text"] = "MMMM";
        mask.params["size"].value = 400;
        mask.params["maskWithText"].value = 1;
        const QImage cut = Compositor::renderGraphic({under, mask}, 0, 0.25, QSize(1920, 1080));
        QCOMPARE(cut.pixelColor(10, 10).alpha(), 255);
        int holes = 0;
        for (int x = 0; x < cut.width(); ++x)
            holes += cut.pixelColor(x, cut.height() / 2).alpha() == 0;
        QVERIFY(holes > 10);
        // Stroke positions all draw.
        for (int position = 0; position < 3; ++position) {
            Effect stroked = polygon;
            stroked.params["strokeOn"].value = 1;
            stroked.params["strokePosition"].value = position;
            QVERIFY(!Compositor::renderGraphic({stroked}, 0, 0.25, QSize(1920, 1080)).isNull());
        }
        // Gradient fills: left to right at 90°, top to bottom at 180°,
        // from the middle out when radial.
        Effect bar = effects::make("shape");
        bar.params["width"].value = 1600;
        bar.params["height"].value = 800;
        bar.strings["fillType"] = "Linear Gradient";
        bar.strings["color"] = "#ff0000";
        bar.strings["color2"] = "#0000ff";
        QImage g = Compositor::renderGraphic({bar}, 0, 0.25, QSize(1920, 1080));
        QVERIFY(g.pixelColor(50, 135).red() > 200 && g.pixelColor(50, 135).blue() < 60);
        QVERIFY(g.pixelColor(430, 135).blue() > 200 && g.pixelColor(430, 135).red() < 60);
        bar.params["gradientAngle"].value = 180;
        g = Compositor::renderGraphic({bar}, 0, 0.25, QSize(1920, 1080));
        QVERIFY(g.pixelColor(240, 40).red() > 200 && g.pixelColor(240, 230).blue() > 200);
        bar.strings["fillType"] = "Radial Gradient";
        g = Compositor::renderGraphic({bar}, 0, 0.25, QSize(1920, 1080));
        QVERIFY(g.pixelColor(240, 135).red() > 230 && g.pixelColor(50, 135).blue() > g.pixelColor(240, 135).blue());
        // A second stroke rings the shape beyond the first.
        Effect ringed = effects::make("shape");
        ringed.params["width"].value = 400;
        ringed.params["height"].value = 400;
        ringed.params["strokeOn"].value = 1;
        ringed.params["outline"].value = 20;
        ringed.strings["outlineColor"] = "#00ff00";
        ringed.params["stroke2On"].value = 1;
        ringed.params["outline2"].value = 40;
        ringed.strings["outlineColor2"] = "#ff00ff";
        g = Compositor::renderGraphic({ringed}, 0, 1, QSize(1920, 1080));
        // The box spans 760..1160 across; the first stroke 740..760, the second 700..740.
        QVERIFY2(g.pixelColor(750, 540).green() > 200 && g.pixelColor(750, 540).red() < 60, qPrintable(g.pixelColor(750, 540).name()));
        QVERIFY2(g.pixelColor(720, 540).red() > 200 && g.pixelColor(720, 540).green() < 60, qPrintable(g.pixelColor(720, 540).name()));
        QCOMPARE(g.pixelColor(690, 540).alpha(), 0);
        // Background size and corner radius: a wider box with rounded corners.
        Effect caption = effects::make("text");
        caption.strings["text"] = "Hi";
        caption.params["bgOpacity"].value = 100;
        caption.params["bgPadding"].value = 100;
        caption.params["bgRadius"].value = 0;
        caption.params["fillOn"].value = 0;
        g = Compositor::renderGraphic({caption}, 0, 1, QSize(1920, 1080));
        int left = -1;
        for (int x = 0; x < g.width() && left < 0; ++x)
            if (g.pixelColor(x, 540).alpha() > 128)
                left = x;
        caption.params["bgPadding"].value = 30;
        g = Compositor::renderGraphic({caption}, 0, 1, QSize(1920, 1080));
        int narrow = -1;
        for (int x = 0; x < g.width() && narrow < 0; ++x)
            if (g.pixelColor(x, 540).alpha() > 128)
                narrow = x;
        QVERIFY2(left >= 0 && narrow > left + 30, qPrintable(QString("%1 %2").arg(left).arg(narrow)));
        caption.params["bgRadius"].value = 60;
        g = Compositor::renderGraphic({caption}, 0, 1, QSize(1920, 1080));
        int top = -1;
        for (int y = 0; y < g.height() && top < 0; ++y)
            if (g.pixelColor(960, y).alpha() > 128)
                top = y;
        QVERIFY(top > 0 && g.pixelColor(narrow + 1, top + 1).alpha() < 128);
        // Two shadows: the second further out.
        Effect shadowed = effects::make("shape");
        shadowed.params["width"].value = 200;
        shadowed.params["height"].value = 200;
        shadowed.params["shadow2On"].value = 1;
        shadowed.params["shadow2Distance"].value = 300;
        shadowed.params["shadow2Size"].value = 0;
        shadowed.params["shadow2Opacity"].value = 100;
        shadowed.params["shadow2Angle"].value = 90;
        shadowed.strings["shadow2Color"] = "#ff0000";
        g = Compositor::renderGraphic({shadowed}, 0, 1, QSize(1920, 1080));
        QVERIFY2(g.pixelColor(1260, 540).red() > 200, qPrintable(g.pixelColor(1260, 540).name()));
        QCOMPARE(g.pixelColor(1110, 540).alpha(), 0);
        // Tabs line up on Tab Width.
        Effect tabbed = effects::make("text");
        tabbed.strings["text"] = "a\tb";
        tabbed.strings["align"] = "Left";
        tabbed.params["tabWidth"].value = 400;
        Effect spaced = tabbed;
        spaced.strings["text"] = "a b";
        QVERIFY(Compositor::layerBox(tabbed, 0).width() > Compositor::layerBox(spaced, 0).width() + 250);
    }

    void imageLayerFromFile()
    {
        QTemporaryDir dir;
        QImage red(200, 100, QImage::Format_ARGB32);
        red.fill(Qt::red);
        const QString path = dir.filePath("logo.png");
        QVERIFY(red.save(path));
        Effect layer = effects::make("image");
        layer.strings["path"] = path;
        QCOMPARE(Compositor::layerBox(layer, 0).size(), QSizeF(200, 100));
        const QImage frame = Compositor::renderGraphic({layer}, 0, 0.5, QSize(1920, 1080));
        QCOMPARE(frame.pixelColor(480, 270), QColor(Qt::red));
        QCOMPARE(frame.pixelColor(10, 10).alpha(), 0);
        // A missing file keeps a box to find and relink it by.
        layer.strings["path"] = dir.filePath("gone.png");
        QCOMPARE(Compositor::layerBox(layer, 0).size(), QSizeF(320, 180));
        const QImage offline = Compositor::renderGraphic({layer}, 0, 0.5, QSize(1920, 1080));
        int marked = 0;
        for (int x = 380; x < 580; ++x)
            marked += offline.pixelColor(x, 270).alpha() > 0;
        QVERIFY(marked > 5);
    }

    void maskPathTracking()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A white square drifting right and down across black.
        const QString moving = m_media.filePath("moving.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=c=black:s=320x180:r=25:d=2", "-f", "lavfi", "-i", "color=c=white:s=40x40:r=25:d=2",
                        "-filter_complex", "[0][1]overlay=x='40+t*50':y='60+t*10':shortest=1", "-pix_fmt", "yuv420p", moving}));
        MediaPool pool;
        pool.load({moving}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(moving, 0).first().toInt();
        QVERIFY(id);
        int index = -1;
        for (int i = 0; i < timeline.state().find(id)->effects.size(); ++i)
            if (timeline.state().find(id)->effects[i].type == "opacity")
                index = i;
        QVERIFY(index >= 0);
        QVERIFY(timeline.setParams(id, index, {{"maskShape", 1}, {"maskX", 60.0 / 320 * 100}, {"maskY", 80.0 / 180 * 100},
                                               {"maskWidth", 60.0 / 320 * 100}, {"maskHeight", 60.0 / 180 * 100}}, 0));
        QSignalSpy done(&timeline, &Timeline::maskTracked);
        QVERIFY(timeline.trackMask(id, 0, 1, true, 0));
        QVERIFY(timeline.maskTracking());
        QVERIFY(done.wait(60000));
        QVERIFY(!timeline.maskTracking());
        QVERIFY(done.first().at(1).toInt() > 20);
        QCOMPARE(timeline.undoText(), QString("Track Mask"));
        // A second in, the square's center is at (110, 90) of 320 x 180.
        const Clip *clip = timeline.state().find(id);
        const Effect &op = clip->effects[index];
        const double at = clip->sourceAt(double(clip->start) + timeline.state().fps());
        const double x = op.param("maskX", at) / 100 * 320, y = op.param("maskY", at) / 100 * 180;
        QString keys;
        for (const Keyframe &k : op.params.value("maskX").keys.mid(0, 8))
            keys += QString(" %1:%2").arg(k.time).arg(k.value);
        QVERIFY2(std::abs(x - 110) < 4 && std::abs(y - 90) < 4, qPrintable(QString("%1, %2 at %3;").arg(x).arg(y).arg(at) + keys));
        QVERIFY(op.params.value("maskX").animated() && !op.params.value("maskWidth").animated());
        // One frame back from there moves only that one frame.
        done.clear();
        const qint64 second = clip->start + qint64(timeline.state().fps());
        QVERIFY(timeline.trackMask(id, second, -1, false, 2));
        QVERIFY(done.wait(20000));
        QCOMPARE(done.first().at(1).toInt(), 1);
        QVERIFY(timeline.state().find(id)->effects[index].params.value("maskRotation").animated());
    }

    void lumetriApplyMatch()
    {
        // A grey ramp, and a reference of it warmer and darker.
        QImage ramp(256, 144, QImage::Format_RGB32), warm(256, 144, QImage::Format_RGB32);
        for (int x = 0; x < 256; ++x)
            for (int y = 0; y < 144; ++y) {
                ramp.setPixel(x, y, qRgb(x, x, x));
                warm.setPixel(x, y, qRgb(int(x * 0.95), int(x * 0.8), int(x * 0.6)));
            }
        const QString still = m_media.filePath("ramp.png"), reference = m_media.filePath("warm.png");
        QVERIFY(ramp.save(still) && warm.save(reference));
        MediaPool pool;
        pool.load({still}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(still, 0).first().toInt();
        QVERIFY(id);
        QVERIFY(timeline.addEffect({id}, "lumetri"));
        const QVariantMap wheels = timeline.matchColor(id, 10, reference, false);
        QVERIFY(wheels.contains("gainX") && wheels.contains("gammaL"));
        int index = -1;
        for (int i = 0; i < timeline.state().find(id)->effects.size(); ++i)
            if (timeline.state().find(id)->effects[i].type == "lumetri")
                index = i;
        QVERIFY(timeline.setParams(id, index, wheels, 10, "Apply Match"));
        QCOMPARE(timeline.undoText(), QString("Apply Match"));
        // The graded ramp now sits close to the reference, channel by channel.
        Compositor compositor(RenderOptions{false});
        const QImage graded = Compositor::flatten(compositor.layers(timeline.state(), 10, 1.0), QSize(256, 144));
        const QImage &target = warm;
        double before = 0, after = 0;
        for (const int x : {64, 128, 192}) {
            const QColor g(graded.pixel(x, 72)), r(target.pixel(x, 10)), o(ramp.pixel(x, 10));
            before += std::abs(o.red() - r.red()) + std::abs(o.green() - r.green()) + std::abs(o.blue() - r.blue());
            after += std::abs(g.red() - r.red()) + std::abs(g.green() - r.green()) + std::abs(g.blue() - r.blue());
        }
        QString dump;
        for (auto it = wheels.begin(); it != wheels.end(); ++it)
            dump += it.key() + "=" + it.value().toString() + " ";
        for (const int x : {64, 128, 192})
            dump += QColor(graded.pixel(x, 72)).name() + "/" + QColor(target.pixel(x, 10)).name() + " ";
        QVERIFY2(after < before * 0.35, qPrintable(QString("before %1 after %2 ").arg(before).arg(after) + dump));
        // Faces: skin reads as skin, a grey ramp doesn't.
        QImage skin(64, 64, QImage::Format_RGB32);
        skin.fill(qRgb(224, 172, 140));
        QVERIFY(colormatch::skinShare(skin) > 0.9);
        QVERIFY(colormatch::skinShare(ramp) < 0.05);
    }

    void closedCaptionTracks()
    {
        // Embedded closed captions land on a track of their standard; the
        // unused default Subtitle track becomes it.
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const QVariantList ids = timeline.placeMedia(m_colors, 0);
        QVERIFY(!ids.isEmpty());
        const QString srt = "1\n00:00:00,000 --> 00:00:01,000\nHELLO\n";
        QCOMPARE(timeline.addClipCaptions(ids.first().toInt(), srt, "cea708"), 1);
        QCOMPARE(timeline.state().captionTracks.size(), 1);
        QCOMPARE(timeline.state().captionTracks[0].format, QString("cea708"));
        QCOMPARE(timeline.state().captionTracks[0].stream, QString("Service 1"));
        QCOMPARE(timeline.addClipCaptions(ids.first().toInt(), srt, "cea608"), 1);
        QCOMPARE(timeline.state().captionTracks.size(), 2);
        QCOMPARE(timeline.state().captionTracks[1].name, QString("CEA-608 CC1"));
        // Saved and read back with their standards.
        const TimelineState back = TimelineState::fromJson(timeline.state().toJson());
        QCOMPARE(back.captionTracks, timeline.state().captionTracks);
        QCOMPARE(captionFormat("teletext").maxChars, 37);
    }

    void captionTracksAndStyles()
    {
        Timeline timeline;
        const int first = timeline.addCaption(0, 30, "One");
        QVERIFY(first);
        QCOMPARE(timeline.state().captionTracks.size(), 1);
        QCOMPARE(timeline.addCaptionTrack("French"), 1);
        timeline.addCaption(0, 30, "Un");
        QCOMPARE(timeline.captions().size(), 1);
        QCOMPARE(timeline.state().captions.size(), 2); // one per track, both kept
        QVERIFY(timeline.state().toSrt().contains("Un") && !timeline.state().toSrt().contains("One"));
        QCOMPARE(timeline.state().captionAt(10)->text, QString("Un"));
        const int style = timeline.newCaptionStyle("Big", {{"size", 9}, {"position", "Top"}, {"color", "#ff0000"}});
        QVERIFY(timeline.setCaptionTrackStyle(1, style));
        QCOMPARE(timeline.state().captionStyleFor(*timeline.state().captionAt(10)).size, 9.0);
        // A caption's own style wins over its track's.
        const int own = timeline.newCaptionStyle("Small", {{"size", 2}});
        QVERIFY(timeline.setCaptionsStyle({timeline.state().captionAt(10)->id}, own));
        QCOMPARE(timeline.state().captionStyleFor(*timeline.state().captionAt(10)).size, 2.0);
        // Everything survives a save, and old files read as one Subtitle track.
        const TimelineState back = TimelineState::fromJson(timeline.state().toJson());
        QCOMPARE(back.captionTracks, timeline.state().captionTracks);
        QCOMPARE(back.captionStyles, timeline.state().captionStyles);
        QCOMPARE(back.captions, timeline.state().captions);
        QCOMPARE(back.activeCaptionTrack, 1);
        QJsonObject old = timeline.state().toJson();
        old.remove("captionTracks");
        old.remove("captionStyles");
        old.remove("activeCaptionTrack");
        QJsonArray list;
        for (const QJsonValue c : old.value("captions").toArray()) {
            QJsonObject o = c.toObject();
            o.remove("track");
            o.remove("style");
            list.append(o);
        }
        old["captions"] = list;
        const TimelineState legacy = TimelineState::fromJson(old);
        QCOMPARE(legacy.captionTracks.size(), 1);
        QCOMPARE(legacy.captions.size(), 2);
        QVERIFY(legacy.captionAt(10));
        // Burned in with the style: red text at the top.
        const CaptionStyle red = timeline.state().findCaptionStyle(style) ? *timeline.state().findCaptionStyle(style) : CaptionStyle();
        const QImage image = Compositor::captionImage("Hello", QSize(640, 360), red);
        bool topRed = false, bottomAny = false;
        for (int y = 0; y < 180 && !topRed; ++y)
            for (int x = 0; x < 640; ++x)
                if (image.pixelColor(x, y).red() > 200 && image.pixelColor(x, y).green() < 60) { topRed = true; break; }
        for (int y = 200; y < 360; ++y)
            for (int x = 0; x < 640; ++x)
                bottomAny |= image.pixelColor(x, y).alpha() > 0;
        QVERIFY(topRed && !bottomAny);
        // Upgrade to a graphic: a title over the caption's time, the caption gone.
        const int captionId = timeline.state().captionAt(10)->id;
        timeline.setCaptionsStyle({captionId}, 0);
        const QVariantList made = timeline.upgradeCaptionsToGraphics({captionId});
        QCOMPARE(made.size(), 1);
        const Clip *title = timeline.state().find(made.first().toInt());
        QVERIFY(title && title->kind == "title" && title->start == 0 && title->duration == 30);
        QCOMPARE(title->effect("text")->strings.value("color").toString(), QString("#ff0000"));
        QVERIFY(title->effect("text")->param("y", 0) < 0);
        QVERIFY(!timeline.state().captionAt(10));
        // Restore Captions from Graphic: the caption comes back, the title goes.
        const QString words = timeline.state().find(made.first().toInt())->item.value("fromCaption").toMap().value("text").toString();
        QVERIFY(!words.isEmpty());
        const QVariantList restored = timeline.restoreCaptionsFromGraphics(made);
        QCOMPARE(restored.size(), 1);
        QVERIFY(!timeline.state().find(made.first().toInt()));
        QVERIFY(timeline.state().captionAt(10));
        QCOMPARE(timeline.state().captionAt(10)->text, words);
        QCOMPARE(timeline.state().captionAt(10)->duration, qint64(30));
        // A graphic that never was a caption gives its text.
        const int plain = timeline.addTitle(200, "From a title", 20);
        QCOMPARE(timeline.restoreCaptionsFromGraphics({plain}).size(), 1);
        QCOMPARE(timeline.state().captionAt(205)->text, QString("From a title"));
        QVERIFY(timeline.upgradeCaptionsToGraphics({timeline.state().captionAt(10)->id}).size() == 1);
        QVERIFY(timeline.removeCaption(timeline.state().captionAt(205)->id));
        // Next/previous track wraps; deleting a track takes its captions.
        QVERIFY(timeline.activateCaptionTrack(1));
        QCOMPARE(timeline.activeCaptionTrack(), 0);
        QVERIFY(timeline.removeCaptionTrack(1));
        QCOMPARE(timeline.state().captions.size(), 1);
        QVERIFY(timeline.deleteCaptionStyle(style));
        QVERIFY(timeline.state().captionStyles.size() == 1);
    }

    void graphicsTemplateExportInstall()
    {
        QTemporaryDir data;
        Timeline timeline;
        PresetLibrary library(&timeline, data.path());
        const int id = timeline.addTitle(0, "Exported", 60);
        const int text = timeline.clip(id).value("effects").toList().first().toMap().value("index").toInt();
        timeline.setAnimated(id, text, "opacity", true, 0);
        timeline.setParam(id, text, "opacity", 0, 30);
        timeline.state(); // keys at 0 and 30 frames
        QVERIFY(timeline.setKeyHandles(id, text, "opacity", 0, 0, 0.3, 3, 0.5));
        const QString file = data.filePath("lower.pgt");
        QVERIFY(library.exportTemplate(file, id));
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject json = QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(json.value("keySeconds").toBool(), true);
        QVERIFY(json.value("fonts").toArray().contains(QJsonValue("Noto Sans")));
        const int before = library.templates().size();
        const QString installed = library.installTemplate(file);
        QVERIFY(!installed.isEmpty());
        QCOMPARE(library.templates().size(), before + 1);
        QVERIFY(library.installTemplate(data.filePath("nothing.mogrt")).isEmpty());
        // Inserted at another frame rate, keys land at the same seconds with the same handles.
        timeline.setSequenceFormat(1920, 1080, 60, 1);
        const int placed = library.insertTemplate(installed, 0);
        QVERIFY(placed);
        const Effect *layer = timeline.state().find(placed)->effect("text");
        QVERIFY(layer);
        const Param &opacity = layer->params["opacity"];
        QCOMPARE(opacity.keys.size(), 2);
        QVERIFY(std::abs(opacity.keys[1].time - 60) < 1e-6);
        QVERIFY(std::abs(opacity.keys[0].outSpeed - 1.5) < 1e-6);
    }

    // A software render timing, run by hand: A1EDIT_BENCH="lumetri blur half"
    // bin/test renderBenchmark (any of plain, lumetri, blur, twirl, half).
    void renderBenchmark()
    {
        if (qEnvironmentVariableIsEmpty("A1EDIT_BENCH") || m_colors.isEmpty())
            QSKIP("bench only");
        const QString file = m_media.filePath("bench.mp4");
        if (!QFileInfo::exists(file))
            QVERIFY(ffmpeg({"-f", "lavfi", "-i", "testsrc2=s=1920x1080:r=30:d=4", "-c:v", "libx264", "-pix_fmt", "yuv420p", file}));
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(file), -1, -1, 0, 0, 3, false, true, false).first();
        const QString mode = qEnvironmentVariable("A1EDIT_BENCH");
        if (mode.contains("coverage")) {
            QElapsedTimer t;
            t.start();
            for (int i = 0; i < 30; ++i)
                maskshape::coverage(1, QRectF(400, 200, 1000, 600), 0, 0, 100, {}, QSizeF(1920, 1080), QSize(1920, 1080));
            qInfo() << "30 feathered 1080p mask coverages:" << t.elapsed() << "ms";
            return;
        }
        if (mode.contains("lumetri")) {
            state.addEffect(id, "lumetri");
            state.find(id)->effects.last().params["exposure"] = Param{0.5, {}};
            state.find(id)->effects.last().params["saturation"] = Param{140, {}};
        }
        if (mode.contains("blur")) {
            state.addEffect(id, "blur");
            state.find(id)->effects.last().params["blurriness"] = Param{20, {}};
        }
        if (mode.contains("unsharp")) {
            state.addEffect(id, "unsharpMask");
            state.find(id)->effects.last().params["amount"] = Param{80, {}};
        }
        if (mode.contains("key")) {
            state.addEffect(id, "ultraKey");
        }
        if (mode.contains("twirl")) {
            state.addEffect(id, "twirl");
            state.find(id)->effects.last().params["angle"] = Param{90, {}};
        }
        Compositor compositor(RenderOptions{false});
        const double scale = mode.contains("half") ? 0.5 : 1.0;
        QElapsedTimer timer;
        timer.start();
        qint64 build = 0;
        for (int f = 0; f < 60; ++f) {
            QElapsedTimer t;
            t.start();
            const FrameLayers layers = compositor.layers(state, f, scale);
            build += t.nsecsElapsed();
            const QImage image = Compositor::flatten(layers, QSize(1920 * scale, 1080 * scale));
            QVERIFY(!image.isNull());
        }
        qInfo() << mode << "60 frames:" << timer.elapsed() << "ms, layers()" << build / 1000000 << "ms";
    }

    void localTemplateFolders()
    {
        QTemporaryDir data, shared;
        Timeline timeline;
        PresetLibrary library(&timeline, data.path());
        const int id = timeline.addTitle(0, "Shared Title", 60);
        QVERIFY(QDir(shared.path()).mkpath("team/lower thirds"));
        QVERIFY(library.exportTemplate(shared.filePath("team/lower thirds/strap.pgt"), id));
        QFile junk(shared.filePath("notes.json"));
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write("{\"name\": \"not a template\"}");
        junk.close();
        const int before = library.templates().size();
        QSignalSpy changed(&library, &PresetLibrary::changed);
        QVERIFY(library.addTemplateFolder(shared.path()));
        QVERIFY(!library.addTemplateFolder(shared.path()));          // once
        QVERIFY(!library.addTemplateFolder(data.filePath("missing"))); // folders only
        QCOMPARE(changed.count(), 1);
        QCOMPARE(library.templateFolders(), QStringList{QDir::cleanPath(shared.path())});
        // Read in place, subfolders too; files without layers are left out.
        const QVariantList all = library.templates();
        QCOMPARE(all.size(), before + 1);
        const QVariantMap found = all.last().toMap();
        QCOMPARE(found.value("folder").toString(), QDir::cleanPath(shared.path()));
        QVERIFY(found.value("path").toString().endsWith("strap.pgt"));
        // It inserts like any template, and Delete leaves the file alone.
        QVERIFY(library.insertTemplate(found.value("path").toString(), 90));
        QVERIFY(!library.deleteTemplate(found.value("path").toString()));
        QVERIFY(QFileInfo::exists(found.value("path").toString()));
        // Remembered by a new library on the same data folder.
        PresetLibrary again(&timeline, data.path());
        QCOMPARE(again.templateFolders().size(), 1);
        QVERIFY(again.removeTemplateFolder(shared.path()));
        QCOMPARE(again.templates().size(), before);
    }

    void videoClipLayerInGraphic()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Red for half a second, then blue.
        const QString file = m_media.filePath("layer.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=c=red:s=160x90:r=30:d=1,drawbox=c=blue:t=fill:enable='gte(t,0.5)'",
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", file}));
        Effect layer = effects::make("image");
        layer.strings["path"] = file;
        // The layer takes the video's size, and plays with the graphic.
        const QRectF box = Compositor::layerBox(layer, 0);
        QCOMPARE(box.size(), QSizeF(160, 90));
        const QImage first = Compositor::renderGraphic({layer}, 0, 1, QSize(1920, 1080), 30);
        const QColor red = first.pixelColor(960, 540);
        QVERIFY2(red.red() > 200 && red.blue() < 60, qPrintable(red.name()));
        const QImage later = Compositor::renderGraphic({layer}, 24, 1, QSize(1920, 1080), 30);
        const QColor blue = later.pixelColor(960, 540);
        QVERIFY2(blue.blue() > 200 && blue.red() < 60, qPrintable(blue.name()));
        QCOMPARE(later.pixelColor(960 + 100, 540).alpha(), 0); // only the layer's box
        // On a timeline, the graphic's frames follow the video (not one cached picture).
        Timeline timeline;
        const int id = timeline.addTitle(0, "Clip Layer", 60);
        QVERIFY(timeline.addLayer(id, "image"));
        const auto indexOf = [&](const QString &type) {
            const auto &fx = timeline.state().find(id)->effects;
            for (int i = 0; i < fx.size(); ++i)
                if (fx[i].type == type)
                    return i;
            return -1;
        };
        QVERIFY(timeline.removeEffect(id, indexOf("text")));
        QVERIFY(indexOf("image") >= 0);
        QVERIFY(timeline.setString(id, indexOf("image"), "path", file));
        Compositor compositor;
        const auto pixel = [&](qint64 frame) {
            const QImage image = Compositor::flatten(compositor.layers(timeline.state(), frame, 0.25), QSize(480, 270));
            return image.pixelColor(240, 135);
        };
        const QColor a = pixel(2), b = pixel(25);
        QVERIFY2(a.red() > 150 && b.blue() > 150, qPrintable(a.name() + " " + b.name()));
    }

    void graphicLayerGroups()
    {
        Timeline timeline;
        const int id = timeline.addTitle(0, "Grouped", 60);
        QVERIFY(timeline.addLayer(id, "shape"));
        QVERIFY(timeline.addLayer(id, "shape"));
        QVERIFY(timeline.addLayer(id, "text"));
        const auto layers = [&]() {
            QList<int> out;
            const auto &list = timeline.state().find(id)->effects;
            for (int i = 0; i < list.size(); ++i)
                if (effects::isLayer(list[i].type))
                    out.append(i);
            return out;
        };
        const QList<int> l = layers();
        QCOMPARE(l.size(), 4);
        // The back text and the front text gather next to each other at the front.
        const QString backText = timeline.state().find(id)->effects[l[0]].strings.value("uid").toString();
        QVERIFY(timeline.groupLayers(id, {l[0], l[3]}, "Lower Third"));
        const auto &fx = timeline.state().find(id)->effects;
        QCOMPARE(fx[l[2]].strings.value("group").toString(), QString("Lower Third"));
        QCOMPARE(fx[l[3]].strings.value("group").toString(), QString("Lower Third"));
        QCOMPARE(fx[l[2]].strings.value("uid").toString(), backText);
        QVERIFY(!fx[l[0]].strings.contains("group"));
        QCOMPARE(timeline.clip(id).value("effects").toList().at(l[3]).toMap().value("group").toString(), QString("Lower Third"));
        // Hide and show the whole group, rename it, then ungroup in one undo step each.
        QVERIFY(timeline.setLayerGroupEnabled(id, "Lower Third", false));
        QVERIFY(!timeline.state().find(id)->effects[l[2]].enabled && !timeline.state().find(id)->effects[l[3]].enabled);
        QVERIFY(timeline.state().find(id)->effects[l[0]].enabled);
        QVERIFY(timeline.renameLayerGroup(id, "Lower Third", "Name Strap"));
        QCOMPARE(timeline.state().find(id)->effects[l[3]].strings.value("group").toString(), QString("Name Strap"));
        QVERIFY(!timeline.setLayerGroupEnabled(id, "Lower Third", true));
        // Saved with the project.
        const TimelineState copy = TimelineState::fromJson(timeline.state().toJson());
        QCOMPARE(copy.find(id)->effects[l[2]].strings.value("group").toString(), QString("Name Strap"));
        QVERIFY(timeline.groupLayers(id, {l[2], l[3]}, ""));
        QVERIFY(!timeline.state().find(id)->effects[l[3]].strings.contains("group"));
        timeline.undo();
        QCOMPARE(timeline.state().find(id)->effects[l[3]].strings.value("group").toString(), QString("Name Strap"));
        // Only a title's layers group.
        QVERIFY(!timeline.groupLayers(id, {999}, "X"));
    }

    void responsiveDesignPosition()
    {
        Timeline timeline;
        const int id = timeline.addTitle(0, "Pinned", 60);
        QVERIFY(timeline.addLayer(id, "shape"));
        const auto indexOf = [&](const QString &type) {
            const auto &list = timeline.state().find(id)->effects;
            for (int i = 0; i < list.size(); ++i)
                if (list[i].type == type)
                    return i;
            return -1;
        };
        const int text = indexOf("text"), shape = indexOf("shape");
        const auto shown = [&](int index) {
            const QVector<Effect> pinned = Compositor::pinLayers(timeline.state().find(id)->effects, 0, QSizeF(1920, 1080));
            return Compositor::layerFrameRect(pinned[index], 0);
        };
        // The shape as a box behind the text, pinned by every edge.
        const QRectF before = shown(shape);
        const QRectF textBefore = shown(text);
        QVERIFY(timeline.pinLayer(id, shape, text, "ltrb", 0));
        QVERIFY(!timeline.pinLayer(id, text, shape, "l", 0)); // no loops
        QCOMPARE(shown(shape), before);
        timeline.setString(id, text, "text", timeline.state().find(id)->effects[text].strings.value("text").toString() + " and much more text");
        const QRectF textAfter = shown(text);
        QVERIFY(textAfter.width() > textBefore.width() + 50);
        const QRectF after = shown(shape);
        QVERIFY(std::abs(after.width() - (before.width() + textAfter.width() - textBefore.width())) < 1);
        QVERIFY(std::abs(after.left() - before.left() - (textAfter.left() - textBefore.left())) < 1);
        // The renderer and the monitor's layer list see the same box.
        const QVariantMap listed = timeline.graphicLayers(id, 0).at(1).toMap();
        QCOMPARE(listed.value("index").toInt(), shape);
        QVERIFY(std::abs(listed.value("w").toDouble() - after.width()) < 1);
        // Re-pinning keeps it where it shows.
        QVERIFY(timeline.pinLayer(id, shape, -2, "", 0));
        QVERIFY(std::abs(shown(shape).width() - after.width()) < 1);
        QVERIFY(!timeline.state().find(id)->effects[shape].strings.contains("pinTo"));
        // Pinned to the frame's right edge, it keeps its margin when the frame widens.
        QVERIFY(timeline.pinLayer(id, text, -1, "r", 0));
        const double margin = 960 - shown(text).right();
        timeline.setSequenceFormat(2400, 1080, 30, 1);
        const QVector<Effect> wide = Compositor::pinLayers(timeline.state().find(id)->effects, 0, QSizeF(2400, 1080));
        QVERIFY(std::abs(1200 - Compositor::layerFrameRect(wide[text], 0).right() - margin) < 1e-6);
        // Undo takes the pin away again.
        timeline.undo();
        timeline.undo();
        QVERIFY(timeline.state().find(id)->effects[text].strings.value("pinTo").toString().isEmpty());
    }

    void graphicsTextStyles()
    {
        Timeline timeline;
        const int a = timeline.addTitle(0, "First", 60);
        const int b = timeline.addTitle(100, "Second", 60);
        const auto textOf = [&](int id) {
            const auto &list = timeline.state().find(id)->effects;
            for (int i = 0; i < list.size(); ++i)
                if (list[i].type == "text")
                    return i;
            return -1;
        };
        const int ta = textOf(a), tb = textOf(b);
        timeline.setString(a, ta, "color", "#ff0000");
        timeline.setParam(a, ta, "size", 120, 0);
        timeline.setParam(a, ta, "x", 300, 0);
        const int style = timeline.createTextStyle(a, ta, "Red Title");
        QVERIFY(style > 0);
        QCOMPARE(timeline.textStyles().size(), 1);
        QVERIFY(timeline.textStyleMatches(a, ta));
        // Applying it to another graphic's text gives the look, not the place or words.
        QVERIFY(timeline.setLayerTextStyle(b, {tb}, style));
        const Effect *eb = &timeline.state().find(b)->effects[tb];
        QCOMPARE(eb->strings.value("color").toString(), QString("#ff0000"));
        QCOMPARE(eb->param("size", 0), 120.0);
        QCOMPARE(eb->param("x", 0), 0.0);
        QCOMPARE(eb->strings.value("text").toString(), QString("Second"));
        QCOMPARE(timeline.textStyles().first().toMap().value("uses").toInt(), 2);
        // An edit unlinks the look until it's pushed or synced.
        timeline.setString(a, ta, "font", "Noto Serif");
        QVERIFY(!timeline.textStyleMatches(a, ta));
        QVERIFY(timeline.pushTextStyle(a, ta));
        QVERIFY(timeline.textStyleMatches(a, ta));
        QCOMPARE(timeline.state().find(b)->effects[tb].strings.value("font").toString(), QString("Noto Serif"));
        timeline.setParam(b, tb, "size", 40, 100);
        QVERIFY(!timeline.textStyleMatches(b, tb));
        QVERIFY(timeline.syncTextStyle(b, tb));
        QCOMPARE(timeline.state().find(b)->effects[tb].param("size", 0), 120.0);
        // Styles save with the sequence.
        const TimelineState loaded = TimelineState::fromJson(timeline.state().toJson());
        QCOMPARE(loaded.textStyles.size(), 1);
        QCOMPARE(loaded.textStyles.first().name, QString("Red Title"));
        // Deleting the style leaves the layers as they look, unlinked.
        QVERIFY(timeline.deleteTextStyle(style));
        QVERIFY(timeline.textStyles().isEmpty());
        QVERIFY(!timeline.state().find(b)->effects[tb].strings.contains("styleId"));
        QCOMPARE(timeline.state().find(b)->effects[tb].strings.value("font").toString(), QString("Noto Serif"));
    }

    void effectPresetTypes()
    {
        QTemporaryDir data;
        Timeline timeline;
        PresetLibrary library(&timeline, data.path());
        // A 60-frame clip with blur keys at 10 and 50, with a dragged handle.
        const int source = timeline.addTitle(0, "Source", 60);
        QVERIFY(timeline.addEffect({source}, "blur"));
        const int blur = timeline.clip(source).value("effects").toList().last().toMap().value("index").toInt();
        timeline.setAnimated(source, blur, "blurriness", true, 10);
        timeline.setParam(source, blur, "blurriness", 80, 50);
        QVERIFY(timeline.setKeyHandles(source, blur, "blurriness", 10, 0, 0.3, 2, 0.4));
        QCOMPARE(timeline.keySpan(source), 60.0);
        const auto keysOn = [&](const QString &type) {
            const QString name = "Blur " + type;
            library.savePreset(name, source, {blur}, type, "a test");
            const QVariantMap preset = [&] {
                for (const QVariant &p : library.presets())
                    if (p.toMap().value("name") == name)
                        return p.toMap();
                return QVariantMap();
            }();
            if (preset.value("type") != type || preset.value("description") != "a test")
                return QList<Keyframe>();
            // Applied to a clip twice as long.
            const int target = timeline.addTitle(1000, "Target", 120);
            library.applyPreset(preset.value("path").toString(), {target});
            const Effect *fx = timeline.state().find(target)->effect("blur");
            return fx ? fx->params["blurriness"].keys : QList<Keyframe>();
        };
        const QList<Keyframe> scaled = keysOn("scale");
        QCOMPARE(scaled.size(), 2);
        QCOMPARE(scaled[0].time, 20.0);
        QCOMPARE(scaled[1].time, 100.0);
        QVERIFY(std::abs(scaled[0].outSpeed - 1.0) < 1e-9); // half as steep over twice the time
        const QList<Keyframe> fromIn = keysOn("in");
        QCOMPARE(fromIn.size(), 2);
        QCOMPARE(fromIn[0].time, 10.0);
        QCOMPARE(fromIn[1].time, 50.0);
        QVERIFY(std::abs(fromIn[0].outSpeed - 2.0) < 1e-9);
        const QList<Keyframe> fromOut = keysOn("out");
        QCOMPARE(fromOut.size(), 2);
        QCOMPARE(fromOut[0].time, 70.0);
        QCOMPARE(fromOut[1].time, 110.0);
    }

    void keyframeInterpolation()
    {
        Param p;
        p.keys = {{0, 0, 0}, {10, 100, 0}};
        QCOMPARE(p.at(5), 50.0);
        p.keys[0].interpolation = 4; // ease out of the first key: slow start
        QVERIFY(p.at(2) < 20);
        p.keys[0].interpolation = 1; // hold
        QCOMPARE(p.at(9), 0.0);
        p.keys = {{0, 0, 5}, {10, 100, 5}, {20, 0, 5}};
        QVERIFY(p.at(10) == 100 && p.at(9) > 90); // auto Bezier passes through keys smoothly
        QVERIFY(p.moveKey(10, 12, 80));
        QCOMPARE(p.keys[1].time, 12.0);
        QCOMPARE(p.keys[1].value, 80.0);
    }

    // ---- Menus, project panel and workspaces ----
    void monitorDisplayModes()
    {
        FrameLayers frame;
        Layer picture;
        picture.kind = Layer::Image;
        picture.blend = effects::Multiply;
        picture.opacity = 0.5;
        Layer dip;
        dip.kind = Layer::Solid;
        dip.solid = QColor(0, 0, 0, 128);
        frame.layers = {picture, dip};
        // Composite without the grid leaves the frame alone.
        QCOMPARE(ProgramView::forDisplay(frame, "composite", false, QSize(64, 36)).layers.size(), 2);
        // Alpha: every layer's shape in white, normal blending, over black.
        const FrameLayers alpha = ProgramView::forDisplay(frame, "alpha", false, QSize(64, 36));
        QVERIFY(alpha.layers[0].silhouette);
        QCOMPARE(alpha.layers[0].silhouetteColor, QColor(Qt::white));
        QCOMPARE(alpha.layers[0].blend, 0);
        QCOMPARE(alpha.layers[0].opacity, 0.5);
        QCOMPARE(alpha.layers[1].solid, QColor(255, 255, 255, 128));
        QVERIFY(!alpha.transparent);
        // The grid goes under everything, and the black base goes.
        const FrameLayers grid = ProgramView::forDisplay(frame, "composite", true, QSize(64, 36));
        QCOMPARE(grid.layers.size(), 3);
        QCOMPARE(grid.layers[0].kind, Layer::Image);
        QCOMPARE(grid.layers[0].size, QSizeF(frame.width, frame.height));
        QVERIFY(grid.transparent);
        const QImage board = grid.layers[0].image;
        QCOMPARE(board.size(), QSize(64, 36));
        QVERIFY(board.pixelColor(0, 0) != board.pixelColor(8, 0));
        QCOMPARE(board.pixelColor(0, 0), board.pixelColor(8, 8));

        // Display First Field / Second Field: an interlaced picture whose
        // even lines are red and odd lines blue shows all red or all blue.
        {
            QImage lines(8, 8, QImage::Format_RGBA8888_Premultiplied);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    lines.setPixelColor(x, y, y % 2 ? QColor(Qt::blue) : QColor(Qt::red));
            FrameLayers interlaced;
            interlaced.width = 8;
            interlaced.height = 8;
            Layer whole;
            whole.kind = Layer::Image;
            whole.image = lines;
            whole.size = QSizeF(8, 8);
            whole.center = QPointF(4, 4);
            interlaced.layers = {whole};
            QCOMPARE(ProgramView::forDisplay(interlaced, "composite", false, QSize(8, 8), 1.0f, 0).layers[0].kind, Layer::Image);
            for (int field : {1, 2}) {
                const FrameLayers shown = ProgramView::forDisplay(interlaced, "composite", false, QSize(8, 8), 1.0f, field);
                QCOMPARE(shown.layers.size(), 1);
                QCOMPARE(shown.layers[0].source.fields, field);
                const QImage out = Compositor::flatten(shown, QSize(8, 8));
                const QColor want = field == 1 ? QColor(Qt::red) : QColor(Qt::blue);
                for (int y = 1; y < 7; ++y)
                    QVERIFY2(std::abs(out.pixelColor(4, y).red() - want.red()) < 40 && std::abs(out.pixelColor(4, y).blue() - want.blue()) < 40,
                             qPrintable(QString("field %1 line %2").arg(field).arg(y)));
            }
        }

        // VR Video: the equirectangular frame through a flat camera. The
        // sphere's front (the middle half across) is green, its back red;
        // facing forward shows green, turned around shows red.
        {
            QImage sphere(64, 32, QImage::Format_RGBA8888_Premultiplied);
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 64; ++x)
                    sphere.setPixelColor(x, y, x >= 16 && x < 48 ? QColor(Qt::green) : QColor(Qt::red));
            FrameLayers vr;
            vr.width = 64;
            vr.height = 32;
            Layer whole;
            whole.kind = Layer::Image;
            whole.image = sphere;
            whole.size = QSizeF(64, 32);
            whole.center = QPointF(32, 16);
            vr.layers = {whole};
            const QImage front = Compositor::flatten(ProgramView::vrViewOf(vr, 0, 0, 60, 0, 0), QSize(64, 32));
            QVERIFY(front.pixelColor(32, 16).green() > 200 && front.pixelColor(32, 16).red() < 60);
            QVERIFY(front.pixelColor(2, 16).green() > 200); // 60 degrees across stays inside the front half
            const QImage back = Compositor::flatten(ProgramView::vrViewOf(vr, 180, 0, 60, 0, 0), QSize(64, 32));
            QVERIFY(back.pixelColor(32, 16).red() > 200 && back.pixelColor(32, 16).green() < 60);
            // Turned a quarter, the view's middle sits on the seam between the two.
            const QImage side = Compositor::flatten(ProgramView::vrViewOf(vr, 90, 0, 60, 0, 0), QSize(64, 32));
            QVERIFY(side.pixelColor(10, 16) != side.pixelColor(54, 16));
        }

        // The YCbCr parade: a gray picture has neutral chroma, so Cb and Cr
        // trace at the middle while Y traces at the gray's level.
        QImage gray(16, 8, QImage::Format_RGBA8888);
        gray.fill(QColor(200, 200, 200));
        const QImage plot = ScopeItem::parade(gray, 1, true);
        QCOMPARE(plot.size(), QSize(48, 256));
        auto lit = [&](int x, int y) { return qGray(plot.pixel(x, y)) > 0; };
        QVERIFY(lit(4, 255 - 200));
        // Neutral chroma lands on the middle row, 127 or 128 by rounding.
        auto middle = [&](int x) { return lit(x, 127) || lit(x, 128); };
        QVERIFY(middle(16 + 4) && !lit(16 + 4, 255 - 200));
        QVERIFY(middle(32 + 4));
    }

    void simplifySequenceDropsWhatIsUnused()
    {
        TimelineState state = TimelineState::makeDefault(3, 3);
        const int v1 = state.trackOfKind(true, 1), a1 = state.trackOfKind(false, 1);
        state.place(fakeMedia("/m/a.mp4", 4), -1, -1, 0, v1, a1, false);
        const QList<int> later = state.place(fakeMedia("/m/b.mp4", 2), -1, -1, 300, v1, a1, false);
        const QList<int> off = state.place(fakeMedia("/m/c.mp4", 2), -1, -1, 500, v1, a1, false);
        for (const int id : off)
            state.find(id)->enabled = false;
        ClipOps::simplify(state, true, true, true, false);
        QCOMPARE(state.clips.size(), 4);                    // the disabled pair is gone
        QCOMPARE(state.find(later.first())->start, 120);   // the gap closed
        int video = 0;
        for (const Track &t : state.tracks)
            video += t.video;
        QCOMPARE(video, 1);                                 // empty tracks gone, one of each kind kept
        QCOMPARE(state.tracks.size(), 2);
    }

    void clipOpsReplaceRenderAndScenes()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        Timeline timeline(&pool);
        ClipOps ops(&timeline, &pool);
        pool.load({m_colors, m_tone}, {});
        const int first = timeline.placeMedia(m_colors, 0).first().toInt();
        const int second = timeline.placeMedia(m_tone, 40).first().toInt();
        QVERIFY(first > 0 && second > 0);
        const qint64 oneSecond = timeline.state().usToFrames(1'000'000);

        // Replace With Clip: the first clip, trimmed to two seconds, takes
        // the colors again from one second in, keeping its length.
        timeline.trimClip(first, false, -oneSecond, false);
        QVERIFY(ops.replaceWithClip({first}, m_colors, 1'000'000, -1));
        QCOMPARE(timeline.state().find(first)->in, oneSecond);
        // Too short to cover from there: nothing changes.
        QVERIFY(!ops.replaceWithClip({first}, m_colors, 2'500'000, -1));
        // Match frame: source 1.5 s lands under frame 10.
        QVERIFY(ops.replaceWithClip({first}, m_colors, 1'500'000, 10));
        QCOMPARE(qRound64(timeline.state().find(first)->sourceAt(10)), timeline.state().usToFrames(1'500'000));
        timeline.undo();

        // Scene changes in red, green, blue: at one and two seconds.
        const QVector<double> scenes = ClipOps::sceneChanges(m_colors, 0, 3, 0.3);
        QVERIFY2(scenes.size() >= 2, qPrintable(QString::number(scenes.size())));
        QVERIFY(std::any_of(scenes.begin(), scenes.end(), [](double s) { return std::abs(s - 1) < 0.15; }));
        QVERIFY(std::any_of(scenes.begin(), scenes.end(), [](double s) { return std::abs(s - 2) < 0.15; }));

        // Render and Replace, then Restore Unrendered back to the original.
        QTemporaryDir folder;
        const qint64 inBefore = timeline.state().find(first)->in;
        QVERIFY(ops.renderAndReplace({first}, folder.path()));
        QTRY_VERIFY_WITH_TIMEOUT(!ops.busy(), 30000);
        const Clip *rendered = timeline.state().find(first);
        // Canonical: macOS's temporary folders sit behind the /var -> /private/var link.
        QVERIFY2(QFileInfo(rendered->path).canonicalFilePath().startsWith(QDir(folder.path()).canonicalPath()),
                 qPrintable(rendered->path));
        QVERIFY(ops.isRendered(first));
        QVERIFY(QFileInfo::exists(rendered->path));
        QCOMPARE(ops.restoreUnrendered({first}), 1);
        QCOMPARE(timeline.state().find(first)->path, m_colors);
        QCOMPARE(timeline.state().find(first)->in, inBefore);

        // With its effects: Black & White goes into the file and off the
        // clip, the picture stays gray, and Restore Unrendered brings it back.
        QVERIFY(timeline.addEffect({first}, "bw"));
        const Clip *fresh = timeline.state().find(first);
        const qint64 startFrame = fresh->start + 5;
        QVERIFY(ops.renderAndReplace({first}, folder.path(), true));
        QTRY_VERIFY_WITH_TIMEOUT(timeline.state().find(first)->path != m_colors, 60000);
        const Clip *baked = timeline.state().find(first);
        QVERIFY(!baked->effect("bw"));
        QVERIFY(baked->effect("motion"));
        Compositor compositor(RenderOptions{false});
        const QImage frame = Compositor::flatten(compositor.layers(timeline.state(), startFrame, 0.25), QSize(160, 90));
        const QColor c(frame.pixel(80, 45));
        QVERIFY2(std::abs(c.red() - c.green()) < 10 && std::abs(c.green() - c.blue()) < 10 && c.value() > 20, qPrintable(c.name()));
        QCOMPARE(ops.restoreUnrendered({first}), 1);
        QCOMPARE(timeline.state().find(first)->path, m_colors);
        QVERIFY(timeline.state().find(first)->effect("bw"));
        QCOMPARE(timeline.state().find(first)->in, inBefore);
    }

    void clipOpsAutomateAndUsage()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        Timeline timeline(&pool);
        ClipOps ops(&timeline, &pool);
        pool.load({m_colors, m_tone}, {});

        // Two clips in a row from frame 10, overlapping by 5 frames, with
        // the second's head carrying a 5-frame transition.
        const QVariantList items{QVariantMap{{"path", m_colors}, {"inUs", -1}, {"outUs", -1}},
                                 QVariantMap{{"path", m_colors}, {"inUs", 0}, {"outUs", 1'000'000}}};
        const QVariantList ids = ops.automateToSequence(items, {{"at", 10}, {"overlap", 5}, {"videoTransitions", true}, {"ignoreAudio", true}});
        QCOMPARE(ids.size(), 2);
        const qint64 second = timeline.state().usToFrames(1'000'000); // in the format it took on
        const Clip *a = timeline.state().find(ids[0].toInt());
        const Clip *b = timeline.state().find(ids[1].toInt());
        QCOMPARE(a->start, 10);
        QCOMPARE(b->start, 10 + 3 * second - 5);
        QCOMPARE(b->duration, second);
        QCOMPARE(b->transIn, 5);
        QCOMPARE(a->end(), b->start); // the overlap trimmed the first one's tail
        QCOMPARE(ops.usageCounts().value(m_colors).toMap().value("video").toInt(), 2);
        QCOMPARE(ops.usesOf(m_colors).size(), 2);
        timeline.undo();
        QVERIFY(timeline.state().clips.isEmpty());

        // At markers: one clip per unnumbered marker, the numbered one skipped.
        timeline.addMarker(40);
        timeline.addMarker(100);
        timeline.editMarker(100, 100, 0, "7", {}, 0);
        timeline.addMarker(160);
        const QVariantList placed = ops.automateToSequence(items + items, {{"placement", "markers"}, {"ignoreAudio", true}});
        QCOMPARE(placed.size(), 2);
        QCOMPARE(timeline.state().find(placed[0].toInt())->start, 40);
        QCOMPARE(timeline.state().find(placed[1].toInt())->start, 160);

        // Delete with Options takes every use out at once.
        QCOMPARE(ops.removeUses({m_colors}), 2);
        QVERIFY(ops.usageCounts().isEmpty());
        timeline.undo();
        QCOMPARE(timeline.state().clips.size(), 2);
    }

    void hdBarsAndTone()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.placeSynthetic("hdBars", 0, 0, state.tracks.size() - 1, 60);
        QCOMPARE(ids.size(), 2); // the pattern and its tone
        QCOMPARE(state.find(ids[0])->name, QStringLiteral("HD Bars and Tone"));
        QCOMPARE(state.find(ids[1])->effect("volume")->params["level"].value, -12.0);
        // 40% gray sides, 75% bars, the white patch and ramp below.
        const QImage bars = Compositor::hdBarsImage(QSize(1920, 1080));
        QCOMPARE(QColor(bars.pixel(100, 100)), QColor(104, 104, 104));
        QCOMPARE(QColor(bars.pixel(240 + 30, 100)), QColor(180, 180, 180));
        QCOMPARE(QColor(bars.pixel(1920 - 240 - 30, 100)), QColor(16, 16, 180));
        QCOMPARE(QColor(bars.pixel(100, 680)), QColor(16, 235, 235));
        QVERIFY(QColor(bars.pixel(300, 770)).value() < QColor(bars.pixel(1600, 770)).value());
        QCOMPARE(QColor(bars.pixel(240 + 411 + 100, 1000)), QColor(235, 235, 235));
        // The tone plays at 1 kHz under it.
        Compositor compositor;
        std::vector<float> audio(4800 * 2);
        compositor.mixAudio(state, 0, 4800, audio.data());
        float peak = 0;
        for (float v : audio)
            peak = std::max(peak, std::abs(v));
        QVERIFY(peak > 0.2f && peak < 0.3f); // -12 dB
        // A -20 dBFS reference (SMPTE), measured: RMS of a sine at peak 0.1, at 1 kHz.
        {
            TimelineState smpte = TimelineState::makeDefault();
            smpte.placeSynthetic("bars", 0, 0, smpte.tracks.size() - 1, 60, {{"toneDb", -20.0}});
            Compositor mixer;
            std::vector<float> tone(48000 * 2);
            mixer.mixAudio(smpte, 0, 48000, tone.data());
            float top = 0;
            for (float v : tone)
                top = std::max(top, std::abs(v));
            QVERIFY2(std::abs(20 * std::log10(top) + 20) < 0.2, qPrintable(QString::number(20 * std::log10(top))));
            QVERIFY(std::abs(20 * std::log10(amplitudeAt(tone, 0, 48000, 1000)) + 20) < 0.2);
        }
        // Its New Item size: a quarter-size pattern sits small in the middle.
        TimelineState small = TimelineState::makeDefault();
        small.placeSynthetic("bars", 0, 0, -1, 30, {{"width", small.width / 2}, {"height", small.height / 2}});
        Compositor pictures(RenderOptions{false});
        const QImage frame = Compositor::flatten(pictures.layers(small, 0, 0.25), QSize(small.width / 4, small.height / 4));
        QCOMPARE(QColor(frame.pixel(2, 2)).value(), 0);
        QVERIFY(QColor(frame.pixel(frame.width() / 2, frame.height() / 2)).value() > 100);
    }

    void mediaLinksSurviveMovesAndCollect()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        QTemporaryDir work, state;
        QDir(work.path()).mkpath("job/footage");
        const QString media = work.filePath("job/footage/clip.mp4");
        QVERIFY(QFile::copy(m_colors, media));
        {
            MediaPool pool;
            Timeline timeline(&pool);
            Project project(&pool, &timeline, state.path());
            pool.load({media}, {});
            timeline.placeMedia(media, 0);
            const int footage = pool.newBin("Footage");
            QVERIFY(pool.moveToBin({media}, footage));
            pool.setLabel({media}, 2);
            QCOMPARE(pool.newBin("Footage"), footage + 1);
            QCOMPARE(pool.binName(footage + 1), QString("Footage 01"));
            QVERIFY(project.save(work.filePath("job/edit.a1edit")));
        }
        // Move the whole job folder: links follow, relative to the project.
        QVERIFY(QDir(work.path()).rename("job", "moved"));
        {
            MediaPool pool;
            Timeline timeline(&pool);
            Project project(&pool, &timeline, state.path());
            QVERIFY(project.open(work.filePath("moved/edit.a1edit")));
            QVERIFY(pool.offlinePaths().isEmpty());
            QCOMPARE(timeline.state().clips.first().path, work.filePath("moved/footage/clip.mp4"));
            // Bins and labels follow the relinked file.
            const QString moved = work.filePath("moved/footage/clip.mp4");
            QCOMPARE(pool.binName(pool.binOf(moved)), QString("Footage"));
            QCOMPARE(pool.labelOf(moved), 2);
            QCOMPARE(pool.bins().size(), 2);
        }
        // Media moved on its own: Link Media finds it by name in a folder.
        QDir(work.path()).mkpath("elsewhere");
        QVERIFY(QFile::rename(work.filePath("moved/footage/clip.mp4"), work.filePath("elsewhere/clip.mp4")));
        MediaPool pool;
        Timeline timeline(&pool);
        Project project(&pool, &timeline, state.path());
        QVERIFY(project.open(work.filePath("moved/edit.a1edit")));
        QCOMPARE(pool.offlinePaths().size(), 1);
        QCOMPARE(project.relinkFromFolder(work.path()), 1);
        QVERIFY(pool.offlinePaths().isEmpty());
        QCOMPARE(timeline.state().clips.first().path, work.filePath("elsewhere/clip.mp4"));
        // Project Manager: everything into one folder.
        project.collectFiles(work.filePath("collected"));
        QVERIFY(QFile::exists(work.filePath("collected/Media/clip.mp4")));
        Project::Document copy;
        QString error;
        QVERIFY(Project::readFile(work.filePath("collected/edit.a1edit"), &copy, &error));
        QCOMPARE(copy.sequences.first().state.clips.first().path, work.filePath("collected/Media/clip.mp4"));
    }

    // ---- Theme and language ------------------------------------------------------

    void themeFallsBack()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QString("black"));
    }

    void themeReadsAccent()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        QFile colors(dir.path() + "/theme/colors.toml");
        QVERIFY(colors.open(QIODevice::WriteOnly));
        colors.write("accent = \"#112233\"\n");
        colors.close();
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.accentForeground(), QString("white"));
    }

    void translatorFallsBackToEnglish()
    {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorPicksPluralForms()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "ru\n");
        write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"}})");
        write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})");
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
    }

    // ---- Interpret Footage: pixel aspect and field order ----------------------

    void interpretPixelAspectAndFieldOrder()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        QCOMPARE(pool.info(m_colors)->width, 64);
        QCOMPARE(pool.info(m_colors)->nativePixelAspect, 1.0);
        // Anamorphic 2:1 doubles the picture's width wherever it's fitted.
        pool.interpretFormat({m_colors}, 2.0, "upper");
        QCOMPARE(pool.info(m_colors)->width, 128);
        QCOMPARE(pool.info(m_colors)->height, 48);
        QCOMPARE(MediaInfo::knownDisplaySize(m_colors), QSize(128, 48));
        QCOMPARE(pool.info(m_colors)->fieldOrder, QString("upper"));
        QCOMPARE(pool.get(m_colors).value("videoInfo").toString(), QString("64 x 48 (2.0000) (h264)"));
        const QVariantMap described = pool.interpretation(m_colors);
        QCOMPARE(described.value("pixelAspect").toDouble(), 2.0);
        QCOMPARE(described.value("nativeFieldOrder").toString(), QString("none"));
        // D1/DV NTSC narrows it.
        pool.interpretFormat({m_colors}, 0.9091, "");
        QCOMPARE(pool.info(m_colors)->width, 58);
        QCOMPARE(pool.info(m_colors)->fieldOrder, QString("none"));
        // Saved with the project and back on open.
        const QJsonObject saved = pool.organization();
        QCOMPARE(saved.value("pixelAspect").toObject().value(m_colors).toDouble(), 0.9091);
        pool.interpretFormat({m_colors}, 0, "");
        QCOMPARE(pool.info(m_colors)->width, 64);
        QCOMPARE(MediaInfo::knownDisplaySize(m_colors), QSize(64, 48));
        MediaPool reopened;
        reopened.load({m_colors}, {});
        reopened.setOrganization(saved);
        QCOMPARE(reopened.info(m_colors)->width, 58);
        // Both renderers fit the picture by its display size: anamorphic 2:1
        // in a 64 x 48 sequence letterboxes to 64 x 24, black above and below.
        {
            MediaPool squeezed;
            squeezed.load({m_colors}, {});
            Timeline timeline(&squeezed);
            timeline.placeMedia(m_colors, 0);
            squeezed.interpretFormat({m_colors}, 2.0, "");
            Compositor compositor(RenderOptions{false});
            const QImage frame = Compositor::flatten(compositor.layers(timeline.state(), 2, 1.0), QSize(64, 48));
            QVERIFY2(frame.pixelColor(32, 3).red() < 40, qPrintable(frame.pixelColor(32, 3).name()));
            QVERIFY2(frame.pixelColor(32, 24).red() > 150, qPrintable(frame.pixelColor(32, 24).name()));
            squeezed.interpretFormat({m_colors}, 0, "");
            const QImage full = Compositor::flatten(compositor.layers(timeline.state(), 3, 1.0), QSize(64, 48));
            QVERIFY2(full.pixelColor(32, 3).red() > 150, qPrintable(full.pixelColor(32, 3).name()));
        }
        // A new project forgets it.
        reopened.clear();
        QCOMPARE(MediaInfo::probe(m_colors).width, 64);
        // Paths move with the files.
        const QJsonObject moved = MediaPool::remapOrganization(saved, {{m_colors, "/elsewhere/colors.mp4"}});
        QVERIFY(moved.value("pixelAspect").toObject().contains("/elsewhere/colors.mp4"));
    }

    // ---- Project panel Freeform view ---------------------------------------------

    void freeformPositionsAlignAndSave()
    {
        MediaPool pool;
        pool.setFreeformPositions({{"a", QVariantMap{{"x", 1.2}, {"y", 0.1}}},
                                   {"b", QVariantMap{{"x", 1.4}, {"y", 0.0}}},
                                   {"c", QVariantMap{{"x", -3.0}, {"y", 2.6}}}});
        QVariantMap at = pool.freeformPositions();
        QCOMPARE(at.value("c").toMap().value("x").toDouble(), 0.0); // kept on the canvas
        // Align to Grid: b is higher so it takes the cell; a moves along.
        pool.alignFreeformToGrid({"a", "b", "c"}, 1.0, 1.0);
        at = pool.freeformPositions();
        QCOMPARE(at.value("b").toMap().value("x").toDouble(), 1.0);
        QCOMPARE(at.value("a").toMap().value("x").toDouble(), 2.0);
        QCOMPARE(at.value("a").toMap().value("y").toDouble(), 0.0);
        QCOMPARE(at.value("c").toMap().value("y").toDouble(), 3.0);
        // Reset to Grid: in the order given, two to a row.
        pool.resetFreeformToGrid({"c", "a", "b"}, 2, 1.5, 1.0);
        at = pool.freeformPositions();
        QCOMPARE(at.value("c").toMap().value("x").toDouble(), 0.0);
        QCOMPARE(at.value("a").toMap().value("x").toDouble(), 1.5);
        QCOMPARE(at.value("b").toMap().value("y").toDouble(), 1.0);
        pool.setFreeformTileSize(220);
        pool.setViewState("guides:1", QVariantMap{{"vertical", QVariantList{0.25}}});
        // Saved with the project, remapped when files move, gone on New Project.
        const QJsonObject saved = pool.organization();
        MediaPool reopened;
        reopened.setOrganization(saved);
        QCOMPARE(reopened.freeformTileSize(), 220.0);
        QCOMPARE(reopened.freeformPositions().value("a").toMap().value("x").toDouble(), 1.5);
        QCOMPARE(reopened.viewState("guides:1").toMap().value("vertical").toList().value(0).toDouble(), 0.25);
        const QJsonObject moved = MediaPool::remapOrganization(saved, {{"a", "/new/a"}});
        QVERIFY(moved.value("freeform").toObject().value("positions").toObject().contains("/new/a"));
        reopened.clearFreeformPositions({"a"});
        QVERIFY(!reopened.freeformPositions().contains("a"));
        reopened.clear();
        QVERIFY(reopened.freeformPositions().isEmpty());
        QCOMPARE(reopened.freeformTileSize(), 150.0);
        QVERIFY(!reopened.viewState("guides:1").isValid());
    }

    // ---- Keyboard presets -----------------------------------------------------------

    void keyboardPresetsSaveLoadExportImport()
    {
        QTemporaryDir dir;
        Keymap keymap(dir.path() + "/keyboard.json");
        keymap.define("edit.undo", "Undo", "Edit", {"Ctrl+Z"});
        keymap.define("tool.razor", "Razor Tool", "Tools", {"C"});
        QCOMPARE(keymap.currentPreset(), Keymap::defaultPresetName());
        keymap.addKey("tool.razor", "Ctrl+Z"); // takes it from Undo
        QCOMPARE(keymap.currentPreset(), QString());
        QVERIFY(keymap.savePreset("Mine"));
        QCOMPARE(keymap.presets(), QStringList({Keymap::defaultPresetName(), "Avid Media Composer", "Final Cut Pro 7", "Mine"}));
        // The built-in layouts: Final Cut Pro 7's B is the Blade (Razor),
        // and they can't be overwritten or deleted.
        QVERIFY(keymap.loadPreset("Final Cut Pro 7"));
        QCOMPARE(keymap.keys("tool.razor"), QStringList{"B"});
        QCOMPARE(keymap.currentPreset(), QString("Final Cut Pro 7"));
        QVERIFY(!keymap.deletePreset("Final Cut Pro 7"));
        QVERIFY(!keymap.savePreset("Avid Media Composer"));
        QVERIFY(keymap.loadPreset("Avid Media Composer"));
        QCOMPARE(keymap.keys("tool.razor"), QStringList{"Shift+C"});
        QVERIFY(keymap.loadPreset(Keymap::defaultPresetName()));
        QCOMPARE(keymap.keys("edit.undo"), QStringList{"Ctrl+Z"});
        QVERIFY(keymap.loadPreset("Mine"));
        QCOMPARE(keymap.keys("tool.razor"), QStringList({"C", "Ctrl+Z"}));
        QVERIFY(keymap.keys("edit.undo").isEmpty());
        QCOMPARE(keymap.currentPreset(), QString("Mine"));
        // The preset in use survives a restart.
        {
            Keymap again(dir.path() + "/keyboard.json");
            again.define("edit.undo", "Undo", "Edit", {"Ctrl+Z"});
            QCOMPARE(again.currentPreset(), QString("Mine"));
            QVERIFY(again.keys("edit.undo").isEmpty());
        }
        // Export, then import into a fresh keyboard elsewhere.
        const QString file = dir.path() + "/out/editor.json";
        QVERIFY(keymap.exportTo(file, "Editor"));
        QTemporaryDir other;
        Keymap fresh(other.path() + "/keyboard.json");
        fresh.define("edit.undo", "Undo", "Edit", {"Ctrl+Z"});
        fresh.define("tool.razor", "Razor Tool", "Tools", {"C"});
        QCOMPARE(fresh.importFrom(file), QString("Editor"));
        QCOMPARE(fresh.commandFor("Ctrl+Z"), QString("tool.razor"));
        QCOMPARE(fresh.currentPreset(), QString("Editor"));
        QVERIFY(fresh.presets().contains("Editor"));
        // Something that isn't a preset changes nothing.
        write(other.path() + "/junk.json", R"({"nothing": "here"})");
        QCOMPARE(fresh.importFrom(other.path() + "/junk.json"), QString());
        QCOMPARE(fresh.commandFor("Ctrl+Z"), QString("tool.razor"));
        QVERIFY(fresh.deletePreset("Editor"));
        QVERIFY(!fresh.presets().contains("Editor"));
        QVERIFY(!fresh.deletePreset(Keymap::defaultPresetName()));
    }

    void keyboardKysFiles()
    {
        QTemporaryDir dir;
        Keymap keymap(dir.path() + "/keyboard.json");
        keymap.define("edit.undo", "Undo", "Edit", {"Ctrl+Z"});
        keymap.define("tool.razor", "Razor Tool", "Tools", {"C"});
        keymap.define("panel.timeline.nudgeLeft", "Nudge Left", "Timeline", {"Alt+Left"});
        keymap.define("sequence.snap", "Snap", "Sequence", {"S"});
        keymap.setKeys("tool.razor", {"Ctrl+Shift+F5", "["});
        keymap.setKeys("sequence.snap", {});
        // Saved presets are Premiere's .kys XML, in a folder of their own.
        QVERIFY(keymap.savePreset("Mine"));
        QVERIFY(QFile::exists(keymap.presetFolder() + "/Mine.kys"));
        QFile file(keymap.presetFolder() + "/Mine.kys");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray xml = file.readAll();
        QVERIFY(xml.contains("<PremiereData Version=\"3\">"));
        QVERIFY(xml.contains("<commandname>cmd.edit.undo</commandname>"));
        QVERIFY(xml.contains("<context.timeline>"));
        QVERIFY(xml.contains("<virtualkey>116</virtualkey>")); // F5
        QVERIFY(xml.contains("<virtualkey>219</virtualkey>")); // [
        keymap.resetAll();
        QVERIFY(keymap.loadPreset("Mine"));
        QCOMPARE(keymap.keys("tool.razor"), QStringList({"Ctrl+Shift+F5", "["}));
        QCOMPARE(keymap.keys("panel.timeline.nudgeLeft"), QStringList{"Alt+Left"});
        QVERIFY(keymap.keys("sequence.snap").isEmpty()); // no key survives as none
        // A .kys written by Premiere: hex keys with flag bits, item.N tags,
        // its command names and ones A1Edit doesn't have.
        write(dir.path() + "/premiere.kys", R"(<?xml version="1.0" encoding="UTF-8"?>
<PremiereData Version="3">
 <KeyboardShortcuts Name="From Premiere">
  <context.global>
   <item.0><commandname>cmd.edit.undo</commandname><virtualkey>0x80000055</virtualkey><modifier.ctrl>true</modifier.ctrl></item.0>
   <item.1><commandname>cmd.tool.razor</commandname><virtualkey>66</virtualkey></item.1>
   <item.2><commandname>cmd.something.adobe.only</commandname><virtualkey>81</virtualkey></item.2>
  </context.global>
 </KeyboardShortcuts>
</PremiereData>)");
        QCOMPARE(keymap.importFrom(dir.path() + "/premiere.kys"), QString("From Premiere"));
        QCOMPARE(keymap.keys("edit.undo"), QStringList{"Ctrl+U"});
        QCOMPARE(keymap.keys("tool.razor"), QStringList{"B"});
        QVERIFY(QFile::exists(keymap.presetFolder() + "/From Premiere.kys"));
        // Export picks the format by extension; XML that isn't a preset is refused.
        QVERIFY(keymap.exportTo(dir.path() + "/out.kys"));
        QCOMPARE(Keymap::fromKys([&] { QFile f(dir.path() + "/out.kys"); f.open(QIODevice::ReadOnly); return f.readAll(); }()).value("tool.razor").toArray().first().toString(), QString("B"));
        write(dir.path() + "/other.kys", "<html><item><commandname>x</commandname></item></html>");
        QCOMPARE(keymap.importFrom(dir.path() + "/other.kys"), QString());
        // Presets saved as .json by earlier versions still list and load.
        write(dir.path() + "/keyboard-presets/Old.json", R"({"a1editKeyboard": 1, "name": "Old", "keys": {"tool.razor": ["R"]}})");
        QVERIFY(keymap.presets().contains("Old"));
        QVERIFY(keymap.loadPreset("Old"));
        QCOMPARE(keymap.keys("tool.razor"), QStringList{"R"});
        QVERIFY(keymap.deletePreset("Old"));
    }

    // ---- Translations -------------------------------------------------------------------

    void translatorLanguageOverride()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "fr\n");
        write(dir.path() + "/de.json", R"({"Save": "Speichern"})");
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("fr"));
        QVERIFY(translator.translate("Main", "Save").isNull()); // no French catalog: English
        translator.setLanguageOverride("de");
        QCOMPARE(translator.language(), QString("de"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Speichern"));
        QVERIFY(translator.translate("Main", "Open").isNull()); // missing string: English
        translator.setLanguageOverride("");
        QCOMPARE(translator.language(), QString("fr"));
        translator.setLanguageOverride("../etc"); // not a language code
        QCOMPARE(translator.languageOverride(), QString());
    }

    void bundledCatalogsTranslateAndKeepPlaceholders()
    {
        Translator translator({}, ":/i18n");
        const QStringList codes{"de", "es", "fr", "ja", "ne"};
        QStringList available;
        for (const QVariant &entry : translator.languages())
            available.append(entry.toMap().value("code").toString());
        for (const QString &code : codes)
            QVERIFY2(available.contains(code), qPrintable(code));
        static const QRegularExpression placeholder("%(\\d|n)");
        for (const QString &code : codes) {
            QFile file(":/i18n/" + code + ".json");
            QVERIFY(file.open(QIODevice::ReadOnly));
            QJsonParseError error;
            const QJsonObject catalog = QJsonDocument::fromJson(file.readAll(), &error).object();
            QVERIFY2(error.error == QJsonParseError::NoError, qPrintable(code + ": " + error.errorString()));
            QVERIFY2(catalog.size() > 300, qPrintable(code));
            for (const char *core : {"Save", "Open Project…", "Interpret Footage", "Keyboard Shortcuts", "Preferences", "Freeform View"})
                QVERIFY2(!catalog.value(core).toString().isEmpty(), qPrintable(code + ": " + core));
            // A translation must keep every %1 and %n its English has, or
            // the app shows the wrong numbers or none.
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                auto marks = [](const QString &text) {
                    QStringList found;
                    for (auto m = placeholder.globalMatch(text); m.hasNext();)
                        found.append(m.next().captured());
                    found.sort();
                    found.removeDuplicates();
                    return found;
                };
                const QStringList expected = marks(it.key());
                const QStringList forms = it.value().isObject() ? QStringList{it.value().toObject().value("other").toString()}
                                                               : QStringList{it.value().toString()};
                for (const QString &form : forms)
                    if (!form.isEmpty())
                        QVERIFY2(marks(form) == expected, qPrintable(code + ": " + it.key() + " -> " + form));
            }
        }
        translator.setLanguageOverride("de");
        QVERIFY(!translator.translate("Main", "Save").isEmpty());
        // A string no catalog has falls back to English (Qt shows the source).
        QVERIFY(translator.translate("Main", "A sentence nobody translated").isNull());
    }

    void settingsHaveMonitorButtonsAndLanguage()
    {
        const QVariantMap defaults = Settings::defaults();
        QVERIFY(defaults.value("monitorSourceButtons").toStringList().contains("insert"));
        QVERIFY(defaults.value("monitorProgramButtons").toStringList().contains("lift"));
        QCOMPARE(defaults.value("generalLanguage").toString(), QString());
        QTemporaryDir dir;
        {
            Settings prefs(dir.path() + "/preferences.json");
            prefs.set("monitorProgramButtons", QStringList{"play", "spacer", "addMarker"});
        }
        Settings reopened(dir.path() + "/preferences.json");
        QCOMPARE(reopened.get("monitorProgramButtons").toStringList(), QStringList({"play", "spacer", "addMarker"}));
    }

    // Voice-over takes are written straight from the input as WAV: the
    // header must describe the samples exactly, whatever the input gives.
    // Punch-in: a take that began in the preroll lands exactly from In to
    // Out on its track, over what was there on that track only; one stopped
    // early ends where its sound does; one stopped before In leaves nothing.
    void punchInPlacesExactly()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString bed = m_media.filePath("punch-bed.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=220:d=8:sample_rate=48000", "-ac", "2", bed}));
        const auto take = [&](const QString &name) {
            const QString path = m_media.filePath(name);
            return ffmpeg({"-f", "lavfi", "-i", "sine=f=880:d=6:sample_rate=48000", path}) ? path : QString();
        };
        MediaPool pool;
        pool.load({bed}, {});
        Timeline timeline(&pool);
        int bedClip = -1;
        for (const QVariant &id : timeline.placeMedia(bed, 0))
            if (!timeline.state().find(id.toInt())->video)
                bedClip = id.toInt();
        QVERIFY(bedClip >= 0);
        const int track = timeline.state().find(bedClip)->track;
        const qint64 bedEnd = timeline.state().find(bedClip)->end();
        QVERIFY(bedEnd > 100);
        const int before = timeline.state().clips.size();

        const QString first = take("punch-take1.wav");
        QVERIFY(!first.isEmpty());
        const QVariantList ids = timeline.placePunchIn(first, track, 10, 40, 70, 6.0);
        QCOMPARE(ids.size(), 1);
        const Clip *punched = timeline.state().find(ids.first().toInt());
        QVERIFY(punched && !punched->video);
        QCOMPARE(punched->track, track);
        QCOMPARE(punched->start, qint64(40));
        QCOMPARE(punched->duration, qint64(30));
        QCOMPARE(qint64(std::llround(punched->in)), qint64(30)); // 30 frames into the take: In less where it began
        QCOMPARE(punched->path, first);
        // The bed is cut around it, on that track only.
        QCOMPARE(timeline.clipAt(track, 39), bedClip);
        const int after = timeline.clipAt(track, 70);
        QVERIFY(after > 0 && after != punched->id);
        QCOMPARE(timeline.state().find(after)->end(), bedEnd);
        QCOMPARE(timeline.state().clips.size(), before + 2);

        // Stopped early: 1.5 s of take from frame 10 covers to 10 + 1.5 * fps.
        timeline.undo();
        QCOMPARE(timeline.state().clips.size(), before);
        const QString second = take("punch-take2.wav");
        const QVariantList early = timeline.placePunchIn(second, track, 10, 40, 70, 1.5);
        QCOMPARE(early.size(), 1);
        const qint64 covered = 10 + qint64(std::floor(1.5 * timeline.state().fps() + 1e-6));
        QVERIFY(covered < 70);
        QCOMPARE(timeline.state().find(early.first().toInt())->end(), covered);

        // Stopped in the preroll: nothing lands and the file goes.
        timeline.undo();
        const QString third = take("punch-take3.wav");
        QSignalSpy messages(&timeline, &Timeline::message);
        QVERIFY(timeline.placePunchIn(third, track, 10, 40, 70, 0.5).isEmpty());
        QVERIFY(!QFileInfo::exists(third));
        QCOMPARE(messages.size(), 1);
        QCOMPARE(timeline.state().clips.size(), before);
    }

    // The fake input (A1EDIT_FAKE_MIC) records a take as a microphone
    // would, and a punch-in take reports its frames and length.
    void voiceOverFakeInputPunch()
    {
        VoiceOver voice;
        voice.setFakeInput(true);
        QSignalSpy punched(&voice, &VoiceOver::punchRecorded);
        QSignalSpy plain(&voice, &VoiceOver::recorded);
        QVERIFY(!voice.startPunch(0, 50, 40, 70, m_media.filePath("takes"))); // began after In
        QVERIFY(voice.startPunch(1, 10, 40, 70, m_media.filePath("takes")));
        QVERIFY(voice.recording());
        QCOMPARE(voice.startFrame(), qint64(40));
        QCOMPARE(voice.punchOut(), qint64(70));
        QTest::qWait(400);
        voice.stop();
        QCOMPARE(plain.size(), 0);
        QCOMPARE(punched.size(), 1);
        const QList<QVariant> args = punched.first();
        QCOMPARE(args.at(1).toInt(), 1);
        QCOMPARE(args.at(2).toLongLong(), qint64(10));
        QCOMPARE(args.at(3).toLongLong(), qint64(40));
        QCOMPARE(args.at(4).toLongLong(), qint64(70));
        const double seconds = args.at(5).toDouble();
        QVERIFY2(seconds > 0.3 && seconds < 1.5, qPrintable(QString::number(seconds)));
        const QString path = args.at(0).toString();
        QCOMPARE(QFileInfo(path).size(), qint64(44 + std::llround(seconds * 48000) * 2));
        QCOMPARE(voice.punchOut(), qint64(-1));
        // A plain take afterwards is a plain take.
        QVERIFY(voice.start(0, 5, m_media.filePath("takes")));
        QCOMPARE(voice.startFrame(), qint64(5));
        QTest::qWait(100);
        voice.stop();
        QCOMPARE(plain.size(), 1);
        QCOMPARE(punched.size(), 1);
    }

    void voiceOverWavHeader()
    {
        auto u16 = [](const QByteArray &h, int at) { return qFromLittleEndian<quint16>(h.constData() + at); };
        auto u32 = [](const QByteArray &h, int at) { return qFromLittleEndian<quint32>(h.constData() + at); };
        QAudioFormat mono;
        mono.setSampleRate(48000);
        mono.setChannelCount(1);
        mono.setSampleFormat(QAudioFormat::Int16);
        QByteArray h = VoiceOver::wavHeader(mono, 96000);
        QCOMPARE(h.size(), 44);
        QCOMPARE(h.left(4), QByteArray("RIFF"));
        QCOMPARE(u32(h, 4), quint32(36 + 96000));
        QCOMPARE(h.mid(8, 8), QByteArray("WAVEfmt "));
        QCOMPARE(u16(h, 20), quint16(1)); // PCM
        QCOMPARE(u16(h, 22), quint16(1));
        QCOMPARE(u32(h, 24), quint32(48000));
        QCOMPARE(u32(h, 28), quint32(96000)); // bytes a second
        QCOMPARE(u16(h, 32), quint16(2));
        QCOMPARE(u16(h, 34), quint16(16));
        QCOMPARE(h.mid(36, 4), QByteArray("data"));
        QCOMPARE(u32(h, 40), quint32(96000));

        QAudioFormat stereoFloat;
        stereoFloat.setSampleRate(44100);
        stereoFloat.setChannelCount(2);
        stereoFloat.setSampleFormat(QAudioFormat::Float);
        h = VoiceOver::wavHeader(stereoFloat, 0);
        QCOMPARE(u16(h, 20), quint16(3)); // IEEE float
        QCOMPARE(u16(h, 22), quint16(2));
        QCOMPARE(u32(h, 28), quint32(44100 * 8));
        QCOMPARE(u16(h, 32), quint16(8));
        QCOMPARE(u16(h, 34), quint16(32));

        // A take written through the header decodes at its length.
        if (QStandardPaths::findExecutable("ffprobe").isEmpty())
            QSKIP("ffprobe not installed");
        const QString path = m_media.filePath("take.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(VoiceOver::wavHeader(mono, 96000));
        file.write(QByteArray(96000, '\0'));
        file.close();
        QProcess probe;
        probe.start("ffprobe", {"-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", path});
        QVERIFY(probe.waitForFinished());
        QCOMPARE(QString::fromUtf8(probe.readAllStandardOutput()).trimmed().toDouble(), 1.0);
    }

    // With no input device the button says so instead of failing silently.
    void voiceOverWithoutMicrophone()
    {
        if (!QMediaDevices::defaultAudioInput().isNull())
            QSKIP("this machine has a microphone");
        VoiceOver voice;
        QSignalSpy messages(&voice, &VoiceOver::message);
        QVERIFY(!voice.start(0, 0, m_media.filePath("takes")));
        QVERIFY(!voice.recording());
        QCOMPARE(messages.size(), 1);
        QVERIFY(messages.first().first().toString().contains("microphone"));
    }

    // Voice-Over Record Settings > Input: one channel of a stereo input, or
    // both mixed, become the take's mono samples.
    void voiceOverInputChannel()
    {
        QAudioFormat format;
        format.setSampleRate(48000);
        format.setChannelCount(2);
        format.setSampleFormat(QAudioFormat::Int16);
        const qint16 stereo[] = {1000, -2000, 3000, 5000};
        const QByteArray data(reinterpret_cast<const char *>(stereo), sizeof stereo);
        const auto samples = [](const QByteArray &bytes) {
            QList<qint16> list;
            for (qsizetype i = 0; i + 1 < bytes.size(); i += 2)
                list.append(*reinterpret_cast<const qint16 *>(bytes.constData() + i));
            return list;
        };
        QCOMPARE(samples(VoiceOver::toMono(data, format, 0)), (QList<qint16>{1000, 3000}));
        QCOMPARE(samples(VoiceOver::toMono(data, format, 1)), (QList<qint16>{-2000, 5000}));
        QCOMPARE(samples(VoiceOver::toMono(data, format, -1)), (QList<qint16>{-500, 4000}));
        format.setChannelCount(1);
        QCOMPARE(VoiceOver::toMono(data, format, 0), data); // mono stays as it is
    }

    // Takes are named from Voice-Over Record Settings > Name and numbered.
    void voiceOverTakeNames()
    {
        const QString folder = m_media.filePath("named-takes");
        QVERIFY(QDir().mkpath(folder));
        QCOMPARE(QFileInfo(VoiceOver::takePath(folder, "Narration")).fileName(), QString("Narration 1.wav"));
        write(folder + "/Narration 1.wav", "x");
        QCOMPARE(QFileInfo(VoiceOver::takePath(folder, "Narration")).fileName(), QString("Narration 2.wav"));
        QCOMPARE(QFileInfo(VoiceOver::takePath(folder, "")).fileName(), QString("Voice-over 1.wav"));
    }

private:
    // ---- Remove Background and matting (matte.cpp, bgremove.cpp) -------------

    // A person on a textured backdrop: a skin-toned head over a blue shirt
    // that runs off the bottom of the frame. `truth` gets where it is.
    static QImage matteScene(int dx, QImage *truth = nullptr, int light = 0)
    {
        QImage picture(640, 360, QImage::Format_RGB32);
        for (int y = 0; y < 360; ++y)
            for (int x = 0; x < 640; ++x) {
                // Leafy green-grey with a little deterministic texture.
                const int t = int((x * 7919 + y * 104729) % 23) - 11;
                picture.setPixel(x, y, qRgb(std::clamp(90 + x / 20 + t + light, 0, 255), std::clamp(120 + y / 10 + t + light, 0, 255),
                                            std::clamp(80 + t + light, 0, 255)));
            }
        QImage shape(640, 360, QImage::Format_Grayscale8);
        shape.fill(0);
        for (QImage *target : {&picture, &shape}) {
            QPainter p(target);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            const bool mask = target == &shape;
            p.setBrush(mask ? QColor(Qt::white) : QColor(225, 180, 150));
            p.drawEllipse(QPointF(320 + dx, 110), 42, 52);
            p.setBrush(mask ? QColor(Qt::white) : QColor(40, 70, 170));
            p.drawRoundedRect(QRectF(240 + dx, 165, 160, 220), 30, 30);
        }
        if (truth)
            *truth = shape;
        return picture;
    }
    // Intersection over union of two mattes (above half is in).
    static double matteOverlap(const QImage &a, const QImage &b)
    {
        const QImage x = a.convertToFormat(QImage::Format_Grayscale8), y = b.scaled(a.size()).convertToFormat(QImage::Format_Grayscale8);
        int both = 0, either = 0;
        for (int r = 0; r < x.height(); ++r)
            for (int c = 0; c < x.width(); ++c) {
                const bool p = x.constScanLine(r)[c] >= 128, q = y.constScanLine(r)[c] >= 128;
                both += p && q;
                either += p || q;
            }
        return either ? double(both) / either : 0;
    }

private slots:
    void matteCutsAndFollowsTheSubject()
    {
        QImage truth;
        const QImage picture = matte::working(matteScene(0, &truth));
        QCOMPARE(picture.width(), matte::kWorkSize);
        // One drag from the face down the shirt.
        matte::Stroke stroke;
        stroke.points = {QPointF(0.5, 0.3), QPointF(0.5, 0.75)};
        stroke.radius = 0.02;
        matte::Models models;
        const QImage cut = matte::cutKey(picture, {stroke}, &models);
        QVERIFY(!cut.isNull());
        QVERIFY(models.valid);
        const double first = matteOverlap(cut, truth);
        QVERIFY2(first > 0.9, qPrintable(QString::number(first)));
        // No include stroke, no cut.
        matte::Stroke away = stroke;
        away.include = false;
        QVERIFY(matte::cutKey(picture, {away}).isNull());
        // The subject steps right and the light changes a little: the next
        // frame's cut follows it from this one.
        QImage movedTruth;
        const QImage next = matte::working(matteScene(14, &movedTruth, 8));
        const QImage followed = matte::cutNext(next, picture, cut, models);
        const double second = matteOverlap(followed, movedTruth);
        QVERIFY2(second > 0.88, qPrintable(QString::number(second)));
        // An exclude stroke on that frame takes the head out.
        matte::Stroke head;
        head.include = false;
        head.points = {QPointF((320 + 14) / 640.0, 110 / 360.0)};
        head.radius = 0.16;
        const QImage fixed = matte::cutNext(next, picture, cut, models, {head});
        const QImage small = fixed.convertToFormat(QImage::Format_Grayscale8);
        QVERIFY(small.pixelColor(int((320 + 14) / 640.0 * small.width()), int(110 / 360.0 * small.height())).value() < 128);
        QVERIFY(small.pixelColor(int((320 + 14) / 640.0 * small.width()), int(280 / 360.0 * small.height())).value() > 128);
        // Strokes survive the project's JSON.
        const QVector<matte::KeyStrokes> keys{{12, {stroke, head}}};
        const QVector<matte::KeyStrokes> back = matte::strokesFromJson(matte::strokesToJson(keys));
        QCOMPARE(back.size(), 1);
        QCOMPARE(back[0].time, 12.0);
        QCOMPARE(back[0].strokes.size(), 2);
        QCOMPARE(back[0].strokes[1].include, false);
        QVERIFY(std::abs(back[0].strokes[0].points[1].y() - 0.75) < 1e-4);
    }

    void matteCleanPlateDifference()
    {
        QImage truth;
        const QImage shot = matteScene(0, &truth);
        // The plate: the same backdrop with nobody in it.
        QImage plate = matteScene(0);
        {
            QImage empty(640, 360, QImage::Format_RGB32);
            for (int y = 0; y < 360; ++y)
                for (int x = 0; x < 640; ++x) {
                    const int t = int((x * 7919 + y * 104729) % 23) - 11;
                    empty.setPixel(x, y, qRgb(90 + x / 20 + t, 120 + y / 10 + t, 80 + t));
                }
            plate = empty;
        }
        const QImage cut = matte::difference(matte::working(shot), matte::working(plate), 0.12, 0.08);
        const double overlap = matteOverlap(cut, truth);
        QVERIFY2(overlap > 0.92, qPrintable(QString::number(overlap)));
        // Nothing differs: nothing is kept.
        const QImage none = matte::difference(matte::working(plate), matte::working(plate), 0.12, 0.08);
        QVERIFY(matteOverlap(none, none) == 0);
    }

    void matteEdgeControls()
    {
        // A hard matte two pixels off a soft edge in the picture: the
        // guided filter moves it onto the edge.
        QImage guide(64, 32, QImage::Format_RGB32), hard(64, 32, QImage::Format_Grayscale8);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 64; ++x) {
                guide.setPixel(x, y, x < 30 ? qRgb(230, 200, 180) : qRgb(30, 90, 40));
                hard.scanLine(y)[x] = x < 32 ? 255 : 0;
            }
        const QImage refined = matte::guided(guide, hard, 4, 1e-4);
        QVERIFY(QColor(refined.pixel(31, 16)).value() < 128); // now off the subject
        QVERIFY(QColor(refined.pixel(20, 16)).value() > 240); // inside stays
        QVERIFY(QColor(refined.pixel(45, 16)).value() < 15);  // outside stays
        auto area = [](const QImage &m) {
            double sum = 0;
            for (int y = 0; y < m.height(); ++y)
                for (int x = 0; x < m.width(); ++x)
                    sum += QColor(m.pixel(x, y)).value() / 255.0;
            return sum;
        };
        const double base = area(hard);
        QVERIFY(area(matte::adjust(hard, 3, 0, 0)) > base + 32 * 2.5); // shift edge out
        QVERIFY(area(matte::adjust(hard, -3, 0, 0)) < base - 32 * 2.5);
        const QImage feathered = matte::adjust(hard, 0, 0, 6);
        const int soft = QColor(feathered.pixel(32, 16)).value();
        QVERIFY2(soft > 40 && soft < 215, qPrintable(QString::number(soft)));
        // Choke takes the half-covered edge in.
        QVERIFY(area(matte::adjust(feathered, 0, 1, 0)) < area(feathered) - 10);
        // Temporal smoothing: the average of the frames' mattes.
        QImage empty(64, 32, QImage::Format_Grayscale8);
        empty.fill(0);
        const QImage half = matte::blend({hard, empty}, {1, 1});
        QVERIFY(std::abs(QColor(half.pixel(10, 10)).value() - 128) <= 1);
        QCOMPARE(QColor(matte::blend({hard, QImage()}, {1, 1}).pixel(10, 10)).value(), 255);
        // The backdrop's color, for spill suppression.
        const QColor back = matte::backdrop(guide, hard);
        QVERIFY(std::abs(back.green() - 90) < 4 && std::abs(back.red() - 30) < 4);
    }

    void smartKeyTunesUltraKey()
    {
        // A presenter on a green screen.
        QImage screen(640, 360, QImage::Format_RGB32);
        for (int y = 0; y < 360; ++y)
            for (int x = 0; x < 640; ++x) {
                const int t = int((x * 31 + y * 17) % 9) - 4;
                screen.setPixel(x, y, qRgb(30 + t, 175 + t + x / 64, 70 + t));
            }
        {
            QPainter p(&screen);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(200, 160, 140));
            p.drawEllipse(QPointF(320, 140), 50, 60);
        }
        const matte::KeySetup setup = matte::smartKey(screen);
        QVERIFY(setup.coverage > 0.8);
        QVERIFY2(std::abs(setup.color.green() - 180) < 10 && setup.color.red() < 45, qPrintable(setup.color.name()));
        QVERIFY(setup.tolerance >= 5 && setup.tolerance <= 30);
        QVERIFY(setup.spill > 40);
        // In the timeline: Smart Key adds Ultra Key with those settings, as one undo.
        const QString still = m_media.filePath("greenscreen.png");
        QVERIFY(screen.save(still));
        MediaPool pool;
        pool.load({still}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(still, 0).first().toInt();
        bgremove::MatteTool tool(&timeline);
        const QVariantMap result = tool.smartKey(id, 5);
        QVERIFY(!result.isEmpty());
        QCOMPARE(timeline.undoText(), QString("Smart Key"));
        const Effect *key = timeline.state().find(id)->effect("ultraKey");
        QVERIFY(key);
        const QColor keyColor(key->strings.value("color").toString());
        QVERIFY(std::abs(keyColor.green() - setup.color.green()) < 4 && std::abs(keyColor.red() - setup.color.red()) < 4);
        QVERIFY(std::abs(key->param("tolerance", 0) - setup.tolerance) < 3);
        // The key takes the green away and leaves the face.
        Compositor compositor(RenderOptions{false});
        const TimelineState &state = timeline.state();
        const QImage out = Compositor::flatten(compositor.layers(state, 5, 0.5), QSize(state.width, state.height) / 2);
        auto at = [&](double x, double y) { return QColor(out.pixel(int(x / 640 * out.width()), int(y / 360 * out.height()))); };
        QVERIFY2(at(40, 40).green() < 40, qPrintable(at(40, 40).name()));
        QVERIFY(at(320, 140).red() > 150);
        // A busy frame with no even backdrop is refused.
        QImage busy(320, 180, QImage::Format_RGB32);
        for (int y = 0; y < 180; ++y)
            for (int x = 0; x < 320; ++x)
                busy.setPixel(x, y, qRgb((x * 37) % 256, (y * 53) % 256, (x * y) % 256));
        QVERIFY(matte::smartKey(busy).coverage < 0.25);
    }

    void removeBackgroundEffect()
    {
        Compositor::setCacheDirectory(m_media.filePath("mattecache"));
        bgremove::flush();
        QImage truth;
        const QString still = m_media.filePath("person.png");
        QVERIFY(matteScene(0, &truth).save(still));
        MediaPool pool;
        pool.load({still}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(still, 0).first().toInt();
        QVERIFY(id);
        bgremove::MatteTool tool(&timeline);
        QCOMPARE(tool.target(5), id);
        // A click on the face and a drag down the shirt, in sequence-frame
        // fractions (the still fills the frame).
        const int index = tool.stroke(id, 5, {QVariantMap{{"x", 0.5}, {"y", 0.3}}, QVariantMap{{"x", 0.5}, {"y", 0.75}}}, true, 0.02);
        QVERIFY(index >= 0);
        QCOMPARE(timeline.undoText(), QString("Select Subject"));
        const Clip *clip = timeline.state().find(id);
        QCOMPARE(clip->effects[index].type, QString("bgRemove"));
        QCOMPARE(tool.strokeCount(id, 5), 1);
        QVERIFY(effects::find("bgRemove") && effects::find("bgRemove")->category == "Video Effects/Keying");

        const TimelineState &state = timeline.state();
        Compositor compositor(RenderOptions{false});
        auto render = [&] {
            return Compositor::flatten(compositor.layers(state, 5, 0.5), QSize(state.width, state.height) / 2)
                .convertToFormat(QImage::Format_ARGB32);
        };
        QImage out = render();
        auto at = [&](double x, double y) { return QColor::fromRgba(out.pixel(int(x / 640 * out.width()), int(y / 360 * out.height()))); };
        // Transparent round the person, who stays.
        QVERIFY2(at(60, 60).alpha() < 20 || at(60, 60).value() < 20, qPrintable(at(60, 60).name(QColor::HexArgb)));
        QVERIFY2(at(560, 300).alpha() < 20 || at(560, 300).value() < 20, qPrintable(at(560, 300).name(QColor::HexArgb)));
        QVERIFY(at(320, 280).blue() > 140 && at(320, 280).alpha() > 240);
        QVERIFY(at(320, 110).red() > 190);
        // Replace background with a color.
        QVERIFY(timeline.setParam(id, index, "background", 1, 5));
        QVERIFY(timeline.setString(id, index, "color", "#ff8000"));
        out = render();
        QVERIFY2(at(60, 60).red() > 230 && std::abs(at(60, 60).green() - 128) < 12, qPrintable(at(60, 60).name()));
        QVERIFY(at(320, 280).blue() > 140);
        // A gradient runs from the color at the top to the end color.
        QVERIFY(timeline.setParam(id, index, "background", 2, 5));
        QVERIFY(timeline.setString(id, index, "color2", "#0000ff"));
        out = render();
        QVERIFY(at(40, 8).red() > 200 && at(40, 352).blue() > 200);
        // An image behind the subject, filling the frame.
        QImage magenta(320, 180, QImage::Format_RGB32);
        magenta.fill(QColor(230, 20, 200));
        const QString backdropFile = m_media.filePath("magenta.png");
        QVERIFY(magenta.save(backdropFile));
        QVERIFY(timeline.setParam(id, index, "background", 3, 5));
        QVERIFY(timeline.setString(id, index, "image", backdropFile));
        out = render();
        QVERIFY2(at(60, 60).red() > 200 && at(60, 60).blue() > 170 && at(60, 60).green() < 50, qPrintable(at(60, 60).name()));
        QVERIFY(at(320, 280).blue() > 140 && at(320, 280).red() < 90);
        // Another video track's picture behind the subject: the person's
        // still moves up to Video 2 and a green screen frame sits on Video 1.
        {
            QImage green(640, 360, QImage::Format_RGB32);
            green.fill(QColor(10, 200, 60));
            const QString under = m_media.filePath("under.png");
            QVERIFY(green.save(under));
            // load() replaces the pool, so the person comes back in with it.
            pool.load({still, under}, {});
            Timeline layered(&pool);
            const int v1 = layered.state().trackOfKind(true, 1), v2 = layered.state().trackOfKind(true, 2);
            QVERIFY(!layered.placeMedia(under, 0, v1).isEmpty());
            const QVariantList top = layered.placeMedia(still, 0, v2);
            QVERIFY(!top.isEmpty());
            const int upper = top.first().toInt();
            QCOMPARE(layered.state().find(upper)->track, v2);
            bgremove::MatteTool layeredTool(&layered);
            const int i = layeredTool.stroke(upper, 5, {QVariantMap{{"x", 0.5}, {"y", 0.3}}, QVariantMap{{"x", 0.5}, {"y", 0.75}}}, true, 0.02);
            QVERIFY(i >= 0);
            QVERIFY(layered.setParam(upper, i, "background", 4, 5));
            // Background Track starts on Video 1, the track under it.
            QCOMPARE(layered.state().find(upper)->effects[i].param("track", 0), 0.0);
            // Video 1 hidden, so only the effect's own copy of it can show.
            QVERIFY(layered.setTrackFlag(v1, "hidden", true));
            const TimelineState &ls = layered.state();
            const QImage shown = Compositor::flatten(compositor.layers(ls, 5, 0.5), QSize(ls.width, ls.height) / 2).convertToFormat(QImage::Format_ARGB32);
            const QColor back = QColor::fromRgba(shown.pixel(30, 30));
            QVERIFY2(back.green() > 170 && back.red() < 50, qPrintable(back.name()));
            const QColor body = QColor::fromRgba(shown.pixel(shown.width() / 2, shown.height() * 280 / 360));
            QVERIFY2(body.blue() > 140, qPrintable(QString("%1 %2x%3").arg(body.name()).arg(shown.width()).arg(shown.height())));
        }
        // Portrait mode: the original backdrop, blurred, around the sharp subject.
        QVERIFY(timeline.setParam(id, index, "background", 5, 5));
        out = render();
        QVERIFY(at(60, 60).green() > 100 && at(60, 60).alpha() > 240);
        QVERIFY(at(320, 280).blue() > 140);
        // Matte views: the alpha channel, and the red overlay on the backdrop.
        QVERIFY(timeline.setParam(id, index, "view", 1, 5));
        out = render();
        QVERIFY(at(320, 280).value() > 240 && at(320, 280).saturation() < 20);
        QVERIFY(at(60, 60).value() < 15);
        QVERIFY(timeline.setParam(id, index, "view", 2, 5));
        out = render();
        QVERIFY(at(60, 60).red() > at(60, 60).green() + 40);
        QVERIFY(at(320, 280).blue() > 140);
        // Clearing the subject puts the clip back as it was.
        QVERIFY(timeline.setParam(id, index, "view", 0, 5));
        QVERIFY(tool.clearStrokes(id, 5, true));
        out = render();
        QVERIFY(at(60, 60).green() > 100 && at(60, 60).alpha() > 240);
        timeline.undo();
        out = render();
        QVERIFY(at(320, 280).blue() > 140);
    }

    void removeBackgroundExportsAlpha()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        Compositor::setCacheDirectory(m_media.filePath("mattealpha"));
        bgremove::flush();
        const QString still = m_media.filePath("alpha-person.png");
        QVERIFY(matteScene(0).save(still));
        MediaPool pool;
        pool.load({still}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(still, 0).first().toInt();
        bgremove::MatteTool tool(&timeline);
        QVERIFY(tool.stroke(id, 0, {QVariantMap{{"x", 0.5}, {"y", 0.3}}, QVariantMap{{"x", 0.5}, {"y", 0.75}}}, true, 0.02) >= 0);
        QString error;
        // A PNG sequence keeps the cut-out's transparency.
        const QString out = m_media.filePath("cutout.png");
        QVERIFY2(Exporter::run(single(timeline.state()), 0, 2, out, "png", [](double) { return true; }, &error, false, {}, nullptr,
                               Exporter::Settings::fromMap({{"alpha", true}, {"width", 640}, {"height", 360}})),
                 qPrintable(error));
        const QImage frame(QDir(m_media.filePath("cutout")).filePath("cutout_00001.png"));
        QVERIFY(!frame.isNull() && frame.hasAlphaChannel());
        QCOMPARE(frame.pixelColor(60, 60).alpha(), 0);
        QCOMPARE(frame.pixelColor(320, 280).alpha(), 255);
        QVERIFY(frame.pixelColor(320, 280).blue() > 140);
        // So does ProRes 4444, with its alpha plane.
        const QString mov = m_media.filePath("cutout.mov");
        QVERIFY2(Exporter::run(single(timeline.state()), 0, 3, mov, "prores_4444", [](double) { return true; }, &error, false, {}, nullptr,
                               Exporter::Settings::fromMap({{"alpha", true}, {"width", 640}, {"height", 360}})),
                 qPrintable(error));
        QProcess probe;
        probe.start("ffprobe", {"-v", "error", "-select_streams", "v:0", "-show_entries", "stream=pix_fmt", "-of", "csv=p=0", mov});
        QVERIFY(probe.waitForFinished(30000));
        QVERIFY2(probe.readAllStandardOutput().trimmed().startsWith("yuva"), "no alpha plane");
    }

    void removeBackgroundCleanPlate()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        Compositor::setCacheDirectory(m_media.filePath("matteplate"));
        bgremove::flush();
        // Two frames of the empty set, then the person walks in.
        const QString folder = m_media.filePath("plate");
        QVERIFY(QDir().mkpath(folder));
        QImage empty(640, 360, QImage::Format_RGB32);
        for (int y = 0; y < 360; ++y)
            for (int x = 0; x < 640; ++x) {
                const int t = int((x * 7919 + y * 104729) % 23) - 11;
                empty.setPixel(x, y, qRgb(90 + x / 20 + t, 120 + y / 10 + t, 80 + t));
            }
        for (int f = 0; f < 8; ++f)
            QVERIFY((f < 2 ? empty : matteScene((f - 5) * 10)).save(QString("%1/f%2.png").arg(folder).arg(f, 2, 10, QChar('0'))));
        const QString video = m_media.filePath("plate.mp4");
        QVERIFY(ffmpeg({"-framerate", "30", "-i", folder + "/f%02d.png", "-c:v", "libx264", "-crf", "10", "-pix_fmt", "yuv420p", video}));
        MediaPool pool;
        pool.load({video}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(video, 0).first().toInt();
        bgremove::MatteTool tool(&timeline);
        QVERIFY(tool.setCleanPlate(id, 1));
        QCOMPARE(timeline.undoText(), QString("Set Clean Plate"));
        const int index = tool.effectIndex(id);
        QVERIFY(index >= 0);
        const Effect &effect = timeline.state().find(id)->effects[index];
        QCOMPARE(effect.param("method", 0), 1.0);
        const bgremove::Request request = bgremove::request(effect, *timeline.state().find(id), timeline.state().fps());
        QCOMPARE(request.plateTime, 1.0);
        QVERIFY(bgremove::analyze(request));
        QImage cut;
        QVERIFY(bgremove::cutFor(request, 6, false, &cut, nullptr));
        QImage truth;
        matteScene(10, &truth);
        const double overlap = matteOverlap(cut, truth);
        QVERIFY2(overlap > 0.9, qPrintable(QString::number(overlap)));
        // The plate's own frame keeps nothing.
        QVERIFY(bgremove::cutFor(request, 1, false, &cut, nullptr));
        QCOMPARE(matteOverlap(cut, cut), 0.0);
    }

    void removeBackgroundFollowsVideo()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        Compositor::setCacheDirectory(m_media.filePath("mattevideo"));
        bgremove::flush();
        // Twelve frames of the person walking right, 6 pixels a frame.
        const QString folder = m_media.filePath("walk");
        QVERIFY(QDir().mkpath(folder));
        for (int f = 0; f < 12; ++f)
            QVERIFY(matteScene(f * 6).save(QString("%1/f%2.png").arg(folder).arg(f, 2, 10, QChar('0'))));
        const QString video = m_media.filePath("walk.mp4");
        QVERIFY(ffmpeg({"-framerate", "30", "-i", folder + "/f%02d.png", "-c:v", "libx264", "-crf", "12", "-pix_fmt", "yuv420p", video}));
        MediaPool pool;
        pool.load({video}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(video, 0).first().toInt();
        QVERIFY(id);
        bgremove::MatteTool tool(&timeline);
        const int index = tool.stroke(id, 0, {QVariantMap{{"x", 0.5}, {"y", 0.3}}, QVariantMap{{"x", 0.5}, {"y", 0.75}}}, true, 0.02);
        QVERIFY(index >= 0);
        // The analysis, run now as an export would.
        const Clip *clip = timeline.state().find(id);
        const bgremove::Request request = bgremove::request(clip->effects[index], *clip, timeline.state().fps());
        QCOMPARE(request.first, 0);
        QVERIFY(request.last >= 11);
        double seen = 0;
        QVERIFY(bgremove::analyze(request, [&](double value) { seen = value; return true; }));
        QCOMPARE(seen, 1.0);
        QImage cut, guide;
        QVERIFY(bgremove::cutFor(request, 10, false, &cut, &guide));
        QImage truth;
        matteScene(60, &truth);
        const double overlap = matteOverlap(cut, truth);
        QVERIFY2(overlap > 0.85, qPrintable(QString::number(overlap)));
        // Rendered at frame 10: the shirt where it walked to, and the spot it
        // started from now clear.
        const TimelineState &state = timeline.state();
        Compositor compositor(RenderOptions{false});
        const QImage out = Compositor::flatten(compositor.layers(state, 10, 0.5), QSize(state.width, state.height) / 2)
                               .convertToFormat(QImage::Format_ARGB32);
        auto at = [&](double x, double y) { return QColor::fromRgba(out.pixel(int(x / 640 * out.width()), int(y / 360 * out.height()))); };
        QVERIFY(at(380, 300).blue() > 130);
        QVERIFY2(at(250, 300).alpha() < 30 || at(250, 300).value() < 30, qPrintable(at(250, 300).name(QColor::HexArgb)));
        // A monitor asks without waiting: the finished analysis is read back.
        Compositor monitor(RenderOptions{false, false, true, 10, false, true});
        const QImage shown = Compositor::flatten(monitor.layers(state, 10, 0.5), QSize(state.width, state.height) / 2)
                                 .convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(shown.pixel(out.width() / 2, out.height() / 2), out.pixel(out.width() / 2, out.height() / 2));
    }

    // ---- Image editor: object eraser --------------------------------------------

    void inpaintFillsFromTheTexture()
    {
        // Diagonal stripes with a red blot on them: the fill should carry the
        // stripes through the blot.
        auto stripes = [](int x, int y) { return ((x + y) / 6) % 2 ? QColor(240, 240, 240) : QColor(30, 60, 160); };
        QImage truth(160, 120, QImage::Format_RGB32), picture(160, 120, QImage::Format_RGB32);
        QImage mask(160, 120, QImage::Format_Grayscale8);
        mask.fill(0);
        for (int y = 0; y < 120; ++y)
            for (int x = 0; x < 160; ++x) {
                truth.setPixelColor(x, y, stripes(x, y));
                const bool hole = x >= 70 && x < 90 && y >= 50 && y < 70;
                picture.setPixelColor(x, y, hole ? QColor(255, 0, 0) : stripes(x, y));
                if (hole)
                    mask.scanLine(y)[x] = 255;
            }
        const QImage filled = inpaint::fill(picture, mask).convertToFormat(QImage::Format_RGB32);
        QCOMPARE(filled.size(), picture.size());
        double error = 0;
        int red = 0;
        for (int y = 50; y < 70; ++y)
            for (int x = 70; x < 90; ++x) {
                const QColor got = filled.pixelColor(x, y), want = truth.pixelColor(x, y);
                error += std::abs(got.red() - want.red()) + std::abs(got.green() - want.green()) + std::abs(got.blue() - want.blue());
                red += got.red() > 200 && got.green() < 80;
            }
        error /= 400 * 3;
        QCOMPARE(red, 0);
        QVERIFY2(error < 40, qPrintable(QString::number(error)));
        // Outside the hole nothing changes.
        QCOMPARE(filled.pixelColor(10, 10), truth.pixelColor(10, 10));
        QCOMPARE(filled.pixelColor(150, 110), truth.pixelColor(150, 110));
        // Stopped through progress, the picture comes back as it was.
        const QImage stopped = inpaint::fill(picture, mask, [](double) { return false; });
        QCOMPARE(stopped.pixelColor(80, 60), QColor(255, 0, 0));
    }

    void imageEditRecipeStages()
    {
        // A 200 x 100 picture: red left half, blue right half.
        QImage source(200, 100, QImage::Format_RGB32);
        for (int y = 0; y < 100; ++y)
            for (int x = 0; x < 200; ++x)
                source.setPixel(x, y, x < 100 ? qRgb(220, 30, 30) : qRgb(30, 30, 220));
        auto at = [](const QImage &image, int x, int y) { return QColor::fromRgba(image.pixel(x, y)); };
        // Untouched without a recipe.
        QCOMPARE(imageedit::render(source, {}).size(), source.size());
        // A quarter turn swaps the sides and puts the left half on top.
        QImage out = imageedit::render(source, QJsonObject{{"rotate", 1}});
        QCOMPARE(out.size(), QSize(100, 200));
        QVERIFY(at(out, 50, 20).red() > 200 && at(out, 50, 180).blue() > 200);
        // Flip swaps the halves.
        out = imageedit::render(source, QJsonObject{{"flipH", true}});
        QVERIFY(at(out, 20, 50).blue() > 200 && at(out, 180, 50).red() > 200);
        // Crop to the left quarter, then resize to twice its width.
        out = imageedit::render(source, QJsonObject{{"crop", QJsonArray{0, 0, 0.25, 1}}, {"resize", QJsonArray{100, 0}}});
        QCOMPARE(out.size(), QSize(100, 200));
        QVERIFY(at(out, 50, 100).red() > 200);
        // Straighten turns and enlarges so no corner is empty.
        out = imageedit::render(source, QJsonObject{{"straighten", 10}});
        QCOMPARE(out.size(), source.size());
        QVERIFY(at(out, 1, 1).red() > 150 && at(out, 198, 98).blue() > 150);
        // Canvas: centered on a wider white page.
        out = imageedit::render(source, QJsonObject{{"canvas", QJsonArray{300, 100}}, {"canvasColor", "#ffffff"}});
        QCOMPARE(out.size(), QSize(300, 100));
        QVERIFY(at(out, 10, 50).value() > 240 && at(out, 10, 50).saturation() < 10 && at(out, 60, 50).red() > 200);
        // The geometry maps back for the brushes.
        QSize size;
        const QTransform t = imageedit::geometry(QJsonObject{{"rotate", 1}}, source.size(), &size);
        QCOMPARE(size, QSize(100, 200));
        const QPointF back = t.inverted().map(QPointF(50, 20));
        QVERIFY(back.x() < 100);
        // Adjustments: exposure brightens, saturation 0 is grey.
        out = imageedit::render(source, QJsonObject{{"adjust", QJsonObject{{"exposure", 1}}}});
        QVERIFY(at(out, 150, 50).blue() > 240 && at(out, 150, 50).red() > 50);
        out = imageedit::render(source, QJsonObject{{"adjust", QJsonObject{{"saturation", 0}}}});
        QVERIFY(at(out, 50, 50).saturation() < 10);
        out = imageedit::render(source, QJsonObject{{"adjust", QJsonObject{{"sharpness", 100}}}});
        QVERIFY(at(out, 98, 50).red() >= 220 && at(out, 101, 50).blue() >= 220);
        // Redact: the boundary under a pixelate stroke turns into blocks of one color.
        out = imageedit::render(source, QJsonObject{{"retouch", QJsonArray{QJsonObject{
                                            {"kind", "redact"}, {"mode", "pixelate"}, {"radius", 0.3}, {"points", QJsonArray{QJsonArray{0.5, 0.5}}}}}}});
        QVERIFY(at(out, 99, 50) == at(out, 96, 50) || at(out, 100, 50) == at(out, 103, 50));
        QCOMPARE(at(out, 5, 5), at(source, 5, 5));
        // Clone stamp: the left half's red copied onto the right.
        out = imageedit::render(source, QJsonObject{{"retouch", QJsonArray{QJsonObject{
                                            {"kind", "clone"}, {"radius", 0.1}, {"from", QJsonArray{-0.5, 0}}, {"points", QJsonArray{QJsonArray{0.75, 0.5}}}}}}});
        QVERIFY(at(out, 150, 50).red() > 200 && at(out, 150, 50).blue() < 60);
        QVERIFY(at(out, 190, 10).blue() > 200);
        // Annotations draw over the result.
        out = imageedit::render(source, QJsonObject{{"annotations", QJsonArray{
                                            QJsonObject{{"kind", "box"}, {"from", QJsonArray{0.6, 0.2}}, {"to", QJsonArray{0.9, 0.8}}, {"color", "#00ff00"}, {"width", 3}},
                                            QJsonObject{{"kind", "arrow"}, {"from", QJsonArray{0.1, 0.1}}, {"to", QJsonArray{0.4, 0.9}}, {"color", "#ffff00"}}}}});
        QVERIFY(at(out, 120, 50).green() > 200 && at(out, 120, 50).red() < 60);
        int yellow = 0;
        for (int y = 0; y < 100; ++y)
            for (int x = 0; x < 100; ++x)
                yellow += at(out, x, y).green() > 200 && at(out, x, y).red() > 200;
        QVERIFY(yellow > 100);
        // Text and the highlighter.
        out = imageedit::render(source, QJsonObject{{"annotations", QJsonArray{
                                            QJsonObject{{"kind", "highlight"}, {"from", QJsonArray{0, 0}}, {"to", QJsonArray{0.2, 0.2}}, {"color", "#ffff00"}},
                                            QJsonObject{{"kind", "text"}, {"from", QJsonArray{0.55, 0.7}}, {"text", "HI"}, {"size", 0.4}, {"color", "#ffffff"}}}}});
        QVERIFY(at(out, 10, 10).red() > 150 && at(out, 10, 10).blue() < 40 && at(out, 10, 10).green() < 80);
        int letters = 0;
        for (int y = 30; y < 75; ++y)
            for (int x = 110; x < 160; ++x)
                letters += at(out, x, y).value() > 240 && at(out, x, y).saturation() < 20;
        QVERIFY2(letters > 40, qPrintable(QString::number(letters)));
        // Remove background, one click: the backdrop goes transparent, the person stays.
        const QImage person = matteScene(0);
        out = imageedit::render(person, QJsonObject{{"removeBackground", true}});
        QVERIFY2(at(out, 40, 40).alpha() < 30, qPrintable(at(out, 40, 40).name(QColor::HexArgb)));
        QVERIFY(at(out, 320, 280).alpha() > 220);
        // Thumbnail maker: the 1280 x 720 card with text and the cut-out.
        out = imageedit::render(person, QJsonObject{{"thumbnail", QJsonObject{{"text", "Big News"}, {"background", QJsonArray{"#ff0000", "#ff0000"}}}}});
        QCOMPARE(out.size(), QSize(1280, 720));
        QVERIFY(at(out, 1270, 10).red() > 200 && at(out, 1270, 10).green() < 40);
        int white = 0, dark = 0;
        for (int y = 0; y < 720; y += 4)
            for (int x = 0; x < 640; x += 4) {
                white += at(out, x, y).value() > 240 && at(out, x, y).saturation() < 20;
                dark += at(out, x, y).value() < 30;
            }
        QVERIFY(white > 200 && dark > 100);
    }

    void imageEditOnTheTimeline()
    {
        Compositor::setCacheDirectory(m_media.filePath("imageeditcache"));
        QImage picture(320, 180, QImage::Format_RGB32);
        picture.fill(QColor(200, 40, 40));
        const QString still = m_media.filePath("edited.png");
        QVERIFY(picture.save(still));
        MediaPool pool;
        pool.load({still}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(still, 0).first().toInt();
        QVERIFY(id);
        Compositor compositor(RenderOptions{false});
        auto centre = [&] {
            const TimelineState &state = timeline.state();
            const QImage out = Compositor::flatten(compositor.layers(state, 2, 0.5), QSize(state.width, state.height) / 2);
            return QColor::fromRgba(out.pixel(out.width() / 2, out.height() / 2));
        };
        QVERIFY(centre().red() > 180);

        Player program;
        imageedit::Editor editor(&pool, &program);
        QVERIFY(editor.stills().size() == 1);
        QVERIFY(editor.open(still));
        QVERIFY(!editor.edited());
        QSignalSpy changed(&editor, &imageedit::Editor::changed);
        editor.setAdjust("saturation", 0);
        editor.finish();
        QCOMPARE(changed.count(), 1);
        QVERIFY(editor.edited() && editor.canUndo());
        QCOMPARE(editor.resultSize(), QSize(320, 180));
        // The timeline shows the edited version.
        QVERIFY2(centre().saturation() < 20, qPrintable(centre().name()));
        // Saved with the project's bins, and back when it opens.
        const QJsonObject organization = pool.organization();
        QVERIFY(organization.value("imageEdits").toObject().contains(still));
        imageedit::setRecipes({});
        QVERIFY(centre().red() > 180);
        pool.setOrganization(organization);
        QVERIFY(centre().saturation() < 20);
        // An old project (no imageEdits) opens with none.
        QJsonObject old = organization;
        old.remove("imageEdits");
        pool.setOrganization(old);
        QVERIFY(imageedit::recipes().isEmpty());
        pool.setOrganization(organization);
        // Undo and redo within the editor, then revert any time.
        editor.undo();
        QVERIFY(!editor.edited());
        QVERIFY(centre().red() > 180);
        editor.redo();
        QVERIFY(centre().saturation() < 20);
        // Erase: a brush in result fractions, mapped back on the source,
        // after a quarter turn.
        editor.rotate(1);
        editor.finish();
        QCOMPARE(editor.resultSize(), QSize(180, 320));
        const QPointF mapped = editor.toSource(0.5, 0.1);
        QVERIFY(std::abs(mapped.y() - 0.5) < 0.02 && mapped.x() < 0.15);
        editor.addStroke("erase", {QVariantMap{{"x", 0.5}, {"y", 0.5}}}, 0.05);
        editor.finish();
        QCOMPARE(editor.recipeMap().value("retouch").toList().size(), 1);
        // Export: PNG, JPEG and WebP (when Qt has the plugin).
        for (const QString &format : editor.exportFormats()) {
            const QString file = m_media.filePath("exported." + format);
            QVERIFY2(editor.exportTo(file, format, 80), qPrintable(editor.status()));
            const QImage read(file);
            QCOMPARE(read.size(), QSize(180, 320));
        }
        QVERIFY(editor.exportFormats().contains("png") && editor.exportFormats().contains("jpg"));
        if (QImageWriter::supportedImageFormats().contains("webp"))
            QVERIFY(editor.exportFormats().contains("webp"));
        // Batch apply: the same recipe on another still.
        QImage second(64, 64, QImage::Format_RGB32);
        second.fill(Qt::green);
        const QString other = m_media.filePath("second.png");
        QVERIFY(second.save(other));
        QCOMPARE(editor.applyTo({other}), 1);
        QCOMPARE(imageedit::recipe(other).value("rotate").toInt(), 1);
        QSize renderedSize;
        QVERIFY(!imageedit::renderedFor(other, &renderedSize).isEmpty());
        QCOMPARE(renderedSize, QSize(64, 64));
        // Revert puts the original back on the timeline.
        editor.revert();
        editor.finish();
        QVERIFY(!editor.edited());
        QVERIFY(centre().red() > 180);
        imageedit::setRecipes({});
    }

    // ---- Generators: Fractal Noise, Audiogram, Progress Bar ---------------------------

    void generatorsDraw()
    {
        const EffectDef *noiseDef = effects::find("fractalNoise");
        QVERIFY(noiseDef && noiseDef->category == "Video Effects/Generate");
        QVERIFY(effects::find("audiogram") && effects::find("progressBar"));
        QVERIFY(layerfx::handles("fractalNoise") && layerfx::handles("audiogram") && layerfx::handles("progressBar"));
        auto make = [](const QString &type) { return effects::make(type); };
        Clip clip;
        clip.duration = 101;
        layerfx::Context c;
        c.frame = QSizeF(640, 360);
        c.clip = &clip;
        c.fps = 25;
        // Fractal Noise: textured, the same every time, moved by Evolution.
        Effect noise = make("fractalNoise");
        auto spread = [](const QImage &image) {
            double sum = 0, sum2 = 0;
            int n = 0;
            for (int y = 0; y < image.height(); y += 3)
                for (int x = 0; x < image.width(); x += 3) {
                    const double v = qGray(image.pixel(x, y));
                    sum += v;
                    sum2 += v * v;
                    ++n;
                }
            return std::sqrt(std::max(0.0, sum2 / n - (sum / n) * (sum / n)));
        };
        const QImage a = generators::fractalNoise(noise, c, QSize(320, 180));
        QCOMPARE(a.size(), QSize(320, 180));
        QVERIFY2(spread(a) > 15, qPrintable(QString::number(spread(a))));
        QCOMPARE(generators::fractalNoise(noise, c, QSize(320, 180)), a);
        noise.params["evolution"].value = 90;
        QVERIFY(generators::fractalNoise(noise, c, QSize(320, 180)) != a);
        noise.params["contrast"].value = 0;
        QVERIFY(spread(generators::fractalNoise(noise, c, QSize(320, 180))) < 2);
        // Progress Bar: halfway through the clip, half the width is filled.
        Effect bar = make("progressBar");
        c.seconds = 50.0 / 25;
        QImage drawn = generators::progressBar(bar, c, QSize(640, 360)).convertToFormat(QImage::Format_ARGB32);
        auto at = [&](int x, int y) { return QColor::fromRgba(drawn.pixel(x, y)); };
        QVERIFY(at(100, 354).red() > 200 && at(100, 354).green() < 100);
        QVERIFY(at(500, 354).alpha() > 40 && at(500, 354).alpha() < 120 && at(100, 354).alpha() == 255);
        QCOMPARE(at(100, 100).alpha(), 0);
        c.seconds = 0;
        drawn = generators::progressBar(bar, c, QSize(640, 360)).convertToFormat(QImage::Format_ARGB32);
        QVERIFY(at(5, 354).green() > 0 || at(5, 354).red() < 150);
        // Audiogram: a 1 kHz tone lights the bar at 1 kHz most.
        const QString tone = m_media.filePath("tone.wav");
        {
            QFile file(tone);
            QVERIFY(file.open(QIODevice::WriteOnly));
            const int rate = 48000, count = rate * 2;
            QByteArray data;
            QDataStream out(&data, QIODevice::WriteOnly);
            out.setByteOrder(QDataStream::LittleEndian);
            out.writeRawData("RIFF", 4);
            out << quint32(36 + count * 2);
            out.writeRawData("WAVEfmt ", 8);
            out << quint32(16) << quint16(1) << quint16(1) << quint32(rate) << quint32(rate * 2) << quint16(2) << quint16(16);
            out.writeRawData("data", 4);
            out << quint32(count * 2);
            for (int i = 0; i < count; ++i)
                out << qint16(std::lround(16000 * std::sin(2 * M_PI * 1000 * i / rate)));
            file.write(data);
        }
        const QVector<float> levels = generators::spectrum(tone, 1.0, 32);
        QCOMPARE(levels.size(), 32);
        const int loudest = int(std::max_element(levels.begin(), levels.end()) - levels.begin());
        const int expected = int(std::floor(32 * std::log(1000.0 / 50) / std::log(12000.0 / 50)));
        QVERIFY2(std::abs(loudest - expected) <= 1, qPrintable(QString("%1 %2").arg(loudest).arg(expected)));
        QVERIFY(levels[loudest] > 0.7 && levels[0] < 0.4);
        Effect gram = make("audiogram");
        gram.strings["audio"] = tone;
        c.seconds = 1.0;
        drawn = generators::audiogram(gram, c, QSize(640, 360)).convertToFormat(QImage::Format_ARGB32);
        int lit = 0;
        for (int y = 0; y < 360; ++y)
            for (int x = 0; x < 640; ++x)
                lit += qAlpha(drawn.pixel(x, y)) > 128;
        QVERIFY(lit > 300);
        QCOMPARE(generators::waveform(tone, 1.0).size(), 2000);
    }

    void generatorsOnTheTimeline()
    {
        QImage picture(320, 180, QImage::Format_RGB32);
        picture.fill(QColor(20, 120, 40));
        const QString still = m_media.filePath("generatorbase.png");
        QVERIFY(picture.save(still));
        MediaPool pool;
        pool.load({still}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(still, 0).first().toInt();
        QVERIFY(id && timeline.addEffect({id}, "progressBar"));
        const TimelineState &state = timeline.state();
        const Clip *clip = state.find(id);
        Compositor compositor(RenderOptions{false});
        const QImage out = Compositor::flatten(compositor.layers(state, clip->duration - 1, 0.5), QSize(state.width, state.height) / 2)
                               .convertToFormat(QImage::Format_ARGB32);
        // The last frame: the bar along the bottom is full, the picture above is untouched.
        const QColor bottom = QColor::fromRgba(out.pixel(out.width() - 4, out.height() - 2));
        QVERIFY2(bottom.red() > 200 && bottom.green() < 100, qPrintable(bottom.name()));
        QVERIFY(QColor::fromRgba(out.pixel(out.width() / 2, out.height() / 2)).green() > 100);
        // Fractal Noise replaces the picture with noise.
        QVERIFY(timeline.addEffect({id}, "fractalNoise"));
        const QImage noisy = Compositor::flatten(compositor.layers(state, 2, 0.5), QSize(state.width, state.height) / 2)
                                 .convertToFormat(QImage::Format_ARGB32);
        int grey = 0;
        for (int x = 0; x < noisy.width(); x += 7) {
            const QColor c = QColor::fromRgba(noisy.pixel(x, noisy.height() / 2));
            grey += c.saturation() < 30;
        }
        QVERIFY(grey > noisy.width() / 7 / 2);
    }

    // ---- Shape layers: star, round corners, offset, wiggle, trim, repeater -------

    void shapeLayerOperators()
    {
        Effect shape = effects::make("shape");
        shape.strings["shape"] = "Star";
        const EffectDef *def = effects::find("shape");
        QVERIFY(std::any_of(def->strings.begin(), def->strings.end(), [](const StringDef &d) { return d.key == "shape" && d.choices.contains("Star"); }));
        for (const char *key : {"trimStart", "trimEnd", "trimOffset", "offsetPath", "wiggleSize", "repeatCopies", "roundCorners", "starInner"})
            QVERIFY2(std::any_of(def->params.begin(), def->params.end(), [&](const ParamDef &p) { return p.key == key; }), key);
        shape.params["sides"].value = 5;
        // A star: the tips reach the box, the notches between them sit at
        // the inner radius.
        const QPainterPath star = shapelayer::regular(shape, 0, 200, 200, true);
        const QPainterPath pentagon = shapelayer::regular(shape, 0, 200, 200, false);
        QVERIFY(star.contains(QPointF(0, -95)) && pentagon.contains(QPointF(0, -95)));
        const double notch = -M_PI / 2 + M_PI / 5;
        const QPointF between(std::cos(notch) * 70, std::sin(notch) * 70);
        QVERIFY(!star.contains(between) && pentagon.contains(between));
        shape.params["starInner"].value = 90;
        QVERIFY(shapelayer::regular(shape, 0, 200, 200, true).contains(between));
        // Round Corners pull the tips in.
        shape.params["roundCorners"].value = 40;
        QVERIFY(!shapelayer::regular(shape, 0, 200, 200, false).contains(QPointF(0, -95)));
        shape.params["roundCorners"].value = 0;

        QPainterPath square;
        square.addRect(-50, -50, 100, 100);
        // At the defaults nothing changes.
        QCOMPARE(shapelayer::operators(square, effects::make("shape"), 0), square);
        // Trim Paths: half the outline, and wrapping round with an offset.
        const QPainterPath half = shapelayer::trim(square, 0, 0.5, 0);
        QVERIFY2(std::abs(half.length() - 200) < 4, qPrintable(QString::number(half.length())));
        const QPainterPath wrapped = shapelayer::trim(square, 0, 0.5, 0.75);
        QVERIFY(std::abs(wrapped.length() - 200) < 6);
        QVERIFY(shapelayer::trim(square, 0.3, 0.3, 0).isEmpty());
        Effect e = effects::make("shape");
        e.params["trimEnd"].value = 25;
        QVERIFY(std::abs(shapelayer::operators(square, e, 0).length() - 100) < 4);
        // Offset Paths grows and shrinks the outline.
        e = effects::make("shape");
        e.params["offsetPath"].value = 10;
        QVERIFY(std::abs(shapelayer::operators(square, e, 0).boundingRect().width() - 120) < 1.5);
        e.params["offsetPath"].value = -10;
        QVERIFY(std::abs(shapelayer::operators(square, e, 0).boundingRect().width() - 80) < 1.5);
        // Wiggle Paths moves the outline, differently over time, the same each time asked.
        e = effects::make("shape");
        e.params["wiggleSize"].value = 8;
        const QPainterPath w0 = shapelayer::operators(square, e, 0);
        QVERIFY(w0 != square && w0 == shapelayer::operators(square, e, 0));
        QVERIFY(shapelayer::operators(square, e, 10) != w0);
        // Repeater: three copies 150 apart, centered on the layer.
        e = effects::make("shape");
        e.params["repeatCopies"].value = 3;
        e.params["repeatX"].value = 150;
        const QRectF copies = shapelayer::operators(square, e, 0).boundingRect();
        QVERIFY(std::abs(copies.width() - 400) < 1 && std::abs(copies.center().x()) < 1);

        // Drawn as a graphic: a star.
        Effect drawn = effects::make("shape");
        drawn.strings["shape"] = "Star";
        drawn.params["width"].value = 600;
        drawn.params["height"].value = 600;
        QImage out = Compositor::renderGraphic({drawn}, 0, 0.25, QSize(1920, 1080)).convertToFormat(QImage::Format_ARGB32);
        QVERIFY(!out.isNull());
        const QPointF centre(out.width() / 2.0, out.height() / 2.0);
        const double r = 300.0 * out.width() / 1920;
        auto lit = [&](QPointF p) { return qAlpha(out.pixel(int(p.x()), int(p.y()))) > 128; };
        QVERIFY(lit(centre));
        QVERIFY(lit(centre + QPointF(0, -r * 0.85)));
        QVERIFY(!lit(centre + QPointF(std::cos(notch) * r * 0.75, std::sin(notch) * r * 0.75)));
        // Trimmed to nothing, it goes away.
        drawn.params["trimEnd"].value = 0;
        out = Compositor::renderGraphic({drawn}, 0, 0.25, QSize(1920, 1080)).convertToFormat(QImage::Format_ARGB32);
        QVERIFY(!lit(centre));
    }

private slots:
    // ---- Motion: motion blur, behaviors ----
    void motionBlurShutterOffsetsAndAdaptiveCount()
    {
        const QVector<double> two = motionblur::offsets(180, -90, 2);
        QCOMPARE(two.size(), 2);
        QCOMPARE(two[0], -0.125);
        QCOMPARE(two[1], 0.125);
        QVERIFY(motionblur::offsets(0, -90, 16).isEmpty());
        // A 360 degree shutter opening on the frame covers the frame after it.
        const QVector<double> full = motionblur::offsets(360, 0, 4);
        QCOMPARE(full.first(), 0.125);
        QCOMPARE(full.last(), 0.875);
        QCOMPARE(motionblur::adaptiveCount(0.2, 16, 128), 0);
        QCOMPARE(motionblur::adaptiveCount(3, 16, 128), 16);
        QCOMPARE(motionblur::adaptiveCount(40.2, 16, 128), 41);
        QCOMPARE(motionblur::adaptiveCount(5000, 16, 128), 128);
        // Older sequences read the After Effects defaults.
        const SequenceSettings old = SequenceSettings::fromJson(QJsonObject{{"pixelAspect", 1}});
        QCOMPARE(old.shutterAngle, 180.0);
        QCOMPARE(old.shutterPhase, -90.0);
        SequenceSettings changed;
        changed.shutterAngle = 270;
        changed.blurSampleLimit = 32;
        QCOMPARE(SequenceSettings::fromJson(changed.toJson()), changed);
    }

    // A small box flying across a 64 x 48 frame at 20 pixels a frame.
    static TimelineState motionBlurScene(int *id)
    {
        TimelineState state = TimelineState::makeDefault();
        state.setFormat(64, 48, 10, 1);
        *id = state.placeSynthetic("matte", 0, 0, -1, 20).first();
        Clip *clip = state.find(*id);
        setScale(clip, 25);
        Param &x = clip->effect("motion")->params["x"];
        x.setKey(0, -200, 0);
        x.setKey(20, 200, 0);
        return state;
    }

    void motionBlurSwitchBlursAMovingLayer()
    {
        int id = 0;
        TimelineState state = motionBlurScene(&id);
        Compositor compositor(RenderOptions{false});
        auto render = [&] { return Compositor::flatten(compositor.layers(state, 10, 1.0), QSize(64, 48)); };
        auto light = [](const QImage &image, int x) { return qGray(image.pixel(x, 24)); };
        const QImage sharp = render();
        QVERIFY(compositor.layers(state, 10, 1.0).layers.first().motionSamples.isEmpty());
        state.find(id)->item.insert(motionblur::switchKey(), true);
        const FrameLayers layers = compositor.layers(state, 10, 1.0);
        // 10 pixels of travel at a 180 degree shutter: the minimum of 16.
        QCOMPARE(layers.layers.first().motionSamples.size(), 16);
        const QImage blurred = render();
        // The box spans x 24..40: blur spreads it past its edges and thins
        // them, the middle stays solid.
        QVERIFY2(light(blurred, 21) > light(sharp, 21) + 20, qPrintable(QString("%1 %2").arg(light(blurred, 21)).arg(light(sharp, 21))));
        QVERIFY2(light(blurred, 25) < light(sharp, 25) - 10, qPrintable(QString("%1 %2").arg(light(blurred, 25)).arg(light(sharp, 25))));
        QVERIFY(std::abs(light(blurred, 32) - light(sharp, 32)) < 6);
        // A wider shutter blurs further; a held layer doesn't blur at all.
        state.settings.shutterAngle = 360;
        state.settings.shutterPhase = -180;
        QVERIFY(light(render(), 18) > light(blurred, 18) + 10);
        state.find(id)->effect("motion")->params["x"] = Param{0, {}};
        QVERIFY(compositor.layers(state, 10, 1.0).layers.first().motionSamples.isEmpty());
    }

    void motionBlurDraftsWhileScrubbing()
    {
        int id = 0;
        TimelineState state = motionBlurScene(&id);
        state.find(id)->item.insert(motionblur::switchKey(), true);
        // Scrubbing caps the samples (the player sets the cap while a drag
        // is going); playback and export keep the full count.
        RenderOptions draft{false};
        draft.motionBlurCap = 4;
        Compositor scrubbing(draft), playing(RenderOptions{false});
        QCOMPARE(scrubbing.layers(state, 10, 1.0).layers.first().motionSamples.size(), 4);
        QCOMPARE(playing.layers(state, 10, 1.0).layers.first().motionSamples.size(), 16);
    }

    void motionBlurOnTheGpuMatchesTheSoftwarePath()
    {
        int id = 0;
        TimelineState state = motionBlurScene(&id);
        QString renderer;
        const QImage sharp = exported(state, 5, 15, "motion-sharp.mp4", &renderer);
        if (sharp.isNull() || renderer.isEmpty() || renderer.contains("software", Qt::CaseInsensitive))
            QSKIP("no GPU renderer here");
        state.find(id)->item.insert(motionblur::switchKey(), true);
        const QImage blurred = exported(state, 5, 15, "motion-blurred.mp4");
        auto light = [](const QImage &image, int x) { return qGray(image.pixel(x, 24)); };
        QVERIFY2(light(blurred, 21) > light(sharp, 21) + 15, qPrintable(renderer));
        QVERIFY(light(blurred, 25) < light(sharp, 25) - 8);
    }

    void transformShutterAngleBlursItsOwnMove()
    {
        TimelineState state = TimelineState::makeDefault();
        state.setFormat(64, 48, 10, 1);
        const int id = state.placeSynthetic("matte", 0, 0, -1, 20).first();
        setScale(state.find(id), 25);
        QVERIFY(state.addEffect(id, "transform"));
        Effect *transform = state.find(id)->effect("transform");
        transform->params["x"].setKey(0, -200, 0);
        transform->params["x"].setKey(20, 200, 0);
        Compositor compositor(RenderOptions{false});
        // Off by default, so projects made before stay sharp.
        QVERIFY(compositor.layers(state, 10, 1.0).layers.first().motionSamples.isEmpty());
        transform->params["shutterAngle"] = Param{180, {}};
        const FrameLayers own = compositor.layers(state, 10, 1.0);
        QVERIFY(own.layers.first().motionSamples.size() >= 16);
        // The samples straddle the frame: half a shutter's travel either way.
        QCOMPARE(own.layers.first().motionSamples.first().offset.x(), -20 * 15.0 / 64);
        transform->params["shutterAngle"] = Param{0, {}};
        transform->params["compShutter"] = Param{1, {}};
        state.settings.shutterAngle = 90;
        state.settings.shutterPhase = 0;
        const FrameLayers comp = compositor.layers(state, 10, 1.0);
        QVERIFY(!comp.layers.first().motionSamples.isEmpty());
        QVERIFY(comp.layers.first().motionSamples.first().offset.x() > 0);
        // The motion it doesn't make (Motion's own keys) stays sharp.
        transform->params["x"] = Param{0, {}};
        state.find(id)->effect("motion")->params["x"].setKey(0, -200, 0);
        state.find(id)->effect("motion")->params["x"].setKey(20, 200, 0);
        QVERIFY(compositor.layers(state, 10, 1.0).layers.first().motionSamples.isEmpty());
    }

    void behaviorsAnimateWithoutKeyframes()
    {
        QVERIFY(effects::find("behaviorFade"));
        QCOMPARE(effects::find("behaviorPop")->category, QString("Video Effects/Behaviors"));
        Effect fade = effects::make("behaviorFade");
        fade.params["length"] = Param{1, {}};
        QCOMPARE(behaviors::evaluate(fade, -1, 10).opacity, 0.0);
        QCOMPARE(behaviors::evaluate(fade, 0.5, 10).opacity, 0.5);
        QCOMPARE(behaviors::evaluate(fade, 3, 10).opacity, 1.0);
        // Anchored at the clip's Out, the same block plays the exit.
        fade.params["edge"] = Param{1, {}};
        QCOMPARE(behaviors::evaluate(fade, 5, 10).opacity, 1.0);
        QCOMPARE(behaviors::evaluate(fade, 9.5, 10).opacity, 0.5);
        QCOMPARE(behaviors::evaluate(fade, 10, 10).opacity, 0.0);
        // Trimming the block's edges: Start counts from the Out.
        behaviors::setBlock(fade, 7, 8.5, 10);
        QCOMPARE(fade.param("length", 0), 1.5);
        QCOMPARE(fade.param("start", 0), 1.5);
        QCOMPARE(behaviors::block(fade, 10).start, 7.0);

        Effect slide = effects::make("behaviorSlide");
        QCOMPARE(behaviors::evaluate(slide, 0, 5).offset, QPointF(-400, 0));
        QCOMPARE(behaviors::evaluate(slide, 5, 5).offset, QPointF(0, 0));
        Effect pop = effects::make("behaviorPop");
        double peak = 0;
        for (double t = 0; t <= 0.5; t += 0.01)
            peak = std::max(peak, behaviors::evaluate(pop, t, 5).scale);
        QVERIFY(peak > 1.05); // overshoots, then settles
        QCOMPARE(behaviors::evaluate(pop, 0.5, 5).scale, 1.0);
        Effect bounce = effects::make("behaviorBounce");
        QCOMPARE(behaviors::evaluate(bounce, 0, 5).offset.y(), -500.0);
        QCOMPARE(behaviors::evaluate(bounce, 2, 5).offset.y(), 0.0);
        Effect spin = effects::make("behaviorSpin");
        QCOMPARE(behaviors::evaluate(spin, 1, 5).rotation, 180.0);
        QCOMPARE(behaviors::evaluate(spin, 4, 5).rotation, 360.0); // holds after its block
        Effect wobble = effects::make("behaviorOscillate");
        QCOMPARE(behaviors::evaluate(wobble, 0, 5).offset.x(), 0.0);
        QVERIFY(std::abs(behaviors::evaluate(wobble, 1.25, 5).offset.x() - 30) < 1e-6);
        Effect toss = effects::make("behaviorThrow");
        QVERIFY(behaviors::evaluate(toss, 0.5, 5).offset.x() > 0);
        QCOMPARE(behaviors::evaluate(toss, 9, 5).offset, behaviors::evaluate(toss, 1.5, 5).offset);

        // On a clip: the compositor fades the layer in over the block, and
        // the behavior saves with the project.
        TimelineState state = TimelineState::makeDefault();
        state.setFormat(64, 48, 10, 1);
        const int id = state.placeSynthetic("matte", 0, 0, -1, 30).first();
        QVERIFY(state.addEffect(id, "behaviorFade"));
        Compositor compositor(RenderOptions{false});
        QVERIFY(compositor.layers(state, 0, 1.0).layers.isEmpty());
        QCOMPARE(compositor.layers(state, 3, 1.0).layers.first().opacity, 0.5);
        QCOMPARE(compositor.layers(state, 10, 1.0).layers.first().opacity, 1.0);
        const Effect saved = effectFromJson(effectToJson(*state.find(id)->effect("behaviorFade")));
        QCOMPARE(saved, *state.find(id)->effect("behaviorFade"));
        // Behaviors blur too, with the switch on.
        QVERIFY(state.addEffect(id, "behaviorSlide"));
        state.find(id)->item.insert(motionblur::switchKey(), true);
        QVERIFY(!compositor.layers(state, 3, 1.0).layers.first().motionSamples.isEmpty());
    }

    void loopWiggleAndExpressionsOnAnyProperty()
    {
        Effect motion = effects::make("motion");
        Param &x = motion.params["x"];
        x.setKey(0, 0, 0);
        x.setKey(10, 100, 0);
        QCOMPARE(motion.param("x", 15), 100.0);
        // Loop keyframes: cycle, ping-pong, continue, both ways.
        motion.strings.insert(expressions::loopKey("x"), "cycle");
        QCOMPARE(motion.param("x", 15), 50.0);
        QCOMPARE(motion.param("x", -5), 50.0);
        motion.strings.insert(expressions::loopKey("x"), "pingpong");
        QCOMPARE(motion.param("x", 13), 70.0);
        QCOMPARE(motion.param("x", 23), 30.0);
        motion.strings.insert(expressions::loopKey("x"), "continue");
        QCOMPARE(motion.param("x", 20), 200.0);
        motion.strings.remove(expressions::loopKey("x"));
        // Wiggle: around the value, within the amount, the same each time.
        motion.strings.insert(expressions::fpsKey(), 10);
        motion.strings.insert(expressions::wiggleKey("y"), "2;30");
        double low = 1e9, high = -1e9;
        for (int f = 0; f < 200; ++f) {
            const double v = motion.param("y", f);
            low = std::min(low, v);
            high = std::max(high, v);
        }
        QVERIFY(low >= -30 && high <= 30 && high - low > 20);
        QCOMPARE(motion.param("y", 37), motion.param("y", 37));
        motion.strings.remove(expressions::wiggleKey("y"));
        // Expressions: value, time (seconds) and math.
        motion.strings.insert(expressions::expressionKey("rotation"), "value + time * 90");
        QCOMPARE(motion.param("rotation", 20), 180.0);
        motion.strings.insert(expressions::expressionKey("rotation"), "var a = 3;\nMath.max(a, 7) * 2");
        QCOMPARE(motion.param("rotation", 0), 14.0);
        motion.strings.insert(expressions::expressionKey("scale"), "loopOut('cycle')");
        motion.params["scale"].setKey(0, 100, 0);
        motion.params["scale"].setKey(10, 200, 0);
        QCOMPARE(motion.param("scale", 15), 150.0);
        // A broken expression keeps the value and says where it broke.
        motion.strings.insert(expressions::expressionKey("rotation"), "var a = 1;\nfoo + 1");
        QCOMPARE(motion.param("rotation", 0), 0.0);
        QString error;
        expressions::evaluate("var a = 1;\nfoo + 1", 5, 0, 10, 1, &error);
        QVERIFY2(error.startsWith("Line 2:") && error.contains("foo"), qPrintable(error));
        expressions::evaluate("'text'", 5, 0, 10, 1, &error);
        QVERIFY(!error.isEmpty());
        // An endless loop is stopped, not hung on.
        QElapsedTimer clock;
        clock.start();
        QCOMPARE(expressions::evaluate("while (true) {}", 5, 0, 10, 1, &error), 5.0);
        QVERIFY(clock.elapsed() < 3000);
        QVERIFY(!error.isEmpty());
        QCOMPARE(expressions::evaluate("value * 2", 4, 0, 10, 1, &error), 8.0);

        // Pick whip across clips and expression controls, in the compositor.
        TimelineState state = TimelineState::makeDefault();
        state.setFormat(64, 48, 10, 1);
        const int leader = state.placeSynthetic("matte", 0, 0, -1, 20).first();
        const int follower = state.placeSynthetic("matte", 0, 1, -1, 20).first();
        state.find(leader)->name = "Leader";
        state.find(leader)->effect("motion")->params["x"] = Param{12, {}};
        QVERIFY(state.addEffect(follower, "sliderControl"));
        state.find(follower)->effect("sliderControl")->params["slider"] = Param{5, {}};
        Effect *follow = state.find(follower)->effect("motion");
        follow->strings.insert(expressions::fpsKey(), 10);
        follow->strings.insert(expressions::expressionKey("x"),
                               "thisComp.layer(\"Leader\").effect(\"Motion\")(\"Position X\") + effect(\"Slider Control\")(\"Slider\")");
        QCOMPARE(expressions::check(state, *state.find(follower), *follow, "x", 3), QString());
        Compositor compositor(RenderOptions{false});
        const FrameLayers frame = compositor.layers(state, 3, 1.0);
        QCOMPARE(frame.layers.size(), 2);
        QCOMPARE(frame.layers.last().center.x(), 32.0 + 17);
        follow->strings.insert(expressions::expressionKey("x"), "thisComp.layer(\"Nobody\").param(\"motion.x\")");
        QVERIFY(!expressions::check(state, *state.find(follower), *follow, "x", 3).isEmpty());
        // Saved with the project like any string.
        QCOMPARE(effectFromJson(effectToJson(*follow)).strings, follow->strings);
    }

    void curveLibraryAndKeyframeAssistants()
    {
        QVERIFY(curves::presets().contains("easeOutBack"));
        Param p;
        p.setKey(0, 0, 0);
        p.setKey(30, 100, 0);
        QVERIFY(curves::apply(p, 0, "easeInExpo"));
        QVERIFY(p.at(15) < 15); // slow start
        QCOMPARE(p.at(30), 100.0);
        curves::Bezier back;
        QVERIFY(p.keys.size() == 2);
        QVERIFY(curves::apply(p, 0, "easeOutBack"));
        double peak = 0;
        for (int t = 0; t <= 30; ++t)
            peak = std::max(peak, p.at(t));
        QVERIFY(peak > 105); // overshoots before it settles
        QVERIFY(curves::read(p, 0, &back));
        QVERIFY(std::abs(back.y1 - 1.56) < 1e-6 && std::abs(back.x2 - 0.64) < 1e-6);
        // Bounce adds keys: it lands on the target, hops, and ends there.
        Param bounce;
        bounce.setKey(0, 0, 0);
        bounce.setKey(60, 100, 0);
        QVERIFY(curves::apply(bounce, 0, "bounce"));
        QVERIFY(bounce.keys.size() > 4);
        QCOMPARE(bounce.at(60), 100.0);
        int landings = 0;
        for (const Keyframe &k : bounce.keys)
            landings += k.value == 100;
        QVERIFY(landings >= 3);
        Param spring;
        spring.setKey(0, 0, 0);
        spring.setKey(60, 100, 0);
        QVERIFY(curves::apply(spring, 0, "elastic"));
        QVERIFY(spring.keys.size() > 4);
        QVERIFY(std::any_of(spring.keys.begin(), spring.keys.end(), [](const Keyframe &k) { return k.value > 100; }));
        // Time-reverse: the move plays backwards over the same span.
        Param r;
        r.setKey(10, 0, 0);
        r.setKey(20, 50, 0);
        r.setKey(40, 100, 0);
        QVERIFY(curves::reverse(r, 10, 40));
        QCOMPARE(r.at(10), 100.0);
        QCOMPARE(r.at(30), 50.0);
        QCOMPARE(r.at(40), 0.0);
    }

    void motionToolsEditsUndo()
    {
        Timeline timeline;
        TimelineState state = TimelineState::makeDefault();
        state.setFormat(64, 48, 10, 1);
        const int id = state.placeSynthetic("matte", 0, 0, -1, 20).first();
        const int other = state.placeSynthetic("matte", 0, 1, -1, 20).first();
        timeline.reset(state);
        MotionTools tools(&timeline);
        const int motion = [&] { const Clip *c = timeline.state().find(id); for (int i = 0; i < c->effects.size(); ++i) if (c->effects[i].type == "motion") return i; return -1; }();
        QVERIFY(tools.setMotionBlur({id}, true));
        QVERIFY(tools.motionBlur(id));
        QVERIFY(tools.setExpression(id, motion, "x", "value + 10"));
        QVERIFY(tools.modified(id, motion, "x"));
        QCOMPARE(timeline.state().find(id)->effects[motion].strings.value(expressions::fpsKey()).toDouble(), 10.0);
        QCOMPARE(tools.modifiers(id, motion, "x", 0).value("error").toString(), QString());
        QVERIFY(tools.setExpression(id, motion, "x", "nope("));
        QVERIFY(tools.modifiers(id, motion, "x", 0).value("error").toString().startsWith("Line 1"));
        timeline.undo();
        QCOMPARE(tools.modifiers(id, motion, "x", 0).value("expression").toString(), QString("value + 10"));
        QVERIFY(tools.setLoop(id, motion, "x", "pingpong"));
        QVERIFY(tools.setWiggle(id, motion, "y", 3, 12));
        QCOMPARE(tools.modifiers(id, motion, "y", 0).value("wiggleAmount").toDouble(), 12.0);
        QVERIFY(tools.setWiggle(id, motion, "y", 0, 0));
        QVERIFY(!tools.modified(id, motion, "y"));
        QVERIFY(!tools.linkTargets(other).isEmpty());
        // Curves and assistants on real keys.
        QVERIFY(timeline.editWith("keys", [&](TimelineState &s) {
            Param &x = s.find(id)->effects[motion].params["x"];
            x.setKey(0, 0, 0);
            x.setKey(10, 100, 0);
            Param &y = s.find(other)->effects[motion].params["y"];
            y.setKey(0, 0, 0);
        }));
        const QVariantList key{QVariantMap{{"clipId", id}, {"index", motion}, {"key", "x"}, {"frame", 0}}};
        QVERIFY(tools.applyCurve(key, "easeInCubic"));
        QVERIFY(timeline.state().find(id)->effects[motion].params["x"].at(5) < 40);
        QVERIFY(tools.holdKeys(key));
        QCOMPARE(timeline.state().find(id)->effects[motion].params["x"].keys.first().interpolation, 1);
        QVERIFY(tools.staggerKeys({id, other}, 4));
        QCOMPARE(timeline.state().find(other)->effects[motion].params["y"].keys.first().time, 4.0);
        // Relative paste: a move copied from x = 0..100 pasted where x is 300.
        QVERIFY(timeline.editWith("place", [&](TimelineState &s) { s.find(other)->effects[motion].params["x"] = Param{300, {}}; }));
        const QVariantList copied{QVariantMap{{"type", "motion"}, {"key", "x"}, {"offset", 0}, {"value", 0}},
                                  QVariantMap{{"type", "motion"}, {"key", "x"}, {"offset", 10}, {"value", 100}}};
        const QVariantList moved = tools.relativeKeys(other, copied, 2);
        QCOMPARE(moved[0].toMap().value("value").toDouble(), 300.0);
        QCOMPARE(moved[1].toMap().value("value").toDouble(), 400.0);
    }

    static int motionIndex(const Clip *clip)
    {
        for (int i = 0; i < clip->effects.size(); ++i)
            if (clip->effects[i].type == "motion")
                return i;
        return -1;
    }

    // A 32 pixel parent box at the center and a 16 pixel child box 10
    // pixels right of it, on the track above.
    void parentingFollowsTheParent()
    {
        Timeline timeline;
        TimelineState state = TimelineState::makeDefault();
        state.setFormat(64, 48, 10, 1);
        const int parent = state.placeSynthetic("matte", 0, 0, -1, 20).first();
        const int child = state.placeSynthetic("matte", 0, 1, -1, 20).first();
        setScale(state.find(parent), 50);
        setScale(state.find(child), 25);
        state.find(child)->effect("motion")->params["x"] = Param{10, {}};
        timeline.reset(state);
        MotionTools tools(&timeline);
        Compositor compositor(RenderOptions{false});
        auto childLayer = [&](double frame) {
            for (const Layer &l : compositor.layers(timeline.state(), frame, 1.0).layers)
                if (l.size.width() < 20)
                    return l;
            return Layer{};
        };
        const QPointF before = childLayer(0).center;
        QCOMPARE(before, QPointF(42, 24));
        // Linking doesn't move the child.
        QVERIFY(tools.setParent({child}, parent, 0));
        QCOMPARE(tools.parentOf(child), parent);
        QCOMPARE(childLayer(0).center, before);
        // A parent can't become its own child's child.
        QVERIFY(!tools.setParent({parent}, child, 0));
        QCOMPARE(tools.parentOf(parent), 0);
        QVERIFY(tools.parentChoices(parent).isEmpty() || std::none_of(tools.parentChoices(parent).begin(), tools.parentChoices(parent).end(),
                                                                       [&](const QVariant &v) { return v.toMap().value("id").toInt() == child; }));
        // The parent moves 20 pixels right and turns a quarter: the child
        // goes with it and turns about the parent's pivot.
        const int pm = motionIndex(timeline.state().find(parent));
        QVERIFY(timeline.editWith("move parent", [&](TimelineState &s) {
            Param &x = s.find(parent)->effects[pm].params["x"];
            x.setKey(0, 0, 0);
            x.setKey(10, 20, 0);
        }));
        QPointF at = childLayer(10).center;
        QVERIFY2(std::abs(at.x() - 62) < 1e-6 && std::abs(at.y() - 24) < 1e-6, qPrintable(QString("%1,%2").arg(at.x()).arg(at.y())));
        QVERIFY(timeline.editWith("turn parent", [&](TimelineState &s) {
            Param &r = s.find(parent)->effects[pm].params["rotation"];
            r.setKey(0, 0, 0);
            r.setKey(10, 90, 0);
        }));
        const Layer turned = childLayer(10);
        QVERIFY2(std::abs(turned.center.x() - 52) < 1e-6 && std::abs(turned.center.y() - 34) < 1e-6,
                 qPrintable(QString("%1,%2").arg(turned.center.x()).arg(turned.center.y())));
        QCOMPARE(turned.rotation, 90.0);
        // With Motion Blur on, the parent's move blurs the still child.
        QVERIFY(childLayer(5).motionSamples.isEmpty());
        QVERIFY(tools.setMotionBlur({child}, true));
        QVERIFY(!childLayer(5).motionSamples.isEmpty());
        // Unparenting leaves the child where its own transform puts it.
        QVERIFY(tools.setParent({child}, 0, 0));
        QCOMPARE(childLayer(10).center, before);
        timeline.undo();
        QCOMPARE(tools.parentOf(child), parent);
        // The link and its rest pose survive a save.
        const TimelineState saved = TimelineState::fromJson(timeline.state().toJson());
        QCOMPARE(saved.find(child)->item.value("parent").toInt(), parent);
        QVERIFY(saved.find(child)->item.contains("parentRest"));
        // A null object is a named transparent clip, made in one undo step.
        const int null = tools.addNull(0);
        QVERIFY(null > 0);
        QCOMPARE(timeline.state().find(null)->kind, QString("transparent"));
        QVERIFY(timeline.state().find(null)->name.startsWith("Null"));
        // It goes on a free track, so it overwrites neither clip.
        QVERIFY(timeline.state().find(parent) && timeline.state().find(child));
        QVERIFY(timeline.state().find(null)->track > 1);
        timeline.undo();
        QVERIFY(!timeline.state().find(null));
    }

    void anchorToolAndMotionSketch()
    {
        Timeline timeline;
        TimelineState state = TimelineState::makeDefault();
        state.setFormat(64, 48, 10, 1);
        const int id = state.placeSynthetic("matte", 0, 0, -1, 20).first();
        setScale(state.find(id), 50);
        state.find(id)->effect("motion")->params["rotation"] = Param{30, {}};
        timeline.reset(state);
        MotionTools tools(&timeline);
        Compositor compositor(RenderOptions{false});
        auto render = [&] { return Compositor::flatten(compositor.layers(timeline.state(), 5, 1.0), QSize(64, 48)); };
        const QImage before = render();
        QCOMPARE(tools.pivot(id, 5).value("x").toDouble(), 32.0);
        // The anchor moves under the pointer and the picture stays put.
        QVERIFY(tools.moveAnchorTo(id, 5, 40, 20));
        QVERIFY(std::abs(tools.pivot(id, 5).value("x").toDouble() - 40) < 1e-6);
        QVERIFY(std::abs(tools.pivot(id, 5).value("y").toDouble() - 20) < 1e-6);
        const QImage after = render();
        int worst = 0;
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x)
                worst = std::max(worst, std::abs(qGray(before.pixel(x, y)) - qGray(after.pixel(x, y))));
        QVERIFY2(worst <= 3, qPrintable(QString::number(worst)));
        timeline.undo();
        QCOMPARE(tools.pivot(id, 5).value("x").toDouble(), 32.0);

        // A straight drag thins to its two ends; a corner keeps a third key.
        const int motion = motionIndex(timeline.state().find(id));
        QVariantList line, corner;
        for (int f = 0; f <= 10; ++f) {
            line.append(QVariantMap{{"frame", f}, {"x", 10 + 4 * f}, {"y", 24}});
            corner.append(QVariantMap{{"frame", f}, {"x", 10 + 4 * std::min(f, 5)}, {"y", 24 + 3 * std::max(0, f - 5)}});
        }
        QVERIFY(tools.writeSketch(id, line, 2));
        const Param &x = timeline.state().find(id)->effects[motion].params["x"];
        QCOMPARE(x.keys.size(), 2);
        QVERIFY(std::abs(x.at(5) - (30 - 32)) < 0.5);
        QVERIFY(tools.writeSketch(id, corner, 2));
        QCOMPARE(timeline.state().find(id)->effects[motion].params["x"].keys.size(), 3);
        // One frame is not a path.
        QVERIFY(!tools.writeSketch(id, QVariantList{line.first()}, 2));
    }

    void pointTrackerAndFaceFollow()
    {
        // A white square with a black core sliding 3 pixels a frame right.
        auto picture = [](int i) {
            QImage image(160, 120, QImage::Format_RGB32);
            image.fill(QColor(90, 90, 90));
            QPainter p(&image);
            p.fillRect(QRect(20 + 3 * i, 50, 20, 20), Qt::white);
            p.fillRect(QRect(26 + 3 * i, 56, 8, 8), Qt::black);
            return image;
        };
        const QVector<QPointF> track = motiontrack::trackPoint(picture(0), QPointF(30 / 160.0, 60 / 120.0),
                                                               [&](int i) { return picture(i + 1); }, 10);
        QCOMPARE(track.size(), 10);
        for (int i = 0; i < track.size(); ++i)
            QVERIFY2(std::abs(track[i].x() * 160 - (30 + 3 * (i + 1))) < 1.5 && std::abs(track[i].y() * 120 - 60) < 1.5,
                     qPrintable(QString("%1: %2,%3").arg(i).arg(track[i].x() * 160).arg(track[i].y() * 120)));

        // Faces: the main one drifts right, the finder misses frame 3, and a
        // bigger face shows up far away from frame 5. The blur stays on the first.
        auto finder = [](const QImage &image) {
            const int i = image.text("i").toInt();
            QVector<QRectF> faces;
            if (i >= 5)
                faces.append(QRectF(0.7, 0.1, 0.25, 0.3));
            if (i != 3)
                faces.append(QRectF(0.2 + 0.01 * i, 0.4, 0.1, 0.12));
            return faces;
        };
        auto tagged = [](int i) { QImage image(8, 8, QImage::Format_RGB32); image.setText("i", QString::number(i)); return image; };
        const QVector<QRectF> boxes = motiontrack::followFace(tagged, 8, {}, finder);
        QCOMPARE(boxes.size(), 8);
        for (int i = 0; i < 8; ++i) {
            QVERIFY2(std::abs(boxes[i].center().x() - (0.25 + 0.01 * i)) < 0.02, qPrintable(QString("%1: %2").arg(i).arg(boxes[i].center().x())));
            QVERIFY(std::abs(boxes[i].width() - 0.13) < 0.005); // padded 30%
        }
        QVERIFY(motiontrack::followFace(tagged, 4, {}, [](const QImage &) { return QVector<QRectF>{}; }).isEmpty());

        // Picture fractions to sequence pixels and back through a turned,
        // offset layer.
        Layer layer;
        layer.center = QPointF(100, 60);
        layer.anchor = QPointF(10, -5);
        layer.size = QSizeF(80, 40);
        layer.rotation = 30;
        const QPointF q = motiontrack::toPicture(layer, QPointF(90, 70));
        TimelineState state = TimelineState::makeDefault();
        state.setFormat(160, 120, 10, 1);
        const int id = state.placeSynthetic("matte", 0, 0, -1, 20).first();
        const QPointF back = motiontrack::toSequence(state, *state.find(id), layer, 0, 0, q);
        QVERIFY(std::abs(back.x() - 90) < 1e-6 && std::abs(back.y() - 70) < 1e-6);

        // Attaching moves the target by the track; face blur keys a masked blur.
        setScale(state.find(id), 100);
        state.find(id)->effect("motion")->params["x"] = Param{5, {}};
        QVERIFY(motiontrack::attach(state, id, {0, 1, 2}, {QPointF(10, 10), QPointF(13, 11), QPointF(19, 14)}));
        const Param &x = state.find(id)->effect("motion")->params["x"];
        QCOMPARE(x.keys.size(), 3);
        QCOMPARE(x.at(2), 14.0);
        QCOMPARE(state.find(id)->effect("motion")->params["y"].at(1), 1.0);
        const int blur = motiontrack::addFaceBlur(state, id, {0, 4}, {QRectF(0.2, 0.3, 0.1, 0.2), QRectF(0.4, 0.3, 0.1, 0.2)});
        QVERIFY(blur >= 0);
        const Effect &fx = state.find(id)->effects[blur];
        QCOMPARE(fx.type, QString("blur"));
        QCOMPARE(fx.param("maskShape", 0), 1.0);
        QVERIFY(std::abs(fx.param("maskX", 2) - 35) < 1e-6);
    }

    void pointTrackerFollowsFootage()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString path = m_media.filePath("slide.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=c=0x5a5a5a:s=160x120:r=10:d=2[bg];color=c=white:s=20x20:r=10:d=2,"
                        "drawbox=x=6:y=6:w=8:h=8:color=black:t=fill[b];[bg][b]overlay=x=20+30*t:y=50:shortest=1",
                        "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv444p", path}));
        Timeline timeline;
        TimelineState state = TimelineState::makeDefault();
        state.setFormat(160, 120, 10, 1);
        const int footage = state.place(MediaInfo::probe(path), -1, -1, 0, 0, -1, false, true, false).first();
        const int title = state.placeSynthetic("matte", 0, 1, -1, 20).first();
        timeline.reset(state);
        MotionTools tools(&timeline);
        QSignalSpy done(&tools, &MotionTools::tracked);
        QVERIFY(tools.trackPoint(footage, 0, 30, 60, title));
        QVERIFY(tools.tracking());
        QVERIFY(done.wait(20000));
        QVERIFY(!tools.tracking());
        const Clip *moved = timeline.state().find(title);
        const Param &x = moved->effect("motion")->params["x"];
        QVERIFY2(x.keys.size() >= 15, qPrintable(done.first().first().toString()));
        QString keys;
        for (const Keyframe &k : x.keys)
            keys += QString(" %1:%2").arg(k.time).arg(k.value);
        QVERIFY2(std::abs(x.at(moved->sourceAt(10)) - 30) < 2, qPrintable(keys));
        QVERIFY(std::abs(moved->effect("motion")->params["y"].at(moved->sourceAt(10))) < 2);
        timeline.undo();
        const Effect *unmoved = timeline.state().find(title)->effect("motion");
        QVERIFY(!unmoved || unmoved->params.value("x").keys.isEmpty());
        // Face blur on footage without a face says so and changes nothing.
        QSignalSpy faces(&tools, &MotionTools::tracked);
        QVERIFY(tools.faceBlur(footage));
        QVERIFY(faces.wait(20000));
        QVERIFY(std::none_of(timeline.state().find(footage)->effects.begin(), timeline.state().find(footage)->effects.end(),
                             [](const Effect &e) { return e.type == "blur"; }));
    }

    // ---- Screen recording effects (screenfx.cpp) --------------------------------

    void screenZoomSpringAndBlocks()
    {
        // The spring starts at rest, settles on 1, and overshoots only when
        // damping is light.
        QCOMPARE(screenfx::spring(0, 170, 26), 0.0);
        QVERIFY(std::abs(screenfx::spring(3, 170, 26) - 1) < 1e-3);
        double peak = 0;
        for (double t = 0; t < 2; t += 0.01)
            peak = std::max(peak, screenfx::spring(t, 420, 12));
        QVERIFY2(peak > 1.05, qPrintable(QString::number(peak)));
        for (double t = 0; t < 3; t += 0.01)
            QVERIFY(screenfx::spring(t, 60, 40) <= 1.0001); // overdamped never passes
        // Blocks round-trip through the effect's string, sorted.
        Effect zoom = effects::make("smartZoom");
        QVERIFY(screenfx::handles("smartZoom"));
        screenfx::ZoomBlock late{60, 30, 3, 0.2, 0.8, true, false};
        screenfx::ZoomBlock early{0, 30, 2, 0.5, 0.5, false, false};
        screenfx::setZoomBlocks(zoom, {late, early});
        QVector<screenfx::ZoomBlock> blocks = screenfx::zoomBlocks(zoom);
        QCOMPARE(blocks.size(), 2);
        QCOMPARE(blocks[0], early);
        QCOMPARE(blocks[1], late);
        QVERIFY(screenfx::splitBlock(blocks, 1, 75));
        QCOMPARE(blocks.size(), 3);
        QCOMPARE(blocks[1].length, 15.0);
        QCOMPARE(blocks[2].start, 75.0);
        QVERIFY(!screenfx::splitBlock(blocks, 0, 40));
        QCOMPARE(screenfx::nextZoomAmount(1.5), 2.0);
        QCOMPARE(screenfx::nextZoomAmount(2), 3.0);
        QCOMPARE(screenfx::nextZoomAmount(3), 1.5);
        // The camera: still before, zoomed and clamped inside the picture
        // during, back out after.
        screenfx::ZoomBlock corner{30, 60, 2, 0.05, 0.05, false, false};
        screenfx::setZoomBlocks(zoom, {corner});
        QCOMPARE(screenfx::camera(zoom, 10, 30, QString()).scale, 1.0);
        const screenfx::Camera in = screenfx::camera(zoom, 80, 30, QString());
        QVERIFY2(std::abs(in.scale - 2) < 0.01, qPrintable(QString::number(in.scale)));
        QVERIFY(std::abs(in.center.x() - 0.25) < 0.01 && std::abs(in.center.y() - 0.25) < 0.01);
        QVERIFY(screenfx::camera(zoom, 32, 30, QString()).scale < 1.5); // still easing in
        QVERIFY(std::abs(screenfx::camera(zoom, 150, 30, QString()).scale - 1) < 0.01);
        // Two blocks close together pan across without zooming out between.
        screenfx::setZoomBlocks(zoom, {{30, 30, 2, 0.3, 0.5, false, false}, {65, 30, 2, 0.7, 0.5, false, false}});
        QVERIFY(screenfx::camera(zoom, 63, 30, QString()).scale > 1.95);
        // A spotlight block dims instead of zooming.
        screenfx::setZoomBlocks(zoom, {{0, 90, 2, 0.5, 0.5, false, true}});
        const screenfx::Camera spot = screenfx::camera(zoom, 60, 30, QString());
        QCOMPARE(spot.scale, 1.0);
        QVERIFY(spot.spot > 0.99);
        QVERIFY(std::abs(spot.spotRect.width() - 0.5) < 1e-6);
    }

    void screenSidecarAndAutoZoom()
    {
        const QString media = m_media.filePath("recording.mp4");
        screenfx::Sidecar data;
        data.width = 1000;
        data.height = 500;
        for (int i = 0; i <= 100; ++i)
            data.moves.append({i * 0.1, 100.0 + i * 5, 250, 0, {}});
        data.moves.append({2.0, 200, 250, 1, {}}); // a click at 2 s
        data.moves.append({8.0, 800, 100, 1, {}}); // and one at 8 s
        data.keys.append({2.5, 0, 0, 3, "Ctrl+S"});
        data.keys.append({2.6, 0, 0, 3, "a"});
        QVERIFY(screenfx::writeSidecar(media, data));
        const screenfx::Sidecar &read = screenfx::sidecar(media);
        QVERIFY(read.valid());
        QCOMPARE(read.clicks.size(), 2);
        QCOMPARE(read.keys.size(), 2);
        QPointF at;
        QVERIFY(screenfx::cursorAt(read, 1.05, 0, &at));
        QVERIFY2(std::abs(at.x() - 0.1525) < 1e-3 && std::abs(at.y() - 0.5) < 1e-6, qPrintable(QString::number(at.x())));
        QVERIFY(!screenfx::cursorAt(read, -1, 0, &at));
        // Smoothing a straight, steady path leaves it where it is.
        QVERIFY(screenfx::cursorAt(read, 5, 0.3, &at));
        QVERIFY2(std::abs(at.x() - 0.35) < 0.01, qPrintable(QString::number(at.x())));
        // Still after the path ends.
        QVERIFY(screenfx::cursorIdle(read, 12) > 1.9);
        QVERIFY(screenfx::cursorIdle(read, 5) < 0.2);
        // Auto zoom: one block for the click and keys at 2 to 2.6 s, one for
        // the click at 8 s, each centered on where it happened.
        const QVector<screenfx::ZoomBlock> blocks = screenfx::autoZoomFromEvents(read, 30, 2);
        QCOMPARE(blocks.size(), 2);
        QVERIFY(blocks[0].start <= 2 * 30 && blocks[0].start + blocks[0].length >= 2.6 * 30);
        QVERIFY(std::abs(blocks[1].x - 0.8) < 1e-6 && std::abs(blocks[1].y - 0.2) < 1e-6);
        QCOMPARE(blocks[0].scale, 2.0);
    }

    void screenAutoZoomFromMotion()
    {
        // Twenty frames of a still screen where a small area changes for a
        // while (typing), then a full-screen change (a scroll), then still.
        QVector<QImage> frames;
        for (int i = 0; i < 40; ++i) {
            QImage image(96, 64, QImage::Format_Grayscale8);
            image.fill(40);
            QPainter p(&image);
            if (i >= 8 && i <= 14)
                p.fillRect(QRect(60, 40, 2 + (i - 8) * 3, 6), QColor(230, 230, 230));
            if (i == 25)
                image.fill(200);
            frames.append(image);
        }
        const QVector<screenfx::MotionSample> samples = screenfx::motionSamples(frames, 0.25);
        QCOMPARE(samples.size(), 39);
        const QVector<screenfx::ZoomBlock> blocks = screenfx::autoZoomFromMotion(samples, 30);
        QCOMPARE(blocks.size(), 1);
        QVERIFY2(blocks[0].x > 0.6 && blocks[0].y > 0.6, qPrintable(QString("%1 %2").arg(blocks[0].x).arg(blocks[0].y)));
        QVERIFY(blocks[0].scale >= 1.5 && blocks[0].scale <= 2.5);
        QVERIFY(blocks[0].start / 30 < 2.0 && (blocks[0].start + blocks[0].length) / 30 < 6.0);
        // A cursor-sized change alone doesn't zoom.
        QVector<QImage> cursor;
        for (int i = 0; i < 7; ++i) {
            QImage image(96, 64, QImage::Format_Grayscale8);
            image.fill(40);
            QPainter(&image).fillRect(QRect(5 + i * 12, 20, 2, 3), Qt::white);
            cursor.append(image);
        }
        QVERIFY(screenfx::autoZoomFromMotion(screenfx::motionSamples(cursor, 0.25), 30).isEmpty());
    }

    // A 64 x 48 sequence with the test card on V1.
    TimelineState screenState(int *clipId, int width = 64, int height = 48)
    {
        TimelineState state = TimelineState::makeDefault();
        state.width = width;
        state.height = height;
        *clipId = state.place(MediaInfo::probe(stylizeCard()), -1, -1, 0, 0, 3, false, true, false).first();
        return state;
    }

    void screenZoomOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        int id = 0;
        TimelineState state = screenState(&id);
        QVERIFY(state.addEffect(id, "smartZoom"));
        Effect *zoom = state.find(id)->effect("smartZoom");
        // A stiff, critically damped spring, settled within a few frames:
        // 3x on the white box in the middle fills the frame with white.
        zoom->params["easing"] = Param{3, {}};
        zoom->params["tension"] = Param{20000, {}};
        zoom->params["damping"] = Param{283, {}};
        screenfx::setZoomBlocks(*zoom, {{0, 1000, 3, 0.5, 0.5, false, false}});
        auto check = [](const QImage &image, const QString &what) {
            for (const QPoint p : {QPoint(2, 2), QPoint(61, 45), QPoint(2, 45)}) {
                const QColor c(image.pixel(p));
                QVERIFY2(c.red() > 200 && c.green() > 200 && c.blue() > 200, qPrintable(what + " " + c.name()));
            }
        };
        Compositor compositor(RenderOptions{false});
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), "cpu");
        QString renderer;
        check(exported(state, 0, 10, "zoom.mp4", &renderer), "gpu " + renderer);
        // Unzoomed, the corner is the ramp, not white.
        zoom->enabled = false;
        QVERIFY(QColor(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(2, 2)).green() < 150);
        // While its block is being edited the monitors show it unzoomed;
        // export never does.
        zoom->enabled = true;
        screenfx::setEditingClip(id);
        Compositor monitor(RenderOptions{false, false, true, 10, false, true});
        QVERIFY(QColor(Compositor::flatten(monitor.layers(state, 5, 1.0), QSize(64, 48)).pixel(2, 2)).green() < 150);
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), "export while editing");
        screenfx::setEditingClip(0);
    }

    void screenFollowAndSpotlight()
    {
        // Follow Cursor: the cursor rests at 0.4, nudges to 0.43 (inside
        // the dead zone, so the camera holds still), then jumps to 0.7 (the
        // camera follows until the cursor is back inside the dead zone).
        const QString media = m_media.filePath("follow.mp4");
        screenfx::Sidecar data;
        data.width = 1000;
        data.height = 1000;
        for (int i = 0; i <= 100; ++i) {
            const double t = i * 0.1;
            data.moves.append({t, (t < 2 ? 400.0 : t < 4 ? 430.0 : 700.0), 500, 0, {}});
        }
        QVERIFY(screenfx::writeSidecar(media, data));
        Effect zoom = effects::make("smartZoom");
        zoom.params["easing"] = Param{3, {}};
        zoom.params["tension"] = Param{20000, {}};
        zoom.params["damping"] = Param{283, {}};
        screenfx::setZoomBlocks(zoom, {{0, 300, 2, 0.5, 0.5, true, false}});
        const double fps = 30;
        const double half = 0.5 / 2 * 0.25; // 25 % of the zoomed view's half width
        const screenfx::Camera rest = screenfx::camera(zoom, 1.8 * fps, fps, media);
        QCOMPARE(rest.scale, 2.0);
        QVERIFY2(std::abs(rest.center.x() - 0.4) < 0.01, qPrintable(QString::number(rest.center.x())));
        const screenfx::Camera nudged = screenfx::camera(zoom, 3.8 * fps, fps, media);
        QVERIFY2(std::abs(nudged.center.x() - rest.center.x()) < 0.005, qPrintable(QString::number(nudged.center.x())));
        const screenfx::Camera followed = screenfx::camera(zoom, 9 * fps, fps, media);
        QVERIFY2(std::abs(followed.center.x() - (0.7 - half)) < 0.01, qPrintable(QString::number(followed.center.x())));
        QVERIFY(std::abs(followed.center.y() - 0.5) < 0.01);
        // Without Follow the block stays where it was set.
        screenfx::setZoomBlocks(zoom, {{0, 300, 2, 0.5, 0.5, false, false}});
        QVERIFY(std::abs(screenfx::camera(zoom, 9 * fps, fps, media).center.x() - 0.5) < 1e-6);

        // Spotlight: no zoom, the rest of the frame dims around the block.
        screenfx::setZoomBlocks(zoom, {{0, 300, 2, 0.5, 0.5, false, true}});
        const screenfx::Camera spot = screenfx::camera(zoom, 2 * fps, fps, media);
        QCOMPARE(spot.scale, 1.0);
        QVERIFY(spot.spot > 0.99);
        QVERIFY2(std::abs(spot.spotRect.x() - 0.25) < 1e-6 && std::abs(spot.spotRect.width() - 0.5) < 1e-6,
                 qPrintable(QString::number(spot.spotRect.x())));
        if (m_colors.isEmpty())
            return;
        int id = 0;
        TimelineState state = screenState(&id);
        QVERIFY(state.addEffect(id, "smartZoom"));
        Effect *onClip = state.find(id)->effect("smartZoom");
        onClip->params = zoom.params;
        onClip->params["dim"] = Param{80, {}};
        onClip->params["spotRadius"] = Param{0, {}};
        Compositor compositor(RenderOptions{false});
        onClip->enabled = false;
        const QImage plain = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        onClip->enabled = true;
        screenfx::setZoomBlocks(*onClip, {{0, 1000, 2, 0.5, 0.5, false, true}});
        const QImage lit = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        auto luma = [](const QImage &image, QPoint p) { return qGray(image.pixel(p)); };
        // Outside the spot it is darker; inside it is untouched.
        QVERIFY2(luma(lit, {3, 3}) < luma(plain, {3, 3}) * 0.5 + 2, qPrintable(QString("%1 %2").arg(luma(lit, {3, 3})).arg(luma(plain, {3, 3}))));
        QVERIFY(std::abs(luma(lit, {32, 24}) - luma(plain, {32, 24})) <= 3);
    }

    void screenCanvasOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        int id = 0;
        TimelineState state = screenState(&id);
        QVERIFY(state.addEffect(id, "screenCanvas"));
        Effect *canvas = state.find(id)->effect("screenCanvas");
        // A green wall, 20% padding, no shadow, round corners.
        canvas->params["background"] = Param{1, {}};
        canvas->strings["color1"] = "#00ff00";
        canvas->params["padding"] = Param{20, {}};
        canvas->params["shadow"] = Param{0, {}};
        canvas->params["radius"] = Param{8, {}};
        // The picture is 38.4 x 28.8 in the middle: 12.8..51.2 by 9.6..38.4.
        auto check = [](const QImage &image, const QString &what) {
            const QColor wall(image.pixel(3, 3)), box(image.pixel(32, 24)), corner(image.pixel(13, 10)), edge(image.pixel(15, 24));
            const QString detail = what + " " + wall.name() + " " + box.name() + " " + corner.name() + " " + edge.name();
            QVERIFY2(wall.green() > 200 && wall.red() < 60, qPrintable(detail));
            QVERIFY2(box.red() > 200 && box.green() > 200 && box.blue() > 200, qPrintable(detail));
            QVERIFY2(corner.green() > 150, qPrintable(detail)); // rounded off
            QVERIFY2(edge.green() < 120, qPrintable(detail));   // the picture
        };
        Compositor compositor(RenderOptions{false});
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), "cpu");
        QString renderer;
        check(exported(state, 0, 10, "canvas.mp4", &renderer), "gpu " + renderer);
        // A shadow darkens the wall under the picture's lower edge.
        canvas->params["shadow"] = Param{100, {}};
        canvas->params["radius"] = Param{0, {}};
        canvas->params["shadowDistance"] = Param{4, {}};
        canvas->params["shadowSize"] = Param{4, {}};
        const QImage shadowed = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(QColor(shadowed.pixel(32, 40)).green() < 180, qPrintable(QColor(shadowed.pixel(32, 40)).name()));
        // Zoomed in, the canvas zooms with it: the wall leaves the frame.
        QVERIFY(state.addEffect(id, "smartZoom"));
        Effect *zoom = state.find(id)->effect("smartZoom");
        zoom->params["easing"] = Param{3, {}};
        zoom->params["tension"] = Param{20000, {}};
        zoom->params["damping"] = Param{283, {}};
        screenfx::setZoomBlocks(*zoom, {{0, 1000, 2, 0.5, 0.5, false, false}});
        const QImage zoomed = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(QColor(zoomed.pixel(3, 3)).green() < 150 || QColor(zoomed.pixel(3, 3)).red() > 100, qPrintable(QColor(zoomed.pixel(3, 3)).name()));
    }

    void screenCursorClicksAndKeys()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A plain gray recording, 640 x 480, with the cursor resting at the
        // middle, a click there at 0.5 s and Ctrl+S at 0.4 s.
        const QString gray = m_media.filePath("gray-recording.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=gray:s=320x240:r=10:d=1", "-c:v", "libx264", "-pix_fmt", "yuv420p", gray}));
        screenfx::Sidecar data;
        data.width = 320;
        data.height = 240;
        data.moves.append({0, 160, 120, 0, {}});
        data.moves.append({0.5, 160, 120, 1, {}});
        data.keys.append({0.4, 0, 0, 3, "Ctrl+S"});
        QVERIFY(screenfx::writeSidecar(gray, data));
        TimelineState state = TimelineState::makeDefault();
        state.width = 640;
        state.height = 480;
        const int id = state.place(MediaInfo::probe(gray), -1, -1, 0, 0, 3, false, true, false).first();
        QVERIFY(state.addEffect(id, "cursorFx"));
        Effect *cursor = state.find(id)->effect("cursorFx");
        cursor->params["cursorSize"] = Param{400, {}};
        cursor->params["autoHide"] = Param{0, {}};
        Compositor compositor(RenderOptions{false});
        const double fps = state.fps();
        // The arrow: black just below and right of the tip at (320, 240),
        // and the click's white ring around it right after the click.
        const QImage still = Compositor::flatten(compositor.layers(state, qint64(0.2 * fps), 1.0), QSize(640, 480));
        const QColor arrow(still.pixel(328, 262));
        QVERIFY2(arrow.value() < 60, qPrintable(arrow.name()));
        QVERIFY(QColor(still.pixel(300, 230)).value() > 100 && QColor(still.pixel(300, 230)).value() < 160);
        const QImage clicked = Compositor::flatten(compositor.layers(state, qint64(0.6 * fps), 1.0), QSize(640, 480));
        int bright = 0;
        for (int x = 250; x < 320; ++x)
            bright += QColor(clicked.pixel(x, 240)).value() > 200;
        QVERIFY2(bright > 0, "no click ring");
        // Auto-hide: still for two seconds of a ten second hold does nothing
        // yet; a short one hides the cursor.
        cursor->params["autoHide"] = Param{0.1, {}};
        const QImage hidden = Compositor::flatten(compositor.layers(state, qint64(0.45 * fps), 1.0), QSize(640, 480));
        QVERIFY2(QColor(hidden.pixel(328, 262)).value() > 100, qPrintable(QColor(hidden.pixel(328, 262)).name()));
        // Keystrokes: a dark pill at the bottom center while Ctrl+S shows.
        state.find(id)->effects.removeIf([](const Effect &e) { return e.type == "cursorFx"; });
        QVERIFY(state.addEffect(id, "keystrokes"));
        const QImage keys = Compositor::flatten(compositor.layers(state, qint64(0.6 * fps), 1.0), QSize(640, 480));
        int dark = 0;
        for (int x = 280; x < 360; ++x)
            dark += QColor(keys.pixel(x, 480 - 30 - 20)).value() < 60;
        QVERIFY2(dark > 10, qPrintable(QString::number(dark)));
        QVERIFY(QColor(Compositor::flatten(compositor.layers(state, qint64(0.2 * fps), 1.0), QSize(640, 480)).pixel(320, 430)).value() > 100);
    }

    void screenWebcamBubble()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString white = m_media.filePath("webcam-white.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=white:s=64x48:r=10:d=1", "-c:v", "libx264", "-pix_fmt", "yuv420p", white}));
        TimelineState state = TimelineState::makeDefault();
        state.width = 64;
        state.height = 48;
        const int id = state.place(MediaInfo::probe(white), -1, -1, 0, 0, 3, false, true, false).first();
        QVERIFY(state.addEffect(id, "webcamBubble"));
        Effect *bubble = state.find(id)->effect("webcamBubble");
        // Half the frame's height, in the bottom right with no margin: a
        // circle 24 across centered at (52, 36).
        bubble->params["size"] = Param{50, {}};
        bubble->params["margin"] = Param{0, {}};
        bubble->params["border"] = Param{0, {}};
        auto check = [](const QImage &image, const QString &what) {
            const QColor in(image.pixel(52, 36)), boxCorner(image.pixel(41, 25)), away(image.pixel(10, 10));
            const QString detail = what + " " + in.name() + " " + boxCorner.name() + " " + away.name();
            QVERIFY2(in.value() > 220, qPrintable(detail));
            QVERIFY2(boxCorner.value() < 80, qPrintable(detail));
            QVERIFY2(away.value() < 40, qPrintable(detail));
        };
        Compositor compositor(RenderOptions{false});
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), "cpu");
        QString renderer;
        check(exported(state, 0, 10, "bubble.mp4", &renderer), "gpu " + renderer);
        // Top left instead.
        bubble->params["corner"] = Param{3, {}};
        const QImage moved = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(QColor(moved.pixel(12, 12)).value() > 220 && QColor(moved.pixel(52, 36)).value() < 40);
    }

    void screenDeviceFrame()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        int id = 0;
        TimelineState state = screenState(&id, 640, 480);
        QVERIFY(state.addEffect(id, "deviceFrame"));
        Compositor compositor(RenderOptions{false});
        const QImage image = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(640, 480));
        // A browser window: the picture moves down under its title bar, and
        // the bar is drawn in the frame's dark gray above it.
        const QColor bar(image.pixel(590, 20));
        QVERIFY2(std::abs(bar.red() - 38) < 12 && std::abs(bar.blue() - 42) < 12, qPrintable(bar.name()));
        QVERIFY(QColor(image.pixel(320, 260)).value() > 220); // the white box, still in the middle area
    }

    void screenToolsZoomLaneUndo()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        Timeline timeline(&pool);
        pool.load({m_colors}, {});
        const int id = timeline.placeMedia(m_colors, 0).first().toInt();
        ScreenTools tools(&timeline);
        QVERIFY(!tools.hasZoom(id));
        const int index = tools.addZoom(id, 10);
        QCOMPARE(index, 0);
        QVERIFY(tools.hasZoom(id));
        QVariantList blocks = tools.zoomBlocks(id);
        QCOMPARE(blocks.size(), 1);
        QCOMPARE(blocks[0].toMap().value("start").toDouble(), 10.0);
        const double clipEnd = double(timeline.state().find(id)->end());
        QCOMPARE(blocks[0].toMap().value("length").toDouble(), std::min(2 * timeline.fps(), clipEnd - 10));
        // Inside a block, no second one.
        QCOMPARE(tools.addZoom(id, 20), -1);
        // A drag is one undo step.
        timeline.beginGesture();
        QVERIFY(tools.setZoomBlock(id, 0, {{"start", 12}}, true));
        QVERIFY(tools.setZoomBlock(id, 0, {{"start", 14}}, true));
        timeline.endGesture();
        QCOMPARE(tools.zoomBlocks(id)[0].toMap().value("start").toDouble(), 14.0);
        QCOMPARE(tools.zoomBlocks(id)[0].toMap().value("length").toDouble(), std::min(2 * timeline.fps(), clipEnd - 14));
        timeline.undo();
        QCOMPARE(tools.zoomBlocks(id)[0].toMap().value("start").toDouble(), 10.0);
        QVERIFY(tools.splitZoom(id, 0, 18));
        QCOMPARE(tools.zoomBlocks(id).size(), 2);
        QVERIFY(tools.cycleZoom(id, 1));
        QCOMPARE(tools.zoomBlocks(id)[1].toMap().value("scale").toDouble(), 3.0);
        QVERIFY(tools.removeZoom(id, 0));
        QCOMPARE(tools.zoomBlocks(id).size(), 1);
        timeline.undo();
        QCOMPARE(tools.zoomBlocks(id).size(), 2);
        // Blocks follow the clip's content: moving the clip moves them.
        QVERIFY(timeline.editWith("move", [&](TimelineState &s) { s.find(id)->start += 5; }));
        QCOMPARE(tools.zoomBlocks(id)[0].toMap().value("start").toDouble(), 15.0);
        // The picture fills the frame without a canvas, and shrinks with one.
        QVariantMap rect = tools.pictureRect(id, 20);
        QVERIFY(std::abs(rect.value("w").toDouble() - 1) < 0.01);
        QVERIFY(timeline.addEffect({id}, "screenCanvas"));
        rect = tools.pictureRect(id, 20);
        QVERIFY2(rect.value("w").toDouble() < 0.95 && rect.value("x").toDouble() > 0.02, qPrintable(QString::number(rect.value("w").toDouble())));
        // Bypass: every effect off in one step, and back to how they were.
        const int effectsOn = std::count_if(timeline.state().find(id)->effects.begin(), timeline.state().find(id)->effects.end(),
                                            [](const Effect &e) { return e.enabled; });
        QVERIFY(tools.toggleStackBypass({id}));
        QVERIFY(tools.stackBypassed(id));
        QVERIFY(!timeline.state().find(id)->effect("smartZoom")->enabled);
        QVERIFY(timeline.state().find(id)->effect("motion")->enabled); // intrinsic ones stay
        QVERIFY(tools.toggleStackBypass({id}));
        QVERIFY(!tools.stackBypassed(id));
        QCOMPARE(int(std::count_if(timeline.state().find(id)->effects.begin(), timeline.state().find(id)->effects.end(),
                                   [](const Effect &e) { return e.enabled; })), effectsOn);
        // The blocks and the bypass survive a save and load.
        QVERIFY(tools.setStackBypassed({id}, true));
        const TimelineState loaded = TimelineState::fromJson(timeline.state().toJson());
        QCOMPARE(screenfx::zoomBlocks(*loaded.find(id)->effect("smartZoom")).size(), 2);
        QVERIFY(loaded.find(id)->item.contains("fxBypass"));
    }


    // ---- Agent control, transcription and animated captions (speech) --------

private:
    // A timeline with one audio clip (and its video) of `frames` frames at
    // 30 fps, standing for `path`, which needn't exist.
    static void speechTimeline(Timeline &timeline, const QString &path, qint64 frames)
    {
        int a = -1, v = -1;
        for (int i = 0; i < timeline.state().tracks.size(); ++i) {
            if (!timeline.state().tracks[i].video && a < 0)
                a = i;
            if (timeline.state().tracks[i].video && v < 0)
                v = i;
        }
        timeline.editWith("setup", [&](TimelineState &state) {
            for (const bool video : {false, true}) {
                Clip clip;
                clip.id = state.nextId++;
                clip.path = path;
                clip.name = "talk";
                clip.video = video;
                clip.track = video ? v : a;
                clip.duration = frames;
                state.clips.append(clip);
            }
        });
        timeline.undoStack()->clear();
    }

    static QVariantList whisperFixture()
    {
        QFile file(QFINDTESTDATA("data/whisper-cpp-ojf.json"));
        if (!file.open(QIODevice::ReadOnly))
            return {};
        return Transcriber::parseWhisperCpp(file.readAll());
    }

private slots:

    // The registry's tool schemas come from the typed arguments, and calls
    // are checked against them before anything runs.
    void agentRegistrySchemas()
    {
        auto &registry = agent::Registry::instance();
        const agent::Command *split = registry.find("clip_split");
        QVERIFY(split);
        QCOMPARE(split, registry.find("clip.split"));
        const QJsonObject schema = agent::Registry::inputSchema(*split);
        QCOMPARE(schema.value("type").toString(), QString("object"));
        QCOMPARE(schema.value("required").toArray(), QJsonArray{"frame"});
        QCOMPARE(schema.value("properties").toObject().value("frame").toObject().value("type").toString(), QString("integer"));
        QVERIFY(schema.value("properties").toObject().contains("dryRun"));
        const QJsonObject tool = agent::Registry::toolEntry(*split);
        QCOMPARE(tool.value("name").toString(), QString("clip_split"));
        QVERIFY(QRegularExpression("^[A-Za-z0-9_-]{1,64}$").match(tool.value("name").toString()).hasMatch());

        QJsonObject args{{"frame", "12"}};
        QString error;
        QVERIFY(agent::Registry::validate(*split, &args, &error));
        QCOMPARE(args.value("frame").toDouble(), 12.0); // strings from the command line become numbers
        QCOMPARE(args.value("clip").toInt(), -1);         // the default filled in
        args = {{"frame", "soon"}};
        QVERIFY(!agent::Registry::validate(*split, &args, &error));
        QVERIFY(error.contains("number"));
        args = {};
        QVERIFY(!agent::Registry::validate(*split, &args, &error));
        QVERIFY(error.contains("frame"));
        const agent::Command *trim = registry.find("clip_trim");
        args = {{"clip", 1}, {"edge", "middle"}, {"delta", 2}};
        QVERIFY(!agent::Registry::validate(*trim, &args, &error));
        QCOMPARE(agent::Registry::inputSchema(*trim).value("properties").toObject().value("edge").toObject().value("enum").toArray(),
                 (QJsonArray{"head", "tail"}));
        // Every tool name is unique and legal.
        QSet<QString> names;
        for (const agent::Command *c : registry.all()) {
            const QString name = agent::Registry::toolName(c->id);
            QVERIFY2(!names.contains(name), qPrintable(name));
            names.insert(name);
            QVERIFY(QRegularExpression("^[A-Za-z0-9_-]{1,64}$").match(name).hasMatch());
        }
    }

    // One request is one undo step named for the agent; a dry run reports
    // the diff and leaves nothing behind; read-only turns edits away.
    void agentRegistryUndoAndDryRun()
    {
        MediaPool pool;
        Timeline timeline(&pool);
        speechTimeline(timeline, "/nowhere/talk.wav", 300);
        agent::Context context;
        context.timeline = &timeline;
        context.pool = &pool;
        auto &registry = agent::Registry::instance();
        const TimelineState before = timeline.state();

        agent::Options dry;
        dry.dryRun = true;
        agent::Outcome o = registry.call(context, "clip_split", {{"frame", 100}}, dry);
        QVERIFY2(o.ok, qPrintable(o.error));
        QVERIFY(o.changed);
        QVERIFY(!o.diff.isEmpty());
        QVERIFY(timeline.state() == before);
        QCOMPARE(timeline.undoStack()->count(), 0);

        o = registry.call(context, "clip_split", {{"frame", 100}});
        QVERIFY2(o.ok, qPrintable(o.error));
        QCOMPARE(timeline.state().clips.size(), 4);
        QCOMPARE(timeline.undoStack()->count(), 1);
        QCOMPARE(timeline.undoStack()->undoText(), QString("Agent: Split"));

        // Two edits in one request (a split, then a caption) still undo as one.
        o = registry.call(context, "command_run", {{"id", "clip.split"}, {"args", QJsonObject{{"frame", 200}}}});
        QVERIFY2(o.ok, qPrintable(o.error));
        QCOMPARE(timeline.undoStack()->count(), 2);
        agent::Options named;
        named.undoLabel = "Agent: tidy up";
        o = registry.call(context, "marker.add", {{"frame", 10}, {"name", "A"}}, named);
        QVERIFY(o.ok);
        QCOMPARE(timeline.undoStack()->undoText(), QString("Agent: tidy up"));
        QCOMPARE(timeline.undoStack()->count(), 3);
        timeline.undo();
        QVERIFY(timeline.state().markers.isEmpty());

        // A failed or empty request leaves no step.
        o = registry.call(context, "clip_split", {{"frame", 5000}});
        QVERIFY(!o.ok);
        QCOMPARE(timeline.undoStack()->count(), 2);

        context.readOnly = true;
        o = registry.call(context, "clip_split", {{"frame", 50}});
        QVERIFY(!o.ok && o.error.contains("read-only"));
        QVERIFY(registry.call(context, "sequence_get", {}).ok);
        context.readOnly = false;

        // Destructive commands want confirm: true headless, or my yes.
        o = registry.call(context, "media_remove", {{"paths", QJsonArray{"/nowhere/talk.wav"}}});
        QVERIFY(!o.ok && o.error.contains("confirm"));
        bool asked = false;
        context.confirm = [&](const QString &) { asked = true; return false; };
        o = registry.call(context, "media_remove", {{"paths", QJsonArray{"/nowhere/talk.wav"}}});
        QVERIFY(asked && !o.ok);
    }

    // The app's own invokables and properties are commands too, typed from
    // their C++ signatures.
    void agentReflection()
    {
        MediaPool pool;
        Timeline timeline(&pool);
        speechTimeline(timeline, "/nowhere/talk.wav", 300);
        const QVector<agent::Command> commands = agent::reflect("timeline", &timeline);
        const auto find = [&](const QString &id) -> const agent::Command * {
            for (const agent::Command &c : commands)
                if (c.id == id)
                    return &c;
            return nullptr;
        };
        const agent::Command *split = find("timeline.splitClip");
        QVERIFY(split);
        QCOMPARE(split->args.size(), 2);
        QCOMPARE(split->args[0].name, QString("id"));
        QCOMPARE(split->args[0].type, QString("integer"));
        QVERIFY(split->flags & agent::Edits);
        QVERIFY(split->flags & agent::Hidden);
        QVERIFY(find("timeline.duration"));
        QVERIFY(!(find("timeline.duration")->flags & agent::Edits));
        // Trailing C++ defaults are optional arguments.
        const agent::Command *place = find("timeline.placeMedia");
        QVERIFY(place && place->args[0].required && !place->args.last().required);

        agent::Context context;
        context.timeline = &timeline;
        context.objects = {{"timeline", &timeline}};
        auto &registry = agent::Registry::instance();
        agent::Outcome o = registry.call(context, "timeline.splitClip", {{"id", 1}, {"frame", 120}});
        QVERIFY2(o.ok, qPrintable(o.error));
        QCOMPARE(o.value.toBool(), true);
        QCOMPARE(timeline.state().clips.size(), 3); // splitClip cuts that one clip
        o = registry.call(context, "timeline_duration", {});
        QVERIFY(o.ok);
        QCOMPARE(o.value.toDouble(), 300.0);
        bool listed = false;
        for (const agent::Command &c : registry.commandsFor(context))
            listed |= c.id == "timeline.addMarker";
        QVERIFY(listed);
    }

    // JSON diffs match clips by id, so an insert is one addition.
    void agentDiff()
    {
        const QJsonObject a{{"clips", QJsonArray{QJsonObject{{"id", 1}, {"start", 0}}, QJsonObject{{"id", 2}, {"start", 10}}}}};
        const QJsonObject b{{"clips", QJsonArray{QJsonObject{{"id", 3}, {"start", 0}}, QJsonObject{{"id", 1}, {"start", 5}},
                                                 QJsonObject{{"id", 2}, {"start", 10}}}}};
        const QJsonArray d = agent::diff(a, b);
        QCOMPARE(d.size(), 2);
        QCOMPARE(d[0].toObject().value("path").toString(), QString("clips[id=1].start"));
        QCOMPARE(d[1].toObject().value("op").toString(), QString("add"));
        QVERIFY(agent::diff(a, a).isEmpty());
    }

    // whisper-cli -ojf: words from tokens, with the least sure token's
    // probability as the word's confidence; [BLANK_AUDIO] dropped.
    void whisperWordConfidence()
    {
        const QVariantList segments = whisperFixture();
        QCOMPARE(segments.size(), 4);
        const QVariantList words = segments[2].toMap().value("words").toList();
        QCOMPARE(words.size(), 7);
        QCOMPARE(words[0].toMap().value("text").toString(), QString("Um,"));
        const QVariantMap kubernetes = words[4].toMap();
        QCOMPARE(kubernetes.value("text").toString(), QString("Kubernetes,"));
        QCOMPARE(kubernetes.value("p").toDouble(), 0.31);
        QCOMPARE(kubernetes.value("start").toDouble(), 4.9);
        QCOMPARE(kubernetes.value("end").toDouble(), 5.52);
        QCOMPARE(segments[3].toMap().value("speaker").toInt(), 2); // the speaker turn after segment 3
    }

    // Text-based editing by word index: find, fillers, repeated takes,
    // unsure words, cut, fix a word, name a speaker.
    void transcriptWordEdits()
    {
        MediaPool pool;
        Timeline timeline(&pool);
        Project project(&pool, &timeline, m_media.filePath("speech-state"));
        const QString media = "/nowhere/talk.wav";
        speechTimeline(timeline, media, 300);
        Transcriber transcriber(&timeline);
        Transcriber::Options options;
        options.cache = "none";
        transcriber.setOptions(options);
        QVERIFY(transcriber.replaceTranscript(media, whisperFixture()));
        TranscriptTools tools(&transcriber, &timeline, &project);

        const QVariantList words = tools.words();
        QCOMPARE(words.size(), 6 + 7 + 7 + 2);
        QCOMPARE(words[0].toMap().value("index").toInt(), 0);
        QCOMPARE(words[0].toMap().value("start").toLongLong(), 0LL);
        const QVariantList found = tools.find("show you the NEW app");
        QCOMPARE(found.size(), 1);
        QCOMPARE(found[0].toMap().value("from").toInt(), 8);
        QCOMPARE(found[0].toMap().value("to").toInt(), 12);

        const QVariantList fillers = tools.fillerHits();
        QCOMPARE(fillers.size(), 2);
        QCOMPARE(fillers[0].toMap().value("text").toString(), QString("Um,"));
        QCOMPARE(fillers[1].toMap().value("text").toString(), QString("you know."));
        QCOMPARE(tools.fillerHits({"runs on"}).size(), 3);

        const QVariantList takes = tools.repeatedTakes();
        QCOMPARE(takes.size(), 1);
        QCOMPARE(takes[0].toMap().value("from").toInt(), 0);
        QCOMPARE(takes[0].toMap().value("to").toInt(), 5);
        QCOMPARE(takes[0].toMap().value("keptFrom").toInt(), 6);
        QCOMPARE(transcript::similarity("Let me show you the app.", "let me show you the new app"), 6.0 / 7.0);

        const QVariantList unsure = tools.lowConfidence(0.5);
        QCOMPARE(unsure.size(), 1);
        QCOMPARE(unsure[0].toMap().value("text").toString(), QString("Kubernetes,"));

        // Fix a word: the transcript and the caption over it change, the
        // timing stays, and the caption edit undoes.
        const int kub = unsure[0].toMap().value("index").toInt();
        const qint64 kubStart = unsure[0].toMap().value("start").toLongLong();
        QVERIFY(timeline.addCaption(120, 60, "it runs on Kubernetes, you know.") > 0);
        QVERIFY(tools.fixWord(kub, "k8s"));
        QCOMPARE(tools.words()[kub].toMap().value("text").toString(), QString("k8s"));
        QCOMPARE(tools.words()[kub].toMap().value("start").toLongLong(), kubStart);
        QCOMPARE(tools.words()[kub].toMap().value("p").toDouble(), 1.0);
        QCOMPARE(timeline.state().captions.first().text, QString("it runs on k8s, you know."));
        QVERIFY(tools.lowConfidence(0.5).isEmpty());
        QCOMPARE(transcript::replaceWord("Hello world.", "world.", "there"), QString("Hello there."));

        // Speakers: named once, named everywhere; settings save with the project.
        QCOMPARE(tools.speakerName(2), QString("Speaker 2"));
        QVERIFY(tools.renameSpeaker(2, "Ana"));
        QCOMPARE(tools.speakerName(2), QString("Ana"));
        QCOMPARE(project.settings().value("speakerNames").toMap().value("2").toString(), QString("Ana"));

        // Cut the first take by its word range: everything after moves up.
        const qint64 duration = timeline.state().duration();
        const qint64 cutEnd = tools.words()[5].toMap().value("end").toLongLong();
        QVERIFY(tools.cutWords(0, 5));
        QCOMPARE(timeline.state().duration(), duration - cutEnd);
        QCOMPARE(tools.words().size(), 22 - 6);
        QCOMPARE(tools.words()[0].toMap().value("text").toString(), QString("Let"));
        QVERIFY(tools.repeatedTakes().isEmpty());
        timeline.undo();
        QCOMPARE(timeline.state().duration(), duration);
    }

    // The energy gate's cut audio maps back to the original times.
    void transcriptUngate()
    {
        // Kept: 1-2 s and 5-7 s of the original (16 kHz samples).
        const QVector<silence::Range> regions{{16000, 32000}, {80000, 112000}};
        const QVariantList gated{QVariantMap{{"start", 0.5}, {"end", 1.5}, {"text", "a b"},
                                             {"words", QVariantList{QVariantMap{{"start", 0.5}, {"end", 0.9}, {"text", "a"}},
                                                                    QVariantMap{{"start", 1.2}, {"end", 1.5}, {"text", "b"}}}}}};
        const QVariantMap s = transcript::ungate(gated, regions, 16000).first().toMap();
        QCOMPARE(s.value("start").toDouble(), 1.5);
        QCOMPARE(s.value("end").toDouble(), 5.5);
        QCOMPARE(s.value("words").toList()[0].toMap().value("end").toDouble(), 1.9);
        QCOMPARE(s.value("words").toList()[1].toMap().value("start").toDouble(), 5.2);
    }

    // Silences from levels, shrunk by the padding; speech regions for the gate.
    void silenceFromLevels()
    {
        QVector<float> db(100, -20.0f);
        for (int i = 30; i < 50; ++i)
            db[i] = -60;
        for (int i = 70; i < 73; ++i)
            db[i] = -60; // too short
        for (int i = 90; i < 100; ++i)
            db[i] = -60; // at the end: no padding on that side
        const QVector<silence::Range> ranges = silence::silentRanges(db, 1000, -45, 5, 2);
        QCOMPARE(ranges.size(), 2);
        QCOMPARE(ranges[0], (silence::Range{1032, 1048}));
        QCOMPARE(ranges[1], (silence::Range{1092, 1100}));
        const QJsonObject summary = silence::summary({30, 1000, db, db}, -45, 5, 2, 10);
        QCOMPARE(summary.value("silences").toArray().size(), 2);
        QCOMPARE(summary.value("waveformDb").toArray().size(), 10);
        QCOMPARE(summary.value("samplePeakDb").toDouble(), -20.0);

        QVector<float> samples(16000 * 3, 0.0f);
        for (int i = 16000; i < 24000; ++i)
            samples[i] = 0.3f * std::sin(i * 0.1f);
        const QVector<silence::Range> speech = silence::speechRegions(samples, 16000, -45, 1600, 800);
        QCOMPARE(speech.size(), 1);
        QVERIFY(speech[0].start <= 16000 - 800 + 320 && speech[0].start >= 16000 - 800 - 320);
        QVERIFY(speech[0].end >= 24000 + 800 - 320);
    }

    // Silence measured from the mix itself, through the agent tool.
    void silenceFromTheMix()
    {
        if (m_tone.isEmpty())
            QSKIP("needs ffmpeg");
        MediaPool pool;
        Timeline timeline(&pool);
        QVERIFY(pool.addNow(m_tone));
        timeline.placeMedia(m_tone, 0);
        timeline.placeMedia(m_tone, timeline.state().duration() + 30); // a second of silence between
        agent::Context context;
        context.timeline = &timeline;
        const agent::Outcome o = agent::Registry::instance().call(context, "audio_silences", {{"minSeconds", 0.5}, {"padSeconds", 0}});
        QVERIFY2(o.ok, qPrintable(o.error));
        QCOMPARE(o.value.toArray().size(), 1);
        const QJsonObject gap = o.value.toArray().first().toObject();
        QVERIFY(std::abs(gap.value("seconds").toDouble() - 1.0) < 0.1);
        const agent::Outcome removed = agent::Registry::instance().call(context, "audio_removeSilences", {{"minSeconds", 0.5}, {"padSeconds", 0}});
        QVERIFY2(removed.ok, qPrintable(removed.error));
        QCOMPARE(removed.value.toObject().value("removed").toInt(), 1);
        QCOMPARE(timeline.undoStack()->undoText(), QString("Agent: Remove silences"));
    }

    // Line rules cut words into captions, each word keeping its time.
    void captionLineRules()
    {
        QVariantList words;
        const QStringList text{"So", "here", "is", "the", "plan,", "we", "ship", "it.", "Then", "we", "rest."};
        qint64 at = 0;
        for (const QString &w : text) {
            words.append(QVariantMap{{"start", at}, {"end", at + 8}, {"text", w}, {"speaker", 1}});
            at += w == "it." ? 40 : 10; // a pause after "it."
        }
        captionanim::Rules rules;
        rules.maxWordsPerLine = 3;
        rules.linesPerCaption = 2;
        rules.pauseSeconds = 1;
        QVector<Caption> made = captionanim::build(words, rules, 30);
        QCOMPARE(made.size(), 3);
        QCOMPARE(made[0].text, QString("So here is\nthe plan,"));
        QCOMPARE(made[1].text, QString("we ship it."));
        QCOMPARE(made[2].text, QString("Then we rest."));
        QCOMPARE(made[0].words.size(), 5);
        QCOMPARE(made[0].words[3].toObject().value("line").toInt(), 1);
        QCOMPARE(made[1].start, 50LL);
        QCOMPARE(made[1].words[0].toObject().value("start").toDouble(), 0.0);
        QCOMPARE(made[1].words[2].toObject().value("start").toDouble(), 20.0);
        // A short gap closes; the pause after "it." doesn't.
        QCOMPARE(made[0].end(), made[1].start);
        QVERIFY(made[1].end() < made[2].start);

        rules.breakAtPunctuation = false;
        rules.linesPerCaption = 1;
        rules.pauseSeconds = 10;
        made = captionanim::build(words, rules, 30);
        QCOMPARE(made[0].text, QString("So here is"));
        QCOMPARE(made.size(), 4);
    }

    // The current word lights up as it is said: the frame changes with the
    // word, and the highlight color shows only where a word is lit.
    void captionWordHighlight()
    {
        Caption caption;
        caption.id = 1;
        caption.duration = 60;
        caption.text = "one two three";
        caption.words = QJsonArray{QJsonObject{{"text", "one"}, {"start", 0}, {"end", 20}},
                                   QJsonObject{{"text", "two"}, {"start", 20}, {"end", 40}},
                                   QJsonObject{{"text", "three"}, {"start", 40}, {"end", 60}}};
        const auto lit = [](const QImage &image, QColor color) {
            int n = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x) {
                    const QColor c = QColor::fromRgba(image.pixel(x, y));
                    n += c.alpha() > 200 && std::abs(c.red() - color.red()) < 30 && std::abs(c.green() - color.green()) < 30
                         && std::abs(c.blue() - color.blue()) < 30;
                }
            return n;
        };
        for (const QString &name : captionanim::presetNames()) {
            CaptionStyle style = captionanim::preset(name);
            style.highlight = "#00ff00";
            QVERIFY(captionanim::animated(caption, style));
            const QImage first = captionanim::render(caption, style, 5, 30, QSize(640, 360));
            const QImage second = captionanim::render(caption, style, 25, 30, QSize(640, 360));
            QVERIFY2(first != second, qPrintable(name));
            if (name == "pop" || name == "bounce" || name == "karaoke" || name == "box")
                QVERIFY2(lit(second, QColor("#00ff00")) > 20, qPrintable(name));
        }
        // Typewriter: later words aren't there yet.
        const CaptionStyle typewriter = captionanim::preset("typewriter");
        const QImage early = captionanim::render(caption, typewriter, 5, 30, QSize(640, 360));
        const QImage late = captionanim::render(caption, typewriter, 59, 30, QSize(640, 360));
        QVERIFY(lit(early, Qt::white) < lit(late, Qt::white));
        // Keywords: emphasized, with an emoji when asked.
        CaptionStyle plain;
        plain.keywords = {"two=🔥"};
        QString emoji;
        QVERIFY(captionanim::emphasized(plain, "Two!", false, &emoji));
        QCOMPARE(emoji, QString("🔥"));
        QVERIFY(!captionanim::emphasized(plain, "three", false));
        plain.autoEmphasis = true;
        QVERIFY(captionanim::emphasized(plain, "three", true));
        // The compositor draws animated captions frame by frame.
        TimelineState state = TimelineState::makeDefault();
        state.width = 320;
        state.height = 180;
        state.captions.append(caption);
        CaptionStyle pop = captionanim::preset("pop");
        pop.id = 1;
        state.captionStyles.append(pop);
        state.ensureCaptionTrack();
        state.captionTracks[0].style = 1;
        state.showCaptions = true;
        SequenceSet scene;
        scene.root = 1;
        scene.sequences.insert(1, state);
        Compositor compositor;
        const QImage a = Compositor::flatten(compositor.layers(scene, 5, 1.0), QSize(320, 180));
        const QImage b = Compositor::flatten(compositor.layers(scene, 25, 1.0), QSize(320, 180));
        QVERIFY(a != b);
    }

    // Captions keep their word times and placement through save and load,
    // and older files without them read as before.
    void captionAnimationSaves()
    {
        TimelineState state = TimelineState::makeDefault();
        Caption c;
        c.id = 1;
        c.duration = 30;
        c.text = "Hi there";
        c.words = QJsonArray{QJsonObject{{"text", "Hi"}, {"start", 0}, {"end", 10}}};
        c.place = "Top";
        state.captions.append(c);
        CaptionStyle style = captionanim::preset("karaoke");
        style.id = 4;
        style.keywords = {"there"};
        style.autoEmphasis = true;
        state.captionStyles.append(style);
        state.ensureCaptionTrack();
        const TimelineState back = TimelineState::fromJson(state.toJson());
        QCOMPARE(back.captions.first().words, c.words);
        QCOMPARE(back.captions.first().place, QString("Top"));
        QVERIFY(back.findCaptionStyle(4));
        QCOMPARE(*back.findCaptionStyle(4), style);
        // A plain style writes no animation keys.
        QVERIFY(!captionStyleToJson(CaptionStyle()).contains("animation"));
        QJsonObject old = captionStyleToJson(CaptionStyle());
        QCOMPARE(captionStyleFromJson(old).animation, QString("none"));
    }

    // A caption over a face moves up, within the 9x16 safe zone.
    void captionDodgesFaces()
    {
        const QSize vertical(1080, 1920);
        const QRectF safe = captionanim::safeArea(vertical);
        QVERIFY(safe.top() >= 0.1 && safe.bottom() <= 0.75 && safe.right() <= 0.85);
        QCOMPARE(captionanim::safeArea(QSize(1920, 1080)), QRectF(0.05, 0.05, 0.9, 0.9));
        Caption c;
        c.id = 1;
        c.duration = 30;
        c.text = "Look at this";
        const CaptionStyle style = captionanim::preset("pop");
        const QRectF bottom = captionanim::captionBox(c, style, vertical, "Bottom");
        QVERIFY(bottom.bottom() <= safe.bottom() + 0.02);
        QVERIFY(bottom.top() >= safe.top());
        // No face where it sits: it stays.
        QCOMPARE(captionanim::dodge(c, style, vertical, {QRectF(0.3, 0.2, 0.3, 0.15)}), QString());
        // A face behind it: it goes where there is none.
        const QString moved = captionanim::dodge(c, style, vertical, {QRectF(0.25, bottom.top() - 0.05, 0.5, 0.2)});
        QVERIFY(moved == "Top" || moved == "Middle");
        QVERIFY(!captionanim::captionBox(c, style, vertical, moved).intersects(QRectF(0.25, bottom.top() - 0.05, 0.5, 0.2)));
        // With real faces from the photo, filling the frame.
        const QImage crew(QFINDTESTDATA("data/apollo11-crew.jpg"));
        QVERIFY(!crew.isNull());
        const QVector<QRectF> faces = facefind::faces(crew);
        QVERIFY(!faces.isEmpty());
        for (const QString &place : {QString("Bottom"), QString("Top"), QString("Middle")}) {
            const QString chosen = captionanim::dodge(c, style, crew.size(), faces);
            const QRectF box = captionanim::captionBox(c, style, crew.size(), chosen.isEmpty() ? style.position : chosen);
            bool clear = true;
            for (const QRectF &f : faces)
                clear &= !box.intersects(f);
            QVERIFY2(clear || chosen.isEmpty(), qPrintable(place));
        }
    }

    // Animated captions from the transcript, through the agent tool.
    void captionsFromTranscriptTool()
    {
        MediaPool pool;
        Timeline timeline(&pool);
        const QString media = "/nowhere/talk.wav";
        speechTimeline(timeline, media, 300);
        Transcriber transcriber(&timeline);
        Transcriber::Options options;
        options.cache = "none";
        transcriber.setOptions(options);
        QVERIFY(transcriber.replaceTranscript(media, whisperFixture()));
        TranscriptTools tools(&transcriber, &timeline);
        agent::Context context;
        context.timeline = &timeline;
        context.transcriber = &transcriber;
        context.objects = {{"transcriptTools", &tools}};
        const agent::Outcome o = agent::Registry::instance().call(
            context, "captions_animate", {{"preset", "karaoke"}, {"maxWordsPerLine", 4}, {"keywords", QJsonArray{"app"}}});
        QVERIFY2(o.ok, qPrintable(o.error));
        const TimelineState &state = timeline.state();
        QVERIFY(state.captions.size() >= 4);
        QCOMPARE(state.captions.first().text, QString("Let me show you"));
        QVERIFY(!state.captions.first().words.isEmpty());
        const CaptionStyle style = state.captionStyleFor(state.captions.first());
        QCOMPARE(style.animation, QString("karaoke"));
        QCOMPARE(style.keywords, QStringList{"app"});
        QCOMPARE(timeline.undoStack()->count(), 1);
        // Transcript-addressed cut through the tool.
        const qint64 before = state.duration();
        const agent::Outcome cut = agent::Registry::instance().call(context, "transcript_cut", {{"from", 0}, {"to", 5}});
        QVERIFY2(cut.ok, qPrintable(cut.error));
        QVERIFY(timeline.state().duration() < before);
    }

    // The arguments whisper-cli gets: the project's vocabulary as the
    // prompt, --vad with the VAD model beside the speech model, and full
    // JSON for word times. A stand-in script plays whisper-cli and answers
    // with the fixture, so no model runs.
    void whisperCommandLine()
    {
        QTemporaryDir dir;
        const QString argsFile = dir.filePath("args.txt");
        const QString engine = dir.filePath("whisper-cli");
        {
            QFile script(engine);
            QVERIFY(script.open(QIODevice::WriteOnly));
            script.write(QString("#!/bin/sh\n"
                                 "if [ \"$1\" = \"--help\" ]; then echo '  --vad  enable voice activity detection'; exit 0; fi\n"
                                 "printf '%s\\n' \"$@\" > '%1'\n"
                                 "prev=; for a in \"$@\"; do [ \"$prev\" = -of ] && of=\"$a\"; prev=\"$a\"; done\n"
                                 "cp '%2' \"$of.json\"\n")
                             .arg(argsFile, QFINDTESTDATA("data/whisper-cpp-ojf.json"))
                             .toUtf8());
            script.close();
            script.setPermissions(script.permissions() | QFile::ExeOwner);
        }
        for (const QString &name : {"ggml-base.bin", "ggml-silero-v5.1.2.bin"}) {
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        MediaPool pool;
        Timeline timeline(&pool);
        speechTimeline(timeline, m_tone, 600);
        Transcriber transcriber(&timeline);
        Transcriber::Options options;
        options.command = engine;
        options.model = dir.filePath("ggml-base.bin");
        options.cache = "none";
        options.vocabulary = "Kubernetes, Ana";
        options.skipSilence = true;
        transcriber.setOptions(options);
        TranscriptTools tools(&transcriber, &timeline);

        // Transcribe only the selected clip's media.
        timeline.selectIds({timeline.state().clips.first().id});
        QSignalSpy done(&transcriber, &Transcriber::transcribed);
        QCOMPARE(tools.transcribeScope("selection"), 1);
        QVERIFY(done.wait(30000));

        QFile file(argsFile);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QStringList args = QString::fromUtf8(file.readAll()).split('\n');
        QVERIFY(args.contains("-ojf"));
        const int prompt = args.indexOf("--prompt");
        QVERIFY(prompt >= 0);
        QVERIFY(args[prompt + 1].startsWith("Kubernetes, Ana"));
        const int vad = args.indexOf("--vad");
        QVERIFY(vad >= 0);
        QCOMPARE(args[vad + 1], QString("-vm"));
        QVERIFY(args[vad + 2].endsWith("ggml-silero-v5.1.2.bin"));

        // The words came back with their confidence.
        const QVariantList unsure = tools.lowConfidence();
        QCOMPARE(unsure.size(), 1);
        QCOMPARE(unsure.first().toMap().value("text").toString().trimmed(), QString("Kubernetes,"));
        // Already transcribed: nothing new to do.
        QCOMPARE(tools.transcribeScope("selection"), 0);
    }

    void screenRecorderCommandLines()
    {
        Recorder::Options options;
        options.microphone = true;
        options.systemAudio = true;
        options.webcam = true;
        const Recorder::Files files = Recorder::segmentFiles(options, "/tmp/rec", 2);
        QCOMPARE(files.screen, QString("/tmp/rec-screen-2.mp4"));
        QCOMPARE(files.all().size(), 4);
        const QString gst = Recorder::gstArguments(options, 42, files).join(' ');
        QVERIFY2(gst.contains("pipewiresrc fd=3 path=42"), qPrintable(gst));
        QVERIFY(gst.contains("v4l2src device=/dev/video0") && gst.contains("pulsesrc device=@DEFAULT_MONITOR@"));
        QVERIFY(gst.startsWith("-e -q matroskamux"));
        // The screen first and the webcam second, as ffmpeg maps them.
        QVERIFY(gst.indexOf("pipewiresrc") < gst.indexOf("v4l2src"));
        const QStringList ffmpeg = Recorder::ffmpegArguments(options, files);
        QCOMPARE(ffmpeg.at(ffmpeg.indexOf("0:v:0") + 13), files.screen);
        QVERIFY(ffmpeg.contains("0:v:1") && ffmpeg.contains("0:a:1"));
        // Without a microphone, system audio is the first audio track.
        options.microphone = false;
        const QStringList noMic = Recorder::ffmpegArguments(options, Recorder::segmentFiles(options, "/tmp/rec", 0));
        QVERIFY(noMic.contains("0:a:0") && !noMic.contains("0:a:1"));
        QCOMPARE(Recorder::keyName(31), QString("S"));
        QCOMPARE(Recorder::keyName(28), QString("Enter"));
        QCOMPARE(Recorder::keyName(59), QString("F1"));
        QVERIFY(Recorder::keyName(29).isEmpty()); // Ctrl alone
    }

    void screenRecorderRecordsAndPlaces()
    {
        if (m_colors.isEmpty() || QStandardPaths::findExecutable("gst-launch-1.0").isEmpty())
            QSKIP("needs ffmpeg and GStreamer");
        QTemporaryDir folder;
        MediaPool pool;
        Timeline timeline(&pool);
        Recorder recorder(&timeline, &pool);
        QSignalSpy finished(&recorder, &Recorder::finished);
        QSignalSpy failed(&recorder, &Recorder::failed);
        QVERIFY(recorder.start({{"testSource", true}, {"countdown", 0}, {"microphone", true}, {"systemAudio", true},
                                {"webcam", true}, {"sidecar", false}, {"folder", folder.path()}}));
        QTRY_COMPARE_WITH_TIMEOUT(recorder.state(), QString("recording"), 20000);
        QTest::qWait(1500);
        recorder.pause();
        QTRY_COMPARE_WITH_TIMEOUT(recorder.state(), QString("paused"), 15000);
        const double first = recorder.elapsed();
        QVERIFY2(first > 1.2 && first < 2.5, qPrintable(QString::number(first)));
        recorder.resume();
        QCOMPARE(recorder.state(), QString("recording"));
        QTest::qWait(1200);
        recorder.stop();
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1 || failed.count() > 0, 30000);
        QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().first().toString()));
        QCOMPARE(recorder.state(), QString("idle"));
        // Both segments joined, every source in a file of its own.
        const QString screen = finished.first().at(1).toString();
        QVERIFY(QFileInfo::exists(screen));
        const double seconds = MediaInfo::probe(screen).durationUs / 1e6;
        QVERIFY2(seconds > 1.8 && seconds < 4.0, qPrintable(QString::number(seconds)));
        QCOMPARE(QDir(folder.path()).entryList(QDir::Files).size(), 4);
        // And on a new sequence: screen on V1 with its canvas, webcam on V2
        // as a bubble, the microphone and system audio on A1 and A2.
        QCOMPARE(timeline.activeSequence(), finished.first().at(0).toInt());
        const TimelineState &state = timeline.state();
        QCOMPARE(state.width, 640);
        auto on = [&](int track) { return std::find_if(state.clips.begin(), state.clips.end(), [&](const Clip &c) { return c.track == track; }); };
        QVERIFY(on(0) != state.clips.end() && on(0)->effect("screenCanvas"));
        QVERIFY(on(1) != state.clips.end() && on(1)->effect("webcamBubble"));
        QVERIFY(on(3) != state.clips.end() && !on(3)->video);
        QVERIFY(on(4) != state.clips.end() && !on(4)->video);
    }

    void screenRecorderPlacesSidecarZooms()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A recording with a sidecar lands with its cursor redrawn, its keys
        // shown and zooms where it was clicked.
        QTemporaryDir folder;
        const QString screen = folder.filePath("rec-screen.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "testsrc2=s=320x240:r=30:d=6", "-c:v", "libx264", "-pix_fmt", "yuv420p", screen}));
        screenfx::Sidecar data;
        data.width = 320;
        data.height = 240;
        data.moves.append({0, 10, 10, 0, {}});
        data.moves.append({2, 200, 100, 1, {}});
        data.keys.append({2.2, 0, 0, 3, "Ctrl+C"});
        QVERIFY(screenfx::writeSidecar(screen, data));
        MediaPool pool;
        Timeline timeline(&pool);
        Recorder::Files files;
        files.screen = screen;
        QVERIFY(Recorder::place(&timeline, &pool, files, "Recording") > 0);
        const Clip &clip = timeline.state().clips.first();
        QVERIFY(clip.effect("cursorFx") && clip.effect("keystrokes") && clip.effect("screenCanvas"));
        const QVector<screenfx::ZoomBlock> blocks = screenfx::zoomBlocks(*clip.effect("smartZoom"));
        QCOMPARE(blocks.size(), 1);
        QVERIFY(std::abs(blocks[0].x - 200.0 / 320) < 1e-6);
    }

    void slipAndSlideCursors()
    {
        // Slip and Slide get their own drawn cursors, not the system resize
        // arrow, and each one differs from the others.
        TrimCursors cursors;
        QHash<QString, QImage> drawn;
        for (const QString kind : {"trim", "ripple", "roll", "slip", "slide"}) {
            QQuickItem item;
            cursors.apply(&item, kind, false);
            QCOMPARE(item.cursor().shape(), Qt::BitmapCursor);
            const QPixmap pixmap = item.cursor().pixmap();
            QVERIFY(!pixmap.isNull());
            // HiDPI: drawn at the screen's ratio, 24 logical pixels across.
            QCOMPARE(pixmap.deviceIndependentSize().toSize(), QSize(24, 24));
            QCOMPARE(item.cursor().hotSpot(), QPoint(12, 12));
            drawn.insert(kind, pixmap.toImage());
        }
        for (const QString kind : {"slip", "slide"})
            for (auto it = drawn.cbegin(); it != drawn.cend(); ++it)
                if (it.key() != kind)
                    QVERIFY2(drawn[kind] != it.value(), qPrintable(kind + " looks like " + it.key()));
    }

private:
    static void write(const QString &path, const QByteArray &contents)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }
};

QTEST_MAIN(A1EditTests)
#include "a1edit_tests.moc"
