#include "voiceover.h"

#include <QAudioDevice>
#include <QAudioInput>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QMediaFormat>
#include <QMediaRecorder>
#include <QUrl>

VoiceOver::VoiceOver(QObject *parent)
    : QObject(parent)
{
}

VoiceOver::~VoiceOver()
{
    if (m_recorder)
        m_recorder->stop();
}

bool VoiceOver::start(int track, qint64 frame, const QString &folder)
{
    if (m_recording)
        return false;
    if (QMediaDevices::defaultAudioInput().isNull()) {
        emit message(tr("No microphone found; connect one to record a voice-over."));
        return false;
    }
    if (!QDir().mkpath(folder)) {
        emit message(tr("Couldn't create %1 for the recording.").arg(folder));
        return false;
    }
    m_session = std::make_unique<QMediaCaptureSession>();
    m_input = std::make_unique<QAudioInput>(QMediaDevices::defaultAudioInput());
    m_recorder = std::make_unique<QMediaRecorder>();
    m_session->setAudioInput(m_input.get());
    m_session->setRecorder(m_recorder.get());
    QMediaFormat format(QMediaFormat::Wave);
    format.setAudioCodec(QMediaFormat::AudioCodec::Wave);
    m_recorder->setMediaFormat(format);
    m_recorder->setAudioSampleRate(48000);
    m_recorder->setAudioChannelCount(1);
    m_recorder->setQuality(QMediaRecorder::VeryHighQuality);
    m_path = QDir(folder).filePath(QString("Voice-over %1.wav").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss")));
    m_recorder->setOutputLocation(QUrl::fromLocalFile(m_path));
    connect(m_recorder.get(), &QMediaRecorder::errorOccurred, this, [this](QMediaRecorder::Error, const QString &error) {
        emit message(tr("Recording failed: %1").arg(error));
        m_recording = false;
        emit recordingChanged();
    });
    connect(m_recorder.get(), &QMediaRecorder::recorderStateChanged, this, [this](QMediaRecorder::RecorderState state) {
        if (state != QMediaRecorder::StoppedState || m_path.isEmpty())
            return;
        // The file is complete once the recorder says it stopped.
        const QString actual = m_recorder->actualLocation().toLocalFile();
        const QString path = actual.isEmpty() ? m_path : actual;
        m_path.clear();
        if (QFileInfo::exists(path))
            emit recorded(path, m_track, m_frame);
    });
    m_track = track;
    m_frame = frame;
    m_recorder->record();
    m_recording = true;
    emit recordingChanged();
    return true;
}

void VoiceOver::stop()
{
    if (!m_recording)
        return;
    m_recording = false;
    if (m_recorder)
        m_recorder->stop();
    emit recordingChanged();
}
