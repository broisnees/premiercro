#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QRectF>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <QVector>
#include <memory>

#include "screenfx.h"

class MediaPool;
class Timeline;
class QSocketNotifier;
class QLocalSocket;

// The built-in screen recorder. On Linux it asks the desktop portal
// (org.freedesktop.portal.ScreenCast over D-Bus) for a monitor, window or
// area, which the portal's own picker offers, and records the PipeWire
// stream it hands back. GStreamer reads the screen, microphone, system
// audio and webcam into one Matroska stream on one clock, and ffmpeg splits
// it into a file per source as it arrives, so the tracks stay in sync.
// Pausing ends a segment; stopping joins the segments. While recording,
// the cursor's path (and, where /dev/input can be read, clicks and keys) go
// to a sidecar next to the recording for Cursor and Clicks, Keystrokes and
// auto zoom.
class Recorder : public QObject {
    Q_OBJECT
    // idle, selecting (the portal's picker is up), countdown, recording,
    // paused, finishing
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(double elapsed READ elapsed NOTIFY tick)
    Q_PROPERTY(int countdown READ countdown NOTIFY tick)
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)
    // Whether clicks and keys can be read (/dev/input), for the dialog.
    Q_PROPERTY(bool inputEvents READ inputEvents CONSTANT)
    Q_PROPERTY(bool webcamPresent READ webcamPresent CONSTANT)

public:
    struct Options {
        bool microphone = true;
        bool systemAudio = false;
        bool webcam = false;
        bool sidecar = true;        // cursor, clicks and keys
        bool hideCursor = true;     // the sidecar redraws it
        int countdown = 3;          // seconds
        int fps = 30;
        QString folder;             // where the files go
        QString webcamDevice = "/dev/video0";
        // Records a test pattern and tone instead of the portal's stream,
        // for tests and for checking the encoders.
        bool testSource = false;
    };
    // What one segment writes, by source.
    struct Files {
        QString screen, webcam, microphone, system;
        QStringList all() const;
    };

    Recorder(Timeline *timeline, MediaPool *pool, QObject *parent = nullptr);
    ~Recorder() override;

    QString state() const { return m_state; }
    double elapsed() const;
    int countdown() const { return m_countdown; }
    bool available() const;
    QString lastError() const { return m_error; }
    bool inputEvents() const;
    bool webcamPresent() const;

    // Starts: the portal's picker, the countdown, then recording. `options`
    // carries microphone, systemAudio, webcam, sidecar, hideCursor,
    // countdown, folder, testSource.
    Q_INVOKABLE bool start(const QVariantMap &options);
    // Loads GStreamer's plugin list ahead of the first take (seconds, the
    // first time on a system), so a take starts when asked.
    Q_INVOKABLE void prepare();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    // Stops, joins the segments and puts the recording on a new sequence.
    Q_INVOKABLE void stop();
    Q_INVOKABLE void cancel();

    // The command lines for one segment, for the tests: GStreamer's (reading
    // the PipeWire stream on fd 3, node `node`) and ffmpeg's.
    static QStringList gstArguments(const Options &options, unsigned node, const Files &files);
    static QStringList ffmpegArguments(const Options &options, const Files &files);
    static Files segmentFiles(const Options &options, const QString &base, int segment);
    // A Linux key code (linux/input-event-codes.h) as a name, empty for
    // the modifiers themselves.
    static QString keyName(int code);
    // Joins segments of one source into `out` (or renames a single one).
    static bool join(const QStringList &segments, const QString &out);
    // Imports the files, makes a sequence the recording's size and lays
    // them out: screen on V1, webcam on V2 as a bubble, microphone on A1,
    // system audio on A2; then Background Canvas, Cursor and Clicks and
    // auto zoom on the screen. Returns the new sequence's id, or 0.
    static int place(Timeline *timeline, MediaPool *pool, const Files &files, const QString &name);

signals:
    void stateChanged();
    void tick();
    // The recording is on its sequence.
    void finished(int sequenceId, const QString &screenFile);
    void failed(const QString &message);

private:
    void setState(const QString &state);
    void fail(const QString &message);
    void openPortal();
    void portalCall(const QString &method, const QVariantList &arguments, const std::function<void(const QVariantMap &)> &next);
    void openRemote();
    void beginCountdown();
    void startSegment();
    void endSegment(const std::function<void()> &then);
    void finish();
    void pollCursor();
    void startInput();
    void stopInput();
    void readInput(int fd);
    double recordingSeconds() const;

    Timeline *m_timeline;
    MediaPool *m_pool;
    Options m_options;
    QString m_state = "idle";
    QString m_error;
    QString m_base;
    int m_countdown = 0;
    QTimer m_countdownTimer;
    QTimer m_tickTimer;
    QTimer m_cursorTimer;

    // Portal
    QString m_session;
    unsigned m_node = 0;
    int m_fd = -1;
    QRectF m_streamRect; // the recorded monitor in the desktop's logical pixels
    int m_requests = 0;

    // Segments
    QVector<Files> m_segments;
    QPointer<QProcess> m_gst, m_ffmpeg;
    QPointer<QProcess> m_warm;
    double m_doneSeconds = 0;   // in finished segments
    QElapsedTimer m_segmentClock;

    // Sidecar
    screenfx::Sidecar m_sidecar;
    QLocalSocket *m_hypr = nullptr;
    QPointF m_cursor{-1, -1};
    QVector<QSocketNotifier *> m_inputs;
    unsigned m_modifiers = 0;
};
