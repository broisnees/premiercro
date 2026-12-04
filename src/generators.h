#pragma once

#include "effects.h"
#include "layerfx.h"

#include <QImage>
#include <QVector>

// Video Effects > Generate, drawn on the CPU and laid over the layer by
// layerfx's overlay pass (the one Particles uses), so both renderers show
// the same picture: Fractal Noise (A10 #83), Audiogram (#84) and Progress
// Bar (#85). Each frame is drawn from the effect, the time and the size
// alone, never from state carried between frames, so scrubbing and export
// agree.
namespace generators {

QVector<EffectDef> effectDefs();
bool handles(const QString &type);
void add(QVector<layerfx::Pass> &passes, const Effect &effect, const layerfx::Context &context);

// The pictures, premultiplied ARGB, `pixels` big.
QImage fractalNoise(const Effect &effect, const layerfx::Context &context, QSize pixels);
QImage progressBar(const Effect &effect, const layerfx::Context &context, QSize pixels);
QImage audiogram(const Effect &effect, const layerfx::Context &context, QSize pixels);

// Audiogram's levels: `bands` log-spaced bands from 50 Hz to 12 kHz of the
// audio around `seconds`, each 0..1 (-60 dB to 0 dB); empty without audio.
QVector<float> spectrum(const QString &path, double seconds, int bands);
// The mono samples of the 1/24 s round `seconds` (2000 at 48 kHz).
QVector<float> waveform(const QString &path, double seconds);

}
