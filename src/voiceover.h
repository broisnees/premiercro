#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <memory>

class QMediaCaptureSession;
class QAudioInput;
class QAudioOutput;
class QAudioSource;
class QIODevice;
class QMediaRecorder;

// Voice-over recording, as Premiere's microphone button on an audio track:
// records the default (or chosen) input to a WAV file while the sequence
// plays, then hands the file back with where it belongs on the timeline.
// It also meters the input, for the mixer's Meter Input(s) Only.
class VoiceOver : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(int track READ track NOTIFY recordingChanged)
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

    // Starts recording for `track` from sequence frame `frame` into `folder`.
    Q_INVOKABLE bool start(int track, qint64 frame, const QString &folder);
    Q_INVOKABLE void stop();

signals:
    void recordingChanged();
    void levelChanged();
    void meteringChanged();
    void armedTrackChanged();
    // The take, ready to import and place.
    void recorded(const QString &path, int track, qint64 frame);
    void message(const QString &text);

private:
    void updateMeter();
    std::unique_ptr<QMediaCaptureSession> m_session;
    std::unique_ptr<QAudioInput> m_input;
    std::unique_ptr<QAudioOutput> m_output;
    std::unique_ptr<QMediaRecorder> m_recorder;
    std::unique_ptr<QAudioSource> m_meter;
    QIODevice *m_meterDevice = nullptr;
    QByteArray m_inputId;
    bool m_recording = false;
    bool m_metering = false;
    bool m_monitor = false;
    int m_track = -1;
    int m_armed = -1;
    qint64 m_frame = 0;
    QString m_path;
    double m_level = 0;
};
