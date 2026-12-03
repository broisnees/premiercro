#pragma once

#include <QImage>
#include <QRectF>
#include <QVector>

// Edit > Find Faces (and the face boxes other tools key on): frontal faces
// by OpenCV's Viola-Jones Haar cascade (haarcascade_frontalface_default,
// bundled in :/models under Intel's open source license), evaluated here
// without OpenCV. Should the cascade be missing, skin-toned, head-shaped
// regions with darker features stand in. Profiles and faces under about 4%
// of the picture are missed.
namespace facefind {
// Each face's box, in fractions of the picture, largest first.
QVector<QRectF> faces(const QImage &picture);
// True when the cascade loaded (false: the skin heuristic stands in).
bool usesCascade();
}
