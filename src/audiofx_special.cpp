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
// Compressor, distortion, amp and filter, in that order. An amp is its
// passive bass-middle-treble tone stack (Yeh and Smith's analytic model of
// the Fender/Marshall network, "Discretization of the '59 Fender Bassman
// Tone Stack", DAFx 2006, with each amp's parts and knob settings) and a
// speaker cabinet: the low resonance as a filter, the rest (presence,
// cone break-up, the steep top roll-off) a short minimum-phase impulse.

struct ToneStack {
    // Parts: C1, C2, C3 (F), R1..R4 (ohms); knobs 0..1.
    void design(const double part[7], double low, double mid, double top, int rate)
    {
        const double C1 = part[0], C2 = part[1], C3 = part[2], R1 = part[3], R2 = part[4], R3 = part[5], R4 = part[6];
        const double l = low, m = mid, t = top;
        const double b1 = t * C1 * R1 + m * C3 * R3 + l * (C1 * R2 + C2 * R2) + (C1 * R3 + C2 * R3);
        const double b2 = t * (C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4) - m * m * (C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3)
                          + m * (C1 * C3 * R1 * R3 + C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3)
                          + l * (C1 * C2 * R1 * R2 + C1 * C2 * R2 * R4 + C1 * C3 * R2 * R4) + l * m * (C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3)
                          + (C1 * C2 * R1 * R3 + C1 * C2 * R3 * R4 + C1 * C3 * R3 * R4);
        const double b3 = l * m * (C1 * C2 * C3 * R1 * R2 * R3 + C1 * C2 * C3 * R2 * R3 * R4)
                          - m * m * (C1 * C2 * C3 * R1 * R3 * R3 + C1 * C2 * C3 * R3 * R3 * R4)
                          + m * (C1 * C2 * C3 * R1 * R3 * R3 + C1 * C2 * C3 * R3 * R3 * R4) + t * C1 * C2 * C3 * R1 * R3 * R4
                          - t * m * C1 * C2 * C3 * R1 * R3 * R4 + t * l * C1 * C2 * C3 * R1 * R2 * R4;
        const double a0 = 1;
        const double a1 = (C1 * R1 + C1 * R3 + C2 * R3 + C2 * R4 + C3 * R4) + m * C3 * R3 + l * (C1 * R2 + C2 * R2);
        const double a2 = m * (C1 * C3 * R1 * R3 - C2 * C3 * R3 * R4 + C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3)
                          + l * m * (C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3) - m * m * (C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3)
                          + l * (C1 * C2 * R2 * R4 + C1 * C2 * R1 * R2 + C1 * C3 * R2 * R4 + C2 * C3 * R2 * R4)
                          + (C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4 + C1 * C2 * R3 * R4 + C1 * C2 * R1 * R3 + C1 * C3 * R3 * R4 + C2 * C3 * R3 * R4);
        const double a3 = l * m * (C1 * C2 * C3 * R1 * R2 * R3 + C1 * C2 * C3 * R2 * R3 * R4)
                          - m * m * (C1 * C2 * C3 * R1 * R3 * R3 + C1 * C2 * C3 * R3 * R3 * R4)
                          + m * (C1 * C2 * C3 * R3 * R3 * R4 + C1 * C2 * C3 * R1 * R3 * R3 - C1 * C2 * C3 * R1 * R3 * R4)
                          + l * C1 * C2 * C3 * R1 * R2 * R4 + C1 * C2 * C3 * R1 * R3 * R4;
        // Bilinear transform.
        const double c = 2.0 * rate, c2 = c * c, c3 = c2 * c;
        double B[4] = {-b1 * c - b2 * c2 - b3 * c3, -b1 * c + b2 * c2 + 3 * b3 * c3, b1 * c + b2 * c2 - 3 * b3 * c3, b1 * c - b2 * c2 + b3 * c3};
        double A[4] = {-a0 - a1 * c - a2 * c2 - a3 * c3, -3 * a0 - a1 * c + a2 * c2 + 3 * a3 * c3, -3 * a0 + a1 * c + a2 * c2 - 3 * a3 * c3,
                       -a0 + a1 * c - a2 * c2 + a3 * c3};
        for (int i = 0; i < 4; ++i) {
            b[i] = B[i] / A[0];
            a[i] = A[i] / A[0];
        }
        // The network loses 10 to 20 dB: made up so its loudest point
        // between 80 Hz and 5 kHz sits at 0 dB.
        double loudest = 1e-9;
        for (int k = 0; k <= 24; ++k) {
            const double hz = 80 * std::pow(5000.0 / 80, k / 24.0), w = 2 * M_PI * hz / rate;
            std::complex<double> num = 0, den = 0;
            for (int i = 0; i < 4; ++i) {
                num += b[i] * std::polar(1.0, -w * i);
                den += a[i] * std::polar(1.0, -w * i);
            }
            loudest = std::max(loudest, std::abs(num / den));
        }
        for (double &v : b)
            v /= loudest;
    }
    float run(float x, int ch)
    {
        double *s = state[ch];
        const double y = b[0] * x + b[1] * s[0] + b[2] * s[1] + b[3] * s[2] - a[1] * s[3] - a[2] * s[4] - a[3] * s[5];
        s[2] = s[1]; s[1] = s[0]; s[0] = x;
        s[5] = s[4]; s[4] = s[3]; s[3] = y;
        return float(y);
    }
    void clear() { std::fill(&state[0][0], &state[0][0] + 12, 0.0); }
    double b[4] = {1, 0, 0, 0}, a[4] = {1, 0, 0, 0};
    double state[2][6] = {};
};

// A speaker cabinet above its low resonance: a 128-tap minimum-phase
// impulse from a magnitude curve (presence peak, a cone break-up notch,
// a 36 dB/octave roll-off), made through the real cepstrum.
struct Cabinet {
    static constexpr int kTaps = 128;
    void design(double presenceHz, double presenceDb, double notchHz, double topHz, int rate)
    {
        constexpr int n = 1024;
        Fft fft;
        fft.setup(n);
        std::vector<std::complex<float>> x(n);
        for (int k = 0; k <= n / 2; ++k) {
            const double hz = std::max(1.0, double(k) * rate / n);
            auto bell = [&](double centre, double db, double octaves) {
                const double d = std::log2(hz / centre) / octaves;
                return db * std::exp(-d * d);
            };
            double db = bell(presenceHz, presenceDb, 0.6) + bell(notchHz, -9, 0.15) + bell(notchHz * 1.45, 3, 0.2)
                        - 10 * std::log10(1 + std::pow(hz / topHz, 12)); // 36 dB/octave past the top
            db = std::max(db, -90.0);
            x[size_t(k)] = float(db / 20 * std::log(10.0)); // ln |H|
            if (k > 0 && k < n / 2)
                x[size_t(n - k)] = x[size_t(k)];
        }
        // Real cepstrum, folded to make it causal: the minimum phase.
        fft.inverse(x.data());
        for (auto &v : x)
            v /= float(n);
        for (int i = 1; i < n / 2; ++i) {
            x[size_t(i)] *= 2.0f;
            x[size_t(n - i)] = 0;
        }
        fft.forward(x.data());
        for (auto &v : x)
            v = std::exp(v);
        fft.inverse(x.data());
        taps.assign(kTaps, 0.0f);
        for (int i = 0; i < kTaps; ++i) {
            // The last quarter tapers off.
            const double fade = i < kTaps * 3 / 4 ? 1.0 : 0.5 + 0.5 * std::cos(M_PI * (i - kTaps * 3 / 4) / (kTaps / 4.0));
            taps[size_t(i)] = float(x[size_t(i)].real() / n * fade);
        }
        std::reverse(taps.begin(), taps.end()); // against the history, oldest first
        for (auto &h : history)
            h.assign(kTaps * 2, 0.0f);
        at = {0, 0};
    }
    float run(float in, int c)
    {
        // The history twice over, so the newest kTaps are always contiguous.
        std::vector<float> &h = history[size_t(c)];
        int &i = at[size_t(c)];
        h[size_t(i)] = in;
        h[size_t(i + kTaps)] = in;
        i = (i + 1) % kTaps;
        return Oversampler::dot(taps.data(), h.data() + i, kTaps);
    }
    void clear()
    {
        for (auto &h : history)
            std::fill(h.begin(), h.end(), 0.0f);
    }
    std::vector<float> taps;
    std::array<std::vector<float>, 2> history;
    std::array<int, 2> at{0, 0};
};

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
            // Tone stacks: Fender ('59 Bassman) and Marshall (JCM800) parts.
            static const double fender[7] = {250e-12, 20e-9, 20e-9, 250e3, 1e6, 25e3, 56e3};
            static const double marshall[7] = {470e-12, 22e-9, 22e-9, 220e3, 1e6, 22e3, 33e3};
            // Per amp: stack, bass, middle, treble; the cabinet's low
            // resonance (Hz), presence (Hz, dB), break-up notch, top.
            struct Amp { const double *stack; double low, mid, top, resonance, presence, presenceDb, notch, topHz; };
            static const Amp amps[5] = {
                {nullptr, 0, 0, 0, 0, 0, 0, 0, 0},                         // None
                {fender, 0.4, 0.5, 0.7, 110, 2200, 4, 4300, 4500},       // Small Combo: open-back 1x12
                {marshall, 0.5, 0.5, 0.6, 85, 1800, 5, 3600, 5000},      // British Stack: closed 4x12
                {fender, 0.6, 0.3, 0.6, 75, 2600, 3, 4800, 5500},        // American Combo: 2x12, scooped
                {fender, 0.8, 0.6, 0.3, 45, 900, 3, 2400, 3500},         // Bass Cabinet: 8x10
            };
            const Amp &a = amps[amp];
            m_hasAmp = a.stack != nullptr;
            if (m_hasAmp) {
                m_stack.design(a.stack, a.low, a.mid, a.top, rate);
                m_cabinet.design(a.presence, a.presenceDb, a.notch, a.topHz, rate);
                // The speaker's own low resonance, a small bump over its high pass.
                m_cab[0].design(HighPass, a.resonance, 0, 1.2, rate);
            }
            m_stack.clear();
            m_cab[0].clear();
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
                if (m_hasAmp)
                    s = m_cabinet.run(m_cab[0].run(m_stack.run(s, c), c), c);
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
        m_cab[0].clear();
        m_stack.clear();
        m_cabinet.clear();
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
    bool m_hasAmp = false;
    Biquad m_cab[1];
    ToneStack m_stack;
    Cabinet m_cabinet;
    SmoothFilter m_filter[2];
    Follower m_detector;
    Smoothed m_mix, m_output;
};

// ---- Adaptive Noise Reduction ----------------------------------------------------------
// The same spectral core as DeNoise and Noise Reduction (SpectralDenoiser:
// minimum-statistics noise tracking and a decision-directed Wiener gain),
// with Premiere's controls on it: Reduce Noise By is the deepest cut,
// Noisiness, Fine Tune Noise Floor and Signal Threshold scale the noise
// estimate, Spectral Decay Rate limits how fast a bin's gain falls, and
// Broadband Preservation smooths the gains over that width (twice as wide
// in High Quality Mode).

class AdaptiveNoiseNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        static const int sizes[4] = {512, 1024, 2048, 4096};
        const int size = sizes[std::clamp(int(e.param(u"fftSize"_s, time)), 0, 3)];
        if (size != m_stft.size() || rate != m_rate) {
            m_rate = rate;
            m_stft.setup(size);
            m_denoiser.setup(size / 2 + 1, double(m_stft.hop()) / rate);
        }
        const double hop = double(m_stft.hop()) / rate;
        SpectralDenoiser::Settings set;
        set.floorGain = float(dbToGain(-std::max(0.0, e.param(u"reduce"_s, time))));
        set.oversubtract = float((1 + e.param(u"noisiness"_s, time) / 100 * 2) * std::pow(10.0, e.param(u"noiseFloor"_s, time) / 10)
                                 * std::pow(10.0, e.param(u"threshold"_s, time) / 10));
        // 60 dB over the decay time, at most, per hop.
        set.release = float(dbToGain(-60 * hop / std::max(0.001, e.param(u"decay"_s, time) / 1000)));
        const bool highQuality = e.param(u"highQuality"_s, time) >= 0.5;
        set.smoothBins = std::clamp(int(e.param(u"broadband"_s, time) / (double(rate) / size) / 2) * (highQuality ? 2 : 1), 0, 64);
        set.attackHold = 0.2f;
        m_stft.processStereo(samples, frames, [&](std::complex<float> *l, std::complex<float> *r) {
            m_denoiser.process(l, r, set);
        });
    }
    void reset() override
    {
        m_stft.clear();
        m_denoiser.clear();
    }
    int latency() const override { return m_stft.latency(); }

private:
    int m_rate = 0;
    Stft m_stft;
    SpectralDenoiser m_denoiser;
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
        // Higher Frequencies also gates hiss: above 3 kHz a bin the Wiener
        // gain doesn't call signal (under 0.7) closes further toward
        // the floor, and opens again at once when something rises out of it.
        // The Wiener gain alone leaves a hiss residue there the ear hears most.
        const bool gate = focus == 4 && !set.residue;
        const int bins = size / 2 + 1, gateFrom = std::clamp(int(3000.0 * size / rate), 1, bins);
        if (gate && int(m_gate.size()) != bins)
            m_gate.assign(size_t(bins), 1.0f);
        const float gateFloor = float(dbToGain(-18 * amount)), gateFall = float(dbToGain(-60 * hopSeconds / 0.15));
        m_stft.processStereo(samples, frames, [&](std::complex<float> *l, std::complex<float> *r) {
            m_denoiser.process(l, r, set);
            if (!gate)
                return;
            const std::vector<float> &gains = m_denoiser.gains();
            for (int k = gateFrom; k < bins; ++k) {
                float &g = m_gate[size_t(k)];
                g = gains[size_t(k)] > 0.7f ? 1.0f : std::max(gateFloor, g * gateFall);
                l[k] *= g;
                r[k] *= g;
            }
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
        std::fill(m_gate.begin(), m_gate.end(), 1.0f);
    }
    int latency() const override { return m_stft.latency(); }

private:
    int m_rate = 0, m_focus = -1;
    Stft m_stft;
    SpectralDenoiser m_denoiser;
    std::vector<float> m_weights, m_gate;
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
