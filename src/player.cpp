#include "player.h"
#include <QFileInfo>
#include <QDir>

#include <QAudioDevice>
#include <QAudioSink>
#include <QIODevice>
#include <QMediaDevices>
#include <cmath>
#include <cstring>
#include <vector>

// Pull-mode source for QAudioSink. A producer thread mixes the timeline a
// little ahead into a buffer; the sink's reads only copy, so a slow decode
// never blocks the audio callback, and an underrun plays silence rather than
// stalling.
class AudioFeed : public QIODevice {
public:
    explicit AudioFeed(bool floatSamples, QObject *parent = nullptr)
        : QIODevice(parent), m_float(floatSamples)
    {
        m_thread = std::thread([this] { produce(); });
    }

    ~AudioFeed() override
    {
        {
            std::lock_guard lock(m_mutex);
            m_quit = true;
        }
        m_wake.notify_all();
        m_thread.join();
    }

    void start(const SequenceSet &scene, qint64 sample)
    {
        std::unique_lock lock(m_mutex);
        m_scene = scene;
        m_next = sample;
        m_buffer.clear();
        m_read = 0;
        m_active = true;
        m_limit = -1;
        ++m_generation;
        m_wake.notify_all();
        // A short prebuffer so playback doesn't open on a gap.
        m_ready.wait_for(lock, std::chrono::milliseconds(250),
                         [this] { return available() >= 4096 || m_quit; });
    }

    // Plays `count` samples from `sample`, then silence: audio scrubbing.
    void burst(const SequenceSet &scene, qint64 sample, qint64 count)
    {
        std::lock_guard lock(m_mutex);
        m_scene = scene;
        m_next = sample;
        m_buffer.clear();
        m_read = 0;
        m_active = true;
        m_limit = count;
        ++m_generation;
        m_wake.notify_all();
    }

    void stop()
    {
        std::lock_guard lock(m_mutex);
        m_limit = -1;
        m_active = false;
        ++m_generation;
        m_buffer.clear();
        m_read = 0;
    }

    float takePeak(int channel)
    {
        std::lock_guard lock(m_mutex);
        const float peak = m_peak[channel];
        m_peak[channel] = 0;
        return peak;
    }

    QVector<float> takeTrackPeaks()
    {
        std::lock_guard lock(m_mutex);
        QVector<float> peaks = m_trackPeaks;
        m_trackPeaks.fill(0.0f);
        return peaks;
    }

    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return 1 << 20; }

protected:
    qint64 readData(char *data, qint64 maxSize) override
    {
        const int bytesPerFrame = m_float ? 8 : 4;
        const qint64 frames = maxSize / bytesPerFrame;
        if (frames <= 0)
            return 0;
        std::vector<float> out(size_t(frames) * 2, 0.0f);
        {
            std::lock_guard lock(m_mutex);
            const qint64 take = qMin(frames, available());
            if (take > 0) {
                std::memcpy(out.data(), m_buffer.data() + m_read * 2, size_t(take) * 2 * sizeof(float));
                m_read += take;
                if (m_read > 48000) {
                    m_buffer.erase(m_buffer.begin(), m_buffer.begin() + m_read * 2);
                    m_read = 0;
                }
            }
            for (qint64 i = 0; i < take; ++i) {
                m_peak[0] = qMax(m_peak[0], std::abs(out[i * 2]));
                m_peak[1] = qMax(m_peak[1], std::abs(out[i * 2 + 1]));
            }
        }
        m_wake.notify_all();
        if (m_float) {
            std::memcpy(data, out.data(), size_t(frames) * 8);
        } else {
            auto *samples = reinterpret_cast<qint16 *>(data);
            for (qint64 i = 0; i < frames * 2; ++i)
                samples[i] = qint16(std::lround(qBound(-1.0f, out[i], 1.0f) * 32767));
        }
        return frames * bytesPerFrame;
    }

    qint64 writeData(const char *, qint64) override { return -1; }

private:
    qint64 available() const { return qint64(m_buffer.size() / 2) - m_read; }

    void produce()
    {
        Compositor compositor;
        constexpr int kChunk = 1024;
        QVector<float> peaks;
        constexpr qint64 kAhead = 48000 / 4; // a quarter second
        std::vector<float> chunk(kChunk * 2);
        std::unique_lock lock(m_mutex);
        while (!m_quit) {
            if (!m_active || m_limit == 0 || available() >= kAhead) {
                m_wake.wait_for(lock, std::chrono::milliseconds(20));
                continue;
            }
            const quint64 generation = m_generation;
            const SequenceSet scene = m_scene;
            const qint64 at = m_next;
            lock.unlock();
            try {
                compositor.mixAudio(scene, at, kChunk, chunk.data(), &peaks);
            } catch (...) {
                std::fill(chunk.begin(), chunk.end(), 0.0f);
            }
            lock.lock();
            if (generation != m_generation)
                continue;
            if (m_trackPeaks.size() != peaks.size())
                m_trackPeaks = QVector<float>(peaks.size(), 0.0f);
            for (int i = 0; i < peaks.size(); ++i)
                m_trackPeaks[i] = qMax(m_trackPeaks[i], peaks[i]);
            if (m_limit > 0) {
                // A scrub burst fades out so it ends without a click.
                const qint64 keep = qMin<qint64>(kChunk, m_limit);
                for (qint64 i = 0; i < kChunk; ++i) {
                    const float fade = i >= keep ? 0.0f : qMin(1.0f, float(m_limit - i) / 256.0f);
                    chunk[i * 2] *= fade;
                    chunk[i * 2 + 1] *= fade;
                }
                m_limit = qMax<qint64>(0, m_limit - kChunk);
            }
            m_buffer.insert(m_buffer.end(), chunk.begin(), chunk.end());
            m_next += kChunk;
            m_ready.notify_all();
        }
    }

    const bool m_float;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::condition_variable m_ready;
    std::thread m_thread;
    bool m_quit = false;
    bool m_active = false;
    qint64 m_limit = -1; // samples left in a scrub burst; -1 plays on
    quint64 m_generation = 0;
    SequenceSet m_scene;
    QVector<float> m_trackPeaks;
    qint64 m_next = 0;
    std::vector<float> m_buffer;
    qint64 m_read = 0;
    float m_peak[2] = {0, 0};
};


Player::Player(QObject *parent)
    : QObject(parent), m_state(TimelineState::makeDefault())
{
    m_scene.sequences.insert(0, m_state);
    m_renderScene = m_scene;
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(4);
    connect(&m_timer, &QTimer::timeout, this, &Player::tick);
    // The device stops a moment after the last scrub, as playback would.
    m_scrubIdle.setSingleShot(true);
    m_scrubIdle.setInterval(500);
    connect(&m_scrubIdle, &QTimer::timeout, this, [this] {
        if (!m_playing)
            stopAudio();
    });
    m_thread = std::thread([this] { renderLoop(); });
}

Player::~Player()
{
    m_timer.stop();
    if (m_sink)
        m_sink->stop();
    {
        std::lock_guard lock(m_mutex);
        m_quit = true;
    }
    m_wake.notify_all();
    m_thread.join();
    delete m_sink;
    delete m_feed;
}

void Player::setState(const TimelineState &state)
{
    SequenceSet scene;
    scene.root = 0;
    scene.sequences.insert(0, state);
    setScene(scene);
}

void Player::setScene(const SequenceSet &scene)
{
    const TimelineState *root = scene.find(scene.root);
    if (!root)
        return;
    const qint64 oldDuration = m_state.duration();
    const bool format = root->fpsNum != m_state.fpsNum || root->fpsDen != m_state.fpsDen
                        || root->width != m_state.width || root->height != m_state.height;
    m_scene = scene;
    m_state = *root;
    {
        std::lock_guard lock(m_mutex);
        m_renderScene = scene;
        ++m_generation;
        m_ahead.clear();
    }
    if (format || oldDuration != m_state.duration())
        emit durationChanged();
    if (m_position > m_state.duration())
        seek(m_state.duration());
    if (m_playing && m_feed && m_rate == 1)
        m_feed->start(m_scene, m_state.framesToSamples(m_position));
    requestRender();
}

void Player::setRenderOptions(const RenderOptions &options)
{
    m_options = options;
    {
        std::lock_guard lock(m_mutex);
        m_renderOptions = options;
        m_optionsDirty = true;
        ++m_generation;
        m_ahead.clear();
    }
    emit optionsChanged();
    requestRender();
}

void Player::setUseProxies(bool on)
{
    if (on == m_options.useProxies)
        return;
    RenderOptions options = m_options;
    options.useProxies = on;
    setRenderOptions(options);
}

QVariantList Player::trackLevels() const
{
    QVariantList list;
    for (const float level : m_trackLevels)
        list.append(level);
    return list;
}

bool Player::saveFrame(const QString &path)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    Compositor compositor(m_options);
    const FrameLayers layers = compositor.layers(m_scene, qMin(m_position, qMax<qint64>(0, m_state.duration() - 1)), 1.0);
    return Compositor::flatten(layers, QSize(m_state.width, m_state.height)).save(path);
}

void Player::setPrefetch(int frames)
{
    std::lock_guard lock(m_mutex);
    m_prefetchFrames = qBound(0, frames, 60);
}

void Player::setAudioOutput(const QByteArray &deviceId, int bufferMs)
{
    bufferMs = qBound(20, bufferMs, 500);
    if (deviceId == m_deviceId && bufferMs == m_bufferMs)
        return;
    m_deviceId = deviceId;
    m_bufferMs = bufferMs;
    const bool was = m_playing;
    pause();
    delete m_sink;
    m_sink = nullptr;
    delete m_feed;
    m_feed = nullptr;
    if (was)
        play();
}

void Player::setViewSize(QSizeF pixels)
{
    if (pixels.width() < 2 || pixels.height() < 2 || pixels == m_viewSize)
        return;
    m_viewSize = pixels;
    {
        std::lock_guard lock(m_mutex);
        ++m_generation;
        m_ahead.clear();
    }
    requestRender();
}

namespace {
// Premiere's steps: Full, 1/2, 1/4, 1/8 and 1/16.
int resolutionStep(int divisor)
{
    return divisor >= 16 ? 16 : divisor >= 8 ? 8 : divisor >= 4 ? 4 : divisor >= 2 ? 2 : 1;
}
}

void Player::refreshScale()
{
    {
        std::lock_guard lock(m_mutex);
        ++m_generation;
        m_ahead.clear();
    }
    emit resolutionChanged();
    requestRender();
}

void Player::setResolution(int divisor)
{
    divisor = resolutionStep(divisor);
    if (divisor == m_resolution)
        return;
    m_resolution = divisor;
    refreshScale();
}

void Player::setPausedResolution(int divisor)
{
    divisor = resolutionStep(divisor);
    if (divisor == m_pausedResolution)
        return;
    m_pausedResolution = divisor;
    refreshScale();
}

void Player::setHighQuality(bool on)
{
    if (on == m_highQuality)
        return;
    m_highQuality = on;
    refreshScale();
}

void Player::setLoop(bool loop)
{
    if (loop == m_loop)
        return;
    m_loop = loop;
    emit loopChanged();
}

FrameLayers Player::frame() const
{
    std::lock_guard lock(m_mutex);
    return m_frame;
}

double Player::previewScale() const
{
    const double fit = m_highQuality ? 1.0 : qMin(m_viewSize.width() / m_state.width, m_viewSize.height() / m_state.height);
    return qBound(0.05, fit, 1.0) / (m_playing ? m_resolution : m_pausedResolution);
}

qint64 Player::lastFrame() const
{
    return qMax<qint64>(0, m_state.duration() - 1);
}

void Player::requestRender()
{
    {
        std::lock_guard lock(m_mutex);
        m_wantFrame = m_position;
        m_wantScale = previewScale();
        m_wantPending = true;
        m_prefetch = m_playing && m_rate == 1;
        m_prefetchLimit = m_stopAt >= 0 ? m_stopAt : m_state.duration();
    }
    m_wake.notify_all();
}

void Player::renderLoop()
{
    Compositor compositor(m_renderOptions);
    std::unique_lock lock(m_mutex);
    auto nextPrefetch = [this] {
        qint64 next = m_frame.frame + 1;
        if (!m_ahead.empty())
            next = qMax(next, m_ahead.rbegin()->first + 1);
        return next;
    };
    auto wantsPrefetch = [&] {
        return m_prefetch && m_ahead.size() < size_t(m_prefetchFrames) && nextPrefetch() < m_prefetchLimit;
    };

    while (!m_quit) {
        m_wake.wait(lock, [&] { return m_quit || m_wantPending || wantsPrefetch(); });
        if (m_quit)
            break;

        const bool requested = m_wantPending;
        const qint64 frame = requested ? m_wantFrame : nextPrefetch();
        const quint64 generation = m_generation;
        m_wantPending = false;

        if (requested) {
            // Frames behind the playhead are no use any more.
            while (!m_ahead.empty() && m_ahead.begin()->first < frame)
                m_ahead.erase(m_ahead.begin());
            auto ready = m_ahead.find(frame);
            if (ready != m_ahead.end() && ready->second.generation == generation) {
                m_frame = ready->second;
                m_ahead.erase(ready);
                QMetaObject::invokeMethod(this, &Player::frameReady, Qt::QueuedConnection);
                continue;
            }
        }

        const SequenceSet scene = m_renderScene;
        const double scale = m_wantScale;
        if (m_optionsDirty) {
            compositor.setOptions(m_renderOptions);
            m_optionsDirty = false;
        }
        lock.unlock();
        FrameLayers result;
        bool ok = true;
        try {
            result = compositor.layers(scene, frame, scale);
        } catch (...) {
            ok = false;
        }
        lock.lock();
        if (!ok || generation != m_generation)
            continue;
        result.generation = generation;
        if (requested) {
            m_frame = result;
            QMetaObject::invokeMethod(this, &Player::frameReady, Qt::QueuedConnection);
        } else {
            m_ahead.emplace(frame, result);
        }
    }
}

void Player::seek(qint64 frame)
{
    frame = qBound<qint64>(0, frame, qMax<qint64>(0, m_state.duration()));
    if (m_playing) {
        m_position = frame;
        startPlayback();
    } else if (frame != m_position) {
        m_position = frame;
    }
    emit positionChanged();
    requestRender();
}

void Player::step(int frames)
{
    pause();
    seek(m_position + frames);
}

void Player::play()
{
    if (m_state.duration() <= 0)
        return;
    if (m_playing && m_rate == 1)
        return;
    m_stopAt = -1;
    if (m_position >= lastFrame())
        m_position = 0;
    m_rate = 1;
    startPlayback();
}

void Player::playRange(qint64 from, qint64 to)
{
    if (to <= from || m_state.duration() <= 0)
        return;
    m_position = qBound<qint64>(0, from, lastFrame());
    m_stopAt = qMin(to, m_state.duration());
    m_rate = 1;
    startPlayback();
}

void Player::pause()
{
    if (!m_playing)
        return;
    m_playing = false;
    m_timer.stop();
    stopAudio();
    {
        std::lock_guard lock(m_mutex);
        m_prefetch = false;
    }
    m_levels[0] = m_levels[1] = 0;
    m_trackLevels.fill(0.0f);
    emit levelsChanged();
    emit playingChanged();
    // The still frame comes back at the paused resolution.
    if (m_pausedResolution != m_resolution) {
        {
            std::lock_guard lock(m_mutex);
            ++m_generation;
            m_ahead.clear();
        }
        requestRender();
    }
}

void Player::togglePlay()
{
    if (m_playing)
        pause();
    else
        play();
}

void Player::shuttle(int direction)
{
    if (direction == 0) {
        pause();
        return;
    }
    if (m_state.duration() <= 0)
        return;
    if (!m_playing || (direction > 0) != (m_rate > 0))
        m_rate = direction > 0 ? 1 : -1;
    else
        m_rate = qBound(-8.0, m_rate * 2, 8.0);
    m_stopAt = -1;
    if (m_rate > 0 && m_position >= lastFrame())
        m_position = 0;
    startPlayback();
}

void Player::shuttleSlow(int direction)
{
    if (direction == 0) {
        pause();
        return;
    }
    if (m_state.duration() <= 0)
        return;
    const double sign = direction > 0 ? 1 : -1;
    const double speed = std::abs(m_rate);
    // A quarter, then a half; another press keeps half speed.
    if (!m_playing || (m_rate > 0) != (sign > 0) || speed >= 1)
        m_rate = 0.25 * sign;
    else
        m_rate = qMin(0.5, speed * 2) * sign;
    m_stopAt = -1;
    if (m_rate > 0 && m_position >= lastFrame())
        m_position = 0;
    startPlayback();
}

void Player::startPlayback()
{
    const bool was = m_playing;
    m_playing = true;
    m_playFrom = m_position;
    if (!was && m_pausedResolution != m_resolution) {
        std::lock_guard lock(m_mutex);
        ++m_generation;
        m_ahead.clear();
    }
    stopAudio();
    if (m_rate == 1)
        startAudio();
    m_clock.start();
    m_timer.start();
    requestRender();
    if (!was)
        emit playingChanged();
    else
        emit playingChanged(); // rate may have changed
}

void Player::tick()
{
    double elapsed = m_clock.nsecsElapsed() / 1e9;
    if (m_sink && m_rate == 1)
        elapsed -= m_latency;
    elapsed = qMax(0.0, elapsed);
    qint64 frame = m_playFrom + qint64(std::floor(elapsed * m_state.fps() * m_rate));

    const qint64 end = m_stopAt >= 0 ? m_stopAt : m_state.duration();
    bool finished = false;
    if (frame >= end) {
        if (m_loop && m_rate > 0 && end > 0) {
            m_position = m_stopAt >= 0 ? m_playFrom : 0;
            startPlayback();
            emit positionChanged();
            return;
        }
        frame = qMax<qint64>(0, end - 1);
        finished = true;
    } else if (frame < 0) {
        frame = 0;
        finished = true;
    }
    if (frame != m_position) {
        m_position = frame;
        emit positionChanged();
        requestRender();
    }

    if (m_feed) {
        for (int channel = 0; channel < 2; ++channel)
            m_levels[channel] = qMax(double(m_feed->takePeak(channel)), m_levels[channel] * 0.92);
        const QVector<float> peaks = m_feed->takeTrackPeaks();
        if (m_trackLevels.size() != peaks.size())
            m_trackLevels = QVector<float>(peaks.size(), 0.0f);
        for (int i = 0; i < peaks.size(); ++i)
            m_trackLevels[i] = qMax(peaks[i], m_trackLevels[i] * 0.92f);
        emit levelsChanged();
    }
    if (finished)
        pause();
}

void Player::setAudioError(const QString &error)
{
    if (error == m_audioError)
        return;
    m_audioError = error;
    emit audioErrorChanged();
}

void Player::scrub(qint64 frame)
{
    const qint64 before = m_position;
    seek(frame);
    if (!m_scrubAudio || m_playing || m_position == before || !ensureAudio())
        return;
    // About two frames of sound, at least 40 ms, so a slow drag still talks.
    const qint64 samples = qMax<qint64>(TimelineState::sampleRate / 25, m_state.framesToSamples(2));
    m_feed->burst(m_scene, m_state.framesToSamples(m_position), samples);
    if (m_sink->state() != QAudio::ActiveState && m_sink->state() != QAudio::IdleState)
        m_sink->start(m_feed);
    m_scrubIdle.start();
}

bool Player::ensureAudio()
{
    if (!m_sink) {
        QAudioDevice device = QMediaDevices::defaultAudioOutput();
        for (const QAudioDevice &candidate : QMediaDevices::audioOutputs())
            if (!m_deviceId.isEmpty() && candidate.id() == m_deviceId)
                device = candidate;
        if (device.isNull()) {
            setAudioError(tr("No audio output device; playing without sound."));
            return false;
        }
        QAudioFormat format;
        format.setSampleRate(TimelineState::sampleRate);
        format.setChannelCount(2);
        format.setSampleFormat(QAudioFormat::Float);
        if (!device.isFormatSupported(format))
            format.setSampleFormat(QAudioFormat::Int16);
        if (!device.isFormatSupported(format)) {
            setAudioError(tr("The audio device can't play 48 kHz stereo; playing without sound."));
            return false;
        }
        m_feed = new AudioFeed(format.sampleFormat() == QAudioFormat::Float);
        m_feed->open(QIODevice::ReadOnly);
        m_sink = new QAudioSink(device, format);
        m_sink->setBufferSize(format.bytesForDuration(qint64(m_bufferMs) * 1000));
        setAudioError({});
    }
    return m_sink != nullptr;
}

void Player::startAudio()
{
    if (!ensureAudio())
        return;
    m_scrubIdle.stop();
    m_feed->start(m_scene, m_state.framesToSamples(m_position));
    m_sink->start(m_feed);
    if (m_sink->error() != QAudio::NoError) {
        setAudioError(tr("The audio device refused to start; playing without sound."));
        m_sink->stop();
        return;
    }
    const QAudioFormat format = m_sink->format();
    m_latency = double(m_sink->bufferSize()) / qMax(1, format.bytesForDuration(1'000'000));
}

void Player::stopAudio()
{
    if (m_sink)
        m_sink->stop();
    if (m_feed)
        m_feed->stop();
}
