// Time and pitch: the Pitch Shifter, a phase vocoder, and the Formant
// Shifter.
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
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        static const int sizes[3] = {1024, 2048, 4096};
        int size = sizes[std::clamp(int(e.param(u"precision"_s, time)), 0, 2)];
        if (rate > 50000)
            size *= 2;
        if (size != m_stft.size()) {
            m_stft.setup(size, 8);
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

}

std::unique_ptr<AudioNode> makePitchNode(const QString &type)
{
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
