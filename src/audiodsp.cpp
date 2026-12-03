#include "audiodsp.h"

namespace dsp {

// Robert Bristow-Johnson's cookbook, plus first-order sections through the
// bilinear transform.
void Biquad::design(Shape shape, double frequency, double gainDb, double q, double rate)
{
    frequency = std::clamp(frequency, 5.0, rate * 0.49);
    q = std::max(q, 0.025);
    const double a = std::pow(10.0, gainDb / 40), w = 2 * M_PI * frequency / rate;
    const double cw = std::cos(w), sw = std::sin(w), alpha = sw / (2 * q);
    double nb0 = 1, nb1 = 0, nb2 = 0, a0 = 1, na1 = 0, na2 = 0;
    switch (shape) {
    case Peak:
        nb0 = 1 + alpha * a; nb1 = -2 * cw; nb2 = 1 - alpha * a;
        a0 = 1 + alpha / a; na1 = -2 * cw; na2 = 1 - alpha / a;
        break;
    case LowShelf: {
        const double s = 2 * std::sqrt(a) * alpha;
        nb0 = a * ((a + 1) - (a - 1) * cw + s); nb1 = 2 * a * ((a - 1) - (a + 1) * cw); nb2 = a * ((a + 1) - (a - 1) * cw - s);
        a0 = (a + 1) + (a - 1) * cw + s; na1 = -2 * ((a - 1) + (a + 1) * cw); na2 = (a + 1) + (a - 1) * cw - s;
        break;
    }
    case HighShelf: {
        const double s = 2 * std::sqrt(a) * alpha;
        nb0 = a * ((a + 1) + (a - 1) * cw + s); nb1 = -2 * a * ((a - 1) + (a + 1) * cw); nb2 = a * ((a + 1) + (a - 1) * cw - s);
        a0 = (a + 1) - (a - 1) * cw + s; na1 = 2 * ((a - 1) - (a + 1) * cw); na2 = (a + 1) - (a - 1) * cw - s;
        break;
    }
    case LowPass:
        nb0 = (1 - cw) / 2; nb1 = 1 - cw; nb2 = (1 - cw) / 2;
        a0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha;
        break;
    case HighPass:
        nb0 = (1 + cw) / 2; nb1 = -(1 + cw); nb2 = (1 + cw) / 2;
        a0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha;
        break;
    case BandPass: // 0 dB at the center
        nb0 = alpha; nb1 = 0; nb2 = -alpha;
        a0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha;
        break;
    case Notch:
        nb0 = 1; nb1 = -2 * cw; nb2 = 1;
        a0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha;
        break;
    case AllPass:
        nb0 = 1 - alpha; nb1 = -2 * cw; nb2 = 1 + alpha;
        a0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha;
        break;
    case LowPass1:
    case HighPass1:
    case AllPass1: {
        const double k = std::tan(w / 2);
        a0 = 1 + k; na1 = k - 1;
        if (shape == LowPass1) { nb0 = k; nb1 = k; }
        else if (shape == HighPass1) { nb0 = 1; nb1 = -1; }
        else { nb0 = k - 1; nb1 = 1 + k; }
        break;
    }
    }
    b0 = nb0 / a0; b1 = nb1 / a0; b2 = nb2 / a0; a1 = na1 / a0; a2 = na2 / a0;
}

double Biquad::responseDb(double frequency, double rate) const
{
    const std::complex<double> z1 = std::polar(1.0, -2 * M_PI * frequency / rate), z2 = z1 * z1;
    const std::complex<double> h = (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
    return 20 * std::log10(std::max(std::abs(h), 1e-12));
}

void Fft::setup(int size)
{
    if (size == m_size)
        return;
    m_size = size;
    m_twiddle.resize(size / 2);
    for (int i = 0; i < size / 2; ++i)
        m_twiddle[i] = std::polar(1.0f, float(-2 * M_PI * i / size));
    m_reverse.resize(size);
    int bits = 0;
    while ((1 << bits) < size)
        ++bits;
    for (int i = 0; i < size; ++i) {
        int r = 0;
        for (int b = 0; b < bits; ++b)
            r |= ((i >> b) & 1) << (bits - 1 - b);
        m_reverse[i] = r;
    }
}

void Fft::run(std::complex<float> *data, bool inverse) const
{
    const int n = m_size;
    for (int i = 0; i < n; ++i)
        if (i < m_reverse[i])
            std::swap(data[i], data[m_reverse[i]]);
    for (int length = 2; length <= n; length <<= 1) {
        const int half = length / 2, stride = n / length;
        for (int start = 0; start < n; start += length)
            for (int k = 0; k < half; ++k) {
                std::complex<float> w = m_twiddle[k * stride];
                if (inverse)
                    w = std::conj(w);
                const std::complex<float> even = data[start + k], odd = data[start + k + half] * w;
                data[start + k] = even + odd;
                data[start + k + half] = even - odd;
            }
    }
}

void Stft::setup(int size, int overlap, Window window)
{
    overlap = overlap >= 8 ? 8 : overlap <= 2 ? 2 : 4;
    if (size == m_size && m_hop == size / overlap && window == m_windowType)
        return;
    m_size = size;
    m_hop = size / overlap;
    m_windowType = window;
    m_fft.setup(size);
    m_window.resize(size);
    double squares = 0;
    for (int k = 0; k < size; ++k) {
        const double x = 2 * M_PI * k / size;
        const double hann = 0.5 - 0.5 * std::cos(x);
        const double w = window == Blackman ? 0.42 - 0.5 * std::cos(x) + 0.08 * std::cos(2 * x)
                       : window == SqrtHann ? std::sqrt(hann) : hann;
        m_window[k] = float(w);
        squares += w * w;
    }
    // In and out, the frames overlap-add to Σw² / hop (3/8 of the overlap
    // for Hann: 1.5 at a quarter hop); the inverse FFT adds a factor n.
    m_scale = float(m_hop / (double(size) * squares));
    m_frame.assign(size, {});
    m_left.assign(size / 2 + 1, {});
    m_right.assign(size / 2 + 1, {});
    for (int c = 0; c < 2; ++c) {
        m_in[c].assign(size, 0.0f);
        m_out[c].assign(size, 0.0f);
    }
    m_fill = m_sinceHop = 0;
}

void Stft::clear()
{
    for (int c = 0; c < 2; ++c) {
        std::fill(m_in[c].begin(), m_in[c].end(), 0.0f);
        std::fill(m_out[c].begin(), m_out[c].end(), 0.0f);
    }
    m_fill = m_sinceHop = 0;
}


void SpectralDenoiser::setup(int bins, double hopSeconds, int warmup)
{
    m_bins = bins;
    m_warmup = warmup;
    // About 2.5 s of hops for the minimum, in eight sub-windows: longer
    // than a held note or vowel, short enough to follow a changing room.
    m_subLength = std::max(1, int(std::round(2.5 / hopSeconds / kSubWindows)));
    m_smoothed.assign(size_t(bins), 0.0f);
    m_actMin.assign(size_t(bins), 0.0f);
    m_ring.assign(size_t(bins) * kSubWindows, 0.0f);
    m_noise.assign(size_t(bins), 0.0f);
    m_gain.assign(size_t(bins), 1.0f);
    m_prevClean.assign(size_t(bins), 0.0f);
    m_raw.assign(size_t(bins), 1.0f);
    clear();
}

void SpectralDenoiser::clear()
{
    std::fill(m_gain.begin(), m_gain.end(), 1.0f);
    std::fill(m_prevClean.begin(), m_prevClean.end(), 0.0f);
    m_subCount = m_ringFill = m_ringIndex = m_hops = 0;
    m_primed = false;
}

void SpectralDenoiser::process(std::complex<float> *left, std::complex<float> *right, const Settings &set)
{
    const int n = m_bins;
    constexpr float smoothK = 0.75f, bias = 1.8f, dd = 0.97f;
    // Track the noise: the minimum of the smoothed power. Frames still
    // filling after a clear, and digital silence, say nothing about it.
    double total = 0;
    for (int k = 0; k < n; ++k)
        total += std::norm(left[k]) + std::norm(right[k]);
    const bool informative = ++m_hops > m_warmup && total > 1e-16 * n;
    if (!set.profile && informative) {
        for (int k = 0; k < n; ++k) {
            const float p = 0.5f * (std::norm(left[k]) + std::norm(right[k]));
            float &sm = m_smoothed[size_t(k)];
            sm = m_primed ? smoothK * sm + (1 - smoothK) * p : p;
            float &act = m_actMin[size_t(k)];
            act = (m_subCount == 0) ? sm : std::min(act, sm);
        }
        // Until a first sub-window is done, the quietest seen so far.
        if (m_ringFill == 0)
            for (int k = 0; k < n; ++k)
                m_noise[size_t(k)] = m_actMin[size_t(k)] * bias;
        m_primed = true;
        if (++m_subCount >= m_subLength) {
            m_subCount = 0;
            std::copy(m_actMin.begin(), m_actMin.end(), m_ring.begin() + ptrdiff_t(m_ringIndex) * n);
            m_ringIndex = (m_ringIndex + 1) % kSubWindows;
            m_ringFill = std::min(m_ringFill + 1, int(kSubWindows));
        }
        if (m_ringFill > 0)
            for (int k = 0; k < n; ++k) {
                float lowest = m_subCount > 0 ? m_actMin[size_t(k)] : 3.4e38f;
                for (int w = 0; w < m_ringFill; ++w)
                    lowest = std::min(lowest, m_ring[size_t(w) * n + size_t(k)]);
                m_noise[size_t(k)] = lowest * bias;
            }
    } else if (set.profile) {
        std::copy(set.profile, set.profile + n, m_noise.begin());
    }
    // Gains: decision-directed a priori SNR, Wiener rule, floor and focus.
    for (int k = 0; k < n; ++k) {
        const float p = 0.5f * (std::norm(left[k]) + std::norm(right[k]));
        const float noise = std::max(m_noise[size_t(k)] * set.oversubtract, 1e-24f);
        const float post = p / noise;
        const float prior = std::max(dd * m_prevClean[size_t(k)] / noise + (1 - dd) * std::max(post - 1, 0.0f), 1e-3f);
        float g = prior / (1 + prior);
        const float w = set.weights ? set.weights[k] : 1.0f;
        const float floor = 1 - w * (1 - set.floorGain);
        g = std::max(g, floor);
        m_raw[size_t(k)] = g;
    }
    // Smooth over frequency (a short box), then limit the fall per hop.
    const int r = set.smoothBins;
    float sum = 0;
    int count = 0;
    for (int k = 0; k < std::min(n, r); ++k) { sum += m_raw[size_t(k)]; ++count; }
    for (int k = 0; k < n; ++k) {
        if (k + r < n) { sum += m_raw[size_t(k + r)]; ++count; }
        if (k - r - 1 >= 0) { sum -= m_raw[size_t(k - r - 1)]; --count; }
        // A bin may not stand far above its neighbours (that is what
        // "musical noise" is), but a real partial spans a few bins and keeps
        // its gain.
        float g = r > 0 ? std::min(m_raw[size_t(k)], sum / float(count)) : m_raw[size_t(k)];
        float &prev = m_gain[size_t(k)];
        g = std::max(g, prev * set.release);
        if (g > prev && set.attackHold > 0)
            g = prev + (g - prev) * (1 - set.attackHold);
        prev = g;
        const float p = 0.5f * (std::norm(left[k]) + std::norm(right[k]));
        m_prevClean[size_t(k)] = g * g * p;
        const float apply = set.residue ? 1 - g : g;
        left[k] *= apply;
        right[k] *= apply;
    }
}


void Oversampler::setup(int factor, int taps)
{
    factor = factor >= 8 ? 8 : factor >= 4 ? 4 : factor >= 2 ? 2 : 1;
    taps = std::clamp((taps + 7) / 8 * 8, 8, 128); // whole lanes for dot()
    if (factor == m_factor && taps == m_taps && !m_kernel.empty())
        return;
    m_factor = factor;
    m_taps = taps;
    const int n = m_taps * factor;
    m_kernel.assign(size_t(n), 0.0f);
    // Low pass at 0.45 of the base rate's Nyquist band edge, Kaiser beta 8
    // (about 80 dB down in the stop band).
    auto bessel0 = [](double x) {
        double sum = 1, term = 1;
        for (int k = 1; k < 30; ++k) {
            term *= (x / (2 * k)) * (x / (2 * k));
            sum += term;
        }
        return sum;
    };
    const double beta = 8, cutoff = 0.45 / factor, centre = (n - 1) / 2.0;
    double total = 0;
    for (int k = 0; k < n; ++k) {
        const double t = k - centre, r = t / centre;
        const double sinc = std::abs(t) < 1e-9 ? 2 * cutoff : std::sin(2 * M_PI * cutoff * t) / (M_PI * t);
        const double w = bessel0(beta * std::sqrt(std::max(0.0, 1 - r * r))) / bessel0(beta);
        m_kernel[size_t(k)] = float(sinc * w);
        total += sinc * w;
    }
    for (float &v : m_kernel)
        v = float(v / total);
    m_phases.assign(size_t(n), 0.0f);
    for (int p = 0; p < factor; ++p)
        for (int k = 0; k < m_taps; ++k)
            m_phases[size_t(p) * size_t(m_taps) + size_t(k)] = m_kernel[size_t(k * factor + p)];
    clear();
}

void Oversampler::clear()
{
    for (int c = 0; c < 2; ++c) {
        m_upHistory[c].assign(size_t(m_taps) * 2, 0.0f);
        m_downHistory[c].assign(size_t(m_taps) * size_t(m_factor) * 2, 0.0f);
        m_upIndex[c] = m_downIndex[c] = 0;
    }
}

namespace {
// 4x oversampling for true peak: a 48-tap windowed sinc, as 4 phases of 12.
struct Polyphase {
    float taps[4][12];
    Polyphase()
    {
        for (int p = 0; p < 4; ++p)
            for (int t = 0; t < 12; ++t) {
                const int n = t * 4 + p;
                const double x = (n - 23.5) / 4.0;
                const double sinc = std::abs(x) < 1e-9 ? 1.0 : std::sin(M_PI * x) / (M_PI * x);
                const double window = 0.42 - 0.5 * std::cos(2 * M_PI * (n + 0.5) / 48) + 0.08 * std::cos(4 * M_PI * (n + 0.5) / 48);
                taps[p][t] = float(sinc * window);
            }
    }
};
const Polyphase &polyphase()
{
    static const Polyphase p;
    return p;
}
}

void LoudnessMeter::setup(double rate)
{
    m_rate = rate;
    // The K-weighting pair as BS.1770 gives it (Raiden's derivation, which
    // lands on the standard's 48 kHz coefficients exactly).
    {
        const double k = std::tan(M_PI * 1681.974450955533 / rate), q = 0.7071752369554196;
        const double vh = std::pow(10.0, 3.999843853973347 / 20), vb = std::pow(vh, 0.4996667741545416);
        const double a0 = 1 + k / q + k * k;
        m_shelf.b0 = (vh + vb * k / q + k * k) / a0;
        m_shelf.b1 = 2 * (k * k - vh) / a0;
        m_shelf.b2 = (vh - vb * k / q + k * k) / a0;
        m_shelf.a1 = 2 * (k * k - 1) / a0;
        m_shelf.a2 = (1 - k / q + k * k) / a0;
    }
    {
        const double k = std::tan(M_PI * 38.13547087602444 / rate), q = 0.5003270373238773;
        const double a0 = 1 + k / q + k * k;
        m_highpass.b0 = 1;
        m_highpass.b1 = -2;
        m_highpass.b2 = 1;
        m_highpass.a1 = 2 * (k * k - 1) / a0;
        m_highpass.a2 = (1 - k / q + k * k) / a0;
    }
    m_blockLength = int(rate / 10);
    polyphase();
    reset();
}

void LoudnessMeter::reset()
{
    m_shelf.clear();
    m_highpass.clear();
    m_blocks = {};
    m_blockCount = m_blockSamples = 0;
    m_blockSum = 0;
    m_momentary = m_shortTerm = m_maxMomentary = m_maxShortTerm = -120;
    m_seconds = 0;
    m_gatePower = {};
    m_gateCount = {};
    m_rangeCount = {};
    m_truePeak = 0;
    m_history = {};
    m_historyIndex = 0;
}

void LoudnessMeter::run(const float *samples, int frames)
{
    const Polyphase &pp = polyphase();
    auto loudness = [](double power) { return power > 0 ? -0.691 + 10 * std::log10(power) : -120.0; };
    auto bin = [](double lufs) { return std::clamp(int((lufs + 70) * 10), 0, kBins - 1); };
    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < 2; ++c) {
            const float x = samples[i * 2 + c];
            const float k = m_highpass.run(m_shelf.run(x, c), c);
            m_blockSum += double(k) * k;
            // True peak: the oversampled signal's largest magnitude.
            auto &h = m_history[c];
            h[m_historyIndex] = x;
            for (int p = 0; p < 4; ++p) {
                float y = 0;
                for (int t = 0; t < 12; ++t)
                    y += pp.taps[p][t] * h[(m_historyIndex - t + 12) % 12];
                m_truePeak = std::max(m_truePeak, double(std::abs(y)));
            }
        }
        m_historyIndex = (m_historyIndex + 1) % 12;
        if (++m_blockSamples < m_blockLength)
            continue;
        // A 100 ms block is in: slide the windows on.
        std::rotate(m_blocks.begin(), m_blocks.begin() + 1, m_blocks.end());
        m_blocks.back() = m_blockSum / m_blockSamples;
        m_blockSum = 0;
        m_blockSamples = 0;
        m_seconds += 0.1;
        ++m_blockCount;
        if (m_blockCount >= 4) {
            double power = 0;
            for (int b = 26; b < 30; ++b)
                power += m_blocks[b];
            power /= 4;
            m_momentary = loudness(power);
            m_maxMomentary = std::max(m_maxMomentary, m_momentary);
            if (m_momentary > -70) {
                m_gatePower[bin(m_momentary)] += power;
                ++m_gateCount[bin(m_momentary)];
            }
        }
        if (m_blockCount >= 30) {
            double power = 0;
            for (double b : m_blocks)
                power += b;
            m_shortTerm = loudness(power / 30);
            m_maxShortTerm = std::max(m_maxShortTerm, m_shortTerm);
            if (m_shortTerm > -70)
                ++m_rangeCount[bin(m_shortTerm)];
        } else if (m_blockCount >= 4) {
            double power = 0;
            for (int b = 30 - m_blockCount; b < 30; ++b)
                power += m_blocks[b];
            m_shortTerm = loudness(power / m_blockCount);
        }
    }
}

double LoudnessMeter::integrated() const
{
    double power = 0;
    int count = 0;
    for (int b = 0; b < kBins; ++b) {
        power += m_gatePower[b];
        count += m_gateCount[b];
    }
    if (count == 0)
        return -120;
    const double gate = -0.691 + 10 * std::log10(power / count) - 10;
    power = 0;
    count = 0;
    for (int b = 0; b < kBins; ++b)
        if (-70 + (b + 0.5) * 0.1 >= gate) {
            power += m_gatePower[b];
            count += m_gateCount[b];
        }
    return count ? -0.691 + 10 * std::log10(power / count) : -120;
}

double LoudnessMeter::range() const
{
    double power = 0;
    int count = 0;
    for (int b = 0; b < kBins; ++b) {
        power += m_rangeCount[b] * std::pow(10.0, ((-70 + (b + 0.5) * 0.1) + 0.691) / 10);
        count += m_rangeCount[b];
    }
    if (count == 0)
        return 0;
    const double gate = -0.691 + 10 * std::log10(power / count) - 20;
    int kept = 0;
    for (int b = 0; b < kBins; ++b)
        if (-70 + (b + 0.5) * 0.1 >= gate)
            kept += m_rangeCount[b];
    if (kept == 0)
        return 0;
    double low = 0, high = 0;
    int seen = 0;
    bool haveLow = false;
    for (int b = 0; b < kBins; ++b) {
        if (-70 + (b + 0.5) * 0.1 < gate)
            continue;
        seen += m_rangeCount[b];
        if (!haveLow && seen > kept * 0.10) {
            low = -70 + (b + 0.5) * 0.1;
            haveLow = true;
        }
        if (seen >= kept * 0.95) {
            high = -70 + (b + 0.5) * 0.1;
            break;
        }
    }
    return std::max(0.0, high - low);
}

}
