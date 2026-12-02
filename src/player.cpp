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
