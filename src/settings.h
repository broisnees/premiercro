#pragma once

#include <QQmlPropertyMap>
#include <QTimer>
#include <QVariantMap>

// Preferences, readable and writable from QML as `prefs.timelineTrackHeight`.
// Every key has a default here; only values that differ are saved, to
// ~/.config/a1edit/preferences.json, a moment after the last change.
class Settings : public QQmlPropertyMap {
    Q_OBJECT
    Q_PROPERTY(QString cacheDirectory READ cacheDirectory NOTIFY cacheDirectoryChanged)

public:
    explicit Settings(const QString &file = {}, QObject *parent = nullptr);
    ~Settings() override;

    static QVariantMap defaults();
    QVariant get(const QString &key) const { return value(key); }
    QString cacheDirectory() const;

    Q_INVOKABLE void set(const QString &key, const QVariant &value);
    Q_INVOKABLE void resetAll();
    Q_INVOKABLE void resetKeys(const QStringList &keys);
    // A key's built-in value, for "Reset" buttons that work on a draft.
    Q_INVOKABLE static QVariant defaultValue(const QString &key) { return defaults().value(key); }
    // A small JSON file for QML (guide templates, say): its value, or
    // undefined when it can't be read; writing replaces it atomically.
    Q_INVOKABLE QVariant readJsonFile(const QString &path) const;
    Q_INVOKABLE bool writeJsonFile(const QString &path, const QVariant &value) const;
    Q_INVOKABLE void addRecent(const QString &path);
    Q_INVOKABLE void removeRecent(const QString &path);
    Q_INVOKABLE qint64 cacheSize() const;
    Q_INVOKABLE bool clearCache(bool includeProxies);
    // Media Cache management: drops waveform and thumbnail files older
    // than the day limit, or the oldest past the size limit, as
    // Preferences says. Returns how many files went.
    Q_INVOKABLE int pruneCache();
    Q_INVOKABLE QVariantList audioOutputs() const;
    Q_INVOKABLE QVariantList audioInputs() const;
    // An output's channel count and sample rate range, for Audio Hardware.
    Q_INVOKABLE QVariantMap audioOutputInfo(const QString &id) const;
    // The sound server Qt Multimedia talks to: "PulseAudio" or "PipeWire
    // (PulseAudio)" on Linux, and the platform's own elsewhere.
    Q_INVOKABLE static QString audioDeviceClass();
    Q_INVOKABLE static bool fileExists(const QString &path);
    // Size, dates and folder of a file, for the Metadata panel.
    Q_INVOKABLE static QVariantMap fileDetails(const QString &path);
    // Label color presets (Preferences > Labels): the label names, colors
    // and defaults saved as a JSON file in the presets folder, listed by
    // name, applied by name or imported from any file.
    Q_INVOKABLE QString labelPresetFolder() const;
    Q_INVOKABLE QStringList labelPresets() const;
    Q_INVOKABLE bool saveLabelPreset(const QString &name);
    Q_INVOKABLE bool loadLabelPreset(const QString &pathOrName);
    Q_INVOKABLE bool deleteLabelPreset(const QString &name);

    // Memory: the machine's RAM in GB, and what A1Edit may use after
    // Preferences reserves some for other programs.
    Q_INVOKABLE static double installedRamGb();
    Q_INVOKABLE double availableRamGb() const;
    // Memory A1Edit is using now (resident), in GB.
    Q_INVOKABLE static double usedRamGb();
    // Memory the rest of the system could still give, in GB.
    Q_INVOKABLE static double freeSystemRamGb();
    // Startup checks (General > Show system compatibility issues): what
    // this system lacks that A1Edit uses, each {title, detail}.
    Q_INVOKABLE static QVariantList compatibilityIssues();
    // Audio Hardware > Settings…: the desktop's sound settings, if one is
    // installed. False when none was found.
    Q_INVOKABLE static bool openSoundSettings();
    // Media Cache > Delete…: cache files for media not in `keep` (unused),
    // or all of them. Returns how many went.
    Q_INVOKABLE int deleteCacheFiles(bool unusedOnly, const QStringList &keep);
    // A program beside the A1Edit binary or on PATH, or empty.
    Q_INVOKABLE static QString findProgram(const QStringList &names);
    // General > Projects > Open in new window: a second A1Edit with
    // `path`. False if it couldn't start.
    Q_INVOKABLE static bool openInNewWindow(const QString &path);

signals:
    void changed(const QString &key);
    void cacheDirectoryChanged();

protected:
    QVariant updateValue(const QString &key, const QVariant &input) override;

private:
    void load();
    void save();

    QString m_file;
    QTimer m_saveTimer;
};
