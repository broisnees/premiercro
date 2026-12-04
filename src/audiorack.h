#pragma once

#include "audiodsp.h"
#include "effects.h"

#include <QHash>
#include <QMutex>
#include <QVariantMap>
#include <memory>
#include <vector>

// The newer audio effects, each a node with its own state, so two of the
// same effect in one chain don't share filters or delay lines. AudioFx runs
// a rack of them next to its older effects.
class AudioNode {
public:
    virtual ~AudioNode() = default;
    virtual void process(const Effect &e, double time, float *samples, int frames, int rate) = 0;
    virtual void reset() = 0;
    // Effects that work on a whole 5.1, ambisonic or multichannel bus
    // (Surround Reverb, the ambisonics pair) say so and take every
    // channel, interleaved; the rest get the front pair.
    virtual bool wide() const { return false; }
    virtual void processWide(const Effect &e, double time, float *samples, int frames, int channels, int rate)
    {
        Q_UNUSED(e) Q_UNUSED(time) Q_UNUSED(samples) Q_UNUSED(frames) Q_UNUSED(channels) Q_UNUSED(rate)
    }
    // Per-band gain reduction in dB for the mixer's editor (Multiband).
    virtual const std::array<float, 4> *bandMeter() const { return nullptr; }
    // Samples the node delays its output by (lookahead, STFT).
    virtual int latency() const { return 0; }
    QString key; // where a meter publishes its readings, "" for nowhere
    // The key signal (interleaved stereo, the same frames as the block)
    // named by the effect's Sidechain choice, or null: another track's
    // sound before its effects and fader.
    const float *sidechain = nullptr;
};

class AudioRack {
public:
    // Runs `e` if it is one of the rack's effects; false otherwise.
    bool process(int slot, const Effect &e, double time, float *samples, int frames, int rate);
    // Runs `e` on all `channels` if it is a wide effect; false otherwise.
    bool processWide(int slot, const Effect &e, double time, float *samples, int frames, int channels, int rate);
    static bool isWide(const QString &type);
    // The node in `slot`, if the rack runs it.
    AudioNode *node(int slot) const { return slot >= 0 && slot < int(m_nodes.size()) ? m_nodes[size_t(slot)].get() : nullptr; }
    void reset();
    QString tag; // "c<clip id>" or "t<bus>", for meter readings
    // Sidechain sources for this block: keys[n - 1] is audio track n's
    // sound (null when silent or not wanted).
    std::vector<const float *> keys;

private:
    std::vector<std::unique_ptr<AudioNode>> m_nodes;
    std::vector<QString> m_types;
};

namespace audiorack {
// An effect's Channel Map ("inL,inR;outL,outR", 0 left, 1 right, -1 none):
// which input channel feeds each of the effect's two channels, and which
// output channel each of them goes to. On a 5.1 bus the numbers run to 5
// (L, R, C, LFE, Ls, Rs); on a stereo bus anything past 1 is silent in and
// goes nowhere out.
struct ChannelMap {
    int in[2] = {0, 1};
    int out[2] = {0, 1};
    bool identity = true;
};
ChannelMap channelMap(const Effect &e);
ChannelMap parseChannelMap(const QString &text);
// The channels an effect takes in and gives out, for the editors' footer
// ("In: 2 | Out: 2"), on a clip or track of `channels` (1 mono, 2 stereo,
// 6 for 5.1): a mono or stereo one's Channel Map can leave an input or an
// output out; wider ones count every channel.
struct ChannelCounts {
    int in = 2;
    int out = 2;
};
ChannelCounts channelCounts(const Effect &e, int channels);
// Bypass on at `time` (keyframable, held between keys).
bool bypassed(const Effect &e, double time);
// Dynamics Processing's drawn curve, "in,out;in,out;..." in dB, into
// `curve` (sorted by input, prepared); false (and an empty curve) if the
// text has fewer than two points.
bool parseCurve(const QString &text, bool spline, dsp::TransferCurve &curve);
// The audio track (1 = A1) an effect's Sidechain choice names, 0 for none.
int sidechainOf(const Effect &e);
// For an effect synced to tempo, the length in seconds of its Sync note
// value (a bar, a dotted eighth...) at its Tempo; 0 when Sync is Off.
double syncedSeconds(const Effect &e, double time);
// The same for a Sync menu choice (0 = Off) at `bpm`.
double noteSeconds(int choice, double bpm);
// nullptr when the type isn't a rack effect.
std::unique_ptr<AudioNode> make(const QString &type);
// Samples an effect delays the sound by (STFT, lookahead), as its node
// will, so the mixer can read that far ahead and stay in sync with picture.
int latency(const Effect &e, double time, int rate);
// How long the effect keeps sounding after its input stops (a reverb's
// decay, a delay's repeats down to -60 dB), in seconds; 0 for most.
double tailSeconds(const Effect &e, double time);
// The gain in dB at each of `hz` for an EQ or filter effect with these
// parameter values (missing ones take their defaults); empty if the effect
// isn't one.
QVariantList response(const QString &type, const QVariantMap &values, const QVariantList &hz);
// The Graphic Equalizer's band centers (10, 20 or 30 bands), in Hz.
std::vector<double> graphicBandCenters(int count);
// A dynamics effect's static curve: the output level in dB for a steady
// input at `inDb` (NaN for effects that aren't dynamics), for the editors'
// transfer graphs.
double transferDb(const Effect &e, double inDb);
// The same over a list of input levels, from parameter values.
QVariantList transfer(const QString &type, const QVariantMap &values, const QVariantList &inDb);
// Distortion's waveshaper: the output for each input sample value (-1..1),
// before Mix and Output Gain, as the editor's curve draws it ({} for other
// effects).
double distortionShape(const Effect &e, double x);
QVariantList waveshape(const QString &type, const QVariantMap &values, const QVariantList &x);
// A reverb's (or delay's) measured decay: the effect run on an impulse at
// 22.05 kHz, wet only, its energy integrated backwards (Schroeder) and
// read at `points` even steps over `seconds`, in dB (0 at the top).
QVariantList decayCurve(const QString &type, const QVariantMap &values, double seconds, int points);
}

// Loudness readings from meters in the mix, read by their editors.
class LoudnessBoard {
public:
    struct Reading {
        double momentary = -120, shortTerm = -120, integrated = -120, range = 0, truePeak = -120;
        double maxMomentary = -120, maxShortTerm = -120, seconds = 0;
        bool resetAsked = false;
    };
    static LoudnessBoard &instance();
    void publish(const QString &key, const dsp::LoudnessMeter &meter);
    bool takeReset(const QString &key);
    QVariantMap reading(const QString &key) const;
    void askReset(const QString &key);

private:
    mutable QMutex m_mutex;
    QHash<QString, Reading> m_readings;
};

// The node makers, one per source file.
std::unique_ptr<AudioNode> makeEqNode(const QString &type);
std::unique_ptr<AudioNode> makeDynamicsNode(const QString &type);
std::unique_ptr<AudioNode> makeModulationNode(const QString &type);
int tapeLatency(int rate);
std::unique_ptr<AudioNode> makeSpaceNode(const QString &type);
std::unique_ptr<AudioNode> makeSpecialNode(const QString &type);
std::unique_ptr<AudioNode> makeToneNode(const QString &type);
std::unique_ptr<AudioNode> makeReverbNode(const QString &type);
std::unique_ptr<AudioNode> makePitchNode(const QString &type);
int formantShiftLatency(int rate);
std::unique_ptr<AudioNode> makeRestoreNode(const QString &type);
std::unique_ptr<AudioNode> makeCreativeNode(const QString &type);
int creativeLatency(const Effect &e, double time, int rate);
// Latency of the restoration nodes (Click Remover, DeReverb, Noise Reduction).
int restoreLatency(const Effect &e, double time, int rate);

// Noise Reduction's captured noise profile: the mean power per STFT bin
// (Hann, quarter hop) divided by the frame size, so it carries over to
// another size or sample rate. Stored in the effect as text.
namespace noiseprofile {
// Mean noise power of `samples` (interleaved stereo) as Noise Reduction
// would see it; empty when there is too little sound to learn from.
std::vector<float> measure(const float *samples, int frames, int rate);
QString encode(const std::vector<float> &profile, int rate);
// Per bin for an STFT of `size` at `rate`; empty if `text` isn't a profile.
std::vector<float> decode(const QString &text, int size, int rate);
// Frame size Noise Reduction uses at a rate.
inline int sizeFor(int rate) { return rate > 50000 ? 4096 : 2048; }
}
// Gain in dB at `hz` for EQ types, NaN for anything else.
double eqResponseDb(const Effect &e, double hz, double rate);
// Filter Curve EQ's drawn curve in dB at `hz` (what its FIR is designed to),
// and the FIR's length in taps.
double filterCurveDb(const Effect &e, double hz);
int filterCurveTaps(const Effect &e);
constexpr int kFilterCurveBlock = 256;
