#include "gpurenderer.h"

#include <QFile>
#include <cstring>

// The stylize passes (fx_stylize.h) on the GPU: each one reads the layer's
// texture (and another track's picture, for the kinds that use one) and
// writes a fresh texture the same size, through shaders/stylize.frag.

namespace {

struct alignas(16) StyleUniforms {
    float mvp[16];
    float info[4];
    float p[12];
    float c1[4];
    float c2[4];
};

QShader loadStyleShader(const QString &name)
{
    QFile file(":/shaders/" + name + ".qsb");
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}

}

GpuRenderer::Texture *GpuRenderer::stylize(QRhiCommandBuffer *cb, Texture *layerTexture, const Layer &layer)
{
    if (!m_styleVertex.isValid())
        m_styleVertex = loadStyleShader("stylize.vert");
    if (!m_styleFragment.isValid())
        m_styleFragment = loadStyleShader("stylize.frag");
    if (!m_styleVertex.isValid() || !m_styleFragment.isValid())
        return layerTexture;
    const QSize size = layerTexture->size;
    const bool flipRt = m_rhi->isYUpInFramebuffer();
    QMatrix4x4 projection = m_rhi->clipSpaceCorrMatrix();
    projection.ortho(0, size.width(), size.height(), 0, -1, 1);
    QMatrix4x4 model;
    model.translate(size.width() / 2.0f, size.height() / 2.0f);
    model.scale(size.width(), size.height());
    const QMatrix4x4 mvp = projection * model;

    Texture *current = layerTexture;
    for (const StyleOp &op : layer.styles) {
        Texture *map = op.map ? renderNested(cb, *op.map, size) : nullptr;
        Texture *out = acquire(size, QRhiTexture::RGBA8, true);
        if (!out)
            break;
        // One pipeline per render pass format, like the main shader's.
        const QVector<quint32> format = out->pass->serializedFormat();
        const QByteArray key(reinterpret_cast<const char *>(format.constData()), format.size() * sizeof(quint32));
        QRhiGraphicsPipeline *ps = m_stylePipelines.value(key);
        if (!ps) {
            ps = m_rhi->newGraphicsPipeline();
            QRhiGraphicsPipeline::TargetBlend blend;
            blend.enable = false;
            ps->setTargetBlends({blend});
            ps->setTopology(QRhiGraphicsPipeline::TriangleStrip);
            ps->setShaderStages({{QRhiShaderStage::Vertex, m_styleVertex}, {QRhiShaderStage::Fragment, m_styleFragment}});
            QRhiVertexInputLayout inputLayout;
            inputLayout.setBindings({{2 * sizeof(float)}});
            inputLayout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}});
            ps->setVertexInputLayout(inputLayout);
            ps->setShaderResourceBindings(m_layout);
            ps->setRenderPassDescriptor(out->pass);
            if (!ps->create()) {
                delete ps;
                return current;
            }
            m_stylePipelines.insert(key, ps);
        }
        StyleUniforms u{};
        std::memcpy(u.mvp, mvp.constData(), sizeof(u.mvp));
        u.info[0] = float(op.kind);
        u.info[1] = flipRt ? 1 : 0;
        u.info[2] = 1.0f / qMax(1, size.width());
        u.info[3] = 1.0f / qMax(1, size.height());
        std::memcpy(u.p, op.p, sizeof(u.p));
        u.c1[0] = op.c1.redF();
        u.c1[1] = op.c1.greenF();
        u.c1[2] = op.c1.blueF();
        u.c1[3] = 1;
        u.c2[0] = op.c2.redF();
        u.c2[1] = op.c2.greenF();
        u.c2[2] = op.c2.blueF();
        u.c2[3] = 1;
        Draw *draw = nextDraw();
        QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
        updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(StyleUniforms), &u);
        bind(draw, current->texture, map ? map->texture : nullptr);
        cb->beginPass(out->target, Qt::transparent, {1.0f, 0}, updates);
        cb->setGraphicsPipeline(ps);
        cb->setViewport(QRhiViewport(0, 0, size.width(), size.height()));
        cb->setShaderResources(draw->bindings);
        const QRhiCommandBuffer::VertexInput input(m_quad, 0);
        cb->setVertexInput(0, 1, &input);
        cb->draw(4);
        cb->endPass();
        current = out;
    }
    return current;
}
