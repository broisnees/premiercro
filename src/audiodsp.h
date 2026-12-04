#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <vector>
#if defined(__SSE__) || defined(_M_X64) || defined(__x86_64__)
#include <xmmintrin.h>
#define A1_DSP_MXCSR 1
#endif

// Small DSP pieces the audio effects share: biquads (direct form II
// transposed, state per channel), parameter smoothing, delay lines, envelope
// followers and a radix-2 FFT. Nothing here allocates once it is set up.
namespace dsp {

// dB and gain without pow/log10 (they run per sample in the dynamics):
// the exponent bits do the powers of two and short series the rest, within
// 2e-7 relative and 1e-8 dB of the library functions; outside the double's
// normal range (and for inf/NaN) the library takes over.
inline double dbToGain(double db)
{
    const double x = db * 0.16609640474436813; // log2(10) / 20
    if (!(x > -1020 && x < 1020))
        return std::pow(10.0, db / 20);
    const double n = std::floor(x + 0.5);
    const double f = (x - n) * 0.6931471805599453; // |f| <= ln 2 / 2
    const double p = 1 + f * (1 + f * (0.5 + f * (1.0 / 6 + f * (1.0 / 24 + f * (1.0 / 120 + f * (1.0 / 720))))));
    const uint64_t bits = uint64_t(int64_t(n) + 1023) << 52;
    double scale;
    std::memcpy(&scale, &bits, sizeof scale);
    return p * scale;
}
inline double gainToDb(double gain)
{
    const double g = std::max(gain, 1e-12);
    if (!(g < 1e300))
        return 20 * std::log10(g);
    uint64_t bits;
    std::memcpy(&bits, &g, sizeof bits);
    int e = int((bits >> 52) & 0x7ff) - 1023;
    bits = (bits & 0x000fffffffffffffULL) | 0x3ff0000000000000ULL;
    double m;
    std::memcpy(&m, &bits, sizeof m); // the mantissa, in [1, 2)
    if (m > 1.4142135623730951) {
        m *= 0.5;
        ++e;
    }
    // ln m = 2 atanh s, s = (m - 1) / (m + 1), |s| <= 0.172.
    const double s = (m - 1) / (m + 1), s2 = s * s;
    const double ln = 2 * s * (1 + s2 * (1.0 / 3 + s2 * (0.2 + s2 * (1.0 / 7 + s2 / 9))));
    return (ln + e * 0.6931471805599453) * 8.685889638065037; // 20 / ln 10
}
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
    // The same with a Hermite curve through four samples: smoother for
    // delays that move (chorus, vibrato), with less high-frequency loss.
    inline float readCubic(int c, double delay) const
    {
        delay = std::clamp(delay, 1.0, double(length - 3));
        double position = double(index) - delay;
        if (position < 0)
            position += double(length);
        const size_t i1 = size_t(position);
        const size_t i0 = i1 == 0 ? length - 1 : i1 - 1, i2 = i1 + 1 == length ? 0 : i1 + 1, i3 = i2 + 1 == length ? 0 : i2 + 1;
        const float f = float(position - double(i1));
        const std::vector<float> &b = buffer[c];
        const float y0 = b[i0], y1 = b[i1], y2 = b[i2], y3 = b[i3];
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2 * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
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

// Left and right gains for a pan in [-1, 1] by a pan law: 0 balance (the
// near side stays at full level), 1 -3 dB (constant power), 2 -4.5 dB
// (between the two), 3 -6 dB (linear). Hard left or right is 1 on that side
// for every law.
inline void panGains(double pan, int law, double &left, double &right)
{
    pan = std::clamp(pan, -1.0, 1.0);
    const double p = (pan + 1) / 2; // 0 left .. 1 right
    switch (law) {
    case 1:
        left = std::cos(p * M_PI / 2);
        right = std::sin(p * M_PI / 2);
        break;
    case 2:
        left = std::sqrt((1 - p) * std::cos(p * M_PI / 2));
        right = std::sqrt(p * std::sin(p * M_PI / 2));
        break;
    case 3:
        left = 1 - p;
        right = p;
        break;
    default:
        left = pan > 0 ? 1 - pan : 1.0;
        right = pan < 0 ? 1 + pan : 1.0;
        break;
    }
}

// Flushes denormal floats to zero while it lives (FTZ and DAZ on x86, FZ on
// ARM): a recursive filter's tail decaying into denormals otherwise costs
// a hundred times the work per sample on many CPUs. The mode is restored
// when it goes out of scope.
class ScopedFlushDenormals {
public:
    ScopedFlushDenormals()
    {
#if defined(A1_DSP_MXCSR)
        m_saved = _mm_getcsr();
        _mm_setcsr(m_saved | 0x8040); // FTZ (bit 15) and DAZ (bit 6)
#elif defined(__aarch64__)
        uint64_t fpcr;
        __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
        m_saved = fpcr;
        fpcr |= uint64_t(1) << 24;
        __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
#endif
    }
    ~ScopedFlushDenormals()
    {
#if defined(A1_DSP_MXCSR)
        _mm_setcsr(unsigned(m_saved));
#elif defined(__aarch64__)
        __asm__ __volatile__("msr fpcr, %0" : : "r"(m_saved));
#endif
    }
    ScopedFlushDenormals(const ScopedFlushDenormals &) = delete;
    ScopedFlushDenormals &operator=(const ScopedFlushDenormals &) = delete;

private:
    [[maybe_unused]] uint64_t m_saved = 0;
};

// DC blocker: subtracts a one-pole low-passed copy (corner `hz`), so a
// steady offset falls away and anything above a few times the corner passes.
struct DcBlocker {
    double dc = 0;
    double k = 0;
    void setup(double hz, double rate) { k = std::exp(-2 * M_PI * hz / rate); }
    inline double run(double x)
    {
        dc = x + (dc - x) * k;
        return x - dc;
    }
    void clear() { dc = 0; }
};

// PolyBLEP: the two-sample polynomial step residual for a discontinuity at
// phase 0 (phase `t` in [0, 1), increment `dt` per sample). Subtracting it
// from a naive sawtooth (adding it at a square's edges) cuts the aliasing of
// the jump by about 40 dB at a fraction of an additive oscillator's cost.
inline double polyBlep(double t, double dt)
{
    if (dt <= 0)
        return 0;
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1;
    }
    if (t > 1 - dt) {
        t = (t - 1) / dt;
        return t * t + t + t + 1;
    }
    return 0;
}

// Band-limited oscillator: sine, sawtooth, square (PolyBLEP) and triangle
// (the square leaky-integrated, so its corners are band-limited too).
struct BlepOscillator {
    enum Shape { Sine, Saw, Square, Triangle };
    double phase = 0;
    double tri = -1;
    inline double run(Shape shape, double hz, double rate)
    {
        const double dt = std::clamp(hz / rate, 0.0, 0.5);
        const double t = phase;
        double v;
        switch (shape) {
        case Sine: v = std::sin(2 * M_PI * t); break;
        case Saw: v = 2 * t - 1 - polyBlep(t, dt); break;
        case Square:
        case Triangle: {
            const double t2 = t + 0.5 - std::floor(t + 0.5);
            v = (t < 0.5 ? 1.0 : -1.0) + polyBlep(t, dt) - polyBlep(t2, dt);
            if (shape == Triangle) {
                // A square integrated is a triangle; 4 dt scales it to +-1,
                // and a leak of 1 % a period keeps any offset from drifting.
                tri = dt * 4 * v + (1 - 0.01 * dt) * tri;
                v = tri;
            }
            break;
        }
        }
        phase += dt;
        if (phase >= 1)
            phase -= 1;
        return v;
    }
    void reset(double start = 0)
    {
        phase = start - std::floor(start);
        tri = phase < 0.5 ? 4 * phase - 1 : 3 - 4 * phase;
    }
};

// ADSR envelope: linear attack to 1, exponential decay to the sustain level
// and release to 0 (time constants of a third of each time, so they arrive
// within 5 %), retriggerable from wherever it is.
struct Adsr {
    enum Stage { Idle, Attack, Decay, Sustain, Release };
    Stage stage = Idle;
    double level = 0;
    double attackStep = 1, decayK = 0, releaseK = 0, sustain = 1;
    void setup(double attackMs, double decayMs, double sustainLevel, double releaseMs, double rate)
    {
        attackStep = attackMs <= 0 ? 1.0 : 1.0 / (attackMs * 0.001 * rate);
        decayK = decayMs <= 0 ? 0.0 : std::exp(-3.0 / (decayMs * 0.001 * rate));
        releaseK = releaseMs <= 0 ? 0.0 : std::exp(-3.0 / (releaseMs * 0.001 * rate));
        sustain = std::clamp(sustainLevel, 0.0, 1.0);
    }
    void gateOn() { stage = Attack; }
    void gateOff()
    {
        if (stage != Idle)
            stage = Release;
    }
    inline double run()
    {
        switch (stage) {
        case Idle: level = 0; break;
        case Attack:
            level += attackStep;
            if (level >= 1) {
                level = 1;
                stage = Decay;
            }
            break;
        case Decay:
            level = sustain + (level - sustain) * decayK;
            if (std::abs(level - sustain) < 1e-4) {
                level = sustain;
                stage = Sustain;
            }
            break;
        case Sustain: level = sustain; break;
        case Release:
            level *= releaseK;
            if (level < 1e-5) {
                level = 0;
                stage = Idle;
            }
            break;
        }
        return level;
    }
    void reset() { stage = Idle; level = 0; }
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
// quarter-frame hop go to `spectral` (bins 0..size/2 per channel, the only
// ones it may touch), come back
// and are summed out. The output runs `size` samples behind the input.
class Stft {
public:
    // The window, applied going in and coming out. Hann suits a quarter
    // hop or less; Blackman leaks least (an eighth hop for flat overlap);
    // the square root of Hann sums flat in and out at half a hop.
    enum Window { Hann, Blackman, SqrtHann };
    // `overlap` frames per frame length: 2 (half hop), 4 or 8.
    void setup(int size, int overlap = 4, Window window = Hann);
    Window window() const { return m_windowType; }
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
                // Both channels ride one complex FFT each way (left real,
                // right imaginary), split apart for `spectral` and joined
                // again: half the transforms of one per channel.
                const int n = m_size, half = n / 2;
                for (int k = 0; k < n; ++k) {
                    const int at = (m_fill + k) % n;
                    m_frame[k] = {m_in[0][at] * m_window[k], m_in[1][at] * m_window[k]};
                }
                m_fft.forward(m_frame.data());
                for (int k = 0; k <= half; ++k) {
                    const std::complex<float> z = m_frame[k], zc = std::conj(m_frame[(n - k) % n]);
                    m_left[k] = (z + zc) * 0.5f;
                    m_right[k] = (z - zc) * std::complex<float>(0, -0.5f);
                }
                spectral(0, m_left.data());
                spectral(1, m_right.data());
                // DC and Nyquist of a real signal are real.
                m_left[0] = m_left[0].real();
                m_right[0] = m_right[0].real();
                m_left[half] = m_left[half].real();
                m_right[half] = m_right[half].real();
                const std::complex<float> i1(0, 1);
                for (int k = 0; k <= half; ++k)
                    m_frame[k] = m_left[k] + i1 * m_right[k];
                for (int k = 1; k < half; ++k)
                    m_frame[n - k] = std::conj(m_left[k]) + i1 * std::conj(m_right[k]);
                m_fft.inverse(m_frame.data());
                for (int k = 0; k < n; ++k) {
                    const int at = (m_fill + k) % n;
                    m_out[0][at] += m_frame[k].real() * m_window[k] * m_scale;
                    m_out[1][at] += m_frame[k].imag() * m_window[k] * m_scale;
                }
            }
        }
    }

    // Both channels at once, for effects that need one decision for the
    // pair: `spectral(left, right)` gets bins 0..size/2 of each. Left and
    // right ride one complex FFT as its real and imaginary parts.
    template <typename F>
    void processStereo(float *samples, int frames, F &&spectral)
    {
        const int n = m_size, half = n / 2;
        for (int i = 0; i < frames; ++i) {
            for (int c = 0; c < 2; ++c) {
                m_in[c][m_fill] = samples[i * 2 + c];
                samples[i * 2 + c] = m_out[c][m_fill];
                m_out[c][m_fill] = 0;
            }
            if (++m_fill == n)
                m_fill = 0;
            if (++m_sinceHop == m_hop) {
                m_sinceHop = 0;
                for (int k = 0; k < n; ++k) {
                    const int at = (m_fill + k) % n;
                    m_frame[k] = {m_in[0][at] * m_window[k], m_in[1][at] * m_window[k]};
                }
                m_fft.forward(m_frame.data());
                for (int k = 0; k <= half; ++k) {
                    const std::complex<float> z = m_frame[k], zc = std::conj(m_frame[(n - k) % n]);
                    m_left[k] = (z + zc) * 0.5f;
                    m_right[k] = (z - zc) * std::complex<float>(0, -0.5f);
                }
                spectral(m_left.data(), m_right.data());
                const std::complex<float> i1(0, 1);
                for (int k = 0; k <= half; ++k)
                    m_frame[k] = m_left[k] + i1 * m_right[k];
                for (int k = 1; k < half; ++k)
                    m_frame[n - k] = std::conj(m_left[k]) + i1 * std::conj(m_right[k]);
                m_fft.inverse(m_frame.data());
                for (int k = 0; k < n; ++k) {
                    const int at = (m_fill + k) % n;
                    m_out[0][at] += m_frame[k].real() * m_window[k] * m_scale;
                    m_out[1][at] += m_frame[k].imag() * m_window[k] * m_scale;
                }
            }
        }
    }
    // Samples the output runs behind the input.
    int latency() const { return m_size; }
    int hop() const { return m_hop; }

private:
    int m_size = 0, m_hop = 0, m_fill = 0, m_sinceHop = 0;
    Window m_windowType = Hann;
    float m_scale = 1;
    std::vector<std::complex<float>> m_left, m_right;
    Fft m_fft;
    std::vector<float> m_window, m_in[2], m_out[2];
    std::vector<std::complex<float>> m_frame;
};

// How a level meter moves (Audio Meters' Ballistics), fed a block's peak
// and mean square every display tick:
//  Digital: instant rise, falls at `decay` dB/s.
//  PPM: IEC 60268-10 Type I, 5 ms rise, falls 20 dB in 1.7 s.
//  VU: RMS with a 300 ms rise to 99 %, as a needle.
//  K: RMS averaged over 600 ms (Katz's K-14/K-20; the scale moves, not this).
// RMS modes read AES17 (a sine reads its peak), so 0 dBFS lines up.
class MeterBallistics {
public:
    enum Mode { Digital, Ppm, Vu, K };
    void setMode(Mode mode, double decayDbPerSecond = 45)
    {
        m_mode = mode;
        m_decay = std::max(1.0, decayDbPerSecond);
    }
    Mode mode() const { return m_mode; }
    double feed(double peak, double meanSquare, double seconds)
    {
        seconds = std::max(0.0, seconds);
        switch (m_mode) {
        case Digital:
            m_level = std::max(peak, m_level * std::pow(10.0, -m_decay * seconds / 20));
            break;
        case Ppm:
            if (peak > m_level)
                m_level += (peak - m_level) * (1 - std::exp(-seconds / 0.005));
            else
                m_level = std::max(peak, m_level * std::pow(10.0, -(20 / 1.7) * seconds / 20));
            break;
        case Vu:
        case K: {
            // 99 % in t is 4.6 time constants.
            const double tau = (m_mode == Vu ? 0.3 : 0.6) / 4.6;
            m_meanSquare += (meanSquare - m_meanSquare) * (1 - std::exp(-seconds / tau));
            m_level = std::sqrt(2 * std::max(0.0, m_meanSquare));
            break;
        }
        }
        return m_level;
    }
    double level() const { return m_level; }
    void reset() { m_level = m_meanSquare = 0; }

private:
    Mode m_mode = Digital;
    double m_decay = 45;
    double m_level = 0, m_meanSquare = 0;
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

// ---- Dynamics building blocks ----------------------------------------------------------

// Static gain reduction in dB (positive = turn down) for a level, with a
// quadratic soft knee `knee` dB wide centred on the threshold. A ratio of
// 100 or more is a limiter (∞:1).
inline double compressionDb(double levelDb, double threshold, double ratio, double knee)
{
    const double slope = ratio >= 100 ? 1.0 : 1 - 1 / std::max(1.0, ratio);
    const double over = levelDb - threshold;
    if (knee > 0 && 2 * std::abs(over) <= knee)
        return slope * (over + knee / 2) * (over + knee / 2) / (2 * knee);
    return over > 0 ? slope * over : 0.0;
}

// Downward expansion in dB (positive = turn down) below the threshold,
// at most `range` dB, with a soft knee.
inline double expansionDb(double levelDb, double threshold, double ratio, double knee, double range)
{
    const double slope = std::max(1.0, ratio) - 1;
    const double under = threshold - levelDb;
    double r;
    if (knee > 0 && 2 * std::abs(under) <= knee)
        r = slope * (under + knee / 2) * (under + knee / 2) / (2 * knee);
    else
        r = under > 0 ? slope * under : 0.0;
    return std::min(r, range);
}

// Gain reduction smoothed in dB: attack while it grows, release while it
// shrinks (coefficients from coefficient()).
struct Ballistics {
    double reduction = 0;
    inline double run(double target, double attack, double release)
    {
        const double k = target > reduction ? attack : release;
        return reduction = target + (reduction - target) * k;
    }
};

// Level detector: peak (instant attack, windowed release) or RMS over a window, stereo-linked as the
// louder channel. Returns dB, where a sine reads its peak either way.
// `attackCoef` (a coefficient(), or negative for the default) slows the
// rise: peaks then no longer jump straight up, RMS rises over its own time.
struct Detector {
    double power = 0;
    inline double runDb(double l, double r, bool rms, double rmsCoef, double attackCoef = -1)
    {
        if (!rms) {
            // Peaks: instant attack, the same window's release, so the
            // level doesn't fall between waveform peaks.
            const double a = std::max(std::abs(l), std::abs(r));
            power = a > power ? (attackCoef < 0 ? a : a + (power - a) * attackCoef) : a + (power - a) * rmsCoef;
            return gainToDb(power);
        }
        const double p = std::max(l * l, r * r);
        power = p + (power - p) * (p > power && attackCoef >= 0 ? attackCoef : rmsCoef);
        return 10 * std::log10(std::max(power * 2, 1e-24));
    }
};

// The minimum of the last `window` values, O(1) per value (a monotonic
// queue in a ring).
class SlidingMin {
public:
    void setup(int window)
    {
        m_window = std::max(1, window);
        m_values.assign(size_t(m_window) + 1, 0.0);
        m_times.assign(size_t(m_window) + 1, 0);
        m_head = m_tail = 0;
        m_count = 0;
        m_now = 0;
    }
    int window() const { return m_window; }
    inline double push(double v)
    {
        const size_t n = m_values.size();
        while (m_count > 0) {
            const size_t last = (m_tail + n - 1) % n;
            if (m_values[last] < v)
                break;
            m_tail = last;
            --m_count;
        }
        m_values[m_tail] = v;
        m_times[m_tail] = m_now;
        m_tail = (m_tail + 1) % n;
        ++m_count;
        while (m_times[m_head] + m_window <= m_now) {
            m_head = (m_head + 1) % n;
            --m_count;
        }
        ++m_now;
        return m_values[m_head];
    }

private:
    int m_window = 1;
    std::vector<double> m_values;
    std::vector<long long> m_times;
    size_t m_head = 0, m_tail = 0;
    int m_count = 0;
    long long m_now = 0;
};

// A stereo lookahead peak limiter that never lets a sample past the
// ceiling: the gain each sample needs is held for the lookahead window,
// released smoothly, and averaged over the window so it is already down
// when the peak comes out of the delay. Latency = lookahead + 1 samples.
class LookaheadLimiter {
public:
    // `hold` keeps each reduction that many samples longer before it
    // starts to release (Audacity's Hold).
    void setup(int lookahead, int hold = 0)
    {
        lookahead = std::max(0, lookahead);
        hold = std::max(0, hold);
        if (lookahead == m_look && hold == m_holdExtra && !m_delay[0].empty())
            return;
        m_look = lookahead;
        m_holdExtra = hold;
        for (auto &d : m_delay)
            d.assign(size_t(m_look) + 1, 0.0f);
        m_box.assign(size_t(m_look) + 1, 1.0);
        m_hold.setup(m_look + 2 + m_holdExtra);
        clear();
    }
    void clear()
    {
        for (auto &d : m_delay)
            std::fill(d.begin(), d.end(), 0.0f);
        std::fill(m_box.begin(), m_box.end(), 1.0);
        m_hold.setup(m_look + 2 + m_holdExtra);
        m_sum = double(m_box.size());
        m_index = 0;
        m_released = 1;
        m_sinceExact = 0;
        gainNow = 1;
    }
    int latency() const { return m_look > 0 ? m_look + 1 : 0; }
    // Limits one stereo sample in place. A `knee` (dB) starts the bend
    // that far under the ceiling, soft, still never past it.
    inline void run(float &l, float &r, double ceiling, double release, double knee = 0)
    {
        runPeak(l, r, std::max(std::abs(l), std::abs(r)), ceiling, release, knee);
    }
    // The same with the peak given (a true-peak estimate from oversampling,
    // say), for a sample whose own values may be under it.
    inline void runPeak(float &l, float &r, double peak, double ceiling, double release, double knee = 0)
    {
        double need = peak > ceiling ? ceiling / peak : 1.0;
        if (knee > 0 && peak > 1e-9) {
            const double reduce = compressionDb(gainToDb(peak), gainToDb(ceiling), 1000, 2 * knee);
            need = std::min(need, dbToGain(-reduce));
        }
        const double held = m_hold.push(need);
        m_released = held < m_released ? held : held + (m_released - held) * release;
        double gain;
        if (m_look == 0) {
            gain = m_released;
        } else {
            m_sum += m_released - m_box[m_index];
            m_box[m_index] = m_released;
            if (++m_sinceExact >= 4096) { // keep the running sum honest
                m_sinceExact = 0;
                m_sum = 0;
                for (double v : m_box)
                    m_sum += v;
            }
            gain = std::min(m_sum / double(m_box.size()), 1.0);
        }
        const float dl = m_delay[0][m_index], dr = m_delay[1][m_index];
        m_delay[0][m_index] = l;
        m_delay[1][m_index] = r;
        m_index = m_index + 1 == m_box.size() ? 0 : m_index + 1;
        if (m_look == 0) {
            l = float(l * gain);
            r = float(r * gain);
        } else {
            // The delayed sample `look` back: the slot just overwritten
            // held the oldest one.
            l = float(dl * gain);
            r = float(dr * gain);
        }
        gainNow = gain;
    }
    double gainNow = 1;

private:
    int m_look = -1, m_holdExtra = 0;
    std::vector<float> m_delay[2];
    std::vector<double> m_box;
    SlidingMin m_hold;
    double m_sum = 1, m_released = 1;
    size_t m_index = 0;
    int m_sinceExact = 0;
};

// A Linkwitz-Riley 4th-order split at one frequency: low and high outputs
// that sum to an all-pass (flat magnitude). `AllPass` gives that same
// all-pass alone, to keep bands that skip this split in phase.
struct Lr4Split {
    Biquad lp[2], hp[2];
    void design(double frequency, double rate)
    {
        for (auto &f : lp)
            f.design(LowPass, frequency, 0, M_SQRT1_2, rate);
        for (auto &f : hp)
            f.design(HighPass, frequency, 0, M_SQRT1_2, rate);
    }
    void clear()
    {
        for (auto &f : lp) f.clear();
        for (auto &f : hp) f.clear();
    }
    inline void run(float x, int c, float &low, float &high)
    {
        low = lp[1].run(lp[0].run(x, c), c);
        high = hp[1].run(hp[0].run(x, c), c);
    }
};
struct Lr4AllPass {
    Biquad ap;
    void design(double frequency, double rate) { ap.design(AllPass, frequency, 0, M_SQRT1_2, rate); }
    void clear() { ap.clear(); }
    inline float run(float x, int c) { return ap.run(x, c); }
};

// Spectral noise reduction for a stereo pair of spectra (Stft's
// processStereo). The noise per bin is either a captured profile or tracked
// as it plays by minimum statistics (the smoothed power's minimum over about
// 2.5 s, bias-corrected). Each bin's gain is a Wiener gain on a
// decision-directed a priori SNR (Ephraim and Malah), which keeps the
// "musical noise" of plain subtraction down; it is then held above the
// floor, smoothed over neighbouring bins, and allowed to fall only so fast.
// Both channels take the same gain, so the stereo image holds still.
class SpectralDenoiser {
public:
    struct Settings {
        float floorGain = 0.25f;      // deepest cut, as a gain
        float oversubtract = 1.0f;    // noise estimate multiplier (sensitivity)
        const float *weights = nullptr; // per-bin depth 0..1 (focus), or all 1
        int smoothBins = 2;           // gain smoothing half-width over frequency
        float release = 0.5f;         // per-hop fall limit: gain >= previous * release
        float attackHold = 0.0f;      // per-hop rise smoothing (0 = instant)
        bool residue = false;         // output what is taken away instead
        const float *profile = nullptr; // a captured noise power per bin, or null to track
    };
    // `warmup` hops after a clear are ignored by the tracker (the STFT is
    // still filling with zeros).
    void setup(int bins, double hopSeconds, int warmup = 4);
    void clear();
    int bins() const { return m_bins; }
    void process(std::complex<float> *left, std::complex<float> *right, const Settings &settings);
    // The tracked (or given) noise power per bin, for editors and captures.
    const std::vector<float> &noise() const { return m_noise; }
    const std::vector<float> &gains() const { return m_gain; }

private:
    int m_bins = 0, m_subLength = 1, m_subCount = 0, m_ringFill = 0, m_ringIndex = 0, m_warmup = 4, m_hops = 0;
    std::vector<float> m_smoothed, m_actMin, m_ring, m_noise, m_gain, m_prevClean, m_raw;
    bool m_primed = false;
    static constexpr int kSubWindows = 8;
};

// A stereo compressor/expander's control path: a sidechain high-pass, a
// level detector per channel (linked by `link`), a soft-knee gain computer
// and dB ballistics. It gives each channel's gain; the caller delays the
// audio for lookahead and applies them.
// Dynamics Processing's drawn transfer curve: points (input dB, output dB)
// in input order, joined by straight segments or, with `spline`, by a
// monotone cubic (Fritsch-Carlson) through them. Past the first and last
// points the end segments carry on at their own slope. Call prepare()
// after changing the points.
struct TransferCurve {
    std::vector<double> in, out, tangent;
    bool spline = false;
    bool empty() const { return in.size() < 2; }
    double slope(size_t i) const { return (out[i + 1] - out[i]) / std::max(1e-9, in[i + 1] - in[i]); }
    void prepare()
    {
        const size_t n = in.size();
        tangent.assign(n, 0.0);
        if (n < 2)
            return;
        tangent[0] = slope(0);
        tangent[n - 1] = slope(n - 2);
        for (size_t i = 1; i + 1 < n; ++i) {
            const double a = slope(i - 1), b = slope(i);
            tangent[i] = a * b <= 0 ? 0.0 : (a + b) / 2;
        }
        // Keep each piece from overshooting its two points.
        for (size_t i = 0; i + 1 < n; ++i) {
            const double d = slope(i);
            if (std::abs(d) < 1e-12) {
                tangent[i] = tangent[i + 1] = 0;
                continue;
            }
            const double a = tangent[i] / d, b = tangent[i + 1] / d, s = a * a + b * b;
            if (s > 9) {
                const double t = 3 / std::sqrt(s);
                tangent[i] = t * a * d;
                tangent[i + 1] = t * b * d;
            }
        }
    }
    double outDb(double x) const
    {
        const size_t n = in.size();
        if (n < 2)
            return x;
        if (x <= in[0])
            return out[0] + (x - in[0]) * slope(0);
        if (x >= in[n - 1])
            return out[n - 1] + (x - in[n - 1]) * slope(n - 2);
        size_t i = 0;
        while (i + 2 < n && x > in[i + 1])
            ++i;
        const double h = std::max(1e-9, in[i + 1] - in[i]), t = (x - in[i]) / h;
        if (!spline)
            return out[i] + t * (out[i + 1] - out[i]);
        const double t2 = t * t, t3 = t2 * t;
        return (2 * t3 - 3 * t2 + 1) * out[i] + (t3 - 2 * t2 + t) * h * tangent[i]
             + (-2 * t3 + 3 * t2) * out[i + 1] + (t3 - t2) * h * tangent[i + 1];
    }
};

class GainControl {
public:
    struct Settings {
        double threshold = -20, ratio = 4, knee = 6;
        double attack = 0, release = 0; // coefficient()s
        bool rms = true;
        double rmsCoef = 0;
        double link = 1;      // 0 = each channel on its own, 1 = both on the louder
        double sidechainHz = 0; // high-pass the detector, 0 = off
        int mode = 0;         // 0 compress, 1 expand downward, 2 compress upward
        double range = 96;    // most dB an expander may take, or upward may add
        double floor = -200;  // upward: no lift for what is under this (noise)
        // Program-dependent release (compress only): a fast stage for
        // transients and a slow one that builds under sustained reduction,
        // the larger winning, so a lone peak lets go in tens of
        // milliseconds and a long loud stretch over a second or more.
        bool autoRelease = false;
        double slowAttack = 0, slowRelease = 0; // coefficient()s
        // A drawn curve replaces threshold, ratio and knee (compress mode):
        // the reduction is the input level less the curve's output there,
        // negative where the curve lifts.
        const TransferCurve *curve = nullptr;
        double detAttack = -1;     // the detector's rise, see Detector
        double sidechainLpHz = 0;  // low-pass the detector, 0 = off
        double inputGain = 1;      // the detector's input level
    };
    void setSidechain(double hz, double rate)
    {
        if (hz == m_hpHz && rate == m_hpRate)
            return;
        m_hpHz = hz;
        m_hpRate = rate;
        if (hz > 0)
            for (auto &f : m_hp)
                f.design(HighPass, hz, 0, M_SQRT1_2, rate);
    }
    void setSidechainLowPass(double hz, double rate)
    {
        if (hz == m_lpHz && rate == m_lpRate)
            return;
        m_lpHz = hz;
        m_lpRate = rate;
        if (hz > 0)
            for (auto &f : m_lp)
                f.design(LowPass, std::min(hz, rate * 0.45), 0, M_SQRT1_2, rate);
    }
    void clear()
    {
        for (auto &f : m_hp) f.clear();
        for (auto &f : m_lp) f.clear();
        m_det[0] = m_det[1] = {};
        m_ball[0] = m_ball[1] = {};
        m_slow[0] = m_slow[1] = {};
    }
    // Reduction in dB per channel (negative = boost, for upward).
    inline void run(float l, float r, const Settings &s, double &reduceL, double &reduceR)
    {
        if (s.inputGain != 1) {
            l = float(l * s.inputGain);
            r = float(r * s.inputGain);
        }
        if (s.sidechainHz > 0) {
            l = m_hp[1].run(m_hp[0].run(l, 0), 0);
            r = m_hp[1].run(m_hp[0].run(r, 1), 1);
        }
        if (s.sidechainLpHz > 0) {
            l = m_lp[1].run(m_lp[0].run(l, 0), 0);
            r = m_lp[1].run(m_lp[0].run(r, 1), 1);
        }
        const double dl = m_det[0].runDb(l, l, s.rms, s.rmsCoef, s.detAttack), dr = m_det[1].runDb(r, r, s.rms, s.rmsCoef, s.detAttack);
        const double loud = std::max(dl, dr);
        const double levels[2] = {dl + (loud - dl) * s.link, dr + (loud - dr) * s.link};
        double out[2];
        for (int c = 0; c < 2; ++c) {
            double target;
            if (s.curve && s.mode == 0)
                target = levels[c] - s.curve->outDb(levels[c]);
            else if (s.mode == 1)
                target = expansionDb(levels[c], s.threshold, s.ratio, s.knee, s.range);
            else if (s.mode == 2) // upward: lift what is under the threshold toward it
                target = levels[c] < s.floor ? 0.0 : -std::min(s.range, compressionDb(-levels[c], -s.threshold, s.ratio, s.knee));
            else
                target = compressionDb(levels[c], s.threshold, s.ratio, s.knee);
            // Expansion opens (reduction falls) on the attack, as a gate does.
            out[c] = s.mode == 1 ? m_ball[c].run(target, s.release, s.attack) : m_ball[c].run(target, s.attack, s.release);
            if (s.autoRelease && s.mode == 0)
                out[c] = std::max(out[c], m_slow[c].run(target, s.slowAttack, s.slowRelease));
        }
        reduceL = out[0];
        reduceR = out[1];
    }

private:
    Biquad m_hp[2], m_lp[2];
    double m_hpHz = -1, m_hpRate = 0, m_lpHz = -1, m_lpRate = 0;
    Detector m_det[2];
    Ballistics m_ball[2], m_slow[2];
};

// Polyphase 2x/4x/8x oversampling for nonlinear effects (Kaiser-windowed
// sinc): up() makes `factor` samples from one, down() filters `factor` back
// into one. Both filters together delay by latency() samples. `taps` per
// phase sets the filters' sharpness: 16 leaves a ~15 kHz transition band
// (fine for peak estimates); kHighQuality's 48 narrows it to ~5 kHz, so
// what a hard curve makes above Nyquist is filtered out rather than folded
// back into the top octave.
class Oversampler {
public:
    static constexpr int kHighQuality = 48;
    static int latencyFor(int factor, int taps) { return factor > 1 ? (taps * factor - 1) / factor : 0; }
    void setup(int factor, int taps = 16);
    int factor() const { return m_factor; }
    void clear();
    int latency() const { return latencyFor(m_factor, m_taps); }
    inline void up(int c, float x, float *out)
    {
        if (m_factor == 1) {
            out[0] = x;
            return;
        }
        std::vector<float> &h = m_upHistory[c];
        m_upIndex[c] = m_upIndex[c] == 0 ? m_taps - 1 : m_upIndex[c] - 1;
        h[m_upIndex[c]] = x;
        h[m_upIndex[c] + m_taps] = x; // mirrored, so reads never wrap
        const float *hist = h.data() + m_upIndex[c];
        for (int p = 0; p < m_factor; ++p)
            out[p] = dot(m_phases.data() + size_t(p) * size_t(m_taps), hist, m_taps) * float(m_factor);
    }
    inline float down(int c, const float *in)
    {
        if (m_factor == 1)
            return in[0];
        const int n = m_taps * m_factor;
        std::vector<float> &h = m_downHistory[c];
        for (int p = 0; p < m_factor; ++p) {
            m_downIndex[c] = m_downIndex[c] == 0 ? n - 1 : m_downIndex[c] - 1;
            h[size_t(m_downIndex[c])] = in[p];
            h[size_t(m_downIndex[c] + n)] = in[p];
        }
        return dot(m_kernel.data(), h.data() + m_downIndex[c], n);
    }
    // A dot product over a multiple of 8, in eight independent lanes so
    // the compiler can keep it in vector registers (no reassociation
    // needed, so no fast-math).
    static inline float dot(const float *a, const float *b, int n)
    {
        float lane[8] = {};
        for (int k = 0; k < n; k += 8)
            for (int j = 0; j < 8; ++j)
                lane[j] += a[k + j] * b[k + j];
        return ((lane[0] + lane[4]) + (lane[1] + lane[5])) + ((lane[2] + lane[6]) + (lane[3] + lane[7]));
    }

private:
    int m_taps = 16;
    int m_factor = 1;
    std::vector<float> m_kernel, m_phases;
    std::vector<float> m_upHistory[2], m_downHistory[2];
    int m_upIndex[2] = {0, 0}, m_downIndex[2] = {0, 0};
};

}
