#include "player.h"

#include <limits>
#include "audiofeed.h"
#include "effects.h"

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
    // A moment after the last scrub the sound stops. A Qt Multimedia sink is
    // suspended rather than stopped: opening a stream (a PipeWire context and
    // stream, on the GUI thread) at every drag start and tearing it down
    // (malloc_trim, about 19 ms) half a second after each one cost the drags
    // their first frames. It is let go after half a minute without a scrub.
    m_scrubIdle.setSingleShot(true);
    m_scrubIdle.setInterval(500);
    connect(&m_scrubIdle, &QTimer::timeout, this, [this] {
        if (m_playing)
            return;
        if (m_sink && !m_native && m_sink->state() == QAudio::ActiveState) {
            if (m_feed)
                m_feed->stop();
            m_sink->suspend();
            m_audioLive = false;
            m_scrubRelease.start();
        } else {
            stopAudio();
        }
    });
    m_scrubRelease.setSingleShot(true);
    m_scrubRelease.setInterval(30000);
    connect(&m_scrubRelease, &QTimer::timeout, this, [this] {
        if (!m_playing)
            stopAudio();
    });
    m_draftIdle.setSingleShot(true);
    m_draftIdle.setInterval(250);
    connect(&m_draftIdle, &QTimer::timeout, this, [this] {
        {
            std::lock_guard lock(m_mutex);
            m_draft = false;
            ++m_generation;
            m_ahead.clear();
        }
        requestRender();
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

QVariantMap Player::perfStats() const
{
    std::lock_guard lock(m_mutex);
    QVariantMap map;
    map["renderAvgMs"] = m_renderCount ? m_renderMsSum / m_renderCount : 0.0;
    map["renderMaxMs"] = m_renderMsMax;
    map["renderCount"] = m_renderCount;
    map["seekAvgMs"] = m_seekCount ? m_seekMsSum / m_seekCount : 0.0;
    map["seekMaxMs"] = m_seekMsMax;
    map["seekCount"] = m_seekCount;
    map["divisor"] = m_resolution > 0 ? m_resolution : m_autoDivisor;
    map["auto"] = m_resolution == 0;
    return map;
}

void Player::resetPerf()
{
    std::lock_guard lock(m_mutex);
    m_renderMsSum = m_renderMsMax = 0;
    m_renderCount = 0;
    m_seekMsSum = m_seekMsMax = 0;
    m_seekCount = 0;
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
    const bool meterWidth = Compositor::mixChannels(root->settings) != Compositor::mixChannels(m_state.settings);
    const bool format = root->fpsNum != m_state.fpsNum || root->fpsDen != m_state.fpsDen
                        || root->width != m_state.width || root->height != m_state.height;
    m_scene = scene;
    m_state = *root;
    {
        std::lock_guard lock(m_mutex);
        m_renderWidth = root->width;
        m_renderHeight = root->height;
        m_renderScene = scene;
        if (m_fxMute)
            for (TimelineState &state : m_renderScene.sequences)
                for (Clip &clip : state.clips)
                    for (Effect &effect : clip.effects)
                        if (const EffectDef *def = effects::find(effect.type); def && def->video && !def->intrinsic)
                            effect.enabled = false;
        m_renderCompare = m_compare;
        m_beforeScene = m_compare ? beforeScene(m_renderScene, m_compareEffect) : SequenceSet();
        ++m_generation;
        m_ahead.clear();
    }
    if (format || oldDuration != m_state.duration())
        emit durationChanged();
    if (meterWidth)
        emit levelsChanged(); // the Audio Meters show six bars or two
    if (m_position > m_state.duration())
        seek(m_state.duration());
    if (m_playing && m_feed && m_audioLive) {
        armLoop();
        m_feed->start(audioScene(), m_state.framesToSamples(m_position), m_rate);
    }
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
    // Comparing keeps a before picture with each: twice that.
    const double frameBytes = qMax(1.0, double(m_renderWidth) * m_renderHeight * scale * scale * (m_renderCompare ? 16.0 : 8.0));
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

void Player::setViewSize(QSizeF pixels, bool zoomed)
{
    if (pixels.width() < 2 || pixels.height() < 2 || (pixels == m_viewSize && zoomed == m_zoomed))
        return;
    m_viewSize = pixels;
    m_zoomed = zoomed;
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
// Auto goes no lower than this: past a quarter the picture is too soft to
// judge, and what's still slow then is decoding, which size doesn't change.
constexpr int kAutoLowest = 4;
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
    divisor = divisor <= 0 ? 0 : resolutionStep(divisor);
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
    if (m_playing && m_feed && m_audioLive) {
        // Turned on or off mid-play: the sound picks the change up afresh.
        armLoop();
        m_feed->start(audioScene(), m_state.framesToSamples(m_position), m_rate);
    }
    emit loopChanged();
}

FrameLayers Player::frame() const
{
    std::lock_guard lock(m_mutex);
    if (m_compare && m_frame.before)
        return splitFrame(*m_frame.before, m_frame, m_compareSplit);
    return m_frame;
}

FrameLayers Player::splitFrame(const FrameLayers &before, const FrameLayers &after, double at)
{
    at = std::clamp(at, 0.0, 1.0);
    FrameLayers out;
    out.frame = after.frame;
    out.width = after.width;
    out.height = after.height;
    out.generation = after.generation;
    out.transparent = after.transparent && before.transparent;
    const auto half = [&](const FrameLayers &picture, const QMarginsF &crop) {
        Layer layer;
        layer.kind = Layer::Nested;
        auto nested = std::make_shared<FrameLayers>(picture);
        nested->before.reset();
        layer.nested = nested;
        layer.size = QSizeF(after.width, after.height);
        layer.center = QPointF(after.width / 2.0, after.height / 2.0);
        layer.crop = crop;
        return layer;
    };
    if (at > 0)
        out.layers.append(half(before, QMarginsF(0, 0, 1 - at, 0)));
    if (at < 1)
        out.layers.append(half(after, QMarginsF(at, 0, 0, 0)));
    return out;
}

SequenceSet Player::beforeScene(const SequenceSet &scene, const QVariantMap &effect)
{
    SequenceSet before = scene;
    const int clipId = effect.value("clip").toInt();
    if (clipId > 0) {
        if (auto it = before.sequences.find(before.root); it != before.sequences.end())
            if (Clip *clip = it->find(clipId)) {
                const int index = effect.value("index").toInt();
                if (index >= 0 && index < clip->effects.size())
                    clip->effects[index].enabled = false;
            }
        return before;
    }
    for (TimelineState &state : before.sequences)
        for (Clip &clip : state.clips)
            for (Effect &e : clip.effects)
                if (const EffectDef *def = effects::find(e.type); def && def->video && !def->intrinsic)
                    e.enabled = false;
    return before;
}

void Player::setCompare(bool on)
{
    if (on == m_compare)
        return;
    m_compare = on;
    setScene(SequenceSet(m_scene)); // renders the before picture too, or stops
    emit compareChanged();
}

void Player::setCompareSplit(double at)
{
    at = std::clamp(at, 0.0, 1.0);
    if (std::abs(at - m_compareSplit) < 1e-6)
        return;
    {
        std::lock_guard lock(m_mutex);
        m_compareSplit = at;
    }
    // Both pictures are at hand: moving the line draws again, it doesn't
    // render.
    emit compareChanged();
}

void Player::setCompareEffect(const QVariantMap &effect)
{
    if (effect == m_compareEffect)
        return;
    m_compareEffect = effect;
    if (m_compare)
        setScene(SequenceSet(m_scene));
    emit compareChanged();
}

double Player::previewScale() const
{
    const double fit = m_highQuality ? 1.0 : qMin(m_viewSize.width() / m_state.width, m_viewSize.height() / m_state.height);
    // Zoomed in, the frame renders as large as it shows (to 4x, 8192 px),
    // so a big photo or a title keeps its detail instead of the sequence-size
    // frame blown up. At fit it never goes past the sequence's own size.
    const double most = m_zoomed && !m_highQuality ? qBound(1.0, 8192.0 / qMax(1, qMax(m_state.width, m_state.height)), 4.0) : 1.0;
    return qBound(0.05, fit, most) / currentDivisor();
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
        m_wantAt = std::chrono::steady_clock::now();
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
        const auto askedAt = m_wantAt;
        // A seek while paused: how long until its frame is handed over.
        const bool timedSeek = requested && !m_prefetch;
        const auto seekDone = [&] {
            if (!timedSeek)
                return;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - askedAt).count();
            m_seekMsSum += ms;
            m_seekMsMax = std::max(m_seekMsMax, ms);
            ++m_seekCount;
        };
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
                seekDone();
                QMetaObject::invokeMethod(this, &Player::frameReady, Qt::QueuedConnection);
                continue;
            }
        }

        const SequenceSet scene = m_renderScene;
        const bool compare = m_renderCompare;
        const SequenceSet before = compare ? m_beforeScene : SequenceSet();
        const double scale = m_wantScale;
        if (m_optionsDirty || m_draft != m_drawnDraft) {
            RenderOptions options = m_renderOptions;
            if (m_draft) {
                options.motionBlurCap = 4;
                options.draft = true;
            }
            compositor.setOptions(options);
            m_optionsDirty = false;
            m_drawnDraft = m_draft;
        }
        lock.unlock();
        FrameLayers result;
        bool ok = true;
        const auto started = std::chrono::steady_clock::now();
        try {
            result = compositor.layers(scene, frame, scale);
            if (compare)
                result.before = std::make_shared<FrameLayers>(compositor.layers(before, frame, scale));
        } catch (...) {
            ok = false;
        }
        const double renderMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        lock.lock();
        // Frames made while playing are what Auto resolution watches.
        if (m_prefetch)
            m_renderCost = m_renderCost > 0 ? m_renderCost * 0.8 + renderMs * 0.2 : renderMs;
        m_renderMsSum += renderMs;
        m_renderMsMax = std::max(m_renderMsMax, renderMs);
        ++m_renderCount;
        if (!ok || generation != m_generation)
            continue;
        result.generation = generation;
        if (requested) {
            m_frame = result;
            seekDone();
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

void Player::setFxMute(bool on)
{
    if (on == m_fxMute)
        return;
    m_fxMute = on;
    setScene(SequenceSet(m_scene)); // the render copy again, muted or not
    requestRender();
    emit fxMuteChanged();
}

void Player::setMonitorVolume(double level)
{
    level = qBound(0.0, level, 1.0);
    // About 40 dB of travel: a slider at half is roughly -12 dB.
    AudioFeed::monitorGain.store(level <= 0 ? 0.0f : float(std::pow(level, 2.0)), std::memory_order_relaxed);
}

void Player::play()
{
    if (m_state.duration() <= 0)
        return;
    if (m_playing && m_rate == 1)
        return;
    m_stopAt = -1;
    if (m_position >= lastFrame() && !m_runOn) {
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
    m_prerolling = false;
    m_timer.stop();
    stopAudio();
    {
        std::lock_guard lock(m_mutex);
        m_prefetch = false;
    }
    m_levels[0] = m_levels[1] = 0;
    m_rmsPower[0] = m_rmsPower[1] = 0;
    std::fill(std::begin(m_channelLevels), std::end(m_channelLevels), 0.0f);
    for (auto &meter : m_ballistics)
        meter.reset();
    m_trackLevels.fill(0.0f);
    emit levelsChanged();
    emit playingChanged();
    // The still frame comes back at the paused resolution.
    if (m_pausedResolution != playingDivisor()) {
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

void Player::playAtSpeed(double speed)
{
    if (m_state.duration() <= 0 || !std::isfinite(speed))
        return;
    speed = qBound(0.1, speed, 4.0);
    m_stopAt = -1;
    if (m_position >= lastFrame())
        m_position = 0;
    m_rate = speed;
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
    // A scrub just before Play: the frames played are exact ones.
    m_draftIdle.stop();
    {
        std::lock_guard lock(m_mutex);
        m_draft = false;
    }
    if (!was && m_pausedResolution != playingDivisor()) {
        std::lock_guard lock(m_mutex);
        ++m_generation;
        m_ahead.clear();
    }
    stopAudio();
    // The clock and the sound start once the first frame is there (see
    // tick()): started at once, a slow first frame (a seek far from a
    // keyframe) would cost a burst of dropped frames instead of a pause.
    m_prerolling = true;
    m_prerollClock.start();
    m_clock.start();
    m_timer.start();
    if (!was) {
        resetStats();
        m_dropsSeen = 0;
        m_quickFor = 0;
        m_stepCost = 0;
        m_autoGaveUp = false;
        m_adaptClock.invalidate();
    }
    requestRender();
    if (!was)
        emit playingChanged();
    else
        emit playingChanged(); // rate may have changed
}

void Player::tick()
{
    if (m_prerolling) {
        bool ready;
        {
            std::lock_guard lock(m_mutex);
            ready = m_frame.frame == m_position && m_frame.generation == m_generation;
        }
        // Not forever: a frame that never comes (an offline file still
        // trying) mustn't keep the sound from playing.
        if (!ready && m_prerollClock.elapsed() < 1000)
            return;
        m_prerolling = false;
        // Shuttling plays sound too, at its speed, as Premiere does.
        startAudio();
        m_clock.start();
        emit clockStarted();
    }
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

    // Running on (a recording) never reaches an end by itself.
    const qint64 end = m_stopAt >= 0 ? m_stopAt : m_runOn && m_rate > 0 ? std::numeric_limits<qint64>::max() : m_state.duration();
    bool finished = false;
    const qint64 loopFrom = m_stopAt >= 0 ? m_playFrom : 0;
    if (frame >= end && looping() && m_audioLive && m_rate == 1 && end > loopFrom) {
        // The sound wraps by itself (AudioFeed::setLoop); the picture
        // follows it round instead of restarting, so there's no gap.
        frame = loopFrom + (frame - end) % (end - loopFrom);
    } else if (frame >= end) {
        if (looping() && m_rate > 0 && end > 0) {
            m_position = loopFrom;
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
        const double seconds = m_levelsClock.isValid() ? std::min<qint64>(m_levelsClock.elapsed(), 250) / 1000.0 : 0.016;
        m_levelsClock.restart();
        double meanSquares[2];
        m_feed->takeMeanSquares(meanSquares);
        const double rmsK = std::exp(-seconds / 0.3);
        for (int channel = 0; channel < 2; ++channel) {
            m_levels[channel] = m_ballistics[channel].feed(m_feed->takePeak(channel), meanSquares[channel], seconds);
            m_rmsPower[channel] = m_rmsPower[channel] * rmsK + meanSquares[channel] * (1 - rmsK);
        }
        double sums[3];
        m_feed->takeCorrelationSums(sums);
        if (sums[1] + sums[2] > 1e-9) {
            const double k = std::exp(-seconds / 0.3);
            m_correlation = m_correlation * k + AudioFeed::correlation(sums) * (1 - k);
        } else {
            m_correlation *= 0.9; // silence drifts back to the middle
        }
        m_loudnessReadings[0] = m_feed->momentaryLufs();
        m_loudnessReadings[1] = m_feed->shortTermLufs();
        m_loudnessReadings[2] = m_feed->truePeakDb();
        m_blockClock += seconds;
        if (m_playing && m_blockClock >= 0.1) {
            m_blockClock = 0;
            const double m = m_loudnessReadings[0];
            if (m > -70) {
                const int bin = std::min<int>(int(m_gatedBlocks.size()) - 1, int((m + 70) * 10));
                ++m_gatedBlocks[bin];
                m_gatedPower[bin] += std::pow(10.0, (m + 0.691) / 10);
            }
        }
        // A 5.1 Mix's six channels fall back as the track meters do.
        float mixPeaks[8];
        m_feed->takeMixPeaks(mixPeaks);
        for (int c = 0; c < 8; ++c)
            m_channelLevels[c] = std::max(mixPeaks[c], m_channelLevels[c] * 0.92f);
        const QVector<float> peaks = m_feed->takeTrackPeaks();
        if (m_trackLevels.size() != peaks.size())
            m_trackLevels = QVector<float>(peaks.size(), 0.0f);
        for (int i = 0; i < peaks.size(); ++i)
            m_trackLevels[i] = qMax(peaks[i], m_trackLevels[i] * 0.92f);
        emit levelsChanged();
    }
    adaptResolution();
    if (finished)
        pause();
}

void Player::reportDisplayCost(double ms)
{
    if (m_playing)
        m_displayCost = m_displayCost > 0 ? m_displayCost * 0.8 + ms * 0.2 : ms;
}

void Player::adaptResolution()
{
    if (m_resolution != 0 || std::abs(m_rate) != 1.0 || m_state.fps() <= 0)
        return;
    // A look every half second; after a change, a whole second, so the
    // costs have been measured at the new size.
    if (!m_adaptClock.isValid()) {
        m_adaptClock.start();
        m_dropsSeen = m_droppedFrames;
        return;
    }
    if (m_adaptClock.elapsed() < (m_stepCost > 0 ? 1000 : 500))
        return;
    m_adaptClock.restart();
    double render;
    {
        std::lock_guard lock(m_mutex);
        render = m_renderCost;
    }
    // Making and drawing a frame overlap (the player reads ahead on its
    // thread while the monitor draws the last one), so the slower of the
    // two sets the pace.
    const double cost = qMax(render, m_displayCost);
    const double period = 1000.0 / m_state.fps();
    const int drops = m_droppedFrames - m_dropsSeen;
    m_dropsSeen = m_droppedFrames;
    if (cost <= 0)
        return;
    int next = m_autoDivisor;
    if (m_stepCost > 0) {
        // The first look after stepping down for being slow: a smaller
        // picture that costs about as much means size isn't what's slow
        // (decoding is), so the step is undone and Auto stays put until
        // the next play.
        if (cost > m_stepCost * 0.75) {
            next = m_autoDivisor / 2;
            m_autoGaveUp = true;
        }
        m_stepCost = 0;
    } else if ((cost > period * 0.85 || drops >= 3) && m_autoDivisor < kAutoLowest && !m_autoGaveUp) {
        next = m_autoDivisor * 2;
        // Only a step for slowness is checked afterwards; dropped frames
        // can come from the GPU's drawing, which this cost doesn't include.
        m_stepCost = cost > period * 0.85 ? cost : 0;
        m_quickFor = 0;
    } else if (drops == 0 && cost * 4 < period * 0.6 && m_autoDivisor > 1) {
        // Twice the size is up to four times the pixels: step back up only
        // when that would still leave room, two seconds running.
        if (++m_quickFor >= 4) {
            next = m_autoDivisor / 2;
            m_quickFor = 0;
        }
    } else {
        m_quickFor = 0;
    }
    if (next == m_autoDivisor)
        return;
    m_autoDivisor = qMax(1, next);
    // Measured afresh at the new size; frames already read ahead at the
    // old one are still worth showing.
    {
        std::lock_guard lock(m_mutex);
        m_renderCost = 0;
    }
    m_displayCost = 0;
    emit resolutionChanged();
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
    if (!m_playing) {
        std::lock_guard lock(m_mutex);
        m_draft = true;
    }
    m_draftIdle.start();
    seek(frame);
    if (!m_scrubAudio || m_playing || m_position == before || !ensureAudio())
        return;
    // About two frames of sound, at least 40 ms, so a slow drag still talks.
    const qint64 samples = qMax<qint64>(m_state.sampleRate() / 25, m_state.framesToSamples(2));
    m_feed->burst(m_scene, m_state.framesToSamples(m_position), samples);
    if (m_native) {
        if (!m_native->active())
            m_native->start(m_feed);
    } else if (m_sink->state() == QAudio::SuspendedState) {
        m_scrubRelease.stop();
        m_sink->resume(); // the stream kept from the last scrub
    } else if (m_sink->state() != QAudio::ActiveState && m_sink->state() != QAudio::IdleState) {
        m_sink->start(m_feed);
    }
    m_scrubIdle.start();
}

void Player::scrubSample(qint64 sample)
{
    if (m_playing || sample < 0)
        return;
    {
        std::lock_guard lock(m_mutex);
        m_draft = true;
    }
    m_draftIdle.start();
    seek(qint64(std::floor(m_state.samplesToFrames(double(sample)))));
    if (!m_scrubAudio || !ensureAudio())
        return;
    // 25 ms: long enough to hear, short enough that a slow drag moves it.
    m_feed->burst(m_scene, sample, m_state.sampleRate() / 40);
    if (m_native) {
        if (!m_native->active())
            m_native->start(m_feed);
    } else if (m_sink->state() == QAudio::SuspendedState) {
        m_scrubRelease.stop();
        m_sink->resume();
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

bool Player::looping() const
{
    return m_loop || (m_auditionClip && m_auditionLoop);
}

// The feed's loop seam, for plain-speed loops (shuttling restarts instead).
void Player::armLoop()
{
    if (!m_feed)
        return;
    const qint64 end = m_stopAt >= 0 ? m_stopAt : m_state.duration();
    const qint64 from = m_stopAt >= 0 ? m_playFrom : 0;
    if (looping() && m_rate == 1 && end > from)
        m_feed->setLoop(m_state.framesToSamples(from), m_state.framesToSamples(end));
    else
        m_feed->setLoop(0, -1);
}

void Player::startAudio()
{
    if (!ensureAudio())
        return;
    m_scrubIdle.stop();
    m_scrubRelease.stop();
    armLoop();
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
    if (m_sink->state() == QAudio::SuspendedState)
        m_sink->resume(); // the scrub's stream, already open
    else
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
