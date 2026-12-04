#pragma once

#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QVector>

#include <vector>

// The Object Mask (Selection Mask) tool: the object under a click. A region
// grown out from it through similar color seeds a GrabCut graph cut (color
// models of object and background, cut along the picture's edges), and the
// result's outline becomes the mask. Premiere's tool is a trained
// segmenter; this finds objects that stand apart from their surroundings
// by color and edges.
namespace objectmask {

struct Selection {
    int width = 0, height = 0;
    std::vector<uint8_t> inside; // width * height, 1 for the object
    int area = 0;
};

// `seed` in pixels of `picture`; works at up to 360 pixels across and
// returns the selection at that size.
Selection select(const QImage &picture, QPoint seed);
// The selection's outer edge as a polygon in its pixels (traced clockwise
// through edge pixel centers), simplified to at most `maxPoints` points.
QVector<QPointF> outline(const Selection &selection, int maxPoints = 64);

// The same graph cut on a whole w x h grid, for the matte tools
// (matte.cpp): `objectCost` is what each pixel pays to be labeled object,
// `backgroundCost` what it pays to be labeled background (use a large
// number to fix a label), and `right` / `down` what cutting between a
// pixel and its neighbor costs. Returns 1 for the object's pixels.
std::vector<uint8_t> cutGrid(int w, int h, const std::vector<float> &objectCost, const std::vector<float> &backgroundCost,
                             const std::vector<float> &right, const std::vector<float> &down);

}
