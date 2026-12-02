// premiercro: a non-linear video editor in the shape of Premiere Pro.

#include "audioautotag.h"
#include "audiopreview.h"
#include "audiodecoder.h"
#include "cli.h"
#include "exporter.h"
#include "sequencesettings.h"
#include "focusguard.h"
#include "fx_reframe.h"

#include <QThreadPool>
#include "ffmpeg.h"
#include "mediapool.h"
#include "mediaviews.h"
#include "player.h"
#include "portalfilepicker.h"
#include "audiotap.h"
#include "previewcache.h"
#include "voiceover.h"
#include "programview.h"
#include "scopes.h"
#include "keymap.h"
#include "presetlibrary.h"
#include "clipops.h"
#include "project.h"
#include "proxymanager.h"
#include "mediajobs.h"
#include "settings.h"
#include "scriptdriver.h"
#include "session.h"
#include "theme.h"
#include "timeline.h"
#include "translator.h"

#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QFont>
#include <QJsonArray>
#include <QJsonDocument>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

int main(int argc, char *argv[])
{
    const bool command = cli::handles(argc, argv);
    // Commands never show a window. With a display they still connect to it,
    // which is what lets Vulkan render exports on the GPU; without one they
    // run offscreen and render on the CPU.
    if (command && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qEnvironmentVariableIsEmpty("DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName("premiercro");
    app.setApplicationVersion("0.1.0");
    ff::quietLogs();
    if (command)
        return cli::run(argc, argv);

    // Matches the window to premiercro.desktop, so the compositor and the
    // launcher pick up the installed icon.
    app.setDesktopFileName("premiercro");
    app.setWindowIcon(QIcon::fromTheme("premiercro", QIcon(":/icon.svg")));
    // Basic controls, styled by Premiercro's own components, and native text
    // rendering: hinted glyphs stay sharp at small sizes, where Qt Quick's
    // default distance-field text looks soft.
    QQuickStyle::setStyle("Basic");
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
    QFont font("Noto Sans");
    font.setPixelSize(11);
    font.setHintingPreference(QFont::PreferFullHinting);
    app.setFont(font);

    Translator translator;
    app.installTranslator(&translator);
    Theme theme;

    Settings prefs;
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
    // Finding out which encoders this ffmpeg and GPU can use takes a moment;
    // do it while the window loads rather than when Export opens.
    QThreadPool::globalInstance()->start([] { Exporter::availablePresets(); });
#ifdef PREMIERCRO_PORTAL
    PortalFilePicker portalPicker;
    FilePicker *picker = &portalPicker;
#else
    FilePicker *picker = nullptr;
#endif
    Session session(&pool, &timeline, &program, &source);
    PresetLibrary library(&timeline);
    ClipOps clipOps(&timeline, &pool);

    AudioAutoTagger autoTagger(&timeline);
    QObject::connect(&project, &Project::pathChanged, &autoTagger, &AudioAutoTagger::reset);

    // Preferences that reach into the engine.
    auto applyAudio = [&] {
        AudioOutputOptions audio;
        audio.deviceId = prefs.get("audioDevice").toByteArray();
        audio.bufferMs = prefs.get("audioBufferMs").toInt();
        audio.extendBuffer = prefs.get("audioExtendBuffer").toBool();
        audio.sampleRate = prefs.get("audioSampleRate").toInt();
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
    auto applyPrefs = [&] {
        RenderOptions options;
        options.hardwareDecode = prefs.get("graphicsHardwareDecode").toBool();
        options.fitToFrame = prefs.get("mediaScaling").toString() != "none";
        // Memory > Optimize rendering for Memory: fewer open decoders and
        // less read-ahead than the numbers below ask for.
        const bool lean = prefs.get("memoryOptimize").toString() == "memory";
        options.maxDecoders = qBound(2, prefs.get("memoryMaxDecoders").toInt(), lean ? 4 : 64);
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
        timeline.setAutomationThinning(prefs.get("audioThinLinear").toBool(),
                                       prefs.get("audioThinInterval").toBool() ? prefs.get("audioThinIntervalMs").toInt() : 0);
        program.setPrefetch(lean ? qMin(2, prefs.get("memoryPrefetchFrames").toInt()) : prefs.get("memoryPrefetchFrames").toInt());
        program.setScrubAudio(prefs.get("audioScrub").toBool());
        source.setScrubAudio(prefs.get("audioScrub").toBool());
        project.setAutosaveInterval(prefs.get("autosaveRecoverySeconds").toInt());
        project.setVersions(prefs.get("autosaveEnabled").toBool(), prefs.get("autosaveMinutes").toInt(),
                            prefs.get("autosaveMaxVersions").toInt());
        pool.setProperty("stillSeconds", prefs.get("timelineStillSeconds").toDouble());
        pool.setProperty("importFolders", prefs.get("mediaImportFolders").toBool());
        proxies.setHeight(prefs.get("mediaProxyHeight").toInt());
        proxies.setCodec(prefs.get("mediaProxyCodec").toString());
        Compositor::setCacheDirectory(prefs.cacheDirectory());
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
        timelinePrefs.stereoAsMono = prefs.get("timelineStereoMedia").toString() == "mono";
        timeline.setEditPrefs(timelinePrefs);
        program.setReturnToStart(prefs.get("timelineReturnToStart").toBool());
        for (Player *player : {&program, &source}) {
            player->setAudioOffset(prefs.get("playbackAudioOffsetMs").toInt());
            player->setBackgroundVideo(prefs.get("playbackBackgroundVideo").toBool());
        }
        project.setAutosaveProject(prefs.get("autosaveSaveProject").toBool());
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
    };
    QObject::connect(&timeline, &Timeline::stateChanged, &program, syncSequence);
    syncSequence();
    // A finished stabilize or Optical Flow render replaces what the monitors
    // drew; re-rendering the same scene picks it up.
    QObject::connect(MediaJobs::instance(), &MediaJobs::finished, &program, syncSequence);
    // So does a finished Auto Reframe analysis, which until then left the
    // clip centered.
    reframe::onAnalyzed([&program, syncSequence] { QMetaObject::invokeMethod(&program, syncSequence, Qt::QueuedConnection); });

    qmlRegisterType<ProgramView>("Premiercro", 1, 0, "ProgramView");
    qmlRegisterType<WaveformItem>("Premiercro", 1, 0, "Waveform");
    qmlRegisterType<ScopeItem>("Premiercro", 1, 0, "Scope");
    qmlRegisterSingletonInstance("Premiercro", 1, 0, "ScopeSource", ScopeSource::instance());
    qmlRegisterUncreatableType<Player>("Premiercro", 1, 0, "Player", "Players come from C++");
    qmlRegisterUncreatableType<FilePicker>("Premiercro", 1, 0, "FilePicker", "Pickers come from C++");

    app.installEventFilter(new FocusGuard(&app));
    QQmlApplicationEngine engine;
    engine.addImageProvider("thumb", new ThumbnailProvider);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QQmlContext *context = engine.rootContext();
    context->setContextProperty("translator", &translator);
    context->setContextProperty("theme", &theme);
    context->setContextProperty("previews", PreviewCache::instance());
    context->setContextProperty("audioTap", AudioTap::instance());
    context->setContextProperty("voiceOver", &voiceOver);
    context->setContextProperty("mediaPool", &pool);
    context->setContextProperty("timeline", &timeline);
    context->setContextProperty("project", &project);
    context->setContextProperty("program", &program);
    context->setContextProperty("source", &source);
    context->setContextProperty("exporter", &exporter);
    context->setContextProperty("sequencePresets", &sequencePresets);
    context->setContextProperty("picker", picker);
    context->setContextProperty("session", &session);
    context->setContextProperty("prefs", &prefs);
    context->setContextProperty("keymap", &keymap);
    context->setContextProperty("proxies", &proxies);
    context->setContextProperty("mediaJobs", MediaJobs::instance());
    context->setContextProperty("library", &library);
    context->setContextProperty("clipOps", &clipOps);
    context->setContextProperty("platformName", QGuiApplication::platformName());
    context->setContextProperty("qtVersion", QString::fromLatin1(qVersion()));
    // PREMIERCRO_RUN="edit.selectAll,window.effectControls" runs registered
    // commands once the window is up, for scripted checks and demos.
    context->setContextProperty("startupCommands", qEnvironmentVariable("PREMIERCRO_RUN").split(',', Qt::SkipEmptyParts));
    engine.load(QUrl("qrc:/qml/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // premiercro [open] FILE...: a project opens, media imports.
    QVariantList files;
    // Holding Alt (Alt+Shift for the cache too) while Premiercro starts, or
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

    // PREMIERCRO_SCRIPT=steps.json replays input for interaction checks.
    if (const QString script = qEnvironmentVariable("PREMIERCRO_SCRIPT"); !script.isEmpty()) {
        // A script that can't be read fails the run rather than passing
        // with no steps.
        QFile file(script);
        QJsonParseError error{};
        const QJsonDocument steps = file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll(), &error) : QJsonDocument();
        if (!steps.isArray()) {
            qCritical("script: can't read %s (%s at %d)", qPrintable(script),
                      qPrintable(file.isOpen() ? error.errorString() : file.errorString()), int(error.offset));
            return 2;
        }
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        auto *driver = new ScriptDriver(window, &engine, steps.array(), &app);
        driver->start();
    }

    // PREMIERCRO_SCREENSHOT=out.png saves the window once it has settled and
    // quits; used for the README and for checking layouts offscreen.
    if (const QString shot = qEnvironmentVariable("PREMIERCRO_SCREENSHOT"); !shot.isEmpty()) {
        QTimer::singleShot(qEnvironmentVariableIntValue("PREMIERCRO_SCREENSHOT_DELAY") > 0
                               ? qEnvironmentVariableIntValue("PREMIERCRO_SCREENSHOT_DELAY") : 2500,
                           &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first()))
                window->grabWindow().save(shot);
            QCoreApplication::exit(0);
        });
    }

    const int code = app.exec();
    // The player goes before an analysis that's still running would call it.
    reframe::onAnalyzed({});
    return code;
}
