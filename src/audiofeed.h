#pragma once

#include "audiodsp.h"

#include "compositor.h"

#include <QIODevice>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

struct SwrContext;

// How the monitors talk to the sound card, from Preferences > Audio and
// Audio Hardware.
struct AudioOutputOptions {
    QByteArray deviceId;      // empty is the system default
    QString deviceClass;      // "" or "pulse" through Qt Multimedia; "alsa" or "jack" directly (AudioOut)
    int bufferMs = 80;
    bool extendBuffer = false; // mix a second ahead instead of a quarter
    int sampleRate = 48000;   // the device's; the mix runs at the sequence's rate
    int channels = 2;         // device channels; L and R go where mapped
    int mapLeft = 0;
    int mapRight = 1;
    bool deviceClock = false; // playhead follows the sound card, not a timer
    bool shuttlePitch = true; // Maintain pitch while shuttling
    bool monoSum = false;     // Source Monitor: multichannel summed to mono
    bool usePreviews = false; // play rendered audio previews (the program)
    bool operator==(const AudioOutputOptions &) const = default;
};

// Shuttle audio: turns a source read at any speed (forward or back) into
// 48 kHz output chunks. With `keepPitch` it lays Hann-windowed grains read
// at the shuttle speed on a fixed 50% overlap, so 2x sounds at its own
// pitch; otherwise it resamples (varispeed, the pitch follows the speed).
class ShuttleReader {
public:
    using Fetch = std::function<void(qint64 from, int count, float *out)>;
    static constexpr int kChunk = 1024;
    void reset(double position);
    double position() const { return m_position; }
    // Fills kChunk stereo frames at `speed` and moves the read position on.
    void next(double speed, bool keepPitch, const Fetch &fetch, float *out);

private:
    double m_position = 0;
    std::vector<float> m_tail; // the second half of the last grain
    std::vector<float> m_source;
};

// Pull-mode source for QAudioSink. A producer thread mixes the timeline a
// little ahead into a buffer; the sink's reads only copy, so a slow decode
// never blocks the audio callback, and an underrun plays silence rather than
// stalling.
class AudioFeed : public QIODevice {
public:
    AudioFeed(bool floatSamples, const AudioOutputOptions &options, QObject *parent = nullptr);
    ~AudioFeed() override;

    // Plays from `sample` at `speed` (1 is normal playback, others shuttle).
    void start(const SequenceSet &scene, qint64 sample, double speed = 1);
    // Plays `count` samples from `sample`, then silence: audio scrubbing.
    void burst(const SequenceSet &scene, qint64 sample, qint64 count);
    // Loop playback without a gap: at `to` (sequence samples) the feed goes
    // on from `from`, with a short fade either side of the seam so it can't
    // click. to <= from turns it off. Set before start().
    void setLoop(qint64 from, qint64 to);
    // One chunk's worth of the seam: the mix from `at` for `count` samples,
    // wrapping at the loop. Public for tests.
    static void loopFades(float *stereo, int count, qint64 at, qint64 from, qint64 to);
    void stop();
    float takePeak(int channel);
    // Mean square of each channel since the last call (0 when nothing played).
    void takeMeanSquares(double out[2]);
    // Sums for the phase correlation meter since the last take: {LR, LL, RR}.
    void takeCorrelationSums(double out[3]);
    // Pearson correlation of left and right from those sums: +1 mono, 0
    // unrelated, -1 out of phase; 0 when either side is silent.
    static double correlation(const double sums[3]);
    // BS.1770 loudness of what the device played: momentary, short-term
    // (LUFS) and the highest true peak (dBTP) since resetLoudness().
    double momentaryLufs() const { return m_momentaryLufs.load(std::memory_order_relaxed); }
    double shortTermLufs() const { return m_shortTermLufs.load(std::memory_order_relaxed); }
    double truePeakDb() const { return m_truePeakDb.load(std::memory_order_relaxed); }
    void resetLoudness() { m_resetLoudness.store(true, std::memory_order_relaxed); }
    QVector<float> takeTrackPeaks();
    // The Mix's channel count (6 for 5.1) and each channel's peak since the
    // last take, before the fold to the device's stereo.
    int takeMixPeaks(float out[8]);

    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return 1 << 20; }

    // Writes stereo frames to a device with `channels` channels, left and
    // right on their mapped channels (both on one when they share it).
    static void mapChannels(const float *stereo, qint64 frames, float *out, int channels, int left, int right);
    // Audio Meters solo: 0 plays both channels, 1 only the left and 2 only
    // the right, each on both speakers. The meters still show the mix.
    static std::atomic<int> solo;
    // The top bar's playback volume (0..1, already curved): what I hear,
    // never what is exported or metered.
    static std::atomic<float> monitorGain;
    static void applySolo(float *stereo, qint64 frames, int which);

protected:
    qint64 readData(char *data, qint64 maxSize) override;
    qint64 writeData(const char *, qint64) override { return -1; }

private:
    qint64 available() const { return qint64(m_buffer.size() / 2) - m_read; }
    void produce();
    void resample(std::vector<float> &chunk, int mixRate);
    int m_swrIn = 0; // the rate m_swr converts from

    const bool m_float;
    const AudioOutputOptions m_options;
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
    float m_mixPeaks[8] = {};
    int m_mixChannels = 2;
    qint64 m_next = 0;
    qint64 m_loopFrom = 0, m_loopTo = -1;
    double m_speed = 1;
    std::vector<float> m_buffer; // stereo at the device's rate
    qint64 m_read = 0;
    float m_peak[2] = {0, 0};
    double m_sumSquares[2] = {0, 0};
    double m_sumLR = 0, m_corrLL = 0, m_corrRR = 0;
    dsp::LoudnessMeter m_loudness; // device thread only
    bool m_loudnessReady = false;
    std::atomic<bool> m_resetLoudness{false};
    std::atomic<double> m_momentaryLufs{-120}, m_shortTermLufs{-120}, m_truePeakDb{-120};
    qint64 m_squaredFrames = 0;
    SwrContext *m_swr = nullptr; // producer thread only
};
