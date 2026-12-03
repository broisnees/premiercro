#pragma once

#include <QObject>

class QQuickItem;

// Premiere's trim cursors, drawn once: a bracket facing the edit point with
// an arrow beside it, red for a regular trim, yellow for a ripple trim, and
// back-to-back brackets for a rolling edit. QML's cursorShape only knows the
// system shapes, so an item gets one through apply().
class TrimCursors : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // kind: "trim", "ripple" or "roll"; head: the clip's start edge.
    Q_INVOKABLE void apply(QQuickItem *item, const QString &kind, bool head) const;
};
