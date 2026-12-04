#pragma once

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QVector>

#include <functional>

struct Clip;
struct Layer;
struct TimelineState;

// The Motion panel's trackers, built on the mask tracker's block matcher
// (masktracker.cpp) and the face finder (facefind.cpp), no models:
//  - the point tracker follows a small patch around a point in a clip's
//    own picture and moves another clip (a title, a sticker) along with it,
//    as After Effects' Track Motion with "Attach to" does;
//  - auto face blur finds a face, follows it through the clip and keys an
//    elliptical mask on a Gaussian Blur over it.
// Tracking runs on the clip's own frames, so its results are fractions of
// the clip's picture: the space masks are keyed in.
namespace motiontrack {

using Picture = std::function<QImage(int)>;
using Progress = std::function<bool(double)>;

// Where the patch around `start` (fractions of the picture, as it sits on
// `first`) is in each of `count` next pictures. Shorter when stopped.
QVector<QPointF> trackPoint(const QImage &first, QPointF start, const Picture &picture, int count, const Progress &progress = {});

// One face followed through `count` pictures: the box for each, in
// fractions, padded to cover hair and chin. It starts on the largest face
// of the first picture that has one and then keeps to whichever face is
// nearest where it was; frames where the finder misses hold the last box.
// Empty when no picture has a face. `finder` defaults to facefind::faces.
using Finder = std::function<QVector<QRectF>(const QImage &)>;
QVector<QRectF> followFace(const Picture &picture, int count, const Progress &progress = {}, const Finder &finder = {});

// Picture fractions of `clip` to sequence pixels at sequence frame `frame`
// and back, through the layer the clip makes. `shown` is that layer at
// `atFrame`; other frames follow the clip's Motion keys from there.
QPointF toSequence(const TimelineState &state, const Clip &clip, const Layer &shown, double atFrame, double frame, QPointF fraction);
QPointF toPicture(const Layer &shown, QPointF point);

// Writes the results as keyframes, inside an edit. `frames` are sequence
// frames, one per result.
// Moves `target` by however far the tracked point moved from `frames[0]`
// (its Position keys over the frames it spans).
bool attach(TimelineState &state, int target, const QVector<double> &frames, const QVector<QPointF> &points);
// Adds a masked Gaussian Blur to `id` keyed to the face boxes. Returns the
// new effect's index, or -1.
int addFaceBlur(TimelineState &state, int id, const QVector<double> &frames, const QVector<QRectF> &boxes, double blurriness = 60);

}
