#include "trimcursors.h"

#include <QCursor>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QQuickItem>
#include <QScreen>

namespace {

// One bracket: the vertical bar at `x` with feet pointing toward `dir`.
void bracket(QPainter &p, qreal x, int dir, const QColor &color)
{
    QPainterPath path;
    path.moveTo(x + 4 * dir, 3);
    path.lineTo(x, 3);
    path.lineTo(x, 21);
    path.lineTo(x + 4 * dir, 21);
    p.setPen(QPen(Qt::black, 4.2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPath(path);
    p.setPen(QPen(color, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPath(path);
}

// A small arrowhead at `x` pointing `dir`.
void arrow(QPainter &p, qreal x, int dir, const QColor &color)
{
    QPainterPath path;
    path.moveTo(x, 12);
    path.lineTo(x - 5 * dir, 7.5);
    path.lineTo(x - 5 * dir, 16.5);
    path.closeSubpath();
    p.setPen(QPen(Qt::black, 1.4));
    p.setBrush(color);
    p.drawPath(path);
}

// A two-way horizontal arrow on y = 12 with its tips at `left` and `right`.
void twoWay(QPainter &p, qreal left, qreal right, const QColor &color)
{
    QPainterPath path;
    path.moveTo(left, 12);
    path.lineTo(left + 4, 8.5);
    path.lineTo(left + 4, 11);
    path.lineTo(right - 4, 11);
    path.lineTo(right - 4, 8.5);
    path.lineTo(right, 12);
    path.lineTo(right - 4, 15.5);
    path.lineTo(right - 4, 13);
    path.lineTo(left + 4, 13);
    path.lineTo(left + 4, 15.5);
    path.closeSubpath();
    p.setPen(QPen(Qt::black, 1.4, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.setBrush(color);
    p.drawPath(path);
}

// A neighbouring clip's edge: a plain bar, so it reads as "not the clip
// being moved".
void bar(QPainter &p, qreal x, const QColor &color)
{
    p.setPen(QPen(Qt::black, 4.2, Qt::SolidLine, Qt::SquareCap));
    p.drawLine(QPointF(x, 4), QPointF(x, 20));
    p.setPen(QPen(color, 2, Qt::SolidLine, Qt::SquareCap));
    p.drawLine(QPointF(x, 4), QPointF(x, 20));
}

QCursor make(const QString &kind, bool head)
{
    const qreal dpr = qGuiApp->primaryScreen() ? qGuiApp->primaryScreen()->devicePixelRatio() : 1;
    QPixmap pixmap(QSize(24, 24) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor red(0xe8, 0x3b, 0x3b), yellow(0xf2, 0xc9, 0x2c);
    // The tools' own pointers, as Premiere draws them: white with a dark
    // outline so they read on any clip colour.
    const QPen outline(Qt::black, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    QPoint hot(12, 12);
    if (kind == "razor") {
        // A razor blade, its cutting corner at the hot spot.
        QPainterPath blade;
        blade.moveTo(5, 19);
        blade.lineTo(9, 9);
        blade.lineTo(19, 3);
        blade.lineTo(21, 5);
        blade.lineTo(15, 15);
        blade.closeSubpath();
        p.setPen(outline);
        p.setBrush(Qt::white);
        p.drawPath(blade);
        p.setBrush(Qt::black);
        p.drawEllipse(QPointF(14.2, 9.2), 1.6, 1.6);
        hot = QPoint(5, 19);
    } else if (kind == "zoomIn" || kind == "zoomOut") {
        p.setPen(QPen(Qt::black, 4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(14, 14), QPointF(20.5, 20.5));
        p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(14, 14), QPointF(20.5, 20.5));
        p.setPen(outline);
        p.setBrush(Qt::white);
        p.drawEllipse(QPointF(9.5, 9.5), 6.5, 6.5);
        p.setPen(QPen(Qt::black, 1.8, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(6.5, 9.5), QPointF(12.5, 9.5));
        if (kind == "zoomIn")
            p.drawLine(QPointF(9.5, 6.5), QPointF(9.5, 12.5));
        hot = QPoint(9, 9);
    } else if (kind == "trackForward" || kind == "trackBackward") {
        // The pointer with one arrow (or two) the way the selection runs.
        const int dir = kind == "trackForward" ? 1 : -1;
        const qreal x0 = dir > 0 ? 4 : 20;
        QPainterPath pointer;
        pointer.moveTo(x0, 3);
        pointer.lineTo(x0, 17);
        pointer.lineTo(x0 + 3.5 * dir, 13.5);
        pointer.lineTo(x0 + 6 * dir, 19);
        pointer.lineTo(x0 + 8 * dir, 18);
        pointer.lineTo(x0 + 5.5 * dir, 12.5);
        pointer.lineTo(x0 + 10 * dir, 12.5);
        pointer.closeSubpath();
        p.setPen(outline);
        p.setBrush(Qt::white);
        p.drawPath(pointer);
        for (const qreal at : {14.0, 19.0}) {
            QPainterPath head;
            const qreal tip = dir > 0 ? at + 4 : 24 - at - 4;
            head.moveTo(tip, 20);
            head.lineTo(tip - 4 * dir, 16.5);
            head.lineTo(tip - 4 * dir, 23.5);
            head.closeSubpath();
            p.setPen(QPen(Qt::black, 1.2));
            p.setBrush(Qt::white);
            p.drawPath(head);
        }
        hot = QPoint(int(x0), 3);
    } else if (kind == "pen") {
        // A pen nib, writing at its tip.
        QPainterPath nib;
        nib.moveTo(4, 20);
        nib.lineTo(7, 12);
        nib.lineTo(15, 4);
        nib.lineTo(20, 9);
        nib.lineTo(12, 17);
        nib.closeSubpath();
        p.setPen(outline);
        p.setBrush(Qt::white);
        p.drawPath(nib);
        p.setPen(QPen(Qt::black, 1.3, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(4.5, 19.5), QPointF(10, 14));
        p.setBrush(Qt::black);
        p.drawEllipse(QPointF(10.5, 13.5), 1.3, 1.3);
        hot = QPoint(4, 20);
    } else if (kind == "stretch") {
        // Rate Stretch: the edge's bracket with a two-way arrow (it stretches
        // time, not the content).
        bracket(p, head ? 4 : 20, head ? 1 : -1, Qt::white);
        twoWay(p, head ? 8 : 4, head ? 21 : 17, QColor(0xf2, 0xc9, 0x2c));
    } else if (kind == "slip") {
        // The clip's edges stay put while its content moves between them.
        bracket(p, 3, 1, red);
        bracket(p, 21, -1, red);
        twoWay(p, 6.5, 17.5, Qt::white);
    } else if (kind == "slide") {
        // The clip as a solid block that moves, with the neighbours' edges
        // on either side that trim to follow it.
        bar(p, 3, Qt::white);
        bar(p, 21, Qt::white);
        p.setPen(QPen(Qt::black, 1.4));
        p.setBrush(red);
        p.drawRect(QRectF(9.5, 5.5, 5, 13));
        twoWay(p, 5.5, 18.5, Qt::white);
    } else if (kind == "roll") {
        bracket(p, 10, -1, red);
        bracket(p, 14, 1, red);
    } else {
        const QColor color = kind == "ripple" ? yellow : red;
        // The head edge: "[" with the arrow on its left pointing in; the
        // tail edge mirrors it.
        if (head) {
            bracket(p, 12, 1, color);
            arrow(p, 9, 1, color);
        } else {
            bracket(p, 12, -1, color);
            arrow(p, 15, -1, color);
        }
    }
    p.end();
    return QCursor(pixmap, hot.x(), hot.y());
}

} // namespace

bool TrimCursors::save(const QString &kind, bool head, const QString &path) const
{
    return make(kind, head).pixmap().save(path);
}

void TrimCursors::apply(QQuickItem *item, const QString &kind, bool head) const
{
    if (!item)
        return;
    static QHash<QString, QCursor> cache;
    const QString key = kind + (head ? "/head" : "/tail");
    auto it = cache.find(key);
    if (it == cache.end())
        it = cache.insert(key, make(kind, head));
    item->setCursor(it.value());
}
