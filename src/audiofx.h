#pragma once

#include "audiorack.h"
#include "effects.h"

#include <array>
#include <vector>

// A chain of audio effects that keep state between chunks (filters,
// envelopes, delay lines), one rack node each. One AudioFx per clip lives as long as the clip plays
// continuously; a jump in position resets it.
class AudioFx {
public:
    // Processes `frames` interleaved stereo samples in place. `time` is the
    // clip's source time at the first sample (for keyframes) and `rate` the
    // sample rate.
    // `timePerSample` is how far `time` moves each sample; when it is given,
    // an effect with keyframed parameters runs in 64-sample slices, each at
    // its own time, so automation moves smoothly rather than per chunk.
    void process(const QVector<Effect> &effects, double time, float *samples, int frames, int rate, double timePerSample = 0);
    // The same chain on a bus of `channels` interleaved channels (5.1,
    // ambisonic, multichannel): wide effects take the whole bus, the rest
    // the first two channels, in chain order.
    void processWide(const QVector<Effect> &effects, double time, float *samples, int frames, int channels, int rate);
    void reset();
    // Samples the chain delays its output by (audiorack::latency summed).
    static int latency(const QVector<Effect> &effects, double time, int rate);
    // Samples the chain keeps sounding after its input ends (reverbs, delays).
    static int tail(const QVector<Effect> &effects, double time, int rate);
    // Names this chain's meters for their editors ("c<clip id>", "t<bus>").
    void setTag(const QString &tag) { m_rack.tag = tag; }
    // Sidechain sources for the next block (see AudioRack::keys).
    void setSidechains(std::vector<const float *> keys) { m_rack.keys = std::move(keys); }

private:
    AudioRack m_rack; // one node per effect
    // Each slot's obsolete effect as its replacement, made again only when
    // the stored effect changes (so a running chain doesn't allocate).
    struct Modern {
        Effect source, replacement;
        bool obsolete = false, made = false;
    };
    std::vector<Modern> m_modern;
    // Each slot's Bypass and Channel Map: the dry sound delayed by the
    // effect's latency (so bypassing keeps picture sync), the parsed map.
    struct Routing {
        QString text;
        audiorack::ChannelMap map;
        dsp::DelayLine dry;
        int latency = -1;
        bool fed = false; // the dry line holds the last slice's sound
    };
    std::vector<Routing> m_routing;
    std::vector<float> m_scratch, m_input;
    bool runSlot(int slot, const Effect &stored, const Effect &e, double time, float *samples, int frames, int rate);
public:
    // Gain reduction per band in dB, for the editor's meters (last block).
    std::array<float, 4> bandReduction{};
};
