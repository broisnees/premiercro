// Modulation and delays: Phaser, Flanger, Analog Delay, Multitap Delay and
// Tape (wow and flutter).
#include "audiorack.h"

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

// ---- Phaser ----------------------------------------------------------------------------
// A chain of first-order allpasses whose corner sweeps down from the upper
// frequency by up to five octaves; summed with the dry signal it notches.

class PhaserNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int stages = std::clamp(int(e.param(u"stages"_s, time)), 1, kMaxStages);
        const double intensity = e.param(u"intensity"_s, time) / 100, depth = e.param(u"depth"_s, time) / 100;
        const double synced = audiorack::syncedSeconds(e, time);
        const double modRate = synced > 0 ? 1 / synced : e.param(u"rate"_s, time), spread = e.param(u"phase"_s, time) / 360;
        const double upper = std::clamp(e.param(u"upper"_s, time), 20.0, rate * 0.45);
        const float feedback = float(std::clamp(e.param(u"feedback"_s, time) / 100, -0.95, 0.95));
        const bool triangle = e.param(u"wave"_s, time) >= 0.5;
        const double startPhase = e.param(u"startPhase"_s, time) / 360;
        m_mix.set(e.param(u"mix"_s, time) / 100);
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const double k = std::exp(-1.0 / (0.01 * rate));
        for (int start = 0; start < frames;) {
            // The corner moves every 16 samples, which is smooth enough;
            // counted from the start of play, not of the block, so the
            // sound is the same whatever the block size.
            if (m_step == 0) {
                // Where the corner will be in 16 samples; the coefficient
                // glides there a sample at a time, so the sweep never steps.
                for (int c = 0; c < 2; ++c) {
                    const double p = m_phase + modRate * 16 / rate + startPhase + c * spread;
                    const double wave = triangle ? 1 - std::abs(2 * (p - std::floor(p)) - 1) : 0.5 + 0.5 * std::sin(2 * M_PI * p);
                    const double hz = upper * std::exp2(-depth * 5 * (1 - wave));
                    const double t = std::tan(M_PI * std::min(hz, rate * 0.45) / rate);
                    const double target = (t - 1) / (t + 1);
                    if (!m_primed)
                        m_coefficient[c] = target;
                    m_slope[c] = (target - m_coefficient[c]) / 16;
                }
                m_primed = true;
                m_phase = std::fmod(m_phase + modRate * 16 / rate, 1.0);
            }
            const int end = std::min(frames, start + 16 - m_step);
            m_step = (m_step + end - start) % 16;
            for (int i = start; i < end; ++i) {
                const double mix = m_mix.next(k), out = m_output.next(k);
                for (int c = 0; c < 2; ++c) {
                    const float dry = samples[i * 2 + c];
                    float x = dry + m_last[c] * feedback;
                    m_coefficient[c] += m_slope[c];
                    const float a = float(m_coefficient[c]);
                    for (int s = 0; s < stages; ++s) {
                        const float y = a * x + m_z[c][s];
                        m_z[c][s] = x - a * y;
                        x = y;
                    }
                    m_last[c] = x;
                    const double phased = (dry + intensity * x) / (1 + intensity);
                    samples[i * 2 + c] = float((dry * (1 - mix) + phased * mix) * out);
                }
            }
            start = end;
        }
    }
    void reset() override
    {
        for (auto &z : m_z)
            z.fill(0);
        m_last = {};
        m_phase = 0;
        m_step = 0;
        m_primed = false;
        m_slope = {};
        m_mix.reset();
        m_output.reset();
    }

private:
    static constexpr int kMaxStages = 12;
    int m_step = 0; // samples into the current 16
    std::array<std::array<float, kMaxStages>, 2> m_z{};
    std::array<float, 2> m_last{};
    std::array<double, 2> m_coefficient{}, m_slope{};
    bool m_primed = false;
    double m_phase = 0;
    Smoothed m_mix, m_output;
};

// ---- Flanger ---------------------------------------------------------------------------

class FlangerNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            m_line.resize(size_t(rate * 0.05));
            m_rate = rate;
        }
        const double initial = e.param(u"initial"_s, time) * 0.001 * rate, final = e.param(u"final"_s, time) * 0.001 * rate;
        const double synced = audiorack::syncedSeconds(e, time);
        const double spread = e.param(u"stereoPhase"_s, time) / 360, modRate = synced > 0 ? 1 / synced : e.param(u"rate"_s, time);
        const float feedback = float(std::clamp(e.param(u"feedback"_s, time) / 100, 0.0, 0.98));
        const bool inverted = e.param(u"inverted"_s, time) >= 0.5, special = e.param(u"special"_s, time) >= 0.5;
        const bool sine = e.param(u"sinusoidal"_s, time) >= 0.5;
        // Through-zero: the dry sound is taken from the middle of the sweep,
        // so the wet passes it and the two cancel as they cross, the
        // tape flanger's deep "jet" null.
        const bool throughZero = e.param(u"throughZero"_s, time) >= 0.5;
        m_mix.set(e.param(u"mix"_s, time) / 100);
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        m_initial.set(initial);
        m_final.set(final);
        const double k = std::exp(-1.0 / (0.01 * rate));
        // Inverted flips the wet signal; Special Effects flips the feedback
        // against it, for the hollow, metallic sweep.
        const float wetSign = inverted ? -1.0f : 1.0f, feedbackSign = special ? -wetSign : wetSign;
        for (int i = 0; i < frames; ++i) {
            m_phase = std::fmod(m_phase + modRate / rate, 1.0);
            const double from = m_initial.next(k), to = m_final.next(k), mix = m_mix.next(k), out = m_output.next(k);
            float wet[2];
            for (int c = 0; c < 2; ++c) {
                const double p = std::fmod(m_phase + c * spread, 1.0);
                const double shape = sine ? 0.5 - 0.5 * std::cos(2 * M_PI * p) : 1 - std::abs(2 * p - 1);
                wet[c] = m_line.read(c, from + (to - from) * shape);
            }
            float dry[2] = {samples[i * 2], samples[i * 2 + 1]};
            if (throughZero)
                for (int c = 0; c < 2; ++c)
                    dry[c] = m_line.read(c, (from + to) * 0.5);
            m_line.write(samples[i * 2] + wet[0] * feedback * feedbackSign, samples[i * 2 + 1] + wet[1] * feedback * feedbackSign);
            m_line.advance();
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = float((dry[c] * (1 - mix * 0.5) + wet[c] * wetSign * mix * 0.5) * out);
        }
    }
    void reset() override
    {
        m_line.clear();
        m_mix.reset(); m_output.reset(); m_initial.reset(); m_final.reset();
    }

private:
    DelayLine m_line;
    int m_rate = 0;
    double m_phase = 0;
    Smoothed m_mix, m_output, m_initial, m_final;
};

// ---- Analog Delay ----------------------------------------------------------------------
// Tape, tape and tube, or a bucket-brigade analog line: each repeat goes
// through the mode's tone filter and saturation, and Trash pushes both.

class AnalogDelayNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            m_line.resize(size_t(rate * 8.0 * 1.5) + 2);
            m_rate = rate;
            m_tone = {};
        }
        const int mode = std::clamp(int(e.param(u"mode"_s, time)), 0, 2);
        const double trash = e.param(u"trash"_s, time) / 100;
        const double delay = std::max(1.0, e.param(u"delay"_s, time) * 0.001 * rate);
        m_delay[0].set(delay);
        m_delay[1].set(delay * (1 + e.param(u"spread"_s, time) / 100 * 0.25));
        m_dry.set(e.param(u"dry"_s, time) / 100);
        m_wet.set(e.param(u"wet"_s, time) / 100);
        const double feedback = e.param(u"feedback"_s, time) / 100;
        static const double toneHz[3] = {7000, 5000, 3000};
        const double toneK = std::exp(-2 * M_PI * toneHz[mode] / (1 + trash) / rate);
        const double lowK = std::exp(-2 * M_PI * 60.0 / rate);
        const double drive = 1 + trash * 4 + (mode == 1 ? 1.5 : 0);
        const double wow = mode == 2 ? 0 : 0.0004 * rate; // tape wobbles by ±0.4 ms
        const double glide = std::exp(-1.0 / (0.05 * rate)), k = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            m_wowPhase = std::fmod(m_wowPhase + 0.7 / rate, 1.0);
            const double flutter = wow * std::sin(2 * M_PI * m_wowPhase);
            const double dry = m_dry.next(k), wetGain = m_wet.next(k);
            double in[2];
            for (int c = 0; c < 2; ++c) {
                const double repeat = m_line.read(c, m_delay[c].next(glide) + flutter);
                // Tone: a low pass on the repeats and a little bass cut.
                m_tone[c] = repeat + (m_tone[c] - repeat) * toneK;
                m_low[c] = m_tone[c] + (m_low[c] - m_tone[c]) * lowK;
                const double shaped = std::tanh((m_tone[c] - m_low[c]) * drive) / drive * (mode == 1 ? 1.1 : 1.0);
                in[c] = samples[i * 2 + c] + shaped * feedback;
                // Every repeat, the first too, comes out through the tone
                // and saturation, as off a tape head or a bucket brigade.
                samples[i * 2 + c] = float(samples[i * 2 + c] * dry + shaped * wetGain);
            }
            m_line.write(float(in[0]), float(in[1]));
            m_line.advance();
        }
    }
    void reset() override
    {
        m_line.clear();
        m_tone = m_low = {};
        for (Smoothed *s : {&m_delay[0], &m_delay[1], &m_dry, &m_wet})
            s->reset();
    }

private:
    DelayLine m_line;
    int m_rate = 0;
    double m_wowPhase = 0;
    std::array<double, 2> m_tone{}, m_low{};
    Smoothed m_delay[2], m_dry, m_wet;
};

// ---- Multitap Delay --------------------------------------------------------------------
// Four taps, each its own delay with its own feedback and level.

class MultitapNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        static const QString delayKeys[4] = {u"delay1"_s, u"delay2"_s, u"delay3"_s, u"delay4"_s};
        static const QString feedbackKeys[4] = {u"feedback1"_s, u"feedback2"_s, u"feedback3"_s, u"feedback4"_s};
        static const QString levelKeys[4] = {u"level1"_s, u"level2"_s, u"level3"_s, u"level4"_s};
        static const QString panKeys[4] = {u"pan1"_s, u"pan2"_s, u"pan3"_s, u"pan4"_s};
        if (m_rate != rate) {
            for (DelayLine &line : m_lines)
                line.resize(size_t(rate * 2.0) + 2);
            m_rate = rate;
        }
        double feedback[4];
        for (int t = 0; t < 4; ++t) {
            m_delay[t].set(std::max(1.0, e.param(delayKeys[t], time) * rate));
            feedback[t] = std::clamp(e.param(feedbackKeys[t], time) / 100, 0.0, 0.98);
            const double level = e.param(levelKeys[t], time);
            m_level[t].set(level <= -95.9 ? 0.0 : dbToGain(level));
        }
        // Each tap placed in the stereo field (constant power, centre = as is).
        double panL[4], panR[4];
        for (int t = 0; t < 4; ++t) {
            const double angle = (std::clamp(e.param(panKeys[t], time) / 100, -1.0, 1.0) + 1) * M_PI / 4;
            panL[t] = std::cos(angle) * M_SQRT2;
            panR[t] = std::sin(angle) * M_SQRT2;
        }
        // Low and High Cut on every tap, each repeat passing them again
        // (so repeats darken as they go); off at their ends.
        const double lowCut = std::clamp(e.param(u"lowCut"_s, time), 10.0, 2000.0), highCut = std::clamp(e.param(u"highCut"_s, time), 500.0, 20000.0);
        const bool cutLow = lowCut > 10.5, cutHigh = highCut < 19999;
        if (lowCut != m_lowCut || highCut != m_highCut || rate != m_filterRate) {
            m_lowCut = lowCut;
            m_highCut = highCut;
            m_filterRate = rate;
            for (int t = 0; t < 4; ++t) {
                m_low[t].design(HighPass, lowCut, 0, M_SQRT1_2, rate);
                m_high[t].design(LowPass, std::min(highCut, rate * 0.45), 0, M_SQRT1_2, rate);
            }
        }
        m_mix.set(e.param(u"mix"_s, time) / 100);
        const double glide = std::exp(-1.0 / (0.05 * rate)), k = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const double mix = m_mix.next(k);
            double wet[2] = {0, 0};
            for (int t = 0; t < 4; ++t) {
                const double d = m_delay[t].next(glide), level = m_level[t].next(k);
                float l = m_lines[t].read(0, d), r = m_lines[t].read(1, d);
                if (cutLow) {
                    l = m_low[t].run(l, 0);
                    r = m_low[t].run(r, 1);
                }
                if (cutHigh) {
                    l = m_high[t].run(l, 0);
                    r = m_high[t].run(r, 1);
                }
                m_lines[t].write(float(samples[i * 2] + l * feedback[t]), float(samples[i * 2 + 1] + r * feedback[t]));
                m_lines[t].advance();
                wet[0] += l * level * panL[t];
                wet[1] += r * level * panR[t];
            }
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = float(samples[i * 2 + c] * (1 - mix) + wet[c] * mix);
        }
    }
    void reset() override
    {
        for (DelayLine &line : m_lines)
            line.clear();
        for (int t = 0; t < 4; ++t) {
            m_delay[t].reset();
            m_level[t].reset();
            m_low[t].clear();
            m_high[t].clear();
        }
        m_mix.reset();
    }

private:
    DelayLine m_lines[4];
    Biquad m_low[4], m_high[4];
    double m_lowCut = -1, m_highCut = -1;
    int m_filterRate = 0;
    int m_rate = 0;
    Smoothed m_delay[4], m_level[4], m_mix;
};

// ---- Tape ------------------------------------------------------------------------------
// A tape machine: the transport's slow wow (with a wandering drift) and
// fast flutter bend the pitch through a moving delay around 5 ms, the
// heads saturate softly, the low-frequency head bump lifts the bass, the
// top rolls off and hiss sits under it all. Both channels share the
// transport, as on a real deck.

class TapeNode : public AudioNode {
public:
    static int latencyFor(int rate) { return int(std::lround(0.005 * rate)); }
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double bump = e.param(u"bump"_s, time), highCut = std::min(e.param(u"highCut"_s, time), 0.45 * rate);
        if (m_rate != rate || bump != m_bumpDb || highCut != m_highCut) {
            if (m_rate != rate) {
                m_line.resize(size_t(rate * 0.012));
                m_line.clear();
            }
            m_bump.design(Peak, 90, bump, 0.9, rate);
            m_top.design(LowPass, highCut, 0, 0.6, rate);
            m_rate = rate;
            m_bumpDb = bump;
            m_highCut = highCut;
        }
        const double center = latencyFor(rate);
        // Depths in samples: up to 2 ms of wow (about 0.75 % at 0.6 Hz) and
        // 0.15 ms of flutter (about 0.65 % at 7 Hz).
        const double wow = std::clamp(e.param(u"wow"_s, time) / 100, 0.0, 1.0) * 0.002 * rate;
        const double flutter = std::clamp(e.param(u"flutter"_s, time) / 100, 0.0, 1.0) * 0.00015 * rate;
        const double wowRate = e.param(u"wowRate"_s, time), flutterRate = e.param(u"flutterRate"_s, time);
        const double drive = std::clamp(e.param(u"drive"_s, time) / 100, 0.0, 1.0);
        const double hiss = e.param(u"hiss"_s, time) <= -89.9 ? 0.0 : dbToGain(e.param(u"hiss"_s, time));
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        m_wow.set(wow);
        m_flutter.set(flutter);
        const double k = std::exp(-1.0 / (0.02 * rate));
        // The drift: noise smoothed to well under a hertz.
        const double driftK = std::exp(-2 * M_PI * 0.3 / rate);
        const double g = 1 + drive * 3;
        for (int i = 0; i < frames; ++i) {
            m_wowPhase = std::fmod(m_wowPhase + wowRate / rate, 1.0);
            m_flutterPhase = std::fmod(m_flutterPhase + flutterRate / rate, 1.0);
            m_drift = m_drift * driftK + (1 - driftK) * noise() * 40;
            const double w = m_wow.next(k), f = m_flutter.next(k), mix = m_mix.next(k), out = m_output.next(k);
            const double offset = w * (0.75 * std::sin(2 * M_PI * m_wowPhase) + 0.25 * std::clamp(m_drift, -1.0, 1.0))
                + f * std::sin(2 * M_PI * m_flutterPhase);
            m_line.write(samples[i * 2], samples[i * 2 + 1]);
            for (int c = 0; c < 2; ++c) {
                double y = m_line.readCubic(c, center + offset);
                if (drive > 0)
                    y = y * (1 - drive) + drive * std::tanh(y * g) / g; // unity when quiet
                y = m_top.run(m_bump.run(float(y), c), c);
                if (hiss > 0)
                    y += noise() * hiss;
                const double dry = m_line.read(c, center);
                samples[i * 2 + c] = float((dry * (1 - mix) + y * mix) * out);
            }
            m_line.advance();
        }
    }
    void reset() override
    {
        m_line.clear();
        m_bump.clear();
        m_top.clear();
        m_mix.reset(); m_output.reset(); m_wow.reset(); m_flutter.reset();
        m_wowPhase = m_flutterPhase = m_drift = 0;
    }
    int latency() const override { return m_rate ? latencyFor(m_rate) : 0; }

private:
    double noise()
    {
        m_seed = m_seed * 1664525u + 1013904223u;
        return double(m_seed >> 8) / double(1u << 23) - 1.0;
    }
    DelayLine m_line;
    Biquad m_bump, m_top;
    Smoothed m_mix, m_output, m_wow, m_flutter;
    double m_wowPhase = 0, m_flutterPhase = 0.37, m_drift = 0, m_bumpDb = 1e9, m_highCut = 0;
    quint32 m_seed = 12345;
    int m_rate = 0;
};

}

std::unique_ptr<AudioNode> makeModulationNode(const QString &type)
{
    if (type == "tape")
        return std::make_unique<TapeNode>();
    if (type == "phaser")
        return std::make_unique<PhaserNode>();
    if (type == "flanger")
        return std::make_unique<FlangerNode>();
    if (type == "analogDelay")
        return std::make_unique<AnalogDelayNode>();
    if (type == "multitapDelay")
        return std::make_unique<MultitapNode>();
    return nullptr;
}

int tapeLatency(int rate)
{
    return TapeNode::latencyFor(rate);
}
