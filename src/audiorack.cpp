#include "audiorack.h"
#include "ladspahost.h"

#include "audiotap.h"
#include "timelinestate.h"

bool AudioRack::process(int slot, const Effect &e, double time, float *samples, int frames, int rate)
{
    if (slot >= int(m_nodes.size())) {
        m_nodes.resize(slot + 1);
        m_types.resize(slot + 1);
    }
    if (m_types[slot] != e.type) {
        // A new effect in this slot (the chain changed): make its node once.
        m_types[slot] = e.type;
        m_nodes[slot] = audiorack::make(e.type);
        if (m_nodes[slot] && !tag.isEmpty())
            m_nodes[slot]->key = tag + ':' + QString::number(slot);
    }
    AudioNode *node = m_nodes[slot].get();
    if (!node)
        return false;
    const int source = audiorack::sidechainOf(e);
    node->sidechain = source > 0 && source <= int(keys.size()) ? keys[size_t(source - 1)] : nullptr;
    const dsp::ScopedFlushDenormals flush;
    node->process(e, time, samples, frames, rate);
    return true;
}

bool AudioRack::isWide(const QString &type)
{
    return type == QLatin1String("surroundReverb") || type == QLatin1String("binauralizer") || type == QLatin1String("pannerAmbisonics")
        || type == QLatin1String("upmix51");
}

bool AudioRack::processWide(int slot, const Effect &e, double time, float *samples, int frames, int channels, int rate)
{
    if (!isWide(e.type))
        return false;
    if (slot >= int(m_nodes.size())) {
        m_nodes.resize(slot + 1);
        m_types.resize(slot + 1);
    }
    if (m_types[slot] != e.type) {
        m_types[slot] = e.type;
        m_nodes[slot] = audiorack::make(e.type);
        if (m_nodes[slot] && !tag.isEmpty())
            m_nodes[slot]->key = tag + ':' + QString::number(slot);
    }
    AudioNode *node = m_nodes[slot].get();
    if (!node || !node->wide())
        return false;
    const dsp::ScopedFlushDenormals flush;
    node->processWide(e, time, samples, frames, channels, rate);
    return true;
}

void AudioRack::reset()
{
    for (auto &node : m_nodes)
        if (node)
            node->reset();
}

namespace audiorack {

ChannelMap parseChannelMap(const QString &text)
{
    ChannelMap map;
    const QStringList halves = text.split(u';');
    for (int h = 0; h < 2 && h < halves.size(); ++h) {
        const QStringList parts = halves[h].split(u',');
        for (int c = 0; c < 2 && c < parts.size(); ++c) {
            bool ok = false;
            const int v = parts[c].trimmed().toInt(&ok);
            if (ok)
                (h == 0 ? map.in : map.out)[c] = std::clamp(v, -1, 5);
        }
    }
    map.identity = map.in[0] == 0 && map.in[1] == 1 && map.out[0] == 0 && map.out[1] == 1;
    return map;
}

ChannelMap channelMap(const Effect &e)
{
    const auto it = e.strings.constFind(QStringLiteral("channelMap"));
    return it == e.strings.constEnd() ? ChannelMap{} : parseChannelMap(it->toString());
}

ChannelCounts channelCounts(const Effect &e, int channels)
{
    channels = std::max(1, channels);
    if (channels > 2)
        return {channels, channels};
    const ChannelMap map = channelMap(e);
    if (map.identity)
        return {channels, channels};
    // Mono: both sides carry the one channel, so any input or output counts once.
    int in = 0, out = 0;
    bool outUsed[2] = {false, false};
    for (int i = 0; i < 2; ++i) {
        in += map.in[i] >= 0 ? 1 : 0;
        if (map.out[i] >= 0 && map.out[i] < 2)
            outUsed[map.out[i]] = true;
    }
    out = int(outUsed[0]) + int(outUsed[1]);
    if (channels == 1)
        return {std::min(in, 1), std::min(out, 1)};
    return {in, out};
}

bool bypassed(const Effect &e, double time)
{
    const auto it = e.params.constFind(QStringLiteral("bypass"));
    return it != e.params.constEnd() && it->at(time) >= 0.5;
}

bool parseCurve(const QString &text, bool spline, dsp::TransferCurve &curve)
{
    std::vector<std::pair<double, double>> points;
    for (const QString &pair : text.split(u';', Qt::SkipEmptyParts)) {
        const QStringList xy = pair.split(u',');
        bool okIn = false, okOut = false;
        if (xy.size() != 2)
            continue;
        const double in = xy[0].trimmed().toDouble(&okIn), out = xy[1].trimmed().toDouble(&okOut);
        if (okIn && okOut && std::isfinite(in) && std::isfinite(out))
            points.emplace_back(std::clamp(in, -200.0, 50.0), std::clamp(out, -200.0, 50.0));
    }
    std::sort(points.begin(), points.end());
    curve.in.clear();
    curve.out.clear();
    for (const auto &p : points)
        if (curve.in.empty() || p.first > curve.in.back() + 1e-6) {
            curve.in.push_back(p.first);
            curve.out.push_back(p.second);
        }
    curve.spline = spline;
    if (curve.in.size() < 2) {
        curve.in.clear();
        curve.out.clear();
    }
    curve.prepare();
    return !curve.empty();
}

int sidechainOf(const Effect &e)
{
    const auto it = e.params.constFind(QStringLiteral("sidechain"));
    return it == e.params.constEnd() ? 0 : std::max(0, int(it->value));
}

double noteSeconds(int choice, double bpm)
{
    // In beats (quarter notes), in the order of the Sync menu after Off.
    static const double beats[] = {16, 8, 4, 2, 1, 0.5, 0.25, 0.125, 1.5, 0.75, 2.0 / 3, 1.0 / 3};
    if (choice <= 0 || choice > int(std::size(beats)))
        return 0;
    return beats[choice - 1] * 60 / std::clamp(bpm, 20.0, 300.0);
}

double syncedSeconds(const Effect &e, double time)
{
    return noteSeconds(int(e.param(QStringLiteral("sync"), time)), e.param(QStringLiteral("bpm"), time));
}

std::unique_ptr<AudioNode> make(const QString &type)
{
    if (ladspa::isPlugin(type))
        return ladspa::makeNode(type);
    if (auto node = makeEqNode(type))
        return node;
    if (auto node = makeDynamicsNode(type))
        return node;
    if (auto node = makeModulationNode(type))
        return node;
    if (auto node = makeSpaceNode(type))
        return node;
    if (auto node = makeToneNode(type))
        return node;
    if (auto node = makeReverbNode(type))
        return node;
    if (auto node = makePitchNode(type))
        return node;
    if (auto node = makeRestoreNode(type))
        return node;
    if (auto node = makeCreativeNode(type))
        return node;
    return makeSpecialNode(type);
}

int latency(const Effect &e, double time, int rate)
{
    if (!e.enabled)
        return 0;
    if (e.type == QLatin1String("denoise"))
        return rate > 50000 ? 2048 : 1024;
    if (e.type == QLatin1String("adaptiveNoise")) // its STFT's frame
        return 512 << std::clamp(int(e.param(QStringLiteral("fftSize"), time)), 0, 3);
    if (const int restore = restoreLatency(e, time, rate))
        return restore;
    if (const int creative = creativeLatency(e, time, rate))
        return creative;
    if (e.type == QLatin1String("tape"))
        return tapeLatency(rate);
    if (e.type == QLatin1String("tubeCompressor"))
        return dsp::Oversampler::latencyFor(4, dsp::Oversampler::kHighQuality);
    if (e.type == QLatin1String("parametricEq") && e.param(QStringLiteral("phase"), time) >= 0.5
        && e.param(QStringLiteral("listen"), time) < 0.5)
        return kFilterCurveBlock + (rate > 50000 ? 16384 : 8192) / 2;
    if (e.type == QLatin1String("pitchCorrect"))
        return rate > 50000 ? 4096 : 2048;
    if (e.type == QLatin1String("formantShift"))
        return formantShiftLatency(rate);
    if (e.type == QLatin1String("filterCurve"))
        return kFilterCurveBlock + filterCurveTaps(e) / 2;
    if (e.type == QLatin1String("fftFilter")) {
        static const int sizes[4] = {1024, 2048, 4096, 8192};
        return sizes[std::clamp(int(e.param(QStringLiteral("fftSize"), time)), 0, 3)];
    }
    if (e.type == QLatin1String("pitch")) {
        static const int sizes[3] = {1024, 2048, 4096};
        const int size = sizes[std::clamp(int(e.param(QStringLiteral("precision"), time)), 0, 2)];
        return rate > 50000 ? size * 2 : size;
    }
    auto ms = [&](const char *key, double most) { return int(std::clamp(e.param(QString::fromLatin1(key), time), 0.0, most) * 0.001 * rate); };
    if (e.type == QLatin1String("compressor"))
        return ms("lookahead", 20);
    if (e.type == QLatin1String("dynamics")) {
        const int look = e.param(QStringLiteral("limOn"), time) >= 0.5 ? ms("limLookahead", 10) : 0;
        const int clip = e.param(QStringLiteral("softClip"), time) >= 0.5 ? dsp::Oversampler::latencyFor(4, dsp::Oversampler::kHighQuality) : 0;
        return (look > 0 ? look + 1 : 0) + clip;
    }
    if (e.type == QLatin1String("loudnessMaximizer")) {
        const int look = std::max(1, int(std::clamp(e.param(QStringLiteral("lookahead"), time), 0.5, 20.0) * 0.001 * rate));
        return dsp::Oversampler::latencyFor(4, dsp::Oversampler::kHighQuality) + look + 1;
    }
    if (e.type == QLatin1String("limiter")) {
        const int look = ms("lookahead", 20);
        return look > 0 ? look + 1 : 0;
    }
    if (e.type == QLatin1String("distortion")) {
        static const int factors[4] = {1, 2, 4, 8};
        const int f = factors[std::clamp(int(e.param(QStringLiteral("oversample"), time)), 0, 3)];
        return dsp::Oversampler::latencyFor(f, dsp::Oversampler::kHighQuality);
    }
    if (e.type == QLatin1String("clipper")) {
        const int f = std::clamp(int(e.param(QStringLiteral("oversample"), time)), 0, 2);
        return dsp::Oversampler::latencyFor(f == 0 ? 1 : f == 1 ? 2 : 4, dsp::Oversampler::kHighQuality);
    }
    if (e.type == QLatin1String("noiseGate"))
        return ms("attack", 100);
    if (e.type == QLatin1String("exciter"))
        return dsp::Oversampler::latencyFor(4, dsp::Oversampler::kHighQuality);
    if (e.type == QLatin1String("guitarSuite"))
        return dsp::Oversampler::latencyFor(4, dsp::Oversampler::kHighQuality);
    if (e.type == QLatin1String("multiband")) {
        const int look = int(std::clamp(e.param(QStringLiteral("lookahead"), time), 0.0, 20.0) * 0.001 * rate);
        const int limit = int(std::clamp(e.param(QStringLiteral("limitAttack"), time), 0.0, 20.0) * 0.001 * rate);
        const bool limiting = e.param(QStringLiteral("limitBypass"), time) < 0.5;
        const bool truePeak = e.param(QStringLiteral("truePeak"), time) >= 0.5;
        return look + (limiting ? (limit > 0 ? limit + 1 : 0) + (truePeak ? 8 : 0) : 0);
    }
    return 0;
}

double tailSeconds(const Effect &e, double time)
{
    if (!e.enabled)
        return 0;
    auto p = [&](const char *key, double fallback) {
        const auto it = e.params.constFind(QString::fromLatin1(key));
        return it == e.params.constEnd() ? fallback : e.param(QString::fromLatin1(key), time);
    };
    // Repeats every `delay` s at `feedback` (0..1) until 60 dB down.
    auto repeats = [](double delay, double feedback) {
        feedback = std::clamp(feedback, 0.0, 0.98);
        const double count = feedback > 0.001 ? std::log(0.001) / std::log(feedback) : 0.0;
        return delay * (1 + count);
    };
    const QString &t = e.type;
    double tail = 0;
    if (t == QLatin1String("reverb") || t == QLatin1String("springReverb") || t == QLatin1String("plateReverb")
        || t == QLatin1String("shimmerReverb"))
        tail = p("decay", 2) * 1.2 + p("preDelay", 0) / 1000;
    else if (t == QLatin1String("gatedReverb"))
        tail = 0.6;
    else if (t == QLatin1String("surroundReverb"))
        tail = p("decay", 1500) / 1000 * 1.2 + p("preDelay", 0) / 1000;
    else if (t == QLatin1String("convolutionReverb"))
        tail = 3 * p("roomSize", 100) / 100 + p("preDelay", 0) / 1000;
    else if (t == QLatin1String("audacityReverb"))
        tail = 1 + p("reverberance", 50) / 100 * 4 + p("preDelay", 0) / 1000;
    else if (t == QLatin1String("reverbLegacy"))
        tail = 3;
    else if (t == QLatin1String("delay"))
        tail = repeats(p("time", 250) / 1000, p("feedback", 30) / 100);
    else if (t == QLatin1String("stereoDelay"))
        tail = repeats(std::max(p("leftTime", 250), p("rightTime", 375)) / 1000,
                       std::max(p("feedback", 30), p("crossFeedback", 0)) / 100);
    else if (t == QLatin1String("analogDelay"))
        tail = repeats(p("delay", 300) / 1000, p("feedback", 40) / 100);
    else if (t == QLatin1String("multitapDelay")) {
        for (int i = 1; i <= 4; ++i) {
            const QByteArray d = "delay" + QByteArray::number(i), f = "feedback" + QByteArray::number(i);
            tail = std::max(tail, repeats(p(d.constData(), 0), p(f.constData(), 0) / 100));
        }
    } else if (t == QLatin1String("audioEcho"))
        tail = repeats(p("delay", 1), p("decay", 0.5));
    return std::min(tail, 15.0);
}

double transferDb(const Effect &e, double in)
{
    using namespace dsp;
    auto p = [&](const char *key) { return e.param(QString::fromLatin1(key), 0); };
    const QString &t = e.type;
    if (t == QLatin1String("compressor")) {
        const double thr = p("threshold"), ratio = std::max(1.0, p("ratio")), knee = std::max(0.0, p("knee"));
        double makeup = p("makeup");
        dsp::TransferCurve curve;
        if (parseCurve(e.strings.value(QStringLiteral("curve")).toString(), p("spline") >= 0.5, curve)) {
            if (p("autoMakeup") >= 0.5)
                makeup += std::max(0.0, -curve.outDb(0)) / 2;
            return curve.outDb(in) + makeup;
        }
        if (p("autoMakeup") >= 0.5)
            makeup += compressionDb(0, thr, ratio, knee) / 2;
        return in - compressionDb(in, thr, ratio, knee) + makeup;
    }
    if (t == QLatin1String("singleBand") || t == QLatin1String("tubeCompressor")) {
        const bool tube = t == QLatin1String("tubeCompressor");
        const double x = in + (tube ? p("input") : 0.0);
        return x - compressionDb(x, p("threshold"), std::max(1.0, p("ratio")), tube ? 6 : 0) + p("output");
    }
    if (t == QLatin1String("expander"))
        return in - expansionDb(in, p("threshold"), p("ratio"), p("knee"), p("range"));
    if (t == QLatin1String("limiter")) {
        const double ceiling = std::min(0.0, p("ceiling"));
        const double x = in + p("inputBoost");
        return x - compressionDb(x, ceiling, 100, std::clamp(p("knee"), 0.0, 10.0)) + (p("makeup") >= 0.5 ? -ceiling : 0.0);
    }
    if (t == QLatin1String("loudnessMaximizer"))
        return std::min(in - std::min(0.0, p("threshold")), std::min(0.0, p("ceiling")));
    if (t == QLatin1String("noiseGate"))
        return in < p("threshold") ? in + std::min(0.0, p("reduction")) : in;
    if (t == QLatin1String("dynamics")) {
        double v = in;
        if (p("gateOn") >= 0.5 && v < p("gateThreshold"))
            v += p("gateRange");
        if (p("expOn") >= 0.5)
            v -= expansionDb(v, p("expThreshold"), p("expRatio"), p("expKnee"), p("expRange"));
        if (p("compOn") >= 0.5) {
            const double thr = p("compThreshold"), ratio = std::max(1.0, p("compRatio"));
            v -= compressionDb(v, thr, ratio, 0);
            v += p("compAuto") >= 0.5 ? -thr * (1 - 1 / ratio) / 2 : p("compMakeup");
        }
        if (p("limOn") >= 0.5)
            v = std::min(v, p("limThreshold"));
        return v;
    }
    return std::nan("");
}

QVariantList transfer(const QString &type, const QVariantMap &values, const QVariantList &inDb)
{
    Effect e = effects::make(type);
    for (auto it = values.begin(); it != values.end(); ++it) {
        // Text values (a drawn curve) are the effect's strings.
        if (it.value().typeId() == QMetaType::QString && e.strings.contains(it.key()))
            e.strings[it.key()] = it.value().toString();
        else
            e.params[it.key()] = Param{it.value().toDouble(), {}};
    }
    QVariantList out;
    for (const QVariant &v : inDb) {
        const double db = transferDb(e, v.toDouble());
        if (std::isnan(db))
            return {};
        out.append(db);
    }
    return out;
}

QVariantList decayCurve(const QString &type, const QVariantMap &values, double seconds, int points)
{
    auto node = make(type);
    if (!node || points < 2 || !(seconds > 0))
        return {};
    Effect e = effects::make(type);
    for (auto it = values.begin(); it != values.end(); ++it)
        e.params[it.key()] = Param{it.value().toDouble(), {}};
    // Wet only where the effect has the controls for it.
    if (e.params.contains(QStringLiteral("mix")))
        e.params[QStringLiteral("mix")] = Param{100, {}};
    if (e.params.contains(QStringLiteral("dry")))
        e.params[QStringLiteral("dry")] = Param{0, {}};
    if (e.params.contains(QStringLiteral("dryGain")))
        e.params[QStringLiteral("dryGain")] = Param{-96, {}};
    e.params.remove(QStringLiteral("freeze"));
    constexpr int rate = 22050;
    const int frames = int(std::min(seconds, 12.0) * rate);
    std::vector<float> buf(size_t(frames) * 2, 0.0f);
    buf[0] = buf[1] = 1.0f;
    for (int at = 0; at < frames; at += 1024)
        node->process(e, 0, buf.data() + size_t(at) * 2, std::min(1024, frames - at), rate);
    // Schroeder: the energy still to come from each sample on.
    std::vector<double> rest(size_t(frames) + 1, 0.0);
    for (int i = frames - 1; i >= 0; --i)
        rest[size_t(i)] = rest[size_t(i) + 1] + double(buf[size_t(i) * 2]) * buf[size_t(i) * 2] + double(buf[size_t(i) * 2 + 1]) * buf[size_t(i) * 2 + 1];
    const double top = std::max(1e-20, rest[0]);
    QVariantList out;
    for (int p = 0; p < points; ++p) {
        const size_t i = std::min(size_t(frames), size_t(double(p) / (points - 1) * frames));
        out.append(std::max(-90.0, 10 * std::log10(std::max(1e-20, rest[i]) / top)));
    }
    return out;
}

QVariantList waveshape(const QString &type, const QVariantMap &values, const QVariantList &x)
{
    if (type != QLatin1String("distortion"))
        return {};
    Effect e = effects::make(type);
    for (auto it = values.begin(); it != values.end(); ++it)
        e.params[it.key()] = Param{it.value().toDouble(), {}};
    QVariantList out;
    for (const QVariant &v : x)
        out.append(distortionShape(e, v.toDouble()));
    return out;
}

QVariantList response(const QString &type, const QVariantMap &values, const QVariantList &hz)
{
    Effect e = effects::make(type);
    for (auto it = values.begin(); it != values.end(); ++it)
        e.params[it.key()] = Param{it.value().toDouble(), {}};
    QVariantList out;
    for (const QVariant &f : hz) {
        const double db = eqResponseDb(e, f.toDouble(), TimelineState::defaultSampleRate);
        if (std::isnan(db))
            return {};
        out.append(db);
    }
    return out;
}

}

LoudnessBoard &LoudnessBoard::instance()
{
    static LoudnessBoard board;
    return board;
}

void LoudnessBoard::publish(const QString &key, const dsp::LoudnessMeter &meter)
{
    // The mixing thread never waits on the UI: a busy board skips a block.
    if (key.isEmpty() || !m_mutex.tryLock())
        return;
    Reading &r = m_readings[key];
    r.momentary = meter.momentary();
    r.shortTerm = meter.shortTerm();
    r.integrated = meter.integrated();
    r.range = meter.range();
    r.truePeak = meter.truePeakDb();
    r.maxMomentary = meter.maxMomentary();
    r.maxShortTerm = meter.maxShortTerm();
    r.seconds = meter.seconds();
    m_mutex.unlock();
}

bool LoudnessBoard::takeReset(const QString &key)
{
    if (key.isEmpty() || !m_mutex.tryLock())
        return false;
    bool asked = false;
    const auto it = m_readings.find(key);
    if (it != m_readings.end() && it->resetAsked) {
        it->resetAsked = false;
        asked = true;
    }
    m_mutex.unlock();
    return asked;
}

QVariantMap LoudnessBoard::reading(const QString &key) const
{
    QMutexLocker lock(&m_mutex);
    const auto it = m_readings.find(key);
    if (it == m_readings.end())
        return {};
    return {{"momentary", it->momentary}, {"shortTerm", it->shortTerm}, {"integrated", it->integrated},
            {"range", it->range}, {"truePeak", it->truePeak}, {"maxMomentary", it->maxMomentary},
            {"maxShortTerm", it->maxShortTerm}, {"seconds", it->seconds}};
}

void LoudnessBoard::askReset(const QString &key)
{
    QMutexLocker lock(&m_mutex);
    Reading &r = m_readings[key];
    r = Reading{};
    r.resetAsked = true;
}

// AudioTap's doors to the rack, for the editors.
QVariantMap AudioTap::loudness(const QString &key) const { return LoudnessBoard::instance().reading(key); }
void AudioTap::resetLoudness(const QString &key) { LoudnessBoard::instance().askReset(key); }
QVariantList AudioTap::response(const QString &type, const QVariantMap &values, const QVariantList &hz) const
{
    return audiorack::response(type, values, hz);
}
QVariantList AudioTap::transfer(const QString &type, const QVariantMap &values, const QVariantList &inDb) const
{
    return audiorack::transfer(type, values, inDb);
}
QVariantList AudioTap::waveshape(const QString &type, const QVariantMap &values, const QVariantList &x) const
{
    return audiorack::waveshape(type, values, x);
}
QVariantList AudioTap::decayCurve(const QString &type, const QVariantMap &values, double seconds, int points) const
{
    return audiorack::decayCurve(type, values, seconds, points);
}
QVariantList AudioTap::noiseProfileCurve(const QString &profile, int points) const
{
    constexpr int rate = 48000;
    const int size = noiseprofile::sizeFor(rate);
    const std::vector<float> bins = noiseprofile::decode(profile, size, rate);
    if (bins.empty() || points < 2)
        return {};
    QVariantList out;
    for (int p = 0; p < points; ++p) {
        const double hz = 20.0 * std::pow(1000.0, double(p) / (points - 1));
        const size_t bin = std::min(bins.size() - 1, size_t(std::lround(hz * size / rate)));
        out.append(std::max(-120.0, 10 * std::log10(std::max(1e-14, double(bins[bin])))));
    }
    return out;
}
