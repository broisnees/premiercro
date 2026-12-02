#include "exporter.h"
#include "mediajobs.h"

#include "compositor.h"
#include "gpurenderer.h"

#include <memory>
#if QT_CONFIG(vulkan)
#include <QVulkanInstance>
#include <QOffscreenSurface>
#endif

#include <QDir>
#include <algorithm>
#include <cstring>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QCoreApplication>
#include <QPainter>
#include <QSaveFile>
#include <QThread>
#include <cmath>

namespace {

const QSet<QString> &encoderCache()
{
    // A function-local static: built once, safely, even when the start-up
    // warm-up thread and the interface ask at the same time.
    static const QSet<QString> encoders = [] {
        QSet<QString> found;
        QProcess process;
        process.start("ffmpeg", {"-hide_banner", "-encoders"});
        if (process.waitForFinished(10'000))
            for (const QByteArray &line : process.readAllStandardOutput().split('\n')) {
                const QList<QByteArray> parts = line.simplified().split(' ');
                if (parts.size() >= 2 && parts[0].size() == 6)
                    found.insert(QString::fromUtf8(parts[1]));
            }
        return found;
    }();
    return encoders;
}

// ffmpeg lists GPU encoders it was built with, not ones this GPU runs (an
// RTX 20 card has no AV1 encoder), so each is tried once on a tiny clip. The
// tries run side by side, so the check costs one encoder start-up.
const QSet<QString> &workingHardwareEncoders()
{
    static const QSet<QString> working = [] {
        QSet<QString> found;
        const QStringList candidates{"h264_nvenc", "hevc_nvenc", "av1_nvenc"};
        std::vector<std::unique_ptr<QProcess>> runs;
        for (const QString &encoder : candidates) {
            if (!encoderCache().contains(encoder))
                continue;
            auto process = std::make_unique<QProcess>();
            process->setObjectName(encoder);
            process->start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i", "color=c=black:s=256x144:d=0.1",
                                      "-c:v", encoder, "-f", "null", "-"});
            runs.push_back(std::move(process));
        }
        for (auto &process : runs) {
            if (process->waitForFinished(8'000) && process->exitStatus() == QProcess::NormalExit && process->exitCode() == 0)
                found.insert(process->objectName());
            else
                process->kill();
            process->waitForFinished(1'000);
        }
        return found;
    }();
    return working;
}
}

Exporter::Exporter(QObject *parent)
    : QObject(parent)
{
}

Exporter::~Exporter()
{
    m_cancel = true;
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
    }
}

QList<Exporter::Preset> Exporter::availablePresets()
{
    const QString video = tr("Video"), stills = tr("Image Sequences"), sound = tr("Audio Only");
    const QList<Preset> all = {
        {"h264_nvenc", tr("H.264 · NVIDIA GPU (MP4)"), "mp4", "h264_nvenc", true, "video", video},
        {"hevc_nvenc", tr("H.265 · NVIDIA GPU (MP4)"), "mp4", "hevc_nvenc", true, "video", video},
        {"av1_nvenc", tr("AV1 · NVIDIA GPU (MP4)"), "mp4", "av1_nvenc", true, "video", video},
        {"h264", tr("H.264 (MP4)"), "mp4", "libx264", false, "video", video},
        {"hevc", tr("H.265 (MP4)"), "mp4", "libx265", false, "video", video},
        {"av1", tr("AV1 (MP4)"), "mp4", "libsvtav1", false, "video", video},
        {"vp9", tr("VP9 (WebM)"), "webm", "libvpx-vp9", false, "video", video},
        {"prores", tr("Apple ProRes 422 HQ (MOV)"), "mov", "prores_ks", false, "video", video},
        {"prores_lt", tr("Apple ProRes 422 LT (MOV)"), "mov", "prores_ks", false, "video", video},
        {"dnxhr", tr("DNxHR HQ (MOV)"), "mov", "dnxhd", false, "video", video},
        {"gif", tr("Animated GIF"), "gif", "gif", false, "video", video},
        {"png", tr("PNG Sequence"), "png", "png", false, "image", stills},
        {"jpeg", tr("JPEG Sequence"), "jpg", "mjpeg", false, "image", stills},
        {"wav", tr("Waveform Audio (WAV, 24-bit)"), "wav", "pcm_s24le", false, "audio", sound},
        {"mp3", tr("MP3"), "mp3", "libmp3lame", false, "audio", sound},
        {"aac", tr("AAC Audio (M4A)"), "m4a", "aac", false, "audio", sound},
    };
    QList<Preset> available;
    const QSet<QString> &encoders = encoderCache();
    const QSet<QString> &hardware = workingHardwareEncoders();
    for (const Preset &preset : all)
        if (encoders.contains(preset.encoder) && (!preset.hardware || hardware.contains(preset.encoder)))
            available.append(preset);
    return available;
}

Exporter::Settings Exporter::Settings::fromMap(const QVariantMap &map)
{
    Settings s;
    s.width = map.value("width", 0).toInt() / 2 * 2; // 4:2:0 needs even sizes
    s.height = map.value("height", 0).toInt() / 2 * 2;
    s.fpsNum = map.value("fpsNum", 0).toInt();
    s.fpsDen = qMax(1, map.value("fpsDen", 1).toInt());
    s.quality = map.value("quality", "high").toString();
    s.videoKbps = qMax(0, map.value("videoKbps", 0).toInt());
    s.audioKbps = qBound(32, map.value("audioKbps", 320).toInt(), 512);
    s.sidecarCaptions = map.value("sidecarCaptions", false).toBool();
    s.usePreviews = map.value("usePreviews", false).toBool();
    return s;
}

QStringList Exporter::encodeArguments(const Preset &preset, const Settings &s)
{
    // Quality steps from Draft to Best, per encoder's own scale.
    const int q = s.quality == "draft" ? 0 : s.quality == "good" ? 1 : s.quality == "best" ? 3 : 2;
    const QString kbps = QString::number(s.videoKbps) + "k";
    const QString maxrate = QString::number(s.videoKbps * 3 / 2) + "k", buffer = QString::number(s.videoKbps * 2) + "k";
    const QString audioRate = QString::number(s.audioKbps) + "k";
    const QString id = preset.id;
    QStringList a;
    auto rateOr = [&](const QStringList &byQuality) {
        if (s.videoKbps > 0)
            a += QStringList{"-b:v", kbps, "-maxrate", maxrate, "-bufsize", buffer};
        else
            a += byQuality;
    };
    if (id == "h264_nvenc" || id == "hevc_nvenc" || id == "av1_nvenc") {
        const int cq[] = {30, 25, id == "h264_nvenc" ? 19 : 23, 16};
        a += QStringList{"-c:v", preset.encoder, "-preset", q >= 2 ? "p5" : "p3", "-rc", "vbr"};
        if (s.videoKbps > 0)
            a += QStringList{"-b:v", kbps, "-maxrate", maxrate, "-bufsize", buffer};
        else
            a += QStringList{"-cq", QString::number(cq[q]), "-b:v", "0"};
        a += QStringList{"-pix_fmt", "yuv420p"};
        if (id == "hevc_nvenc")
            a += QStringList{"-tag:v", "hvc1"};
    } else if (id == "h264") {
        const int crf[] = {28, 23, 18, 15};
        a += QStringList{"-c:v", "libx264", "-preset", q == 3 ? "slow" : q == 0 ? "veryfast" : "medium"};
        rateOr({"-crf", QString::number(crf[q])});
        a += QStringList{"-pix_fmt", "yuv420p"};
    } else if (id == "hevc") {
        const int crf[] = {30, 26, 22, 18};
        a += QStringList{"-c:v", "libx265", "-preset", q == 3 ? "slow" : q == 0 ? "veryfast" : "medium"};
        rateOr({"-crf", QString::number(crf[q])});
        a += QStringList{"-pix_fmt", "yuv420p", "-tag:v", "hvc1"};
    } else if (id == "av1") {
        const int crf[] = {42, 36, 30, 24};
        a += QStringList{"-c:v", "libsvtav1", "-preset", q == 3 ? "5" : q == 0 ? "10" : "7"};
        if (s.videoKbps > 0)
            a += QStringList{"-b:v", kbps};
        else
            a += QStringList{"-crf", QString::number(crf[q])};
        a += QStringList{"-pix_fmt", "yuv420p"};
    } else if (id == "vp9") {
        const int crf[] = {40, 35, 31, 24};
        a += QStringList{"-c:v", "libvpx-vp9", "-row-mt", "1", "-deadline", q == 3 ? "good" : "realtime", "-cpu-used", q == 3 ? "2" : "5"};
        if (s.videoKbps > 0)
            a += QStringList{"-b:v", kbps};
        else
            a += QStringList{"-crf", QString::number(crf[q]), "-b:v", "0"};
        a += QStringList{"-pix_fmt", "yuv420p"};
    } else if (id == "prores" || id == "prores_lt") {
        a += QStringList{"-c:v", "prores_ks", "-profile:v", id == "prores" ? "3" : "1", "-pix_fmt", "yuv422p10le"};
    } else if (id == "dnxhr") {
        a += QStringList{"-c:v", "dnxhd", "-profile:v", "dnxhr_hq", "-pix_fmt", "yuv422p"};
    } else if (id == "gif") {
        // One palette for the whole clip keeps colors steady.
        a += QStringList{"-filter_complex", "[0:v]split[a][b];[a]palettegen=stats_mode=diff[p];[b][p]paletteuse=dither=bayer:bayer_scale=4",
              "-loop", "0"};
    } else if (id == "png") {
        a += QStringList{"-c:v", "png", "-pix_fmt", "rgb24"};
    } else if (id == "jpeg") {
        const int quality[] = {8, 5, 3, 2};
        a += QStringList{"-c:v", "mjpeg", "-q:v", QString::number(quality[q]), "-pix_fmt", "yuvj444p"};
    }

    // Sound, to fit the container.
    if (preset.kind == "image" || id == "gif")
        a += QStringList{"-an"};
    else if (id == "wav")
        a += QStringList{"-c:a", "pcm_s24le"};
    else if (id == "mp3")
        a += QStringList{"-c:a", "libmp3lame", "-b:a", audioRate};
    else if (preset.extension == "webm")
        a += QStringList{"-c:a", "libopus", "-b:a", QString::number(qMin(s.audioKbps, 256)) + "k"};
    else if (preset.extension == "mov")
        a += QStringList{"-c:a", "pcm_s16le"};
    else
        a += QStringList{"-c:a", "aac", "-b:a", audioRate};
    if (preset.extension == "mp4" || preset.extension == "m4a" || preset.extension == "mov")
        a += QStringList{"-movflags", "+faststart"};
    return a;
}

QString Exporter::summary(const QString &presetId, const QVariantMap &map, double seconds) const
{
    const QList<Preset> presets = availablePresets();
    const auto preset = std::find_if(presets.begin(), presets.end(), [&](const Preset &p) { return p.id == presetId; });
    if (preset == presets.end())
        return {};
    const Settings s = Settings::fromMap(map);
    QStringList parts;
    if (preset->kind != "audio") {
        if (s.width > 0)
            parts.append(QString("%1 × %2").arg(s.width).arg(s.height));
        if (s.fpsNum > 0)
            parts.append(tr("%1 fps").arg(double(s.fpsNum) / s.fpsDen, 0, 'f', s.fpsDen == 1 ? 0 : 3));
    }
    if (preset->kind == "image") {
        parts.append(tr("numbered frames in a folder"));
    } else if (s.videoKbps > 0 && preset->kind == "video") {
        const double megabytes = (s.videoKbps + s.audioKbps) * seconds / 8 / 1000;
        parts.append(tr("%1 Mbps").arg(s.videoKbps / 1000.0, 0, 'f', 1));
        parts.append(tr("about %1 MB").arg(megabytes, 0, 'f', megabytes < 10 ? 1 : 0));
    } else if (preset->kind == "audio" && presetId != "wav") {
        parts.append(tr("%1 kbps").arg(s.audioKbps));
        parts.append(tr("about %1 MB").arg(s.audioKbps * seconds / 8 / 1000, 0, 'f', 1));
    }
    return parts.join("  ·  ");
}

QVariantList Exporter::presets() const
{
    QVariantList list;
    for (const Preset &preset : availablePresets())
        list.append(QVariantMap{{"id", preset.id}, {"label", preset.label}, {"extension", preset.extension},
                                {"hardware", preset.hardware}, {"kind", preset.kind}, {"group", preset.group}});
    return list;
}

QString Exporter::extensionFor(const QString &presetId) const
{
    for (const Preset &preset : availablePresets())
        if (preset.id == presetId)
            return preset.extension;
    return "mp4";
}

QString Exporter::defaultPreset() const
{
    const QList<Preset> presets = availablePresets();
    return presets.isEmpty() ? QString() : presets.first().id;
}

namespace {

// An offscreen GPU device that renders a frame with GpuRenderer and reads it
// back: Metal on macOS, Direct3D 11 on Windows, Vulkan elsewhere. None of
// them, unlike OpenGL, needs a window or the GUI thread.
class OffscreenGpu {
public:
    bool init(QString *error)
    {
#if defined(Q_OS_MACOS)
        QRhiMetalInitParams params;
        m_rhi.reset(QRhi::create(QRhi::Metal, &params));
#elif defined(Q_OS_WIN)
        QRhiD3D11InitParams params;
        m_rhi.reset(QRhi::create(QRhi::D3D11, &params));
#elif QT_CONFIG(vulkan)
        m_instance = std::make_unique<QVulkanInstance>();
        m_instance->setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
        if (m_instance->create()) {
            QRhiVulkanInitParams params;
            params.inst = m_instance.get();
            m_rhi.reset(QRhi::create(QRhi::Vulkan, &params));
        } else {
            m_instance.reset();
        }
#endif
#if QT_CONFIG(opengl) && !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
        // Without a windowing system (a server, the offscreen platform) Qt
        // can't host Vulkan; OpenGL through EGL often still works there.
        // The fallback surface is a window-system object, so this only works
        // on the main thread; export threads there fall back to the CPU.
        if (!m_rhi && QThread::currentThread() == QCoreApplication::instance()->thread()) {
            m_surface.reset(QRhiGles2InitParams::newFallbackSurface());
            QRhiGles2InitParams params;
            params.fallbackSurface = m_surface.get();
            if (m_surface)
                m_rhi.reset(QRhi::create(QRhi::OpenGLES2, &params));
        }
#endif
        if (!m_rhi) {
            *error = QStringLiteral("no GPU device for rendering");
            return false;
        }
        m_renderer = std::make_unique<GpuRenderer>(m_rhi.get());
        if (!m_renderer->isValid()) {
            *error = m_renderer->error();
            return false;
        }
        return true;
    }

    ~OffscreenGpu()
    {
        m_renderer.reset();
        delete m_target;
        delete m_pass;
        delete m_texture;
        m_rhi.reset();
    }

    bool render(const FrameLayers &frame, QSize size, const QRectF &viewport, QByteArray *rgba)
    {
        if (!m_texture || m_texture->pixelSize() != size) {
            delete m_target;
            delete m_pass;
            delete m_texture;
            m_texture = m_rhi->newTexture(QRhiTexture::RGBA8, size, 1,
                                          QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource);
            if (!m_texture->create())
                return false;
            m_target = m_rhi->newTextureRenderTarget({QRhiColorAttachment(m_texture)});
            m_pass = m_target->newCompatibleRenderPassDescriptor();
            m_target->setRenderPassDescriptor(m_pass);
            if (!m_target->create())
                return false;
        }
        QRhiCommandBuffer *cb = nullptr;
        if (m_rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
            return false;
        m_renderer->render(cb, m_target, frame, viewport, Qt::black);
        QRhiReadbackResult result;
        QRhiResourceUpdateBatch *readback = m_rhi->nextResourceUpdateBatch();
        readback->readBackTexture({m_texture}, &result);
        cb->resourceUpdate(readback);
        if (m_rhi->endOffscreenFrame() != QRhi::FrameOpSuccess)
            return false;
        if (result.data.size() < qsizetype(size.width()) * size.height() * 4)
            return false;
        *rgba = result.data;
        if (m_rhi->isYUpInFramebuffer()) {
            const int stride = size.width() * 4;
            for (int y = 0; y < size.height() / 2; ++y)
                std::swap_ranges(rgba->data() + y * stride, rgba->data() + (y + 1) * stride,
                                 rgba->data() + (size.height() - 1 - y) * stride);
        }
        return true;
    }

private:
#if QT_CONFIG(vulkan) && !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
    std::unique_ptr<QVulkanInstance> m_instance;
#if QT_CONFIG(opengl)
    std::unique_ptr<QOffscreenSurface> m_surface;
#endif
#endif
    std::unique_ptr<QRhi> m_rhi;
    std::unique_ptr<GpuRenderer> m_renderer;
    QRhiTexture *m_texture = nullptr;
    QRhiTextureRenderTarget *m_target = nullptr;
    QRhiRenderPassDescriptor *m_pass = nullptr;
};

}

bool Exporter::run(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                   const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                   const RenderOptions &options, QString *rendererName, const Settings &settings)
{
    const TimelineState *root = scene.find(scene.root);
    if (!root)
        return false;
    const TimelineState &state = *root;
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    if (to <= from)
        return fail(tr("The sequence is empty."));
    if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
        return fail(tr("ffmpeg isn't installed; install it to export."));
    const QList<Preset> presets = availablePresets();
    const auto preset = std::find_if(presets.begin(), presets.end(), [&](const Preset &p) { return p.id == presetId; });
    if (preset == presets.end())
        return fail(tr("This ffmpeg can't encode %1.").arg(presetId));

    const QFileInfo target(path);
    if (!target.dir().exists())
        return fail(tr("The folder %1 doesn't exist.").arg(target.absolutePath()));
    const QString partial = target.dir().filePath("." + target.fileName() + ".partial");

    // Warp Stabilizer and Optical Flow renders the range needs are made
    // first, so the export never carries a half-done clip. A second round
    // catches Optical Flow on stabilized clips, which reads the first's result.
    if (presets.end() != preset && preset->kind != "audio") {
        for (int round = 0; round < 2; ++round)
            for (const MediaJob &job : Compositor::missingJobs(scene, from, to)) {
                QString jobError;
                if (!MediaJobs::runNow(job, [&](double) { return progress(0); }, &jobError)) {
                    if (!progress(0))
                        return fail(tr("Export canceled."));
                    qWarning("%s failed, exporting without it: %s", qPrintable(job.label()), qPrintable(jobError));
                }
            }
    }

    // Audio first, mixed to a temporary file the encoder reads alongside the
    // piped video.
    QTemporaryFile audio(QDir::tempPath() + "/premiercro-audio-XXXXXX.raw");
    if (!audio.open())
        return fail(tr("Can't write the temporary audio file: %1").arg(audio.errorString()));
    {
        Compositor compositor(options);
        const qint64 first = state.framesToSamples(from), last = state.framesToSamples(to);
        constexpr int kChunk = 8192;
        std::vector<float> mix(kChunk * 2);
        std::vector<qint16> pcm(kChunk * 2);
        for (qint64 at = first; at < last; at += kChunk) {
            const int count = int(qMin<qint64>(kChunk, last - at));
            compositor.mixAudio(scene, at, count, mix.data());
            for (int i = 0; i < count * 2; ++i)
                pcm[i] = qint16(std::lround(mix[i] * 32767));
            if (audio.write(reinterpret_cast<const char *>(pcm.data()), qint64(count) * 4) != qint64(count) * 4)
                return fail(tr("Can't write the temporary audio file: %1").arg(audio.errorString()));
            if (!progress(0.1 * double(at - first) / qMax<qint64>(1, last - first)))
                return fail(tr("Export canceled."));
        }
        audio.flush();
    }

    // Output size and rate: the sequence's unless Export Settings say
    // otherwise. A different shape letterboxes rather than stretching.
    const int width = settings.width > 0 ? settings.width : state.width;
    const int height = settings.height > 0 ? settings.height : state.height;
    const int fpsNum = settings.fpsNum > 0 ? settings.fpsNum : state.fpsNum;
    const int fpsDen = settings.fpsNum > 0 ? settings.fpsDen : state.fpsDen;
    const double fit = std::min(double(width) / qMax(1, state.width), double(height) / qMax(1, state.height));
    const QSizeF fitted(state.width * fit, state.height * fit);
    const QRectF viewport(QPointF((width - fitted.width()) / 2, (height - fitted.height()) / 2), fitted);
    const double sequenceRate = double(state.fpsNum) / qMax(1, state.fpsDen);
    const double outputRate = double(fpsNum) / qMax(1, fpsDen);
    const qint64 outputFrames = qMax<qint64>(1, std::llround((to - from) / sequenceRate * outputRate));

    const bool audioOnly = preset->kind == "audio";
    const bool imageSequence = preset->kind == "image";
    // Numbered frames go into a folder named after the output, built under a
    // hidden name and renamed into place when done, like single files.
    const QString folder = target.dir().filePath(target.completeBaseName());
    const QString partialFolder = target.dir().filePath("." + target.completeBaseName() + ".partial");
    if (imageSequence) {
        QDir(partialFolder).removeRecursively();
        if (!QDir().mkpath(partialFolder))
            return fail(tr("Couldn't create %1.").arg(partialFolder));
    }
    const QString output = imageSequence ? QDir(partialFolder).filePath(target.completeBaseName() + "_%05d." + preset->extension) : partial;
    const QString muxer = preset->extension == "mov" ? "mov" : preset->extension == "webm" ? "webm"
                        : preset->extension == "gif" ? "gif" : preset->extension == "wav" ? "wav"
                        : preset->extension == "mp3" ? "mp3" : preset->extension == "m4a" ? "ipod"
                        : imageSequence ? "image2" : "mp4";

    QStringList arguments{"-hide_banner", "-loglevel", "error", "-y"};
    if (!audioOnly)
        arguments += {"-f", "rawvideo", "-pix_fmt", "rgba", "-s", QString("%1x%2").arg(width).arg(height),
                      "-framerate", QString("%1/%2").arg(fpsNum).arg(fpsDen), "-i", "pipe:0"};
    arguments += {"-f", "s16le", "-ar", QString::number(TimelineState::sampleRate), "-ac", "2", "-i", audio.fileName()};
    if (audioOnly)
        arguments += {"-map", "0:a"};
    else if (!imageSequence && presetId != "gif")
        arguments += {"-map", "0:v", "-map", "1:a"};
    else if (presetId != "gif")
        arguments += {"-map", "0:v"};
    arguments += encodeArguments(*preset, settings);
    arguments += {"-f", muxer, output};

    auto cleanup = [&] {
        QFile::remove(partial);
        if (imageSequence)
            QDir(partialFolder).removeRecursively();
    };
    QProcess ffmpeg;
    ffmpeg.setProcessChannelMode(QProcess::SeparateChannels);
    ffmpeg.start("ffmpeg", arguments);
    if (!ffmpeg.waitForStarted(10'000)) {
        cleanup();
        return fail(tr("Couldn't start ffmpeg: %1").arg(ffmpeg.errorString()));
    }
    auto abort = [&](const QString &message) {
        ffmpeg.kill();
        ffmpeg.waitForFinished(5'000);
        cleanup();
        return fail(message);
    };

    if (!audioOnly) {
        RenderOptions renderOptions = options;
        renderOptions.useProxies = false; // exports always use the originals
        Compositor compositor(renderOptions);
        std::unique_ptr<OffscreenGpu> gpu;
        QString gpuError;
        if (preferGpu) {
            gpu = std::make_unique<OffscreenGpu>();
            if (!gpu->init(&gpuError)) {
                qWarning("GPU export unavailable, rendering on the CPU: %s", qPrintable(gpuError));
                gpu.reset();
            }
        }
        if (rendererName)
            *rendererName = gpu ? QStringLiteral("GPU") : QStringLiteral("CPU");
        QByteArray rgba;
        for (qint64 index = 0; index < outputFrames; ++index) {
            if (!progress(0.1 + 0.9 * double(index) / outputFrames))
                return abort(tr("Export canceled."));
            // The sequence frame on screen at this output frame's time.
            const qint64 frame = qMin(to - 1, from + qint64(std::floor(index * sequenceRate / outputRate + 1e-6)));
            const FrameLayers layers = compositor.layers(scene, frame, fit);
            if (!gpu || !gpu->render(layers, QSize(width, height), viewport, &rgba)) {
                gpu.reset();
                QImage canvas(width, height, QImage::Format_RGBA8888);
                canvas.fill(Qt::black);
                {
                    QPainter painter(&canvas);
                    painter.drawImage(viewport.topLeft(), Compositor::flatten(layers, viewport.size().toSize()));
                }
                rgba.resize(qsizetype(width) * height * 4);
                for (int y = 0; y < height; ++y)
                    std::memcpy(rgba.data() + qsizetype(y) * width * 4, canvas.constScanLine(y), size_t(width) * 4);
            }
            ffmpeg.write(rgba.constData(), qint64(width) * height * 4);
            while (ffmpeg.bytesToWrite() > 64 * 1024 * 1024)
                if (!ffmpeg.waitForBytesWritten(30'000) || ffmpeg.state() != QProcess::Running)
                    break;
            if (ffmpeg.state() != QProcess::Running) {
                const QString log = QString::fromUtf8(ffmpeg.readAllStandardError()).trimmed();
                return abort(tr("ffmpeg stopped: %1").arg(log.isEmpty() ? ffmpeg.errorString() : log.right(400)));
            }
        }
        while (ffmpeg.bytesToWrite() > 0 && ffmpeg.state() == QProcess::Running)
            ffmpeg.waitForBytesWritten(30'000);
        ffmpeg.closeWriteChannel();
    } else {
        if (rendererName)
            *rendererName = tr("audio");
        ffmpeg.closeWriteChannel();
        progress(0.5);
    }
    ffmpeg.waitForFinished(-1);
    if (ffmpeg.exitStatus() != QProcess::NormalExit || ffmpeg.exitCode() != 0) {
        const QString log = QString::fromUtf8(ffmpeg.readAllStandardError()).trimmed();
        cleanup();
        return fail(tr("ffmpeg failed: %1").arg(log.isEmpty() ? tr("exit code %1").arg(ffmpeg.exitCode()) : log.right(400)));
    }
    if (imageSequence) {
        QDir(folder).removeRecursively();
        if (!QDir().rename(partialFolder, folder)) {
            cleanup();
            return fail(tr("Couldn't move the frames into place at %1.").arg(folder));
        }
    } else {
        QFile::remove(path);
        if (!QFile::rename(partial, path)) {
            cleanup();
            return fail(tr("Couldn't move the export into place at %1.").arg(path));
        }
    }
    if (settings.sidecarCaptions && !state.captions.isEmpty()) {
        // The exported stretch's captions, timed from its first frame.
        TimelineState timed = state;
        timed.captions.clear();
        for (Caption c : state.captions) {
            if (c.end() <= from || c.start >= to)
                continue;
            const qint64 start = std::max(c.start, from), end = std::min(c.end(), to);
            c.start = start - from;
            c.duration = end - start;
            timed.captions.append(c);
        }
        QSaveFile srt(target.dir().filePath(target.completeBaseName() + ".srt"));
        if (srt.open(QIODevice::WriteOnly)) {
            srt.write(timed.toSrt().toUtf8());
            srt.commit();
        }
    }
    progress(1.0);
    return true;
}

void Exporter::start(const QString &path, const QString &presetId, bool useInOut, const QVariantMap &settingsMap)
{
    if (m_running)
        return;
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
    const SequenceSet scene = m_scene;
    const TimelineState state = scene.find(scene.root) ? *scene.find(scene.root) : TimelineState::makeDefault();
    const Settings settings = Settings::fromMap(settingsMap);
    RenderOptions options = m_options;
    // Use Previews: rendered previews stand in for their stretch, but only
    // at the sequence's own size, where they match pixel for pixel.
    options.usePreviews = settings.usePreviews && settings.fpsNum <= 0
                          && (settings.width <= 0 || (settings.width == state.width && settings.height == state.height));
    const bool preferGpu = m_preferGpu;
    qint64 from = 0, to = state.duration();
    if (useInOut) {
        if (state.inPoint >= 0)
            from = state.inPoint;
        if (state.outPoint >= 0)
            to = qMin(to, state.outPoint);
    }
    m_cancel = false;
    m_running = true;
    m_progress = 0;
    m_status = tr("Rendering");
    emit runningChanged();
    emit progressChanged();

    QPointer<Exporter> self(this);
    m_thread = QThread::create([self, scene, options, preferGpu, from, to, path, presetId, settings, this] {
        QString error;
        double last = -1;
        QString renderer;
        const bool ok = run(scene, from, to, path, presetId, [&](double value) {
            if (value - last >= 0.002 || value >= 1.0) {
                last = value;
                QMetaObject::invokeMethod(self, [self, value] {
                    if (!self)
                        return;
                    self->m_progress = value;
                    emit self->progressChanged();
                }, Qt::QueuedConnection);
            }
            return !m_cancel.load();
        }, &error, preferGpu, options, &renderer, settings);
        QMetaObject::invokeMethod(self, [self, ok, path, error, renderer] {
            if (!self)
                return;
            self->m_running = false;
            self->m_status = ok ? tr("Done") : error;
            emit self->runningChanged();
            emit self->progressChanged();
            emit self->finished(ok, path, ok ? tr("Exported %1 (%2 render)").arg(QFileInfo(path).fileName(), renderer) : error);
        }, Qt::QueuedConnection);
    });
    m_thread->start();
}
