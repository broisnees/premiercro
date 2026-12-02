// The stand-in libBlackmagicRawAPI.so: reads FAKEBRAW text "clips" and
// answers jobs on a thread of its own, as the real one does.
#include "BlackmagicRawAPI.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

namespace {

// Reference counting for each stand-in object.
struct Ref {
    std::atomic<int> refs{1};
};
#define REFCOUNTED                                                                                   \
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, LPVOID *) override { return E_NOTIMPL; }        \
    ULONG STDMETHODCALLTYPE AddRef() override { return ULONG(++refs); }                              \
    ULONG STDMETHODCALLTYPE Release() override                                                       \
    {                                                                                                \
        const int left = --refs;                                                                     \
        if (left == 0)                                                                               \
            delete this;                                                                             \
        return ULONG(left);                                                                          \
    }

struct Codec;

struct Image final : IBlackmagicRawProcessedImage, Ref {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> pixels;
    HRESULT GetWidth(uint32_t *w) override { *w = width; return S_OK; }
    HRESULT GetHeight(uint32_t *h) override { *h = height; return S_OK; }
    HRESULT GetResource(void **r) override { *r = pixels.data(); return S_OK; }
    REFCOUNTED
};

struct Job final : IBlackmagicRawJob, Ref {
    Codec *codec = nullptr;
    void *user = nullptr;
    bool decode = false;
    uint64_t index = 0;
    uint32_t width = 0, height = 0, scale = 1;
    HRESULT Submit() override;
    HRESULT Abort() override { return S_OK; }
    HRESULT SetUserData(void *data) override { user = data; return S_OK; }
    HRESULT GetUserData(void **data) override { *data = user; return S_OK; }
    REFCOUNTED
};

struct Frame final : IBlackmagicRawFrame, Ref {
    Codec *codec = nullptr;
    uint64_t index = 0;
    uint32_t width = 0, height = 0, scale = 1;
    bool rgba = false;
    HRESULT SetResolutionScale(BlackmagicRawResolutionScale s) override
    {
        scale = s == blackmagicRawResolutionScaleHalf ? 2 : s == blackmagicRawResolutionScaleQuarter ? 4 : s == blackmagicRawResolutionScaleEighth ? 8 : 1;
        return S_OK;
    }
    HRESULT SetResourceFormat(BlackmagicRawResourceFormat f) override { rgba = f == blackmagicRawResourceFormatRGBAU8; return rgba ? S_OK : E_INVALIDARG; }
    HRESULT CreateJobDecodeAndProcessFrame(IBlackmagicRawClipProcessingAttributes *, IBlackmagicRawFrameProcessingAttributes *, IBlackmagicRawJob **job) override
    {
        Job *j = new Job;
        j->codec = codec;
        j->decode = true;
        j->index = index;
        j->width = width;
        j->height = height;
        j->scale = scale;
        *job = j;
        return S_OK;
    }
    REFCOUNTED
};

struct Clip final : IBlackmagicRawClip, Ref {
    Codec *codec = nullptr;
    uint32_t width = 0, height = 0;
    float fps = 0;
    uint64_t frames = 0;
    HRESULT GetWidth(uint32_t *w) override { *w = width; return S_OK; }
    HRESULT GetHeight(uint32_t *h) override { *h = height; return S_OK; }
    HRESULT GetFrameRate(float *f) override { *f = fps; return S_OK; }
    HRESULT GetFrameCount(uint64_t *n) override { *n = frames; return S_OK; }
    HRESULT GetCameraType(const char **type) override { *type = "Stand-in Camera"; return S_OK; }
    HRESULT CreateJobReadFrame(uint64_t index, IBlackmagicRawJob **job) override
    {
        if (index >= frames)
            return E_INVALIDARG;
        Job *j = new Job;
        j->codec = codec;
        j->index = index;
        j->width = width;
        j->height = height;
        *job = j;
        return S_OK;
    }
    REFCOUNTED
};

struct Codec final : IBlackmagicRaw, Ref {
    IBlackmagicRawCallback *callback = nullptr;
    std::mutex mutex;
    std::vector<std::thread> running;
    HRESULT OpenClip(const char *name, IBlackmagicRawClip **out) override
    {
        FILE *f = std::fopen(name, "r");
        if (!f)
            return E_FAIL;
        unsigned w = 0, h = 0, n = 0;
        float fps = 0;
        const int read = std::fscanf(f, "FAKEBRAW %u %u %f %u", &w, &h, &fps, &n);
        std::fclose(f);
        if (read != 4)
            return E_FAIL;
        Clip *c = new Clip;
        c->codec = this;
        c->width = w;
        c->height = h;
        c->fps = fps;
        c->frames = n;
        *out = c;
        return S_OK;
    }
    HRESULT SetCallback(IBlackmagicRawCallback *cb) override { callback = cb; return S_OK; }
    HRESULT FlushJobs() override
    {
        // Jobs may start more jobs (read, then decode) while we wait.
        for (;;) {
            std::vector<std::thread> waiting;
            {
                std::lock_guard<std::mutex> lock(mutex);
                waiting.swap(running);
            }
            if (waiting.empty())
                return S_OK;
            for (std::thread &t : waiting)
                t.join();
        }
    }
    REFCOUNTED
};

HRESULT Job::Submit()
{
    Codec *c = codec;
    std::lock_guard<std::mutex> lock(c->mutex);
    c->running.emplace_back([this, c] {
        if (!decode) {
            Frame *frame = new Frame;
            frame->codec = c;
            frame->index = index;
            frame->width = width;
            frame->height = height;
            c->callback->ReadComplete(this, S_OK, frame);
            frame->Release();
            return;
        }
        Image *image = new Image;
        image->width = width / scale;
        image->height = height / scale;
        image->pixels.resize(size_t(image->width) * image->height * 4);
        for (uint32_t y = 0; y < image->height; ++y)
            for (uint32_t x = 0; x < image->width; ++x) {
                uint8_t *p = &image->pixels[(size_t(y) * image->width + x) * 4];
                p[0] = uint8_t(index * 8 % 256);
                p[1] = uint8_t(x * 255 / std::max<uint32_t>(1, image->width - 1));
                p[2] = uint8_t(y * 255 / std::max<uint32_t>(1, image->height - 1));
                p[3] = 255;
            }
        c->callback->DecodeComplete(this, S_OK);
        c->callback->ProcessComplete(this, S_OK, image);
        image->Release();
    });
    return S_OK;
}

struct Factory final : IBlackmagicRawFactory, Ref {
    HRESULT CreateCodec(IBlackmagicRaw **codec) override { *codec = new Codec; return S_OK; }
    REFCOUNTED
};

} // namespace

extern "C" __attribute__((visibility("default"))) IBlackmagicRawFactory *CreateBlackmagicRawFactoryInstance()
{
    return new Factory;
}
