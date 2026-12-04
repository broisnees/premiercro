#include "gpurenderer.h"

#include "motionblur.h"

#include <cstring>

// Motion blur on the GPU: the layer is prepared once (decoded, graded, its
// effects run), then drawn at every sample of the shutter into a texture the
// size of the target with an additive blend at an equal share each, so the
// texture ends up holding their average, alpha included. Half floats keep
// the shares from rounding away where the device has them.

namespace {

// Kept in step with gpurenderer.cpp.
constexpr int kModeSolid = 3, kModeComposite = 5;
constexpr int kBlendAccumulate = 9;

void put(float *target, const QMatrix4x4 &matrix) { std::memcpy(target, matrix.constData(), 16 * sizeof(float)); }
void put(float *target, float a, float b = 0, float c = 0, float d = 0)
{
    target[0] = a;
    target[1] = b;
    target[2] = c;
    target[3] = d;
}

QMatrix4x4 projectionFor(QRhi *rhi, QSize size)
{
    QMatrix4x4 projection = rhi->clipSpaceCorrMatrix();
    projection.ortho(0, size.width(), size.height(), 0, -1, 1);
    return projection;
}

}

GpuRenderer::Texture *GpuRenderer::motionBlur(QRhiCommandBuffer *cb, const Layer &layer, Texture *source, const QRectF &viewport,
                                              double scale, QSize targetSize, bool linear)
{
    if (layer.motionSamples.isEmpty() || (!source && layer.kind != Layer::Solid))
        return nullptr;
    const QRhiTexture::Format format = m_rhi->isTextureFormatSupported(QRhiTexture::RGBA16F) ? QRhiTexture::RGBA16F : QRhiTexture::RGBA8;
    Texture *target = acquire(targetSize, format, true);
    if (!target)
        return nullptr;
    const QMatrix4x4 projection = projectionFor(m_rhi, targetSize);
    const bool flipRt = m_rhi->isYUpInFramebuffer();
    const float share = 1.0f / float(layer.motionSamples.size());
    const int turn = layer.kind == Layer::Frame && layer.frame ? layer.frame->rotation : 0;

    QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
    QVector<Draw *> draws;
    draws.reserve(layer.motionSamples.size());
    for (const Layer::Sample &sample : layer.motionSamples) {
        // Placed as the composite places the layer itself (gpurenderer.cpp).
        const motionblur::Placement at = motionblur::place(layer, sample);
        const QSizeF unrotated = ((turn == 90 || turn == 270) ? at.size.transposed() : at.size) + QSizeF(2 * layer.pad, 2 * layer.pad);
        QMatrix4x4 model;
        const QPointF pivot = viewport.topLeft() + (at.center + at.anchor) * scale;
        model.translate(float(pivot.x()), float(pivot.y()));
        model.rotate(float(at.rotation + (layer.kind == Layer::Solid ? 0 : turn)), 0, 0, 1);
        model.translate(float(-at.anchor.x() * scale), float(-at.anchor.y() * scale));
        model.scale(float(unrotated.width() * scale), float(unrotated.height() * scale));
        Draw *draw = nextDraw();
        Uniforms u = baseUniforms(projection, model);
        if (layer.kind == Layer::Solid) {
            put(u.misc, kModeSolid, 0, share, 0);
            put(u.solid, layer.solid.redF(), layer.solid.greenF(), layer.solid.blueF(), layer.solid.alphaF());
        } else {
            put(u.misc, kModeComposite, flipRt ? 1 : 0, share, 0);
        }
        put(u.seq, float(viewport.x()), float(viewport.y()), float(viewport.width()), float(viewport.height()));
        put(u.fx8, 0, 0, 0, linear ? 1 : 0);
        updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
        bind(draw, source ? source->texture : nullptr);
        draws.append(draw);
    }
    cb->beginPass(target->target, Qt::transparent, {1.0f, 0}, updates);
    for (Draw *draw : draws)
        drawQuad(cb, target->pass, kBlendAccumulate, draw, targetSize);
    cb->endPass();
    return target;
}
