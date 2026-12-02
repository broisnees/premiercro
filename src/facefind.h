#pragma once

#include <QImage>
#include <QRectF>
#include <QVector>

// Edit > Find Faces (and the face boxes other tools key on): faces in a
// picture without a trained model. Skin-toned regions (by Cb and Cr) that
// are shaped like a head, mostly fill their box, and have darker features
// (eyes on both sides of the upper half) are taken as faces. It finds
// frontal faces of a fair size; profiles and tiny faces are missed.
namespace facefind {
// Each face's box, in fractions of the picture.
QVector<QRectF> faces(const QImage &picture);
}
