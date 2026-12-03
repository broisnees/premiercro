// Amplitude and compression: Channel Mixer, Channel Volume, Dynamics,
// Single-band Compressor and Tube-modeled Compressor.
#include "audiorack.h"

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

// Gain reduction in dB for a level, with an optional soft knee.
inline double compressDb(double levelDb, double threshold, double ratio, double knee = 0)
{
    const double over = levelDb - threshold;
    if (knee > 0 && std::abs(over) < knee / 2)
        return (1 - 1 / ratio) * (over + knee / 2) * (over + knee / 2) / (2 * knee);
    return over > 0 ? over * (1 - 1 / ratio) : 0;
}


// ---- Channel Mixer ---------------------------------------------------------------------

class ChannelMixerNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        m_ll.set(e.param(u"ll"_s, time) / 100);
        m_lr.set(e.param(u"lr"_s, time) / 100);
        m_rl.set(e.param(u"rl"_s, time) / 100);
        m_rr.set(e.param(u"rr"_s, time) / 100);
        const double k = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const double l = samples[i * 2], r = samples[i * 2 + 1];
            // Left-Right is the left channel's share of the right output.
            samples[i * 2] = float(l * m_ll.next(k) + r * m_rl.next(k));
            samples[i * 2 + 1] = float(l * m_lr.next(k) + r * m_rr.next(k));
        }
    }
    void reset() override { m_ll.reset(); m_lr.reset(); m_rl.reset(); m_rr.reset(); }

private:
    Smoothed m_ll, m_lr, m_rl, m_rr;
};

// ---- Channel Volume --------------------------------------------------------------------

class ChannelVolumeNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const bool bypass = e.param(u"bypass"_s, time) >= 0.5;
        m_left.set(bypass ? 1.0 : dbToGain(e.param(u"left"_s, time)));
        m_right.set(bypass ? 1.0 : dbToGain(e.param(u"right"_s, time)));
        const double k = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            samples[i * 2] *= float(m_left.next(k));
            samples[i * 2 + 1] *= float(m_right.next(k));
        }
    }
    void reset() override { m_left.reset(); m_right.reset(); }

private:
    Smoothed m_left, m_right;
};

// ---- Dynamics: AutoGate, Compressor, Expander, Limiter, SoftClip ------------------------

class DynamicsNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const bool gate = e.param(u"gateOn"_s, time) >= 0.5, comp = e.param(u"compOn"_s, time) >= 0.5;
        const bool expand = e.param(u"expOn"_s, time) >= 0.5, limit = e.param(u"limOn"_s, time) >= 0.5;
        const bool softClip = e.param(u"softClip"_s, time) >= 0.5;
        const double gateThreshold = e.param(u"gateThreshold"_s, time);
        const double gateAttack = coefficient(e.param(u"gateAttack"_s, time), rate);
        const double gateRelease = coefficient(e.param(u"gateRelease"_s, time), rate);
        const int hold = int(e.param(u"gateHold"_s, time) * 0.001 * rate);
        const double compThreshold = e.param(u"compThreshold"_s, time), compRatio = std::max(1.0, e.param(u"compRatio"_s, time));
        const double compAttack = coefficient(e.param(u"compAttack"_s, time), rate);
        const double compRelease = coefficient(e.param(u"compRelease"_s, time), rate);
        // Auto makes up for half the reduction at 0 dB, as a fixed gain.
        const double makeup = e.param(u"compAuto"_s, time) >= 0.5 ? -compThreshold * (1 - 1 / compRatio) / 2
                                                                  : e.param(u"compMakeup"_s, time);
        const double expThreshold = e.param(u"expThreshold"_s, time), expRatio = std::max(1.0, e.param(u"expRatio"_s, time));
        const double limCeiling = dbToGain(e.param(u"limThreshold"_s, time));
        const double limRelease = coefficient(std::max(0.1, e.param(u"limRelease"_s, time)), rate);
        const double detectAttack = coefficient(0.1, rate), detectRelease = coefficient(30, rate);
        const double expandRelease = coefficient(80, rate);
        m_makeup.set(comp ? dbToGain(makeup) : 1.0);
        const double k = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const double peak = std::max(std::abs(samples[i * 2]), std::abs(samples[i * 2 + 1]));
            const double levelDb = gainToDb(m_detector.run(peak, detectAttack, detectRelease));
            double gain = 1;
            if (gate) {
                // Opens above the threshold, holds, then closes.
                if (levelDb > gateThreshold)
                    m_holdLeft = hold;
                const double target = m_holdLeft > 0 ? 1.0 : 0.0;
                if (m_holdLeft > 0)
                    --m_holdLeft;
                m_gate = target + (m_gate - target) * (target > m_gate ? gateAttack : gateRelease);
                gain *= m_gate;
            }
            if (comp)
                gain *= dbToGain(-m_comp.run(compressDb(levelDb, compThreshold, compRatio), compAttack, compRelease));
            if (expand) {
                const double under = std::max(0.0, expThreshold - levelDb);
                gain *= dbToGain(-m_expand.run(std::min(96.0, under * (expRatio - 1)), detectAttack, expandRelease));
            }
            gain *= m_makeup.next(k);
            double l = samples[i * 2] * gain, r = samples[i * 2 + 1] * gain;
            if (limit) {
                const double peakOut = std::max(std::abs(l), std::abs(r));
                const double wanted = peakOut > limCeiling ? limCeiling / peakOut : 1.0;
                m_limit = wanted < m_limit ? wanted : wanted + (m_limit - wanted) * limRelease;
                l *= m_limit;
                r *= m_limit;
            }
            if (softClip) {
                l = std::tanh(l);
                r = std::tanh(r);
            }
            samples[i * 2] = float(l);
            samples[i * 2 + 1] = float(r);
        }
    }
    void reset() override
    {
        m_detector = {};
        m_comp = m_expand = {};
        m_gate = 1;
        m_holdLeft = 0;
        m_limit = 1;
        m_makeup.reset();
    }

private:
    Follower m_detector;
    Ballistics m_comp, m_expand;
    double m_gate = 1, m_limit = 1;
    int m_holdLeft = 0;
    Smoothed m_makeup;
};

// ---- Single-band and Tube-modeled Compressors ------------------------------------------

class CompressorNode : public AudioNode {
public:
    explicit CompressorNode(bool tube) : m_tube(tube) {}
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double threshold = e.param(u"threshold"_s, time), ratio = std::max(1.0, e.param(u"ratio"_s, time));
        const double attack = coefficient(e.param(u"attack"_s, time), rate), release = coefficient(e.param(u"release"_s, time), rate);
        m_input.set(m_tube ? dbToGain(e.param(u"input"_s, time)) : 1.0);
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const double k = std::exp(-1.0 / (0.01 * rate));
        // The tube model listens to a short RMS and bends over a 6 dB knee;
        // the single band reacts to peaks with a hard knee.
        const double rms = coefficient(5, rate), knee = m_tube ? 6 : 0;
        const double dcCut = std::exp(-2 * M_PI * 10.0 / rate);
        for (int i = 0; i < frames; ++i) {
            const double in = m_input.next(k);
            double l = samples[i * 2] * in, r = samples[i * 2 + 1] * in;
            double levelDb;
            if (m_tube) {
                m_power = (l * l + r * r) / 2 + (m_power - (l * l + r * r) / 2) * rms;
                levelDb = 10 * std::log10(std::max(m_power * 2, 1e-12)); // RMS of a sine reads as its peak
            } else {
                levelDb = gainToDb(std::max(std::abs(l), std::abs(r)));
            }
            const double gain = dbToGain(-m_ballistics.run(compressDb(levelDb, threshold, ratio, knee), attack, release));
            l *= gain;
            r *= gain;
            if (m_tube) {
                // A triode's lopsided curve: a little second harmonic, soft
                // tops, and its offset filtered out again.
                double out[2] = {l, r};
                for (int c = 0; c < 2; ++c) {
                    const double x = out[c];
                    const double y = std::tanh(x + 0.12 * x * x);
                    m_dc[c] = y + (m_dc[c] - y) * dcCut;
                    out[c] = y - m_dc[c];
                }
                l = out[0];
                r = out[1];
            }
            const double o = m_output.next(k);
            samples[i * 2] = float(l * o);
            samples[i * 2 + 1] = float(r * o);
        }
    }
    void reset() override
    {
        m_ballistics = {};
        m_power = 0;
        m_dc = {};
        m_input.reset();
        m_output.reset();
    }

private:
    bool m_tube;
    Ballistics m_ballistics;
    double m_power = 0;
    std::array<double, 2> m_dc{};
    Smoothed m_input, m_output;
};


// ---- Multiband Compressor --------------------------------------------------------------
// Three Linkwitz-Riley 4th-order crossovers split four bands that sum back
// flat: the low pair also passes the high split's all-pass and the high pair
// the low split's, so every band sees the same phase. Each band has its own
// RMS or peak detector, soft-knee gain computer and dB-domain ballistics,
// all with an optional lookahead. Then output gain and a lookahead
// brickwall limiter whose ceiling is never crossed.

class MultibandNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        static const QString keys[4][7] = {
            {u"thresh1"_s, u"gain1"_s, u"ratio1"_s, u"attack1"_s, u"release1"_s, u"solo1"_s, u"bypass1"_s},
            {u"thresh2"_s, u"gain2"_s, u"ratio2"_s, u"attack2"_s, u"release2"_s, u"solo2"_s, u"bypass2"_s},
            {u"thresh3"_s, u"gain3"_s, u"ratio3"_s, u"attack3"_s, u"release3"_s, u"solo3"_s, u"bypass3"_s},
            {u"thresh4"_s, u"gain4"_s, u"ratio4"_s, u"attack4"_s, u"release4"_s, u"solo4"_s, u"bypass4"_s}};
        if (rate != m_rate) {
            m_rate = rate;
            m_designed = {NAN, NAN, NAN};
        }
        // Crossovers in order and below Nyquist, gliding in octaves.
        double f1 = std::clamp(e.param(u"low"_s, time), 20.0, rate * 0.4);
        double f2 = std::clamp(e.param(u"mid"_s, time), f1 * 1.25, rate * 0.43);
        double f3 = std::clamp(e.param(u"high"_s, time), f2 * 1.25, rate * 0.46);
        m_cross[0].set(std::log2(f1));
        m_cross[1].set(std::log2(f2));
        m_cross[2].set(std::log2(f3));

        const double knee = std::max(0.0, e.param(u"knee"_s, time));
        const bool rms = e.param(u"detect"_s, time) < 0.5;
        const bool midSide = e.param(u"msMode"_s, time) >= 0.5;
        const int look = int(std::clamp(e.param(u"lookahead"_s, time), 0.0, 20.0) * 0.001 * rate);
        if (look != m_lookahead) {
            m_lookahead = look;
            for (auto &d : m_bandDelay)
                d.resize(size_t(look) + 1);
            for (auto &d : m_bandDelay)
                d.clear();
        }
        const double rmsCoef = coefficient(10, rate);
        bool anySolo = false;
        for (int b = 0; b < 4; ++b)
            anySolo |= e.param(keys[b][5], time) >= 0.5;
        struct Band { double threshold, ratio, attack, release; bool bypass; };
        Band band[4];
        for (int b = 0; b < 4; ++b) {
            band[b].threshold = e.param(keys[b][0], time);
            band[b].ratio = std::max(1.0, e.param(keys[b][2], time));
            band[b].attack = coefficient(e.param(keys[b][3], time), rate);
            band[b].release = coefficient(std::max(1.0, e.param(keys[b][4], time)), rate);
            band[b].bypass = e.param(keys[b][6], time) >= 0.5;
            const bool audible = !anySolo || e.param(keys[b][5], time) >= 0.5;
            m_level[b].set(audible ? 1.0 : 0.0);
            m_makeup[b].set(dbToGain(e.param(keys[b][1], time)));
        }
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const bool limit = e.param(u"limitBypass"_s, time) < 0.5;
        m_limiting = limit;
        const double ceiling = dbToGain(e.param(u"limitThresh"_s, time) + std::min(0.0, e.param(u"margin"_s, time)));
        const int limitLook = int(std::clamp(e.param(u"limitAttack"_s, time), 0.0, 20.0) * 0.001 * rate);
        m_limiter.setup(limitLook);
        const double limitRelease = coefficient(std::max(1.0, e.param(u"limitRelease"_s, time)), rate);
        const bool brickwall = e.param(u"brickwall"_s, time) >= 0.5;

        const double glide = std::exp(-1.0 / (0.01 * rate)), crossGlide = SmoothFilter::glide(32, rate);
        std::array<float, 4> worst{};
        for (int start = 0; start < frames; start += 32) {
            const int end = std::min(frames, start + 32);
            // Redesign while a crossover moves.
            for (int k = 0; k < 3; ++k) {
                const double o = m_cross[k].next(crossGlide);
                if (o != m_designed[k]) {
                    m_designed[k] = o;
                    const double hz = std::exp2(o);
                    m_split[k].design(hz, rate);
                    m_allpass[k].design(hz, rate);
                }
            }
            for (int i = start; i < end; ++i) {
                float in[2] = {samples[i * 2], samples[i * 2 + 1]};
                if (midSide) {
                    const float m = (in[0] + in[1]) * 0.5f, s = (in[0] - in[1]) * 0.5f;
                    in[0] = m;
                    in[1] = s;
                }
                float bands[4][2];
                for (int c = 0; c < 2; ++c) {
                    float low, high;
                    m_split[1].run(in[c], c, low, high);
                    low = m_allpass[2].run(low, c);   // low pair: the high split's phase
                    high = m_allpass[0].run(high, c); // high pair: the low split's phase
                    m_split[0].run(low, c, bands[0][c], bands[1][c]);
                    m_split[2].run(high, c, bands[2][c], bands[3][c]);
                }
                double out[2] = {0, 0};
                for (int b = 0; b < 4; ++b) {
                    double gain = 1;
                    if (!band[b].bypass) {
                        // Mid/Side compresses each side on its own detector.
                        double reduction;
                        if (midSide) {
                            const double rm = compressionDb(m_detMs[b][0].runDb(bands[b][0], 0, rms, rmsCoef), band[b].threshold, band[b].ratio, knee);
                            reduction = m_ballistics[b].run(rm, band[b].attack, band[b].release);
                            const double rs = compressionDb(m_detMs[b][1].runDb(bands[b][1], 0, rms, rmsCoef), band[b].threshold, band[b].ratio, knee);
                            const double sideRed = m_sideBallistics[b].run(rs, band[b].attack, band[b].release);
                            m_sideGain[b] = dbToGain(-sideRed);
                        } else {
                            const double level = m_detector[b].runDb(bands[b][0], bands[b][1], rms, rmsCoef);
                            reduction = m_ballistics[b].run(compressionDb(level, band[b].threshold, band[b].ratio, knee),
                                                            band[b].attack, band[b].release);
                        }
                        worst[b] = std::max(worst[b], float(reduction));
                        gain = dbToGain(-reduction);
                    } else {
                        m_ballistics[b].reduction = 0;
                        m_sideGain[b] = 1;
                    }
                    const double g = gain * m_makeup[b].next(glide) * m_level[b].next(glide);
                    const double gSide = (midSide && !band[b].bypass ? m_sideGain[b] : gain) * m_makeup[b].value * m_level[b].value;
                    float dl = bands[b][0], dr = bands[b][1];
                    if (m_lookahead > 0) {
                        DelayLine &d = m_bandDelay[b];
                        d.write(dl, dr);
                        dl = d.read(0, m_lookahead);
                        dr = d.read(1, m_lookahead);
                        d.advance();
                    }
                    out[0] += dl * g;
                    out[1] += dr * (midSide ? gSide : g);
                }
                if (midSide) {
                    const double m = out[0], s = out[1];
                    out[0] = m + s;
                    out[1] = m - s;
                }
                const double o = m_output.next(glide);
                float l = float(out[0] * o), r = float(out[1] * o);
                if (limit) {
                    m_limiter.run(l, r, ceiling, limitRelease);
                    if (brickwall) {
                        l = std::clamp(l, float(-ceiling), float(ceiling));
                        r = std::clamp(r, float(-ceiling), float(ceiling));
                    }
                }
                samples[i * 2] = l;
                samples[i * 2 + 1] = r;
            }
        }
        meter = worst;
    }
    void reset() override
    {
        for (auto &s : m_split) s.clear();
        for (auto &a : m_allpass) a.clear();
        for (auto &d : m_bandDelay) d.clear();
        for (int b = 0; b < 4; ++b) {
            m_detector[b] = {};
            m_detMs[b][0] = m_detMs[b][1] = {};
            m_ballistics[b] = m_sideBallistics[b] = {};
            m_sideGain[b] = 1;
            m_makeup[b].reset();
            m_level[b].reset();
        }
        for (auto &c : m_cross) c.reset();
        m_designed = {NAN, NAN, NAN};
        m_output.reset();
        m_limiter.clear();
        meter = {};
    }
    const std::array<float, 4> *bandMeter() const override { return &meter; }
    int latency() const override { return std::max(0, m_lookahead) + (m_limiting ? m_limiter.latency() : 0); }

    std::array<float, 4> meter{};

private:
    int m_rate = 0, m_lookahead = -1;
    bool m_limiting = true;
    Lr4Split m_split[3];
    Lr4AllPass m_allpass[3];
    Smoothed m_cross[3];
    std::array<double, 3> m_designed{NAN, NAN, NAN};
    Detector m_detector[4], m_detMs[4][2];
    Ballistics m_ballistics[4], m_sideBallistics[4];
    double m_sideGain[4] = {1, 1, 1, 1};
    Smoothed m_makeup[4], m_level[4], m_output;
    DelayLine m_bandDelay[4];
    LookaheadLimiter m_limiter;
};

// ---- Dynamics Processing (compressor) ---------------------------------------------------
// The shared control path (GainControl) with lookahead, auto makeup and a
// parallel mix. The meter shows the gain reduction.

class DynamicsProcessingNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        GainControl::Settings set;
        set.threshold = e.param(u"threshold"_s, time);
        set.ratio = std::max(1.0, e.param(u"ratio"_s, time));
        set.knee = std::max(0.0, e.param(u"knee"_s, time));
        set.attack = coefficient(e.param(u"attack"_s, time), rate);
        set.release = coefficient(std::max(1.0, e.param(u"release"_s, time)), rate);
        set.rms = e.param(u"detect"_s, time) < 0.5;
        set.rmsCoef = coefficient(10, rate);
        set.link = std::clamp(e.param(u"link"_s, time) / 100, 0.0, 1.0);
        set.sidechainHz = e.param(u"sidechainHp"_s, time);
        m_control.setSidechain(set.sidechainHz, rate);
        const int look = int(std::clamp(e.param(u"lookahead"_s, time), 0.0, 20.0) * 0.001 * rate);
        if (look != m_look) {
            m_look = look;
            m_delay.resize(size_t(look) + 1);
            m_delay.clear();
        }
        // Auto makeup brings a 0 dB peak back to where it was, less half.
        double makeup = e.param(u"makeup"_s, time);
        if (e.param(u"autoMakeup"_s, time) >= 0.5)
            makeup += compressionDb(0, set.threshold, set.ratio, set.knee) / 2;
        m_makeup.set(dbToGain(makeup));
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const double glide = std::exp(-1.0 / (0.01 * rate));
        float worst = 0;
        for (int i = 0; i < frames; ++i) {
            float l = samples[i * 2], r = samples[i * 2 + 1];
            double rl, rr;
            m_control.run(l, r, set, rl, rr);
            worst = std::max(worst, float(std::max(rl, rr)));
            if (m_look > 0) {
                m_delay.write(l, r);
                l = m_delay.read(0, m_look);
                r = m_delay.read(1, m_look);
                m_delay.advance();
            }
            const double mk = m_makeup.next(glide), mix = m_mix.next(glide);
            const double gl = dbToGain(-rl) * mk, gr = dbToGain(-rr) * mk;
            samples[i * 2] = float(l * (1 - mix + mix * gl));
            samples[i * 2 + 1] = float(r * (1 - mix + mix * gr));
        }
        meter = {worst, 0, 0, 0};
    }
    void reset() override
    {
        m_control.clear();
        m_delay.clear();
        m_makeup.reset();
        m_mix.reset();
        meter = {};
    }
    const std::array<float, 4> *bandMeter() const override { return &meter; }
    int latency() const override { return std::max(0, m_look); }
    std::array<float, 4> meter{};

private:
    GainControl m_control;
    DelayLine m_delay;
    int m_look = -1;
    Smoothed m_makeup, m_mix;
};

// ---- Hard Limiter ------------------------------------------------------------------------
// Premiere's Hard Limiter: Input Boost, then a lookahead brickwall at
// Maximum Amplitude that no sample crosses; Link Channels or each on its own.

class HardLimiterNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double ceiling = dbToGain(std::min(0.0, e.param(u"ceiling"_s, time)));
        m_input.set(dbToGain(e.param(u"inputBoost"_s, time)));
        const double release = coefficient(std::max(1.0, e.param(u"release"_s, time)), rate);
        const int look = int(std::clamp(e.param(u"lookahead"_s, time), 0.0, 20.0) * 0.001 * rate);
        const bool link = e.param(u"link"_s, time) >= 0.5;
        for (auto &l : m_limit)
            l.setup(look);
        const double glide = std::exp(-1.0 / (0.01 * rate));
        float worst = 0;
        for (int i = 0; i < frames; ++i) {
            const float in = float(m_input.next(glide));
            float l = samples[i * 2] * in, r = samples[i * 2 + 1] * in;
            if (link) {
                m_limit[0].run(l, r, ceiling, release);
                worst = std::max(worst, float(-gainToDb(m_limit[0].gainNow)));
            } else {
                float z0 = 0, z1 = 0;
                m_limit[0].run(l, z0, ceiling, release);
                m_limit[1].run(z1, r, ceiling, release);
                worst = std::max(worst, float(-gainToDb(std::min(m_limit[0].gainNow, m_limit[1].gainNow))));
            }
            // A last guard for rounding: the ceiling is a promise.
            samples[i * 2] = std::clamp(l, float(-ceiling), float(ceiling));
            samples[i * 2 + 1] = std::clamp(r, float(-ceiling), float(ceiling));
        }
        meter = {worst, 0, 0, 0};
    }
    void reset() override
    {
        for (auto &l : m_limit)
            l.clear();
        m_input.reset();
        meter = {};
    }
    const std::array<float, 4> *bandMeter() const override { return &meter; }
    int latency() const override { return m_limit[0].latency(); }
    std::array<float, 4> meter{};

private:
    LookaheadLimiter m_limit[2];
    Smoothed m_input;
};

// ---- Noise Gate (Audacity's) -------------------------------------------------------------
// Below the threshold the sound is turned down by Level Reduction. It opens
// over Attack (looking ahead by it, so onsets aren't clipped), stays open for
// Hold, and closes over Decay. Above "Gate frequencies above" a Linkwitz-Riley
// split keeps the lows ungated. 3 dB of hysteresis stops chatter.

class NoiseGateNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double threshold = e.param(u"threshold"_s, time);
        const double floorGain = dbToGain(std::min(0.0, e.param(u"reduction"_s, time)));
        const double attackMs = std::clamp(e.param(u"attack"_s, time), 0.0, 1000.0);
        const double attack = 1.0 / std::max(1.0, attackMs * 0.001 * rate); // linear ramp per sample
        const double decay = 1.0 / std::max(1.0, e.param(u"decay"_s, time) * 0.001 * rate);
        const int hold = int(std::max(0.0, e.param(u"hold"_s, time)) * 0.001 * rate);
        const double splitHz = e.param(u"above"_s, time) * 1000;
        const bool split = splitHz >= 20;
        const bool link = e.param(u"link"_s, time) >= 0.5;
        if (split && splitHz != m_splitHz) {
            m_splitHz = splitHz;
            m_split.design(splitHz, rate);
        }
        const int look = int(std::min(attackMs, 100.0) * 0.001 * rate);
        if (look != m_look) {
            m_look = look;
            m_delay.resize(size_t(look) + 1);
            m_delay.clear();
            m_lowDelay.resize(size_t(look) + 1);
            m_lowDelay.clear();
        }
        const double rmsCoef = coefficient(5, rate);
        for (int i = 0; i < frames; ++i) {
            float x[2] = {samples[i * 2], samples[i * 2 + 1]}, low[2] = {0, 0}, high[2] = {x[0], x[1]};
            if (split)
                for (int c = 0; c < 2; ++c)
                    m_split.run(x[c], c, low[c], high[c]);
            double open[2];
            for (int c = 0; c < 2; ++c) {
                const double level = m_det[c].runDb(high[c], high[c], true, rmsCoef);
                m_level[c] = level;
            }
            for (int c = 0; c < 2; ++c) {
                const double level = link ? std::max(m_level[0], m_level[1]) : m_level[c];
                // Hysteresis: open above the threshold, close 3 dB under it.
                if (level >= threshold)
                    m_holdLeft[c] = hold, m_open[c] = true;
                else if (level < threshold - 3 && m_holdLeft[c] <= 0)
                    m_open[c] = false;
                if (m_holdLeft[c] > 0)
                    --m_holdLeft[c];
                m_gain[c] = m_open[c] ? std::min(1.0, m_gain[c] + attack) : std::max(0.0, m_gain[c] - decay);
                open[c] = floorGain + (1 - floorGain) * m_gain[c];
            }
            float dh[2] = {high[0], high[1]}, dlow[2] = {low[0], low[1]};
            if (m_look > 0) {
                m_delay.write(high[0], high[1]);
                dh[0] = m_delay.read(0, m_look);
                dh[1] = m_delay.read(1, m_look);
                m_delay.advance();
                if (split) {
                    m_lowDelay.write(low[0], low[1]);
                    dlow[0] = m_lowDelay.read(0, m_look);
                    dlow[1] = m_lowDelay.read(1, m_look);
                    m_lowDelay.advance();
                }
            }
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = float(dh[c] * open[c] + (split ? dlow[c] : 0.0f));
        }
    }
    void reset() override
    {
        m_split.clear();
        m_delay.clear();
        m_lowDelay.clear();
        m_det[0] = m_det[1] = {};
        m_gain[0] = m_gain[1] = 0;
        m_open[0] = m_open[1] = false;
        m_holdLeft[0] = m_holdLeft[1] = 0;
    }
    int latency() const override { return std::max(0, m_look); }

private:
    Lr4Split m_split;
    double m_splitHz = -1;
    DelayLine m_delay, m_lowDelay;
    int m_look = -1;
    Detector m_det[2];
    double m_level[2] = {-120, -120}, m_gain[2] = {0, 0};
    bool m_open[2] = {false, false};
    int m_holdLeft[2] = {0, 0};
};
}

std::unique_ptr<AudioNode> makeDynamicsNode(const QString &type)
{
    if (type == "channelMixer")
        return std::make_unique<ChannelMixerNode>();
    if (type == "channelVolume")
        return std::make_unique<ChannelVolumeNode>();
    if (type == "dynamics")
        return std::make_unique<DynamicsNode>();
    if (type == "singleBand")
        return std::make_unique<CompressorNode>(false);
    if (type == "tubeCompressor")
        return std::make_unique<CompressorNode>(true);
    if (type == "multiband")
        return std::make_unique<MultibandNode>();
    if (type == "compressor")
        return std::make_unique<DynamicsProcessingNode>();
    if (type == "limiter")
        return std::make_unique<HardLimiterNode>();
    if (type == "noiseGate")
        return std::make_unique<NoiseGateNode>();
    return nullptr;
}
