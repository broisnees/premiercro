#include "voiceover.h"

#include <QAudioDevice>
#include <QAudioSink>
#include <QAudioSource>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMediaDevices>
#include <QPermissions>
#include <QtEndian>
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

QByteArray VoiceOver::wavHeader(const QAudioFormat &format, qint64 dataBytes)
{
    const bool isFloat = format.sampleFormat() == QAudioFormat::Float;
    const quint16 channels = quint16(format.channelCount());
    const quint32 rate = quint32(format.sampleRate());
    const quint16 bits = quint16(format.bytesPerSample() * 8);
    const quint32 data = quint32(qMin<qint64>(dataBytes, 0xFFFFFFFFLL - 36));
    QByteArray h;
    auto u32 = [&](quint32 v) { char b[4]; qToLittleEndian(v, b); h.append(b, 4); };
    auto u16 = [&](quint16 v) { char b[2]; qToLittleEndian(v, b); h.append(b, 2); };
    h.append("RIFF");
    u32(36 + data);
    h.append("WAVEfmt ");
    u32(16);
    u16(isFloat ? 3 : 1); // IEEE float or PCM
    u16(channels);
    u32(rate);
    u32(rate * channels * (bits / 8));
    u16(quint16(channels * (bits / 8)));
    u16(bits);
    h.append("data");
    u32(data);
    return h;
}

QByteArray VoiceOver::toMono(const QByteArray &data, const QAudioFormat &format, int channel)
{
    const int channels = qMax(1, format.channelCount());
    if (channels == 1)
        return data;
    const int bytes = format.bytesPerSample();
    const qsizetype frames = data.size() / (bytes * channels);
    QByteArray out(frames * bytes, Qt::Uninitialized);
    const bool pick = channel >= 0 && channel < channels;
    const auto convert = [&](auto sample) {
        using T = decltype(sample);
        const auto *in = reinterpret_cast<const T *>(data.constData());
        auto *mono = reinterpret_cast<T *>(out.data());
        for (qsizetype f = 0; f < frames; ++f) {
            if (pick) {
                mono[f] = in[f * channels + channel];
                continue;
            }
            double sum = 0;
            for (int c = 0; c < channels; ++c)
                sum += double(in[f * channels + c]);
            mono[f] = T(sum / channels);
        }
    };
    switch (format.sampleFormat()) {
    case QAudioFormat::Float: convert(float()); break;
    case QAudioFormat::Int32: convert(qint32()); break;
    case QAudioFormat::Int16: convert(qint16()); break;
    default: return data.left(0);
    }
    return out;
}

QString VoiceOver::takePath(const QString &folder, const QString &name)
{
    const QString base = name.isEmpty() ? QStringLiteral("Voice-over") : name;
    const QDir dir(folder);
    for (int n = 1;; ++n) {
        const QString path = dir.filePath(QString("%1 %2.wav").arg(base).arg(n));
        if (!QFileInfo::exists(path))
            return path;
    }
}

VoiceOver::VoiceOver(QObject *parent)
    : QObject(parent)
{
}

VoiceOver::~VoiceOver()
{
    m_recording = false;
    finishFile();
    closeSource();
}

void VoiceOver::setInputDevice(const QByteArray &id)
{
    if (id == m_inputId)
        return;
    m_inputId = id;
    // The source reopens on the new input, unless a take is in progress;
    // that one keeps its input to the end.
    if (m_recording)
        return;
    closeSource();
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

void VoiceOver::withMicrophone(const std::function<void()> &then)
{
#if QT_CONFIG(permissions)
    const QMicrophonePermission microphone;
    switch (qApp->checkPermission(microphone)) {
    case Qt::PermissionStatus::Granted:
        then();
        return;
    case Qt::PermissionStatus::Denied:
        emit message(tr("Premiercro isn't allowed to use the microphone. Allow it in System Settings > Privacy & Security > Microphone, then try again."));
        return;
    case Qt::PermissionStatus::Undetermined:
        if (m_asking)
            return;
        m_asking = true;
        qApp->requestPermission(microphone, this, [this, then](const QPermission &permission) {
            m_asking = false;
            if (permission.status() == Qt::PermissionStatus::Granted)
                then();
            else
                emit message(tr("Premiercro isn't allowed to use the microphone. Allow it in System Settings > Privacy & Security > Microphone, then try again."));
        });
        return;
    }
#endif
    then();
}

// The input, opened once for the meter and any take: 48 kHz mono 16-bit
// when the device takes it, else what it prefers.
bool VoiceOver::openSource()
{
    if (m_source)
        return true;
    const QAudioDevice device = inputFor(m_inputId);
    if (device.isNull())
        return false;
    // Every channel the input has, so Input can pick one; takes are mono.
    QAudioFormat format;
    format.setSampleRate(48000);
    format.setChannelCount(qBound(1, device.maximumChannelCount(), 8));
    format.setSampleFormat(QAudioFormat::Int16);
    if (!device.isFormatSupported(format))
        format.setChannelCount(1);
    if (!device.isFormatSupported(format))
        format = device.preferredFormat();
    if (format.sampleFormat() != QAudioFormat::Int16 && format.sampleFormat() != QAudioFormat::Float
        && format.sampleFormat() != QAudioFormat::Int32) {
        format.setSampleFormat(QAudioFormat::Int16);
        if (!device.isFormatSupported(format))
            return false;
    }
    m_source = std::make_unique<QAudioSource>(device, format);
    m_source->setBufferSize(format.bytesForDuration(50'000));
    m_sourceDevice = m_source->start();
    if (!m_sourceDevice) {
        m_source.reset();
        return false;
    }
    const QAudioFormat::SampleFormat kind = format.sampleFormat();
    m_outFormat = format;
    m_outFormat.setChannelCount(1);
    connect(m_sourceDevice, &QIODevice::readyRead, this, [this, kind] {
        if (!m_sourceDevice || !m_source)
            return;
        const QByteArray data = toMono(m_sourceDevice->readAll(), m_source->format(), m_channel);
        if (data.isEmpty())
            return;
        // The take and the play-through get every sample as it comes.
        if (m_recording && m_file) {
            m_file->write(data);
            m_dataBytes += data.size();
        }
        if (m_playThroughDevice)
            m_playThroughDevice->write(data);
        float peak = 0;
        if (kind == QAudioFormat::Float) {
            const auto *samples = reinterpret_cast<const float *>(data.constData());
            for (qsizetype i = 0; i < data.size() / 4; ++i)
                peak = std::max(peak, std::abs(samples[i]));
        } else if (kind == QAudioFormat::Int32) {
            const auto *samples = reinterpret_cast<const qint32 *>(data.constData());
            for (qsizetype i = 0; i < data.size() / 4; ++i)
                peak = std::max(peak, float(std::abs(double(samples[i]) / 2147483648.0)));
        } else {
            const auto *samples = reinterpret_cast<const qint16 *>(data.constData());
            for (qsizetype i = 0; i < data.size() / 2; ++i)
                peak = std::max(peak, std::abs(samples[i] / 32768.0f));
        }
        // Falls back about 20 dB a second, as the mixer's meters do.
        m_level = std::max(double(peak), m_level * 0.9);
        emit levelChanged();
    });
    return true;
}

void VoiceOver::closeSource()
{
    if (m_playThrough)
        m_playThrough->stop();
    m_playThrough.reset();
    m_playThroughDevice = nullptr;
    if (m_source)
        m_source->stop();
    m_source.reset();
    m_sourceDevice = nullptr;
}

// The input stays open while anything wants it: the mixer's Meter
// Input(s) Only, an armed track, or a take being recorded.
void VoiceOver::updateMeter()
{
    const bool want = m_metering || m_recording || m_armed >= 0;
    if (!want) {
        closeSource();
        if (m_level != 0) {
            m_level = 0;
            emit levelChanged();
        }
        return;
    }
    if (m_source)
        return;
    withMicrophone([this] {
        if (m_metering || m_recording || m_armed >= 0)
            openSource();
    });
}

bool VoiceOver::start(int track, qint64 frame, const QString &folder)
{
    if (m_recording)
        return false;
    if (inputFor(m_inputId).isNull()) {
        emit message(tr("No microphone found; connect one to record a voice-over."));
        return false;
    }
    if (!QDir().mkpath(folder)) {
        emit message(tr("Couldn't create %1 for the recording.").arg(folder));
        return false;
    }
    m_track = track;
    m_frame = frame;
    m_path = takePath(folder, m_takeName);
    // Recording begins once the input is open, which can wait for the
    // system to grant the microphone the first time.
    m_recording = true;
    emit recordingChanged();
    withMicrophone([this] {
        if (!m_recording)
            return;
        if (!openSource()) {
            m_recording = false;
            m_path.clear();
            emit message(tr("Recording failed: the microphone couldn't be opened. Check Preferences > Audio Hardware > Default Input."));
            emit recordingChanged();
            updateMeter();
            return;
        }
        auto file = std::make_unique<QFile>(m_path);
        if (!file->open(QIODevice::WriteOnly)) {
            m_recording = false;
            emit message(tr("Recording failed: couldn't write %1 (%2).").arg(m_path, file->errorString()));
            m_path.clear();
            emit recordingChanged();
            updateMeter();
            return;
        }
        file->write(wavHeader(m_outFormat, 0));
        m_file = std::move(file);
        m_dataBytes = 0;
        // Unless the input is muted while recording, it plays through.
        if (m_monitor) {
            m_playThrough = std::make_unique<QAudioSink>(QMediaDevices::defaultAudioOutput(), m_outFormat);
            m_playThroughDevice = m_playThrough->start();
        }
    });
    // Denied: withMicrophone said so; nothing is recording.
    if (!m_recording)
        return false;
    if (!m_file && !m_asking) {
        m_recording = false;
        emit recordingChanged();
        return false;
    }
    return true;
}

// Fills in the header's sizes and closes the take.
void VoiceOver::finishFile()
{
    if (!m_file)
        return;
    const QAudioFormat format = m_source ? m_outFormat : QAudioFormat();
    if (m_sourceDevice && m_source) {
        // What's buffered belongs to the take too.
        const QByteArray rest = toMono(m_sourceDevice->readAll(), m_source->format(), m_channel);
        m_file->write(rest);
        m_dataBytes += rest.size();
    }
    if (format.isValid() && m_file->seek(0))
        m_file->write(wavHeader(format, m_dataBytes));
    m_file->close();
    m_file.reset();
}

void VoiceOver::stop()
{
    if (!m_recording)
        return;
    m_recording = false;
    finishFile();
    if (m_playThrough)
        m_playThrough->stop();
    m_playThrough.reset();
    m_playThroughDevice = nullptr;
    const QString path = m_path;
    m_path.clear();
    updateMeter();
    emit recordingChanged();
    if (!path.isEmpty() && QFileInfo(path).size() > 44)
        emit recorded(path, m_track, m_frame);
    else if (!path.isEmpty())
        emit message(tr("Recording failed: no sound came from the microphone."));
}

void VoiceOver::cue(bool last)
{
    const QAudioDevice output = QMediaDevices::defaultAudioOutput();
    if (output.isNull())
        return;
    QAudioFormat format;
    format.setSampleRate(48000);
    format.setChannelCount(1);
    format.setSampleFormat(QAudioFormat::Int16);
    // 1 kHz pips for the count, a longer 2 kHz tone as the take starts, as
    // a studio's countdown sounds; faded at both ends so they don't click.
    const double hz = last ? 2000 : 1000;
    const int count = format.sampleRate() * (last ? 300 : 120) / 1000;
    const int fade = format.sampleRate() / 200;
    QByteArray pcm(count * 2, Qt::Uninitialized);
    auto *samples = reinterpret_cast<qint16 *>(pcm.data());
    for (int i = 0; i < count; ++i) {
        const double edge = qMin(1.0, qMin(i, count - 1 - i) / double(fade));
        samples[i] = qint16(std::sin(2 * M_PI * hz * i / format.sampleRate()) * 0.35 * edge * 32767);
    }
    if (m_cue)
        m_cue->stop();
    delete m_cueBuffer;
    m_cueBuffer = new QBuffer(this);
    m_cueBuffer->setData(pcm);
    m_cueBuffer->open(QIODevice::ReadOnly);
    m_cue = std::make_unique<QAudioSink>(output, format);
    m_cue->start(m_cueBuffer);
}
