#pragma once

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QVector>

#include <array>
#include <vector>

// Background removal without trained models (A1): a GrabCut graph cut
// between color models of subject and backdrop, carried from frame to
// frame by the last frame's cut; a clean plate difference matte; and the
// matte clean-up passes (guided filter edge refine, shift edge, choke,
// feather, temporal smoothing). Mattes are Grayscale8 pictures, 255 where
// the subject is. Everything here is plain CPU work for a worker thread.
namespace matte {

// The size the cut works at: the longer side, in pixels. Big enough to
// hold a person's outline, small enough for a few frames a second.
constexpr int kWorkSize = 384;

// A brush stroke on one frame: include (subject) or exclude (backdrop),
// its points in fractions of the picture, its radius a fraction of the
// picture's height. A click is a stroke of one point.
struct Stroke {
    bool include = true;
    double radius = 0.02;
    QVector<QPointF> points;
    bool operator==(const Stroke &) const = default;
};
// Strokes keyed by source time (sequence frames into the media), as the
// Remove Background effect stores them in its "strokes" string.
struct KeyStrokes {
    double time = 0;
    QVector<Stroke> strokes;
};
QString strokesToJson(const QVector<KeyStrokes> &keys);
QVector<KeyStrokes> strokesFromJson(const QString &json);

// The picture at the working size, RGB32.
QImage working(const QImage &picture);

// A Gaussian mixture color model (GrabCut's: five components, full
// covariance), fitted by k-means.
struct Gmm {
    static constexpr int K = 5;
    struct Component {
        double weight = 0;
        std::array<double, 3> mean{};
        std::array<double, 9> inverse{}; // inverse covariance
        double logNorm = 0;              // log of weight / sqrt((2 pi)^3 det)
    };
    std::array<Component, K> parts;
    int used = 0;
    // From colors 0..255 (r, g, b triples); false when there are too few.
    bool fit(const std::vector<float> &rgb);
    // -log of the likelihood of a color.
    double cost(const float *c) const;
};
struct Models {
    Gmm subject, backdrop;
    bool valid = false;
};

// The cut on a key frame (picture at working size): include strokes are
// subject, exclude strokes and far edges backdrop; GrabCut refines the
// guess grown from the clicks. Returns 0/255, or a null image with no
// include stroke. `models` gets the fitted color models.
QImage cutKey(const QImage &picture, const QVector<Stroke> &strokes, Models *models = nullptr);
// The next frame's cut, from the frame before (`previousPicture` and its
// `previous` cut): the subject is followed by block matching, then cut
// again in a band round its old edge. Strokes on this frame override.
QImage cutNext(const QImage &picture, const QImage &previousPicture, const QImage &previous, Models &models,
               const QVector<Stroke> &strokes = {});

// Clean plate difference matte: what differs from `plate` (the same shot
// without the subject) by more than `threshold` (0..1 of the color range)
// is kept, `softness` wide; the graph cut then cleans the edge along the
// picture's own edges and specks are dropped.
QImage difference(const QImage &picture, const QImage &plate, double threshold, double softness);

// Guided filter edge refine (He, Sun and Tang): the matte follows the
// guide picture's edges, so hair and soft edges keep their detail.
// `radius` in matte pixels, `epsilon` the smoothing (about 1e-4 to 1e-1).
QImage guided(const QImage &guide, const QImage &matte, int radius, double epsilon);
// Matte controls, in matte pixels: shift edge grows (positive) or shrinks
// the matte; choke 0..1 hardens the soft edge inward; feather blurs it.
QImage adjust(const QImage &matte, double shift, double choke, double feather);
// Temporal smoothing: a weighted average of neighboring frames' mattes
// (any null ones are skipped), so the edge does not flicker.
QImage blend(const QVector<QImage> &mattes, const QVector<double> &weights);
// The backdrop's mean color: the picture where the matte is clear.
QColor backdrop(const QImage &picture, const QImage &matte);
// Pixels painted by strokes, at a matte's size: 1 include, 2 exclude.
std::vector<uint8_t> paint(const QVector<Stroke> &strokes, int w, int h);

// One-click smart key: the backdrop's color from the picture's border,
// with tolerance and softness set from how much it varies.
struct KeySetup {
    QColor color;
    double tolerance = 30; // percent, as Ultra Key's
    double softness = 12;
    double spill = 50;
    double coverage = 0;   // how much of the border is that color, 0..1
};
KeySetup smartKey(const QImage &picture);

}
