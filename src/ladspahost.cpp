#include "ladspahost.h"

#include "audiorack.h"
#include "effects.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QLibrary>
#include <QMutex>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <vector>

// The LADSPA 1.1 ABI (ladspa.h, by Richard Furse and others), written out
// here so building needs no header from the system: it hasn't changed since 2002.
namespace {
using Data = float;
using Handle = void *;
enum PortFlag { PortInput = 0x1, PortOutput = 0x2, PortControl = 0x4, PortAudio = 0x8 };
enum HintFlag {
    BoundedBelow = 0x1, BoundedAbove = 0x2, Toggled = 0x4, SampleRate = 0x8, Logarithmic = 0x10, Integer = 0x20,
    DefaultMask = 0x3C0, DefaultMinimum = 0x40, DefaultLow = 0x80, DefaultMiddle = 0xC0, DefaultHigh = 0x100,
    DefaultMaximum = 0x140, Default0 = 0x200, Default1 = 0x240, Default100 = 0x280, Default440 = 0x2C0
};
struct RangeHint {
    int hints;
    Data lower;
    Data upper;
};
struct Descriptor {
    unsigned long uniqueId;
    const char *label;
    int properties;
    const char *name;
    const char *maker;
    const char *copyright;
    unsigned long portCount;
    const int *portDescriptors;
    const char *const *portNames;
    const RangeHint *portRangeHints;
    void *implementationData;
    Handle (*instantiate)(const Descriptor *, unsigned long sampleRate);
    void (*connectPort)(Handle, unsigned long port, Data *location);
    void (*activate)(Handle);
    void (*run)(Handle, unsigned long sampleCount);
    void (*runAdding)(Handle, unsigned long sampleCount);
    void (*setRunAddingGain)(Handle, Data gain);
    void (*deactivate)(Handle);
    void (*cleanup)(Handle);
};
using DescriptorFunction = const Descriptor *(*)(unsigned long index);

struct Loaded {
    ladspa::Plugin info;
    const Descriptor *descriptor = nullptr;
};

QMutex &mutex()
{
    static QMutex m;
    return m;
}
// Libraries stay loaded for the life of the program: nodes hold pointers into them.
QHash<QString, QLibrary *> &libraries()
{
    static QHash<QString, QLibrary *> map;
    return map;
}
QHash<unsigned long, Loaded> &plugins()
{
    static QHash<unsigned long, Loaded> map;
    return map;
}

QLibrary *open(const QString &file)
{
    if (QLibrary *library = libraries().value(file))
        return library;
    auto *library = new QLibrary(file);
    if (!library->load()) {
        delete library;
        return nullptr;
    }
    libraries().insert(file, library);
    return library;
}

// The value a port starts at, from its hints, for `rate`.
double defaultFor(const RangeHint &hint, double rate)
{
    const double scale = (hint.hints & SampleRate) ? rate : 1.0;
    const double lo = hint.lower * scale, hi = hint.upper * scale;
    const bool logarithmic = (hint.hints & Logarithmic) && lo > 0 && hi > 0;
    const auto between = [&](double t) { return logarithmic ? std::exp(std::log(lo) * (1 - t) + std::log(hi) * t) : lo + (hi - lo) * t; };
    switch (hint.hints & DefaultMask) {
    case DefaultMinimum: return lo;
    case DefaultLow: return between(0.25);
    case DefaultMiddle: return between(0.5);
    case DefaultHigh: return between(0.75);
    case DefaultMaximum: return hi;
    case Default0: return 0;
    case Default1: return 1;
    case Default100: return 100;
    case Default440: return 440;
    default:
        if ((hint.hints & BoundedBelow) && (hint.hints & BoundedAbove))
            return lo <= 0 && hi >= 0 ? 0 : lo;
        return (hint.hints & BoundedBelow) ? lo : (hint.hints & BoundedAbove) ? std::min(0.0, hi) : 0;
    }
}

QString clean(const char *text, const QString &fallback)
{
    const QString s = text ? QString::fromUtf8(text).trimmed() : QString();
    return s.isEmpty() ? fallback : s;
}

// Runs one plug-in on the stereo buffer: one instance for a stereo plug-in,
// one per channel for a mono one. Control values come from the effect's
// parameters on every block, so keyframes and the mixer's knobs work.
class LadspaNode : public AudioNode {
public:
    explicit LadspaNode(const Descriptor *descriptor) : m_d(descriptor)
    {
        for (unsigned long p = 0; p < m_d->portCount; ++p) {
            const int flags = m_d->portDescriptors[p];
            if (flags & PortAudio)
                (flags & PortInput ? m_inPorts : m_outPorts).push_back(p);
        }
        m_controls.assign(m_d->portCount, 0.0f);
    }
    ~LadspaNode() override { release(); }

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate)
            setup(rate);
        if (m_instances.empty())
            return;
        for (unsigned long p = 0; p < m_d->portCount; ++p)
            if ((m_d->portDescriptors[p] & PortControl) && (m_d->portDescriptors[p] & PortInput))
                m_controls[p] = float(e.param(QStringLiteral("p%1").arg(p), time));
        const bool stereo = m_inPorts.size() >= 2;
        for (int done = 0; done < frames;) {
            const int n = std::min(frames - done, kBlock);
            for (int i = 0; i < n; ++i) {
                m_in[0][i] = samples[(done + i) * 2];
                m_in[1][i] = samples[(done + i) * 2 + 1];
            }
            if (stereo) {
                m_d->run(m_instances[0], n);
            } else {
                m_d->run(m_instances[0], n);
                m_d->run(m_instances[1], n);
            }
            const bool stereoOut = m_outPorts.size() >= 2;
            for (int i = 0; i < n; ++i) {
                samples[(done + i) * 2] = m_out[0][i];
                // A stereo-in, mono-out plug-in feeds both sides.
                samples[(done + i) * 2 + 1] = stereo && !stereoOut ? m_out[0][i] : m_out[1][i];
            }
            done += n;
        }
    }
    void reset() override { setup(m_rate); }

private:
    static constexpr int kBlock = 1024;
    void release()
    {
        for (Handle h : m_instances) {
            if (m_d->deactivate)
                m_d->deactivate(h);
            m_d->cleanup(h);
        }
        m_instances.clear();
    }
    void setup(int rate)
    {
        release();
        m_rate = rate;
        if (rate <= 0 || m_inPorts.empty() || m_outPorts.empty())
            return;
        for (auto &b : m_in)
            b.assign(kBlock, 0.0f);
        for (auto &b : m_out)
            b.assign(kBlock, 0.0f);
        m_scratch.assign(kBlock, 0.0f);
        const bool stereo = m_inPorts.size() >= 2;
        for (int channel = 0; channel < (stereo ? 1 : 2); ++channel) {
            Handle h = m_d->instantiate(m_d, unsigned(rate));
            if (!h) {
                release();
                return;
            }
            for (unsigned long p = 0; p < m_d->portCount; ++p) {
                const int flags = m_d->portDescriptors[p];
                if (flags & PortControl) {
                    m_controls[p] = float(defaultFor(m_d->portRangeHints[p], rate));
                    m_d->connectPort(h, p, &m_controls[p]);
                }
            }
            if (stereo) {
                m_d->connectPort(h, m_inPorts[0], m_in[0].data());
                m_d->connectPort(h, m_inPorts[1], m_in[1].data());
                m_d->connectPort(h, m_outPorts[0], m_out[0].data());
                if (m_outPorts.size() >= 2)
                    m_d->connectPort(h, m_outPorts[1], m_out[1].data());
            } else {
                m_d->connectPort(h, m_inPorts[0], m_in[channel].data());
                m_d->connectPort(h, m_outPorts[0], m_out[channel].data());
                // Extra outputs of a mono plug-in go nowhere useful: give them scratch.
                for (size_t o = 1; o < m_outPorts.size(); ++o)
                    m_d->connectPort(h, m_outPorts[o], m_scratch.data());
            }
            if (m_d->activate)
                m_d->activate(h);
            m_instances.push_back(h);
        }
    }

    const Descriptor *m_d;
    std::vector<unsigned long> m_inPorts, m_outPorts;
    std::vector<float> m_controls; // one per port; audio ports' entries unused
    std::vector<float> m_in[2], m_out[2], m_scratch = std::vector<float>(kBlock);
    std::vector<Handle> m_instances;
    int m_rate = 0;
};

}

namespace ladspa {

QStringList folders(const QStringList &extra)
{
    QStringList list = extra;
    for (const QString &dir : qEnvironmentVariable("LADSPA_PATH").split(':', Qt::SkipEmptyParts))
        list.append(dir);
    list += {QDir::homePath() + "/.ladspa", "/usr/local/lib/ladspa", "/usr/lib/ladspa", "/usr/lib64/ladspa",
             "/usr/lib/x86_64-linux-gnu/ladspa", "/usr/lib/aarch64-linux-gnu/ladspa"};
    QStringList unique;
    for (const QString &dir : std::as_const(list)) {
        const QString canonical = QFileInfo(dir).canonicalFilePath();
        if (!canonical.isEmpty() && !unique.contains(canonical))
            unique.append(canonical);
    }
    return unique;
}

QVector<EffectDef> scan(const QStringList &dirs, QVector<Plugin> *found)
{
    QMutexLocker lock(&mutex());
    QVector<EffectDef> defs;
    QSet<unsigned long> seen;
    for (const QString &dir : dirs) {
        const QFileInfoList files = QDir(dir).entryInfoList({"*.so", "*.dll", "*.dylib"}, QDir::Files, QDir::Name);
        for (const QFileInfo &file : files) {
            QLibrary *library = open(file.absoluteFilePath());
            if (!library)
                continue;
            const auto function = reinterpret_cast<DescriptorFunction>(library->resolve("ladspa_descriptor"));
            if (!function)
                continue;
            for (unsigned long index = 0; index < 4096; ++index) {
                const Descriptor *d = function(index);
                if (!d)
                    break;
                if (!d->instantiate || !d->connectPort || !d->run || !d->cleanup || seen.contains(d->uniqueId))
                    continue;
                Plugin info;
                info.file = file.absoluteFilePath();
                info.id = d->uniqueId;
                info.label = clean(d->label, QString::number(d->uniqueId));
                info.name = clean(d->name, info.label);
                info.maker = clean(d->maker, QObject::tr("Unknown"));
                EffectDef def;
                def.type = QStringLiteral("ladspa:%1").arg(d->uniqueId);
                def.name = info.name;
                // "Maker <email>" folders by maker name only.
                QString maker = info.maker;
                maker = maker.section('<', 0, 0).section('(', 0, 0).trimmed();
                maker.replace('/', '-');
                def.category = QStringLiteral("Audio Effects/Plugins/LADSPA/%1").arg(maker.isEmpty() ? QObject::tr("Unknown") : maker);
                def.video = false;
                for (unsigned long p = 0; p < d->portCount; ++p) {
                    const int flags = d->portDescriptors[p];
                    if (flags & PortAudio) {
                        (flags & PortInput ? info.audioIn : info.audioOut)++;
                        continue;
                    }
                    if (!(flags & PortControl) || !(flags & PortInput))
                        continue; // control outputs are readings, not settings
                    const RangeHint &hint = d->portRangeHints[p];
                    const double rate = 48000;
                    const double scale = (hint.hints & SampleRate) ? rate : 1.0;
                    ParamDef param;
                    param.key = QStringLiteral("p%1").arg(p);
                    param.label = clean(d->portNames ? d->portNames[p] : nullptr, QStringLiteral("Control %1").arg(p));
                    param.defaultValue = defaultFor(hint, rate);
                    if (hint.hints & Toggled) {
                        param.min = 0;
                        param.max = 1;
                        param.step = 1;
                        param.decimals = 0;
                        param.animatable = false;
                    } else {
                        param.min = (hint.hints & BoundedBelow) ? hint.lower * scale : std::min(-1000.0, param.defaultValue);
                        param.max = (hint.hints & BoundedAbove) ? hint.upper * scale : std::max(1000.0, param.defaultValue);
                        if (param.max <= param.min)
                            param.max = param.min + 1;
                        const bool integer = hint.hints & Integer;
                        param.decimals = integer ? 0 : (param.max - param.min) > 100 ? 1 : 2;
                        param.step = integer ? 1 : (param.max - param.min) / 200;
                    }
                    def.params.append(param);
                }
                // One or two audio inputs and outputs; generators and
                // multichannel plug-ins have no place on a stereo clip.
                if (info.audioIn < 1 || info.audioIn > 2 || info.audioOut < 1 || info.audioOut > 2)
                    continue;
                seen.insert(d->uniqueId);
                plugins().insert(d->uniqueId, Loaded{info, d});
                if (found)
                    found->append(info);
                defs.append(def);
            }
        }
    }
    return defs;
}

bool isPlugin(const QString &type)
{
    return type.startsWith(QLatin1String("ladspa:"));
}

std::unique_ptr<AudioNode> makeNode(const QString &type)
{
    if (!isPlugin(type))
        return nullptr;
    bool ok = false;
    const unsigned long id = type.mid(7).toULong(&ok);
    QMutexLocker lock(&mutex());
    const auto it = plugins().constFind(id);
    if (!ok || it == plugins().cend())
        return nullptr;
    return std::make_unique<LadspaNode>(it->descriptor);
}

QVector<Plugin> known()
{
    QMutexLocker lock(&mutex());
    QVector<Plugin> list;
    for (const Loaded &l : plugins())
        list.append(l.info);
    std::sort(list.begin(), list.end(), [](const Plugin &a, const Plugin &b) { return QString::localeAwareCompare(a.name, b.name) < 0; });
    return list;
}

}
