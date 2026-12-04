#pragma once

#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QImage>
#include <QVector>

struct Clip;
struct Effect;
struct EffectDef;
struct Layer;
struct TimelineState;

// Screen recording effects (Screen Studio style): Smart Zoom with its zoom
// blocks, Background Canvas, Cursor and Clicks, Keystrokes, Webcam Bubble
// and Device Frame. None of them needs a shader of its own: each one moves,
// masks or adds ordinary layers, so the GPU and software renderers draw
// them the same way.
namespace screenfx {

void appendCatalog(QVector<EffectDef> &defs);
bool handles(const QString &type);

// ---- Zoom blocks -----------------------------------------------------------------

// One zoom on the clip's zoom lane. Times are source frames (the scale of
// Clip::in), like keyframes, so trimming or splitting the clip leaves every
// zoom on its content. x and y are the zoom's center in fractions of the
// clip's picture.
struct ZoomBlock {
    double start = 0;
    double length = 0;
    double scale = 2;
    double x = 0.5;
    double y = 0.5;
    bool follow = false;    // follow the recorded cursor instead of x, y
    bool spotlight = false; // dim around the region instead of zooming in
    bool operator==(const ZoomBlock &) const = default;
};

// Kept in the Smart Zoom effect's "blocks" string as compact JSON.
QVector<ZoomBlock> zoomBlocks(const Effect &effect);
void setZoomBlocks(Effect &effect, QVector<ZoomBlock> blocks);

// A damped spring's step response at `t` seconds: 0 at the start, settling
// on 1, overshooting when damping is light. Unit mass.
double spring(double t, double tension, double damping);
// Tension and damping for the Easing choice (0 Smooth, 1 Snappy, 2 Slow, 3
// Custom, which reads the effect's own values).
void springFor(const Effect &effect, double time, double *tension, double *damping);

// Where the camera looks: scale and the center of what it sees, in
// fractions of the picture (clamped so it never shows past an edge).
// `spot` is how far into a spotlight block it is (0..1) and `spotRect` that
// spotlight's region.
struct Camera {
    double scale = 1;
    QPointF center{0.5, 0.5};
    double spot = 0;
    QRectF spotRect;
};
// `cursorFile` is the clip's media, whose sidecar (if any) a follow block
// reads; `time` is source frames at `fps`. `picture` is where the clip's
// picture sits in the frame (fractions), so a block's center, given on the
// picture, lands on the right part of a padded canvas.
Camera camera(const Effect &effect, double time, double fps, const QString &cursorFile, QRectF picture = QRectF(0, 0, 1, 1));

// Splits block `index` at source time `at`; false when `at` isn't inside.
bool splitBlock(QVector<ZoomBlock> &blocks, int index, double at);
// Double-click's cycle through 1.5x, 2x and 3x.
double nextZoomAmount(double scale);

// ---- Recorded cursor, clicks and keys --------------------------------------------

// The sidecar the recorder writes next to a recording
// (`<file>.cursor.json`): the cursor's path, button presses and key
// presses, in seconds from the recording's start and in its pixels.
struct CursorEvent {
    double t = 0;
    double x = 0, y = 0;
    int kind = 0; // 0 move, 1 press, 2 release, 3 key
    QString key;
};
struct Sidecar {
    double width = 0, height = 0;
    QVector<CursorEvent> moves;   // cursor positions, in time order
    QVector<CursorEvent> clicks;  // presses
    QVector<CursorEvent> keys;    // key combinations ("Ctrl+S")
    bool valid() const { return width > 0 && height > 0; }
};
QString sidecarPath(const QString &media);
// Cached by path and modification time; an empty Sidecar when none.
const Sidecar &sidecar(const QString &media);
// Writes `data` as a sidecar for `media` (the recorder and tests).
bool writeSidecar(const QString &media, const Sidecar &data);
// The cursor at `seconds`, in fractions of the picture, with its path
// smoothed over a window `smoothing` seconds wide; false before the
// first sample.
bool cursorAt(const Sidecar &data, double seconds, double smoothing, QPointF *at);
// Seconds since the cursor last moved more than a few pixels.
double cursorIdle(const Sidecar &data, double seconds);

// Auto zoom from the sidecar's clicks and keys: a block around each burst
// of activity (bursts closer than `gap` seconds merge), zoomed to `scale`
// on where it happened; times in source frames at `fps`.
QVector<ZoomBlock> autoZoomFromEvents(const Sidecar &data, double fps, double scale, double gap = 1.6);
// Auto zoom without a sidecar: small frames sampled a few times a second,
// zoomed where a small part of the screen keeps changing (typing, a menu
// opening) and left alone on full-screen changes (scrolls, cuts). `frames`
// are samples `step` seconds apart, Grayscale8 and the same size.
struct MotionSample {
    double seconds = 0;
    double changed = 0;  // fraction of the picture that changed
    QRectF box;          // where, in fractions
};
QVector<MotionSample> motionSamples(const QVector<QImage> &frames, double step);
QVector<ZoomBlock> autoZoomFromMotion(const QVector<MotionSample> &samples, double fps, double maxScale = 2.5);
// Reads the file and runs autoZoomFromMotion; slow, so off the UI thread.
QVector<ZoomBlock> analyzeMotion(const QString &file, double fps);

// ---- The compositor's hooks ------------------------------------------------------

// Called once a clip's layer is built, before it is added to the frame:
// Background Canvas (adds the wallpaper and the shadow under the layer,
// pads and rounds the layer), Webcam Bubble and Device Frame.
void beforeLayer(const TimelineState &state, const Clip &clip, double time, qint64 frame, QSizeF sequence, double scale,
                 bool preview, Layer &layer, QVector<Layer> *layers);
// Called after the clip's layers are added (from `first` on): the redrawn
// cursor and click rings, the Smart Zoom camera over all of them, then the
// keystroke overlay, which stays put.
void afterLayer(const TimelineState &state, const Clip &clip, double time, qint64 frame, QSizeF sequence, double scale,
                bool preview, const Layer &layer, int first, QVector<Layer> *layers);

// While a zoom block is being edited, the monitors show that clip
// unzoomed with the block's rectangle over it (0 for none).
void setEditingClip(int clipId);
int editingClip();

}
