#pragma once

#include <QImage>
#include <QVector>

#include <atomic>
#include <functional>

// Effect Controls > Mask Path tracking: follows what's inside an opacity
// mask from frame to frame, as Premiere's Track Selected Mask does. The
// mask is in the layer's own fractions (center, size) with a rotation in
// degrees; each next picture is searched around where the last one was
// for the best match of the area under the mask (mean-removed, so a
// change of light doesn't throw it), at the scales and turns the method
// allows.
namespace masktrack {

enum Method { Location = 0, LocationScale = 1, LocationScaleRotation = 2 };

struct Mask {
    double x = 0.5, y = 0.5;          // center, fractions of the layer
    double width = 0.5, height = 0.5; // fractions of the layer
    double rotation = 0;              // degrees
};

// Follows `start` (as it sits on `first`) through `pictures`, one result per
// picture. Stops early when `cancel` turns true or `progress` returns false.
QVector<Mask> track(const QImage &first, const Mask &start, const std::function<QImage(int)> &picture, int count, int method,
                    const std::function<bool(double)> &progress = {});

}
