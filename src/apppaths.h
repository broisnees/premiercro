#pragma once

#include <QDir>
#include <QStandardPaths>

// QStandardPaths::writableLocation, unless $A1EDIT_HOME is set: then every
// location lives under that folder instead. The UI tests use it so they
// never touch the user's settings, autosaves or caches (on macOS
// QStandardPaths ignores $HOME, so moving HOME alone isn't enough).
namespace apppaths {
inline QString writable(QStandardPaths::StandardLocation type)
{
    const QString root = qEnvironmentVariable("A1EDIT_HOME");
    if (root.isEmpty())
        return QStandardPaths::writableLocation(type);
    QString name;
    switch (type) {
    case QStandardPaths::GenericConfigLocation: name = "config"; break;
    case QStandardPaths::GenericCacheLocation: name = "cache"; break;
    case QStandardPaths::GenericStateLocation: name = "state"; break;
    case QStandardPaths::GenericDataLocation: name = "data"; break;
    case QStandardPaths::AppDataLocation: name = "appdata"; break;
    case QStandardPaths::DocumentsLocation: name = "Documents"; break;
    case QStandardPaths::MusicLocation: name = "Music"; break;
    default: name = "other"; break;
    }
    const QString path = root + "/" + name;
    QDir().mkpath(path);
    return path;
}
} // namespace apppaths
