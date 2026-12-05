#pragma once

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>
#include <vector>

struct Clip;
struct ColorLut;
struct FrameLayers;
struct Effect;

// Layer effects that work on the whole picture after its source pass:
// Corner Pin, Magnify, Offset, Spherize, Turbulent Displace, Twirl, Wave
// Warp, Basic 3D, the generators (Ramp, 4-Color Gradient, Lens Flare,
// Lightning, Particles), the keys (Alpha Adjust, Color Key, Luma Key),
// Lighting Effects, Glow, Camera Blur, Reduce Interlace Flicker, Rolling
// Shutter Repair and the Immersive Video effects. Each becomes one pass
// (Glow two: a blur across, then down and the composite), run in the
// clip's effect order by shaders/layerfx.frag on the GPU and by apply()
// here on the CPU, with the same math.
namespace layerfx {

struct Pass {
    int kind = 0;
    float p[96] = {}; // 24 vec4, laid out per kind (see layerfx.frag)
    QImage image;     // a picture drawn on the CPU for both renderers (Lightning, Particles)
    // The first of two passes: what it writes feeds only the next pass, so
    // it takes no mask and no silhouette.
    bool intermediate = false;
    // Also reads the picture as it came into the pass before (bound as t3
    // on the GPU); its mask mixes the result over that picture.
    bool original = false;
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
        // The effect's other masks (Mask (2), (3)...), added to this one.
        std::vector<Mask> more;
    } mask;
    // A Color Mode Adjustment (colorAdjust()): its grade as a table, read
    // like the layer's own, and up to four shape masks drawn into the red,
    // green, blue and alpha of one coverage picture, combined in the pass
    // with its HSL and Luminance masks in order.
    std::shared_ptr<const ColorLut> lut;
    QVector<Mask> channels;
};

// The mask's coverage at `size` pixels, 0..255 (Grayscale8), inverted and
// scaled by its opacity already, with its `more` masks added (the most of
// each).
QImage maskCoverage(const Pass::Mask &mask, QSize size);
// Reads an effect's mask parameters into `mask` (shape 0 when it has none):
// its first mask with a shape, the others in `more`.
void readMask(const Effect &effect, double time, QSizeF layerSize, Pass::Mask *mask);
// A pass's shape masks as one picture at `size`: channel k (red, green,
// blue, alpha) holds channels[k]'s coverage. Format_RGBA8888.
QImage channelCoverage(const Pass &pass, QSize size);

// The most masks one Adjustment carries, and of those the shapes.
constexpr int kMaxAdjustMasks = 7, kMaxAdjustShapes = 4;
// A Color Mode Adjustment as a pass of its own: its grade (a table baked
// like the layer's), its Detail (Sharpness and Texture) and its masks: its
// own mask parameters first, then `masks` (its colorMask effects) in order.
// Nothing is added when it would change nothing.
void addColorAdjust(QVector<Pass> &passes, const Effect &adjust, const QVector<const Effect *> &masks, double time,
                    QSizeF layerSize);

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
// Particles' picture: every particle alive at the context's time, drawn
// on transparency `pixels` big (premultiplied RGBA8888). The same effect,
// time and size always give the same picture: each particle's birth, path
// and look come from a hash of the seed and its number, never from state
// carried between frames.
QImage drawParticles(const Effect &effect, const Context &context, QSize pixels);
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
