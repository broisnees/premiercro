#pragma once

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>

struct Clip;
struct FrameLayers;
struct Effect;

// Layer effects that work on the whole picture after its source pass:
// Corner Pin, Magnify, Offset, Spherize, Turbulent Displace, Twirl, Wave
// Warp, Basic 3D, the generators (Ramp, 4-Color Gradient, Lens Flare,
// Lightning), the keys (Alpha Adjust, Color Key, Luma Key), Lighting
// Effects, Camera Blur, Reduce Interlace Flicker, Rolling Shutter Repair
// and the Immersive Video effects. Each becomes one pass, run in the
// clip's effect order by shaders/layerfx.frag on the GPU and by apply()
// here on the CPU, with the same math.
namespace layerfx {

struct Pass {
    int kind = 0;
    float p[96] = {}; // 24 vec4, laid out per kind (see layerfx.frag)
    QImage image;     // a picture drawn on the CPU for both renderers (Lightning)
    // Another track's picture, stretched over the layer (Lighting Effects'
    // Bump Layer); the renderers draw it first.
    std::shared_ptr<FrameLayers> input;
    // The effect's own mask: it changes the picture only inside (or, when
    // inverted, outside), feathered, at the mask's opacity.
    struct Mask {
        int shape = 0; // maskshape's kinds; 0 none
        QRectF rect;   // fractions of the layer
        double rotation = 0, expansion = 0, feather = 0, opacity = 1;
        bool invert = false;
        QVector<QPointF> points;
        QSizeF layerSize;
    } mask;
};

// The mask's coverage at `size` pixels, 0..255 (Grayscale8), inverted and
// scaled by its opacity already.
QImage maskCoverage(const Pass::Mask &mask, QSize size);
// Reads an effect's mask parameters into `mask` (shape 0 when it has none).
void readMask(const Effect &effect, double time, QSizeF layerSize, Pass::Mask *mask);

// What add() needs to know about the clip at this frame. Points and sizes
// are in the clip's frame: the picture as fitted into the sequence, before
// Motion scales it, in sequence pixels with the origin top-left.
struct Context {
    double time = 0;        // source frames, for keyframes
    double seconds = 0;     // seconds into the clip, for animated effects
    QSizeF frame;           // the clip's frame in sequence pixels
    double scale = 1;       // render pixels per sequence pixel
    double motionScale = 1; // Motion's Scale, for pictures drawn here
    const Clip *clip = nullptr;
    double fps = 30;
    bool background = true; // analyses run in the background (monitors), or now (export)
};

bool handles(const QString &type);
// Appends the effect's pass, if it does anything at these settings.
void add(QVector<Pass> &passes, const Effect &effect, const Context &context);
// The monitors' VR view: an equirectangular picture seen through a flat
// camera turned by pan and tilt (degrees), `fov` degrees across, at the
// view's width over height; layout 0 mono, 1 over/under, 2 side by side.
Pass viewPass(double pan, double tilt, double fov, double aspect, int layout);
// Runs the passes over a premultiplied picture on the CPU.
void apply(QImage &image, const QVector<Pass> &passes);
// The video track (counted from the bottom, 1 up) a pass wants drawn as
// its input, or 0.
int inputTrack(const Effect &effect, double time);

// Point defaults are written for a 1920 x 1080 frame; this moves them to
// the same place in `frame`, for an effect just added to a clip.
void fitDefaults(Effect &effect, QSizeF frame);
// Pairs of parameter keys that are points on the picture, for the Program
// Monitor's handles: "xKey,yKey" each.
QStringList pointKeys(const QString &type);

// Rolling Shutter Repair's analysis: the camera's motion per frame, and a
// coarse field of how each part of the picture moved (for Pixel Motion),
// measured once per file and rate and cached on disk. Velocities are in
// frame fractions per frame at a source time (frames at `fps`). With
// `background` the analysis is queued and this is false until it is ready;
// without, it runs now.
constexpr int kFieldColumns = 6, kFieldRows = 4;
struct RollingMotion {
    QPointF velocity;
    QVector<QPointF> field; // kFieldColumns x kFieldRows blocks, row by row
};
bool rollingMotion(const QString &path, double fps, double time, bool detailed, bool background, RollingMotion *out);

}
