// Character and creative effects: Octaver, Tape Stop, Vocoder, Comb
// Filter, Formant Filter, Phase Rotator, Voice Filter (telephone, radio,
// megaphone, walkie-talkie, lo-fi), Tape and Tube Saturation, Exciter, Haas
// Widener, Mid/Side, Stereo Rotation and Vocal Reduction and Isolation.
#include "audiorack.h"

#include <array>

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

inline double glideFor(int rate) { return std::exp(-1.0 / (0.01 * rate)); }

// ---- Octaver --------------------------------------------------------------------------------
// An analog octave divider: the low-passed input's upward zero crossings
// flip a flip-flop (one octave down) and that one flips another (two
// down); each square takes the input's envelope and a tone low-pass.
// Octave up is the full-wave rectified input, DC removed.

class OctaverNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate) {
            m_rate = rate;
            for (auto &f : m_track)
                f.design(LowPass, 300, 0, M_SQRT1_2, rate);
            m_dc.design(HighPass1, 20, 0, M_SQRT1_2, rate);
        }
        const double tone = std::clamp(e.param(u"tone"_s, time), 100.0, 5000.0);
        if (tone != m_tone) {
            m_tone = tone;
            for (auto &f : m_toneLp)
                f.design(LowPass, tone, 0, M_SQRT1_2, rate);
        }
        m_dry.set(e.param(u"dry"_s, time) / 100);
        m_sub1.set(e.param(u"sub1"_s, time) / 100);
        m_sub2.set(e.param(u"sub2"_s, time) / 100);
        m_up.set(e.param(u"up"_s, time) / 100);
        const double g = glideFor(rate), envK = coefficient(15, rate);
        for (int i = 0; i < frames; ++i) {
            const float l = samples[i * 2], r = samples[i * 2 + 1], x = 0.5f * (l + r);
            const float low = m_track[1].run(m_track[0].run(x, 0), 0);
            m_env = std::max(double(std::abs(low)), envK * m_env);
            // Schmitt trigger at a tenth of the envelope, so noise can't flip it.
            const float hysteresis = float(0.1 * m_env) + 1e-5f;
            if (!m_high && low > hysteresis) {
                m_high = true;
                m_flip1 = !m_flip1;
                if (m_flip1)
                    m_flip2 = !m_flip2;
            } else if (m_high && low < -hysteresis) {
                m_high = false;
            }
            const float level = float(m_env);
            float s1 = (m_flip1 ? 1.0f : -1.0f) * level, s2 = (m_flip2 ? 1.0f : -1.0f) * level;
            s1 = m_toneLp[1].run(m_toneLp[0].run(s1, 0), 0);
            s2 = m_toneLp[1].run(m_toneLp[0].run(s2, 1), 1);
            const float up = m_dc.run(std::abs(x), 0);
            const float add = float(m_sub1.next(g) * s1 + m_sub2.next(g) * s2 + m_up.next(g) * up);
            const float dry = float(m_dry.next(g));
            samples[i * 2] = l * dry + add;
            samples[i * 2 + 1] = r * dry + add;
        }
    }
    void reset() override
    {
        for (auto &f : m_track) f.clear();
        for (auto &f : m_toneLp) f.clear();
        m_dc.clear();
        m_env = 0;
        m_high = m_flip1 = m_flip2 = false;
        m_dry.reset(); m_sub1.reset(); m_sub2.reset(); m_up.reset();
    }

private:
    int m_rate = 0;
    double m_tone = -1, m_env = 0;
    Biquad m_track[2], m_toneLp[2], m_dc;
    bool m_high = false, m_flip1 = false, m_flip2 = false;
    Smoothed m_dry, m_sub1, m_sub2, m_up;
};

// ---- Tape Stop ------------------------------------------------------------------------------
// The tape's Speed (keyframe it from 100 % down to 0 for a stop, or back
// up for a start): the sound is read from what has played at that speed,
// so it slows, drops in pitch and stops. Lag left behind stays (up to 20 s).

class TapeStopNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_line.resize(size_t(rate) * 20 + 8);
        m_speed.set(std::clamp(e.param(u"speed"_s, time) / 100, 0.0, 1.0));
        const double g = std::exp(-1.0 / (0.005 * rate));
        for (int i = 0; i < frames; ++i) {
            m_line.write(samples[i * 2], samples[i * 2 + 1]);
            // The lag grows by what the tape fell behind this sample.
            m_lag = std::min(m_lag + (1 - m_speed.next(g)), double(rate) * 20 - 4);
            for (int c = 0; c < 2; ++c) {
                // Under a sample behind: between this sample and the last.
                const float now = samples[i * 2 + c];
                samples[i * 2 + c] = m_lag >= 1 ? m_line.readCubic(c, m_lag) : float(now + (m_line.read(c, 1) - now) * m_lag);
            }
            m_line.advance();
        }
    }
    void reset() override
    {
        m_line.clear();
        m_lag = 0;
        m_speed.reset();
    }

private:
    DelayLine m_line;
    double m_lag = 0;
    Smoothed m_speed;
};

// ---- Vocoder --------------------------------------------------------------------------------
// The modulator (this track) is split into bands from 80 Hz to 10 kHz; each
// band's level is laid on the same band of the carrier (a sawtooth, noise,
// or another track as sidechain), the carrier band's own level divided out
// so its spectrum doesn't colour the result.

class VocoderNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int bands = std::clamp(int(e.param(u"bands"_s, time)), 4, kMax);
        if (bands != m_bands || rate != m_rate) {
            m_bands = bands;
            m_rate = rate;
            const double lo = 80, hi = std::min(10000.0, rate * 0.4);
            const double step = std::pow(hi / lo, 1.0 / (bands - 1));
            const double q = std::sqrt(step) / (step - 1); // bands meet at their -3 dB points
            for (int b = 0; b < bands; ++b) {
                const double hz = lo * std::pow(step, b);
                for (int k = 0; k < 2; ++k) {
                    m_mod[b][k].design(BandPass, hz, 0, q, rate);
                    m_car[b][k].design(BandPass, hz, 0, q, rate);
                }
            }
        }
        const int carrier = std::clamp(int(e.param(u"carrier"_s, time)), 0, 2);
        const double pitch = std::clamp(e.param(u"pitch"_s, time), 20.0, 2000.0);
        const double attack = coefficient(2, rate), release = coefficient(std::max(1.0, e.param(u"release"_s, time)), rate);
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        m_out.set(dbToGain(e.param(u"output"_s, time)));
        const double g = glideFor(rate);
        for (int i = 0; i < frames; ++i) {
            const float l = samples[i * 2], r = samples[i * 2 + 1], x = 0.5f * (l + r);
            float c;
            if (carrier == 2) {
                c = sidechain ? 0.5f * (sidechain[i * 2] + sidechain[i * 2 + 1]) : 0.0f;
            } else if (carrier == 1) {
                m_seed = m_seed * 1664525u + 1013904223u;
                c = float(int32_t(m_seed)) / 2147483648.0f * 0.5f;
            } else {
                // Band-limited, so high carrier pitches don't fold back
                // into the bands as inharmonic hash.
                c = float(m_osc.run(BlepOscillator::Saw, pitch, rate)) * 0.5f;
            }
            float wet = 0;
            for (int b = 0; b < m_bands; ++b) {
                const float mb = m_mod[b][1].run(m_mod[b][0].run(x, 0), 0);
                const float cb = m_car[b][1].run(m_car[b][0].run(c, 0), 0);
                double &me = m_modEnv[b], &ce = m_carEnv[b];
                const double am = std::abs(mb), ac = std::abs(cb);
                me = am > me ? attack * me + (1 - attack) * am : release * me + (1 - release) * am;
                ce = ac > ce ? attack * ce + (1 - attack) * ac : release * ce + (1 - release) * ac;
                wet += float(cb * me / (ce + 1e-4));
            }
            const double mix = m_mix.next(g), out = m_out.next(g);
            samples[i * 2] = float((l * (1 - mix) + wet * mix) * out);
            samples[i * 2 + 1] = float((r * (1 - mix) + wet * mix) * out);
        }
    }
    void reset() override
    {
        for (auto &band : m_mod) for (auto &f : band) f.clear();
        for (auto &band : m_car) for (auto &f : band) f.clear();
        m_modEnv = {};
        m_carEnv = {};
        m_osc.reset();
        m_mix.reset();
        m_out.reset();
    }

private:
    static constexpr int kMax = 32;
    int m_bands = 0, m_rate = 0;
    Biquad m_mod[kMax][2], m_car[kMax][2];
    std::array<double, kMax> m_modEnv{}, m_carEnv{};
    BlepOscillator m_osc;
    uint32_t m_seed = 1;
    Smoothed m_mix, m_out;
};

// ---- Comb Filter ----------------------------------------------------------------------------
// A delay of one period of Frequency added back (feedforward: notches
// between the harmonics) or fed around (feedback: peaks on them).

class CombNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_line.resize(size_t(rate / 20) + 8);
        m_delay.set(rate / std::clamp(e.param(u"frequency"_s, time), 20.0, 5000.0));
        const double gain = std::clamp(e.param(u"feedback"_s, time) / 100, -0.95, 0.95);
        const bool feedback = e.param(u"mode"_s, time) >= 0.5;
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const double g = glideFor(rate);
        // Normalised so the loudest frequency comes out at the input's level.
        const double norm = feedback ? 1 - std::abs(gain) : 1 / (1 + std::abs(gain));
        for (int i = 0; i < frames; ++i) {
            const double d = m_delay.next(g), mix = m_mix.next(g);
            for (int c = 0; c < 2; ++c) {
                const float x = samples[i * 2 + c];
                const float tap = m_line.read(c, d);
                const float y = feedback ? float(x + gain * tap) : float(x + gain * tap);
                m_store[c] = feedback ? y : x;
                samples[i * 2 + c] = float(x * (1 - mix) + y * norm * mix);
            }
            m_line.write(m_store[0], m_store[1]);
            m_line.advance();
        }
    }
    void reset() override
    {
        m_line.clear();
        m_store = {};
        m_delay.reset();
        m_mix.reset();
    }

private:
    DelayLine m_line;
    std::array<float, 2> m_store{};
    Smoothed m_delay, m_mix;
};

// ---- Formant Filter -------------------------------------------------------------------------
// Three resonances at a vowel's formants (A E I O U, morphing in between),
// shifted up or down, in parallel at falling levels: talking instruments.

class FormantNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        static const double table[5][3] = {{730, 1090, 2440}, {530, 1840, 2480}, {270, 2290, 3010}, {570, 840, 2410}, {300, 870, 2240}};
        static const double widths[3] = {80, 90, 120}, gains[3] = {1.0, 0.5, 0.25};
        const double vowel = std::clamp(e.param(u"vowel"_s, time), 0.0, 4.0);
        const double shift = std::exp2(std::clamp(e.param(u"shift"_s, time), -12.0, 12.0) / 12);
        const double resonance = std::clamp(e.param(u"resonance"_s, time), 0.25, 4.0);
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const int a = std::min(3, int(vowel));
        const double f = vowel - a;
        const double design[3] = {vowel, shift, resonance};
        if (rate != m_rate || !std::equal(design, design + 3, m_designed)) {
            m_rate = rate;
            std::copy(design, design + 3, m_designed);
            for (int k = 0; k < 3; ++k) {
                const double hz = std::min((table[a][k] * (1 - f) + table[a + 1][k] * f) * shift, rate * 0.45);
                m_band[k].design(BandPass, hz, 0, hz / widths[k] * resonance, rate);
            }
        }
        const double g = glideFor(rate);
        for (int i = 0; i < frames; ++i) {
            const double mix = m_mix.next(g);
            for (int c = 0; c < 2; ++c) {
                const float x = samples[i * 2 + c];
                float y = 0;
                for (int k = 0; k < 3; ++k)
                    y += float(gains[k]) * m_band[k].run(x, c);
                samples[i * 2 + c] = float(x * (1 - mix) + y * 1.5 * mix);
            }
        }
    }
    void reset() override
    {
        for (auto &b : m_band)
            b.clear();
        m_mix.reset();
    }

private:
    int m_rate = 0;
    double m_designed[3] = {-1, -1, -1};
    Biquad m_band[3];
    Smoothed m_mix;
};

// ---- Phase Rotator --------------------------------------------------------------------------
// All-pass stages around Frequency: the level of every frequency stays, but
// a lopsided waveform (a voice's) turns more symmetrical, so its peaks drop
// and it takes more gain before limiting.

class PhaseRotatorNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int stages = std::clamp(int(e.param(u"stages"_s, time)), 0, kMax);
        const double hz = std::clamp(e.param(u"frequency"_s, time), 20.0, 2000.0);
        if (hz != m_hz || rate != m_rate) {
            m_hz = hz;
            m_rate = rate;
            for (auto &f : m_ap)
                f.design(AllPass, hz, 0, 0.7, rate);
        }
        for (int i = 0; i < frames; ++i)
            for (int c = 0; c < 2; ++c) {
                float x = samples[i * 2 + c];
                for (int s = 0; s < stages; ++s)
                    x = m_ap[s].run(x, c);
                samples[i * 2 + c] = x;
            }
    }
    void reset() override
    {
        for (auto &f : m_ap)
            f.clear();
    }

private:
    static constexpr int kMax = 8;
    double m_hz = -1;
    int m_rate = 0;
    Biquad m_ap[kMax];
};

// ---- Voice Filter ---------------------------------------------------------------------------
// The sound of a small speaker: Telephone, AM Radio, Megaphone,
// Walkie-Talkie or Lo-Fi, each a band, some drive (and a horn's peak, or a
// crushed sample rate), plus line noise.

class VoiceFilterNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        struct Kind { double low, high, drive, peakHz, peakDb, bits, hold; };
        static const Kind kinds[5] = {
            {300, 3400, 0.3, 0, 0, 0, 0},       // Telephone
            {120, 4500, 0.4, 1500, 3, 0, 0},    // AM Radio
            {450, 4000, 0.8, 1800, 8, 0, 0},    // Megaphone
            {400, 2800, 1.0, 1200, 4, 0, 0},    // Walkie-Talkie
            {60, 7000, 0.2, 0, 0, 8, 11025}};   // Lo-Fi
        const int type = std::clamp(int(e.param(u"type"_s, time)), 0, 4);
        if (type != m_type || rate != m_rate) {
            m_type = type;
            m_rate = rate;
            const Kind &k = kinds[type];
            for (int s = 0; s < 2; ++s) {
                m_hp[s].design(HighPass, k.low, 0, M_SQRT1_2, rate);
                m_lp[s].design(LowPass, std::min(k.high, rate * 0.45), 0, M_SQRT1_2, rate);
            }
            m_peak.design(Peak, k.peakHz > 0 ? k.peakHz : 1000, k.peakDb, 1.5, rate);
        }
        const Kind &k = kinds[type];
        const double amount = std::clamp(e.param(u"amount"_s, time) / 100, 0.0, 1.0);
        const double drive = 1 + 20 * k.drive * amount;
        const float noise = float(dbToGain(-70 + 40 * std::clamp(e.param(u"noise"_s, time) / 100, 0.0, 1.0)));
        const bool noisy = e.param(u"noise"_s, time) > 0;
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const double g = glideFor(rate);
        const double holdStep = k.hold > 0 ? k.hold / rate : 1;
        const float levels = k.bits > 0 ? float(std::exp2(k.bits - 1)) : 0;
        for (int i = 0; i < frames; ++i) {
            const double mix = m_mix.next(g);
            m_holdPhase += holdStep;
            const bool take = m_holdPhase >= 1;
            if (take)
                m_holdPhase -= 1;
            for (int c = 0; c < 2; ++c) {
                const float x = samples[i * 2 + c];
                float y = m_lp[1].run(m_lp[0].run(m_hp[1].run(m_hp[0].run(x, c), c), c), c);
                if (k.peakDb != 0)
                    y = m_peak.run(y, c);
                y = float(std::tanh(y * drive) / drive);
                if (levels > 0) {
                    if (take)
                        m_held[c] = std::round(y * levels) / levels;
                    y = m_held[c];
                }
                if (noisy) {
                    m_seed = m_seed * 1664525u + 1013904223u;
                    y += noise * float(int32_t(m_seed)) / 2147483648.0f;
                }
                samples[i * 2 + c] = float(x * (1 - mix) + y * mix);
            }
        }
    }
    void reset() override
    {
        for (int s = 0; s < 2; ++s) {
            m_hp[s].clear();
            m_lp[s].clear();
        }
        m_peak.clear();
        m_held = {};
        m_holdPhase = 0;
        m_mix.reset();
    }

private:
    int m_type = -1, m_rate = 0;
    Biquad m_hp[2], m_lp[2], m_peak;
    std::array<float, 2> m_held{};
    double m_holdPhase = 0;
    uint32_t m_seed = 3;
    Smoothed m_mix;
};

// ---- Tape and Tube Saturation -----------------------------------------------------------------
// Both oversampled twice. Tape: a soft symmetric curve (odd harmonics), the
// head bump around 90 Hz and the top rolling off with Warmth, wow and
// flutter wobbling the speed, and hiss. Tube: an asymmetric curve set by
// Bias (even harmonics). Each keeps small signals at unity, so more drive
// is more colour, not just louder.

class SaturationNode : public AudioNode {
public:
    explicit SaturationNode(bool tape) : m_tape(tape) {}
    // 2x oversampling's filters (15 samples) and, for tape, the wobble's centre delay.
    static int latencyFor(bool tape, int rate) { return 15 + (tape ? int(0.002 * rate) + 1 : 0); }

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_os.setup(2);
        m_rate = rate;
        const double drive = 1 + std::clamp(e.param(u"drive"_s, time), 0.0, 100.0) / 100 * 9;
        const double bias = m_tape ? 0.0 : std::clamp(e.param(u"bias"_s, time) / 100, 0.0, 1.0) * 0.5;
        const double warmth = m_tape ? std::clamp(e.param(u"warmth"_s, time) / 100, 0.0, 1.0) : 0.0;
        const double tone = m_tape ? 20000 - 12000 * warmth : std::clamp(e.param(u"tone"_s, time), 1000.0, 20000.0);
        const double design[3] = {warmth, tone, double(rate)};
        if (!std::equal(design, design + 3, m_designed)) {
            std::copy(design, design + 3, m_designed);
            m_bump.design(Peak, 90, 3 * warmth, 1.0, rate);
            m_top.design(LowPass, std::min(tone, rate * 0.45), 0, M_SQRT1_2, rate);
        }
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        m_out.set(dbToGain(e.param(u"output"_s, time)));
        const double wow = m_tape ? std::clamp(e.param(u"wowFlutter"_s, time) / 100, 0.0, 1.0) : 0.0;
        const float hiss = m_tape && e.param(u"hiss"_s, time) > 0 ? float(dbToGain(-90 + 40 * std::clamp(e.param(u"hiss"_s, time) / 100, 0.0, 1.0))) : 0.0f;
        const int base = m_tape ? int(0.002 * rate) : 0;
        if (m_tape)
            m_line.resize(size_t(base) * 2 + 8);
        m_dry.resize(size_t(latencyFor(m_tape, rate)) + 4);
        // The curve and its slope at rest, for unity small-signal gain.
        const double rest = std::tanh(drive * bias), slope = drive * (1 - rest * rest);
        const double g = glideFor(rate);
        for (int i = 0; i < frames; ++i) {
            const double mix = m_mix.next(g), out = m_out.next(g);
            float shaped[2];
            for (int c = 0; c < 2; ++c) {
                float up[2];
                m_os.up(c, samples[i * 2 + c], up);
                for (float &v : up)
                    v = float((std::tanh(drive * (v + bias)) - rest) / slope);
                shaped[c] = m_os.down(c, up);
                if (m_tape)
                    shaped[c] = m_bump.run(shaped[c], c);
                shaped[c] = m_top.run(shaped[c], c);
            }
            if (m_tape) {
                // Wow (0.6 Hz) and flutter (7 Hz plus a slower drift) move the read point.
                m_wowPhase += 0.6 / rate;
                m_flutterPhase += 7.0 / rate;
                const double wobble = wow * (0.7 * std::sin(2 * M_PI * m_wowPhase) + 0.3 * std::sin(2 * M_PI * m_flutterPhase));
                m_line.write(shaped[0], shaped[1]);
                for (int c = 0; c < 2; ++c) {
                    shaped[c] = m_line.readCubic(c, base + wobble * base * 0.9);
                    if (hiss > 0) {
                        m_seed = m_seed * 1664525u + 1013904223u;
                        shaped[c] += hiss * float(int32_t(m_seed)) / 2147483648.0f;
                    }
                }
                m_line.advance();
            }
            // The dry path waits as long as the wet one.
            m_dry.write(samples[i * 2], samples[i * 2 + 1]);
            const int lag = latencyFor(m_tape, rate);
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = float((m_dry.read(c, lag) * (1 - mix) + shaped[c] * mix) * out);
            m_dry.advance();
        }
    }
    void reset() override
    {
        m_os.clear();
        m_bump.clear();
        m_top.clear();
        m_line.clear();
        m_dry.clear();
        m_mix.reset();
        m_out.reset();
    }
    int latency() const override { return m_rate > 0 ? latencyFor(m_tape, m_rate) : 0; }

private:
    bool m_tape;
    int m_rate = 48000;
    Oversampler m_os;
    Biquad m_bump, m_top;
    double m_designed[3] = {-1, -1, -1};
    DelayLine m_line, m_dry;
    double m_wowPhase = 0, m_flutterPhase = 0;
    uint32_t m_seed = 5;
    Smoothed m_mix, m_out;
};

// ---- Exciter --------------------------------------------------------------------------------
// The highs above Frequency are saturated (odd: a soft clip; even: a
// rectifier) and the new harmonics, high-passed again, are added back.

class ExciterNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double hz = std::clamp(e.param(u"frequency"_s, time), 500.0, 15000.0);
        if (hz != m_hz || rate != m_rate) {
            m_hz = hz;
            m_rate = rate;
            for (int s = 0; s < 2; ++s) {
                m_in[s].design(HighPass, std::min(hz, rate * 0.4), 0, M_SQRT1_2, rate);
                m_out[s].design(HighPass, std::min(hz, rate * 0.4), 0, M_SQRT1_2, rate);
            }
        }
        const double drive = 1 + std::clamp(e.param(u"drive"_s, time), 0.0, 100.0) / 100 * 19;
        const bool even = e.param(u"mode"_s, time) >= 0.5;
        m_amount.set(std::clamp(e.param(u"amount"_s, time) / 100, 0.0, 2.0));
        const double g = glideFor(rate);
        for (int i = 0; i < frames; ++i) {
            const double amount = m_amount.next(g);
            for (int c = 0; c < 2; ++c) {
                const float x = samples[i * 2 + c];
                const float h = m_in[1].run(m_in[0].run(x, c), c);
                const float s = even ? float(std::abs(h * drive) / drive) : float(std::tanh(h * drive) / drive);
                const float harmonics = m_out[1].run(m_out[0].run(s, c), c);
                samples[i * 2 + c] = float(x + harmonics * amount);
            }
        }
    }
    void reset() override
    {
        for (int s = 0; s < 2; ++s) {
            m_in[s].clear();
            m_out[s].clear();
        }
        m_amount.reset();
    }

private:
    double m_hz = -1;
    int m_rate = 0;
    Biquad m_in[2], m_out[2];
    Smoothed m_amount;
};

// ---- Stereo tools -----------------------------------------------------------------------------

// Haas: one side a few milliseconds late reads as wide (not mono-safe).
class HaasNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_line.resize(size_t(rate / 20) + 8);
        m_delay.set(std::clamp(e.param(u"delay"_s, time), 0.0, 40.0) * 0.001 * rate);
        const int side = e.param(u"side"_s, time) >= 0.5 ? 0 : 1; // 0 delays left, 1 right
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const double g = glideFor(rate);
        for (int i = 0; i < frames; ++i) {
            m_line.write(samples[i * 2], samples[i * 2 + 1]);
            const double d = m_delay.next(g), mix = m_mix.next(g);
            float &x = samples[i * 2 + side];
            const float late = d >= 1 ? m_line.readCubic(side, d) : float(x + (m_line.read(side, 1) - x) * d);
            m_line.advance();
            x = float(x * (1 - mix) + late * mix);
        }
    }
    void reset() override
    {
        m_line.clear();
        m_delay.reset();
        m_mix.reset();
    }

private:
    DelayLine m_line;
    Smoothed m_delay, m_mix;
};

// Mid/Side: encode L/R to M/S, decode back, or set the mid and side levels.
class MidSideNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int mode = std::clamp(int(e.param(u"mode"_s, time)), 0, 2);
        m_mid.set(dbToGain(e.param(u"midGain"_s, time)));
        m_side.set(dbToGain(e.param(u"sideGain"_s, time)));
        const double g = glideFor(rate);
        for (int i = 0; i < frames; ++i) {
            const double a = samples[i * 2], b = samples[i * 2 + 1];
            const double mg = m_mid.next(g), sg = m_side.next(g);
            if (mode == 0) { // L/R in, M/S out
                samples[i * 2] = float((a + b) * 0.5 * mg);
                samples[i * 2 + 1] = float((a - b) * 0.5 * sg);
            } else if (mode == 1) { // M/S in, L/R out
                samples[i * 2] = float(a * mg + b * sg);
                samples[i * 2 + 1] = float(a * mg - b * sg);
            } else {
                const double mid = (a + b) * 0.5 * mg, side = (a - b) * 0.5 * sg;
                samples[i * 2] = float(mid + side);
                samples[i * 2 + 1] = float(mid - side);
            }
        }
    }
    void reset() override
    {
        m_mid.reset();
        m_side.reset();
    }

private:
    Smoothed m_mid, m_side;
};

// Stereo Rotation: turns the image (a center sound swings toward a side).
class StereoRotationNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_angle.set(std::clamp(e.param(u"angle"_s, time), -90.0, 90.0) * M_PI / 180);
        const double g = glideFor(rate);
        for (int i = 0; i < frames; ++i) {
            const double t = m_angle.next(g), c = std::cos(t), s = std::sin(t);
            const double l = samples[i * 2], r = samples[i * 2 + 1];
            samples[i * 2] = float(l * c - r * s);
            samples[i * 2 + 1] = float(l * s + r * c);
        }
    }
    void reset() override { m_angle.reset(); }

private:
    Smoothed m_angle;
};

// ---- Vocal Reduction and Isolation ------------------------------------------------------------
// Audacity's effect, spectrally: in each bin, how alike left and right are
// (in level and phase) says how much of it sits in the center; Remove takes
// that much of the mid out of both sides, Isolate keeps only it, within
// the Low Cut to High Cut band.

class VocalReductionNode : public AudioNode {
public:
    static int sizeFor(int rate) { return rate > 50000 ? 4096 : 2048; }

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int size = sizeFor(rate);
        if (size != m_stft.size()) {
            m_stft.setup(size);
            m_mask.assign(size_t(size / 2 + 1), 0.0f);
        }
        const int action = std::clamp(int(e.param(u"action"_s, time)), 0, 3);
        const double strength = std::clamp(e.param(u"strength"_s, time), 0.1, 50.0);
        const double lowCut = e.param(u"lowCut"_s, time), highCut = e.param(u"highCut"_s, time);
        const int bins = size / 2 + 1;
        const int lo = int(lowCut * size / rate), hi = std::min(bins - 1, int(highCut * size / rate));
        m_stft.processStereo(samples, frames, [&](std::complex<float> *l, std::complex<float> *r) {
            for (int k = 0; k < bins; ++k) {
                const float power = std::norm(l[k]) + std::norm(r[k]);
                // 1 when left and right are the same, 0 when unrelated or opposite.
                const float alike = power > 1e-20f ? std::max(0.0f, 2 * (l[k] * std::conj(r[k])).real() / power) : 0.0f;
                const float m = k >= lo && k <= hi ? float(std::pow(alike, strength)) : 0.0f;
                // A touch of smoothing in time keeps it from warbling.
                m_mask[size_t(k)] = 0.5f * m_mask[size_t(k)] + 0.5f * m;
                const std::complex<float> mid = (l[k] + r[k]) * 0.5f * m_mask[size_t(k)];
                switch (action) {
                case 0: l[k] -= mid; r[k] -= mid; break;                       // Remove Center
                case 1: l[k] = mid; r[k] = mid; break;                         // Isolate Center
                case 2: l[k] = r[k] = (l[k] + r[k]) * 0.5f - mid; break;       // Remove Center to Mono
                case 3: l[k] = r[k] = (l[k] - r[k]) * 0.5f; break;           // Remove Center Classic (mono)
                }
            }
        });
    }
    void reset() override
    {
        m_stft.clear();
        std::fill(m_mask.begin(), m_mask.end(), 0.0f);
    }
    int latency() const override { return m_stft.size(); }

private:
    Stft m_stft;
    std::vector<float> m_mask;
};

// ---- Rotary Speaker -----------------------------------------------------------------------
// The organ cabinet with spinning horn and drum. Below 800 Hz the drum's
// baffle turns slowly, above it the horn; each throws its sound round the
// room, so two microphones Spread apart hear it louder as it points at
// them and pitched up and down as it swings towards and away (Doppler, a
// delay moving by the rotor's radius). Slow (chorale), Fast (tremolo) and
// Brake; the rotors take their time to change speed, the heavy drum more
// than the horn. Drive warms the amplifier in front.

class RotaryNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate) {
            m_rate = rate;
            m_split.design(800, rate);
            m_horn.resize(size_t(0.004 * rate) + 8);
            m_drum.resize(size_t(0.004 * rate) + 8);
            reset();
        }
        const int speed = std::clamp(int(e.param(u"speed"_s, time)), 0, 2);
        const double hornTarget = speed == 0 ? 0.8 : speed == 1 ? 6.8 : 0.0;
        const double drumTarget = speed == 0 ? 0.67 : speed == 1 ? 5.9 : 0.0;
        const double hornK = 1 - std::exp(-1.0 / ((hornTarget > m_hornHz ? 0.6 : 1.2) * rate));
        const double drumK = 1 - std::exp(-1.0 / ((drumTarget > m_drumHz ? 3.5 : 4.5) * rate));
        const float hornLevel = float(std::clamp(e.param(u"horn"_s, time) / 100, 0.0, 1.0));
        const float drumLevel = float(std::clamp(e.param(u"drum"_s, time) / 100, 0.0, 1.0));
        const double spread = std::clamp(e.param(u"spread"_s, time), 0.0, 180.0) * M_PI / 360; // each mic's angle off centre
        const double drive = std::clamp(e.param(u"drive"_s, time) / 100, 0.0, 1.0);
        const double pre = 1 + 9 * drive, post = 1 / std::tanh(pre);
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        // The horn's mouth swings 15 cm about the axle, the drum's 10 cm.
        const double hornRadius = 0.15 / 343 * rate, drumRadius = 0.1 / 343 * rate;
        const double glide = coefficient(10, rate);
        for (int i = 0; i < frames; ++i) {
            m_hornHz += (hornTarget - m_hornHz) * hornK;
            m_drumHz += (drumTarget - m_drumHz) * drumK;
            m_hornAngle = std::fmod(m_hornAngle + 2 * M_PI * m_hornHz / rate, 2 * M_PI);
            m_drumAngle = std::fmod(m_drumAngle + 2 * M_PI * m_drumHz / rate, 2 * M_PI);
            double x = 0.5 * (samples[i * 2] + samples[i * 2 + 1]);
            if (drive > 0)
                x = x * (1 - drive) + std::tanh(x * pre) * post * drive;
            float low, high;
            m_split.run(float(x), 0, low, high);
            m_horn.write(high, high);
            m_drum.write(low, low);
            const double mix = m_mix.next(glide);
            for (int c = 0; c < 2; ++c) {
                const double mic = c == 0 ? -spread : spread;
                const double h = m_hornAngle - mic, d = m_drumAngle - mic;
                // Delay shortest (pitch rising) as the mouth comes toward the mic.
                const float hornOut = m_horn.readCubic(c, 2 + hornRadius * (1 - std::sin(h))) * float(0.55 + 0.45 * std::cos(h));
                const float drumOut = m_drum.readCubic(c, 2 + drumRadius * (1 - std::sin(d))) * float(0.75 + 0.25 * std::cos(d));
                const float wet = hornOut * hornLevel + drumOut * drumLevel;
                samples[i * 2 + c] = float(samples[i * 2 + c] * (1 - mix) + wet * mix);
            }
            m_horn.advance();
            m_drum.advance();
        }
    }
    void reset() override
    {
        m_split.clear();
        m_horn.clear();
        m_drum.clear();
        m_hornAngle = m_drumAngle = 0;
        m_hornHz = 0.8;
        m_drumHz = 0.67;
        m_mix.reset();
    }

private:
    int m_rate = 0;
    double m_hornAngle = 0, m_drumAngle = 0, m_hornHz = 0.8, m_drumHz = 0.67;
    Lr4Split m_split;
    DelayLine m_horn, m_drum;
    Smoothed m_mix;
};

// ---- Ensemble -------------------------------------------------------------------------------
// The string ensemble's chorus: three delay voices around 7 ms, each moved
// by a slow sweep and a fast shimmer, the three a third of a turn apart,
// so no two move together. The voices are panned left, centre and right.
// Thicker and more even than a chorus; what string machines did.

class EnsembleNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate) {
            m_rate = rate;
            m_line.resize(size_t(0.02 * rate) + 8);
            reset();
        }
        const double slowHz = std::clamp(e.param(u"rate"_s, time), 0.05, 5.0);
        const double fastHz = std::clamp(e.param(u"shimmerRate"_s, time), 2.0, 12.0);
        const double depth = std::clamp(e.param(u"depth"_s, time) / 100, 0.0, 1.0);
        const double spread = std::clamp(e.param(u"spread"_s, time) / 100, 0.0, 1.0);
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const double base = 0.007 * rate, slow = 0.0025 * rate * depth, fast = 0.0003 * rate * depth;
        const double glide = coefficient(10, rate);
        for (int i = 0; i < frames; ++i) {
            const float l = samples[i * 2], r = samples[i * 2 + 1];
            m_line.write(0.5f * (l + r), 0.5f * (l + r));
            float voice[3];
            for (int v = 0; v < 3; ++v) {
                const double offset = v / 3.0;
                const double d = base + slow * std::sin(2 * M_PI * (m_slow + offset)) + fast * std::sin(2 * M_PI * (m_fast + offset));
                voice[v] = m_line.readCubic(0, d);
            }
            m_line.advance();
            // Left, centre, right, with Spread 0 all in the middle.
            const float side = float(spread), keep = 1 - side;
            const float wl = (voice[0] * (keep + side) + voice[1] * 0.7071f + voice[2] * keep) / 2.0f;
            const float wr = (voice[2] * (keep + side) + voice[1] * 0.7071f + voice[0] * keep) / 2.0f;
            const float mix = float(m_mix.next(glide));
            samples[i * 2] = l * (1 - mix * 0.5f) + wl * mix;
            samples[i * 2 + 1] = r * (1 - mix * 0.5f) + wr * mix;
            m_slow += slowHz / rate;
            m_slow -= std::floor(m_slow);
            m_fast += fastHz / rate;
            m_fast -= std::floor(m_fast);
        }
    }
    void reset() override
    {
        m_line.clear();
        m_slow = m_fast = 0;
        m_mix.reset();
    }

private:
    int m_rate = 0;
    double m_slow = 0, m_fast = 0;
    DelayLine m_line;
    Smoothed m_mix;
};

// ---- Mono Sum -----------------------------------------------------------------------------
// Stereo to mono: the plain sum, one side, or a phase-aligned sum. A plain
// sum cancels whatever the two sides carry out of phase (a spaced pair's
// lows, a wide synth); the aligned one turns each frequency of the right
// side into line with the left before adding, so nothing cancels: each
// bin keeps the average of the two magnitudes, at the phase of their sum.

class MonoSumNode : public AudioNode {
public:
    static int sizeFor(int rate) { return rate > 50000 ? 4096 : 2048; }

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int mode = std::clamp(int(e.param(u"mode"_s, time)), 0, 3);
        m_mode = mode;
        if (mode == 3) {
            const int size = sizeFor(rate);
            if (size != m_stft.size()) {
                m_stft.setup(size);
                m_bins = size / 2 + 1;
            }
            m_stft.processStereo(samples, frames, [&](std::complex<float> *l, std::complex<float> *r) {
                for (int k = 0; k < m_bins; ++k) {
                    const std::complex<float> sum = l[k] + r[k];
                    const float a = std::abs(l[k]), b = std::abs(r[k]), s = std::abs(sum);
                    const float magnitude = 0.5f * (a + b);
                    std::complex<float> m = 0;
                    if (s > 1e-4f * (a + b) && s > 0)
                        m = sum * (magnitude / s);
                    else if (a > 0)
                        m = l[k] * (magnitude / a);
                    l[k] = r[k] = m;
                }
            });
            return;
        }
        for (int i = 0; i < frames; ++i) {
            const float l = samples[i * 2], r = samples[i * 2 + 1];
            const float m = mode == 0 ? 0.5f * (l + r) : mode == 1 ? l : r;
            samples[i * 2] = samples[i * 2 + 1] = m;
        }
    }
    void reset() override { m_stft.clear(); }
    int latency() const override { return m_mode == 3 ? m_stft.latency() : 0; }

private:
    Stft m_stft;
    int m_bins = 0, m_mode = 0;
};

// ---- Polarity -------------------------------------------------------------------------------
// Flips the left, the right, or both (a mic wired backwards, a snare's
// bottom against its top).

class PolarityNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int) override
    {
        const float l = e.param(u"invertLeft"_s, time) >= 0.5 ? -1.0f : 1.0f, r = e.param(u"invertRight"_s, time) >= 0.5 ? -1.0f : 1.0f;
        for (int i = 0; i < frames; ++i) {
            samples[i * 2] *= l;
            samples[i * 2 + 1] *= r;
        }
    }
    void reset() override {}
};

// ---- Automatic Phase Correction --------------------------------------------------------------
// Two mics a little apart hear the same source a few samples apart, and
// the sum comes out hollow. Every 4096 samples the last 2048 of the two
// sides are cross-correlated over lags up to Range; the lag that matches
// best (and, with Auto Polarity, a flipped side) is where the sides line
// up. The sides are then read that far apart (gliding there over a few
// hundred milliseconds), each around a fixed 5 ms delay, so the latency
// stays put. Only a confident match moves it.

class PhaseAlignNode : public AudioNode {
public:
    static int latencyFor(int rate) { return int(0.005 * rate); }

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate) {
            m_rate = rate;
            m_centre = latencyFor(rate);
            m_delay.resize(size_t(m_centre) * 2 + 8);
            reset();
        }
        const int range = std::clamp(int(e.param(u"range"_s, time) * 0.001 * rate), 1, m_centre);
        const bool polarity = e.param(u"polarity"_s, time) >= 0.5;
        const double glide = coefficient(300, rate), flip = coefficient(20, rate);
        for (int i = 0; i < frames; ++i) {
            const float l = samples[i * 2], r = samples[i * 2 + 1];
            m_history[0][size_t(m_at & kMask)] = l;
            m_history[1][size_t(m_at & kMask)] = r;
            ++m_at;
            if (m_at % kHop == 0 && m_at >= kWindow + range)
                analyse(range, polarity);
            m_lag = m_target + (m_lag - m_target) * glide;
            m_sign = m_signTarget + (m_sign - m_signTarget) * flip;
            m_delay.write(l, r);
            // R lags L by `lag`: delay L that much more than R.
            samples[i * 2] = m_delay.read(0, m_centre + 0.5 * m_lag);
            samples[i * 2 + 1] = float(m_delay.read(1, m_centre - 0.5 * m_lag) * m_sign);
            m_delay.advance();
        }
    }
    void reset() override
    {
        m_delay.clear();
        for (auto &h : m_history)
            h.fill(0);
        m_at = 0;
        m_lag = m_target = 0;
        m_sign = m_signTarget = 1;
    }
    int latency() const override { return m_centre; }

private:
    static constexpr int kWindow = 2048, kHop = 4096, kMask = 8191;

    void analyse(int range, bool polarity)
    {
        // corr(lag) = Σ L[n] R[n + lag] over the window (R `lag` later).
        const int64_t end = m_at - range; // so n + lag stays in what has arrived
        double ll = 0, rr = 0;
        for (int64_t n = end - kWindow; n < end; ++n) {
            const double a = m_history[0][size_t(n & kMask)], b = m_history[1][size_t(n & kMask)];
            ll += a * a;
            rr += b * b;
        }
        if (ll < 1e-9 || rr < 1e-9)
            return;
        double best = 0;
        int bestLag = 0;
        for (int lag = -range; lag <= range; ++lag) {
            double c = 0;
            for (int64_t n = end - kWindow; n < end; ++n)
                c += double(m_history[0][size_t(n & kMask)]) * m_history[1][size_t((n + lag) & kMask)];
            if ((polarity ? std::abs(c) : c) > (polarity ? std::abs(best) : best)) {
                best = c;
                bestLag = lag;
            }
        }
        const double confidence = std::abs(best) / std::sqrt(ll * rr);
        if (confidence < 0.3)
            return;
        m_target = bestLag;
        m_signTarget = polarity && best < 0 ? -1 : 1;
    }

    int m_rate = 0, m_centre = 0;
    int64_t m_at = 0;
    std::array<std::array<float, kMask + 1>, 2> m_history{};
    DelayLine m_delay;
    double m_lag = 0, m_target = 0, m_sign = 1, m_signTarget = 1;
};

}

std::unique_ptr<AudioNode> makeCreativeNode(const QString &type)
{
    if (type == "octaver") return std::make_unique<OctaverNode>();
    if (type == "tapeStop") return std::make_unique<TapeStopNode>();
    if (type == "vocoder") return std::make_unique<VocoderNode>();
    if (type == "comb") return std::make_unique<CombNode>();
    if (type == "formantFilter") return std::make_unique<FormantNode>();
    if (type == "phaseRotator") return std::make_unique<PhaseRotatorNode>();
    if (type == "voiceFilter") return std::make_unique<VoiceFilterNode>();
    if (type == "tapeSaturation") return std::make_unique<SaturationNode>(true);
    if (type == "tubeSaturation") return std::make_unique<SaturationNode>(false);
    if (type == "exciter") return std::make_unique<ExciterNode>();
    if (type == "haas") return std::make_unique<HaasNode>();
    if (type == "midSide") return std::make_unique<MidSideNode>();
    if (type == "stereoRotation") return std::make_unique<StereoRotationNode>();
    if (type == "vocalReduction") return std::make_unique<VocalReductionNode>();
    if (type == "rotary") return std::make_unique<RotaryNode>();
    if (type == "monoSum") return std::make_unique<MonoSumNode>();
    if (type == "polarity") return std::make_unique<PolarityNode>();
    if (type == "phaseAlign") return std::make_unique<PhaseAlignNode>();
    if (type == "ensemble") return std::make_unique<EnsembleNode>();
    return nullptr;
}

int creativeLatency(const Effect &e, double time, int rate)
{
    const QString &type = e.type;
    if (type == "monoSum") return int(e.param(u"mode"_s, time)) == 3 ? MonoSumNode::sizeFor(rate) : 0;
    if (type == "phaseAlign") return PhaseAlignNode::latencyFor(rate);
    if (type == "tapeSaturation") return SaturationNode::latencyFor(true, rate);
    if (type == "tubeSaturation") return SaturationNode::latencyFor(false, rate);
    if (type == "vocalReduction") return VocalReductionNode::sizeFor(rate);
    return 0;
}
