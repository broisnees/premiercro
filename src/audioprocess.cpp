#include "audioprocess.h"

#include "audiodsp.h"
#include "audiofx.h"
#include "effects.h"

#include <QFile>
#include <QSaveFile>
#include <algorithm>
#include <cmath>
#include <complex>
#include <random>
#include <cstring>

namespace audioprocess {

namespace {

double rmsOf(const Buffer &b)
{
    if (b.empty())
        return 0;
    double sum = 0;
    for (float v : b)
        sum += double(v) * v;
    return std::sqrt(sum / double(b.size()));
}

// Linear prediction coefficients (order `order`) fitted to the segments in
// `parts` by least squares over every whole window in each (the covariance
// method: no window, so a steady tone is predicted without decay), with a
// touch of ridge for stability: x[t] ≈ Σ a[j] x[t-j], a[0] unused.
std::vector<double> lpc(const std::vector<std::vector<double>> &parts, int order)
{
    const size_t p = size_t(order);
    std::vector<double> m(p * p, 0.0), v(p, 0.0), a(p + 1, 0.0);
    for (const std::vector<double> &x : parts)
        for (size_t t = p; t < x.size(); ++t)
            for (size_t i = 0; i < p; ++i) {
                const double xi = x[t - 1 - i];
                v[i] += xi * x[t];
                for (size_t j = 0; j < p; ++j)
                    m[i * p + j] += xi * x[t - 1 - j];
            }
    double trace = 0;
    for (size_t i = 0; i < p; ++i)
        trace += m[i * p + i];
    if (trace <= 1e-12)
        return a;
    for (size_t i = 0; i < p; ++i)
        m[i * p + i] += trace / double(p) * 1e-9 + 1e-15;
    // Gaussian elimination with partial pivoting.
    for (size_t col = 0; col < p; ++col) {
        size_t pivot = col;
        for (size_t r = col + 1; r < p; ++r)
            if (std::abs(m[r * p + col]) > std::abs(m[pivot * p + col]))
                pivot = r;
        if (std::abs(m[pivot * p + col]) < 1e-30)
            return std::vector<double>(p + 1, 0.0);
        if (pivot != col) {
            for (size_t j = 0; j < p; ++j)
                std::swap(m[col * p + j], m[pivot * p + j]);
            std::swap(v[col], v[pivot]);
        }
        for (size_t r = col + 1; r < p; ++r) {
            const double f = m[r * p + col] / m[col * p + col];
            for (size_t j = col; j < p; ++j)
                m[r * p + j] -= f * m[col * p + j];
            v[r] -= f * v[col];
        }
    }
    for (size_t i = p; i-- > 0;) {
        double sum = v[i];
        for (size_t j = i + 1; j < p; ++j)
            sum -= m[i * p + j] * a[j + 1];
        a[i + 1] = sum / m[i * p + i];
    }
    return a;
}

// Fills channel `c` of [from, to) by prediction from both sides, cross-faded.
void lpcFill(Buffer &b, int c, int64_t from, int64_t to)
{
    const int64_t total = frames(b), gap = to - from;
    if (gap <= 0)
        return;
    const int64_t context = std::clamp<int64_t>(gap * 4, 64, 2048);
    const int64_t leftFrom = std::max<int64_t>(0, from - context), rightTo = std::min(total, to + context);
    std::vector<std::vector<double>> sides(2);
    float most = 0;
    for (int64_t i = leftFrom; i < from; ++i)
        sides[0].push_back(b[size_t(i) * 2 + size_t(c)]);
    for (int64_t i = to; i < rightTo; ++i)
        sides[1].push_back(b[size_t(i) * 2 + size_t(c)]);
    for (const auto &side : sides)
        for (double v : side)
            most = std::max(most, float(std::abs(v)));
    const int64_t shortest = std::min(int64_t(sides[0].size()), int64_t(sides[1].size()));
    const int order = int(std::clamp<int64_t>(shortest / 4, 2, 32));
    const std::vector<double> a = shortest > order * 2 ? lpc(sides, order) : std::vector<double>(static_cast<size_t>(order) + 1, 0.0);
    auto at = [&](int64_t i) { return i >= 0 && i < total ? double(b[size_t(i) * 2 + size_t(c)]) : 0.0; };
    std::vector<double> fwd(static_cast<size_t>(gap)), bwd(static_cast<size_t>(gap));
    const double limit = std::max(1e-6, double(most) * 1.5);
    for (int64_t t = 0; t < gap; ++t) {
        double f = 0;
        for (int j = 1; j <= order; ++j) {
            const int64_t i = from + t - j;
            f += a[size_t(j)] * (i >= from ? fwd[size_t(i - from)] : at(i));
        }
        fwd[size_t(t)] = std::clamp(f, -limit, limit);
    }
    for (int64_t t = gap - 1; t >= 0; --t) {
        double v = 0;
        for (int j = 1; j <= order; ++j) {
            const int64_t i = from + t + j;
            v += a[size_t(j)] * (i < to ? bwd[size_t(i - from)] : at(i));
        }
        bwd[size_t(t)] = std::clamp(v, -limit, limit);
    }
    for (int64_t t = 0; t < gap; ++t) {
        const double w = double(t + 1) / double(gap + 1);
        b[size_t(from + t) * 2 + size_t(c)] = float(fwd[size_t(t)] * (1 - w) + bwd[size_t(t)] * w);
    }
}

// RMS level in dB per 10 ms window (the louder channel).
std::vector<double> windowLevels(const Buffer &b, int rate, int64_t &window)
{
    window = std::max<int64_t>(1, rate / 100);
    const int64_t n = frames(b);
    std::vector<double> out(static_cast<size_t>((n + window - 1) / window));
    for (size_t w = 0; w < out.size(); ++w) {
        double l = 0, r = 0;
        const int64_t a = int64_t(w) * window, e = std::min(n, a + window);
        for (int64_t i = a; i < e; ++i) {
            l += double(b[size_t(i) * 2]) * b[size_t(i) * 2];
            r += double(b[size_t(i) * 2 + 1]) * b[size_t(i) * 2 + 1];
        }
        out[w] = 10 * std::log10(std::max(std::max(l, r) / double(std::max<int64_t>(1, e - a)), 1e-20));
    }
    return out;
}

}

// ---- Levels ----

Stats stats(const Buffer &b, int rate)
{
    Stats s;
    const int64_t n = frames(b);
    if (n == 0)
        return s;
    double peak = 0, sum = 0, dl = 0, dr = 0;
    for (int64_t i = 0; i < n; ++i) {
        const float l = b[size_t(i) * 2], r = b[size_t(i) * 2 + 1];
        peak = std::max({peak, double(std::abs(l)), double(std::abs(r))});
        sum += double(l) * l + double(r) * r;
        dl += l;
        dr += r;
        s.clipped += (std::abs(l) >= 0.99999f) + (std::abs(r) >= 0.99999f);
    }
    s.peakDb = dsp::gainToDb(peak);
    s.rmsDb = dsp::gainToDb(std::sqrt(sum / double(n * 2)));
    s.dcLeft = dl / double(n);
    s.dcRight = dr / double(n);
    dsp::LoudnessMeter meter;
    meter.setup(rate);
    meter.run(b.data(), int(std::min<int64_t>(n, INT32_MAX)));
    s.lufs = meter.integrated();
    s.truePeakDb = meter.truePeakDb();
    s.lra = meter.range();
    return s;
}

double contrastDb(const Buffer &foreground, const Buffer &background)
{
    return dsp::gainToDb(rmsOf(foreground)) - dsp::gainToDb(rmsOf(background));
}

void removeDc(Buffer &b)
{
    const int64_t n = frames(b);
    if (n == 0)
        return;
    for (int c = 0; c < 2; ++c) {
        double sum = 0;
        for (int64_t i = 0; i < n; ++i)
            sum += b[size_t(i) * 2 + size_t(c)];
        const float mean = float(sum / double(n));
        for (int64_t i = 0; i < n; ++i)
            b[size_t(i) * 2 + size_t(c)] -= mean;
    }
}

double removeWowFlutter(Buffer &b, int rate, double amount)
{
    const int64_t n = frames(b);
    constexpr int size = 2048;
    const int hop = std::max(32, rate / 375);
    if (n < size * 2 || rate <= 0)
        return 0;
    amount = std::clamp(amount, 0.0, 1.0);
    // 1. Per hop, how much the strongest steady partials moved in log
    // frequency (phase-vocoder instantaneous frequency, frame to frame).
    dsp::Fft fft;
    fft.setup(size);
    std::vector<float> window(size);
    for (int i = 0; i < size; ++i)
        window[size_t(i)] = float(0.5 - 0.5 * std::cos(2 * M_PI * i / size));
    const int bins = size / 2;
    const int lo = std::max(2, int(80.0 * size / rate)), hi = std::min(bins - 2, int(5000.0 * size / rate));
    std::vector<std::complex<float>> spec(size);
    const size_t binCount = size_t(bins);
    std::vector<float> mag(binCount), lastMag(binCount, 0.0f), phase(binCount), lastPhase(binCount), freq(binCount), lastFreq(binCount, 0.0f);
    const int64_t count = (n - size) / hop + 1;
    std::vector<double> slope(size_t(count), 0.0);
    std::vector<std::pair<float, int>> peaks;
    for (int64_t f = 0; f < count; ++f) {
        const size_t at = size_t(f * hop) * 2;
        for (int i = 0; i < size; ++i)
            spec[size_t(i)] = {window[size_t(i)] * 0.5f * (b[at + size_t(i) * 2] + b[at + size_t(i) * 2 + 1]), 0.0f};
        fft.forward(spec.data());
        float top = 0;
        for (int k = lo; k <= hi; ++k) {
            mag[size_t(k)] = std::abs(spec[size_t(k)]);
            phase[size_t(k)] = std::arg(spec[size_t(k)]);
            top = std::max(top, mag[size_t(k)]);
        }
        for (int k = lo; k <= hi; ++k) {
            double d = phase[size_t(k)] - lastPhase[size_t(k)] - 2 * M_PI * k * hop / size;
            d -= 2 * M_PI * std::round(d / (2 * M_PI));
            freq[size_t(k)] = float(k + d * size / (2 * M_PI * hop));
        }
        // Spectral flux: a frame where the sound itself changes (an onset,
        // a note change) says nothing about the speed.
        double flux = 0, total = 0;
        for (int k = lo; k <= hi; ++k) {
            flux += std::abs(mag[size_t(k)] - lastMag[size_t(k)]);
            total += mag[size_t(k)];
        }
        if (f >= 2 && top > 1e-4f && flux < 0.1 * total) {
            peaks.clear();
            for (int k = lo + 1; k < hi; ++k) {
                const float m = mag[size_t(k)];
                if (m > top * 0.03f && m >= mag[size_t(k - 1)] && m > mag[size_t(k + 1)])
                    peaks.push_back({m, k});
            }
            const size_t keep = std::min<size_t>(8, peaks.size());
            std::partial_sort(peaks.begin(), peaks.begin() + ptrdiff_t(keep), peaks.end(), std::greater<>());
            double sum = 0, weight = 0;
            for (size_t i = 0; i < keep; ++i) {
                const int k = peaks[i].second;
                // Only partials holding steady: an onset or a decay is a
                // note, not a wobble.
                if (lastFreq[size_t(k)] <= 0 || freq[size_t(k)] <= 0 || std::abs(peaks[i].first - lastMag[size_t(k)]) > 0.05f * peaks[i].first)
                    continue;
                const double r = std::log(double(freq[size_t(k)]) / lastFreq[size_t(k)]);
                if (std::abs(r) > 0.0015) // faster than any wobble: a note change
                    continue;
                sum += r * peaks[i].first;
                weight += peaks[i].first;
            }
            if (weight > 0)
                slope[size_t(f)] = sum / weight;
        }
        std::swap(phase, lastPhase);
        std::swap(freq, lastFreq);
        std::swap(mag, lastMag);
    }
    // 2. Integrate to log speed and keep 0.3..12 Hz: a short centered
    // average less a long one (zero phase, so nothing shifts).
    std::vector<double> speed(size_t(count), 0.0), prefix(size_t(count) + 1, 0.0);
    double acc = 0;
    for (int64_t f = 0; f < count; ++f) {
        acc += slope[size_t(f)];
        speed[size_t(f)] = acc;
        prefix[size_t(f) + 1] = prefix[size_t(f)] + acc;
    }
    const double frameRate = double(rate) / hop;
    auto average = [&](int64_t f, int64_t half) {
        const int64_t a = std::max<int64_t>(0, f - half), z = std::min<int64_t>(count - 1, f + half);
        return (prefix[size_t(z) + 1] - prefix[size_t(a)]) / double(z - a + 1);
    };
    const int64_t shortHalf = std::max<int64_t>(1, int64_t(frameRate / 24 / 2)), longHalf = std::max<int64_t>(2, int64_t(frameRate / 0.3 / 2));
    std::vector<double> wobble(static_cast<size_t>(count));
    double peak = 0;
    for (int64_t f = 0; f < count; ++f) {
        wobble[size_t(f)] = average(f, shortHalf) - average(f, longHalf);
        peak = std::max(peak, std::abs(wobble[size_t(f)]));
    }
    if (amount <= 0)
        return peak * 100;
    // 3. Read the input at the inverse speed: where it ran fast its cycles
    // sit packed together, so step through them slower, and every partial
    // lands back on its true pitch.
    const Buffer in = b;
    const double centre = size / 2.0;
    auto speedAt = [&](double p) {
        const double x = std::clamp((p - centre) / hop, 0.0, double(count - 1));
        const int64_t i = std::min<int64_t>(int64_t(x), count - 2 < 0 ? 0 : count - 2);
        const double t = x - double(i);
        const double w = count > 1 ? wobble[size_t(i)] * (1 - t) + wobble[size_t(i) + 1] * t : wobble[0];
        return std::exp(-amount * w);
    };
    auto sample = [&](int64_t i, int c) { return in[size_t(std::clamp<int64_t>(i, 0, n - 1)) * 2 + size_t(c)]; };
    double p = 0;
    for (int64_t i = 0; i < n; ++i) {
        const int64_t k = int64_t(std::floor(p));
        const float t = float(p - double(k));
        for (int c = 0; c < 2; ++c) {
            // Catmull-Rom.
            const float y0 = sample(k - 1, c), y1 = sample(k, c), y2 = sample(k + 1, c), y3 = sample(k + 2, c);
            b[size_t(i) * 2 + size_t(c)] = y1 + 0.5f * t * (y2 - y0 + t * (2 * y0 - 5 * y1 + 4 * y2 - y3 + t * (3 * (y1 - y2) + y3 - y0)));
        }
        p += speedAt(p);
    }
    return peak * 100;
}

void normalize(Buffer &b, double peakDb, bool removeDcOffset, bool independent)
{
    if (removeDcOffset)
        removeDc(b);
    const double target = dsp::dbToGain(peakDb);
    float peak[2] = {0, 0};
    for (size_t i = 0; i < b.size(); ++i)
        peak[i % 2] = std::max(peak[i % 2], std::abs(b[i]));
    if (!independent)
        peak[0] = peak[1] = std::max(peak[0], peak[1]);
    for (int c = 0; c < 2; ++c) {
        if (peak[c] <= 0)
            continue;
        const float g = float(target / peak[c]);
        for (size_t i = size_t(c); i < b.size(); i += 2)
            b[i] *= g;
    }
}

bool normalizeLoudness(Buffer &b, int rate, double target, bool rms)
{
    double now;
    if (rms) {
        const double level = rmsOf(b);
        if (level <= 1e-9)
            return false;
        now = dsp::gainToDb(level);
    } else {
        dsp::LoudnessMeter meter;
        meter.setup(rate);
        meter.run(b.data(), int(frames(b)));
        now = meter.integrated();
        if (now <= -69.9)
            return false;
    }
    amplify(b, target - now);
    return true;
}

void amplify(Buffer &b, double db)
{
    const float g = float(dsp::dbToGain(db));
    for (float &v : b)
        v *= g;
}

// ---- Editing ----

void reverse(Buffer &b)
{
    const int64_t n = frames(b);
    for (int64_t i = 0, j = n - 1; i < j; ++i, --j) {
        std::swap(b[size_t(i) * 2], b[size_t(j) * 2]);
        std::swap(b[size_t(i) * 2 + 1], b[size_t(j) * 2 + 1]);
    }
}

namespace {

// Average power per bin (size/2 + 1) of a stereo buffer's mid, over frames
// louder than -60 dBFS RMS (Hann, half overlap); empty when none are.
std::vector<double> averageSpectrum(const Buffer &b, int size)
{
    const int64_t n = frames(b);
    dsp::Fft fft;
    fft.setup(size);
    std::vector<std::complex<float>> data(static_cast<size_t>(size));
    std::vector<double> power(size_t(size / 2 + 1), 0.0);
    int used = 0;
    for (int64_t at = 0; at + size <= n; at += size / 2) {
        double energy = 0;
        for (int i = 0; i < size; ++i) {
            const float m = 0.5f * (b[size_t(at + i) * 2] + b[size_t(at + i) * 2 + 1]);
            energy += double(m) * m;
            data[size_t(i)] = {m * float(0.5 - 0.5 * std::cos(2 * M_PI * (i + 0.5) / size)), 0.0f};
        }
        if (energy / size < 1e-6) // under -60 dBFS RMS: silence, not tone
            continue;
        fft.forward(data.data());
        for (int k = 0; k <= size / 2; ++k)
            power[size_t(k)] += std::norm(data[size_t(k)]);
        ++used;
    }
    if (used == 0)
        return {};
    for (double &p : power)
        p /= used;
    return power;
}

}

void matchEq(Buffer &b, const Buffer &reference, int rate, double amount, double maxDb, const std::vector<double> &curveHz,
             std::vector<double> *curveDb)
{
    constexpr int size = 4096;
    const std::vector<double> mine = averageSpectrum(b, size), theirs = averageSpectrum(reference, size);
    if (mine.empty() || theirs.empty())
        return;
    const int bins = size / 2 + 1;
    const double hzPerBin = double(rate) / size;
    // The difference in dB, third-octave smoothed.
    std::vector<double> raw(static_cast<size_t>(bins)), diff(static_cast<size_t>(bins), 0.0);
    for (int k = 0; k < bins; ++k)
        raw[size_t(k)] = 10 * std::log10((theirs[size_t(k)] + 1e-12) / (mine[size_t(k)] + 1e-12));
    const double third = std::pow(2.0, 1.0 / 6);
    for (int k = 1; k < bins; ++k) {
        const int lo = std::max(1, int(std::floor(k / third))), hi = std::min(bins - 1, int(std::ceil(k * third)));
        double sum = 0;
        for (int j = lo; j <= hi; ++j)
            sum += raw[size_t(j)];
        diff[size_t(k)] = sum / (hi - lo + 1);
    }
    diff[0] = diff[1];
    // Tone only: the average over 100 Hz-10 kHz comes off, so the level stays.
    double mean = 0;
    int counted = 0;
    for (int k = 1; k < bins; ++k) {
        const double hz = k * hzPerBin;
        if (hz >= 100 && hz <= 10000) {
            mean += diff[size_t(k)];
            ++counted;
        }
    }
    mean = counted ? mean / counted : 0;
    const double scale = std::clamp(amount, 0.0, 100.0) / 100, limit = std::clamp(maxDb, 0.0, 30.0);
    std::vector<double> gainDb(static_cast<size_t>(bins));
    for (int k = 0; k < bins; ++k) {
        const double hz = k * hzPerBin;
        // Under 30 Hz and over 18 kHz the estimate is mostly noise: fade to flat.
        const double trust = hz < 30 ? hz / 30 : hz > 18000 ? std::max(0.0, 1 - (hz - 18000) / 2000) : 1.0;
        gainDb[size_t(k)] = std::clamp(diff[size_t(k)] - mean, -limit, limit) * scale * trust;
    }
    if (curveDb) {
        curveDb->clear();
        for (double hz : curveHz) {
            const double at = std::clamp(hz / hzPerBin, 0.0, double(bins - 1));
            const int k = std::min(bins - 2, int(at));
            curveDb->push_back(gainDb[size_t(k)] + (gainDb[size_t(k + 1)] - gainDb[size_t(k)]) * (at - k));
        }
    }
    // Linear-phase FIR of `size` taps from the curve (zero phase, centred,
    // Hann-windowed), run by FFT overlap-add on blocks of `size`.
    dsp::Fft fft;
    fft.setup(size * 2);
    std::vector<std::complex<float>> kernel(static_cast<size_t>(size) * 2);
    {
        std::vector<std::complex<float>> h(static_cast<size_t>(size));
        dsp::Fft small;
        small.setup(size);
        for (int k = 0; k < size; ++k) {
            const int bin = k <= size / 2 ? k : size - k;
            h[size_t(k)] = {float(dsp::dbToGain(gainDb[size_t(bin)])), 0.0f};
        }
        small.inverse(h.data());
        for (int i = 0; i < size; ++i) {
            const int from = (i + size / 2) % size; // centre the impulse
            const double w = 0.5 - 0.5 * std::cos(2 * M_PI * (i + 0.5) / size);
            kernel[size_t(i)] = {float(h[size_t(from)].real() / size * w), 0.0f};
        }
        fft.forward(kernel.data());
    }
    const int64_t n = frames(b);
    const int delay = size / 2;
    Buffer out(size_t(n + size * 2) * 2, 0.0f);
    std::vector<std::complex<float>> block(static_cast<size_t>(size) * 2);
    for (int c = 0; c < 2; ++c) {
        for (int64_t at = 0; at < n; at += size) {
            std::fill(block.begin(), block.end(), std::complex<float>());
            for (int i = 0; i < size && at + i < n; ++i)
                block[size_t(i)] = {b[size_t(at + i) * 2 + c], 0.0f};
            fft.forward(block.data());
            for (size_t k = 0; k < block.size(); ++k)
                block[k] *= kernel[k];
            fft.inverse(block.data());
            for (int i = 0; i < size * 2; ++i)
                out[size_t(at + i) * 2 + c] += block[size_t(i)].real() / float(size * 2);
        }
    }
    for (int64_t i = 0; i < n; ++i) {
        b[size_t(i) * 2] = out[size_t(i + delay) * 2];
        b[size_t(i) * 2 + 1] = out[size_t(i + delay) * 2 + 1];
    }
}

std::vector<double> plotSpectrum(const Buffer &b, int size, SpectrumWindow window)
{
    size = std::clamp(size, 64, 65536);
    if ((size & (size - 1)) != 0)
        size = 1 << int(std::round(std::log2(double(size))));
    const int64_t frames = int64_t(b.size() / 2);
    std::vector<double> power(size_t(size / 2 + 1), 0.0);
    if (frames <= 0)
        return power;
    std::vector<double> w(static_cast<size_t>(size));
    double sum = 0;
    for (int i = 0; i < size; ++i) {
        const double x = 2 * M_PI * i / size;
        double v = 1;
        switch (window) {
        case WindowHann: v = 0.5 - 0.5 * std::cos(x); break;
        case WindowHamming: v = 0.54 - 0.46 * std::cos(x); break;
        case WindowBlackman: v = 0.42 - 0.5 * std::cos(x) + 0.08 * std::cos(2 * x); break;
        case WindowBlackmanHarris: v = 0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2 * x) - 0.01168 * std::cos(3 * x); break;
        case WindowRectangular: v = 1; break;
        }
        w[size_t(i)] = v;
        sum += v;
    }
    dsp::Fft fft;
    fft.setup(size);
    std::vector<std::complex<float>> buf(static_cast<size_t>(size));
    int count = 0;
    // A clip shorter than a frame is zero-padded into one.
    for (int64_t start = 0; count == 0 || start + size <= frames; start += size / 2) {
        for (int i = 0; i < size; ++i) {
            const int64_t s = start + i;
            const float mid = s < frames ? 0.5f * (b[size_t(s * 2)] + b[size_t(s * 2 + 1)]) : 0.0f;
            buf[size_t(i)] = {float(mid * w[size_t(i)]), 0.0f};
        }
        fft.forward(buf.data());
        for (int k = 0; k <= size / 2; ++k)
            power[size_t(k)] += std::norm(buf[size_t(k)]);
        ++count;
        if (start + size >= frames)
            break;
    }
    // A sine of amplitude A peaks at A·sum/2 in its bin.
    const double scale = 4.0 / (sum * sum) / count;
    for (double &p : power)
        p = 10 * std::log10(p * scale + 1e-30);
    return power;
}

double spectrumPeakHz(const std::vector<double> &db, int rate, double *peakDb)
{
    if (db.size() < 4)
        return NAN;
    const int size = int(db.size() - 1) * 2;
    // Past DC's skirt.
    size_t best = 2;
    for (size_t k = 3; k + 1 < db.size(); ++k)
        if (db[k] > db[best])
            best = k;
    const double a = db[best - 1], c = db[best], e = db[best + 1];
    const double denominator = a - 2 * c + e;
    const double offset = std::abs(denominator) > 1e-12 ? std::clamp(0.5 * (a - e) / denominator, -0.5, 0.5) : 0.0;
    if (peakDb)
        *peakDb = c - 0.25 * (a - e) * offset;
    return (double(best) + offset) * rate / size;
}

std::vector<EqMove> speechEqMoves(const std::vector<double> &db, int rate)
{
    std::vector<EqMove> moves;
    if (db.size() < 64 || rate <= 0)
        return moves;
    const double binHz = double(rate) / double((db.size() - 1) * 2);
    // The mean power (as dB) between two frequencies.
    auto level = [&](double from, double to) {
        const int a = std::max(1, int(std::ceil(from / binHz))), b = std::min(int(db.size()) - 1, int(std::floor(to / binHz)));
        double sum = 0;
        int n = 0;
        for (int k = a; k <= b; ++k, ++n)
            sum += std::pow(10.0, db[size_t(k)] / 10);
        return n ? 10 * std::log10(std::max(sum / n, 1e-20)) : -200.0;
    };
    auto excessAt = [&](double hz) {
        const double third = level(hz * std::exp2(-1.0 / 6), hz * std::exp2(1.0 / 6));
        // The surroundings: a third of an octave a whole octave either side.
        double around = 0;
        int n = 0;
        for (double o = -1; o <= 1.001; o += 1.0 / 3) {
            if (std::abs(o) < 0.4)
                continue;
            const double f = hz * std::exp2(o);
            around += level(f * std::exp2(-1.0 / 6), f * std::exp2(1.0 / 6));
            ++n;
        }
        return third - around / n;
    };
    for (const auto &[from, to] : {std::pair{120.0, 350.0}, std::pair{350.0, 900.0}}) {
        double bestHz = 0, best = 1.5; // under 1.5 dB isn't worth a cut
        for (double hz = from; hz <= to; hz *= std::exp2(1.0 / 12)) {
            const double excess = excessAt(hz);
            if (excess > best && (moves.empty() || std::abs(std::log2(hz / moves.back().hz)) > 0.66)) {
                best = excess;
                bestHz = hz;
            }
        }
        if (bestHz > 0)
            moves.push_back({bestHz, -std::min(6.0, best * 0.8), 1.4});
    }
    return moves;
}

QString noteName(double hz, double *cents)
{
    if (!(hz > 0))
        return {};
    static const char *names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const double midi = 69 + 12 * std::log2(hz / 440.0);
    const int nearest = int(std::lround(midi));
    if (cents)
        *cents = (midi - nearest) * 100;
    return QString::fromLatin1(names[((nearest % 12) + 12) % 12]) + QString::number(nearest / 12 - 1);
}

bool spectralRepair(Buffer &b, int rate, int64_t from, int64_t to, double lowHz, double highHz, const std::function<bool(double)> &progress)
{
    const int64_t n = frames(b);
    from = std::clamp<int64_t>(from, 0, n);
    to = std::clamp<int64_t>(to, from, n);
    if (to <= from || rate <= 0 || highHz <= lowHz)
        return true;
    constexpr int size = 2048, hop = size / 4;
    const int bins = size / 2;
    const double binHz = double(rate) / size;
    const int lo = std::clamp(int(std::floor(lowHz / binHz)), 0, bins), hi = std::clamp(int(std::ceil(highHz / binHz)), lo, bins);
    // Frames on a grid from well before the area to well after it: the
    // context either side (a quarter second) and a frame of overlap.
    const int64_t context = rate / 4;
    const int64_t k0 = (from - context - size) / hop - 1, k1 = (to + context + size) / hop + 1;
    const int64_t count = k1 - k0 + 1;
    dsp::Fft fft;
    fft.setup(size);
    std::vector<float> window(size);
    for (int i = 0; i < size; ++i)
        window[size_t(i)] = float(0.5 - 0.5 * std::cos(2 * M_PI * i / size));
    auto sampleAt = [&](int64_t i, int c) { return i >= 0 && i < n ? b[size_t(i) * 2 + size_t(c)] : 0.0f; };
    // Inside: the frame touches the area. Before/after: the whole frame
    // is clear of it, within the context.
    auto inside = [&](int64_t k) { return k * hop < to && k * hop + size > from; };
    const int64_t outFrom = k0 * hop + size, outTo = k1 * hop; // fully covered by frames
    Buffer out(b);
    std::vector<std::complex<float>> spec(size);
    std::vector<std::vector<std::complex<float>>> spectra(static_cast<size_t>(count));
    std::mt19937 random(12345);
    std::uniform_real_distribution<float> angle(-float(M_PI), float(M_PI));
    for (int c = 0; c < 2; ++c) {
        std::vector<double> before(size_t(bins) + 1, 0.0), after(size_t(bins) + 1, 0.0);
        int beforeCount = 0, afterCount = 0;
        for (int64_t k = k0; k <= k1; ++k) {
            auto &frame = spectra[size_t(k - k0)];
            frame.resize(size_t(bins) + 1);
            for (int i = 0; i < size; ++i)
                spec[size_t(i)] = {window[size_t(i)] * sampleAt(k * hop + i, c), 0.0f};
            fft.forward(spec.data());
            std::copy(spec.begin(), spec.begin() + bins + 1, frame.begin());
            const int64_t start = k * hop, end = start + size;
            std::vector<double> *side = end <= from && start >= from - context - size ? &before : start >= to && end <= to + context + size ? &after : nullptr;
            if (side) {
                for (int j = 0; j <= bins; ++j)
                    (*side)[size_t(j)] += std::log(std::abs(frame[size_t(j)]) + 1e-9);
                ++(side == &before ? beforeCount : afterCount);
            }
            if (progress && !progress(0.5 * (c + 0.25 * double(k - k0) / double(count))))
                return false;
        }
        if (beforeCount == 0 && afterCount == 0)
            continue;
        for (int j = 0; j <= bins; ++j) {
            before[size_t(j)] = beforeCount ? before[size_t(j)] / beforeCount : after[size_t(j)] / afterCount;
            after[size_t(j)] = afterCount ? after[size_t(j)] / afterCount : before[size_t(j)];
        }
        // Inside, every bin of the band takes the level gliding from before
        // to after; its own phase stays where there is any (so what was
        // there under the noise keeps its shape), and where there isn't,
        // the phase carries on turning as it did just before, so the fill
        // adds up across overlapping frames instead of cancelling.
        int64_t firstInside = -1, lastInside = -1;
        for (int64_t k = k0; k <= k1; ++k)
            if (inside(k)) {
                if (firstInside < 0)
                    firstInside = k;
                lastInside = k;
            }
        if (firstInside < 0)
            continue;
        std::vector<float> advance(size_t(bins) + 1, 0.0f);
        const int64_t lastBefore = firstInside - 1;
        for (int j = 0; j <= bins; ++j) {
            const double expected = 2 * M_PI * j * hop / size;
            if (lastBefore - 1 >= k0) {
                double d = std::arg(spectra[size_t(lastBefore - k0)][size_t(j)]) - std::arg(spectra[size_t(lastBefore - 1 - k0)][size_t(j)]) - expected;
                d -= 2 * M_PI * std::round(d / (2 * M_PI));
                advance[size_t(j)] = float(expected + d);
            } else {
                advance[size_t(j)] = float(expected);
            }
        }
        for (int64_t k = firstInside; k <= lastInside; ++k) {
            auto &frame = spectra[size_t(k - k0)];
            const auto &previous = spectra[size_t(k - 1 - k0)];
            const double t = lastInside > firstInside ? double(k - firstInside) / double(lastInside - firstInside) : 0.5;
            for (int j = lo; j <= hi; ++j) {
                // Half a bin of taper at the band's edges.
                const double edge = j == lo || j == hi ? 0.5 : 1.0;
                const double target = std::exp(before[size_t(j)] * (1 - t) + after[size_t(j)] * t);
                const std::complex<float> v = frame[size_t(j)];
                const double mag = std::abs(v);
                std::complex<float> unit;
                if (mag > target * 0.7)
                    unit = v / float(mag);
                else if (std::abs(previous[size_t(j)]) > 1e-12f)
                    unit = std::polar(1.0f, std::arg(previous[size_t(j)]) + advance[size_t(j)]);
                else
                    unit = std::polar(1.0f, angle(random));
                frame[size_t(j)] = unit * float(target * edge + mag * (1 - edge));
            }
            if (progress && !progress(0.5 * (c + 0.25 + 0.25 * double(k - firstInside) / double(lastInside - firstInside + 1))))
                return false;
        }
        std::vector<double> accum(size_t(outTo - outFrom), 0.0);
        for (int64_t k = k0; k <= k1; ++k) {
            const auto &frame = spectra[size_t(k - k0)];
            for (int j = 0; j <= bins; ++j)
                spec[size_t(j)] = frame[size_t(j)];
            for (int j = 1; j < bins; ++j)
                spec[size_t(size - j)] = std::conj(spec[size_t(j)]);
            fft.inverse(spec.data());
            // Hann in and out at a quarter hop sums to 1.5.
            for (int i = 0; i < size; ++i) {
                const int64_t at = k * hop + i;
                if (at >= outFrom && at < outTo)
                    accum[size_t(at - outFrom)] += double(spec[size_t(i)].real()) * window[size_t(i)] / (size * 1.5);
            }
            if (progress && !progress(0.5 * (c + 0.5 + 0.5 * double(k - k0) / double(count))))
                return false;
        }
        // Only the frames that changed are written back; the rest is
        // the original exactly.
        const int64_t a = std::max<int64_t>({0, outFrom, firstInside * hop}), z = std::min<int64_t>({n, outTo, lastInside * hop + size});
        for (int64_t i = a; i < z; ++i)
            out[size_t(i) * 2 + size_t(c)] = float(accum[size_t(i - outFrom)]);
    }
    b.swap(out);
    return true;
}

void spectralEdit(Buffer &b, int rate, int64_t from, int64_t to, double lowHz, double highHz, SpectralMode mode, double gainDb)
{
    const int64_t frames = int64_t(b.size() / 2);
    from = std::clamp<int64_t>(from, 0, frames);
    to = std::clamp<int64_t>(to, from, frames);
    if (to <= from || rate <= 0)
        return;
    constexpr int kSize = 4096, kHop = kSize / 4;
    const int bins = kSize / 2;
    const double binHz = double(rate) / kSize;
    lowHz = std::max(0.0, lowHz);
    highHz = std::min(highHz, rate / 2.0);
    if (highHz <= lowHz)
        return;
    // Gain each bin gets, edges eased over two bins either side.
    const double inside = mode == SpectralDelete ? 0.0 : mode == SpectralGain ? std::pow(10.0, gainDb / 20) : 1.0;
    const double outside = mode == SpectralKeepOnly ? 0.0 : 1.0;
    std::vector<double> binGain(size_t(bins + 1));
    for (int k = 0; k <= bins; ++k) {
        const double hz = k * binHz;
        const double ease = 2 * binHz;
        const double in = std::clamp(std::min(hz - (lowHz - ease), (highHz + ease) - hz) / ease, 0.0, 1.0);
        const double w = 0.5 - 0.5 * std::cos(M_PI * in);
        binGain[size_t(k)] = outside + (inside - outside) * w;
    }
    // Frames reaching into the range, with a taper of one frame in time.
    const int64_t start = std::max<int64_t>(0, from - kSize), end = std::min(frames, to + kSize);
    const int64_t length = end - start;
    std::vector<double> window(kSize);
    for (int i = 0; i < kSize; ++i)
        window[size_t(i)] = 0.5 - 0.5 * std::cos(2 * M_PI * i / kSize);
    // Hann analysis and synthesis at 75 % overlap sum to 1.5.
    const double norm = 1.0 / 1.5;
    std::vector<double> out(size_t(length) * 2, 0.0), weight(size_t(length), 0.0);
    dsp::Fft fft;
    fft.setup(kSize);
    std::vector<std::complex<float>> buf(kSize);
    auto timeGain = [&](int64_t center) {
        // 1 inside [from, to), easing to 0 over half a frame outside it.
        const double d = center < from ? double(from - center) : center >= to ? double(center - to + 1) : 0.0;
        const double t = std::clamp(1.0 - d / (kSize / 2.0), 0.0, 1.0);
        return 0.5 - 0.5 * std::cos(M_PI * t);
    };
    for (int64_t f = start - kSize + kHop; f < end; f += kHop) {
        const double tg = timeGain(f + kSize / 2);
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < kSize; ++i) {
                const int64_t s = f + i;
                const float v = s >= start && s < end ? b[size_t(s * 2 + c)] : 0.0f;
                buf[size_t(i)] = {float(v * window[size_t(i)]), 0.0f};
            }
            fft.forward(buf.data());
            for (int k = 0; k <= bins; ++k) {
                const float g = float(1.0 + (binGain[size_t(k)] - 1.0) * tg);
                buf[size_t(k)] *= g;
                if (k > 0 && k < bins)
                    buf[size_t(kSize - k)] *= g;
            }
            fft.inverse(buf.data());
            for (int i = 0; i < kSize; ++i) {
                const int64_t s = f + i - start;
                if (s < 0 || s >= length)
                    continue;
                out[size_t(s * 2 + c)] += buf[size_t(i)].real() / kSize * window[size_t(i)] * norm;
                if (c == 0)
                    weight[size_t(s)] += window[size_t(i)] * window[size_t(i)] * norm;
            }
        }
    }
    // Only the samples the edit reached change; near the ends of the
    // buffer, where fewer frames overlap, the window sum is divided out.
    for (int64_t s = 0; s < length; ++s) {
        const int64_t at = start + s;
        const double w = weight[size_t(s)];
        if (w < 1e-6)
            continue;
        for (int c = 0; c < 2; ++c) {
            const double original = b[size_t(at * 2 + c)];
            const double edited = out[size_t(s * 2 + c)] / w;
            // Outside the frames' reach of the range, keep the original exactly.
            if (at + kSize / 2 < from - kSize / 2 || at - kSize / 2 >= to + kSize / 2)
                continue;
            b[size_t(at * 2 + c)] = float(std::abs(edited - original) < 1e-7 ? original : edited);
        }
    }
}

void reverseReverb(Buffer &b, int rate, double roomSize, double decay, double mix)
{
    const int64_t n = frames(b);
    if (n <= 0)
        return;
    Effect e = effects::make(QStringLiteral("reverb"));
    e.params[QStringLiteral("roomSize")] = Param{std::clamp(roomSize, 0.0, 100.0), {}};
    e.params[QStringLiteral("decay")] = Param{std::clamp(decay, 0.1, 30.0), {}};
    e.params[QStringLiteral("mix")] = Param{100, {}};
    e.params[QStringLiteral("preDelay")] = Param{0, {}};
    const QVector<Effect> chain{e};
    Buffer wet(b);
    reverse(wet);
    const Buffer reversed = wet;
    AudioFx fx;
    for (int64_t at = 0; at < n; at += 4096)
        fx.process(chain, 0, wet.data() + size_t(at) * 2, int(std::min<int64_t>(4096, n - at)), rate);
    // Studio Reverb at Mix 100 % keeps half the dry: take it back out.
    for (size_t i = 0; i < wet.size(); ++i)
        wet[i] -= 0.5f * reversed[i];
    reverse(wet);
    const float m = float(std::clamp(mix, 0.0, 100.0) / 100);
    for (size_t i = 0; i < b.size(); ++i)
        b[i] = b[i] * (1 - 0.5f * m) + wet[i] * m;
}

double fadeGain(Curve curve, double x)
{
    x = std::clamp(x, 0.0, 1.0);
    switch (curve) {
    case Linear: return x;
    case Logarithmic: // linear in dB over 60 dB, then to silence
        return x <= 0 ? 0.0 : std::pow(10.0, (x - 1) * 3) * std::min(1.0, x * 20);
    case Exponential: return x * x * x;
    case SCurve: return 0.5 - 0.5 * std::cos(M_PI * x);
    case EqualPower: return std::sin(0.5 * M_PI * x);
    }
    return x;
}

void fade(Buffer &b, int64_t from, int64_t to, bool in, Curve curve)
{
    from = std::clamp<int64_t>(from, 0, frames(b));
    to = std::clamp<int64_t>(to, from, frames(b));
    const double length = double(std::max<int64_t>(1, to - from));
    for (int64_t i = from; i < to; ++i) {
        const double x = double(i - from) / length;
        const float g = float(fadeGain(curve, in ? x : 1 - x));
        b[size_t(i) * 2] *= g;
        b[size_t(i) * 2 + 1] *= g;
    }
    if (!in) // after a fade out comes silence
        for (int64_t i = to; i < frames(b); ++i)
            b[size_t(i) * 2] = b[size_t(i) * 2 + 1] = 0;
}

void adjustableFade(Buffer &b, int64_t from, int64_t to, double startPercent, double endPercent, Curve curve)
{
    from = std::clamp<int64_t>(from, 0, frames(b));
    to = std::clamp<int64_t>(to, from, frames(b));
    const double a = startPercent / 100, e = endPercent / 100, length = double(std::max<int64_t>(1, to - from));
    for (int64_t i = from; i < to; ++i) {
        const double x = double(i - from) / length;
        // The curve shapes the move whichever way it goes.
        const double shaped = a <= e ? fadeGain(curve, x) : 1 - fadeGain(curve, 1 - x);
        const float g = float(a + (e - a) * shaped);
        b[size_t(i) * 2] *= g;
        b[size_t(i) * 2 + 1] *= g;
    }
}

void studioFadeOut(Buffer &b, int64_t from, int64_t to, int rate)
{
    from = std::clamp<int64_t>(from, 0, frames(b));
    to = std::clamp<int64_t>(to, from, frames(b));
    dsp::Biquad lp;
    const double length = double(std::max<int64_t>(1, to - from));
    for (int64_t i = from; i < to; ++i) {
        const double x = double(i - from) / length;
        if ((i - from) % 64 == 0) {
            const double hz = std::min(20000.0, rate * 0.45) * std::pow(200.0 / 20000.0, x);
            lp.design(dsp::LowPass, std::max(100.0, hz), 0, M_SQRT1_2, rate);
        }
        const float g = float(fadeGain(SCurve, 1 - x));
        for (int c = 0; c < 2; ++c)
            b[size_t(i) * 2 + size_t(c)] = lp.run(b[size_t(i) * 2 + size_t(c)], c) * g;
    }
    for (int64_t i = to; i < frames(b); ++i)
        b[size_t(i) * 2] = b[size_t(i) * 2 + 1] = 0;
}

void silence(Buffer &b, int64_t from, int64_t to)
{
    from = std::clamp<int64_t>(from, 0, frames(b));
    to = std::clamp<int64_t>(to, from, frames(b));
    std::fill(b.begin() + ptrdiff_t(from) * 2, b.begin() + ptrdiff_t(to) * 2, 0.0f);
}

void repair(Buffer &b, int64_t from, int64_t to)
{
    from = std::clamp<int64_t>(from, 0, frames(b));
    to = std::clamp<int64_t>(to, from, frames(b));
    for (int c = 0; c < 2; ++c)
        lpcFill(b, c, from, to);
}

int clipFix(Buffer &b, double thresholdPercent, double reduceDb)
{
    const int64_t n = frames(b);
    float peak = 0;
    for (float v : b)
        peak = std::max(peak, std::abs(v));
    if (peak <= 0)
        return 0;
    const float level = peak * float(std::clamp(thresholdPercent, 1.0, 100.0) / 100) - 1e-7f;
    amplify(b, -std::abs(reduceDb));
    const float scaled = level * float(dsp::dbToGain(-std::abs(reduceDb)));
    int fixed = 0;
    for (int c = 0; c < 2; ++c) {
        auto x = [&](int64_t i) -> float & { return b[size_t(i) * 2 + size_t(c)]; };
        for (int64_t i = 2; i + 2 < n; ++i) {
            if (std::abs(x(i)) < scaled)
                continue;
            int64_t e = i;
            while (e + 2 < n && std::abs(x(e)) >= scaled && (x(e) > 0) == (x(i) > 0))
                ++e;
            // [i, e) is the flat top: a cubic through the two samples either
            // side (their slopes), as the wave would have gone.
            const int64_t a = i - 1, z = e;
            if (z - a >= 2 && a >= 1 && z + 1 < n) {
                const double y0 = x(a), y1 = x(z);
                const double m0 = (x(a) - x(a - 1)) * double(z - a), m1 = (x(z + 1) - x(z)) * double(z - a);
                for (int64_t k = i; k < e; ++k) {
                    const double t = double(k - a) / double(z - a), t2 = t * t, t3 = t2 * t;
                    const double v = (2 * t3 - 3 * t2 + 1) * y0 + (t3 - 2 * t2 + t) * m0 + (-2 * t3 + 3 * t2) * y1 + (t3 - t2) * m1;
                    // Never back inside the clip level: it was at least that loud.
                    x(k) = float(x(i) > 0 ? std::max(v, double(scaled)) : std::min(v, -double(scaled)));
                }
                ++fixed;
            }
            i = e;
        }
    }
    return fixed;
}

int fixDropouts(Buffer &b, int rate, double longestMs)
{
    const int64_t n = frames(b), longest = int64_t(longestMs * 0.001 * rate);
    int fixed = 0;
    for (int64_t i = 1; i < n; ++i) {
        if (b[size_t(i) * 2] != 0 || b[size_t(i) * 2 + 1] != 0)
            continue;
        int64_t e = i;
        while (e < n && b[size_t(e) * 2] == 0 && b[size_t(e) * 2 + 1] == 0)
            ++e;
        const bool inside = e < n && std::abs(b[size_t(i - 1) * 2]) + std::abs(b[size_t(i - 1) * 2 + 1]) > 1e-4f
                            && std::abs(b[size_t(e) * 2]) + std::abs(b[size_t(e) * 2 + 1]) > 1e-4f;
        if (inside && e - i >= 2 && e - i <= longest) {
            repair(b, i, e);
            ++fixed;
        }
        i = e;
    }
    return fixed;
}

// ---- Detection ----

QVector<Span> findClipping(const Buffer &b, int startRun, int stopRun, double level)
{
    QVector<Span> out;
    const int64_t n = frames(b);
    const float at = float(level);
    int64_t runStart = -1, run = 0, quiet = 0, last = -1;
    for (int64_t i = 0; i < n; ++i) {
        const bool clipped = std::abs(b[size_t(i) * 2]) >= at || std::abs(b[size_t(i) * 2 + 1]) >= at;
        if (clipped) {
            if (run == 0 && runStart < 0)
                runStart = i;
            ++run;
            quiet = 0;
            last = i;
        } else if (runStart >= 0) {
            if (run < startRun && quiet == 0) {
                runStart = -1; // too short to call clipping
                run = 0;
                continue;
            }
            if (++quiet >= stopRun) {
                if (run >= startRun)
                    out.append({runStart, last + 1});
                runStart = -1;
                run = 0;
                quiet = 0;
            }
        }
    }
    if (runStart >= 0 && run >= startRun)
        out.append({runStart, last + 1});
    return out;
}

QVector<Span> findSounds(const Buffer &b, int rate, double thresholdDb, double minSilence, double minSound)
{
    int64_t window = 1;
    const std::vector<double> levels = windowLevels(b, rate, window);
    QVector<Span> out;
    for (size_t w = 0; w < levels.size();) {
        if (levels[w] < thresholdDb) {
            ++w;
            continue;
        }
        size_t e = w;
        while (e < levels.size() && levels[e] >= thresholdDb)
            ++e;
        Span s{int64_t(w) * window, std::min(frames(b), int64_t(e) * window)};
        if (!out.isEmpty() && double(s.from - out.last().to) < minSilence * rate)
            out.last().to = s.to;
        else
            out.append(s);
        w = e;
    }
    out.erase(std::remove_if(out.begin(), out.end(), [&](const Span &s) { return double(s.to - s.from) < minSound * rate; }), out.end());
    return out;
}

QVector<Span> findSilences(const Buffer &b, int rate, double thresholdDb, double minDuration)
{
    int64_t window = 1;
    const std::vector<double> levels = windowLevels(b, rate, window);
    QVector<Span> out;
    for (size_t w = 0; w < levels.size();) {
        if (levels[w] >= thresholdDb) {
            ++w;
            continue;
        }
        size_t e = w;
        while (e < levels.size() && levels[e] < thresholdDb)
            ++e;
        const Span s{int64_t(w) * window, std::min(frames(b), int64_t(e) * window)};
        if (double(s.to - s.from) >= minDuration * rate)
            out.append(s);
        w = e;
    }
    return out;
}

Buffer truncateSilence(const Buffer &b, int rate, double thresholdDb, double minDuration, int mode, double truncateTo,
                       double compressPercent, QVector<Span> *removed)
{
    const QVector<Span> silences = findSilences(b, rate, thresholdDb, std::max(minDuration, truncateTo));
    const int64_t keepMin = int64_t(truncateTo * rate), fadeLength = std::max<int64_t>(1, rate / 100);
    Buffer out;
    out.reserve(b.size());
    int64_t at = 0;
    auto copy = [&](int64_t from, int64_t to) { out.insert(out.end(), b.begin() + ptrdiff_t(from) * 2, b.begin() + ptrdiff_t(to) * 2); };
    for (const Span &s : silences) {
        const int64_t length = s.to - s.from;
        int64_t keep = mode == 0 ? keepMin : std::max(keepMin, int64_t(double(length) * std::clamp(compressPercent, 0.0, 100.0) / 100));
        keep = std::min(keep, length);
        if (keep >= length)
            continue;
        // Keep the silence's first and last halves of `keep`, cross-faded.
        const int64_t head = s.from + keep / 2, tail = s.to - (keep - keep / 2);
        copy(at, head);
        const int64_t fadeN = std::min<int64_t>({fadeLength, int64_t(out.size() / 2), frames(b) - tail});
        const int64_t base = int64_t(out.size() / 2) - fadeN;
        for (int64_t k = 0; k < fadeN; ++k) {
            const float w = float(k + 1) / float(fadeN + 1);
            for (int c = 0; c < 2; ++c) {
                float &o = out[size_t(base + k) * 2 + size_t(c)];
                o = o * (1 - w) + b[size_t(tail + k) * 2 + size_t(c)] * w;
            }
        }
        at = tail + fadeN;
        if (removed)
            removed->append({head, tail});
    }
    copy(at, frames(b));
    return out;
}

QVector<int64_t> findBeats(const Buffer &b, int rate, double thresholdPercent)
{
    int64_t window = 1;
    const std::vector<double> levels = windowLevels(b, rate, window);
    double top = -200;
    for (double l : levels)
        top = std::max(top, l);
    const double bar = top + 20 * std::log10(std::clamp(thresholdPercent, 1.0, 100.0) / 100);
    QVector<int64_t> out;
    bool above = false; // until the level falls 6 dB under the bar again
    for (size_t w = 0; w < levels.size(); ++w) {
        if (!above && levels[w] >= bar) {
            if (out.isEmpty() || int64_t(w) * window - out.last() > rate / 10)
                out.append(int64_t(w) * window);
            above = true;
        } else if (above && levels[w] < bar - 6) {
            above = false;
        }
    }
    return out;
}

double spectralCentroid(const Buffer &b, int rate)
{
    const int n = 4096;
    dsp::Fft fft;
    fft.setup(n);
    std::vector<std::complex<float>> frame(static_cast<size_t>(n));
    double weighted = 0, total = 0;
    for (int64_t at = 0; at + n <= frames(b); at += n) {
        for (int k = 0; k < n; ++k) {
            const double w = 0.5 - 0.5 * std::cos(2 * M_PI * k / n);
            frame[size_t(k)] = {float(0.5 * (b[size_t(at + k) * 2] + b[size_t(at + k) * 2 + 1]) * w), 0.0f};
        }
        fft.forward(frame.data());
        for (int k = 1; k <= n / 2; ++k) {
            const double p = std::norm(frame[size_t(k)]);
            weighted += p * k * double(rate) / n;
            total += p;
        }
    }
    return total > 1e-12 ? weighted / total : 0.0;
}

double estimateBpm(const Buffer &b, int rate)
{
    const int n = 1024, hop = 512;
    if (frames(b) < int64_t(rate) * 3)
        return 0; // too short to hear a tempo
    dsp::Fft fft;
    fft.setup(n);
    std::vector<std::complex<float>> frame(static_cast<size_t>(n));
    std::vector<float> last(static_cast<size_t>(n / 2 + 1), 0.0f);
    std::vector<double> flux;
    for (int64_t at = 0; at + n <= frames(b); at += hop) {
        for (int k = 0; k < n; ++k) {
            const double w = 0.5 - 0.5 * std::cos(2 * M_PI * k / n);
            frame[size_t(k)] = {float(0.5 * (b[size_t(at + k) * 2] + b[size_t(at + k) * 2 + 1]) * w), 0.0f};
        }
        fft.forward(frame.data());
        double f = 0;
        for (int k = 1; k <= n / 2; ++k) {
            // Log magnitude, so quiet and loud passages count alike.
            const float m = float(std::log1p(1000 * std::abs(frame[size_t(k)])));
            f += std::max(0.0f, m - last[size_t(k)]);
            last[size_t(k)] = m;
        }
        flux.push_back(at == 0 ? 0.0 : f); // the very start is no onset
    }
    // Take the slow trend off so only the pulses remain.
    std::vector<double> novelty(flux.size());
    const int span = 8;
    for (size_t i = 0; i < flux.size(); ++i) {
        double sum = 0;
        int count = 0;
        for (int j = -span; j <= span; ++j)
            if (int64_t(i) + j >= 0 && size_t(int64_t(i) + j) < flux.size()) {
                sum += flux[size_t(int64_t(i) + j)];
                ++count;
            }
        novelty[i] = std::max(0.0, flux[i] - sum / count);
    }
    // Onsets must be real, and several: pulses of many bins rising by whole
    // units of log magnitude, not the small, regular wobble a steady tone
    // makes against the hop (which would read as a tempo of its own).
    if (std::count_if(novelty.begin(), novelty.end(), [](double v) { return v >= 10; }) < 4)
        return 0;
    const double perSecond = double(rate) / hop;
    const int shortest = int(perSecond * 60 / 200), longest = int(perSecond * 60 / 60) + 1;
    if (int(novelty.size()) < longest * 3)
        return 0;
    std::vector<double> score(static_cast<size_t>(longest + 2), 0.0);
    double zero = 0;
    for (double v : novelty)
        zero += v * v;
    if (zero <= 0)
        return 0;
    for (int lag = shortest; lag <= longest + 1; ++lag) {
        double c = 0;
        for (size_t i = size_t(lag); i < novelty.size(); ++i)
            c += novelty[i] * novelty[i - size_t(lag)];
        score[size_t(lag)] = c / zero;
    }
    // The best lag, gently preferring tempos near 120 (log-normal weight),
    // so a beat isn't read as its half or double.
    int best = -1;
    double top = 0;
    for (int lag = shortest + 1; lag <= longest; ++lag) {
        const double bpm = 60 * perSecond / lag;
        const double prior = std::exp(-0.5 * std::pow(std::log2(bpm / 120) / 1.0, 2));
        const double s = score[size_t(lag)] * prior;
        if (score[size_t(lag)] >= score[size_t(lag - 1)] && score[size_t(lag)] >= score[size_t(lag + 1)] && s > top) {
            top = s;
            best = lag;
        }
    }
    if (best < 0 || score[size_t(best)] < 0.1)
        return 0;
    // Parabolic interpolation between neighbouring lags.
    const double a = score[size_t(best - 1)], c0 = score[size_t(best)], d = score[size_t(best + 1)];
    const double denom = a - 2 * c0 + d;
    const double shift = std::abs(denom) > 1e-12 ? std::clamp(0.5 * (a - d) / denom, -0.5, 0.5) : 0.0;
    return 60 * perSecond / (best + shift);
}

int64_t quietest(const Buffer &b, int rate, double seconds)
{
    const int64_t have = frames(b), length = std::min<int64_t>(int64_t(seconds * rate), have);
    if (length <= 0)
        return -1;
    const int64_t step = std::max(1, rate / 10);
    int64_t best = -1;
    double bestPower = -1;
    for (int64_t at = 0; at + length <= have; at += step) {
        double sum = 0;
        for (int64_t i = at; i < at + length; ++i)
            sum += double(b[size_t(i) * 2]) * b[size_t(i) * 2] + double(b[size_t(i) * 2 + 1]) * b[size_t(i) * 2 + 1];
        if (sum > 1e-14 * double(length) && (bestPower < 0 || sum < bestPower)) {
            bestPower = sum;
            best = at;
        }
    }
    return best;
}

// ---- Time and pitch ----

Buffer resample(const Buffer &b, double ratio)
{
    ratio = std::clamp(ratio, 0.01, 100.0);
    const int64_t in = frames(b), out = int64_t(std::floor(double(in) / ratio));
    Buffer o(size_t(std::max<int64_t>(0, out)) * 2, 0.0f);
    // A Kaiser-windowed sinc, 32 zero crossings each side at the lower of
    // the two Nyquists, tabulated at 512 steps per crossing.
    constexpr int kZeros = 32, kSteps = 512;
    static const std::vector<float> table = [] {
        std::vector<float> t(static_cast<size_t>(kZeros * kSteps + 1));
        auto bessel0 = [](double x) {
            double sum = 1, term = 1;
            for (int k = 1; k < 40; ++k) {
                term *= (x / (2 * k)) * (x / (2 * k));
                sum += term;
            }
            return sum;
        };
        const double beta = 9, norm = bessel0(beta);
        for (int i = 0; i <= kZeros * kSteps; ++i) {
            const double x = double(i) / kSteps, r = x / kZeros;
            const double sinc = i == 0 ? 1.0 : std::sin(M_PI * x) / (M_PI * x);
            t[size_t(i)] = float(sinc * bessel0(beta * std::sqrt(std::max(0.0, 1 - r * r))) / norm);
        }
        return t;
    }();
    const double cutoff = std::min(1.0, 1 / ratio) * 0.97;
    const double reach = kZeros / cutoff;
    for (int64_t i = 0; i < out; ++i) {
        const double t = double(i) * ratio;
        const int64_t first = int64_t(std::ceil(t - reach)), last = int64_t(std::floor(t + reach));
        double l = 0, r = 0;
        for (int64_t j = std::max<int64_t>(0, first); j <= std::min(in - 1, last); ++j) {
            const double x = std::abs(t - double(j)) * cutoff * kSteps;
            const int k = int(x);
            if (k >= kZeros * kSteps)
                continue;
            const double f = x - k;
            const double w = (table[size_t(k)] * (1 - f) + table[size_t(k + 1)] * f) * cutoff;
            l += b[size_t(j) * 2] * w;
            r += b[size_t(j) * 2 + 1] * w;
        }
        o[size_t(i) * 2] = float(l);
        o[size_t(i) * 2 + 1] = float(r);
    }
    return o;
}

Buffer changeSpeed(const Buffer &b, double percent)
{
    return resample(b, 1 + std::clamp(percent, -99.0, 4900.0) / 100);
}

Buffer changeTempo(const Buffer &b, int rate, double percent, double endPercent)
{
    const int64_t in = frames(b);
    const int window = std::max(64, int(0.04 * rate)) & ~1, hop = window / 2, search = int(0.012 * rate);
    if (in < window * 2)
        return b;
    std::vector<float> hann(static_cast<size_t>(window));
    for (int k = 0; k < window; ++k)
        hann[size_t(k)] = float(0.5 - 0.5 * std::cos(2 * M_PI * k / window)); // periodic: sums to 1 at half overlap
    std::vector<float> mono(static_cast<size_t>(in));
    for (int64_t i = 0; i < in; ++i)
        mono[size_t(i)] = 0.5f * (b[size_t(i) * 2] + b[size_t(i) * 2 + 1]);
    const double from = 1 + std::clamp(percent, -95.0, 3000.0) / 100, to = 1 + std::clamp(endPercent, -95.0, 3000.0) / 100;
    // The output length follows from the average tempo across the input.
    Buffer o;
    o.reserve(size_t(double(in) / std::min(from, to) + window) * 2);
    double position = 0; // nominal input position of the next grain
    int64_t previous = -1; // where the last grain was taken
    int64_t k = 0;
    while (true) {
        const double progress = std::clamp(position / double(in), 0.0, 1.0);
        const double tempo = from + (to - from) * progress;
        int64_t take = int64_t(position);
        if (take >= in)
            break;
        if (previous >= 0) {
            // Where the last grain would naturally go on: find the spot near
            // `take` whose start looks most like that (coarse, then fine).
            const int64_t natural = previous + hop;
            auto m = [&](int64_t i) { return i < in ? double(mono[size_t(i)]) : 0.0; };
            auto score = [&](int64_t at, int step) {
                double sum = 0;
                for (int j = 0; j < hop; j += step)
                    sum += m(natural + j) * m(at + j);
                return sum;
            };
            int64_t best = take;
            double bestScore = -1e300;
            const int64_t last = std::min<int64_t>(take + search, std::max<int64_t>(0, in - hop));
            for (int64_t at = std::max<int64_t>(0, take - search); at <= last; at += 4) {
                const double sc = score(at, 4);
                if (sc > bestScore) { bestScore = sc; best = at; }
            }
            const int64_t coarse = best;
            bestScore = -1e300;
            for (int64_t at = std::max<int64_t>(0, coarse - 4); at <= coarse + 4; ++at) {
                const double sc = score(at, 1);
                if (sc > bestScore) {
                    bestScore = sc;
                    best = at;
                }
            }
            take = best;
        }
        const size_t base = size_t(k * hop) * 2;
        if (o.size() < base + size_t(window) * 2)
            o.resize(base + size_t(window) * 2, 0.0f);
        for (int j = 0; j < window; ++j) {
            // The first grain has nothing before it: full level until its fall.
            const float w = k == 0 && j < hop ? 1.0f : hann[size_t(j)];
            if (take + j >= in)
                break;
            o[base + size_t(j) * 2] += b[size_t(take + j) * 2] * w;
            o[base + size_t(j) * 2 + 1] += b[size_t(take + j) * 2 + 1] * w;
        }
        previous = take;
        position += hop * tempo;
        ++k;
    }
    o.resize(size_t(k * hop) * 2);
    return o;
}

Buffer changePitch(const Buffer &b, int rate, double semitones, bool keepFormants)
{
    Effect e = effects::make(QStringLiteral("pitch"));
    e.params[QStringLiteral("semitones")] = Param{std::clamp(semitones, -24.0, 24.0), {}};
    e.params[QStringLiteral("cents")] = Param{0, {}};
    e.params[QStringLiteral("formant")] = Param{keepFormants ? 1.0 : 0.0, {}};
    e.params[QStringLiteral("precision")] = Param{2, {}};
    e.params[QStringLiteral("mix")] = Param{100, {}};
    const QVector<Effect> chain{e};
    const int latency = AudioFx::latency(chain, 0, rate);
    Buffer padded(b);
    padded.resize(b.size() + size_t(latency) * 2, 0.0f);
    AudioFx fx;
    for (int64_t at = 0; at < frames(padded); at += 4096)
        fx.process(chain, 0, padded.data() + size_t(at) * 2, int(std::min<int64_t>(4096, frames(padded) - at)), rate);
    return Buffer(padded.begin() + ptrdiff_t(latency) * 2, padded.end());
}

Buffer paulstretch(const Buffer &b, int rate, double factor, double resolution)
{
    factor = std::clamp(factor, 1.0, 10000.0);
    int size = 256;
    while (size < resolution * rate && size < (1 << 20))
        size *= 2;
    const int64_t in = frames(b);
    const int hopOut = size / 4;
    const double hopIn = hopOut / factor;
    const int bins = size / 2;
    dsp::Fft fft;
    fft.setup(size);
    std::vector<float> window(static_cast<size_t>(size));
    for (int k = 0; k < size; ++k)
        window[size_t(k)] = float(0.5 - 0.5 * std::cos(2 * M_PI * k / size));
    const int64_t count = int64_t(double(in) / hopIn) + 1;
    Buffer o(size_t(count * hopOut + size) * 2, 0.0f);
    std::vector<std::complex<float>> frame(static_cast<size_t>(size));
    uint32_t seed = 2463534242u;
    auto random = [&] { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return float(seed) / 4294967296.0f; };
    const float scale = 1.0f / (float(size) * 1.5f);
    for (int64_t n = 0; n < count; ++n) {
        const int64_t start = int64_t(double(n) * hopIn) - size / 2;
        // Both channels in one FFT (left real, right imaginary).
        for (int k = 0; k < size; ++k) {
            const int64_t i = start + k;
            const bool inside = i >= 0 && i < in;
            frame[size_t(k)] = {inside ? b[size_t(i) * 2] * window[size_t(k)] : 0.0f, inside ? b[size_t(i) * 2 + 1] * window[size_t(k)] : 0.0f};
        }
        fft.forward(frame.data());
        // Split, keep magnitudes, give each bin one random phase (the same on
        // both sides, so the image holds), rebuild the pair.
        std::vector<std::complex<float>> rebuilt(static_cast<size_t>(size));
        for (int k = 1; k < bins; ++k) {
            const std::complex<float> z = frame[size_t(k)], zc = std::conj(frame[size_t(size - k)]);
            const float l = std::abs((z + zc) * 0.5f), r = std::abs((z - zc) * 0.5f);
            const std::complex<float> phase = std::polar(1.0f, float(2 * M_PI) * random());
            const std::complex<float> L = l * phase, R = r * phase;
            rebuilt[size_t(k)] = L + std::complex<float>(0, 1) * R;
            rebuilt[size_t(size - k)] = std::conj(L) + std::complex<float>(0, 1) * std::conj(R);
        }
        fft.inverse(rebuilt.data());
        const size_t base = size_t(n * hopOut) * 2;
        for (int k = 0; k < size; ++k) {
            o[base + size_t(k) * 2] += rebuilt[size_t(k)].real() * window[size_t(k)] * scale;
            o[base + size_t(k) * 2 + 1] += rebuilt[size_t(k)].imag() * window[size_t(k)] * scale;
        }
    }
    // Drop the half window of lead-in, and keep factor × the input's length.
    const int64_t lead = size / 2, keep = int64_t(double(in) * factor);
    Buffer trimmed(o.begin() + ptrdiff_t(std::min<int64_t>(lead, frames(o))) * 2, o.end());
    trimmed.resize(size_t(std::min<int64_t>(keep, frames(trimmed))) * 2);
    return trimmed;
}

// ---- Generators ----

namespace {

double waveAt(Wave wave, double phase, double hz, int rate)
{
    phase -= std::floor(phase);
    switch (wave) {
    case Sine: return std::sin(2 * M_PI * phase);
    case Square: return phase < 0.5 ? 1.0 : -1.0;
    case Sawtooth: return 2 * phase - 1;
    case Triangle: return phase < 0.5 ? 4 * phase - 1 : 3 - 4 * phase;
    case SawtoothNoAlias:
    case TriangleNoAlias: return 0; // made by the PolyBLEP oscillator
    case SquareNoAlias: {
        // The odd harmonics up to Nyquist (Audacity's "Square, no alias").
        double v = 0;
        for (int h = 1; h * hz < rate / 2.0; h += 2)
            v += std::sin(2 * M_PI * phase * h) / h;
        return v * 4 / M_PI;
    }
    }
    return 0;
}

Buffer stereo(const std::vector<float> &mono)
{
    Buffer out(mono.size() * 2);
    for (size_t i = 0; i < mono.size(); ++i)
        out[i * 2] = out[i * 2 + 1] = mono[i];
    return out;
}

}

Buffer tone(int rate, int64_t frames, Wave wave, double hz, double amplitude)
{
    return chirp(rate, frames, wave, hz, hz, amplitude, amplitude, false);
}

Buffer chirp(int rate, int64_t count, Wave wave, double fromHz, double toHz, double fromAmp, double toAmp, bool logarithmic)
{
    std::vector<float> mono(static_cast<size_t>(std::max<int64_t>(0, count)));
    double phase = 0;
    // The no-alias sawtooth and triangle are PolyBLEP oscillators.
    dsp::BlepOscillator blep;
    const bool band = wave == SawtoothNoAlias || wave == TriangleNoAlias;
    for (int64_t i = 0; i < count; ++i) {
        const double x = count > 1 ? double(i) / double(count - 1) : 0;
        const double hz = logarithmic && fromHz > 0 && toHz > 0 ? fromHz * std::pow(toHz / fromHz, x) : fromHz + (toHz - fromHz) * x;
        const double amp = logarithmic && fromAmp > 0 && toAmp > 0 ? fromAmp * std::pow(toAmp / fromAmp, x) : fromAmp + (toAmp - fromAmp) * x;
        const double v = band ? blep.run(wave == SawtoothNoAlias ? dsp::BlepOscillator::Saw : dsp::BlepOscillator::Triangle, hz, rate)
                              : waveAt(wave, phase, hz, rate);
        mono[size_t(i)] = float(amp * v);
        phase += hz / rate;
        if (phase >= 1)
            phase -= std::floor(phase);
    }
    return stereo(mono);
}

Buffer noise(int rate, int64_t count, Noise kind, double amplitude, uint32_t seed)
{
    Q_UNUSED(rate)
    std::vector<float> mono(static_cast<size_t>(std::max<int64_t>(0, count)));
    uint32_t s = seed ? seed : 1;
    auto white = [&] {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return double(s) / 2147483648.0 - 1;
    };
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0, brown = 0;
    std::vector<double> raw(mono.size());
    double peak = 1e-12;
    for (size_t i = 0; i < mono.size(); ++i) {
        const double w = white();
        double v = w;
        if (kind == Pink) { // Paul Kellet's refined filter
            b0 = 0.99886 * b0 + w * 0.0555179;
            b1 = 0.99332 * b1 + w * 0.0750759;
            b2 = 0.96900 * b2 + w * 0.1538520;
            b3 = 0.86650 * b3 + w * 0.3104856;
            b4 = 0.55000 * b4 + w * 0.5329522;
            b5 = -0.7616 * b5 - w * 0.0168980;
            v = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362;
            b6 = w * 0.115926;
        } else if (kind == Brown) { // leaky integration
            brown = 0.998 * brown + w * 0.0625;
            v = brown;
        }
        raw[i] = v;
        peak = std::max(peak, std::abs(v));
    }
    // Scaled so the loudest sample is `amplitude` (as Audacity does).
    for (size_t i = 0; i < mono.size(); ++i)
        mono[i] = float(raw[i] / peak * amplitude);
    return stereo(mono);
}

void applyAdsr(Buffer &b, int rate, double attackMs, double decayMs, double sustain, double releaseMs)
{
    const int64_t n = frames(b);
    if (n <= 0)
        return;
    dsp::Adsr env;
    env.setup(std::max(0.0, attackMs), std::max(0.0, decayMs), sustain, std::max(0.0, releaseMs), rate);
    // The release starts early enough to land at the end; a linear tail
    // over its last 5 % takes it the rest of the way to silence.
    const int64_t releaseFrames = std::min<int64_t>(n, int64_t(std::max(0.0, releaseMs) * 0.001 * rate));
    const int64_t off = n - releaseFrames;
    env.gateOn();
    for (int64_t i = 0; i < n; ++i) {
        if (i == off)
            env.gateOff();
        double g = env.run();
        if (releaseFrames > 0 && i >= off)
            g *= std::min(1.0, double(n - 1 - i) / std::max<double>(1, releaseFrames * 0.05));
        b[size_t(i) * 2] = float(b[size_t(i) * 2] * g);
        b[size_t(i) * 2 + 1] = float(b[size_t(i) * 2 + 1] * g);
    }
}

Buffer dtmf(int rate, const QString &digits, double seconds, double duty, double amplitude)
{
    static const char *keys = "123A456B789C*0#D";
    static const double rows[4] = {697, 770, 852, 941}, cols[4] = {1209, 1336, 1477, 1633};
    QVector<int> codes;
    for (const QChar ch : digits.toUpper()) {
        const char *at = std::strchr(keys, ch.toLatin1());
        if (ch.toLatin1() && at)
            codes.append(int(at - keys));
    }
    const int64_t total = int64_t(seconds * rate);
    std::vector<float> mono(size_t(std::max<int64_t>(0, total)), 0.0f);
    if (codes.isEmpty() || total <= 0)
        return stereo(mono);
    const int n = codes.size();
    const double d = std::clamp(duty, 1.0, 100.0) / 100;
    const int64_t toneLength = int64_t(double(total) * d / n);
    const int64_t gapLength = n > 1 ? int64_t(double(total) * (1 - d) / (n - 1)) : 0;
    int64_t at = 0;
    for (int k = 0; k < n && at < total; ++k) {
        const double f1 = rows[codes[k] / 4], f2 = cols[codes[k] % 4];
        const int64_t ramp = std::min<int64_t>(rate / 500, toneLength / 4); // 2 ms edges, no clicks
        for (int64_t i = 0; i < toneLength && at + i < total; ++i) {
            double env = 1;
            if (i < ramp) env = double(i) / ramp;
            else if (toneLength - i < ramp) env = double(toneLength - i) / ramp;
            mono[size_t(at + i)] = float(amplitude * env * 0.5 * (std::sin(2 * M_PI * f1 * i / rate) + std::sin(2 * M_PI * f2 * i / rate)));
        }
        at += toneLength + gapLength;
    }
    return stereo(mono);
}

Buffer rhythm(int rate, double bpm, int beats, int bars, int sound, double amplitude)
{
    bpm = std::clamp(bpm, 30.0, 300.0);
    beats = std::clamp(beats, 1, 20);
    bars = std::clamp(bars, 1, 1000);
    const double beatSeconds = 60 / bpm;
    const int64_t total = int64_t(beatSeconds * beats * bars * rate);
    std::vector<float> mono(size_t(total), 0.0f);
    for (int k = 0; k < beats * bars; ++k) {
        const bool accent = k % beats == 0;
        const int64_t start = int64_t(k * beatSeconds * rate);
        const double hz = (sound == 2 ? 1760.0 : sound == 3 ? 560.0 : 1000.0) * (accent ? 1.5 : 1.0);
        const double length = sound == 1 ? 0.005 : sound == 2 ? 0.25 : 0.05;
        const int64_t n = std::min<int64_t>(int64_t(length * rate), total - start);
        uint32_t s = 12345u + uint32_t(k);
        for (int64_t i = 0; i < n; ++i) {
            const double t = double(i) / rate, env = std::exp(-t / (length / 4));
            double v;
            if (sound == 1) { // a click: a burst of noise
                s = s * 1664525u + 1013904223u;
                v = double(int32_t(s)) / 2147483648.0;
            } else if (sound == 3) { // two detuned squares, cowbell-like
                v = 0.5 * (waveAt(Square, hz * t, hz, rate) + waveAt(Square, hz * 1.48 * t, hz, rate));
            } else {
                v = std::sin(2 * M_PI * hz * t);
            }
            mono[size_t(start + i)] = float(amplitude * env * v * (accent ? 1.0 : 0.8));
        }
    }
    return stereo(mono);
}

Buffer pluck(int rate, double hz, double seconds, double amplitude)
{
    // Karplus–Strong: a noise burst circulating through an averaging delay.
    const int64_t total = int64_t(seconds * rate);
    const int period = std::max(2, int(std::lround(rate / std::max(20.0, hz))));
    std::vector<float> ring(static_cast<size_t>(period)), mono(static_cast<size_t>(std::max<int64_t>(0, total)));
    uint32_t s = 7;
    for (float &v : ring) {
        s = s * 1664525u + 1013904223u;
        v = float(double(int32_t(s)) / 2147483648.0);
    }
    size_t at = 0;
    float peak = 1e-9f;
    for (int64_t i = 0; i < total; ++i) {
        const size_t next = (at + 1) % ring.size();
        const float out = ring[at];
        ring[at] = 0.996f * 0.5f * (ring[at] + ring[next]);
        at = next;
        mono[size_t(i)] = out;
        peak = std::max(peak, std::abs(out));
    }
    // A short fade at the end so it doesn't stop with a click.
    const int64_t tail = std::min<int64_t>(total, rate / 50);
    for (int64_t i = 0; i < total; ++i) {
        double g = amplitude / peak;
        if (total - i < tail)
            g *= double(total - i) / double(tail);
        mono[size_t(i)] = float(mono[size_t(i)] * g);
    }
    return stereo(mono);
}

Buffer rissetDrum(int rate, double hz, double seconds, double decay, double centerHz, double width, double noiseMix, double amplitude)
{
    // Jean-Claude Risset's drum: an inharmonic body (partials at 1.6, 2.2,
    // 2.3 times the pitch), a low sine, and band-passed noise, each with
    // its own exponential decay.
    const int64_t total = int64_t(seconds * rate);
    std::vector<float> mono(static_cast<size_t>(std::max<int64_t>(0, total)));
    dsp::Biquad band;
    band.design(dsp::BandPass, std::clamp(centerHz, 20.0, rate * 0.45), 0, std::max(0.1, centerHz / std::max(1.0, width)), rate);
    uint32_t s = 99;
    const double tau = std::max(0.01, decay);
    double peak = 1e-9;
    std::vector<double> raw(mono.size());
    for (int64_t i = 0; i < total; ++i) {
        const double t = double(i) / rate;
        s = s * 1664525u + 1013904223u;
        const double white = double(int32_t(s)) / 2147483648.0;
        const double noise = band.run(float(white), 0) * std::exp(-t / (tau * 0.3));
        const double body = (std::sin(2 * M_PI * hz * 1.6 * t) + std::sin(2 * M_PI * hz * 2.2 * t) + std::sin(2 * M_PI * hz * 2.3 * t)) / 3
                            * std::exp(-t / (tau * 0.5));
        const double low = std::sin(2 * M_PI * hz * 0.1 * t) * std::exp(-t / tau);
        raw[size_t(i)] = (1 - noiseMix) * (0.6 * body + 0.4 * low) + noiseMix * noise * 4;
        peak = std::max(peak, std::abs(raw[size_t(i)]));
    }
    for (size_t i = 0; i < mono.size(); ++i)
        mono[i] = float(raw[i] / peak * amplitude);
    return stereo(mono);
}

void bleep(Buffer &b, int64_t from, int64_t to, int rate, double hz, double db)
{
    from = std::clamp<int64_t>(from, 0, frames(b));
    to = std::clamp<int64_t>(to, from, frames(b));
    const double a = std::pow(10.0, db / 20);
    const int64_t edge = std::max<int64_t>(1, std::min<int64_t>(int64_t(0.005 * rate), (to - from) / 2));
    for (int64_t i = from; i < to; ++i) {
        // Raised-cosine crossfade at each end.
        const int64_t into = std::min(i - from, to - 1 - i);
        const double w = into >= edge ? 1.0 : 0.5 - 0.5 * std::cos(M_PI * double(into) / double(edge));
        const float tone = float(a * std::sin(2 * M_PI * hz * double(i - from) / rate));
        for (int c = 0; c < 2; ++c) {
            float &x = b[size_t(i) * 2 + size_t(c)];
            x = float(x * (1 - w) + tone * w);
        }
    }
}

void toMono(Buffer &b)
{
    for (size_t i = 0; i + 1 < b.size(); i += 2)
        b[i] = b[i + 1] = 0.5f * (b[i] + b[i + 1]);
}

Buffer roomTone(const Buffer &source, int rate, int64_t count, bool matchLevel, double levelDb, uint32_t seed)
{
    const int n = 2048, half = n / 2, bins = half + 1;
    dsp::Fft fft;
    fft.setup(n);
    std::vector<std::complex<float>> frame(static_cast<size_t>(n));
    // The power spectrum to give the noise, per channel, and its RMS.
    std::vector<double> power[2];
    double rms[2] = {std::pow(10.0, levelDb / 20), std::pow(10.0, levelDb / 20)};
    const int64_t have = frames(source), second = std::min<int64_t>(rate, have);
    bool measured = false;
    if (second >= n) {
        // The quietest second (by RMS, stepping 100 ms), skipping digital silence.
        const int64_t step = std::max(1, rate / 10);
        int64_t best = 0;
        double bestPower = -1;
        for (int64_t at = 0; at + second <= have; at += step) {
            double sum = 0;
            for (int64_t i = at; i < at + second; ++i)
                sum += double(source[size_t(i) * 2]) * source[size_t(i) * 2] + double(source[size_t(i) * 2 + 1]) * source[size_t(i) * 2 + 1];
            if (sum > 1e-14 * double(second) && (bestPower < 0 || sum < bestPower)) {
                bestPower = sum;
                best = at;
            }
        }
        if (bestPower > 0) {
            measured = true;
            for (int c = 0; c < 2; ++c) {
                power[c].assign(static_cast<size_t>(bins), 0.0);
                double sum = 0;
                for (int64_t i = best; i < best + second; ++i)
                    sum += double(source[size_t(i) * 2 + size_t(c)]) * source[size_t(i) * 2 + size_t(c)];
                if (matchLevel)
                    rms[c] = std::sqrt(sum / double(second));
                int frames = 0;
                for (int64_t at = best; at + n <= best + second; at += half, ++frames) {
                    for (int k = 0; k < n; ++k) {
                        const double w = 0.5 - 0.5 * std::cos(2 * M_PI * k / n);
                        frame[size_t(k)] = {float(source[size_t(at + k) * 2 + size_t(c)] * w), 0.0f};
                    }
                    fft.forward(frame.data());
                    for (int k = 0; k < bins; ++k)
                        power[c][size_t(k)] += std::norm(frame[size_t(k)]);
                }
            }
        }
    }
    if (!measured) {
        // Air: pink (power falling 3 dB an octave), dark above 8 kHz, no DC.
        for (int c = 0; c < 2; ++c) {
            power[c].assign(static_cast<size_t>(bins), 0.0);
            for (int k = 1; k < bins; ++k) {
                const double hz = double(k) * rate / n;
                power[c][size_t(k)] = 1 / hz / (1 + std::pow(hz / 8000, 4));
            }
        }
    }
    // Random phases over the measured magnitudes, overlap-added on sine
    // windows (their squares sum to one at a half-frame hop, so
    // independent frames keep a steady power), then set to the level.
    Buffer out(static_cast<size_t>(count + n) * 2, 0.0f);
    uint32_t state = seed * 2654435761u + 1;
    auto random = [&] { state = state * 1664525u + 1013904223u; return double(state) / 4294967296.0; };
    for (int c = 0; c < 2; ++c) {
        for (int64_t at = 0; at < count + half; at += half) {
            frame[0] = 0;
            for (int k = 1; k < bins; ++k) {
                const double phase = 2 * M_PI * random();
                const float m = float(std::sqrt(power[c][size_t(k)]));
                frame[size_t(k)] = {float(m * std::cos(phase)), float(m * std::sin(phase))};
            }
            frame[size_t(half)] = {frame[size_t(half)].real(), 0.0f};
            for (int k = 1; k < half; ++k)
                frame[size_t(n - k)] = std::conj(frame[size_t(k)]);
            fft.inverse(frame.data());
            for (int k = 0; k < n && at + k < count + n; ++k) {
                const double w = std::sin(M_PI * (k + 0.5) / n);
                out[size_t(at + k) * 2 + size_t(c)] += float(frame[size_t(k)].real() * w);
            }
        }
    }
    // Drop the first half frame (one window only), then match the level.
    out.erase(out.begin(), out.begin() + half * 2);
    out.resize(static_cast<size_t>(count) * 2);
    for (int c = 0; c < 2; ++c) {
        double sum = 0;
        for (int64_t i = 0; i < count; ++i)
            sum += double(out[size_t(i) * 2 + size_t(c)]) * out[size_t(i) * 2 + size_t(c)];
        const double now = std::sqrt(sum / double(std::max<int64_t>(1, count)));
        const float g = now > 0 ? float(rms[c] / now) : 0.0f;
        for (int64_t i = 0; i < count; ++i)
            out[size_t(i) * 2 + size_t(c)] *= g;
    }
    return out;
}

Buffer countdown(int rate, double seconds, int beeps, double fps, double hz, double db)
{
    const int64_t total = int64_t(std::max(0.01, seconds) * rate);
    Buffer out(static_cast<size_t>(total) * 2, 0.0f);
    const int64_t length = std::max<int64_t>(1, int64_t(std::llround(rate / std::clamp(fps, 1.0, 240.0))));
    const double a = std::pow(10.0, db / 20);
    for (int beep = 0; beep < std::max(1, beeps); ++beep) {
        const int64_t start = int64_t(beep) * rate;
        for (int64_t i = 0; i < length && start + i < total; ++i) {
            const float v = float(a * std::sin(2 * M_PI * hz * double(i) / rate));
            out[size_t(start + i) * 2] = out[size_t(start + i) * 2 + 1] = v;
        }
    }
    return out;
}

bool writeWav(const QString &path, const Buffer &b, int rate)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const uint32_t dataBytes = uint32_t(b.size() * sizeof(float));
    auto u32 = [&](uint32_t v) { file.write(reinterpret_cast<const char *>(&v), 4); };
    auto u16 = [&](uint16_t v) { file.write(reinterpret_cast<const char *>(&v), 2); };
    file.write("RIFF", 4);
    u32(36 + dataBytes);
    file.write("WAVEfmt ", 8);
    u32(16);
    u16(3); // IEEE float
    u16(2);
    u32(uint32_t(rate));
    u32(uint32_t(rate) * 8);
    u16(8);
    u16(32);
    file.write("data", 4);
    u32(dataBytes);
    file.write(reinterpret_cast<const char *>(b.data()), qint64(dataBytes));
    return file.commit();
}

}
