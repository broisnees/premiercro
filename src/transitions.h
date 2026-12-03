#pragma once

#include <QColor>
#include <QImage>
#include <QPair>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
#include <array>

struct TimelineState;
struct Clip;
struct FrameLayers;

// Premiere's video transitions beyond the plain dissolves. Most of them
// need both pictures at once (a cube needs both faces, a page turn shows the
// outgoing picture on the back of the page), so the clips either side of
// the cut are drawn into two pictures the size of the frame and mixed here
// pixel by pixel: on the GPU by shaders/transition.frag, on the CPU by
// render() below, from the same packed numbers.
namespace transitions {

struct Info {
    QString type;
    const char *name;
    const char *category; // under "Video Transitions/" or "Audio Transitions/"
    int kind;             // 0 for the per-clip ones (dissolves, dips, Morph Cut, Cross Zoom, audio)
    bool video = true;
    bool listed = true;   // false: kept for old projects, not in the Effects panel
};
const QVector<Info> &all();
const Info *find(const QString &type);

// Drawn from both pictures by this file, rather than by fading one clip.
bool twoSided(const QString &type);

// The settings Effect Controls shows for a transition: {key, label, kind
// (number, choice, bool, color or file), defaultValue, min, max, step,
// suffix, choices}.
QVariantList settingsFor(const QString &type);
QVariant settingValue(const QString &type, const QVariantMap &settings, const QString &key);

// Everything one frame of a transition needs, lengths in sequence pixels.
struct Params {
    int kind = 0;
    double progress = 0;
    bool reverse = false;
    double antiAlias = 1;       // edge softness in output pixels
    double border = 0;
    QColor borderColor = Qt::black;
    int direction = 0;
    QPointF center{0.5, 0.5};   // fractions of the frame
    double a = 0, b = 0, c = 0; // per kind: bands, slices, softness, amounts
    QColor fill = QColor(128, 128, 128);
    QImage gradient;            // Gradient Wipe's picture, grayscale; null for the built-in ramp
};
Params paramsFor(const QString &type, const QVariantMap &settings, double progress);

// Effect Controls' Start and End sliders: how far along the transition is
// at `t` of its duration, every video transition.
double shapedProgress(const QVariantMap &settings, double t);
// An audio transition's gain on one side at progress t (0..1): the incoming
// clip rises, the outgoing one falls along the mirrored curve.
double audioFadeGain(const QString &type, double t, bool incoming);

// Effect Controls' A and B previews: `type` at `progress` from `from` to
// `to` (same size), including the per-clip dissolves, dips and zooms.
QImage preview(const QString &type, const QVariantMap &settings, double progress, const QImage &from, const QImage &to);
// The stand-in pictures when the clips' own aren't shown: a letter on a
// colored ground, as Premiere's A and B.
QImage letterPicture(const QString &letter, const QColor &ground, QSize size);

// The numbers both renderers read, as the shader's vec4s after mvp and
// model: lengths turned into output pixels for a frame of `output` pixels
// showing a sequence of `sequence` pixels.
using Packed = std::array<float, 32>;
Packed pack(const Params &params, QSizeF sequence, QSizeF output);

// The software path: `from` and `to` are the outgoing and incoming
// pictures (premultiplied, the output's size); the result is premultiplied.
QImage render(const QImage &from, const QImage &to, const Params &params, QSizeF sequence);

// Run after one track's clips are built into `out`: `starts` holds each
// clip's index in the state and its first layer. Clips in a two-sided
// transition at `frame` have their layers folded into transition layers.
void pairLayers(const TimelineState &state, double frame, const QVector<QPair<int, int>> &starts, FrameLayers *out);

}
