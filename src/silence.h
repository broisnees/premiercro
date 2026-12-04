#pragma once

#include <QJsonObject>
#include <QVector>
#include <functional>

struct SequenceSet;

// Sound without listening: the sequence's mix measured frame by frame, for
// the silence remover and the agent's audio tool.
namespace silence {

struct Range {
    qint64 start = 0; // sequence frames, end exclusive
    qint64 end = 0;
    bool operator==(const Range &) const = default;
};

struct Levels {
    double fps = 30;
    qint64 from = 0;            // first frame measured
    QVector<float> rmsDb;       // per frame
    QVector<float> peakDb;      // per frame
    double integratedLufs = -120;
    double truePeakDb = -120;
    double loudnessRange = 0;
};

// Mixes [from, to) of the sequence (every track, effects and volume as
// playback hears them) and measures it. `progress` gets 0..1 and may stop
// the work by returning false.
Levels measure(const SequenceSet &scene, qint64 from, qint64 to, const std::function<bool(double)> &progress = {});

// Stretches quieter than `thresholdDb` for at least `minFrames`, each
// shrunk by `padFrames` at both ends so the sound beside them keeps its
// breath. Pure, for tests.
QVector<Range> silentRanges(const QVector<float> &rmsDb, qint64 from, double thresholdDb, qint64 minFrames, qint64 padFrames);

// The audio tool's JSON: loudness, peaks, silences, and a waveform of
// `buckets` peak values in dB.
QJsonObject summary(const Levels &levels, double thresholdDb, qint64 minFrames, qint64 padFrames, int buckets);

// For whisper's energy gate: where speech is in 16 kHz mono samples, as
// sample ranges with `padSamples` kept either side, gaps under `minGap`
// samples bridged.
QVector<Range> speechRegions(const QVector<float> &samples, int rate, double thresholdDb, qint64 minGap, qint64 padSamples);

} // namespace silence
