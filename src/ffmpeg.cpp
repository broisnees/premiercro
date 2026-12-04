#include "ffmpeg.h"

#include <QFileInfo>
#include <QImageIOHandler>
#include <QImageReader>
#include <QHash>
#include <QMutex>
#include <QProcess>
#include <atomic>
#include <cmath>

namespace ff {

QString errorString(int code)
{
    char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, buffer, sizeof buffer);
    return QString::fromUtf8(buffer);
}

void quietLogs()
{
    av_log_set_level(qEnvironmentVariableIsSet("A1EDIT_FFMPEG_DEBUG") ? AV_LOG_INFO : AV_LOG_FATAL);
}

int displayRotation(const AVStream *stream)
{
    const AVCodecParameters *par = stream->codecpar;
    const AVPacketSideData *data = av_packet_side_data_get(par->coded_side_data, par->nb_coded_side_data,
                                                           AV_PKT_DATA_DISPLAYMATRIX);
    if (!data || data->size < 9 * int(sizeof(int32_t)))
        return 0;
    const double angle = -av_display_rotation_get(reinterpret_cast<const int32_t *>(data->data));
    if (std::isnan(angle))
        return 0;
    int degrees = int(std::lround(angle / 90.0)) * 90 % 360;
    if (degrees < 0)
        degrees += 360;
    return degrees;
}

int exifRotation(const QString &path)
{
    QImageReader reader(path);
    switch (int(reader.transformation())) {
    case QImageIOHandler::TransformationRotate180:
        return 180;
    case QImageIOHandler::TransformationRotate90:
    case QImageIOHandler::TransformationMirrorAndRotate90:
        return 90;
    case QImageIOHandler::TransformationRotate270:
    case QImageIOHandler::TransformationFlipAndRotate90:
        return 270;
    default:
        return 0;
    }
}

AVBufferRef *sharedHardwareDevice(AVHWDeviceType type)
{
    static QMutex mutex;
    static QHash<int, AVBufferRef *> devices;
    static QHash<int, bool> failed;

    QMutexLocker lock(&mutex);
    if (failed.value(type))
        return nullptr;
    AVBufferRef *device = devices.value(type);
    if (!device) {
        if (av_hwdevice_ctx_create(&device, type, nullptr, nullptr, 0) < 0 || !device) {
            failed.insert(type, true);
            return nullptr;
        }
        devices.insert(type, device);
    }
    return av_buffer_ref(device);
}

QList<AVHWDeviceType> preferredHardware()
{
    const QString forced = qEnvironmentVariable("A1EDIT_HWACCEL");
    if (forced == "off")
        return {};
    if (!forced.isEmpty()) {
        const AVHWDeviceType type = av_hwdevice_find_type_by_name(forced.toUtf8().constData());
        return type == AV_HWDEVICE_TYPE_NONE ? QList<AVHWDeviceType>{} : QList<AVHWDeviceType>{type};
    }
#if defined(Q_OS_MACOS)
    return {AV_HWDEVICE_TYPE_VIDEOTOOLBOX};
#elif defined(Q_OS_WIN)
    return {AV_HWDEVICE_TYPE_D3D11VA, AV_HWDEVICE_TYPE_CUDA, AV_HWDEVICE_TYPE_DXVA2};
#else
    if (QFileInfo::exists("/proc/driver/nvidia/version"))
        return {AV_HWDEVICE_TYPE_CUDA};
    return {AV_HWDEVICE_TYPE_VAAPI};
#endif
}

}

namespace ff {

namespace {
std::atomic<bool> g_proresHardware{true};
}

void setProresHardware(bool on) { g_proresHardware = on; }

bool cliHasEncoder(const QString &encoder)
{
    static QMutex mutex;
    static QString list;
    static bool read = false;
    QMutexLocker lock(&mutex);
    if (!read) {
        read = true;
        QProcess process;
        process.start("ffmpeg", {"-hide_banner", "-encoders"});
        if (process.waitForFinished(5000))
            list = QString::fromLocal8Bit(process.readAllStandardOutput());
    }
    return list.contains(" " + encoder + " ");
}

// Listed isn't enough for VideoToolbox's ProRes encoder: Macs without a
// ProRes engine (Intel Macs before the T2, virtual machines) list it but
// can't open it. Encode one frame once to find out.
static bool proresHardwareWorks()
{
    static const bool works = [] {
        if (!cliHasEncoder("prores_videotoolbox"))
            return false;
        QProcess process;
        process.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i", "color=c=black:s=256x144:d=0.1",
                                 "-frames:v", "1", "-c:v", "prores_videotoolbox", "-profile:v", "proxy", "-pix_fmt", "p210le",
                                 "-f", "null", "-"});
        return process.waitForFinished(10'000) && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    }();
    return works;
}

bool proresHardwareActive() { return g_proresHardware && proresHardwareWorks(); }

QStringList proresArguments(const QString &profile, const QString &pixelFormat, bool allowHardware)
{
    static const QHash<QString, QString> numbers{{"proxy", "0"}, {"lt", "1"}, {"standard", "2"}, {"hq", "3"}, {"4444", "4"}, {"4444xq", "5"}};
    if (allowHardware && proresHardwareActive()) {
        static const QHash<QString, QString> names{{"proxy", "proxy"}, {"lt", "lt"}, {"standard", "standard"}, {"hq", "hq"}, {"4444", "4444"}, {"4444xq", "xq"}};
        const bool full = profile.startsWith("4444");
        return {"-c:v", "prores_videotoolbox", "-profile:v", names.value(profile, "hq"), "-pix_fmt", full ? "ayuv64le" : "p210le"};
    }
    return {"-c:v", "prores_ks", "-profile:v", numbers.value(profile, "3"), "-vendor", "apl0", "-pix_fmt", pixelFormat};
}

}
