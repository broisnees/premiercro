// Special effects and restoration: Fill Left with Right, Fill Right with
// Left, Invert, Loudness Radar, Loudness Meter, Mastering, Vocal Enhancer,
// Guitar Suite and Adaptive Noise Reduction.
#include "audiorack.h"

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

// ---- Channel utilities -----------------------------------------------------------------

class ChannelNode : public AudioNode {
public:
    enum Kind { FillLeft, FillRight, Invert, Swap };
    explicit ChannelNode(Kind kind) : m_kind(kind) {}
    void process(const Effect &, double, float *samples, int frames, int) override
    {
        for (int i = 0; i < frames; ++i) {
            float &l = samples[i * 2], &r = samples[i * 2 + 1];
            switch (m_kind) {
            case FillLeft: l = r; break;
            case FillRight: r = l; break;
            case Invert: l = -l; r = -r; break;
            case Swap: std::swap(l, r); break;
            }
        }
    }
    void reset() override {}

private:
    Kind m_kind;
};

// ---- Loudness Radar and Loudness Meter -------------------------------------------------
// The sound passes untouched; readings go to the board for the editor.

class LoudnessNode : public AudioNode {
public:
    void process(const Effect &, double, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            m_meter.setup(rate);
            m_rate = rate;
        }
        if (LoudnessBoard::instance().takeReset(key))
            m_meter.reset();
        m_meter.run(samples, frames);
        LoudnessBoard::instance().publish(key, m_meter);
    }
    // A jump in the playhead doesn't clear the program's loudness; only
    // the editor's reset does, as on a hardware meter.
    void reset() override {}
    const LoudnessMeter &meter() const { return m_meter; }

private:
    int m_rate = 0;
    LoudnessMeter m_meter;
};

// ---- A small brickwall limiter for the finishing effects ------------------------------

struct Limiter {
    double gain = 1;
    inline void run(double &l, double &r, double ceiling, double release)
    {
        const double peak = std::max(std::abs(l), std::abs(r));
        const double wanted = peak > ceiling ? ceiling / peak : 1.0;
        gain = wanted < gain ? wanted : wanted + (gain - wanted) * release;
        l = std::clamp(l * gain, -ceiling, ceiling);
        r = std::clamp(r * gain, -ceiling, ceiling);
    }
};

// ---- Mastering -------------------------------------------------------------------------
// Audition's chain: EQ (low shelf, peak, high shelf), a little reverb, an
// exciter, a stereo widener and a loudness maximizer.

class MasteringNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            static const double combMs[4] = {25.3, 26.9, 28.9, 30.7};
            static const double allpassMs[2] = {5.1, 1.7};
            for (int i = 0; i < 4; ++i)
                m_combs[i].resize(size_t(combMs[i] * 0.001 * rate * 1.6) + 2);
            for (int i = 0; i < 2; ++i)
                m_allpasses[i].resize(size_t(allpassMs[i] * 0.001 * rate) + 2);
            m_rate = rate;
        }
        m_eq[0].set(LowShelf, e.param(u"lowFrequency"_s, time), e.param(u"lowOn"_s, time) >= 0.5 ? e.param(u"lowGain"_s, time) : 0, 0.707);
        m_eq[1].set(Peak, e.param(u"peakFrequency"_s, time), e.param(u"peakOn"_s, time) >= 0.5 ? e.param(u"peakGain"_s, time) : 0,
                    std::max(0.1, e.param(u"peakQ"_s, time)));
        m_eq[2].set(HighShelf, e.param(u"highFrequency"_s, time), e.param(u"highOn"_s, time) >= 0.5 ? e.param(u"highGain"_s, time) : 0, 0.707);
        const double glide = SmoothFilter::glide(32, rate);
        m_reverb.set(e.param(u"reverb"_s, time) / 100);
        m_exciter.set(e.param(u"exciter"_s, time) / 100);
        m_width.set(e.param(u"widener"_s, time) / 50);
        m_drive.set(dbToGain(e.param(u"maximizer"_s, time) / 100 * 12));
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const int exciterMode = std::clamp(int(e.param(u"exciterMode"_s, time)), 0, 2);
        static const double exciterHz[3] = {2000, 3500, 3000};
        const double exciteK = std::exp(-2 * M_PI * exciterHz[exciterMode] / rate);
        static const double combMs[4] = {25.3, 26.9, 28.9, 30.7};
        const double k = std::exp(-1.0 / (0.01 * rate)), release = coefficient(60, rate), ceiling = dbToGain(-0.3);
        for (int i = 0; i < frames; ++i) {
            if (i % 32 == 0)
                for (SmoothFilter &b : m_eq)
                    b.step(glide, rate);
            double x[2];
            for (int c = 0; c < 2; ++c) {
                float v = samples[i * 2 + c];
                for (SmoothFilter &b : m_eq)
                    v = b.filter.run(v, c);
                x[c] = v;
            }
            // Reverb: four damped combs and two allpasses on the mono sum.
            const double reverb = m_reverb.next(k);
            if (reverb > 0) {
                const double in = (x[0] + x[1]) * 0.1;
                double wet = 0;
                for (int n = 0; n < 4; ++n) {
                    const double y = m_combs[n].read(0, combMs[n] * 0.001 * rate * 1.5);
                    m_combDamp[n] = y + (m_combDamp[n] - y) * 0.3;
                    m_combs[n].write(float(in + m_combDamp[n] * 0.8), 0);
                    m_combs[n].advance();
                    wet += y;
                }
                for (int n = 0; n < 2; ++n) {
                    const double delayed = m_allpasses[n].read(0, double(m_allpasses[n].length - 5));
                    const double v = wet + delayed * 0.5;
                    m_allpasses[n].write(float(v), 0);
                    m_allpasses[n].advance();
                    wet = delayed - v * 0.5;
                }
                x[0] += wet * reverb;
                x[1] -= wet * reverb * 0.6; // a little width in the tail
            }
            // Exciter: saturated highs added back.
            const double excite = m_exciter.next(k);
            for (int c = 0; c < 2; ++c) {
                m_exciteLow[c] = x[c] + (m_exciteLow[c] - x[c]) * exciteK;
                const double high = x[c] - m_exciteLow[c];
                double bent;
                if (exciterMode == 0)
                    bent = std::clamp(high * 4, -0.5, 0.5); // Retro: hard and gritty
                else if (exciterMode == 1)
                    bent = std::tanh(high * 3) / 3 * 2;    // Tape: soft
                else
                    bent = std::tanh(high * 3 + 0.3 * high * high * 9) / 3 * 2; // Tube: lopsided
                x[c] += bent * excite;
            }
            // Widener on mid and side.
            const double width = m_width.next(k);
            const double mid = (x[0] + x[1]) / 2, side = (x[0] - x[1]) / 2 * width;
            double l = (mid + side) * m_drive.next(k), r = (mid - side) * m_drive.value;
            m_limiter.run(l, r, ceiling, release);
            const double out = m_output.next(k);
            samples[i * 2] = float(l * out);
            samples[i * 2 + 1] = float(r * out);
        }
    }
    void reset() override
    {
        for (SmoothFilter &b : m_eq)
            b.reset();
        for (DelayLine &d : m_combs)
            d.clear();
        for (DelayLine &d : m_allpasses)
            d.clear();
        m_combDamp = {};
        m_exciteLow = {};
        m_limiter = {};
        for (Smoothed *s : {&m_reverb, &m_exciter, &m_width, &m_drive, &m_output})
            s->reset();
    }

private:
    int m_rate = 0;
    SmoothFilter m_eq[3];
    DelayLine m_combs[4], m_allpasses[2];
    std::array<double, 4> m_combDamp{};
    std::array<double, 2> m_exciteLow{};
    Limiter m_limiter;
    Smoothed m_reverb, m_exciter, m_width, m_drive, m_output;
};

// ---- Vocal Enhancer --------------------------------------------------------------------
// One switch, as in Premiere: Low Tone (male voices), High Tone (female
// voices) or Music (makes room for a voice over it). Each is a fixed EQ and
// a gentle compressor.

class VocalEnhancerNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int mode = std::clamp(int(e.param(u"mode"_s, time)), 0, 2);
        if (mode != m_mode || rate != m_rate) {
            struct Setting { Shape shape; double hz, db, q; };
            static const Setting settings[3][4] = {
                {{HighPass, 70, 0, 0.707}, {Peak, 220, -4, 1.0}, {Peak, 3000, 4, 0.9}, {HighShelf, 9000, 1.5, 0.707}},
                {{HighPass, 110, 0, 0.707}, {Peak, 350, -3, 1.0}, {Peak, 5000, 3.5, 0.9}, {HighShelf, 10000, 2.5, 0.707}},
                {{HighPass, 30, 0, 0.707}, {Peak, 1500, -4, 0.7}, {Peak, 3500, -3, 1.0}, {LowShelf, 120, 1, 0.707}},
            };
            for (int b = 0; b < 4; ++b) {
                const Setting &s = settings[mode][b];
                m_bands[b].design(s.shape, s.hz, s.db, s.q, rate);
            }
            m_mode = mode;
            m_rate = rate;
        }
        const double attack = coefficient(5, rate), release = coefficient(120, rate);
        const double threshold = mode == 2 ? -24 : -20, ratio = mode == 2 ? 2 : 3, makeup = dbToGain(mode == 2 ? 2 : 3);
        for (int i = 0; i < frames; ++i) {
            float v[2];
            for (int c = 0; c < 2; ++c) {
                v[c] = samples[i * 2 + c];
                for (Biquad &b : m_bands)
                    v[c] = b.run(v[c], c);
            }
            const double level = gainToDb(m_detector.run(std::max(std::abs(v[0]), std::abs(v[1])), attack, release));
            const double gain = dbToGain(-std::max(0.0, level - threshold) * (1 - 1 / ratio)) * makeup;
            samples[i * 2] = float(v[0] * gain);
            samples[i * 2 + 1] = float(v[1] * gain);
        }
    }
    void reset() override
    {
        for (Biquad &b : m_bands)
            b.clear();
        m_detector = {};
    }

private:
    int m_mode = -1, m_rate = 0;
    Biquad m_bands[4];
    Follower m_detector;
};

// ---- Guitar Suite ----------------------------------------------------------------------
// Compressor, distortion, amp cabinet and filter, in that order.

class GuitarSuiteNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double squeeze = e.param(u"compressor"_s, time) / 100;
        const double drive = e.param(u"distortion"_s, time) / 100;
        const int kind = std::clamp(int(e.param(u"distortionType"_s, time)), 0, 2);
        const int amp = std::clamp(int(e.param(u"amp"_s, time)), 0, 4);
        const int filter = std::clamp(int(e.param(u"filter"_s, time)), 0, 4);
        const double hz = e.param(u"frequency"_s, time), resonance = e.param(u"resonance"_s, time) / 100;
        if (amp != m_amp || rate != m_rate) {
            // Cabinets as EQ: speaker low end, the box's mid hump, the cone's roll-off.
            static const double cabinets[5][5] = {
                {20, 1000, 0, 0.7, 20000},  // None
                {120, 1200, 4, 1.0, 3500},  // Small Combo
                {90, 700, 5, 0.8, 5000},    // British Stack
                {80, 2000, 3, 0.9, 6500},   // American Combo
                {50, 400, 4, 0.7, 2500},    // Bass Cabinet
            };
            const double *c = cabinets[amp];
            m_cab[0].design(HighPass, c[0], 0, 0.707, rate);
            m_cab[1].design(Peak, c[1], c[2], c[3], rate);
            m_cab[2].design(LowPass, c[4], 0, 0.9, rate);
            m_amp = amp;
            m_rate = rate;
        }
        const double q = 0.7 + resonance * 12;
        m_filter[0].set(filter == 1 ? LowPass : filter == 2 ? HighPass : BandPass, hz, 0, q);
        // Formant: a second resonance where a vowel's would be.
        m_filter[1].set(BandPass, hz * 2.6, 0, q);
        const double glide = SmoothFilter::glide(32, rate);
        m_mix.set(e.param(u"mix"_s, time) / 100);
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const double k = std::exp(-1.0 / (0.01 * rate));
        const double attack = coefficient(2, rate), release = coefficient(150, rate);
        const double pre = 1 + drive * 40;
        for (auto &dc : m_dc)
            dc.setup(10, rate);
        for (int i = 0; i < frames; ++i) {
            if (i % 32 == 0)
                for (SmoothFilter &f : m_filter)
                    f.step(glide, rate);
            const float dry[2] = {samples[i * 2], samples[i * 2 + 1]};
            // Compressor: more squeeze lowers the threshold and raises the ratio.
            const double level = gainToDb(m_detector.run(std::max(std::abs(dry[0]), std::abs(dry[1])), attack, release));
            const double threshold = -10 - squeeze * 30, ratio = 1 + squeeze * 9;
            const double reduce = std::max(0.0, level - threshold) * (1 - 1 / ratio);
            const double gain = dbToGain(-reduce + squeeze * 12 * (1 - 1 / ratio) * 0.5);
            const double mix = m_mix.next(k), out = m_output.next(k);
            m_dryLine.write(dry[0], dry[1]);
            for (int c = 0; c < 2; ++c) {
                // The amp's distortion at 4x (the dry path waits as long),
                // so its harmonics above Nyquist are filtered, not folded back.
                float up[4];
                m_os.up(c, float(dry[c] * gain), up);
                if (drive > 0)
                    for (float &u : up) {
                        const double x = u * pre;
                        double v;
                        if (kind == 0)
                            v = std::clamp(x, -1.0, 1.0) * 0.7 + std::tanh(x * 3) * 0.3; // Fuzz: square-ish
                        else if (kind == 1)
                            v = std::tanh(x);                                           // Overdrive
                        else
                            v = std::tanh(x + 0.2 * x * x);                             // Tube: lopsided
                        u = float(v / std::max(1.0, std::tanh(pre) * 1.2));
                    }
                float s = m_os.down(c, up);
                if (kind == 2 && drive > 0)
                    s = float(m_dc[c].run(s));
                const float late = m_dryLine.read(c, m_os.latency());
                for (Biquad &b : m_cab)
                    s = b.run(s, c);
                if (filter == 4)
                    s = m_filter[0].filter.run(s, c) + m_filter[1].filter.run(s, c) * 0.7f;
                else if (filter > 0)
                    s = m_filter[0].filter.run(s, c);
                samples[i * 2 + c] = float((late * (1 - mix) + s * mix) * out);
            }
            m_dryLine.advance();
        }
    }
    int latency() const override { return m_os.latency(); }
    GuitarSuiteNode()
    {
        m_os.setup(4, Oversampler::kHighQuality);
        m_dryLine.resize(64);
    }
    void reset() override
    {
        for (Biquad &b : m_cab)
            b.clear();
        for (SmoothFilter &f : m_filter)
            f.reset();
        m_detector = {};
        m_mix.reset();
        m_output.reset();
        m_os.clear();
        m_dryLine.clear();
        for (auto &dc : m_dc)
            dc.clear();
    }

private:
    Oversampler m_os;
    DelayLine m_dryLine;
    std::array<DcBlocker, 2> m_dc;
    int m_amp = -1, m_rate = 0;
    Biquad m_cab[3];
    SmoothFilter m_filter[2];
    Follower m_detector;
    Smoothed m_mix, m_output;
};

// ---- Adaptive Noise Reduction ----------------------------------------------------------
// Learns the noise per frequency as it plays (the slowly rising minimum of
// each bin's power) and pulls down bins near it, no further than Reduce
// Noise By, no faster than the Spectral Decay Rate, with the gains smoothed
// over the Broadband Preservation width.

class AdaptiveNoiseNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        static const int sizes[4] = {512, 1024, 2048, 4096};
        const int size = sizes[std::clamp(int(e.param(u"fftSize"_s, time)), 0, 3)];
        if (size != m_stft.size()) {
            m_stft.setup(size);
            for (int c = 0; c < 2; ++c) {
                m_noise[c].assign(size_t(size) / 2 + 1, -1.0f);
                m_power[c].assign(size_t(size) / 2 + 1, 0.0f);
                m_hops[c] = 0;
                m_gain[c].assign(size_t(size) / 2 + 1, 1.0f);
            }
            m_scratch.assign(size_t(size) / 2 + 1, 1.0f);
        }
        const float floorGain = float(dbToGain(-std::max(0.0, e.param(u"reduce"_s, time))));
        const float noisiness = float(1 + e.param(u"noisiness"_s, time) / 100 * 4);
        const float floorTune = float(std::pow(10.0, e.param(u"noiseFloor"_s, time) / 10));
        const float threshold = float(std::pow(10.0, e.param(u"threshold"_s, time) / 10));
        const double hop = size / 4.0 / rate;
        // How far a bin's gain may fall per hop: 60 dB over the decay time.
        const float fall = float(dbToGain(-60 * hop / std::max(0.001, e.param(u"decay"_s, time) / 1000)));
        // The noise estimate creeps up 3 dB a second and drops at once.
        const float rise = float(std::pow(10.0, 0.3 * hop));
        const int spread = std::max(0, int(e.param(u"broadband"_s, time) / (double(rate) / size) / 2));
        const bool highQuality = e.param(u"highQuality"_s, time) >= 0.5;
        const int bins = size / 2 + 1;
        m_stft.process(samples, frames, [&](int c, std::complex<float> *spectrum) {
            std::vector<float> &noise = m_noise[c], &gain = m_gain[c], &smooth = m_power[c];
            const bool learning = m_hops[c]++ < int(0.5 / hop);
            for (int k = 0; k < bins; ++k) {
                // The bin's power, smoothed over a few hops. Near the noise
                // estimate it pulls the estimate toward itself; well above
                // (a signal) the estimate only creeps up.
                float &power = smooth[size_t(k)];
                float &n = noise[size_t(k)];
                power = n < 0 ? std::norm(spectrum[k]) : power * 0.8f + std::norm(spectrum[k]) * 0.2f;
                if (n < 0)
                    n = power;
                else if (learning || power < n * 3) // the first half second learns from everything
                    n += (power - n) * 0.05f;
                else
                    n *= rise;
                const float noisePower = n * floorTune * noisiness;
                // Wiener-like: how much of the bin is above the noise.
                float g = power > noisePower * threshold ? 1 - noisePower / std::max(power, 1e-20f) : 0;
                g = std::max(floorGain, g);
                g = std::max(g, gain[size_t(k)] * fall);
                m_scratch[size_t(k)] = g;
            }
            // Broadband preservation: average the gains over a band, twice
            // in high quality mode, so nothing narrow gets carved out.
            for (int pass = 0; pass < (highQuality ? 2 : 1) && spread > 0; ++pass) {
                float sum = 0;
                int count = 0;
                for (int k = 0; k < std::min(bins, spread + 1); ++k) {
                    sum += m_scratch[size_t(k)];
                    ++count;
                }
                for (int k = 0; k < bins; ++k) {
                    gain[size_t(k)] = sum / count;
                    if (k + spread + 1 < bins) { sum += m_scratch[size_t(k + spread + 1)]; ++count; }
                    if (k - spread >= 0) { sum -= m_scratch[size_t(k - spread)]; --count; }
                }
                std::copy(gain.begin(), gain.end(), m_scratch.begin());
            }
            for (int k = 0; k < bins; ++k) {
                gain[size_t(k)] = m_scratch[size_t(k)];
                spectrum[k] *= gain[size_t(k)];
            }
        });
    }
    void reset() override { m_stft.clear(); }

private:
    Stft m_stft;
    std::vector<float> m_noise[2], m_power[2], m_gain[2], m_scratch;
    int m_hops[2] = {0, 0};
};


// ---- DeNoise ---------------------------------------------------------------------------
// Premiere's DeNoise: spectral noise reduction that learns the noise as it
// plays (SpectralDenoiser). Amount sets how deep it may cut (up to 30 dB)
// and how sure it must be; Processing Focus weights the cut by frequency.

class DeNoiseNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int size = rate > 50000 ? 2048 : 1024;
        if (size != m_stft.size() || rate != m_rate) {
            m_rate = rate;
            m_stft.setup(size);
            m_denoiser.setup(size / 2 + 1, double(m_stft.hop()) / rate);
            m_focus = -1;
        }
        const double amount = std::clamp(e.param(u"amount"_s, time) / 100, 0.0, 1.0);
        const int focus = std::clamp(int(e.param(u"focus"_s, time)), 0, 4);
        if (focus != m_focus) {
            m_focus = focus;
            static const float table[5][3] = {{1, 1, 1}, {1, 0.35f, 0.1f}, {0.2f, 1, 0.2f}, {1, 0.3f, 1}, {0.1f, 0.35f, 1}};
            const int bins = size / 2 + 1;
            m_weights.resize(size_t(bins));
            for (int k = 0; k < bins; ++k) {
                const double f = std::max(1.0, double(k) * rate / size);
                const double low = 1 / (1 + std::pow(f / 500, 2)), high = 1 / (1 + std::pow(3000 / f, 2));
                const double mid = std::max(0.0, 1 - low - high);
                m_weights[size_t(k)] = float(table[focus][0] * low + table[focus][1] * mid + table[focus][2] * high);
            }
        }
        SpectralDenoiser::Settings set;
        set.floorGain = float(dbToGain(-30 * amount));
        set.oversubtract = float(1 + amount);
        set.weights = m_weights.data();
        set.smoothBins = 1;
        // Gains fall at most ~ 60 dB per 100 ms and rise over a few hops.
        const double hopSeconds = double(m_stft.hop()) / rate;
        set.release = float(dbToGain(-60 * hopSeconds / 0.1));
        set.attackHold = 0.3f;
        set.residue = e.param(u"noiseOnly"_s, time) >= 0.5;
        m_stft.processStereo(samples, frames, [&](std::complex<float> *l, std::complex<float> *r) {
            m_denoiser.process(l, r, set);
        });
        m_gain.set(dbToGain(e.param(u"gain"_s, time)));
        const double k = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const float g = float(m_gain.next(k));
            samples[i * 2] *= g;
            samples[i * 2 + 1] *= g;
        }
    }
    void reset() override
    {
        m_stft.clear();
        m_denoiser.clear();
        m_gain.reset();
    }
    int latency() const override { return m_stft.latency(); }

private:
    int m_rate = 0, m_focus = -1;
    Stft m_stft;
    SpectralDenoiser m_denoiser;
    std::vector<float> m_weights;
    Smoothed m_gain;
};
}

std::unique_ptr<AudioNode> makeSpecialNode(const QString &type)
{
    if (type == "fillLeft")
        return std::make_unique<ChannelNode>(ChannelNode::FillLeft);
    if (type == "fillRight")
        return std::make_unique<ChannelNode>(ChannelNode::FillRight);
    if (type == "audioInvert")
        return std::make_unique<ChannelNode>(ChannelNode::Invert);
    if (type == "swapChannels")
        return std::make_unique<ChannelNode>(ChannelNode::Swap);
    if (type == "loudnessRadar" || type == "loudnessMeter")
        return std::make_unique<LoudnessNode>();
    if (type == "mastering")
        return std::make_unique<MasteringNode>();
    if (type == "vocalEnhancer")
        return std::make_unique<VocalEnhancerNode>();
    if (type == "guitarSuite")
        return std::make_unique<GuitarSuiteNode>();
    if (type == "adaptiveNoise")
        return std::make_unique<AdaptiveNoiseNode>();
    if (type == "denoise")
        return std::make_unique<DeNoiseNode>();
    return nullptr;
}
