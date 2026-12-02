#pragma once

#include <QImage>
#include <QPoint>

#include <vector>

// The Object Mask (Selection Mask) tool: the object under a click, found by
// growing a region out from it through similar color and stopping at
// edges, with its holes filled. Premiere's tool is a trained segmenter;
// this finds objects that stand apart from what's around them by color.
namespace objectmask {

struct Selection {
    int width = 0, height = 0;
    std::vector<uint8_t> inside; // width * height, 1 for the object
    int area = 0;
};

// `seed` in pixels of `picture`; works at up to 360 pixels across and
// returns the selection at that size.
Selection select(const QImage &picture, QPoint seed);

}
