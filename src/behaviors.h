#pragma once

#include "effects.h"

#include <QPointF>

struct Clip;

// Behaviors: animation without keyframes, After Effects' drag-on presets
// made effects. Each one is a block of time on the clip (Start from the
// clip's head or tail, and Length, both in seconds) that I trim in Effect
// Controls, and moves, scales, turns or fades the layer while it plays.
namespace behaviors {

bool handles(const QString &type);
// The behavior effects for the catalog (effects.cpp).
QVector<EffectDef> definitions();

// What a behavior does to the layer at `seconds` into a clip `clipSeconds`
// long: an offset in sequence pixels, a factor on the size, degrees added
// and a factor on the opacity.
struct Change {
    QPointF offset;
    double scale = 1;
    double rotation = 0;
    double opacity = 1;
};
Change evaluate(const Effect &effect, double seconds, double clipSeconds);
// Every enabled behavior on the clip, combined.
Change combined(const Clip &clip, double seconds, double clipSeconds);

// The block's place in the clip, in seconds from the clip's start.
struct Block { double start = 0, length = 1; };
Block block(const Effect &effect, double clipSeconds);
// Moves a block's edges (seconds from the clip's start): the Start and
// Length to store so it covers [from, to).
void setBlock(Effect &effect, double from, double to, double clipSeconds);

// The curves the behaviors ease with, shared with the curve library.
double easeOutCubic(double t);
double easeOutBack(double t, double overshoot);
double easeOutBounce(double t, int bounces);
double easeOutElastic(double t, double period);

}
