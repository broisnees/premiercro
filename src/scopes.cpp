#include "scopes.h"

#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

// ---- ScopeSource -----------------------------------------------------------------

ScopeSource *ScopeSource::instance()
{
    static ScopeSource source;
    return &source;
}

void ScopeSource::deliver(const QImage &image)
{
    // Measuring a few hundred pixels across is plenty for a scope and keeps
    // the per-frame work small.
    QImage small = image.width() > 384 ? image.scaledToWidth(384, Qt::SmoothTransformation) : image;
    small = small.convertToFormat(QImage::Format_RGBA8888);
    QMetaObject::invokeMethod(this, [this, small] {
        m_frame = small;
        emit frameChanged();
    }, Qt::QueuedConnection);
}

// ---- Plots ---------------------------------------------------------------------

namespace {

inline int lumaOf(const uchar *px) { return int(0.2126f * px[0] + 0.7152f * px[1] + 0.0722f * px[2] + 0.5f); }

// Hit counts to light: fast at first, then saturating, so both thin
// traces and dense areas read.
inline float glow(int count, float scale) { return 1.0f - std::exp(-count * scale); }

}

QImage ScopeItem::waveform(const QImage &frame, bool rgb, double brightness)
{
    if (frame.isNull())
        return {};
    const int w = frame.width(), h = frame.height();
    const int channels = rgb ? 3 : 1;
    std::vector<int> counts(size_t(channels) * w * 256, 0);
    for (int y = 0; y < h; ++y) {
        const uchar *line = frame.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            const uchar *px = line + x * 4;
            if (rgb) {
                for (int c = 0; c < 3; ++c)
                    ++counts[(size_t(c) * 256 + (255 - px[c])) * w + x];
            } else {
                ++counts[size_t(255 - lumaOf(px)) * w + x];
            }
        }
    }
    QImage plot(w, 256, QImage::Format_RGB32);
    const float scale = float(brightness) * 40.0f / std::max(1, h);
    for (int y = 0; y < 256; ++y) {
        QRgb *out = reinterpret_cast<QRgb *>(plot.scanLine(y));
        for (int x = 0; x < w; ++x) {
            if (rgb) {
                const float r = glow(counts[(0 * 256 + size_t(y)) * w + x], scale);
                const float g = glow(counts[(1 * 256 + size_t(y)) * w + x], scale);
                const float b = glow(counts[(2 * 256 + size_t(y)) * w + x], scale);
                out[x] = qRgb(int(r * 255), int(g * 255), int(b * 255));
            } else {
                const float v = glow(counts[size_t(y) * w + x], scale);
                out[x] = qRgb(int(v * 190), int(v * 255), int(v * 190));
            }
        }
    }
    return plot;
}

QImage ScopeItem::parade(const QImage &frame, double brightness, bool ycbcr)
{
    if (frame.isNull())
        return {};
    const int w = frame.width(), h = frame.height();
    std::vector<int> counts(size_t(3) * w * 256, 0);
    for (int y = 0; y < h; ++y) {
        const uchar *line = frame.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            const uchar *px = line + x * 4;
            int values[3] = {px[0], px[1], px[2]};
            if (ycbcr) {
                const float r = px[0], g = px[1], b = px[2];
                values[0] = lumaOf(px);
                values[1] = std::clamp(int(128 - 0.1146f * r - 0.3854f * g + 0.5f * b), 0, 255);
                values[2] = std::clamp(int(128 + 0.5f * r - 0.4542f * g - 0.0458f * b), 0, 255);
            }
            for (int c = 0; c < 3; ++c)
                ++counts[(size_t(c) * 256 + (255 - values[c])) * w + x];
        }
    }
    // Three columns side by side: red, green, blue.
    QImage plot(w * 3, 256, QImage::Format_RGB32);
    const float scale = float(brightness) * 40.0f / std::max(1, h);
    for (int y = 0; y < 256; ++y) {
        QRgb *out = reinterpret_cast<QRgb *>(plot.scanLine(y));
        for (int c = 0; c < 3; ++c)
            for (int x = 0; x < w; ++x) {
                const float v = glow(counts[(size_t(c) * 256 + y) * w + x], scale);
                const int bright = int(v * 255), soft = int(v * 90);
                if (ycbcr)
                    out[c * w + x] = c == 0 ? qRgb(int(v * 210), int(v * 230), int(v * 210)) : c == 1 ? qRgb(soft, soft + 30 * v, bright)
                                                                                                    : qRgb(bright, soft, soft + 30 * v);
                else
                    out[c * w + x] = c == 0 ? qRgb(bright, soft, soft) : c == 1 ? qRgb(soft, bright, soft) : qRgb(soft, soft + 40 * v, bright);
            }
    }
    return plot;
}

QImage ScopeItem::vectorscope(const QImage &frame, double brightness)
{
    if (frame.isNull())
        return {};
    std::vector<int> counts(256 * 256, 0);
    for (int y = 0; y < frame.height(); ++y) {
        const uchar *line = frame.constScanLine(y);
        for (int x = 0; x < frame.width(); ++x) {
            const float r = line[x * 4] / 255.0f, g = line[x * 4 + 1] / 255.0f, b = line[x * 4 + 2] / 255.0f;
            const float cb = -0.1146f * r - 0.3854f * g + 0.5f * b;
            const float cr = 0.5f * r - 0.4542f * g - 0.0458f * b;
            const int px = std::clamp(int(128 + cb * 254), 0, 255);
            const int py = std::clamp(int(128 - cr * 254), 0, 255);
            ++counts[size_t(py) * 256 + px];
        }
    }
    QImage plot(256, 256, QImage::Format_RGB32);
    const float scale = float(brightness) * 600.0f / std::max(1, frame.width() * frame.height());
    for (int y = 0; y < 256; ++y) {
        QRgb *out = reinterpret_cast<QRgb *>(plot.scanLine(y));
        for (int x = 0; x < 256; ++x) {
            const float v = glow(counts[size_t(y) * 256 + x], scale);
            out[x] = qRgb(int(v * 200), int(v * 255), int(v * 200));
        }
    }
    return plot;
}

QVector<int> ScopeItem::histogram(const QImage &frame, int channel)
{
    QVector<int> bins(256, 0);
    for (int y = 0; y < frame.height(); ++y) {
        const uchar *line = frame.constScanLine(y);
        for (int x = 0; x < frame.width(); ++x)
            ++bins[channel == 3 ? lumaOf(line + x * 4) : line[x * 4 + channel]];
    }
    return bins;
}

// ---- ScopeItem -------------------------------------------------------------------

ScopeItem::ScopeItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    setFillColor(Qt::black);
    connect(ScopeSource::instance(), &ScopeSource::frameChanged, this, [this] {
        if (isVisible())
            rebuild();
    });
}

ScopeItem::~ScopeItem()
{
    if (m_viewing)
        ScopeSource::instance()->removeViewer();
}

void ScopeItem::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickPaintedItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged || change == ItemSceneChange) {
        const bool viewing = isVisible() && window();
        if (viewing != m_viewing) {
            m_viewing = viewing;
            viewing ? ScopeSource::instance()->addViewer() : ScopeSource::instance()->removeViewer();
            if (viewing)
                rebuild();
        }
    }
}

void ScopeItem::setMode(const QString &mode)
{
    if (mode == m_mode)
        return;
    m_mode = mode;
    emit modeChanged();
    rebuild();
}

void ScopeItem::setBrightness(double value)
{
    value = std::clamp(value, 0.1, 8.0);
    if (qFuzzyCompare(value, m_brightness))
        return;
    m_brightness = value;
    emit brightnessChanged();
    rebuild();
}

void ScopeItem::rebuild()
{
    const QImage frame = ScopeSource::instance()->frame();
    const bool had = !m_plot.isNull();
    if (m_mode == "histogram") {
        for (int c = 0; c < 4; ++c)
            m_hist[c] = histogram(frame, c);
        m_plot = frame.isNull() ? QImage() : QImage(1, 1, QImage::Format_RGB32);
    } else if (m_mode == "parade" || m_mode == "paradeYuv") {
        m_plot = parade(frame, m_brightness, m_mode == "paradeYuv");
    } else if (m_mode == "vectorscope") {
        m_plot = vectorscope(frame, m_brightness);
    } else {
        m_plot = waveform(frame, m_mode == "waveformRgb", m_brightness);
    }
    if (had != !m_plot.isNull())
        emit hasFrameChanged();
    update();
}

void ScopeItem::paintGraticule(QPainter *painter, const QRectF &area)
{
    QFont font = painter->font();
    font.setPixelSize(9);
    painter->setFont(font);
    for (int ire = 0; ire <= 100; ire += 10) {
        const double y = area.bottom() - area.height() * ire / 100.0;
        painter->setPen(QPen(QColor(255, 255, 255, ire % 50 == 0 ? 70 : 32), 1));
        painter->drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        if (ire % 20 == 0) {
            painter->setPen(QColor(200, 200, 200, 170));
            painter->drawText(QRectF(0, y - 7, area.left() - 5, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(ire));
        }
    }
}

void ScopeItem::paintVectorscope(QPainter *painter, const QRectF &bounds)
{
    const double side = std::min(bounds.width(), bounds.height());
    const QRectF area(bounds.center().x() - side / 2, bounds.center().y() - side / 2, side, side);
    painter->drawImage(area, m_plot);
    const QPointF center = area.center();
    const double radius = side / 2;
    painter->setPen(QPen(QColor(255, 255, 255, 60), 1));
    painter->setBrush(Qt::NoBrush);
    painter->drawEllipse(center, radius, radius);
    painter->drawEllipse(center, radius * 0.5, radius * 0.5);
    painter->drawLine(QPointF(area.left(), center.y()), QPointF(area.right(), center.y()));
    painter->drawLine(QPointF(center.x(), area.top()), QPointF(center.x(), area.bottom()));
    // Targets for 75% color bars, and the skin tone line.
    struct Target { const char *name; double r, g, b; };
    const Target targets[] = {{"R", 0.75, 0, 0}, {"Mg", 0.75, 0, 0.75}, {"B", 0, 0, 0.75},
                              {"Cy", 0, 0.75, 0.75}, {"G", 0, 0.75, 0}, {"Yl", 0.75, 0.75, 0}};
    auto place = [&](double r, double g, double b) {
        const double cb = -0.1146 * r - 0.3854 * g + 0.5 * b, cr = 0.5 * r - 0.4542 * g - 0.0458 * b;
        return QPointF(center.x() + cb * 2 * radius * 254 / 256, center.y() - cr * 2 * radius * 254 / 256);
    };
    QFont font = painter->font();
    font.setPixelSize(9);
    painter->setFont(font);
    for (const Target &t : targets) {
        const QPointF p = place(t.r, t.g, t.b);
        painter->setPen(QPen(QColor(int(t.r * 340), int(t.g * 340), int(t.b * 340), 200), 1));
        painter->drawRect(QRectF(p.x() - 5, p.y() - 5, 10, 10));
        painter->drawText(QRectF(p.x() + 6, p.y() - 12, 24, 12), Qt::AlignLeft | Qt::AlignVCenter, t.name);
    }
    const QPointF skin = place(0.87, 0.63, 0.50);
    const QPointF direction = (skin - center) / std::max(1e-6, std::hypot(skin.x() - center.x(), skin.y() - center.y()));
    painter->setPen(QPen(QColor(230, 180, 140, 110), 1, Qt::DashLine));
    painter->drawLine(center, center + direction * radius);
}

void ScopeItem::paintHistogram(QPainter *painter, const QRectF &area)
{
    // Ignore the very ends when scaling, so a clipped sky doesn't flatten
    // everything else.
    int peak = 1;
    for (int c = 0; c < 4; ++c)
        for (int i = 2; i < 254 && i < m_hist[c].size(); ++i)
            peak = std::max(peak, m_hist[c][i]);
    const QColor colors[4] = {QColor(230, 70, 70, 150), QColor(70, 210, 90, 150), QColor(80, 130, 240, 150), QColor(230, 230, 230, 90)};
    painter->setCompositionMode(QPainter::CompositionMode_Plus);
    for (int c = 0; c < 4; ++c) {
        if (m_hist[c].size() != 256)
            continue;
        QPainterPath path;
        path.moveTo(area.left(), area.bottom());
        for (int i = 0; i < 256; ++i) {
            const double x = area.left() + area.width() * i / 255.0;
            const double height = std::min(1.0, double(m_hist[c][i]) / peak) * area.height() * 0.95;
            path.lineTo(x, area.bottom() - height);
        }
        path.lineTo(area.right(), area.bottom());
        path.closeSubpath();
        painter->fillPath(path, colors[c]);
    }
    painter->setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter->setPen(QPen(QColor(255, 255, 255, 40), 1));
    for (int i = 1; i < 4; ++i) {
        const double x = area.left() + area.width() * i / 4;
        painter->drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
    }
}

void ScopeItem::paint(QPainter *painter)
{
    const QRectF bounds = boundingRect();
    if (m_plot.isNull())
        return;
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    if (m_mode == "vectorscope") {
        paintVectorscope(painter, bounds.adjusted(8, 8, -8, -8));
        return;
    }
    const QRectF area = bounds.adjusted(30, 10, -10, -10);
    if (m_mode == "histogram") {
        paintHistogram(painter, area);
        return;
    }
    painter->drawImage(area, m_plot);
    paintGraticule(painter, area);
    if (m_mode == "parade" || m_mode == "paradeYuv") {
        painter->setPen(QPen(QColor(255, 255, 255, 50), 1));
        for (int i = 1; i < 3; ++i) {
            const double x = area.left() + area.width() * i / 3;
            painter->drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        }
    }
}
