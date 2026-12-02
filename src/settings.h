#pragma once

#include <QQmlPropertyMap>
#include <QTimer>
#include <QVariantMap>

// Preferences, readable and writable from QML as `prefs.timelineTrackHeight`.
// Every key has a default here; only values that differ are saved, to
// ~/.config/premiercro/preferences.json, a moment after the last change.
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
    Q_INVOKABLE void addRecent(const QString &path);
    Q_INVOKABLE void removeRecent(const QString &path);
    Q_INVOKABLE qint64 cacheSize() const;
    Q_INVOKABLE bool clearCache(bool includeProxies);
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
