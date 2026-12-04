#pragma once

#include "effects.h"

#include <QString>
#include <QStringList>

// The curve library: easing presets applied to the stretch between two
// keyframes in one click. Smooth ones (sine, cubic, expo, back) set the two
// keys' Bezier handles, so they stay editable in the value graph like any
// Bezier; elastic and bounce add the keys their wobble needs. My own curves
// are a pair of handles saved under a name.
namespace curves {

// Built-in presets by id, in menu order, with their names.
QStringList presets();
QString presetName(const QString &id);

// A cubic Bezier ease in After Effects' terms: the first handle reaches
// (x1, y1) and the second (x2, y2) of a unit segment.
struct Bezier { double x1 = 1.0 / 3, y1 = 0, x2 = 2.0 / 3, y2 = 1; };
bool bezierFor(const QString &id, Bezier *out);

// Shapes the segment from key `index` to the next one. False when there is
// no such segment or the preset is unknown.
bool apply(Param &param, int index, const QString &id);
bool apply(Param &param, int index, const Bezier &curve);
// The ease the segment from key `index` has now, for saving as my own.
bool read(const Param &param, int index, Bezier *out);

// Keyframe assistants.
// Time-Reverse Keyframes: the keys in [from, to] play backwards.
bool reverse(Param &param, double from, double to);

}
