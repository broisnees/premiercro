#pragma once

#include <QImage>
#include <QVariantMap>

// Lumetri Color > Color Wheels & Match > Apply Match: the three wheels that
// bring `current` (the clip's frame without its wheels) to the look of
// `reference`. Each channel's shadows, midtones and highlights (its 10th,
// 50th and 90th percentiles) are fitted with the wheels' own lift, gamma
// and gain, then read back as a hue, an amount and a level per wheel.
// With `faces`, skin tones count most (Face Detection), so faces match
// before the rest. Returns {liftX, liftY, liftL, gammaX, ... gainL}.
namespace colormatch {
QVariantMap wheelsToMatch(const QImage &current, const QImage &reference, bool faces);
// How much of the image reads as skin, 0..1 (the faces a match keys on).
double skinShare(const QImage &image);
}
