#include "scopes.h"

#include <QElapsedTimer>
#include <QMetaObject>
#include <QThread>
#include <QThreadPool>
#include <mutex>
#include <QPainter>
#include <QPainterPath>
#include <QScopeGuard>
#include <algorithm>
#include <cmath>

// ---- ScopeSource -----------------------------------------------------------------

struct ScopeSource::Feed {
    std::mutex mutex;
    std::function<void()> waiting;
    bool running = false;
};

ScopeSource::ScopeSource()
    : m_feed(std::make_shared<Feed>())
{
}

ScopeSource *ScopeSource::instance()
{
    static ScopeSource source;
    return &source;
}

void ScopeSource::deliver(const QImage &image, const QRectF &covered)
{
    // Measuring a few hundred pixels across is plenty for a scope and keeps
    // the per-frame work small.
    QImage small = image.width() > 384 ? image.scaledToWidth(384, Qt::SmoothTransformation) : image;
    small = small.convertToFormat(QImage::Format_RGBA8888);
    QMetaObject::invokeMethod(this, [this, small, image, covered] {
        m_frame = small;
        m_covered = covered.isValid() ? covered : QRectF(0, 0, 1, 1);
        // The full picture only while an eyedropper waits for a click.
        m_full = m_purpose.isEmpty() ? QImage() : image;
        emit frameChanged();
        if (m_pending && !m_purpose.isEmpty())
            pick(m_pendingAt.x(), m_pendingAt.y(), m_pendingRadius);
    }, Qt::QueuedConnection);
}

QThreadPool *ScopeSource::pool()
{
    // Two threads: the readback's crop and scale, and the plots (a panel
    // holds up to four), each one job at a time. Made on first use, after
    // the ScopeSource singleton, so it is destroyed (waiting for its jobs)
    // before the source the jobs post to.
    static QThreadPool scopes;
    static const bool setUp = [] {
        scopes.setMaxThreadCount(2);
        scopes.setObjectName("scopes");
        return true;
    }();
    Q_UNUSED(setUp);
    return &scopes;
}

void ScopeSource::deliverLater(std::function<void()> job)
{
    QThreadPool *threads = pool();
    const std::shared_ptr<Feed> feed = m_feed;
    {
        std::lock_guard lock(feed->mutex);
        if (feed->running) {
            feed->waiting = std::move(job);
            return;
        }
        feed->running = true;
    }
    threads->start([feed, job = std::move(job)]() mutable {
        for (;;) {
            job();
            std::lock_guard lock(feed->mutex);
            if (!feed->waiting) {
                feed->running = false;
                return;
            }
            job = std::move(feed->waiting);
            feed->waiting = nullptr;
        }
    });
}

// ---- Eyedroppers and Auto ----------------------------------------------------------

void ScopeSource::startPick(const QString &purpose)
{
    if (purpose.isEmpty()) {
        cancelPick();
        return;
    }
    if (m_purpose.isEmpty())
        addViewer(); // keep the copy fresh while I wait for the click
    m_purpose = purpose;
    m_pending = false;
    emit pickingChanged();
}

void ScopeSource::cancelPick()
{
    if (m_purpose.isEmpty())
        return;
    m_purpose.clear();
    m_pending = false;
    m_full = QImage();
    removeViewer();
    emit pickingChanged();
}

void ScopeSource::pick(double x, double y, int radius)
{
    if (m_purpose.isEmpty())
        return;
    const QImage &from = radius >= 0 && !m_full.isNull() ? m_full : m_frame;
    if (from.isNull() || (radius >= 0 && m_full.isNull())) {
        // The full picture comes with the next frame read back.
        m_pending = true;
        m_pendingAt = QPointF(x, y);
        m_pendingRadius = radius;
        return;
    }
    // (x, y) is across the whole frame; the copy may hold only the part on
    // screen (zoomed in).
    const double u = m_covered.width() > 0 ? (x - m_covered.x()) / m_covered.width() : x;
    const double v = m_covered.height() > 0 ? (y - m_covered.y()) / m_covered.height() : y;
    const QString purpose = m_purpose;
    const QColor color = radius >= 0 ? samplePixels(from, u, v, radius) : sample(from, u, v, 2);
    m_purpose.clear();
    m_pending = false;
    m_full = QImage();
    removeViewer();
    emit pickingChanged();
    emit picked(purpose, color);
}

QColor ScopeSource::sample(const QImage &frame, double x, double y, int radius)
{
    if (frame.isNull())
        return {};
    const int cx = std::clamp(int(x * frame.width()), 0, frame.width() - 1);
    const int cy = std::clamp(int(y * frame.height()), 0, frame.height() - 1);
    double sum[3] = {0, 0, 0};
    int count = 0;
    for (int py = std::max(0, cy - radius); py <= std::min(frame.height() - 1, cy + radius); ++py) {
        const uchar *line = frame.constScanLine(py);
        for (int px = std::max(0, cx - radius); px <= std::min(frame.width() - 1, cx + radius); ++px) {
            for (int c = 0; c < 3; ++c)
                sum[c] += line[px * 4 + c];
            ++count;
        }
    }
    return QColor::fromRgbF(float(sum[0] / count / 255), float(sum[1] / count / 255), float(sum[2] / count / 255));
}

QColor ScopeSource::samplePixels(const QImage &frame, double x, double y, int radius)
{
    if (frame.isNull())
        return {};
    const int cx = std::clamp(int(x * frame.width()), 0, frame.width() - 1);
    const int cy = std::clamp(int(y * frame.height()), 0, frame.height() - 1);
    double sum[3] = {0, 0, 0};
    int count = 0;
    for (int py = std::max(0, cy - radius); py <= std::min(frame.height() - 1, cy + radius); ++py)
        for (int px = std::max(0, cx - radius); px <= std::min(frame.width() - 1, cx + radius); ++px) {
            const QColor c = frame.pixelColor(px, py);
            sum[0] += c.redF();
            sum[1] += c.greenF();
            sum[2] += c.blueF();
            ++count;
        }
    return QColor::fromRgbF(float(sum[0] / count), float(sum[1] / count), float(sum[2] / count));
}

QVariantMap ScopeSource::levelsOf(const QImage &frame)
{
    if (frame.isNull())
        return {};
    const QVector<int> bins = ScopeItem::histogram(frame, 3);
    const qint64 total = qint64(frame.width()) * frame.height();
    auto point = [&](double fraction) {
        qint64 seen = 0;
        for (int i = 0; i < 256; ++i) {
            seen += bins[i];
            if (seen > total * fraction)
                return i / 255.0;
        }
        return 1.0;
    };
    return {{"low", point(0.005)}, {"high", point(0.995)}, {"median", point(0.5)}};
}

// ---- Plots ---------------------------------------------------------------------

namespace {

inline int lumaOf(const uchar *px) { return int(0.2126f * px[0] + 0.7152f * px[1] + 0.0722f * px[2] + 0.5f); }

// Hit counts to light: fast at first, then saturating, so both thin
// traces and dense areas read.
inline float glow(int count, float scale) { return 1.0f - std::exp(-count * scale); }

// Where a level lands on a waveform: 256 rows for 0..1 when clamped, 358
// for -0.2..1.2 when not, the top row highest.
struct Rows {
    int count;
    float top, bottom;
    explicit Rows(bool clamp) : count(clamp ? 256 : 358), top(clamp ? 1.0f : 1.2f), bottom(clamp ? 0.0f : -0.2f) {}
    int at(float v) const
    {
        v = std::clamp(v, bottom, top);
        return std::clamp(int(std::lround((top - v) / (top - bottom) * (count - 1))), 0, count - 1);
    }
};

}

void ScopeItem::weights(const QString &colorspace, float &kr, float &kb)
{
    if (colorspace == "rec601") {
        kr = 0.299f;
        kb = 0.114f;
    } else if (colorspace == "rec2100") {
        kr = 0.2627f;
        kb = 0.0593f;
    } else {
        kr = 0.2126f;
        kb = 0.0722f;
    }
}

QImage ScopeItem::waveform(const QImage &frame, bool rgb, double brightness)
{
    Options options;
    options.brightness = brightness;
    return waveform(frame, rgb ? "rgb" : "luma", options);
}

QImage ScopeItem::waveform(const QImage &frame, const QString &type, const Options &options)
{
    if (frame.isNull())
        return {};
    const int w = frame.width(), h = frame.height();
    const Rows rows(options.clamp);
    float kr, kb;
    weights(options.colorspace, kr, kb);
    const float kg = 1 - kr - kb;
    // Planes: red, green, blue for RGB; luma, then chroma for YC.
    const bool rgb = type == "rgb", yc = type == "yc";
    const int planes = rgb ? 3 : yc ? 2 : 1;
    std::vector<int> counts(size_t(planes) * w * rows.count, 0);
    auto hit = [&](int plane, float v, int x) { ++counts[(size_t(plane) * rows.count + rows.at(v)) * w + x]; };
    for (int y = 0; y < h; ++y) {
        const uchar *line = frame.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            const uchar *px = line + x * 4;
            const float r = px[0] / 255.0f, g = px[1] / 255.0f, b = px[2] / 255.0f;
            if (rgb) {
                hit(0, r, x);
                hit(1, g, x);
                hit(2, b, x);
                continue;
            }
            const float luma = kr * r + kg * g + kb * b;
            hit(0, luma, x);
            if (yc) {
                // The composite signal: luma with the chroma subcarrier's
                // swing above and below it.
                const float u = 0.492f * (b - luma), v = 0.877f * (r - luma);
                const float chroma = std::hypot(u, v);
                hit(1, luma + chroma, x);
                hit(1, luma - chroma, x);
            }
        }
    }
    QImage plot(w, rows.count, QImage::Format_RGB32);
    const float scale = float(options.brightness) * 40.0f / std::max(1, h);
    for (int y = 0; y < rows.count; ++y) {
        QRgb *out = reinterpret_cast<QRgb *>(plot.scanLine(y));
        for (int x = 0; x < w; ++x) {
            auto at = [&](int plane) { return glow(counts[(size_t(plane) * rows.count + y) * w + x], scale); };
            if (rgb) {
                out[x] = qRgb(int(at(0) * 255), int(at(1) * 255), int(at(2) * 255));
            } else if (yc) {
                const float l = at(0), c = at(1);
                out[x] = qRgb(int(std::min(255.0f, l * 190 + c * 60)), int(std::min(255.0f, l * 255 + c * 120)),
                              int(std::min(255.0f, l * 190 + c * 255)));
            } else if (type == "ycNoChroma") {
                const float l = at(0);
                out[x] = qRgb(int(l * 210), int(l * 225), int(l * 255));
            } else {
                const float v = at(0);
                out[x] = qRgb(int(v * 190), int(v * 255), int(v * 190));
            }
        }
    }
    return plot;
}

QImage ScopeItem::parade(const QImage &frame, double brightness, bool ycbcr)
{
    Options options;
    options.brightness = brightness;
    if (ycbcr)
        options.paradeType = "yuv";
    return parade(frame, options);
}

QImage ScopeItem::parade(const QImage &frame, const Options &options)
{
    if (frame.isNull())
        return {};
    const int w = frame.width(), h = frame.height();
    const Rows rows(options.clamp);
    const bool yuv = options.paradeType.startsWith("yuv"), white = options.paradeType.endsWith("White");
    float kr, kb;
    weights(options.colorspace, kr, kb);
    const float kg = 1 - kr - kb;
    std::vector<int> counts(size_t(3) * w * rows.count, 0);
    for (int y = 0; y < h; ++y) {
        const uchar *line = frame.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            const float r = line[x * 4] / 255.0f, g = line[x * 4 + 1] / 255.0f, b = line[x * 4 + 2] / 255.0f;
            float v[3] = {r, g, b};
            if (yuv) {
                // Y, then Cb and Cr centered on the middle of the scale.
                const float luma = kr * r + kg * g + kb * b;
                v[0] = luma;
                v[1] = (b - luma) / (2 * (1 - kb)) + 0.5f;
                v[2] = (r - luma) / (2 * (1 - kr)) + 0.5f;
            }
            for (int c = 0; c < 3; ++c)
                ++counts[(size_t(c) * rows.count + rows.at(v[c])) * w + x];
        }
    }
    // Three columns side by side: red, green, blue or Y, Cb, Cr.
    QImage plot(w * 3, rows.count, QImage::Format_RGB32);
    const float scale = float(options.brightness) * 40.0f / std::max(1, h);
    for (int y = 0; y < rows.count; ++y) {
        QRgb *out = reinterpret_cast<QRgb *>(plot.scanLine(y));
        for (int c = 0; c < 3; ++c)
            for (int x = 0; x < w; ++x) {
                const float v = glow(counts[(size_t(c) * rows.count + y) * w + x], scale);
                const int bright = int(v * 255), soft = int(v * 90);
                QRgb color;
                if (white)
                    color = qRgb(int(v * 225), int(v * 225), int(v * 225));
                else if (yuv)
                    color = c == 0 ? qRgb(int(v * 200), int(v * 230), int(v * 200))
                          : c == 1 ? qRgb(soft, int(soft + 60 * v), bright)
                                   : qRgb(bright, int(soft + 30 * v), soft);
                else
                    color = c == 0 ? qRgb(bright, soft, soft) : c == 1 ? qRgb(soft, bright, soft) : qRgb(soft, int(soft + 40 * v), bright);
                out[c * w + x] = color;
            }
    }
    return plot;
}

QImage ScopeItem::vectorscope(const QImage &frame, double brightness)
{
    Options options;
    options.brightness = brightness;
    return vectorscope(frame, false, options);
}

QImage ScopeItem::vectorscope(const QImage &frame, bool hls, const Options &options)
{
    if (frame.isNull())
        return {};
    float kr, kb;
    weights(options.colorspace, kr, kb);
    const float kg = 1 - kr - kb;
    // HLS puts red where the YUV scope does, hue turning counterclockwise.
    const float redAngle = std::atan2(0.5f, -kr / (2 * (1 - kb)));
    std::vector<int> counts(256 * 256, 0);
    for (int y = 0; y < frame.height(); ++y) {
        const uchar *line = frame.constScanLine(y);
        for (int x = 0; x < frame.width(); ++x) {
            const float r = line[x * 4] / 255.0f, g = line[x * 4 + 1] / 255.0f, b = line[x * 4 + 2] / 255.0f;
            float cx, cy;
            if (hls) {
                // Hue around, HLS saturation out from the middle.
                const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
                const float l = (mx + mn) / 2;
                const float s = d < 1e-6f ? 0.0f : std::min(1.0f, d / std::max(1e-6f, 1 - std::abs(2 * l - 1)));
                float hue = 0;
                if (d >= 1e-6f) {
                    if (mx == r)
                        hue = std::fmod((g - b) / d + 6, 6.0f);
                    else if (mx == g)
                        hue = (b - r) / d + 2;
                    else
                        hue = (r - g) / d + 4;
                    hue /= 6;
                }
                const float a = redAngle + hue * 2 * float(M_PI);
                cx = std::cos(a) * s * 0.5f;
                cy = std::sin(a) * s * 0.5f;
            } else {
                const float luma = kr * r + kg * g + kb * b;
                cx = (b - luma) / (2 * (1 - kb));
                cy = (r - luma) / (2 * (1 - kr));
            }
            const int px = std::clamp(int(128 + cx * 254), 0, 255);
            const int py = std::clamp(int(128 - cy * 254), 0, 255);
            ++counts[size_t(py) * 256 + px];
        }
    }
    QImage plot(256, 256, QImage::Format_RGB32);
    const float scale = float(options.brightness) * 600.0f / std::max(1, frame.width() * frame.height());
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

QVector<int> ScopeItem::histogram(const QImage &frame, int channel, const QString &colorspace)
{
    if (channel != 3)
        return histogram(frame, channel);
    float kr, kb;
    weights(colorspace, kr, kb);
    const float kg = 1 - kr - kb;
    QVector<int> bins(256, 0);
    for (int y = 0; y < frame.height(); ++y) {
        const uchar *line = frame.constScanLine(y);
        for (int x = 0; x < frame.width(); ++x) {
            const uchar *px = line + x * 4;
            ++bins[std::clamp(int(kr * px[0] + kg * px[1] + kb * px[2] + 0.5f), 0, 255)];
        }
    }
    return bins;
}

// ---- ScopeItem -------------------------------------------------------------------

ScopeItem::ScopeItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
    , m_plotter([this](Plot &&plot) {
        // A finished plot: swapping it in is all the GUI thread does.
        QElapsedTimer clock;
        clock.start();
        const bool had = !m_shown.image.isNull();
        m_shown = std::move(plot);
        if (had != !m_shown.image.isNull())
            emit hasFrameChanged();
        update();
        ScopeSource::s_guiNs += clock.nsecsElapsed();
    })
{
    setAntialiasing(true);
    setFillColor(Qt::black);
    // Premiere shows -20 to 120 IRE until Clamp Signal is on.
    m_options.clamp = false;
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

void ScopeItem::setParadeType(const QString &type)
{
    if (type == m_options.paradeType)
        return;
    m_options.paradeType = type;
    emit optionsChanged();
    rebuild();
}

void ScopeItem::setColorspace(const QString &space)
{
    if (space == m_options.colorspace)
        return;
    m_options.colorspace = space;
    emit optionsChanged();
    rebuild();
}

void ScopeItem::setScale(const QString &scale)
{
    if (scale == m_scale)
        return;
    m_scale = scale;
    emit optionsChanged();
    rebuild();
    update();
}

void ScopeItem::setClamp(bool on)
{
    if (on == m_options.clamp)
        return;
    m_options.clamp = on;
    emit optionsChanged();
    rebuild();
}

ScopeItem::Plot ScopeItem::compute(const Request &request)
{
    ++ScopeSource::s_plots;
    const QImage &frame = request.frame;
    const QString &mode = request.mode;
    const Options &options = request.options;
    Plot plot;
    plot.mode = mode;
    plot.options = options;
    if (mode == "histogram") {
        for (int c = 0; c < 4; ++c)
            plot.hist[c] = histogram(frame, c, options.colorspace);
        plot.image = frame.isNull() ? QImage() : QImage(1, 1, QImage::Format_RGB32);
    } else if (mode == "parade" || mode == "paradeYuv") {
        // The monitors' Display Mode asks for YCbCr Parade by name.
        Options built = options;
        if (mode == "paradeYuv" && !built.paradeType.startsWith("yuv"))
            built.paradeType = "yuv";
        plot.image = parade(frame, built);
        plot.options = built; // the labels name the columns drawn: Y Cb Cr here
    } else if (mode == "vectorscope" || mode == "vectorscopeHls") {
        plot.image = vectorscope(frame, mode == "vectorscopeHls", options);
    } else {
        const QString type = mode == "waveformRgb" ? "rgb" : mode == "waveformYc" ? "yc"
                           : mode == "waveformYcNoChroma" ? "ycNoChroma" : "luma";
        plot.image = waveform(frame, type, options);
    }
    if (!plot.image.isNull() && request.device.isValid() && !request.size.isEmpty()) {
        // The finished picture, drawn as the item's own paint would be:
        // same device size, transform, hints and font, over the fill color.
        plot.view = QImage(request.device, QImage::Format_ARGB32_Premultiplied);
        plot.view.setDevicePixelRatio(request.devicePixelRatio);
        plot.view.fill(Qt::black);
        QPainter painter(&plot.view);
        painter.setRenderHints(request.hints);
        painter.setTransform(request.transform);
        painter.setFont(request.font);
        draw(&painter, QRectF(QPointF(0, 0), request.size), plot, request.scale);
    }
    plot.drawn = request;
    plot.drawn.frame = QImage(); // not kept: the plot no longer needs it
    return plot;
}

struct ScopeItem::Plotter::State {
    // Touched only on the thread that owns the Plotter.
    std::function<void(Plot &&)> ready;
    bool alive = true;
    bool running = false;
    bool queued = false;
    Request next;
};

ScopeItem::Plotter::Plotter(std::function<void(Plot &&)> ready)
    : m_state(std::make_shared<State>())
{
    m_state->ready = std::move(ready);
}

ScopeItem::Plotter::~Plotter()
{
    // A plot still building lands on a dead owner: drop it.
    m_state->alive = false;
    m_state->ready = nullptr;
}

bool ScopeItem::Plotter::busy() const
{
    return m_state->running;
}

void ScopeItem::Plotter::request(const Request &request)
{
    if (m_state->running) {
        // Replaces any request already waiting: only the newest is built.
        m_state->queued = true;
        m_state->next = request;
        return;
    }
    start(m_state, request);
}

void ScopeItem::Plotter::start(const std::shared_ptr<State> &state, const Request &request)
{
    state->running = true;
    QObject *home = ScopeSource::instance(); // lives on the GUI thread and outlives the pool
    ScopeSource::pool()->start([state, request, home] {
        ScopeItem::Plot plot = ScopeItem::compute(request);
        plot.thread = QThread::currentThread();
        QMetaObject::invokeMethod(home, [state, plot = std::move(plot)]() mutable {
            state->running = false;
            if (!state->alive)
                return;
            if (state->queued) {
                state->queued = false;
                start(state, std::exchange(state->next, Request{}));
            }
            // Shown even when a newer one is on its way, so a steady
            // stream of frames still moves the scope.
            state->ready(std::move(plot));
        }, Qt::QueuedConnection);
    });
}

void ScopeItem::rebuild()
{
    // Hidden, nothing is built; showing the scope again rebuilds it.
    if (!m_viewing)
        return;
    QElapsedTimer clock;
    clock.start();
    Request request = m_painted; // how to draw the picture, once the item has painted
    request.frame = ScopeSource::instance()->frame();
    request.mode = m_mode;
    request.options = m_options;
    request.options.brightness = m_brightness;
    request.scale = m_scale;
    request.size = size();
    m_asked = request;
    m_asked.frame = QImage();
    m_redrawPosted = false;
    m_plotter.request(request);
    ScopeSource::s_guiNs += clock.nsecsElapsed();
}

void ScopeItem::paintGraticule(QPainter *painter, const QRectF &area, const Plot &plot, const QString &scale)
{
    QFont font = painter->font();
    font.setPixelSize(9);
    painter->setFont(font);
    const Rows rows(plot.options.clamp);
    const double span = rows.top - rows.bottom;
    auto yFor = [&](double level) { return area.top() + area.height() * (rows.top - level) / span; };
    const int lowest = plot.options.clamp ? 0 : -20, highest = plot.options.clamp ? 100 : 120;
    for (int ire = lowest; ire <= highest; ire += 10) {
        const double y = yFor(ire / 100.0);
        painter->setPen(QPen(QColor(255, 255, 255, ire % 50 == 0 ? 70 : 32), 1));
        painter->drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        if (ire % 20 == 0) {
            painter->setPen(QColor(200, 200, 200, 170));
            painter->drawText(QRectF(0, y - 7, area.left() - 5, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(ire));
        }
    }
    // The code values on the right: 8-bit or float.
    painter->setPen(QColor(170, 170, 170, 150));
    for (int quarter = 0; quarter <= 4; ++quarter) {
        const double level = quarter / 4.0;
        const QString text = scale == "float" ? QString::number(level, 'f', 2) : QString::number(int(std::lround(level * 255)));
        painter->drawText(QRectF(area.right() + 4, yFor(level) - 7, 40, 14), Qt::AlignLeft | Qt::AlignVCenter, text);
    }
}

void ScopeItem::paintVectorscope(QPainter *painter, const QRectF &bounds, const Plot &plot)
{
    const double side = std::min(bounds.width(), bounds.height());
    const QRectF area(bounds.center().x() - side / 2, bounds.center().y() - side / 2, side, side);
    painter->drawImage(area, plot.image);
    const QPointF center = area.center();
    const double radius = side / 2;
    float kr, kb;
    weights(plot.options.colorspace, kr, kb);
    const float kg = 1 - kr - kb;
    QFont font = painter->font();
    font.setPixelSize(9);
    painter->setFont(font);
    painter->setBrush(Qt::NoBrush);
    if (plot.mode == "vectorscopeHls") {
        // A hue ring around the edge, saturation rings every quarter.
        const double redAngle = std::atan2(0.5, -kr / (2 * (1 - kb)));
        for (int i = 0; i < 72; ++i) {
            const double a0 = redAngle + i * 2 * M_PI / 72, a1 = redAngle + (i + 1) * 2 * M_PI / 72;
            painter->setPen(QPen(QColor::fromHsvF(float(i / 72.0), 0.8f, 0.85f, 0.9f), 4, Qt::SolidLine, Qt::FlatCap));
            painter->drawLine(center + QPointF(std::cos(a0), -std::sin(a0)) * (radius - 2),
                              center + QPointF(std::cos(a1), -std::sin(a1)) * (radius - 2));
        }
        painter->setPen(QPen(QColor(255, 255, 255, 50), 1));
        for (const double fraction : {0.25, 0.5, 0.75})
            painter->drawEllipse(center, radius * fraction * 254 / 256, radius * fraction * 254 / 256);
        painter->drawLine(QPointF(area.left(), center.y()), QPointF(area.right(), center.y()));
        painter->drawLine(QPointF(center.x(), area.top()), QPointF(center.x(), area.bottom()));
        return;
    }
    painter->setPen(QPen(QColor(255, 255, 255, 60), 1));
    painter->drawEllipse(center, radius, radius);
    painter->drawEllipse(center, radius * 0.5, radius * 0.5);
    painter->drawLine(QPointF(area.left(), center.y()), QPointF(area.right(), center.y()));
    painter->drawLine(QPointF(center.x(), area.top()), QPointF(center.x(), area.bottom()));
    // Targets for 75% color bars, and the skin tone line.
    struct Target { const char *name; double r, g, b; };
    const Target targets[] = {{"R", 0.75, 0, 0}, {"Mg", 0.75, 0, 0.75}, {"B", 0, 0, 0.75},
                              {"Cy", 0, 0.75, 0.75}, {"G", 0, 0.75, 0}, {"Yl", 0.75, 0.75, 0}};
    auto place = [&](double r, double g, double b) {
        const double luma = kr * r + kg * g + kb * b;
        const double cb = (b - luma) / (2 * (1 - kb)), cr = (r - luma) / (2 * (1 - kr));
        return QPointF(center.x() + cb * 2 * radius * 254 / 256, center.y() - cr * 2 * radius * 254 / 256);
    };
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

void ScopeItem::paintHistogram(QPainter *painter, const QRectF &area, const Plot &plot, const QString &scale)
{
    // Ignore the very ends when scaling, so a clipped sky doesn't flatten
    // everything else.
    int peak = 1;
    for (int c = 0; c < 4; ++c)
        for (int i = 2; i < 254 && i < plot.hist[c].size(); ++i)
            peak = std::max(peak, plot.hist[c][i]);
    const QColor colors[4] = {QColor(230, 70, 70, 150), QColor(70, 210, 90, 150), QColor(80, 130, 240, 150), QColor(230, 230, 230, 90)};
    painter->setCompositionMode(QPainter::CompositionMode_Plus);
    for (int c = 0; c < 4; ++c) {
        if (plot.hist[c].size() != 256)
            continue;
        QPainterPath path;
        path.moveTo(area.left(), area.bottom());
        for (int i = 0; i < 256; ++i) {
            const double x = area.left() + area.width() * i / 255.0;
            const double height = std::min(1.0, double(plot.hist[c][i]) / peak) * area.height() * 0.95;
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
    // Each channel's lowest and highest level, in the chosen scale.
    QFont font = painter->font();
    font.setPixelSize(9);
    painter->setFont(font);
    const char *names[4] = {"R", "G", "B", "Y"};
    for (int c = 0; c < 4; ++c) {
        if (plot.hist[c].size() != 256)
            continue;
        int low = 0, high = 255;
        while (low < 255 && plot.hist[c][low] == 0)
            ++low;
        while (high > 0 && plot.hist[c][high] == 0)
            --high;
        auto text = [&](int v) { return scale == "float" ? QString::number(v / 255.0, 'f', 2) : QString::number(v); };
        painter->setPen(colors[c].lighter(130));
        painter->drawText(QRectF(area.left() + 4, area.top() + 2 + c * 11, 160, 11), Qt::AlignLeft | Qt::AlignVCenter,
                          QString("%1  min %2  max %3").arg(names[c], text(low), text(high)));
    }
}

void ScopeItem::paint(QPainter *painter)
{
    QElapsedTimer clock;
    clock.start();
    const auto count = qScopeGuard([&] { ScopeSource::s_paintNs += clock.nsecsElapsed(); });
    // This runs on the render thread while the GUI thread waits in sync:
    // remember how the item paints, so the worker draws the same way.
    m_painted.size = size();
    m_painted.device = QSize(painter->device()->width(), painter->device()->height());
    m_painted.devicePixelRatio = painter->device()->devicePixelRatio();
    m_painted.transform = painter->transform();
    m_painted.hints = painter->renderHints();
    m_painted.font = painter->font();
    if (m_shown.image.isNull())
        return;
    const auto sameAs = [&](const Request &r) {
        return r.size == m_painted.size && r.device == m_painted.device && r.devicePixelRatio == m_painted.devicePixelRatio
            && r.transform == m_painted.transform
            && r.hints == m_painted.hints && r.font == m_painted.font && r.scale == m_scale;
    };
    if (!m_shown.view.isNull() && sameAs(m_shown.drawn)) {
        // The worker's finished picture, pixel for pixel.
        painter->save();
        painter->resetTransform();
        painter->drawImage(QPoint(0, 0), m_shown.view);
        painter->restore();
        return;
    }
    // Nothing finished for how the item paints now (first shown, resized):
    // draw it here this once and ask the worker for pictures at this size.
    draw(painter, boundingRect(), m_shown, m_scale);
    if (!m_redrawPosted && !sameAs(m_asked)) {
        m_redrawPosted = true;
        QMetaObject::invokeMethod(this, [this] {
            if (m_viewing)
                rebuild();
        }, Qt::QueuedConnection);
    }
}

void ScopeItem::draw(QPainter *painter, const QRectF &bounds, const Plot &plot, const QString &scale)
{
    if (plot.image.isNull())
        return;
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    if (plot.mode == "vectorscope" || plot.mode == "vectorscopeHls") {
        paintVectorscope(painter, bounds.adjusted(8, 8, -8, -8), plot);
        return;
    }
    if (plot.mode == "histogram") {
        paintHistogram(painter, bounds.adjusted(30, 10, -10, -10), plot, scale);
        return;
    }
    const QRectF area = bounds.adjusted(30, 10, -34, -10);
    painter->drawImage(area, plot.image);
    paintGraticule(painter, area, plot, scale);
    if (plot.mode == "parade" || plot.mode == "paradeYuv") {
        painter->setPen(QPen(QColor(255, 255, 255, 50), 1));
        for (int i = 1; i < 3; ++i) {
            const double x = area.left() + area.width() * i / 3;
            painter->drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        }
        // Which columns are which.
        const bool yuv = plot.options.paradeType.startsWith("yuv");
        const QStringList names = yuv ? QStringList{"Y", "Cb", "Cr"} : QStringList{"R", "G", "B"};
        QFont font = painter->font();
        font.setPixelSize(9);
        painter->setFont(font);
        painter->setPen(QColor(200, 200, 200, 150));
        for (int i = 0; i < 3; ++i)
            painter->drawText(QRectF(area.left() + area.width() * i / 3 + 4, area.top() + 2, 30, 12), Qt::AlignLeft, names[i]);
    }
}
