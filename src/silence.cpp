#include "silence.h"

#include "audiodsp.h"
#include "compositor.h"
#include "timelinestate.h"

#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <vector>

namespace silence {

namespace {

float toDb(double value)
{
    return value > 1e-9 ? float(20 * std::log10(value)) : -120.0f;
}

} // namespace

Levels measure(const SequenceSet &scene, qint64 from, qint64 to, const std::function<bool(double)> &progress)
{
    Levels levels;
    const TimelineState *state = scene.find(scene.root);
    if (!state || to <= from)
        return levels;
    levels.fps = std::max(1.0, state->fps());
    levels.from = from;
    const int rate = state->sampleRate();
    Compositor compositor;
    dsp::LoudnessMeter meter;
    meter.setup(rate);
    const qint64 frames = to - from;
    levels.rmsDb.reserve(frames);
    levels.peakDb.reserve(frames);
    std::vector<float> buffer;
    for (qint64 f = from; f < to; ++f) {
        // Each video frame's share of samples, from the exact sample edges
        // so drift never builds up at 29.97.
        const qint64 a = qint64(std::llround(f * rate / levels.fps));
        const qint64 b = qint64(std::llround((f + 1) * rate / levels.fps));
        const int count = int(std::max<qint64>(1, b - a));
        buffer.assign(size_t(count) * 2, 0.0f);
        compositor.mixAudio(scene, a, count, buffer.data());
        double sum = 0, peak = 0;
        for (int i = 0; i < count * 2; ++i) {
            sum += double(buffer[size_t(i)]) * buffer[size_t(i)];
            peak = std::max(peak, double(std::abs(buffer[size_t(i)])));
        }
        levels.rmsDb.append(toDb(std::sqrt(sum / (count * 2))));
        levels.peakDb.append(toDb(peak));
        meter.run(buffer.data(), count);
        if (progress && (f - from) % 50 == 0 && !progress(double(f - from) / frames))
            break;
    }
    levels.integratedLufs = meter.integrated();
    levels.truePeakDb = meter.truePeakDb();
    levels.loudnessRange = meter.range();
    return levels;
}

QVector<Range> silentRanges(const QVector<float> &rmsDb, qint64 from, double thresholdDb, qint64 minFrames, qint64 padFrames)
{
    QVector<Range> out;
    qint64 runStart = -1;
    auto close = [&](qint64 end) {
        if (runStart < 0)
            return;
        // A silence at the very start or end of what was measured needs no
        // breath kept on that side.
        const qint64 a = runStart == 0 ? runStart : runStart + padFrames;
        const qint64 b = end == rmsDb.size() ? end : end - padFrames;
        if (end - runStart >= minFrames && b > a)
            out.append({from + a, from + b});
        runStart = -1;
    };
    for (qint64 i = 0; i < rmsDb.size(); ++i) {
        if (rmsDb[i] < thresholdDb) {
            if (runStart < 0)
                runStart = i;
        } else {
            close(i);
        }
    }
    close(rmsDb.size());
    return out;
}

QJsonObject summary(const Levels &levels, double thresholdDb, qint64 minFrames, qint64 padFrames, int buckets)
{
    QJsonObject o;
    const qint64 n = levels.rmsDb.size();
    o.insert("fromFrame", double(levels.from));
    o.insert("toFrame", double(levels.from + n));
    o.insert("fps", levels.fps);
    o.insert("integratedLufs", std::round(levels.integratedLufs * 10) / 10);
    o.insert("truePeakDb", std::round(levels.truePeakDb * 10) / 10);
    o.insert("loudnessRangeLu", std::round(levels.loudnessRange * 10) / 10);
    float peak = -120;
    qint64 peakAt = levels.from;
    double loudSum = 0;
    for (qint64 i = 0; i < n; ++i) {
        if (levels.peakDb[i] > peak) {
            peak = levels.peakDb[i];
            peakAt = levels.from + i;
        }
        loudSum += std::pow(10.0, levels.rmsDb[i] / 10.0);
    }
    o.insert("samplePeakDb", std::round(peak * 10) / 10.0);
    o.insert("samplePeakFrame", double(peakAt));
    o.insert("averageRmsDb", n ? std::round(10 * std::log10(std::max(1e-12, loudSum / n)) * 10) / 10 : -120.0);
    QJsonArray silences;
    double silentFrames = 0;
    for (const Range &r : silentRanges(levels.rmsDb, levels.from, thresholdDb, minFrames, padFrames)) {
        silences.append(QJsonObject{{"start", double(r.start)}, {"end", double(r.end)},
                                    {"seconds", std::round((r.end - r.start) / levels.fps * 100) / 100}});
        silentFrames += r.end - r.start;
    }
    o.insert("silences", silences);
    o.insert("silentSeconds", std::round(silentFrames / levels.fps * 100) / 100);
    // The waveform: each bucket's loudest peak, enough to see where the
    // talking and the music are.
    QJsonArray wave;
    buckets = int(std::clamp<qint64>(buckets, 1, std::max<qint64>(1, n)));
    for (int b = 0; b < buckets && n > 0; ++b) {
        const qint64 a = n * b / buckets, e = std::max(a + 1, n * (b + 1) / buckets);
        float m = -120;
        for (qint64 i = a; i < e && i < n; ++i)
            m = std::max(m, levels.peakDb[i]);
        wave.append(std::round(m));
    }
    o.insert("waveformDb", wave);
    o.insert("waveformBucketFrames", n > 0 ? double(n) / buckets : 0.0);
    return o;
}

QVector<Range> speechRegions(const QVector<float> &samples, int rate, double thresholdDb, qint64 minGap, qint64 padSamples)
{
    // 20 ms windows; one above the threshold is speech.
    const qint64 window = std::max(1, rate / 50);
    QVector<Range> regions;
    for (qint64 at = 0; at < samples.size(); at += window) {
        const qint64 end = std::min<qint64>(samples.size(), at + window);
        double sum = 0;
        for (qint64 i = at; i < end; ++i)
            sum += double(samples[i]) * samples[i];
        if (toDb(std::sqrt(sum / std::max<qint64>(1, end - at))) < thresholdDb)
            continue;
        const qint64 a = std::max<qint64>(0, at - padSamples), b = std::min<qint64>(samples.size(), end + padSamples);
        if (!regions.isEmpty() && a - regions.last().end <= minGap)
            regions.last().end = std::max(regions.last().end, b);
        else
            regions.append({a, b});
    }
    return regions;
}

} // namespace silence
