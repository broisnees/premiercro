#pragma once

#include <QString>
#include <QVector>

struct Effect;
struct EffectDef;
struct Layer;

// The automatic corrections from Obsolete (fx_auto.cpp): they measure the
// picture, then grade it as RGB Curves would.
namespace autofx {
void appendCatalog(QVector<EffectDef> &defs);
bool handles(const QString &type);
// Fills `out` with the RGB Curves that do `effect` on `layer`'s picture at
// `time`; false when there's no picture to measure.
bool curves(const Effect &effect, double time, const Layer &layer, Effect *out);
}
