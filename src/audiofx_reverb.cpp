// Reverbs and delays: Studio Reverb, Audacity's Reverb, Gated and Shimmer
// Reverb on one feedback delay network, Dattorro's Plate, Echo, and Delay.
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
        double late = 1;          // the tail's level (0 for early reflections only)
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
        outL = (mid + side) * float(s.late) + earlyL * float(s.early);
        outR = (mid - side) * float(s.late) + earlyR * float(s.early);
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
        // Output: the whole reverb, the early reflections alone (a room's
        // sense of space without a tail), or the tail alone.
        const int output = std::clamp(int(e.param(u"output"_s, time)), 0, 2);
        if (output == 1) {
            s.late = 0;
            s.early = std::max(s.early, 0.5);
        } else if (output == 2) {
            s.early = 0;
        }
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

// ---- Plate Reverb (Dattorro) -----------------------------------------------------------------
// Jon Dattorro's plate ("Effect Design, Part 1", JAES 1997): the input is
// band-limited and smeared by four allpasses, then fed into a figure-eight
// tank of two halves, each a modulated allpass, a delay, damping, an
// allpass and a delay, every half feeding the other. Fourteen taps along
// the tank make the stereo output. Lengths are the paper's (at 29761 Hz),
// scaled to the rate and by Size; the decay is set in seconds.

class PlateReverbNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate) {
            m_rate = rate;
            const double most = 1.5 * rate / 29761.0;
            m_pre.resize(size_t(0.25 * rate) + 2);
            for (int k = 0; k < 4; ++k)
                m_in[k].line.resize(size_t(kInput[k] * most) + 4);
            for (int h = 0; h < 2; ++h) {
                m_half[h].ap1.resize(size_t((kTank[h][0] + 16) * most) + 8);
                m_half[h].d1.resize(size_t(kTank[h][1] * most) + 4);
                m_half[h].ap2.line.resize(size_t(kTank[h][2] * most) + 4);
                m_half[h].d2.resize(size_t(kTank[h][3] * most) + 4);
            }
            m_scale = -1;
            reset();
        }
        const double scale = std::clamp(e.param(u"size"_s, time) / 100, 0.5, 1.5) * rate / 29761.0;
        if (scale != m_scale) {
            m_scale = scale;
            for (int k = 0; k < 4; ++k)
                m_in[k].length = std::max<size_t>(1, size_t(kInput[k] * scale));
            for (int h = 0; h < 2; ++h) {
                Half &half = m_half[h];
                half.ap1Length = kTank[h][0] * scale;
                half.d1Length = std::max<size_t>(1, size_t(kTank[h][1] * scale));
                half.ap2.length = std::max<size_t>(1, size_t(kTank[h][2] * scale));
                half.d2Length = std::max<size_t>(1, size_t(kTank[h][3] * scale));
            }
        }
        const size_t preLength = std::max<size_t>(1, size_t(std::clamp(e.param(u"preDelay"_s, time), 0.0, 250.0) * 0.001 * rate));
        const float bandwidth = float(0.05 + 0.9495 * std::clamp(e.param(u"bandwidth"_s, time) / 100, 0.0, 1.0));
        const float damping = float(0.8 * std::clamp(e.param(u"damping"_s, time) / 100, 0.0, 1.0));
        const double rt60 = std::clamp(e.param(u"decay"_s, time), 0.2, 30.0);
        const double excursion = 16 * scale * std::clamp(e.param(u"modulation"_s, time) / 100, 0.0, 1.0);
        const float width = float(std::clamp(e.param(u"width"_s, time) / 100, 0.0, 2.0));
        // The decay multiplies twice per half: 60 dB down after rt60.
        float gain[2];
        for (int h = 0; h < 2; ++h) {
            const double loop = (kTank[h][0] + kTank[h][1] + kTank[h][2] + kTank[h][3]) * scale / rate;
            gain[h] = float(std::min(0.9999, std::pow(10.0, -1.5 * loop / rt60)));
        }
        const double mix = std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0);
        m_dry.set(1 - mix * 0.5);
        m_wet.set(mix);
        const double glide = coefficient(10, rate);
        auto tap = [&](const Line &l, double at) { return l.tap(std::max<size_t>(1, size_t(at * scale))); };
        for (int i = 0; i < frames; ++i) {
            m_pre.write((samples[i * 2] + samples[i * 2 + 1]) * 0.5f);
            float x = m_pre.tap(preLength);
            m_band += bandwidth * (x - m_band);
            x = m_band;
            x = m_in[0].run(x, 0.75f);
            x = m_in[1].run(x, 0.75f);
            x = m_in[2].run(x, 0.625f);
            x = m_in[3].run(x, 0.625f);
            m_phase += 1.0 / rate;
            if (m_phase >= 1)
                m_phase -= 1;
            const double wobble[2] = {std::sin(2 * M_PI * m_phase), std::cos(2 * M_PI * m_phase)};
            const float cross[2] = {m_half[1].out, m_half[0].out};
            for (int h = 0; h < 2; ++h) {
                Half &half = m_half[h];
                float a = x + cross[h];
                // Modulated allpass, Dattorro's sign (-0.70).
                const float delayed = half.ap1.read(half.ap1Length + excursion * (1 + wobble[h]));
                const float v = a + 0.7f * delayed;
                half.ap1.write(v);
                a = delayed - 0.7f * v;
                half.d1.write(a);
                a = half.d1.tap(half.d1Length);
                half.damp = a * (1 - damping) + half.damp * damping;
                a = half.ap2.run(half.damp * gain[h], -0.5f);
                half.d2.write(a);
                half.out = half.d2.tap(half.d2Length) * gain[h];
            }
            const Half &L = m_half[0], &R = m_half[1];
            const float yl = 0.6f * (tap(R.d1, 266) + tap(R.d1, 2974) - tap(R.ap2.line, 1913) + tap(R.d2, 1996)
                                     - tap(L.d1, 1990) - tap(L.ap2.line, 187) - tap(L.d2, 1066));
            const float yr = 0.6f * (tap(L.d1, 353) + tap(L.d1, 3627) - tap(L.ap2.line, 1228) + tap(L.d2, 2673)
                                     - tap(R.d1, 2111) - tap(R.ap2.line, 335) - tap(R.d2, 121));
            const float mid = (yl + yr) * 0.5f, side = (yl - yr) * 0.5f * width;
            const float dry = float(m_dry.next(glide)), wet = float(m_wet.next(glide));
            samples[i * 2] = samples[i * 2] * dry + (mid + side) * wet;
            samples[i * 2 + 1] = samples[i * 2 + 1] * dry + (mid - side) * wet;
        }
    }
    void reset() override
    {
        m_pre.clear();
        for (auto &d : m_in)
            d.line.clear();
        for (auto &h : m_half) {
            h.ap1.clear();
            h.d1.clear();
            h.ap2.line.clear();
            h.d2.clear();
            h.damp = h.out = 0;
        }
        m_band = 0;
        m_phase = 0;
        m_dry.reset();
        m_wet.reset();
    }

private:
    static constexpr double kInput[4] = {142, 107, 379, 277};
    static constexpr double kTank[2][4] = {{672, 4453, 1800, 3720}, {908, 4217, 2656, 3163}};
    struct Half {
        Line ap1, d1, d2;
        Diffuser ap2;
        double ap1Length = 1;
        size_t d1Length = 1, d2Length = 1;
        float damp = 0, out = 0;
    };
    int m_rate = 0;
    double m_scale = -1, m_phase = 0;
    float m_band = 0;
    Line m_pre;
    Diffuser m_in[4];
    Half m_half[2];
    Smoothed m_dry, m_wet;
};

// ---- Gated Reverb ---------------------------------------------------------------------------
// The 1980s drum sound: a big, dense room cut off short. The wet tail
// passes while the dry sound is over Threshold and for Hold after it,
// then closes over Release.

class GatedReverbNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_fdn.setup(rate);
        Fdn::Settings s;
        s.size = std::clamp(e.param(u"roomSize"_s, time) / 100, 0.0, 1.0);
        s.decay = std::clamp(e.param(u"decay"_s, time), 0.3, 10.0);
        s.highDecay = 0.3;
        s.preDelay = 0.005;
        s.early = 0.5;
        s.diffusion = 0.9;
        const double threshold = dbToGain(std::clamp(e.param(u"threshold"_s, time), -80.0, 0.0));
        const int64_t hold = int64_t(std::clamp(e.param(u"hold"_s, time), 10.0, 2000.0) * 0.001 * rate);
        const double open = coefficient(1, rate), close = coefficient(std::clamp(e.param(u"release"_s, time), 1.0, 1000.0), rate);
        const double mix = std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0);
        m_dry.set(1 - mix * 0.5);
        m_wet.set(mix);
        const double glide = coefficient(10, rate);
        m_fdn.prepare(s);
        for (int i = 0; i < frames; ++i) {
            const float l = samples[i * 2], r = samples[i * 2 + 1];
            if (std::max(std::abs(l), std::abs(r)) > threshold)
                m_left = hold;
            else if (m_left > 0)
                --m_left;
            const double target = m_left > 0 ? 1.0 : 0.0;
            m_gate = target + (m_gate - target) * (target > m_gate ? open : close);
            float wl, wr;
            m_fdn.run(l, r, s, wl, wr);
            const float g = float(m_gate) * float(m_wet.next(glide)), dry = float(m_dry.next(glide));
            samples[i * 2] = l * dry + wl * g;
            samples[i * 2 + 1] = r * dry + wr * g;
        }
    }
    void reset() override
    {
        m_fdn.clear();
        m_left = 0;
        m_gate = 0;
        m_dry.reset();
        m_wet.reset();
    }

private:
    Fdn m_fdn;
    int64_t m_left = 0;
    double m_gate = 0;
    Smoothed m_dry, m_wet;
};

// ---- Shimmer Reverb -------------------------------------------------------------------------
// A long reverb whose tail is pitched up (an octave by default) and fed
// back in, so each pass rises: the ethereal pad of ambient guitar. The
// shifter is two read heads sweeping a 60 ms window, crossfaded on sine
// windows; the shifted voice is heard alongside the tail and fed back,
// darkened and soft-limited so it can't run away.

class ShimmerReverbNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate) {
            m_rate = rate;
            m_window = 0.06 * rate;
            m_shift.resize(size_t(m_window) + 8);
            m_tone.design(LowPass, std::min(6000.0, rate * 0.4), 0, M_SQRT1_2, rate);
            reset();
        }
        m_fdn.setup(rate);
        Fdn::Settings s;
        s.size = std::clamp(e.param(u"roomSize"_s, time) / 100, 0.0, 1.0);
        s.decay = std::clamp(e.param(u"decay"_s, time), 0.5, 30.0);
        s.highDecay = std::clamp(e.param(u"damping"_s, time) / 100, 0.0, 1.0);
        s.preDelay = 0.02;
        s.early = 0.1;
        s.diffusion = 0.9;
        s.modulation = 0.5;
        const double ratio = std::pow(2.0, std::clamp(e.param(u"pitch"_s, time), -12.0, 24.0) / 12);
        const float amount = float(std::clamp(e.param(u"shimmer"_s, time) / 100, 0.0, 1.0));
        const float feedback = 0.9f * amount, plain = 1 - 0.5f * amount;
        const double mix = std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0);
        m_dry.set(1 - mix * 0.5);
        m_wet.set(mix);
        const double glide = coefficient(10, rate), step = (1 - ratio) / m_window;
        m_fdn.prepare(s);
        for (int i = 0; i < frames; ++i) {
            const float l = samples[i * 2], r = samples[i * 2 + 1];
            float wl, wr;
            m_fdn.run(l + m_back[0] * feedback, r + m_back[1] * feedback, s, wl, wr);
            m_shift.write(wl, wr);
            const double p2 = m_head + 0.5 >= 1 ? m_head - 0.5 : m_head + 0.5;
            const float g1 = float(std::sin(M_PI * m_head)), g2 = float(std::sin(M_PI * p2));
            float voice[2];
            for (int c = 0; c < 2; ++c) {
                const float shifted = m_shift.read(c, 1 + m_head * m_window) * g1 + m_shift.read(c, 1 + p2 * m_window) * g2;
                voice[c] = std::tanh(m_tone.run(shifted, c));
                m_back[c] = voice[c];
            }
            // The shifted voice is heard as well as fed back, as on a pedal.
            wl = wl * plain + voice[0] * amount;
            wr = wr * plain + voice[1] * amount;
            m_shift.advance();
            m_head += step;
            m_head -= std::floor(m_head);
            const float dry = float(m_dry.next(glide)), wet = float(m_wet.next(glide));
            samples[i * 2] = l * dry + wl * wet;
            samples[i * 2 + 1] = r * dry + wr * wet;
        }
    }
    void reset() override
    {
        m_fdn.clear();
        m_shift.clear();
        m_tone.clear();
        m_back[0] = m_back[1] = 0;
        m_head = 0;
        m_dry.reset();
        m_wet.reset();
    }

private:
    int m_rate = 0;
    double m_window = 1, m_head = 0;
    float m_back[2] = {};
    Fdn m_fdn;
    DelayLine m_shift;
    Biquad m_tone;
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

// ---- Stereo Delay -------------------------------------------------------------------------
// Left and right repeat on their own times (or note values), each feeding
// back into itself and, by Cross Feedback, into the other side; the
// repeats pass a low and high cut each time round.

class StereoDelayNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        for (auto &l : m_line)
            l.resize(size_t(rate * 2.1));
        const double bpm = e.param(u"bpm"_s, time);
        static const QString timeKeys[2] = {u"leftTime"_s, u"rightTime"_s}, syncKeys[2] = {u"leftSync"_s, u"rightSync"_s};
        for (int c = 0; c < 2; ++c) {
            const double synced = audiorack::noteSeconds(int(e.param(syncKeys[c], time)), bpm);
            m_time[c].set(std::clamp(synced > 0 ? synced * 1000 : e.param(timeKeys[c], time), 1.0, 2000.0) * 0.001 * rate);
        }
        float feedback = float(std::clamp(e.param(u"feedback"_s, time) / 100, 0.0, 0.98));
        float cross = float(std::clamp(e.param(u"crossFeedback"_s, time) / 100, 0.0, 0.98));
        if (feedback + cross > 0.98f) { // the loop must lose something each time round
            const float scale = 0.98f / (feedback + cross);
            feedback *= scale;
            cross *= scale;
        }
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        m_filter.set(e.param(u"lowCut"_s, time), e.param(u"highCut"_s, time), rate);
        const double glide = coefficient(50, rate), mixGlide = coefficient(10, rate);
        for (int i = 0; i < frames; ++i) {
            const double mix = m_mix.next(mixGlide);
            const float tl = m_filter.run(m_line[0].read(m_time[0].next(glide)), 0);
            const float tr = m_filter.run(m_line[1].read(m_time[1].next(glide)), 1);
            const float l = samples[i * 2], r = samples[i * 2 + 1];
            m_line[0].write(l + tl * feedback + tr * cross);
            m_line[1].write(r + tr * feedback + tl * cross);
            samples[i * 2] = float(l * (1 - mix) + tl * mix);
            samples[i * 2 + 1] = float(r * (1 - mix) + tr * mix);
        }
    }
    void reset() override
    {
        for (auto &l : m_line)
            l.clear();
        m_filter.clear();
        for (auto &t : m_time)
            t.reset();
        m_mix.reset();
    }

private:
    Line m_line[2];
    WetFilter m_filter;
    Smoothed m_time[2], m_mix;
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
        const double synced = audiorack::syncedSeconds(e, time);
        m_time.set(std::clamp(synced > 0 ? synced * 1000 : e.param(u"time"_s, time), 1.0, 2000.0) * 0.001 * rate);
        // Ducking: the repeats dip while the dry sound is loud (fully from
        // -10 dBFS, none under -40), so echoes fill the gaps, not the words.
        const double duck = std::clamp(e.param(u"duck"_s, time), 0.0, 30.0);
        const double duckAttack = coefficient(5, rate), duckRelease = coefficient(250, rate);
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
            double wet = mix;
            if (duck > 0) {
                const double level = gainToDb(m_follow.run(std::max(std::abs(l), std::abs(r)), duckAttack, duckRelease));
                wet *= dbToGain(-duck * std::clamp((level + 40) / 30, 0.0, 1.0));
            }
            samples[i * 2] = float(l * (1 - mix) + tl * wet);
            samples[i * 2 + 1] = float(r * (1 - mix) + tr * wet);
        }
    }
    void reset() override
    {
        for (auto &l : m_line)
            l.clear();
        m_follow = {};
        m_filter.clear();
        m_time.reset();
        m_mix.reset();
    }

private:
    Line m_line[2];
    WetFilter m_filter;
    Follower m_follow;
    Smoothed m_time, m_mix;
};

// ---- Spring Reverb -------------------------------------------------------------------------
// A spring tank as two springs (left and right, lengths 1 : 1.13): each a
// feedback loop around the spring's transit delay, through a chain of
// dispersive first-order allpasses (low frequencies travel slower, which
// gives the falling "boing" chirp of every reflection), a damping low pass
// and the decay gain. Tension sets the transit time, Dispersion the
// allpass coefficient (how strongly it chirps), Drip the input's push into
// the springs' high end. Springs carry little bass: the input is high-passed.

class SpringReverbNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate) {
            m_rate = rate;
            for (auto &s : m_springs) {
                s.line.resize(size_t(rate * 0.2) + 8);
                s.line.clear();
            }
            m_inputHp.design(HighPass, 150, 0, M_SQRT1_2, rate);
        }
        const double decay = std::clamp(e.param(u"decay"_s, time), 0.2, 10.0);
        const double transit = std::clamp(e.param(u"tension"_s, time), 20.0, 120.0) * 0.001 * rate;
        const float a = float(-std::clamp(e.param(u"dispersion"_s, time) / 100, 0.0, 1.0) * 0.75);
        const double tone = std::clamp(e.param(u"tone"_s, time), 1000.0, 10000.0);
        const double drip = std::clamp(e.param(u"drip"_s, time) / 100, 0.0, 1.0);
        if (tone != m_tone) {
            m_tone = tone;
            for (int c = 0; c < 2; ++c)
                m_springs[c].damp.design(LowPass, tone, 0, 0.6, rate);
        }
        if (drip != m_drip) {
            m_drip = drip;
            m_dripShelf.design(HighShelf, 2500, drip * 12, M_SQRT1_2, rate);
        }
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const double glide = std::exp(-1.0 / (0.01 * rate));
        double length[2], gain[2];
        for (int c = 0; c < 2; ++c) {
            length[c] = transit * (c == 0 ? 1.0 : 1.13);
            // 60 dB down after `decay`, per trip round the loop.
            gain[c] = std::pow(10.0, -3 * (length[c] / rate) / decay);
        }
        for (int i = 0; i < frames; ++i) {
            const float mono = 0.5f * (samples[i * 2] + samples[i * 2 + 1]);
            const float in = m_dripShelf.run(m_inputHp.run(mono, 0), 0) * 0.5f;
            const double mix = m_mix.next(glide);
            for (int c = 0; c < 2; ++c) {
                Spring &s = m_springs[c];
                float v = in + float(gain[c]) * s.damp.run(s.line.read(length[c]), 0);
                for (auto &st : s.stages) {
                    const float y = a * v + st.x1 - a * st.y1;
                    st.x1 = v;
                    st.y1 = y;
                    v = y;
                }
                // Soft saturation, as the transducers do, and a hard stop
                // so nothing ever runs away.
                v = std::tanh(v);
                s.line.write(v);
                samples[i * 2 + c] = float(samples[i * 2 + c] * (1 - mix) + v * mix);
            }
        }
    }
    void reset() override
    {
        for (auto &s : m_springs) {
            s.line.clear();
            s.damp.clear();
            for (auto &st : s.stages)
                st = {};
        }
        m_inputHp.clear();
        m_dripShelf.clear();
        m_mix.reset();
    }

private:
    struct Stage {
        float x1 = 0, y1 = 0;
    };
    struct Spring {
        Line line;
        Biquad damp;
        std::array<Stage, 24> stages{};
    };
    Spring m_springs[2];
    Biquad m_inputHp, m_dripShelf;
    Smoothed m_mix;
    int m_rate = 0;
    double m_tone = -1, m_drip = -1;
};

}

std::unique_ptr<AudioNode> makeReverbNode(const QString &type)
{
    if (type == "springReverb")
        return std::make_unique<SpringReverbNode>();
    if (type == "reverb")
        return std::make_unique<StudioReverbNode>();
    if (type == "audacityReverb")
        return std::make_unique<AudacityReverbNode>();
    if (type == "audioEcho")
        return std::make_unique<EchoNode>();
    if (type == "plateReverb")
        return std::make_unique<PlateReverbNode>();
    if (type == "gatedReverb")
        return std::make_unique<GatedReverbNode>();
    if (type == "shimmerReverb")
        return std::make_unique<ShimmerReverbNode>();
    if (type == "stereoDelay")
        return std::make_unique<StereoDelayNode>();
    if (type == "delay")
        return std::make_unique<DelayNode>();
    return nullptr;
}
