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

QImage ScopeItem::parade(const QImage &frame, double brightness)
{
    if (frame.isNull())
        return {};
    const int w = frame.width(), h = frame.height();
    std::vector<int> counts(size_t(3) * w * 256, 0);
    for (int y = 0; y < h; ++y) {
        const uchar *line = frame.constScanLine(y);
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c)
                ++counts[(size_t(c) * 256 + (255 - line[x * 4 + c])) * w + x];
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
