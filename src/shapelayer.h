#pragma once

#include "effects.h"

#include <QPainterPath>

// Shape layer extras (A10 #76 to #78) for the graphics' Shape layer: the
// Star, Round Corners on polygons and stars, and the operators After
// Effects puts on shape groups, applied to the layer's outline in this
// order: Offset Paths, Wiggle Paths, Trim Paths, Repeater. Every one is a
// keyframable parameter of the Shape layer; at their defaults the outline
// comes back unchanged.
namespace shapelayer {

// The Shape layer's extra parameters, appended to its definition.
QVector<ParamDef> params();

// A regular polygon (star false) or star inscribed in w x h centered on
// 0,0, a point at the top, its corners rounded by the layer's Round Corners.
QPainterPath regular(const Effect &e, double time, double w, double h, bool star);

// The operators over an outline.
QPainterPath operators(const QPainterPath &path, const Effect &e, double time);

// Trim Paths alone: the part of the outline from `start` to `end` (0..1 of
// its length), turned by `offset` (0..1, wrapping), as an open path.
QPainterPath trim(const QPainterPath &path, double start, double end, double offset);

}
