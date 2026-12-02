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

void Stft::setup(int size)
{
    if (size == m_size)
        return;
    m_size = size;
    m_hop = size / 4;
    m_fft.setup(size);
    m_window.resize(size);
    for (int k = 0; k < size; ++k)
        m_window[k] = float(0.5 - 0.5 * std::cos(2 * M_PI * k / size));
    // Hann in and out at a quarter hop sums to 1.5.
    m_scale = 1.0f / (float(size) * 1.5f);
    m_frame.assign(size, {});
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
