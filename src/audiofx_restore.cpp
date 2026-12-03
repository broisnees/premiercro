// Restoration: DeHummer, Automatic Click Remover, DeReverb and Noise
// Reduction (with a captured noise profile).
#include "audiorack.h"

#include <QByteArray>

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

// ---- DeHummer -----------------------------------------------------------------------------
// Notches on the mains frequency and its harmonics, each the same width in
// hertz (so the high harmonics stay as narrow as the fundamental). Auto
// listens to how much energy sits on the 50 Hz and the 60 Hz series and
// follows whichever is stronger. Output Hum Only plays what is taken away.

class DeHummerNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int choice = std::clamp(int(e.param(u"frequency"_s, time)), 0, 2);
        if (choice == 2)
            detect(samples, frames, rate);
        const double base = choice == 0 ? 50 : choice == 1 ? 60 : m_auto;
        const int harmonics = std::clamp(int(e.param(u"harmonics"_s, time)), 1, kMax);
        const double depth = -std::abs(e.param(u"reduction"_s, time));
        const double width = std::clamp(e.param(u"width"_s, time), 0.2, 20.0);
        const bool humOnly = e.param(u"humOnly"_s, time) >= 0.5;
        m_count = 0;
        for (int h = 1; h <= harmonics; ++h) {
            const double hz = base * h;
            if (hz >= rate * 0.45)
                break;
            const double design[4] = {hz, depth, hz / width, double(rate)};
            Biquad &f = m_notch[size_t(m_count)];
            double *was = m_designed[size_t(m_count)];
            if (!std::equal(design, design + 4, was)) {
                f.design(Peak, hz, depth, hz / width, rate);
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
    std::array<Biquad, kMax> m_notch;
    double m_designed[kMax][4] = {};
    int m_count = 0;
    std::array<Biquad, 6> m_probe;
    int m_probeRate = 0, m_seen = 0;
    std::array<double, 2> m_energy{};
    double m_auto = 50;
};

// ---- Automatic Click Remover ----------------------------------------------------------------
// A click is a burst the signal's own movement can't explain: the second
// difference (a steep high-pass) jumps far above its running level. Each
// click's span, up to Max Click Width long, is rebuilt from the sound on
// both sides: a linear predictor (order 16, fitted to the context before
// and after) runs forward from the left and backward from the right, and
// the two cross-fade over the gap, the way restoration tools interpolate.
// The output runs a few milliseconds late so the right side is there.

class ClickRemoverNode : public AudioNode {
public:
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
        const double k = std::exp(-1.0 / (0.05 * rate));
        for (int i = 0; i < frames; ++i) {
            for (int c = 0; c < 2; ++c) {
                Channel &ch = m_ch[c];
                const float x = samples[i * 2 + c];
                ch.buffer[size_t(m_at & m_mask)] = x;
                ch.original[size_t(m_at & m_mask)] = x;
                const float e2 = x - 2 * ch.original[size_t((m_at - 1) & m_mask)] + ch.original[size_t((m_at - 2) & m_mask)];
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
        }
        m_at = 0;
    }
    int latency() const override { return m_delay; }

private:
    struct Channel {
        std::vector<float> buffer, original;
        double level = 0;
        int64_t seen = 0, from = 0, to = 0, coolUntil = 0;
        bool active = false;
    };
    static constexpr int kOrder = 16;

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
        double a[kOrder + 1] = {};
        if (r[0] > 1e-12) {
            r[0] *= 1.0001; // a touch of white noise keeps it stable
            // Levinson–Durbin: x[t] ≈ Σ a[j] x[t-j].
            double err = r[0], tmp[kOrder + 1];
            for (int m = 1; m <= kOrder; ++m) {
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
    return nullptr;
}

int restoreLatency(const Effect &e, double time, int rate)
{
    if (e.type == "declick")
        return ClickRemoverNode::delayFor(rate);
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
