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
#include <QTimer>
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
    , m_fake(qEnvironmentVariableIntValue("A1EDIT_FAKE_MIC") != 0)
{
}

void VoiceOver::setFakeInput(bool on)
{
    if (on == m_fake || m_recording)
        return;
    m_fake = on;
    closeSource();
    updateMeter();
    emit recordingChanged();
}

// The fake input: a 440 Hz tone at -12 dBFS, as many samples as real time
// has asked for since it opened, so a take's length matches the clock.
void VoiceOver::fakeTick()
{
    if (!m_fakeTimer)
        return;
    const qint64 due = m_fakeClock.elapsed() * 48 - m_fakeSamples;
    if (due <= 0)
        return;
    QByteArray data(int(due) * 2, Qt::Uninitialized);
    auto *samples = reinterpret_cast<qint16 *>(data.data());
    for (qint64 i = 0; i < due; ++i)
        samples[i] = qint16(std::sin(2 * M_PI * 440 * double(m_fakeSamples + i) / 48000) * 0.25 * 32767);
    m_fakeSamples += due;
    consume(data);
}

void VoiceOver::applyGain(QByteArray &data, const QAudioFormat &format, double gain)
{
    if (std::abs(gain - 1) < 1e-6 || data.isEmpty())
        return;
    char *bytes = data.data();
    switch (format.sampleFormat()) {
    case QAudioFormat::Float: {
        auto *samples = reinterpret_cast<float *>(bytes);
        for (qsizetype i = 0; i < data.size() / 4; ++i)
            samples[i] = float(qBound(-1.0, samples[i] * gain, 1.0));
        break;
    }
    case QAudioFormat::Int32: {
        auto *samples = reinterpret_cast<qint32 *>(bytes);
        for (qsizetype i = 0; i < data.size() / 4; ++i)
            samples[i] = qint32(qBound(-2147483648.0, std::round(samples[i] * gain), 2147483647.0));
        break;
    }
    case QAudioFormat::Int16: {
        auto *samples = reinterpret_cast<qint16 *>(bytes);
        for (qsizetype i = 0; i < data.size() / 2; ++i)
            samples[i] = qint16(qBound(-32768.0, std::round(samples[i] * gain), 32767.0));
        break;
    }
    case QAudioFormat::UInt8: {
        auto *samples = reinterpret_cast<quint8 *>(bytes);
        for (qsizetype i = 0; i < data.size(); ++i)
            samples[i] = quint8(qBound(0.0, std::round((samples[i] - 128) * gain) + 128, 255.0));
        break;
    }
    default:
        break;
    }
}

void VoiceOver::writeTake(const QByteArray &data)
{
    if (!m_file || data.isEmpty())
        return;
    const qint64 skip = qMin<qint64>(m_skipBytes, data.size());
    m_skipBytes -= skip;
    if (skip == data.size())
        return;
    m_file->write(data.constData() + skip, data.size() - skip);
    m_dataBytes += data.size() - skip;
}

void VoiceOver::consume(const QByteArray &input)
{
    if (input.isEmpty())
        return;
    QByteArray data = input;
    applyGain(data, m_outFormat, m_gain);
    // The take and the play-through get every sample as it comes.
    if (m_recording && m_file)
        writeTake(data);
    if (m_playThroughDevice)
        m_playThroughDevice->write(data);
    const QAudioFormat::SampleFormat kind = m_outFormat.sampleFormat();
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
    // The fake input (tests, demos) has no microphone to ask for.
    if (m_fake) {
        then();
        return;
    }
#if QT_CONFIG(permissions)
    const QMicrophonePermission microphone;
    switch (qApp->checkPermission(microphone)) {
    case Qt::PermissionStatus::Granted:
        then();
        return;
    case Qt::PermissionStatus::Denied:
        emit message(tr("A1Edit isn't allowed to use the microphone. Allow it in System Settings > Privacy & Security > Microphone, then try again."));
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
                emit message(tr("A1Edit isn't allowed to use the microphone. Allow it in System Settings > Privacy & Security > Microphone, then try again."));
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
    if (sourceOpen())
        return true;
    if (m_fake) {
        m_outFormat = QAudioFormat();
        m_outFormat.setSampleRate(48000);
        m_outFormat.setChannelCount(1);
        m_outFormat.setSampleFormat(QAudioFormat::Int16);
        m_fakeTimer = new QTimer(this);
        m_fakeTimer->setInterval(10);
        connect(m_fakeTimer, &QTimer::timeout, this, &VoiceOver::fakeTick);
        m_fakeSamples = 0;
        m_fakeClock.start();
        m_fakeTimer->start();
        return true;
    }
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
    m_outFormat = format;
    m_outFormat.setChannelCount(1);
    connect(m_sourceDevice, &QIODevice::readyRead, this, [this] {
        if (!m_sourceDevice || !m_source)
            return;
        consume(toMono(m_sourceDevice->readAll(), m_source->format(), m_channel));
    });
    return true;
}

void VoiceOver::closeSource()
{
    delete m_fakeTimer;
    m_fakeTimer = nullptr;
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
    if (sourceOpen())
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
    m_punchIn = m_punchOut = -1;
    return begin(track, frame, folder);
}

bool VoiceOver::startPunch(int track, qint64 frame, qint64 in, qint64 out, const QString &folder)
{
    if (m_recording || out <= in || frame > in)
        return false;
    m_punchIn = in;
    m_punchOut = out;
    if (begin(track, frame, folder))
        return true;
    m_punchIn = m_punchOut = -1;
    return false;
}

bool VoiceOver::begin(int track, qint64 frame, const QString &folder)
{
    if (!m_fake && inputFor(m_inputId).isNull()) {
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
        // Whole samples of the latency, dropped as they come in.
        m_skipBytes = m_outFormat.bytesForDuration(qint64(m_latencyMs) * 1000) / qMax(1, m_outFormat.bytesPerFrame())
                      * m_outFormat.bytesPerFrame();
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
    const QAudioFormat format = sourceOpen() ? m_outFormat : QAudioFormat();
    if (m_sourceDevice && m_source) {
        // What's buffered belongs to the take too.
        QByteArray rest = toMono(m_sourceDevice->readAll(), m_source->format(), m_channel);
        applyGain(rest, m_outFormat, m_gain);
        writeTake(rest);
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
    fakeTick(); // the fake input's samples up to now belong to the take
    m_recording = false;
    finishFile();
    if (m_playThrough)
        m_playThrough->stop();
    m_playThrough.reset();
    m_playThroughDevice = nullptr;
    const QString path = m_path;
    m_path.clear();
    const qint64 in = m_punchIn, out = m_punchOut;
    m_punchIn = m_punchOut = -1;
    updateMeter();
    emit recordingChanged();
    if (!path.isEmpty() && QFileInfo(path).size() > 44 && in >= 0)
        emit punchRecorded(path, m_track, m_frame, in, out, m_outFormat.durationForBytes(qint32(qMin<qint64>(m_dataBytes, INT32_MAX))) / 1e6);
    else if (!path.isEmpty() && QFileInfo(path).size() > 44)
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
