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

QCursor make(const QString &kind, bool head)
{
    const qreal dpr = qGuiApp->primaryScreen() ? qGuiApp->primaryScreen()->devicePixelRatio() : 1;
    QPixmap pixmap(QSize(24, 24) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor red(0xe8, 0x3b, 0x3b), yellow(0xf2, 0xc9, 0x2c);
    if (kind == "roll") {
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
    return QCursor(pixmap, 12, 12);
}

} // namespace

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
