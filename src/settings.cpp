#include "settings.h"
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
        // Audio hardware
        {"audioDevice", ""},
        {"audioBufferMs", 80},
        // Auto save
        {"autosaveEnabled", true},
        {"autosaveMinutes", 5},
        {"autosaveMaxVersions", 20},
        {"autosaveRecoverySeconds", 30},
        // Graphics (rendering)
        {"graphicsHardwareDecode", true},
        {"graphicsExportGpu", true},
        {"graphicsDefaultPreset", ""},
        // Labels
        {"labelVideo", 0},
        {"labelAudio", 5},
        {"labelTitle", 3},
        {"labelSequence", 7},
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
        // Workspaces: the one in use, each one's rearranged panels and frame
        // sizes as JSON, and the ones I've saved myself.
        {"workspaceName", "editing"},
        {"workspaceLayouts", "{}"},
        {"workspaceCustom", "[]"},
        // Trim
        {"trimLargeOffset", 5},
        // State
        {"recentProjects", QStringList()},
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
