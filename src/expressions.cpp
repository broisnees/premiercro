#include "expressions.h"

#include "expressions_bridge.h"
#include "timelinestate.h"

#include <QCoreApplication>
#include <QHash>
#include <QJSEngine>
#include <QJSValue>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace expressions {

namespace {

// What the expression being run on this thread works on, for the bridge.
struct Context {
    const TimelineState *state = nullptr;
    const Clip *clip = nullptr;
    const Param *param = nullptr; // the property's own keyframes
    double fps = 30;
    double value = 0;
    int depth = 0; // properties linking to properties, stopped at a cycle
};
thread_local Context t_context;

constexpr int kMaxDepth = 8;
constexpr int kTimeLimitMs = 400;

double clipSeconds(const Clip *clip, double time, double fps)
{
    // Sequence time when the clip is known, so links across clips agree.
    return (clip ? clip->frameAt(time) : time) / std::max(1e-6, fps);
}

double clipTime(const Clip *clip, double seconds, double fps)
{
    return clip ? clip->sourceAt(seconds * fps) : seconds * fps;
}

// An expression that never ends (a `while (true)`) would hang the render
// thread; a watchdog interrupts any engine running one longer than the
// limit.
class Watchdog {
public:
    static Watchdog &instance()
    {
        static Watchdog *dog = new Watchdog; // lives as long as the process
        return *dog;
    }
    struct Entry {
        QJSEngine *engine = nullptr;
        std::atomic<qint64> since{0}; // ms on the steady clock, 0 idle
    };
    Entry *add(QJSEngine *engine)
    {
        std::lock_guard lock(m_mutex);
        m_entries.push_back(std::make_unique<Entry>());
        m_entries.back()->engine = engine;
        if (!m_thread.joinable())
            m_thread = std::thread([this] { run(); });
        return m_entries.back().get();
    }
    void remove(Entry *entry)
    {
        std::lock_guard lock(m_mutex);
        std::erase_if(m_entries, [entry](const std::unique_ptr<Entry> &e) { return e.get() == entry; });
    }
    static qint64 now()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

private:
    void run()
    {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            std::lock_guard lock(m_mutex);
            const qint64 t = now();
            for (const auto &e : m_entries) {
                const qint64 since = e->since.load();
                if (since > 0 && t - since > kTimeLimitMs)
                    e->engine->setInterrupted(true);
            }
        }
    }
    std::mutex m_mutex;
    std::vector<std::unique_ptr<Entry>> m_entries;
    std::thread m_thread;
};

const char *kPrelude = R"JS(
function __layer(id) {
    return {
        name: __a1.layerName(id),
        effect: function (n) {
            var fx = function (k) { return __a1.param(id, String(n), k === undefined ? '' : String(k), time) };
            fx.param = fx;
            return fx;
        },
        param: function (path) {
            var s = String(path).split('.');
            return __a1.param(id, s[0], s.length > 1 ? s[1] : '', time);
        }
    };
}
var thisLayer = __layer(-1);
var thisComp = { layer: function (name) { return __layer(__a1.layerId(String(name))) } };
function effect(n) { return thisLayer.effect(n) }
function wiggle(freq, amp) { return value + __a1.noise(time * freq, __seed) * amp }
function loopOut(type) { return __a1.loop(type === undefined ? 'cycle' : String(type), 1) }
function loopIn(type) { return __a1.loop(type === undefined ? 'cycle' : String(type), -1) }
function valueAtTime(t) { return __a1.valueAtTime(t) }
function clamp(v, a, b) { return Math.min(Math.max(v, Math.min(a, b)), Math.max(a, b)) }
function __map(t, t1, t2, v1, v2, curve) {
    if (v1 === undefined) { v1 = t1; v2 = t2; t1 = 0; t2 = 1 }
    var u = t2 === t1 ? (t >= t2 ? 1 : 0) : clamp((t - t1) / (t2 - t1), 0, 1);
    return v1 + (v2 - v1) * curve(u);
}
function linear(t, t1, t2, v1, v2) { return __map(t, t1, t2, v1, v2, function (u) { return u }) }
function ease(t, t1, t2, v1, v2) { return __map(t, t1, t2, v1, v2, function (u) { return u * u * (3 - 2 * u) }) }
function easeIn(t, t1, t2, v1, v2) { return __map(t, t1, t2, v1, v2, function (u) { return u * u }) }
function easeOut(t, t1, t2, v1, v2) { return __map(t, t1, t2, v1, v2, function (u) { return 1 - (1 - u) * (1 - u) }) }
function degreesToRadians(d) { return d * Math.PI / 180 }
function radiansToDegrees(r) { return r * 180 / Math.PI }
)JS";

struct Engine {
    std::unique_ptr<QJSEngine> js;
    Bridge *bridge = nullptr;
    Watchdog::Entry *watch = nullptr;
    Engine()
    {
        js = std::make_unique<QJSEngine>();
        bridge = new Bridge(js.get());
        js->globalObject().setProperty("__a1", js->newQObject(bridge));
        js->evaluate(QString::fromUtf8(kPrelude), "prelude");
        watch = Watchdog::instance().add(js.get());
    }
    ~Engine() { Watchdog::instance().remove(watch); }
};

Engine &engine()
{
    thread_local Engine e;
    return e;
}

const Effect *findEffect(const Clip &clip, const QString &name)
{
    for (const Effect &e : clip.effects)
        if (e.type.compare(name, Qt::CaseInsensitive) == 0)
            return &e;
    for (const Effect &e : clip.effects)
        if (const EffectDef *def = effects::find(e.type); def && def->name.compare(name, Qt::CaseInsensitive) == 0)
            return &e;
    // Premiere calls Motion's properties Transform in places.
    if (name.compare("Transform", Qt::CaseInsensitive) == 0)
        return clip.effect("motion");
    return nullptr;
}

QString paramKey(const Effect &effect, const QString &key)
{
    const EffectDef *def = effects::find(effect.type);
    if (!def || def->params.isEmpty())
        return key;
    if (key.isEmpty())
        return def->params.first().key;
    bool number = false;
    const int index = key.toInt(&number);
    if (number)
        return index >= 1 && index <= def->params.size() ? def->params[index - 1].key : QString();
    for (const ParamDef &p : def->params)
        if (p.key == key)
            return p.key;
    for (const ParamDef &p : def->params)
        if (p.label.compare(key, Qt::CaseInsensitive) == 0)
            return p.key;
    return {};
}

}

// ---- Bridge -------------------------------------------------------------------

double Bridge::param(int clipId, const QString &effectName, const QString &key, double seconds) const
{
    const Context &c = t_context;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const Clip *clip = clipId < 0 ? c.clip : (c.state ? c.state->find(clipId) : nullptr);
    if (!clip || c.depth >= kMaxDepth)
        return nan;
    const Effect *effect = findEffect(*clip, effectName);
    if (!effect)
        return nan;
    const QString k = paramKey(*effect, key);
    if (k.isEmpty())
        return nan;
    // The linked property runs its own modifiers with its clip as thisLayer.
    Context saved = c;
    t_context.clip = clip;
    t_context.depth = c.depth + 1;
    const double v = effect->param(k, clipTime(clip, seconds, saved.fps));
    t_context = saved;
    return v;
}

int Bridge::layerId(const QString &name) const
{
    const Context &c = t_context;
    if (!c.state)
        return 0;
    // The first video clip of that name.
    for (const Clip &clip : c.state->clips)
        if (clip.video && clip.name == name)
            return clip.id;
    return 0;
}

QString Bridge::layerName(int clipId) const
{
    const Context &c = t_context;
    const Clip *clip = clipId < 0 ? c.clip : (c.state ? c.state->find(clipId) : nullptr);
    return clip ? clip->name : QString();
}

double Bridge::loop(const QString &type, int side) const
{
    const Context &c = t_context;
    const double time = clipTime(c.clip, engine().js->globalObject().property("time").toNumber(), c.fps);
    if (!c.param || c.param->keys.size() < 2)
        return c.param ? c.param->at(time) : c.value;
    return loopedValue(*c.param, time, std::max(1, loopMode(type)), side);
}

double Bridge::valueAtTime(double seconds) const
{
    const Context &c = t_context;
    return c.param ? c.param->at(clipTime(c.clip, seconds, c.fps)) : c.value;
}

double Bridge::noise(double x, double seed) const { return expressions::noise(x, quint32(seed)); }

// ---- Expression Controls ------------------------------------------------------

QVector<EffectDef> controlDefinitions()
{
    auto tr = [](const char *text) { return QCoreApplication::translate("Effects", text); };
    const QString category = QStringLiteral("Video Effects/Expression Controls");
    QVector<EffectDef> d;
    auto add = [&](const QString &type, const QString &name, const QVector<ParamDef> &params) {
        EffectDef def;
        def.type = type;
        def.name = name;
        def.category = category;
        def.params = params;
        d.append(def);
    };
    add("sliderControl", tr("Slider Control"), {{"slider", tr("Slider"), 0, -1e6, 1e6, 0.1, 2, ""}});
    add("angleControl", tr("Angle Control"), {{"angle", tr("Angle"), 0, -36000, 36000, 1, 1, "°"}});
    add("checkboxControl", tr("Checkbox Control"), {{"checkbox", tr("Checkbox"), 0, 0, 1, 1, 0, "", {}, false}});
    add("pointControl", tr("Point Control"), {{"x", tr("Point X"), 0, -20000, 20000, 1, 1, ""}, {"y", tr("Point Y"), 0, -20000, 20000, 1, 1, ""}});
    return d;
}

bool isControl(const QString &type)
{
    return type == "sliderControl" || type == "angleControl" || type == "checkboxControl" || type == "pointControl";
}

// ---- Modifiers ----------------------------------------------------------------

QString loopKey(const QString &param) { return "@loop." + param; }
QString wiggleKey(const QString &param) { return "@wiggle." + param; }
QString expressionKey(const QString &param) { return "@expr." + param; }

bool any(const QVariantMap &strings)
{
    const auto it = strings.lowerBound(QStringLiteral("@"));
    return it != strings.end() && it.key().startsWith('@');
}

int loopMode(const QString &name)
{
    if (name == "cycle")
        return 1;
    if (name == "pingpong")
        return 2;
    if (name == "continue")
        return 3;
    return 0;
}

double loopedValue(const Param &param, double time, int mode, int side)
{
    if (mode <= 0 || param.keys.size() < 2)
        return param.at(time);
    const double first = param.keys.first().time, last = param.keys.last().time, span = last - first;
    const bool after = time > last && side >= 0, before = time < first && side <= 0;
    if (span <= 0 || (!after && !before))
        return param.at(time);
    if (mode == 3) {
        // Continue: on at the speed it had at the end (or the start).
        const double h = std::min(0.5, span / 2);
        if (after)
            return param.at(last) + (param.at(last) - param.at(last - h)) / h * (time - last);
        return param.at(first) - (param.at(first + h) - param.at(first)) / h * (first - time);
    }
    const double into = time - first;
    const double cycles = std::floor(into / span);
    double r = into - cycles * span;
    if (mode == 2 && std::fmod(std::abs(cycles), 2.0) == 1.0)
        r = span - r;
    return param.at(first + r);
}

double noise(double x, quint32 seed)
{
    auto lattice = [seed](qint64 i) {
        quint32 h = quint32(i) * 374761393u + seed * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        h ^= h >> 16;
        return double(h) / 4294967295.0 * 2 - 1;
    };
    auto octave = [&](double v) {
        const double f = std::floor(v), t = v - f, u = t * t * (3 - 2 * t);
        const qint64 i = qint64(f);
        return lattice(i) + (lattice(i + 1) - lattice(i)) * u;
    };
    return std::clamp(octave(x) * 0.7 + octave(x * 2.03 + 17.1) * 0.3, -1.0, 1.0);
}

Scope::Scope(const TimelineState *state, const Clip *clip)
    : m_state(t_context.state), m_clip(t_context.clip)
{
    t_context.state = state;
    t_context.clip = clip;
}

Scope::~Scope()
{
    t_context.state = m_state;
    t_context.clip = m_clip;
}

double evaluate(const QString &source, double value, double time, double fps, quint32 seed, QString *error)
{
    Engine &e = engine();
    QJSValue global = e.js->globalObject();
    const double seconds = clipSeconds(t_context.clip, time, fps);
    global.setProperty("value", value);
    global.setProperty("time", seconds);
    global.setProperty("frame", std::round(seconds * fps));
    global.setProperty("fps", fps);
    global.setProperty("__seed", double(seed));
    e.watch->since = Watchdog::now();
    const QJSValue result = e.js->evaluate(source, "expression", 1);
    e.watch->since = 0;
    const bool interrupted = e.js->isInterrupted();
    if (interrupted)
        e.js->setInterrupted(false);
    QString problem;
    if (interrupted) {
        problem = QObject::tr("The expression took too long and was stopped");
    } else if (result.isError()) {
        problem = QObject::tr("Line %1: %2").arg(result.property("lineNumber").toInt()).arg(result.toString());
    } else if (result.isBool()) {
        return result.toBool() ? 1 : 0;
    } else if (result.isArray()) {
        // A point gives its first value, as a one-value property takes it.
        const double v = result.property(0).toNumber();
        if (std::isfinite(v))
            return v;
        problem = QObject::tr("The expression's result isn't a number");
    } else {
        const double v = result.toNumber();
        if (std::isfinite(v))
            return v;
        problem = result.isUndefined() ? QObject::tr("The expression gives no value")
                                       : QObject::tr("The expression's result isn't a number");
    }
    if (error)
        *error = problem;
    return value;
}

double apply(const Effect &effect, const QString &key, const Param *param, double base, double time)
{
    const QVariantMap &strings = effect.strings;
    double fps = strings.value(fpsKey()).toDouble();
    if (!(fps > 0))
        fps = 30;
    double v = base;
    if (param) {
        if (const int mode = loopMode(strings.value(loopKey(key)).toString()))
            v = loopedValue(*param, time, mode);
    }
    const quint32 seed = qHash(effect.type + '.' + key);
    if (const QString wiggle = strings.value(wiggleKey(key)).toString(); !wiggle.isEmpty()) {
        const QStringList parts = wiggle.split(';');
        const double frequency = parts.value(0).toDouble(), amount = parts.value(1).toDouble();
        if (frequency > 0 && amount != 0)
            v += amount * noise(clipSeconds(t_context.clip, time, fps) * frequency, seed);
    }
    if (const QString source = strings.value(expressionKey(key)).toString(); !source.trimmed().isEmpty()) {
        if (t_context.depth >= kMaxDepth)
            return v;
        Context saved = t_context;
        t_context.param = param;
        t_context.fps = fps;
        t_context.value = v;
        ++t_context.depth;
        v = evaluate(source, v, time, fps, seed);
        t_context = saved;
    }
    return v;
}

QString check(const TimelineState &state, const Clip &clip, const Effect &effect, const QString &key, double time)
{
    const QString source = effect.strings.value(expressionKey(key)).toString();
    if (source.trimmed().isEmpty())
        return {};
    Scope scope(&state, &clip);
    double fps = effect.strings.value(fpsKey()).toDouble();
    if (!(fps > 0))
        fps = state.fps();
    const auto it = effect.params.find(key);
    const Param *param = it != effect.params.end() ? &*it : nullptr;
    double base = param ? param->at(time) : 0;
    if (!param)
        if (const EffectDef *def = effects::find(effect.type))
            for (const ParamDef &p : def->params)
                if (p.key == key)
                    base = p.defaultValue;
    Context saved = t_context;
    t_context.param = param;
    t_context.fps = fps;
    t_context.value = base;
    ++t_context.depth;
    QString error;
    evaluate(source, base, time, fps, qHash(effect.type + '.' + key), &error);
    t_context = saved;
    return error;
}

}
