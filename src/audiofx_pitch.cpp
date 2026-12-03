// Time and pitch: the Pitch Shifter, a phase vocoder, the Formant
// Shifter, and Pitch Correction (detection driving the Pitch Shifter).
#include "audiorack.h"

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

// ---- Pitch Shifter ---------------------------------------------------------------------------
// Each STFT bin's true frequency comes from how far its phase moved since
// the last frame. Each spectral peak's region moves rigidly to the bin
// nearest its frequency times the ratio, keeping its shape and its phases
// relative to the peak, while the peak's phase runs on at the new frequency
// (Laroche and Dolson's phase-locked pitch shifting). With
// formants preserved, the spectral envelope (a smoothed magnitude) stays
// where it was and only the harmonics under it move, so a voice keeps its
// character. Precision trades latency for clarity (1024, 2048 or 4096
// samples at 48 kHz, eight frames per frame length).

class PitchShifterNode : public AudioNode {
public:
    // Frames per frame length: 8 by default; Pitch Correction, whose shifts
    // are a semitone or less, gets by with 4 at half the cost.
    void setOverlap(int overlap) { m_overlap = overlap; }
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        static const int sizes[3] = {1024, 2048, 4096};
        int size = sizes[std::clamp(int(e.param(u"precision"_s, time)), 0, 2)];
        if (rate > 50000)
            size *= 2;
        if (size != m_stft.size() || m_stft.hop() * m_overlap != size) {
            m_stft.setup(size, m_overlap);
            const int bins = size / 2 + 1;
            for (auto &c : m_ch) {
                c.lastPhase.assign(size_t(bins), 0.0f);
                c.sumPhase.assign(size_t(bins), 0.0f);
                c.prevSum.assign(size_t(bins), 0.0f);
            }
            m_out.assign(size_t(bins), {});
            m_peaks.reserve(size_t(bins));
            m_mag.assign(size_t(bins), 0.0f);
            m_freq.assign(size_t(bins), 0.0f);
            m_env.assign(size_t(bins), 0.0f);
        }
        const double ratio = std::exp2((e.param(u"semitones"_s, time) + e.param(u"cents"_s, time) / 100) / 12);
        const bool formants = e.param(u"formant"_s, time) >= 0.5;
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        const int n = m_stft.size(), hop = m_stft.hop(), bins = n / 2 + 1;
        const double expected = 2 * M_PI * hop / n; // phase advance per hop for bin 1
        // Keep the dry path in step with the STFT's delay, for the mix.
        m_dry.resize(size_t(n) + 8);
        std::vector<float> &dry = m_dryScratch;
        dry.assign(samples, samples + size_t(frames) * 2);
        auto shift = [&](std::complex<float> *spectrum, Channel &ch) {
            for (int k = 0; k < bins; ++k) {
                const float mag = std::abs(spectrum[k]), phase = std::arg(spectrum[k]);
                double delta = phase - ch.lastPhase[size_t(k)] - k * expected;
                ch.lastPhase[size_t(k)] = phase;
                delta -= 2 * M_PI * std::round(delta / (2 * M_PI));
                m_mag[size_t(k)] = mag;
                m_freq[size_t(k)] = float(k + delta / expected); // in bins
            }
            if (formants) {
                // The envelope: magnitudes averaged over a band that widens
                // with frequency (about a sixth of an octave, at least 3 bins).
                for (int k = 0; k < bins; ++k) {
                    const int w = std::max(3, k / 12);
                    float sum = 0;
                    const int a = std::max(0, k - w), b = std::min(bins - 1, k + w);
                    for (int j = a; j <= b; ++j)
                        sum += m_mag[size_t(j)];
                    m_env[size_t(k)] = sum / float(b - a + 1) + 1e-9f;
                }
            }
            // Peaks of the analysis spectrum, and the region each owns (to
            // the lowest point between it and the next peak).
            m_peaks.clear();
            for (int k = 1; k + 1 < bins; ++k) {
                const float m = m_mag[size_t(k)];
                if (m > 1e-7f && m >= m_mag[size_t(k - 1)] && m > m_mag[size_t(k + 1)]
                    && (k < 2 || m >= m_mag[size_t(k - 2)]) && (k + 2 >= bins || m > m_mag[size_t(k + 2)]))
                    m_peaks.push_back(k);
            }
            std::fill(m_out.begin(), m_out.end(), std::complex<float>());
            std::fill(ch.sumPhase.begin(), ch.sumPhase.end(), 0.0f);
            for (size_t p = 0; p < m_peaks.size(); ++p) {
                const int kp = m_peaks[p];
                int from = 0, to = bins - 1;
                if (p > 0) { // the trough between this peak and the one before
                    from = m_peaks[p - 1] + 1;
                    for (int k = from; k < kp; ++k)
                        if (m_mag[size_t(k)] < m_mag[size_t(from)]) from = k;
                }
                if (p + 1 < m_peaks.size()) {
                    to = kp;
                    for (int k = kp; k < m_peaks[p + 1]; ++k)
                        if (m_mag[size_t(k)] < m_mag[size_t(to)]) to = k;
                    --to;
                    to = std::max(to, kp);
                }
                // The whole region moves by a whole number of bins, keeping
                // its shape and its phases relative to the peak; the peak's
                // phase runs on at its shifted frequency.
                const int jp = int(std::lround(kp * ratio));
                const int shiftBins = jp - kp;
                if (jp <= 0 || jp >= bins)
                    continue;
                const double freq = m_freq[size_t(kp)] * ratio;
                const float peakPhase = float(std::remainder(ch.prevSum[size_t(jp)] + freq * expected, 2 * M_PI));
                const float analysisPeak = ch.lastPhase[size_t(kp)];
                for (int k = from; k <= to; ++k) {
                    const int j = k + shiftBins;
                    if (j < 0 || j >= bins)
                        continue;
                    float mag = m_mag[size_t(k)];
                    if (formants) // flatten by the source envelope, colour by the one at the destination
                        mag = mag / m_env[size_t(k)] * m_env[size_t(j)];
                    const float phase = peakPhase + ch.lastPhase[size_t(k)] - analysisPeak;
                    m_out[size_t(j)] += std::polar(mag, phase);
                    if (k == kp || ch.sumPhase[size_t(j)] == 0.0f)
                        ch.sumPhase[size_t(j)] = k == kp ? peakPhase : phase;
                }
            }
            for (int j = 0; j < bins; ++j)
                spectrum[j] = m_out[size_t(j)];
            ch.prevSum = ch.sumPhase;
        };
        if (std::abs(ratio - 1) < 1e-6 && !formants) {
            // No shift: the STFT alone, so the delay (and the mix) stay put.
            m_stft.processStereo(samples, frames, [](std::complex<float> *, std::complex<float> *) {});
        } else {
            m_stft.processStereo(samples, frames, [&](std::complex<float> *l, std::complex<float> *r) {
                shift(l, m_ch[0]);
                shift(r, m_ch[1]);
            });
        }
        const double glide = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            m_dry.write(dry[size_t(i) * 2], dry[size_t(i) * 2 + 1]);
            const double mix = m_mix.next(glide);
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = float(m_dry.read(c, n) * (1 - mix) + samples[i * 2 + c] * mix);
            m_dry.advance();
        }
    }
    void reset() override
    {
        m_stft.clear();
        for (auto &c : m_ch) {
            std::fill(c.lastPhase.begin(), c.lastPhase.end(), 0.0f);
            std::fill(c.sumPhase.begin(), c.sumPhase.end(), 0.0f);
            std::fill(c.prevSum.begin(), c.prevSum.end(), 0.0f);
        }
        m_dry.clear();
        m_mix.reset();
    }
    int latency() const override { return m_stft.size(); }

private:
    struct Channel {
        std::vector<float> lastPhase, sumPhase, prevSum;
    };
    Stft m_stft;
    Channel m_ch[2];
    std::vector<float> m_mag, m_freq, m_env, m_dryScratch;
    std::vector<int> m_peaks;
    std::vector<std::complex<float>> m_out;
    DelayLine m_dry;
    Smoothed m_mix;
    int m_overlap = 8;
};

// ---- Formant Shifter -------------------------------------------------------------------------
// A voice's character without its pitch: each frame's spectral envelope
// (the log magnitude smoothed by keeping only its first 1.8 ms of
// cepstrum, under the harmonics' spacing for any voice) is read `ratio`
// lower, so every bin is scaled by envelope(k / ratio) / envelope(k): the
// formants move up (ratio > 1) or down while the harmonics stay where they
// are. A deep male voice up 3 semitones sounds smaller; down, larger.

class FormantShifterNode : public AudioNode {
public:
    static int sizeFor(int rate) { return rate > 50000 ? 4096 : 2048; }
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int size = sizeFor(rate);
        if (size != m_stft.size() || rate != m_rate) {
            m_stft.setup(size);
            m_cepstrum.setup(size);
            m_work.assign(size_t(size), {});
            m_env.assign(size_t(size / 2 + 1), 0.0f);
            m_lifter.assign(size_t(size), 0.0f);
            // Quefrencies up to 1.8 ms (voices up to ~550 Hz keep their pitch out), tapered (a raised cosine) so the
            // envelope doesn't ripple.
            const int keep = std::max(8, int(rate * 0.0018));
            for (int q = 0; q <= keep; ++q) {
                const float w = float(0.5 + 0.5 * std::cos(M_PI * q / (keep + 1))) / float(size);
                m_lifter[size_t(q)] = w;
                if (q > 0)
                    m_lifter[size_t(size - q)] = w;
            }
            m_rate = rate;
        }
        const float ratio = float(std::exp2(std::clamp(e.param(u"shift"_s, time), -12.0, 12.0) / 12));
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const int n = size, half = n / 2;
        const bool neutral = std::abs(ratio - 1) < 1e-4f;
        m_dry.resize(size_t(n) + 8);
        m_dryScratch.assign(samples, samples + size_t(frames) * 2);
        m_stft.process(samples, frames, [&](int, std::complex<float> *spectrum) {
            if (neutral)
                return;
            // The log magnitude, mirrored, to the cepstrum and back smoothed.
            for (int k = 0; k <= half; ++k) {
                const float lm = std::log(std::abs(spectrum[k]) + 1e-9f);
                m_work[size_t(k)] = lm;
                if (k > 0 && k < half)
                    m_work[size_t(n - k)] = lm;
            }
            m_cepstrum.inverse(m_work.data());
            for (int q = 0; q < n; ++q)
                m_work[size_t(q)] = m_work[size_t(q)].real() * m_lifter[size_t(q)];
            m_cepstrum.forward(m_work.data());
            for (int k = 0; k <= half; ++k)
                m_env[size_t(k)] = m_work[size_t(k)].real();
            constexpr float most = 3.0f; // ±26 dB
            for (int k = 1; k <= half; ++k) {
                const float from = std::min(float(half), float(k) / ratio);
                const int a = int(from);
                const int b = std::min(half, a + 1);
                const float t = from - float(a);
                const float there = m_env[size_t(a)] * (1 - t) + m_env[size_t(b)] * t;
                spectrum[k] *= std::exp(std::clamp(there - m_env[size_t(k)], -most, most));
            }
        });
        const double glide = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            m_dry.write(m_dryScratch[size_t(i) * 2], m_dryScratch[size_t(i) * 2 + 1]);
            const double mix = m_mix.next(glide), out = m_output.next(glide);
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = float((m_dry.read(c, n) * (1 - mix) + samples[i * 2 + c] * mix) * out);
            m_dry.advance();
        }
    }
    void reset() override
    {
        m_stft.clear();
        m_dry.clear();
        m_mix.reset();
        m_output.reset();
    }
    int latency() const override { return m_stft.size(); }

private:
    Stft m_stft;
    Fft m_cepstrum;
    std::vector<std::complex<float>> m_work;
    std::vector<float> m_env, m_lifter, m_dryScratch;
    DelayLine m_dry;
    Smoothed m_mix, m_output;
    int m_rate = 0;
};

// ---- Pitch Correction --------------------------------------------------------------------------
// Pulls a voice to the nearest note of a key and scale. The pitch is found
// with the YIN difference function (the cumulative-mean-normalised squared
// difference of the signal and itself one lag later; the first dip under
// a threshold is the period, refined by a parabola) on a 12 kHz copy every
// 512 samples; the correction to the nearest note allowed glides there in
// Retune Speed (0 is the hard, stepped robot sound) and drives the Pitch
// Shifter hop by hop. Unvoiced sound (breaths, consonants) is left alone,
// and a held note only moves on once the voice is clearly nearer another.

class PitchCorrectNode : public AudioNode {
public:
    static int sizeFor(int rate) { return rate > 50000 ? 4096 : 2048; }
    PitchCorrectNode() : m_inner(effects::make(u"pitch"_s))
    {
        m_shifter.setOverlap(4);
        m_inner.params[u"precision"_s].value = 1;
        m_inner.params[u"cents"_s].value = 0;
    }
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            m_step = std::max(1, int(std::lround(rate / 12000.0)));
            m_detectRate = double(rate) / m_step;
            m_down.design(LowPass, std::min(2500.0, m_detectRate * 0.4), 0, 0.707, rate);
            m_maxLag = int(m_detectRate / 60);
            m_minLag = std::max(2, int(m_detectRate / 1200));
            m_window = int(m_maxLag * 1.5);
            m_ring.assign(size_t(m_window + m_maxLag + 2), 0.0f);
            m_frame.assign(m_ring.size(), 0.0f);
            m_diff.assign(size_t(m_maxLag + 2), 0.0f);
            m_rate = rate;
            m_fill = m_since = m_phase = 0;
        }
        const int key = std::clamp(int(e.param(u"key"_s, time)), 0, 11);
        static const int scales[6] = {0xFFF, 0xAB5, 0x5AD, 0x295, 0x4A9, 0x4E9};
        const int mask = scales[std::clamp(int(e.param(u"scale"_s, time)), 0, 5)];
        const double reference = std::clamp(e.param(u"reference"_s, time), 400.0, 480.0);
        const double speedMs = std::max(0.0, e.param(u"speed"_s, time));
        const double amount = std::clamp(e.param(u"amount"_s, time) / 100, 0.0, 1.0);
        m_inner.params[u"formant"_s].value = e.param(u"formant"_s, time);
        m_inner.params[u"mix"_s].value = e.param(u"mix"_s, time);
        const int hop = sizeFor(rate) / 4; // the shifter's hop
        int at = 0;
        while (at < frames) {
            const int n = std::min(frames - at, hop - m_since);
            float *block = samples + size_t(at) * 2;
            for (int i = 0; i < n; ++i) {
                const float mono = m_down.run(0.5f * (block[i * 2] + block[i * 2 + 1]), 0);
                if (++m_phase >= m_step) {
                    m_phase = 0;
                    m_ring[size_t(m_fill)] = mono;
                    m_fill = (m_fill + 1) % int(m_ring.size());
                }
            }
            m_since += n;
            // Pitch every hop (about 10 ms): plenty for the glide.
            if (m_since >= hop) {
                m_since = 0;
                double target = 0;
                const double hz = detect();
                if (hz > 0) {
                    const double note = 69 + 12 * std::log2(hz / reference);
                    m_note = nearest(note, key, mask);
                    target = (m_note - note) * amount;
                } else {
                    m_note = -1000;
                }
                const double k = speedMs <= 0 ? 0.0 : std::exp(-hop / (speedMs * 0.001 * rate));
                m_correction = target + (m_correction - target) * k;
                m_inner.params[u"semitones"_s].value = m_correction;
            }
            m_shifter.process(m_inner, time, block, n, rate);
            at += n;
        }
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        if (std::abs(m_output.target - 1) > 1e-9 || std::abs(m_output.value - 1) > 1e-9) {
            const double k = std::exp(-1.0 / (0.01 * rate));
            for (int i = 0; i < frames; ++i) {
                const double g = m_output.next(k);
                samples[i * 2] = float(samples[i * 2] * g);
                samples[i * 2 + 1] = float(samples[i * 2 + 1] * g);
            }
        }
    }
    void reset() override
    {
        m_shifter.reset();
        m_down.clear();
        std::fill(m_ring.begin(), m_ring.end(), 0.0f);
        m_correction = 0;
        m_note = -1000;
        m_output.reset();
    }
    int latency() const override { return m_shifter.latency(); }
    // The last pitch found, in Hz (0 when unvoiced); for tests.
    double lastHz() const { return m_lastHz; }

private:
    // The nearest note `mask` allows (bit i: i semitones above the key),
    // keeping the one held unless the voice is well past halfway.
    double nearest(double note, int key, int mask) const
    {
        auto allowed = [&](int n) { return (mask >> (((n - key) % 12 + 12) % 12)) & 1; };
        if (m_note > -999 && allowed(int(m_note)) && std::abs(note - m_note) < 0.65)
            return m_note;
        int best = int(std::lround(note));
        double distance = 1e9;
        for (int d = -6; d <= 6; ++d) {
            const int n = int(std::lround(note)) + d;
            if (allowed(n) && std::abs(n - note) < distance) {
                distance = std::abs(n - note);
                best = n;
            }
        }
        return best;
    }
    double detect()
    {
        const int size = int(m_ring.size());
        double energy = 0;
        for (int i = 0; i < size; ++i) {
            m_frame[size_t(i)] = m_ring[size_t((m_fill + i) % size)];
            energy += double(m_frame[size_t(i)]) * m_frame[size_t(i)];
        }
        m_lastHz = 0;
        if (energy / size < 1e-6) // under -60 dB
            return 0;
        const float *x = m_frame.data();
        double running = 0;
        m_diff[0] = 1;
        for (int lag = 1; lag <= m_maxLag; ++lag) {
            double d = 0;
            for (int j = 0; j < m_window; ++j) {
                const double v = x[j] - x[j + lag];
                d += v * v;
            }
            running += d;
            m_diff[size_t(lag)] = float(running > 0 ? d * lag / running : 1);
        }
        int lag = -1;
        for (int t = m_minLag; t < m_maxLag; ++t)
            if (m_diff[size_t(t)] < 0.15f) {
                while (t + 1 < m_maxLag && m_diff[size_t(t + 1)] < m_diff[size_t(t)])
                    ++t;
                lag = t;
                break;
            }
        if (lag < 0)
            return 0;
        const double a = m_diff[size_t(lag - 1)], b = m_diff[size_t(lag)], c = m_diff[size_t(lag + 1)];
        const double bend = a - 2 * b + c;
        const double refined = lag + (bend > 0 ? 0.5 * (a - c) / bend : 0.0);
        m_lastHz = m_detectRate / refined;
        return m_lastHz;
    }
    PitchShifterNode m_shifter;
    Effect m_inner;
    Biquad m_down;
    std::vector<float> m_ring, m_frame, m_diff;
    Smoothed m_output;
    double m_detectRate = 12000, m_correction = 0, m_note = -1000, m_lastHz = 0;
    int m_rate = 0, m_step = 4, m_maxLag = 0, m_minLag = 2, m_window = 0, m_fill = 0, m_since = 0, m_phase = 0;
};

}

std::unique_ptr<AudioNode> makePitchNode(const QString &type)
{
    if (type == "pitchCorrect")
        return std::make_unique<PitchCorrectNode>();
    if (type == "pitch")
        return std::make_unique<PitchShifterNode>();
    if (type == "formantShift")
        return std::make_unique<FormantShifterNode>();
    return nullptr;
}

int formantShiftLatency(int rate)
{
    return FormantShifterNode::sizeFor(rate);
}
