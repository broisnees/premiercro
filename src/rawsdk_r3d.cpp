// RED R3D through RED's R3D SDK. Built when qmake is given R3DSDK_DIR (the
// SDK folder, with Include/ and Lib/); the SDK's static part links in and
// loads its decoder library (REDR3D-x64.so) with dlopen from the folder
// Preferences names, or the SDK's usual places, when it's first needed.
#ifdef PREMIERCRO_R3D

#include "rawsdk.h"

#include "R3DSDK.h"

#include <QCoreApplication>
#include <QDir>
#include <QMutex>

#include <cstdlib>
#include <mutex>

namespace rawsdk {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("rawsdk", text); }

QMutex &sdkLock()
{
    static QMutex mutex;
    return mutex;
}
bool g_initialized = false;
QString g_loadedFrom;

class R3dClip : public Clip {
public:
    explicit R3dClip(const QString &path) : m_clip(path.toUtf8().constData()) {}
    bool open(QString *error)
    {
        if (m_clip.Status() != R3DSDK::LSClipLoaded) {
            *error = tr("The R3D SDK couldn't open the clip.");
            return false;
        }
        m_info.width = int(m_clip.Width());
        m_info.height = int(m_clip.Height());
        m_info.fps = m_clip.VideoAudioFramerate();
        m_info.frames = qint64(m_clip.VideoFrameCount());
        return m_info.width > 0 && m_info.height > 0;
    }
    ClipInfo info() const override { return m_info; }
    QImage frame(qint64 index, QSize maxSize) override
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        if (index < 0 || index >= m_info.frames)
            return {};
        const int scale = scaleFor(QSize(m_info.width, m_info.height), maxSize);
        const int width = m_info.width / scale, height = m_info.height / scale;
        R3DSDK::VideoDecodeJob job;
        job.Mode = scale == 8 ? R3DSDK::DECODE_EIGHT_RES_GOOD : scale == 4 ? R3DSDK::DECODE_QUARTER_RES_GOOD
                 : scale == 2 ? R3DSDK::DECODE_HALF_RES_GOOD : R3DSDK::DECODE_FULL_RES_PREMIUM;
        job.PixelType = R3DSDK::PixelType_16Bit_RGB_Interleaved;
        job.BytesPerRow = size_t(width) * 3 * 2;
        job.OutputBufferSize = job.BytesPerRow * size_t(height);
        // The SDK wants its output 16-byte aligned.
        void *buffer = std::aligned_alloc(16, (job.OutputBufferSize + 15) / 16 * 16);
        if (!buffer)
            return {};
        job.OutputBuffer = buffer;
        QImage out;
        if (m_clip.DecodeVideoFrame(size_t(index), job) == R3DSDK::DSDecodeOK) {
            out = QImage(width, height, QImage::Format_RGBX8888);
            for (int y = 0; y < height; ++y) {
                const uint16_t *row = reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(buffer) + size_t(y) * job.BytesPerRow);
                uchar *line = out.scanLine(y);
                for (int x = 0; x < width; ++x) {
                    line[x * 4] = uchar(row[x * 3] >> 8);
                    line[x * 4 + 1] = uchar(row[x * 3 + 1] >> 8);
                    line[x * 4 + 2] = uchar(row[x * 3 + 2] >> 8);
                    line[x * 4 + 3] = 255;
                }
            }
        }
        std::free(buffer);
        return out;
    }

private:
    R3DSDK::Clip m_clip;
    ClipInfo m_info;
    std::mutex m_mutex;
};

} // namespace

bool r3dLoad(const QString &folder, QString *error)
{
    QMutexLocker locker(&sdkLock());
    if (g_initialized && g_loadedFrom == folder)
        return true;
    if (g_initialized) {
        R3DSDK::FinalizeSdk();
        g_initialized = false;
    }
    QStringList places;
    if (!folder.isEmpty())
        places << folder;
    places << "/opt/R3DSDK/Redistributable/linux" << "/usr/local/lib/R3DSDK" << QCoreApplication::applicationDirPath() + "/R3DSDK"
           << QCoreApplication::applicationDirPath();
    for (const QString &place : places) {
        if (!QDir(place).exists())
            continue;
        if (R3DSDK::InitializeSdk(QDir(place).absolutePath().toUtf8().constData(), 0) == R3DSDK::ISInitializeOK) {
            g_initialized = true;
            g_loadedFrom = folder;
            return true;
        }
    }
    if (error)
        *error = tr("The R3D SDK's decoder library (REDR3D-x64.so) wasn't found: name its Redistributable folder in Preferences > Media.");
    return false;
}

std::unique_ptr<Clip> r3dOpen(const QString &path, QString *error)
{
    auto clip = std::make_unique<R3dClip>(path);
    if (!clip->open(error))
        return nullptr;
    return clip;
}

} // namespace rawsdk

#endif
