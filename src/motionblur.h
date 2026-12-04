#pragma once

#include "compositor.h"

#include <QImage>
#include <QPointF>
#include <QVector>

struct Clip;
struct TimelineState;

// Shutter-angle motion blur, one engine for every layer: a clip with its
// Motion Blur switch on blurs everything that moves it (Motion, Transform,
// Behaviors, its parent), and a Transform effect with a shutter angle blurs
// its own move. The compositor works out where the layer stands at several
// moments while the shutter is open (Layer::motionSamples) and both
// renderers average the picture drawn at each.
namespace motionblur {

// The clip item key of the per-layer switch.
inline const char *switchKey() { return "motionBlur"; }
bool switchedOn(const Clip &clip);

// Where a sample puts the layer, in sequence pixels.
struct Placement {
    QPointF center;
    QSizeF size;
    double rotation = 0;
    QPointF anchor;
};
Placement place(const Layer &layer, const Layer::Sample &sample);

// Frame offsets, in frames from the frame shown, at which `count` samples
// sit across a shutter of `angle` degrees opening at `phase` degrees: each
// sample in the middle of its slice of the open time.
QVector<double> offsets(double angle, double phase, int count);

// What moves a clip at a source time, as offsets from the frame's center
// and factors on its size. Only differences between two poses are used.
struct Pose {
    QPointF position;
    double scaleX = 1, scaleY = 1;
    double rotation = 0;
    QPointF anchor;
};
enum Part { MotionPart = 1, TransformPart = 2, BehaviorPart = 4 };
// `seconds` counts from the clip's start, for Behaviors.
Pose pose(const Clip &clip, double time, double seconds, double fps, int parts);

// The sample count adaptive sampling picks for a layer whose corners travel
// `travel` output pixels while the shutter is open: none when it barely
// moves, else one a pixel, kept between the minimum and the limit.
int adaptiveCount(double travel, int minimum, int limit);

// Fills `layer->motionSamples` when the clip asks for blur and the layer
// moves at `frame` (a sequence frame, maybe fractional). `time` is the
// source time the layer was built at; `scale` output pixels per sequence
// pixel; `cap` limits the samples (0: no limit).
void apply(const TimelineState &state, const Clip &clip, double frame, double time, double scale, int cap, Layer *layer);

// The software renderer's blur: the layer drawn alone at each sample,
// averaged, as a frame-sized Image layer with the original's opacity, blend
// and matte.
Layer flattened(const Layer &layer, const FrameLayers &frame, QSize size);

}
