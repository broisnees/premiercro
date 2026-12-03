#include "audioautotag.h"

#include "audiodecoder.h"
#include "timeline.h"

#include <QFutureWatcher>
#include <QPointer>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <vector>

AudioAutoTagger::AudioAutoTagger(Timeline *timeline, QObject *parent)
    : QObject(parent), m_timeline(timeline)
{
    // Queued: the history steps on only once an edit has landed, and that
    // step is what tells an edit from a project or sequence loading.
    connect(timeline, &Timeline::stateChanged, this, &AudioAutoTagger::scan, Qt::QueuedConnection);
    connect(timeline, &Timeline::sequencesChanged, this, &AudioAutoTagger::scan, Qt::QueuedConnection);
    scan();
}

void AudioAutoTagger::reset()
{
    m_seen.clear();
    scan();
}

void AudioAutoTagger::scan()
{
    const TimelineState &state = m_timeline->state();
    const int sequence = m_timeline->activeSequence();
    // Only a new step in the history is an edit that can add clips; a
    // project opening or a sequence switching in brings clips that stay as
    // they are.
    const int index = m_timeline->historyIndex();
    const bool edited = index > m_lastIndex;
    m_lastIndex = index;
    const bool first = !m_seen.contains(sequence) || !edited;
    QSet<int> &seen = m_seen[sequence];
    QVector<Job> jobs;
    for (const Clip &clip : state.clips) {
        if (seen.contains(clip.id))
            continue;
        seen.insert(clip.id);
        if (first || !m_enabled || clip.video || clip.path.isEmpty() || clip.path.contains("://"))
            continue;
        if (!clip.soundType.isEmpty() && !m_override)
            continue;
        jobs.append({clip.id, clip.path, double(clip.in) / state.fps(), qMin(20.0, clip.duration * clip.speed / state.fps())});
    }
    run(jobs, sequence, m_override);
}

void AudioAutoTagger::tag(const QVariantList &ids)
{
    const TimelineState &state = m_timeline->state();
    QVector<Job> jobs;
    for (const QVariant &value : ids) {
        const Clip *clip = state.find(value.toInt());
        if (!clip || clip->video || clip->path.isEmpty() || clip->path.contains("://"))
            continue;
        jobs.append({clip->id, clip->path, double(clip->in) / state.fps(), qMin(20.0, clip->duration * clip->speed / state.fps())});
    }
    run(jobs, m_timeline->activeSequence(), true);
}

void AudioAutoTagger::run(const QVector<Job> &jobs, int sequence, bool replace)
{
    if (jobs.isEmpty())
        return;
    auto *watcher = new QFutureWatcher<QVector<QPair<int, QString>>>(this);
    QPointer<Timeline> timeline = m_timeline;
    connect(watcher, &QFutureWatcher<QVector<QPair<int, QString>>>::finished, this, [watcher, timeline, sequence, replace] {
        watcher->deleteLater();
        if (!timeline || timeline->activeSequence() != sequence)
            return;
        // One edit per tag, on clips still in the sequence.
        QHash<QString, QVariantList> byType;
        for (const auto &[id, type] : watcher->result()) {
            const Clip *clip = timeline->state().find(id);
            if (clip && !type.isEmpty() && clip->soundType != type && (replace || clip->soundType.isEmpty()))
                byType[type].append(id);
        }
        for (auto it = byType.begin(); it != byType.end(); ++it)
            timeline->setClipValue(it.value(), "soundType", it.key());
    });
    watcher->setFuture(QtConcurrent::run([jobs] {
        QVector<QPair<int, QString>> results;
        for (const Job &job : jobs)
            results.append({job.id, classifyFile(job.path, job.from, job.seconds)});
        return results;
    }));
}

QString AudioAutoTagger::classifyFile(const QString &path, double fromSeconds, double seconds)
{
    constexpr int rate = 16000;
    AudioDecoder decoder(path, rate);
    if (!decoder.isOpen())
        return {};
    const int count = int(qBound(0.5, seconds, 20.0) * rate);
    std::vector<float> stereo(static_cast<size_t>(count) * 2), mono(static_cast<size_t>(count));
    decoder.read(qint64(qMax(0.0, fromSeconds) * rate), count, stereo.data());
    for (int i = 0; i < count; ++i)
        mono[size_t(i)] = (stereo[size_t(i) * 2] + stereo[size_t(i) * 2 + 1]) * 0.5f;
    return classify(mono.data(), count, rate);
}

QString AudioAutoTagger::classify(const float *mono, int count, int rate)
{
    const int hop = qMax(1, rate / 50); // 20 ms frames
    const int frames = count / hop;
    if (frames < 10)
        return {};
    std::vector<double> rms(static_cast<size_t>(frames)), zcr(static_cast<size_t>(frames));
    double loudest = 0;
    for (int f = 0; f < frames; ++f) {
        const float *x = mono + size_t(f) * hop;
        double sum = 0;
        int crossings = 0;
        for (int i = 0; i < hop; ++i) {
            sum += double(x[i]) * x[i];
            if (i > 0 && (x[i] >= 0) != (x[i - 1] >= 0))
                ++crossings;
        }
        rms[size_t(f)] = std::sqrt(sum / hop);
        zcr[size_t(f)] = double(crossings) / hop;
        loudest = std::max(loudest, rms[size_t(f)]);
    }
    if (loudest < 0.003) // under -50 dBFS: nothing to hear
        return {};

    // Pauses: frames 25 dB under the loudest.
    const double quiet = loudest * 0.056;
    int pauses = 0;
    double mean = 0;
    for (const double r : rms) {
        pauses += r < quiet;
        mean += r;
    }
    mean /= frames;
    const double pauseRatio = double(pauses) / frames;
    double variance = 0;
    for (const double r : rms)
        variance += (r - mean) * (r - mean);
    const double envelopeSpread = std::sqrt(variance / frames) / std::max(mean, 1e-9);

    // Syllable rate: how much of the envelope's movement is between 2 and
    // 8 Hz, of all its movement from 0.5 to 25 Hz.
    double syllable = 0, total = 0;
    for (double hz = 0.5; hz <= 25; hz += 0.25) {
        double re = 0, im = 0;
        for (int f = 0; f < frames; ++f) {
            const double phase = 2 * M_PI * hz * f / 50.0;
            re += (rms[size_t(f)] - mean) * std::cos(phase);
            im += (rms[size_t(f)] - mean) * std::sin(phase);
        }
        const double power = re * re + im * im;
        total += power;
        if (hz >= 2 && hz <= 8)
            syllable += power;
    }
    const double syllableRatio = total > 0 ? syllable / total : 0;

    // Pitch: the best normalized autocorrelation between 2.5 ms and 20 ms
    // (50 to 400 Hz), on frames that aren't pauses, over 40 ms windows.
    const int window = 2 * hop, minLag = rate / 400, maxLag = rate / 50;
    double pitched = 0;
    int measured = 0;
    for (int f = 0; f + 2 < frames; f += 3) {
        if (rms[size_t(f)] < quiet)
            continue;
        const float *x = mono + size_t(f) * hop;
        double energy = 0;
        for (int i = 0; i < window; ++i)
            energy += double(x[i]) * x[i];
        if (energy <= 0 || size_t(f) * hop + window + maxLag > size_t(count))
            continue;
        double best = 0;
        for (int lag = minLag; lag <= maxLag; ++lag) {
            double sum = 0, shifted = 0;
            for (int i = 0; i < window; ++i) {
                sum += double(x[i]) * x[i + lag];
                shifted += double(x[i + lag]) * x[i + lag];
            }
            best = std::max(best, sum / std::sqrt(energy * std::max(shifted, 1e-12)));
        }
        pitched += best;
        ++measured;
    }
    const double pitch = measured ? pitched / measured : 0;
    double zcrMean = 0;
    for (const double z : zcr)
        zcrMean += z;
    zcrMean /= frames;

    const double seconds = double(count) / rate;
    const double peakToMean = loudest / std::max(mean, 1e-9);
    if (seconds < 3 && peakToMean > 2.5)
        return QStringLiteral("sfx");
    if (syllableRatio > 0.3 && pauseRatio > 0.05 && pitch > 0.35 && envelopeSpread > 0.35)
        return QStringLiteral("dialogue");
    if (pitch < 0.4 && envelopeSpread < 0.5 && zcrMean > 0.05)
        return QStringLiteral("ambience");
    if (pauseRatio > 0.4 && envelopeSpread > 0.9)
        return QStringLiteral("sfx");
    return QStringLiteral("music");
}
