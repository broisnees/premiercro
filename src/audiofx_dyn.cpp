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

// Reduction smoothed in dB: attack while it grows, release while it falls.
struct Ballistics {
    double reduction = 0;
    inline double run(double target, double attack, double release)
    {
        const double k = target > reduction ? attack : release;
        return reduction = target + (reduction - target) * k;
    }
};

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
    return nullptr;
}
