#pragma once

#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

struct Effect;
struct EffectDef;

// OpenFX image effect plug-ins (the open standard Resolve, Nuke, Natron and
// Vegas host): .ofx binaries in .ofx.bundle folders, found in
// OFX_PLUGIN_PATH, the system's OFX folder (/usr/OFX/Plugins, C:\Program
// Files\Common Files\OFX\Plugins, /Library/OFX/Plugins) and ~/OFX/Plugins.
// Each filter (or general) context effect becomes "ofx:<identifier>" under
// Video Effects > OpenFX > <its grouping>; its double, integer, boolean,
// choice, 2D and color parameters become the effect's (strings and custom
// ones keep their defaults). Rendering is on the CPU, 8-bit or float as the
// plug-in asks, on the clip's picture before the built-in effects; each
// plug-in renders one frame at a time (one instance, guarded).
namespace ofx {

struct Plugin {
    QString file;       // the .ofx binary
    QString identifier; // reverse domain name
    QString label;
    QString grouping;
    QString context;    // the context it runs in: "OfxImageEffectContextFilter" or "...General"
    bool floatOnly = false;
};

QStringList folders();
// Loads and describes the plug-ins in `folders` (once each); returns the
// definitions of those not seen before.
QVector<EffectDef> scan(const QStringList &folders);
bool isPlugin(const QString &type);
// Every plug-in described so far.
QVector<Plugin> known();
// Runs the plug-in behind `effect` over `image` (premultiplied RGBA8888)
// at source frame `time`; false (the image untouched) when it can't.
bool render(const Effect &effect, QImage &image, double time, double fps);

}
