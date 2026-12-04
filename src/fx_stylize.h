#pragma once

#include <QColor>
#include <QImage>
#include <QSizeF>
#include <QString>
#include <QVector>
#include <memory>
#include "layerfx.h"

struct Effect;
struct EffectDef;
struct FrameLayers;

// One pass over a layer's picture after its source pass: Stylize, the
// Transition-category effects, the keys and generators from Obsolete. Each
// looks at neighboring pixels or at the pixel's place in the layer, so none
// fits the baked color table. The GPU runs each as a pass of
// shaders/stylize.frag; the software path runs stylize::apply(). Lengths are
// fractions of the layer (uv) unless a kind says otherwise.
struct StyleOp {
    enum Kind {
        None = 0, FindEdges, Emboss, ColorEmboss, Replicate, Strobe, AlphaGlow, BrushStrokes, RoughenEdges,
        Texturize, BlockDissolve, GradientWipe, LinearWipe, RadialWipe, VenetianBlinds, EdgeFeather, ChannelBlur,
        Convolution, Median, NoiseHls, Hold, BevelEdges, BevelAlpha, Checkerboard, Circle, Ellipse, Grid,
        CellPattern, DifferenceMatte, NonRedKey, RemoveMatte, CompoundBlur, CameraView, NoiseAlpha, WriteOn,
        Arithmetic, Blend, Calculations, CompoundArithmetic, SetMatte, SolidComposite, EyedropperFill, ImageMatte, Grain,
        // The source-space effects as passes, when masked (unmasked they
        // stay in the layer's own draw).
        Sharpen, Unsharp, Mosaic, Noise, Vignette, DirectionalBlur, Mirror
    };
    int kind = None;
    float p[12] = {};
    QColor c1 = Qt::white, c2 = Qt::black;
    // Another track's picture in sequence space, stretched over the layer
    // (Texturize, Gradient Wipe, Difference Matte, Compound Blur).
    std::shared_ptr<FrameLayers> map;
    // The effect's mask, as on a layer pass: the op changes the picture
    // only where it covers, the rest stays as it came in.
    layerfx::Pass::Mask mask;
};

namespace stylize {

// The effect definitions for my categories, appended to the catalog.
void appendCatalog(QVector<EffectDef> &defs);

bool handles(const QString &type);
// The passes `effect` makes at sequence frame `frame` (`time` is the clip's
// source time) on a layer `layer` sequence pixels big at 100% scale.
// `mapTrack` gets the video track index a map should come from (counted from
// the bottom, 1-based) or 0.
QVector<StyleOp> make(const Effect &effect, double time, double frame, double fps, QSizeF layer, int *mapTrack);

// A map holding just `image`, stretched over a layer `size` big.
std::shared_ptr<FrameLayers> imageMap(const QImage &image, QSizeF size);

// The software path: every pass over a premultiplied RGBA8888 picture.
void apply(QImage &image, const QVector<StyleOp> &ops);

// Whether Strobe Light flashes at `seconds` (its random flashes are fixed
// per period, so playback and export agree).
bool strobeOn(double seconds, double duration, double period, double probability);

}
