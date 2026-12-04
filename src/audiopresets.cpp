// Built-in presets for the audio effects: the menus in an effect's header,
// as Premiere's Multiband Compressor, Dynamics, EQ and the rest have them,
// and Audacity's reverb list.
#include "audiopresets.h"

#include <QHash>
#include <QStringList>
#include <cmath>

namespace audiopresets {

namespace {

using Values = QVariantMap;
struct Preset {
    const char *name;
    Values values;
};

QHash<QString, QVector<Preset>> build()
{
    QHash<QString, QVector<Preset>> p;
    // Multiband: crossovers, then each band's threshold, ratio, gain, and the limiter.
    auto mb = [](double low, double mid, double high, std::array<double, 4> thresh, std::array<double, 4> ratio, std::array<double, 4> gain,
                 double limit, double output) {
        Values v{{"low", low}, {"mid", mid}, {"high", high}, {"limitThresh", limit}, {"output", output}, {"limitBypass", 0}};
        for (int b = 0; b < 4; ++b) {
            v.insert(QStringLiteral("thresh%1").arg(b + 1), thresh[size_t(b)]);
            v.insert(QStringLiteral("ratio%1").arg(b + 1), ratio[size_t(b)]);
            v.insert(QStringLiteral("gain%1").arg(b + 1), gain[size_t(b)]);
            v.insert(QStringLiteral("solo%1").arg(b + 1), 0);
            v.insert(QStringLiteral("bypass%1").arg(b + 1), 0);
        }
        return v;
    };
    p["multiband"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Broadcast"), mb(120, 1000, 5000, {-24, -22, -22, -24}, {3, 3, 3, 3}, {3, 2, 2, 3}, -3, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Classical Master"), mb(120, 1000, 6000, {-18, -18, -18, -20}, {1.5, 1.5, 1.5, 1.5}, {1, 0.5, 0.5, 1}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Enhance Highs"), mb(120, 1000, 5000, {-20, -20, -24, -26}, {1.5, 1.5, 2.5, 3}, {0, 0, 2, 4}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Enhance Lows"), mb(150, 1000, 5000, {-26, -22, -20, -20}, {3, 2, 1.5, 1.5}, {4, 1, 0, 0}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Pop Master"), mb(120, 900, 6000, {-22, -20, -20, -22}, {2.5, 2, 2, 2.5}, {2, 1, 1, 2}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Rap Master"), mb(100, 800, 5000, {-26, -22, -20, -22}, {4, 2.5, 2, 2.5}, {4, 1.5, 1, 1.5}, -0.5, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Rock Master"), mb(120, 1000, 5000, {-22, -22, -22, -22}, {3, 3, 3, 3}, {2, 2, 2, 2}, -0.5, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Hip Hop Master"), mb(90, 700, 5000, {-28, -22, -20, -22}, {4, 3, 2, 2.5}, {5, 1.5, 1, 1.5}, -0.5, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice/Dialogue"), mb(150, 1200, 5000, {-30, -24, -22, -26}, {4, 2.5, 2.5, 3}, {-2, 2, 2, 0}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Podcast Voice"), mb(120, 1500, 6000, {-28, -24, -24, -28}, {3, 3, 3, 3}, {0, 3, 2, 0}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "De-mud"), mb(200, 700, 5000, {-20, -30, -20, -20}, {1.5, 4, 1.5, 1.5}, {0, -1, 0, 0}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tame Sibilance"), mb(120, 1000, 5500, {-20, -20, -20, -34}, {1, 1, 1, 6}, {0, 0, 0, 0}, -1, 0)},
    };
    p["compressor"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Leveler"), {{"threshold", -24}, {"ratio", 3}, {"knee", 10}, {"attack", 5}, {"release", 200}, {"autoMakeup", 1}, {"detect", 0}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Broadcast Limiter"), {{"threshold", -10}, {"ratio", 100}, {"knee", 0}, {"attack", 0.5}, {"release", 100}, {"makeup", 6}, {"autoMakeup", 0}, {"detect", 1}, {"lookahead", 5}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle Glue"), {{"threshold", -18}, {"ratio", 1.5}, {"knee", 12}, {"attack", 30}, {"release", 300}, {"autoMakeup", 1}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy Squash"), {{"threshold", -36}, {"ratio", 10}, {"knee", 3}, {"attack", 1}, {"release", 80}, {"autoMakeup", 1}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Parallel Punch"), {{"threshold", -40}, {"ratio", 8}, {"knee", 6}, {"attack", 5}, {"release", 120}, {"autoMakeup", 1}, {"mix", 40}}},
    };
    // Premiere's Single-band Compressor presets. Voice Thickener carries
    // Premiere's values (read off its Clip Fx Editor); Adobe doesn't publish
    // the rest, so those are tuned to what their names say until I read them too.
    auto sb = [](double threshold, double ratio, double attack, double release, double output, double knee = 0, double rms = 0) {
        return Values{{"threshold", threshold}, {"ratio", ratio}, {"attack", attack}, {"release", release},
                      {"output", output}, {"knee", knee}, {"detector", rms}};
    };
    p["singleBand"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Blissful Bass"), sb(-22, 3, 30, 250, 4, 6, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Brickwall Limiter"), sb(-6, 30, 0, 50, 5)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Generous Allowance"), sb(-12, 1.5, 20, 300, 1, 12, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Guitar Charmer"), sb(-20, 3, 15, 150, 3, 6)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Mastering"), sb(-14, 1.8, 25, 200, 2, 10, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Low-Mid Enhancer"), sb(-24, 2.5, 20, 200, 4, 8, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Metal Face"), sb(-30, 8, 2, 80, 8, 2)},
        {QT_TRANSLATE_NOOP("AudioPresets", "More Punch"), sb(-18, 4, 30, 100, 4, 3)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Pad Treatment"), sb(-26, 2, 80, 800, 4, 12, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Pancake Batter"), sb(-36, 10, 1, 150, 10, 4)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Radio Leveler"), sb(-28, 6, 5, 400, 8, 6, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Attacker"), sb(-20, 4, 25, 120, 4, 4)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Booster"), sb(-22, 3, 8, 150, 6, 6)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Leveler"), sb(-26, 3, 5, 250, 6, 10, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Over"), sb(-24, 4, 3, 180, 6, 8)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Thickener"), sb(-29.4, 4, 0, 200, 12)}, // Premiere's own values
    };
    p["limiter"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Limit to -0.1 dB"), {{"ceiling", -0.1}, {"inputBoost", 0}, {"lookahead", 7}, {"release", 80}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Limit to -1 dB (streaming)"), {{"ceiling", -1}, {"inputBoost", 0}, {"lookahead", 7}, {"release", 80}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Limit to -3 dB"), {{"ceiling", -3}, {"inputBoost", 0}, {"lookahead", 7}, {"release", 80}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Loud Master (+6 dB)"), {{"ceiling", -1}, {"inputBoost", 6}, {"lookahead", 7}, {"release", 60}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Soft Limit, Makeup (Audacity)"), {{"ceiling", -3}, {"knee", 2}, {"hold", 1}, {"lookahead", 1}, {"release", 20}, {"makeup", 1}}},
    };
    p["expander"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Tame Room Tone"), {{"threshold", -45}, {"ratio", 2}, {"knee", 6}, {"range", 12}, {"attack", 2}, {"release", 200}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Dialogue Cleanup"), {{"threshold", -38}, {"ratio", 3}, {"knee", 6}, {"range", 20}, {"attack", 1}, {"release", 150}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Drum Bleed"), {{"threshold", -30}, {"ratio", 4}, {"knee", 3}, {"range", 30}, {"attack", 0.5}, {"release", 80}, {"detect", 1}}},
    };
    p["springReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Surf Guitar"), {{"decay", 3}, {"tension", 40}, {"dispersion", 85}, {"drip", 80}, {"tone", 5000}, {"mix", 45}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vintage Amp"), {{"decay", 1.8}, {"tension", 50}, {"dispersion", 60}, {"drip", 30}, {"tone", 3500}, {"mix", 25}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Dub Splash"), {{"decay", 5}, {"tension", 70}, {"dispersion", 90}, {"drip", 60}, {"tone", 4000}, {"mix", 60}}},
    };
    p["loudnessMaximizer"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle Master"), {{"threshold", -3}, {"ceiling", -1}, {"release", 200}, {"clip", 10}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Streaming Loud"), {{"threshold", -8}, {"ceiling", -1}, {"release", 120}, {"clip", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Broadcast Dialogue"), {{"threshold", -6}, {"ceiling", -2}, {"release", 250}, {"clip", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Brickwall Smash"), {{"threshold", -14}, {"ceiling", -0.3}, {"release", 60}, {"clip", 70}}},
    };
    p["noiseGate"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice"), {{"threshold", -45}, {"reduction", -18}, {"attack", 5}, {"hold", 120}, {"decay", 200}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Drum"), {{"threshold", -30}, {"reduction", -60}, {"attack", 0.5}, {"hold", 20}, {"decay", 60}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle Room Tone Dip"), {{"threshold", -50}, {"reduction", -8}, {"attack", 10}, {"hold", 200}, {"decay", 400}}},
    };
    p["deesser"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Male Voice"), {{"threshold", -32}, {"frequency", 5000}, {"reduction", 10}, {"mode", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Female Voice"), {{"threshold", -32}, {"frequency", 7000}, {"reduction", 10}, {"mode", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Harsh Sibilance"), {{"threshold", -40}, {"frequency", 6500}, {"reduction", 18}, {"mode", 0}}},
    };
    // Parametric Equalizer: bands 1-5 and the shelves and passes.
    auto eq = [](Values v) {
        Values base{{"hpOn", 0}, {"lpOn", 0}, {"lowGain", 0}, {"highGain", 0}};
        for (int b = 1; b <= 5; ++b)
            base.insert(QStringLiteral("gain%1").arg(b), 0);
        for (auto it = v.begin(); it != v.end(); ++it)
            base.insert(it.key(), it.value());
        return base;
    };
    p["parametricEq"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Presence"), eq({{"hpOn", 1}, {"hpFrequency", 80}, {"frequency2", 300}, {"gain2", -2}, {"q2", 1.5}, {"frequency4", 3500}, {"gain4", 3}, {"q4", 1}, {"highFrequency", 10000}, {"highGain", 2}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Low Cut"), eq({{"hpOn", 1}, {"hpFrequency", 100}, {"hpSlope", 2}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Loudness"), eq({{"lowFrequency", 100}, {"lowGain", 6}, {"highFrequency", 8000}, {"highGain", 4}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "De-Mud"), eq({{"frequency2", 350}, {"gain2", -5}, {"q2", 1.2}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Air"), eq({{"highFrequency", 12000}, {"highGain", 4}, {"highQ", 0.7}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Phone"), eq({{"hpOn", 1}, {"hpFrequency", 300}, {"hpSlope", 3}, {"lpOn", 1}, {"lpFrequency", 3400}, {"lpSlope", 3}, {"frequency3", 1500}, {"gain3", 4}, {"q3", 1}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Boxiness Cut"), eq({{"frequency3", 600}, {"gain3", -4}, {"q3", 2}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Kick Punch"), eq({{"frequency1", 60}, {"gain1", 4}, {"q1", 1.4}, {"frequency3", 400}, {"gain3", -4}, {"q3", 1.5}, {"frequency4", 3500}, {"gain4", 3}, {"q4", 1.5}})},
    };
    // Graphic EQ (10 bands: 31 Hz to 16 kHz).
    auto g10 = [](std::array<double, 10> bands) {
        Values v;
        for (int b = 0; b < 10; ++b)
            v.insert(QStringLiteral("band%1").arg(b + 1), bands[size_t(b)]);
        return v;
    };
    p["graphicEq10"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Flat"), g10({0, 0, 0, 0, 0, 0, 0, 0, 0, 0})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Rock"), g10({5, 4, 3, 1, -1, -1, 1, 3, 4, 5})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Pop"), g10({-1, 1, 3, 4, 3, 0, -1, -1, 1, 2})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Jazz"), g10({3, 2, 1, 2, -1, -1, 0, 1, 2, 3})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Classical"), g10({4, 3, 2, 1, -1, -1, 0, 2, 3, 4})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Speech"), g10({-6, -4, -1, 1, 3, 4, 4, 2, 0, -2})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Boost"), g10({6, 5, 4, 2, 0, 0, 0, 0, 0, 0})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Treble Boost"), g10({0, 0, 0, 0, 0, 0, 2, 4, 5, 6})},
    };
    p["pitch"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Chipmunk"), {{"semitones", 7}, {"cents", 0}, {"formant", 0}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Deep Voice"), {{"semitones", -5}, {"cents", 0}, {"formant", 0}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Octave Up"), {{"semitones", 12}, {"cents", 0}, {"formant", 1}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Octave Down"), {{"semitones", -12}, {"cents", 0}, {"formant", 1}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Robot (Octave Stack)"), {{"semitones", -12}, {"cents", 0}, {"formant", 0}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Detune Thicken"), {{"semitones", 0}, {"cents", 12}, {"formant", 1}, {"mix", 50}}},
    };
    p["chorus"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Subtle Chorus"), {{"mode", 0}, {"voices", 2}, {"delay", 12}, {"rate", 0.5}, {"depth", 25}, {"feedback", 5}, {"spread", 60}, {"mix", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Wide Chorus"), {{"mode", 0}, {"voices", 4}, {"delay", 18}, {"rate", 0.7}, {"depth", 50}, {"feedback", 10}, {"spread", 100}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "80s Chorus"), {{"mode", 0}, {"voices", 2}, {"delay", 7}, {"rate", 1.2}, {"depth", 70}, {"feedback", 20}, {"spread", 100}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Jet Flanger"), {{"mode", 1}, {"rate", 0.15}, {"depth", 100}, {"feedback", 80}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Metallic Flanger"), {{"mode", 1}, {"rate", 2}, {"depth", 30}, {"feedback", 90}, {"mix", 60}}},
    };
    p["tape"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Studio Reel"), {{"wow", 5}, {"flutter", 5}, {"drive", 25}, {"bump", 2}, {"highCut", 18000}, {"hiss", -90}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Old Cassette"), {{"wow", 45}, {"wowRate", 0.8}, {"flutter", 40}, {"drive", 45}, {"bump", 3}, {"highCut", 9000}, {"hiss", -55}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Worn VHS"), {{"wow", 70}, {"wowRate", 0.4}, {"flutter", 60}, {"flutterRate", 11}, {"drive", 50}, {"bump", 1}, {"highCut", 6000}, {"hiss", -48}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Warped Record"), {{"wow", 100}, {"wowRate", 0.55}, {"flutter", 10}, {"drive", 10}, {"bump", 0}, {"highCut", 12000}, {"hiss", -90}}},
    };
    p["flanger"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Jet"), {{"initial", 0.3}, {"final", 6}, {"feedback", 70}, {"rate", 0.15}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Metallic"), {{"initial", 0.5}, {"final", 2}, {"feedback", 85}, {"rate", 1.5}, {"mix", 60}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Through Zero"), {{"initial", 0.1}, {"final", 3}, {"feedback", 40}, {"rate", 0.3}, {"inverted", 1}, {"mix", 50}}},
    };
    p["phaser"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Slow Phase"), {{"stages", 6}, {"depth", 70}, {"rate", 0.15}, {"feedback", 30}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Fast Phase"), {{"stages", 8}, {"depth", 60}, {"rate", 3}, {"feedback", 40}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Deep Phase"), {{"stages", 12}, {"depth", 100}, {"rate", 0.4}, {"feedback", 70}, {"mix", 60}}},
    };
    // Audacity's Reverb presets, on its own Reverb and (by feel) on Studio Reverb.
    auto ar = [](double room, double pre, double rev, double damp, double low, double high, double wet, double dry, double width) {
        return Values{{"roomSize", room}, {"preDelay", pre}, {"reverberance", rev}, {"damping", damp}, {"toneLow", low},
                      {"toneHigh", high}, {"wetGain", wet}, {"dryGain", dry}, {"width", width}, {"wetOnly", 0}};
    };
    p["audacityReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal I"), ar(70, 20, 40, 99, 100, 50, -12, 0, 70)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal II"), ar(50, 0, 50, 99, 50, 100, -1, -1, 70)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bathroom"), ar(16, 8, 80, 0, 0, 100, -6, 0, 100)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Small Room Bright"), ar(30, 10, 50, 50, 50, 100, -1, -1, 100)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Small Room Dark"), ar(30, 10, 50, 50, 100, 0, -1, -1, 100)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Medium Room"), ar(75, 10, 40, 50, 100, 70, -1, -1, 70)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Large Room"), ar(85, 10, 40, 50, 100, 80, 0, -6, 90)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Church Hall"), ar(90, 32, 60, 50, 100, 50, 0, -12, 100)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Cathedral"), ar(90, 16, 90, 50, 100, 0, 0, -20, 100)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Big Cave"), ar(100, 55, 100, 50, 100, 0, -6, -12, 100)},
    };
    auto sr = [](double decay, double pre, double early, double diffusion, double damping, double lowCut, double highCut, double width, double mix) {
        return Values{{"decay", decay}, {"preDelay", pre}, {"early", early}, {"diffusion", diffusion}, {"damping", damping},
                      {"lowCut", lowCut}, {"highCut", highCut}, {"width", width}, {"mix", mix}, {"freeze", 0}};
    };
    p["reverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Plate"), sr(1.6, 20, 20, 85, 40, 150, 8000, 100, 20)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bathroom"), sr(0.8, 2, 60, 50, 10, 80, 12000, 80, 25)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Small Room"), sr(0.5, 5, 50, 60, 50, 100, 9000, 80, 20)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Medium Room"), sr(1.0, 10, 40, 70, 50, 100, 8000, 90, 22)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Large Hall"), sr(2.8, 25, 25, 80, 55, 80, 7000, 100, 25)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Church"), sr(4.0, 35, 20, 85, 60, 80, 6000, 100, 30)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Cathedral"), sr(6.5, 40, 15, 90, 65, 60, 5000, 100, 35)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Car Interior"), sr(0.25, 1, 80, 30, 70, 150, 6000, 60, 25)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Phone Booth"), sr(0.3, 1, 90, 20, 30, 300, 7000, 40, 30)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Hallway"), sr(1.4, 8, 60, 40, 40, 120, 8000, 70, 25)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Outdoor (Slap)"), sr(0.4, 60, 10, 10, 60, 200, 6000, 100, 15)},
    };
    p["delay"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Slapback"), {{"time", 110}, {"feedback", 0}, {"mix", 25}, {"pingPong", 0}, {"lowCut", 150}, {"highCut", 6000}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Quarter Note at 120 BPM"), {{"time", 500}, {"feedback", 35}, {"mix", 25}, {"pingPong", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Ping-Pong Eighths at 120 BPM"), {{"time", 250}, {"feedback", 45}, {"mix", 30}, {"pingPong", 1}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Dub"), {{"time", 375}, {"feedback", 70}, {"mix", 35}, {"pingPong", 0}, {"lowCut", 300}, {"highCut", 3000}}},
    };
    p["distortion"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Warm Overdrive"), {{"type", 2}, {"drive", 40}, {"mix", 100}, {"output", -3}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Fuzz Box"), {{"type", 4}, {"drive", 90}, {"mix", 100}, {"output", -8}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Radio Crunch"), {{"type", 1}, {"drive", 70}, {"mix", 60}, {"output", -4}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Megaphone"), {{"type", 0}, {"drive", 80}, {"threshold", -12}, {"mix", 100}, {"output", -6}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Octave Fuzz (Rectifier)"), {{"type", 9}, {"drive", 60}, {"mix", 70}, {"output", -4}}},
    };
    p["voiceFilter"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Clean Phone Call"), {{"type", 0}, {"amount", 20}, {"noise", 0}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Old Radio"), {{"type", 1}, {"amount", 60}, {"noise", 30}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Stadium Megaphone"), {{"type", 2}, {"amount", 80}, {"noise", 0}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Police Radio"), {{"type", 3}, {"amount", 90}, {"noise", 40}, {"mix", 100}}},
    };
    p["noiseReduction"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle (Audacity default)"), {{"reduction", 12}, {"sensitivity", 6}, {"smoothing", 3}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Strong"), {{"reduction", 24}, {"sensitivity", 8}, {"smoothing", 4}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Hiss Only"), {{"reduction", 18}, {"sensitivity", 4}, {"smoothing", 6}}},
    };
    p["rotary"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Chorale"), {{"speed", 0}, {"horn", 80}, {"drum", 80}, {"spread", 120}, {"drive", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tremolo"), {{"speed", 1}, {"horn", 80}, {"drum", 70}, {"spread", 120}, {"drive", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Gritty Rock Organ"), {{"speed", 1}, {"horn", 90}, {"drum", 80}, {"spread", 150}, {"drive", 60}}},
    };
    p["ensemble"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "String Machine"), {{"rate", 0.6}, {"shimmerRate", 6}, {"depth", 70}, {"spread", 100}, {"mix", 70}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Subtle Thickener"), {{"rate", 0.3}, {"shimmerRate", 5}, {"depth", 35}, {"spread", 60}, {"mix", 35}}},
    };
    p["plateReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Plate"), {{"size", 90}, {"decay", 1.8}, {"preDelay", 25}, {"damping", 40}, {"mix", 22}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bright Snare Plate"), {{"size", 80}, {"decay", 1.2}, {"preDelay", 5}, {"damping", 10}, {"mix", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Long Dark Plate"), {{"size", 140}, {"decay", 6}, {"preDelay", 40}, {"damping", 70}, {"mix", 35}}},
    };
    p["gatedReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "80s Snare"), {{"roomSize", 90}, {"decay", 4}, {"threshold", -24}, {"hold", 220}, {"release", 20}, {"mix", 60}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tight Kick Room"), {{"roomSize", 50}, {"decay", 1.5}, {"threshold", -20}, {"hold", 90}, {"release", 15}, {"mix", 40}}},
    };
    p["shimmerReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Octave Shimmer"), {{"pitch", 12}, {"shimmer", 45}, {"decay", 8}, {"mix", 45}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Fifth Pad"), {{"pitch", 7}, {"shimmer", 35}, {"decay", 10}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Ambient Cloud"), {{"pitch", 12}, {"shimmer", 70}, {"decay", 20}, {"damping", 60}, {"mix", 70}}},
    };
    p["dehiss"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Light"), {{"reduction", 6}, {"frequency", 4000}, {"sensitivity", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tape Hiss"), {{"reduction", 15}, {"frequency", 3000}, {"sensitivity", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Camera Preamp"), {{"reduction", 20}, {"frequency", 1500}, {"sensitivity", 60}}},
    };
    p["windReduction"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Breeze"), {{"reduction", 12}, {"frequency", 150}, {"sensitivity", 40}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Strong Wind"), {{"reduction", 30}, {"frequency", 300}, {"sensitivity", 70}}},
    };
    p["deplosive"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle"), {{"reduction", 10}, {"frequency", 120}, {"sensitivity", 40}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Close Mic"), {{"reduction", 24}, {"frequency", 200}, {"sensitivity", 70}}},
    };
    p["debreath"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Soften Breaths"), {{"reduction", 8}, {"sensitivity", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Remove Breaths"), {{"reduction", 30}, {"sensitivity", 60}}},
    };
    p["decrackle"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Crackle"), {{"sensitivity", 35}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Worn Vinyl"), {{"sensitivity", 75}}},
    };
    // Filter Curve EQ: (Hz, dB) points on its log axis, at a 24 dB range.
    auto curve = [](std::initializer_list<std::pair<double, double>> points) {
        QStringList pairs;
        for (const auto &[hz, db] : points)
            pairs << QStringLiteral("%1,%2").arg(std::log(hz / 20.0) / std::log(1000.0), 0, 'f', 4).arg(0.5 + db / 48.0, 0, 'f', 4);
        return Values{{"curve", pairs.join(';')}, {"scale", 0}, {"range", 24}, {"output", 0}};
    };
    p["filterCurve"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Boost"), curve({{20, 9}, {100, 9}, {400, 0}, {20000, 0}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Cut"), curve({{20, -24}, {60, -18}, {150, 0}, {20000, 0}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Treble Boost"), curve({{20, 0}, {2000, 0}, {8000, 8}, {20000, 9}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Treble Cut"), curve({{20, 0}, {2000, 0}, {8000, -12}, {20000, -24}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Telephone"), curve({{20, -24}, {200, -24}, {300, 0}, {3000, 0}, {4000, -24}, {20000, -24}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "AM Radio"), curve({{20, -24}, {80, -24}, {150, 0}, {4000, 0}, {6000, -24}, {20000, -24}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Walkie-talkie"), curve({{20, -24}, {400, -24}, {600, 0}, {1500, 6}, {2500, 0}, {3200, -24}, {20000, -24}})},
        // RIAA playback de-emphasis (vinyl transferred flat).
        {QT_TRANSLATE_NOOP("AudioPresets", "RIAA Playback"),
         curve({{20, 19.3}, {50, 17.0}, {100, 13.1}, {200, 8.2}, {500, 2.6}, {1000, 0}, {2000, -2.6}, {5000, -8.2}, {10000, -13.7}, {20000, -19.6}})},
    };
    return p;
}

const QHash<QString, QVector<Preset>> &table()
{
    static const QHash<QString, QVector<Preset>> t = build();
    return t;
}

}

QVariantList forType(const QString &type)
{
    QVariantList out;
    for (const Preset &preset : table().value(type))
        out.append(QVariantMap{{"name", QCoreApplication::translate("AudioPresets", preset.name)}, {"values", preset.values}});
    return out;
}

bool has(const QString &type)
{
    return table().contains(type);
}

}
