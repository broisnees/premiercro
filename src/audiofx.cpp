#include "audiofx.h"

#include <cmath>

float AudioFx::Biquad::run(float x, int channel)
{
    const double y = b0 * x + z1[channel];
    z1[channel] = b1 * x - a1 * y + z2[channel];
    z2[channel] = b2 * x - a2 * y;
    return float(y);
}

// Robert Bristow-Johnson's cookbook filters.
void AudioFx::design(Biquad &f, Shape shape, double frequency, double gainDb, double q, int rate)
{
    frequency = std::clamp(frequency, 10.0, rate * 0.45);
    const double a = std::pow(10.0, gainDb / 40), w = 2 * M_PI * frequency / rate;
    const double cw = std::cos(w), sw = std::sin(w), alpha = sw / (2 * q);
    double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
    switch (shape) {
    case Peak:
        b0 = 1 + alpha * a; b1 = -2 * cw; b2 = 1 - alpha * a;
        a0 = 1 + alpha / a; a1 = -2 * cw; a2 = 1 - alpha / a;
        break;
    case LowShelf: {
        const double s = 2 * std::sqrt(a) * alpha;
        b0 = a * ((a + 1) - (a - 1) * cw + s); b1 = 2 * a * ((a - 1) - (a + 1) * cw); b2 = a * ((a + 1) - (a - 1) * cw - s);
        a0 = (a + 1) + (a - 1) * cw + s; a1 = -2 * ((a - 1) + (a + 1) * cw); a2 = (a + 1) + (a - 1) * cw - s;
        break;
    }
    case HighShelf: {
        const double s = 2 * std::sqrt(a) * alpha;
        b0 = a * ((a + 1) + (a - 1) * cw + s); b1 = -2 * a * ((a - 1) + (a + 1) * cw); b2 = a * ((a + 1) + (a - 1) * cw - s);
        a0 = (a + 1) - (a - 1) * cw + s; a1 = 2 * ((a - 1) - (a + 1) * cw); a2 = (a + 1) - (a - 1) * cw - s;
        break;
    }
    case HighPass:
        b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = (1 + cw) / 2;
        a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
        break;
    case LowPass:
        b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = (1 - cw) / 2;
        a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
        break;
    }
    f.b0 = b0 / a0; f.b1 = b1 / a0; f.b2 = b2 / a0; f.a1 = a1 / a0; f.a2 = a2 / a0;
}

void AudioFx::reset()
{
    for (Biquad &f : m_filters)
        f.z1 = f.z2 = {};
    m_envelope = 0;
    m_limiterGain = 1;
    std::fill(m_delay.begin(), m_delay.end(), 0.0f);
    m_delayIndex = 0;
    for (auto &side : m_combs)
        for (Line &line : side) {
            std::fill(line.buffer.begin(), line.buffer.end(), 0.0f);
            line.store = 0;
        }
    for (auto &side : m_allpasses)
        for (Line &line : side)
            std::fill(line.buffer.begin(), line.buffer.end(), 0.0f);
    m_noiseEnvelope = 0;
    m_noiseGain = 1;
    m_hiss = {};
    m_bandLow = m_bandHighLp = {};
    m_bandEnvelope = {};
    m_bandGain = {1, 1, 1};
    std::fill(m_mod.begin(), m_mod.end(), 0.0f);
    m_recent = {};
    m_fast = m_slow = 0;
    m_dereverbGain = 1;
    m_bandEnv = {};
    m_essLow = {};
    m_essEnv = 0;
    m_mbLimit = 1;
}
