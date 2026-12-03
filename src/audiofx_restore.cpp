// Restoration: DeHummer, Automatic Click Remover and DeReverb.
#include "audiorack.h"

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

}

std::unique_ptr<AudioNode> makeRestoreNode(const QString &type)
{
    if (type == "dehummer")
        return std::make_unique<DeHummerNode>();
    if (type == "declick")
        return std::make_unique<ClickRemoverNode>();
    if (type == "dereverb")
        return std::make_unique<DeReverbNode>();
    return nullptr;
}

int restoreLatency(const QString &type, int rate)
{
    if (type == "declick")
        return ClickRemoverNode::delayFor(rate);
    if (type == "dereverb")
        return DeReverbNode::sizeFor(rate);
    return 0;
}
