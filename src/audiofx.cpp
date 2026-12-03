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
    m_rack.reset();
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

void AudioFx::processWide(const QVector<Effect> &effects, double time, float *samples, int frames, int channels, int rate)
{
    if (channels == 2) {
        process(effects, time, samples, frames, rate);
        return;
    }
    const auto isWide = [&](int slot) { return effects[slot].enabled && AudioRack::isWide(effects[slot].type); };
    std::vector<float> pair(size_t(frames) * 2);
    for (int slot = 0; slot < effects.size();) {
        if (isWide(slot)) {
            m_rack.processWide(slot, effects[slot], time, samples, frames, channels, rate);
            ++slot;
            continue;
        }
        // A run of pair effects: the chain with everything else switched
        // off, so each keeps its slot (and its state).
        int end = slot;
        while (end < effects.size() && !isWide(end))
            ++end;
        QVector<Effect> run = effects;
        bool any = false;
        for (int k = 0; k < run.size(); ++k) {
            if (k < slot || k >= end)
                run[k].enabled = false;
            any |= run[k].enabled;
        }
        if (any) {
            for (int i = 0; i < frames; ++i) {
                pair[size_t(i) * 2] = samples[size_t(i) * channels];
                pair[size_t(i) * 2 + 1] = samples[size_t(i) * channels + 1];
            }
            process(run, time, pair.data(), frames, rate);
            for (int i = 0; i < frames; ++i) {
                samples[size_t(i) * channels] = pair[size_t(i) * 2];
                samples[size_t(i) * channels + 1] = pair[size_t(i) * 2 + 1];
            }
        }
        slot = end;
    }
}

void AudioFx::process(const QVector<Effect> &effects, double time, float *samples, int frames, int rate)
{
    size_t filter = 0;
    auto nextFilter = [&](Shape shape, double frequency, double gain, double q) -> Biquad & {
        if (filter >= m_filters.size()) {
            m_filters.resize(filter + 1);
            m_designed.resize((filter + 1) * 4, std::nan(""));
        }
        Biquad &f = m_filters[filter];
        double *was = &m_designed[filter * 4];
        if (was[0] != double(shape) || was[1] != frequency || was[2] != gain || was[3] != q) {
            design(f, shape, frequency, gain, q, rate);
            was[0] = double(shape); was[1] = frequency; was[2] = gain; was[3] = q;
        }
        ++filter;
        return f;
    };
    auto runFilter = [&](Biquad &f) {
        for (int i = 0; i < frames; ++i) {
            samples[i * 2] = f.run(samples[i * 2], 0);
            samples[i * 2 + 1] = f.run(samples[i * 2 + 1], 1);
        }
    };

    for (int slot = 0; slot < effects.size(); ++slot) {
        // An obsolete effect plays as its replacement.
        Effect replacement;
        const bool obsolete = effects::modernize(effects[slot], &replacement);
        const Effect &e = obsolete ? replacement : effects[slot];
        if (!e.enabled || m_rack.process(slot, e, time, samples, frames, rate))
            continue;
        if (e.type == "eq") {
            runFilter(nextFilter(LowShelf, e.param("lowFrequency", time), e.param("low", time), 0.707));
            runFilter(nextFilter(Peak, e.param("midFrequency", time), e.param("mid", time), std::max(0.1, e.param("midQ", time))));
            runFilter(nextFilter(HighShelf, e.param("highFrequency", time), e.param("high", time), 0.707));
        } else if (e.type == "highpass") {
            runFilter(nextFilter(HighPass, e.param("cutoff", time), 0, 0.707));
        } else if (e.type == "lowpass") {
            runFilter(nextFilter(LowPass, e.param("cutoff", time), 0, 0.707));
        } else if (e.type == "compressor") {
            const double threshold = e.param("threshold", time), ratio = std::max(1.0, e.param("ratio", time));
            const double attack = std::exp(-1.0 / (std::max(0.1, e.param("attack", time)) * 0.001 * rate));
            const double release = std::exp(-1.0 / (std::max(1.0, e.param("release", time)) * 0.001 * rate));
            const double makeup = std::pow(10.0, e.param("makeup", time) / 20);
            for (int i = 0; i < frames; ++i) {
                const double level = std::max(std::abs(samples[i * 2]), std::abs(samples[i * 2 + 1]));
                m_envelope = level > m_envelope ? attack * m_envelope + (1 - attack) * level
                                                : release * m_envelope + (1 - release) * level;
                const double db = 20 * std::log10(std::max(m_envelope, 1e-9));
                const double over = db - threshold;
                const double gain = over > 0 ? std::pow(10.0, -over * (1 - 1 / ratio) / 20) * makeup : makeup;
                samples[i * 2] *= float(gain);
                samples[i * 2 + 1] *= float(gain);
            }
        } else if (e.type == "limiter") {
            const double ceiling = std::pow(10.0, e.param("ceiling", time) / 20);
            const double input = std::pow(10.0, e.param("inputBoost", time) / 20);
            const double release = std::exp(-1.0 / (std::max(1.0, e.param("release", time)) * 0.001 * rate));
            for (int i = 0; i < frames; ++i) {
                const double l = samples[i * 2] * input, r = samples[i * 2 + 1] * input;
                const double peak = std::max(std::abs(l), std::abs(r));
                const double wanted = peak * m_limiterGain > ceiling ? ceiling / peak : 1.0;
                m_limiterGain = wanted < m_limiterGain ? wanted : release * m_limiterGain + (1 - release) * wanted;
                samples[i * 2] = float(l * m_limiterGain);
                samples[i * 2 + 1] = float(r * m_limiterGain);
            }
        } else if (e.type == "reverb") {
            // Freeverb (Jezar at Dreampoint, public domain), tuned for 44.1
            // kHz and scaled to the rate; the right side is spread a little.
            if (m_reverbRate != rate) {
                static const int combTuning[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
                static const int allpassTuning[4] = {556, 441, 341, 225};
                for (int side = 0; side < 2; ++side) {
                    for (int i = 0; i < 8; ++i)
                        m_combs[side][i] = Line{std::vector<float>(size_t((combTuning[i] + side * 23) * rate / 44100.0) + 1, 0.0f)};
                    for (int i = 0; i < 4; ++i)
                        m_allpasses[side][i] = Line{std::vector<float>(size_t((allpassTuning[i] + side * 23) * rate / 44100.0) + 1, 0.0f)};
                }
                m_reverbRate = rate;
            }
            const float room = float(0.7 + e.param("roomSize", time) / 100 * 0.28);
            const float damp = float(e.param("damping", time) / 100 * 0.4);
            const float width = float(e.param("width", time) / 100);
            const float wet = float(e.param("mix", time) / 100), dry = 1 - wet * 0.5f;
            for (int i = 0; i < frames; ++i) {
                const float input = (samples[i * 2] + samples[i * 2 + 1]) * 0.015f;
                float out[2] = {0, 0};
                for (int side = 0; side < 2; ++side) {
                    for (Line &comb : m_combs[side]) {
                        const float y = comb.buffer[comb.index];
                        comb.store = y * (1 - damp) + comb.store * damp;
                        comb.buffer[comb.index] = input + comb.store * room;
                        comb.index = (comb.index + 1) % comb.buffer.size();
                        out[side] += y;
                    }
                    for (Line &allpass : m_allpasses[side]) {
                        const float buffered = allpass.buffer[allpass.index];
                        allpass.buffer[allpass.index] = out[side] + buffered * 0.5f;
                        allpass.index = (allpass.index + 1) % allpass.buffer.size();
                        out[side] = buffered - out[side];
                    }
                }
                const float wet1 = wet * (width / 2 + 0.5f) * 3, wet2 = wet * ((1 - width) / 2) * 3;
                samples[i * 2] = samples[i * 2] * dry + out[0] * wet1 + out[1] * wet2;
                samples[i * 2 + 1] = samples[i * 2 + 1] * dry + out[1] * wet1 + out[0] * wet2;
            }
        } else if (e.type == "denoise") {
            // Three bands, each a downward expander under the noise floor it
            // has learned (rising slowly, falling fast, so it settles on the
            // quietest steady level). Processing Focus weights the bands.
            const double amount = e.param("amount", time) / 100;
            const int focus = int(e.param("focus", time));
            static const double weights[5][3] = {{1, 1, 1}, {1, 0.35, 0.1}, {0.2, 1, 0.2}, {1, 0.3, 1}, {0.1, 0.35, 1}};
            const bool noiseOnly = e.param("noiseOnly", time) >= 0.5;
            const double makeup = std::pow(10.0, e.param("gain", time) / 20);
            const double lowCut = std::exp(-2 * M_PI * 400.0 / rate), highCut = std::exp(-2 * M_PI * 3000.0 / rate);
            const double rise = std::exp(-1.0 / (2.0 * rate)), fall = std::exp(-1.0 / (0.05 * rate));
            const double attack = std::exp(-1.0 / (0.005 * rate)), release = std::exp(-1.0 / (0.08 * rate));
            for (int i = 0; i < frames; ++i) {
                double bands[2][3];
                double level[3] = {0, 0, 0};
                for (int c = 0; c < 2; ++c) {
                    const double x = samples[i * 2 + c];
                    m_bandLow[c] = lowCut * m_bandLow[c] + (1 - lowCut) * x;
                    m_bandHighLp[c] = highCut * m_bandHighLp[c] + (1 - highCut) * x;
                    bands[c][0] = m_bandLow[c];
                    bands[c][1] = m_bandHighLp[c] - m_bandLow[c];
                    bands[c][2] = x - m_bandHighLp[c];
                    for (int b = 0; b < 3; ++b)
                        level[b] = std::max(level[b], std::abs(bands[c][b]));
                }
                double gains[3];
                for (int b = 0; b < 3; ++b) {
                    double &env = m_bandEnvelope[b], &floor = m_bandFloor[b];
                    env = level[b] > env ? attack * env + (1 - attack) * level[b] : release * env + (1 - release) * level[b];
                    floor = env > floor ? rise * floor + (1 - rise) * env : fall * floor + (1 - fall) * env;
                    floor = std::max(floor, 1e-6);
                    const double open = std::clamp((env / floor - 1) / 3, 0.0, 1.0);
                    const double target = 1 - amount * weights[focus < 0 || focus > 4 ? 0 : focus][b] * (1 - open);
                    m_bandGain[b] = 0.998 * m_bandGain[b] + 0.002 * target;
                    gains[b] = m_bandGain[b];
                }
                for (int c = 0; c < 2; ++c) {
                    double cleaned = 0;
                    for (int b = 0; b < 3; ++b)
                        cleaned += bands[c][b] * gains[b];
                    const double x = samples[i * 2 + c];
                    samples[i * 2 + c] = float((noiseOnly ? x - cleaned : cleaned) * makeup);
                }
            }
        } else if (e.type == "dehummer") {
            // Narrow notches on the mains frequency and its harmonics.
            const double base = e.param("frequency", time) >= 0.5 ? 60 : 50;
            const int harmonics = int(std::clamp(e.param("harmonics", time), 1.0, 8.0));
            const double depth = -std::abs(e.param("reduction", time));
            for (int h = 1; h <= harmonics; ++h)
                if (base * h < rate / 2.2)
                    runFilter(nextFilter(Peak, base * h, depth, 30));
        } else if (e.type == "declick") {
            // A sample far off the line through its neighbors is a click:
            // replace it with their average.
            const float threshold = float(0.6 - e.param("sensitivity", time) / 100 * 0.5);
            for (int i = 0; i < frames; ++i)
                for (int c = 0; c < 2; ++c) {
                    auto &r = m_recent[c];
                    r[0] = r[1];
                    r[1] = r[2];
                    r[2] = samples[i * 2 + c];
                    const float expected = (r[0] + r[2]) / 2;
                    if (std::abs(r[1] - expected) > threshold && std::abs(r[1]) > 2 * std::max(std::abs(r[0]), std::abs(r[2])))
                        r[1] = expected;
                    samples[i * 2 + c] = r[1]; // one sample late, so the next one can vote
                }
        } else if (e.type == "dereverb") {
            // Where the sound is decaying (fast envelope under the slow one)
            // it is mostly the room: turn it down.
            const double amount = e.param("amount", time) / 100;
            const double fastK = std::exp(-1.0 / (0.01 * rate)), slowK = std::exp(-1.0 / (0.25 * rate));
            for (int i = 0; i < frames; ++i) {
                const double level = std::max(std::abs(samples[i * 2]), std::abs(samples[i * 2 + 1]));
                m_fast = level > m_fast ? level : fastK * m_fast + (1 - fastK) * level;
                m_slow = slowK * m_slow + (1 - slowK) * level;
                const double ratio = m_slow > 1e-6 ? std::clamp(m_fast / m_slow, 0.0, 1.0) : 1.0;
                const double target = 1 - amount * (1 - ratio);
                m_dereverbGain = 0.995 * m_dereverbGain + 0.005 * target;
                samples[i * 2] *= float(m_dereverbGain);
                samples[i * 2 + 1] *= float(m_dereverbGain);
            }
        } else if (e.type == "chorus" || e.type == "pitch") {
            const bool pitch = e.type == "pitch";
            const size_t size = size_t(rate * 0.1) * 2; // 100 ms of stereo
            if (m_mod.size() != size) {
                m_mod.assign(size, 0.0f);
                m_modIndex = 0;
            }
            const size_t length = size / 2;
            auto read = [&](double delaySamples, int c) {
                double position = double(m_modIndex / 2) - delaySamples;
                while (position < 0)
                    position += length;
                const size_t a = size_t(position) % length, b = (a + 1) % length;
                const float f = float(position - std::floor(position));
                return m_mod[a * 2 + c] * (1 - f) + m_mod[b * 2 + c] * f;
            };
            if (pitch) {
                // Two taps sliding through a 50 ms window, crossfaded, so the
                // pitch moves by the ratio without changing the length.
                const double ratio = std::pow(2.0, (e.param("semitones", time) + e.param("cents", time) / 100) / 12);
                const double window = rate * 0.05;
                for (int i = 0; i < frames; ++i) {
                    for (int c = 0; c < 2; ++c)
                        m_mod[m_modIndex + c] = samples[i * 2 + c];
                    m_phase = std::fmod(m_phase + (1 - ratio) / window + 1, 1.0);
                    for (int c = 0; c < 2; ++c) {
                        const double d1 = m_phase * window, d2 = std::fmod(m_phase + 0.5, 1.0) * window;
                        const double w1 = std::sin(M_PI * m_phase), w2 = std::sin(M_PI * std::fmod(m_phase + 0.5, 1.0));
                        samples[i * 2 + c] = float(read(d1 + 2, c) * w1 * w1 + read(d2 + 2, c) * w2 * w2);
                    }
                    m_modIndex = (m_modIndex + 2) % size;
                }
            } else {
                const bool flanger = e.param("mode", time) >= 0.5;
                const double rateHz = e.param("rate", time), depth = e.param("depth", time) / 100;
                const float feedback = float(e.param("feedback", time) / 100), mix = float(e.param("mix", time) / 100);
                const double center = flanger ? rate * 0.003 : rate * 0.02, swing = (flanger ? rate * 0.0025 : rate * 0.008) * depth;
                for (int i = 0; i < frames; ++i) {
                    m_phase = std::fmod(m_phase + rateHz / rate, 1.0);
                    for (int c = 0; c < 2; ++c) {
                        // The right side runs a quarter turn behind, for width.
                        const double lfo = std::sin(2 * M_PI * (m_phase + c * 0.25));
                        const float wet = read(center + swing * lfo, c);
                        m_mod[m_modIndex + c] = samples[i * 2 + c] + wet * feedback;
                        samples[i * 2 + c] = samples[i * 2 + c] * (1 - mix * 0.5f) + wet * mix;
                    }
                    m_modIndex = (m_modIndex + 2) % size;
                }
            }
        } else if (e.type == "multiband") {
            // Linkwitz-Riley (two Butterworths in a row) crossovers split
            // four bands; each band is compressed on its own, then they're
            // summed, made up, and held under the limiter.
            const double cross[3] = {e.param("low", time), e.param("mid", time), e.param("high", time)};
            for (auto &band : m_split)
                band.assign(size_t(frames) * 2, 0.0f);
            std::vector<float> rest(samples, samples + size_t(frames) * 2);
            for (int k = 0; k < 3; ++k) {
                std::vector<float> &low = m_split[k];
                low = rest;
                for (int pass = 0; pass < 2; ++pass) {
                    Biquad &lp = nextFilter(LowPass, cross[k], 0, 0.707);
                    for (int i = 0; i < frames; ++i) {
                        low[i * 2] = lp.run(low[i * 2], 0);
                        low[i * 2 + 1] = lp.run(low[i * 2 + 1], 1);
                    }
                }
                for (int pass = 0; pass < 2; ++pass) {
                    Biquad &hp = nextFilter(HighPass, cross[k], 0, 0.707);
                    for (int i = 0; i < frames; ++i) {
                        rest[i * 2] = hp.run(rest[i * 2], 0);
                        rest[i * 2 + 1] = hp.run(rest[i * 2 + 1], 1);
                    }
                }
            }
            m_split[3] = rest;
            bool anySolo = false;
            for (int b = 1; b <= 4; ++b)
                anySolo |= e.param(QString("solo%1").arg(b), time) >= 0.5;
            std::fill(samples, samples + size_t(frames) * 2, 0.0f);
            for (int b = 0; b < 4; ++b) {
                const QString n = QString::number(b + 1);
                if (anySolo && e.param("solo" + n, time) < 0.5) {
                    bandReduction[b] = 0;
                    continue;
                }
                const bool bypass = e.param("bypass" + n, time) >= 0.5;
                const double threshold = e.param("thresh" + n, time), ratio = std::max(1.0, e.param("ratio" + n, time));
                const double makeup = std::pow(10.0, e.param("gain" + n, time) / 20);
                const double attack = std::exp(-1.0 / (std::max(0.05, e.param("attack" + n, time)) * 0.001 * rate));
                const double release = std::exp(-1.0 / (std::max(1.0, e.param("release" + n, time)) * 0.001 * rate));
                double &env = m_bandEnv[b];
                float worst = 0;
                const std::vector<float> &band = m_split[b];
                for (int i = 0; i < frames; ++i) {
                    double gain = 1;
                    if (!bypass) {
                        const double level = std::max(std::abs(band[i * 2]), std::abs(band[i * 2 + 1]));
                        env = level > env ? attack * env + (1 - attack) * level : release * env + (1 - release) * level;
                        const double over = 20 * std::log10(std::max(env, 1e-9)) - threshold;
                        const double reduce = over > 0 ? over * (1 - 1 / ratio) : 0;
                        worst = std::max(worst, float(reduce));
                        gain = std::pow(10.0, -reduce / 20) * makeup;
                    }
                    samples[i * 2] += float(band[i * 2] * gain);
                    samples[i * 2 + 1] += float(band[i * 2 + 1] * gain);
                }
                bandReduction[b] = worst;
            }
            const double output = std::pow(10.0, e.param("output", time) / 20);
            const bool limit = e.param("limitBypass", time) < 0.5;
            const double ceiling = std::pow(10.0, (e.param("limitThresh", time) + std::min(0.0, e.param("margin", time))) / 20);
            const double limitAttack = std::exp(-1.0 / (std::max(0.05, e.param("limitAttack", time)) * 0.001 * rate));
            const double limitRelease = std::exp(-1.0 / (std::max(1.0, e.param("limitRelease", time)) * 0.001 * rate));
            const bool brickwall = e.param("brickwall", time) >= 0.5;
            for (int i = 0; i < frames; ++i) {
                double l = samples[i * 2] * output, r = samples[i * 2 + 1] * output;
                if (limit) {
                    const double peak = std::max(std::abs(l), std::abs(r));
                    const double wanted = peak > ceiling ? ceiling / peak : 1.0;
                    m_mbLimit = wanted < m_mbLimit ? limitAttack * m_mbLimit + (1 - limitAttack) * wanted
                                                   : limitRelease * m_mbLimit + (1 - limitRelease) * wanted;
                    l *= m_mbLimit;
                    r *= m_mbLimit;
                    if (brickwall) {
                        l = std::clamp(l, -ceiling, ceiling);
                        r = std::clamp(r, -ceiling, ceiling);
                    }
                }
                samples[i * 2] = float(l);
                samples[i * 2 + 1] = float(r);
            }
        } else if (e.type == "deesser") {
            // Esses live above the center frequency: watch that band and
            // turn it down when it's louder than the threshold.
            const double cut = std::exp(-2 * M_PI * e.param("frequency", time) / rate);
            const double threshold = e.param("threshold", time), maxCut = e.param("reduction", time);
            const double attack = std::exp(-1.0 / (0.001 * rate)), release = std::exp(-1.0 / (0.06 * rate));
            for (int i = 0; i < frames; ++i) {
                double high[2];
                for (int c = 0; c < 2; ++c) {
                    m_essLow[c] = cut * m_essLow[c] + (1 - cut) * samples[i * 2 + c];
                    high[c] = samples[i * 2 + c] - m_essLow[c];
                }
                const double level = std::max(std::abs(high[0]), std::abs(high[1]));
                m_essEnv = level > m_essEnv ? attack * m_essEnv + (1 - attack) * level : release * m_essEnv + (1 - release) * level;
                const double over = 20 * std::log10(std::max(m_essEnv, 1e-9)) - threshold;
                const double gain = std::pow(10.0, -std::clamp(over, 0.0, maxCut) / 20);
                for (int c = 0; c < 2; ++c)
                    samples[i * 2 + c] = float(m_essLow[c] + high[c] * gain);
            }
        } else if (e.type == "stereo") {
            const float width = float(e.param("width", time) / 100);
            const float center = float(e.param("center", time) / 100);
            for (int i = 0; i < frames; ++i) {
                const float mid = (samples[i * 2] + samples[i * 2 + 1]) / 2, side = (samples[i * 2] - samples[i * 2 + 1]) / 2 * width;
                samples[i * 2] = mid * (center > 0 ? 1 - center : 1) + side;
                samples[i * 2 + 1] = mid * (center < 0 ? 1 + center : 1) - side;
            }
        } else if (e.type == "distortion") {
            const float drive = float(1 + e.param("drive", time) / 100 * 20), mix = float(e.param("mix", time) / 100);
            const float norm = std::tanh(drive);
            for (int i = 0; i < frames * 2; ++i)
                samples[i] = samples[i] * (1 - mix) + std::tanh(samples[i] * drive) / norm * mix;
        } else if (e.type == "delay") {
            const size_t length = size_t(std::clamp(e.param("time", time), 1.0, 2000.0) * 0.001 * rate) * 2;
            if (m_delay.size() != length) {
                m_delay.assign(length, 0.0f);
                m_delayIndex = 0;
            }
            const float feedback = float(e.param("feedback", time) / 100), mix = float(e.param("mix", time) / 100);
            for (int i = 0; i < frames * 2; ++i) {
                const float delayed = m_delay[m_delayIndex];
                m_delay[m_delayIndex] = samples[i] + delayed * feedback;
                m_delayIndex = (m_delayIndex + 1) % length;
                samples[i] = samples[i] * (1 - mix) + delayed * mix;
            }
        }
    }
}
