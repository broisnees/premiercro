// a1edit: a non-linear video editor in the shape of Premiere Pro.

#include "keyedlistmodel.h"
#include "audioautotag.h"
#include "apppaths.h"
#include "audiopreview.h"
#include "audiodecoder.h"
#include "cli.h"
#include "conform.h"
#include "exporter.h"
#include "sequencesettings.h"
#include "focusguard.h"
#include "gesturewatch.h"
#include "gpuguard.h"
#include "fx_reframe.h"
#include "bgremove.h"
#include "imageedit.h"
#include "formattemplates.h"
#include "watchfolders.h"
#include "colorlut.h"
#include "ingest.h"
#include "mediameta.h"
#include "transcriber.h"
#include "agentbridge.h"
#include "transcriptedit.h"

#include <QThreadPool>
#include <QMediaDevices>
#include <QThread>
#include <private/qplatformaudiodevices_p.h>
#include <private/qplatformmediaintegration_p.h>
#include "ffmpeg.h"
#include "mediapool.h"
#include "mediaviews.h"
#include "iconprovider.h"
#include <QSocketNotifier>
#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#endif
#include "sampleview.h"
#include "spectrogram.h"
#include "interfacebackend.h"
#include "parallel.h"
#include "perfprobe.h"
#include "player.h"
#include "filepicker.h"
#include "portalfilepicker.h"
#include "audiotap.h"
#include "previewcache.h"
#include "rawsdk.h"
#include "voiceover.h"
#include "programview.h"
#include "scopes.h"
#include "collab.h"
#include "keymap.h"
#include "presetlibrary.h"
#include "clipops.h"
#include "motiontools.h"
#include "screentools.h"
#include "recorder.h"
#include "project.h"
#include "proxymanager.h"
#include "mediajobs.h"
#include "settings.h"
#include "scriptdriver.h"
#include "session.h"
#include "theme.h"
#include "timeline.h"
#include "translator.h"
#include "trimcursors.h"

#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QRegularExpression>
#if defined(A1EDIT_PORTAL)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#endif
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlDebuggingEnabler>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QtGui/qtguiglobal.h>
// QVulkanInstance is only declared when the Vulkan headers are there at
// build time (Qt loads the Vulkan library itself when the app runs).
#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
#define A1EDIT_VULKAN_PROBE 1
#include <QVulkanInstance>
#endif
#include <QDateTime>
#include <QSysInfo>
#include <QScreen>
#include <QSGRendererInterface>
#include <QMutex>
#include <QStandardPaths>
#include <ctime>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {
// The calling thread's own CPU time, in ms.
qint64 threadCpuMs()
{
#ifdef Q_OS_WIN
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user))
        return 0;
    auto ticks = [](const FILETIME &t) { return (qint64(t.dwHighDateTime) << 32) | t.dwLowDateTime; }; // 100 ns
    return (ticks(kernel) + ticks(user)) / 10000;
#else
    timespec cpu{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu);
    return qint64(cpu.tv_sec) * 1000 + cpu.tv_nsec / 1000000;
#endif
}
}
#include <QElapsedTimer>
#include <QFuture>
#include <QtConcurrent/QtConcurrentRun>

// Every message Qt and A1Edit log also goes to a file, a1edit.log in the
// app's data folder (%LOCALAPPDATA%\a1edit on Windows), so a window that
// never shows up on someone's machine still leaves a trail to look at.
static QtMessageHandler g_previousHandler = nullptr;
static QFile *g_logFile = nullptr;
static void logToFile(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (g_logFile) {
        static QMutex mutex;
        QMutexLocker lock(&mutex);
        static const char *kinds[] = {"debug", "warning", "critical", "fatal", "info"};
        const QByteArray line = QDateTime::currentDateTime().toString("hh:mm:ss.zzz ").toUtf8() + kinds[qBound(0, int(type), 4)]
                                + (context.category && qstrcmp(context.category, "default") ? QByteArray(" ") + context.category : QByteArray())
                                + ": " + message.toUtf8() + "\n";
        g_logFile->write(line);
        g_logFile->flush();
    }
    if (g_previousHandler)
        g_previousHandler(type, context, message);
}
#if defined(A1EDIT_PORTAL)
// The desktop's interface font family ("Adwaita Sans 11" from the settings
// portal, which every desktop with a portal answers), or Noto Sans.
static QString desktopInterfaceFont()
{
    QDBusMessage call = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                       "org.freedesktop.portal.Settings", "ReadOne");
    call << QStringLiteral("org.gnome.desktop.interface") << QStringLiteral("font-name");
    const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 300);
    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
        QVariant value = reply.arguments().first();
        while (value.canConvert<QDBusVariant>() && value.userType() == qMetaTypeId<QDBusVariant>())
            value = value.value<QDBusVariant>().variant();
        // "Family Name 11": the size goes; the app keeps its own.
        const QString family = value.toString().remove(QRegularExpression("\\s+[0-9.]+$")).trimmed();
        if (!family.isEmpty() && QFontDatabase::hasFamily(family))
            return family;
    }
    return QStringLiteral("Noto Sans");
}
#elif !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
static QString desktopInterfaceFont() { return QStringLiteral("Noto Sans"); }
#endif

static void startLog()
{
    const QString folder = apppaths::writable(QStandardPaths::GenericDataLocation) + "/a1edit";
    QDir().mkpath(folder);
    auto *file = new QFile(folder + "/a1edit.log");
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        delete file;
        return;
    }
    g_logFile = file;
    g_previousHandler = qInstallMessageHandler(logToFile);
}

int main(int argc, char *argv[])
{
    // Startup time to the first frame, for the log.
    QElapsedTimer sinceStart;
    sinceStart.start();
    // A1EDIT_QML_PROFILE=1: lets qmlprofiler attach (-qmljsdebugger), to see
    // which bindings and handlers cost the time.
    if (qEnvironmentVariableIntValue("A1EDIT_QML_PROFILE") > 0)
        QQmlDebuggingEnabler::enableDebugging(true);
#ifdef Q_OS_MACOS
    // Opened from the Finder or the Dock, an app gets launchd's bare PATH,
    // without Homebrew, so ffmpeg and ffprobe (export, previews, scans)
    // would not be found. Add Homebrew's folders when they're missing.
    {
        QByteArray path = qgetenv("PATH");
        const QList<QByteArray> parts = path.split(':');
        for (const QByteArray &dir : {QByteArray("/usr/local/bin"), QByteArray("/opt/homebrew/bin")})
            if (!parts.contains(dir))
                path = dir + (path.isEmpty() ? QByteArray() : ":" + path);
        qputenv("PATH", path);
    }
#endif
    const bool command = cli::handles(argc, argv);
    // Commands never show a window. With a display they still connect to it,
    // which is what lets Vulkan render exports on the GPU; without one they
    // run offscreen and render on the CPU.
    if (command && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qEnvironmentVariableIsEmpty("DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName("a1edit");
    app.setApplicationVersion("0.2.0");
    // The Windows package carries ffmpeg.exe and ffprobe.exe next to
    // a1edit.exe; put that folder first on PATH so every lookup and every
    // QProcess finds them, not only Windows' own search of the app folder.
    {
        const QString here = QCoreApplication::applicationDirPath();
#ifdef Q_OS_WIN
        const bool bundled = QFileInfo::exists(here + "/ffmpeg.exe");
#else
        const bool bundled = QFileInfo::exists(here + "/ffmpeg");
#endif
        if (bundled)
            qputenv("PATH", QDir::toNativeSeparators(here).toLocal8Bit() + QDir::listSeparator().toLatin1() + qgetenv("PATH"));
    }
    ff::quietLogs();
    if (command)
        return cli::run(argc, argv);
    // Qt Multimedia's FFmpeg backend tries every hardware video API (VDPAU,
    // CUDA, VA-API, QSV, Vulkan) when first used, over a second here. It
    // loads on a pool thread beside the window, instead of on the GUI
    // thread at startup or at the first play; its objects then belong to
    // the GUI thread as if made there. Commands skip it: they never play
    // audio, and one that ends first would tear Qt down under it.
    QFuture<void> mediaWarmup = QtConcurrent::run([] {
        QMediaDevices::defaultAudioOutput();
        QPlatformMediaIntegration *integration = QPlatformMediaIntegration::instance();
        if (QPlatformAudioDevices *devices = integration->audioDevices(); devices && devices->thread() == QThread::currentThread())
            devices->moveToThread(QCoreApplication::instance()->thread());
        if (integration->thread() == QThread::currentThread())
            integration->moveToThread(QCoreApplication::instance()->thread());
    });
    startLog();
    qInfo().noquote() << "A1Edit" << app.applicationVersion() << "on" << QSysInfo::prettyProductName() << QSysInfo::currentCpuArchitecture();

    // The interface draws through the GPU unless A1EDIT_GPU=off, or the GPU
    // took A1Edit down (or hung it until it was closed) twice in a row while
    // showing the window: then Qt Quick's software renderer draws it, and the
    // monitors composite on the CPU.
    QString uiGpuProblem;
    const bool gpuOff = gpuguard::mode() == gpuguard::Mode::Off;
    // Which guard step the interface draws under, so the handlers further
    // down clear or block the backend actually in use.
    QString uiStep = QStringLiteral("ui");
    bool softwareUi = gpuOff || !gpuguard::begin(uiStep, &uiGpuProblem);
    // That verdict belongs to one graphics API, though, not to the card: the
    // Direct3D 11 backend Qt Quick picks by default on Windows can stall on a
    // driver that runs Vulkan perfectly. On an AMD Vega iGPU the render thread
    // starts its first frame and never finishes it -- no scene graph error, no
    // crash, just a window that never paints until it is killed, which is what
    // the guard counts. Giving Vulkan its own step keeps the GPU for the
    // interface instead of dropping the whole machine to the CPU, and if
    // Vulkan hangs the same way twice that step blocks too and the software
    // renderer takes over exactly as before. A backend asked for by hand wins
    // over all of this (interfacebackend.h).
    // Only where Qt has Vulkan and its headers were found (macOS has
    // neither); elsewhere the software renderer takes over as before.
#ifdef A1EDIT_VULKAN_PROBE
    if (softwareUi && !gpuOff && qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND")
        && qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND")) {
        QString vulkanProblem;
        if (gpuguard::begin("ui-vulkan", &vulkanProblem)) {
            // Qt Quick makes its own instance; this only asks whether the
            // loader and a device are there at all.
            if (QVulkanInstance vulkan; vulkan.create()) {
                vulkan.destroy();
                qWarning("Drawing with Vulkan rather than the CPU: %s", qPrintable(uiGpuProblem));
                QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
                uiStep = QStringLiteral("ui-vulkan");
                softwareUi = false;
            } else {
                gpuguard::end("ui-vulkan");
            }
        }
    }
#endif
    if (softwareUi) {
        if (!uiGpuProblem.isEmpty())
            qWarning("Drawing without the GPU: %s", qPrintable(uiGpuProblem));
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    }

    // Matches the window to a1edit.desktop, so the compositor and the
    // launcher pick up the installed icon.
    app.setDesktopFileName("a1edit");
    app.setWindowIcon(QIcon::fromTheme("a1edit", QIcon(":/icon.svg")));
    // Basic controls, styled by A1Edit's own components, and native text
    // rendering: hinted glyphs stay sharp at small sizes, where Qt Quick's
    // default distance-field text looks soft.
    QQuickStyle::setStyle("Basic");
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
    // The system's own interface font, as native apps (and Premiere, with
    // Adobe Clean) use one: SF Pro on macOS, Segoe UI on Windows; Noto Sans
    // on Linux, where desktops differ.
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    QFont font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    font.setPixelSize(11);
#if defined(Q_OS_WIN)
    // DirectWrite: full hinting means GDI-classic rendering, which widens
    // and unevens the spacing at 11px (Explorer and Edge stopped drawing
    // that way). Vertical hinting is ClearType natural: stems and the
    // x-height snap to the pixel grid, letters keep their designed widths.
    font.setHintingPreference(QFont::PreferVerticalHinting);
#endif
    // macOS: Core Text ignores hinting and draws as every native app does.
#else
    // Linux: the desktop's interface font when it says which, and
    // fontconfig's hinting, as the rest of the desktop draws with; full
    // hinting forced on top of it snaps glyphs and spaces them unevenly.
    QFont font(desktopInterfaceFont());
    font.setPixelSize(11);
#endif
    app.setFont(font);

    Translator translator;
    app.installTranslator(&translator);
    Theme theme;

    // Made here so the application owns it (parallel.h).
    backgroundPool();
    Settings prefs;
    // Before any window: the interface draws in software where the only
    // "GPU" is a CPU rasterizer (interfacebackend.h), or where the crash
    // guard above already ruled the GPU out; probing that GPU again could
    // take A1Edit down with it.
    interfacebackend::choose(softwareUi ? QStringLiteral("software") : prefs.get("graphicsInterfaceRenderer").toString());
    qInfo().noquote() << "Interface renderer:" << (interfacebackend::software() ? "software" : "GPU")
                      << "(crash guard:" << (softwareUi ? "GPU ruled out)" : "GPU allowed)");
    // Preferences > General > Language picks the catalog over Omarchy's.
    translator.setLanguageOverride(prefs.get("generalLanguage").toString());
    QObject::connect(&prefs, &Settings::changed, &translator, [&](const QString &key) {
        if (key == "generalLanguage")
            translator.setLanguageOverride(prefs.get("generalLanguage").toString());
    });
    Keymap keymap;
    ProxyManager proxies;
    Compositor::setCacheDirectory(prefs.cacheDirectory());
    MediaPool pool;
    Timeline timeline(&pool);
    Project project(&pool, &timeline);
    Player program;
    Player source;
    Exporter exporter;
    SequencePresets sequencePresets;
    // Voice-over takes land on their track at the frame recording began.
    VoiceOver voiceOver;
    QObject::connect(&voiceOver, &VoiceOver::recorded, &app, [&](const QString &path, int track, qint64 frame) {
        program.pause();
        if (pool.addNow(path))
            timeline.placeMedia(path, frame, track, false);
    });
    // Punch-in takes cover exactly In to Out; the preroll and postroll they
    // also recorded stay in the file as handles.
    QObject::connect(&voiceOver, &VoiceOver::punchRecorded, &app,
                     [&](const QString &path, int track, qint64 frame, qint64 in, qint64 out, double seconds) {
                         program.pause();
                         timeline.placePunchIn(path, track, frame, in, out, seconds);
                     });
    // Finding out which encoders this ffmpeg and GPU can use takes a moment;
    // do it while the window loads rather than when Export opens.
    QThreadPool::globalInstance()->start([] { Exporter::availablePresets(); });
#ifdef A1EDIT_PORTAL
    PortalFilePicker portalPicker;
    FilePicker *picker = &portalPicker;
#else
    FilePicker *picker = nullptr;
#endif
    Session session(&pool, &timeline, &program, &source);
    PresetLibrary library(&timeline);
    Collab collab(&project, &timeline, &pool, &prefs);
    ClipOps clipOps(&timeline, &pool);
    MotionTools motionTools(&timeline);
    ScreenTools screenTools(&timeline);
    Recorder screenRecorder(&timeline, &pool);

    AudioAutoTagger autoTagger(&timeline);
    QObject::connect(&project, &Project::pathChanged, &autoTagger, &AudioAutoTagger::reset);

    // Preferences that reach into the engine.
    auto applyAudio = [&] {
        AudioOutputOptions audio;
        audio.deviceClass = prefs.get("audioClass").toString();
        audio.deviceId = prefs.get("audioDevice").toByteArray();
        audio.bufferMs = prefs.get("audioBufferMs").toInt();
        audio.extendBuffer = prefs.get("audioExtendBuffer").toBool();
        audio.sampleRate = prefs.get("audioSampleRate").toInt();
        // Attempt to force hardware to document sample rate: the active
        // sequence's audio rate rather than the one picked above.
        if (prefs.get("audioForceDocumentRate").toBool() && timeline.state().settings.audioRate > 0)
            audio.sampleRate = timeline.state().settings.audioRate;
        audio.channels = prefs.get("audioOutputChannels").toInt();
        audio.mapLeft = prefs.get("audioMapLeft").toInt();
        audio.mapRight = prefs.get("audioMapRight").toInt();
        audio.deviceClock = prefs.get("audioClock").toString() == "device";
        audio.shuttlePitch = prefs.get("audioShuttlePitch").toBool();
        program.setAudioOutput(audio);
        // Sum multichannel outputs to mono: only the Source Monitor, and
        // only for media with more than two channels.
        const MediaInfo *sourceInfo = session.sourcePath().isEmpty() ? nullptr : pool.info(session.sourcePath());
        audio.monoSum = prefs.get("audioSourceMono").toBool() && sourceInfo && sourceInfo->channels > 2;
        source.setAudioOutput(audio);
    };
    // Memory gate: set while A1Edit is over the RAM Preferences > Memory
    // gives it (or the system is nearly out); everything then keeps less.
    bool memoryPressure = false;
    auto applyPrefs = [&] {
        RenderOptions options;
        options.hardwareDecode = prefs.get("graphicsHardwareDecode").toBool();
        // Set to Frame Size fits through each placed clip's Motion > Scale,
        // so only Scale to Frame Size fits in the renderer.
        options.fitToFrame = prefs.get("mediaScaling").toString() == "fit";
        // Memory > Optimize rendering for Memory: fewer open decoders and
        // less read-ahead than the numbers below ask for.
        const bool lean = prefs.get("memoryOptimize").toString() == "memory" || memoryPressure;
        // RAM left after Preferences > Memory reserves some for other
        // programs bounds the decoders kept open (about 0.4 GB each at 4K).
        const double ramGb = prefs.availableRamGb();
        options.maxDecoders = qBound(2, prefs.get("memoryMaxDecoders").toInt(), lean ? 4 : qMax(2, int(ramGb / 0.4)));
        options.useProxies = program.useProxies();
        RenderOptions programOptions = options;
        programOptions.usePreviews = true;
        programOptions.backgroundJobs = true;
        program.setRenderOptions(programOptions);
        RenderOptions sourceOptions = options;
        sourceOptions.useProxies = source.useProxies();
        sourceOptions.backgroundJobs = true;
        source.setRenderOptions(sourceOptions);
        exporter.setRenderOptions(options);
        exporter.setPreferGpu(prefs.get("graphicsExportGpu").toBool());
        applyAudio();
        autoTagger.setEnabled(prefs.get("audioAutoTag").toBool());
        AudioPreviews::instance()->setEnabled(prefs.get("audioRenderWithVideo").toBool());
        autoTagger.setOverride(prefs.get("audioOverrideTags").toBool());
        AudioDecoder::setMixdown(prefs.get("audioMixdown").toString());
        voiceOver.setInputDevice(prefs.get("audioInputDevice").toByteArray());
        voiceOver.setMonitorInput(!prefs.get("audioMuteInputRecording").toBool());
        voiceOver.setInputChannel(prefs.get("voiceOverInputChannel").toInt());
        voiceOver.setTakeName(prefs.get("voiceOverName").toString());
        voiceOver.setInputGain(prefs.get("voiceOverGain").toDouble());
        voiceOver.setLatencyMs(prefs.get("voiceOverLatencyMs").toInt());
        timeline.setAutomationThinning(prefs.get("audioThinLinear").toBool(),
                                       prefs.get("audioThinInterval").toBool() ? prefs.get("audioThinIntervalMs").toInt() : 0);
        // Read-ahead gets an eighth of the RAM allowed (a sixteenth when lean).
        program.setPrefetch(lean ? qMin(2, prefs.get("memoryPrefetchFrames").toInt()) : prefs.get("memoryPrefetchFrames").toInt(),
                            ramGb / (lean ? 16 : 8));
        source.setPrefetch(lean ? 2 : 6, ramGb / 16);
        program.setScrubAudio(prefs.get("audioScrub").toBool());
        source.setScrubAudio(prefs.get("audioScrub").toBool());
        project.setAutosaveInterval(prefs.get("autosaveRecoverySeconds").toInt());
        project.setVersions(prefs.get("autosaveEnabled").toBool(), prefs.get("autosaveMinutes").toInt(),
                            prefs.get("autosaveMaxVersions").toInt());
        pool.setProperty("importFolders", prefs.get("mediaImportFolders").toBool());
        pool.setProperty("importImageSequence", prefs.get("mediaImportImageSequence").toBool());
        proxies.setHeight(prefs.get("mediaProxyHeight").toInt());
        proxies.setCodec(prefs.get("mediaProxyCodec").toString());
        proxies.setWatermark(prefs.get("mediaProxyWatermark").toBool());
        Compositor::setCacheDirectory(prefs.cacheDirectory());
        // Thumbnails kept: the Memory number, within what RAM allows (about
        // 40 KB each).
        ThumbnailProvider::setCacheLimit(memoryPressure ? 200 : qMin(prefs.get("memoryThumbnailCache").toInt(), int(ramGb * 4000)));
        // Waveforms: threads, and where their .pek files go (Media Cache).
        const QString database = prefs.get("mediaCacheDatabase").toString();
        conform::setOptions(prefs.get("mediaCacheNextToMedia").toBool(), prefs.cacheDirectory());
        WaveformStore::instance()->setOptions(prefs.get("audioMultithreadWaveforms").toBool(), prefs.get("mediaCacheNextToMedia").toBool(),
                                              database.isEmpty() ? prefs.cacheDirectory() : database);
        // Still images: Timeline > Still Image Default Duration, in seconds or frames.
        const double still = prefs.get("timelineStillSeconds").toDouble();
        pool.setProperty("stillSeconds", prefs.get("timelineStillUnit").toString() == "frames" ? still / qMax(1.0, timeline.fps()) : still);
        MediaInfo::setIndeterminateRate(std::llround(prefs.get("mediaIndeterminateFps").toDouble() * 1000), 1000);
        project.setBackupFolder(prefs.get("autosaveBackup").toBool() ? prefs.get("autosaveBackupFolder").toString() : QString());
    };
    applyPrefs();
    QObject::connect(&prefs, &Settings::changed, &app, applyPrefs);
    QObject::connect(&session, &Session::sourceChanged, &app, applyAudio);
    // How ripple edits treat sync-locked tracks and markers (Trim
    // preferences, Markers > Ripple Sequence Markers).
    auto applyEditPrefs = [&] {
        TimelineState::EditOptions &edits = TimelineState::editOptions();
        edits.rippleMarkers = prefs.get("markersRipple").toBool();
        edits.shiftOverlapping = prefs.get("trimShiftOverlapping").toBool();
        edits.addEdits = prefs.get("trimAddEdits").toBool();
        edits.videoTransition = prefs.get("transitionVideoDefault").toString();
        edits.audioTransition = prefs.get("transitionAudioDefault").toString();
        EditPrefs timelinePrefs;
        timelinePrefs.restoreOpen = prefs.get("timelineRestoreSequences").toBool();
        timelinePrefs.mismatchWarning = prefs.get("timelineMismatchWarning").toBool();
        timelinePrefs.autoTracks = prefs.get("timelineAutoTracks").toBool();
        timelinePrefs.monoAsStereo = prefs.get("timelineMonoMedia").toString() == "stereo";
        timelinePrefs.stereoAsMono = prefs.get("timelineStereoMedia").toString() == "mono";
        timelinePrefs.surroundAsMono = prefs.get("timeline51Media").toString() == "mono";
        timelinePrefs.multiAsMono = prefs.get("timelineMultiMonoMedia").toString() == "mono";
        timelinePrefs.multiAsStereo = prefs.get("timelineMultiMonoMedia").toString() == "stereo";
        timelinePrefs.setToFrame = prefs.get("mediaScaling").toString() == "set";
        timeline.setEditPrefs(timelinePrefs);
        program.setReturnToStart(prefs.get("timelineReturnToStart").toBool());
        // Playback > Transmit offset: the external display's own delay, added
        // to the Program picture's wait while Transmit is on (the monitor
        // and the display share one picture).
        const bool transmitting = prefs.get("playbackTransmit").toBool() && prefs.get("transmitVideo").toBool();
        for (Player *player : {&program, &source}) {
            player->setAudioOffset(prefs.get("playbackAudioOffsetMs").toInt()
                                   + (transmitting && player == &program ? prefs.get("transmitOffsetMs").toInt() : 0));
            player->setBackgroundVideo(prefs.get("playbackBackgroundVideo").toBool());
        }
        project.setAutosaveProject(prefs.get("autosaveSaveProject").toBool());
        ff::setProresHardware(prefs.get("mediaProresHardware").toBool());
        session.setUseMediaTimecode(prefs.get("mediaTimecode").toString() == "source");
        pool.setGrowingRefresh(prefs.get("mediaGrowingRefresh").toBool(), prefs.get("mediaGrowingSeconds").toInt());
        effects::GraphicsOptions graphics;
        auto join = [&](const char *key) { const QString v = prefs.get(key).toString(); return v == "miter" ? 0 : v == "bevel" ? 2 : 1; };
        auto cap = [&](const char *key) { const QString v = prefs.get(key).toString(); return v == "butt" ? 0 : v == "square" ? 2 : 1; };
        graphics.ligatures = prefs.get("graphicsLigatures").toBool();
        graphics.hindiDigits = prefs.get("graphicsHindiDigits").toBool();
        graphics.smartQuotes = prefs.get("graphicsSmartQuotes").toBool();
        graphics.rightToLeft = prefs.get("graphicsDirection").toString() == "rtl";
        graphics.textJoin = join("graphicsTextJoin");
        graphics.miterLimit = qBound(1.0, prefs.get("graphicsMiterLimit").toDouble(), 100.0);
        graphics.textCap = cap("graphicsTextCap");
        graphics.backgroundPerLine = prefs.get("graphicsBackgroundFill").toString() == "perLine";
        graphics.shapeJoin = join("graphicsShapeJoin");
        graphics.shapeCap = cap("graphicsShapeCap");
        graphics.defaultFont = prefs.get("graphicsDefaultFont").toString();
        graphics.missingFont = prefs.get("graphicsMissingFont").toString();
        graphics.emojiFont = prefs.get("graphicsEmojiFont").toString();
        graphics.captionFont = prefs.get("graphicsCaptionFont").toString();
        effects::graphicsOptions() = graphics;
    };
    applyEditPrefs();
    QObject::connect(&prefs, &Settings::changed, &app, applyEditPrefs);
    // Ingest Settings: copy or transcode each import into the destination
    // and relink to it; proxies through the ProxyManager.
    Ingest ingest;
    QObject::connect(&ingest, &Ingest::message, &project, &Project::message);
    QObject::connect(&ingest, &Ingest::ingested, &app, [&](const QString &from, const QString &to) {
        if (from != to)
            project.relinkFile(from, to);
        if (project.settings().value("ingestMode").toString() == "copyProxy" && project.settings().value("ingestEnabled").toBool())
            proxies.create({to});
    });
    // Media: XMP IDs and the captions files bring, on import; clip markers
    // to XMP sidecars as they change; captions under placed clips.
    MediaMetaService mediaMeta;
    QObject::connect(&pool, &MediaPool::imported, &mediaMeta, [&](const QStringList &paths) {
        mediaMeta.imported(paths, prefs.get("mediaWriteXmpId").toBool(), prefs.get("mediaIncludeCaptions").toBool());
    });
    QObject::connect(&mediaMeta, &MediaMetaService::captionsFound, &project, [&](const QString &path, int count) {
        emit project.message(QObject::tr("%1 has %n caption(s); they come along when it's edited into a sequence.", "", count)
                                 .arg(QFileInfo(path).fileName()));
    });
    Timeline::captionSource() = [&](const QString &path) {
        return prefs.get("mediaIncludeCaptions").toBool() ? mediaMeta.captions(path) : QString();
    };
    // Preferences > Graphics: Always import embedded CEA-708 closed captions
    // with wide aspect: closed captions come in as 708 (42 characters a row).
    Timeline::captionKindSource() = [&](const QString &path) {
        if (!mediaMeta.closedCaptions(path))
            return QString();
        return prefs.get("captions708Wide").toBool() ? QStringLiteral("cea708") : QStringLiteral("cea608");
    };
    QTimer markerSync;
    markerSync.setSingleShot(true);
    markerSync.setInterval(1500);
    QObject::connect(&markerSync, &QTimer::timeout, &mediaMeta, [&] {
        if (!prefs.get("mediaWriteMarkersXmp").toBool())
            return;
        const TimelineState &state = timeline.state();
        const double fps = qMax(1.0, state.fps());
        QHash<QString, QVector<mediameta::XmpMarker>> byFile;
        for (const Clip &clip : state.clips) {
            if (clip.markers.isEmpty() || clip.path.isEmpty() || clip.path.contains("://"))
                continue;
            auto &list = byFile[clip.path];
            for (const Marker &m : clip.markers) {
                const mediameta::XmpMarker x{m.frame / fps, m.duration / fps, m.name, m.comment};
                if (std::none_of(list.begin(), list.end(), [&](const mediameta::XmpMarker &o) { return qAbs(o.startSeconds - x.startSeconds) < 0.001 && o.name == x.name; }))
                    list.append(x);
            }
            std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.startSeconds < b.startSeconds; });
        }
        mediaMeta.syncMarkers(byFile);
    });
    QObject::connect(&timeline, &Timeline::stateChanged, &markerSync, [&] { markerSync.start(); });

    // Media Analysis & Transcription: whisper on this computer.
    Transcriber transcriber(&timeline);
    QObject::connect(&transcriber, &Transcriber::message, &project, &Project::message);
    auto applyTranscription = [&] {
        Transcriber::Options o;
        o.command = prefs.get("transcribeCommand").toString();
        o.model = prefs.get("transcribeModel").toString();
        o.language = prefs.get("transcribeLanguage").toString();
        o.autoLanguage = prefs.get("transcribeAutoLanguage").toBool();
        o.speakers = prefs.get("transcribeSpeakers").toString() == "auto";
        o.cache = prefs.get("analysisCache").toString();
        o.cacheFolder = Compositor::cacheDirectoryPath();
        // The project's custom vocabulary goes to whisper as its prompt.
        o.vocabulary = project.settings().value("transcriptVocabulary").toString();
        o.skipSilence = prefs.get("transcribeSkipSilence").toBool();
        transcriber.setOptions(o);
    };
    applyTranscription();
    QObject::connect(&project, &Project::settingsChanged, &transcriber, applyTranscription);
    // Camera RAW SDK folders (Preferences > Media).
    auto applyRawSdks = [&] {
        rawsdk::setLibraryPath(rawsdk::Braw, prefs.get("brawSdkPath").toString());
        rawsdk::setLibraryPath(rawsdk::R3d, prefs.get("r3dSdkPath").toString());
    };
    applyRawSdks();
    QObject::connect(&prefs, &Settings::changed, &transcriber, [&](const QString &key) {
        if (key == "brawSdkPath" || key == "r3dSdkPath")
            applyRawSdks();
    });
    QObject::connect(&prefs, &Settings::changed, &transcriber, [&](const QString &key) {
        if (key.startsWith("transcribe") || key == "analysisCache" || key == "mediaCacheLocation")
            applyTranscription();
    });
    // Automatically transcribe: every import, or what the sequence uses.
    QObject::connect(&pool, &MediaPool::imported, &transcriber, [&](const QStringList &paths) {
        if (prefs.get("transcribeAuto").toBool() && prefs.get("transcribeScope").toString() == "all" && !transcriber.engine().isEmpty())
            transcriber.transcribe(paths);
    });
    QTimer transcribeSync;
    transcribeSync.setSingleShot(true);
    transcribeSync.setInterval(2000);
    QObject::connect(&transcribeSync, &QTimer::timeout, &transcriber, [&] {
        if (prefs.get("transcribeAuto").toBool() && prefs.get("transcribeScope").toString() == "sequence" && !transcriber.engine().isEmpty())
            transcriber.transcribeSequence();
    });
    QObject::connect(&timeline, &Timeline::stateChanged, &transcribeSync, [&] { transcribeSync.start(); });

    QObject::connect(&pool, &MediaPool::imported, &app, [&](const QStringList &paths) {
        const QVariantMap ps = project.settings();
        if (!ps.value("ingestEnabled").toBool())
            return;
        const QString mode = ps.value("ingestMode").toString();
        if (mode == "proxy") {
            proxies.create(paths);
            return;
        }
        ingest.add(paths, mode == "transcode" ? "transcode" : "copy", project.scratchFolder("ingest"), ps.value("ingestPreset").toString());
    });

    // Playback: queued exports wait while the monitors play.
    auto pauseQueue = [&] {
        exporter.setQueuePaused(prefs.get("playbackPauseQueue").toBool() && (program.playing() || source.playing()));
    };
    QObject::connect(&program, &Player::playingChanged, &app, pauseQueue);
    QObject::connect(&source, &Player::playingChanged, &app, pauseQueue);

    // Media > Enable proxies is the monitors' Toggle Proxies, both ways.
    auto applyProxies = [&] {
        const bool on = prefs.get("mediaEnableProxies").toBool();
        if (program.useProxies() != on)
            program.setUseProxies(on);
        if (source.useProxies() != on)
            source.setUseProxies(on);
    };
    applyProxies();
    QObject::connect(&prefs, &Settings::changed, &app, [&](const QString &key) {
        if (key == "mediaEnableProxies")
            applyProxies();
    });
    QObject::connect(&program, &Player::optionsChanged, &app, [&] {
        if (program.useProxies() != prefs.get("mediaEnableProxies").toBool())
            prefs.set("mediaEnableProxies", program.useProxies());
    });

    // Media Cache management runs at start, when its settings change and
    // every hour after.
    auto pruneCache = [&] { prefs.pruneCache(); };
    QTimer::singleShot(5000, &app, pruneCache);
    QTimer cacheTimer;
    cacheTimer.setInterval(3'600'000);
    QObject::connect(&cacheTimer, &QTimer::timeout, &app, pruneCache);
    cacheTimer.start();
    QObject::connect(&prefs, &Settings::changed, &app, [&](const QString &key) {
        if (key.startsWith("mediaCache"))
            pruneCache();
    });
    QObject::connect(&program, &Player::optionsChanged, &app, [&] {
        if (program.renderOptions().useProxies != program.useProxies())
            applyPrefs();
    });
    QObject::connect(&project, &Project::opened, &prefs, &Settings::addRecent);
    QObject::connect(&pool, &MediaPool::grown, &app, [&](const QString &path, qint64 durationUs) {
        timeline.updateSourceLength(path, durationUs);
        session.sourceGrew(path, prefs.get("mediaGrowingResume").toBool());
    });
    QObject::connect(&pool, &MediaPool::imported, &proxies, [&](const QStringList &paths) {
        if (prefs.get("mediaCreateProxies").toBool())
            proxies.create(paths);
        // Generate waveforms automatically during import: start each file's
        // peaks now rather than when a clip of it first shows.
        if (prefs.get("audioWaveformsOnImport").toBool())
            for (const QString &path : paths)
                if (const MediaInfo *info = pool.info(path); info && info->hasAudio)
                    WaveformStore::instance()->peaks(path);
    });

    auto syncSequence = [&] {
        const SequenceSet scene = timeline.scene();
        program.setScene(scene);
        exporter.setScene(scene);
        PreviewCache::instance()->setScene(scene);
        SequenceThumbProvider::setScene(scene);
    };
    QObject::connect(&timeline, &Timeline::stateChanged, &program, syncSequence);
    syncSequence();
    // Source Settings changed how a file decodes: draw everything again.
    QObject::connect(&pool, &MediaPool::sourceSettingsChanged, &app, [&] {
        Compositor::flushFrames();
        syncSequence();
    });
    // Project Settings reach the engine: display format (with Preferences >
    // Media > Frame Count), the color pipeline, and where previews go.
    auto applyProjectSettings = [&] {
        const QVariantMap ps = project.settings();
        const QString count = prefs.get("mediaFrameCount").toString();
        timeline.setDisplayOptions(ps.value("videoDisplayFormat").toString(), count == "timecode" ? -1 : count == "1" ? 1 : 0,
                                   ps.value("audioDisplayFormat").toString());
        colorpipe::Options &color = colorpipe::options();
        const bool tetrahedral = ps.value("lutInterpolation").toString() != "trilinear";
        const float white = float(qBound(50.0, ps.value("hdrGraphicsWhite").toDouble(), 1000.0));
        const bool manageLog = ps.value("colorManageLogRaw").toBool();
        const bool linearEffects = ps.value("colorSpaceAwareEffects").toBool();
        const bool colorChanged = color.tetrahedral != tetrahedral || std::abs(color.hdrWhite - white) > 0.01f
                                  || color.manageLog != manageLog || color.linearEffects != linearEffects;
        color.tetrahedral = tetrahedral;
        color.hdrWhite = white;
        color.manageLog = manageLog;
        color.linearEffects = linearEffects;
        if (colorChanged)
            Compositor::flushFrames();
        PreviewCache::instance()->setFolders(project.scratchFolder("videoPreviews"), project.scratchFolder("audioPreviews"));
        if (colorChanged)
            syncSequence();
    };
    QObject::connect(&project, &Project::settingsChanged, &app, applyProjectSettings);
    QObject::connect(&prefs, &Settings::changed, &app, [&](const QString &key) {
        if (key == "mediaFrameCount")
            applyProjectSettings();
        if (key == "audioForceDocumentRate")
            applyAudio();
    });
    QObject::connect(&timeline, &Timeline::stateChanged, &app, [&] {
        if (prefs.get("audioForceDocumentRate").toBool())
            applyAudio();
    });

    applyProjectSettings();
    // A finished stabilize or Optical Flow render replaces what the monitors
    // drew; re-rendering the same scene picks it up.
    QObject::connect(MediaJobs::instance(), &MediaJobs::finished, &program, syncSequence);
    // So does a finished Auto Reframe analysis, which until then left the
    // clip centered.
    reframe::onAnalyzed([&program, syncSequence] { QMetaObject::invokeMethod(&program, syncSequence, Qt::QueuedConnection); });
    // Remove Background's analysis fills in the cut-out as it goes.
    bgremove::MatteTool matteTool(&timeline);
    QObject::connect(&matteTool, &bgremove::MatteTool::changed, &program, syncSequence);
    imageedit::Editor imageEditor(&pool, &program);
    QObject::connect(&imageEditor, &imageedit::Editor::changed, &program, syncSequence);

    qmlRegisterType<ProgramView>("A1Edit", 1, 0, "ProgramView");
    qmlRegisterType<WaveformItem>("A1Edit", 1, 0, "Waveform");
    qmlRegisterType<SpectrogramItem>("A1Edit", 1, 0, "Spectrogram");
    qmlRegisterType<SampleViewItem>("A1Edit", 1, 0, "SampleView");
    qmlRegisterType<ScopeItem>("A1Edit", 1, 0, "Scope");
    qmlRegisterType<KeyedListModel>("A1Edit", 1, 0, "KeyedListModel");
    qmlRegisterSingletonInstance("A1Edit", 1, 0, "ScopeSource", ScopeSource::instance());
    qmlRegisterUncreatableType<Player>("A1Edit", 1, 0, "Player", "Players come from C++");
    qmlRegisterUncreatableType<FilePicker>("A1Edit", 1, 0, "FilePicker", "Pickers come from C++");

    app.installEventFilter(new FocusGuard(&app));
    // Audio plug-ins in the folders added in Audio Plug-in Manager.
    if (const QStringList folders = prefs.get("audioPluginFolders").toStringList(); !folders.isEmpty())
        timeline.scanAudioPlugins(folders);
    // A mouse press to its release is one undo step (see gesturewatch.h).
    auto *gestureWatch = new GestureWatch(&timeline, &app);
    app.installEventFilter(gestureWatch);
    // Auto-save versions wait for a quiet moment (no input, no playback).
    app.installEventFilter(&project);
    project.setBusyCheck([&] { return program.playing() || source.playing(); });
    QQmlApplicationEngine engine;
    // Collect the script heap while idle after a drag (gesturewatch.h), not
    // when the next drag runs out of budget in its first frames. Skipped
    // while playing: a full collection would cost a frame or two there.
    gestureWatch->setAfterDrag([&] {
        if (!program.playing() && !source.playing())
            engine.collectGarbage();
    });
    engine.addImageProvider("thumb", new ThumbnailProvider);
    engine.addImageProvider("icon", new IconProvider);
    engine.addImageProvider("seqthumb", new SequenceThumbProvider);
    engine.addImageProvider("imageedit", new imageedit::PreviewProvider);
    engine.addImageProvider("audiotap", AudioTap::imageProvider());
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QQmlContext *context = engine.rootContext();
    context->setContextProperty("translator", &translator);
    context->setContextProperty("theme", &theme);
    static TrimCursors trimCursors;
    context->setContextProperty("trimCursors", &trimCursors);
    context->setContextProperty("previews", PreviewCache::instance());
    context->setContextProperty("audioTap", AudioTap::instance());
    context->setContextProperty("voiceOver", &voiceOver);
    context->setContextProperty("mediaPool", &pool);
    context->setContextProperty("timeline", &timeline);
    context->setContextProperty("autoTagger", &autoTagger);
    context->setContextProperty("project", &project);
    context->setContextProperty("program", &program);
    context->setContextProperty("source", &source);
    context->setContextProperty("exporter", &exporter);
    WatchFolders watchFolders(&exporter);
    context->setContextProperty("watchFolders", &watchFolders);
    context->setContextProperty("sequencePresets", &sequencePresets);
    context->setContextProperty("picker", picker);
    context->setContextProperty("session", &session);
    context->setContextProperty("prefs", &prefs);
    context->setContextProperty("keymap", &keymap);
    context->setContextProperty("proxies", &proxies);
    context->setContextProperty("ingest", &ingest);
    context->setContextProperty("mediaMeta", &mediaMeta);
    context->setContextProperty("transcriber", &transcriber);
    // Text-based editing by word, and attach mode: agents drive this
    // window over a local socket through the command registry.
    TranscriptTools transcriptTools(&transcriber, &timeline, &project);
    context->setContextProperty("transcriptTools", &transcriptTools);
    agent::Context agentContext;
    agentContext.timeline = &timeline;
    agentContext.pool = &pool;
    agentContext.project = &project;
    agentContext.transcriber = &transcriber;
    agentContext.presets = &library;
    agentContext.objects = {{"timeline", &timeline},   {"mediaPool", &pool},         {"project", &project},
                            {"transcriber", &transcriber}, {"transcriptTools", &transcriptTools}, {"presets", &library},
                            {"clipOps", &clipOps},     {"voiceOver", &voiceOver},   {"matteTool", &matteTool},
                            {"motionTools", &motionTools}, {"screenTools", &screenTools}};
    AgentBridge agentBridge(agentContext);
    context->setContextProperty("agentBridge", &agentBridge);
    context->setContextProperty("mediaJobs", MediaJobs::instance());
    context->setContextProperty("library", &library);
    collab.expose(context);
    context->setContextProperty("clipOps", &clipOps);
    context->setContextProperty("motionTools", &motionTools);
    context->setContextProperty("screenTools", &screenTools);
    context->setContextProperty("screenRecorder", &screenRecorder);
    context->setContextProperty("matteTool", &matteTool);
    formats::FormatTemplates formatTemplates(&timeline, &transcriptTools);
    context->setContextProperty("formatTemplates", &formatTemplates);
    context->setContextProperty("imageEditor", &imageEditor);
    context->setContextProperty("platformName", QGuiApplication::platformName());
    context->setContextProperty("softwareInterface", interfacebackend::software());
    context->setContextProperty("interfaceRasterizer", interfacebackend::rasterizer());
    context->setContextProperty("qtVersion", QString::fromLatin1(qVersion()));
    // A scripted run (UI tests) skips the startup dialogs a person would answer.
    context->setContextProperty("scripted", !qEnvironmentVariableIsEmpty("A1EDIT_SCRIPT"));
    // A1EDIT_RUN="edit.selectAll,window.effectControls" runs registered
    // commands once the window is up, for scripted checks and demos.
    context->setContextProperty("startupCommands", qEnvironmentVariable("A1EDIT_RUN").split(',', Qt::SkipEmptyParts));
#ifdef Q_OS_UNIX
    // SIGTERM and SIGINT (kill, Ctrl+C, a logout, a test's timeout) quit
    // the event loop as a normal quit does, so the crash guard and the
    // session lock see a clean exit instead of a death.
    static int quitPipe[2] = {-1, -1};
    if (::pipe(quitPipe) == 0) {
        auto *quitNotifier = new QSocketNotifier(quitPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(quitNotifier, &QSocketNotifier::activated, &app, [] { QCoreApplication::quit(); });
        struct sigaction quitAction = {};
        // A process stuck where the event loop can't run (a blocking call,
        // a hang) must still go: the first signal also sets a 5 s alarm,
        // whose default action ends the process, and a second signal ends
        // it at once, as SIGTERM did before.
        quitAction.sa_handler = [](int sig) {
            static volatile sig_atomic_t asked = 0;
            if (asked) {
                ::signal(sig, SIG_DFL);
                ::raise(sig);
                return;
            }
            asked = 1;
            ::alarm(5);
            const char byte = 1;
            [[maybe_unused]] auto n = ::write(quitPipe[1], &byte, 1);
        };
        sigemptyset(&quitAction.sa_mask);
        quitAction.sa_flags = SA_RESTART;
        sigaction(SIGTERM, &quitAction, nullptr);
        sigaction(SIGINT, &quitAction, nullptr);
    }
#endif
    engine.load(QUrl("qrc:/qml/Main.qml"));
    if (engine.rootObjects().isEmpty()) {
        qCritical("The main window's QML didn't load; see the errors above.");
        gpuguard::end(uiStep);
        return 1;
    }
    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) {
        // What the log needs to tell a window that never appears from one
        // that appears somewhere out of sight.
        auto shown = std::make_shared<QMetaObject::Connection>();
        *shown = QObject::connect(window, &QQuickWindow::frameSwapped, &app, [shown, window, sinceStart] {
            QObject::disconnect(*shown);
            // The GUI thread's own CPU time tells startup work apart from a
            // busy machine's waiting.
            const qint64 cpuMs = threadCpuMs();
            qInfo().noquote() << "First frame on screen" << (window->screen() ? window->screen()->name() : QString())
                              << window->geometry() << "graphics API" << int(window->rendererInterface()->graphicsApi())
                              << QString("after %1 ms (GUI thread CPU %2 ms)").arg(sinceStart.elapsed())
                                     .arg(cpuMs);
        }, Qt::QueuedConnection);
        QObject::connect(window, &QQuickWindow::sceneGraphError, &app, [](QQuickWindow::SceneGraphError, const QString &message) {
            qCritical().noquote() << "Scene graph error:" << message;
        });
        QTimer::singleShot(15000, window, [window, shown] {
            if (*shown)
                qWarning().noquote() << "No frame on screen 15 s after start; window visible" << window->isVisible()
                                     << "geometry" << window->geometry();
        });
    }
    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first()); window && !softwareUi) {
        // The first frame on screen clears the crash guard's mark.
        auto swapped = std::make_shared<QMetaObject::Connection>();
        auto framed = std::make_shared<bool>(false);
        *swapped = QObject::connect(window, &QQuickWindow::frameSwapped, &app, [swapped, framed, uiStep] {
            QObject::disconnect(*swapped);
            *framed = true;
            gpuguard::end(uiStep);
        }, Qt::QueuedConnection);
        // Quitting before the first frame counts against the GPU only as a
        // hang: a window that sat there 10 s without painting. A quick quit
        // while starting (the user, a script, the system asking politely)
        // isn't the GPU's fault; counted, two of them put the interface on
        // the software renderer for good.
        auto shownClock = std::make_shared<QElapsedTimer>();
        if (window->isVisible())
            shownClock->start();
        QObject::connect(window, &QWindow::visibleChanged, &app, [shownClock](bool visible) {
            if (visible && !shownClock->isValid())
                shownClock->start();
        });
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [framed, shownClock, uiStep] {
            if (!*framed && (!shownClock->isValid() || shownClock->elapsed() < 10'000))
                gpuguard::end(uiStep);
        });
        // No usable GPU device at all: Qt Quick would stop with a fatal
        // error. Start again with the software renderer instead.
        QObject::connect(window, &QQuickWindow::sceneGraphError, &app,
                         [&app, uiStep](QQuickWindow::SceneGraphError, const QString &message) {
            gpuguard::block(uiStep, message);
            gpuguard::end(uiStep);
            // From an AppImage, start the AppImage again: the binary sits
            // in a mount that goes away when this process exits.
            const QString appImage = qEnvironmentVariable("APPIMAGE");
            QProcess::startDetached(!appImage.isEmpty() && QFileInfo::exists(appImage) ? appImage
                                                                                      : QCoreApplication::applicationFilePath(),
                                    app.arguments().mid(1));
            QCoreApplication::exit(3);
        }, Qt::QueuedConnection);
    }

    // A1EDIT_PERF=1 measures stalls and frame times (perfprobe.h); scripts
    // read it as `perf`.
    if (PerfProbe::wanted()) {
        auto *probe = new PerfProbe(qobject_cast<QQuickWindow *>(engine.rootObjects().first()), &program, &app);
        context->setContextProperty("perf", probe);
    }

    // a1edit [open] FILE...: a project opens, media imports.
    QVariantList files;
    // Holding Alt (Alt+Shift for the cache too) while A1Edit starts, or
    // --reset, opens Reset Options before anything else.
    const Qt::KeyboardModifiers held = QGuiApplication::queryKeyboardModifiers();
    int reset = held & Qt::AltModifier ? (held & Qt::ShiftModifier ? 2 : 1) : 0;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == "open" && i == 1)
            continue;
        if (arg == "--reset") {
            reset = qMax(reset, 1);
            continue;
        }
        files.append(QFileInfo(arg).absoluteFilePath());
    }
    if (!files.isEmpty()) {
        engine.rootObjects().first()->setProperty("startedWithFile", true);
        project.openOrImport(files);
    }
    if (reset)
        engine.rootObjects().first()->setProperty("resetAtLaunch", reset);

    // A1EDIT_SCRIPT=steps.json replays input for interaction checks.
    if (const QString script = qEnvironmentVariable("A1EDIT_SCRIPT"); !script.isEmpty()) {
        // A script that can't be read fails the run rather than passing
        // with no steps.
        QFile file(script);
        QJsonParseError error{};
        // $SCRIPT_DIR in a step is the script's folder, for fixtures beside it.
        const QByteArray text = file.open(QIODevice::ReadOnly)
                                    ? file.readAll().replace("$SCRIPT_DIR", QFileInfo(script).absolutePath().toUtf8())
                                    : QByteArray();
        const QJsonDocument steps = file.isOpen() ? QJsonDocument::fromJson(text, &error) : QJsonDocument();
        if (!steps.isArray()) {
            qCritical("script: can't read %s (%s at %d)", qPrintable(script),
                      qPrintable(file.isOpen() ? error.errorString() : file.errorString()), int(error.offset));
            return 2;
        }
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        auto *driver = new ScriptDriver(window, &engine, steps.array(), &app);
        driver->start();
    }

    // A1EDIT_SCREENSHOT=out.png saves the window once it has settled and
    // quits; used for the README and for checking layouts offscreen.
    if (const QString shot = qEnvironmentVariable("A1EDIT_SCREENSHOT"); !shot.isEmpty()) {
        QTimer::singleShot(qEnvironmentVariableIntValue("A1EDIT_SCREENSHOT_DELAY") > 0
                               ? qEnvironmentVariableIntValue("A1EDIT_SCREENSHOT_DELAY") : 2500,
                           &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first()))
                window->grabWindow().save(shot);
            QCoreApplication::exit(0);
        });
    }

    // The memory gate's check, twice a second: over 85% of the RAM allowed
    // (or under 0.5 GB left on the system) turns pressure on, and it stays on
    // until use falls under 70%, so it doesn't flap.
    QTimer memoryWatch;
    memoryWatch.setInterval(500);
    QObject::connect(&memoryWatch, &QTimer::timeout, &app, [&] {
        const double used = Settings::usedRamGb(), allowed = prefs.availableRamGb(), free = Settings::freeSystemRamGb();
        const bool over = used > allowed * 0.85 || free < 0.5;
        const bool under = used < allowed * 0.70 && free > 1.0;
        if (!memoryPressure && over) {
            memoryPressure = true;
            applyPrefs();
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0)))
                window->releaseResources();
            engine.collectGarbage();
            emit project.message(QObject::tr("A1Edit is using %1 GB of the %2 GB it may use; it's keeping fewer frames and pictures in memory.")
                                     .arg(used, 0, 'f', 1).arg(allowed, 0, 'f', 1));
        } else if (memoryPressure && under) {
            memoryPressure = false;
            applyPrefs();
        }
    });
    memoryWatch.start();

    const int code = app.exec();
    gestureWatch->setAfterDrag({}); // the engine goes before the watch
    // Thumbnails still waiting are nobody's now; don't make the way out
    // wait for them (only for the ones being drawn).
    backgroundPool()->clear();
    // A preview render still going stops before the application it renders
    // with is torn down (it crashed on the way out).
    PreviewCache::instance()->shutdown();
    // The player goes before an analysis that's still running would call it.
    reframe::onAnalyzed({});
    // A quit in the first second finds Qt Multimedia still loading.
    mediaWarmup.waitForFinished();
    return code;
}
