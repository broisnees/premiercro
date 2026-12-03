#include "player.h"
#include "audiofeed.h"

#include <QFileInfo>
#include <QGuiApplication>
#include <QDir>

#include <QAudioDevice>
#include <QAudioSink>
#include <QIODevice>
#include <QMediaDevices>
#include <cmath>
#include <cstring>
#include <vector>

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
    connect(this, &Player::frameReady, this, &Player::countShown);
    m_thread = std::thread([this] { renderLoop(); });
}

void Player::resetStats()
{
    m_measuredFps = 0;
    m_droppedFrames = 0;
    m_lastShown = -1;
    m_shownInWindow = 0;
    m_statsWindow.start();
    emit statsChanged();
}

void Player::countShown()
{
    if (!m_playing)
        return;
    qint64 shown;
    {
        std::lock_guard lock(m_mutex);
        shown = m_frame.frame;
    }
    // At normal speed every frame should arrive; a jump means the ones in
    // between were skipped.
    if (m_lastShown >= 0 && std::abs(m_rate) <= 1.0) {
        const qint64 step = std::abs(shown - m_lastShown);
        if (step > 1)
            m_droppedFrames += int(qMin<qint64>(step - 1, 1000));
    }
    m_lastShown = shown;
    ++m_shownInWindow;
    if (!m_statsWindow.isValid())
        m_statsWindow.start();
    const qint64 ms = m_statsWindow.elapsed();
    if (ms >= 500) {
        m_measuredFps = m_shownInWindow * 1000.0 / ms;
        m_shownInWindow = 0;
        m_statsWindow.restart();
        emit statsChanged();
    }
}

Player::~Player()
{
    m_timer.stop();
    if (m_sink)
        m_sink->stop();
    m_native.reset();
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
        m_renderWidth = root->width;
        m_renderHeight = root->height;
        m_renderScene = scene;
        ++m_generation;
        m_ahead.clear();
    }
    if (format || oldDuration != m_state.duration())
        emit durationChanged();
    if (m_position > m_state.duration())
        seek(m_state.duration());
    if (m_playing && m_feed && m_audioLive)
        m_feed->start(audioScene(), m_state.framesToSamples(m_position), m_rate);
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

void Player::setPrefetch(int frames, double budgetGb)
{
    std::lock_guard lock(m_mutex);
    m_prefetchFrames = qBound(0, frames, 60);
    if (budgetGb > 0)
        m_prefetchBudget = budgetGb * 1024.0 * 1024.0 * 1024.0;
    // Frames already read ahead past a smaller limit go now.
    while (m_ahead.size() > size_t(prefetchLimitLocked()))
        m_ahead.erase(std::prev(m_ahead.end()));
}

int Player::prefetchLimitLocked() const
{
    // About two RGBA layers a frame, at the size being drawn.
    const double scale = qBound(0.05, m_wantScale, 1.0);
    const double frameBytes = qMax(1.0, double(m_renderWidth) * m_renderHeight * scale * scale * 8.0);
    return qMin(m_prefetchFrames, qMax(m_prefetchFrames > 0 ? 2 : 0, int(m_prefetchBudget / frameBytes)));
}

void Player::setAudioOutput(const AudioOutputOptions &input)
{
    AudioOutputOptions options = input;
    options.bufferMs = qBound(20, options.bufferMs, 500);
    options.channels = qBound(1, options.channels, 32);
    if (options == m_audioOptions)
        return;
    m_audioOptions = options;
    const bool was = m_playing;
    pause();
    delete m_sink;
    m_sink = nullptr;
    m_native.reset();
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
        return m_prefetch && m_ahead.size() < size_t(prefetchLimitLocked()) && nextPrefetch() < m_prefetchLimit;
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
    if (m_position >= lastFrame()) {
        if (!m_returnToStart)
            return;
        m_position = 0;
    }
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

void Player::auditionClip(int clipId, qint64 from, qint64 to, bool loop)
{
    if (m_playing)
        pause();
    m_auditionClip = clipId;
    m_auditionLoop = loop;
    playRange(from, to);
    if (!m_playing)
        m_auditionClip = 0;
}

SequenceSet Player::audioScene() const
{
    if (!m_auditionClip)
        return m_scene;
    // Every other audio clip of the sequence is left out of the mix.
    SequenceSet scene = m_scene;
    if (TimelineState *root = scene.sequences.contains(scene.root) ? &scene.sequences[scene.root] : nullptr)
        for (Clip &clip : root->clips)
            if (clip.id != m_auditionClip && root->validTrack(clip.track) && !root->tracks[clip.track].video)
                clip.enabled = false;
    return scene;
}

void Player::pause()
{
    m_auditionClip = 0;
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
    // Shuttling plays sound too, at its speed, as Premiere does.
    startAudio();
    m_clock.start();
    m_timer.start();
    if (!was)
        resetStats();
    requestRender();
    if (!was)
        emit playingChanged();
    else
        emit playingChanged(); // rate may have changed
}

void Player::tick()
{
    double elapsed = m_clock.nsecsElapsed() / 1e9;
    if (m_native && m_audioLive) {
        if (m_audioOptions.deviceClock && m_native->processedUSecs() > 0)
            elapsed = m_native->processedUSecs() / 1e6 - m_native->queuedSeconds();
        else
            elapsed -= m_latency;
        elapsed -= m_audioOffset;
    } else if (m_sink && m_audioLive) {
        // The sound card's clock: what it has played, less what still
        // waits in its buffer. Otherwise the system timer, less the latency.
        if (m_audioOptions.deviceClock && m_sink->processedUSecs() > 0) {
            const QAudioFormat format = m_sink->format();
            const double queued = double(m_sink->bufferSize() - m_sink->bytesFree()) / qMax(1, format.bytesForDuration(1'000'000));
            elapsed = m_sink->processedUSecs() / 1e6 - queued;
        } else {
            elapsed -= m_latency;
        }
        // Playback > Audio Offset moves the picture against the sound.
        elapsed -= m_audioOffset;
    }
    elapsed = qMax(0.0, elapsed);
    qint64 frame = m_playFrom + qint64(std::floor(elapsed * m_state.fps() * m_rate));

    const qint64 end = m_stopAt >= 0 ? m_stopAt : m_state.duration();
    bool finished = false;
    if (frame >= end) {
        if ((m_loop || (m_auditionClip && m_auditionLoop)) && m_rate > 0 && end > 0) {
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
        if (m_backgroundVideo || QGuiApplication::applicationState() == Qt::ApplicationActive)
            requestRender();
    }

    // Meters move at about 60 Hz; the clock ticks every 4 ms so frames
    // land on time, but redrawing every meter that often costs the GUI.
    if (m_feed && (!m_levelsClock.isValid() || m_levelsClock.elapsed() >= 16)) {
        m_levelsClock.restart();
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
    const qint64 samples = qMax<qint64>(m_state.sampleRate() / 25, m_state.framesToSamples(2));
    m_feed->burst(m_scene, m_state.framesToSamples(m_position), samples);
    if (m_native) {
        if (!m_native->active())
            m_native->start(m_feed);
    } else if (m_sink->state() != QAudio::ActiveState && m_sink->state() != QAudio::IdleState) {
        m_sink->start(m_feed);
    }
    m_scrubIdle.start();
}

bool Player::ensureNativeAudio()
{
    if (m_native)
        return true;
    AudioOutputOptions options = m_audioOptions;
    QString error;
    m_native = AudioOut::open(options.deviceClass, QString::fromUtf8(options.deviceId),
                              options.sampleRate > 0 ? options.sampleRate : TimelineState::defaultSampleRate, options.channels,
                              options.bufferMs * (options.extendBuffer ? 2 : 1), &error);
    if (!m_native) {
        setAudioError(tr("%1 Playing without sound.").arg(error));
        return false;
    }
    if (m_native->channels() != options.channels) {
        options.channels = m_native->channels();
        options.mapLeft = 0;
        options.mapRight = qMin(1, options.channels - 1);
    }
    options.sampleRate = m_native->sampleRate();
    options.usePreviews = m_options.usePreviews;
    m_feed = new AudioFeed(true, options);
    m_feed->open(QIODevice::ReadOnly);
    setAudioError({});
    return true;
}

bool Player::ensureAudio()
{
    if (m_audioOptions.deviceClass == QLatin1String("alsa") || m_audioOptions.deviceClass == QLatin1String("jack"))
        return ensureNativeAudio();
    if (!m_sink) {
        QAudioDevice device = QMediaDevices::defaultAudioOutput();
        for (const QAudioDevice &candidate : QMediaDevices::audioOutputs())
            if (!m_audioOptions.deviceId.isEmpty() && candidate.id() == m_audioOptions.deviceId)
                device = candidate;
        if (device.isNull()) {
            setAudioError(tr("No audio output device; playing without sound."));
            return false;
        }
        // The rate and channel count asked for in Audio Hardware when the
        // device takes them, else 48 kHz stereo.
        AudioOutputOptions options = m_audioOptions;
        QAudioFormat format;
        auto supported = [&] {
            for (const auto sampleFormat : {QAudioFormat::Float, QAudioFormat::Int16}) {
                format.setSampleFormat(sampleFormat);
                if (device.isFormatSupported(format))
                    return true;
            }
            return false;
        };
        format.setSampleRate(options.sampleRate > 0 ? options.sampleRate : TimelineState::defaultSampleRate);
        format.setChannelCount(options.channels);
        if (!supported()) {
            format.setSampleRate(TimelineState::defaultSampleRate);
            format.setChannelCount(2);
            if (!supported()) {
                setAudioError(tr("The audio device can't play 48 kHz stereo; playing without sound."));
                return false;
            }
        }
        if (format.channelCount() != options.channels) {
            options.channels = 2;
            options.mapLeft = 0;
            options.mapRight = 1;
        }
        options.sampleRate = format.sampleRate();
        options.usePreviews = m_options.usePreviews;
        m_feed = new AudioFeed(format.sampleFormat() == QAudioFormat::Float, options);
        m_feed->open(QIODevice::ReadOnly);
        m_sink = new QAudioSink(device, format);
        // Extend buffer doubles the device's buffer as well as the mix ahead.
        const int bufferMs = options.bufferMs * (options.extendBuffer ? 2 : 1);
        m_sink->setBufferSize(format.bytesForDuration(qint64(bufferMs) * 1000));
        setAudioError({});
    }
    return m_sink != nullptr;
}

void Player::startAudio()
{
    if (!ensureAudio())
        return;
    m_scrubIdle.stop();
    m_feed->start(audioScene(), m_state.framesToSamples(m_position), m_rate);
    if (m_native) {
        if (!m_native->start(m_feed)) {
            setAudioError(tr("%1 Playing without sound.").arg(m_native->error()));
            return;
        }
        m_audioLive = true;
        m_latency = m_native->latencySeconds();
        return;
    }
    m_sink->start(m_feed);
    if (m_sink->error() != QAudio::NoError) {
        setAudioError(tr("The audio device refused to start; playing without sound."));
        m_sink->stop();
        return;
    }
    m_audioLive = true;
    const QAudioFormat format = m_sink->format();
    m_latency = double(m_sink->bufferSize()) / qMax(1, format.bytesForDuration(1'000'000));
}

void Player::stopAudio()
{
    if (m_sink)
        m_sink->stop();
    if (m_native)
        m_native->stop();
    if (m_feed)
        m_feed->stop();
    m_audioLive = false;
}

int Player::soloChannel() const
{
    return AudioFeed::solo.load();
}

void Player::setSoloChannel(int which)
{
    which = which == 1 || which == 2 ? which : 0;
    if (AudioFeed::solo.exchange(which) != which)
        emit soloChannelChanged();
}
