#include "gpurenderer.h"

#include "colorlut.h"
#include "layerfx.h"

#include <QFile>
#include <cstring>

// The layer effects of layerfx.h on the GPU: each pass reads the layer's
// texture so far and writes a new one of the same size with layerfx.frag.
// The draws borrow the main shader's bindings layout (a uniform buffer and
// five textures), so they share its per-draw buffers too. Glow's second
// pass also reads the texture that came into its first.

namespace {

struct alignas(16) FxUniforms {
    float mvp[16];
    float info[4];
    float info2[4];
    float sil[4];
    float p[96];
};

QShader loadFxShader(const QString &name)
{
    QFile file(":/shaders/" + name + ".qsb");
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}

}

GpuRenderer::Texture *GpuRenderer::applyFx(QRhiCommandBuffer *cb, Texture *layerTexture, const Layer &layer)
{
    static_assert(sizeof(FxUniforms) <= sizeof(Uniforms), "the per-draw buffers hold the main uniforms");
    if (!layerTexture)
        return layerTexture;
    if (!m_fxVertex.isValid()) {
        m_fxVertex = loadFxShader("layerfx.vert");
        m_fxFragment = loadFxShader("layerfx.frag");
    }
    if (!m_fxVertex.isValid() || !m_fxFragment.isValid())
        return layerTexture;

    const QSize size = layerTexture->size;
    QMatrix4x4 projection = m_rhi->clipSpaceCorrMatrix();
    projection.ortho(0, size.width(), size.height(), 0, -1, 1);
    QMatrix4x4 model;
    model.translate(size.width() / 2.0f, size.height() / 2.0f);
    model.scale(size.width(), size.height());
    const QMatrix4x4 mvp = projection * model;
    const bool flip = m_rhi->isYUpInFramebuffer();

    Texture *current = layerTexture;
    Texture *previous = nullptr; // what came into the pass before (Glow's second pass reads it)
    for (int i = 0; i < layer.fx.size(); ++i) {
        const layerfx::Pass &pass = layer.fx[i];
        Texture *target = acquire(size, QRhiTexture::RGBA8, true);
        if (!target)
            break;
        // Another track's picture is drawn first, the layer's size, in its
        // own passes; it comes back as a render target, upside down on
        // backends whose framebuffers have y up.
        QRhiTexture *picture = nullptr;
        bool pictureFlipped = false;
        if (pass.input) {
            if (Texture *input = renderNested(cb, *pass.input, size)) {
                picture = input->texture;
                pictureFlipped = flip;
            }
        }
        QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
        if (!pass.image.isNull()) {
            const QImage image = pass.image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            if (Texture *uploaded = acquire(image.size(), QRhiTexture::RGBA8, false)) {
                updates->uploadTexture(uploaded->texture, image);
                picture = uploaded->texture;
            }
        }
        QRhiTexture *maskTexture = nullptr, *lutTexture = nullptr;
        // A Color Mode Adjustment: its table, and its shape masks one to a
        // channel; the shader mixes them in itself.
        const bool ownMasks = !pass.channels.isEmpty();
        if (pass.lut && !pass.lut->isNull())
            if (Texture *uploaded = acquire(pass.lut->image.size(), QRhiTexture::RGBA8, false)) {
                updates->uploadTexture(uploaded->texture, pass.lut->image);
                lutTexture = uploaded->texture;
            }
        if (ownMasks) {
            if (Texture *uploaded = acquire(size, QRhiTexture::RGBA8, false)) {
                updates->uploadTexture(uploaded->texture, layerfx::channelCoverage(pass, size));
                maskTexture = uploaded->texture;
            }
        } else if (pass.mask.shape > 0 && !pass.intermediate) {
            const QImage cover = layerfx::maskCoverage(pass.mask, size);
            QImage red(size, QImage::Format_RGBA8888);
            for (int y = 0; y < size.height(); ++y) {
                const uchar *c = cover.constScanLine(y);
                uchar *out = red.scanLine(y);
                for (int x = 0; x < size.width(); ++x) {
                    out[x * 4] = c[x];
                    out[x * 4 + 1] = out[x * 4 + 2] = 0;
                    out[x * 4 + 3] = 255;
                }
            }
            if (Texture *uploaded = acquire(size, QRhiTexture::RGBA8, false)) {
                updates->uploadTexture(uploaded->texture, red);
                maskTexture = uploaded->texture;
            }
        }
        // The pipeline for this render pass format.
        const QVector<quint32> format = target->pass->serializedFormat();
        const QByteArray key(reinterpret_cast<const char *>(format.constData()), format.size() * sizeof(quint32));
        QRhiGraphicsPipeline *pipeline = m_fxPipelines.value(key);
        if (!pipeline) {
            pipeline = m_rhi->newGraphicsPipeline();
            QRhiGraphicsPipeline::TargetBlend blend;
            blend.enable = false;
            pipeline->setTargetBlends({blend});
            pipeline->setTopology(QRhiGraphicsPipeline::TriangleStrip);
            pipeline->setShaderStages({{QRhiShaderStage::Vertex, m_fxVertex}, {QRhiShaderStage::Fragment, m_fxFragment}});
            QRhiVertexInputLayout input;
            input.setBindings({{2 * sizeof(float)}});
            input.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}});
            pipeline->setVertexInputLayout(input);
            pipeline->setShaderResourceBindings(m_layout);
            pipeline->setRenderPassDescriptor(target->pass);
            if (!pipeline->create()) {
                delete pipeline;
                updates->release();
                return current;
            }
            m_fxPipelines.insert(key, pipeline);
        }

        FxUniforms u{};
        std::memcpy(u.mvp, mvp.constData(), sizeof(u.mvp));
        const float info[4] = {float(pass.kind), float(size.width()) / qMax(1, size.height()), 1.0f / qMax(1, size.width()),
                               1.0f / qMax(1, size.height())};
        std::memcpy(u.info, info, sizeof(info));
        u.info2[0] = flip ? 1 : 0;
        u.info2[1] = layer.silhouette && !pass.intermediate ? 1 : 0;
        u.info2[2] = pictureFlipped ? 1 : 0;
        u.info2[3] = maskTexture && !ownMasks ? 1 : 0;
        u.sil[0] = float(layer.silhouetteColor.redF());
        u.sil[1] = float(layer.silhouetteColor.greenF());
        u.sil[2] = float(layer.silhouetteColor.blueF());
        u.sil[3] = 1;
        std::memcpy(u.p, pass.p, sizeof(u.p));
        Draw *draw = nextDraw();
        updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(FxUniforms), &u);
        bind(draw, current->texture, picture, maskTexture, lutTexture, pass.original && previous ? previous->texture : nullptr);

        cb->beginPass(target->target, Qt::transparent, {1.0f, 0}, updates);
        cb->setGraphicsPipeline(pipeline);
        cb->setViewport(QRhiViewport(0, 0, size.width(), size.height()));
        cb->setShaderResources(draw->bindings);
        const QRhiCommandBuffer::VertexInput vertices(m_quad, 0);
        cb->setVertexInput(0, 1, &vertices);
        cb->draw(4);
        cb->endPass();
        previous = current;
        current = target;
    }
    return current;
}
