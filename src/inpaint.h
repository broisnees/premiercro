#pragma once

#include <QImage>

#include <functional>

// Object eraser and spot heal for the Image editor (A13): fills the holes
// in a picture from the rest of it with PatchMatch (Barnes et al.) inside
// a coarse-to-fine expectation-maximization fill (Wexler, Shechtman and
// Irani): every patch over the hole finds its nearest whole patch nearby,
// and each hole pixel becomes the weighted vote of the patches that cover
// it. No trained model; it copies texture that is already in the picture.
namespace inpaint {

// `mask` is Grayscale8 (or anything convertible) the picture's size; above
// half is hole. Only the area round the holes is searched. `progress`
// gets 0..1 and may stop the fill (the picture comes back unchanged).
QImage fill(const QImage &picture, const QImage &mask, const std::function<bool(double)> &progress = {});

}
