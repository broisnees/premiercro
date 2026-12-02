#include "voiceover.h"

#include <QAudioDevice>
#include <QAudioInput>
#include <QAudioOutput>
#include <QAudioSource>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QMediaFormat>
#include <QMediaRecorder>
#include <QUrl>
#include <cmath>

namespace {
QAudioDevice inputFor(const QByteArray &id)
{
    for (const QAudioDevice &device : QMediaDevices::audioInputs())
        if (!id.isEmpty() && device.id() == id)
            return device;
    return QMediaDevices::defaultAudioInput();
}
}

VoiceOver::VoiceOver(QObject *parent)
    : QObject(parent)
{
}

VoiceOver::~VoiceOver()
{
    if (m_recorder)
        m_recorder->stop();
    if (m_meter)
        m_meter->stop();
}

void VoiceOver::setInputDevice(const QByteArray &id)
{
    if (id == m_inputId)
        return;
    m_inputId = id;
    // The meter reopens on the new input; a take in progress keeps its own.
    m_meter.reset();
    m_meterDevice = nullptr;
    updateMeter();
}

void VoiceOver::setMetering(bool on)
{
    if (on == m_metering)
        return;
    m_metering = on;
    updateMeter();
    emit meteringChanged();
}

void VoiceOver::setArmedTrack(int track)
{
    track = qMax(-1, track);
    if (track == m_armed)
        return;
    m_armed = track;
    updateMeter();
    emit armedTrackChanged();
}

// A plain 16-bit source on the input while anything wants its level: the
// mixer's Meter Input(s) Only, an armed track, or a take being recorded.
void VoiceOver::updateMeter()
{
    const bool want = m_metering || m_recording || m_armed >= 0;
    if (!want) {
        if (m_meter)
            m_meter->stop();
        m_meter.reset();
        m_meterDevice = nullptr;
        if (m_level != 0) {
            m_level = 0;
            emit levelChanged();
        }
        return;
    }
    if (m_meter)
        return;
    const QAudioDevice device = inputFor(m_inputId);
    if (device.isNull())
        return;
    QAudioFormat format;
    format.setSampleRate(48000);
    format.setChannelCount(1);
    format.setSampleFormat(QAudioFormat::Int16);
    if (!device.isFormatSupported(format))
        format = device.preferredFormat();
    if (format.sampleFormat() != QAudioFormat::Int16 && format.sampleFormat() != QAudioFormat::Float)
        return;
    m_meter = std::make_unique<QAudioSource>(device, format);
    m_meter->setBufferSize(format.bytesForDuration(50'000));
    m_meterDevice = m_meter->start();
    if (!m_meterDevice) {
        m_meter.reset();
        return;
    }
    const bool isFloat = format.sampleFormat() == QAudioFormat::Float;
    connect(m_meterDevice, &QIODevice::readyRead, this, [this, isFloat] {
        if (!m_meterDevice)
            return;
        const QByteArray data = m_meterDevice->readAll();
        float peak = 0;
        if (isFloat) {
            const auto *samples = reinterpret_cast<const float *>(data.constData());
            for (qsizetype i = 0; i < data.size() / 4; ++i)
                peak = std::max(peak, std::abs(samples[i]));
        } else {
            const auto *samples = reinterpret_cast<const qint16 *>(data.constData());
            for (qsizetype i = 0; i < data.size() / 2; ++i)
                peak = std::max(peak, std::abs(samples[i] / 32768.0f));
        }
        // Falls back about 20 dB a second, as the mixer's meters do.
        m_level = std::max(double(peak), m_level * 0.9);
        emit levelChanged();
    });
}

bool VoiceOver::start(int track, qint64 frame, const QString &folder)
{
    if (m_recording)
        return false;
    const QAudioDevice device = inputFor(m_inputId);
    if (device.isNull()) {
        emit message(tr("No microphone found; connect one to record a voice-over."));
        return false;
    }
    if (!QDir().mkpath(folder)) {
        emit message(tr("Couldn't create %1 for the recording.").arg(folder));
        return false;
    }
    m_session = std::make_unique<QMediaCaptureSession>();
    m_input = std::make_unique<QAudioInput>(device);
    m_recorder = std::make_unique<QMediaRecorder>();
    m_session->setAudioInput(m_input.get());
    m_session->setRecorder(m_recorder.get());
    // Unless the input is muted while recording, it plays through.
    m_output.reset();
    if (m_monitor) {
        m_output = std::make_unique<QAudioOutput>();
        m_session->setAudioOutput(m_output.get());
    }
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
        updateMeter();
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
    updateMeter();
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
    if (m_session)
        m_session->setAudioOutput(nullptr);
    m_output.reset();
    updateMeter();
    emit recordingChanged();
}
