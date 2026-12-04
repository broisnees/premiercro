#include "screenfx.h"

#include "compositor.h"
#include "effects.h"
#include "timelinestate.h"
#include "videodecoder.h"
#include "mediainfo.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLinearGradient>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <algorithm>
#include <atomic>
#include <cmath>

namespace screenfx {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("screenfx", text); }

const Effect *enabled(const Clip &clip, const QString &type)
{
    const Effect *effect = clip.effect(type);
    return effect && effect->enabled ? effect : nullptr;
}

std::atomic<int> g_editing{0};

// ---- Small picture helpers ----

// Three box blurs make a close Gaussian; done on a small picture, so a wide
// soft shadow costs almost nothing.
void boxBlur(QImage &image, int radius)
{
    if (radius < 1)
        return;
    const int w = image.width(), h = image.height();
    QVector<quint32> line(qMax(w, h));
    for (int pass = 0; pass < 3; ++pass) {
        for (int y = 0; y < h; ++y) {
            quint32 *row = reinterpret_cast<quint32 *>(image.scanLine(y));
            std::copy(row, row + w, line.begin());
            int sum[4] = {};
            for (int x = -radius; x <= radius; ++x) {
                const quint32 p = line[qBound(0, x, w - 1)];
                for (int c = 0; c < 4; ++c)
                    sum[c] += (p >> (8 * c)) & 0xff;
            }
            const int n = 2 * radius + 1;
            for (int x = 0; x < w; ++x) {
                quint32 out = 0;
                for (int c = 0; c < 4; ++c)
                    out |= quint32(sum[c] / n) << (8 * c);
                row[x] = out;
                const quint32 add = line[qMin(w - 1, x + radius + 1)], drop = line[qMax(0, x - radius)];
                for (int c = 0; c < 4; ++c)
                    sum[c] += int((add >> (8 * c)) & 0xff) - int((drop >> (8 * c)) & 0xff);
            }
        }
        for (int x = 0; x < w; ++x) {
            for (int y = 0; y < h; ++y)
                line[y] = reinterpret_cast<const quint32 *>(image.constScanLine(y))[x];
            int sum[4] = {};
            for (int y = -radius; y <= radius; ++y) {
                const quint32 p = line[qBound(0, y, h - 1)];
                for (int c = 0; c < 4; ++c)
                    sum[c] += (p >> (8 * c)) & 0xff;
            }
            const int n = 2 * radius + 1;
            for (int y = 0; y < h; ++y) {
                quint32 out = 0;
                for (int c = 0; c < 4; ++c)
                    out |= quint32(sum[c] / n) << (8 * c);
                reinterpret_cast<quint32 *>(image.scanLine(y))[x] = out;
                const quint32 add = line[qMin(h - 1, y + radius + 1)], drop = line[qMax(0, y - radius)];
                for (int c = 0; c < 4; ++c)
                    sum[c] += int((add >> (8 * c)) & 0xff) - int((drop >> (8 * c)) & 0xff);
            }
        }
    }
}

// Pictures that only change with their settings (wallpapers, shadows) are
// kept between frames.
QMutex &cacheMutex() { static QMutex mutex; return mutex; }
QHash<QString, QImage> &imageCache()
{
    static QHash<QString, QImage> cache;
    return cache;
}
QImage cached(const QString &key, const std::function<QImage()> &make)
{
    {
        QMutexLocker lock(&cacheMutex());
        const auto it = imageCache().constFind(key);
        if (it != imageCache().constEnd())
            return *it;
    }
    const QImage image = make();
    QMutexLocker lock(&cacheMutex());
    if (imageCache().size() > 48)
        imageCache().clear();
    imageCache().insert(key, image);
    return image;
}

Layer imageLayer(const QImage &image, QPointF center, QSizeF size, double opacity = 1)
{
    Layer layer;
    layer.kind = Layer::Image;
    layer.image = image;
    layer.center = center;
    layer.size = size;
    layer.opacity = qBound(0.0, opacity, 1.0);
    return layer;
}

// A rounded rectangle as a polygon mask's points, relative to its box
// (-0.5..0.5), with round corners `radius` pixels on a box `size` big.
QVector<QPointF> roundedPoints(QSizeF size, double radius)
{
    QVector<QPointF> points;
    const double w = qMax(1.0, size.width()), h = qMax(1.0, size.height());
    const double r = qBound(0.0, radius, qMin(w, h) / 2);
    const QPointF centers[4] = {{w - r, r}, {w - r, h - r}, {r, h - r}, {r, r}};
    const double starts[4] = {-90, 0, 90, 180};
    const int steps = r < 1 ? 0 : 8;
    for (int corner = 0; corner < 4; ++corner)
        for (int i = 0; i <= steps; ++i) {
            const double a = qDegreesToRadians(starts[corner] + 90.0 * i / qMax(1, steps));
            const QPointF p = centers[corner] + QPointF(std::cos(a), std::sin(a)) * r;
            points.append(QPointF(p.x() / w - 0.5, p.y() / h - 0.5));
        }
    return points;
}

// Where the picture of a layer sits, in fractions of the sequence frame.
QRectF pictureRect(const Layer &layer, QSizeF sequence)
{
    const QRectF r(layer.center.x() - layer.size.width() / 2, layer.center.y() - layer.size.height() / 2, layer.size.width(),
                   layer.size.height());
    return QRectF(r.x() / sequence.width(), r.y() / sequence.height(), r.width() / sequence.width(), r.height() / sequence.height());
}

QPointF lerp(QPointF a, QPointF b, double t) { return a + (b - a) * t; }

// ---- Background Canvas geometry ----

struct CanvasFit {
    double factor = 1;
    QPointF center;
};
CanvasFit canvasFit(const Effect &canvas, double time, QSizeF sequence, QPointF center, QSizeF size)
{
    const double pad = qBound(0.0, canvas.param("padding", time), 45.0) / 100 * qMin(sequence.width(), sequence.height());
    const double availW = qMax(1.0, sequence.width() - 2 * pad), availH = qMax(1.0, sequence.height() - 2 * pad);
    CanvasFit fit;
    fit.factor = qMin(availW / qMax(1.0, size.width()), availH / qMax(1.0, size.height()));
    const QPointF mid(sequence.width() / 2, sequence.height() / 2);
    fit.center = mid + (center - mid) * fit.factor;
    return fit;
}

QImage wallpaper(const Effect &canvas, double time, QSize pixels)
{
    const int kind = int(canvas.param("background", time));
    const QString c1 = canvas.strings.value("color1", "#4f5bd5").toString();
    const QString c2 = canvas.strings.value("color2", "#d6609a").toString();
    const QString file = canvas.strings.value("image").toString();
    const double angle = canvas.param("angle", time);
    const QString key = QString("wall|%1|%2|%3|%4|%5|%6x%7").arg(kind).arg(c1, c2, file).arg(angle).arg(pixels.width()).arg(pixels.height());
    return cached(key, [=] {
        QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
        image.fill(QColor(c1));
        QPainter p(&image);
        if (kind == 0) {
            const double a = qDegreesToRadians(angle);
            const QPointF mid(pixels.width() / 2.0, pixels.height() / 2.0);
            const double reach = (std::abs(std::cos(a)) * pixels.width() + std::abs(std::sin(a)) * pixels.height()) / 2;
            const QPointF d(std::cos(a) * reach, std::sin(a) * reach);
            QLinearGradient g(mid - d, mid + d);
            g.setColorAt(0, QColor(c1));
            g.setColorAt(1, QColor(c2));
            p.fillRect(image.rect(), g);
        } else if (kind == 2 && !file.isEmpty()) {
            QImage picture(file);
            if (!picture.isNull()) {
                const QSize covered = picture.size().scaled(pixels, Qt::KeepAspectRatioByExpanding);
                p.setRenderHint(QPainter::SmoothPixmapTransform);
                p.drawImage(QRect(QPoint((pixels.width() - covered.width()) / 2, (pixels.height() - covered.height()) / 2), covered), picture);
            }
        }
        return image;
    });
}

// A soft shadow of a rounded rectangle `box` (in the image's pixels).
QImage softShadow(QSize pixels, QRectF box, double radius, double blur, QColor color)
{
    const QString key = QString("shadow|%1x%2|%3,%4,%5,%6|%7|%8|%9").arg(pixels.width()).arg(pixels.height())
                            .arg(box.x()).arg(box.y()).arg(box.width()).arg(box.height()).arg(radius).arg(blur).arg(color.name(QColor::HexArgb));
    return cached(key, [=] {
        // Drawn small and blurred there, then stretched: the blur hides it.
        const double down = qBound(1.0, blur / 6, 8.0);
        const QSize small(qMax(4, int(pixels.width() / down)), qMax(4, int(pixels.height() / down)));
        QImage image(small, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        {
            QPainter p(&image);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawRoundedRect(QRectF(box.x() / down, box.y() / down, box.width() / down, box.height() / down), radius / down,
                              radius / down);
        }
        boxBlur(image, int(std::lround(blur / down / 2)));
        return image.scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    });
}

// ---- Webcam Bubble geometry ----

struct Bubble {
    QPointF center; // sequence pixels
    double size = 0; // the bubble's height in sequence pixels
    double width = 0;
    bool circle = true;
    double radius = 0;
};

// How far the screen under the bubble is zoomed in (1 for not at all).
double screenZoomAt(const TimelineState &state, qint64 frame, int skipClip)
{
    double scale = 1;
    for (const Clip &other : state.clips) {
        if (other.id == skipClip || !other.enabled || !other.video || frame < other.start || frame >= other.end())
            continue;
        if (const Effect *zoom = enabled(other, "smartZoom")) {
            const double t = other.sourceAt(double(frame));
            scale = qMax(scale, camera(*zoom, t, state.fps(), other.path, QRectF(0, 0, 1, 1)).scale);
        }
    }
    return scale;
}

// Where the recorded cursor is on the sequence frame (fractions), for the
// bubble to keep out of its way; false without a sidecar.
bool screenCursorAt(const TimelineState &state, double frame, int skipClip, QPointF *at)
{
    for (const Clip &other : state.clips) {
        if (other.id == skipClip || !other.enabled || !other.video || frame < other.start || frame >= other.end() || other.kind != "media")
            continue;
        const Sidecar &data = sidecar(other.path);
        if (!data.valid())
            continue;
        QPointF p;
        if (!cursorAt(data, other.sourceAt(frame) / state.fps(), 0.1, &p))
            continue;
        // The picture fitted to the frame and padded by its canvas.
        const QSizeF sequence(state.width, state.height);
        QSizeF size = QSizeF(data.width, data.height).scaled(sequence, Qt::KeepAspectRatio);
        QPointF center(sequence.width() / 2, sequence.height() / 2);
        if (const Effect *canvas = enabled(other, "screenCanvas")) {
            const CanvasFit fit = canvasFit(*canvas, other.sourceAt(frame), sequence, center, size);
            size *= fit.factor;
            center = fit.center;
        }
        QPointF q = center + QPointF((p.x() - 0.5) * size.width(), (p.y() - 0.5) * size.height());
        if (const Effect *zoom = enabled(other, "smartZoom")) {
            const QRectF picture((center.x() - size.width() / 2) / sequence.width(), (center.y() - size.height() / 2) / sequence.height(),
                                 size.width() / sequence.width(), size.height() / sequence.height());
            const Camera cam = camera(*zoom, other.sourceAt(frame), state.fps(), other.path, picture);
            q = QPointF((q.x() / sequence.width() - cam.center.x()) * cam.scale + 0.5,
                        (q.y() / sequence.height() - cam.center.y()) * cam.scale + 0.5);
            *at = q;
            return true;
        }
        *at = QPointF(q.x() / sequence.width(), q.y() / sequence.height());
        return true;
    }
    return false;
}

Bubble bubbleFor(const TimelineState &state, const Clip &clip, const Effect &fx, double time, qint64 frame, QSizeF sequence,
                 QSizeF picture)
{
    Bubble b;
    b.circle = int(fx.param("shape", time)) == 0;
    double size = qBound(2.0, fx.param("size", time), 100.0) / 100 * sequence.height();
    const double shrink = qBound(0.0, fx.param("shrink", time), 100.0) / 100;
    if (shrink > 0)
        size *= 1 - shrink * qBound(0.0, screenZoomAt(state, frame, clip.id) - 1, 1.0) * 0.6;
    const double aspect = b.circle ? 1.0 : qMax(0.2, picture.width() / qMax(1.0, picture.height()));
    b.size = size;
    b.width = size * qMin(aspect, 16.0 / 9);
    b.radius = fx.param("radius", time);
    const double margin = fx.param("margin", time);
    const int corner = int(fx.param("corner", time)); // 0 bottom right, 1 bottom left, 2 top right, 3 top left
    const bool right = corner == 0 || corner == 2, bottom = corner <= 1;
    auto at = [&](bool onRight) {
        return QPointF(onRight ? sequence.width() - margin - b.width / 2 : margin + b.width / 2,
                       bottom ? sequence.height() - margin - b.size / 2 : margin + b.size / 2);
    };
    b.center = at(right);
    if (fx.param("dodge", time) >= 0.5) {
        // How much of the last half second the cursor spent under the
        // bubble decides how far across it has moved, so it glides over
        // and back instead of jumping.
        const QRectF zone(b.center.x() - b.width * 0.75, b.center.y() - b.size * 0.75, b.width * 1.5, b.size * 1.5);
        int inside = 0, seen = 0;
        const double step = state.fps() / 15;
        for (int i = 0; i < 8; ++i) {
            QPointF p;
            if (!screenCursorAt(state, frame - i * step, clip.id, &p))
                continue;
            ++seen;
            if (zone.contains(QPointF(p.x() * sequence.width(), p.y() * sequence.height())))
                ++inside;
        }
        if (seen > 0) {
            double w = double(inside) / seen;
            w = w * w * (3 - 2 * w);
            b.center = lerp(at(right), at(!right), w);
        }
    }
    return b;
}

// ---- Cursor drawing ----

QImage cursorImage(int style, int pixels)
{
    const QString key = QString("cursor|%1|%2").arg(style).arg(pixels);
    return cached(key, [=] {
        QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        const double s = pixels / 32.0;
        if (style <= 1) {
            // The arrow, its tip at the picture's top left.
            QPainterPath arrow;
            arrow.moveTo(3 * s, 2 * s);
            arrow.lineTo(3 * s, 24 * s);
            arrow.lineTo(8.5 * s, 19 * s);
            arrow.lineTo(12.5 * s, 28 * s);
            arrow.lineTo(16 * s, 26.5 * s);
            arrow.lineTo(12 * s, 17.8 * s);
            arrow.lineTo(19.5 * s, 17.8 * s);
            arrow.closeSubpath();
            p.setPen(QPen(style == 0 ? Qt::white : Qt::black, 1.6 * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(style == 0 ? Qt::black : Qt::white);
            p.drawPath(arrow);
        } else {
            // A dot or a ring centered on the point.
            const QPointF mid(pixels / 2.0, pixels / 2.0);
            if (style == 2) {
                p.setPen(QPen(Qt::white, 2 * s));
                p.setBrush(QColor(20, 20, 20, 220));
                p.drawEllipse(mid, 7 * s, 7 * s);
            } else {
                p.setPen(QPen(QColor(20, 20, 20, 230), 3 * s));
                p.setBrush(QColor(255, 255, 255, 60));
                p.drawEllipse(mid, 10 * s, 10 * s);
            }
        }
        return image;
    });
}

QImage ringImage(int pixels, QColor color, double progress, int style)
{
    QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF mid(pixels / 2.0, pixels / 2.0);
    const double r = pixels / 2.0 * (0.35 + 0.6 * progress);
    QColor c = color;
    c.setAlphaF(c.alphaF() * (1 - progress));
    if (style == 2) {
        p.setPen(Qt::NoPen);
        QColor fill = c;
        fill.setAlphaF(fill.alphaF() * 0.45);
        p.setBrush(fill);
        p.drawEllipse(mid, r, r);
    } else {
        p.setPen(QPen(c, qMax(1.5, pixels / 18.0)));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(mid, r, r);
        if (style == 1)
            p.drawEllipse(mid, r * 0.6, r * 0.6);
    }
    return image;
}

bool hasModifier(const QString &key)
{
    static const QStringList modifiers{"Ctrl+", "Alt+", "Shift+", "Meta+", "Super+", "Cmd+"};
    for (const QString &m : modifiers)
        if (key.contains(m))
            return true;
    static const QStringList named{"Enter", "Return", "Esc", "Escape", "Tab", "Backspace", "Delete", "Space"};
    return named.contains(key);
}

QImage keystrokeImage(const QString &text, int pixelSize, double scale)
{
    const QString key = QString("keys|%1|%2|%3").arg(text).arg(pixelSize).arg(scale);
    return cached(key, [=] {
        QFont font("Noto Sans");
        font.setPixelSize(qMax(6, int(pixelSize * scale)));
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF metrics(font);
        const QStringList caps = text.split('+', Qt::SkipEmptyParts);
        const double padX = font.pixelSize() * 0.55, gap = font.pixelSize() * 0.3, height = font.pixelSize() * 1.9;
        double width = gap;
        for (const QString &cap : caps)
            width += metrics.horizontalAdvance(cap) + 2 * padX + gap;
        const double margin = font.pixelSize() * 0.5;
        QImage image(QSize(int(width + 2 * margin), int(height + 2 * margin)), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::TextAntialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(18, 18, 20, 215));
        p.drawRoundedRect(QRectF(0, 0, image.width(), image.height()), height * 0.32, height * 0.32);
        p.setFont(font);
        double x = margin + gap;
        for (const QString &cap : caps) {
            const double w = metrics.horizontalAdvance(cap) + 2 * padX;
            const QRectF box(x, margin + height * 0.12, w, height * 0.76);
            p.setPen(QPen(QColor(255, 255, 255, 60), qMax(1.0, scale)));
            p.setBrush(QColor(255, 255, 255, 28));
            p.drawRoundedRect(box, height * 0.16, height * 0.16);
            p.setPen(Qt::white);
            p.drawText(box, Qt::AlignCenter, cap);
            x += w + gap;
        }
        return image;
    });
}

// ---- Device Frame ----

// Room each frame takes around the picture, in fractions of the
// picture's height: left, top, right, bottom.
QMarginsF deviceMargins(int kind)
{
    switch (kind) {
    case 0: return {0.0, 0.075, 0.0, 0.0};       // browser window: a title and address bar
    case 1: return {0.045, 0.06, 0.045, 0.11};   // laptop: bezel and base
    default: return {0.05, 0.09, 0.05, 0.09};    // phone: thick rounded body
    }
}

QImage deviceImage(int kind, bool dark, QSize pixels, QRectF screen, double scale)
{
    const QString key = QString("device|%1|%2|%3x%4|%5,%6,%7,%8").arg(kind).arg(dark).arg(pixels.width()).arg(pixels.height())
                            .arg(screen.x()).arg(screen.y()).arg(screen.width()).arg(screen.height());
    return cached(key, [=] {
        QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor body = dark ? QColor(38, 38, 42) : QColor(236, 236, 240);
        const QColor edge = dark ? QColor(70, 70, 76) : QColor(200, 200, 206);
        const double h = screen.height();
        QPainterPath hole;
        if (kind == 0) {
            const QRectF all(screen.x(), screen.y() - h * 0.075, screen.width(), h * 1.075);
            QPainterPath shape;
            shape.addRoundedRect(all, h * 0.02, h * 0.02);
            hole.addRect(screen);
            p.fillPath(shape.subtracted(hole), body);
            const double bar = h * 0.075, dot = bar * 0.17;
            const QColor dots[3] = {QColor(255, 95, 87), QColor(254, 188, 46), QColor(40, 200, 64)};
            for (int i = 0; i < 3; ++i) {
                p.setPen(Qt::NoPen);
                p.setBrush(dots[i]);
                p.drawEllipse(QPointF(all.x() + bar * 0.5 + i * dot * 3.2, all.y() + bar / 2), dot, dot);
            }
            p.setBrush(dark ? QColor(58, 58, 64) : QColor(255, 255, 255));
            p.drawRoundedRect(QRectF(all.x() + all.width() * 0.25, all.y() + bar * 0.22, all.width() * 0.5, bar * 0.56), bar * 0.2, bar * 0.2);
        } else if (kind == 1) {
            const QMarginsF m = deviceMargins(1);
            const QRectF lid(screen.x() - m.left() * h, screen.y() - m.top() * h, screen.width() + (m.left() + m.right()) * h,
                             screen.height() + m.top() * h + h * 0.03);
            QPainterPath shape;
            shape.addRoundedRect(lid, h * 0.035, h * 0.035);
            hole.addRect(screen);
            p.fillPath(shape.subtracted(hole), QColor(18, 18, 20));
            p.setPen(QPen(edge, qMax(1.0, scale)));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(lid, h * 0.035, h * 0.035);
            const QRectF base(lid.x() - lid.width() * 0.06, lid.bottom(), lid.width() * 1.12, h * 0.045);
            QPainterPath basePath;
            basePath.addRoundedRect(base, h * 0.02, h * 0.02);
            p.fillPath(basePath, body);
            p.fillRect(QRectF(base.center().x() - base.width() * 0.08, base.y(), base.width() * 0.16, base.height() * 0.35), edge);
        } else {
            const QMarginsF m = deviceMargins(2);
            const QRectF all(screen.x() - m.left() * h, screen.y() - m.top() * h, screen.width() + (m.left() + m.right()) * h,
                             screen.height() + (m.top() + m.bottom()) * h);
            QPainterPath shape;
            shape.addRoundedRect(all, all.width() * 0.16, all.width() * 0.16);
            hole.addRoundedRect(screen, screen.width() * 0.08, screen.width() * 0.08);
            p.fillPath(shape.subtracted(hole), QColor(16, 16, 18));
            p.setPen(QPen(edge, qMax(2.0, 3 * scale)));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(all, all.width() * 0.16, all.width() * 0.16);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0));
            p.drawRoundedRect(QRectF(all.center().x() - all.width() * 0.15, screen.y() - h * 0.06, all.width() * 0.3, h * 0.035),
                              h * 0.018, h * 0.018);
        }
        return image;
    });
}

} // namespace

// ---- Catalog ---------------------------------------------------------------------

void appendCatalog(QVector<EffectDef> &d)
{
    const QString category = "Video Effects/Screen Recording";
    d.append({"smartZoom", tr("Smart Zoom"), category, true, false,
              {{"easing", tr("Easing"), 0, 0, 3, 1, 0, "", {tr("Smooth"), tr("Snappy"), tr("Slow"), tr("Custom")}, false},
               {"tension", tr("Tension"), 170, 10, 1000, 1, 0, "", {}, false},
               {"damping", tr("Damping"), 26, 1, 100, 0.5, 1, "", {}, false},
               {"deadZone", tr("Follow Dead Zone"), 25, 0, 90, 1, 0, " %", {}, false},
               {"dim", tr("Spotlight Dim"), 60, 0, 100, 1, 0, " %"},
               {"spotBlur", tr("Spotlight Blur"), 0, 0, 100, 1, 0, ""},
               {"spotRadius", tr("Spotlight Roundness"), 18, 0, 200, 1, 0, " px"}},
              {}});
    d.append({"screenCanvas", tr("Background Canvas"), category, true, false,
              {{"padding", tr("Padding"), 8, 0, 45, 0.5, 1, " %"},
               {"radius", tr("Corner Radius"), 18, 0, 300, 1, 0, " px"},
               {"shadow", tr("Shadow Opacity"), 45, 0, 100, 1, 0, " %"},
               {"shadowSize", tr("Shadow Softness"), 50, 0, 300, 1, 0, " px"},
               {"shadowDistance", tr("Shadow Distance"), 12, 0, 200, 1, 0, " px"},
               {"background", tr("Background"), 0, 0, 3, 1, 0, "", {tr("Gradient"), tr("Solid Color"), tr("Image"), tr("Blurred Recording")}, false},
               {"angle", tr("Gradient Angle"), 135, 0, 360, 1, 0, "°"},
               {"blurAmount", tr("Background Blur"), 60, 0, 200, 1, 0, ""}},
              {{"color1", tr("Color"), "#4f5bd5", "color"},
               {"color2", tr("Second Color"), "#d6609a", "color"},
               {"image", tr("Wallpaper"), "", "file"}}});
    d.append({"cursorFx", tr("Cursor and Clicks"), category, true, false,
              {{"showCursor", tr("Redraw Cursor"), 1, 0, 1, 1, 0, "", {}, false},
               {"style", tr("Cursor Style"), 0, 0, 3, 1, 0, "", {tr("Arrow"), tr("White Arrow"), tr("Dot"), tr("Ring")}, false},
               {"cursorSize", tr("Cursor Size"), 100, 25, 400, 1, 0, " %"},
               {"smoothing", tr("Smoothing"), 50, 0, 100, 1, 0, " %", {}, false},
               {"autoHide", tr("Hide When Still After"), 2, 0, 30, 0.1, 1, " s", {}, false},
               {"clicks", tr("Click Highlight"), 1, 0, 1, 1, 0, "", {}, false},
               {"clickStyle", tr("Click Style"), 0, 0, 2, 1, 0, "", {tr("Ring"), tr("Double Ring"), tr("Filled")}, false},
               {"clickSize", tr("Click Size"), 60, 10, 300, 1, 0, " px"},
               {"clickDuration", tr("Click Duration"), 0.45, 0.1, 2, 0.05, 2, " s", {}, false}},
              {{"clickColor", tr("Click Color"), "#ffffff", "color"}}});
    d.append({"keystrokes", tr("Keystrokes"), category, true, false,
              {{"position", tr("Position"), 0, 0, 3, 1, 0, "", {tr("Bottom Center"), tr("Bottom Left"), tr("Bottom Right"), tr("Top Center")}, false},
               {"fontSize", tr("Size"), 34, 8, 200, 1, 0, " px"},
               {"hold", tr("Hold"), 1.2, 0.2, 10, 0.1, 1, " s", {}, false},
               {"shortcutsOnly", tr("Shortcuts Only"), 1, 0, 1, 1, 0, "", {}, false}},
              {}});
    d.append({"webcamBubble", tr("Webcam Bubble"), category, true, false,
              {{"shape", tr("Shape"), 0, 0, 1, 1, 0, "", {tr("Circle"), tr("Rounded Rectangle")}, false},
               {"size", tr("Size"), 24, 2, 100, 0.5, 1, " %"},
               {"corner", tr("Corner"), 0, 0, 3, 1, 0, "", {tr("Bottom Right"), tr("Bottom Left"), tr("Top Right"), tr("Top Left")}, false},
               {"margin", tr("Margin"), 48, 0, 500, 1, 0, " px"},
               {"radius", tr("Corner Radius"), 28, 0, 300, 1, 0, " px"},
               {"border", tr("Border Width"), 4, 0, 40, 0.5, 1, " px"},
               {"shrink", tr("Shrink During Zoom"), 50, 0, 100, 1, 0, " %"},
               {"dodge", tr("Move Out of Cursor's Way"), 1, 0, 1, 1, 0, "", {}, false}},
              {{"borderColor", tr("Border Color"), "#ffffff", "color"}}});
    d.append({"deviceFrame", tr("Device Frame"), category, true, false,
              {{"device", tr("Device"), 0, 0, 2, 1, 0, "", {tr("Browser Window"), tr("Laptop"), tr("Phone")}, false},
               {"dark", tr("Dark"), 1, 0, 1, 1, 0, "", {}, false}},
              {}});
}

bool handles(const QString &type)
{
    static const QStringList types{"smartZoom", "screenCanvas", "cursorFx", "keystrokes", "webcamBubble", "deviceFrame"};
    return types.contains(type);
}

// ---- Zoom blocks -----------------------------------------------------------------

QVector<ZoomBlock> zoomBlocks(const Effect &effect)
{
    QVector<ZoomBlock> blocks;
    const QJsonArray array = QJsonDocument::fromJson(effect.strings.value("blocks").toString().toUtf8()).array();
    for (const QJsonValue value : array) {
        const QJsonObject o = value.toObject();
        ZoomBlock b;
        b.start = o.value("s").toDouble();
        b.length = o.value("d").toDouble();
        b.scale = qBound(1.0, o.value("z").toDouble(2), 10.0);
        b.x = qBound(0.0, o.value("x").toDouble(0.5), 1.0);
        b.y = qBound(0.0, o.value("y").toDouble(0.5), 1.0);
        b.follow = o.value("f").toBool();
        b.spotlight = o.value("p").toBool();
        if (b.length > 0 && std::isfinite(b.start))
            blocks.append(b);
    }
    std::sort(blocks.begin(), blocks.end(), [](const ZoomBlock &a, const ZoomBlock &b) { return a.start < b.start; });
    return blocks;
}

void setZoomBlocks(Effect &effect, QVector<ZoomBlock> blocks)
{
    std::sort(blocks.begin(), blocks.end(), [](const ZoomBlock &a, const ZoomBlock &b) { return a.start < b.start; });
    QJsonArray array;
    const auto round = [](double v, double digits) { return std::round(v * digits) / digits; };
    for (const ZoomBlock &b : blocks) {
        if (b.length <= 0)
            continue;
        QJsonObject o{{"s", round(b.start, 1000)}, {"d", round(b.length, 1000)}, {"z", round(b.scale, 1000)},
                      {"x", round(b.x, 10000)}, {"y", round(b.y, 10000)}};
        if (b.follow)
            o.insert("f", true);
        if (b.spotlight)
            o.insert("p", true);
        array.append(o);
    }
    effect.strings.insert("blocks", QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
}

double spring(double t, double tension, double damping)
{
    if (t <= 0)
        return 0;
    const double w0 = std::sqrt(qMax(1e-6, tension));
    const double zeta = damping / (2 * w0);
    if (zeta < 0.999) {
        const double wd = w0 * std::sqrt(1 - zeta * zeta);
        return 1 - std::exp(-zeta * w0 * t) * (std::cos(wd * t) + zeta * w0 / wd * std::sin(wd * t));
    }
    if (zeta <= 1.001)
        return 1 - std::exp(-w0 * t) * (1 + w0 * t);
    const double root = std::sqrt(zeta * zeta - 1);
    const double r1 = -w0 * (zeta - root), r2 = -w0 * (zeta + root);
    return 1 + (r2 * std::exp(r1 * t) - r1 * std::exp(r2 * t)) / (r1 - r2);
}

void springFor(const Effect &effect, double time, double *tension, double *damping)
{
    switch (int(effect.param("easing", time))) {
    case 0: *tension = 170; *damping = 26; break;  // smooth: critically damped, about 0.6 s
    case 1: *tension = 420; *damping = 30; break;  // snappy: quick with a little overshoot
    case 2: *tension = 60; *damping = 16; break;   // slow: a long glide
    default:
        *tension = qMax(1.0, effect.param("tension", time));
        *damping = qMax(0.1, effect.param("damping", time));
    }
}

namespace {

struct CamState {
    double scale = 1;
    QPointF center{0.5, 0.5};
    double spot = 0;
};
CamState mix(const CamState &a, const CamState &b, double t)
{
    return {a.scale + (b.scale - a.scale) * t, lerp(a.center, b.center, t), a.spot + (b.spot - a.spot) * t};
}

QPointF clampCenter(QPointF c, double scale)
{
    const double h = 0.5 / qMax(1.0, scale);
    return {qBound(h, c.x(), 1 - h), qBound(h, c.y(), 1 - h)};
}

// A follow block's focus at `seconds`: the cursor, but the camera only moves
// once the cursor leaves the middle `deadZone` of what it sees, and then
// eases after it, so small movements don't shake the picture.
QPointF followFocus(const ZoomBlock &block, const Sidecar &data, double fps, double seconds, double deadZone, QRectF picture)
{
    auto toFrame = [&](QPointF p) { return QPointF(picture.x() + p.x() * picture.width(), picture.y() + p.y() * picture.height()); };
    const double from = block.start / fps;
    QPointF cursor;
    QPointF cam = toFrame(QPointF(block.x, block.y));
    if (cursorAt(data, from, 0.15, &cursor))
        cam = toFrame(cursor);
    const double span = qMax(0.0, seconds - from);
    const double dt = qMax(1.0 / 30, span / 900);
    const double half = 0.5 / qMax(1.0, block.scale) * deadZone;
    for (double t = from; t < seconds; t += dt) {
        if (!cursorAt(data, t, 0.15, &cursor))
            continue;
        const QPointF p = toFrame(cursor);
        QPointF want = cam;
        if (p.x() > cam.x() + half)
            want.setX(p.x() - half);
        else if (p.x() < cam.x() - half)
            want.setX(p.x() + half);
        if (p.y() > cam.y() + half)
            want.setY(p.y() - half);
        else if (p.y() < cam.y() - half)
            want.setY(p.y() + half);
        cam += (want - cam) * (1 - std::exp(-dt * 6));
    }
    return cam;
}

} // namespace

Camera camera(const Effect &effect, double time, double fps, const QString &cursorFile, QRectF picture)
{
    Camera out;
    const QVector<ZoomBlock> blocks = zoomBlocks(effect);
    if (blocks.isEmpty() || fps <= 0)
        return out;
    if (picture.isEmpty())
        picture = QRectF(0, 0, 1, 1);
    double tension, damping;
    springFor(effect, time, &tension, &damping);
    const double deadZone = qBound(0.0, effect.param("deadZone", time), 90.0) / 100;
    const Sidecar *data = nullptr;
    if (!cursorFile.isEmpty()) {
        const Sidecar &found = sidecar(cursorFile);
        if (found.valid())
            data = &found;
    }
    auto toFrame = [&](double x, double y) { return QPointF(picture.x() + x * picture.width(), picture.y() + y * picture.height()); };
    // What each block asks of the camera at a moment.
    auto target = [&](int index, double at) {
        CamState s;
        if (index < 0)
            return s;
        const ZoomBlock &b = blocks[index];
        if (b.spotlight) {
            s.spot = 1;
            return s;
        }
        s.scale = b.scale;
        QPointF focus = toFrame(b.x, b.y);
        if (b.follow && data)
            focus = followFocus(b, *data, fps, at / fps, deadZone, picture);
        s.center = clampCenter(focus, b.scale);
        return s;
    };
    // The moments the target changes: each block's start, and its end
    // unless the next one starts soon after, in which case the camera pans
    // straight across instead of zooming out and in again.
    struct Change { double at; int block; };
    QVector<Change> changes;
    const double join = 0.5 * fps;
    for (int i = 0; i < blocks.size(); ++i) {
        changes.append({blocks[i].start, i});
        const double end = blocks[i].start + blocks[i].length;
        if (i + 1 < blocks.size() && blocks[i + 1].start - end < join && blocks[i + 1].start >= end - 1e-9)
            continue;
        changes.append({end, -1});
    }
    CamState from, settled;
    double since = -1e9;
    int current = -1;
    for (const Change &change : changes) {
        if (change.at > time)
            break;
        // Where the camera is as the target changes: it starts from there.
        const CamState goal = target(current, change.at);
        from = since < -1e8 ? goal : mix(from, goal, qMin(1.5, spring((change.at - since) / fps, tension, damping)));
        since = change.at;
        current = change.block;
    }
    if (since < -1e8)
        return out;
    const CamState goal = target(current, time);
    const double progress = spring((time - since) / fps, tension, damping);
    settled = mix(from, goal, progress);
    out.scale = qMax(1.0, settled.scale);
    out.center = clampCenter(settled.center, out.scale);
    out.spot = qBound(0.0, settled.spot, 1.0);
    // The spotlight's region: the block it belongs to (the current one, or
    // the one just left while the dim fades).
    for (int i = blocks.size() - 1; i >= 0; --i)
        if (blocks[i].spotlight && blocks[i].start <= time) {
            const double w = picture.width() / blocks[i].scale, h = picture.height() / blocks[i].scale;
            const QPointF c = toFrame(blocks[i].x, blocks[i].y);
            out.spotRect = QRectF(c.x() - w / 2, c.y() - h / 2, w, h);
            break;
        }
    return out;
}

bool splitBlock(QVector<ZoomBlock> &blocks, int index, double at)
{
    if (index < 0 || index >= blocks.size())
        return false;
    ZoomBlock &b = blocks[index];
    if (at <= b.start + 0.5 || at >= b.start + b.length - 0.5)
        return false;
    ZoomBlock second = b;
    second.start = at;
    second.length = b.start + b.length - at;
    b.length = at - b.start;
    blocks.insert(index + 1, second);
    return true;
}

double nextZoomAmount(double scale)
{
    if (scale < 1.75)
        return 2;
    if (scale < 2.5)
        return 3;
    return 1.5;
}

// ---- Sidecar ---------------------------------------------------------------------

QString sidecarPath(const QString &media) { return media + ".cursor.json"; }

const Sidecar &sidecar(const QString &media)
{
    static QMutex mutex;
    static QHash<QString, std::pair<qint64, Sidecar>> cache;
    static const Sidecar empty;
    if (media.isEmpty())
        return empty;
    const QString path = sidecarPath(media);
    const QFileInfo info(path);
    const qint64 stamp = info.exists() ? info.lastModified().toMSecsSinceEpoch() ^ info.size() : -1;
    QMutexLocker lock(&mutex);
    auto it = cache.find(path);
    if (it != cache.end() && it->first == stamp)
        return it->second;
    Sidecar data;
    if (stamp != -1) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
            data.width = o.value("width").toDouble();
            data.height = o.value("height").toDouble();
            for (const QJsonValue v : o.value("events").toArray()) {
                const QJsonObject e = v.toObject();
                CursorEvent event;
                event.t = e.value("t").toDouble();
                event.x = e.value("x").toDouble(-1);
                event.y = e.value("y").toDouble(-1);
                const QString type = e.value("type").toString("move");
                if (type == "key") {
                    event.kind = 3;
                    event.key = e.value("key").toString();
                    if (!event.key.isEmpty())
                        data.keys.append(event);
                    continue;
                }
                if (event.x < 0 || event.y < 0)
                    continue;
                event.kind = type == "down" ? 1 : type == "up" ? 2 : 0;
                data.moves.append(event);
                if (event.kind == 1)
                    data.clicks.append(event);
            }
            const auto byTime = [](const CursorEvent &a, const CursorEvent &b) { return a.t < b.t; };
            std::stable_sort(data.moves.begin(), data.moves.end(), byTime);
            std::stable_sort(data.clicks.begin(), data.clicks.end(), byTime);
            std::stable_sort(data.keys.begin(), data.keys.end(), byTime);
        }
    }
    if (cache.size() > 64)
        cache.clear();
    it = cache.insert(path, {stamp, data});
    return it->second;
}

bool writeSidecar(const QString &media, const Sidecar &data)
{
    QJsonArray events;
    for (const CursorEvent &e : data.moves)
        events.append(QJsonObject{{"t", e.t}, {"x", e.x}, {"y", e.y}, {"type", e.kind == 1 ? "down" : e.kind == 2 ? "up" : "move"}});
    for (const CursorEvent &e : data.keys)
        events.append(QJsonObject{{"t", e.t}, {"type", "key"}, {"key", e.key}});
    QFile file(sidecarPath(media));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    file.write(QJsonDocument(QJsonObject{{"version", 1}, {"width", data.width}, {"height", data.height}, {"events", events}}).toJson(QJsonDocument::Compact));
    return true;
}

bool cursorAt(const Sidecar &data, double seconds, double smoothing, QPointF *at)
{
    const QVector<CursorEvent> &m = data.moves;
    if (m.isEmpty() || !data.valid() || seconds < m.first().t - 0.001)
        return false;
    const auto lower = [&](double t) {
        return int(std::lower_bound(m.begin(), m.end(), t, [](const CursorEvent &e, double v) { return e.t < v; }) - m.begin());
    };
    QPointF p;
    if (smoothing <= 0.001) {
        const int i = lower(seconds);
        if (i >= m.size()) {
            p = QPointF(m.last().x, m.last().y);
        } else if (i == 0 || m[i].t <= seconds) {
            p = QPointF(m[i].x, m[i].y);
        } else {
            const CursorEvent &a = m[i - 1], &b = m[i];
            const double f = (seconds - a.t) / qMax(1e-9, b.t - a.t);
            p = QPointF(a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f);
        }
    } else {
        // A Gaussian over the path, sampled evenly in time so a burst of
        // events doesn't pull harder than a pause.
        const double sigma = smoothing / 2;
        const int steps = 16;
        double sx = 0, sy = 0, total = 0;
        for (int k = -steps; k <= steps; ++k) {
            const double t = seconds + smoothing * k / steps;
            QPointF q;
            if (!cursorAt(data, t, 0, &q))
                continue;
            const double w = std::exp(-0.5 * std::pow((t - seconds) / sigma, 2));
            sx += q.x() * data.width * w;
            sy += q.y() * data.height * w;
            total += w;
        }
        if (total <= 0)
            return false;
        p = QPointF(sx / total, sy / total);
    }
    *at = QPointF(p.x() / data.width, p.y() / data.height);
    return true;
}

double cursorIdle(const Sidecar &data, double seconds)
{
    const QVector<CursorEvent> &m = data.moves;
    if (m.isEmpty())
        return 0;
    int i = int(std::upper_bound(m.begin(), m.end(), seconds, [](double v, const CursorEvent &e) { return v < e.t; }) - m.begin()) - 1;
    if (i < 0)
        return 0;
    const QPointF here(m[i].x, m[i].y);
    const double still = qMax(2.0, data.height / 400);
    for (int j = i; j >= 0; --j)
        if (std::hypot(m[j].x - here.x(), m[j].y - here.y()) > still || m[j].kind == 1)
            return seconds - m[qMin(j + 1, i)].t;
    return seconds - m.first().t;
}

QVector<ZoomBlock> autoZoomFromEvents(const Sidecar &data, double fps, double scale, double gap)
{
    QVector<ZoomBlock> blocks;
    if (!data.valid() || fps <= 0)
        return blocks;
    // Activity: clicks where they happen, keys where the cursor was.
    struct Act { double t; QPointF at; };
    QVector<Act> acts;
    for (const CursorEvent &c : data.clicks)
        acts.append({c.t, QPointF(c.x / data.width, c.y / data.height)});
    for (const CursorEvent &k : data.keys) {
        QPointF p;
        if (cursorAt(data, k.t, 0, &p))
            acts.append({k.t, p});
    }
    std::sort(acts.begin(), acts.end(), [](const Act &a, const Act &b) { return a.t < b.t; });
    const double lead = 0.5, tail = 1.6, minimum = 1.8;
    int i = 0;
    while (i < acts.size()) {
        int j = i;
        while (j + 1 < acts.size() && acts[j + 1].t - acts[j].t <= gap)
            ++j;
        QPointF sum;
        for (int k = i; k <= j; ++k)
            sum += acts[k].at;
        const QPointF focus = sum / (j - i + 1);
        double from = qMax(0.0, acts[i].t - lead), to = acts[j].t + tail;
        if (to - from < minimum)
            to = from + minimum;
        if (!blocks.isEmpty()) {
            ZoomBlock &last = blocks.last();
            const double lastEnd = (last.start + last.length) / fps;
            if (from < lastEnd) {
                // Overlaps the one before: they become one, centered between.
                last.x = (last.x + focus.x()) / 2;
                last.y = (last.y + focus.y()) / 2;
                last.length = to * fps - last.start;
                i = j + 1;
                continue;
            }
        }
        ZoomBlock b;
        b.start = from * fps;
        b.length = (to - from) * fps;
        b.scale = scale;
        b.x = qBound(0.0, focus.x(), 1.0);
        b.y = qBound(0.0, focus.y(), 1.0);
        blocks.append(b);
        i = j + 1;
    }
    return blocks;
}

QVector<MotionSample> motionSamples(const QVector<QImage> &frames, double step)
{
    QVector<MotionSample> samples;
    for (int i = 1; i < frames.size(); ++i) {
        const QImage &a = frames[i - 1], &b = frames[i];
        MotionSample s;
        s.seconds = i * step;
        if (a.size() != b.size() || a.isNull()) {
            samples.append(s);
            continue;
        }
        const int w = a.width(), h = a.height();
        QVector<int> xs, ys;
        for (int y = 0; y < h; ++y) {
            const uchar *pa = a.constScanLine(y), *pb = b.constScanLine(y);
            for (int x = 0; x < w; ++x)
                if (std::abs(int(pa[x]) - int(pb[x])) > 24) {
                    xs.append(x);
                    ys.append(y);
                }
        }
        s.changed = double(xs.size()) / (double(w) * h);
        if (!xs.isEmpty()) {
            // The middle 90% of what changed, so a stray pixel elsewhere
            // doesn't stretch the box across the screen.
            std::sort(xs.begin(), xs.end());
            std::sort(ys.begin(), ys.end());
            const int lo = int(xs.size() * 0.05), hi = qMax(lo, int(xs.size() * 0.95) - 1);
            s.box = QRectF(double(xs[lo]) / w, double(ys[lo]) / h, double(xs[hi] - xs[lo] + 1) / w, double(ys[hi] - ys[lo] + 1) / h);
        }
        samples.append(s);
    }
    return samples;
}

QVector<ZoomBlock> autoZoomFromMotion(const QVector<MotionSample> &samples, double fps, double maxScale)
{
    // A change counts when it is local: more than a cursor's worth of
    // pixels (the cursor alone moving is a few dozen; it is followed, not
    // zoomed on) and much less than a scroll or a cut.
    struct Hit { double t; QRectF box; };
    QVector<Hit> hits;
    for (const MotionSample &s : samples) {
        // The cursor alone: a tiny box, or a few pixels spread thin over a
        // wider one (where it was and where it went).
        const double fill = s.changed / qMax(1e-9, s.box.width() * s.box.height());
        const bool cursorOnly = (s.box.width() < 0.045 && s.box.height() < 0.07) || (s.changed < 0.003 && fill < 0.35);
        if (s.changed > 0.0004 && s.changed < 0.12 && s.box.width() * s.box.height() < 0.2 && !cursorOnly)
            hits.append({s.seconds, s.box});
    }
    QVector<ZoomBlock> blocks;
    int i = 0;
    while (i < hits.size()) {
        int j = i;
        QRectF area = hits[i].box;
        while (j + 1 < hits.size() && hits[j + 1].t - hits[j].t <= 1.5) {
            ++j;
            area = area.united(hits[j].box);
        }
        // A burst needs a little persistence: one changed sample is often a
        // tooltip or a blinking caret.
        if (j > i || hits[i].box.width() * hits[i].box.height() > 0.01) {
            const double from = qMax(0.0, hits[i].t - 0.6), to = hits[j].t + 1.4;
            ZoomBlock b;
            b.start = from * fps;
            b.length = qMax(1.8, to - from) * fps;
            // Zoom so the area fills about two thirds of the view.
            const double fill = 0.66 / qMax(area.width(), area.height() * 1.0);
            b.scale = std::round(qBound(1.5, fill, maxScale) * 4) / 4;
            b.x = area.center().x();
            b.y = area.center().y();
            if (!blocks.isEmpty() && b.start < blocks.last().start + blocks.last().length) {
                ZoomBlock &last = blocks.last();
                last.length = b.start + b.length - last.start;
                last.x = (last.x + b.x) / 2;
                last.y = (last.y + b.y) / 2;
                last.scale = qMin(last.scale, b.scale);
            } else {
                blocks.append(b);
            }
        }
        i = j + 1;
    }
    return blocks;
}

QVector<ZoomBlock> analyzeMotion(const QString &file, double fps)
{
    VideoDecoder decoder(file, false);
    if (!decoder.isOpen())
        return {};
    const MediaInfo info = MediaInfo::probe(file);
    const double seconds = info.durationUs > 0 ? info.durationUs / 1e6 : 0;
    const double step = 0.25;
    QVector<QImage> frames;
    for (double t = 0; t < seconds; t += step) {
        const QImage image = decoder.frameAt(qint64(t * 1e6), QSize(192, 192));
        if (image.isNull())
            break;
        frames.append(image.convertToFormat(QImage::Format_Grayscale8));
    }
    return autoZoomFromMotion(motionSamples(frames, step), fps);
}

// ---- Compositor hooks --------------------------------------------------------------

void setEditingClip(int clipId) { g_editing = clipId; }
int editingClip() { return g_editing; }

void beforeLayer(const TimelineState &state, const Clip &clip, double time, qint64 frame, QSizeF sequence, double scale,
                 bool preview, Layer &layer, QVector<Layer> *layers)
{
    Q_UNUSED(preview);
    if (layer.size.isEmpty())
        return;
    const QSize pixels = (sequence * scale).toSize().expandedTo(QSize(2, 2));
    const QPointF mid(sequence.width() / 2, sequence.height() / 2);

    if (const Effect *bubble = enabled(clip, "webcamBubble")) {
        const Bubble b = bubbleFor(state, clip, *bubble, time, frame, sequence, layer.size);
        // Crop the picture to the bubble's shape around its middle, then
        // size it so that crop is the bubble.
        const double aspect = layer.size.width() / qMax(1.0, layer.size.height());
        const double want = b.width / qMax(1.0, b.size);
        double cropX = 0, cropY = 0, height = b.size;
        if (aspect > want)
            cropX = (1 - want / aspect) / 2;
        else
            cropY = (1 - aspect / want) / 2;
        height = b.size / (1 - 2 * cropY);
        layer.size = QSizeF(height * aspect, height);
        layer.center = b.center;
        layer.crop = QMarginsF(cropX, cropY, cropX, cropY);
        layer.rotation = 0;
        const QRectF box(cropX, cropY, 1 - 2 * cropX, 1 - 2 * cropY);
        layer.maskRect = box;
        layer.maskFeather = 1;
        layer.maskInvert = false;
        layer.maskOpacity = 1;
        layer.maskRotation = 0;
        layer.maskExpansion = 0;
        if (b.circle) {
            layer.maskShape = 1;
        } else {
            layer.maskShape = 3;
            layer.maskPoints = roundedPoints(QSizeF(b.width, b.size), b.radius);
        }
        // A soft shadow under the bubble.
        const QRectF shape(b.center.x() - b.width / 2, b.center.y() - b.size / 2 + b.size * 0.03, b.width, b.size);
        const QRectF px(shape.x() * scale, shape.y() * scale, shape.width() * scale, shape.height() * scale);
        layers->append(imageLayer(softShadow(pixels, px, (b.circle ? b.size / 2 : b.radius) * scale, b.size * 0.12 * scale,
                                             QColor(0, 0, 0, 150)),
                                  mid, sequence, layer.opacity));
        return;
    }

    if (const Effect *device = enabled(clip, "deviceFrame")) {
        // The picture shrinks so the frame around it fits the sequence.
        const int kind = int(device->param("device", time));
        const QMarginsF m = deviceMargins(kind);
        const double h = layer.size.height();
        const QSizeF outer(layer.size.width() + (m.left() + m.right()) * h, h * (1 + m.top() + m.bottom()) + (kind == 1 ? h * 0.075 : 0));
        double factor = qMin(sequence.width() * 0.96 / outer.width(), sequence.height() * 0.96 / outer.height());
        if (const Effect *canvas = enabled(clip, "screenCanvas"))
            factor = qMin(factor, canvasFit(*canvas, time, sequence, layer.center, outer).factor);
        factor = qMin(1.0, factor);
        layer.size *= factor;
        const double hh = layer.size.height();
        const double shift = ((m.bottom() - m.top()) * hh + (kind == 1 ? hh * 0.075 : 0)) / 2;
        layer.center = QPointF(mid.x() + (m.left() - m.right()) * hh / 2, mid.y() - shift);
    }

    if (const Effect *canvas = enabled(clip, "screenCanvas")) {
        const int kind = int(canvas->param("background", time));
        if (kind == 3) {
            // The recording itself, blurred and covering the frame.
            Layer blurred = layer;
            const double cover = qMax(sequence.width() / layer.size.width(), sequence.height() / layer.size.height()) * 1.1;
            blurred.size = layer.size * cover;
            blurred.center = mid;
            blurred.blur = qMax(1.0, canvas->param("blurAmount", time));
            blurred.maskShape = 0;
            blurred.fx.clear();
            layers->append(blurred);
        } else {
            layers->append(imageLayer(wallpaper(*canvas, time, pixels), mid, sequence));
        }
        if (!enabled(clip, "deviceFrame")) {
            const CanvasFit fit = canvasFit(*canvas, time, sequence, layer.center, layer.size);
            layer.size *= fit.factor;
            layer.center = fit.center;
        }
        const double radius = canvas->param("radius", time);
        const double shadow = qBound(0.0, canvas->param("shadow", time), 100.0) / 100;
        if (shadow > 0.001) {
            const double distance = canvas->param("shadowDistance", time);
            QSizeF outer = layer.size;
            if (const Effect *device = enabled(clip, "deviceFrame")) {
                const QMarginsF m = deviceMargins(int(device->param("device", time)));
                outer = QSizeF(layer.size.width() + (m.left() + m.right()) * layer.size.height(),
                               layer.size.height() * (1 + m.top() + m.bottom()));
            }
            const QRectF box(layer.center.x() - outer.width() / 2, layer.center.y() - outer.height() / 2 + distance, outer.width(),
                             outer.height());
            const QRectF px(box.x() * scale, box.y() * scale, box.width() * scale, box.height() * scale);
            layers->append(imageLayer(softShadow(pixels, px, radius * scale, qMax(1.0, canvas->param("shadowSize", time) * scale),
                                                 QColor(0, 0, 0, 255)),
                                      mid, sequence, shadow * layer.opacity));
        }
        if (radius > 0.5 && layer.maskShape == 0 && !enabled(clip, "deviceFrame")) {
            layer.maskShape = 3;
            layer.maskRect = QRectF(0, 0, 1, 1);
            layer.maskPoints = roundedPoints(layer.size, radius);
            layer.maskFeather = 0.75;
            layer.maskOpacity = 1;
            layer.maskInvert = false;
            layer.maskRotation = 0;
            layer.maskExpansion = 0;
        }
    }
}

void afterLayer(const TimelineState &state, const Clip &clip, double time, qint64 frame, QSizeF sequence, double scale,
                bool preview, const Layer &layer, int first, QVector<Layer> *layers)
{
    if (layer.size.isEmpty())
        return;
    const double fps = state.fps();
    const double seconds = time / fps;
    const QSize pixels = (sequence * scale).toSize().expandedTo(QSize(2, 2));
    const QPointF mid(sequence.width() / 2, sequence.height() / 2);
    auto onLayer = [&](QPointF fraction) {
        return layer.center + QPointF((fraction.x() - 0.5) * layer.size.width(), (fraction.y() - 0.5) * layer.size.height());
    };

    if (const Effect *bubble = enabled(clip, "webcamBubble")) {
        const double border = bubble->param("border", time);
        if (border > 0.1) {
            const Bubble b = bubbleFor(state, clip, *bubble, time, frame, sequence, layer.size);
            const QString color = bubble->strings.value("borderColor", "#ffffff").toString();
            const QSize box = (QSizeF(b.width + 2 * border, b.size + 2 * border) * scale).toSize().expandedTo(QSize(2, 2));
            QImage ring(box, QImage::Format_ARGB32_Premultiplied);
            ring.fill(Qt::transparent);
            QPainter p(&ring);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(QColor(color), border * scale));
            const QRectF r(border * scale / 2, border * scale / 2, box.width() - border * scale, box.height() - border * scale);
            if (b.circle)
                p.drawEllipse(r);
            else
                p.drawRoundedRect(r, (b.radius + border / 2) * scale, (b.radius + border / 2) * scale);
            p.end();
            layers->append(imageLayer(ring, b.center, QSizeF(b.width + 2 * border, b.size + 2 * border), layer.opacity));
        }
    }

    if (const Effect *device = enabled(clip, "deviceFrame")) {
        const QRectF screen((layer.center.x() - layer.size.width() / 2) * scale, (layer.center.y() - layer.size.height() / 2) * scale,
                            layer.size.width() * scale, layer.size.height() * scale);
        layers->append(imageLayer(deviceImage(int(device->param("device", time)), device->param("dark", time) >= 0.5, pixels, screen, scale),
                                  mid, sequence, layer.opacity));
    }

    const Sidecar &data = clip.kind == "media" ? sidecar(clip.path) : Sidecar();
    if (const Effect *cursor = enabled(clip, "cursorFx"); cursor && data.valid()) {
        // Sizes follow the recording: a 100% cursor is as big on the
        // picture as the system's was.
        const double unit = layer.size.height() / qMax(1.0, data.height);
        if (cursor->param("clicks", time) >= 0.5) {
            const double duration = qMax(0.05, cursor->param("clickDuration", time));
            const double size = cursor->param("clickSize", time) * unit * (data.height / 1080.0);
            const QColor color(cursor->strings.value("clickColor", "#ffffff").toString());
            const int style = int(cursor->param("clickStyle", time));
            for (const CursorEvent &c : data.clicks) {
                if (c.t > seconds || c.t < seconds - duration)
                    continue;
                const double progress = (seconds - c.t) / duration;
                const QPointF at = onLayer(QPointF(c.x / data.width, c.y / data.height));
                const int px = qMax(4, int(size * scale));
                layers->append(imageLayer(ringImage(px, color, progress, style), at, QSizeF(size, size), layer.opacity));
            }
        }
        QPointF fraction;
        const double smoothing = qBound(0.0, cursor->param("smoothing", time), 100.0) / 100 * 0.5;
        if (cursor->param("showCursor", time) >= 0.5 && cursorAt(data, seconds, smoothing, &fraction)) {
            const double hideAfter = cursor->param("autoHide", time);
            double alpha = 1;
            if (hideAfter > 0)
                alpha = qBound(0.0, 1 - (cursorIdle(data, seconds) - hideAfter) / 0.3, 1.0);
            if (alpha > 0.01) {
                const int style = int(cursor->param("style", time));
                const double size = 32 * qMax(0.25, cursor->param("cursorSize", time) / 100) * unit * (data.height / 1080.0);
                const QPointF tip = onLayer(fraction);
                // The arrow's tip is its picture's corner; dots center on the point.
                const QPointF center = style <= 1 ? tip + QPointF(size / 2 - size * 3 / 32, size / 2 - size * 2 / 32) : tip;
                layers->append(imageLayer(cursorImage(style, qMax(8, int(size * scale))), center, QSizeF(size, size), alpha * layer.opacity));
            }
        }
    }

    if (const Effect *zoom = enabled(clip, "smartZoom"); zoom && !(preview && editingClip() == clip.id)) {
        const Camera cam = camera(*zoom, time, fps, clip.kind == "media" ? clip.path : QString(), pictureRect(layer, sequence));
        if (cam.spot > 0.001 && !cam.spotRect.isEmpty()) {
            const QRectF region(cam.spotRect.x() * sequence.width(), cam.spotRect.y() * sequence.height(),
                                cam.spotRect.width() * sequence.width(), cam.spotRect.height() * sequence.height());
            const double blur = zoom->param("spotBlur", time);
            if (blur > 0.5) {
                // A blurred copy over the picture, with the region cut out.
                Layer soft = layer;
                soft.blur = blur * cam.spot;
                soft.maskShape = 2;
                soft.maskInvert = true;
                soft.maskFeather = 2;
                soft.maskOpacity = 1;
                soft.maskRotation = 0;
                soft.maskExpansion = 0;
                const QRectF picture = pictureRect(layer, sequence);
                soft.maskRect = QRectF((cam.spotRect.x() - picture.x()) / picture.width(), (cam.spotRect.y() - picture.y()) / picture.height(),
                                       cam.spotRect.width() / picture.width(), cam.spotRect.height() / picture.height());
                layers->append(soft);
            }
            const double dim = qBound(0.0, zoom->param("dim", time), 100.0) / 100;
            QImage shade(pixels, QImage::Format_ARGB32_Premultiplied);
            shade.fill(Qt::transparent);
            QPainter p(&shade);
            p.setRenderHint(QPainter::Antialiasing);
            QPainterPath all;
            all.addRect(QRectF(QPointF(0, 0), QSizeF(pixels)));
            QPainterPath hole;
            const double r = zoom->param("spotRadius", time) * scale;
            hole.addRoundedRect(QRectF(region.x() * scale, region.y() * scale, region.width() * scale, region.height() * scale), r, r);
            p.fillPath(all.subtracted(hole), QColor(0, 0, 0));
            p.end();
            layers->append(imageLayer(shade, mid, sequence, dim * cam.spot));
        }
        if (cam.scale > 1.0001) {
            // The camera: everything this clip drew, scaled about the view's
            // center so that point lands in the middle of the frame.
            const QPointF focus(cam.center.x() * sequence.width(), cam.center.y() * sequence.height());
            for (int i = qMax(0, first); i < layers->size(); ++i) {
                Layer &l = (*layers)[i];
                l.center = (l.center - focus) * cam.scale + mid;
                l.size *= cam.scale;
                l.anchor *= cam.scale;
                l.blur *= cam.scale;
                l.pad *= cam.scale;
            }
        }
    }

    if (const Effect *keys = enabled(clip, "keystrokes"); keys && data.valid() && !data.keys.isEmpty()) {
        const double hold = qMax(0.1, keys->param("hold", time));
        const bool shortcutsOnly = keys->param("shortcutsOnly", time) >= 0.5;
        const CursorEvent *shown = nullptr;
        for (const CursorEvent &k : data.keys) {
            if (k.t > seconds)
                break;
            if (k.t >= seconds - hold && (!shortcutsOnly || hasModifier(k.key)))
                shown = &k;
        }
        if (shown) {
            const double age = seconds - shown->t;
            const double alpha = qBound(0.0, age / 0.08, 1.0) * qBound(0.0, (hold - age) / 0.25, 1.0);
            const double size = keys->param("fontSize", time);
            const QImage image = keystrokeImage(shown->key, int(size), scale);
            const QSizeF box(image.width() / scale, image.height() / scale);
            const double margin = sequence.height() * 0.06;
            const int position = int(keys->param("position", time));
            QPointF at(mid.x(), sequence.height() - margin - box.height() / 2);
            if (position == 1)
                at.setX(margin + box.width() / 2);
            else if (position == 2)
                at.setX(sequence.width() - margin - box.width() / 2);
            else if (position == 3)
                at.setY(margin + box.height() / 2);
            layers->append(imageLayer(image, at, box, alpha * layer.opacity));
        }
    }
}

}
