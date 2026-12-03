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
    return type == QLatin1String("surroundReverb") || type == QLatin1String("binauralizer") || type == QLatin1String("pannerAmbisonics");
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
    if (const int restore = restoreLatency(e, time, rate))
        return restore;
    if (const int creative = creativeLatency(e, time, rate))
        return creative;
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
        return look > 0 ? look + 1 : 0;
    }
    if (e.type == QLatin1String("limiter")) {
        const int look = ms("lookahead", 20);
        return look > 0 ? look + 1 : 0;
    }
    if (e.type == QLatin1String("distortion")) {
        const int f = std::clamp(int(e.param(QStringLiteral("oversample"), time)), 0, 2);
        return f == 0 ? 0 : (16 * (f == 1 ? 2 : 4) - 1) / (f == 1 ? 2 : 4);
    }
    if (e.type == QLatin1String("clipper")) {
        const int f = std::clamp(int(e.param(QStringLiteral("oversample"), time)), 0, 2);
        return f == 0 ? 0 : (16 * (f == 1 ? 2 : 4) - 1) / (f == 1 ? 2 : 4);
    }
    if (e.type == QLatin1String("noiseGate"))
        return ms("attack", 100);
    if (e.type == QLatin1String("multiband")) {
        const int look = int(std::clamp(e.param(QStringLiteral("lookahead"), time), 0.0, 20.0) * 0.001 * rate);
        const int limit = int(std::clamp(e.param(QStringLiteral("limitAttack"), time), 0.0, 20.0) * 0.001 * rate);
        const bool limiting = e.param(QStringLiteral("limitBypass"), time) < 0.5;
        const bool truePeak = e.param(QStringLiteral("truePeak"), time) >= 0.5;
        return look + (limiting ? (limit > 0 ? limit + 1 : 0) + (truePeak ? 8 : 0) : 0);
    }
    return 0;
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
