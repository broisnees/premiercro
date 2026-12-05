#include "gpurenderer.h"

#include "colorlut.h"
#include "maskshape.h"

#include <QFile>
#include <QTransform>
#include <cmath>
#include <cstring>

namespace {

constexpr int kModeRgba = 0, kModeYuv = 1, kModeNv12 = 2, kModeSolid = 3, kModeBlur = 4, kModeComposite = 5;
constexpr int kBlendReplace = 4;
constexpr int kBlendTransition = 8; // normal blending, drawn by transition.frag
constexpr int kBlendAccumulate = 9; // adds color and alpha: motion blur's samples (motionblur_gpu.cpp)

// transition.frag's view of the uniform buffer: the vertex shader's two
// matrices, then transitions::pack()'s numbers and where the frame sits.
struct alignas(16) TransitionUniforms {
    float mvp[16];
    float model[16];
    float values[32];
};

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
    m_transitionFragment = loadShader("transition.frag");
    if (!m_rhi) {
        m_error = "no graphics device";
        return;
    }
    if (!m_vertex.isValid() || !m_fragment.isValid() || !m_transitionFragment.isValid()) {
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
    qDeleteAll(m_stylePipelines);
    qDeleteAll(m_fxPipelines);
    delete m_layout;
    delete m_layoutBuffer;
    delete m_dummy;
    delete m_sampler;
    delete m_quad;
}

QMatrix4x4 GpuRenderer::yuvMatrix(int colorspace, bool fullRange, int bits)
{
    const double kr = colorspace == 601 ? 0.299 : colorspace == 2020 ? 0.2627 : 0.2126;
    const double kb = colorspace == 601 ? 0.114 : colorspace == 2020 ? 0.0593 : 0.0722;
    const double kg = 1 - kr - kb;
    // Limited range scales with depth: black 16 at 8 bits is 64 at 10.
    const double unit = double(1 << (qBound(8, bits, 16) - 8)), top = double((1 << qBound(8, bits, 16)) - 1);
    const double ys = fullRange ? 1.0 : top / (219.0 * unit), yo = fullRange ? 0.0 : -16.0 * unit / top;
    const double cs = fullRange ? 1.0 : top / (224.0 * unit), co = -128.0 * unit / top;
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
                           QRhiShaderResourceBinding::sampledTexture(4, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler),
                           QRhiShaderResourceBinding::sampledTexture(5, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler)});
    m_layout->create();
    m_deepTextures = m_rhi->isTextureFormatSupported(QRhiTexture::R16) && m_rhi->isTextureFormatSupported(QRhiTexture::RG16);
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

void GpuRenderer::bind(Draw *draw, QRhiTexture *t0, QRhiTexture *t1, QRhiTexture *t2, QRhiTexture *t3, QRhiTexture *t4)
{
    const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
    const auto fragment = QRhiShaderResourceBinding::FragmentStage;
    draw->bindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, stages, draw->uniforms),
                                 QRhiShaderResourceBinding::sampledTexture(1, fragment, t0 ? t0 : m_dummy, m_sampler),
                                 QRhiShaderResourceBinding::sampledTexture(2, fragment, t1 ? t1 : m_dummy, m_sampler),
                                 QRhiShaderResourceBinding::sampledTexture(3, fragment, t2 ? t2 : m_dummy, m_sampler),
                                 QRhiShaderResourceBinding::sampledTexture(4, fragment, t3 ? t3 : m_dummy, m_sampler),
                                 QRhiShaderResourceBinding::sampledTexture(5, fragment, t4 ? t4 : m_dummy, m_sampler)});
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
    case kBlendAccumulate:
        b.srcColor = b.srcAlpha = QRhiGraphicsPipeline::One;
        b.dstColor = b.dstAlpha = QRhiGraphicsPipeline::One;
        break;
    default:
        b.srcColor = QRhiGraphicsPipeline::One;
        b.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
    }
    ps->setTargetBlends({b});
    ps->setTopology(QRhiGraphicsPipeline::TriangleStrip);
    ps->setShaderStages({{QRhiShaderStage::Vertex, m_vertex},
                         {QRhiShaderStage::Fragment, blend == kBlendTransition ? m_transitionFragment : m_fragment}});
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

GpuRenderer::Texture *GpuRenderer::prepare(QRhiCommandBuffer *cb, const Layer &layer, double scale)
{
    if (layer.kind == Layer::Solid)
        return nullptr;
    const bool flipRt = m_rhi->isYUpInFramebuffer();
    QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
    const QSizeF shown = layer.size * scale;

    QSize size;
    int mode = kModeRgba;
    bool flip = false;
    bool premultiplied = false;
    QMatrix4x4 yuv;
    QRhiTexture *t0 = nullptr, *t1 = nullptr, *t2 = nullptr;
    float transfer = 0, sampleScale = 1;
    bool turned = false;

    if (layer.kind == Layer::Frame && layer.frame && layer.frame->deep() && !m_deepTextures) {
        // No 16-bit textures here (OpenGL ES 2, say): the frame comes up as
        // 8-bit RGBA, converted and tone-mapped on the CPU like the
        // software renderer does it.
        const VideoFrame &frame = *layer.frame;
        turned = frame.rotation == 90 || frame.rotation == 270;
        QImage image = frame.toImage({}, layer.toneMap);
        if (turned) // toImage() turns the picture; the composite turns it again
            image = image.transformed(QTransform().rotate(-frame.rotation));
        const QSizeF unrotatedShown = turned ? shown.transposed() : shown;
        size = boundedSize(unrotatedShown, image.size());
        Texture *texture = acquire(image.size(), QRhiTexture::RGBA8, false);
        if (!texture) {
            updates->release();
            return nullptr;
        }
        updates->uploadTexture(texture->texture, image);
        t0 = texture->texture;
    } else if (layer.kind == Layer::Frame && layer.frame) {
        const VideoFrame &frame = *layer.frame;
        turned = frame.rotation == 90 || frame.rotation == 270;
        const QSizeF unrotatedShown = turned ? shown.transposed() : shown;
        const QSizeF unrotatedDisplay = turned ? QSizeF(frame.display).transposed() : QSizeF(frame.display);
        size = boundedSize(unrotatedShown, unrotatedDisplay);
        const QSize full(frame.width, frame.height), half((frame.width + 1) / 2, (frame.height + 1) / 2);
        auto upload = [&](QSize planeSize, QRhiTexture::Format format, int plane, int bytesPerPixel) {
            Texture *texture = acquire(planeSize, format, false);
            if (!texture)
                return static_cast<QRhiTexture *>(nullptr);
            QRhiTextureSubresourceUploadDescription description(frame.data(plane), quint32(frame.stride(plane) * planeSize.height()));
            description.setDataStride(quint32(frame.stride(plane)));
            description.setSourceSize(planeSize);
            Q_UNUSED(bytesPerPixel)
            updates->uploadTexture(texture->texture, QRhiTextureUploadDescription({0, 0, description}));
            return texture->texture;
        };
        if (frame.format == VideoFrame::YUV420P) {
            mode = kModeYuv;
            t0 = upload(full, QRhiTexture::R8, 0, 1);
            t1 = upload(half, QRhiTexture::R8, 1, 1);
            t2 = upload(half, QRhiTexture::R8, 2, 1);
        } else if (frame.format == VideoFrame::NV12) {
            mode = kModeNv12;
            t0 = upload(full, QRhiTexture::R8, 0, 1);
            t1 = upload(half, QRhiTexture::RG8, 1, 2);
        } else if (frame.format == VideoFrame::YUV420P16) {
            mode = kModeYuv;
            t0 = upload(full, QRhiTexture::R16, 0, 2);
            t1 = upload(half, QRhiTexture::R16, 1, 2);
            t2 = upload(half, QRhiTexture::R16, 2, 2);
        } else if (frame.format == VideoFrame::P010) {
            mode = kModeNv12;
            t0 = upload(full, QRhiTexture::R16, 0, 2);
            t1 = upload(half, QRhiTexture::RG16, 1, 4);
        } else {
            t0 = upload(full, QRhiTexture::RGBA8, 0, 4);
        }
        yuv = yuvMatrix(frame.colorspace, frame.fullRange, frame.bits);
        sampleScale = frame.sampleScale();
        transfer = frame.format == VideoFrame::RGBA ? 0 : frame.transfer;
        if (!t0) {
            updates->release();
            return nullptr;
        }
    } else if (layer.kind == Layer::Image && !layer.image.isNull()) {
        const QImage image = layer.image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        size = boundedSize(shown, image.size());
        Texture *texture = acquire(image.size(), QRhiTexture::RGBA8, false);
        if (!texture) {
            updates->release();
            return nullptr;
        }
        updates->uploadTexture(texture->texture, image);
        t0 = texture->texture;
        premultiplied = true;
    } else if (layer.kind == Layer::Nested && layer.nested) {
        const QSize nestedSize = boundedSize(shown, QSizeF(layer.nested->width, layer.nested->height));
        updates->release();
        Texture *nested = renderNested(cb, *layer.nested, nestedSize);
        if (!nested)
            return nullptr;
        updates = m_rhi->nextResourceUpdateBatch();
        size = nestedSize;
        t0 = nested->texture;
        flip = flipRt;
        premultiplied = true;
    } else {
        updates->release();
        return nullptr;
    }

    // Room around the layer, as a fraction of the padded texture per side.
    QSizeF padFraction;
    if (layer.pad > 0 && !layer.size.isEmpty()) {
        QSizeF grow((layer.size.width() + 2 * layer.pad) / layer.size.width(),
                    (layer.size.height() + 2 * layer.pad) / layer.size.height());
        if (turned)
            grow.transpose();
        size = QSize(qBound(1, int(std::ceil(size.width() * grow.width())), 8192),
                     qBound(1, int(std::ceil(size.height() * grow.height())), 8192));
        padFraction = QSizeF((1 - 1 / grow.width()) / 2, (1 - 1 / grow.height()) / 2);
    }
    Texture *target = acquire(size, QRhiTexture::RGBA8, true);
    if (!target) {
        updates->release();
        return nullptr;
    }
    Draw *draw = nextDraw();
    Uniforms u = baseUniforms(projectionFor(m_rhi, size), fullQuad(size));
    put(u.yuv, yuv);
    put(u.crop, layer.crop.left(), layer.crop.top(), layer.crop.right(), layer.crop.bottom());
    const ColorParams &c = layer.color;
    put(u.c1, c.exposure, c.contrast, c.highlights, c.shadows);
    put(u.c2, c.whites, c.blacks, c.temperature, c.tint);
    put(u.c3, c.saturation, c.vibrance, c.bw, c.invert);
    put(u.tintBlack, c.tintBlack.redF(), c.tintBlack.greenF(), c.tintBlack.blueF(), c.tintAmount);
    QRhiTexture *lutTexture = nullptr;
    if (c.lut && !c.lut->isNull()) {
        if (Texture *texture = acquire(c.lut->image.size(), QRhiTexture::RGBA8, false)) {
            updates->uploadTexture(texture->texture, c.lut->image);
            lutTexture = texture->texture;
        }
    }
    put(u.tintWhite, c.tintWhite.redF(), c.tintWhite.greenF(), c.tintWhite.blueF(), lutTexture ? c.lut->size : 0);
    put(u.misc, mode, flip ? 1 : 0, 1, c.active ? 1 : 0);
    put(u.wipe, 0, 0, 0, premultiplied ? 1 : 0);
    const SourceParams &sp = layer.source;
    put(u.fx1, sp.mosaicX, sp.mosaicY, (sp.flipH ? 1 : 0) + (sp.flipV ? 2 : 0), sp.sharpen);
    put(u.fx2, sp.key ? 1 : 0, sp.keyTolerance, sp.keySoftness, sp.keySpill);
    const QColor &k = sp.keyColor;
    put(u.keyColor, k.redF(), k.greenF(), k.blueF(), k.greenF() >= k.redF() && k.greenF() >= k.blueF() ? 1 : k.blueF() >= k.redF() ? 2 : 0);
    put(u.fx3, c.brightness, c.gamma, c.vignette, c.vignetteMid);
    const QSize sourceSize = layer.kind == Layer::Frame && layer.frame ? QSize(layer.frame->width, layer.frame->height)
                           : layer.kind == Layer::Image ? layer.image.size() : size;
    // w: a Lumetri mask's opacity (negative inverted), 0 for none.
    const Layer::ColorMask &colorMask = layer.colorMask;
    // The coverage is drawn inverted and faded (layerfx::maskCoverage), so
    // the shader takes it as it is.
    const float colorMasked = colorMask.shape > 0 && c.active ? 1.0f : 0.0f;
    put(u.fx4, c.vignetteFeather, 1.0f / qMax(1, sourceSize.width()), 1.0f / qMax(1, sourceSize.height()), colorMasked);
    put(u.fx5, sp.mirror ? 1 : 0, sp.mirrorX, sp.mirrorY, sp.mirrorAngle);
    put(u.fx6, sp.noise, sp.noiseColor ? 1 : 0, sp.noiseSeed, sp.lens);
    put(u.fx7, sp.unsharpAmount, sp.unsharpRadius, sp.unsharpThreshold, float(qDegreesToRadians(layer.maskRotation)));
    put(u.fx9, transfer, sampleScale, colorpipe::options().tetrahedral ? 1 : 0, colorpipe::options().hdrWhite);
    // A shadow with stylize passes takes its color after them (gpustylize.cpp).
    const bool tintNow = layer.silhouette && layer.styles.isEmpty();
    put(u.fx10, float(padFraction.width()), float(padFraction.height()), tintNow ? 1 : 0, colorpipe::options().linearEffects ? 1 : 0);
    put(u.fx11, layer.silhouetteColor.redF(), layer.silhouetteColor.greenF(), layer.silhouetteColor.blueF(), sp.fields);
    put(u.fx12, layer.toneMap.method, layer.toneMap.gain, layer.toneMap.contrast, layer.toneMap.knee);
    put(u.fx13, layer.toneMap.highlightSat, layer.toneMap.gamutCompress ? 1 : 0, c.vignetteRound, 0);
    // Several masks, like a polygon or path, are drawn on the CPU (red) and
    // sampled; inverted and faded already, so the shader takes them as is.
    const bool severalMasks = layer.maskShape > 0 && !layer.maskMore.empty();
    if (layer.maskShape > 0) {
        // Feather and expansion are in layer pixels; the shader works in uv.
        const double w = qMax(1.0, layer.size.width()), h = qMax(1.0, layer.size.height());
        // y: Mask Opacity, negative when inverted.
        const float opacity = float(std::max(layer.maskOpacity, 0.0001));
        if (severalMasks)
            put(u.mask1, maskshape::Polygon, 1, 0, 0);
        else
            put(u.mask1, layer.maskShape, layer.maskInvert ? -opacity : opacity, float(layer.maskFeather / qMin(w, h)), float(layer.maskExpansion / qMin(w, h)));
        put(u.mask2, layer.maskRect.x(), layer.maskRect.y(), layer.maskRect.width(), layer.maskRect.height());
    }
    // Polygon and path masks: drawn on the CPU, feather included, and
    // sampled across the layer.
    // Red: Opacity's polygon or path; green: a Lumetri mask of any shape.
    QRhiTexture *maskTexture = nullptr;
    const bool opacityDrawn = layer.maskShape >= maskshape::Polygon || severalMasks;
    if ((opacityDrawn || colorMasked != 0) && !layer.size.isEmpty()) {
        const QSize maskSize = layer.size.toSize().scaled(1024, 1024, Qt::KeepAspectRatio).boundedTo(layer.size.toSize()).expandedTo(QSize(8, 8));
        auto boxOf = [&](const QRectF &r) {
            return QRectF(r.x() * layer.size.width(), r.y() * layer.size.height(), r.width() * layer.size.width(), r.height() * layer.size.height());
        };
        QImage mask(maskSize, QImage::Format_RGBA8888);
        mask.fill(Qt::black);
        QImage red;
        if (severalMasks) {
            layerfx::Pass::Mask all;
            all.shape = layer.maskShape;
            all.rect = layer.maskRect;
            all.rotation = layer.maskRotation;
            all.expansion = layer.maskExpansion;
            all.feather = layer.maskFeather;
            all.opacity = layer.maskOpacity;
            all.invert = layer.maskInvert;
            all.points = layer.maskPoints;
            all.layerSize = layer.size;
            all.more = layer.maskMore;
            red = layerfx::maskCoverage(all, maskSize);
        } else if (opacityDrawn) {
            red = maskshape::coverage(layer.maskShape, boxOf(layer.maskRect), layer.maskRotation, layer.maskExpansion, layer.maskFeather,
                                      layer.maskPoints, layer.size, maskSize);
        }
        QImage green;
        if (colorMasked != 0) {
            Layer::ColorMask sized = colorMask;
            sized.layerSize = layer.size;
            green = layerfx::maskCoverage(sized, maskSize);
        }
        for (int y = 0; y < maskSize.height(); ++y) {
            uchar *line = mask.scanLine(y);
            for (int x = 0; x < maskSize.width(); ++x) {
                line[x * 4] = red.isNull() ? 0 : red.constScanLine(y)[x];
                line[x * 4 + 1] = green.isNull() ? 0 : green.constScanLine(y)[x];
            }
        }
        if (Texture *texture = acquire(mask.size(), QRhiTexture::RGBA8, false)) {
            updates->uploadTexture(texture->texture, mask);
            maskTexture = texture->texture;
        }
    }
    updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
    bind(draw, t0, t1, t2, lutTexture, maskTexture);
    cb->beginPass(target->target, Qt::transparent, {1.0f, 0}, updates);
    drawQuad(cb, target->pass, kBlendReplace, draw, size);
    cb->endPass();

    if (!layer.styles.isEmpty())
        target = stylize(cb, target, layer, padFraction);

    if (layer.blur > 0.5) {
        // Separable Gaussian: across into a scratch texture, then down back.
        const float radius = float(layer.blur * size.width() / qMax(1.0, (turned ? layer.size.height() : layer.size.width()) + 2 * layer.pad));
        Texture *scratch = acquire(size, QRhiTexture::RGBA8, true);
        if (scratch) {
            for (int direction = 0; direction < 2; ++direction) {
                Texture *from = direction == 0 ? target : scratch;
                Texture *to = direction == 0 ? scratch : target;
                QRhiResourceUpdateBatch *blurUpdates = m_rhi->nextResourceUpdateBatch();
                Draw *blurDraw = nextDraw();
                Uniforms b = baseUniforms(projectionFor(m_rhi, size), fullQuad(size));
                put(b.misc, kModeBlur, flipRt ? 1 : 0, 1, 0);
                if (layer.blurAngle >= 0) {
                    // Directional: both passes along the angle, each half as long.
                    const double a = qDegreesToRadians(layer.blurAngle);
                    put(b.blur, float(std::cos(a) / size.width()), float(std::sin(a) / size.height()), radius * 0.7f, 0);
                } else {
                    put(b.blur, direction == 0 ? 1.0f / size.width() : 0, direction == 1 ? 1.0f / size.height() : 0, radius, 0);
                }
                blurUpdates->updateDynamicBuffer(blurDraw->uniforms, 0, sizeof(Uniforms), &b);
                bind(blurDraw, from->texture);
                cb->beginPass(to->target, Qt::transparent, {1.0f, 0}, blurUpdates);
                drawQuad(cb, to->pass, kBlendReplace, blurDraw, size);
                cb->endPass();
            }
            scratch->used = true;
        }
    }
    if (!layer.fx.isEmpty())
        target = applyFx(cb, target, layer);
    return target;
}

std::array<GpuRenderer::Texture *, 3> GpuRenderer::prepareTransition(QRhiCommandBuffer *cb, const Layer &layer, QSize size)
{
    std::array<Texture *, 3> side{nullptr, nullptr, nullptr};
    FrameLayers empty;
    empty.transparent = true;
    side[0] = renderNested(cb, layer.from ? *layer.from : empty, size);
    side[1] = renderNested(cb, layer.to ? *layer.to : empty, size);
    const QImage &gradient = layer.transition.gradient;
    if (!gradient.isNull()) {
        const QImage image = gradient.convertToFormat(QImage::Format_RGBA8888);
        if ((side[2] = acquire(image.size(), QRhiTexture::RGBA8, false))) {
            QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
            updates->uploadTexture(side[2]->texture, image);
            cb->resourceUpdate(updates);
        }
    }
    return side;
}

GpuRenderer::Texture *GpuRenderer::renderNested(QRhiCommandBuffer *cb, const FrameLayers &frame, QSize size)
{
    Texture *target = acquire(size, QRhiTexture::RGBA8, true);
    if (!target)
        return nullptr;
    composite(cb, target->target, target->pass, frame, QRectF(QPointF(0, 0), QSizeF(size)),
              frame.transparent ? QColor(Qt::transparent) : QColor(Qt::black), true, {}, size);
    return target;
}

void GpuRenderer::composite(QRhiCommandBuffer *cb, QRhiRenderTarget *target, QRhiRenderPassDescriptor *pass,
                            const FrameLayers &frame, const QRectF &viewport, const QColor &background, bool clearAll,
                            const QVector<Overlay> &overlays, QSize targetSize)
{
    Q_UNUSED(clearAll)
    const double scale = viewport.width() / qMax(1, frame.width);
    QVector<Texture *> prepared, mattes;
    QVector<Texture *> blurred(frame.layers.size(), nullptr); // motion blur's averages, by layer
    QVector<std::array<Texture *, 3>> sides(frame.layers.size(), {nullptr, nullptr, nullptr});
    prepared.reserve(frame.layers.size());
    const QSize viewportSize = viewport.size().toSize().expandedTo(QSize(1, 1));
    for (const Layer &layer : frame.layers) {
        if (layer.kind == Layer::Transition) {
            // Both sides of a transition, drawn alone the size of the frame.
            std::array<Texture *, 3> &side = sides[prepared.size()];
            side = prepareTransition(cb, layer, viewportSize);
            prepared.append(side[0] && side[1] ? side[1] : nullptr);
            mattes.append(nullptr);
            continue;
        }
        prepared.append(prepare(cb, layer, scale));
        if (!layer.motionSamples.isEmpty() && (prepared.last() || layer.kind == Layer::Solid))
            blurred[prepared.size() - 1] = motionBlur(cb, layer, prepared.last(), viewport, scale, targetSize, frame.linear);
        // A Track Matte Key's matte, drawn the size of this frame's viewport
        // so the composite can look it up by position.
        mattes.append(layer.matte ? renderNested(cb, *layer.matte, viewport.size().toSize().expandedTo(QSize(1, 1))) : nullptr);
    }
    const QColor frameColor = frame.transparent ? QColor(Qt::transparent) : QColor(Qt::black);
    const bool linear = frame.linear;

    const QMatrix4x4 projection = projectionFor(m_rhi, targetSize);
    const bool flipRt = m_rhi->isYUpInFramebuffer();
    struct Pending { Draw *draw; int blend; };

    // Draws for one layer composited normally into a target of targetSize.
    auto layerDraw = [&](QRhiResourceUpdateBatch *updates, int index) -> Draw * {
        const Layer &layer = frame.layers[index];
        Texture *texture = prepared[index];
        Draw *draw = nextDraw();
        if (layer.kind == Layer::Transition) {
            QMatrix4x4 model;
            model.translate(float(viewport.center().x()), float(viewport.center().y()));
            model.scale(float(viewport.width()), float(viewport.height()));
            TransitionUniforms u{};
            put(u.mvp, projection * model);
            put(u.model, model);
            const transitions::Packed packed = transitions::pack(layer.transition, QSizeF(frame.width, frame.height), viewport.size());
            std::copy(packed.begin(), packed.end(), u.values);
            put(u.values + 28, float(viewport.x()), float(viewport.y()), flipRt ? 1 : 0, linear ? 1 : 0);
            updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(TransitionUniforms), &u);
            const std::array<Texture *, 3> &side = sides[index];
            bind(draw, side[0]->texture, side[1]->texture, side[2] ? side[2]->texture : nullptr);
            return draw;
        }
        if (Texture *average = blurred[index]) {
            // Motion blur: the samples' average, already placed in a
            // target-sized texture, goes in with the layer's opacity and matte.
            Uniforms u = baseUniforms(projection, fullQuad(targetSize));
            put(u.misc, kModeComposite, flipRt ? 1 : 0, float(layer.opacity), 0);
            put(u.seq, float(viewport.x()), float(viewport.y()), float(viewport.width()), float(viewport.height()));
            put(u.fx8, layer.matte ? 1 : 0, layer.matteLuma ? 1 : 0, layer.matteInvert ? 1 : 0, 0);
            updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
            Texture *matte = mattes[index];
            bind(draw, average->texture, matte ? matte->texture : nullptr);
            return draw;
        }
        const int turn = layer.kind == Layer::Frame && layer.frame ? layer.frame->rotation : 0;
        const QSizeF unrotated = ((turn == 90 || turn == 270) ? layer.size.transposed() : layer.size)
                                 + QSizeF(2 * layer.pad, 2 * layer.pad);
        QMatrix4x4 model;
        const QPointF pivot = viewport.topLeft() + (layer.center + layer.anchor) * scale;
        model.translate(float(pivot.x()), float(pivot.y()));
        model.rotate(float(layer.rotation + (layer.kind == Layer::Solid ? 0 : turn)), 0, 0, 1);
        model.translate(float(-layer.anchor.x() * scale), float(-layer.anchor.y() * scale));
        model.scale(float(unrotated.width() * scale), float(unrotated.height() * scale));
        Uniforms u = baseUniforms(projection, model);
        if (layer.kind == Layer::Solid) {
            put(u.misc, kModeSolid, 0, float(layer.opacity), 0);
            put(u.solid, layer.solid.redF(), layer.solid.greenF(), layer.solid.blueF(), layer.solid.alphaF());
        } else {
            put(u.misc, kModeComposite, flipRt ? 1 : 0, float(layer.opacity), 0);
        }
        put(u.seq, float(viewport.x()), float(viewport.y()), float(viewport.width()), float(viewport.height()));
        Texture *matte = mattes[index];
        put(u.fx8, layer.matte ? 1 : 0, layer.matteLuma ? 1 : 0, layer.matteInvert ? 1 : 0, linear ? 1 : 0);
        updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
        // A matte that couldn't render still hides the layer, as an empty one would.
        bind(draw, texture ? texture->texture : nullptr, matte ? matte->texture : nullptr);
        return draw;
    };
    auto solidDraw = [&](QRhiResourceUpdateBatch *updates, const QRectF &rect, const QColor &color) -> Draw * {
        Draw *draw = nextDraw();
        QMatrix4x4 model;
        model.translate(float(rect.center().x()), float(rect.center().y()));
        model.scale(float(rect.width()), float(rect.height()));
        Uniforms u = baseUniforms(projection, model);
        put(u.misc, kModeSolid, 0, 1, 0);
        put(u.solid, color.redF(), color.greenF(), color.blueF(), color.alphaF());
        updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
        bind(draw, nullptr);
        return draw;
    };
    auto fullDraw = [&](QRhiResourceUpdateBatch *updates, int mode, QRhiTexture *t0, QRhiTexture *t1, int blend,
                        int toGamma = 0) -> Draw * {
        Draw *draw = nextDraw();
        Uniforms u = baseUniforms(projection, fullQuad(targetSize));
        put(u.misc, mode, flipRt ? 1 : 0, 1, 0);
        put(u.fx4, 0, 0, 0, float(blend));
        put(u.fx8, 0, 0, 0, toGamma ? 2 : 0);
        updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
        bind(draw, t0, t1);
        return draw;
    };
    auto drawable = [&](int i) { return frame.layers[i].kind == Layer::Solid || prepared[i] || blurred[i]; };
    auto pipelineFor = [&](int i) { return frame.layers[i].kind == Layer::Transition ? kBlendTransition : 0; };

    // Composite in Linear Color goes the accumulating way below, in half
    // floats where there are some: each layer goes in as linear light and
    // the sum comes back to gamma at the end.
    bool advanced = linear;
    for (int i = 0; i < frame.layers.size(); ++i)
        advanced |= drawable(i) && frame.layers[i].blend != effects::Normal;

    if (!advanced) {
        // Everything is Normal: one pass straight into the target.
        QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
        QVector<Pending> draws;
        if (!frame.transparent)
            draws.append({solidDraw(updates, viewport, Qt::black), kBlendReplace});
        for (int i = 0; i < frame.layers.size(); ++i)
            if (drawable(i))
                draws.append({layerDraw(updates, i), pipelineFor(i)});
        for (const Overlay &overlay : overlays)
            draws.append({solidDraw(updates, overlay.rect, overlay.color), 0});
        cb->beginPass(target, background, {1.0f, 0}, updates);
        for (const Pending &p : draws)
            drawQuad(cb, pass, p.blend, p.draw, targetSize);
        cb->endPass();
        return;
    }

    // Blend modes need the backdrop: accumulate into a texture; each
    // blended layer renders alone, then a shader pass mixes it in.
    const QRhiTexture::Format accumulation = linear && m_rhi->isTextureFormatSupported(QRhiTexture::RGBA16F)
                                                 ? QRhiTexture::RGBA16F : QRhiTexture::RGBA8;
    Texture *accumulate = acquire(targetSize, accumulation, true);
    Texture *spare = acquire(targetSize, accumulation, true);
    Texture *single = acquire(targetSize, accumulation, true);
    if (!accumulate || !spare || !single)
        return;
    QVector<Pending> run;
    QRhiResourceUpdateBatch *runUpdates = m_rhi->nextResourceUpdateBatch();
    bool first = true;
    auto flushRun = [&] {
        if (run.isEmpty() && !first)
            return;
        // The first pass clears; later ones redraw the accumulated image
        // as their base, since a pass starts from a cleared target.
        Texture *into = first ? accumulate : spare;
        QVector<Pending> draws;
        if (first) {
            draws.append({solidDraw(runUpdates, QRectF(QPointF(0, 0), QSizeF(targetSize)), background), kBlendReplace});
            draws.append({solidDraw(runUpdates, viewport, frameColor), kBlendReplace});
        } else {
            draws.append({fullDraw(runUpdates, kModeComposite, accumulate->texture, nullptr, 0), kBlendReplace});
        }
        draws += run;
        cb->beginPass(into->target, Qt::transparent, {1.0f, 0}, runUpdates);
        for (const Pending &p : draws)
            drawQuad(cb, into->pass, p.blend, p.draw, targetSize);
        cb->endPass();
        if (!first)
            std::swap(accumulate, spare);
        first = false;
        run.clear();
        runUpdates = m_rhi->nextResourceUpdateBatch();
    };
    for (int i = 0; i < frame.layers.size(); ++i) {
        if (!drawable(i))
            continue;
        const Layer &layer = frame.layers[i];
        if (layer.blend == effects::Normal) {
            run.append({layerDraw(runUpdates, i), pipelineFor(i)});
            continue;
        }
        flushRun();
        // The layer alone, then blended onto the backdrop.
        QRhiResourceUpdateBatch *u1 = m_rhi->nextResourceUpdateBatch();
        Draw *alone = layerDraw(u1, i);
        cb->beginPass(single->target, Qt::transparent, {1.0f, 0}, u1);
        drawQuad(cb, single->pass, pipelineFor(i), alone, targetSize);
        cb->endPass();
        QRhiResourceUpdateBatch *u2 = m_rhi->nextResourceUpdateBatch();
        Draw *mix = fullDraw(u2, 6, accumulate->texture, single->texture, layer.blend);
        cb->beginPass(spare->target, Qt::transparent, {1.0f, 0}, u2);
        drawQuad(cb, spare->pass, kBlendReplace, mix, targetSize);
        cb->endPass();
        std::swap(accumulate, spare);
    }
    flushRun();
    runUpdates->release();

    QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
    QVector<Pending> draws;
    draws.append({fullDraw(updates, kModeComposite, accumulate->texture, nullptr, 0, linear ? 1 : 0), kBlendReplace});
    for (const Overlay &overlay : overlays)
        draws.append({solidDraw(updates, overlay.rect, overlay.color), 0});
    cb->beginPass(target, background, {1.0f, 0}, updates);
    for (const Pending &p : draws)
        drawQuad(cb, pass, p.blend, p.draw, targetSize);
    cb->endPass();
}

void GpuRenderer::render(QRhiCommandBuffer *cb, QRhiRenderTarget *target, const FrameLayers &frame,
                         const QRectF &viewport, const QColor &background, const QVector<Overlay> &overlays)
{
    if (!m_valid || !cb || !target)
        return;
    QRhiResourceUpdateBatch *base = m_rhi->nextResourceUpdateBatch();
    if (!ensureBase(base)) {
        base->release();
        return;
    }
    cb->resourceUpdate(base);

    m_drawIndex = 0;
    for (Texture *texture : m_textures)
        texture->used = false;

    composite(cb, target, target->renderPassDescriptor(), frame, viewport, background, true, overlays,
              target->pixelSize());

    // Textures left over from bigger frames or more layers are freed once
    // they have sat unused for a while; the rest are reused next frame.
    if (m_textures.size() > 48) {
        for (auto it = m_textures.begin(); it != m_textures.end();) {
            if (!(*it)->used) {
                delete (*it)->target;
                delete (*it)->pass;
                delete (*it)->texture;
                delete *it;
                it = m_textures.erase(it);
            } else {
                ++it;
            }
        }
    }
}
