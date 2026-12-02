#pragma once

#include "compositor.h"
#include "timelinestate.h"

#include <QObject>
#include <QVariantList>
#include <atomic>
#include <functional>

class QThread;

// Renders the sequence (or its In to Out range) and hands the frames and the
// mixed sound to the ffmpeg binary for encoding, writing to a hidden partial
// file that is renamed into place only when encoding succeeds.
class Exporter : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString status READ status NOTIFY progressChanged)
    Q_PROPERTY(QVariantList presets READ presets CONSTANT)

public:
    struct Preset {
        QString id;
        QString label;
        QString extension;
        QString encoder;
        bool hardware = false;
        QString kind = "video"; // video, image (numbered frames in a folder), audio
        QString group;          // the Format menu's section
    };
    // What Export Settings can change from the sequence: 0 keeps the
    // sequence's size and rate; videoKbps 0 encodes by quality instead of
    // to a bitrate.
    struct Settings {
        int width = 0;
        int height = 0;
        int fpsNum = 0;
        int fpsDen = 1;
        QString quality = "high"; // draft, good, high, best
        int videoKbps = 0;
        int audioKbps = 320;
        bool sidecarCaptions = false; // also write the captions as an .srt beside the file
        bool usePreviews = false;     // take frames from current render previews
        static Settings fromMap(const QVariantMap &map);
    };

    explicit Exporter(QObject *parent = nullptr);
    ~Exporter() override;

    bool running() const { return m_running; }
    double progress() const { return m_progress; }
    QString status() const { return m_status; }
    QVariantList presets() const;

    void setScene(const SequenceSet &scene) { m_scene = scene; }
    void setRenderOptions(const RenderOptions &options) { m_options = options; }
    void setPreferGpu(bool on) { m_preferGpu = on; }
    Q_INVOKABLE void start(const QString &path, const QString &presetId, bool useInOut, const QVariantMap &settings = {});
    // The ffmpeg arguments a preset encodes with, for display and tests.
    static QStringList encodeArguments(const Preset &preset, const Settings &settings);
    // What the dialog shows under the settings: size, rate, codec, estimate.
    Q_INVOKABLE QString summary(const QString &presetId, const QVariantMap &settings, double seconds) const;
    Q_INVOKABLE void cancel() { m_cancel = true; }
    Q_INVOKABLE QString extensionFor(const QString &presetId) const;
    Q_INVOKABLE QString defaultPreset() const;

    static QList<Preset> availablePresets();
    // Synchronous; used by the worker thread and the command line.
    // `progress` gets 0..1 and returns false to cancel.
    // `renderer` gets "GPU" or "CPU" so callers can say which one ran.
    static bool run(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                    const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                    const RenderOptions &options, QString *renderer, const Settings &settings);
    static bool run(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                    const std::function<bool(double)> &progress, QString *error, bool preferGpu = true,
                    const RenderOptions &options = {}, QString *renderer = nullptr)
    {
        return run(scene, from, to, path, presetId, progress, error, preferGpu, options, renderer, Settings());
    }

signals:
    void runningChanged();
    void progressChanged();
    void finished(bool ok, const QString &path, const QString &message);

private:
    SequenceSet m_scene;
    RenderOptions m_options;
    bool m_preferGpu = true;
    QThread *m_thread = nullptr;
    std::atomic<bool> m_cancel{false};
    bool m_running = false;
    double m_progress = 0;
    QString m_status;
};
