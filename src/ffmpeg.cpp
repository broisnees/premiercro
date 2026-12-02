#include "ffmpeg.h"

#include <QFileInfo>
#include <QHash>
#include <QMutex>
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
    av_log_set_level(qEnvironmentVariableIsSet("PREMIERCRO_FFMPEG_DEBUG") ? AV_LOG_INFO : AV_LOG_FATAL);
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
    const QString forced = qEnvironmentVariable("PREMIERCRO_HWACCEL");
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
