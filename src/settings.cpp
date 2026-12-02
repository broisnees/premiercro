#include "settings.h"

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

Settings::Settings(const QString &file, QObject *parent)
    : QQmlPropertyMap(this, parent),
      m_file(file.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
                                  + "/premiercro/preferences.json"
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
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/premiercro";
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
        // Auto save
        {"autosaveEnabled", true},
        {"autosaveMinutes", 5},
        {"autosaveMaxVersions", 20},
        {"autosaveRecoverySeconds", 30},
        // Graphics (rendering)
        {"graphicsHardwareDecode", true},
        {"graphicsExportGpu", true},
        {"graphicsDefaultPreset", ""},
        // Export Frame remembers its folder, format and Import into Project.
        {"exportFrameFolder", ""},
        {"exportFrameFormat", "png"},
        {"exportFrameImport", false},
        // Labels
        // Label defaults per kind of item: a label index, or -1 for the
        // kind's own color.
        {"labelVideo", -1},
        {"labelAudio", -1},
        {"labelTitle", -1},
        {"labelSequence", -1},
        // Media
        {"mediaScaling", "fit"},
        {"mediaCreateProxies", false},
        {"mediaProxyHeight", 540},
        {"mediaProxyCodec", "h264"},
        {"mediaImportFolders", true},
        // Media cache
        {"mediaCacheLocation", cache},
        {"mediaCacheMaxGb", 20},
        // Memory
        {"memoryMaxDecoders", 10},
        {"memoryPrefetchFrames", 6},
        {"memoryThumbnailCache", 400},
        // Playback
        {"playbackPreroll", 2},
        {"playbackPostroll", 2},
        {"playbackStepLarge", 5},
        {"playbackResolution", 1},
        {"playbackLoop", false},
        // Timeline
        {"timelineVideoTransitionFrames", 30},
        {"timelineStillSeconds", 5},
        {"timelineTrackHeight", 44},
        {"timelineThumbnails", "none"},
        {"timelineWaveforms", true},
        {"timelineScroll", "page"},
        {"timelineSnapPlayhead", true},
        {"timelineShowNames", true},
        {"timelineBands", false},
        // Timeline Display Settings (wrench) and Timeline preferences
        {"timelineAudioBands", false},
        {"timelineDuplicateFrames", false},
        {"timelineThroughEdits", false},
        {"timelineClipMarkers", true},
        {"timelineSourceNames", false},
        {"timelineRectified", false},
        {"timelineLogWaveforms", true},
        {"timelineDynamicWaveforms", true},
        {"timelineTrimComposite", true},
        {"timelineAnimateHeights", true},
        {"timelineDisplayPresets", "[]"},
        {"timelineVideoHeader", QStringList{"syncLock", "lock", "output", "keyframes", "name"}},
        {"timelineAudioHeader", QStringList{"syncLock", "lock", "mute", "solo", "voiceOver", "keyframes", "name", "volume", "meter"}},
        {"timelineWorkArea", false},
        {"timelineMouseScroll", "horizontal"},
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
        {"trimNoModifier", false},
        {"trimShiftOverlapping", false},
        {"trimAddEdits", false},
        {"trimLoopFromPlayhead", false},
        // Labels: names and colors over Premiere's sixteen ([] keeps them),
        // and defaults for the kinds the four above don't cover.
        {"labelNames", QStringList()},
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
        {"transitionAudioDefault", "crossfade"}, // the Fit Clip answer to always use, "" asks
        {"generalLoadErrors", true},
        {"appearanceContrast", "normal"},
        {"autosaveSaveProject", false},
        {"mediaCacheManage", "size"},
        {"mediaCacheMaxDays", 90},
        {"memoryOptimize", "performance"},
        {"playbackAudioOffsetMs", 0},
        {"playbackBackgroundVideo", true},
        {"labelColors", QStringList()},
        {"labelBin", -1},
        {"labelMovie", -1},
        {"labelStill", -1},
        {"labelAdjustment", -1},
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
        {"programGuides", true},
        {"programGuidesLocked", false},
        {"programSnapGuides", true},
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
    // Only Premiercro's own cache folders, never anything else in there.
    bool ok = true;
    for (const QString &sub : QStringList{"waveforms", "thumbnails"} + (includeProxies ? QStringList{"proxies"} : QStringList{})) {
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
    for (const QString &sub : {QStringLiteral("waveforms"), QStringLiteral("thumbnails")}) {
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
        list.append(QVariantMap{{"id", QString::fromUtf8(device.id())}, {"name", device.description()}});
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
            {"created", info.birthTime().isValid() ? info.birthTime().toString("yyyy-MM-dd HH:mm") : QString()},
            {"folder", info.absolutePath()}, {"name", info.fileName()}};
}

static const QStringList kLabelKeys{"labelNames", "labelColors", "labelBin", "labelSequence", "labelVideo", "labelAudio",
                                    "labelMovie", "labelStill", "labelTitle", "labelAdjustment"};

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
    QJsonObject object{{"premiercroLabels", 1}};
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
    if (!object.contains("premiercroLabels"))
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
