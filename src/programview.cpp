#include <algorithm>
#include "programview.h"

#include "gpurenderer.h"
#include "layerfx.h"
#include "scopes.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QQuickWindow>
#include <QTimer>
#include <atomic>
#include <QPainter>
#include <QQuickPaintedItem>
#include <QSGRendererInterface>
#include <chrono>
#include <cmath>

namespace {

class MonitorRenderer : public QQuickRhiItemRenderer {
public:
    void initialize(QRhiCommandBuffer *) override
    {
        if (!m_renderer || m_rhi != rhi()) {
            m_renderer = std::make_unique<GpuRenderer>(rhi());
            m_rhi = rhi();
        }
    }

    void synchronize(QQuickRhiItem *item) override
    {
        auto *view = static_cast<ProgramView *>(item);
        m_view = view;
        m_feedScopes = view->m_feedsScopes && ScopeSource::instance()->wanted();
        if (m_feedScopes)
            view->m_scopeStamp = view->m_frameStamp;
        const qreal dpr = view->window() ? view->window()->effectiveDevicePixelRatio() : 1.0;
        const QRectF rect = view->frameRect();
        m_viewport = QRectF(rect.x() * dpr, rect.y() * dpr, rect.width() * dpr, rect.height() * dpr);
        m_frame = ProgramView::forDisplay(view->m_frame, view->m_displayMode, view->m_transparencyGrid,
                                          m_viewport.size().toSize().boundedTo(QSize(2048, 2048)), float(view->m_displayGamma), view->m_displayField);
        if (view->m_vrView)
            m_frame = ProgramView::vrViewOf(m_frame, view->m_vrPan, view->m_vrTilt, view->m_vrFov,
                                            0, // the frame's own shape: the view fills the frame
                                            view->m_vrLayout == "overUnder" ? 1 : view->m_vrLayout == "sideBySide" ? 2 : 0);
        m_displayGamma = view->m_displayMode == "alpha" ? 1.0f : float(view->m_displayGamma);
        m_overlays.clear();
        if (view->showSafeMargins()) {
            // Project Settings > Action and Title Safe Areas: the percent of
            // the frame each margin takes, split between the two sides.
            for (const QSizeF percent : {view->m_actionSafe, view->m_titleSafe}) {
                const double ix = qBound(0.0, percent.width(), 90.0) / 200.0, iy = qBound(0.0, percent.height(), 90.0) / 200.0;
                const QRectF r = m_viewport.adjusted(m_viewport.width() * ix, m_viewport.height() * iy,
                                                     -m_viewport.width() * ix, -m_viewport.height() * iy);
                const QColor color(255, 255, 255, 120);
                m_overlays.append({QRectF(r.left(), r.top(), r.width(), dpr), color});
                m_overlays.append({QRectF(r.left(), r.bottom(), r.width(), dpr), color});
                m_overlays.append({QRectF(r.left(), r.top(), dpr, r.height()), color});
                m_overlays.append({QRectF(r.right(), r.top(), dpr, r.height()), color});
            }
        }
    }

    void render(QRhiCommandBuffer *cb) override
    {
        if (m_renderer && m_renderer->isValid())
            m_renderer->render(cb, renderTarget(), m_frame, m_viewport, QColor("#0b0b0b"), m_overlays);
        // A frame drawn inside the 100 ms is not read back. When it is the
        // last one (the end of a drag), nothing would draw again and the
        // scopes would keep the picture before it: ask for one more draw
        // once the 100 ms are up, so they end on what the monitor shows.
        if (m_feedScopes && m_scopeClock.isValid() && m_scopeClock.elapsed() < 100 && colorTexture()) {
            if (!m_owed.exchange(true)) {
                const int wait = int(100 - m_scopeClock.elapsed()) + 1;
                QPointer<ProgramView> view = m_view;
                if (view)
                    QMetaObject::invokeMethod(view, [view, wait] {
                        QTimer::singleShot(wait, view, [view] { if (view) view->update(); });
                    }, Qt::QueuedConnection);
            }
        }
        if (m_feedScopes && (!m_scopeClock.isValid() || m_scopeClock.elapsed() >= 100) && colorTexture()) {
            m_owed = false;
            // Read the picture back for the scopes, at most ten times a
            // second; the copy completes when the GPU has finished the frame.
            m_scopeClock.restart();
            auto *result = new QRhiReadbackResult;
            const QRect viewport = m_viewport.toAlignedRect().intersected(QRect(QPoint(), colorTexture()->pixelSize()));
            // Zoomed in, the frame runs past the view: the copy holds only
            // the part on screen, and the eyedroppers need to know which.
            const QRectF covered = m_viewport.width() > 0 && m_viewport.height() > 0
                ? QRectF((viewport.x() - m_viewport.x()) / m_viewport.width(), (viewport.y() - m_viewport.y()) / m_viewport.height(),
                         viewport.width() / m_viewport.width(), viewport.height() / m_viewport.height())
                : QRectF(0, 0, 1, 1);
            const bool flip = rhi()->isYUpInFramebuffer();
            const float gamma = m_displayGamma;
            result->completed = [result, viewport, covered, flip, gamma] {
                // The render thread only hands the bytes on (shared, not
                // copied): flipping, cropping and shrinking them for the
                // scopes runs on the scopes' worker. Deleting `result` ends
                // this lambda too, so what it needs is copied out first.
                const QByteArray data = result->data;
                const QSize size = result->pixelSize;
                const QRect crop = viewport;
                const QRectF part = covered;
                const bool upsideDown = flip;
                const float viewerGamma = gamma;
                delete result;
                if (crop.isEmpty())
                    return;
                ScopeSource::instance()->deliverLater([data, size, crop, part, upsideDown, viewerGamma] {
                    QImage image(reinterpret_cast<const uchar *>(data.constData()), size.width(), size.height(),
                                 QImage::Format_RGBA8888);
                    if (upsideDown)
                        image = image.flipped(Qt::Vertical);
                    ProgramView::feedScopes(image.copy(crop), viewerGamma, part);
                });
            };
            QRhiResourceUpdateBatch *batch = rhi()->nextResourceUpdateBatch();
            batch->readBackTexture(QRhiReadbackDescription(colorTexture()), result);
            cb->resourceUpdate(batch);
        }
    }

private:
    std::unique_ptr<GpuRenderer> m_renderer;
    QRhi *m_rhi = nullptr;
    FrameLayers m_frame;
    QRectF m_viewport;
    QVector<GpuRenderer::Overlay> m_overlays;
    bool m_feedScopes = false;
    float m_displayGamma = 1.0f;
    QElapsedTimer m_scopeClock;
    QPointer<ProgramView> m_view; // set in synchronize(), used from render() only to post to the GUI thread
    std::atomic<bool> m_owed{false}; // a draw is asked for, to read back a skipped frame
};

}

void ProgramView::feedScopes(QImage image, float gamma, const QRectF &covered)
{
    if (image.isNull())
        return;
    // Scopes measure the signal, not the display: undo the monitor's
    // Viewer Gamma first.
    if (std::abs(gamma - 1.0f) > 0.001f) {
        image = image.convertToFormat(QImage::Format_RGBA8888);
        uchar table[256];
        for (int i = 0; i < 256; ++i)
            table[i] = uchar(std::lround(255.0 * std::pow(i / 255.0, 1.0 / gamma)));
        for (int y = 0; y < image.height(); ++y) {
            uchar *line = image.scanLine(y);
            for (int x = 0; x < image.width(); ++x)
                for (int c = 0; c < 3; ++c)
                    line[4 * x + c] = table[line[4 * x + c]];
        }
    }
    ScopeSource::instance()->deliver(image, covered);
}

// Display Color Management with Viewer Gamma: the finished frame goes
// through a gamma, as a nested layer, so a 2.4 broadcast picture looks on
// this (about 2.2) display as it will on a broadcast monitor. The alpha view
// is a mask, not a picture, and stays as it is. `field` shows one field of
// an interlaced frame: 1 the upper, 2 the lower, 0 both.
// RGBA Channels: one channel shown as grey. The map is linear, so a 2-point
// table is exact; the GPU applies it as it does Lumetri's.
static std::shared_ptr<const ColorLut> channelLut(int channel)
{
    static std::shared_ptr<const ColorLut> luts[3];
    if (!luts[channel]) {
        auto lut = std::make_shared<ColorLut>();
        lut->size = 2;
        lut->image = QImage(4, 2, QImage::Format_RGBA8888);
        for (int g = 0; g < 2; ++g)
            for (int b = 0; b < 2; ++b)
                for (int r = 0; r < 2; ++r) {
                    const int v = (channel == 0 ? r : channel == 1 ? g : b) * 255;
                    uchar *px = lut->image.scanLine(g) + (b * 2 + r) * 4;
                    px[0] = px[1] = px[2] = uchar(v);
                    px[3] = 255;
                }
        luts[channel] = lut;
    }
    return luts[channel];
}

FrameLayers ProgramView::forDisplay(const FrameLayers &frame, const QString &mode, bool grid, QSize gridSize, float gamma,
                                    int field)
{
    FrameLayers out = layersForDisplay(frame, mode, grid, gridSize);
    if ((mode == "red" || mode == "green" || mode == "blue") && !out.layers.isEmpty()) {
        Layer whole;
        whole.kind = Layer::Nested;
        whole.nested = std::make_shared<FrameLayers>(out);
        whole.size = QSizeF(out.width, out.height);
        whole.center = QPointF(out.width / 2.0, out.height / 2.0);
        whole.color.active = true;
        whole.color.lut = channelLut(mode == "red" ? 0 : mode == "green" ? 1 : 2);
        FrameLayers channel;
        channel.layers = {whole};
        channel.frame = out.frame;
        channel.width = out.width;
        channel.height = out.height;
        channel.generation = out.generation;
        out = channel;
        gamma = 1.0f;
    }
    if (mode == "alpha")
        gamma = 1.0f;
    const bool graded = std::abs(gamma - 1.0f) >= 0.001f;
    if ((!graded && field <= 0) || out.layers.isEmpty())
        return out;
    Layer whole;
    whole.kind = Layer::Nested;
    whole.nested = std::make_shared<FrameLayers>(out);
    whole.size = QSizeF(out.width, out.height);
    whole.center = QPointF(out.width / 2.0, out.height / 2.0);
    if (graded) {
        whole.color.active = true;
        whole.color.gamma = 1.0f / gamma; // the grade raises to 1 / gamma
    }
    // Display First Field / Second Field: each line of the other field
    // repeats the one above or below it, as the deinterlace in Field
    // Options does.
    if (field == 1 || field == 2)
        whole.source.fields = field;
    FrameLayers wrapped;
    wrapped.layers = {whole};
    wrapped.frame = out.frame;
    wrapped.width = out.width;
    wrapped.height = out.height;
    wrapped.generation = out.generation;
    wrapped.transparent = out.transparent;
    return wrapped;
}

FrameLayers ProgramView::vrViewOf(const FrameLayers &frame, double pan, double tilt, double fov, double aspect, int layout)
{
    if (frame.layers.isEmpty())
        return frame;
    Layer whole;
    whole.kind = Layer::Nested;
    whole.nested = std::make_shared<FrameLayers>(frame);
    whole.size = QSizeF(frame.width, frame.height);
    whole.center = QPointF(frame.width / 2.0, frame.height / 2.0);
    whole.fx.append(layerfx::viewPass(pan, tilt, fov, aspect > 0 ? aspect : double(frame.width) / std::max(1, frame.height), layout));
    FrameLayers out;
    out.layers = {whole};
    out.frame = frame.frame;
    out.width = frame.width;
    out.height = frame.height;
    out.generation = frame.generation;
    return out;
}

FrameLayers ProgramView::layersForDisplay(const FrameLayers &frame, const QString &mode, bool grid, QSize gridSize)
{
    const bool alpha = mode == "alpha";
    if (!alpha && !grid)
        return frame;
    FrameLayers out = frame;
    if (alpha) {
        // Each layer's coverage in white; opacity and masks still count,
        // blend modes don't, so what shows is the frame's alpha.
        for (Layer &layer : out.layers) {
            layer.blend = 0;
            if (layer.kind == Layer::Solid)
                layer.solid = QColor(255, 255, 255, layer.solid.alpha());
            else {
                layer.silhouette = true;
                layer.silhouetteColor = Qt::white;
            }
        }
        out.transparent = false;
        return out;
    }
    // The grid is drawn once per size, 8 px squares as in Premiere, and
    // sits under the layers in place of the black.
    thread_local QImage checker;
    const QSize size = gridSize.expandedTo(QSize(16, 16));
    if (checker.size() != size) {
        checker = QImage(size, QImage::Format_RGBA8888_Premultiplied);
        for (int y = 0; y < size.height(); ++y) {
            uchar *line = checker.scanLine(y);
            for (int x = 0; x < size.width(); ++x) {
                const uchar v = ((x / 8) + (y / 8)) % 2 == 0 ? 0xcc : 0x99;
                line[4 * x] = line[4 * x + 1] = line[4 * x + 2] = v;
                line[4 * x + 3] = 0xff;
            }
        }
    }
    Layer board;
    board.kind = Layer::Image;
    board.image = checker;
    board.size = QSizeF(frame.width, frame.height);
    board.center = QPointF(frame.width / 2.0, frame.height / 2.0);
    out.layers.prepend(board);
    out.transparent = true;
    return out;
}

namespace {
// Draws the software path's picture: the monitor's black, the flattened
// frame scaled into place, the safe margins. A child item rather than the
// view itself: nodes returned from a QQuickRhiItem's own updatePaintNode
// were drawn out of place by the software renderer.
class FlatPicture : public QQuickPaintedItem {
public:
    explicit FlatPicture(ProgramView *view)
        : QQuickPaintedItem(view), m_view(view)
    {
        setOpaquePainting(true);
    }

    void paint(QPainter *painter) override { m_view->paintFlat(painter); }

private:
    ProgramView *m_view;
};
}

ProgramView::ProgramView(QQuickItem *parent)
    : QQuickRhiItem(parent)
{
    setAlphaBlending(false);
    connect(this, &ProgramView::displayChanged, this, [this] {
        refresh();
        flattenLater();
    });
    // While a panel is being resized, the GPU scales the frame it has; the
    // player decodes at the new size once the drag settles.
    m_resize.setSingleShot(true);
    m_resize.setInterval(120);
    connect(&m_resize, &QTimer::timeout, this, &ProgramView::pushViewSize);
    connect(&m_resize, &QTimer::timeout, this, &ProgramView::flattenLater);
    // While scopes are open, redraw now and then so they catch every change,
    // even when nothing else asks for a new frame.
    m_scopeTick.setInterval(110);
    connect(&m_scopeTick, &QTimer::timeout, this, [this] {
        const bool wanted = ScopeSource::instance()->wanted();
        if (wanted && !m_scopesWanted)
            m_scopeStamp = 0; // just opened: they need this frame too
        m_scopesWanted = wanted;
        if (m_feedsScopes && wanted && isVisible()) {
            // Drawn in software, the scopes are fed when a frame is
            // flattened; a still frame needs one more for scopes just opened.
            if (software()) {
                if (!m_flatFedScopes) {
                    flattenLater();
                    update();
                }
            } else if (m_scopeStamp != m_frameStamp) {
                // A frame the scopes haven't seen (they opened on a still
                // frame): one render feeds them; a still picture costs nothing.
                update();
                if (m_picture)
                    m_picture->update();
            }
        }
    });
    m_scopeTick.start();
}

ProgramView::~ProgramView()
{
    {
        std::lock_guard lock(m_flatMutex);
        m_flatQuit = true;
        m_flatJob = nullptr;
    }
    m_flatWake.notify_all();
    if (m_flatThread.joinable())
        m_flatThread.join();
}

bool ProgramView::software() const
{
    QQuickWindow *w = window();
    return w && w->rendererInterface() && w->rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
}

void ProgramView::flattenLater()
{
    if (!software() || !isVisible())
        return;
    if (!m_picture) {
        m_picture = new FlatPicture(this);
        m_picture->setSize(size());
    }
    const qreal dpr = window()->effectiveDevicePixelRatio();
    // Playback Resolution (and Auto's step down) shrinks the picture drawn,
    // which is most of the work here; the scene graph scales it back up.
    const int divisor = m_player ? m_player->currentDivisor() : 1;
    const QSize size = (frameRect().size() * dpr / divisor).toSize().boundedTo(QSize(4096, 4096));
    if (size.width() < 2 || size.height() < 2 || m_frame.layers.isEmpty())
        return;
    const FrameLayers frame = m_frame;
    const QString mode = m_displayMode;
    const bool grid = m_transparencyGrid;
    const float gamma = float(m_displayGamma);
    const int field = m_displayField;
    const bool vr = m_vrView;
    const double vrPan = m_vrPan, vrTilt = m_vrTilt, vrFov = m_vrFov;
    const int vrLayout = m_vrLayout == "overUnder" ? 1 : m_vrLayout == "sideBySide" ? 2 : 0;
    const bool scopes = m_feedsScopes && ScopeSource::instance()->wanted();
    auto job = [this, frame, mode, grid, gamma, field, vr, vrPan, vrTilt, vrFov, vrLayout, scopes, size] {
        const auto started = std::chrono::steady_clock::now();
        FrameLayers shown = forDisplay(frame, mode, grid, size, gamma, field);
        if (vr)
            shown = vrViewOf(shown, vrPan, vrTilt, vrFov, 0, vrLayout);
        QImage image;
        try {
            image = Compositor::flatten(shown, size);
        } catch (...) {
            return;
        }
        if (scopes)
            feedScopes(image, mode == "alpha" ? 1.0f : gamma);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        QMetaObject::invokeMethod(this, [this, image, ms, scopes] {
            m_flat = image;
            m_flatFedScopes = scopes;
            if (m_player)
                m_player->reportDisplayCost(ms);
            refresh();
        }, Qt::QueuedConnection);
    };
    {
        std::lock_guard lock(m_flatMutex);
        m_flatJob = job;
        if (!m_flatThread.joinable())
            m_flatThread = std::thread([this] { flattenLoop(); });
    }
    m_flatWake.notify_all();
}

void ProgramView::flattenLoop()
{
    std::unique_lock lock(m_flatMutex);
    while (true) {
        m_flatWake.wait(lock, [this] { return m_flatQuit || m_flatJob; });
        if (m_flatQuit)
            return;
        // Only the newest frame matters: one that arrived while the last
        // was being drawn replaces any still waiting.
        std::function<void()> job = std::move(m_flatJob);
        m_flatJob = nullptr;
        lock.unlock();
        job();
        lock.lock();
    }
}

QSGNode *ProgramView::updatePaintNode(QSGNode *old, UpdatePaintNodeData *data)
{
    return software() ? nullptr : QQuickRhiItem::updatePaintNode(old, data);
}

void ProgramView::refresh()
{
    ++m_frameStamp;
    update();
    if (m_picture)
        m_picture->update();
}

void ProgramView::paintFlat(QPainter *painter)
{
    painter->fillRect(boundingRect(), QColor("#0b0b0b"));
    const QRectF frame = frameRect();
    if (!m_flat.isNull()) {
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawImage(frame, m_flat);
    }
    if (!m_safe)
        return;
    for (const QSizeF percent : {m_actionSafe, m_titleSafe}) {
        const double ix = qBound(0.0, percent.width(), 90.0) / 200.0, iy = qBound(0.0, percent.height(), 90.0) / 200.0;
        const QRectF r = frame.adjusted(frame.width() * ix, frame.height() * iy, -frame.width() * ix, -frame.height() * iy);
        painter->setPen(QPen(QColor(255, 255, 255, 120), 1));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(r);
    }
}

QQuickRhiItemRenderer *ProgramView::createRenderer()
{
    return new MonitorRenderer;
}

void ProgramView::setPlayer(Player *player)
{
    if (player == m_player)
        return;
    if (m_player)
        disconnect(m_player, nullptr, this, nullptr);
    m_player = player;
    if (m_player) {
        connect(m_player, &Player::frameReady, this, [this] {
            m_frame = m_player->frame();
            refresh();
            flattenLater();
        });
        connect(m_player, &Player::compareChanged, this, [this] {
            m_frame = m_player->frame();
            refresh();
            flattenLater();
        });
        connect(m_player, &Player::durationChanged, this, [this] {
            emit frameRectChanged();
            refresh();
        });
        pushViewSize();
        m_frame = m_player->frame();
        flattenLater();
    }
    emit playerChanged();
    emit frameRectChanged();
    refresh();
}

void ProgramView::setShowSafeMargins(bool on)
{
    if (on == m_safe)
        return;
    m_safe = on;
    emit showSafeMarginsChanged();
    refresh();
}

void ProgramView::setPan(QPointF pan)
{
    if (pan == m_pan)
        return;
    m_pan = pan;
    emit frameRectChanged();
    refresh();
}

void ProgramView::setZoom(double zoom)
{
    if (qFuzzyCompare(zoom, m_zoom))
        return;
    m_zoom = zoom;
    pushViewSize();
    emit frameRectChanged();
    refresh();
    flattenLater();
}

void ProgramView::setPixelAspect(double aspect)
{
    aspect = std::clamp(aspect > 0 ? aspect : 1.0, 0.25, 4.0);
    if (qFuzzyCompare(aspect, m_pixelAspect))
        return;
    m_pixelAspect = aspect;
    pushViewSize();
    emit frameRectChanged();
    refresh();
    flattenLater();
}

QRectF ProgramView::frameRect() const
{
    const double w = (m_player ? m_player->frameWidth() : 16) * m_pixelAspect;
    const double h = m_player ? m_player->frameHeight() : 9;
    const double fit = m_zoom > 0 ? m_zoom : qMin(width() / w, height() / h);
    if (fit <= 0)
        return {};
    const QSizeF size(w * fit, h * fit);
    return QRectF(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2) + (m_zoom > 0 ? m_pan : QPointF()), size);
}

void ProgramView::pushViewSize()
{
    if (!m_player)
        return;
    const qreal dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    const QRectF rect = frameRect();
    m_player->setViewSize(QSizeF(rect.width() * dpr, rect.height() * dpr), m_zoom > 0);
}

void ProgramView::geometryChange(const QRectF &next, const QRectF &old)
{
    QQuickRhiItem::geometryChange(next, old);
    if (m_picture)
        m_picture->setSize(next.size());
    m_resize.start();
    emit frameRectChanged();
    refresh();
}

void ProgramView::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickRhiItem::itemChange(change, value);
    if (change == ItemDevicePixelRatioHasChanged || change == ItemSceneChange)
        pushViewSize();
    if (change == ItemVisibleHasChanged || change == ItemSceneChange)
        flattenLater();
}
