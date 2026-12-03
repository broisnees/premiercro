#pragma once

#include "audiorack.h"
#include "effects.h"

#include <array>
#include <vector>

// Audio effects that keep state between chunks (filters, envelopes, delay
// lines). One AudioFx per clip lives as long as the clip plays
// continuously; a jump in position resets it.
class AudioFx {
public:
    // Processes `frames` interleaved stereo samples in place. `time` is the
    // clip's source time at the first sample (for keyframes) and `rate` the
    // sample rate.
    void process(const QVector<Effect> &effects, double time, float *samples, int frames, int rate);
    // The same chain on a bus of `channels` interleaved channels (5.1,
    // ambisonic, multichannel): wide effects take the whole bus, the rest
    // the first two channels, in chain order.
    void processWide(const QVector<Effect> &effects, double time, float *samples, int frames, int channels, int rate);
    void reset();
    // Names this chain's meters for their editors ("c<clip id>", "t<bus>").
    void setTag(const QString &tag) { m_rack.tag = tag; }

private:
    struct Biquad {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        std::array<double, 2> z1{}, z2{};
        float run(float x, int channel);
    };
    enum Shape { LowShelf, Peak, HighShelf, HighPass, LowPass };
    static void design(Biquad &filter, Shape shape, double frequency, double gainDb, double q, int rate);

    AudioRack m_rack; // the newer effects, one node each
    std::vector<Biquad> m_filters;
    std::vector<double> m_designed; // parameters each filter was designed with
    double m_envelope = 0;
    double m_limiterGain = 1;
    std::vector<float> m_delay;
    size_t m_delayIndex = 0;

    // Reverb: Freeverb's eight comb and four allpass filters per side.
    struct Line {
        std::vector<float> buffer;
        size_t index = 0;
        float store = 0;
    };
    std::array<std::array<Line, 8>, 2> m_combs;
    std::array<std::array<Line, 4>, 2> m_allpasses;
    int m_reverbRate = 0;
    // DeNoise: the noise floor it has learned and the smoothed gain.
    double m_floor = 1e-4;
    double m_noiseEnvelope = 0;
    double m_noiseGain = 1;
    std::array<double, 2> m_hiss{};
    // DeNoise splits into three bands: low (< 400 Hz), mid, high (> 3 kHz).
    std::array<double, 2> m_bandLow{}, m_bandHighLp{};
    std::array<double, 3> m_bandEnvelope{}, m_bandFloor{1e-4, 1e-4, 1e-4}, m_bandGain{1, 1, 1};
    // Chorus/Flanger and Pitch Shifter: a modulated delay line.
    std::vector<float> m_mod;
    size_t m_modIndex = 0;
    double m_phase = 0;
    // Click remover: the last samples, to see a spike coming.
    std::array<std::array<float, 3>, 2> m_recent{};
    // DeReverb: a fast envelope against a slow one.
    double m_fast = 0, m_slow = 0, m_dereverbGain = 1;
    std::array<double, 2> m_essLow{};
    double m_essEnv = 0;
    // Multiband compressor: each band's envelope, and the limiter's gain.
    std::array<double, 4> m_bandEnv{};
    double m_mbLimit = 1;
    std::vector<float> m_split[4];
public:
    // Gain reduction per band in dB, for the editor's meters (last block).
    std::array<float, 4> bandReduction{};
};
