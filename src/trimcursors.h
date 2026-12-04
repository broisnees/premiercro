#pragma once

#include <QObject>

class QQuickItem;

// Premiere's trim cursors, drawn once: a bracket facing the edit point with
// an arrow beside it, red for a regular trim, yellow for a ripple trim, and
// back-to-back brackets for a rolling edit. Slip shows fixed brackets with
// a two-way arrow between them, slide a clip block between two neighbour
// edges. QML's cursorShape only knows the
// system shapes, so an item gets one through apply().
class TrimCursors : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // kind: "trim", "ripple", "roll", "slip" or "slide"; head: the clip's
    // start edge (slip and slide ignore it).
    Q_INVOKABLE void apply(QQuickItem *item, const QString &kind, bool head) const;
    // The drawn cursor as an image file, to look at one (tests, docs).
    Q_INVOKABLE bool save(const QString &kind, bool head, const QString &path) const;
};
