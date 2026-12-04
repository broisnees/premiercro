#pragma once

#include "effects.h"

#include <QString>

struct Clip;
struct TimelineState;

// Property modifiers: what After Effects layers over a property's keyframes.
// Loop keyframes (cycle, ping-pong, continue) and wiggle without code, and
// JavaScript expressions run by QJSEngine. They live in the effect's strings
// under keys starting with '@', so they save, copy and undo with the effect
// and older projects (with none) render as before:
//   "@loop.KEY"    "cycle", "pingpong" or "continue"
//   "@wiggle.KEY"  "frequency;amount" (per second; in the value's units)
//   "@expr.KEY"    JavaScript, its last statement's value is the result
//   "@fps"         the sequence rate, to turn key time into seconds
// Effect::param() applies them, so every renderer and tool sees the result.
namespace expressions {

// Expression Controls (Slider, Angle, Checkbox, Point): effects that draw
// nothing and hold values for expressions to read, for the catalog.
QVector<EffectDef> controlDefinitions();
bool isControl(const QString &type);

QString loopKey(const QString &param);
QString wiggleKey(const QString &param);
QString expressionKey(const QString &param);
inline QString fpsKey() { return QStringLiteral("@fps"); }

// True when `effect` carries any modifier (a cheap look at its strings).
bool any(const QVariantMap &strings);
// The value of `key` at `time` with its modifiers; `param` is the stored
// one (null when only the default is there), `base` its plain value.
double apply(const Effect &effect, const QString &key, const Param *param, double base, double time);

// Loop: where key time `time` falls once keyframes repeat past the last
// key and before the first. `mode` 0 off, 1 cycle, 2 ping-pong, 3 continue.
int loopMode(const QString &name);
// `side` 1 loops only past the last key, -1 only before the first, 0 both.
double loopedValue(const Param &param, double time, int mode, int side = 0);

// Smooth noise in -1..1 for wiggle, the same for the same inputs.
double noise(double x, quint32 seed);

// Sequence and clip the expressions on this thread see as thisComp and
// thisLayer while a Scope lives (the compositor sets one per clip).
class Scope {
public:
    Scope(const TimelineState *state, const Clip *clip);
    ~Scope();
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

private:
    const TimelineState *m_state;
    const Clip *m_clip;
};

// Runs `source` as the expression on a property: `value` is its value
// before the expression, `time` key time. Returns the result, or `value`
// with `error` set ("Line 2: ReferenceError: foo is not defined") when it
// fails or doesn't give a number.
double evaluate(const QString &source, double value, double time, double fps, quint32 seed, QString *error = nullptr);

// The error `key`'s expression gives at `time` with `clip` as thisLayer,
// or empty when it runs.
QString check(const TimelineState &state, const Clip &clip, const Effect &effect, const QString &key, double time);

}
