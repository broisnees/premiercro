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
        if (softClip && !m_softClip)
            m_os.clear();
        m_softClip = softClip;
        const double gateThreshold = e.param(u"gateThreshold"_s, time);
        const double gateAttack = coefficient(e.param(u"gateAttack"_s, time), rate);
        const double gateRelease = coefficient(e.param(u"gateRelease"_s, time), rate);
        const int hold = int(e.param(u"gateHold"_s, time) * 0.001 * rate);
        // Range: how far a closed gate turns down (-96 dB: silence, as Premiere's AutoGate).
        const double gateRange = std::clamp(e.param(u"gateRange"_s, time), -96.0, 0.0);
        const double gateFloor = gateRange <= -96 ? 0.0 : dbToGain(gateRange);
        const double compThreshold = e.param(u"compThreshold"_s, time), compRatio = std::max(1.0, e.param(u"compRatio"_s, time));
        const double compAttack = coefficient(e.param(u"compAttack"_s, time), rate);
        const double compRelease = coefficient(e.param(u"compRelease"_s, time), rate);
        // Auto makes up for half the reduction at 0 dB, as a fixed gain.
        const double makeup = e.param(u"compAuto"_s, time) >= 0.5 ? -compThreshold * (1 - 1 / compRatio) / 2
                                                                  : e.param(u"compMakeup"_s, time);
        const double expThreshold = e.param(u"expThreshold"_s, time), expRatio = std::max(1.0, e.param(u"expRatio"_s, time));
        const double expKnee = std::clamp(e.param(u"expKnee"_s, time), 0.0, 24.0);
        const double expRange = std::clamp(e.param(u"expRange"_s, time), 0.0, 96.0);
        const int limLook = limit ? int(std::clamp(e.param(u"limLookahead"_s, time), 0.0, 10.0) * 0.001 * rate) : 0;
        if (limLook > 0)
            m_lookahead.setup(limLook);
        m_lookLatency = limLook > 0 ? m_lookahead.latency() : 0;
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
                // Opens above the threshold, holds, then closes; once open
                // it stays so down to 4 dB under (hysteresis: no chatter
                // on a level that hovers at the threshold).
                if (levelDb > gateThreshold || (m_holdLeft > 0 && levelDb > gateThreshold - 4))
                    m_holdLeft = hold;
                const double target = m_holdLeft > 0 ? 1.0 : 0.0;
                if (m_holdLeft > 0)
                    --m_holdLeft;
                m_gate = target + (m_gate - target) * (target > m_gate ? gateAttack : gateRelease);
                gain *= gateFloor + (1 - gateFloor) * m_gate;
            }
            if (comp)
                gain *= dbToGain(-m_comp.run(compressDb(levelDb, compThreshold, compRatio), compAttack, compRelease));
            if (expand)
                gain *= dbToGain(-m_expand.run(expansionDb(levelDb, expThreshold, expRatio, expKnee, expRange), detectAttack, expandRelease));
            gain *= m_makeup.next(k);
            double l = samples[i * 2] * gain, r = samples[i * 2 + 1] * gain;
            if (limit && limLook > 0) {
                // Looking ahead: down before the peak, never past the threshold.
                float fl = float(l), fr = float(r);
                m_lookahead.run(fl, fr, limCeiling, limRelease);
                l = std::clamp(double(fl), -limCeiling, limCeiling);
                r = std::clamp(double(fr), -limCeiling, limCeiling);
            } else if (limit) {
                const double peakOut = std::max(std::abs(l), std::abs(r));
                const double wanted = peakOut > limCeiling ? limCeiling / peakOut : 1.0;
                m_limit = wanted < m_limit ? wanted : wanted + (m_limit - wanted) * limRelease;
                l *= m_limit;
                r *= m_limit;
            }
            if (softClip) {
                // At 4x, so the curve's harmonics above Nyquist are filtered
                // out rather than folded back.
                float up[4];
                double out[2] = {l, r};
                for (int c = 0; c < 2; ++c) {
                    m_os.up(c, float(out[c]), up);
                    for (float &v : up)
                        v = std::tanh(v);
                    out[c] = m_os.down(c, up);
                }
                l = out[0];
                r = out[1];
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
        m_lookahead.clear();
        m_makeup.reset();
        m_os.clear();
    }
    int latency() const override { return m_lookLatency + (m_softClip ? m_os.latency() : 0); }
    DynamicsNode() { m_os.setup(4, Oversampler::kHighQuality); }

private:
    Oversampler m_os;
    bool m_softClip = false;
    LookaheadLimiter m_lookahead;
    int m_lookLatency = 0;
    Follower m_detector;
    Ballistics m_comp, m_expand;
    double m_gate = 1, m_limit = 1;
    int m_holdLeft = 0;
    Smoothed m_makeup;
};

// ---- Loudness Maximizer ----------------------------------------------------------------
// Pushes the sound up by -Threshold and holds it under the Output Ceiling:
// first a soft clipper (at 4x, its knee 3 dB over the ceiling) shaves the
// fastest transients, as much as Soft Clip asks, so the limiter after it
// needn't pump on them; then a lookahead limiter (its gain ramped down over
// the lookahead, held, and released) makes sure nothing passes the ceiling.

class LoudnessMaximizerNode : public AudioNode {
public:
    LoudnessMaximizerNode() { m_os.setup(4, Oversampler::kHighQuality); }
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double ceilingDb = std::min(0.0, e.param(u"ceiling"_s, time)), ceiling = dbToGain(ceilingDb);
        m_drive.set(dbToGain(-std::min(0.0, e.param(u"threshold"_s, time))));
        const double clipMix = std::clamp(e.param(u"clip"_s, time) / 100, 0.0, 1.0);
        const double knee = ceiling * dbToGain(3);
        const double release = coefficient(std::max(1.0, e.param(u"release"_s, time)), rate);
        const int look = std::max(1, int(std::clamp(e.param(u"lookahead"_s, time), 0.5, 20.0) * 0.001 * rate));
        m_limit.setup(look, look / 2);
        const double glide = std::exp(-1.0 / (0.01 * rate));
        float worst = 0, up[4];
        for (int i = 0; i < frames; ++i) {
            const double drive = m_drive.next(glide);
            float out[2];
            for (int c = 0; c < 2; ++c) {
                m_os.up(c, float(samples[i * 2 + c] * drive), up);
                if (clipMix > 0)
                    for (float &v : up)
                        v = float(v + (knee * std::tanh(v / knee) - v) * clipMix);
                out[c] = m_os.down(c, up);
            }
            m_limit.run(out[0], out[1], ceiling, release);
            worst = std::max(worst, float(-gainToDb(m_limit.gainNow)));
            samples[i * 2] = std::clamp(out[0], float(-ceiling), float(ceiling));
            samples[i * 2 + 1] = std::clamp(out[1], float(-ceiling), float(ceiling));
        }
        meter = {worst, 0, 0, 0};
    }
    void reset() override
    {
        m_os.clear();
        m_limit.clear();
        m_drive.reset();
    }
    int latency() const override { return m_os.latency() + m_limit.latency(); }
    const std::array<float, 4> *bandMeter() const override { return &meter; }
    std::array<float, 4> meter{};

private:
    Oversampler m_os;
    LookaheadLimiter m_limit;
    Smoothed m_drive;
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
        // the single band reacts to peaks with a hard knee unless told to
        // listen to RMS or given a knee.
        const bool useRms = m_tube || e.param(u"detector"_s, time) >= 0.5;
        const double rms = coefficient(5, rate), knee = m_tube ? 6 : std::clamp(e.param(u"knee"_s, time), 0.0, 24.0);
        for (auto &dc : m_dc)
            dc.setup(10, rate);
        if (m_tube)
            m_os.setup(4, Oversampler::kHighQuality);
        for (int i = 0; i < frames; ++i) {
            const double in = m_input.next(k);
            double l = samples[i * 2] * in, r = samples[i * 2 + 1] * in;
            double levelDb;
            if (useRms) {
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
                // tops, and its offset filtered out again; run at 4x so the
                // tops' harmonics don't fold back down as aliasing.
                double out[2] = {l, r};
                for (int c = 0; c < 2; ++c) {
                    float up[4];
                    m_os.up(c, float(out[c]), up);
                    for (float &x : up)
                        x = float(std::tanh(double(x) + 0.12 * double(x) * x));
                    out[c] = m_dc[c].run(m_os.down(c, up));
                }
                l = out[0];
                r = out[1];
            }
            const double o = m_output.next(k);
            samples[i * 2] = float(l * o);
            samples[i * 2 + 1] = float(r * o);
        }
    }
    int latency() const override { return m_tube ? Oversampler::latencyFor(4, Oversampler::kHighQuality) : 0; }
    void reset() override
    {
        m_ballistics = {};
        m_power = 0;
        m_os.clear();
        for (auto &dc : m_dc)
            dc.clear();
        m_input.reset();
        m_output.reset();
    }

private:
    bool m_tube;
    Ballistics m_ballistics;
    double m_power = 0;
    std::array<DcBlocker, 2> m_dc{};
    Oversampler m_os;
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
        static const QString keys[4][8] = {
            {u"thresh1"_s, u"gain1"_s, u"ratio1"_s, u"attack1"_s, u"release1"_s, u"solo1"_s, u"bypass1"_s, u"link1"_s},
            {u"thresh2"_s, u"gain2"_s, u"ratio2"_s, u"attack2"_s, u"release2"_s, u"solo2"_s, u"bypass2"_s, u"link2"_s},
            {u"thresh3"_s, u"gain3"_s, u"ratio3"_s, u"attack3"_s, u"release3"_s, u"solo3"_s, u"bypass3"_s, u"link3"_s},
            {u"thresh4"_s, u"gain4"_s, u"ratio4"_s, u"attack4"_s, u"release4"_s, u"solo4"_s, u"bypass4"_s, u"link4"_s}};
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
        // Ratio runs from 0.5:1 (upward expansion: above the threshold
        // the band grows, at most 12 dB) through 1:1 to 100:1 (a limit).
        struct Band { double threshold, ratio, attack, release, link; bool bypass; };
        Band band[4];
        const bool autoMakeup = e.param(u"autoMakeup"_s, time) >= 0.5;
        for (int b = 0; b < 4; ++b) {
            band[b].threshold = e.param(keys[b][0], time);
            band[b].ratio = std::clamp(e.param(keys[b][2], time), 0.5, 100.0);
            band[b].attack = coefficient(e.param(keys[b][3], time), rate);
            band[b].release = coefficient(std::max(1.0, e.param(keys[b][4], time)), rate);
            band[b].bypass = e.param(keys[b][6], time) >= 0.5;
            band[b].link = std::clamp(e.param(keys[b][7], time) / 100, 0.0, 1.0);
            const bool audible = !anySolo || e.param(keys[b][5], time) >= 0.5;
            m_level[b].set(audible ? 1.0 : 0.0);
            // Auto makeup per band: half of what a 0 dBFS band would lose.
            const double makeup = autoMakeup && !band[b].bypass ? std::max(0.0, bandReductionDb(0, band[b].threshold, band[b].ratio, knee)) / 2 : 0.0;
            m_makeup[b].set(dbToGain(e.param(keys[b][1], time) + makeup));
        }
        // A key from another track drives the detectors (each band hears
        // the key's same band), for ducking one band under another sound.
        const bool keyed = audiorack::sidechainOf(e) > 0;
        const bool truePeak = e.param(u"truePeak"_s, time) >= 0.5;
        if (truePeak != m_truePeak) {
            m_truePeak = truePeak;
            m_peakUp.setup(4);
            m_peakUp.clear();
            m_peakDelay.resize(kPeakDelay + 2);
            m_peakDelay.clear();
            m_peakBefore = 0;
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
                    m_keySplit[k].design(hz, rate);
                    m_keyAllpass[k].design(hz, rate);
                }
            }
            for (int i = start; i < end; ++i) {
                float in[2] = {samples[i * 2], samples[i * 2 + 1]};
                if (midSide) {
                    const float m = (in[0] + in[1]) * 0.5f, s = (in[0] - in[1]) * 0.5f;
                    in[0] = m;
                    in[1] = s;
                }
                float bands[4][2], keyBands[4][2];
                for (int c = 0; c < 2; ++c) {
                    float low, high;
                    m_split[1].run(in[c], c, low, high);
                    low = m_allpass[2].run(low, c);   // low pair: the high split's phase
                    high = m_allpass[0].run(high, c); // high pair: the low split's phase
                    m_split[0].run(low, c, bands[0][c], bands[1][c]);
                    m_split[2].run(high, c, bands[2][c], bands[3][c]);
                    if (keyed) {
                        const float k = sidechain ? sidechain[i * 2 + c] : 0.0f;
                        m_keySplit[1].run(k, c, low, high);
                        low = m_keyAllpass[2].run(low, c);
                        high = m_keyAllpass[0].run(high, c);
                        m_keySplit[0].run(low, c, keyBands[0][c], keyBands[1][c]);
                        m_keySplit[2].run(high, c, keyBands[2][c], keyBands[3][c]);
                    }
                }
                const float (&heard)[4][2] = keyed ? keyBands : bands;
                double out[2] = {0, 0};
                for (int b = 0; b < 4; ++b) {
                    double gain = 1;
                    if (!band[b].bypass) {
                        // Each side (left/right, or mid/side) on its own
                        // detector; Link pulls the two toward the louder
                        // (100 %: both on the louder, the image held still).
                        const double d0 = m_detMs[b][0].runDb(heard[b][0], 0, rms, rmsCoef), d1 = m_detMs[b][1].runDb(heard[b][1], 0, rms, rmsCoef);
                        const double link = midSide ? 0.0 : band[b].link, loud = std::max(d0, d1);
                        const double r0 = bandReductionDb(d0 + (loud - d0) * link, band[b].threshold, band[b].ratio, knee);
                        const double r1 = bandReductionDb(d1 + (loud - d1) * link, band[b].threshold, band[b].ratio, knee);
                        const double reduction = m_ballistics[b].run(r0, band[b].attack, band[b].release);
                        const double other = m_sideBallistics[b].run(r1, band[b].attack, band[b].release);
                        m_sideGain[b] = dbToGain(-other);
                        worst[b] = std::max({worst[b], float(reduction), float(other)});
                        gain = dbToGain(-reduction);
                    } else {
                        m_ballistics[b].reduction = 0;
                        m_sideBallistics[b].reduction = 0;
                        m_sideGain[b] = 1;
                    }
                    const double g = gain * m_makeup[b].next(glide) * m_level[b].next(glide);
                    const double gSide = (!band[b].bypass ? m_sideGain[b] : gain) * m_makeup[b].value * m_level[b].value;
                    float dl = bands[b][0], dr = bands[b][1];
                    if (m_lookahead > 0) {
                        DelayLine &d = m_bandDelay[b];
                        d.write(dl, dr);
                        dl = d.read(0, m_lookahead);
                        dr = d.read(1, m_lookahead);
                        d.advance();
                    }
                    out[0] += dl * g;
                    out[1] += dr * gSide;
                }
                if (midSide) {
                    const double m = out[0], s = out[1];
                    out[0] = m + s;
                    out[1] = m - s;
                }
                const double o = m_output.next(glide);
                float l = float(out[0] * o), r = float(out[1] * o);
                if (limit && truePeak) {
                    // True peak: the peak between samples, from a 4x
                    // oversampled copy; the sound waits the copy's delay
                    // so the two line up (and the sample either side counts).
                    float up[4];
                    double peak = 0;
                    for (int c = 0; c < 2; ++c) {
                        m_peakUp.up(c, c == 0 ? l : r, up);
                        for (float v : up)
                            peak = std::max(peak, double(std::abs(v)));
                    }
                    m_peakDelay.write(l, r);
                    l = m_peakDelay.read(0, kPeakDelay);
                    r = m_peakDelay.read(1, kPeakDelay);
                    m_peakDelay.advance();
                    const double both = std::max({peak, m_peakBefore, double(std::abs(l)), double(std::abs(r))});
                    m_peakBefore = peak;
                    m_limiter.runPeak(l, r, both, ceiling, limitRelease);
                    if (brickwall) {
                        l = std::clamp(l, float(-ceiling), float(ceiling));
                        r = std::clamp(r, float(-ceiling), float(ceiling));
                    }
                } else if (limit) {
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
        for (auto &s : m_keySplit) s.clear();
        for (auto &a : m_keyAllpass) a.clear();
        for (auto &d : m_bandDelay) d.clear();
        m_peakUp.clear();
        m_peakDelay.clear();
        m_peakBefore = 0;
        for (int b = 0; b < 4; ++b) {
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
    int latency() const override { return std::max(0, m_lookahead) + (m_limiting ? m_limiter.latency() + (m_truePeak ? kPeakDelay : 0) : 0); }
    static constexpr int kPeakDelay = 8; // the 4x upsampler's delay, in samples

    std::array<float, 4> meter{};

private:
    // Gain change in dB (positive turns down): compression for ratios of
    // 1 and up; under 1 an upward expansion, at most 12 dB of lift.
    static double bandReductionDb(double levelDb, double threshold, double ratio, double knee)
    {
        if (ratio >= 1)
            return compressionDb(levelDb, threshold, ratio, knee);
        const double over = compressionDb(levelDb, threshold, 1000, knee); // the soft-kneed overshoot
        return std::max(-12.0, (1 - 1 / ratio) * over);
    }

    int m_rate = 0, m_lookahead = -1;
    bool m_limiting = true, m_truePeak = false;
    Oversampler m_peakUp;
    DelayLine m_peakDelay;
    double m_peakBefore = 0;
    Lr4Split m_split[3], m_keySplit[3];
    Lr4AllPass m_allpass[3], m_keyAllpass[3];
    Smoothed m_cross[3];
    std::array<double, 3> m_designed{NAN, NAN, NAN};
    Detector m_detMs[4][2];
    Ballistics m_ballistics[4], m_sideBallistics[4];
    double m_sideGain[4] = {1, 1, 1, 1};
    Smoothed m_makeup[4], m_level[4], m_output;
    DelayLine m_bandDelay[4];
    LookaheadLimiter m_limiter;
};

// ---- Dynamics Processing (compressor) ---------------------------------------------------
// The shared control path (GainControl) with lookahead, auto makeup and a
// parallel mix. The meter shows the gain reduction. With a drawn transfer
// curve (the "curve" text: points of input and output dB, straight or
// spline segments between them, as Premiere's Dynamics tab draws) the curve
// sets the static gain instead of Threshold, Ratio and Knee: each segment
// flatter than 1:1 compresses, steeper expands. The Settings tab's level
// detector (input gain, attack, release, Peak or RMS, a band of the
// sidechain) feeds it; the gain processor (Attack, Release) smooths the
// gain it asks for.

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
        set.autoRelease = e.param(u"autoRelease"_s, time) >= 0.5;
        if (set.autoRelease) {
            // Release becomes the fast stage's (at most 100 ms); the slow
            // stage builds over 400 ms and lets go over 1.5 s.
            set.release = coefficient(std::clamp(e.param(u"release"_s, time), 1.0, 100.0), rate);
            set.slowAttack = coefficient(400, rate);
            set.slowRelease = coefficient(1500, rate);
        }
        set.sidechainHz = e.param(u"sidechainHp"_s, time);
        m_control.setSidechain(set.sidechainHz, rate);
        set.sidechainLpHz = e.param(u"sidechainLp"_s, time);
        m_control.setSidechainLowPass(set.sidechainLpHz, rate);
        set.inputGain = dbToGain(e.param(u"inputGain"_s, time));
        set.rmsCoef = coefficient(std::max(1.0, e.param(u"detRelease"_s, time)), rate);
        const double detAttack = e.param(u"detAttack"_s, time);
        set.detAttack = detAttack > 0 ? coefficient(detAttack, rate) : -1;
        const bool spline = e.param(u"spline"_s, time) >= 0.5;
        const QString curveText = e.strings.value(u"curve"_s).toString();
        if (curveText != m_curveText || spline != m_curve.spline) {
            m_curveText = curveText;
            audiorack::parseCurve(curveText, spline, m_curve);
        }
        set.curve = m_curve.empty() ? nullptr : &m_curve;
        const bool keyed = audiorack::sidechainOf(e) > 0;
        const int look = int(std::clamp(e.param(u"lookahead"_s, time), 0.0, 20.0) * 0.001 * rate);
        if (look != m_look) {
            m_look = look;
            m_delay.resize(size_t(look) + 1);
            m_delay.clear();
        }
        // Auto makeup brings a 0 dB peak back to where it was, less half.
        double makeup = e.param(u"makeup"_s, time);
        if (e.param(u"autoMakeup"_s, time) >= 0.5)
            makeup += set.curve ? std::max(0.0, -m_curve.outDb(0)) / 2 : compressionDb(0, set.threshold, set.ratio, set.knee) / 2;
        m_makeup.set(dbToGain(makeup));
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const double glide = std::exp(-1.0 / (0.01 * rate));
        float worst = 0;
        for (int i = 0; i < frames; ++i) {
            float l = samples[i * 2], r = samples[i * 2 + 1];
            double rl, rr;
            if (keyed) // another track's sound drives it (ducking)
                m_control.run(sidechain ? sidechain[i * 2] : 0.0f, sidechain ? sidechain[i * 2 + 1] : 0.0f, set, rl, rr);
            else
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
    TransferCurve m_curve;
    QString m_curveText;
};

// ---- Expander -------------------------------------------------------------------------
// Downward expansion: under Threshold the level falls Ratio times faster
// (2:1 turns 10 dB under into 20 dB under), bending over a soft Knee, at
// most Range dB. Gentler than a gate for room tone and bleed between
// lines. Opens on Attack, closes on Release.

class ExpanderNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        GainControl::Settings set;
        set.mode = 1;
        set.threshold = e.param(u"threshold"_s, time);
        set.ratio = std::max(1.0, e.param(u"ratio"_s, time));
        set.knee = std::clamp(e.param(u"knee"_s, time), 0.0, 24.0);
        set.range = std::clamp(e.param(u"range"_s, time), 0.0, 96.0);
        set.attack = coefficient(std::max(0.0, e.param(u"attack"_s, time)), rate);
        set.release = coefficient(std::max(1.0, e.param(u"release"_s, time)), rate);
        set.rms = e.param(u"detect"_s, time) < 0.5;
        set.rmsCoef = coefficient(10, rate);
        set.link = 1;
        float worst = 0;
        for (int i = 0; i < frames; ++i) {
            double rl, rr;
            m_control.run(samples[i * 2], samples[i * 2 + 1], set, rl, rr);
            worst = std::max(worst, float(rl));
            samples[i * 2] = float(samples[i * 2] * dbToGain(-rl));
            samples[i * 2 + 1] = float(samples[i * 2 + 1] * dbToGain(-rr));
        }
        meter = {worst, 0, 0, 0};
    }
    void reset() override
    {
        m_control.clear();
        meter = {};
    }
    const std::array<float, 4> *bandMeter() const override { return &meter; }
    std::array<float, 4> meter{};

private:
    GainControl m_control;
};

// ---- Hard Limiter ------------------------------------------------------------------------
// Premiere's Hard Limiter: Input Boost, then a lookahead brickwall at
// Maximum Amplitude that no sample crosses; Link Channels or each on its own.

class HardLimiterNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double ceilingDb = std::min(0.0, e.param(u"ceiling"_s, time)), ceiling = dbToGain(ceilingDb);
        m_input.set(dbToGain(e.param(u"inputBoost"_s, time)));
        const double release = coefficient(std::max(1.0, e.param(u"release"_s, time)), rate);
        const int look = int(std::clamp(e.param(u"lookahead"_s, time), 0.0, 20.0) * 0.001 * rate);
        const int hold = int(std::clamp(e.param(u"hold"_s, time), 0.0, 50.0) * 0.001 * rate);
        const double knee = std::clamp(e.param(u"knee"_s, time), 0.0, 10.0);
        // Apply Makeup Gain (Audacity): what the ceiling took, given back,
        // so the limited sound peaks at 0 dB.
        const double makeup = e.param(u"makeup"_s, time) >= 0.5 ? dbToGain(-ceilingDb) : 1.0;
        const bool link = e.param(u"link"_s, time) >= 0.5;
        for (auto &l : m_limit)
            l.setup(look, hold);
        const double glide = std::exp(-1.0 / (0.01 * rate));
        float worst = 0;
        for (int i = 0; i < frames; ++i) {
            const float in = float(m_input.next(glide));
            float l = samples[i * 2] * in, r = samples[i * 2 + 1] * in;
            if (link) {
                m_limit[0].run(l, r, ceiling, release, knee);
                worst = std::max(worst, float(-gainToDb(m_limit[0].gainNow)));
            } else {
                float z0 = 0, z1 = 0;
                m_limit[0].run(l, z0, ceiling, release, knee);
                m_limit[1].run(z1, r, ceiling, release, knee);
                worst = std::max(worst, float(-gainToDb(std::min(m_limit[0].gainNow, m_limit[1].gainNow))));
            }
            // A last guard for rounding: the ceiling is a promise.
            samples[i * 2] = float(std::clamp(l, float(-ceiling), float(ceiling)) * makeup);
            samples[i * 2 + 1] = float(std::clamp(r, float(-ceiling), float(ceiling)) * makeup);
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

// ---- DeEsser -----------------------------------------------------------------------------
// A Linkwitz-Riley split at the center frequency; the esses band's RMS over
// the threshold turns down the band (Split Band) or everything (Wideband),
// at most Max Reduction. Output Sibilance Only lets you hear what it hears.

class DeEsserNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double hz = std::clamp(e.param(u"frequency"_s, time), 1000.0, rate * 0.45);
        if (hz != m_hz || rate != m_rate) {
            m_hz = hz;
            m_rate = rate;
            m_split.design(hz, rate);
        }
        const double threshold = e.param(u"threshold"_s, time), most = std::max(0.0, e.param(u"reduction"_s, time));
        const bool wide = e.param(u"mode"_s, time) >= 0.5, listen = e.param(u"listen"_s, time) >= 0.5;
        const double attack = coefficient(0.5, rate), release = coefficient(60, rate), rms = coefficient(2, rate);
        float worst = 0;
        for (int i = 0; i < frames; ++i) {
            float low[2], high[2];
            for (int c = 0; c < 2; ++c)
                m_split.run(samples[i * 2 + c], c, low[c], high[c]);
            const double level = m_detector.runDb(high[0], high[1], true, rms);
            const double reduction = m_ball.run(std::clamp(level - threshold, 0.0, most), attack, release);
            worst = std::max(worst, float(reduction));
            const float g = float(dbToGain(-reduction));
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = listen ? high[c] : wide ? (low[c] + high[c]) * g : low[c] + high[c] * g;
        }
        meter = {worst, 0, 0, 0};
    }
    void reset() override
    {
        m_split.clear();
        m_detector = {};
        m_ball = {};
        meter = {};
    }
    const std::array<float, 4> *bandMeter() const override { return &meter; }
    std::array<float, 4> meter{};

private:
    Lr4Split m_split;
    double m_hz = -1;
    int m_rate = 0;
    Detector m_detector;
    Ballistics m_ball;
};

// ---- Upward Compressor ----------------------------------------------------------------------
// Lifts what is quieter than the threshold toward it (by the ratio, at most
// Max Gain), but leaves anything under the noise floor alone.

class UpwardCompressorNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        GainControl::Settings set;
        set.mode = 2;
        set.threshold = e.param(u"threshold"_s, time);
        set.ratio = std::max(1.0, e.param(u"ratio"_s, time));
        set.knee = 6;
        set.range = std::max(0.0, e.param(u"maxGain"_s, time));
        set.floor = e.param(u"floor"_s, time);
        set.attack = coefficient(e.param(u"attack"_s, time), rate);
        set.release = coefficient(std::max(1.0, e.param(u"release"_s, time)), rate);
        set.rmsCoef = coefficient(10, rate);
        for (int i = 0; i < frames; ++i) {
            double rl, rr;
            m_control.run(samples[i * 2], samples[i * 2 + 1], set, rl, rr);
            samples[i * 2] *= float(dbToGain(-rl));
            samples[i * 2 + 1] *= float(dbToGain(-rr));
        }
    }
    void reset() override { m_control.clear(); }

private:
    GainControl m_control;
};

// ---- Transient Shaper -------------------------------------------------------------------------
// Two envelope pairs: a fast-attack one running ahead of a slow-attack one
// marks attacks; a slow-release one lingering over a fast-release one marks
// sustain. Each difference (up to 12 dB) scales its own gain.

class TransientShaperNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double attackDb = e.param(u"attack"_s, time), sustainDb = e.param(u"sustain"_s, time);
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const double fastA = coefficient(1, rate), slowA = coefficient(30, rate), rel = coefficient(150, rate);
        const double fastR = coefficient(30, rate), slowR = coefficient(400, rate), instant = coefficient(1, rate);
        const double glide = std::exp(-1.0 / (0.01 * rate)), smooth = coefficient(2, rate), window = coefficient(3, rate);
        for (int i = 0; i < frames; ++i) {
            // A 3 ms RMS, so a steady tone's own ripple isn't a transient.
            const double p = std::max(samples[i * 2] * samples[i * 2], samples[i * 2 + 1] * samples[i * 2 + 1]);
            m_power = p + (m_power - p) * window;
            const double x = std::sqrt(m_power);
            const double a1 = gainToDb(m_fastAttack.run(x, fastA, rel)), a2 = gainToDb(m_slowAttack.run(x, slowA, rel));
            const double s1 = gainToDb(m_slowRelease.run(x, instant, slowR)), s2 = gainToDb(m_fastRelease.run(x, instant, fastR));
            const double attackAmount = std::clamp((a1 - a2) / 12, 0.0, 1.0), sustainAmount = std::clamp((s1 - s2) / 12, 0.0, 1.0);
            const double targetDb = attackDb * attackAmount + sustainDb * sustainAmount;
            m_gainDb = targetDb + (m_gainDb - targetDb) * smooth;
            const float g = float(dbToGain(m_gainDb) * m_output.next(glide));
            samples[i * 2] *= g;
            samples[i * 2 + 1] *= g;
        }
    }
    void reset() override
    {
        m_fastAttack = m_slowAttack = m_slowRelease = m_fastRelease = {};
        m_gainDb = 0;
        m_power = 0;
        m_output.reset();
    }

private:
    Follower m_fastAttack, m_slowAttack, m_slowRelease, m_fastRelease;
    double m_gainDb = 0, m_power = 0;
    Smoothed m_output;
};

// ---- Leveler (automatic gain, a vocal rider) --------------------------------------------------
// Rides the gain so the RMS over the last 400 ms sits at the target, no
// more than Max Boost up or Max Cut down, moving at Speed. Under the gate
// level (pauses, breaths) the gain holds still instead of pumping up.

class LevelerNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double target = e.param(u"target"_s, time);
        const double boost = std::max(0.0, e.param(u"maxBoost"_s, time)), cut = std::max(0.0, e.param(u"maxCut"_s, time));
        const double gate = e.param(u"gate"_s, time);
        const double speed = coefficient(std::max(10.0, e.param(u"speed"_s, time)), rate);
        const double window = coefficient(400, rate);
        for (int i = 0; i < frames; ++i) {
            const double l = samples[i * 2], r = samples[i * 2 + 1];
            m_power = (l * l + r * r) / 2 + (m_power - (l * l + r * r) / 2) * window;
            const double level = 10 * std::log10(std::max(m_power * 2, 1e-24));
            if (level > gate) {
                const double want = std::clamp(target - level, -cut, boost);
                m_gainDb = want + (m_gainDb - want) * speed;
            }
            const float g = float(dbToGain(m_gainDb));
            samples[i * 2] *= g;
            samples[i * 2 + 1] *= g;
        }
        meter = {float(-m_gainDb), 0, 0, 0};
    }
    void reset() override
    {
        m_power = 0;
        m_gainDb = 0;
        meter = {};
    }
    const std::array<float, 4> *bandMeter() const override { return &meter; }
    std::array<float, 4> meter{};

private:
    double m_power = 0, m_gainDb = 0;
};

// ---- Clipper ------------------------------------------------------------------------------------
// Clips at the ceiling, hard or with a soft (cubic) shoulder, oversampled
// so the clipped edges don't fold back as aliasing.

class ClipperNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        static const int factors[3] = {1, 2, 4};
        m_os.setup(factors[std::clamp(int(e.param(u"oversample"_s, time)), 0, 2)], Oversampler::kHighQuality);
        m_input.set(dbToGain(e.param(u"input"_s, time)));
        const float ceiling = float(dbToGain(std::min(0.0, e.param(u"ceiling"_s, time))));
        const bool soft = e.param(u"mode"_s, time) >= 0.5;
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const double glide = std::exp(-1.0 / (0.01 * rate));
        float up[4];
        for (int i = 0; i < frames; ++i) {
            const float in = float(m_input.next(glide)), out = float(m_output.next(glide));
            for (int c = 0; c < 2; ++c) {
                m_os.up(c, samples[i * 2 + c] * in, up);
                for (int k = 0; k < m_os.factor(); ++k) {
                    float x = up[k] / ceiling;
                    if (soft) // cubic: smooth up to 1.5x, flat after
                        x = std::abs(x) >= 1.5f ? std::copysign(1.0f, x) : x - (4.0f / 27.0f) * x * x * x;
                    else
                        x = std::clamp(x, -1.0f, 1.0f);
                    up[k] = x * ceiling;
                }
                samples[i * 2 + c] = m_os.down(c, up) * out;
            }
        }
    }
    void reset() override
    {
        m_os.clear();
        m_input.reset();
        m_output.reset();
    }
    int latency() const override { return m_os.latency(); }

private:
    Oversampler m_os;
    Smoothed m_input, m_output;
};
// ---- Auto Duck ------------------------------------------------------------------------------
// Audacity's Auto Duck, live: while the key track (a voice) is above the
// Threshold, this track (music) fades down by Duck Amount over Fade Down
// and stays there through pauses shorter than Maximum Pause; then it fades
// back over Fade Up. Gains move in dB, linearly, like Audacity's fades.

class AutoDuckNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double amount = std::min(0.0, e.param(u"amount"_s, time));
        const double threshold = e.param(u"threshold"_s, time);
        const int64_t hold = int64_t(std::max(0.0, e.param(u"maxPause"_s, time)) * rate);
        const double down = -amount / std::max(1.0, e.param(u"fadeDown"_s, time) * 0.001 * rate);
        const double up = -amount / std::max(1.0, e.param(u"fadeUp"_s, time) * 0.001 * rate);
        const double k = coefficient(10, rate);
        const double thresholdPower = std::pow(10.0, threshold / 10);
        float most = 0;
        for (int i = 0; i < frames; ++i) {
            const float l = sidechain ? sidechain[i * 2] : 0.0f, r = sidechain ? sidechain[i * 2 + 1] : 0.0f;
            m_power = k * m_power + (1 - k) * std::max(double(l) * l, double(r) * r);
            if (m_power > thresholdPower)
                m_left = hold;
            else if (m_left > 0)
                --m_left;
            const double target = m_left > 0 || m_power > thresholdPower ? amount : 0.0;
            if (m_db > target)
                m_db = std::max(target, m_db - down);
            else if (m_db < target)
                m_db = std::min(target, m_db + up);
            const float g = float(dbToGain(m_db));
            samples[i * 2] *= g;
            samples[i * 2 + 1] *= g;
            most = std::max(most, float(-m_db));
        }
        meter = {most, 0, 0, 0};
    }
    void reset() override
    {
        m_power = 0;
        m_left = 0;
        m_db = 0;
        meter = {};
    }
    const std::array<float, 4> *bandMeter() const override { return &meter; }
    std::array<float, 4> meter{};

private:
    double m_power = 0, m_db = 0;
    int64_t m_left = 0;
};

}

std::unique_ptr<AudioNode> makeDynamicsNode(const QString &type)
{
    if (type == "audioChannelMixer")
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
    if (type == "deesser")
        return std::make_unique<DeEsserNode>();
    if (type == "upwardCompressor")
        return std::make_unique<UpwardCompressorNode>();
    if (type == "transientShaper")
        return std::make_unique<TransientShaperNode>();
    if (type == "leveler")
        return std::make_unique<LevelerNode>();
    if (type == "clipper")
        return std::make_unique<ClipperNode>();
    if (type == "loudnessMaximizer")
        return std::make_unique<LoudnessMaximizerNode>();
    if (type == "expander")
        return std::make_unique<ExpanderNode>();
    if (type == "autoDuck")
        return std::make_unique<AutoDuckNode>();
    return nullptr;
}
