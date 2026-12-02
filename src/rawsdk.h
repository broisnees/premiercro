#pragma once

#include <QImage>
#include <QString>

#include <memory>

// Camera RAW through the vendors' own SDKs: Blackmagic RAW (.braw) and RED
// R3D (.r3d). Neither SDK can be shipped with the app, so each bridge is
// built only when its SDK is found at build time (qmake BRAW_SDK_DIR=...
// R3DSDK_DIR=...), and the SDK's decoder library is loaded with dlopen at
// run time from the folder Preferences > Media names (or the SDK's usual
// places). Without them, these files say which SDK they need.
namespace rawsdk {

enum Vendor { None, Braw, R3d };

Vendor vendorFor(const QString &path);       // by extension
QString vendorName(Vendor vendor);
bool built(Vendor vendor);                   // this build has the bridge
// The folder holding the SDK's run-time library ("" for the usual places).
void setLibraryPath(Vendor vendor, const QString &folder);
QString libraryPath(Vendor vendor);
// Loads the SDK library if it isn't yet; false (with why) if it can't be.
bool load(Vendor vendor, QString *error = nullptr);
QString status(Vendor vendor);               // a line for Preferences

struct ClipInfo {
    int width = 0, height = 0;
    double fps = 0;
    qint64 frames = 0;
    QString camera;
};

class Clip {
public:
    virtual ~Clip() = default;
    virtual ClipInfo info() const = 0;
    // Frame `index`, decoded at the smallest of the SDK's scales (full, half,
    // quarter, eighth) that still covers `maxSize` (full when empty), in the
    // SDK's default look for the clip (its own metadata or sidecar).
    virtual QImage frame(qint64 index, QSize maxSize = {}) = 0;
};

std::unique_ptr<Clip> open(const QString &path, QString *error = nullptr);

// The decode scale (1, 2, 4 or 8) that keeps at least `maxSize` of a
// `full` picture.
int scaleFor(QSize full, QSize maxSize);

}
