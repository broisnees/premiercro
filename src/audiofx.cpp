#include "audiofx.h"

#include <cmath>

int AudioFx::latency(const QVector<Effect> &effects, double time, int rate)
{
    int total = 0;
    for (const Effect &stored : effects) {
        Effect replacement;
        const Effect &e = effects::modernize(stored, &replacement) ? replacement : stored;
        total += audiorack::latency(e, time, rate);
    }
    return total;
}

int AudioFx::tail(const QVector<Effect> &effects, double time, int rate)
{
    double seconds = 0;
    for (const Effect &stored : effects) {
        Effect replacement;
        const Effect &e = effects::modernize(stored, &replacement) ? replacement : stored;
        seconds += audiorack::tailSeconds(e, time);
    }
    return int(std::min(seconds, 15.0) * rate);
}

void AudioFx::reset()
{
    m_rack.reset();
    bandReduction = {};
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

void AudioFx::process(const QVector<Effect> &effects, double time, float *samples, int frames, int rate, double timePerSample)
{
    if (m_modern.size() < size_t(effects.size()))
        m_modern.resize(size_t(effects.size()));
    for (int slot = 0; slot < effects.size(); ++slot) {
        // An obsolete effect plays as its replacement.
        Modern &modern = m_modern[size_t(slot)];
        if (!modern.made || !(modern.source == effects[slot])) {
            modern.source = effects[slot];
            modern.replacement = Effect();
            modern.obsolete = effects::modernize(effects[slot], &modern.replacement);
            modern.made = true;
        }
        const Effect &e = modern.obsolete ? modern.replacement : effects[slot];
        if (!e.enabled)
            continue;
        bool keyed = false;
        if (timePerSample > 0 && frames > 64)
            for (auto it = e.params.cbegin(); it != e.params.cend() && !keyed; ++it)
                keyed = it->animated();
        bool ran = false;
        if (keyed) {
            for (int at = 0; at < frames; at += 64)
                ran = m_rack.process(slot, e, time + at * timePerSample, samples + size_t(at) * 2, std::min(64, frames - at), rate);
        } else {
            ran = m_rack.process(slot, e, time, samples, frames, rate);
        }
        if (ran)
            if (const AudioNode *node = m_rack.node(slot))
                if (const std::array<float, 4> *meter = node->bandMeter())
                    bandReduction = *meter;
    }
}
