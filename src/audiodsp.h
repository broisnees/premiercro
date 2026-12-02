#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>

// Small DSP pieces the audio effects share: biquads (direct form II
// transposed, state per channel), parameter smoothing, delay lines, envelope
// followers and a radix-2 FFT. Nothing here allocates once it is set up.
namespace dsp {

inline double dbToGain(double db) { return std::pow(10.0, db / 20); }
inline double gainToDb(double gain) { return 20 * std::log10(std::max(gain, 1e-12)); }
// One-pole coefficient for a time constant in milliseconds.
inline double coefficient(double ms, double rate) { return ms <= 0 ? 0.0 : std::exp(-1.0 / (ms * 0.001 * rate)); }

enum Shape { Peak, LowShelf, HighShelf, LowPass, HighPass, BandPass, Notch, AllPass, LowPass1, HighPass1, AllPass1 };

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::array<double, 2> z1{}, z2{};
    inline float run(float x, int c)
    {
        const double y = b0 * x + z1[c];
        z1[c] = b1 * x - a1 * y + z2[c];
        z2[c] = b2 * x - a2 * y;
        return float(y);
    }
    void clear() { z1 = z2 = {}; }
    void design(Shape shape, double frequency, double gainDb, double q, double rate);
    // The filter's gain at `frequency`, in dB.
    double responseDb(double frequency, double rate) const;
};

// A value that glides to its target, so moving a knob doesn't click.
struct Smoothed {
    double value = 0, target = 0;
    bool primed = false;
    void set(double to)
    {
        target = to;
        if (!primed) {
            value = to;
            primed = true;
        }
    }
    inline double next(double k) { return value = target + (value - target) * k; }
    bool settled() const { return std::abs(value - target) <= 1e-6 * (1 + std::abs(target)); }
    void reset() { primed = false; }
};

// A biquad whose frequency (in octaves), gain and Q glide to their
// targets; it is redesigned only while they move. Step it every 32 samples
// or so with k = coefficient for the glide.
struct SmoothFilter {
    Shape shape = Peak;
    Smoothed octave, gain, q;
    double designed[3] = {NAN, NAN, NAN};
    Biquad filter;
    bool on = true;
    void set(Shape s, double hz, double db, double width, bool enabled = true)
    {
        if (s != shape)
            designed[0] = NAN;
        shape = s;
        octave.set(std::log2(std::max(hz, 1.0)));
        gain.set(db);
        q.set(width);
        on = enabled;
    }
    void step(double k, double rate)
    {
        const double o = octave.next(k), g = gain.next(k), w = q.next(k);
        if (o != designed[0] || g != designed[1] || w != designed[2]) {
            filter.design(shape, std::exp2(o), g, w, rate);
            designed[0] = o; designed[1] = g; designed[2] = w;
        }
    }
    void reset()
    {
        filter.clear();
        octave.reset(); gain.reset(); q.reset();
    }
    // The glide coefficient for steps of `samples`.
    static double glide(int samples, double rate) { return std::exp(-samples / (0.02 * rate)); }
};

// A stereo delay line with fractional reads.
struct DelayLine {
    std::vector<float> buffer[2];
    size_t index = 0, length = 0;
    void resize(size_t samples)
    {
        if (samples + 4 == length)
            return;
        length = samples + 4;
        for (auto &b : buffer)
            b.assign(length, 0.0f);
        index = 0;
    }
    void clear()
    {
        for (auto &b : buffer)
            std::fill(b.begin(), b.end(), 0.0f);
    }
    inline void write(float l, float r)
    {
        buffer[0][index] = l;
        buffer[1][index] = r;
    }
    inline void advance() { index = index + 1 == length ? 0 : index + 1; }
    // `delay` samples back from the last write, linearly interpolated.
    inline float read(int c, double delay) const
    {
        delay = std::clamp(delay, 0.0, double(length - 3));
        double position = double(index) - delay;
        if (position < 0)
            position += double(length);
        const size_t a = size_t(position), b = a + 1 == length ? 0 : a + 1;
        const float f = float(position - double(a));
        return buffer[c][a] + (buffer[c][b] - buffer[c][a]) * f;
    }
};

// Peak follower with separate attack and release.
struct Follower {
    double env = 0;
    inline double run(double level, double attack, double release)
    {
        const double k = level > env ? attack : release;
        return env = level + (env - level) * k;
    }
};

// In-place complex FFT of a fixed power-of-two size.
class Fft {
public:
    void setup(int size);
    int size() const { return m_size; }
    void forward(std::complex<float> *data) const { run(data, false); }
    void inverse(std::complex<float> *data) const { run(data, true); } // unscaled

private:
    void run(std::complex<float> *data, bool inverse) const;
    int m_size = 0;
    std::vector<std::complex<float>> m_twiddle;
    std::vector<int> m_reverse;
};

// Overlap-add STFT on a stereo stream: windowed frames of `size` with a
// quarter-frame hop go to `spectral` (bins 0..size/2 per channel), come back
// and are summed out. The output runs `size` samples behind the input.
class Stft {
public:
    void setup(int size);
    int size() const { return m_size; }
    void clear();
    template <typename F>
    void process(float *samples, int frames, F &&spectral)
    {
        for (int i = 0; i < frames; ++i) {
            for (int c = 0; c < 2; ++c) {
                m_in[c][m_fill] = samples[i * 2 + c];
                samples[i * 2 + c] = m_out[c][m_fill];
                m_out[c][m_fill] = 0;
            }
            if (++m_fill == m_size)
                m_fill = 0;
            if (++m_sinceHop == m_hop) {
                m_sinceHop = 0;
                for (int c = 0; c < 2; ++c) {
                    for (int k = 0; k < m_size; ++k)
                        m_frame[k] = {m_in[c][(m_fill + k) % m_size] * m_window[k], 0.0f};
                    m_fft.forward(m_frame.data());
                    spectral(c, m_frame.data());
                    for (int k = 1; k < m_size / 2; ++k)
                        m_frame[m_size - k] = std::conj(m_frame[k]);
                    m_fft.inverse(m_frame.data());
                    for (int k = 0; k < m_size; ++k)
                        m_out[c][(m_fill + k) % m_size] += m_frame[k].real() * m_window[k] * m_scale;
                }
            }
        }
    }

private:
    int m_size = 0, m_hop = 0, m_fill = 0, m_sinceHop = 0;
    float m_scale = 1;
    Fft m_fft;
    std::vector<float> m_window, m_in[2], m_out[2];
    std::vector<std::complex<float>> m_frame;
};

// ITU-R BS.1770 loudness: K-weighting, 100 ms blocks, momentary (400 ms),
// short-term (3 s), gated integrated loudness, loudness range (EBU Tech
// 3342) and 4x oversampled true peak.
class LoudnessMeter {
public:
    void setup(double rate);
    void reset();
    void run(const float *samples, int frames);
    double momentary() const { return m_momentary; }
    double shortTerm() const { return m_shortTerm; }
    double integrated() const;
    double range() const;
    double truePeakDb() const { return gainToDb(m_truePeak); }
    double maxMomentary() const { return m_maxMomentary; }
    double maxShortTerm() const { return m_maxShortTerm; }
    double seconds() const { return m_seconds; }

private:
    static constexpr int kBins = 1000; // -70 to +30 LUFS in 0.1 LU steps
    double m_rate = 48000;
    Biquad m_shelf, m_highpass;
    std::array<double, 30> m_blocks{}; // the last 3 s of 100 ms block powers
    int m_blockCount = 0, m_blockSamples = 0, m_blockLength = 4800;
    double m_blockSum = 0;
    double m_momentary = -120, m_shortTerm = -120, m_maxMomentary = -120, m_maxShortTerm = -120, m_seconds = 0;
    std::array<double, kBins> m_gatePower{};   // sum of momentary block power per bin
    std::array<int, kBins> m_gateCount{};      // momentary blocks per bin
    std::array<int, kBins> m_rangeCount{};     // short-term values per bin
    double m_truePeak = 0;
    std::array<std::array<float, 12>, 2> m_history{};
    int m_historyIndex = 0;
};

}
