// Reverbs and delays: Studio Reverb and Audacity's Reverb on one feedback
// delay network, Echo, and Delay.
#include "audiorack.h"

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

// A mono delay with a fixed maximum, read at any (fractional, cubic) delay.
struct Line {
    std::vector<float> buffer;
    size_t index = 0;
    void resize(size_t length)
    {
        if (buffer.size() != length + 4) {
            buffer.assign(length + 4, 0.0f);
            index = 0;
        }
    }
    void clear() { std::fill(buffer.begin(), buffer.end(), 0.0f); }
    inline void write(float x)
    {
        buffer[index] = x;
        index = index + 1 == buffer.size() ? 0 : index + 1;
    }
    // `delay` samples before the next write (1 = the last one written).
    inline float tap(size_t delay) const
    {
        const size_t n = buffer.size();
        return buffer[(index + n - std::min(delay, n - 1)) % n];
    }
    inline float read(double delay) const
    {
        const size_t n = buffer.size();
        delay = std::clamp(delay, 1.0, double(n - 3));
        const size_t whole = size_t(delay);
        const float f = float(delay - double(whole));
        const float y0 = buffer[(index + n - whole + 1) % n], y1 = buffer[(index + n - whole) % n];
        const float y2 = buffer[(index + n - whole - 1) % n], y3 = buffer[(index + n - whole - 2) % n];
        // Hermite (Catmull-Rom) between y1 and y2.
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2 * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }
};

// A Schroeder allpass for diffusion.
struct Diffuser {
    Line line;
    size_t length = 1;
    inline float run(float x, float g)
    {
        const float delayed = line.tap(length);
        const float v = x + g * delayed;
        line.write(v);
        return delayed - g * v;
    }
};

// The reverb engine: pre-delay, early reflections, four input diffusers and
// an eight-line FDN with a Hadamard mix, per-line damping set so the low
// and high ends decay in their own RT60s, and slow modulation on half the
// lines so tails don't ring metallic.
class Fdn {
public:
    struct Settings {
        double size = 0.5;        // 0..1 scales every length (small room .. hall)
        double decay = 1.8;       // RT60 in seconds (mid frequencies)
        double highDecay = 0.5;   // how much shorter the highs decay (0..1 of decay)
        double preDelay = 0.01;   // seconds
        double early = 0.3;       // early reflections level
        double diffusion = 0.7;   // 0..1
        double width = 1;         // 0 mono .. 1 full .. 2 extra wide
        double modulation = 0.3;  // 0..1
        bool freeze = false;
    };
    void setup(int rate)
    {
        if (rate == m_rate)
            return;
        m_rate = rate;
        m_pre.resize(size_t(rate * 0.3));
        for (auto &l : m_lines)
            l.resize(size_t(rate * 0.25) + 64);
        for (auto &d : m_diffusers)
            d.line.resize(size_t(rate * 0.03));
        m_early.resize(size_t(rate * 0.12));
        clear();
    }
    void clear()
    {
        m_pre.clear();
        for (auto &l : m_lines) l.clear();
        for (auto &d : m_diffusers) d.line.clear();
        m_early.clear();
        m_damp = {};
        m_phase = 0;
    }
    // Works out lengths and gains for these settings; call once a block.
    void prepare(const Settings &s)
    {
        // Lengths in milliseconds at size 1, mutually prime-ish; scaled.
        static const double lengths[8] = {149.3, 163.7, 179.9, 197.3, 211.1, 229.7, 241.3, 257.9};
        static const double diffusion[4] = {4.77, 3.59, 12.73, 9.31};
        static const double earlyTaps[8][3] = {{7.1, 0.84, -0.6}, {11.3, 0.73, 0.7}, {17.9, 0.62, -0.3}, {23.3, 0.54, 0.5},
                                               {31.7, 0.47, -0.8}, {41.9, 0.39, 0.2}, {53.3, 0.31, 0.9}, {67.1, 0.25, -0.1}};
        const double scale = 0.25 + s.size * 0.75;
        m_preLength = std::max<size_t>(1, size_t(s.preDelay * m_rate));
        for (int k = 0; k < 8; ++k) {
            m_earlyAt[k] = size_t(earlyTaps[k][0] * scale * 0.001 * m_rate) + 1;
            m_earlyLeft[k] = float(earlyTaps[k][1] * (0.5 - 0.5 * earlyTaps[k][2]));
            m_earlyRight[k] = float(earlyTaps[k][1] * (0.5 + 0.5 * earlyTaps[k][2]));
            m_length[k] = lengths[k] * scale * 0.001 * m_rate;
            // Feedback for RT60: 60 dB down after `decay` s, per pass of this line.
            const double seconds = m_length[k] / m_rate;
            const double lowGain = s.freeze ? 1.0 : std::pow(10.0, -3 * seconds / std::max(0.05, s.decay));
            const double highGain = s.freeze ? 1.0 : std::pow(10.0, -3 * seconds / std::max(0.05, s.decay * (1 - 0.9 * s.highDecay)));
            // One-pole low pass that leaves lows at lowGain and highs near highGain.
            m_pole[k] = float(std::clamp(1 - highGain / std::max(lowGain, 1e-9), 0.0, 0.95));
            m_gain[k] = float(lowGain);
        }
        for (int k = 0; k < 4; ++k)
            m_diffusers[k].length = std::max<size_t>(1, size_t(diffusion[k] * scale * 0.001 * m_rate));
        m_swing = s.modulation * 0.0008 * m_rate;
    }
    // Wet stereo for a stereo input (after prepare()).
    inline void run(float inL, float inR, const Settings &s, float &outL, float &outR)
    {
        const float mono = (inL + inR) * 0.5f;
        m_pre.write(s.freeze ? 0.0f : mono);
        float x = m_pre.tap(m_preLength);
        // Early reflections: taps off the pre-delayed input, panned.
        m_early.write(x);
        float earlyL = 0, earlyR = 0;
        for (int k = 0; k < 8; ++k) {
            const float v = m_early.tap(m_earlyAt[k]);
            earlyL += v * m_earlyLeft[k];
            earlyR += v * m_earlyRight[k];
        }
        // Input diffusion.
        const float g = float(0.75 * s.diffusion);
        for (auto &d : m_diffusers)
            x = d.run(x, g);
        // The network.
        float read[8];
        m_phase += 0.7 / m_rate;
        if (m_phase >= 1)
            m_phase -= 1;
        const double wobble = std::sin(2 * M_PI * m_phase), wobble2 = std::cos(2 * M_PI * m_phase);
        static const double sign[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
        for (int k = 0; k < 8; ++k) {
            double delay = m_length[k];
            if (k % 2 == 0) // half the lines drift by up to ~1 ms, in quadrature
                delay += m_swing * (1 + sign[k / 2][0] * wobble + sign[k / 2][1] * wobble2);
            read[k] = m_lines[k].read(delay);
            m_damp[k] = read[k] * (1 - m_pole[k]) + m_damp[k] * m_pole[k];
            read[k] = m_damp[k] * m_gain[k];
        }
        // Hadamard (8x8, scaled to stay unitary).
        float h[8];
        for (int k = 0; k < 8; ++k) h[k] = read[k];
        for (int step = 1; step < 8; step *= 2)
            for (int k = 0; k < 8; k += step * 2)
                for (int j = k; j < k + step; ++j) {
                    const float a = h[j], b = h[j + step];
                    h[j] = a + b;
                    h[j + step] = a - b;
                }
        const float norm = 1.0f / std::sqrt(8.0f);
        for (int k = 0; k < 8; ++k)
            m_lines[k].write(h[k] * norm + (s.freeze ? 0.0f : x * (k % 2 ? -0.35f : 0.35f)));
        // Stereo out: alternate lines to each side.
        const float l = (read[0] - read[2] + read[4] - read[6]) * 0.5f, r = (read[1] - read[3] + read[5] - read[7]) * 0.5f;
        const float mid = (l + r) * 0.5f, side = (l - r) * 0.5f * float(s.width);
        outL = mid + side + earlyL * float(s.early);
        outR = mid - side + earlyR * float(s.early);
    }

private:
    int m_rate = 0;
    size_t m_preLength = 1, m_earlyAt[8] = {};
    float m_earlyLeft[8] = {}, m_earlyRight[8] = {}, m_pole[8] = {}, m_gain[8] = {};
    double m_length[8] = {}, m_swing = 0;
    Line m_pre, m_early;
    Diffuser m_diffusers[4];
    Line m_lines[8];
    std::array<float, 8> m_damp{};
    double m_phase = 0;
};

// Wet low cut and high cut.
struct WetFilter {
    Biquad low, high;
    double lowHz = -1, highHz = -1;
    void set(double lo, double hi, double rate)
    {
        if (lo != lowHz) { lowHz = lo; low.design(HighPass, std::max(10.0, lo), 0, M_SQRT1_2, rate); }
        if (hi != highHz) { highHz = hi; high.design(LowPass, std::min(hi, rate * 0.45), 0, M_SQRT1_2, rate); }
    }
    inline float run(float x, int c) { return high.run(low.run(x, c), c); }
    void clear() { low.clear(); high.clear(); }
};

// ---- Studio Reverb ------------------------------------------------------------------------

class StudioReverbNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_fdn.setup(rate);
        Fdn::Settings s;
        s.size = std::clamp(e.param(u"roomSize"_s, time) / 100, 0.0, 1.0);
        s.decay = std::clamp(e.param(u"decay"_s, time), 0.1, 30.0);
        s.highDecay = std::clamp(e.param(u"damping"_s, time) / 100, 0.0, 1.0);
        s.preDelay = std::clamp(e.param(u"preDelay"_s, time), 0.0, 250.0) / 1000;
        s.early = std::clamp(e.param(u"early"_s, time) / 100, 0.0, 1.0);
        s.diffusion = std::clamp(e.param(u"diffusion"_s, time) / 100, 0.0, 1.0);
        s.width = std::clamp(e.param(u"width"_s, time) / 100, 0.0, 2.0);
        s.freeze = e.param(u"freeze"_s, time) >= 0.5;
        m_filter.set(e.param(u"lowCut"_s, time), e.param(u"highCut"_s, time), rate);
        // Mix is Premiere's dry/wet in one; Dry and Wet override when set.
        const double mix = std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0);
        m_dry.set(1 - mix * 0.5);
        m_wet.set(mix);
        const double glide = std::exp(-1.0 / (0.01 * rate));
        m_fdn.prepare(s);
        for (int i = 0; i < frames; ++i) {
            float wl, wr;
            m_fdn.run(samples[i * 2], samples[i * 2 + 1], s, wl, wr);
            wl = m_filter.run(wl, 0);
            wr = m_filter.run(wr, 1);
            const float dry = float(m_dry.next(glide)), wet = float(m_wet.next(glide));
            samples[i * 2] = samples[i * 2] * dry + wl * wet;
            samples[i * 2 + 1] = samples[i * 2 + 1] * dry + wr * wet;
        }
    }
    void reset() override
    {
        m_fdn.clear();
        m_filter.clear();
        m_dry.reset();
        m_wet.reset();
    }

private:
    Fdn m_fdn;
    WetFilter m_filter;
    Smoothed m_dry, m_wet;
};

// ---- Reverb (Audacity's controls) ------------------------------------------------------------
// Room Size and Reverberance set the decay together; Tone Low and High
// trim the wet ends; Wet and Dry Gain in dB; Wet Only drops the dry.

class AudacityReverbNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_fdn.setup(rate);
        Fdn::Settings s;
        const double room = std::clamp(e.param(u"roomSize"_s, time) / 100, 0.0, 1.0);
        const double reverberance = std::clamp(e.param(u"reverberance"_s, time) / 100, 0.0, 1.0);
        s.size = room;
        s.decay = 0.2 + reverberance * (0.8 + room * 5.0); // 0.2 s dry booth .. ~6 s big hall
        s.highDecay = std::clamp(e.param(u"damping"_s, time) / 100, 0.0, 1.0);
        s.preDelay = std::clamp(e.param(u"preDelay"_s, time), 0.0, 200.0) / 1000;
        s.early = 0.25 + room * 0.25;
        s.diffusion = 0.75;
        s.width = std::clamp(e.param(u"width"_s, time) / 100, 0.0, 1.0);
        // Tone: 100 % = full range; less trims the wet low (up to 500 Hz)
        // or high (down to 1 kHz).
        const double toneLow = std::clamp(e.param(u"toneLow"_s, time) / 100, 0.0, 1.0);
        const double toneHigh = std::clamp(e.param(u"toneHigh"_s, time) / 100, 0.0, 1.0);
        m_filter.set(20 * std::pow(25.0, 1 - toneLow), 1000 * std::pow(20.0, toneHigh), rate);
        m_wet.set(dbToGain(e.param(u"wetGain"_s, time)));
        m_dry.set(e.param(u"wetOnly"_s, time) >= 0.5 ? 0.0 : dbToGain(e.param(u"dryGain"_s, time)));
        const double glide = std::exp(-1.0 / (0.01 * rate));
        m_fdn.prepare(s);
        for (int i = 0; i < frames; ++i) {
            float wl, wr;
            m_fdn.run(samples[i * 2], samples[i * 2 + 1], s, wl, wr);
            wl = m_filter.run(wl, 0);
            wr = m_filter.run(wr, 1);
            const float dry = float(m_dry.next(glide)), wet = float(m_wet.next(glide));
            samples[i * 2] = samples[i * 2] * dry + wl * wet;
            samples[i * 2 + 1] = samples[i * 2 + 1] * dry + wr * wet;
        }
    }
    void reset() override
    {
        m_fdn.clear();
        m_filter.clear();
        m_dry.reset();
        m_wet.reset();
    }

private:
    Fdn m_fdn;
    WetFilter m_filter;
    Smoothed m_dry, m_wet;
};

// ---- Echo (Audacity's) -------------------------------------------------------------------
// Repeats every Delay Time, each Decay Factor quieter than the one before.

class EchoNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const size_t length = size_t(std::clamp(e.param(u"delay"_s, time), 0.001, 10.0) * rate);
        if (m_line[0].buffer.size() != length + 4) {
            for (auto &l : m_line)
                l.resize(length);
        }
        const float decay = float(std::clamp(e.param(u"decay"_s, time), 0.0, 0.99));
        for (int i = 0; i < frames; ++i)
            for (int c = 0; c < 2; ++c) {
                const float y = samples[i * 2 + c] + m_line[c].tap(length) * decay;
                m_line[c].write(y);
                samples[i * 2 + c] = y;
            }
    }
    void reset() override
    {
        for (auto &l : m_line)
            l.clear();
    }

private:
    Line m_line[2];
};

// ---- Delay ----------------------------------------------------------------------------------
// A stereo delay whose time glides like tape when moved, with low and high
// cut in the feedback path, ping-pong, and dry/wet mix.

class DelayNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        for (auto &l : m_line)
            l.resize(size_t(rate * 2.1));
        m_time.set(std::clamp(e.param(u"time"_s, time), 1.0, 2000.0) * 0.001 * rate);
        const float feedback = float(std::clamp(e.param(u"feedback"_s, time) / 100, 0.0, 0.98));
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const bool pingPong = e.param(u"pingPong"_s, time) >= 0.5;
        m_filter.set(e.param(u"lowCut"_s, time), e.param(u"highCut"_s, time), rate);
        const double glide = std::exp(-1.0 / (0.05 * rate)), mixGlide = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const double d = m_time.next(glide), mix = m_mix.next(mixGlide);
            const float tl = m_filter.run(m_line[0].read(d), 0), tr = m_filter.run(m_line[1].read(d), 1);
            const float l = samples[i * 2], r = samples[i * 2 + 1];
            if (pingPong) {
                // The input goes in on the left; each repeat crosses over.
                m_line[0].write((l + r) * 0.5f + tr * feedback);
                m_line[1].write(tl * feedback);
            } else {
                m_line[0].write(l + tl * feedback);
                m_line[1].write(r + tr * feedback);
            }
            samples[i * 2] = float(l * (1 - mix) + tl * mix);
            samples[i * 2 + 1] = float(r * (1 - mix) + tr * mix);
        }
    }
    void reset() override
    {
        for (auto &l : m_line)
            l.clear();
        m_filter.clear();
        m_time.reset();
        m_mix.reset();
    }

private:
    Line m_line[2];
    WetFilter m_filter;
    Smoothed m_time, m_mix;
};

}

std::unique_ptr<AudioNode> makeReverbNode(const QString &type)
{
    if (type == "reverb")
        return std::make_unique<StudioReverbNode>();
    if (type == "audacityReverb")
        return std::make_unique<AudacityReverbNode>();
    if (type == "echo")
        return std::make_unique<EchoNode>();
    if (type == "delay")
        return std::make_unique<DelayNode>();
    return nullptr;
}
