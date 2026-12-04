#include "settings.h"
#include "apppaths.h"

#include <QCoreApplication>

#include <QJSValue>
#include <QDateTime>

#include <QAudioDevice>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMediaDevices>
#include <QSaveFile>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QProcess>
#include <QCryptographicHash>
#include <QSet>
#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

Settings::Settings(const QString &file, QObject *parent)
    : QQmlPropertyMap(this, parent),
      m_file(file.isEmpty() ? apppaths::writable(QStandardPaths::GenericConfigLocation)
                                  + "/a1edit/preferences.json"
                            : file)
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, &Settings::save);
    load();
}

Settings::~Settings()
{
    if (m_saveTimer.isActive())
        save();
}

QVariantMap Settings::defaults()
{
    const QString cache = apppaths::writable(QStandardPaths::GenericCacheLocation) + "/a1edit";
    return {
        // General
        {"generalStartup", "home"},
        {"generalTooltips", true},
        {"generalEventMessages", true},
        {"generalBinDoubleClick", "source"},
        // Appearance
        {"appearanceBrightness", 0},
        {"appearanceHighlight", "blue"},
        {"appearanceFontSize", 11},
        // Audio
        {"audioTransitionFrames", 30},
        {"audioScrub", true},
        {"audioMeterRange", 60},
        {"audioLargeVolumeStep", 6}, // dB for Shift+[ and Shift+]
        // Audio hardware
        {"audioDevice", ""},
        {"audioClass", "pulse"}, // Audio Hardware > Device Class: pulse, alsa or jack (AudioOut)
        {"audioBufferMs", 80},
        // The rest of Premiere's Audio and Audio Hardware pages. Mixdown is
        // how 5.1 folds to stereo: front, front + rear, front + LFE, or all.
        {"audioAutomatchSeconds", 1.0},
        {"audioMixdown", "all"},
        {"audioSourceMono", false},
        {"audioShuttlePitch", true},
        {"audioMuteInputRecording", true},
        {"audioRenderWithVideo", false},
        {"audioExtendBuffer", false},
        {"audioAutoTag", false},
        {"audioOverrideTags", false},
        {"audioThinLinear", true},
        {"audioThinInterval", false},
        {"audioThinIntervalMs", 20},
        {"audioWaveformsOnImport", true},
        {"audioDisabledEffects", QStringList()},
        {"audioInputDevice", ""},
        {"audioSampleRate", 48000},
        {"audioClock", "system"},
        {"audioOutputChannels", 2},
        {"audioMapLeft", 0},
        {"audioMapRight", 1},
        {"audioMixerHidden", QStringList()}, // Show/Hide Tracks: hidden track names
        {"audioMeterInputs", false},
        // Audio Track Mixer > Switch to Touch after Write.
        {"mixerTouchAfterWrite", false},
        // Auto save
        {"autosaveEnabled", true},
        {"autosaveMinutes", 5},
        {"autosaveMaxVersions", 20},
        {"autosaveRecoverySeconds", 30},
        // Graphics (rendering)
        {"graphicsHardwareDecode", true},
        {"graphicsExportGpu", true},
        {"graphicsInterfaceRenderer", "auto"}, // "gpu", "software"; read at startup (interfacebackend.h)
        {"graphicsDefaultPreset", ""},
        // Export Frame remembers its folder, format and Import into Project.
        {"exportFrameFolder", ""},
        {"exportFrameFormat", "png"},
        {"exportFrameImport", false},
        // Labels
        // Label defaults per kind of item: a label index, or -1 for the
        // kind's own color.
        {"labelVideo", 1}, // Iris, as Premiere
        {"labelAudio", 2},
        {"labelTitle", 7}, // Mango, as Premiere labels graphics
        {"labelSequence", 5},
        // Media
        {"mediaScaling", "fit"},
        {"mediaCreateProxies", false},
        {"mediaProxyHeight", 540},
        {"mediaProxyCodec", "h264"},
        {"mediaProxyWatermark", false},
        {"mediaProxyPresets", QVariantList()}, // saved {name, codec, height, watermark}
        {"mediaImportFolders", true},
        {"mediaImportImageSequence", false}, // Import's Image Sequence option
        // Media cache
        {"mediaCacheLocation", cache},
        {"mediaCacheMaxGb", 20},
        // Collaboration: my name on review notes, shared versions and
        // library items; the asset library's folder (empty: the default
        // one); live saving of team projects; my own media cache while a
        // production's is in use.
        {"collabAuthor", QString()},
        {"libraryFolder", QString()},
        {"teamAutoSaveSeconds", 20},
        {"productionSavedCache", QString()},
        // Memory
        {"memoryMaxDecoders", 10},
        {"memoryPrefetchFrames", 6},
        {"memoryThumbnailCache", 400},
        // Playback
        {"playbackPreroll", 2},
        {"playbackPostroll", 2},
        {"playbackStepLarge", 5},
        {"playbackResolution", 0}, // Auto
        {"playbackLoop", false},
        // Timeline
        {"timelineVideoTransitionFrames", 30},
        {"timelineStillSeconds", 5},
        {"timelineTrackHeight", 36}, // about Premiere's default track height
        {"timelineHeaderWidth", 208},
        {"timelineThumbnails", "head"},
        {"timelineWaveforms", true},
        {"timelineScroll", "page"},
        {"timelineSnapPlayhead", true},
        {"timelinePasteToTargets", true}, // Premiere pastes to the lowest targeted track
        {"timelineShowNames", true},
        // Show Audio Keyframes on, as in Premiere: audio clips carry their
        // volume line and keyframes to Ctrl-click. Video's opacity line
        // stays off: on a collapsed video track it runs through the middle
        // of the clip, where clips are grabbed to move them.
        {"timelineBands", false},
        // Timeline Display Settings (wrench) and Timeline preferences
        {"timelineAudioBands", true},
        {"timelineWaveformLabelColor", true},
        {"timelineDuplicateFrames", false},
        {"timelineThroughEdits", false},
        {"timelineClipMarkers", true},
        {"timelineSourceNames", false},
        // Voice-Over Record Settings (right-click a track's microphone)
        {"voiceOverName", "Voice-over"},
        {"voiceOverInputChannel", -1}, // -1 mixes every channel of the input
        {"voiceOverGain", 0.0},        // dB on the input
        {"voiceOverLatencyMs", 0},     // dropped from each take's start
        {"voiceOverCountdown", true},
        {"voiceOverPrerollOn", false},
        {"voiceOverPreroll", 2},
        {"voiceOverPostrollOn", false},
        {"voiceOverPostroll", 2},
        {"timelineVideoFades", true},
        {"timelineAudioFades", true},
        {"timelineAudioClipHeader", false}, // the name row on short audio tracks
        {"timelineAudioNames", true},
        {"timelineSoundBadges", true},
        {"timelineChannelLabels", true},
        {"timelineLabelsTrack", false},
        {"timelineFxBadges", true},
        {"timelineProxyBadges", false},
        {"timelineSequenceLabel", false},
        {"timelineRectified", false},
        {"timelineShowClipping", true},
        {"timelineAudioView", "waveform"}, // waveform, spectrogram, multi
        {"spectrogramScale", "log"},
        {"spectrogramScheme", "color"},
        {"spectrogramGain", 20},
        {"spectrogramRange", 80},
        {"spectrogramMinHz", 50},
        {"spectrogramMaxHz", 16000},
        {"spectrogramSize", 2048},
        {"timelineLogWaveforms", true},
        {"timelineDynamicWaveforms", true},
        {"timelineTrimComposite", true},
        {"timelineAnimateHeights", true},
        {"timelineDisplayPresets", "[]"},
        {"soundPresets", "[]"},
        {"audioPluginFolders", QStringList{}}, // Audio Plug-in Manager: extra LADSPA folders          // Essential Sound presets saved by the user: [{name, type, fx}]
        {"timelineVideoHeader", QStringList{"syncLock", "lock", "output", "keyframes", "name"}},
        {"timelineAudioHeader", QStringList{"syncLock", "lock", "mute", "solo", "voiceOver", "keyframes", "name", "volume", "meter"}},
        {"timelineWorkArea", false},
        {"timelineRulerNumbers", true},
#ifdef Q_OS_MACOS
        {"timelineMouseScroll", "vertical"}, // Premiere's defaults: vertical on macOS, horizontal elsewhere
#else
        {"timelineMouseScroll", "horizontal"},
#endif
        {"timelineFocusAfterEdit", true},
        {"timelineReturnToStart", true},
        {"timelineOutOfSync", true},
        {"timelinePlayAfterRender", false},
        {"timelineMismatchWarning", true},
        {"timelineMatchFrameIn", false},
        {"timelineRestoreSequences", true},
        {"timelineAutoTracks", true},
        {"timelineStereoMedia", "file"},
        {"markersRipple", false},
        {"ecLoopAudio", false},
        {"ecAudioPlayback", true},
        {"captionsMaxChars", 42},
        {"captionsMinSeconds", 0},
        {"captionsGapFrames", 0},
        {"captionsLines", 2},
        {"captionsSingleWord", false},
        {"trimNoModifier", false},
        {"trimShiftOverlapping", false},
        {"trimAddEdits", false},
        {"trimLoopFromPlayhead", false},
        // Labels: names and colors over Premiere's sixteen ([] keeps them),
        // and defaults for the kinds the four above don't cover.
        {"labelNames", QStringList()},
        {"toolsPinned", QVariantList()},
        // General, Appearance, Auto Save, Media Cache, Memory and Playback.
        {"generalOpenProject", "dialog"},
        {"timelineFitClip", ""},
        {"transitionVideoDefault", "dissolve"},
        {"mediaTimecode", "source"},
        {"mediaGrowingRefresh", true},
        {"mediaGrowingSeconds", 60},
        {"mediaGrowingResume", false},
        {"graphicsLigatures", true},
        {"graphicsHindiDigits", false},
        {"graphicsSmartQuotes", false},
        {"graphicsDirection", "ltr"},
        {"graphicsTextJoin", "round"},
        {"graphicsMiterLimit", 4},
        {"graphicsTextCap", "round"},
        {"graphicsBackgroundFill", "all"},
        {"graphicsShapeJoin", "miter"},
        {"graphicsShapeCap", "butt"},
        {"graphicsDefaultFont", "Noto Sans"},
        {"graphicsMissingFont", "Noto Sans"},
        {"graphicsEmojiFont", "Noto Color Emoji"},
        {"graphicsCaptionFont", "Noto Sans"}, // "source" uses the file's start timecode, "generate" counts from zero
        {"transitionAudioDefault", "constantPower"}, // Premiere's default crossfade
        {"generalLoadErrors", true},
        {"appearanceContrast", "normal"},
        {"autosaveSaveProject", false},
        {"mediaCacheManage", "size"},
        {"mediaCacheMaxDays", 90},
        {"memoryOptimize", "performance"},
        {"playbackAudioOffsetMs", 0},
        {"playbackBackgroundVideo", true},
        // The top bar's playback volume, 0..1, and its mute.
        {"playbackMonitorVolume", 1.0},
        {"playbackMonitorMute", false},
        {"monitorScrollBars", true},
        {"monitorEditOverlay", true},
        {"monitorShowMarkers_source", true},
        {"monitorShowMarkers_program", true},
        {"monitorRulerNumbers_source", false},
        {"monitorRulerNumbers_program", false},
        {"monitorTransport_source", true},
        {"monitorTransport_program", true},
        {"labelColors", QStringList()},
        {"labelBin", 7},
        {"labelMovie", 0}, // Violet: clips with picture and sound
        {"labelStill", 3},
        {"labelAdjustment", 3}, // Lavender
        // Workspaces: the one in use, each one's rearranged panels and frame
        // sizes as JSON, and the ones I've saved myself.
        {"workspaceName", "editing"},
        {"workspaceLayouts", "{}"},
        {"workspaceCustom", "[]"},
        {"workspaceOrder", "[]"},       // Edit Workspaces: menu order and hidden ones
        {"workspaceHidden", "[]"},
        {"workspaceFromProjects", false}, // Import Workspace from Projects
        {"timecodePanel", ""},          // the Timecode panel's layers, as JSON
        // Trim
        {"trimLargeOffset", 5},
        // Language: a catalog code, or empty to follow Omarchy and the system.
        {"generalLanguage", ""},
        // Monitor transport buttons (Button Editor), in order; "spacer" is a gap.
        {"monitorSourceButtons", QStringList{"markIn", "markOut", "spacer", "goIn", "stepBack", "play", "stepForward", "goOut",
                                             "spacer", "insert", "overwrite", "loop", "proxy"}},
        {"monitorProgramButtons", QStringList{"markIn", "markOut", "spacer", "goIn", "stepBack", "play", "stepForward", "goOut",
                                              "spacer", "lift", "extract", "exportFrame", "loop", "safe", "proxy"}},
        // Program Monitor rulers and guides (View menu).
        {"programRulers", false},
        {"monitorAspectCorrection", true},
        // Audio Meters panel menu.
        {"meterRange", 60},
        {"timelineShowMix", true},
        {"timelineNestSequences", true},
        // Monitor Overlays: what each corner shows, per monitor.
        {"monitorOverlays", false},
        {"overlaySettings", QVariantMap{{"topLeft", "name"}, {"topRight", "timecode"}, {"bottomLeft", "none"},
                                        {"bottomRight", "duration"}, {"opacity", 70}, {"size", 14}, {"playback", true}}},
        // Export > Metadata > Export Template: saved sets of the metadata
        // fields, by name.
        {"exportTemplates", QVariantMap{}},
        {"meterPeaks", "dynamic"},
        {"meterValleys", false},
        {"meterRms", false},            // an RMS bar inside each peak bar
        {"meterBallistics", "digital"}, // digital, ppm, vu, k14, k20
        {"meterDecay", 45},             // dB/s, digital
        {"meterLoudness", true},        // short-term LUFS and true peak under the meters
        {"meterGradient", true},
        {"meterSolo", true},
        {"monitorDroppedFrames", false},
        {"programGuides", true},
        {"guideTemplates", QVariantList()},
        {"projectMulticamThumbs", "grid"},
        {"captions708Wide", false},
        {"lumetriFaceDetection", true},
        {"maskTrackMethod", 0},
        {"maskTrackPreview", false},
        {"brawSdkPath", ""},
        {"r3dSdkPath", ""},
        {"programGuidesLocked", false},
        {"programSnapGuides", true},
        {"programGrid", false},       // View > Show Grid over the Program Monitor's frame
        {"programGridDivisions", 8},  // its rows; columns are square, from the center
        // ---- Premiere 25 pages, beyond the keys above ----
        // General: double-clicking a bin (plain, with Ctrl, with Alt) opens
        // it in place, in a new tab or in a new window; a project file
        // opens here or in a new window.
        {"generalBinOpen", "place"},
        {"generalBinOpenCtrl", "tab"},
        {"generalBinOpenAlt", "window"},
        {"generalProjectOpen", "here"},
        {"generalProjectOpenAlt", "window"},
        {"generalRichTooltips", true},
        {"generalWorkspaceResetWarning", true},
        {"generalCompatibilityCheck", true},
        {"generalProjectTabLabels", true},
        {"generalMaskTrackerPreview", true},
        // Appearance: darkest, dark or light.
        {"appearanceTheme", "dark"},
        // Audio
        {"audioMultithreadWaveforms", false},
        {"audioEditorRenderTo", "original"}, // Render Edit in Audio Editor files to: "scratch" or "original"
        {"compositorCommand", ""},           // Edit in Compositor's command line ({source}, {output}...), empty opens the folder
        {"audioEditorCommand", ""},          // the audio editor to open, empty for the system's default
        // Audio Hardware
        {"audioForceDocumentRate", false},
        // Auto Save: a backup copy in a second folder (a synced drive) with each version.
        {"autosaveBackup", false},
        {"autosaveBackupFolder", ""},
        // Color
        {"colorDisplayManagement", false},
        {"colorExtendedRange", false},
        {"colorWheelSensitivity", 1.0},      // Color Control Options
        {"colorDoubleClickReset", true},
        {"colorWheelNumbers", false},
        {"colorHud", true},                  // Heads-up Display Options
        {"colorHudPosition", "topLeft"},
        {"colorHudOpacity", 0.85},
        {"colorHudSeconds", 1.5},
        {"colorHudPixel", true},
        // Labels
        {"labelCaptions", 7},
        // Media
        {"mediaIndeterminateFps", 29.97},
        {"mediaFrameCount", "0"},            // "0", "1" or "timecode"
        {"mediaWriteXmpId", false},
        {"mediaContentCredentials", true},
        {"mediaWriteMarkersXmp", false},
        {"mediaXmpLinking", false},
        {"mediaShowIxml", false},
        {"mediaIncludeCaptions", true},
        {"mediaEnableProxies", false},
        {"mediaAllowDuplicates", false},
        {"mediaProjectFolder", false},
        {"mediaHideDependent", false},
        {"mediaProresHardware", true},
        // Media Analysis & Transcription
        {"analysisCache", "mediaCache"},      // mediaCache, nextToMedia, none
        {"analysisOnImport", true},
        {"transcribeAuto", false},
        {"transcribeScope", "sequence"},      // sequence, all
        {"transcribeSpeakers", "none"},       // none, auto
        {"transcribeSkipSilence", true},      // whisper-cli --vad, else an energy gate
        {"transcribeAutoLanguage", false},
        {"transcribeLanguage", "en"},
        {"transcribeCommand", ""},            // a whisper CLI, found on PATH when empty
        {"transcribeModel", ""},
        // Text panel: pauses this long or longer show as […].
        {"transcriptPauseSeconds", 1.0},              // whisper.cpp model file (or Whisper model name); found when empty
        // Media Cache
        {"mediaCacheDatabase", ""},           // empty keeps the index with the cache files
        {"mediaCacheNextToMedia", false},
        // Memory: RAM left to other programs; the rest bounds A1Edit's caches.
        {"memoryReservedGb", 4},
        // Playback
        {"playbackPauseQueue", true},
        {"playbackTransmit", false},
        {"transmitVideo", true},
        {"transmitOffsetMs", 0},
        {"transmitScreen", ""},
        {"transmitFullScreen", true},
        // Timeline: the units the default durations are typed in, and how
        // each kind of audio file lands on tracks.
        {"timelineVideoTransitionUnit", "frames"},
        {"audioTransitionUnit", "frames"},
        {"timelineStillUnit", "seconds"},
        {"timelineMonoMedia", "file"},
        {"timeline51Media", "file"},
        {"timelineMultiMonoMedia", "file"},
        // Trim
        {"trimAudioLargeOffset", 100},
        // State
        {"recentProjects", QStringList()},
        {"recentImports", QStringList()},     // File > Import Recent File, newest first
        {"workspaceLayout", QVariantMap()},
    };
}

void Settings::load()
{
    const QVariantMap base = defaults();
    QVariantMap saved;
    QFile file(m_file);
    if (file.open(QIODevice::ReadOnly))
        saved = QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
    for (auto it = base.begin(); it != base.end(); ++it) {
        QVariant value = saved.value(it.key(), it.value());
        // A saved value of the wrong kind (hand edits, old versions) loses.
        if (it.value().typeId() == QMetaType::Bool && value.typeId() != QMetaType::Bool)
            value = it.value();
        insert(it.key(), value);
    }
}

void Settings::save()
{
    const QVariantMap base = defaults();
    QJsonObject object;
    for (const QString &key : keys())
        if (value(key) != base.value(key))
            object.insert(key, QJsonValue::fromVariant(value(key)));
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile file(m_file);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(object).toJson());
        file.commit();
    }
}

QVariant Settings::updateValue(const QString &key, const QVariant &input)
{
    m_saveTimer.start();
    QMetaObject::invokeMethod(this, [this, key] {
        emit changed(key);
        if (key == "mediaCacheLocation")
            emit cacheDirectoryChanged();
    }, Qt::QueuedConnection);
    return input;
}

void Settings::set(const QString &key, const QVariant &input)
{
    // JS arrays and objects come wrapped in a QJSValue; store plain values
    // so they save to JSON and compare.
    const QVariant v = input.metaType() == QMetaType::fromType<QJSValue>() ? input.value<QJSValue>().toVariant() : input;
    if (value(key) == v)
        return;
    insert(key, v);
    updateValue(key, v);
}

void Settings::resetAll()
{
    const QVariantMap base = defaults();
    for (auto it = base.begin(); it != base.end(); ++it)
        if (it.key() != "recentProjects")
            set(it.key(), it.value());
}

void Settings::resetKeys(const QStringList &keyList)
{
    const QVariantMap base = defaults();
    for (const QString &key : keyList)
        if (base.contains(key))
            set(key, base.value(key));
}

void Settings::addRecent(const QString &path)
{
    QStringList list = value("recentProjects").toStringList();
    list.removeAll(path);
    list.prepend(path);
    set("recentProjects", list.mid(0, 12));
}

void Settings::removeRecent(const QString &path)
{
    QStringList list = value("recentProjects").toStringList();
    list.removeAll(path);
    set("recentProjects", list);
}

QString Settings::cacheDirectory() const
{
    return value("mediaCacheLocation").toString();
}

qint64 Settings::cacheSize() const
{
    qint64 total = 0;
    QDirIterator it(cacheDirectory(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        total += it.nextFileInfo().size();
    return total;
}

bool Settings::clearCache(bool includeProxies)
{
    // Only A1Edit's own cache folders, never anything else in there.
    bool ok = true;
    for (const QString &sub : QStringList{"waveforms", "thumbnails", "conformed"} + (includeProxies ? QStringList{"proxies"} : QStringList{})) {
        QDir directory(cacheDirectory() + "/" + sub);
        if (directory.exists())
            ok &= directory.removeRecursively();
    }
    return ok;
}

int Settings::pruneCache()
{
    const QString mode = value("mediaCacheManage").toString();
    if (mode == "never")
        return 0;
    QFileInfoList files;
    for (const QString &sub : {QStringLiteral("waveforms"), QStringLiteral("thumbnails"), QStringLiteral("conformed")}) {
        QDirIterator it(cacheDirectory() + "/" + sub, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            files.append(it.nextFileInfo());
    }
    std::sort(files.begin(), files.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() < b.lastModified(); });
    int removed = 0;
    if (mode == "age") {
        const QDateTime cutoff = QDateTime::currentDateTime().addDays(-qMax(1, value("mediaCacheMaxDays").toInt()));
        for (const QFileInfo &file : std::as_const(files))
            if (file.lastModified() < cutoff && QFile::remove(file.absoluteFilePath()))
                ++removed;
        return removed;
    }
    // Over the size limit: the oldest go first. The limit counts the
    // whole cache folder, proxies and previews too, but only these go.
    const qint64 limit = qint64(qMax(1.0, value("mediaCacheMaxGb").toDouble()) * 1e9);
    qint64 total = cacheSize();
    for (const QFileInfo &file : std::as_const(files)) {
        if (total <= limit)
            break;
        if (QFile::remove(file.absoluteFilePath())) {
            total -= file.size();
            ++removed;
        }
    }
    return removed;
}

QVariantList Settings::audioOutputs() const
{
    QVariantList list{QVariantMap{{"id", ""}, {"name", tr("System Default")}}};
    for (const QAudioDevice &device : QMediaDevices::audioOutputs())
        list.append(QVariantMap{{"id", QString::fromUtf8(device.id())}, {"name", device.description()}});
    return list;
}

QVariantList Settings::audioInputs() const
{
    QVariantList list{QVariantMap{{"id", ""}, {"name", tr("System Default")}}};
    for (const QAudioDevice &device : QMediaDevices::audioInputs())
        list.append(QVariantMap{{"id", QString::fromUtf8(device.id())}, {"name", device.description()},
                                {"channels", qMax(1, device.maximumChannelCount())}});
    // System Default: the default device's channels.
    list[0] = QVariantMap{{"id", ""}, {"name", tr("System Default")},
                          {"channels", qMax(1, QMediaDevices::defaultAudioInput().maximumChannelCount())}};
    return list;
}

QVariantMap Settings::audioOutputInfo(const QString &id) const
{
    QAudioDevice device = QMediaDevices::defaultAudioOutput();
    for (const QAudioDevice &candidate : QMediaDevices::audioOutputs())
        if (!id.isEmpty() && candidate.id() == id.toUtf8())
            device = candidate;
    if (device.isNull())
        return {{"channels", 2}, {"minRate", 48000}, {"maxRate", 48000}, {"name", tr("No output")}};
    return {{"channels", qMax(2, device.maximumChannelCount())}, {"minRate", device.minimumSampleRate()},
            {"maxRate", device.maximumSampleRate()}, {"name", device.description()}};
}

QString Settings::audioDeviceClass()
{
#if defined(Q_OS_LINUX)
    // Qt 6.9 reaches the sound server through PulseAudio's API; on most
    // current desktops that is PipeWire's pulse server underneath.
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!runtime.isEmpty() && QFileInfo::exists(runtime + "/pipewire-0"))
        return tr("PipeWire (through PulseAudio)");
    return tr("PulseAudio");
#elif defined(Q_OS_MACOS)
    return tr("CoreAudio");
#elif defined(Q_OS_WIN)
    return tr("Windows Audio (WASAPI)");
#else
    return tr("System Audio");
#endif
}

QVariantMap Settings::fileDetails(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists())
        return {};
    return {{"size", double(info.size())}, {"modified", info.lastModified().toString("yyyy-MM-dd HH:mm")},
            {"modifiedMs", double(info.lastModified().toMSecsSinceEpoch())},
            {"created", info.birthTime().isValid() ? info.birthTime().toString("yyyy-MM-dd HH:mm") : QString()},
            {"folder", info.absolutePath()}, {"name", info.fileName()}};
}

static const QStringList kLabelKeys{"labelNames", "labelColors", "labelBin", "labelSequence", "labelVideo", "labelAudio",
                                    "labelMovie", "labelStill", "labelTitle", "labelAdjustment", "labelCaptions"};

QString Settings::labelPresetFolder() const
{
    const QString folder = QFileInfo(m_file).absolutePath() + "/label-presets";
    QDir().mkpath(folder);
    return folder;
}

QStringList Settings::labelPresets() const
{
    QStringList names;
    for (const QFileInfo &info : QDir(labelPresetFolder()).entryInfoList({"*.json"}, QDir::Files, QDir::Name))
        names.append(info.completeBaseName());
    return names;
}

bool Settings::saveLabelPreset(const QString &name)
{
    QString clean = name.trimmed();
    clean.replace(QRegularExpression(R"([/\\:*?"<>|])"), "-");
    if (clean.isEmpty())
        return false;
    QJsonObject object{{"a1editLabels", 1}};
    for (const QString &key : kLabelKeys)
        object.insert(key, QJsonValue::fromVariant(value(key)));
    QDir().mkpath(labelPresetFolder());
    QSaveFile file(labelPresetFolder() + "/" + clean + ".json");
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(object).toJson());
    return file.commit();
}

bool Settings::loadLabelPreset(const QString &pathOrName)
{
    const QString path = pathOrName.contains('/') ? pathOrName : labelPresetFolder() + "/" + pathOrName + ".json";
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    if (!object.contains("a1editLabels"))
        return false;
    for (const QString &key : kLabelKeys)
        if (object.contains(key))
            set(key, object.value(key).toVariant());
    return true;
}

bool Settings::fileExists(const QString &path)
{
    return QFileInfo::exists(path);
}

bool Settings::deleteLabelPreset(const QString &name)
{
    return !name.isEmpty() && QFile::remove(labelPresetFolder() + "/" + name + ".json");
}

double Settings::installedRamGb()
{
#if defined(Q_OS_LINUX)
    QFile meminfo("/proc/meminfo");
    if (meminfo.open(QIODevice::ReadOnly)) {
        const QString text = QString::fromLatin1(meminfo.readAll());
        const QRegularExpressionMatch m = QRegularExpression(R"(MemTotal:\s+(\d+)\s+kB)").match(text);
        if (m.hasMatch())
            return m.captured(1).toDouble() / (1024.0 * 1024.0);
    }
#elif defined(Q_OS_UNIX)
    const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGE_SIZE);
    if (pages > 0 && size > 0)
        return double(pages) * double(size) / (1024.0 * 1024.0 * 1024.0);
#endif
    return 8;
}

double Settings::usedRamGb()
{
#if defined(Q_OS_LINUX)
    QFile statm("/proc/self/statm");
    if (statm.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> fields = statm.readAll().split(' ');
        if (fields.size() > 1)
            return fields[1].toDouble() * double(sysconf(_SC_PAGE_SIZE)) / (1024.0 * 1024.0 * 1024.0);
    }
#endif
    return 0;
}

double Settings::freeSystemRamGb()
{
#if defined(Q_OS_LINUX)
    QFile meminfo("/proc/meminfo");
    if (meminfo.open(QIODevice::ReadOnly)) {
        const QString text = QString::fromLatin1(meminfo.readAll());
        const QRegularExpressionMatch m = QRegularExpression(R"(MemAvailable:\s+(\d+)\s+kB)").match(text);
        if (m.hasMatch())
            return m.captured(1).toDouble() / (1024.0 * 1024.0);
    }
#endif
    return installedRamGb();
}

double Settings::availableRamGb() const
{
    return qMax(1.0, installedRamGb() - value("memoryReservedGb").toDouble());
}

QString Settings::findProgram(const QStringList &names)
{
    for (const QString &name : names) {
        // The Windows and macOS packages ship ffmpeg beside the binary, and
        // that copy does run: QProcess::start("ffmpeg") resolves it, because
        // CreateProcess searches the application's own directory before PATH.
        // findExecutable() reads PATH only, so without this a bundled ffmpeg
        // is reported missing while every ffmpeg job keeps working -- the
        // startup compatibility report then tells people to install a program
        // they already have. Passing the directory explicitly keeps the
        // PATHEXT handling that appends .exe on Windows.
        QString found = QStandardPaths::findExecutable(name, {QCoreApplication::applicationDirPath()});
        if (found.isEmpty())
            found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty())
            return found;
    }
    return {};
}

QVariantList Settings::compatibilityIssues()
{
    QVariantList issues;
    if (findProgram({"ffmpeg"}).isEmpty())
        issues.append(QVariantMap{{"title", tr("ffmpeg isn't installed")},
                                  {"detail", tr("Proxies, ingest transcodes, render previews and some exports run the ffmpeg program. Install it from your package manager.")}});
    if (findProgram({"ffprobe"}).isEmpty() && !findProgram({"ffmpeg"}).isEmpty())
        issues.append(QVariantMap{{"title", tr("ffprobe isn't installed")}, {"detail", tr("Some media details are read with ffprobe.")}});
    const double ram = installedRamGb();
    if (ram < 8)
        issues.append(QVariantMap{{"title", tr("Low memory: %1 GB").arg(ram, 0, 'f', 1)},
                                  {"detail", tr("8 GB or more is recommended for HD editing; 16 GB for 4K. Lower Memory > RAM reserved for other applications, or use proxies.")}});
    if (QAudioDevice output = QMediaDevices::defaultAudioOutput(); output.isNull())
        issues.append(QVariantMap{{"title", tr("No audio output device")}, {"detail", tr("Playback will be silent. Check Preferences > Audio Hardware.")}});
    const QStorageInfo cacheDisk(apppaths::writable(QStandardPaths::GenericCacheLocation));
    if (cacheDisk.isValid() && cacheDisk.bytesAvailable() < qint64(5) * 1024 * 1024 * 1024)
        issues.append(QVariantMap{{"title", tr("Little free disk space for the media cache")},
                                  {"detail", tr("%1 GB free on %2. Previews and proxies need room; choose another Media Cache location.")
                                                 .arg(cacheDisk.bytesAvailable() / 1e9, 0, 'f', 1).arg(cacheDisk.rootPath())}});
    return issues;
}

bool Settings::openSoundSettings()
{
    // The desktop's own mixer first, then the common standalone ones.
    const QList<QStringList> candidates{{"pavucontrol"}, {"pwvucontrol"}, {"helvum"},
                                        {"gnome-control-center", "sound"}, {"systemsettings", "kcm_pulseaudio"},
                                        {"xfce4-pulseaudio-plugin"}};
    for (const QStringList &command : candidates)
        if (!findProgram({command.first()}).isEmpty() && QProcess::startDetached(command.first(), command.mid(1)))
            return true;
    return false;
}

int Settings::deleteCacheFiles(bool unusedOnly, const QStringList &keep)
{
    if (!unusedOnly) {
        int count = 0;
        for (const QString &sub : {QStringLiteral("waveforms"), QStringLiteral("thumbnails"), QStringLiteral("analysis"), QStringLiteral("conformed")}) {
            QDirIterator it(cacheDirectory() + "/" + sub, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext())
                if (QFile::remove(it.next()))
                    ++count;
        }
        return count;
    }
    // Waveform and conformed files are named by the media path's hash
    // (conformed ones add "-<rate>"); keep those still used.
    QSet<QString> used;
    for (const QString &path : keep)
        used.insert(QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex().left(24)));
    int count = 0;
    for (const QString &sub : {QStringLiteral("waveforms"), QStringLiteral("analysis"), QStringLiteral("conformed")}) {
        QDirIterator it(cacheDirectory() + "/" + sub, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo file = it.nextFileInfo();
            if (!used.contains(file.completeBaseName().left(24)) && QFile::remove(file.absoluteFilePath()))
                ++count;
        }
    }
    return count;
}

bool Settings::openInNewWindow(const QString &path)
{
    return QProcess::startDetached(QCoreApplication::applicationFilePath(), {path});
}

QVariant Settings::readJsonFile(const QString &path) const
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024)
        return {};
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError)
        return {};
    return document.toVariant();
}

bool Settings::writeJsonFile(const QString &path, const QVariant &value) const
{
    QVariant plain = value;
    if (plain.canConvert<QJSValue>())
        plain = plain.value<QJSValue>().toVariant();
    const QJsonDocument document = QJsonDocument::fromVariant(plain);
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(document.toJson()) >= 0 && file.commit();
}
