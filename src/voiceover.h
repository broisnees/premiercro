#pragma once

#include <QObject>
#include <QPointer>
#include <memory>

class QMediaCaptureSession;
class QAudioInput;
class QMediaRecorder;

// Voice-over recording, as Premiere's microphone button on an audio track:
// records the default (or chosen) input to a WAV file while the sequence
// plays, then hands the file back with where it belongs on the timeline.
class VoiceOver : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(int track READ track NOTIFY recordingChanged)
    Q_PROPERTY(double level READ level NOTIFY levelChanged)

public:
    explicit VoiceOver(QObject *parent = nullptr);
    ~VoiceOver() override;

    bool recording() const { return m_recording; }
    int track() const { return m_track; }
    double level() const { return m_level; }

    // Starts recording for `track` from sequence frame `frame` into `folder`.
    Q_INVOKABLE bool start(int track, qint64 frame, const QString &folder);
    Q_INVOKABLE void stop();

signals:
    void recordingChanged();
    void levelChanged();
    // The take, ready to import and place.
    void recorded(const QString &path, int track, qint64 frame);
    void message(const QString &text);

private:
    std::unique_ptr<QMediaCaptureSession> m_session;
    std::unique_ptr<QAudioInput> m_input;
    std::unique_ptr<QMediaRecorder> m_recorder;
    bool m_recording = false;
    int m_track = -1;
    qint64 m_frame = 0;
    QString m_path;
    double m_level = 0;
};
