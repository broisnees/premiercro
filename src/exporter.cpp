#include "exporter.h"
#include "apppaths.h"
#include "mediainfo.h"
#include "captionexport.h"
#include "p2export.h"
#include "mediajobs.h"
#include "ffmpeg.h"

#include "compositor.h"
#include "audiodecoder.h"
#include "audiodsp.h"
#include "gpurenderer.h"
#include "gpuguard.h"

#include <memory>
#include <variant>
#if QT_CONFIG(vulkan)
#include <QVulkanInstance>
#include <QOffscreenSurface>
#endif
class QOffscreenSurface;

#include <QDir>
#include <algorithm>
#include <cstring>
#include <QFile>
#include <QFileInfo>
#include <QFloat16>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QDirIterator>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QCoreApplication>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QThread>
#include <QThreadPool>
#include <QUrl>
#include <QXmlStreamWriter>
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

QList<Exporter::Preset> allPresets()
{
    const QString video = Exporter::tr("Video"), pro = Exporter::tr("Mastering and Broadcast"),
                  disc = Exporter::tr("Disc and Legacy"), stills = Exporter::tr("Image Sequences"),
                  sound = Exporter::tr("Audio Only");
    return {
        {"h264_nvenc", Exporter::tr("H.264 · NVIDIA GPU (MP4)"), "mp4", "h264_nvenc", true, "video", video},
        {"hevc_nvenc", Exporter::tr("H.265 · NVIDIA GPU (MP4)"), "mp4", "hevc_nvenc", true, "video", video},
        {"av1_nvenc", Exporter::tr("AV1 · NVIDIA GPU (MP4)"), "mp4", "av1_nvenc", true, "video", video},
        {"h264", Exporter::tr("H.264 (MP4)"), "mp4", "libx264", false, "video", video},
        {"hevc", Exporter::tr("H.265 (MP4)"), "mp4", "libx265", false, "video", video},
        {"av1", Exporter::tr("AV1 (MP4)"), "mp4", "libsvtav1", false, "video", video},
        {"vp9", Exporter::tr("VP9 (WebM)"), "webm", "libvpx-vp9", false, "video", video},
        {"gif", Exporter::tr("Animated GIF"), "gif", "gif", false, "video", video},
        {"prores", Exporter::tr("Apple ProRes 422 HQ (MOV)"), "mov", "prores_ks", false, "video", pro},
        {"prores_lt", Exporter::tr("Apple ProRes 422 LT (MOV)"), "mov", "prores_ks", false, "video", pro},
        {"prores_4444", Exporter::tr("Apple ProRes 4444 (MOV)"), "mov", "prores_ks", false, "video", pro},
        {"dnxhr", Exporter::tr("DNxHR HQ (MOV)"), "mov", "dnxhd", false, "video", pro},
        {"cineform", Exporter::tr("GoPro CineForm (MOV)"), "mov", "cfhd", false, "video", pro},
        {"qt_animation", Exporter::tr("QuickTime Animation (MOV)"), "mov", "qtrle", false, "video", pro},
        {"qt_png", Exporter::tr("QuickTime PNG (MOV)"), "mov", "png", false, "video", pro},
        {"mxf_xdcam", Exporter::tr("MXF OP1a · XDCAM HD 422"), "mxf", "mpeg2video", false, "video", pro},
        {"mxf_dnxhr", Exporter::tr("DNxHR/DNxHD MXF OP1a"), "mxf", "dnxhd", false, "video", pro},
        {"mxf_prores", Exporter::tr("Apple ProRes MXF OP1a"), "mxf", "prores_ks", false, "video", pro},
        {"mxf_jpeg2000", Exporter::tr("JPEG 2000 MXF OP1a"), "mxf", "libopenjpeg", false, "video", pro},
        {"p2", Exporter::tr("P2 Movie · AVC-Intra 100"), "mxf", "libx264", false, "video", pro},
        // Copies the source's essence into a new MXF when the range is one
        // untouched clip; otherwise encodes in the source's own codec.
        {"mxf_rewrap", Exporter::tr("MXF OP1a · Match Source (Rewrap)"), "mxf", "dnxhd", false, "video", pro},
        {"h264_bluray", Exporter::tr("H.264 Blu-ray (M2TS)"), "m2ts", "libx264", false, "video", disc},
        {"mpeg2_bluray", Exporter::tr("MPEG2 Blu-ray (M2TS)"), "m2ts", "mpeg2video", false, "video", disc},
        {"mpeg2_dvd", Exporter::tr("MPEG2-DVD"), "mpg", "mpeg2video", false, "video", disc},
        {"mpeg2", Exporter::tr("MPEG2 (MPG)"), "mpg", "mpeg2video", false, "video", disc},
        {"mpeg4", Exporter::tr("MPEG4 (MP4)"), "mp4", "mpeg4", false, "video", disc},
        {"wmv", Exporter::tr("Windows Media (WMV)"), "wmv", "wmv2", false, "video", disc},
        {"png", Exporter::tr("PNG Sequence"), "png", "png", false, "image", stills},
        {"jpeg", Exporter::tr("JPEG Sequence"), "jpg", "mjpeg", false, "image", stills},
        {"tiff", Exporter::tr("TIFF Sequence"), "tif", "tiff", false, "image", stills},
        {"targa", Exporter::tr("Targa Sequence"), "tga", "targa", false, "image", stills},
        {"bmp", Exporter::tr("BMP Sequence"), "bmp", "bmp", false, "image", stills},
        {"dpx", Exporter::tr("DPX Sequence"), "dpx", "dpx", false, "image", stills},
        {"exr", Exporter::tr("OpenEXR Sequence"), "exr", "exr", false, "image", stills},
        {"wav", Exporter::tr("Waveform Audio (WAV, 24-bit)"), "wav", "pcm_s24le", false, "audio", sound},
        {"aiff", Exporter::tr("AIFF (24-bit)"), "aif", "pcm_s24be", false, "audio", sound},
        {"mp3", Exporter::tr("MP3"), "mp3", "libmp3lame", false, "audio", sound},
        {"aac", Exporter::tr("AAC Audio (M4A)"), "m4a", "aac", false, "audio", sound},
    };
}

// Families that share codec settings.
bool isProres(const QString &id) { return id == "prores" || id == "prores_lt" || id == "prores_4444" || id == "mxf_prores"; }
bool isDnx(const QString &id) { return id == "dnxhr" || id == "mxf_dnxhr"; }
bool isMpeg2(const QString &id) { return id == "mpeg2" || id == "mpeg2_dvd" || id == "mpeg2_bluray" || id == "mxf_xdcam"; }
bool isX264(const QString &id) { return id == "h264" || id == "h264_bluray"; }
bool isNvenc(const QString &id) { return id.endsWith("_nvenc"); }
// Long-GOP codecs: key frame distance and bitrate control apply.
bool isLongGop(const QString &id)
{
    return isX264(id) || isNvenc(id) || id == "hevc" || id == "av1" || id == "vp9" || isMpeg2(id) || id == "mpeg4" || id == "wmv";
}
bool takesInterlace(const QString &id)
{
    return isX264(id) || id == "h264_nvenc" || isMpeg2(id) || isProres(id) || isDnx(id) || id == "p2";
}
bool takesHdr(const QString &id)
{
    return id == "hevc" || id == "hevc_nvenc" || id == "av1" || id == "av1_nvenc" || id == "vp9" || isProres(id) || isDnx(id)
           || id == "mxf_jpeg2000" || id == "cineform";
}

QString defaultProfile(const QString &id)
{
    if (isX264(id) || id == "h264_nvenc")
        return "high";
    if (id == "hevc" || id == "hevc_nvenc")
        return "main";
    if (id == "av1" || id == "av1_nvenc")
        return "main8";
    if (id == "vp9")
        return "0";
    if (id == "prores_lt")
        return "lt";
    if (id == "prores_4444")
        return "4444";
    if (isProres(id))
        return "hq";
    if (isDnx(id))
        return "hq";
    if (id == "mxf_xdcam")
        return "422";
    if (isMpeg2(id))
        return "main";
    return {};
}

QString profileOf(const Exporter::Preset &preset, const Exporter::Settings &s)
{
    return s.profile.isEmpty() ? defaultProfile(preset.id) : s.profile;
}

bool hdrSpace(const Exporter::Settings &s) { return s.colorSpace == "rec2100pq" || s.colorSpace == "rec2100hlg"; }
bool wideSpace(const Exporter::Settings &s) { return s.colorSpace != "rec709" && !s.colorSpace.isEmpty(); }

bool yuvFormat(const QString &pix) { return pix.startsWith("yuv") || pix.startsWith("p010") || pix.startsWith("p210") || pix.startsWith("ayuv") || pix.startsWith("nv12"); }

// Rate control as the user asked, falling back to quality when no bitrate is set.
QString modeOf(const Exporter::Settings &s)
{
    if (s.bitrateMode == "quality" || (s.bitrateMode.isEmpty() && s.videoKbps <= 0))
        return "quality";
    if (s.videoKbps <= 0)
        return "quality";
    return s.bitrateMode.isEmpty() ? "vbr1" : s.bitrateMode;
}

QString filterPath(QString path)
{
    // Inside a quoted filter option only a quote needs care.
    path.replace("\\", "/");
    path.replace("'", "'\\''");
    return "'" + path + "'";
}

// Export > Effects Tone Mapping and SDR Conform, as the compositor's
// override for HDR media; none when both are off.
std::optional<hdr::ToneMap> exportToneMap(const Exporter::Settings &s, const SequenceSettings &sequence)
{
    const bool method = !s.toneMapping.isEmpty();
    if (!s.effects || (!method && !s.sdrConform))
        return std::nullopt;
    hdr::ToneMap map;
    const QString name = method ? s.toneMapping : sequence.autoToneMap ? sequence.toneMapMethod : QString("clip");
    map.method = name == "clip" ? hdr::ToneMap::Clip : name == "filmic" ? hdr::ToneMap::Filmic
                                                                                             : hdr::ToneMap::Neutral;
    if (s.sdrConform) {
        map.gain = float(std::pow(2.0, std::clamp(s.sdrBrightness, -100.0, 100.0) / 50.0));
        map.contrast = float(std::clamp(s.sdrContrast, -100.0, 100.0) / 200.0);
        map.knee = float(std::clamp(s.sdrKnee, 30.0, 98.0) / 100.0);
    }
    return map;
}

// Field table for Settings <-> QVariantMap, so the two stay in step.
using Member = std::variant<int Exporter::Settings::*, double Exporter::Settings::*, bool Exporter::Settings::*,
                            QString Exporter::Settings::*>;
struct Field {
    const char *key;
    Member member;
};
const std::vector<Field> &fields()
{
    using S = Exporter::Settings;
    static const std::vector<Field> list{
        {"width", &S::width}, {"height", &S::height}, {"fpsNum", &S::fpsNum}, {"fpsDen", &S::fpsDen},
        {"quality", &S::quality}, {"bitrateMode", &S::bitrateMode}, {"videoKbps", &S::videoKbps}, {"maxKbps", &S::maxKbps},
        {"profile", &S::profile}, {"level", &S::level}, {"keyframeDistance", &S::keyframeDistance},
        {"fieldOrder", &S::fieldOrder}, {"pixelAspect", &S::pixelAspect}, {"maxDepth", &S::maxDepth},
        {"maxQuality", &S::maxQuality}, {"colorSpace", &S::colorSpace}, {"hdrWhite", &S::hdrWhite}, {"hdr10", &S::hdr10},
        {"masteringDisplay", &S::masteringDisplay}, {"masteringPeak", &S::masteringPeak}, {"maxCll", &S::maxCll},
        {"maxFall", &S::maxFall}, {"alpha", &S::alpha}, {"alphaOnly", &S::alphaOnly}, {"scaling", &S::scaling},
        {"cropLeft", &S::cropLeft}, {"cropTop", &S::cropTop}, {"cropRight", &S::cropRight}, {"cropBottom", &S::cropBottom},
        {"vr", &S::vr}, {"vrLayout", &S::vrLayout}, {"vrHorizontalFov", &S::vrHorizontalFov}, {"vrVerticalFov", &S::vrVerticalFov},
        {"audioCodec", &S::audioCodec}, {"audioKbps", &S::audioKbps}, {"sampleRate", &S::sampleRate}, {"channels", &S::channels},
        {"audioPrecedence", &S::audioPrecedence}, {"muxer", &S::muxer}, {"compatibility", &S::compatibility},
        {"captions", &S::captions}, {"captionFormat", &S::captionFormat}, {"captionFps", &S::captionFps},
        {"sidecarCaptions", &S::sidecarCaptions}, {"effects", &S::effects}, {"lut", &S::lut},
        {"imageOverlay", &S::imageOverlay}, {"imagePosition", &S::imagePosition}, {"imageSize", &S::imageSize},
        {"imageOpacity", &S::imageOpacity}, {"imageOffsetX", &S::imageOffsetX}, {"imageOffsetY", &S::imageOffsetY},
        {"nameOverlay", &S::nameOverlay}, {"namePosition", &S::namePosition}, {"nameSize", &S::nameSize},
        {"nameOpacity", &S::nameOpacity}, {"timecodeOverlay", &S::timecodeOverlay}, {"timecodePosition", &S::timecodePosition},
        {"timecodeSize", &S::timecodeSize}, {"timecodeOpacity", &S::timecodeOpacity}, {"timecodeSource", &S::timecodeSource},
        {"tuneSeconds", &S::tuneSeconds}, {"videoLimiter", &S::videoLimiter}, {"limiterLevel", &S::limiterLevel},
        {"toneMapping", &S::toneMapping}, {"sdrConform", &S::sdrConform}, {"sdrBrightness", &S::sdrBrightness},
        {"sdrContrast", &S::sdrContrast}, {"sdrKnee", &S::sdrKnee},
        {"loudness", &S::loudness}, {"loudnessTarget", &S::loudnessTarget}, {"loudnessTolerance", &S::loudnessTolerance},
        {"truePeak", &S::truePeak}, {"metadata", &S::metadata}, {"title", &S::title}, {"author", &S::author},
        {"copyright", &S::copyright}, {"description", &S::description}, {"markers", &S::markers},
        {"startTimecode", &S::startTimecode}, {"usePreviews", &S::usePreviews}, {"useProxies", &S::useProxies},
        {"importIntoProject", &S::importIntoProject}, {"ftp", &S::ftp}, {"ftpServer", &S::ftpServer},
        {"ftpPort", &S::ftpPort}, {"ftpDirectory", &S::ftpDirectory}, {"ftpUser", &S::ftpUser},
        {"ftpPassword", &S::ftpPassword}, {"ftpRetries", &S::ftpRetries}, {"ftpDeleteLocal", &S::ftpDeleteLocal}};
    return list;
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
    QList<Preset> available;
    const QSet<QString> &encoders = encoderCache();
    const QSet<QString> &hardware = workingHardwareEncoders();
    for (const Preset &preset : allPresets())
        if (encoders.contains(preset.encoder) && (!preset.hardware || hardware.contains(preset.encoder)))
            available.append(preset);
    return available;
}

Exporter::Preset Exporter::presetById(const QString &id)
{
    for (const Preset &preset : allPresets())
        if (preset.id == id)
            return preset;
    return {};
}

Exporter::Settings Exporter::Settings::fromMap(const QVariantMap &map)
{
    Settings s;
    for (const Field &f : fields()) {
        if (!map.contains(f.key))
            continue;
        const QVariant v = map.value(f.key);
        std::visit([&](auto member) {
            using T = std::remove_reference_t<decltype(s.*member)>;
            if constexpr (std::is_same_v<T, int>)
                s.*member = v.toInt();
            else if constexpr (std::is_same_v<T, double>)
                s.*member = v.toDouble();
            else if constexpr (std::is_same_v<T, bool>)
                s.*member = v.toBool();
            else
                s.*member = v.toString();
        }, f.member);
    }
    s.width = qMax(0, s.width) / 2 * 2; // 4:2:0 needs even sizes
    s.height = qMax(0, s.height) / 2 * 2;
    s.fpsDen = qMax(1, s.fpsDen);
    s.videoKbps = qMax(0, s.videoKbps);
    s.maxKbps = qMax(0, s.maxKbps);
    s.audioKbps = qBound(32, s.audioKbps, 640);
    s.sampleRate = QList<int>{32000, 44100, 48000, 96000}.contains(s.sampleRate) ? s.sampleRate : 48000;
    s.channels = s.channels == 1 ? 1 : std::clamp(s.channels, 2, 32); // 6 is 5.1; more, a Multichannel sequence's
    s.keyframeDistance = qBound(0, s.keyframeDistance, 1000);
    s.hdrWhite = qBound(80, s.hdrWhite, 1000);
    s.limiterLevel = qBound(90.0, s.limiterLevel, 109.0);
    s.cropLeft = qMax(0, s.cropLeft);
    s.cropTop = qMax(0, s.cropTop);
    s.cropRight = qMax(0, s.cropRight);
    s.cropBottom = qMax(0, s.cropBottom);
    if (s.sidecarCaptions && s.captions == "keep") {
        s.captions = "sidecar";
        s.captionFormat = "srt";
    }
    if (!captionexport::formats().contains(s.captionFormat))
        s.captionFormat = "srt";
    s.ftpPort = qBound(1, s.ftpPort, 65535);
    s.ftpRetries = qBound(0, s.ftpRetries, 10);
    return s;
}

QVariantMap Exporter::Settings::toMap() const
{
    QVariantMap map;
    for (const Field &f : fields())
        std::visit([&](auto member) { map.insert(f.key, QVariant::fromValue(this->*member)); }, f.member);
    return map;
}

QString Exporter::pixelFormat(const Preset &preset, const Settings &s)
{
    const QString id = preset.id, profile = profileOf(preset, s);
    const bool deep = wideSpace(s) || s.maxDepth;
    if (id == "p2")
        return "yuv422p10le"; // AVC-Intra 100 is 10-bit 4:2:2
    if (isX264(id))
        return profile == "high10" ? "yuv420p10le" : profile == "high422" ? "yuv422p" : "yuv420p";
    if (id == "h264_nvenc")
        return "yuv420p";
    if (id == "hevc")
        return profile == "main422-10" ? "yuv422p10le" : profile == "main10" || hdrSpace(s) ? "yuv420p10le" : "yuv420p";
    if (id == "hevc_nvenc")
        return profile == "main10" || hdrSpace(s) ? "p010le" : "yuv420p";
    if (id == "av1")
        return profile == "main10" || deep ? "yuv420p10le" : "yuv420p";
    if (id == "av1_nvenc")
        return profile == "main10" || deep ? "p010le" : "yuv420p";
    if (id == "vp9")
        return s.alpha ? "yuva420p" : profile == "2" || hdrSpace(s) ? "yuv420p10le" : "yuv420p";
    if (isProres(id) && id != "mxf_prores" && ff::proresHardwareActive())
        return profile.startsWith("4444") ? "ayuv64le" : "p210le"; // VideoToolbox's input formats
    if (isProres(id))
        return profile.startsWith("4444") ? (s.alpha && !s.alphaOnly ? "yuva444p10le" : "yuv444p10le") : "yuv422p10le";
    if (isDnx(id))
        return profile == "444" ? "yuv444p10le" : profile == "hqx" ? "yuv422p10le" : "yuv422p";
    if (id == "mxf_jpeg2000")
        return "yuv422p10le";
    if (id == "cineform")
        return s.alpha && !s.alphaOnly ? "gbrap12le" : "yuv422p10le";
    if (id == "qt_animation")
        return s.alpha && !s.alphaOnly ? "argb" : "rgb24";
    if (id == "qt_png")
        return s.alpha && !s.alphaOnly ? "rgba" : "rgb24";
    if (isMpeg2(id))
        return profile == "422" ? "yuv422p" : "yuv420p";
    if (id == "mpeg4" || id == "wmv")
        return "yuv420p";
    if (id == "png")
        return s.alpha && !s.alphaOnly ? (s.maxDepth ? "rgba64be" : "rgba") : s.maxDepth ? "rgb48be" : "rgb24";
    if (id == "jpeg")
        return "yuvj444p";
    if (id == "tiff")
        return s.alpha && !s.alphaOnly ? (s.maxDepth ? "rgba64le" : "rgba") : s.maxDepth ? "rgb48le" : "rgb24";
    if (id == "targa")
        return s.alpha && !s.alphaOnly ? "bgra" : "bgr24";
    if (id == "bmp")
        return "bgr24";
    if (id == "dpx")
        return s.maxDepth ? "rgb48le" : "rgb24";
    if (id == "exr")
        return s.alpha && !s.alphaOnly ? "gbrapf32le" : "gbrpf32le";
    return {};
}

QString Exporter::videoFilters(const Preset &preset, const Settings &s, QSize output, QSize rendered)
{
    QStringList chain;
    if (rendered.isValid() && rendered != output)
        chain << QString("scale=%1:%2:flags=lanczos").arg(output.width()).arg(output.height());
    if (s.effects && !s.lut.isEmpty() && !s.alphaOnly)
        chain << "lut3d=file=" + filterPath(s.lut) + ":interp=tetrahedral";
    if (s.alphaOnly)
        chain << "alphaextract";
    if (s.fieldOrder != "progressive" && takesInterlace(preset.id))
        chain << QString("tinterlace=mode=%1").arg(s.fieldOrder == "upper" ? "interleave_top" : "interleave_bottom")
              << QString("setfield=%1").arg(s.fieldOrder == "upper" ? "tff" : "bff");
    const QString pix = pixelFormat(preset, s);
    if (yuvFormat(pix) && preset.id != "jpeg") {
        if (wideSpace(s) && takesHdr(preset.id)) {
            const QString transfer = s.colorSpace == "rec2100pq" ? "smpte2084" : s.colorSpace == "rec2100hlg" ? "arib-std-b67" : "2020_10";
            chain << "format=gbrpf32le"
                  << QString("zscale=rangein=full:primariesin=709:transferin=709:matrixin=gbr:primaries=2020:transfer=%1"
                             ":matrix=2020_ncl:range=limited:npl=%2").arg(transfer).arg(s.hdrWhite);
        } else {
            chain << "scale=out_color_matrix=bt709:out_range=tv";
        }
        if (s.effects && s.videoLimiter) {
            // Broadcast safe: luma from black to the clip level, chroma in its legal range.
            const int white = qMin(65535, int(std::lround((16 + 219 * s.limiterLevel / 100) * 256)));
            chain << "format=yuv444p16le" << QString("limiter=min=%1:max=%2:planes=1").arg(16 * 256).arg(white)
                  << QString("limiter=min=%1:max=%2:planes=6").arg(16 * 256).arg(240 * 256);
        }
    } else if (s.effects && s.videoLimiter) {
        // RGB formats: keep every channel inside 16..235 scaled by the level.
        const int white = qMin(255, int(std::lround(16 + 219 * s.limiterLevel / 100)));
        chain << "format=gbrp" << QString("limiter=min=16:max=%1").arg(white);
    }
    if (!pix.isEmpty() && preset.id != "gif")
        chain << "format=" + pix;
    // Tag the frames too: FFmpeg 7.1 and later take an encoder's color tags
    // from the frames it gets, over the -color_* output options.
    if (yuvFormat(pix) && preset.id != "jpeg") {
        if (wideSpace(s) && takesHdr(preset.id)) {
            const QString trc = s.colorSpace == "rec2100pq" ? "smpte2084" : s.colorSpace == "rec2100hlg" ? "arib-std-b67" : "bt2020-10";
            chain << "setparams=range=tv:color_primaries=bt2020:color_trc=" + trc + ":colorspace=bt2020nc";
        } else {
            chain << "setparams=range=tv:color_primaries=bt709:color_trc=bt709:colorspace=bt709";
        }
    }
    if (preset.id == "gif")
        return (chain.isEmpty() ? QString() : chain.join(',') + ",")
               + "split[a][b];[a]palettegen=stats_mode=diff" + (s.alpha ? ":reserve_transparent=1" : ":reserve_transparent=0")
               + "[p];[b][p]paletteuse=dither=bayer:bayer_scale=4" + (s.alpha ? ":alpha_threshold=128" : "");
    return chain.join(',');
}

namespace {

QStringList videoArguments(const Exporter::Preset &preset, const Exporter::Settings &s, int pass, const QString &passLog)
{
    const QString id = preset.id, profile = profileOf(preset, s), mode = modeOf(s);
    // Quality steps from Draft to Best, per encoder's own scale.
    const int q = s.quality == "draft" ? 0 : s.quality == "good" ? 1 : s.quality == "best" ? 3 : 2;
    const QString kbps = QString::number(s.videoKbps) + "k";
    const int ceiling = s.maxKbps > s.videoKbps ? s.maxKbps : s.videoKbps * 3 / 2;
    const QString maxrate = QString::number(mode == "cbr" ? s.videoKbps : ceiling) + "k";
    const QString buffer = QString::number(mode == "cbr" ? s.videoKbps : ceiling * 2) + "k";
    QStringList a, x264, x265, svt;
    auto rateControl = [&](const QStringList &byQuality, bool takesMinrate = true) {
        if (mode == "quality") {
            a += byQuality;
            return;
        }
        a += QStringList{"-b:v", kbps, "-maxrate", maxrate, "-bufsize", buffer};
        if (mode == "cbr" && takesMinrate)
            a += QStringList{"-minrate", kbps};
    };
    auto twoPass = [&] {
        if (pass > 0 && mode == "vbr2")
            a += QStringList{"-pass", QString::number(pass), "-passlogfile", passLog};
    };

    if (isNvenc(id)) {
        const int cq[] = {30, 25, id == "h264_nvenc" ? 19 : 23, 16};
        a += QStringList{"-c:v", preset.encoder, "-preset", q >= 2 ? "p5" : "p3", "-rc", mode == "cbr" ? "cbr" : "vbr"};
        if (mode == "quality")
            a += QStringList{"-cq", QString::number(cq[q]), "-b:v", "0"};
        else
            a += QStringList{"-b:v", kbps, "-maxrate", maxrate, "-bufsize", buffer};
        if (mode == "vbr2")
            a += QStringList{"-multipass", "fullres"};
        if (id == "h264_nvenc")
            a += QStringList{"-profile:v", profile};
        else if (id == "hevc_nvenc")
            a += QStringList{"-profile:v", profile == "main10" || hdrSpace(s) ? "main10" : "main", "-tag:v", "hvc1"};
        if (!s.level.isEmpty() && id != "av1_nvenc")
            a += QStringList{"-level", s.level};
    } else if (isX264(id)) {
        const int crf[] = {28, 23, 18, 15};
        a += QStringList{"-c:v", "libx264", "-preset", q == 3 ? "slow" : q == 0 ? "veryfast" : "medium"};
        rateControl({"-crf", QString::number(crf[q])}, false);
        if (mode == "cbr")
            x264 << "nal-hrd=cbr" << "force-cfr=1";
        twoPass();
        a += QStringList{"-profile:v", profile};
        if (id == "h264_bluray") {
            // Blu-ray: level 4.1, short GOPs, HRD signaling, AUDs.
            x264 << "bluray-compat=1" << "aud=1" << "nal-hrd=vbr" << "b-pyramid=strict" << "slices=4";
            a += QStringList{"-level", "4.1"};
            if (mode == "quality")
                a += QStringList{"-maxrate", "40000k", "-bufsize", "30000k"};
        } else if (!s.level.isEmpty()) {
            a += QStringList{"-level", s.level};
        }
        if (s.fieldOrder != "progressive")
            x264 << "interlaced=1" << (s.fieldOrder == "upper" ? "tff=1" : "bff=1");
    } else if (id == "hevc") {
        const int crf[] = {30, 26, 22, 18};
        a += QStringList{"-c:v", "libx265", "-preset", q == 3 ? "slow" : q == 0 ? "veryfast" : "medium"};
        rateControl({"-crf", QString::number(crf[q])}, false);
        if (mode == "cbr")
            x265 << QString("vbv-maxrate=%1").arg(s.videoKbps) << QString("vbv-bufsize=%1").arg(s.videoKbps) << "strict-cbr=1";
        if (pass > 0 && mode == "vbr2")
            x265 << QString("pass=%1").arg(pass) << "stats=" + passLog + ".x265";
        a += QStringList{"-profile:v", profile == "main10" || (hdrSpace(s) && profile == "main") ? "main10" : profile, "-tag:v", "hvc1"};
        if (!s.level.isEmpty())
            x265 << "level-idc=" + s.level;
        if (s.hdr10 && hdrSpace(s)) {
            // x265 wants primaries in 0.00002 steps and luminance in 0.0001 nits.
            const QString display = s.masteringDisplay == "rec2020"
                ? "G(8500,39850)B(6550,2300)R(35400,14600)WP(15635,16450)"
                : "G(13250,34500)B(7500,3000)R(34000,16000)WP(15635,16450)";
            x265 << "hdr10=1" << "repeat-headers=1"
                 << QString("master-display=%1L(%2,1)").arg(display).arg(qint64(s.masteringPeak) * 10000)
                 << QString("max-cll=%1,%2").arg(s.maxCll).arg(s.maxFall);
        }
        x265 << "log-level=error";
    } else if (id == "av1") {
        const int crf[] = {42, 36, 30, 24};
        a += QStringList{"-c:v", "libsvtav1", "-preset", q == 3 ? "5" : q == 0 ? "10" : "7"};
        if (mode == "quality") {
            a += QStringList{"-crf", QString::number(crf[q])};
        } else {
            a += QStringList{"-b:v", kbps};
            // CBR is SVT-AV1's own rate control 2 (it lands within a percent);
            // without it the bitrate is VBR. VBR's one pass settles over
            // keyframe intervals: a 2 s one (rather than 161 frames) keeps it
            // nearer the target on short exports.
            if (mode == "cbr")
                svt << "rc=2";
            else if (s.keyframeDistance <= 0)
                svt << "keyint=2s";
        }
        if (s.hdr10 && hdrSpace(s)) {
            const QString display = s.masteringDisplay == "rec2020"
                ? "G(0.170,0.797)B(0.131,0.046)R(0.708,0.292)WP(0.3127,0.3290)"
                : "G(0.265,0.690)B(0.150,0.060)R(0.680,0.320)WP(0.3127,0.3290)";
            svt << QString("mastering-display=%1L(%2,0.0001)").arg(display).arg(s.masteringPeak)
                << QString("content-light=%1,%2").arg(s.maxCll).arg(s.maxFall);
        }
    } else if (id == "vp9") {
        const int crf[] = {40, 35, 31, 24};
        a += QStringList{"-c:v", "libvpx-vp9", "-row-mt", "1", "-deadline", q == 3 ? "good" : "realtime", "-cpu-used", q == 3 ? "2" : "5"};
        if (mode == "quality")
            a += QStringList{"-crf", QString::number(crf[q]), "-b:v", "0"};
        else
            rateControl({});
        twoPass();
        a += QStringList{"-profile:v", s.alpha ? "0" : profile == "2" || hdrSpace(s) ? "2" : "0"};
        if (s.alpha)
            a += QStringList{"-auto-alt-ref", "0"};
    } else if (isProres(id)) {
        // FFmpeg 9 can't mux VideoToolbox ProRes into MXF: software there.
        const QStringList prores = ff::proresArguments(profile, Exporter::pixelFormat(preset, s), id != "mxf_prores");
        a += prores.mid(0, prores.indexOf("-pix_fmt")); // the pixel format is set with the others
        if (prores.contains("prores_ks") && profile.startsWith("4444") && s.alpha)
            a += QStringList{"-alpha_bits", "16"};
    } else if (isDnx(id)) {
        a += QStringList{"-c:v", "dnxhd", "-profile:v", "dnxhr_" + profile};
    } else if (id == "p2") {
        // AVC-Intra 100: libx264 fixes the bitrate and GOP for the class.
        a += QStringList{"-c:v", "libx264", "-avcintra-class", "100"};
        if (s.fieldOrder != "progressive")
            a += QStringList{"-flags", "+ilme+ildct", "-x264-params", s.fieldOrder == "upper" ? "tff=1" : "bff=1"};
    } else if (id == "mxf_xdcam") {
        // XDCAM HD 422: 50 Mbps constant, 4:2:2 long GOP.
        a += QStringList{"-c:v", "mpeg2video", "-b:v", "50000k", "-minrate", "50000k", "-maxrate", "50000k",
                         "-bufsize", "17825792", "-rc_init_occupancy", "17825792", "-intra_vlc", "1",
                         "-non_linear_quant", "1", "-qmin", "1", "-qmax", "12", "-dc", "10", "-bf", "2", "-profile:v", "0", "-level:v", "2"};
        if (s.keyframeDistance <= 0)
            a += QStringList{"-g", "12"};
    } else if (isMpeg2(id)) {
        const int qscale[] = {8, 5, 3, 2};
        a += QStringList{"-c:v", "mpeg2video"};
        if (id == "mpeg2_dvd") {
            const int rate = mode == "quality" ? 6000 : qMin(s.videoKbps, 9000);
            a += QStringList{"-b:v", QString::number(rate) + "k", "-maxrate", "9000k", "-minrate", "0", "-bufsize", "1835k",
                             "-packetsize", "2048", "-muxrate", "10080000"};
            if (s.keyframeDistance <= 0)
                a += QStringList{"-g", "15"};
        } else if (id == "mpeg2_bluray") {
            const int rate = mode == "quality" ? 25000 : qMin(s.videoKbps, 38000);
            a += QStringList{"-b:v", QString::number(rate) + "k", "-maxrate", "40000k", "-bufsize", "9781k"};
            if (s.keyframeDistance <= 0)
                a += QStringList{"-g", "15"};
        } else {
            rateControl({"-q:v", QString::number(qscale[q])});
        }
        twoPass();
        if (profile == "422")
            a += QStringList{"-profile:v", "0"};
        if (s.level == "main")
            a += QStringList{"-level:v", "8"};
        else if (s.level == "high")
            a += QStringList{"-level:v", "4"};
        if (s.fieldOrder != "progressive")
            a += QStringList{"-flags", "+ilme+ildct", "-field_order", s.fieldOrder == "upper" ? "tt" : "bb"};
    } else if (id == "mpeg4") {
        const int qscale[] = {8, 5, 3, 2};
        a += QStringList{"-c:v", "mpeg4", "-tag:v", "mp4v"};
        rateControl({"-q:v", QString::number(qscale[q])});
        twoPass();
    } else if (id == "wmv") {
        a += QStringList{"-c:v", "wmv2", "-b:v", mode == "quality" ? QString::number(QList<int>{2000, 5000, 10000, 16000}[q]) + "k" : kbps};
    } else if (id == "cineform") {
        a += QStringList{"-c:v", "cfhd", "-quality", q == 3 ? "film3+" : q == 2 ? "film1" : q == 1 ? "high" : "medium"};
    } else if (id == "qt_animation") {
        a += QStringList{"-c:v", "qtrle"};
    } else if (id == "qt_png" || id == "png") {
        a += QStringList{"-c:v", "png"};
    } else if (id == "mxf_jpeg2000") {
        a += QStringList{"-c:v", "libopenjpeg", "-compression_level", QString::number(QList<int>{40, 20, 10, 0}[q])};
    } else if (id == "jpeg") {
        const int quality[] = {8, 5, 3, 2};
        a += QStringList{"-c:v", "mjpeg", "-q:v", QString::number(quality[q])};
    } else if (id == "tiff") {
        a += QStringList{"-c:v", "tiff", "-compression_algo", "lzw"};
    } else if (id == "targa" || id == "bmp" || id == "dpx" || id == "exr") {
        a += QStringList{"-c:v", preset.encoder};
        if (id == "exr")
            a += QStringList{"-compression", "zip1"};
    } else if (id == "gif") {
        a += QStringList{"-loop", "0"};
    }

    if (isLongGop(id) && s.keyframeDistance > 0)
        a += QStringList{"-g", QString::number(s.keyframeDistance)};
    if (!x264.isEmpty())
        a += QStringList{"-x264-params", x264.join(':')};
    if (!x265.isEmpty())
        a += QStringList{"-x265-params", x265.join(':')};
    if (!svt.isEmpty())
        a += QStringList{"-svtav1-params", svt.join(':')};

    // Tag what the pixels are.
    const QString pix = Exporter::pixelFormat(preset, s);
    if (yuvFormat(pix) && id != "jpeg") {
        if (wideSpace(s) && takesHdr(id)) {
            const QString trc = s.colorSpace == "rec2100pq" ? "smpte2084" : s.colorSpace == "rec2100hlg" ? "arib-std-b67" : "bt2020-10";
            a += QStringList{"-colorspace", "bt2020nc", "-color_primaries", "bt2020", "-color_trc", trc};
        } else {
            a += QStringList{"-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709"};
        }
        a += QStringList{"-color_range", "tv"};
    }
    return a;
}

QString audioCodecOf(const Exporter::Preset &preset, const Exporter::Settings &s)
{
    const QString ext = preset.extension;
    if (preset.id == "wav")
        return "pcm_s24le";
    if (preset.id == "aiff")
        return "pcm_s24be";
    if (preset.id == "mp3")
        return "libmp3lame";
    if (preset.id == "aac")
        return "aac";
    const QStringList allowed = Exporter::capabilitiesOf(preset.id).value("audioCodecs").toStringList();
    if (!s.audioCodec.isEmpty() && allowed.contains(s.audioCodec))
        return s.audioCodec;
    return allowed.isEmpty() ? QString() : allowed.first();
}

QStringList audioArguments(const Exporter::Preset &preset, const Exporter::Settings &s)
{
    if (preset.kind == "image" || preset.id == "gif")
        return {"-an"};
    const QString codec = audioCodecOf(preset, s);
    QStringList a{"-c:a", codec};
    int rate = s.sampleRate, kbps = s.audioKbps;
    const bool compressed = codec == "aac" || codec == "ac3" || codec == "mp2" || codec == "libmp3lame" || codec == "libopus"
                            || codec == "wmav2" || codec == "eac3";
    if (codec == "libopus")
        rate = 48000; // Opus runs at 48 kHz only
    if (codec == "ac3" || codec == "eac3" || codec == "mp2")
        rate = qMin(rate, 48000);
    if (preset.id == "mpeg2_dvd" || preset.id == "mpeg2_bluray" || preset.id == "h264_bluray" || preset.extension == "mxf")
        rate = 48000; // what the disc and broadcast formats allow
    if (compressed) {
        if (codec == "libopus")
            kbps = qMin(kbps, 256 * s.channels);
        if (codec == "ac3")
            kbps = qMin(kbps, 640);
        if (codec == "mp2")
            kbps = qMin(kbps, 384);
        // Precedence: a low bitrate at a high rate sounds worse than the
        // same bitrate at a lower rate, so Bitrate precedence trades the rate
        // down; Sample Rate precedence keeps the rate and raises the bitrate.
        const int perChannel = kbps / s.channels;
        if (codec == "aac" || codec == "libmp3lame") {
            if (s.audioPrecedence == "sampleRate")
                kbps = qMax(kbps, (rate > 44100 ? 64 : 48) * s.channels);
            else if (perChannel < 48)
                rate = qMin(rate, perChannel < 32 ? 32000 : 44100);
        }
        a += QStringList{"-b:a", QString::number(kbps) + "k"};
    }
    // What each codec can carry: MP3 and MPEG-1 audio two channels, AC-3
    // 5.1, AAC 7.1; PCM any.
    const int channels = codec == "libmp3lame" || codec == "mp2" ? qMin(s.channels, 2)
                       : codec == "ac3" || codec == "eac3"       ? qMin(s.channels, 6)
                       : codec == "aac"                          ? qMin(s.channels, 8)
                                                                 : s.channels;
    a += QStringList{"-ar", QString::number(rate), "-ac", QString::number(channels)};
    return a;
}

}

QStringList Exporter::encodeArguments(const Preset &preset, const Settings &s, int pass, const QString &passLog)
{
    QStringList a;
    if (preset.kind != "audio")
        a += videoArguments(preset, s, pass, passLog);
    if (pass == 1 && modeOf(s) == "vbr2")
        return a + QStringList{"-an"};
    a += audioArguments(preset, s);
    if ((preset.extension == "mp4" || preset.extension == "m4a" || preset.extension == "mov") && !s.vr && s.muxer != "none")
        a += QStringList{"-movflags", "+faststart"};
    return a;
}

QVariantMap Exporter::capabilitiesOf(const QString &presetId)
{
    const Preset preset = presetById(presetId);
    const QString id = preset.id;
    auto options = [](const QList<QPair<QString, QString>> &pairs) {
        QVariantList list;
        for (const auto &[value, label] : pairs)
            list.append(QVariantMap{{"value", value}, {"label", label}});
        return list;
    };
    QVariantList profiles, levels;
    if (isX264(id))
        profiles = options({{"baseline", tr("Baseline")}, {"main", tr("Main")}, {"high", tr("High")}, {"high10", tr("High 10")},
                            {"high422", tr("High 4:2:2")}});
    else if (id == "h264_nvenc")
        profiles = options({{"baseline", tr("Baseline")}, {"main", tr("Main")}, {"high", tr("High")}});
    else if (id == "hevc")
        profiles = options({{"main", tr("Main")}, {"main10", tr("Main10")}, {"main422-10", tr("Main 4:2:2 10")}});
    else if (id == "hevc_nvenc")
        profiles = options({{"main", tr("Main")}, {"main10", tr("Main10")}});
    else if (id == "av1" || id == "av1_nvenc")
        profiles = options({{"main8", tr("Main (8-bit)")}, {"main10", tr("Main (10-bit)")}});
    else if (id == "vp9")
        profiles = options({{"0", tr("Profile 0 (8-bit)")}, {"2", tr("Profile 2 (10-bit)")}});
    else if (isProres(id))
        profiles = options({{"proxy", tr("422 Proxy")}, {"lt", tr("422 LT")}, {"standard", tr("422")}, {"hq", tr("422 HQ")},
                            {"4444", tr("4444")}, {"4444xq", tr("4444 XQ")}});
    else if (isDnx(id))
        profiles = options({{"lb", tr("DNxHR LB")}, {"sq", tr("DNxHR SQ")}, {"hq", tr("DNxHR HQ")}, {"hqx", tr("DNxHR HQX 10-bit")},
                            {"444", tr("DNxHR 444 10-bit")}});
    else if (isMpeg2(id) && id != "mxf_xdcam")
        profiles = options({{"main", tr("Main")}, {"422", tr("4:2:2")}});
    if ((isX264(id) && id != "h264_bluray") || id == "h264_nvenc")
        levels = options({{"", tr("Auto")}, {"3.0", "3.0"}, {"3.1", "3.1"}, {"4.0", "4.0"}, {"4.1", "4.1"}, {"4.2", "4.2"},
                          {"5.0", "5.0"}, {"5.1", "5.1"}, {"5.2", "5.2"}, {"6.0", "6.0"}, {"6.1", "6.1"}, {"6.2", "6.2"}});
    else if (id == "hevc" || id == "hevc_nvenc")
        levels = options({{"", tr("Auto")}, {"3.1", "3.1"}, {"4.0", "4.0"}, {"4.1", "4.1"}, {"5.0", "5.0"}, {"5.1", "5.1"},
                          {"5.2", "5.2"}, {"6.0", "6.0"}, {"6.1", "6.1"}, {"6.2", "6.2"}});
    else if (id == "mpeg2" || id == "mpeg2_bluray")
        levels = options({{"", tr("Auto")}, {"main", tr("Main")}, {"high", tr("High")}});

    QStringList modes;
    if (isNvenc(id) || isX264(id) || id == "hevc" || id == "vp9" || id == "mpeg2" || id == "mpeg4")
        modes = {"quality", "cbr", "vbr1", "vbr2"};
    else if (id == "av1" || id == "wmv" || id == "mpeg2_dvd" || id == "mpeg2_bluray")
        modes = {"quality", "vbr1"};

    QStringList audio;
    const QString ext = preset.extension;
    if (preset.kind == "image" || id == "gif")
        audio = {};
    else if (id == "wav" || id == "aiff" || id == "mp3" || id == "aac")
        audio = {audioCodecOf(preset, Settings())};
    else if (ext == "mp4")
        audio = {"aac", "ac3", "libmp3lame"};
    else if (ext == "mov")
        audio = {"pcm_s16le", "pcm_s24le", "aac"};
    else if (ext == "webm")
        audio = {"libopus"};
    else if (ext == "mxf")
        audio = {"pcm_s24le", "pcm_s16le"};
    else if (ext == "m2ts")
        audio = {"ac3", "pcm_bluray"};
    else if (id == "mpeg2_dvd")
        audio = {"ac3", "mp2", "pcm_dvd"};
    else if (ext == "mpg")
        audio = {"mp2", "ac3"};
    else if (ext == "wmv")
        audio = {"wmav2"};
    const QSet<QString> &encoders = encoderCache();
    audio.erase(std::remove_if(audio.begin(), audio.end(), [&](const QString &c) { return !encoders.contains(c); }), audio.end());

    QStringList muxers;
    if (id == "h264" || id == "hevc" || isNvenc(id) || id == "av1" || id == "mpeg4")
        muxers = {"mp4", "ts", "none"};
    else if (id == "mpeg2")
        muxers = {"mpeg", "ts", "none"};

    const QString pix = pixelFormat(preset, Settings());
    const bool alpha = id == "prores_4444" || isProres(id) || id == "qt_animation" || id == "qt_png" || id == "png" || id == "tiff"
                       || id == "targa" || id == "exr" || id == "gif" || id == "vp9" || id == "cineform";
    return {{"profiles", profiles},
            {"defaultProfile", defaultProfile(id)},
            {"levels", levels},
            {"bitrateModes", modes},
            {"audioCodecs", audio},
            {"muxers", muxers},
            {"alpha", alpha},
            {"alphaNeedsProfile", isProres(id) ? QString("4444") : QString()},
            {"interlace", takesInterlace(id)},
            {"hdr", takesHdr(id)},
            {"hdr10", id == "hevc" || id == "av1"},
            {"keyframes", isLongGop(id) && id != "mxf_xdcam"},
            {"embedCaptions", ext == "mp4" || ext == "mov" || ext == "webm"},
            {"chapters", ext == "mp4" || ext == "mov" || ext == "m4a" || ext == "webm"},
            {"timecode", ext == "mov" || ext == "mp4" || ext == "mxf"},
            {"vr", ext == "mp4" || ext == "mov"},
            {"maxDepth", preset.kind != "audio"},
            {"yuv", yuvFormat(pix)},
            {"fixedSize", id == "mpeg2_dvd" || id == "mpeg2_bluray" || id == "h264_bluray" || id == "mxf_xdcam" || id == "p2"}};
}

QString Exporter::summary(const QString &presetId, const QVariantMap &map, double seconds) const
{
    const QList<Preset> presets = availablePresets();
    const auto preset = std::find_if(presets.begin(), presets.end(), [&](const Preset &p) { return p.id == presetId; });
    if (preset == presets.end())
        return {};
    const Settings s = Settings::fromMap(map);
    if (s.tuneSeconds > 0)
        seconds = s.tuneSeconds;
    QStringList parts;
    if (preset->kind != "audio") {
        if (s.width > 0)
            parts.append(QString("%1 × %2").arg(s.width).arg(s.height));
        if (s.fpsNum > 0)
            parts.append(tr("%1 fps").arg(double(s.fpsNum) / s.fpsDen, 0, 'f', s.fpsDen == 1 ? 0 : 3));
        if (s.fieldOrder != "progressive" && takesInterlace(presetId))
            parts.append(s.fieldOrder == "upper" ? tr("upper field first") : tr("lower field first"));
        if (s.colorSpace == "rec2100pq")
            parts.append(tr("Rec. 2100 PQ"));
        else if (s.colorSpace == "rec2100hlg")
            parts.append(tr("Rec. 2100 HLG"));
        else if (s.colorSpace == "rec2020")
            parts.append(tr("Rec. 2020"));
    }
    const QString mode = modeOf(s);
    if (preset->kind == "image") {
        parts.append(tr("numbered frames in a folder"));
    } else if (mode != "quality" && preset->kind == "video" && capabilities(presetId).value("bitrateModes").toStringList().contains(mode)) {
        const double megabytes = (s.videoKbps + s.audioKbps) * seconds / 8 / 1000;
        static const QHash<QString, QString> names{{"cbr", "CBR"}, {"vbr1", "VBR 1-pass"}, {"vbr2", "VBR 2-pass"}};
        parts.append(tr("%1 Mbps %2").arg(s.videoKbps / 1000.0, 0, 'f', 1).arg(names.value(mode)));
        parts.append(tr("about %1 MB").arg(megabytes, 0, 'f', megabytes < 10 ? 1 : 0));
    } else if (preset->kind == "audio" && presetId != "wav" && presetId != "aiff") {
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

void Exporter::range(const TimelineState &state, bool useInOut, const QVariantMap &settings, qint64 *from, qint64 *to)
{
    *from = 0;
    *to = state.duration();
    const qint64 customIn = settings.value("rangeIn", -1).toLongLong(), customOut = settings.value("rangeOut", -1).toLongLong();
    if (customIn >= 0 || customOut >= 0) {
        if (customIn >= 0)
            *from = qMin(customIn, *to);
        if (customOut > *from)
            *to = qMin(*to, customOut);
        return;
    }
    if (useInOut) {
        if (state.inPoint >= 0)
            *from = state.inPoint;
        if (state.outPoint >= 0)
            *to = qMin(*to, state.outPoint);
    }
}

namespace {

#if QT_CONFIG(vulkan) && QT_CONFIG(opengl) && !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
#define A1EDIT_GLES_FALLBACK 1
#endif

// An offscreen GPU device that renders a frame with GpuRenderer and reads it
// back: Metal on macOS, Direct3D 11 on Windows, Vulkan elsewhere. None of
// them, unlike OpenGL, needs a window or the GUI thread. Lives on, and is
// only touched by, OffscreenGpu's worker thread.
class GpuDevice {
public:
    bool init(QString *error, QOffscreenSurface *fallbackSurface)
    {
#if defined(Q_OS_MACOS)
        Q_UNUSED(fallbackSurface);
        QRhiMetalInitParams params;
        m_rhi.reset(QRhi::create(QRhi::Metal, &params));
#elif defined(Q_OS_WIN)
        Q_UNUSED(fallbackSurface);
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
#ifdef A1EDIT_GLES_FALLBACK
        // Without a windowing system (a server, the offscreen platform) Qt
        // can't host Vulkan; OpenGL through EGL often still works there.
        // The fallback surface is a window-system object, so it is made on
        // the main thread (OffscreenGpu does that); exports started on other
        // threads have none and fall back to the CPU.
        if (!m_rhi && fallbackSurface) {
            QRhiGles2InitParams params;
            params.fallbackSurface = fallbackSurface;
            m_rhi.reset(QRhi::create(QRhi::OpenGLES2, &params));
        }
#elif !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
        Q_UNUSED(fallbackSurface);
#endif
        if (!m_rhi) {
            *error = QStringLiteral("no GPU device for rendering");
            return false;
        }
        const QRhiDriverInfo info = m_rhi->driverInfo();
        m_deviceName = QString::fromUtf8(info.deviceName);
        // WARP and llvmpipe render on the CPU anyway, through shaders that
        // must be compiled first (minutes for Direct3D's compiler on these
        // shaders): the CPU compositor is the quicker CPU path.
        if (gpuguard::mode() != gpuguard::Mode::On
            && gpuguard::isSoftwareDevice(m_deviceName, info.deviceType == QRhiDriverInfo::CpuDevice)) {
            *error = QStringLiteral("only a software rasterizer (%1); A1EDIT_GPU=on uses it anyway").arg(m_deviceName);
            return false;
        }
        m_renderer = std::make_unique<GpuRenderer>(m_rhi.get());
        if (!m_renderer->isValid()) {
            *error = m_renderer->error();
            return false;
        }
        return true;
    }

    ~GpuDevice()
    {
        m_renderer.reset();
        delete m_target;
        delete m_pass;
        delete m_texture;
        m_rhi.reset();
    }

    QString deviceName() const { return m_deviceName; }

    // `deep` renders into half floats and hands back 16-bit RGBA.
    bool render(const FrameLayers &frame, QSize size, const QRectF &viewport, QByteArray *rgba, bool deep, const QColor &clear)
    {
        const QRhiTexture::Format format = deep && m_rhi->isTextureFormatSupported(QRhiTexture::RGBA16F) ? QRhiTexture::RGBA16F
                                                                                                         : QRhiTexture::RGBA8;
        if (!m_texture || m_texture->pixelSize() != size || m_texture->format() != format) {
            delete m_target;
            delete m_pass;
            delete m_texture;
            m_texture = m_rhi->newTexture(format, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource);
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
        m_renderer->render(cb, m_target, frame, viewport, clear);
        QRhiReadbackResult result;
        QRhiResourceUpdateBatch *readback = m_rhi->nextResourceUpdateBatch();
        readback->readBackTexture({m_texture}, &result);
        cb->resourceUpdate(readback);
        if (m_rhi->endOffscreenFrame() != QRhi::FrameOpSuccess)
            return false;
        const int bytesPerPixel = format == QRhiTexture::RGBA16F ? 8 : 4;
        if (result.data.size() < qsizetype(size.width()) * size.height() * bytesPerPixel)
            return false;
        if (format == QRhiTexture::RGBA16F) {
            // Half floats to 16-bit integers.
            rgba->resize(qsizetype(size.width()) * size.height() * 8);
            const qfloat16 *in = reinterpret_cast<const qfloat16 *>(result.data.constData());
            quint16 *out = reinterpret_cast<quint16 *>(rgba->data());
            for (qsizetype i = 0, n = qsizetype(size.width()) * size.height() * 4; i < n; ++i)
                out[i] = quint16(std::lround(std::clamp(float(in[i]), 0.0f, 1.0f) * 65535.0f));
        } else if (deep) {
            // No half-float targets here: widen the 8-bit result.
            rgba->resize(qsizetype(size.width()) * size.height() * 8);
            quint16 *out = reinterpret_cast<quint16 *>(rgba->data());
            const uchar *in = reinterpret_cast<const uchar *>(result.data.constData());
            for (qsizetype i = 0, n = qsizetype(size.width()) * size.height() * 4; i < n; ++i)
                out[i] = quint16(in[i] * 257);
        } else {
            *rgba = result.data;
            rgba->resize(qsizetype(size.width()) * size.height() * 4);
        }
        if (m_rhi->isYUpInFramebuffer()) {
            const int stride = size.width() * (deep ? 8 : 4);
            for (int y = 0; y < size.height() / 2; ++y)
                std::swap_ranges(rgba->data() + y * stride, rgba->data() + (y + 1) * stride,
                                 rgba->data() + (size.height() - 1 - y) * stride);
        }
        return true;
    }

private:
#if QT_CONFIG(vulkan) && !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
    std::unique_ptr<QVulkanInstance> m_instance;
#endif
    std::unique_ptr<QRhi> m_rhi;
    std::unique_ptr<GpuRenderer> m_renderer;
    QString m_deviceName;
    QRhiTexture *m_texture = nullptr;
    QRhiTextureRenderTarget *m_target = nullptr;
    QRhiRenderPassDescriptor *m_pass = nullptr;
};

// GPU export with bounded waits. The device lives on a worker thread and
// every call into it is timed: a driver that hangs creating the device or
// drawing a frame (or a slow software one compiling shaders) costs one
// timeout, after which the export goes on through the CPU compositor and
// the GPU is not tried again by this version of A1Edit. The worker is then
// left behind; it can't be stopped, only no longer waited for.
class OffscreenGpu {
public:
    // Creating the device; the first frame, which also compiles the
    // shaders it uses; any later frame.
    static constexpr int kInitMs = 20'000;
    static constexpr int kFirstFrameMs = 60'000;
    static constexpr int kFrameMs = 20'000;

    // `keepWaiting` is asked while waiting; false stops the wait (a
    // canceled export).
    bool init(QString *error, const std::function<bool()> &keepWaiting)
    {
        // A1EDIT_GPU=off renders on the CPU: for machines whose GPU driver
        // misbehaves, such as virtual Macs.
        if (gpuguard::mode() == gpuguard::Mode::Off) {
            *error = QStringLiteral("GPU rendering is turned off (A1EDIT_GPU=off)");
            return false;
        }
        QString why;
        if (!gpuguard::begin(QStringLiteral("export"), &why)) {
            *error = QStringLiteral("GPU rendering is off after an earlier failure: %1").arg(why);
            return false;
        }
        m_guarded = true;
        QOffscreenSurface *surface = nullptr;
#ifdef A1EDIT_GLES_FALLBACK
        if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
            m_surface.reset(QRhiGles2InitParams::newFallbackSurface());
            surface = m_surface.get();
        }
#endif
        m_worker = std::make_unique<gpuguard::Worker>(QStringLiteral("gpu export"));
        auto device = std::make_shared<GpuDevice>();
        auto result = std::make_shared<std::pair<bool, QString>>(false, QString());
        if (!m_worker->call([device, result, surface] { result->first = device->init(&result->second, surface); }, kInitMs,
                            keepWaiting)) {
            *error = stalled(keepWaiting, QStringLiteral("the GPU didn't start within %1 s").arg(kInitMs / 1000));
            // Whatever drops the device last must be the worker's thread.
            m_worker->post([device = std::move(device)]() mutable { device.reset(); });
            return false;
        }
        if (!result->first) {
            *error = result->second;
            m_worker->post([device = std::move(device)]() mutable { device.reset(); });
            finish();
            return false;
        }
        m_device = std::move(device);
        return true;
    }

    // Renders on the worker into `rgba`; false when the device failed or
    // didn't answer in time (or `keepWaiting` said stop). After a false the
    // caller renders on the CPU.
    bool render(const FrameLayers &frame, QSize size, const QRectF &viewport, QByteArray *rgba, bool deep, const QColor &clear,
                const std::function<bool()> &keepWaiting)
    {
        if (!m_device || !m_worker || m_worker->abandoned())
            return false;
        // The task owns everything it touches: after a timeout it may still
        // be running when this frame has long gone to the CPU.
        auto out = std::make_shared<QByteArray>(std::move(*rgba));
        auto ok = std::make_shared<bool>(false);
        std::shared_ptr<GpuDevice> device = m_device;
        const int budget = m_firstFrame ? kFirstFrameMs : kFrameMs;
        if (!m_worker->call([device, frame, size, viewport, out, ok, deep, clear] {
                *ok = device->render(frame, size, viewport, out.get(), deep, clear);
            }, budget, keepWaiting)) {
            stalled(keepWaiting, QStringLiteral("the GPU took over %1 s for a frame").arg(budget / 1000));
            m_worker->post([device = std::move(device), mine = std::move(m_device)]() mutable {
                device.reset();
                mine.reset();
            });
            return false;
        }
        if (m_firstFrame) {
            m_firstFrame = false;
            endGuard();
        }
        if (!*ok)
            return false;
        *rgba = std::move(*out);
        return true;
    }

    ~OffscreenGpu()
    {
        finish();
    }

private:
    // A wait that ended early: a cancel, or a device that hung, which
    // isn't tried again.
    QString stalled(const std::function<bool()> &keepWaiting, const QString &why)
    {
        if (!keepWaiting || keepWaiting()) {
            qWarning("GPU export stalled: %s; rendering on the CPU", qPrintable(why));
            gpuguard::block(QStringLiteral("export"), why);
        }
        endGuard();
        return why;
    }

    void endGuard()
    {
        if (m_guarded) {
            m_guarded = false;
            gpuguard::end(QStringLiteral("export"));
        }
    }

    // Lets the device go on its own thread and stops the worker.
    void finish()
    {
        if (m_worker && m_device)
            m_worker->post([device = std::move(m_device)]() mutable { device.reset(); });
        m_device.reset();
        const bool abandoned = m_worker && m_worker->abandoned();
        m_worker.reset();
#ifdef A1EDIT_GLES_FALLBACK
        // An abandoned device may still be drawing on the surface.
        if (abandoned)
            (void)m_surface.release();
        m_surface.reset();
#else
        Q_UNUSED(abandoned);
#endif
        endGuard();
    }

    std::unique_ptr<gpuguard::Worker> m_worker;
    std::shared_ptr<GpuDevice> m_device;
#ifdef A1EDIT_GLES_FALLBACK
    std::unique_ptr<QOffscreenSurface> m_surface;
#endif
    bool m_firstFrame = true;
    bool m_guarded = false;
};

// The GPU hands back premultiplied color; alpha formats want it straight.
template <typename T>
void unpremultiply(QByteArray &pixels, T max)
{
    T *p = reinterpret_cast<T *>(pixels.data());
    for (qsizetype i = 0, n = pixels.size() / qsizetype(sizeof(T)); i + 3 < n; i += 4) {
        const T a = p[i + 3];
        if (a == 0 || a == max)
            continue;
        for (int c = 0; c < 3; ++c)
            p[i + c] = T(std::min<quint32>(max, quint32(p[i + c]) * max / a));
    }
}

// Where an overlay of `size` sits in a frame of `frame` at one of the nine
// positions, inset by a margin.
QPointF placeIn(const QString &position, QSizeF size, QSizeF frame, QPointF offset = {})
{
    const double margin = frame.height() * 0.05;
    double x = (frame.width() - size.width()) / 2, y = (frame.height() - size.height()) / 2;
    if (position.contains("Left") || position == "left")
        x = margin;
    else if (position.contains("Right") || position == "right")
        x = frame.width() - size.width() - margin;
    if (position.startsWith("top"))
        y = margin;
    else if (position.startsWith("bottom"))
        y = frame.height() - size.height() - margin;
    return QPointF(x, y) + offset;
}

// Text on a dark plate, as Premiere's Name and Timecode overlays.
void drawLabel(QPainter &painter, const QString &text, const QString &position, double sizePercent, double opacity, QSizeF frame)
{
    if (text.isEmpty())
        return;
    QFont font("DejaVu Sans Mono");
    font.setStyleHint(QFont::Monospace);
    font.setPixelSize(qMax(8, int(frame.height() * sizePercent / 100)));
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    const QSizeF box(metrics.horizontalAdvance(text) + font.pixelSize(), metrics.height() + font.pixelSize() * 0.3);
    const QRectF rect(placeIn(position, box, frame), box);
    painter.setOpacity(qBound(0.0, opacity / 100, 1.0));
    painter.fillRect(rect, QColor(0, 0, 0, 160));
    painter.setPen(Qt::white);
    painter.drawText(rect, Qt::AlignCenter, text);
    painter.setOpacity(1);
}

QString formatTimecode(qint64 frame, double fps)
{
    const int nominal = qMax(1, int(std::lround(fps)));
    const qint64 total = frame / nominal;
    return QString("%1:%2:%3:%4").arg(total / 3600, 2, 10, QChar('0')).arg(total / 60 % 60, 2, 10, QChar('0'))
        .arg(total % 60, 2, 10, QChar('0')).arg(frame % nominal, 2, 10, QChar('0'));
}

qint64 parseTimecode(const QString &text, double fps)
{
    const QStringList parts = text.split(QRegularExpression("[:;.]"));
    if (parts.size() != 4)
        return 0;
    const qint64 nominal = qMax<qint64>(1, std::llround(fps));
    return ((parts[0].toLongLong() * 60 + parts[1].toLongLong()) * 60 + parts[2].toLongLong()) * nominal + parts[3].toLongLong();
}

// The format's fixed frame for disc and broadcast presets.
void conform(const Exporter::Preset &preset, const TimelineState &state, Exporter::Settings &s)
{
    const double rate = double(state.fpsNum) / qMax(1, state.fpsDen);
    const bool wide = double(state.width) * state.settings.pixelAspect / qMax(1, state.height) > 1.5;
    if (preset.id == "mpeg2_dvd") {
        const bool pal = std::abs(rate - 25) < 0.5 || std::abs(rate - 50) < 0.5;
        s.width = 720;
        s.height = pal ? 576 : 480;
        s.fpsNum = pal ? 25 : 30000;
        s.fpsDen = pal ? 1 : 1001;
        // 16:9 or 4:3 anamorphic pixels.
        s.pixelAspect = (wide ? 16.0 / 9 : 4.0 / 3) * s.height / s.width;
    } else if (preset.id == "h264_bluray" || preset.id == "mpeg2_bluray" || preset.id == "mxf_xdcam") {
        s.width = 1920;
        s.height = 1080;
        s.pixelAspect = 1;
        // Blu-ray and XDCAM take 23.976, 24, 25 and 29.97 (interlaced at 25 and 29.97).
        static const QList<QPair<int, int>> rates{{24000, 1001}, {24, 1}, {25, 1}, {30000, 1001}};
        const double wanted = s.fpsNum > 0 ? double(s.fpsNum) / s.fpsDen : rate;
        auto best = rates.first();
        for (const auto &r : rates)
            if (std::abs(double(r.first) / r.second - wanted) < std::abs(double(best.first) / best.second - wanted))
                best = r;
        s.fpsNum = best.first;
        s.fpsDen = best.second;
        if ((best.first == 25 || best.first == 30000) && s.fieldOrder == "progressive")
            s.fieldOrder = "upper";
    } else if (preset.id == "p2") {
        // AVC-Intra 100 on P2: 720p at 50 or 59.94, 1080i at 25 or 29.97
        // frames, or 1080p at 23.976.
        s.pixelAspect = 1;
        const double wanted = s.fpsNum > 0 ? double(s.fpsNum) / s.fpsDen : rate;
        const bool small = (s.height > 0 ? s.height : state.height) <= 720 && wanted > 40;
        const bool pal = std::abs(wanted - 25) < 1 || std::abs(wanted - 50) < 1;
        s.width = small ? 1280 : 1920;
        s.height = small ? 720 : 1080;
        if (small) {
            s.fpsNum = pal ? 50 : 60000;
            s.fpsDen = pal ? 1 : 1001;
            s.fieldOrder = "progressive";
        } else if (!pal && wanted < 24.5) {
            s.fpsNum = 24000;
            s.fpsDen = 1001;
            s.fieldOrder = "progressive";
        } else {
            s.fpsNum = pal ? 25 : 30000;
            s.fpsDen = pal ? 1 : 1001;
            s.fieldOrder = s.fieldOrder == "lower" ? "lower" : "upper";
        }
    }
    if (preset.kind == "audio" || preset.id == "gif" || (!takesHdr(preset.id) && preset.kind != "image"))
        s.colorSpace = "rec709";
    if (!takesInterlace(preset.id))
        s.fieldOrder = "progressive";
}

}

QString Exporter::loudnessReport(const QString &path)
{
    constexpr int rate = 48000, chunk = 48000;
    AudioDecoder decoder(path, rate);
    if (!decoder.isOpen())
        return {};
    dsp::LoudnessMeter meter;
    meter.setup(rate);
    std::vector<float> buffer(size_t(chunk) * 2);
    for (qint64 at = 0; at < qint64(rate) * 3 * 3600 && !decoder.atEnd(); at += chunk) {
        decoder.read(at, chunk, buffer.data());
        meter.run(buffer.data(), chunk);
    }
    const double integrated = meter.integrated();
    if (!(integrated > -70))
        return {};
    return tr("%1 LUFS, LRA %2 LU, %3 dBTP")
        .arg(integrated, 0, 'f', 1)
        .arg(meter.range(), 0, 'f', 1)
        .arg(meter.truePeakDb(), 0, 'f', 1);
}

QString Exporter::loudnessFilter(const QString &rawAudio, const Settings &s, double *measured, int rate,
                                 const std::function<bool()> &keepGoing)
{
    const QString target = QString("I=%1:TP=%2:LRA=11").arg(s.loudnessTarget).arg(s.truePeak);
    QProcess ffmpeg;
    ffmpeg.setStandardOutputFile(QProcess::nullDevice());
    ffmpeg.start("ffmpeg", {"-hide_banner", "-nostdin", "-nostats", "-f", "s16le", "-ar", QString::number(rate),
                            "-ac", QString::number(s.channels > 2 ? s.channels : 2), "-i", rawAudio, "-af", "loudnorm=" + target + ":print_format=json", "-f", "null", "-"});
    ffmpeg.closeWriteChannel();
    // The measurement comes last; anything before it only needs reading.
    QByteArray log;
    while (!ffmpeg.waitForFinished(100)) {
        if (ffmpeg.state() == QProcess::NotRunning)
            break;
        log += ffmpeg.readAllStandardError();
        if (log.size() > 256 * 1024)
            log = log.right(64 * 1024);
        if (keepGoing && !keepGoing()) {
            ffmpeg.kill();
            ffmpeg.waitForFinished(5'000);
            return {};
        }
    }
    if (ffmpeg.exitStatus() != QProcess::NormalExit || ffmpeg.exitCode() != 0)
        return {};
    log += ffmpeg.readAllStandardError();
    const qsizetype open = log.lastIndexOf('{'), close = log.lastIndexOf('}');
    if (open < 0 || close < open)
        return {};
    const QJsonObject json = QJsonDocument::fromJson(log.mid(open, close - open + 1)).object();
    const double integrated = json.value("input_i").toString().toDouble();
    if (measured)
        *measured = integrated;
    // Silence measures as -inf; leave it be.
    if (json.value("input_i").toString().contains("inf") || integrated < -70)
        return {};
    if (std::abs(integrated - s.loudnessTarget) <= s.loudnessTolerance)
        return {};
    return QString("loudnorm=%1:measured_I=%2:measured_TP=%3:measured_LRA=%4:measured_thresh=%5:offset=%6:linear=true")
        .arg(target, json.value("input_i").toString(), json.value("input_tp").toString(), json.value("input_lra").toString(),
             json.value("input_thresh").toString(), json.value("target_offset").toString());
}

bool Exporter::injectSpherical(const QString &path, const Settings &s, QSize size, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadWrite)) {
        *error = file.errorString();
        return false;
    }
    QByteArray data = file.readAll();
    auto u32 = [&](qsizetype at) { return quint32(uchar(data[at])) << 24 | quint32(uchar(data[at + 1])) << 16 | quint32(uchar(data[at + 2])) << 8 | uchar(data[at + 3]); };
    auto put32 = [&](qsizetype at, quint32 v) {
        data[at] = char(v >> 24);
        data[at + 1] = char(v >> 16);
        data[at + 2] = char(v >> 8);
        data[at + 3] = char(v);
    };
    // Find moov at the top level, then the trak holding a video handler.
    qsizetype moov = -1;
    for (qsizetype at = 0; at + 8 <= data.size();) {
        const quint32 boxSize = u32(at);
        if (boxSize < 8)
            break;
        if (data.mid(at + 4, 4) == "moov")
            moov = at;
        at += boxSize;
    }
    if (moov < 0) {
        *error = QStringLiteral("no moov box");
        return false;
    }
    // The moov must come after the media, or growing it would move the samples.
    if (data.indexOf("mdat") > moov) {
        *error = QStringLiteral("the movie header comes before the media");
        return false;
    }
    qsizetype trak = -1;
    for (qsizetype at = moov + 8; at + 8 <= moov + qsizetype(u32(moov));) {
        const quint32 boxSize = u32(at);
        if (boxSize < 8)
            break;
        if (data.mid(at + 4, 4) == "trak" && data.mid(at, boxSize).contains("vide")) {
            trak = at;
            break;
        }
        at += boxSize;
    }
    if (trak < 0) {
        *error = QStringLiteral("no video track");
        return false;
    }
    const QString stereo = s.vrLayout == "overUnder" ? "top-bottom" : s.vrLayout == "sideBySide" ? "left-right" : "mono";
    const int fullWidth = int(std::lround(size.width() * 360.0 / qBound(1.0, s.vrHorizontalFov, 360.0)));
    const int fullHeight = int(std::lround(size.height() * 180.0 / qBound(1.0, s.vrVerticalFov, 180.0)));
    const QByteArray xml = QString(
        "<?xml version=\"1.0\"?><rdf:SphericalVideo xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\" "
        "xmlns:GSpherical=\"http://ns.google.com/videos/1.0/spherical/\">"
        "<GSpherical:Spherical>true</GSpherical:Spherical><GSpherical:Stitched>true</GSpherical:Stitched>"
        "<GSpherical:StitchingSoftware>A1Edit</GSpherical:StitchingSoftware>"
        "<GSpherical:ProjectionType>equirectangular</GSpherical:ProjectionType>"
        "<GSpherical:StereoMode>%1</GSpherical:StereoMode>"
        "<GSpherical:CroppedAreaImageWidthPixels>%2</GSpherical:CroppedAreaImageWidthPixels>"
        "<GSpherical:CroppedAreaImageHeightPixels>%3</GSpherical:CroppedAreaImageHeightPixels>"
        "<GSpherical:FullPanoWidthPixels>%4</GSpherical:FullPanoWidthPixels>"
        "<GSpherical:FullPanoHeightPixels>%5</GSpherical:FullPanoHeightPixels>"
        "<GSpherical:CroppedAreaLeftPixels>%6</GSpherical:CroppedAreaLeftPixels>"
        "<GSpherical:CroppedAreaTopPixels>%7</GSpherical:CroppedAreaTopPixels>"
        "</rdf:SphericalVideo>")
        .arg(stereo).arg(size.width()).arg(size.height()).arg(fullWidth).arg(fullHeight)
        .arg((fullWidth - size.width()) / 2).arg((fullHeight - size.height()) / 2).toUtf8();
    QByteArray box(8, 0);
    box += QByteArray::fromHex("ffcc8263f8554a938814587a02521fdd");
    box += xml;
    const qsizetype at = trak + 8;
    const quint32 grow = quint32(box.size());
    box[0] = char(grow >> 24);
    box[1] = char(grow >> 16);
    box[2] = char(grow >> 8);
    box[3] = char(grow);
    box.replace(4, 4, "uuid");
    put32(moov, u32(moov) + grow);
    put32(trak, u32(trak) + grow);
    data.insert(at, box);
    if (!file.resize(0) || file.write(data) != data.size()) {
        *error = file.errorString();
        return false;
    }
    return true;
}

QString Exporter::rewrapSource(const SequenceSet &scene, qint64 from, qint64 to, double *startSeconds)
{
    const TimelineState *state = scene.find(scene.root);
    if (!state || to <= from)
        return {};
    // One media clip covers the whole range on the visible video tracks.
    const Clip *only = nullptr;
    for (const Clip &clip : state->clips) {
        const Track &track = state->tracks[clip.track];
        if (!track.video || track.hidden || !clip.enabled || clip.end() <= from || clip.start >= to)
            continue;
        if (only)
            return {};
        only = &clip;
    }
    if (!only || only->kind != "media" || only->start > from || only->end() < to || std::abs(only->speed - 1) > 1e-9 || only->reverse
        || (only->transIn > 0 && only->start + only->transIn > from) || (only->transOut > 0 && only->end() - only->transOut < to))
        return {};
    // Untouched: no effects beyond Motion, Opacity and Time Remapping as they come.
    for (const Effect &effect : only->effects) {
        const EffectDef *def = effects::find(effect.type);
        if (!effect.enabled)
            continue;
        if (!def || !def->intrinsic)
            return {};
        const Effect fresh = effects::make(effect.type);
        for (auto it = effect.params.begin(); it != effect.params.end(); ++it)
            if (it->animated() || std::abs(it->value - fresh.params.value(it.key()).value) > 1e-9)
                return {};
    }
    const MediaInfo info = MediaInfo::probe(only->path);
    static const QStringList essences{"mpeg2video", "dnxhd", "prores", "h264", "jpeg2000", "dvvideo", "hevc"};
    if (!info.hasVideo || !essences.contains(info.videoCodec) || info.width != state->width || info.height != state->height
        || qint64(info.fpsNum) * state->fpsDen != qint64(state->fpsNum) * info.fpsDen)
        return {};
    if (startSeconds)
        *startSeconds = double(only->in + (from - only->start)) * state->fpsDen / state->fpsNum;
    return only->path;
}

bool Exporter::run(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                   const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                   const RenderOptions &options, QString *rendererName, const Settings &settings)
{
    if (!encode(scene, from, to, path, presetId, progress, error, preferGpu, options, rendererName, settings))
        return false;
    return !settings.ftp || ftpUpload(path, settings, progress, error);
}

QList<QPair<QString, QString>> Exporter::outputFiles(const QString &path)
{
    QList<QPair<QString, QString>> files;
    const QFileInfo info(path);
    const QDir dir = info.dir();
    if (info.isFile()) {
        files.append({info.absoluteFilePath(), info.fileName()});
        // Sidecars: captions, XMP, the separate audio of "no muxer".
        for (const QFileInfo &side : dir.entryInfoList({info.completeBaseName() + ".*"}, QDir::Files, QDir::Name))
            if (side.fileName() != info.fileName())
                files.append({side.absoluteFilePath(), side.fileName()});
        return files;
    }
    // A folder of the export's name: a P2 card, an image sequence.
    const QString folder = dir.filePath(info.completeBaseName());
    if (!QFileInfo(folder).isDir())
        return files;
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        files.append({file, info.completeBaseName() + "/" + QDir(folder).relativeFilePath(file)});
    }
    std::sort(files.begin(), files.end());
    return files;
}

bool Exporter::ftpUpload(const QString &path, const Settings &s, const std::function<bool(double)> &progress, QString *error)
{
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    QString server = s.ftpServer.trimmed();
    server.remove(QRegularExpression("^ftp://", QRegularExpression::CaseInsensitiveOption));
    while (server.endsWith('/'))
        server.chop(1);
    if (server.isEmpty())
        return fail(tr("The FTP destination has no server."));
    const QList<QPair<QString, QString>> files = outputFiles(path);
    if (files.isEmpty())
        return fail(tr("Nothing to upload: %1 isn't there.").arg(QFileInfo(path).fileName()));
    if (QStandardPaths::findExecutable("curl").isEmpty())
        return fail(tr("The FTP destination needs curl."));
    // The remote folder: relative to the login folder, or from the root
    // ("%2F", RFC 1738) when it starts with a slash.
    QString base = "ftp://" + server + ":" + QString::number(s.ftpPort) + "/";
    const QString directory = s.ftpDirectory.trimmed();
    if (directory.startsWith('/'))
        base += "%2F";
    for (const QString &part : directory.split('/', Qt::SkipEmptyParts))
        base += QString::fromLatin1(QUrl::toPercentEncoding(part)) + "/";
    // curl's settings go in on stdin, so the password never shows in the
    // process list.
    auto quoted = [](QString v) { return "\"" + v.replace('\\', "\\\\").replace('"', "\\\"") + "\""; };
    for (int i = 0; i < files.size(); ++i) {
        QString url = base;
        const QStringList parts = files[i].second.split('/');
        for (int p = 0; p < parts.size(); ++p)
            url += QString::fromLatin1(QUrl::toPercentEncoding(parts[p])) + (p + 1 < parts.size() ? "/" : "");
        QByteArray config;
        config += "url = " + quoted(url).toUtf8() + "\n";
        config += "upload-file = " + quoted(files[i].first).toUtf8() + "\n";
        if (!s.ftpUser.isEmpty())
            config += "user = " + quoted(s.ftpUser + ":" + s.ftpPassword).toUtf8() + "\n";
        QProcess curl;
        curl.start("curl", {"--silent", "--show-error", "--ftp-create-dirs", "--connect-timeout", "20", "--retry",
                            QString::number(s.ftpRetries), "--retry-connrefused", "--config", "-"});
        if (!curl.waitForStarted())
            return fail(tr("The FTP destination needs curl."));
        curl.write(config);
        curl.closeWriteChannel();
        while (!curl.waitForFinished(200)) {
            if (curl.state() == QProcess::NotRunning)
                break;
            if (progress && !progress(1)) {
                curl.kill();
                curl.waitForFinished();
                return fail(tr("Upload canceled."));
            }
        }
        if (curl.exitStatus() != QProcess::NormalExit || curl.exitCode() != 0) {
            const QString why = QString::fromUtf8(curl.readAllStandardError()).trimmed().remove(QRegularExpression("^curl: \\(\\d+\\) "));
            return fail(tr("Exported, but the FTP upload of %1 failed: %2").arg(files[i].second, why.isEmpty() ? tr("no answer") : why));
        }
    }
    if (s.ftpDeleteLocal) {
        const QFileInfo info(path);
        const QString folder = info.dir().filePath(info.completeBaseName());
        if (info.isFile()) {
            for (const auto &file : files)
                if (!QFile::moveToTrash(file.first))
                    QFile::remove(file.first);
        } else if (QFileInfo(folder).isDir() && !QFile::moveToTrash(folder)) {
            QDir(folder).removeRecursively();
        }
    }
    return true;
}

namespace {

// What ffprobe says of a file's first video stream: codec, profile, pixel format.
QStringList videoStreamOf(const QString &path)
{
    QProcess probe;
    probe.start("ffprobe", {"-v", "error", "-select_streams", "v:0", "-show_entries", "stream=codec_name,profile,pix_fmt", "-of",
                            "default=noprint_wrappers=1", path});
    if (!probe.waitForFinished(15000))
        return {};
    QString codec, profile, format;
    for (const QString &line : QString::fromUtf8(probe.readAllStandardOutput()).split('\n')) {
        if (line.startsWith("codec_name="))
            codec = line.mid(11).trimmed();
        else if (line.startsWith("profile="))
            profile = line.mid(8).trimmed();
        else if (line.startsWith("pix_fmt="))
            format = line.mid(8).trimmed();
    }
    return {codec, profile, format};
}

// ffprobe's name for what the preset writes.
QString probedProfile(const Exporter::Preset &preset, const Exporter::Settings &s)
{
    const QString profile = profileOf(preset, s).toLower();
    if (isProres(preset.id)) {
        static const QHash<QString, QString> names{{"proxy", "Proxy"}, {"lt", "LT"}, {"standard", "Standard"}, {"hq", "HQ"},
                                                   {"4444", "4444"}, {"4444xq", "XQ"}, {"xq", "XQ"}};
        return names.value(profile);
    }
    if (isDnx(preset.id)) {
        static const QHash<QString, QString> names{{"lb", "DNXHR LB"}, {"lq", "DNXHR LB"}, {"sq", "DNXHR SQ"}, {"hq", "DNXHR HQ"},
                                                   {"hqx", "DNXHR HQX"}, {"444", "DNXHR 444"}};
        return names.value(profile);
    }
    return {};
}

bool runFfmpeg(const QStringList &arguments, const std::function<bool()> &keepGoing, QString *log = nullptr)
{
    QProcess ffmpeg;
    ffmpeg.start("ffmpeg", arguments);
    while (!ffmpeg.waitForFinished(200)) {
        if (ffmpeg.state() == QProcess::NotRunning)
            break;
        if (keepGoing && !keepGoing()) {
            ffmpeg.kill();
            ffmpeg.waitForFinished();
            return false;
        }
    }
    if (log)
        *log = QString::fromUtf8(ffmpeg.readAllStandardError());
    return ffmpeg.exitStatus() == QProcess::NormalExit && ffmpeg.exitCode() == 0;
}

}

int Exporter::smartEncode(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const Preset &preset,
                          const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                          const RenderOptions &options, QString *renderer, const Settings &settings)
{
    const TimelineState *state = scene.find(scene.root);
    if (!state || to <= from)
        return -1;
    const Settings &s = settings;
    // Only a plain export: nothing done to the whole picture or sound that
    // a copied frame would miss.
    const bool plain = (s.width <= 0 || s.width == state->width) && (s.height <= 0 || s.height == state->height)
                       && (s.fpsNum <= 0 || qint64(s.fpsNum) * state->fpsDen == qint64(state->fpsNum) * s.fpsDen) && s.pixelAspect <= 0
                       && s.colorSpace == "rec709" && !s.alpha && !s.alphaOnly && !s.vr && s.fieldOrder == "progressive"
                       && s.cropLeft == 0 && s.cropTop == 0 && s.cropRight == 0 && s.cropBottom == 0 && s.tuneSeconds <= 0
                       && s.channels <= 2 && (s.muxer.isEmpty() || s.muxer == preset.extension) && s.startTimecode.isEmpty()
                       && s.captions != "burn" && !(s.captions == "keep" && state->showCaptions && !state->captions.isEmpty())
                       && (!s.markers || state->markers.isEmpty())
                       && (!s.effects || (s.lut.isEmpty() && s.imageOverlay.isEmpty() && s.nameOverlay.isEmpty() && !s.timecodeOverlay
                                          && !s.videoLimiter && s.toneMapping.isEmpty() && !s.sdrConform && !s.loudness));
    if (!plain)
        return -1;
    const QString wantProfile = probedProfile(preset, s), wantFormat = pixelFormat(preset, s);
    const QString wantCodec = isProres(preset.id) ? "prores" : "dnxhd";
    if (wantProfile.isEmpty())
        return -1;
    // Every place the picture can change: clip edges and transition ends.
    QVector<qint64> cuts{from, to};
    for (const Clip &clip : state->clips) {
        if (clip.track < 0 || clip.track >= state->tracks.size() || !state->tracks[clip.track].video)
            continue;
        for (const qint64 f : {clip.start, clip.end(), clip.start + clip.transIn, clip.end() - clip.transOut})
            if (f > from && f < to)
                cuts.append(f);
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    struct Run {
        qint64 from, to;
        QString source; // empty: encoded
        double start = 0;
    };
    QVector<Run> runs;
    QHash<QString, bool> matches;
    const double fps = double(state->fpsNum) / state->fpsDen;
    for (int i = 0; i + 1 < cuts.size(); ++i) {
        const qint64 a = cuts[i], b = cuts[i + 1];
        double start = 0;
        QString source = rewrapSource(scene, a, b, &start);
        if (!source.isEmpty()) {
            if (!matches.contains(source)) {
                const QStringList stream = videoStreamOf(source);
                matches.insert(source, stream.size() == 3 && stream[0] == wantCodec && stream[1] == wantProfile && stream[2] == wantFormat);
            }
            if (!matches.value(source))
                source.clear();
        }
        // Joined to the run before when it carries straight on.
        if (!runs.isEmpty() && runs.last().source == source
            && (source.isEmpty() || std::abs(runs.last().start + double(runs.last().to - runs.last().from) / fps - start) < 0.5 / fps)) {
            runs.last().to = b;
            continue;
        }
        runs.append({a, b, source, start});
    }
    if (std::none_of(runs.begin(), runs.end(), [](const Run &r) { return !r.source.isEmpty(); }))
        return -1;
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return 0;
    };
    QTemporaryDir work(QFileInfo(path).absolutePath() + "/.a1edit-smart-XXXXXX");
    if (!work.isValid())
        return -1;
    const qint64 total = to - from;
    qint64 done = 0;
    QStringList list;
    Settings segmentSettings = s;
    segmentSettings.smartRender = false;
    segmentSettings.markers = false;
    segmentSettings.metadata = "none";
    segmentSettings.importIntoProject = false;
    segmentSettings.ftp = false;
    int copied = 0;
    for (int i = 0; i < runs.size(); ++i) {
        const Run &run = runs[i];
        const QString segment = work.filePath(QStringLiteral("%1.%2").arg(i, 4, 10, QChar('0')).arg(preset.extension));
        const qint64 frames = run.to - run.from;
        auto partProgress = [&](double f) { return !progress || progress(0.9 * (double(done) + f * double(frames)) / double(total)); };
        if (!run.source.isEmpty()) {
            // The source's frames as they are (every frame of these codecs
            // is a key frame, so the cut is exact).
            // A coarse seek to a second before, then packets dropped up to
            // the exact frame (a copy seeked straight to it keeps the frame
            // before under an edit list, which joining then loses).
            const double coarse = std::max(0.0, run.start - 1.0);
            if (!runFfmpeg({"-hide_banner", "-loglevel", "error", "-y", "-ss", QString::number(coarse, 'f', 6), "-i", run.source,
                            "-ss", QString::number(std::max(0.0, run.start - coarse - 0.25 / fps), 'f', 6), "-map", "0:v:0",
                            "-frames:v", QString::number(frames), "-c:v", "copy", "-an", "-avoid_negative_ts", "make_zero", segment},
                           [&] { return partProgress(0.5); }))
                return progress && !progress(0) ? fail(tr("Export canceled.")) : -1;
            ++copied;
        } else {
            QString segmentError;
            if (!encode(scene, run.from, run.to, segment, preset.id, partProgress, &segmentError, preferGpu, options, nullptr, segmentSettings))
                return fail(segmentError);
        }
        list << QStringLiteral("file '%1'").arg(QString(segment).replace('\'', "'\\''"));
        done += frames;
    }
    // The sound for the whole range, then everything into the file.
    QTemporaryFile audio(work.filePath("audio-XXXXXX.raw"));
    if (!audio.open())
        return fail(tr("Can't write the temporary audio file: %1").arg(audio.errorString()));
    {
        RenderOptions mixOptions = options;
        mixOptions.useProxies = s.useProxies;
        Compositor compositor(mixOptions);
        const qint64 first = state->framesToSamples(from), last = state->framesToSamples(to);
        constexpr int kChunk = 8192;
        std::vector<float> mix(size_t(kChunk) * 2);
        std::vector<qint16> pcm(size_t(kChunk) * 2);
        for (qint64 at = first; at < last; at += kChunk) {
            const int count = int(qMin<qint64>(kChunk, last - at));
            compositor.mixAudio(scene, at, count, mix.data(), nullptr, 2);
            for (int i = 0; i < count * 2; ++i)
                pcm[size_t(i)] = qint16(std::lround(std::clamp(mix[size_t(i)], -1.0f, 1.0f) * 32767));
            audio.write(reinterpret_cast<const char *>(pcm.data()), qint64(count) * 4);
        }
        audio.flush();
    }
    const QString listPath = work.filePath("list.txt");
    {
        QFile file(listPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
            return fail(tr("Can't write the segment list."));
        file.write((list.join('\n') + '\n').toUtf8());
    }
    const QString audioCodec = audioCodecOf(preset, s);
    QStringList mux{"-hide_banner", "-loglevel", "error", "-y", "-f", "concat", "-safe", "0", "-i", listPath,
                    "-f", "s16le", "-ar", QString::number(state->sampleRate()), "-ac", "2", "-i", audio.fileName(),
                    "-map", "0:v", "-map", "1:a", "-c:v", "copy", "-c:a", audioCodec.isEmpty() ? QStringLiteral("pcm_s16le") : audioCodec};
    if (s.channels == 1)
        mux += {"-ac", "1"};
    if (preset.extension == "mov")
        mux += {"-movflags", "+faststart"};
    if (!s.title.isEmpty() && s.metadata != "none")
        mux += {"-metadata", "title=" + s.title};
    const QString partial = QFileInfo(path).dir().filePath("." + QFileInfo(path).fileName() + ".partial." + preset.extension);
    QString log;
    if (!runFfmpeg(mux + QStringList{partial}, [&] { return !progress || progress(0.95); }, &log)) {
        QFile::remove(partial);
        return fail(tr("Couldn't join the smart-rendered parts: %1").arg(log.trimmed()));
    }
    QFile::remove(path);
    if (!QFile::rename(partial, path))
        return fail(tr("Couldn't write %1.").arg(path));
    if (progress)
        progress(1);
    if (renderer)
        *renderer = tr("smart render: %1 of %2 stretches copied").arg(copied).arg(runs.size());
    return 1;
}

bool Exporter::encode(const SequenceSet &inputScene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                      const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                      const RenderOptions &options, QString *rendererName, const Settings &input)
{
    const TimelineState *root = inputScene.find(inputScene.root);
    if (!root)
        return false;
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    if (presetId == "mxf_rewrap") {
        // Match Source (Rewrap): the source's frames copied as they are.
        double start = 0;
        const QString source = rewrapSource(inputScene, from, to, &start);
        if (!source.isEmpty()) {
            const double seconds = double(to - from) * root->fpsDen / root->fpsNum;
            QProcess ffmpeg;
            ffmpeg.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-y", "-ss", QString::number(start, 'f', 6), "-i", source,
                                    "-t", QString::number(seconds, 'f', 6), "-map", "0:v:0", "-map", "0:a?", "-c:v", "copy",
                                    "-c:a", "pcm_s24le", "-ar", "48000", "-f", "mxf", path});
            while (!ffmpeg.waitForFinished(200)) {
                if (ffmpeg.state() == QProcess::NotRunning)
                    break;
                if (progress && !progress(0.5)) {
                    ffmpeg.kill();
                    ffmpeg.waitForFinished();
                    QFile::remove(path);
                    return fail(tr("Export canceled."));
                }
            }
            if (ffmpeg.exitStatus() == QProcess::NormalExit && ffmpeg.exitCode() == 0) {
                if (progress)
                    progress(1);
                if (rendererName)
                    *rendererName = tr("rewrap");
                return true;
            }
        }
        // Not one untouched clip (or the copy failed): encode in the
        // source's own codec instead.
        QString codec;
        for (const Clip &clip : root->clips)
            if (clip.kind == "media" && clip.start < to && clip.end() > from && root->tracks[clip.track].video) {
                codec = MediaInfo::probe(clip.path).videoCodec;
                break;
            }
        const QString fallback = codec == "mpeg2video" ? "mxf_xdcam" : codec == "prores" ? "mxf_prores" : codec == "jpeg2000" ? "mxf_jpeg2000"
                               : "mxf_dnxhr";
        return encode(inputScene, from, to, path, fallback, progress, error, preferGpu, options, rendererName, input);
    }
    if (to <= from)
        return fail(tr("The sequence is empty."));
    if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
        return fail(tr("ffmpeg isn't installed; install it to export."));
    const QList<Preset> presets = availablePresets();
    const auto preset = std::find_if(presets.begin(), presets.end(), [&](const Preset &p) { return p.id == presetId; });
    if (preset == presets.end())
        return fail(tr("This ffmpeg can't encode %1.").arg(presetId));
    Settings settings = input;
    conform(*preset, *root, settings);

    // Captions burn in only when asked; "keep" leaves the sequence's switch.
    SequenceSet scene = inputScene;
    if (settings.captions != "keep")
        scene.sequences[scene.root].showCaptions = settings.captions == "burn";
    const TimelineState &state = *scene.find(scene.root);

    const QFileInfo target(path);
    if (!target.dir().exists())
        return fail(tr("The folder %1 doesn't exist.").arg(target.absolutePath()));
    const QString partial = target.dir().filePath("." + target.fileName() + ".partial");

    if (settings.smartRender && (isProres(presetId) || isDnx(presetId))) {
        const int smart = smartEncode(scene, from, to, path, *preset, progress, error, preferGpu, options, rendererName, settings);
        if (smart >= 0)
            return smart == 1;
    }

    // Warp Stabilizer and Optical Flow renders the range needs are made
    // first, so the export never carries a half-done clip. A second round
    // catches Optical Flow on stabilized clips, which reads the first's result.
    if (preset->kind != "audio") {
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
    QTemporaryFile audio(QDir::tempPath() + "/a1edit-audio-XXXXXX.raw");
    if (!audio.open())
        return fail(tr("Can't write the temporary audio file: %1").arg(audio.errorString()));
    {
        RenderOptions mixOptions = options;
        mixOptions.useProxies = settings.useProxies;
        Compositor compositor(mixOptions);
        const qint64 first = state.framesToSamples(from), last = state.framesToSamples(to);
        constexpr int kChunk = 8192;
        // 5.1 and Multichannel exports carry the sequence's channels (a
        // stereo sequence on the first pair); everything else the stereo mix.
        const int rawChannels = settings.channels > 2 ? settings.channels : 2;
        std::vector<float> mix(size_t(kChunk) * rawChannels);
        std::vector<qint16> pcm(size_t(kChunk) * rawChannels);
        for (qint64 at = first; at < last; at += kChunk) {
            const int count = int(qMin<qint64>(kChunk, last - at));
            compositor.mixAudio(scene, at, count, mix.data(), nullptr, rawChannels);
            for (int i = 0; i < count * rawChannels; ++i)
                pcm[i] = qint16(std::lround(std::clamp(mix[i], -1.0f, 1.0f) * 32767));
            const qint64 bytes = qint64(count) * rawChannels * 2;
            if (audio.write(reinterpret_cast<const char *>(pcm.data()), bytes) != bytes)
                return fail(tr("Can't write the temporary audio file: %1").arg(audio.errorString()));
            if (!progress(0.1 * double(at - first) / qMax<qint64>(1, last - first)))
                return fail(tr("Export canceled."));
        }
        audio.flush();
    }
    const bool audioOnly = preset->kind == "audio";
    const bool imageSequence = preset->kind == "image";
    const bool hasAudio = !imageSequence && presetId != "gif";
    QString loudness;
    if (hasAudio && settings.effects && settings.loudness)
        loudness = loudnessFilter(audio.fileName(), settings, nullptr, state.sampleRate(), [&] { return progress(0.1); });
    if (!progress(0.1))
        return fail(tr("Export canceled."));

    // Output size and rate: the sequence's unless Export Settings say
    // otherwise. A different shape letterboxes, crops or stretches.
    const int width = settings.width > 0 ? settings.width : state.width / 2 * 2;
    const int height = settings.height > 0 ? settings.height : state.height / 2 * 2;
    const int fpsNum = settings.fpsNum > 0 ? settings.fpsNum : state.fpsNum;
    const int fpsDen = settings.fpsNum > 0 ? settings.fpsDen : state.fpsDen;
    const double sequencePar = state.settings.pixelAspect > 0 ? state.settings.pixelAspect : 1;
    const double outputPar = settings.pixelAspect > 0 ? settings.pixelAspect : sequencePar;
    const int cropL = qMin(settings.cropLeft, state.width - 16), cropT = qMin(settings.cropTop, state.height - 16);
    const int sourceW = qMax(16, state.width - cropL - qMin(settings.cropRight, state.width - 16 - cropL));
    const int sourceH = qMax(16, state.height - cropT - qMin(settings.cropBottom, state.height - 16 - cropT));
    double sx, sy; // output pixels per sequence pixel
    {
        const double kx = width * outputPar / (sourceW * sequencePar), ky = double(height) / sourceH;
        if (settings.scaling == "stretch") {
            sx = kx * sequencePar / outputPar;
            sy = ky;
        } else {
            const double k = settings.scaling == "fill" ? std::max(kx, ky) : std::min(kx, ky);
            sx = k * sequencePar / outputPar;
            sy = k;
        }
    }
    // Maximum Render Quality renders at least at the source's size and lets
    // Lanczos bring it down.
    const double supersample = settings.maxQuality ? std::clamp(1.0 / std::min(sx, sy), 1.0, 4.0) : 1.0;
    const QSize rendered(int(std::lround(width * supersample / 2)) * 2, int(std::lround(height * supersample / 2)) * 2);
    const double rx = sx * rendered.width() / width, ry = sy * rendered.height() / height;
    const QRectF visible((rendered.width() - sourceW * rx) / 2, (rendered.height() - sourceH * ry) / 2, sourceW * rx, sourceH * ry);
    const QRectF viewport(visible.x() - cropL * rx, visible.y() - cropT * ry, state.width * rx, state.height * ry);
    const bool masked = settings.cropLeft + settings.cropTop + settings.cropRight + settings.cropBottom > 0;

    const bool interlaced = settings.fieldOrder != "progressive";
    const double sequenceRate = double(state.fpsNum) / qMax(1, state.fpsDen);
    const double outputRate = double(fpsNum) / qMax(1, fpsDen);
    const double renderRate = outputRate * (interlaced ? 2 : 1); // a frame a field
    const double sourceSeconds = (to - from) / sequenceRate;
    // Time Tuner: at most 10% shorter or longer.
    const double outputSeconds = settings.effects && settings.tuneSeconds > 0
                                     ? std::clamp(settings.tuneSeconds, sourceSeconds * 0.9, sourceSeconds * 1.1)
                                     : sourceSeconds;
    const double tempo = sourceSeconds / outputSeconds;
    const qint64 renderFrames = qMax<qint64>(interlaced ? 2 : 1, std::llround(outputSeconds * renderRate) / (interlaced ? 2 : 1) * (interlaced ? 2 : 1));
    const bool alpha = settings.alpha || settings.alphaOnly;
    const bool deep = settings.maxDepth;

    // Numbered frames go into a folder named after the output, built under a
    // hidden name and renamed into place when done, like single files.
    const QString folder = target.dir().filePath(target.completeBaseName());
    const QString partialFolder = target.dir().filePath("." + target.completeBaseName() + ".partial");
    if (imageSequence || presetId == "p2") {
        QDir(partialFolder).removeRecursively();
        if (!QDir().mkpath(partialFolder) || (presetId == "p2" && !p2::makeFolders(partialFolder)))
            return fail(tr("Couldn't create %1.").arg(partialFolder));
    }
    const QString output = imageSequence ? QDir(partialFolder).filePath(target.completeBaseName() + "_%05d." + preset->extension) : partial;
    const QString ext = preset->extension;
    QString muxer = ext == "mov" ? "mov" : ext == "webm" ? "webm" : ext == "gif" ? "gif" : ext == "wav" ? "wav"
                  : ext == "mp3" ? "mp3" : ext == "m4a" ? "ipod" : ext == "mxf" ? "mxf" : ext == "m2ts" ? "mpegts"
                  : ext == "wmv" ? "asf" : ext == "aif" ? "aiff" : presetId == "mpeg2_dvd" ? "dvd"
                  : ext == "mpg" ? "mpeg" : imageSequence ? "image2" : "mp4";
    const QStringList muxers = Exporter::capabilitiesOf(presetId).value("muxers").toStringList();
    if (muxers.contains(settings.muxer) && settings.muxer != "none")
        muxer = settings.muxer == "ts" ? "mpegts" : settings.muxer;
    if (muxer == "mp4" && settings.compatibility == "3gpp")
        muxer = "3gp";
    const bool separate = settings.muxer == "none" && muxers.contains("none");
    const bool card = presetId == "p2";
    const QString clipName = p2::clipName(target.completeBaseName());
    const int cardChannels = qBound(1, settings.channels, 2);

    // Side inputs: chapters and metadata, then captions to embed.
    const double exportFps = outputRate;
    auto relative = [&](qint64 frame) { return (frame - from) / sequenceRate / tempo; };
    QVector<captionexport::Cue> cues;
    for (const Caption &c : state.captions) {
        if (c.end() <= from || c.start >= to)
            continue;
        cues.append({relative(std::max(c.start, from)), relative(std::min(c.end(), to)), c.text});
    }
    QTemporaryDir side;
    QStringList sideInputs;
    QStringList sideMaps;
    const bool chapters = settings.markers && (muxer == "mp4" || muxer == "mov" || muxer == "ipod" || muxer == "webm" || muxer == "3gp");
    const bool embedMeta = settings.metadata == "embed" || settings.metadata == "both";
    const QString title = settings.title.isEmpty() ? target.completeBaseName() : settings.title;
    if (!imageSequence && settings.metadata != "none") {
        QString meta = ";FFMETADATA1\n";
        auto escape = [](QString v) {
            for (const QString &c : {QString("\\"), QString("="), QString(";"), QString("#"), QString("\n")})
                v.replace(c, "\\" + c);
            return v;
        };
        if (embedMeta) {
            meta += "title=" + escape(title) + "\n";
            if (!settings.author.isEmpty())
                meta += "artist=" + escape(settings.author) + "\nauthor=" + escape(settings.author) + "\n";
            if (!settings.copyright.isEmpty())
                meta += "copyright=" + escape(settings.copyright) + "\n";
            if (!settings.description.isEmpty())
                meta += "comment=" + escape(settings.description) + "\ndescription=" + escape(settings.description) + "\n";
        }
        if (chapters && settings.metadata != "minimal") {
            QVector<Marker> markers;
            for (const Marker &m : state.markers)
                if (m.frame >= from && m.frame < to)
                    markers.append(m);
            std::sort(markers.begin(), markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
            // Chapters cover the whole file, so one opens it when no marker does.
            if (!markers.isEmpty() && markers.first().frame > from)
                meta += QString("[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=%1\ntitle=%2\n")
                            .arg(qMax<qint64>(1, std::llround(relative(markers.first().frame) * 1000))).arg(escape(title));
            for (int i = 0; i < markers.size(); ++i) {
                const qint64 start = std::llround(relative(markers[i].frame) * 1000);
                const qint64 end = i + 1 < markers.size() ? std::llround(relative(markers[i + 1].frame) * 1000)
                                                         : std::llround(outputSeconds * 1000);
                meta += QString("[CHAPTER]\nTIMEBASE=1/1000\nSTART=%1\nEND=%2\ntitle=%3\n")
                            .arg(start).arg(qMax(start + 1, end))
                            .arg(escape(markers[i].name.isEmpty() ? tr("Marker %1").arg(i + 1) : markers[i].name));
            }
        }
        QFile file(side.filePath("metadata.txt"));
        if (file.open(QIODevice::WriteOnly)) {
            file.write(meta.toUtf8());
            file.close();
            sideInputs << "-f" << "ffmetadata" << "-i" << file.fileName();
            sideMaps << "metadata";
        }
    }
    QString subtitleCodec;
    if (settings.captions == "embed" && !cues.isEmpty() && !separate) {
        // QuickTime gets real CEA-608 from an SCC; MP4 timed text; WebM WebVTT.
        const QString format = muxer == "mov" ? "scc" : muxer == "webm" ? "vtt" : "srt";
        subtitleCodec = muxer == "mov" ? "copy" : muxer == "webm" ? "webvtt" : (muxer == "mp4" || muxer == "3gp") ? "mov_text" : QString();
        if (!subtitleCodec.isEmpty()) {
            QFile file(side.filePath("captions." + format));
            if (file.open(QIODevice::WriteOnly)) {
                file.write(captionexport::write(format, cues, 30000.0 / 1001, true, title));
                file.close();
                sideInputs << "-i" << file.fileName();
                sideMaps << "captions";
            }
        }
    }

    // Video goes in as input 0 (none for audio), the sound next, side inputs after.
    const int audioInput = audioOnly ? 0 : 1;
    const QString chain = audioOnly ? QString() : videoFilters(*preset, settings, QSize(width, height), rendered);
    QStringList audioFilters;
    if (std::abs(tempo - 1) > 1e-6)
        audioFilters << QString("atempo=%1").arg(tempo, 0, 'f', 6);
    if (!loudness.isEmpty())
        audioFilters << loudness << "aresample=" + QString::number(state.sampleRate());

    auto inputs = [&](bool withSides) {
        QStringList a{"-hide_banner", "-loglevel", "error", "-y"};
        if (!audioOnly)
            a += {"-f", "rawvideo", "-pix_fmt", deep ? "rgba64le" : "rgba", "-s", QString("%1x%2").arg(rendered.width()).arg(rendered.height()),
                  "-framerate", QString("%1/%2").arg(qint64(fpsNum) * (interlaced ? 2 : 1)).arg(fpsDen), "-i", "pipe:0"};
        a += {"-f", "s16le", "-ar", QString::number(state.sampleRate()), "-ac", QString::number(settings.channels > 2 ? settings.channels : 2), "-i", audio.fileName()};
        if (withSides)
            a += sideInputs;
        return a;
    };
    auto videoMap = [&](QStringList &a) {
        if (chain.isEmpty()) {
            a += {"-map", "0:v"};
        } else {
            a += {"-filter_complex", "[0:v]" + chain + "[v]", "-map", "[v]"};
        }
    };

    QTemporaryDir passDir;
    const QString passLog = passDir.filePath("pass");
    const bool twoPass = !audioOnly && modeOf(settings) == "vbr2" && !isNvenc(presetId)
                         && Exporter::capabilitiesOf(presetId).value("bitrateModes").toStringList().contains("vbr2")
                         && presetId != "av1";
    QList<QStringList> passes;
    const QString videoPart = separate ? QFileInfo(partial).path() + "/." + target.completeBaseName() + ".video.partial" : QString();
    const QString audioPart = separate ? QFileInfo(partial).path() + "/." + target.completeBaseName() + ".audio.partial" : QString();
    const QString codecForAudio = audioCodecOf(*preset, settings);
    const QString videoExt = presetId.startsWith("h264") ? "264" : presetId.startsWith("hevc") ? "265"
                           : presetId == "mpeg2" ? "m2v" : presetId == "mpeg4" ? "m4v" : "ivf";
    const QString audioExt = codecForAudio == "aac" ? "aac" : codecForAudio == "ac3" ? "ac3" : codecForAudio == "libmp3lame" ? "mp3"
                           : codecForAudio == "mp2" ? "mp2" : "wav";
    const QString videoFile = target.dir().filePath(target.completeBaseName() + "." + videoExt);
    const QString audioFile = target.dir().filePath(target.completeBaseName() + "." + audioExt);
    if (twoPass) {
        QStringList first = inputs(false);
        videoMap(first);
        first += encodeArguments(*preset, settings, 1, passLog);
        first += {"-f", "null", "-"};
        passes.append(first);
    }
    {
        QStringList a = inputs(true);
        if (card) {
            videoMap(a);
            a += videoArguments(*preset, settings, 0, passLog);
            if (!settings.startTimecode.isEmpty())
                a += {"-timecode", formatTimecode(parseTimecode(settings.startTimecode, outputRate), outputRate)};
            a += {"-f", "mxf_opatom", p2::videoPath(partialFolder, clipName)};
            const QString codec = audioCodecOf(*preset, settings);
            for (int c = 0; c < cardChannels; ++c) {
                QStringList filters = audioFilters;
                filters << (cardChannels == 1 ? QString("pan=mono|c0=0.5*c0+0.5*c1") : QString("pan=mono|c0=c%1").arg(c));
                a += {"-map", QString("%1:a").arg(audioInput), "-af", filters.join(','), "-c:a", codec, "-ar", "48000", "-ac", "1",
                      "-mxf_audio_edit_rate", QString("%1/%2").arg(fpsNum).arg(fpsDen), "-f", "mxf_opatom",
                      p2::audioPath(partialFolder, clipName, c)};
            }
        } else if (separate) {
            videoMap(a);
            a += videoArguments(*preset, settings, twoPass ? 2 : 0, passLog);
            a += {"-f", videoExt == "264" ? "h264" : videoExt == "265" ? "hevc" : videoExt == "m2v" ? "mpeg2video" : videoExt == "m4v" ? "m4v" : "ivf", videoPart};
            a += {"-map", QString("%1:a").arg(audioInput)};
            if (!audioFilters.isEmpty())
                a += {"-af", audioFilters.join(',')};
            a += audioArguments(*preset, settings);
            a += {"-f", audioExt == "aac" ? "adts" : audioExt, audioPart};
        } else {
            if (audioOnly) {
                a += {"-map", "0:a"};
            } else {
                videoMap(a);
                if (hasAudio)
                    a += {"-map", QString("%1:a").arg(audioInput)};
            }
            if (hasAudio && !audioFilters.isEmpty())
                a += {"-af", audioFilters.join(',')};
            int next = audioInput + 1;
            for (const QString &kind : sideMaps) {
                if (kind == "metadata") {
                    a += {"-map_metadata", QString::number(next)};
                    if (chapters)
                        a += {"-map_chapters", QString::number(next)};
                } else if (kind == "captions") {
                    a += {"-map", QString("%1:s").arg(next), "-c:s", subtitleCodec, "-metadata:s:s:0", "language=eng"};
                }
                ++next;
            }
            if (settings.metadata == "none")
                a += {"-map_metadata", "-1", "-fflags", "+bitexact"};
            if (!settings.startTimecode.isEmpty() && (muxer == "mov" || muxer == "mp4" || muxer == "mxf"))
                a += {"-timecode", formatTimecode(parseTimecode(settings.startTimecode, outputRate), outputRate)};
            if (!audioOnly && outputPar > 0 && std::abs(outputPar - 1) > 1e-3)
                a += {"-aspect", QString::number(width * outputPar / height, 'f', 6)};
            a += encodeArguments(*preset, settings, twoPass ? 2 : 0, passLog);
            if (muxer == "mxf")
                a += {"-strict", "unofficial"}; // rates outside the broadcast list
            if (muxer == "mpegts" && ext == "m2ts")
                a += {"-mpegts_m2ts_mode", "1"};
            a += {"-f", muxer, output};
        }
        passes.append(a);
    }

    auto cleanup = [&] {
        QFile::remove(partial);
        if (separate) {
            QFile::remove(videoPart);
            QFile::remove(audioPart);
        }
        if (imageSequence || card)
            QDir(partialFolder).removeRecursively();
    };

    // Each pass renders the frames again; the first pass only analyzes.
    RenderOptions renderOptions = options;
    renderOptions.useProxies = settings.useProxies;
    if (const auto map = exportToneMap(settings, root->settings))
        renderOptions.toneMap = map;
    // Use Previews: rendered previews stand in for their stretch, but only
    // at the sequence's own size and rate, where they match pixel for pixel.
    renderOptions.usePreviews = settings.usePreviews && settings.fpsNum <= 0
                                && (settings.width <= 0 || (settings.width == root->width && settings.height == root->height));
    const QImage overlayImage = settings.effects && !settings.imageOverlay.isEmpty() ? QImage(settings.imageOverlay) : QImage();
    const qint64 startFrame = parseTimecode(settings.startTimecode, outputRate);
    const QString overlayName = settings.nameOverlay;
    // Asked while waiting on the GPU or on ffmpeg: false once the export is
    // canceled, so no wait outlasts a cancel by more than a moment.
    double reported = 0.1;
    const std::function<bool()> keepWaiting = [&] { return progress(reported); };
    std::unique_ptr<OffscreenGpu> gpu;
    if (preferGpu && !audioOnly) {
        QString gpuError;
        gpu = std::make_unique<OffscreenGpu>();
        if (!gpu->init(&gpuError, keepWaiting)) {
            qWarning("GPU export unavailable, rendering on the CPU: %s", qPrintable(gpuError));
            gpu.reset();
        }
    }
    if (rendererName)
        *rendererName = audioOnly ? tr("audio") : gpu ? QStringLiteral("GPU") : QStringLiteral("CPU");

    for (int pass = 0; pass < passes.size(); ++pass) {
        const double p0 = 0.1 + 0.9 * pass / passes.size(), p1 = 0.1 + 0.9 * (pass + 1) / passes.size();
        QProcess ffmpeg;
        // Nothing comes out on stdout (outputs are files), and a pipe nobody
        // reads blocks its writer once full, so it goes nowhere. Messages on
        // stderr are read as the export goes, keeping the last few.
        ffmpeg.setProcessChannelMode(QProcess::SeparateChannels);
        ffmpeg.setStandardOutputFile(QProcess::nullDevice());
        ffmpeg.setWorkingDirectory(passDir.path());
        ffmpeg.start("ffmpeg", passes[pass]);
        if (!ffmpeg.waitForStarted(10'000)) {
            cleanup();
            return fail(tr("Couldn't start ffmpeg: %1").arg(ffmpeg.errorString()));
        }
        QByteArray messages;
        auto readMessages = [&] {
            messages += ffmpeg.readAllStandardError();
            if (messages.size() > 64 * 1024)
                messages = messages.right(16 * 1024);
        };
        auto lastMessages = [&] {
            readMessages();
            return QString::fromUtf8(messages).trimmed().right(400);
        };
        auto abort = [&](const QString &message) {
            ffmpeg.kill();
            ffmpeg.waitForFinished(5'000);
            cleanup();
            return fail(message);
        };
        // Lets ffmpeg take the queued frames down to `backlog` bytes. The
        // waits are short, so stderr keeps being read and a cancel is heard
        // within a moment however slowly the encoder goes; never a fixed
        // deadline, as a slow encoder (AV1 at 8K) can take minutes a frame.
        enum class Fed { Ok, Canceled, Stopped };
        auto feed = [&](qint64 backlog) {
            while (ffmpeg.bytesToWrite() > backlog) {
                if (ffmpeg.state() != QProcess::Running)
                    return Fed::Stopped;
                ffmpeg.waitForBytesWritten(100);
                readMessages();
                if (!keepWaiting())
                    return Fed::Canceled;
            }
            return ffmpeg.state() == QProcess::Running ? Fed::Ok : Fed::Stopped;
        };
        auto stopped = [&] {
            const QString log = lastMessages();
            return abort(tr("ffmpeg stopped: %1").arg(log.isEmpty() ? ffmpeg.errorString() : log));
        };
        if (!audioOnly) {
            Compositor compositor(renderOptions);
            QByteArray rgba;
            const int bytesPerPixel = deep ? 8 : 4;
            for (qint64 index = 0; index < renderFrames; ++index) {
                reported = p0 + (p1 - p0) * double(index) / renderFrames;
                if (!progress(reported))
                    return abort(tr("Export canceled."));
                // The sequence frame on screen at this output frame's time.
                const qint64 frame = qMin(to - 1, from + qint64(std::floor(index / renderRate * tempo * sequenceRate + 1e-6)));
                FrameLayers layers = compositor.layers(scene, frame, std::max(rx, ry));
                if (alpha)
                    layers.transparent = true;
                const QColor clear = alpha ? QColor(Qt::transparent) : QColor(Qt::black);
                if (!gpu || !gpu->render(layers, rendered, viewport, &rgba, deep, clear, keepWaiting)) {
                    if (gpu && !keepWaiting()) // the GPU wait ended in a cancel
                        return abort(tr("Export canceled."));
                    gpu.reset();
                    QImage canvas(rendered, deep ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
                    canvas.fill(clear);
                    {
                        QPainter painter(&canvas);
                        painter.drawImage(viewport, Compositor::flatten(layers, viewport.size().toSize().expandedTo(QSize(1, 1))));
                    }
                    rgba.resize(qsizetype(rendered.width()) * rendered.height() * bytesPerPixel);
                    for (int y = 0; y < rendered.height(); ++y)
                        std::memcpy(rgba.data() + qsizetype(y) * rendered.width() * bytesPerPixel, canvas.constScanLine(y),
                                    size_t(rendered.width()) * bytesPerPixel);
                } else if (alpha) {
                    if (deep)
                        unpremultiply<quint16>(rgba, 65535);
                    else
                        unpremultiply<uchar>(rgba, 255);
                }
                // Crop masks, then the Effects section's overlays.
                const bool overlays = settings.effects && (!overlayImage.isNull() || !overlayName.isEmpty() || settings.timecodeOverlay);
                if (masked || overlays) {
                    QImage view(reinterpret_cast<uchar *>(rgba.data()), rendered.width(), rendered.height(),
                                rendered.width() * bytesPerPixel, deep ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
                    QPainter painter(&view);
                    if (masked) {
                        painter.setCompositionMode(QPainter::CompositionMode_Source);
                        QPainterPath outside;
                        outside.addRect(QRectF(QPointF(0, 0), QSizeF(rendered)));
                        QPainterPath inside;
                        inside.addRect(visible);
                        painter.fillPath(outside.subtracted(inside), clear);
                        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
                    }
                    if (overlays) {
                        painter.setRenderHint(QPainter::Antialiasing);
                        painter.setRenderHint(QPainter::SmoothPixmapTransform);
                        const QSizeF frameSize(rendered);
                        if (!overlayImage.isNull()) {
                            const double w = frameSize.width() * qBound(1.0, settings.imageSize, 100.0) / 100;
                            const QSizeF size(w, w * overlayImage.height() / qMax(1, overlayImage.width()));
                            const QPointF offset(settings.imageOffsetX * supersample, settings.imageOffsetY * supersample);
                            painter.setOpacity(qBound(0.0, settings.imageOpacity / 100, 1.0));
                            painter.drawImage(QRectF(placeIn(settings.imagePosition, size, frameSize, offset), size), overlayImage);
                            painter.setOpacity(1);
                        }
                        drawLabel(painter, overlayName, settings.namePosition, settings.nameSize, settings.nameOpacity, frameSize);
                        if (settings.timecodeOverlay) {
                            const qint64 outputIndex = index / (interlaced ? 2 : 1);
                            const QString tc = settings.timecodeSource == "output" ? formatTimecode(startFrame + outputIndex, outputRate)
                                                                                   : state.timecode(frame);
                            drawLabel(painter, tc, settings.timecodePosition, settings.timecodeSize, settings.timecodeOpacity, frameSize);
                        }
                    }
                }
                if (ffmpeg.state() != QProcess::Running)
                    return stopped();
                ffmpeg.write(rgba.constData(), qint64(rendered.width()) * rendered.height() * bytesPerPixel);
                // Up to 64 MB of frames queue up while ffmpeg encodes.
                const Fed fed = feed(64 * 1024 * 1024);
                if (fed == Fed::Canceled)
                    return abort(tr("Export canceled."));
                if (fed == Fed::Stopped)
                    return stopped();
            }
            const Fed fed = feed(0);
            if (fed == Fed::Canceled)
                return abort(tr("Export canceled."));
            if (fed == Fed::Stopped && ffmpeg.bytesToWrite() > 0)
                return stopped();
            ffmpeg.closeWriteChannel();
        } else {
            ffmpeg.closeWriteChannel();
            reported = 0.5;
            progress(reported);
        }
        // ffmpeg finishes the file (a second pass, the moov atom); a cancel
        // still stops it.
        reported = p1;
        while (!ffmpeg.waitForFinished(100)) {
            if (ffmpeg.state() == QProcess::NotRunning)
                break;
            readMessages();
            if (!keepWaiting())
                return abort(tr("Export canceled."));
        }
        if (ffmpeg.exitStatus() != QProcess::NormalExit || ffmpeg.exitCode() != 0) {
            const QString log = lastMessages();
            cleanup();
            return fail(tr("ffmpeg failed: %1").arg(log.isEmpty() ? tr("exit code %1").arg(ffmpeg.exitCode()) : log));
        }
    }
    // The GPU may have given way to the CPU along the way.
    if (rendererName && !audioOnly)
        *rendererName = gpu ? QStringLiteral("GPU") : QStringLiteral("CPU");

    if (imageSequence) {
        QDir(folder).removeRecursively();
        if (!QDir().rename(partialFolder, folder)) {
            cleanup();
            return fail(tr("Couldn't move the frames into place at %1.").arg(folder));
        }
    } else if (card) {
        p2::Clip clip;
        clip.name = clipName;
        clip.userName = settings.title.isEmpty() ? target.completeBaseName() : settings.title;
        clip.frames = renderFrames / (interlaced ? 2 : 1);
        clip.fpsNum = fpsNum;
        clip.fpsDen = fpsDen;
        clip.interlaced = interlaced;
        clip.height = height;
        clip.startTimecode = formatTimecode(startFrame, outputRate);
        // A drop-frame start (";") stays drop-frame on NTSC rates.
        if (fpsDen == 1001 && settings.startTimecode.contains(';'))
            clip.startTimecode = clip.startTimecode.left(8) + ';' + clip.startTimecode.mid(9);
        clip.bitsPerSample = audioCodecOf(*preset, settings) == "pcm_s16le" ? 16 : 24;
        clip.created = QDateTime::currentDateTime().toOffsetFromUtc(QDateTime::currentDateTime().offsetFromUtc());
        QString cardError;
        QDir(folder).removeRecursively();
        if (!p2::finish(partialFolder, clip, cardChannels, &cardError) || !QDir().rename(partialFolder, folder)) {
            cleanup();
            return fail(cardError.isEmpty() ? tr("Couldn't move the P2 card into place at %1.").arg(folder) : cardError);
        }
    } else if (separate) {
        QFile::remove(videoFile);
        QFile::remove(audioFile);
        if (!QFile::rename(videoPart, videoFile) || !QFile::rename(audioPart, audioFile)) {
            cleanup();
            return fail(tr("Couldn't move the streams into place beside %1.").arg(path));
        }
    } else {
        if (settings.vr && !audioOnly && (muxer == "mp4" || muxer == "mov")) {
            QString vrError;
            if (!injectSpherical(partial, settings, QSize(width, height), &vrError))
                qWarning("Couldn't mark the export as 360° video: %s", qPrintable(vrError));
        }
        QFile::remove(path);
        if (!QFile::rename(partial, path)) {
            cleanup();
            return fail(tr("Couldn't move the export into place at %1.").arg(path));
        }
    }

    // Sidecars beside the output.
    if (settings.captions == "sidecar" && !cues.isEmpty()) {
        const double fps = settings.captionFps > 0 ? settings.captionFps : exportFps;
        QSaveFile file(target.dir().filePath(target.completeBaseName() + "." + captionexport::extension(settings.captionFormat)));
        if (file.open(QIODevice::WriteOnly)) {
            file.write(captionexport::write(settings.captionFormat, cues, fps, state.dropFrame, title));
            file.commit();
        }
    }
    if (settings.metadata == "sidecar" || settings.metadata == "both") {
        // An XMP packet with Dublin Core fields and the markers.
        QSaveFile file(target.dir().filePath(target.completeBaseName() + ".xmp"));
        if (file.open(QIODevice::WriteOnly)) {
            QXmlStreamWriter xml(&file);
            xml.setAutoFormatting(true);
            xml.writeStartDocument();
            xml.writeNamespace("adobe:ns:meta/", "x");
            xml.writeNamespace("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "rdf");
            xml.writeNamespace("http://purl.org/dc/elements/1.1/", "dc");
            xml.writeNamespace("http://ns.adobe.com/xap/1.0/", "xmp");
            xml.writeNamespace("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "xmpDM");
            xml.writeStartElement("adobe:ns:meta/", "xmpmeta");
            xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "RDF");
            xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "Description");
            xml.writeAttribute("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "about", "");
            xml.writeTextElement("http://ns.adobe.com/xap/1.0/", "CreatorTool", "A1Edit");
            auto alt = [&](const QString &name, const QString &value) {
                if (value.isEmpty())
                    return;
                xml.writeStartElement("http://purl.org/dc/elements/1.1/", name);
                xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", name == "creator" ? "Seq" : "Alt");
                xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "li");
                if (name != "creator")
                    xml.writeAttribute("xml:lang", "x-default");
                xml.writeCharacters(value);
                xml.writeEndElement();
                xml.writeEndElement();
                xml.writeEndElement();
            };
            alt("title", title);
            alt("creator", settings.author);
            alt("rights", settings.copyright);
            alt("description", settings.description);
            if (!settings.startTimecode.isEmpty()) {
                xml.writeStartElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "startTimecode");
                xml.writeAttribute("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "timeValue",
                                   formatTimecode(parseTimecode(settings.startTimecode, outputRate), outputRate));
                xml.writeEndElement();
            }
            if (settings.markers) {
                // Premiere's own layout: one Tracks entry holding the markers in frames.
                xml.writeStartElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "Tracks");
                xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "Bag");
                xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "li");
                xml.writeAttribute("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "parseType", "Resource");
                xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "trackName", "Comment");
                xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "frameRate", QString("f%1s%2").arg(fpsNum).arg(fpsDen));
                xml.writeStartElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "markers");
                xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "Seq");
                for (const Marker &m : state.markers) {
                    if (m.frame < from || m.frame >= to)
                        continue;
                    xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "li");
                    xml.writeAttribute("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "parseType", "Resource");
                    xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "startTime",
                                         QString::number(std::llround(relative(m.frame) * outputRate)));
                    if (m.duration > 0)
                        xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "duration",
                                             QString::number(std::llround(m.duration / sequenceRate / tempo * outputRate)));
                    xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "name", m.name);
                    if (!m.comment.isEmpty())
                        xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "comment", m.comment);
                    if (!m.type.isEmpty())
                        xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "type", m.type);
                    xml.writeEndElement();
                }
                xml.writeEndElement();
                xml.writeEndElement();
                xml.writeEndElement();
                xml.writeEndElement();
                xml.writeEndElement();
            }
            xml.writeEndDocument();
            file.commit();
        }
    }
    progress(1.0);
    return true;
}

void Exporter::start(const QString &path, const QString &presetId, bool useInOut, const QVariantMap &settingsMap)
{
    if (m_running)
        return;
    Job job;
    job.scene = m_scene;
    const TimelineState state = m_scene.find(m_scene.root) ? *m_scene.find(m_scene.root) : TimelineState::makeDefault();
    range(state, useInOut, settingsMap, &job.from, &job.to);
    job.path = path;
    job.presetId = presetId;
    job.name = QFileInfo(path).fileName();
    job.settings = Settings::fromMap(settingsMap);
    job.options = m_options;
    job.preferGpu = m_preferGpu;
    // A direct export runs ahead of anything queued.
    m_queue.prepend(job);
    emit queueChanged();
    runJob(0);
}

void Exporter::runJob(int index)
{
    if (index < 0 || index >= m_queue.size() || m_running)
        return;
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
    Job &job = m_queue[index];
    job.status = "running";
    m_current = index;
    m_cancel = false;
    m_running = true;
    m_progress = 0;
    m_status = tr("Rendering");
    emit runningChanged();
    emit progressChanged();
    emit queueChanged();

    QPointer<Exporter> self(this);
    const Job copy = job;
    m_thread = QThread::create([self, copy, this] {
        QString error;
        double last = -1;
        QString renderer;
        const bool ok = run(copy.scene, copy.from, copy.to, copy.path, copy.presetId, [&](double value) {
            if (value - last >= 0.002 || value >= 1.0) {
                last = value;
                QMetaObject::invokeMethod(self, [self, value] {
                    if (!self)
                        return;
                    self->m_progress = value;
                    emit self->progressChanged();
                }, Qt::QueuedConnection);
            }
            // Preferences > Playback > Pause Media Encoder queue during
            // playback: queued exports wait here while the monitors play.
            while (m_queuePaused.load() && m_queueRunning && !m_cancel.load())
                QThread::msleep(50);
            return !m_cancel.load();
        }, &error, copy.preferGpu, copy.options, &renderer, copy.settings);
        // What it measures now it's written (integrated, range, true peak).
        const QString loudness = ok && !m_cancel.load() ? loudnessReport(copy.path) : QString();
        QMetaObject::invokeMethod(self, [self, ok, copy, error, renderer, loudness] {
            if (!self)
                return;
            self->m_running = false;
            self->m_status = ok ? tr("Done") : error;
            if (self->m_current >= 0 && self->m_current < self->m_queue.size()) {
                self->m_queue[self->m_current].status = ok ? "done" : "failed";
                self->m_queue[self->m_current].message = ok ? tr("Exported with the %1 renderer").arg(renderer)
                                                                    + (loudness.isEmpty() ? QString() : QStringLiteral(" · ") + loudness)
                                                            : error;
            }
            const bool canceled = self->m_cancel.load();
            self->m_current = -1;
            emit self->runningChanged();
            emit self->progressChanged();
            emit self->queueChanged();
            QString done = tr("Exported %1 (%2 render)").arg(QFileInfo(copy.path).fileName(), renderer);
            if (copy.settings.ftp)
                done += tr(", uploaded to %1").arg(copy.settings.ftpServer.trimmed());
            if (!loudness.isEmpty())
                done += QStringLiteral(" · ") + loudness;
            emit self->finished(ok, copy.path, ok ? done : error);
            if (ok && copy.settings.importIntoProject)
                emit self->importRequested(copy.path);
            // The queue carries on with the next waiting export.
            if (self->m_queueRunning && !canceled) {
                for (int i = 0; i < self->m_queue.size(); ++i)
                    if (self->m_queue[i].status == "waiting") {
                        self->runJob(i);
                        return;
                    }
            }
            self->m_queueRunning = false;
        }, Qt::QueuedConnection);
    });
    m_thread->start();
}

QVariantList Exporter::queue() const
{
    QVariantList list;
    for (const Job &job : m_queue) {
        const Preset preset = presetById(job.presetId);
        list.append(QVariantMap{{"name", job.name}, {"path", job.path}, {"preset", preset.label}, {"presetId", job.presetId},
                                {"status", job.status}, {"message", job.message},
                                {"frames", double(job.to - job.from)}});
    }
    return list;
}

void Exporter::enqueue(const QString &path, const QString &presetId, bool useInOut, const QVariantMap &settings, const QString &name)
{
    Job job;
    job.scene = m_scene;
    const TimelineState state = m_scene.find(m_scene.root) ? *m_scene.find(m_scene.root) : TimelineState::makeDefault();
    range(state, useInOut, settings, &job.from, &job.to);
    job.path = path;
    job.presetId = presetId;
    job.name = name.isEmpty() ? QFileInfo(path).fileName() : name;
    job.settings = Settings::fromMap(settings);
    job.options = m_options;
    job.preferGpu = m_preferGpu;
    m_queue.append(job);
    emit queueChanged();
}

void Exporter::enqueueScene(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                            const QVariantMap &settings, const QString &name)
{
    Job job;
    job.scene = scene;
    job.from = from;
    job.to = to;
    job.path = path;
    job.presetId = presetId;
    job.name = name.isEmpty() ? QFileInfo(path).fileName() : name;
    job.settings = Settings::fromMap(settings);
    job.options = m_options;
    job.preferGpu = m_preferGpu;
    m_queue.append(job);
    emit queueChanged();
}

void Exporter::startQueue()
{
    m_queueRunning = true;
    if (m_running)
        return;
    for (int i = 0; i < m_queue.size(); ++i)
        if (m_queue[i].status == "waiting") {
            runJob(i);
            return;
        }
    m_queueRunning = false;
}

void Exporter::removeFromQueue(int index)
{
    if (index < 0 || index >= m_queue.size() || index == m_current)
        return;
    m_queue.removeAt(index);
    if (m_current > index)
        --m_current;
    emit queueChanged();
}

void Exporter::clearFinished()
{
    for (int i = int(m_queue.size()) - 1; i >= 0; --i)
        if (i != m_current && (m_queue[i].status == "done" || m_queue[i].status == "failed"))
            removeFromQueue(i);
}

// ---- Presets -----------------------------------------------------------------------

QString Exporter::presetFolder()
{
    return apppaths::writable(QStandardPaths::AppDataLocation) + "/Export Presets";
}

namespace {
QString presetFileName(const QString &name)
{
    QString safe = name;
    safe.replace(QRegularExpression("[/\\\\:*?\"<>|]"), "_");
    return Exporter::presetFolder() + "/" + safe + ".json";
}
}

QVariantList Exporter::userPresets() const
{
    QVariantList list;
    const QDir dir(presetFolder());
    for (const QString &file : dir.entryList({"*.json"}, QDir::Files, QDir::Name)) {
        QFile f(dir.filePath(file));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QJsonObject json = QJsonDocument::fromJson(f.readAll()).object();
        if (json.value("format").toString().isEmpty())
            continue;
        list.append(QVariantMap{{"name", json.value("name").toString(QFileInfo(file).completeBaseName())},
                                {"presetId", json.value("format").toString()},
                                {"settings", json.value("settings").toObject().toVariantMap()}});
    }
    return list;
}

bool Exporter::savePreset(const QString &name, const QString &presetId, const QVariantMap &settings)
{
    if (name.trimmed().isEmpty() || presetId.isEmpty())
        return false;
    QDir().mkpath(presetFolder());
    QVariantMap clean = Settings::fromMap(settings).toMap();
    // Destinations aren't part of a preset (and the password never is).
    for (auto it = clean.begin(); it != clean.end();)
        it = it.key().startsWith("ftp") ? clean.erase(it) : std::next(it);
    const QJsonObject json{{"name", name.trimmed()}, {"format", presetId}, {"settings", QJsonObject::fromVariantMap(clean)},
                           {"application", "A1Edit"}};
    QSaveFile file(presetFileName(name.trimmed()));
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(json).toJson()) < 0 || !file.commit())
        return false;
    emit userPresetsChanged();
    return true;
}

bool Exporter::deletePreset(const QString &name)
{
    if (!QFile::remove(presetFileName(name)))
        return false;
    emit userPresetsChanged();
    return true;
}

QString Exporter::importPreset(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    const QString format = json.value("format").toString();
    if (format.isEmpty() || presetById(format).id.isEmpty())
        return {};
    const QString name = json.value("name").toString(QFileInfo(path).completeBaseName());
    return savePreset(name, format, json.value("settings").toObject().toVariantMap()) ? name : QString();
}

bool Exporter::exportPreset(const QString &name, const QString &path) const
{
    const QString source = presetFileName(name);
    if (!QFile::exists(source))
        return false;
    QFile::remove(path);
    return QFile::copy(source, path);
}

void Exporter::renderPreview(qint64 frame, const QVariantMap &map)
{
    const SequenceSet scene = m_scene;
    const TimelineState *state = scene.find(scene.root);
    if (!state || state->duration() <= 0)
        return;
    frame = qBound<qint64>(0, frame, state->duration() - 1);
    // Only what shapes the picture; a preview needs no sound or sidecars.
    Settings s = Settings::fromMap(map);
    s.captions = "keep";
    s.metadata = "none";
    s.loudness = false;
    s.tuneSeconds = 0;
    s.maxQuality = false;
    s.fieldOrder = "progressive";
    s.fpsNum = 0;
    const int w = s.width > 0 ? s.width : state->width, h = s.height > 0 ? s.height : state->height;
    if (w > 960) {
        s.width = 960;
        s.height = qMax(2, int(std::lround(h * 960.0 / w)) / 2 * 2);
        s.imageOffsetX = s.imageOffsetX * 960 / w;
        s.imageOffsetY = s.imageOffsetY * 960 / w;
    }
    const int serial = ++m_previewSerial;
    const RenderOptions options = m_options;
    QPointer<Exporter> self(this);
    QThreadPool::globalInstance()->start([self, scene, frame, s, serial, options] {
        const QString folder = QDir::tempPath() + "/a1edit-preview";
        QDir().mkpath(folder);
        const QString name = QString("preview-%1").arg(serial);
        QDir(folder + QString("/preview-%1").arg(serial - 4)).removeRecursively();
        QString error;
        if (!run(scene, frame, frame + 1, folder + "/" + name + ".png", "png", [](double) { return true; }, &error, false, options,
                 nullptr, s))
            return;
        const QString file = folder + "/" + name + "/" + name + "_00001.png";
        QMetaObject::invokeMethod(self, [self, file, serial] {
            if (self && serial == self->m_previewSerial)
                emit self->previewReady(QUrl::fromLocalFile(file).toString());
        }, Qt::QueuedConnection);
    });
}

bool Exporter::exportFrame(qint64 frame, const QString &path, const QString &presetId)
{
    const TimelineState *state = m_scene.find(m_scene.root);
    const Preset preset = presetById(presetId);
    if (!state || state->duration() <= 0 || preset.kind != "image")
        return false;
    frame = qBound<qint64>(0, frame, state->duration() - 1);
    // A one-frame image sequence, then its only file moves into place.
    QTemporaryDir folder;
    QString error;
    Settings s;
    s.quality = "best";
    s.captions = "keep";
    s.metadata = "none";
    if (!folder.isValid()
        || !run(m_scene, frame, frame + 1, folder.filePath("frame." + preset.extension), presetId, [](double) { return true; }, &error,
                false, m_options, nullptr, s)) {
        m_status = error;
        emit progressChanged();
        return false;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile::remove(path);
    return QFile::copy(folder.filePath("frame/frame_00001." + preset.extension), path);
}
