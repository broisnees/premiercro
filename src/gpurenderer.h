#pragma once

#include "compositor.h"

#include <QColor>
#include <QHash>
#include <QMatrix4x4>
#include <QRectF>
#include <rhi/qshader.h>
#include <rhi/qrhi.h>
#include <array>
#include <deque>
#include <vector>

// Draws a layer list on the GPU through QRhi (Vulkan, OpenGL, Metal or
// Direct3D, whatever the caller's QRhi runs on). The monitors use it inside
// Qt Quick; export uses it on an offscreen QRhi and reads the frames back,
// so both paths render the same pixels.
//
// Each layer takes two passes: its source (YUV planes, NV12, RGBA, a title,
// or a nested sequence rendered first) is converted, cropped and graded into
// a layer texture, optionally blurred, then composited into the target with
// its transform, opacity and blend mode. A transition draws both of its
// sides that way into textures the size of the frame, and transition.frag
// mixes them.
class GpuRenderer {
public:
    explicit GpuRenderer(QRhi *rhi);
    ~GpuRenderer();

    GpuRenderer(const GpuRenderer &) = delete;
    GpuRenderer &operator=(const GpuRenderer &) = delete;

    bool isValid() const { return m_valid; }
    QString error() const { return m_error; }

    struct Overlay {
        QRectF rect; // target pixels
        QColor color;
    };

    // Records into `cb` the passes that draw `frame` fitted into `viewport`
    // (target pixels, top-left origin). The rest of the target is cleared to
    // `background`. Must be called outside any pass.
    void render(QRhiCommandBuffer *cb, QRhiRenderTarget *target, const FrameLayers &frame, const QRectF &viewport,
                const QColor &background, const QVector<Overlay> &overlays = {});

    // YUV to R'G'B' for `bits`-deep samples read as fractions of their code
    // range (0..1023 for 10-bit).
    static QMatrix4x4 yuvMatrix(int colorspace, bool fullRange, int bits = 8);

private:
    struct Texture {
        QRhiTexture *texture = nullptr;
        QRhiTextureRenderTarget *target = nullptr;
        QRhiRenderPassDescriptor *pass = nullptr;
        QSize size;
        QRhiTexture::Format format = QRhiTexture::RGBA8;
        bool renderTarget = false;
        bool used = false;
    };
    struct Draw {
        QRhiBuffer *uniforms = nullptr;
        QRhiShaderResourceBindings *bindings = nullptr;
    };
    struct alignas(16) Uniforms {
        float mvp[16];
        float model[16];
        float yuv[16];
        float crop[4];
        float c1[4];
        float c2[4];
        float c3[4];
        float tintBlack[4];
        float tintWhite[4];
        float misc[4];
        float wipe[4];
        float solid[4];
        float blur[4];
        float seq[4];
        float fx1[4];
        float fx2[4];
        float keyColor[4];
        float fx3[4];
        float fx4[4];
        float mask1[4];
        float mask2[4];
        float fx5[4];
        float fx6[4];
        float fx7[4];
        float fx8[4];
        float fx9[4];
        float fx10[4];
        float fx11[4];
        float fx12[4];
        float fx13[4];
    };

    bool ensureBase(QRhiResourceUpdateBatch *updates);
    Texture *acquire(QSize size, QRhiTexture::Format format, bool renderTarget);
    Draw *nextDraw();
    QRhiGraphicsPipeline *pipeline(QRhiRenderPassDescriptor *pass, int blend);
    void bind(Draw *draw, QRhiTexture *t0, QRhiTexture *t1 = nullptr, QRhiTexture *t2 = nullptr, QRhiTexture *t3 = nullptr, QRhiTexture *t4 = nullptr);
    Uniforms baseUniforms(const QMatrix4x4 &projection, const QMatrix4x4 &model) const;

    // Produces the texture a layer composites from, recording its passes.
    Texture *prepare(QRhiCommandBuffer *cb, const Layer &layer, double scale);
    Texture *renderNested(QRhiCommandBuffer *cb, const FrameLayers &frame, QSize size);
    // A motion-blurred layer (Layer::motionSamples): its prepared texture
    // drawn at every sample into a target-sized texture, each at an equal
    // share, in motionblur_gpu.cpp. Composited in place of the layer.
    Texture *motionBlur(QRhiCommandBuffer *cb, const Layer &layer, Texture *source, const QRectF &viewport, double scale,
                        QSize targetSize, bool linear);
    // The layer's stylize passes (fx_stylize.h) over its prepared texture,
    // in gpustylize.cpp. Returns the texture holding the result.
    Texture *stylize(QRhiCommandBuffer *cb, Texture *layerTexture, const Layer &layer, QSizeF padFraction);
    QShader m_styleVertex;
    QShader m_styleFragment;
    QHash<QByteArray, QRhiGraphicsPipeline *> m_stylePipelines;
    // A transition's outgoing and incoming pictures and its gradient (or null).
    std::array<Texture *, 3> prepareTransition(QRhiCommandBuffer *cb, const Layer &layer, QSize size);
    bool m_deepTextures = false; // R16 and RG16 sample on this backend
    void composite(QRhiCommandBuffer *cb, QRhiRenderTarget *target, QRhiRenderPassDescriptor *pass,
                   const FrameLayers &frame, const QRectF &viewport, const QColor &background, bool clearAll,
                   const QVector<Overlay> &overlays, QSize targetSize);
    void drawQuad(QRhiCommandBuffer *cb, QRhiRenderPassDescriptor *pass, int blend, Draw *draw, QSize targetSize);

    // Layer effects after the source pass (layerfx.h), one pass each with
    // shaders/layerfx.frag; in gpurenderer_fx.cpp.
    Texture *applyFx(QRhiCommandBuffer *cb, Texture *layerTexture, const Layer &layer);
    QShader m_fxVertex;
    QShader m_fxFragment;
    QHash<QByteArray, QRhiGraphicsPipeline *> m_fxPipelines;

    QRhi *m_rhi;
    bool m_valid = false;
    bool m_baseReady = false;
    QString m_error;
    QShader m_vertex;
    QShader m_fragment;
    QShader m_transitionFragment;
    QRhiBuffer *m_quad = nullptr;
    QRhiSampler *m_sampler = nullptr;
    QRhiTexture *m_dummy = nullptr;
    QRhiBuffer *m_layoutBuffer = nullptr;
    QRhiShaderResourceBindings *m_layout = nullptr;
    QHash<QByteArray, QRhiGraphicsPipeline *> m_pipelines;
    std::vector<Texture *> m_textures;
    // A deque, so pointers handed out by nextDraw() stay valid while a
    // frame keeps adding draws (a vector would move them on growth).
    std::deque<Draw> m_draws;
    size_t m_drawIndex = 0;
    std::vector<QRhiResourceUpdateBatch *> m_pending;
};
