#pragma once

#include <QObject>
#include <QString>

// What expressions reach outside their own property through: other
// properties (pick whip links, expression controls), keyframe loops and
// noise. One per expression engine; see expressions.cpp.
namespace expressions {

class Bridge : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // `clipId` -1 is the clip the expression is on; `effect` a type or
    // name, `key` a parameter key, label or 1-based number (empty: the
    // first); `seconds` sequence time. NaN when there's no such property.
    Q_INVOKABLE double param(int clipId, const QString &effect, const QString &key, double seconds) const;
    Q_INVOKABLE int layerId(const QString &name) const;
    Q_INVOKABLE QString layerName(int clipId) const;
    // The property's own keyframes looped past the last key (`side` 1) or
    // before the first (-1).
    Q_INVOKABLE double loop(const QString &type, int side) const;
    Q_INVOKABLE double valueAtTime(double seconds) const;
    Q_INVOKABLE double noise(double x, double seed) const;
};

}
