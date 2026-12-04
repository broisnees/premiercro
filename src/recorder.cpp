#include "recorder.h"

#include "effects.h"
#include "mediainfo.h"
#include "mediapool.h"
#include "timeline.h"
#include "timelinestate.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTemporaryFile>

#ifdef A1EDIT_PORTAL
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#endif

#ifdef Q_OS_UNIX
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#endif
#ifdef Q_OS_LINUX
#include <linux/input.h>
#endif

namespace {

#ifdef A1EDIT_PORTAL
// One portal request: the reply comes as a Response signal on the
// request's own object, which this catches and hands on.
class PortalRequest : public QObject {
    Q_OBJECT
public:
    PortalRequest(const QString &handle, std::function<void(uint, const QVariantMap &)> done, QObject *parent)
        : QObject(parent), m_handle(handle), m_done(std::move(done))
    {
        QDBusConnection::sessionBus().connect("org.freedesktop.portal.Desktop", handle, "org.freedesktop.portal.Request",
                                              "Response", this, SLOT(onResponse(uint, QVariantMap)));
    }
    ~PortalRequest() override
    {
        QDBusConnection::sessionBus().disconnect("org.freedesktop.portal.Desktop", m_handle, "org.freedesktop.portal.Request",
                                                 "Response", this, SLOT(onResponse(uint, QVariantMap)));
    }
public slots:
    void onResponse(uint response, const QVariantMap &results)
    {
        auto done = m_done;
        deleteLater();
        if (done)
            done(response, results);
    }
private:
    QString m_handle;
    std::function<void(uint, const QVariantMap &)> m_done;
};
#endif

QString pulseMonitor() { return QStringLiteral("@DEFAULT_MONITOR@"); }

}

QStringList Recorder::Files::all() const
{
    QStringList list;
    for (const QString &f : {screen, webcam, microphone, system})
        if (!f.isEmpty())
            list.append(f);
    return list;
}

Recorder::Recorder(Timeline *timeline, MediaPool *pool, QObject *parent)
    : QObject(parent), m_timeline(timeline), m_pool(pool)
{
    m_countdownTimer.setInterval(1000);
    connect(&m_countdownTimer, &QTimer::timeout, this, [this] {
        if (--m_countdown > 0) {
            emit tick();
            return;
        }
        m_countdownTimer.stop();
        emit tick();
        startSegment();
    });
    m_tickTimer.setInterval(200);
    connect(&m_tickTimer, &QTimer::timeout, this, &Recorder::tick);
    m_cursorTimer.setInterval(16);
    connect(&m_cursorTimer, &QTimer::timeout, this, &Recorder::pollCursor);
}

Recorder::~Recorder()
{
    cancel();
    if (m_warm && m_warm->state() != QProcess::NotRunning) {
        m_warm->kill();
        m_warm->waitForFinished(1000);
    }
}

bool Recorder::available() const
{
#ifdef A1EDIT_PORTAL
    return !QStandardPaths::findExecutable("gst-launch-1.0").isEmpty() && !QStandardPaths::findExecutable("ffmpeg").isEmpty();
#else
    return false;
#endif
}

bool Recorder::inputEvents() const
{
#ifdef Q_OS_LINUX
    for (const QFileInfo &info : QDir("/dev/input").entryInfoList({"event*"}, QDir::System))
        if (::access(info.filePath().toLocal8Bit().constData(), R_OK) == 0)
            return true;
#endif
    return false;
}

bool Recorder::webcamPresent() const { return QFileInfo::exists(m_options.webcamDevice); }

double Recorder::elapsed() const { return recordingSeconds(); }

double Recorder::recordingSeconds() const
{
    return m_doneSeconds + (m_state == "recording" && m_segmentClock.isValid() ? m_segmentClock.elapsed() / 1000.0 : 0);
}

void Recorder::setState(const QString &state)
{
    if (state == m_state)
        return;
    m_state = state;
    emit stateChanged();
}

void Recorder::fail(const QString &message)
{
    m_error = message;
    cancel();
    emit failed(message);
}

// ---- Command lines --------------------------------------------------------------

Recorder::Files Recorder::segmentFiles(const Options &options, const QString &base, int segment)
{
    const QString suffix = segment >= 0 ? QString("-%1").arg(segment) : QString();
    Files files;
    files.screen = base + "-screen" + suffix + ".mp4";
    if (options.webcam)
        files.webcam = base + "-webcam" + suffix + ".mp4";
    if (options.microphone)
        files.microphone = base + "-mic" + suffix + ".m4a";
    if (options.systemAudio)
        files.system = base + "-system" + suffix + ".m4a";
    return files;
}

QStringList Recorder::gstArguments(const Options &o, unsigned node, const Files &files)
{
    // One Matroska stream on stdout: raw video, so nothing is lost before
    // ffmpeg encodes it, and every source on the pipeline's one clock.
    const QString rate = QString("framerate=%1/1").arg(qMax(1, o.fps));
    const QString video = " ! videoconvert ! videorate ! video/x-raw,format=I420," + rate
                          + " ! queue max-size-time=3000000000 max-size-buffers=0 max-size-bytes=0 ! mux.";
    const QString audio = " ! audioconvert ! audioresample ! audio/x-raw,rate=48000,channels=2 ! queue max-size-time=3000000000 ! mux.";
    QString line = "matroskamux name=mux streamable=true ! fdsink fd=1 ";
    line += o.testSource ? "videotestsrc is-live=true pattern=ball ! video/x-raw,width=640,height=360"
                         : QString("pipewiresrc fd=3 path=%1 do-timestamp=true keepalive-time=1000 always-copy=true").arg(node);
    line += video;
    if (!files.webcam.isEmpty())
        line += (o.testSource ? QString(" videotestsrc is-live=true pattern=smpte ! video/x-raw,width=320,height=240")
                              : QString(" v4l2src device=%1").arg(o.webcamDevice)) + video;
    if (!files.microphone.isEmpty())
        line += (o.testSource ? QString(" audiotestsrc is-live=true freq=440") : QString(" pulsesrc")) + audio;
    if (!files.system.isEmpty())
        line += (o.testSource ? QString(" audiotestsrc is-live=true freq=660") : QString(" pulsesrc device=") + pulseMonitor()) + audio;
    return QStringList{"-e", "-q"} + QProcess::splitCommand(line);
}

QStringList Recorder::ffmpegArguments(const Options &o, const Files &files)
{
    Q_UNUSED(o);
    QStringList args{"-y", "-hide_banner", "-loglevel", "error", "-f", "matroska", "-i", "pipe:0"};
    // H.264 wants even sizes; a window can be any size.
    const QStringList video{"-vf", "scale=trunc(iw/2)*2:trunc(ih/2)*2", "-c:v", "libx264", "-preset", "veryfast", "-crf", "18",
                            "-pix_fmt", "yuv420p", "-movflags", "+faststart"};
    const QStringList audio{"-c:a", "aac", "-b:a", "192k"};
    args << "-map" << "0:v:0" << video << files.screen;
    if (!files.webcam.isEmpty())
        args << "-map" << "0:v:1" << video << files.webcam;
    int a = 0;
    if (!files.microphone.isEmpty())
        args << "-map" << QString("0:a:%1").arg(a++) << audio << files.microphone;
    if (!files.system.isEmpty())
        args << "-map" << QString("0:a:%1").arg(a++) << audio << files.system;
    return args;
}

QString Recorder::keyName(int code)
{
    static const QHash<int, QString> names = [] {
        QHash<int, QString> n;
        const char *row1 = "QWERTYUIOP", *row2 = "ASDFGHJKL", *row3 = "ZXCVBNM";
        for (int i = 0; row1[i]; ++i)
            n.insert(16 + i, QString(QChar(row1[i])));
        for (int i = 0; row2[i]; ++i)
            n.insert(30 + i, QString(QChar(row2[i])));
        for (int i = 0; row3[i]; ++i)
            n.insert(44 + i, QString(QChar(row3[i])));
        for (int i = 1; i <= 9; ++i)
            n.insert(1 + i, QString::number(i));
        n.insert(11, "0");
        for (int i = 0; i < 10; ++i)
            n.insert(59 + i, QString("F%1").arg(i + 1));
        n.insert(87, "F11");
        n.insert(88, "F12");
        const QList<QPair<int, QString>> named{{1, "Esc"}, {12, "-"}, {13, "="}, {14, "Backspace"}, {15, "Tab"}, {26, "["}, {27, "]"},
                                               {28, "Enter"}, {39, ";"}, {40, "'"}, {41, "`"}, {43, "\\"}, {51, ","}, {52, "."},
                                               {53, "/"}, {57, "Space"}, {102, "Home"}, {103, "Up"}, {104, "Page Up"}, {105, "Left"},
                                               {106, "Right"}, {107, "End"}, {108, "Down"}, {109, "Page Down"}, {110, "Insert"},
                                               {111, "Delete"}, {96, "Enter"}};
        for (const auto &p : named)
            n.insert(p.first, p.second);
        return n;
    }();
    return names.value(code);
}

bool Recorder::join(const QStringList &segments, const QString &out)
{
    if (segments.isEmpty())
        return false;
    QFile::remove(out);
    if (segments.size() == 1)
        return QFile::rename(segments.first(), out);
    QTemporaryFile list(QDir::tempPath() + "/a1edit-join-XXXXXX.txt");
    if (!list.open())
        return false;
    for (const QString &s : segments)
        list.write(QString("file '%1'\n").arg(QString(s).replace("'", "'\\''")).toUtf8());
    list.flush();
    QProcess ffmpeg;
    ffmpeg.start("ffmpeg", {"-y", "-hide_banner", "-loglevel", "error", "-f", "concat", "-safe", "0", "-i", list.fileName(), "-c", "copy", out});
    if (!ffmpeg.waitForFinished(10 * 60 * 1000) || ffmpeg.exitCode() != 0)
        return false;
    for (const QString &s : segments)
        QFile::remove(s);
    return true;
}

// ---- Start, pause, stop ------------------------------------------------------------

bool Recorder::start(const QVariantMap &map)
{
    if (m_state != "idle")
        return false;
    Options o;
    o.microphone = map.value("microphone", o.microphone).toBool();
    o.systemAudio = map.value("systemAudio", o.systemAudio).toBool();
    o.webcam = map.value("webcam", o.webcam).toBool();
    o.sidecar = map.value("sidecar", o.sidecar).toBool();
    o.hideCursor = map.value("hideCursor", o.hideCursor).toBool() && o.sidecar;
    o.countdown = qBound(0, map.value("countdown", o.countdown).toInt(), 10);
    o.testSource = map.value("testSource", false).toBool();
    o.folder = map.value("folder").toString();
    if (o.folder.isEmpty()) {
        const QString movies = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
        o.folder = (movies.isEmpty() ? QDir::homePath() : movies) + "/A1Edit Recordings";
    }
    if (!QDir().mkpath(o.folder)) {
        fail(tr("Can't write recordings to %1").arg(o.folder));
        return false;
    }
    m_options = o;
    m_error.clear();
    m_segments.clear();
    m_doneSeconds = 0;
    m_sidecar = {};
    m_streamRect = {};
    m_base = o.folder + "/" + tr("Recording %1").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd 'at' HH.mm.ss"));
    if (o.testSource) {
        m_streamRect = QRectF(0, 0, 640, 360);
        prepare();
        beginCountdown();
        return true;
    }
    if (!available()) {
        fail(tr("Recording needs GStreamer (gst-launch-1.0) and ffmpeg"));
        return false;
    }
    openPortal();
    return true;
}

void Recorder::prepare()
{
    if (m_warm || QStandardPaths::findExecutable("gst-inspect-1.0").isEmpty())
        return;
    m_warm = new QProcess(this);
    m_warm->setProcessChannelMode(QProcess::MergedChannels);
    m_warm->start("gst-inspect-1.0", {"matroskamux"});
}

void Recorder::beginCountdown()
{
    if (m_warm && m_warm->state() != QProcess::NotRunning && m_state != "countdown") {
        m_countdown = qMax(1, m_options.countdown);
        setState("countdown");
        emit tick();
        connect(m_warm, &QProcess::finished, this, [this] {
            if (m_state == "countdown")
                beginCountdown();
        });
        return;
    }
    m_countdown = m_options.countdown;
    if (m_countdown <= 0) {
        startSegment();
        return;
    }
    setState("countdown");
    emit tick();
    m_countdownTimer.start();
}

void Recorder::startSegment()
{
    const Files files = segmentFiles(m_options, m_base, m_segments.size());
    auto *gst = new QProcess(this);
    auto *ffmpeg = new QProcess(this);
    gst->setStandardOutputProcess(ffmpeg);
    gst->setProcessChannelMode(QProcess::SeparateChannels);
#ifdef Q_OS_UNIX
    // The PipeWire remote goes to the child as fd 3, where pipewiresrc
    // looks for it.
    if (m_fd >= 0) {
        const int fd = m_fd;
        gst->setChildProcessModifier([fd] {
            if (fd == 3)
                ::fcntl(3, F_SETFD, 0);
            else
                ::dup2(fd, 3);
        });
    }
#endif
    connect(gst, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        if (m_state == "recording")
            fail(tr("The screen capture stopped: %1").arg(m_gst ? m_gst->errorString() : QString()));
    });
    connect(gst, &QProcess::finished, this, [this, gst](int code) {
        // Ending on its own while recording (the portal stream closed, a
        // device went away): keep what was recorded.
        if (m_state == "recording" && gst == m_gst) {
            if (code != 0)
                m_error = QString::fromLocal8Bit(gst->readAllStandardError()).trimmed();
            stop();
        }
    });
    m_gst = gst;
    m_ffmpeg = ffmpeg;
    ffmpeg->start("ffmpeg", ffmpegArguments(m_options, files));
    gst->start("gst-launch-1.0", gstArguments(m_options, m_node, files));
    m_segments.append(files);
    m_segmentClock.start();
    setState("recording");
    m_tickTimer.start();
    if (m_options.sidecar) {
        m_cursorTimer.start();
        startInput();
    }
}

void Recorder::endSegment(const std::function<void()> &then)
{
    m_cursorTimer.stop();
    stopInput();
    m_doneSeconds += m_segmentClock.isValid() ? m_segmentClock.elapsed() / 1000.0 : 0;
    m_segmentClock.invalidate();
    QPointer<QProcess> gst = m_gst, ffmpeg = m_ffmpeg;
    m_gst = nullptr;
    m_ffmpeg = nullptr;
    if (!gst) {
        then();
        return;
    }
    // Ends the stream cleanly (gst-launch -e sends EOS on SIGINT), so the
    // last frames reach ffmpeg and both files are finished.
    auto done = [gst, ffmpeg, then] {
        if (ffmpeg && ffmpeg->state() != QProcess::NotRunning) {
            QObject::connect(ffmpeg, &QProcess::finished, ffmpeg, [ffmpeg, gst, then] {
                then();
                ffmpeg->deleteLater();
                if (gst)
                    gst->deleteLater();
            });
            return;
        }
        then();
        if (ffmpeg)
            ffmpeg->deleteLater();
        if (gst)
            gst->deleteLater();
    };
    gst->disconnect(this);
    if (gst->state() == QProcess::NotRunning) {
        done();
        return;
    }
    connect(gst, &QProcess::finished, this, [done] { done(); });
#ifdef Q_OS_UNIX
    // Never pid 0: that would signal this whole process group, the editor
    // included.
    if (const qint64 pid = gst->processId(); pid > 0)
        ::kill(pid_t(pid), SIGINT);
    else
        gst->terminate();
#else
    gst->terminate();
#endif
    // A pipeline that won't stop in time is ended.
    QTimer::singleShot(8000, gst, [gst] {
        if (gst && gst->state() != QProcess::NotRunning)
            gst->kill();
    });
}

void Recorder::pause()
{
    if (m_state != "recording")
        return;
    setState("finishing");
    endSegment([this] {
        setState("paused");
        emit tick();
    });
}

void Recorder::resume()
{
    if (m_state != "paused")
        return;
#ifdef Q_OS_UNIX
    if (m_fd >= 0) {
        // pipewiresrc closed its connection with the last segment: ask for
        // a fresh one on the same session.
        ::close(m_fd);
        m_fd = -1;
    }
#endif
    if (m_options.testSource || m_session.isEmpty()) {
        startSegment();
        return;
    }
    setState("finishing");
    openRemote();
}

void Recorder::stop()
{
    if (m_state == "countdown") {
        m_countdownTimer.stop();
        cancel();
        return;
    }
    if (m_state != "recording" && m_state != "paused")
        return;
    setState("finishing");
    endSegment([this] { finish(); });
}

void Recorder::cancel()
{
    m_countdownTimer.stop();
    m_tickTimer.stop();
    m_cursorTimer.stop();
    stopInput();
    for (QProcess *p : {m_gst.data(), m_ffmpeg.data()})
        if (p) {
            p->disconnect(this);
            p->kill();
            p->waitForFinished(2000);
            p->deleteLater();
        }
    m_gst = nullptr;
    m_ffmpeg = nullptr;
#ifdef A1EDIT_PORTAL
    if (!m_session.isEmpty()) {
        QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", m_session,
                                                                               "org.freedesktop.portal.Session", "Close"));
        m_session.clear();
    }
#endif
#ifdef Q_OS_UNIX
    if (m_fd >= 0)
        ::close(m_fd);
#endif
    m_fd = -1;
    if (m_hypr) {
        m_hypr->deleteLater();
        m_hypr = nullptr;
    }
    setState("idle");
}

void Recorder::finish()
{
    m_tickTimer.stop();
    // Join each source's segments into one file.
    const Files final = segmentFiles(m_options, m_base, -1);
    auto collect = [&](QString Files::*member) {
        QStringList list;
        // A segment stopped before anything reached it is left out.
        for (const Files &f : m_segments)
            if (!(f.*member).isEmpty() && QFileInfo(f.*member).size() > 0 && MediaInfo::probe(f.*member).durationUs > 0)
                list.append(f.*member);
        return list;
    };
    Files joined;
    if (join(collect(&Files::screen), final.screen))
        joined.screen = final.screen;
    if (!final.webcam.isEmpty() && join(collect(&Files::webcam), final.webcam))
        joined.webcam = final.webcam;
    if (!final.microphone.isEmpty() && join(collect(&Files::microphone), final.microphone))
        joined.microphone = final.microphone;
    if (!final.system.isEmpty() && join(collect(&Files::system), final.system))
        joined.system = final.system;
    if (joined.screen.isEmpty()) {
        const QString error = m_error;
        cancel();
        m_error = error.isEmpty() ? tr("Nothing was recorded") : error;
        emit stateChanged();
        emit failed(m_error);
        return;
    }
    if (m_options.sidecar && !m_sidecar.moves.isEmpty()) {
        m_sidecar.width = m_streamRect.width();
        m_sidecar.height = m_streamRect.height();
        screenfx::writeSidecar(joined.screen, m_sidecar);
    }
    cancel();
    const int sequence = place(m_timeline, m_pool, joined, QFileInfo(m_base).fileName());
    emit finished(sequence, joined.screen);
}

int Recorder::place(Timeline *timeline, MediaPool *pool, const Files &files, const QString &name)
{
    if (!timeline || !pool || files.screen.isEmpty())
        return 0;
    for (const QString &f : files.all())
        pool->addNow(f);
    const MediaInfo info = MediaInfo::probe(files.screen);
    if (info.width <= 0 || info.height <= 0)
        return 0;
    const double fps = info.fps() > 1 ? info.fps() : 30;
    const int sequence = timeline->newSequence(name, info.width, info.height, int(std::lround(fps * 1000)), 1000, 3, 3);
    const QVariantList screen = timeline->placeMedia(files.screen, 0, 0, false, -1, -1, 0, 1);
    const int screenId = screen.isEmpty() ? 0 : screen.first().toInt();
    if (!files.webcam.isEmpty()) {
        const QVariantList cam = timeline->placeMedia(files.webcam, 0, 1, false, -1, -1, 0, 1);
        if (!cam.isEmpty())
            timeline->addEffect({cam.first()}, "webcamBubble");
    }
    // Audio tracks come after the three video ones.
    if (!files.microphone.isEmpty())
        timeline->placeMedia(files.microphone, 0, 3, false, -1, -1, 0, 2);
    if (!files.system.isEmpty())
        timeline->placeMedia(files.system, 0, 4, false, -1, -1, 0, 2);
    if (screenId) {
        const screenfx::Sidecar &data = screenfx::sidecar(files.screen);
        timeline->editWith(QObject::tr("Screen Recording Look"), [&](TimelineState &state) {
            Clip *clip = state.find(screenId);
            if (!clip)
                return;
            state.addEffect(screenId, "screenCanvas");
            if (!data.valid())
                return;
            state.addEffect(screenId, "cursorFx");
            if (!data.keys.isEmpty())
                state.addEffect(screenId, "keystrokes");
            const QVector<screenfx::ZoomBlock> blocks = screenfx::autoZoomFromEvents(data, state.fps(), 2);
            if (!blocks.isEmpty() && state.addEffect(screenId, "smartZoom"))
                screenfx::setZoomBlocks(*state.find(screenId)->effect("smartZoom"), blocks);
        });
    }
    return sequence;
}

// ---- The portal ----------------------------------------------------------------------

void Recorder::portalCall(const QString &method, const QVariantList &arguments, const std::function<void(const QVariantMap &)> &next)
{
#ifdef A1EDIT_PORTAL
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString token = QString("a1rec%1_%2").arg(++m_requests).arg(QRandomGenerator::global()->generate());
    QString sender = bus.baseService().mid(1);
    sender.replace('.', '_');
    const QString handle = QString("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    QPointer<Recorder> self(this);
    new PortalRequest(handle, [self, next, method](uint response, const QVariantMap &results) {
        if (!self || self->m_state == "idle")
            return;
        if (response == 1) {
            self->cancel(); // the picker was closed
            return;
        }
        if (response != 0) {
            self->fail(tr("The screen sharing request failed (%1)").arg(method));
            return;
        }
        next(results);
    }, this);
    QVariantList args = arguments;
    QVariantMap options = args.takeLast().toMap();
    options.insert("handle_token", token);
    args.append(options);
    QDBusMessage message = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                          "org.freedesktop.portal.ScreenCast", method);
    message.setArguments(args);
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message, 10 * 60 * 1000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, method] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        if (reply.isError())
            fail(tr("Screen recording isn't available here (%1: %2)").arg(method, reply.error().message()));
    });
#else
    Q_UNUSED(method);
    Q_UNUSED(arguments);
    Q_UNUSED(next);
    fail(tr("Screen recording isn't available on this system yet"));
#endif
}

void Recorder::openPortal()
{
#ifdef A1EDIT_PORTAL
    if (!QDBusConnection::sessionBus().isConnected()) {
        fail(tr("No D-Bus session, so no screen recording"));
        return;
    }
    setState("selecting");
    const QString sessionToken = QString("a1session%1").arg(QRandomGenerator::global()->generate());
    portalCall("CreateSession", {QVariantMap{{"session_handle_token", sessionToken}}}, [this](const QVariantMap &results) {
        m_session = results.value("session_handle").toString();
        // Monitors and windows (the portal's picker may offer an area too);
        // the cursor hidden when the sidecar will redraw it.
        const uint cursor = m_options.hideCursor ? 1u : 2u;
        portalCall("SelectSources", {QVariant::fromValue(QDBusObjectPath(m_session)),
                                     QVariantMap{{"types", 1u | 2u}, {"multiple", false}, {"cursor_mode", cursor}}},
                   [this](const QVariantMap &) {
            portalCall("Start", {QVariant::fromValue(QDBusObjectPath(m_session)), QString(), QVariantMap{}}, [this](const QVariantMap &results) {
                // streams: a(ua{sv}), the node and its position and size.
                const QDBusArgument streams = results.value("streams").value<QDBusArgument>();
                streams.beginArray();
                while (!streams.atEnd()) {
                    uint node = 0;
                    QVariantMap properties;
                    streams.beginStructure();
                    streams >> node >> properties;
                    streams.endStructure();
                    if (!m_node) {
                        m_node = node;
                        int x = 0, y = 0, w = 0, h = 0;
                        if (properties.contains("position")) {
                            const QDBusArgument p = properties.value("position").value<QDBusArgument>();
                            p.beginStructure();
                            p >> x >> y;
                            p.endStructure();
                        }
                        if (properties.contains("size")) {
                            const QDBusArgument s = properties.value("size").value<QDBusArgument>();
                            s.beginStructure();
                            s >> w >> h;
                            s.endStructure();
                        }
                        // A window has no position: its cursor can't be placed.
                        if (w > 0 && h > 0 && properties.contains("position"))
                            m_streamRect = QRectF(x, y, w, h);
                    }
                }
                streams.endArray();
                if (!m_node) {
                    fail(tr("Nothing was picked to record"));
                    return;
                }
                openRemote();
            });
        });
    });
#endif
}

void Recorder::openRemote()
{
#ifdef A1EDIT_PORTAL
    QDBusMessage message = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                          "org.freedesktop.portal.ScreenCast", "OpenPipeWireRemote");
    message << QVariant::fromValue(QDBusObjectPath(m_session)) << QVariantMap{};
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusUnixFileDescriptor> reply = *watcher;
        if (reply.isError() || !reply.value().isValid()) {
            fail(tr("Couldn't open the screen stream: %1").arg(reply.error().message()));
            return;
        }
#ifdef Q_OS_UNIX
        m_fd = ::dup(reply.value().fileDescriptor());
#endif
        if (m_state == "finishing")
            startSegment(); // resuming
        else
            beginCountdown();
    });
#endif
}

// ---- The sidecar ---------------------------------------------------------------------

void Recorder::pollCursor()
{
    // Wayland keeps the pointer to itself; Hyprland tells it over its
    // socket, in the same logical pixels the portal gave the monitor in.
    if (m_streamRect.isEmpty())
        return;
    const QString signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (signature.isEmpty())
        return;
    if (!m_hypr) {
        m_hypr = new QLocalSocket(this);
        connect(m_hypr, &QLocalSocket::readyRead, this, [this] {
            const QJsonObject o = QJsonDocument::fromJson(m_hypr->readAll()).object();
            if (!o.contains("x"))
                return;
            const QPointF p(o.value("x").toDouble() - m_streamRect.x(), o.value("y").toDouble() - m_streamRect.y());
            if (p == m_cursor && !m_sidecar.moves.isEmpty())
                return;
            m_cursor = p;
            if (p.x() < 0 || p.y() < 0 || p.x() > m_streamRect.width() || p.y() > m_streamRect.height())
                return;
            m_sidecar.moves.append({recordingSeconds(), p.x(), p.y(), 0, {}});
        });
        connect(m_hypr, &QLocalSocket::disconnected, this, [this] {
            if (m_hypr)
                m_hypr->deleteLater();
            m_hypr = nullptr;
        });
    }
    if (m_hypr->state() == QLocalSocket::UnconnectedState) {
        // Hyprland answers one request per connection.
        const QString dir = qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" + signature;
        m_hypr->connectToServer(dir + "/.socket.sock");
        if (m_hypr->waitForConnected(50))
            m_hypr->write("j/cursorpos");
    }
}

void Recorder::startInput()
{
#ifdef Q_OS_LINUX
    // Clicks and keys come from the input devices themselves, when this
    // user may read them (the input group); otherwise only the path.
    for (const QFileInfo &info : QDir("/dev/input").entryInfoList({"event*"}, QDir::System)) {
        const int fd = ::open(info.filePath().toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        auto *notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
        connect(notifier, &QSocketNotifier::activated, this, [this, fd] { readInput(fd); });
        m_inputs.append(notifier);
    }
#endif
}

void Recorder::stopInput()
{
    for (QSocketNotifier *n : std::as_const(m_inputs)) {
#ifdef Q_OS_UNIX
        ::close(int(n->socket()));
#endif
        n->deleteLater();
    }
    m_inputs.clear();
    m_modifiers = 0;
}

void Recorder::readInput(int fd)
{
#ifdef Q_OS_LINUX
    input_event events[64];
    for (;;) {
        const ssize_t got = ::read(fd, events, sizeof(events));
        if (got <= 0)
            return;
        for (size_t i = 0; i < size_t(got) / sizeof(input_event); ++i) {
            const input_event &e = events[i];
            if (e.type != EV_KEY)
                continue;
            const double t = recordingSeconds();
            if (e.code == BTN_LEFT || e.code == BTN_RIGHT || e.code == BTN_MIDDLE) {
                if (e.value == 2 || m_cursor.x() < 0)
                    continue;
                m_sidecar.moves.append({t, m_cursor.x(), m_cursor.y(), e.value == 1 ? 1 : 2, {}});
                continue;
            }
            unsigned bit = 0;
            switch (e.code) {
            case KEY_LEFTCTRL: case KEY_RIGHTCTRL: bit = 1; break;
            case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT: bit = 2; break;
            case KEY_LEFTALT: case KEY_RIGHTALT: bit = 4; break;
            case KEY_LEFTMETA: case KEY_RIGHTMETA: bit = 8; break;
            default: break;
            }
            if (bit) {
                m_modifiers = e.value ? (m_modifiers | bit) : (m_modifiers & ~bit);
                continue;
            }
            if (e.value != 1)
                continue;
            const QString name = keyName(e.code);
            if (name.isEmpty())
                continue;
            QString combo;
            if (m_modifiers & 1) combo += "Ctrl+";
            if (m_modifiers & 4) combo += "Alt+";
            if (m_modifiers & 2) combo += "Shift+";
            if (m_modifiers & 8) combo += "Super+";
            m_sidecar.keys.append({t, 0, 0, 3, combo + name});
        }
    }
#else
    Q_UNUSED(fd);
#endif
}

#include "recorder.moc"
