// Restoration: DeHummer, Automatic Click Remover (and its mouth-click
// tuning), DeReverb, DeHiss, Wind Noise Reduction, DePlosive, DeBreath,
// DeCrackle and Noise Reduction (with a captured noise profile).
#include "audiorack.h"

#include <QByteArray>
#include <limits>

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

// ---- DeHummer -----------------------------------------------------------------------------
// Notches on the mains frequency and its harmonics, each the same width in
// hertz (so the high harmonics stay as narrow as the fundamental). Auto
// listens to how much energy sits on the 50 Hz and the 60 Hz series and
// follows whichever is stronger. Output Hum Only plays what is taken away.
// Track Drift follows the real mains frequency within +-1 Hz of the
// nominal one (a bank of Goertzel detectors on the first three harmonics of
// candidates 0.05 Hz apart, on a 2 s window of the input decimated to about
// 6 kHz), so narrow notches still land on a generator's wandering hum.
// Harmonic Width: Constant keeps every notch the same width in hertz,
// Proportional widens them with the harmonic (the same Q). Filter: Comb
// notches every harmonic up to Nyquist (and DC) with one feedback comb
// tuned to the fundamental's period, normalised to unity between notches.

class DeHummerNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int choice = std::clamp(int(e.param(u"frequency"_s, time)), 0, 2);
        if (choice == 2)
            detect(samples, frames, rate);
        const double nominal = choice == 0 ? 50 : choice == 1 ? 60 : m_auto;
        if (e.param(u"track"_s, time) >= 0.5)
            track(samples, frames, rate, nominal);
        else
            m_offset = 0;
        const double base = nominal + m_offset;
        const int harmonics = std::clamp(int(e.param(u"harmonics"_s, time)), 1, kMax);
        const double depth = -std::abs(e.param(u"reduction"_s, time));
        const double width = std::clamp(e.param(u"width"_s, time), 0.2, 20.0);
        const bool humOnly = e.param(u"humOnly"_s, time) >= 0.5;
        const bool proportional = e.param(u"widthMode"_s, time) >= 0.5;
        if (e.param(u"filter"_s, time) >= 0.5) {
            comb(samples, frames, rate, base, width, depth, humOnly);
            return;
        }
        m_count = 0;
        for (int h = 1; h <= harmonics; ++h) {
            const double hz = base * h;
            if (hz >= rate * 0.45)
                break;
            const double q = proportional ? base / width : hz / width;
            const double design[4] = {hz, depth, q, double(rate)};
            Biquad &f = m_notch[size_t(m_count)];
            double *was = m_designed[size_t(m_count)];
            if (!std::equal(design, design + 4, was)) {
                f.design(Peak, hz, depth, q, rate);
                std::copy(design, design + 4, was);
            }
            ++m_count;
        }
        for (int i = 0; i < frames; ++i)
            for (int c = 0; c < 2; ++c) {
                const float in = samples[i * 2 + c];
                float x = in;
                for (int n = 0; n < m_count; ++n)
                    x = m_notch[size_t(n)].run(x, c);
                samples[i * 2 + c] = humOnly ? in - x : x;
            }
    }
    void reset() override
    {
        for (auto &f : m_notch)
            f.clear();
        m_energy = {};
        m_seen = 0;
        for (auto &r : m_probe)
            r.clear();
        m_offset = 0;
        m_trackFound = false;
        m_trackSeen = 0;
        m_decimated = 0;
        m_decimateSum = 0;
        m_goertzel = {};
        m_combX.clear();
        m_combY.clear();
    }

private:
    static constexpr int kMax = 8;
    // Three resonators each on 50, 100, 150 and 60, 120, 180 Hz measure the
    // two series; the choice flips only on a clear (3 dB) difference.
    void detect(const float *samples, int frames, int rate)
    {
        if (rate != m_probeRate) {
            m_probeRate = rate;
            for (int s = 0; s < 2; ++s)
                for (int h = 0; h < 3; ++h)
                    m_probe[size_t(s * 3 + h)].design(BandPass, (s == 0 ? 50.0 : 60.0) * (h + 1), 0, 25, rate);
        }
        for (int i = 0; i < frames; ++i) {
            const float x = (samples[i * 2] + samples[i * 2 + 1]) * 0.5f;
            for (int s = 0; s < 2; ++s)
                for (int h = 0; h < 3; ++h) {
                    const float y = m_probe[size_t(s * 3 + h)].run(x, 0);
                    m_energy[size_t(s)] += double(y) * y;
                }
        }
        m_seen += frames;
        if (m_seen >= rate / 2) {
            if (m_energy[0] > 2 * m_energy[1])
                m_auto = 50;
            else if (m_energy[1] > 2 * m_energy[0])
                m_auto = 60;
            m_energy = {};
            m_seen = 0;
        }
    }
    // Finds the drift of the hum's fundamental from `nominal` (see above).
    void track(const float *samples, int frames, int rate, double nominal)
    {
        const int factor = std::max(1, int(std::lround(rate / 6000.0)));
        const double fs = double(rate) / factor;
        if (rate != m_trackRate || nominal != m_trackNominal) {
            m_trackRate = rate;
            m_trackNominal = nominal;
            for (int k = 0; k < kCandidates; ++k)
                for (int h = 0; h < 3; ++h)
                    m_coef[size_t(k * 3 + h)] = 2 * std::cos(2 * M_PI * (nominal + (k - kCandidates / 2) * kStep) * (h + 1) / fs);
            m_goertzel = {};
            m_trackSeen = 0;
            m_decimated = 0;
            m_decimateSum = 0;
        }
        const int window = int(2 * fs);
        for (int i = 0; i < frames; ++i) {
            m_decimateSum += 0.5 * (samples[i * 2] + samples[i * 2 + 1]);
            if (++m_decimated < factor)
                continue;
            const double x = m_decimateSum / factor;
            m_decimated = 0;
            m_decimateSum = 0;
            for (int j = 0; j < kCandidates * 3; ++j) {
                auto &g = m_goertzel[size_t(j)];
                const double s = x + m_coef[size_t(j)] * g[0] - g[1];
                g[1] = g[0];
                g[0] = s;
            }
            if (++m_trackSeen < window)
                continue;
            // Power per candidate over its three harmonics; the strongest,
            // refined between its neighbours, if it stands out of the rest.
            std::array<double, kCandidates> power{};
            for (int k = 0; k < kCandidates; ++k)
                for (int h = 0; h < 3; ++h) {
                    const auto &g = m_goertzel[size_t(k * 3 + h)];
                    const double c = m_coef[size_t(k * 3 + h)];
                    power[size_t(k)] += g[0] * g[0] + g[1] * g[1] - c * g[0] * g[1];
                }
            const int best = int(std::max_element(power.begin(), power.end()) - power.begin());
            std::array<double, kCandidates> sorted = power;
            std::nth_element(sorted.begin(), sorted.begin() + kCandidates / 2, sorted.end());
            if (power[size_t(best)] > 4 * sorted[kCandidates / 2]) {
                double at = best;
                if (best > 0 && best < kCandidates - 1) {
                    const double a = power[size_t(best - 1)], b = power[size_t(best)], c = power[size_t(best + 1)];
                    const double d = a - 2 * b + c;
                    if (d < 0)
                        at += std::clamp(0.5 * (a - c) / d, -0.5, 0.5);
                }
                const double found = (at - kCandidates / 2) * kStep;
                m_offset = m_trackFound ? 0.5 * m_offset + 0.5 * found : found;
                m_trackFound = true;
            }
            m_goertzel = {};
            m_trackSeen = 0;
        }
    }
    // The notch comb: H = (1 + g) / 2 (1 - z^-D) / (1 - g z^-D), D the
    // fundamental's period, g from the notch width; Reduction mixes back
    // part of what it takes away.
    void comb(float *samples, int frames, int rate, double base, double width, double depth, bool humOnly)
    {
        const size_t longest = size_t(rate / 40.0) + 8;
        if (m_combX.length != longest + 4) {
            m_combX.resize(longest);
            m_combY.resize(longest);
        }
        const double period = rate / std::max(10.0, base);
        const double g = std::clamp(1 - M_PI * width / base, 0.0, 0.9995);
        const double norm = (1 + g) / 2;
        const double take = 1 - dbToGain(depth);
        for (int i = 0; i < frames; ++i) {
            m_combX.write(samples[i * 2], samples[i * 2 + 1]);
            float y[2];
            for (int c = 0; c < 2; ++c) {
                const double x = samples[i * 2 + c];
                y[c] = float(x - m_combX.readCubic(c, period) + g * m_combY.readCubic(c, period - 1));
                const double hum = x - norm * y[c];
                samples[i * 2 + c] = float(humOnly ? take * hum : x - take * hum);
            }
            m_combY.write(y[0], y[1]);
            m_combX.advance();
            m_combY.advance();
        }
    }
    static constexpr int kCandidates = 41;
    static constexpr double kStep = 0.05;
    std::array<double, kCandidates * 3> m_coef{};
    std::array<std::array<double, 2>, kCandidates * 3> m_goertzel{};
    int m_trackRate = 0, m_trackSeen = 0, m_decimated = 0;
    double m_trackNominal = 0, m_decimateSum = 0, m_offset = 0;
    bool m_trackFound = false;
    DelayLine m_combX, m_combY;
    std::array<Biquad, kMax> m_notch;
    double m_designed[kMax][4] = {};
    int m_count = 0;
    std::array<Biquad, 6> m_probe;
    int m_probeRate = 0, m_seen = 0;
    std::array<double, 2> m_energy{};
    double m_auto = 50;
};

// ---- Automatic Click Remover ----------------------------------------------------------------
// A click is a burst the signal's own movement can't explain. The AR model
// detector (the default) whitens the input with a linear predictor of order
// 16 refitted every 4 ms to the last 16 ms, so tones, hum and music that
// the model predicts leave almost no residual, and a click stands far out
// of it; the Difference detector uses the second difference (a steep
// high-pass) instead. Either way a hit is the residual jumping far above
// its running level. Each
// click's span, up to Max Click Width long, is rebuilt from the sound on
// both sides: a linear predictor (order 16, fitted to the context before
// and after) runs forward from the left and backward from the right, and
// the two cross-fade over the gap, the way restoration tools interpolate.
// The output runs a few milliseconds late so the right side is there.

class ClickRemoverNode : public AudioNode {
public:
    // `speech` tunes it for mouth clicks: the level it holds a click
    // against follows the voice over 8 ms rather than 50 (speech moves
    // fast, and a tick is small next to a vowel but big next to the gap
    // after it), and the detector leans further into the highs.
    explicit ClickRemoverNode(bool speech = false) : m_speech(speech) {}
    static int delayFor(int rate) { return int(0.013 * rate) + 8; }

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate) {
            m_rate = rate;
            m_delay = delayFor(rate);
            m_context = int(0.004 * rate);
            int size = 1;
            while (size < m_delay * 2 + 64)
                size *= 2;
            m_mask = size - 1;
            for (auto &c : m_ch) {
                c.buffer.assign(size_t(size), 0.0f);
                c.original.assign(size_t(size), 0.0f);
            }
            m_at = 0;
        }
        const double sensitivity = std::clamp(e.param(u"sensitivity"_s, time), 0.0, 100.0);
        const double factor = 14 - sensitivity * 0.11;
        const int widest = std::clamp(int(e.param(u"width"_s, time) * 0.001 * rate), 2, int(0.005 * rate));
        const bool clicksOnly = e.param(u"clicksOnly"_s, time) >= 0.5;
        const bool model = !m_speech && e.param(u"detector"_s, time) < 0.5;
        // Premiere's Complexity: how detailed a model of the sound the
        // detector and the repair use, order 4 at 0 up to 16 at 100.
        m_order = m_speech ? kOrder : 4 + int(std::lround(std::clamp(e.param(u"complexity"_s, time), 0.0, 100.0) * 0.12));
        const int window = m_context * 4, refit = m_context;
        const double k = std::exp(-1.0 / ((m_speech ? 0.008 : 0.05) * rate));
        for (int i = 0; i < frames; ++i) {
            for (int c = 0; c < 2; ++c) {
                Channel &ch = m_ch[c];
                const float x = samples[i * 2 + c];
                ch.buffer[size_t(m_at & m_mask)] = x;
                ch.original[size_t(m_at & m_mask)] = x;
                const float x1 = ch.original[size_t((m_at - 1) & m_mask)], x2 = ch.original[size_t((m_at - 2) & m_mask)];
                // The predictor's residual; or the second difference, for
                // speech the third (one more zero at DC).
                float e2;
                if (model) {
                    if (m_at >= ch.nextFit && !ch.active && m_at >= ch.coolUntil && ch.seen > window) {
                        fit(ch, window);
                        ch.nextFit = m_at + refit;
                        if (!ch.fitted) {
                            // The level so far is the raw input's: start
                            // it again on the residual.
                            ch.fitted = true;
                            ch.level = 0;
                            ch.seen = 0;
                        }
                    }
                    double predicted = 0;
                    for (int j = 1; j <= kOrder; ++j)
                        predicted += ch.a[j] * ch.buffer[size_t((m_at - j) & m_mask)];
                    e2 = float(x - predicted);
                } else {
                    e2 = m_speech ? x - 3 * x1 + 3 * x2 - ch.original[size_t((m_at - 3) & m_mask)] : x - 2 * x1 + x2;
                }
                const double power = double(e2) * e2;
                const bool warm = ch.seen > m_context * 4;
                const bool hit = warm && power > factor * factor * ch.level && std::abs(e2) > 2e-3f;
                // Spikes barely move the level, so a click can't hide the next one.
                ch.level = k * ch.level + (1 - k) * (warm ? std::min(power, 4 * ch.level + 1e-12) : power);
                ++ch.seen;
                const int64_t p = m_at - 1;
                if (hit) {
                    if (m_at < ch.coolUntil) {
                        ch.coolUntil = m_at + m_context; // still a long burst: leave it
                    } else if (!ch.active) {
                        ch.active = true;
                        ch.from = p - 1;
                        ch.to = p + 1;
                    } else {
                        ch.to = p + 1;
                    }
                    if (ch.active && ch.to - ch.from + 1 > widest) {
                        // Too long for a click: a real transient. Keep it.
                        ch.active = false;
                        ch.coolUntil = m_at + m_context;
                    }
                }
                if (ch.active && m_at >= ch.to + m_context) {
                    repair(ch);
                    ch.active = false;
                }
                const size_t out = size_t((m_at - m_delay) & m_mask);
                samples[i * 2 + c] = clicksOnly ? ch.original[out] - ch.buffer[out] : ch.buffer[out];
            }
            ++m_at;
        }
    }
    void reset() override
    {
        for (auto &c : m_ch) {
            std::fill(c.buffer.begin(), c.buffer.end(), 0.0f);
            std::fill(c.original.begin(), c.original.end(), 0.0f);
            c.level = 0;
            c.seen = 0;
            c.active = false;
            c.coolUntil = 0;
            c.nextFit = 0;
            c.fitted = false;
            std::fill(std::begin(c.a), std::end(c.a), 0.0);
        }
        m_at = 0;
    }
    int latency() const override { return m_delay; }

private:
    static constexpr int kOrder = 16;
    int m_order = kOrder;
    struct Channel {
        std::vector<float> buffer, original;
        double level = 0;
        int64_t seen = 0, from = 0, to = 0, coolUntil = 0, nextFit = 0;
        bool active = false, fitted = false;
        double a[kOrder + 1] = {}; // the detector's predictor
    };

    // Levinson–Durbin on autocorrelation `r`: x[t] ≈ Σ a[j] x[t-j].
    // Only the first `order` coefficients are fitted; the rest stay 0.
    static void levinson(double *r, double *a, int order = kOrder)
    {
        std::fill(a, a + kOrder + 1, 0.0);
        if (r[0] <= 1e-12)
            return;
        r[0] *= 1.0001; // a touch of white noise keeps it stable
        double err = r[0], tmp[kOrder + 1];
        for (int m = 1; m <= std::clamp(order, 1, kOrder); ++m) {
            double acc = r[m];
            for (int j = 1; j < m; ++j)
                acc -= a[j] * r[m - j];
            const double kk = acc / err;
            std::copy(a, a + m, tmp);
            a[m] = kk;
            for (int j = 1; j < m; ++j)
                a[j] = tmp[j] - kk * tmp[m - j];
            err *= 1 - kk * kk;
            if (err <= 0)
                break;
        }
    }
    // Refits the detector's predictor to the last `n` samples, as repaired
    // (so a click just taken out doesn't bend the model).
    void fit(Channel &ch, int n)
    {
        std::vector<double> &seg = m_scratch;
        seg.resize(size_t(n));
        for (int j = 0; j < n; ++j)
            seg[size_t(j)] = ch.buffer[size_t((m_at - n + j) & m_mask)] * (0.5 - 0.5 * std::cos(2 * M_PI * (j + 0.5) / n));
        double r[kOrder + 1] = {};
        for (int lag = 0; lag <= kOrder; ++lag)
            for (int j = lag; j < n; ++j)
                r[lag] += seg[size_t(j)] * seg[size_t(j - lag)];
        levinson(r, ch.a, m_order);
    }

    float at(const Channel &ch, int64_t i) const { return ch.buffer[size_t(i & m_mask)]; }

    void repair(Channel &ch)
    {
        const int64_t from = ch.from, to = ch.to;
        const int gap = int(to - from + 1), n = m_context;
        // Autocorrelation of both sides (Hann-windowed), summed.
        double r[kOrder + 1] = {};
        std::vector<double> &seg = m_scratch;
        seg.resize(size_t(n));
        float most = 0;
        for (int side = 0; side < 2; ++side) {
            const int64_t start = side == 0 ? from - n : to + 1;
            for (int j = 0; j < n; ++j) {
                const float v = at(ch, start + j);
                most = std::max(most, std::abs(v));
                seg[size_t(j)] = v * (0.5 - 0.5 * std::cos(2 * M_PI * (j + 0.5) / n));
            }
            for (int lag = 0; lag <= kOrder; ++lag)
                for (int j = lag; j < n; ++j)
                    r[lag] += seg[size_t(j)] * seg[size_t(j - lag)];
        }
        double a[kOrder + 1];
        levinson(r, a, m_order);
        // Forward from the left, backward from the right.
        std::vector<float> &fwd = m_fwd, &bwd = m_bwd;
        fwd.assign(size_t(gap + kOrder), 0.0f);
        bwd.assign(size_t(gap + kOrder), 0.0f);
        for (int j = 0; j < kOrder; ++j) {
            fwd[size_t(j)] = at(ch, from - kOrder + j);
            bwd[size_t(gap + j)] = at(ch, to + 1 + j);
        }
        const float limit = most * 1.5f;
        for (int t = 0; t < gap; ++t) {
            double f = 0;
            for (int j = 1; j <= kOrder; ++j)
                f += a[j] * fwd[size_t(kOrder + t - j)];
            fwd[size_t(kOrder + t)] = std::clamp(float(f), -limit, limit);
        }
        for (int t = gap - 1; t >= 0; --t) {
            double b = 0;
            for (int j = 1; j <= kOrder; ++j)
                b += a[j] * bwd[size_t(t + j)];
            bwd[size_t(t)] = std::clamp(float(b), -limit, limit);
        }
        for (int t = 0; t < gap; ++t) {
            const float w = float(t + 1) / float(gap + 1);
            ch.buffer[size_t((from + t) & m_mask)] = fwd[size_t(kOrder + t)] * (1 - w) + bwd[size_t(t)] * w;
        }
    }

    Channel m_ch[2];
    bool m_speech = false;
    int m_rate = 0, m_delay = 0, m_context = 0;
    int64_t m_at = 0, m_mask = 0;
    std::vector<double> m_scratch;
    std::vector<float> m_fwd, m_bwd;
};

// ---- DeReverb -------------------------------------------------------------------------------
// Late reverberation is predicted per frequency from the sound a moment ago
// (Lebart's model): what was there 50 ms back, decayed by the room's
// reverb time, is the tail now. Each bin keeps what exceeds that
// prediction (a spectral subtraction gain with a floor, smoothed across
// neighbours and allowed to fall only so fast). Output Reverb Only plays
// the removed part.

class DeReverbNode : public AudioNode {
public:
    static int sizeFor(int rate) { return rate > 50000 ? 2048 : 1024; }

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int size = sizeFor(rate);
        if (size != m_stft.size() || rate != m_rate) {
            m_rate = rate;
            m_stft.setup(size);
            m_bins = size / 2 + 1;
            const double hopSeconds = double(m_stft.hop()) / rate;
            m_lag = std::max(1, int(std::lround(0.05 / hopSeconds)));
            m_history.assign(size_t(m_bins * (m_lag + 1)), 0.0f);
            m_smoothed.assign(size_t(m_bins), 0.0f);
            m_gain.assign(size_t(m_bins), 1.0f);
            m_raw.assign(size_t(m_bins), 1.0f);
            m_frame = 0;
        }
        const double amount = std::clamp(e.param(u"amount"_s, time) / 100, 0.0, 1.0);
        const double rt60 = std::clamp(e.param(u"decay"_s, time), 0.1, 8.0);
        const bool reverbOnly = e.param(u"reverbOnly"_s, time) >= 0.5;
        const double hopSeconds = double(m_stft.hop()) / m_rate;
        // Energy left after the lag: -60 dB per RT60.
        const float decayed = float(std::pow(10.0, -6.0 * m_lag * hopSeconds / rt60));
        const float over = float(1 + amount); // subtract a little more than predicted
        const float floor = float(dbToGain(-30 * amount));
        const float release = float(dbToGain(-60 * hopSeconds / 0.08));
        m_stft.processStereo(samples, frames, [&](std::complex<float> *l, std::complex<float> *r) {
            const int lagRow = int((m_frame + 1) % (m_lag + 1)), row = int(m_frame % (m_lag + 1));
            for (int k = 0; k < m_bins; ++k) {
                const float power = std::norm(l[k]) + std::norm(r[k]);
                float &s = m_smoothed[size_t(k)];
                s = 0.5f * s + 0.5f * power;
                const float late = decayed * m_history[size_t(lagRow * m_bins + k)];
                m_history[size_t(row * m_bins + k)] = s;
                const float g = power > 1e-20f ? 1 - over * float(amount) * late / power : 1;
                m_raw[size_t(k)] = std::clamp(g, floor, 1.0f);
            }
            for (int k = 0; k < m_bins; ++k) {
                const int a = std::max(0, k - 1), b = std::min(m_bins - 1, k + 1);
                const float avg = (m_raw[size_t(a)] + m_raw[size_t(k)] + m_raw[size_t(b)]) / 3;
                float &g = m_gain[size_t(k)];
                g = std::max(std::min(avg, m_raw[size_t(k)] + 0.1f), g * release);
                g = std::min(g, 1.0f);
                const float applied = reverbOnly ? 1 - g : g;
                l[k] *= applied;
                r[k] *= applied;
            }
            ++m_frame;
        });
        m_out.set(dbToGain(e.param(u"gain"_s, time)));
        const double k = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const float g = float(m_out.next(k));
            samples[i * 2] *= g;
            samples[i * 2 + 1] *= g;
        }
    }
    void reset() override
    {
        m_stft.clear();
        std::fill(m_history.begin(), m_history.end(), 0.0f);
        std::fill(m_smoothed.begin(), m_smoothed.end(), 0.0f);
        std::fill(m_gain.begin(), m_gain.end(), 1.0f);
        m_frame = 0;
        m_out.reset();
    }
    int latency() const override { return m_stft.latency(); }

private:
    Stft m_stft;
    int m_rate = 0, m_bins = 0, m_lag = 1;
    int64_t m_frame = 0;
    std::vector<float> m_history, m_smoothed, m_gain, m_raw;
    Smoothed m_out;
};

// ---- DeHiss ---------------------------------------------------------------------------------
// Broadband hiss (tape, preamps, a camera's own noise) is a steady floor
// in the upper bands. Each bin's floor is followed by minimum statistics
// (Martin's method): the least of its smoothed power over the last 1.5 s,
// kept as six quarter-second minima, so it settles on the noise between
// words and notes without a profile and follows noise that changes.
// Bins near that floor (raised by Sensitivity) are turned down by up to
// Reduction, a Wiener-style gain smoothed across neighbours and allowed to
// fall only so fast (no musical noise). Only the band from Frequency up is
// touched, faded in over the octave below. Output Hiss Only plays what is
// taken away.

class DeHissNode : public AudioNode {
public:
    static int sizeFor(int rate) { return rate > 50000 ? 2048 : 1024; }

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int size = sizeFor(rate);
        if (size != m_stft.size() || rate != m_rate) {
            m_rate = rate;
            m_stft.setup(size);
            m_bins = size / 2 + 1;
            m_smoothed.assign(size_t(m_bins), 0.0f);
            m_slow.assign(size_t(m_bins), 0.0f);
            m_part.assign(size_t(m_bins), 0.0f);
            m_windows.assign(size_t(m_bins * kWindows), std::numeric_limits<float>::max());
            m_gain.assign(size_t(m_bins), 1.0f);
            m_raw.assign(size_t(m_bins), 1.0f);
            m_weight.assign(size_t(m_bins), 0.0f);
            m_from = -1;
            m_partFrames = std::max(1, int(std::lround(0.25 * rate / m_stft.hop())));
            m_frames = m_inPart = m_window = 0;
        }
        const double from = std::clamp(e.param(u"frequency"_s, time), 500.0, 16000.0);
        if (from != m_from) {
            m_from = from;
            for (int k = 0; k < m_bins; ++k) {
                const double hz = double(k) * rate / size;
                // 0 an octave under Frequency, 1 at it, smooth between.
                const double x = hz <= 0 ? 0 : std::clamp(std::log2(hz / from) + 1, 0.0, 1.0);
                m_weight[size_t(k)] = float(0.5 - 0.5 * std::cos(M_PI * x));
            }
        }
        const float least = float(dbToGain(-std::clamp(e.param(u"reduction"_s, time), 0.0, 40.0)));
        // The floor found by minima sits under the noise's mean, by about
        // 3 dB at this smoothing; Sensitivity adds 0..12 dB on top.
        const float over = float(std::pow(10.0, (3 + 0.12 * std::clamp(e.param(u"sensitivity"_s, time), 0.0, 100.0)) / 10));
        const bool hissOnly = e.param(u"hissOnly"_s, time) >= 0.5;
        const double hopSeconds = double(m_stft.hop()) / m_rate;
        const float release = float(dbToGain(-60 * hopSeconds / 0.15));
        m_stft.processStereo(samples, frames, [&](std::complex<float> *l, std::complex<float> *r) {
            const bool endOfPart = m_inPart + 1 >= m_partFrames;
            for (int k = 0; k < m_bins; ++k) {
                const float power = std::norm(l[k]) + std::norm(r[k]);
                // The floor follows a well-smoothed power (its minima stay
                // near the noise's mean); the gain compares a quicker one.
                float &slow = m_slow[size_t(k)], &s = m_smoothed[size_t(k)];
                slow = m_frames ? 0.9f * slow + 0.1f * power : power;
                s = m_frames ? 0.5f * s + 0.5f * power : power;
                float &part = m_part[size_t(k)];
                part = m_inPart ? std::min(part, slow) : slow;
                float f = part;
                for (int w = 0; w < kWindows; ++w)
                    f = std::min(f, m_windows[size_t(w * m_bins + k)]);
                if (endOfPart)
                    m_windows[size_t(m_window * m_bins + k)] = part;
                const float g = s > 1e-24f ? 1 - over * f / s : 1;
                m_raw[size_t(k)] = std::clamp(g, least, 1.0f);
            }
            for (int k = 0; k < m_bins; ++k) {
                const int a = std::max(0, k - 2), b = std::min(m_bins - 1, k + 2);
                float sum = 0;
                for (int j = a; j <= b; ++j)
                    sum += m_raw[size_t(j)];
                float &g = m_gain[size_t(k)];
                g = std::min(1.0f, std::max(sum / float(b - a + 1), g * release));
                const float w = m_weight[size_t(k)];
                const float applied = 1 - w * (1 - g);
                const float out = hissOnly ? 1 - applied : applied;
                l[k] *= out;
                r[k] *= out;
            }
            ++m_frames;
            if (endOfPart) {
                m_inPart = 0;
                m_window = (m_window + 1) % kWindows;
            } else {
                ++m_inPart;
            }
        });
    }
    void reset() override
    {
        m_stft.clear();
        std::fill(m_smoothed.begin(), m_smoothed.end(), 0.0f);
        std::fill(m_slow.begin(), m_slow.end(), 0.0f);
        std::fill(m_windows.begin(), m_windows.end(), std::numeric_limits<float>::max());
        std::fill(m_gain.begin(), m_gain.end(), 1.0f);
        m_frames = m_inPart = m_window = 0;
    }
    int latency() const override { return m_stft.latency(); }

private:
    static constexpr int kWindows = 6; // of a quarter second: the floor is the least of 1.5 s
    Stft m_stft;
    int m_rate = 0, m_bins = 0, m_partFrames = 1, m_inPart = 0, m_window = 0;
    int64_t m_frames = 0;
    double m_from = -1;
    std::vector<float> m_smoothed, m_slow, m_part, m_windows, m_gain, m_raw, m_weight;
};

// ---- Wind Noise Reduction and DePlosive ------------------------------------------------------
// Both are bursts in the low band. The sound is split at Frequency
// (Linkwitz-Riley, so the bands sum flat); the low band is allowed to be
// only so loud next to the band above, and whatever it has beyond that is
// turned down, by at most Reduction. Wind is also told apart by how little
// the two microphones agree: buffeting is uncorrelated, a bass note is
// not, so correlated lows earn up to 12 dB more room. Plosives are told by
// their onset: the low band jumping 6 dB over its own recent level, caught
// with 1 ms attack. A few milliseconds of lookahead lets the gain be down
// when the burst arrives. Output Removed Only plays what is taken away.

class LowBurstNode : public AudioNode {
public:
    explicit LowBurstNode(bool plosive) : m_plosive(plosive) {}
    static int lookFor(bool plosive, int rate) { return int((plosive ? 0.003 : 0.01) * rate); }

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const double frequency = std::clamp(e.param(u"frequency"_s, time), 40.0, 500.0);
        if (rate != m_rate || frequency != m_frequency) {
            if (rate != m_rate) {
                m_look = lookFor(m_plosive, rate);
                m_low.resize(size_t(m_look) + 2);
                m_high.resize(size_t(m_look) + 2);
                m_split.clear();
            }
            m_rate = rate;
            m_frequency = frequency;
            m_split.design(frequency, rate);
        }
        const float least = float(dbToGain(-std::clamp(e.param(u"reduction"_s, time), 0.0, 40.0)));
        const double sensitivity = std::clamp(e.param(u"sensitivity"_s, time), 0.0, 100.0);
        // How loud the lows may be next to the highs: +12 dB at 0 down to -12 dB at 100.
        const double room = dbToGain(12 - 0.24 * sensitivity);
        const bool removedOnly = e.param(u"removedOnly"_s, time) >= 0.5;
        const double att = coefficient(m_plosive ? 1 : 10, rate), rel = coefficient(m_plosive ? 40 : 150, rate);
        const double slow = coefficient(300, rate), corrK = coefficient(50, rate);
        const double gAtt = coefficient(m_plosive ? 0.5 : 5, rate), gRel = coefficient(m_plosive ? 60 : 250, rate);
        for (int i = 0; i < frames; ++i) {
            float lo[2], hi[2];
            for (int c = 0; c < 2; ++c)
                m_split.run(samples[i * 2 + c], c, lo[c], hi[c]);
            const double lowLevel = std::sqrt(0.5 * (double(lo[0]) * lo[0] + double(lo[1]) * lo[1]));
            const double highLevel = std::sqrt(0.5 * (double(hi[0]) * hi[0] + double(hi[1]) * hi[1]));
            const double lowEnv = m_lowEnv.run(lowLevel, att, rel);
            const double highEnv = m_highEnv.run(highLevel, att, m_plosive ? coefficient(120, rate) : rel);
            double allowed = room * highEnv;
            bool bursting = true;
            if (m_plosive) {
                m_lowSlow = lowEnv + (m_lowSlow - lowEnv) * slow;
                bursting = lowEnv > 2 * m_lowSlow;
            } else {
                m_lr = double(lo[0]) * lo[1] + (m_lr - double(lo[0]) * lo[1]) * corrK;
                m_ll = double(lo[0]) * lo[0] + (m_ll - double(lo[0]) * lo[0]) * corrK;
                m_rr = double(lo[1]) * lo[1] + (m_rr - double(lo[1]) * lo[1]) * corrK;
                const double corr = m_ll * m_rr > 1e-24 ? std::clamp(m_lr / std::sqrt(m_ll * m_rr), 0.0, 1.0) : 0.0;
                allowed *= 1 + 3 * corr;
            }
            double target = 1;
            if (bursting && lowEnv > 1e-7 && lowEnv > allowed)
                target = std::max(double(least), allowed / lowEnv);
            m_gain = target + (m_gain - target) * (target < m_gain ? gAtt : gRel);
            m_low.write(lo[0], lo[1]);
            m_high.write(hi[0], hi[1]);
            const float g = float(m_gain);
            for (int c = 0; c < 2; ++c) {
                const float l = m_low.read(c, m_look), h = m_high.read(c, m_look);
                samples[i * 2 + c] = removedOnly ? l * (1 - g) : l * g + h;
            }
            m_low.advance();
            m_high.advance();
        }
    }
    void reset() override
    {
        m_split.clear();
        m_low.clear();
        m_high.clear();
        m_lowEnv = {};
        m_highEnv = {};
        m_lowSlow = m_lr = m_ll = m_rr = 0;
        m_gain = 1;
    }
    int latency() const override { return m_look; }

private:
    bool m_plosive;
    int m_rate = 0, m_look = 0;
    double m_frequency = 0, m_lowSlow = 0, m_lr = 0, m_ll = 0, m_rr = 0, m_gain = 1;
    Lr4Split m_split;
    DelayLine m_low, m_high;
    Follower m_lowEnv, m_highEnv;
};

// ---- DeBreath -------------------------------------------------------------------------------
// A breath is quiet next to the words around it and breathy: more of it
// above 1 kHz than below, where voiced sound keeps its weight. The level is
// held against the loudest speech of the last couple of seconds; a stretch
// that is under it by Sensitivity's margin (12 to 30 dB) yet not silence,
// and leans to the highs, is turned down by Reduction, with 10 ms of
// lookahead so it is down when the breath starts. Output Breaths Only
// plays what is taken away.

class DeBreathNode : public AudioNode {
public:
    static int lookFor(int rate) { return int(0.01 * rate); }

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate) {
            m_rate = rate;
            m_look = lookFor(rate);
            m_delay.resize(size_t(m_look) + 2);
            m_split.design(1000, rate);
        }
        const double least = dbToGain(-std::clamp(e.param(u"reduction"_s, time), 0.0, 40.0));
        const double margin = 30 - 0.18 * std::clamp(e.param(u"sensitivity"_s, time), 0.0, 100.0);
        const double under = std::pow(10.0, -margin / 10); // in power
        const bool breathsOnly = e.param(u"breathsOnly"_s, time) >= 0.5;
        const double k = coefficient(15, rate), peakAtt = coefficient(1, rate), peakRel = coefficient(2000, rate);
        const double gAtt = coefficient(10, rate), gRel = coefficient(80, rate);
        for (int i = 0; i < frames; ++i) {
            const float l = samples[i * 2], r = samples[i * 2 + 1];
            float lo, hi;
            m_split.run(0.5f * (l + r), 0, lo, hi);
            m_lowPower = double(lo) * lo + (m_lowPower - double(lo) * lo) * k;
            m_highPower = double(hi) * hi + (m_highPower - double(hi) * hi) * k;
            const double total = m_lowPower + m_highPower;
            m_peak.run(total, peakAtt, peakRel);
            const bool breath = total > 1e-9 && total > m_peak.env * 1e-6 && total < m_peak.env * under && m_highPower > m_lowPower;
            const double target = breath ? least : 1.0;
            m_gain = target + (m_gain - target) * (target < m_gain ? gAtt : gRel);
            m_delay.write(l, r);
            const float g = float(m_gain);
            for (int c = 0; c < 2; ++c) {
                const float x = m_delay.read(c, m_look);
                samples[i * 2 + c] = breathsOnly ? x * (1 - g) : x * g;
            }
            m_delay.advance();
        }
    }
    void reset() override
    {
        m_split.clear();
        m_delay.clear();
        m_peak = {};
        m_lowPower = m_highPower = 0;
        m_gain = 1;
    }
    int latency() const override { return m_look; }

private:
    int m_rate = 0, m_look = 0;
    double m_lowPower = 0, m_highPower = 0, m_gain = 1;
    Lr4Split m_split;
    DelayLine m_delay;
    Follower m_peak;
};

// ---- DeCrackle ------------------------------------------------------------------------------
// Vinyl crackle is a dense spray of clicks a sample or two wide, too many
// and too small for the click remover's repair. Above 2.5 kHz each sample
// is held against the median of the five around it; one that stands out
// from that median by more than Sensitivity's multiple of the band's
// typical level is a crackle, and the sample becomes the median of the
// five sound samples around it (on any rising or falling stretch that is
// the sample itself, so music passes unchanged). Two samples of delay.

class DeCrackleNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate) {
            m_rate = rate;
            m_split.design(std::min(2500.0, rate * 0.2), rate);
            reset();
        }
        const float factor = float(8 - 0.06 * std::clamp(e.param(u"sensitivity"_s, time), 0.0, 100.0));
        const bool crackleOnly = e.param(u"crackleOnly"_s, time) >= 0.5;
        const float k = float(coefficient(5, rate));
        for (int i = 0; i < frames; ++i) {
            for (int c = 0; c < 2; ++c) {
                Channel &ch = m_ch[c];
                const float x = samples[i * 2 + c];
                float lo, hi;
                m_split.run(x, c, lo, hi);
                std::copy(ch.high + 1, ch.high + 5, ch.high);
                ch.high[4] = hi;
                std::copy(ch.dry + 1, ch.dry + 5, ch.dry);
                ch.dry[4] = x;
                float sorted[5];
                std::copy(ch.high, ch.high + 5, sorted);
                std::nth_element(sorted, sorted + 2, sorted + 5);
                const float median = sorted[2], centre = ch.high[2];
                const float dev = std::abs(centre - median);
                const bool crackle = ch.warm > 64 && dev > factor * ch.level && dev > 1e-4f;
                // A crackle barely moves the level, so the next is still seen.
                const float sample = std::abs(centre);
                ch.level = k * ch.level + (1 - k) * std::min(sample, 3 * ch.level + 1e-6f);
                if (ch.warm <= 64)
                    ++ch.warm;
                float fix = 0;
                if (crackle) {
                    std::copy(ch.dry, ch.dry + 5, sorted);
                    std::nth_element(sorted, sorted + 2, sorted + 5);
                    fix = ch.dry[2] - sorted[2];
                }
                samples[i * 2 + c] = crackleOnly ? fix : ch.dry[2] - fix;
            }
        }
    }
    void reset() override
    {
        m_split.clear();
        for (auto &ch : m_ch)
            ch = {};
    }
    int latency() const override { return 2; }

private:
    struct Channel {
        float high[5] = {}, dry[5] = {}, level = 0;
        int warm = 0;
    };
    int m_rate = 0;
    Lr4Split m_split;
    Channel m_ch[2];
};

// ---- Noise Reduction ------------------------------------------------------------------------
// Audacity's way: a noise profile (captured from a stretch of noise alone,
// or learnt from the quietest second heard so far) says how loud the noise
// is in each band. A bin whose level, taken as the median of three frames
// so a single spike can't fool it, stays under the profile raised by
// Sensitivity is noise and drops by Noise Reduction; anything above passes.
// Gains then spread over Frequency Smoothing bands (a geometric mean),
// rise ahead of each sound by Attack (the output runs that much later) and
// fall back over Release. Residue plays what was taken away.

class NoiseReductionNode : public AudioNode {
public:
    static int attackFrames(const Effect &e, double time, int rate)
    {
        const int hop = noiseprofile::sizeFor(rate) / 4;
        return std::clamp(int(std::lround(e.param(u"attack"_s, time) * 0.001 * rate / hop)), 0, 12);
    }
    static int latencyFor(const Effect &e, double time, int rate)
    {
        const int size = noiseprofile::sizeFor(rate);
        return size + (1 + attackFrames(e, time, rate)) * (size / 4);
    }

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int size = noiseprofile::sizeFor(rate);
        if (size != m_stft.size() || rate != m_rate) {
            m_rate = rate;
            m_stft.setup(size);
            m_bins = size / 2 + 1;
            m_text = QString();
            m_raw.assign(size_t(m_bins * kRing), 1.0f);
            m_power.assign(size_t(m_bins * kRing), 0.0f);
            m_spectra.assign(size_t(m_bins * kRing * 2), {});
            m_gain.assign(size_t(m_bins), 1.0f);
            m_logGain.assign(size_t(m_bins), 0.0f);
            m_learnSum.assign(size_t(m_bins), 0.0f);
            m_learnt.clear();
            m_frame = 0;
            m_bestTotal = -1;
            m_learnCount = 0;
        }
        const QString text = e.strings.value(u"profile"_s).toString();
        if (text != m_text) {
            m_text = text;
            m_profile = noiseprofile::decode(text, size, rate);
        }
        const int hop = m_stft.hop();
        const float reduce = float(dbToGain(-std::clamp(e.param(u"reduction"_s, time), 0.0, 48.0)));
        const float sensitivity = float(std::pow(10.0, std::clamp(e.param(u"sensitivity"_s, time), 0.0, 24.0) / 10));
        const int smoothing = std::clamp(int(e.param(u"smoothing"_s, time)), 0, 12);
        const int attack = std::min(attackFrames(e, time, rate), kRing - 3);
        m_attack = attack;
        const double hopSeconds = double(hop) / rate;
        const float attackK = float(std::pow(double(reduce), 1.0 / std::max(1, attack)));
        const float releaseK = float(std::pow(double(reduce), hopSeconds / std::max(0.005, e.param(u"release"_s, time) * 0.001)));
        const bool residue = e.param(u"mode"_s, time) >= 0.5;
        const int learnFrames = std::max(1, int(1.0 / hopSeconds));
        m_stft.processStereo(samples, frames, [&](std::complex<float> *l, std::complex<float> *r) {
            const int64_t t = m_frame++;
            const int row = int(t % kRing);
            std::complex<float> *keep = &m_spectra[size_t(row * m_bins * 2)];
            std::copy(l, l + m_bins, keep);
            std::copy(r, r + m_bins, keep + m_bins);
            float *power = &m_power[size_t(row * m_bins)];
            double total = 0;
            for (int k = 0; k < m_bins; ++k) {
                power[k] = 0.5f * (std::norm(l[k]) + std::norm(r[k]));
                total += power[k];
            }
            // Without a captured profile, the quietest second so far (not
            // digital silence) is the noise; the bar rises slowly so a
            // change of noise is picked up again.
            if (m_profile.empty() && t >= 4) {
                for (int k = 0; k < m_bins; ++k)
                    m_learnSum[size_t(k)] += power[k];
                m_learnTotal += total;
                if (++m_learnCount >= learnFrames) {
                    if (m_learnTotal > 1e-12 * m_bins * learnFrames && (m_bestTotal < 0 || m_learnTotal <= m_bestTotal)) {
                        m_bestTotal = m_learnTotal;
                        m_learnt.resize(size_t(m_bins));
                        for (int k = 0; k < m_bins; ++k)
                            m_learnt[size_t(k)] = m_learnSum[size_t(k)] / float(m_learnCount);
                    } else if (m_bestTotal > 0) {
                        m_bestTotal *= 1.05;
                    }
                    std::fill(m_learnSum.begin(), m_learnSum.end(), 0.0f);
                    m_learnTotal = 0;
                    m_learnCount = 0;
                }
            }
            const std::vector<float> &noise = m_profile.empty() ? m_learnt : m_profile;
            // Classify frame t-1 by the median of frames t-2, t-1 and t.
            if (t >= 1) {
                const float *p0 = &m_power[size_t(((t + kRing - 2) % kRing) * m_bins)];
                const float *p1 = &m_power[size_t(((t + kRing - 1) % kRing) * m_bins)];
                float *raw = &m_raw[size_t(((t + kRing - 1) % kRing) * m_bins)];
                for (int k = 0; k < m_bins; ++k) {
                    if (noise.empty()) {
                        raw[k] = 1;
                        continue;
                    }
                    const float a = t >= 2 ? p0[k] : p1[k], b = p1[k], c = power[k];
                    const float median = std::max(std::min(a, b), std::min(std::max(a, b), c));
                    raw[k] = median > noise[size_t(k)] * sensitivity ? 1.0f : reduce;
                }
            }
            // The frame going out: Attack frames behind the newest classified.
            const int64_t out = t - 1 - attack;
            if (out < 0) {
                std::fill(l, l + m_bins, std::complex<float>());
                std::fill(r, r + m_bins, std::complex<float>());
                return;
            }
            const float *rawOut = &m_raw[size_t((out % kRing) * m_bins)];
            for (int k = 0; k < m_bins; ++k) {
                float g = rawOut[k];
                float ahead = attackK;
                for (int j = 1; j <= attack; ++j, ahead *= attackK)
                    g = std::max(g, m_raw[size_t(((out + j) % kRing) * m_bins + k)] * ahead);
                g = std::max(g, m_gain[size_t(k)] * releaseK);
                m_gain[size_t(k)] = g;
                m_logGain[size_t(k)] = std::log(std::max(g, 1e-6f));
            }
            const std::complex<float> *sent = &m_spectra[size_t((out % kRing) * m_bins * 2)];
            for (int k = 0; k < m_bins; ++k) {
                float g = m_gain[size_t(k)];
                if (smoothing > 0) {
                    const int a = std::max(0, k - smoothing), b = std::min(m_bins - 1, k + smoothing);
                    float sum = 0;
                    for (int j = a; j <= b; ++j)
                        sum += m_logGain[size_t(j)];
                    g = std::exp(sum / float(b - a + 1));
                }
                const float apply = residue ? 1 - g : g;
                l[k] = sent[k] * apply;
                r[k] = sent[m_bins + k] * apply;
            }
        });
    }
    void reset() override
    {
        m_stft.clear();
        std::fill(m_raw.begin(), m_raw.end(), 1.0f);
        std::fill(m_power.begin(), m_power.end(), 0.0f);
        std::fill(m_gain.begin(), m_gain.end(), 1.0f);
        m_frame = 0;
        // What it learnt stays: a seek shouldn't forget the noise.
        std::fill(m_learnSum.begin(), m_learnSum.end(), 0.0f);
        m_learnTotal = 0;
        m_learnCount = 0;
    }
    int latency() const override { return m_stft.size() + (1 + m_attack) * m_stft.hop(); }

private:
    static constexpr int kRing = 16;
    Stft m_stft;
    int m_rate = 0, m_bins = 0, m_attack = 0, m_learnCount = 0;
    int64_t m_frame = 0;
    QString m_text;
    std::vector<float> m_profile, m_learnt, m_learnSum, m_raw, m_power, m_gain, m_logGain;
    std::vector<std::complex<float>> m_spectra;
    double m_learnTotal = 0, m_bestTotal = -1;
};

}

std::unique_ptr<AudioNode> makeRestoreNode(const QString &type)
{
    if (type == "dehummer")
        return std::make_unique<DeHummerNode>();
    if (type == "declick")
        return std::make_unique<ClickRemoverNode>();
    if (type == "dereverb")
        return std::make_unique<DeReverbNode>();
    if (type == "noiseReduction")
        return std::make_unique<NoiseReductionNode>();
    if (type == "mouthDeclick")
        return std::make_unique<ClickRemoverNode>(true);
    if (type == "dehiss")
        return std::make_unique<DeHissNode>();
    if (type == "windReduction")
        return std::make_unique<LowBurstNode>(false);
    if (type == "deplosive")
        return std::make_unique<LowBurstNode>(true);
    if (type == "debreath")
        return std::make_unique<DeBreathNode>();
    if (type == "decrackle")
        return std::make_unique<DeCrackleNode>();
    return nullptr;
}

int restoreLatency(const Effect &e, double time, int rate)
{
    if (e.type == "declick" || e.type == "mouthDeclick")
        return ClickRemoverNode::delayFor(rate);
    if (e.type == "dehiss")
        return DeHissNode::sizeFor(rate);
    if (e.type == "windReduction" || e.type == "deplosive")
        return LowBurstNode::lookFor(e.type == "deplosive", rate);
    if (e.type == "debreath")
        return DeBreathNode::lookFor(rate);
    if (e.type == "decrackle")
        return 2;
    if (e.type == "dereverb")
        return DeReverbNode::sizeFor(rate);
    if (e.type == "noiseReduction")
        return NoiseReductionNode::latencyFor(e, time, rate);
    return 0;
}

namespace noiseprofile {

std::vector<float> measure(const float *samples, int frames, int rate)
{
    const int size = sizeFor(rate), bins = size / 2 + 1;
    Stft stft;
    stft.setup(size);
    std::vector<double> sum(size_t(bins), 0.0);
    int count = 0, seen = 0;
    std::vector<float> chunk(size_t(std::min(frames, 4096)) * 2);
    for (int at = 0; at < frames; at += 4096) {
        const int n = std::min(4096, frames - at);
        std::copy(samples + size_t(at) * 2, samples + size_t(at + n) * 2, chunk.begin());
        stft.processStereo(chunk.data(), n, [&](std::complex<float> *l, std::complex<float> *r) {
            if (++seen <= 4) // still filling
                return;
            for (int k = 0; k < bins; ++k)
                sum[size_t(k)] += 0.5 * (std::norm(l[k]) + std::norm(r[k]));
            ++count;
        });
    }
    if (count < 2)
        return {};
    std::vector<float> profile(static_cast<size_t>(bins));
    double total = 0;
    for (int k = 0; k < bins; ++k) {
        profile[size_t(k)] = float(sum[size_t(k)] / count / size);
        total += profile[size_t(k)];
    }
    if (total < 1e-16)
        return {};
    return profile;
}

// "nr1:<rate>:<bins>:" then one byte per bin, base64: 2/3 dB steps from
// -200 dB.
QString encode(const std::vector<float> &profile, int rate)
{
    QByteArray bytes(qsizetype(profile.size()), '\0');
    for (size_t k = 0; k < profile.size(); ++k) {
        const double db = 10 * std::log10(std::max(double(profile[k]), 1e-20));
        bytes[qsizetype(k)] = char(std::clamp(int(std::lround((db + 200) * 1.5)), 0, 255));
    }
    return u"nr1:%1:%2:"_s.arg(rate).arg(profile.size()) + QString::fromLatin1(bytes.toBase64());
}

std::vector<float> decode(const QString &text, int size, int rate)
{
    const QStringList parts = text.split(u':');
    if (parts.size() != 4 || parts[0] != u"nr1"_s)
        return {};
    const int fromRate = parts[1].toInt(), fromBins = parts[2].toInt();
    const QByteArray bytes = QByteArray::fromBase64(parts[3].toLatin1());
    if (fromRate <= 0 || fromBins < 2 || bytes.size() != fromBins)
        return {};
    std::vector<float> source(static_cast<size_t>(fromBins));
    for (int k = 0; k < fromBins; ++k)
        source[size_t(k)] = float(std::pow(10.0, (uint8_t(bytes[k]) / 1.5 - 200) / 10));
    // Bin k at `rate` is k * rate / size Hz; read the source there.
    const int bins = size / 2 + 1;
    const double fromSize = double(fromBins - 1) * 2;
    std::vector<float> out(static_cast<size_t>(bins));
    for (int k = 0; k < bins; ++k) {
        const double hz = double(k) * rate / size;
        const double at = std::min(hz * fromSize / fromRate, double(fromBins - 1));
        const int i = int(at);
        const double f = at - i;
        const float v = i + 1 < fromBins ? float(source[size_t(i)] * (1 - f) + source[size_t(i + 1)] * f) : source[size_t(i)];
        out[size_t(k)] = v * float(size);
    }
    return out;
}

}
