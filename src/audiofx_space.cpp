// Space: Surround Reverb (a feedback delay network), Convolution Reverb
// (uniformly partitioned FFT convolution with built-in impulses), and the
// binaural Panner - Ambisonics and Binauralizer - Ambisonics.
#include "audiorack.h"

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

// ---- Surround Reverb -------------------------------------------------------------------
// Sequences mix to stereo here, so it takes stereo in and gives stereo out:
// pre-delay, early reflections, input diffusion, then eight delay lines fed
// back through a Hadamard matrix with damping in the loop.

class SurroundReverbNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            setup(rate);
            m_rate = rate;
        }
        static const double lineMs[8] = {29.7, 37.1, 41.1, 43.7, 53.3, 59.9, 67.1, 73.7};
        static const double diffuserMs[4] = {4.7, 3.6, 12.7, 9.3};
        static const double earlyMs[6] = {7.1, 11.3, 17.9, 23.3, 31.7, 41.9};
        const double size = 0.4 + e.param(u"roomSize"_s, time) / 100 * 2.6; // up to ~3x the base lines
        const double dimension = std::clamp(e.param(u"dimension"_s, time), 0.2, 4.0);
        const double decay = std::max(0.1, e.param(u"decay"_s, time) / 1000);
        const double diffusion = e.param(u"diffusion"_s, time) / 100 * 0.7;
        const double perception = e.param(u"perception"_s, time) / 100;
        const double location = e.param(u"location"_s, time) / 100;
        const double lowK = std::exp(-2 * M_PI * std::clamp(e.param(u"lowPass"_s, time), 200.0, rate * 0.45) / rate);
        const double highK = std::exp(-2 * M_PI * std::clamp(e.param(u"highPass"_s, time), 10.0, 2000.0) / rate);
        m_dry.set(e.param(u"dry"_s, time) / 100);
        m_wet.set(e.param(u"wet"_s, time) / 100);
        m_width.set(e.param(u"width"_s, time) / 100);
        m_preDelay.set(std::max(1.0, e.param(u"preDelay"_s, time) * 0.001 * rate));
        double length[8], gain[8];
        for (int l = 0; l < 8; ++l) {
            // Dimension stretches the later lines against the earlier ones.
            const double stretch = std::pow(dimension, (l / 7.0 - 0.5) * 0.8);
            length[l] = std::min(lineMs[l] * 0.001 * rate * size * stretch, double(m_lines[l].length - 4));
            gain[l] = std::pow(10.0, -3 * length[l] / (decay * rate));
        }
        const double k = std::exp(-1.0 / (0.01 * rate)), glide = std::exp(-1.0 / (0.05 * rate));
        for (int i = 0; i < frames; ++i) {
            const double dry = m_dry.next(k), wetGain = m_wet.next(k), width = m_width.next(k);
            const float l = samples[i * 2], r = samples[i * 2 + 1];
            m_pre.write(l, r);
            const double pre = m_preDelay.next(glide);
            double in[2] = {m_pre.read(0, pre), m_pre.read(1, pre)};
            m_pre.advance();
            // Early reflections off the walls, leaning toward the location.
            double early[2] = {0, 0};
            for (int t = 0; t < 6; ++t) {
                const double d = pre + earlyMs[t] * 0.001 * rate * size;
                const double g = perception * 0.5 * (t % 2 ? 0.8 : 1.0) / (1 + t * 0.4);
                early[0] += m_pre.read(t % 2, d) * g * (1 - location);
                early[1] += m_pre.read(1 - t % 2, d) * g * (1 + location);
            }
            // High pass on what goes in, then diffusion.
            double mono[2];
            for (int c = 0; c < 2; ++c) {
                m_high[c] = in[c] + (m_high[c] - in[c]) * highK;
                double x = in[c] - m_high[c];
                for (int a = 0; a < 2; ++a) {
                    DelayLine &ap = m_diffusers[c * 2 + a];
                    const double delayed = ap.read(c, diffuserMs[c * 2 + a] * 0.001 * rate);
                    const double v = x + delayed * diffusion;
                    ap.write(float(v), float(v));
                    ap.advance();
                    x = delayed - v * diffusion;
                }
                mono[c] = x;
            }
            // The network: read, damp, mix (Hadamard), feed back.
            double out[8];
            for (int n = 0; n < 8; ++n) {
                const double y = m_lines[n].read(0, length[n]);
                m_damp[n] = y + (m_damp[n] - y) * lowK;
                out[n] = m_damp[n] * gain[n];
            }
            double mixed[8];
            for (int n = 0; n < 8; ++n)
                mixed[n] = out[n];
            for (int span = 1; span < 8; span *= 2)
                for (int a = 0; a < 8; a += span * 2)
                    for (int b = a; b < a + span; ++b) {
                        const double x = mixed[b], y = mixed[b + span];
                        mixed[b] = x + y;
                        mixed[b + span] = x - y;
                    }
            for (int n = 0; n < 8; ++n) {
                const double feed = mixed[n] * 0.35355339059327373 + mono[n % 2] * 0.5;
                m_lines[n].write(float(feed), 0.0f);
                m_lines[n].advance();
            }
            double tail[2] = {0, 0};
            for (int n = 0; n < 8; ++n)
                tail[n % 2] += (n & 2 ? -out[n] : out[n]) * 0.5;
            const double mid = (tail[0] + tail[1]) / 2, side = (tail[0] - tail[1]) / 2 * width;
            samples[i * 2] = float(l * dry + (mid + side + early[0]) * wetGain);
            samples[i * 2 + 1] = float(r * dry + (mid - side + early[1]) * wetGain);
        }
    }
    void reset() override
    {
        m_pre.clear();
        for (DelayLine &l : m_lines)
            l.clear();
        for (DelayLine &d : m_diffusers)
            d.clear();
        m_damp = {};
        m_high = {};
        for (Smoothed *s : {&m_dry, &m_wet, &m_width, &m_preDelay})
            s->reset();
    }

private:
    void setup(int rate)
    {
        m_pre.resize(size_t(rate * 0.45));
        for (DelayLine &l : m_lines)
            l.resize(size_t(rate * 0.3));
        for (DelayLine &d : m_diffusers)
            d.resize(size_t(rate * 0.02));
    }
    int m_rate = 0;
    DelayLine m_pre, m_lines[8], m_diffusers[4];
    std::array<double, 8> m_damp{};
    std::array<double, 2> m_high{};
    Smoothed m_dry, m_wet, m_width, m_preDelay;
};

// ---- Convolution Reverb ----------------------------------------------------------------

struct Impulse {
    double decay;   // RT60 in seconds
    double bright;  // where the tail's high end starts, Hz
    double early;   // early reflection spacing, ms
    double density; // how many early reflections
};
const Impulse kImpulses[6] = {
    {0.45, 9000, 3, 10}, // Small Room
    {0.9, 8000, 5, 12},  // Medium Room
    {1.6, 7000, 9, 14},  // Large Room
    {2.4, 6000, 14, 16}, // Concert Hall
    {4.0, 4500, 21, 18}, // Cathedral
    {1.8, 12000, 0.7, 40}, // Plate
};

class ConvolutionNode : public AudioNode {
public:
    static constexpr int kBlock = 1024, kFft = 2048, kBins = kFft / 2 + 1;
    static constexpr double kMaxSeconds = 6;

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            setup(rate);
            m_rate = rate;
            m_designed[0] = NAN;
        }
        static const QString keys[5] = {u"impulse"_s, u"roomSize"_s, u"dampLow"_s, u"dampHigh"_s, u"preDelay"_s};
        double now[5];
        bool changed = false;
        for (int i = 0; i < 5; ++i) {
            now[i] = e.param(keys[i], time);
            changed |= now[i] != m_designed[i];
        }
        if (changed) {
            makeImpulse(now, rate);
            std::copy(now, now + 5, m_designed);
        }
        m_mix.set(e.param(u"mix"_s, time) / 100);
        m_width.set(e.param(u"width"_s, time) / 100);
        m_gain.set(dbToGain(e.param(u"gain"_s, time)));
        const double k = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            for (int c = 0; c < 2; ++c) {
                m_input[c][size_t(kBlock + m_fill)] = samples[i * 2 + c];
            }
            const double wetL = m_output[0][size_t(m_fill)], wetR = m_output[1][size_t(m_fill)];
            if (++m_fill == kBlock) {
                m_fill = 0;
                convolveBlock();
            }
            const double mix = m_mix.next(k), width = m_width.next(k), gain = m_gain.next(k);
            const double mid = (wetL + wetR) / 2, side = (wetL - wetR) / 2 * width;
            samples[i * 2] = float(samples[i * 2] * (1 - mix) + (mid + side) * gain * mix);
            samples[i * 2 + 1] = float(samples[i * 2 + 1] * (1 - mix) + (mid - side) * gain * mix);
        }
    }
    void reset() override
    {
        for (int c = 0; c < 2; ++c) {
            std::fill(m_input[c].begin(), m_input[c].end(), 0.0f);
            std::fill(m_output[c].begin(), m_output[c].end(), 0.0f);
            std::fill(m_history[c].begin(), m_history[c].end(), std::complex<float>{});
        }
        m_fill = 0;
        m_mix.reset(); m_width.reset(); m_gain.reset();
    }

private:
    void setup(int rate)
    {
        m_fft.setup(kFft);
        m_maxParts = int(std::ceil(kMaxSeconds * rate / kBlock));
        for (int c = 0; c < 2; ++c) {
            m_input[c].assign(kFft, 0.0f);
            m_output[c].assign(kBlock, 0.0f);
            m_parts[c].assign(size_t(m_maxParts) * kBins, {});
            m_history[c].assign(size_t(m_maxParts) * kBins, {});
        }
        m_ir.assign(size_t(m_maxParts) * kBlock, 0.0f);
        m_work.assign(kFft, {});
        m_sum.assign(kBins, {});
        m_newest = 0;
    }

    // Builds a stereo impulse (decaying noise that darkens as it decays,
    // after a few early reflections) and transforms its partitions.
    void makeImpulse(const double *p, int rate)
    {
        const Impulse &imp = kImpulses[std::clamp(int(p[0]), 0, 5)];
        const double scale = std::clamp(p[1], 25.0, 200.0) / 100;
        const double decay = imp.decay * scale;
        const double dampLow = p[2] / 100, dampHigh = p[3] / 100;
        // The block of latency counts toward the pre-delay.
        const int offset = std::max(0, int(p[4] * 0.001 * rate) - kBlock);
        const int length = std::min(m_maxParts * kBlock - offset, int(std::min(kMaxSeconds, decay * 1.1 + 0.05) * rate));
        m_partsUsed = (offset + length + kBlock - 1) / kBlock;
        for (int c = 0; c < 2; ++c) {
            std::fill(m_ir.begin(), m_ir.end(), 0.0f);
            quint32 seed = 0x9e3779b9u * quint32(c + 1) + quint32(p[0]) * 7919u;
            double lp = 0, hp = 0, energy = 0;
            for (int n = 0; n < length; ++n) {
                const double t = double(n) / rate;
                seed = seed * 1664525u + 1013904223u;
                const double noise = (double(seed >> 8) / double(1u << 24)) * 2 - 1;
                // High frequencies die sooner, faster still with HF damping.
                const double cutoff = std::max(300.0, imp.bright * (1 - dampHigh * 0.8) * std::exp(-t * (1.5 + dampHigh * 4) / decay));
                const double lk = std::exp(-2 * M_PI * cutoff / rate);
                lp = noise + (lp - noise) * lk;
                const double hk = std::exp(-2 * M_PI * (20 + dampLow * 400) / rate);
                hp = lp + (hp - lp) * hk;
                const double v = (lp - hp) * std::exp(-6.907755 * t / decay);
                m_ir[size_t(offset + n)] = float(v);
                energy += v * v;
            }
            // Early reflections: a few clear taps up front.
            const int reflections = int(imp.density / 2);
            for (int r = 0; r < reflections; ++r) {
                const int at = offset + int((imp.early * (r + 1) * (1 + 0.13 * ((r * 7 + c * 3) % 5))) * 0.001 * rate * scale);
                if (at < offset + length)
                    m_ir[size_t(at)] += float((r % 2 ? -0.5 : 0.6) / (1 + r * 0.35));
            }
            const float norm = float(0.35 / std::sqrt(std::max(energy, 1e-9)) * std::sqrt(decay));
            for (int part = 0; part < m_partsUsed; ++part) {
                for (int n = 0; n < kFft; ++n)
                    m_work[size_t(n)] = n < kBlock ? std::complex<float>(m_ir[size_t(part * kBlock + n)] * norm, 0) : 0.0f;
                m_fft.forward(m_work.data());
                std::copy(m_work.begin(), m_work.begin() + kBins, m_parts[c].begin() + size_t(part) * kBins);
            }
        }
    }

    // Overlap-save: transform the last two blocks of input, multiply with
    // every partition against the matching past spectra, sum, transform
    // back and keep the second half.
    void convolveBlock()
    {
        const float scale = 1.0f / kFft;
        m_newest = (m_newest + 1) % m_maxParts;
        for (int c = 0; c < 2; ++c) {
            for (int n = 0; n < kFft; ++n)
                m_work[size_t(n)] = {m_input[c][size_t(n)], 0.0f};
            m_fft.forward(m_work.data());
            std::copy(m_work.begin(), m_work.begin() + kBins, m_history[c].begin() + size_t(m_newest) * kBins);
            std::fill(m_sum.begin(), m_sum.end(), std::complex<float>{});
            for (int part = 0; part < m_partsUsed; ++part) {
                const int slot = (m_newest - part + m_maxParts) % m_maxParts;
                const std::complex<float> *x = m_history[c].data() + size_t(slot) * kBins;
                const std::complex<float> *h = m_parts[c].data() + size_t(part) * kBins;
                for (int b = 0; b < kBins; ++b)
                    m_sum[size_t(b)] += x[b] * h[b];
            }
            for (int b = 0; b < kBins; ++b)
                m_work[size_t(b)] = m_sum[size_t(b)];
            for (int b = 1; b < kFft / 2; ++b)
                m_work[size_t(kFft - b)] = std::conj(m_sum[size_t(b)]);
            m_fft.inverse(m_work.data());
            for (int n = 0; n < kBlock; ++n)
                m_output[c][size_t(n)] = m_work[size_t(kBlock + n)].real() * scale;
            // Slide the input: this block becomes the previous one.
            std::copy(m_input[c].begin() + kBlock, m_input[c].end(), m_input[c].begin());
        }
    }

    int m_rate = 0, m_fill = 0, m_maxParts = 0, m_partsUsed = 0, m_newest = 0;
    Fft m_fft;
    std::vector<float> m_input[2], m_output[2], m_ir;
    std::vector<std::complex<float>> m_parts[2], m_history[2], m_work, m_sum;
    double m_designed[5] = {NAN};
    Smoothed m_mix, m_width, m_gain;
};

// ---- Panner - Ambisonics and Binauralizer - Ambisonics ---------------------------------
// Sequences mix to stereo, so there is no four-channel ambisonic track to
// pan into or decode. Both place the clip's two channels as sources around
// the listener and render them for headphones with a spherical head
// (Brown and Duda): a delay for the time between the ears, a one-pole
// head shadow, and a pinna notch and back-of-head shelf per source.
// Panner sets where the pair sits; Binauralizer turns the whole field
// (two speakers at ±30°) by Pan, Tilt and Roll.

class BinauralNode : public AudioNode {
public:
    explicit BinauralNode(bool rotate) : m_rotate(rotate) {}
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            m_line.resize(size_t(rate * 0.002) + 8);
            m_rate = rate;
        }
        if (m_rotate) {
            m_a.set(e.param(u"pan"_s, time));
            m_b.set(e.param(u"tilt"_s, time));
            m_c.set(e.param(u"roll"_s, time));
        } else {
            m_a.set(e.param(u"pan"_s, time));
            m_b.set(e.param(u"elevation"_s, time));
            m_c.set(e.param(u"spread"_s, time));
        }
        const double glide = SmoothFilter::glide(32, rate);
        for (int start = 0; start < frames; start += 32) {
            place(m_a.next(glide), m_b.next(glide), m_c.next(glide), rate);
            const int end = std::min(frames, start + 32);
            for (int i = start; i < end; ++i) {
                float source[2] = {samples[i * 2], samples[i * 2 + 1]};
                for (int s = 0; s < 2; ++s)
                    for (SmoothFilter &f : m_pinna[s])
                        source[s] = f.filter.run(source[s], 0);
                m_line.write(source[0], source[1]);
                double ear[2] = {0, 0};
                for (int s = 0; s < 2; ++s)
                    for (int side = 0; side < 2; ++side) {
                        const double delayed = m_line.read(s, m_delay[s][side].next(m_delayGlide));
                        ear[side] += m_shadow[s][side].run(float(delayed), 0);
                    }
                m_line.advance();
                samples[i * 2] = float(ear[0] * 0.7071);
                samples[i * 2 + 1] = float(ear[1] * 0.7071);
            }
        }
    }
    void reset() override
    {
        m_line.clear();
        for (int s = 0; s < 2; ++s) {
            for (SmoothFilter &f : m_pinna[s])
                f.reset();
            for (int side = 0; side < 2; ++side) {
                m_shadow[s][side].clear();
                m_delay[s][side].reset();
            }
        }
        m_a.reset(); m_b.reset(); m_c.reset();
    }

private:
    // Works out each source's direction, then its filters and delays.
    void place(double a, double b, double c, int rate)
    {
        double dir[2][3];
        if (m_rotate) {
            // Speakers at ±30°, turned by roll (x), tilt (y), then pan (z).
            const double roll = c * M_PI / 180, tilt = b * M_PI / 180, pan = a * M_PI / 180;
            for (int s = 0; s < 2; ++s) {
                const double az = (s == 0 ? 30 : -30) * M_PI / 180;
                double x = std::cos(az), y = std::sin(az), z = 0;
                double y1 = y * std::cos(roll) - z * std::sin(roll), z1 = y * std::sin(roll) + z * std::cos(roll);
                double x2 = x * std::cos(tilt) - z1 * std::sin(tilt), z2 = x * std::sin(tilt) + z1 * std::cos(tilt);
                dir[s][0] = x2 * std::cos(pan) - y1 * std::sin(pan);
                dir[s][1] = x2 * std::sin(pan) + y1 * std::cos(pan);
                dir[s][2] = z2;
            }
        } else {
            const double el = std::clamp(b, -90.0, 90.0) * M_PI / 180;
            for (int s = 0; s < 2; ++s) {
                const double az = (a + (s == 0 ? c / 2 : -c / 2)) * M_PI / 180;
                dir[s][0] = std::cos(el) * std::cos(az);
                dir[s][1] = std::cos(el) * std::sin(az);
                dir[s][2] = std::sin(el);
            }
        }
        constexpr double radius = 0.0875, sound = 343;
        const double w0 = sound / radius;
        m_delayGlide = std::exp(-1.0 / (0.005 * rate));
        for (int s = 0; s < 2; ++s) {
            for (int side = 0; side < 2; ++side) {
                // Angle from this ear's axis (left ear +y, right ear -y).
                const double cosine = std::clamp(side == 0 ? dir[s][1] : -dir[s][1], -1.0, 1.0);
                const double angle = std::acos(cosine);
                const double tau = angle < M_PI / 2 ? -radius / sound * cosine : radius / sound * (angle - M_PI / 2);
                m_delay[s][side].set((tau + radius / sound) * rate + 1);
                // Brown-Duda head shadow, through the bilinear transform.
                const double alpha = 1.05 + 0.95 * std::cos(std::min(angle * 180 / M_PI / 150, 1.0) * M_PI);
                const double k = 2.0 * rate / (2 * w0);
                Biquad &f = m_shadow[s][side];
                const double a0 = 1 + k;
                f.b0 = (1 + alpha * k) / a0;
                f.b1 = (1 - alpha * k) / a0;
                f.b2 = 0;
                f.a1 = (1 - k) / a0;
                f.a2 = 0;
            }
            // Pinna: a notch that climbs with elevation, and highs that
            // fall away behind the head.
            const double elevation = std::asin(std::clamp(dir[s][2], -1.0, 1.0)) * 180 / M_PI;
            m_pinna[s][0].set(Peak, 8000 + elevation * 40, -8 * (1 - std::abs(elevation) / 180), 2.5);
            m_pinna[s][1].set(HighShelf, 4000, dir[s][0] < 0 ? 5 * dir[s][0] : 0, 0.707);
            for (SmoothFilter &f : m_pinna[s])
                f.step(0.5, rate);
        }
    }

    bool m_rotate;
    int m_rate = 0;
    DelayLine m_line;
    Smoothed m_a, m_b, m_c, m_delay[2][2];
    double m_delayGlide = 0.99;
    Biquad m_shadow[2][2];
    SmoothFilter m_pinna[2][2];
};

}

std::unique_ptr<AudioNode> makeSpaceNode(const QString &type)
{
    if (type == "surroundReverb")
        return std::make_unique<SurroundReverbNode>();
    if (type == "convolutionReverb")
        return std::make_unique<ConvolutionNode>();
    if (type == "pannerAmbisonics")
        return std::make_unique<BinauralNode>(false);
    if (type == "binauralizer")
        return std::make_unique<BinauralNode>(true);
    return nullptr;
}
