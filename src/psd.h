#pragma once

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVector>

// A Photoshop document's layers, read without Photoshop. FFmpeg and Qt only
// read the flattened picture, so Import Layered File needs its own reader.
// Covers RGB and Grayscale at 8 or 16 bits, layer pixels stored raw, RLE
// (PackBits) or ZIP, layer names (Unicode when present), positions,
// opacity, visibility, folders, layer masks and Photoshop's 27 blend
// modes (merge() applies them; a folder's Pass Through draws as Normal). Adjustment and fill layers have no pixels of their own
// and are left out of the list; PSB (large document) files are refused.
namespace psd {

struct Layer {
    QString name;
    QRect rect;             // on the document canvas; may reach past it
    int opacity = 255;      // 0..255
    bool visible = true;    // its own eye, and every folder it sits in
    QByteArray blendMode;   // the four-letter key ("norm", "mul " ...)
    QString folder;         // the folders it sits in, outermost first, "/" between
    QImage image;           // rect-sized, unpremultiplied (ARGB32 or RGBA64)
};

struct Document {
    bool valid = false;
    QString error;
    QSize size;
    int depth = 8;          // bits per channel
    QVector<Layer> layers;  // bottom to top, pixel layers only
    QImage composite;       // the flattened picture saved with the file
};

// `pixels` false reads only the layer list (the Import Layered File dialog).
Document read(const QString &path, bool pixels = true);
Document parse(const QByteArray &data, bool pixels = true);
// A layer on a transparent canvas of the document's size, its opacity
// applied: Premiere's Document Size footage.
QImage onCanvas(const Document &doc, int layer);
// The chosen layers stacked bottom to top on one canvas.
QImage merge(const Document &doc, const QList<int> &layers);
// Pixel layers in the file, or -1 when it isn't a PSD this reader takes.
int layerCount(const QString &path);

}
