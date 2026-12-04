#pragma once

#include <QAudioFormat>
#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QtGlobal>
#include <cmath>
#include <functional>
#include <memory>

class QAudioSink;
class QTimer;
class QBuffer;
class QAudioSource;
class QFile;
class QIODevice;

// Voice-over recording, as Premiere's microphone button on an audio track:
// records the default (or chosen) input to a WAV file while the sequence
// plays, then hands the file back with where it belongs on the timeline.
// It also meters the input, for the mixer's Meter Input(s) Only. One audio
// source on the input does both: its samples go to the meter and, during
// a take, straight into the file (and to the speakers when the input
// plays through), so no media encoder has to start.
class VoiceOver : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(int track READ track NOTIFY recordingChanged)
    // The sequence frame the take began at, for the timeline's live clip
    // (a punch-in's In, though the file starts in the preroll).
    Q_PROPERTY(qint64 startFrame READ startFrame NOTIFY recordingChanged)
    // A punch-in take's Out, where its clip will end; -1 otherwise.
    Q_PROPERTY(qint64 punchOut READ punchOut NOTIFY recordingChanged)
    // A tone from a timer instead of a device (A1EDIT_FAKE_MIC=1 sets it):
    // takes record and land the same way on a machine without a microphone.
    Q_PROPERTY(bool fakeInput READ fakeInput WRITE setFakeInput NOTIFY recordingChanged)
    Q_PROPERTY(double level READ level NOTIFY levelChanged)
    Q_PROPERTY(bool metering READ metering WRITE setMetering NOTIFY meteringChanged)
    // The audio track whose header R button is lit (-1 for none): the
    // microphone buttons record onto it, and its meter shows the input.
    Q_PROPERTY(int armedTrack READ armedTrack WRITE setArmedTrack NOTIFY armedTrackChanged)

public:
    explicit VoiceOver(QObject *parent = nullptr);
    ~VoiceOver() override;

    bool recording() const { return m_recording; }
    int track() const { return m_track; }
    qint64 startFrame() const { return m_punchIn >= 0 ? m_punchIn : m_frame; }
    qint64 punchOut() const { return m_punchOut; }
    bool fakeInput() const { return m_fake; }
    void setFakeInput(bool on);
    double level() const { return m_level; } // linear peak, decaying
    bool metering() const { return m_metering; }
    void setMetering(bool on);
    int armedTrack() const { return m_armed; }
    void setArmedTrack(int track);
    // Audio Hardware > Default Input; empty is the system's.
    void setInputDevice(const QByteArray &id);
    // Audio > Mute input during timeline recording, inverted: when on, the
    // input plays through the default output while recording.
    void setMonitorInput(bool on) { m_monitor = on; }
    // Voice-Over Record Settings > Input: which of the input's channels a
    // take records (0 the first), or -1 for all of them mixed to mono.
    void setInputChannel(int channel) { m_channel = qMax(-1, channel); }
    // Voice-Over Record Settings > Gain: dB the input is raised or lowered
    // by before the take, the play-through and the meter.
    void setInputGain(double db) { m_gain = std::pow(10.0, qBound(-48.0, db, 24.0) / 20.0); }
    // Voice-Over Record Settings > Latency: how late the input arrives
    // after the sound it answers (output plus input buffering); takes drop
    // that much from their start, so overdubs land in time.
    void setLatencyMs(int ms) { m_latencyMs = qBound(0, ms, 2000); }
    // Voice-Over Record Settings > Name: takes are "Name 1.wav", "Name 2.wav"...
    void setTakeName(const QString &name) { m_takeName = name.trimmed(); }

    // Countdown Sound Cues: a short beep for each second of preroll, a
    // higher one as recording begins.
    Q_INVOKABLE void cue(bool last);

    // Starts recording for `track` from sequence frame `frame` into `folder`.
    Q_INVOKABLE bool start(int track, qint64 frame, const QString &folder);
    // Punch-in: records from `frame` (in the preroll) for a clip that will
    // cover exactly `in` to `out`; the take ends with punchRecorded.
    Q_INVOKABLE bool startPunch(int track, qint64 frame, qint64 in, qint64 out, const QString &folder);
    Q_INVOKABLE void stop();

    // A RIFF/WAVE header for samples in `format`, sized for `dataBytes`.
    static QByteArray wavHeader(const QAudioFormat &format, qint64 dataBytes);
    // Interleaved `data` in `format` down to one channel: `channel`, or all
    // of them averaged when it's -1 (or past the last).
    static QByteArray toMono(const QByteArray &data, const QAudioFormat &format, int channel);
    // The next free "name N.wav" in `folder`.
    static QString takePath(const QString &folder, const QString &name);
    // Samples in `format` times `gain`, held at full scale.
    static void applyGain(QByteArray &data, const QAudioFormat &format, double gain);

signals:
    void recordingChanged();
    void levelChanged();
    void meteringChanged();
    void armedTrackChanged();
    // The take, ready to import and place.
    void recorded(const QString &path, int track, qint64 frame);
    // A punch-in take: the file began at sequence frame `frame` and runs
    // `seconds`; its clip goes from `in` to `out` on `track`.
    void punchRecorded(const QString &path, int track, qint64 frame, qint64 in, qint64 out, double seconds);
    void message(const QString &text);

private:
    void updateMeter();
    // Runs `then` once the system lets the app use the microphone (asking
    // the first time); says how to allow it when it doesn't.
    void withMicrophone(const std::function<void()> &then);
    bool openSource();
    void closeSource();
    void finishFile();
    // Into the take, less what's left of the latency to drop.
    void writeTake(const QByteArray &data);
    // Mono samples from the input (or the fake one): into the take, the
    // play-through and the meter.
    void consume(const QByteArray &data);
    void fakeTick();
    bool begin(int track, qint64 frame, const QString &folder);
    bool sourceOpen() const { return m_source || m_fakeTimer; }
    std::unique_ptr<QAudioSource> m_source;
    QIODevice *m_sourceDevice = nullptr;
    std::unique_ptr<QAudioSink> m_playThrough;
    QIODevice *m_playThroughDevice = nullptr;
    std::unique_ptr<QAudioSink> m_cue;
    QBuffer *m_cueBuffer = nullptr;
    QAudioFormat m_outFormat; // what takes are written in: the input's, in mono
    std::unique_ptr<QFile> m_file;
    qint64 m_dataBytes = 0;
    bool m_asking = false;
    QByteArray m_inputId;
    bool m_recording = false;
    bool m_metering = false;
    bool m_monitor = false;
    int m_channel = -1;
    double m_gain = 1;
    int m_latencyMs = 0;
    qint64 m_skipBytes = 0;
    QString m_takeName;
    int m_track = -1;
    int m_armed = -1;
    qint64 m_frame = 0;
    qint64 m_punchIn = -1, m_punchOut = -1;
    bool m_fake = false;
    QTimer *m_fakeTimer = nullptr;
    qint64 m_fakeSamples = 0; // samples the fake input has produced
    QElapsedTimer m_fakeClock;
    QString m_path;
    double m_level = 0;
};
