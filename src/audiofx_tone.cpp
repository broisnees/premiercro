// Tone and creative effects: Distortion (Audacity's eleven types, oversampled),
// Bit Crusher, Tremolo, Wahwah, Vibrato, Auto-Pan, Ring Modulator and
// Frequency Shifter, and the Exciter. The shapes are A1Edit's own; the controls follow
// Audacity's, whose effects are GPL and not copied here.
#include "audiorack.h"

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

// An LFO shape at phase p (0..1), from -1 to 1.
double lfoShape(int shape, double p)
{
    p -= std::floor(p);
    switch (shape) {
    case 1: return p < 0.5 ? 4 * p - 1 : 3 - 4 * p;   // triangle
    case 2: return 2 * p - 1;                         // sawtooth up
    case 3: return 1 - 2 * p;                         // inverse sawtooth
    case 4: return p < 0.5 ? 1.0 : -1.0;              // square
    default: return std::sin(2 * M_PI * p);           // sine
    }
}

// Shapes one sample for a Distortion type; `a` is Parameter 1 (0..1), `b`
// Parameter 2 (0..1), `t` the threshold as a gain.
inline double shape(int type, double x, double a, double b, double t)
{
    const double s = x < 0 ? -1.0 : 1.0, m = std::abs(x);
    switch (type) {
    case 0: { // Hard Clipping: drive into a clip at the threshold, made up toward full scale
        const double drive = 1 + a * 9;
        const double y = std::clamp(x * drive, -t, t);
        return y / (t + (1 - t) * (1 - b));
    }
    case 1: { // Soft Clipping: linear to the threshold, then a shoulder (harder with a)
        if (m <= t)
            return x / (t + (1 - t) * (1 - b));
        const double over = (m - t) / std::max(1e-6, 1 - t);
        const double knee = t + (1 - t) * std::tanh(over * (1 + a * 9)) ;
        return s * knee / (t + (1 - t) * (1 - b));
    }
    case 2: { // Soft Overdrive: tanh (Drive 0 is a straight line)
        const double k = a * 20;
        return k < 1e-4 ? x : std::tanh(k * x) / std::tanh(k);
    }
    case 3: { // Medium Overdrive: exponential saturation
        const double k = a * 15;
        return k < 1e-4 ? x : s * (1 - std::exp(-k * m)) / (1 - std::exp(-k));
    }
    case 4: { // Hard Overdrive: cubic soft clip after heavy gain, then flat
        const double k = 1 + a * 30;
        const double v = std::min(m * k, 1.0);
        return s * (1.5 * v - 0.5 * v * v * v);
    }
    case 5: { // Cubic Curve: odd harmonics
        const double v = std::clamp(x * (1 + a * 0.5), -1.0, 1.0);
        return v - (a / 3) * v * v * v;
    }
    case 6: { // Even Harmonics: a squared term (its DC is blocked after), brightness adds rectification
        const double v = std::clamp(x, -1.0, 1.0);
        return v + a * (v * v) * (1 - b) + a * b * (std::abs(v) - 0.5 * v * v);
    }
    case 7: { // Expand and Compress: a power curve, 50 % linear
        const double exponent = std::pow(4.0, 1 - 2 * a); // a=0 -> x^4 (expand), a=1 -> x^0.25 (compress)
        return s * std::pow(std::min(m, 1.0), exponent);
    }
    case 8: { // Leveller: lifts the quiet part of each wave toward full
        const double k = 1 + a * 3;
        return s * (1 - std::pow(1 - std::min(m, 1.0), k));
    }
    case 9: // Rectifier: 0 % none, 50 % half wave, 100 % full wave
        return x >= 0 ? x : x * (1 - 2 * a);
    case 10: { // Hard Limiter 1413: what is over the limit, kept at the residual level
        const double clipped = std::clamp(x, -t, t);
        return clipped * a + (x - clipped) * b; // the clipped part at Wet Level, the rest at Residual Level
    }
    }
    return x;
}

// ---- Distortion ---------------------------------------------------------------------------

class DistortionNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        static const int factors[4] = {1, 2, 4, 8};
        m_os.setup(factors[std::clamp(int(e.param(u"oversample"_s, time)), 0, 3)], Oversampler::kHighQuality);
        const int type = std::clamp(int(e.param(u"type"_s, time)), 0, 10);
        const double a = std::clamp(e.param(u"drive"_s, time) / 100, 0.0, 1.0);
        // Premiere's separate curves for the wave's two halves: Drive
        // scaled for the positive half and for the negative one.
        const double aPos = a * std::clamp(e.param(u"positive"_s, time) / 100, 0.0, 1.0);
        const double aNeg = a * std::clamp(e.param(u"negative"_s, time) / 100, 0.0, 1.0);
        const double b = std::clamp(e.param(u"param2"_s, time) / 100, 0.0, 1.0);
        const double t = dbToGain(std::min(0.0, e.param(u"threshold"_s, time)));
        const double floor = dbToGain(e.param(u"noiseFloor"_s, time));
        const int repeats = std::clamp(int(e.param(u"repeats"_s, time)), 1, 5);
        const bool dcBlock = e.param(u"dcBlock"_s, time) >= 0.5 || type == 6 || type == 9;
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const double glide = std::exp(-1.0 / (0.01 * rate));
        for (auto &dc : m_dc)
            dc.setup(10, rate);
        float up[8];
        for (int i = 0; i < frames; ++i) {
            const double mix = m_mix.next(glide), out = m_output.next(glide);
            for (int c = 0; c < 2; ++c) {
                const float dry = samples[i * 2 + c];
                m_os.up(c, dry, up);
                for (int k = 0; k < m_os.factor(); ++k) {
                    double x = up[k];
                    if (type == 8 && std::abs(x) < floor)
                        x = 0; // the Leveller leaves noise alone
                    for (int r = 0; r < repeats; ++r)
                        x = shape(type, x, x >= 0 ? aPos : aNeg, b, t);
                    up[k] = float(x);
                }
                double y = m_os.down(c, up);
                if (dcBlock)
                    y = m_dc[c].run(y);
                // The dry path waits for the oversampler, so the mix doesn't comb.
                const float delayedDry = m_dryDelay.read(c, m_os.latency());
                samples[i * 2 + c] = float((delayedDry * (1 - mix) + y * mix) * out);
                m_dryIn[c] = dry;
            }
            m_dryDelay.write(m_dryIn[0], m_dryIn[1]);
            m_dryDelay.advance();
        }
    }
    void reset() override
    {
        m_os.clear();
        for (auto &dc : m_dc)
            dc.clear();
        m_dryDelay.resize(64);
        m_dryDelay.clear();
        m_mix.reset();
        m_output.reset();
    }
    int latency() const override { return m_os.latency(); }
    DistortionNode() { m_dryDelay.resize(64); }

private:
    Oversampler m_os;
    std::array<DcBlocker, 2> m_dc{};
    std::array<float, 2> m_dryIn{};
    DelayLine m_dryDelay;
    Smoothed m_mix, m_output;
};

// ---- Bit Crusher ---------------------------------------------------------------------------
// Fewer bits and a lower sample rate (sample and hold), with optional dither.

class BitCrusherNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double bits = std::clamp(e.param(u"bits"_s, time), 1.0, 24.0);
        const double hold = std::max(1.0, rate / std::clamp(e.param(u"rate"_s, time), 100.0, double(rate)));
        const double steps = std::pow(2.0, bits - 1);
        const bool dither = e.param(u"dither"_s, time) >= 0.5;
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const double glide = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            m_count += 1;
            if (m_count >= hold) {
                m_count -= hold;
                for (int c = 0; c < 2; ++c) {
                    double x = samples[i * 2 + c] * steps;
                    if (dither) {
                        m_seed = m_seed * 1664525u + 1013904223u;
                        const double r1 = double(m_seed >> 8) / double(1u << 24);
                        m_seed = m_seed * 1664525u + 1013904223u;
                        x += r1 - double(m_seed >> 8) / double(1u << 24); // triangular
                    }
                    m_held[c] = float(std::round(x) / steps);
                }
            }
            const double mix = m_mix.next(glide);
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = float(samples[i * 2 + c] * (1 - mix) + m_held[c] * mix);
        }
    }
    void reset() override
    {
        m_count = 1e9;
        m_held = {};
        m_mix.reset();
    }

private:
    double m_count = 1e9;
    std::array<float, 2> m_held{};
    quint32 m_seed = 12345;
    Smoothed m_mix;
};

// ---- Tremolo (Audacity's) ------------------------------------------------------------------
// The level swings with an LFO of the chosen waveform; Wet Level is the depth.

class TremoloNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int wave = std::clamp(int(e.param(u"wave"_s, time)), 0, 4);
        const double synced = audiorack::syncedSeconds(e, time);
        const double hz = synced > 0 ? 1 / synced : std::max(0.01, e.param(u"frequency"_s, time));
        const double start = e.param(u"phase"_s, time) / 360, stereo = e.param(u"stereoPhase"_s, time) / 360;
        m_depth.set(std::clamp(e.param(u"wet"_s, time) / 100, 0.0, 1.0));
        const double glide = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const double depth = m_depth.next(glide);
            for (int c = 0; c < 2; ++c) {
                // A square is softened over 2 ms so it doesn't click.
                double l = lfoShape(wave, m_phase + start + c * stereo);
                if (wave == 4)
                    l = m_square[c] += (l - m_square[c]) * (1 - std::exp(-1.0 / (0.002 * rate)));
                samples[i * 2 + c] *= float(1 - depth * (0.5 - 0.5 * l));
            }
            m_phase += hz / rate;
            if (m_phase >= 1)
                m_phase -= 1;
        }
    }
    void reset() override
    {
        m_phase = 0;
        m_square = {};
        m_depth.reset();
    }

private:
    double m_phase = 0;
    std::array<double, 2> m_square{};
    Smoothed m_depth;
};

// ---- Wahwah (Audacity's) and Auto-Wah -----------------------------------------------------------
// A resonant band pass (a state-variable filter, stable while it sweeps)
// moved by an LFO (Wahwah) or by the level (Auto-Wah).

struct Svf {
    double ic1[2] = {0, 0}, ic2[2] = {0, 0};
    // Returns low, band, high for one sample.
    inline void run(double x, int c, double g, double k, double &low, double &band, double &high)
    {
        const double a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const double v3 = x - ic2[c];
        const double v1 = a1 * ic1[c] + a2 * v3;
        const double v2 = ic2[c] + a2 * ic1[c] + a3 * v3;
        ic1[c] = 2 * v1 - ic1[c];
        ic2[c] = 2 * v2 - ic2[c];
        low = v2;
        band = v1;
        high = x - k * v1 - v2;
    }
    void clear() { ic1[0] = ic1[1] = ic2[0] = ic2[1] = 0; }
};

class WahNode : public AudioNode {
public:
    explicit WahNode(bool automatic) : m_auto(automatic) {}
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double depth = std::clamp(e.param(u"depth"_s, time) / 100, 0.0, 1.0);
        const double resonance = std::clamp(e.param(u"resonance"_s, time), 0.1, 10.0);
        const double offset = std::clamp(e.param(u"offset"_s, time) / 100, 0.0, 1.0);
        const double hz = std::max(0.01, e.param(u"frequency"_s, time));
        const double stereo = e.param(u"phase"_s, time) / 360;
        const double sensitivity = e.param(u"sensitivity"_s, time);
        m_wet.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const double k = 1 / resonance, glide = std::exp(-1.0 / (0.01 * rate));
        const double follow = coefficient(5, rate), fall = coefficient(120, rate);
        // The sweep covers 200 Hz to 3.2 kHz (four octaves), offset sets its floor.
        const double low = 200, octaves = 4;
        for (int i = 0; i < frames; ++i) {
            const double wet = m_wet.next(glide), out = m_output.next(glide);
            if (m_auto) {
                const double level = std::max(std::abs(samples[i * 2]), std::abs(samples[i * 2 + 1]));
                m_env.run(level * dbToGain(sensitivity), follow, fall);
            }
            for (int c = 0; c < 2; ++c) {
                double position;
                if (m_auto)
                    position = std::clamp(offset + depth * std::min(1.0, m_env.env * 2), 0.0, 1.0);
                else
                    position = std::clamp(offset + depth * (0.5 + 0.5 * lfoShape(0, m_phase + c * stereo)) * (1 - offset), 0.0, 1.0);
                const double centre = std::min(low * std::exp2(position * octaves), rate * 0.45);
                const double g = std::tan(M_PI * centre / rate);
                double lp, bp, hp;
                m_filter.run(samples[i * 2 + c], c, g, k, lp, bp, hp);
                samples[i * 2 + c] = float((samples[i * 2 + c] * (1 - wet) + bp * k * 1.4 * wet) * out);
            }
            m_phase += hz / rate;
            if (m_phase >= 1)
                m_phase -= 1;
        }
    }
    void reset() override
    {
        m_filter.clear();
        m_phase = 0;
        m_env = {};
        m_wet.reset();
        m_output.reset();
    }

private:
    bool m_auto;
    Svf m_filter;
    double m_phase = 0;
    Follower m_env;
    Smoothed m_wet, m_output;
};

// ---- Vibrato --------------------------------------------------------------------------------
// The pitch wobbles: a delay line read back at a delay swinging by an LFO,
// whose depth is given in cents.

class VibratoNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_delay.resize(size_t(rate * 0.05) + 8);
        const double hz = std::clamp(e.param(u"frequency"_s, time), 0.1, 20.0);
        const double cents = std::clamp(e.param(u"depth"_s, time), 0.0, 200.0);
        const double stereo = e.param(u"phase"_s, time) / 360;
        // A delay swinging by D sin(2πft) shifts pitch by up to 2πfD/rate;
        // so for `cents`, D = (2^(cents/1200) - 1) rate / (2πf).
        const double swing = std::min((std::exp2(cents / 1200) - 1) * rate / (2 * M_PI * hz), rate * 0.02);
        for (int i = 0; i < frames; ++i) {
            m_delay.write(samples[i * 2], samples[i * 2 + 1]);
            for (int c = 0; c < 2; ++c) {
                const double d = swing * (1 + std::sin(2 * M_PI * (m_phase + c * stereo))) + 2;
                samples[i * 2 + c] = m_delay.read(c, d);
            }
            m_delay.advance();
            m_phase += hz / rate;
            if (m_phase >= 1)
                m_phase -= 1;
        }
    }
    void reset() override
    {
        m_delay.clear();
        m_phase = 0;
    }

private:
    DelayLine m_delay;
    double m_phase = 0;
};

// ---- Auto Filter ------------------------------------------------------------------------------
// A resonant low, band or high pass (the state-variable filter) whose
// cutoff the sound itself moves: louder opens it by Envelope octaves
// (negative closes it), following over Attack and Release, plus an LFO
// sweeping Depth octaves at Rate (or synced to tempo). The envelope
// reads the level from -48 dBFS (nothing) to 0 (all of it).

class AutoFilterNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int mode = std::clamp(int(e.param(u"mode"_s, time)), 0, 2);
        const double base = std::log2(std::clamp(e.param(u"cutoff"_s, time), 20.0, 20000.0));
        const double k = 1 / std::clamp(e.param(u"resonance"_s, time), 0.5, 20.0);
        const double envelope = std::clamp(e.param(u"envelope"_s, time), -6.0, 6.0);
        const double attack = coefficient(std::max(0.1, e.param(u"attack"_s, time)), rate);
        const double release = coefficient(std::max(1.0, e.param(u"release"_s, time)), rate);
        const double synced = audiorack::syncedSeconds(e, time);
        const double lfoHz = synced > 0 ? 1 / synced : std::clamp(e.param(u"lfoRate"_s, time), 0.01, 20.0);
        const double lfoDepth = std::clamp(e.param(u"lfoDepth"_s, time), 0.0, 4.0);
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const double glide = coefficient(10, rate), top = std::log2(rate * 0.45);
        for (int i = 0; i < frames; ++i) {
            const double l = samples[i * 2], r = samples[i * 2 + 1];
            const double level = m_env.run(std::max(std::abs(l), std::abs(r)), attack, release);
            const double opened = std::clamp((gainToDb(level) + 48) / 48, 0.0, 1.0);
            const double octave = std::clamp(base + envelope * opened + lfoDepth * std::sin(2 * M_PI * m_phase), 4.3, top);
            m_phase += lfoHz / rate;
            m_phase -= std::floor(m_phase);
            const double g = std::tan(M_PI * std::exp2(octave) / rate);
            const double mix = m_mix.next(glide), out = m_output.next(glide);
            const double in[2] = {l, r};
            for (int c = 0; c < 2; ++c) {
                double low, band, high;
                m_svf.run(in[c], c, g, k, low, band, high);
                const double wet = mode == 0 ? low : mode == 1 ? band : high;
                samples[i * 2 + c] = float((in[c] * (1 - mix) + wet * mix) * out);
            }
        }
    }
    void reset() override
    {
        m_svf.clear();
        m_env = {};
        m_phase = 0;
        m_mix.reset();
        m_output.reset();
    }

private:
    Svf m_svf;
    Follower m_env;
    double m_phase = 0;
    Smoothed m_mix, m_output;
};

// ---- Auto-Pan ---------------------------------------------------------------------------------
// The sound moves between the sides with an LFO, on a constant-power law.

class AutoPanNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int wave = std::clamp(int(e.param(u"wave"_s, time)), 0, 4);
        const double synced = audiorack::syncedSeconds(e, time);
        const double hz = synced > 0 ? 1 / synced : std::max(0.01, e.param(u"frequency"_s, time));
        m_depth.set(std::clamp(e.param(u"depth"_s, time) / 100, 0.0, 1.0));
        const double glide = std::exp(-1.0 / (0.01 * rate)), soften = 1 - std::exp(-1.0 / (0.003 * rate));
        for (int i = 0; i < frames; ++i) {
            m_shape += (lfoShape(wave, m_phase) - m_shape) * soften;
            const double pan = m_shape * m_depth.next(glide); // -1 left .. 1 right
            const double angle = (pan + 1) * M_PI / 4;
            const double mono = (samples[i * 2] + samples[i * 2 + 1]) * 0.5;
            const double side = (samples[i * 2] - samples[i * 2 + 1]) * 0.5;
            samples[i * 2] = float((mono + side) * std::cos(angle) * M_SQRT2);
            samples[i * 2 + 1] = float((mono - side) * std::sin(angle) * M_SQRT2);
            m_phase += hz / rate;
            if (m_phase >= 1)
                m_phase -= 1;
        }
    }
    void reset() override
    {
        m_phase = 0;
        m_shape = 0;
        m_depth.reset();
    }

private:
    double m_phase = 0, m_shape = 0;
    Smoothed m_depth;
};

// ---- Ring Modulator ----------------------------------------------------------------------------

class RingModNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double hz = std::clamp(e.param(u"frequency"_s, time), 1.0, rate * 0.45);
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const double glide = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const double carrier = std::sin(2 * M_PI * m_phase), mix = m_mix.next(glide);
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = float(samples[i * 2 + c] * (1 - mix + mix * carrier));
            m_phase += hz / rate;
            if (m_phase >= 1)
                m_phase -= 1;
        }
    }
    void reset() override
    {
        m_phase = 0;
        m_mix.reset();
    }

private:
    double m_phase = 0;
    Smoothed m_mix;
};

// ---- Frequency Shifter ---------------------------------------------------------------------------
// Every frequency moves by the same number of hertz (not a ratio, as a
// pitch shift does): single-sideband modulation through a Hilbert pair of
// allpass chains (90 degrees apart from about 20 Hz to 20 kHz).

struct HilbertPair {
    // Two chains of second-order allpass sections in z^-2; Niemitalo's
    // published coefficients.
    static constexpr double kA[4] = {0.6923878, 0.9360654322959, 0.9882295226860, 0.9987488452737};
    static constexpr double kB[4] = {0.4021921162426, 0.8561710882420, 0.9722909545651, 0.9952884791278};
    double xa[4][2] = {}, ya[4][2] = {}, xb[4][2] = {}, yb[4][2] = {};
    double delayed = 0;
    // In-phase and quadrature parts of one sample.
    inline void run(double x, double &i, double &q)
    {
        double a = x, b = x;
        for (int s = 0; s < 4; ++s) {
            const double c = kA[s] * kA[s];
            const double out = c * (a + ya[s][1]) - xa[s][1];
            xa[s][1] = xa[s][0]; xa[s][0] = a;
            ya[s][1] = ya[s][0]; ya[s][0] = out;
            a = out;
        }
        for (int s = 0; s < 4; ++s) {
            const double c = kB[s] * kB[s];
            const double out = c * (b + yb[s][1]) - xb[s][1];
            xb[s][1] = xb[s][0]; xb[s][0] = b;
            yb[s][1] = yb[s][0]; yb[s][0] = out;
            b = out;
        }
        i = delayed; // the first chain one sample later
        delayed = a;
        q = b;
    }
};

class FrequencyShifterNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double hz = std::clamp(e.param(u"shift"_s, time), -5000.0, 5000.0);
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const double glide = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const double mix = m_mix.next(glide);
            const double cs = std::cos(2 * M_PI * m_phase), sn = std::sin(2 * M_PI * m_phase);
            for (int c = 0; c < 2; ++c) {
                double in, quad;
                m_hilbert[c].run(samples[i * 2 + c], in, quad);
                const double shifted = in * cs + quad * sn;
                // The dry part comes off the same allpass, so the two agree in phase.
                samples[i * 2 + c] = float(in * (1 - mix) + shifted * mix);
            }
            m_phase += hz / rate;
            m_phase -= std::floor(m_phase);
        }
    }
    void reset() override
    {
        for (auto &h : m_hilbert)
            h = HilbertPair{};
        m_phase = 0;
        m_mix.reset();
    }

private:
    HilbertPair m_hilbert[2];
    double m_phase = 0;
    Smoothed m_mix;
};


// ---- Chorus/Flanger ----------------------------------------------------------------------------
// Up to six voices, each a delay swinging on its own LFO phase and spread
// across the stereo field, read with cubic interpolation. Flanger mode
// uses one short swept delay with feedback.

class ChorusNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_line.resize(size_t(rate * 0.1) + 8);
        const bool flanger = e.param(u"mode"_s, time) >= 0.5;
        const double synced = audiorack::syncedSeconds(e, time);
        const double hz = synced > 0 ? 1 / synced : std::clamp(e.param(u"rate"_s, time), 0.01, 20.0);
        const double depth = std::clamp(e.param(u"depth"_s, time) / 100, 0.0, 1.0);
        const float feedback = float(std::clamp(e.param(u"feedback"_s, time) / 100, 0.0, 0.95));
        const int voices = flanger ? 1 : std::clamp(int(e.param(u"voices"_s, time)), 1, 6);
        const double spread = std::clamp(e.param(u"spread"_s, time) / 100, 0.0, 1.0);
        const int wave = e.param(u"wave"_s, time) >= 0.5 ? 1 : 0; // sine or triangle
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const double base = (flanger ? 0.003 : std::clamp(e.param(u"delay"_s, time), 1.0, 40.0) * 0.001) * rate;
        const double swing = (flanger ? 0.0025 : 0.006) * rate * depth;
        const double glide = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const double mix = m_mix.next(glide);
            float wet[2] = {0, 0};
            for (int v = 0; v < voices; ++v) {
                const double offset = double(v) / voices;
                // Each voice sits somewhere between left and right.
                const double pan = voices == 1 ? 0.5 : 0.5 + spread * (double(v) / (voices - 1) - 0.5);
                for (int c = 0; c < 2; ++c) {
                    // The right side runs a quarter turn behind, for width.
                    const double lfo = lfoShape(wave, m_phase + offset + c * 0.25 * spread);
                    const float tap = m_line.readCubic(c, base + swing * (1 + lfo) * 0.5 + 2);
                    wet[c] += tap * float(c == 0 ? 1 - pan : pan) * 2 / float(voices);
                }
            }
            for (int c = 0; c < 2; ++c)
                m_fb[c] = wet[c] * feedback;
            m_line.write(samples[i * 2] + m_fb[0], samples[i * 2 + 1] + m_fb[1]);
            m_line.advance();
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = float(samples[i * 2 + c] * (1 - mix * 0.5) + wet[c] * mix);
            m_phase += hz / rate;
            if (m_phase >= 1)
                m_phase -= 1;
        }
    }
    void reset() override
    {
        m_line.clear();
        m_phase = 0;
        m_fb = {};
        m_mix.reset();
    }

private:
    DelayLine m_line;
    double m_phase = 0;
    std::array<float, 2> m_fb{};
    Smoothed m_mix;
};

// ---- Stereo Expander ----------------------------------------------------------------------------
// Widens or narrows by scaling the side signal; below Bass Mono the side is
// removed (a Linkwitz-Riley split), so the low end stays centered and
// mono-safe; Center Channel Pan moves the middle.

class StereoExpanderNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_width.set(std::clamp(e.param(u"width"_s, time) / 100, 0.0, 3.0));
        const double center = std::clamp(e.param(u"center"_s, time) / 100, -1.0, 1.0);
        m_left.set(center > 0 ? 1 - center : 1);
        m_right.set(center < 0 ? 1 + center : 1);
        const double bassHz = e.param(u"bassMono"_s, time);
        const bool bassMono = bassHz >= 20;
        if (bassMono && (bassHz != m_hz || rate != m_rate)) {
            m_hz = bassHz;
            m_rate = rate;
            m_split.design(bassHz, rate);
        }
        const double glide = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const double l = samples[i * 2], r = samples[i * 2 + 1];
            const double mid = (l + r) * 0.5;
            double side = (l - r) * 0.5;
            if (bassMono) {
                float low, high;
                m_split.run(float(side), 0, low, high);
                side = high; // the side's lows are dropped
            }
            side *= m_width.next(glide);
            samples[i * 2] = float(mid * m_left.next(glide) + side);
            samples[i * 2 + 1] = float(mid * m_right.next(glide) - side);
        }
    }
    void reset() override
    {
        m_split.clear();
        m_width.reset();
        m_left.reset();
        m_right.reset();
    }

private:
    Lr4Split m_split;
    double m_hz = -1;
    int m_rate = 0;
    Smoothed m_width, m_left, m_right;
};
// ---- Exciter -------------------------------------------------------------------------------
// A harmonic enhancer: the highs above the corner, followed by a peak
// envelope A, are run at four times the rate through Chebyshev
// polynomials of x = u / A (T2 = 2x² - 1 makes exactly the second
// harmonic of a sine, T3 = 4x³ - 3x the third, T5 the fifth) scaled back
// by A: new harmonics only, none of the tone itself, and nothing folding
// back. They're filtered above the corner again and mixed under the
// untouched signal. Odd (tape), even (tube) or both (warm); Drive
// evens the level out so quiet highs are excited nearly as much as loud.

class ExciterNode : public AudioNode {
public:
    static int latencyFor() { return Oversampler::latencyFor(4, Oversampler::kHighQuality); }
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double hz = std::min(e.param(u"frequency"_s, time), 0.4 * rate);
        if (m_rate != rate || hz != m_hz) {
            if (m_rate != rate) {
                m_over.setup(4, Oversampler::kHighQuality);
                m_dry.resize(size_t(latencyFor()) + 4);
                m_dry.clear();
                for (DcBlocker &d : m_dc)
                    d.setup(10, rate * 4.0);
                m_release = std::exp(-1.0 / (0.02 * rate * 4));
            }
            m_split.design(HighPass, hz, 0, 0.707, rate);
            m_after.design(HighPass, hz, 0, 0.707, rate);
            m_rate = rate;
            m_hz = hz;
        }
        const int character = std::clamp(int(e.param(u"mode"_s, time)), 0, 2);
        const double g = 1 + std::clamp(e.param(u"drive"_s, time), 0.0, 100.0) * 0.2;
        const double even = character == 0 ? 0.0 : character == 1 ? 1.0 : 0.6;
        const double odd = character == 0 ? 1.0 : character == 1 ? 0.0 : 0.6;
        m_amount.set(std::clamp(e.param(u"amount"_s, time), 0.0, 200.0) / 100);
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const double k = std::exp(-1.0 / (0.01 * rate));
        const int latency = latencyFor();
        for (int i = 0; i < frames; ++i) {
            const double amount = m_amount.next(k), out = m_output.next(k);
            m_dry.write(samples[i * 2], samples[i * 2 + 1]);
            for (int c = 0; c < 2; ++c) {
                const float high = m_split.run(samples[i * 2 + c], c);
                float up[4];
                m_over.up(c, high, up);
                for (float &u : up) {
                    const double level = std::abs(double(u));
                    m_envelope[c] = level > m_envelope[c] ? level : level + (m_envelope[c] - level) * m_release;
                    const double a = std::max(m_envelope[c], 1e-6);
                    const double x = std::clamp(double(u) / a, -1.0, 1.0), x2 = x * x;
                    const double t2 = 2 * x2 - 1, t3 = (4 * x2 - 3) * x, t5 = ((16 * x2 - 20) * x2 + 5) * x;
                    // Drive: the harmonics' level grows like tanh(g A) / g, not A.
                    const double scale = std::tanh(g * a) / g * 2;
                    u = float(m_dc[c].run(scale * (even * t2 * 0.5 + odd * (t3 * 0.5 + t5 * 0.12))));
                }
                const float made = m_after.run(m_over.down(c, up), c);
                samples[i * 2 + c] = float((m_dry.read(c, latency) + made * amount) * out);
            }
            m_dry.advance();
        }
    }
    void reset() override
    {
        m_over.clear();
        m_dry.clear();
        m_split.clear();
        m_after.clear();
        for (DcBlocker &d : m_dc)
            d.clear();
        m_envelope[0] = m_envelope[1] = 0;
        m_amount.reset();
        m_output.reset();
    }
    int latency() const override { return latencyFor(); }

private:
    Oversampler m_over;
    DelayLine m_dry;
    Biquad m_split, m_after;
    DcBlocker m_dc[2];
    Smoothed m_amount, m_output;
    double m_envelope[2] = {}, m_release = 0, m_hz = 0;
    int m_rate = 0;
};
}

std::unique_ptr<AudioNode> makeToneNode(const QString &type)
{
    if (type == "exciter")
        return std::make_unique<ExciterNode>();
    if (type == "distortion")
        return std::make_unique<DistortionNode>();
    if (type == "bitCrusher")
        return std::make_unique<BitCrusherNode>();
    if (type == "tremolo")
        return std::make_unique<TremoloNode>();
    if (type == "wahwah")
        return std::make_unique<WahNode>(false);
    if (type == "autoWah")
        return std::make_unique<WahNode>(true);
    if (type == "vibrato")
        return std::make_unique<VibratoNode>();
    if (type == "autoFilter")
        return std::make_unique<AutoFilterNode>();
    if (type == "autoPan")
        return std::make_unique<AutoPanNode>();
    if (type == "ringModulator")
        return std::make_unique<RingModNode>();
    if (type == "frequencyShifter")
        return std::make_unique<FrequencyShifterNode>();
    if (type == "chorus")
        return std::make_unique<ChorusNode>();
    if (type == "stereo")
        return std::make_unique<StereoExpanderNode>();
    return nullptr;
}

namespace audiorack {
double distortionShape(const Effect &e, double x)
{
    // As DistortionNode shapes each (oversampled) sample, at time 0.
    const int type = std::clamp(int(e.param(u"type"_s, 0)), 0, 10);
    const double a = std::clamp(e.param(u"drive"_s, 0) / 100, 0.0, 1.0);
    const double aPos = a * std::clamp(e.param(u"positive"_s, 0) / 100, 0.0, 1.0);
    const double aNeg = a * std::clamp(e.param(u"negative"_s, 0) / 100, 0.0, 1.0);
    const double b = std::clamp(e.param(u"param2"_s, 0) / 100, 0.0, 1.0);
    const double t = dbToGain(std::min(0.0, e.param(u"threshold"_s, 0)));
    const double floor = dbToGain(e.param(u"noiseFloor"_s, 0));
    const int repeats = std::clamp(int(e.param(u"repeats"_s, 0)), 1, 5);
    if (type == 8 && std::abs(x) < floor)
        return 0;
    for (int r = 0; r < repeats; ++r)
        x = shape(type, x, x >= 0 ? aPos : aNeg, b, t);
    return x;
}
}
