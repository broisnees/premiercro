#include "gpurenderer.h"

#include <QFile>
#include <cmath>
#include <cstring>

namespace {

constexpr int kModeRgba = 0, kModeYuv = 1, kModeNv12 = 2, kModeSolid = 3, kModeBlur = 4, kModeComposite = 5;
constexpr int kBlendReplace = 4;

QShader loadShader(const QString &name)
{
    QFile file(":/shaders/" + name + ".qsb");
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}

void put(float *target, const QMatrix4x4 &matrix) { std::memcpy(target, matrix.constData(), 16 * sizeof(float)); }
void put(float *target, float a, float b = 0, float c = 0, float d = 0)
{
    target[0] = a;
    target[1] = b;
    target[2] = c;
    target[3] = d;
}

QSize boundedSize(QSizeF wanted, QSizeF limit)
{
    if (limit.width() > 0 && limit.height() > 0 && (wanted.width() > limit.width() || wanted.height() > limit.height()))
        wanted.scale(limit, Qt::KeepAspectRatio);
    return QSize(qBound(1, int(std::ceil(wanted.width())), 8192), qBound(1, int(std::ceil(wanted.height())), 8192));
}

}

GpuRenderer::GpuRenderer(QRhi *rhi)
    : m_rhi(rhi)
{
    m_vertex = loadShader("quad.vert");
    m_fragment = loadShader("fx.frag");
    if (!m_rhi) {
        m_error = "no graphics device";
        return;
    }
    if (!m_vertex.isValid() || !m_fragment.isValid()) {
        m_error = "the shaders are missing from this build";
        return;
    }
    m_valid = true;
}

GpuRenderer::~GpuRenderer()
{
    for (Texture *texture : m_textures) {
        delete texture->target;
        delete texture->pass;
        delete texture->texture;
        delete texture;
    }
    for (Draw &draw : m_draws) {
        delete draw.bindings;
        delete draw.uniforms;
    }
    qDeleteAll(m_pipelines);
    delete m_layout;
    delete m_layoutBuffer;
    delete m_dummy;
    delete m_sampler;
    delete m_quad;
}

QMatrix4x4 GpuRenderer::yuvMatrix(int colorspace, bool fullRange)
{
    const double kr = colorspace == 601 ? 0.299 : colorspace == 2020 ? 0.2627 : 0.2126;
    const double kb = colorspace == 601 ? 0.114 : colorspace == 2020 ? 0.0593 : 0.0722;
    const double kg = 1 - kr - kb;
    const double ys = fullRange ? 1.0 : 255.0 / 219.0, yo = fullRange ? 0.0 : -16.0 / 255.0;
    const double cs = fullRange ? 1.0 : 255.0 / 224.0, co = -128.0 / 255.0;
    const double rv = 2 * (1 - kr), gu = 2 * kb * (1 - kb) / kg, gv = 2 * kr * (1 - kr) / kg, bu = 2 * (1 - kb);
    return QMatrix4x4(float(ys), 0, float(rv * cs), float(ys * yo + rv * cs * co),
                      float(ys), float(-gu * cs), float(-gv * cs), float(ys * yo - (gu + gv) * cs * co),
                      float(ys), float(bu * cs), 0, float(ys * yo + bu * cs * co),
                      0, 0, 0, 1);
}

bool GpuRenderer::ensureBase(QRhiResourceUpdateBatch *updates)
{
    if (m_baseReady)
        return true;
    static const float quad[] = {-0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f};
    m_quad = m_rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, sizeof(quad));
    m_sampler = m_rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                  QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
    m_dummy = m_rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1));
    m_layoutBuffer = m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(Uniforms));
    if (!m_quad->create() || !m_sampler->create() || !m_dummy->create() || !m_layoutBuffer->create()) {
        m_error = "couldn't create GPU buffers";
        m_valid = false;
        return false;
    }
    m_layout = m_rhi->newShaderResourceBindings();
    const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
    m_layout->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, stages, m_layoutBuffer),
                           QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler),
                           QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler),
                           QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler),
                           QRhiShaderResourceBinding::sampledTexture(4, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler)});
    m_layout->create();
    updates->uploadStaticBuffer(m_quad, quad);
    QImage black(1, 1, QImage::Format_RGBA8888);
    black.fill(Qt::transparent);
    updates->uploadTexture(m_dummy, black);
    m_baseReady = true;
    return true;
}

GpuRenderer::Texture *GpuRenderer::acquire(QSize size, QRhiTexture::Format format, bool renderTarget)
{
    for (Texture *texture : m_textures)
        if (!texture->used && texture->size == size && texture->format == format && texture->renderTarget == renderTarget) {
            texture->used = true;
            return texture;
        }
    auto *texture = new Texture;
    texture->size = size;
    texture->format = format;
    texture->renderTarget = renderTarget;
    texture->texture = m_rhi->newTexture(format, size, 1,
                                         renderTarget ? QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource
                                                      : QRhiTexture::Flags());
    if (!texture->texture->create()) {
        delete texture->texture;
        delete texture;
        return nullptr;
    }
    if (renderTarget) {
        texture->target = m_rhi->newTextureRenderTarget({QRhiColorAttachment(texture->texture)});
        texture->pass = texture->target->newCompatibleRenderPassDescriptor();
        texture->target->setRenderPassDescriptor(texture->pass);
        texture->target->create();
    }
    texture->used = true;
    m_textures.push_back(texture);
    return texture;
}

GpuRenderer::Draw *GpuRenderer::nextDraw()
{
    if (m_drawIndex >= m_draws.size()) {
        Draw draw;
        draw.uniforms = m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(Uniforms));
        draw.uniforms->create();
        draw.bindings = m_rhi->newShaderResourceBindings();
        m_draws.push_back(draw);
    }
    return &m_draws[m_drawIndex++];
}

void GpuRenderer::bind(Draw *draw, QRhiTexture *t0, QRhiTexture *t1, QRhiTexture *t2, QRhiTexture *t3)
{
    const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
    const auto fragment = QRhiShaderResourceBinding::FragmentStage;
    draw->bindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, stages, draw->uniforms),
                                 QRhiShaderResourceBinding::sampledTexture(1, fragment, t0 ? t0 : m_dummy, m_sampler),
                                 QRhiShaderResourceBinding::sampledTexture(2, fragment, t1 ? t1 : m_dummy, m_sampler),
                                 QRhiShaderResourceBinding::sampledTexture(3, fragment, t2 ? t2 : m_dummy, m_sampler),
                                 QRhiShaderResourceBinding::sampledTexture(4, fragment, t3 ? t3 : m_dummy, m_sampler)});
    draw->bindings->create();
}

QRhiGraphicsPipeline *GpuRenderer::pipeline(QRhiRenderPassDescriptor *pass, int blend)
{
    const QVector<quint32> format = pass->serializedFormat();
    QByteArray key(reinterpret_cast<const char *>(format.constData()), format.size() * sizeof(quint32));
    key.append(char(blend));
    if (QRhiGraphicsPipeline *existing = m_pipelines.value(key))
        return existing;

    QRhiGraphicsPipeline *ps = m_rhi->newGraphicsPipeline();
    QRhiGraphicsPipeline::TargetBlend b;
    b.enable = blend != kBlendReplace;
    b.srcAlpha = QRhiGraphicsPipeline::One;
    b.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
    switch (blend) {
    case 1: // add
        b.srcColor = QRhiGraphicsPipeline::One;
        b.dstColor = QRhiGraphicsPipeline::One;
        break;
    case 2: // multiply
        b.srcColor = QRhiGraphicsPipeline::DstColor;
        b.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
        break;
    case 3: // screen
        b.srcColor = QRhiGraphicsPipeline::One;
        b.dstColor = QRhiGraphicsPipeline::OneMinusSrcColor;
        break;
    default:
        b.srcColor = QRhiGraphicsPipeline::One;
        b.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
    }
    ps->setTargetBlends({b});
    ps->setTopology(QRhiGraphicsPipeline::TriangleStrip);
    ps->setShaderStages({{QRhiShaderStage::Vertex, m_vertex}, {QRhiShaderStage::Fragment, m_fragment}});
    QRhiVertexInputLayout layout;
    layout.setBindings({{2 * sizeof(float)}});
    layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}});
    ps->setVertexInputLayout(layout);
    ps->setShaderResourceBindings(m_layout);
    ps->setRenderPassDescriptor(pass);
    if (!ps->create()) {
        delete ps;
        return nullptr;
    }
    m_pipelines.insert(key, ps);
    return ps;
}

GpuRenderer::Uniforms GpuRenderer::baseUniforms(const QMatrix4x4 &projection, const QMatrix4x4 &model) const
{
    Uniforms u{};
    put(u.mvp, projection * model);
    put(u.model, model);
    put(u.yuv, QMatrix4x4());
    put(u.c3, 100, 0, 0, 0);
    put(u.misc, kModeRgba, 0, 1, 0);
    put(u.fx3, 0, 1, 0, 0.5f);
    return u;
}

void GpuRenderer::drawQuad(QRhiCommandBuffer *cb, QRhiRenderPassDescriptor *pass, int blend, Draw *draw, QSize targetSize)
{
    QRhiGraphicsPipeline *ps = pipeline(pass, blend);
    if (!ps)
        return;
    cb->setGraphicsPipeline(ps);
    cb->setViewport(QRhiViewport(0, 0, targetSize.width(), targetSize.height()));
    cb->setShaderResources(draw->bindings);
    const QRhiCommandBuffer::VertexInput input(m_quad, 0);
    cb->setVertexInput(0, 1, &input);
    cb->draw(4);
}

static QMatrix4x4 projectionFor(QRhi *rhi, QSize size)
{
    QMatrix4x4 projection = rhi->clipSpaceCorrMatrix();
    projection.ortho(0, size.width(), size.height(), 0, -1, 1);
    return projection;
}

static QMatrix4x4 fullQuad(QSize size)
{
    QMatrix4x4 model;
    model.translate(size.width() / 2.0f, size.height() / 2.0f);
    model.scale(size.width(), size.height());
    return model;
}
