// Blackmagic RAW through Blackmagic's SDK. Built when qmake is given
// BRAW_SDK_DIR (the SDK's Linux folder, with Include/); the SDK's dispatch
// (BlackmagicRawAPIDispatch.cpp, compiled in with it) dlopens
// libBlackmagicRawAPI.so from the folder Preferences names, or the SDK's
// usual places.
#ifdef PREMIERCRO_BRAW

#include "rawsdk.h"

#include "BlackmagicRawAPI.h"

#include <QCoreApplication>
#include <QDir>
#include <QMutex>

#include <condition_variable>
#include <cstring>
#include <mutex>

namespace rawsdk {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("rawsdk", text); }

struct Request {
    BlackmagicRawResolutionScale scale = blackmagicRawResolutionScaleFull;
    QImage image;
    HRESULT result = S_OK;
};

// The SDK answers on its own threads; each answer finds its request in the
// job's user data. FlushJobs waits for them all, so a request lives on the
// caller's stack.
class Callback : public IBlackmagicRawCallback {
public:
    void ReadComplete(IBlackmagicRawJob *readJob, HRESULT result, IBlackmagicRawFrame *frame) override
    {
        void *data = nullptr;
        readJob->GetUserData(&data);
        Request *request = static_cast<Request *>(data);
        IBlackmagicRawJob *decode = nullptr;
        if (result == S_OK)
            result = frame->SetResourceFormat(blackmagicRawResourceFormatRGBAU8);
        if (result == S_OK)
            result = frame->SetResolutionScale(request->scale);
        if (result == S_OK)
            result = frame->CreateJobDecodeAndProcessFrame(nullptr, nullptr, &decode);
        if (result == S_OK)
            result = decode->SetUserData(data);
        if (result == S_OK)
            result = decode->Submit();
        if (result != S_OK) {
            request->result = result;
            if (decode)
                decode->Release();
        }
        readJob->Release();
    }
    void ProcessComplete(IBlackmagicRawJob *job, HRESULT result, IBlackmagicRawProcessedImage *image) override
    {
        void *data = nullptr;
        job->GetUserData(&data);
        Request *request = static_cast<Request *>(data);
        uint32_t width = 0, height = 0;
        void *pixels = nullptr;
        if (result == S_OK)
            result = image->GetWidth(&width);
        if (result == S_OK)
            result = image->GetHeight(&height);
        if (result == S_OK)
            result = image->GetResource(&pixels);
        if (result == S_OK && pixels && width && height) {
            QImage out(int(width), int(height), QImage::Format_RGBA8888);
            for (uint32_t y = 0; y < height; ++y)
                std::memcpy(out.scanLine(int(y)), static_cast<const uint8_t *>(pixels) + size_t(y) * width * 4, size_t(width) * 4);
            request->image = out;
        }
        request->result = result;
        job->Release();
    }
    void DecodeComplete(IBlackmagicRawJob *, HRESULT) override {}
    void TrimProgress(IBlackmagicRawJob *, float) override {}
    void TrimComplete(IBlackmagicRawJob *, HRESULT) override {}
    void SidecarMetadataParseWarning(IBlackmagicRawClip *, const char *, uint32_t, const char *) override {}
    void SidecarMetadataParseError(IBlackmagicRawClip *, const char *, uint32_t, const char *) override {}
    void PreparePipelineComplete(void *, HRESULT) override {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, LPVOID *) override { return E_NOTIMPL; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 0; }
    ULONG STDMETHODCALLTYPE Release() override { return 0; }
};

QMutex &factoryLock()
{
    static QMutex mutex;
    return mutex;
}
IBlackmagicRawFactory *g_factory = nullptr;
QString g_loadedFrom;

class BrawClip : public Clip {
public:
    ~BrawClip() override
    {
        if (m_clip)
            m_clip->Release();
        if (m_codec)
            m_codec->Release();
    }
    bool open(IBlackmagicRawFactory *factory, const QString &path, QString *error)
    {
        if (factory->CreateCodec(&m_codec) != S_OK || !m_codec) {
            *error = tr("The Blackmagic RAW SDK couldn't start a decoder.");
            return false;
        }
        if (m_codec->OpenClip(path.toUtf8().constData(), &m_clip) != S_OK || !m_clip) {
            *error = tr("The Blackmagic RAW SDK couldn't open %1.").arg(QDir::toNativeSeparators(path));
            return false;
        }
        m_codec->SetCallback(&m_callback);
        uint32_t width = 0, height = 0;
        float fps = 0;
        uint64_t frames = 0;
        m_clip->GetWidth(&width);
        m_clip->GetHeight(&height);
        m_clip->GetFrameRate(&fps);
        m_clip->GetFrameCount(&frames);
        m_info.width = int(width);
        m_info.height = int(height);
        m_info.fps = fps;
        m_info.frames = qint64(frames);
        const char *camera = nullptr;
        if (m_clip->GetCameraType(&camera) == S_OK && camera)
            m_info.camera = QString::fromUtf8(camera);
        return width > 0 && height > 0;
    }
    ClipInfo info() const override { return m_info; }
    QImage frame(qint64 index, QSize maxSize) override
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        if (index < 0 || index >= m_info.frames)
            return {};
        const int scale = scaleFor(QSize(m_info.width, m_info.height), maxSize);
        Request request;
        request.scale = scale == 8 ? blackmagicRawResolutionScaleEighth : scale == 4 ? blackmagicRawResolutionScaleQuarter
                      : scale == 2 ? blackmagicRawResolutionScaleHalf : blackmagicRawResolutionScaleFull;
        IBlackmagicRawJob *read = nullptr;
        if (m_clip->CreateJobReadFrame(uint64_t(index), &read) != S_OK || !read)
            return {};
        read->SetUserData(&request);
        if (read->Submit() != S_OK) {
            read->Release();
            return {};
        }
        m_codec->FlushJobs();
        return request.image;
    }

private:
    IBlackmagicRaw *m_codec = nullptr;
    IBlackmagicRawClip *m_clip = nullptr;
    Callback m_callback;
    ClipInfo m_info;
    std::mutex m_mutex;
};

} // namespace

bool brawLoad(const QString &folder, QString *error)
{
    QMutexLocker locker(&factoryLock());
    if (g_factory && g_loadedFrom == folder)
        return true;
    if (g_factory) {
        g_factory->Release();
        g_factory = nullptr;
    }
    // A named folder first, then where the SDK installs itself.
    QStringList places;
    if (!folder.isEmpty())
        places << folder;
    places << "/usr/lib/blackmagic/BlackmagicRAWSDK/Linux/Libraries" << "/opt/BlackmagicRAWSDK/Linux/Libraries"
           << QCoreApplication::applicationDirPath() + "/BlackmagicRAW";
    for (const QString &place : places) {
        if (!QFileInfo::exists(place + "/libBlackmagicRawAPI.so"))
            continue;
        g_factory = CreateBlackmagicRawFactoryInstanceFromPath(QDir(place).absolutePath().toUtf8().constData());
        if (g_factory)
            break;
    }
    if (!g_factory)
        g_factory = CreateBlackmagicRawFactoryInstance();
    if (!g_factory) {
        if (error)
            *error = tr("libBlackmagicRawAPI.so wasn't found: install the Blackmagic RAW SDK or name its Libraries folder in Preferences > Media.");
        return false;
    }
    g_loadedFrom = folder;
    return true;
}

std::unique_ptr<Clip> brawOpen(const QString &path, QString *error)
{
    IBlackmagicRawFactory *factory = nullptr;
    {
        QMutexLocker locker(&factoryLock());
        factory = g_factory;
    }
    if (!factory)
        return nullptr;
    auto clip = std::make_unique<BrawClip>();
    if (!clip->open(factory, path, error))
        return nullptr;
    return clip;
}

} // namespace rawsdk

#endif
