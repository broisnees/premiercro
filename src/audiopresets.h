#pragma once

#include <QCoreApplication>
#include <QString>
#include <QVariantList>

// The built-in presets of the audio effects, for the Presets menu in an
// effect's header.
namespace audiopresets {
// [{name, values: {param: value}}] for an effect type, empty when it has none.
QVariantList forType(const QString &type);
bool has(const QString &type);
}
