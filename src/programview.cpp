#include <algorithm>
#include "programview.h"

#include "gpurenderer.h"
#include "layerfx.h"
#include "scopes.h"

#include <QElapsedTimer>
#include <QPainter>
#include <QPointer>
#include <QQuickWindow>
#include <QSGImageNode>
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
        m_feedScopes = view->m_feedsScopes && ScopeSource::instance()->wanted();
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
        if (m_feedScopes && (!m_scopeClock.isValid() || m_scopeClock.elapsed() >= 100) && colorTexture()) {
            // Read the picture back for the scopes, at most ten times a
            // second; the copy completes when the GPU has finished the frame.
            m_scopeClock.restart();
            auto *result = new QRhiReadbackResult;
            const QRect viewport = m_viewport.toAlignedRect().intersected(QRect(QPoint(), colorTexture()->pixelSize()));
            const bool flip = rhi()->isYUpInFramebuffer();
            const float gamma = m_displayGamma;
            result->completed = [result, viewport, flip, gamma] {
                QImage image(reinterpret_cast<const uchar *>(result->data.constData()), result->pixelSize.width(),
                             result->pixelSize.height(), QImage::Format_RGBA8888);
                if (flip)
                    image = image.flipped(Qt::Vertical);
                // Scopes measure the signal, not the display: undo the
                // monitor's Viewer Gamma first.
                if (std::abs(gamma - 1.0f) > 0.001f && !viewport.isEmpty()) {
                    image = image.copy(viewport);
                    uchar table[256];
                    for (int i = 0; i < 256; ++i)
                        table[i] = uchar(std::lround(255.0 * std::pow(i / 255.0, 1.0 / gamma)));
                    for (int y = 0; y < image.height(); ++y) {
                        uchar *line = image.scanLine(y);
                        for (int x = 0; x < image.width(); ++x)
                            for (int c = 0; c < 3; ++c)
                                line[4 * x + c] = table[line[4 * x + c]];
                    }
                    ScopeSource::instance()->deliver(image);
                    delete result;
                    return;
                }
                if (!viewport.isEmpty())
                    ScopeSource::instance()->deliver(image.copy(viewport));
                delete result;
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
};

}

// Display Color Management with Viewer Gamma: the finished frame goes
// through a gamma, as a nested layer, so a 2.4 broadcast picture looks on
// this (about 2.2) display as it will on a broadcast monitor. The alpha view
// is a mask, not a picture, and stays as it is. `field` shows one field of
// an interlaced frame: 1 the upper, 2 the lower, 0 both.
FrameLayers ProgramView::forDisplay(const FrameLayers &frame, const QString &mode, bool grid, QSize gridSize, float gamma,
                                    int field)
{
    FrameLayers out = layersForDisplay(frame, mode, grid, gridSize);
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

ProgramView::ProgramView(QQuickItem *parent)
    : QQuickRhiItem(parent)
{
    setAlphaBlending(false);
    connect(this, &ProgramView::displayChanged, this, [this] { update(); });
    // While a panel is being resized, the GPU scales the frame it has; the
    // player decodes at the new size once the drag settles.
    m_resize.setSingleShot(true);
    m_resize.setInterval(120);
    connect(&m_resize, &QTimer::timeout, this, &ProgramView::pushViewSize);
    // While scopes are open, redraw now and then so they catch every change,
    // even when nothing else asks for a new frame.
    m_scopeTick.setInterval(110);
    connect(&m_scopeTick, &QTimer::timeout, this, [this] {
        if (m_feedsScopes && ScopeSource::instance()->wanted() && isVisible())
            update();
    });
    m_scopeTick.start();
}

QQuickRhiItemRenderer *ProgramView::createRenderer()
{
    return new MonitorRenderer;
}

QSGNode *ProgramView::updatePaintNode(QSGNode *old, UpdatePaintNodeData *data)
{
    QQuickWindow *view = window();
    if (!view || !view->rendererInterface() || view->rendererInterface()->graphicsApi() != QSGRendererInterface::Software)
        return QQuickRhiItem::updatePaintNode(old, data);
    // No GPU device to draw with: the CPU compositor makes the picture,
    // drawn as an image (what MonitorRenderer does, less the speed).
    const qreal dpr = view->effectiveDevicePixelRatio();
    const QSize pixels = (size() * dpr).toSize();
    if (pixels.isEmpty()) {
        delete old;
        return nullptr;
    }
    QImage picture(pixels, QImage::Format_ARGB32_Premultiplied);
    picture.fill(QColor("#0b0b0b"));
    const QRectF rect = frameRect();
    const QRectF viewport(rect.x() * dpr, rect.y() * dpr, rect.width() * dpr, rect.height() * dpr);
    const QSize frameSize = viewport.size().toSize().boundedTo(QSize(2048, 2048)).expandedTo(QSize(1, 1));
    // Viewer Gamma is applied below, after the scopes have their copy.
    FrameLayers frame = forDisplay(m_frame, m_displayMode, m_transparencyGrid, frameSize, 1.0f, m_displayField);
    if (m_vrView)
        frame = vrViewOf(frame, m_vrPan, m_vrTilt, m_vrFov, 0, m_vrLayout == "overUnder" ? 1 : m_vrLayout == "sideBySide" ? 2 : 0);
    QPainter painter(&picture);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (!frame.layers.isEmpty() && !viewport.isEmpty()) {
        QImage flat = Compositor::flatten(frame, frameSize);
        if (m_feedsScopes && ScopeSource::instance()->wanted())
            ScopeSource::instance()->deliver(flat.convertToFormat(QImage::Format_RGBA8888));
        const double gamma = m_displayMode == "alpha" ? 1.0 : m_displayGamma;
        if (std::abs(gamma - 1.0) >= 0.001) {
            uchar table[256];
            for (int i = 0; i < 256; ++i)
                table[i] = uchar(std::lround(255.0 * std::pow(i / 255.0, 1.0 / gamma)));
            flat = flat.convertToFormat(QImage::Format_ARGB32);
            for (int y = 0; y < flat.height(); ++y) {
                uchar *line = flat.scanLine(y);
                for (int x = 0; x < flat.width() * 4; ++x)
                    if (x % 4 != 3)
                        line[x] = table[line[x]];
            }
        }
        painter.drawImage(viewport, flat);
    }
    if (showSafeMargins()) {
        for (const QSizeF percent : {m_actionSafe, m_titleSafe}) {
            const double ix = qBound(0.0, percent.width(), 90.0) / 200.0, iy = qBound(0.0, percent.height(), 90.0) / 200.0;
            painter.setPen(QPen(QColor(255, 255, 255, 120), dpr));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(viewport.adjusted(viewport.width() * ix, viewport.height() * iy, -viewport.width() * ix,
                                               -viewport.height() * iy));
        }
    }
    painter.end();
    auto *node = static_cast<QSGImageNode *>(old);
    if (!node) {
        node = view->createImageNode();
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
    }
    node->setTexture(view->createTextureFromImage(picture));
    node->setRect(boundingRect());
    return node;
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
            update();
        });
        connect(m_player, &Player::durationChanged, this, [this] {
            emit frameRectChanged();
            update();
        });
        pushViewSize();
        m_frame = m_player->frame();
    }
    emit playerChanged();
    emit frameRectChanged();
    update();
}

void ProgramView::setShowSafeMargins(bool on)
{
    if (on == m_safe)
        return;
    m_safe = on;
    emit showSafeMarginsChanged();
    update();
}

void ProgramView::setPan(QPointF pan)
{
    if (pan == m_pan)
        return;
    m_pan = pan;
    emit frameRectChanged();
    update();
}

void ProgramView::setZoom(double zoom)
{
    if (qFuzzyCompare(zoom, m_zoom))
        return;
    m_zoom = zoom;
    pushViewSize();
    emit frameRectChanged();
    update();
}

void ProgramView::setPixelAspect(double aspect)
{
    aspect = std::clamp(aspect > 0 ? aspect : 1.0, 0.25, 4.0);
    if (qFuzzyCompare(aspect, m_pixelAspect))
        return;
    m_pixelAspect = aspect;
    pushViewSize();
    emit frameRectChanged();
    update();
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
    m_player->setViewSize(QSizeF(rect.width() * dpr, rect.height() * dpr));
}

void ProgramView::geometryChange(const QRectF &next, const QRectF &old)
{
    QQuickRhiItem::geometryChange(next, old);
    m_resize.start();
    emit frameRectChanged();
    update();
}

void ProgramView::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickRhiItem::itemChange(change, value);
    if (change == ItemDevicePixelRatioHasChanged || change == ItemSceneChange)
        pushViewSize();
}
