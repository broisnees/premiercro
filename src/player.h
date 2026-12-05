#pragma once

#include <array>
#include <cmath>

#include "audiodsp.h"
#include "audiofeed.h"
#include "audioout.h"
#include "compositor.h"
#include "timelinestate.h"

#include <QElapsedTimer>
#include <QObject>
#include <QSizeF>
#include <QTimer>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

class QAudioSink;

// Plays a timeline state: decodes and composes frames on its own thread,
// keeps a few frames ahead while playing, and feeds the mixed sound to the
// audio device. The program and source monitors each own one.
class Player : public QObject {
    Q_OBJECT
    Q_PROPERTY(qint64 position READ position NOTIFY positionChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(double rate READ rate NOTIFY playingChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(double fps READ fps NOTIFY durationChanged)
    Q_PROPERTY(int frameWidth READ frameWidth NOTIFY durationChanged)
    Q_PROPERTY(int frameHeight READ frameHeight NOTIFY durationChanged)
    // View > Playback Resolution: the divisor while playing (Full 1, 1/2 up
    // to 1/16), or 0 for Auto, which starts at Full and steps down to 1/2
    // and 1/4 while frames take longer to make than the sequence's frame
    // period, and back up once they're quick again. A paused frame always
    // uses Paused Resolution.
    Q_PROPERTY(int resolution READ resolution WRITE setResolution NOTIFY resolutionChanged)
    // The divisor in use now: Auto's current step while playing.
    Q_PROPERTY(int currentDivisor READ currentDivisor NOTIFY resolutionChanged)
    // View > Paused Resolution: the divisor for a still frame (Full, 1/2 up
    // to 1/16), apart from the one used while playing.
    Q_PROPERTY(int pausedResolution READ pausedResolution WRITE setPausedResolution NOTIFY resolutionChanged)
    // View > High Quality Playback: frames at the sequence's own size,
    // however small the monitor, at the cost of smoothness.
    Q_PROPERTY(bool highQuality READ highQuality WRITE setHighQuality NOTIFY resolutionChanged)
    Q_PROPERTY(double levelLeft READ levelLeft NOTIFY levelsChanged)
    Q_PROPERTY(double levelRight READ levelRight NOTIFY levelsChanged)
    Q_PROPERTY(QString audioError READ audioError NOTIFY audioErrorChanged)
    Q_PROPERTY(bool loop READ loop WRITE setLoop NOTIFY loopChanged)
    // Recording: playback runs on past the sequence's end, into empty
    // time, until it is stopped, as Premiere's voice-over record does.
    Q_PROPERTY(bool runOn READ runOn WRITE setRunOn NOTIFY runOnChanged)
    // Global FX Mute: the monitor plays with every video effect off but
    // Motion and Opacity, for a quick before and after; the sequence keeps
    // them.
    Q_PROPERTY(bool fxMute READ fxMute WRITE setFxMute NOTIFY fxMuteChanged)
    // Before/After split: the frame with effects off left of `compareSplit`
    // (a fraction of the width), as edited right of it. `compareEffect`
    // {clip, index} compares one effect; empty compares every clip's whole
    // video effect stack (Motion, Opacity and Time Remapping stay on).
    Q_PROPERTY(bool compare READ compare WRITE setCompare NOTIFY compareChanged)
    Q_PROPERTY(double compareSplit READ compareSplit WRITE setCompareSplit NOTIFY compareChanged)
    Q_PROPERTY(QVariantMap compareEffect READ compareEffect WRITE setCompareEffect NOTIFY compareChanged)
    // Audio Meters' Solo buttons: 0 none, 1 left, 2 right (shared by every player).
    Q_PROPERTY(int soloChannel READ soloChannel WRITE setSoloChannel NOTIFY soloChannelChanged)
    Q_PROPERTY(QVariantList trackLevels READ trackLevels NOTIFY levelsChanged)
    // Audio Meters' Ballistics ("digital", "ppm", "vu", "k14", "k20") and
    // the digital meter's fall in dB/s: how levelLeft/levelRight move.
    Q_PROPERTY(QString meterBallistics READ meterBallistics WRITE setMeterBallistics NOTIFY optionsChanged)
    // Loudness of what's playing: momentary and short-term LUFS, and the
    // highest true peak since resetLoudness() (dBTP); -120 when silent.
    Q_PROPERTY(double momentaryLufs READ momentaryLufs NOTIFY levelsChanged)
    Q_PROPERTY(double shortTermLufs READ shortTermLufs NOTIFY levelsChanged)
    Q_PROPERTY(double truePeakDb READ truePeakDb NOTIFY levelsChanged)
    // Integrated (gated, BS.1770) loudness of what played since resetLoudness().
    Q_PROPERTY(double integratedLufs READ integratedLufs NOTIFY levelsChanged)
    // The mix's phase correlation, -1 to +1, smoothed over about 300 ms.
    Q_PROPERTY(double correlation READ correlation NOTIFY levelsChanged)
    // RMS of each channel over about 300 ms, as linear amplitude like levelLeft.
    Q_PROPERTY(double rmsLeft READ rmsLeft NOTIFY levelsChanged)
    Q_PROPERTY(double rmsRight READ rmsRight NOTIFY levelsChanged)
    // The Mix's channels (6 for a 5.1 sequence, else 2) and, when wider
    // than stereo, each one's level before the fold to the speakers, for
    // the Audio Meters' L R C LFE Ls Rs bars.
    Q_PROPERTY(int meterChannels READ meterChannels NOTIFY levelsChanged)
    Q_PROPERTY(QVariantList channelLevels READ channelLevels NOTIFY levelsChanged)
    Q_PROPERTY(double meterDecay READ meterDecay WRITE setMeterDecay NOTIFY optionsChanged)
    Q_PROPERTY(bool useProxies READ useProxies WRITE setUseProxies NOTIFY optionsChanged)
    // Playback statistics (Show Dropped Frame Indicator): frames shown per
    // second over the last half second of playing, and the frames skipped
    // because they weren't ready in time, since play started.
    Q_PROPERTY(double measuredFps READ measuredFps NOTIFY statsChanged)
    Q_PROPERTY(int droppedFrames READ droppedFrames NOTIFY statsChanged)

public:
    // Timeline preference: Play at the end starts over from the beginning.
    void setReturnToStart(bool on) { m_returnToStart = on; }
    // Playback preferences: how late the sound device is (the picture
    // waits that long), and whether to stop drawing frames while
    // A1Edit is in the background.
    void setAudioOffset(int ms) { m_audioOffset = qBound(-1000, ms, 1000) / 1000.0; }
    void setBackgroundVideo(bool on) { m_backgroundVideo = on; }
    explicit Player(QObject *parent = nullptr);
    ~Player() override;

    void setState(const TimelineState &state);
    void setScene(const SequenceSet &scene);
    const TimelineState &state() const { return m_state; }
    const SequenceSet &scene() const { return m_scene; }
    void setRenderOptions(const RenderOptions &options);
    RenderOptions renderOptions() const { return m_options; }
    bool useProxies() const { return m_options.useProxies; }
    void setUseProxies(bool on);
    QVariantList trackLevels() const;
    // Audio output: an empty id is the system default.
    void setAudioOutput(const AudioOutputOptions &options);
    AudioOutputOptions audioOutput() const { return m_audioOptions; }
    // Frames read ahead while playing: at most `frames`, and no more than
    // `budgetGb` of memory for them (0 keeps the current budget).
    void setPrefetch(int frames, double budgetGb = 0);
    // `zoomed`: the monitor is zoomed in past fit, so the picture renders
    // above the sequence's resolution (large stills, text stay sharp).
    void setViewSize(QSizeF pixels, bool zoomed = false);
    FrameLayers frame() const;

    qint64 position() const { return m_position; }
    bool playing() const { return m_playing; }
    double rate() const { return m_playing ? m_rate : 0; }
    qint64 duration() const { return m_state.duration(); }
    double fps() const { return m_state.fps(); }
    int frameWidth() const { return m_state.width; }
    int frameHeight() const { return m_state.height; }
    int resolution() const { return m_resolution; }
    void setResolution(int divisor);
    int pausedResolution() const { return m_pausedResolution; }
    void setPausedResolution(int divisor);
    int currentDivisor() const { return m_playing ? playingDivisor() : m_pausedResolution; }
    // Milliseconds the monitor took to draw the last frame after the
    // player made it (the software monitor flattens it on the CPU); Auto
    // counts that work too.
    void reportDisplayCost(double ms);
    bool highQuality() const { return m_highQuality; }
    void setHighQuality(bool on);
    double momentaryLufs() const { return m_loudnessReadings[0]; }
    double shortTermLufs() const { return m_loudnessReadings[1]; }
    double truePeakDb() const { return m_loudnessReadings[2]; }
    double integratedLufs() const
    {
        auto mean = [this](int from) {
            double power = 0;
            int blocks = 0;
            for (int i = std::max(0, from); i < int(m_gatedBlocks.size()); ++i) {
                power += m_gatedPower[i];
                blocks += m_gatedBlocks[i];
            }
            return blocks ? -0.691 + 10 * std::log10(power / blocks) : -120.0;
        };
        const double ungated = mean(0);
        if (ungated <= -70)
            return -120;
        // The relative gate: blocks within 10 LU of the absolutely gated mean.
        return mean(int(std::floor((ungated - 10 + 70) * 10)));
    }
    double correlation() const { return m_correlation; }
    double rmsLeft() const { return std::sqrt(m_rmsPower[0]); }
    double rmsRight() const { return std::sqrt(m_rmsPower[1]); }
    Q_INVOKABLE void resetLoudness()
    {
        if (m_feed)
            m_feed->resetLoudness();
        m_loudnessReadings[0] = m_loudnessReadings[1] = m_loudnessReadings[2] = -120;
        m_gatedBlocks.fill(0);
        m_gatedPower.fill(0);
        emit levelsChanged();
    }
    QString meterBallistics() const { return m_meterBallistics; }
    void setMeterBallistics(const QString &mode)
    {
        if (mode == m_meterBallistics)
            return;
        m_meterBallistics = mode;
        applyMeterMode();
        emit optionsChanged();
    }
    double meterDecay() const { return m_meterDecay; }
    void setMeterDecay(double decay)
    {
        if (decay == m_meterDecay || decay <= 0)
            return;
        m_meterDecay = decay;
        applyMeterMode();
        emit optionsChanged();
    }
    void applyMeterMode()
    {
        const dsp::MeterBallistics::Mode mode = m_meterBallistics == QLatin1String("ppm") ? dsp::MeterBallistics::Ppm
                                                : m_meterBallistics == QLatin1String("vu")  ? dsp::MeterBallistics::Vu
                                                : m_meterBallistics.startsWith(QLatin1Char('k')) ? dsp::MeterBallistics::K
                                                                                                 : dsp::MeterBallistics::Digital;
        for (auto &meter : m_ballistics)
            meter.setMode(mode, m_meterDecay);
    }
    int meterChannels() const { return Compositor::mixChannels(m_state.settings); }
    QVariantList channelLevels() const
    {
        QVariantList list;
        if (const int n = meterChannels(); n > 2)
            for (int c = 0; c < std::min(n, 8); ++c)
                list.append(double(m_channelLevels[c]));
        return list;
    }
    double levelLeft() const { return m_levels[0]; }
    double levelRight() const { return m_levels[1]; }
    QString audioError() const { return m_audioError; }
    bool loop() const { return m_loop; }
    int soloChannel() const;
    void setSoloChannel(int which);
    void setLoop(bool loop);
    bool runOn() const { return m_runOn; }
    bool fxMute() const { return m_fxMute; }
    void setFxMute(bool on);
    bool compare() const { return m_compare; }
    void setCompare(bool on);
    double compareSplit() const { return m_compareSplit; }
    void setCompareSplit(double at);
    QVariantMap compareEffect() const { return m_compareEffect; }
    void setCompareEffect(const QVariantMap &effect);
    // The two pictures side by side as one frame: `before` left of `at`
    // (0..1 of the width), `after` right of it, each a full-frame nested
    // layer cropped at the line, so both renderers draw it as they are.
    static FrameLayers splitFrame(const FrameLayers &before, const FrameLayers &after, double at);
    // `scene` with the compared effects off: one effect of the root
    // sequence's clip, or every non-intrinsic video effect everywhere.
    static SequenceSet beforeScene(const SequenceSet &scene, const QVariantMap &effect);
    void setRunOn(bool on) { if (on != m_runOn) { m_runOn = on; emit runOnChanged(); } }

    // Audio Hardware > Device Class: the classes this system offers and a
    // class's devices (AudioOut).
    Q_INVOKABLE static QVariantList audioDeviceClasses() { return AudioOut::classes(); }
    Q_INVOKABLE static QVariantList audioDevices(const QString &deviceClass) { return AudioOut::devices(deviceClass); }
    Q_INVOKABLE void seek(qint64 frame);
    // A seek from dragging the playhead: also plays a few milliseconds of
    // sound at the new spot when audio scrubbing is on.
    Q_INVOKABLE void scrub(qint64 frame);
    // Sample-level scrub (the Sample View with Shift): a short grain of
    // the sequence's sound from exactly `sample`, the picture on its frame.
    Q_INVOKABLE void scrubSample(qint64 sample);
    void setScrubAudio(bool on) { m_scrubAudio = on; }
    Q_INVOKABLE void step(int frames);
    // Top bar playback volume, 0..1 as the slider shows it (curved so the
    // middle of the slider sounds like half as loud); the mix, the meters
    // and exports don't change.
    Q_INVOKABLE static void setMonitorVolume(double level);
    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void togglePlay();
    Q_INVOKABLE void shuttle(int direction); // J, K, L
    // Shift+J / Shift+L: slow shuttle, a quarter speed first, then half.
    Q_INVOKABLE void shuttleSlow(int direction);
    // Audacity's Play-at-Speed (transcription): plays on at `speed`
    // (0.1 to 4), the sound keeping its pitch as shuttling does.
    Q_INVOKABLE void playAtSpeed(double speed);
    Q_INVOKABLE void playRange(qint64 from, qint64 to);
    // Effect Controls' Play Audio: one clip's audio alone, from `from` to
    // its end (looping with `loop`). Ends with pause().
    Q_INVOKABLE void auditionClip(int clipId, qint64 from, qint64 to, bool loop);
    Q_INVOKABLE int auditioning() const { return m_auditionClip; }
    Q_INVOKABLE QString timecode(qint64 frame) const { return m_state.displayTime(frame, m_timecodeStart); }
    // Frames the shown timecode counts from: a clip's own start timecode
    // in the Source monitor, 0 otherwise.
    void setTimecodeStart(qint64 frames) { m_timecodeStart = frames; }
    qint64 timecodeStart() const { return m_timecodeStart; }
    // Export Frame: the current frame at full sequence size.
    Q_INVOKABLE bool saveFrame(const QString &path);
    double measuredFps() const { return m_measuredFps; }
    int droppedFrames() const { return m_droppedFrames; }
    Q_INVOKABLE void resetStats();
    // Timings for A1EDIT_PERF (perfprobe.h): how long frames take to decode
    // and compose, and how long a seek waits for its frame.
    QVariantMap perfStats() const;
    void resetPerf();

signals:
    void positionChanged();
    void playingChanged();
    void durationChanged();
    void resolutionChanged();
    void levelsChanged();
    void soloChannelChanged();
    void audioErrorChanged();
    void loopChanged();
    void runOnChanged();
    void fxMuteChanged();
    void compareChanged();
    void frameReady();
    // Playing has its first frame and the clock runs (after play() or a
    // seek while playing).
    void clockStarted();
    void optionsChanged();
    void statsChanged();

private:
    void startPlayback();
    void tick();
    void requestRender();
    void renderLoop();
    void startAudio();
    void stopAudio();
    void setAudioError(const QString &error);
    double previewScale() const;
    qint64 lastFrame() const;
    bool m_returnToStart = true;
    double m_audioOffset = 0;
    qint64 m_timecodeStart = 0;
    bool m_backgroundVideo = true;

    // Shared with the render thread, under m_mutex.
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::thread m_thread;
    bool m_quit = false;
    SequenceSet m_renderScene;
    SequenceSet m_beforeScene; // compared: the scene with those effects off
    bool m_renderCompare = false;
    RenderOptions m_renderOptions;
    bool m_optionsDirty = false;
    quint64 m_generation = 1;
    qint64 m_wantFrame = 0;
    double m_wantScale = 0.5;
    bool m_wantPending = false;
    bool m_prefetch = false;
    qint64 m_prefetchLimit = 0;
    FrameLayers m_frame;
    std::map<qint64, FrameLayers> m_ahead;
    int m_prefetchFrames = 6;
    double m_prefetchBudget = 1024.0 * 1024.0 * 1024.0;
    int m_renderWidth = 1920, m_renderHeight = 1080;
    int prefetchLimitLocked() const;
    std::chrono::steady_clock::time_point m_wantAt; // when m_wantFrame was asked for
    double m_renderMsSum = 0, m_renderMsMax = 0;
    int m_renderCount = 0;
    double m_seekMsSum = 0, m_seekMsMax = 0;
    int m_seekCount = 0;

    // GUI thread only.
    TimelineState m_state;
    SequenceSet m_scene;
    RenderOptions m_options;
    QVector<float> m_trackLevels;
    AudioOutputOptions m_audioOptions;
    bool m_audioLive = false; // the sink is playing the feed (not a scrub)
    qint64 m_position = 0;
    bool m_playing = false;
    double m_rate = 1;
    qint64 m_playFrom = 0;
    qint64 m_stopAt = -1;
    bool m_loop = false;
    bool m_runOn = false;
    bool m_fxMute = false;
    bool m_compare = false;
    double m_compareSplit = 0.5;
    QVariantMap m_compareEffect;
    bool looping() const;
    void armLoop();
    int m_auditionClip = 0;
    bool m_auditionLoop = false;
    SequenceSet audioScene() const;
    int m_resolution = 0; // Auto
    int m_pausedResolution = 1;
    bool m_highQuality = false;
    void refreshScale();
    int playingDivisor() const { return m_resolution > 0 ? m_resolution : m_autoDivisor; }
    // Playback Resolution: Auto. Costs are smoothed milliseconds per frame;
    // the render one is written by the render thread under m_mutex.
    void adaptResolution();
    int m_autoDivisor = 1;
    double m_renderCost = 0;  // under m_mutex
    double m_displayCost = 0;
    int m_dropsSeen = 0;      // m_droppedFrames at the last look
    int m_quickFor = 0;       // looks in a row with time to spare
    double m_stepCost = 0;    // the cost that made Auto step down, until the next look
    bool m_autoGaveUp = false; // stepping down didn't help in this play
    QElapsedTimer m_adaptClock;
    QSizeF m_viewSize{960, 540};
    bool m_zoomed = false;
    QTimer m_timer;
    QTimer m_scrubIdle;
    QTimer m_scrubRelease; // lets the suspended scrub stream go
    bool m_scrubAudio = true;
    // Motion blur draws with a few samples while the playhead is dragged
    // (guarded by m_mutex); this timer brings full quality back once the
    // drag rests.
    QTimer m_draftIdle;
    bool m_draft = false;
    bool m_drawnDraft = false; // what the render thread's compositor is set to
    bool ensureAudio();
    bool ensureNativeAudio();
    QElapsedTimer m_clock;
    bool m_prerolling = false; // playing, waiting for the first frame
    QElapsedTimer m_prerollClock;
    double m_latency = 0;
    double m_levels[2] = {0, 0};
    float m_channelLevels[8] = {};
    dsp::MeterBallistics m_ballistics[2];
    double m_loudnessReadings[3] = {-120, -120, -120};
    // Momentary loudness every 100 ms while playing, binned by 0.1 LU from
    // -70 LUFS, for the integrated reading's two gates.
    std::array<int, 800> m_gatedBlocks{};
    std::array<double, 800> m_gatedPower{};
    double m_blockClock = 0;
    double m_correlation = 0;
    double m_rmsPower[2] = {0, 0};
    QString m_meterBallistics = QStringLiteral("digital");
    double m_meterDecay = 45; // what the old fixed 0.92 per 16 ms fell at
    QString m_audioError;
    QAudioSink *m_sink = nullptr;
    std::unique_ptr<AudioOut> m_native; // ALSA or JACK, in place of m_sink
    AudioFeed *m_feed = nullptr;
    void countShown();
    double m_measuredFps = 0;
    int m_droppedFrames = 0;
    qint64 m_lastShown = -1;
    int m_shownInWindow = 0;
    QElapsedTimer m_statsWindow;
    QElapsedTimer m_levelsClock; // meters redraw at display rate, not every tick
};
