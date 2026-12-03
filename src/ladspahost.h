#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>

struct EffectDef;
class AudioNode;

// Third-party audio plug-ins in the LADSPA format, the plain C plug-in API
// Linux audio programs share (Premiere's Plugins > AU or VST3 folder, here
// Plugins > LADSPA > <maker>). Plug-ins are found in LADSPA_PATH, the usual
// system folders, ~/.ladspa and any folders added in Audio Plug-in Manager,
// and loaded with QLibrary. Each one with one or two audio inputs and as
// many outputs becomes an effect "ladspa:<unique id>", its control inputs
// its parameters ("p<port>"); a mono plug-in runs once per channel.
namespace ladspa {

struct Plugin {
    QString file;      // the .so it lives in
    unsigned long id = 0;
    QString label;
    QString name;
    QString maker;
    int audioIn = 0, audioOut = 0;
};

// The folders searched: extra (from the manager) first, then LADSPA_PATH,
// ~/.ladspa and the system ones.
QStringList folders(const QStringList &extra);
// Scans `folders` and returns the definitions of the plug-ins found.
QVector<EffectDef> scan(const QStringList &folders, QVector<Plugin> *found = nullptr);
bool isPlugin(const QString &type);
// The node that runs the plug-in behind `type`, or null.
std::unique_ptr<AudioNode> makeNode(const QString &type);
// Every plug-in scanned so far (for the manager).
QVector<Plugin> known();

}
