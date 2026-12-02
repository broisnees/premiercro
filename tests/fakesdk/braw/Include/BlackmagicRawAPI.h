// Stand-in for Blackmagic RAW SDK's BlackmagicRawAPI.h (Linux): the same
// names and signatures, only what Premiercro uses. See ../../README.md.
#pragma once

#include <cstdint>

typedef int32_t HRESULT;
typedef uint32_t ULONG;
typedef void *LPVOID;
struct REFIID_ { uint8_t bytes[16]; };
typedef REFIID_ REFIID;
#define STDMETHODCALLTYPE
#define S_OK ((HRESULT)0)
#define S_FALSE ((HRESULT)1)
#define E_FAIL ((HRESULT)0x80004005)
#define E_NOTIMPL ((HRESULT)0x80004001)
#define E_INVALIDARG ((HRESULT)0x80070057)

class IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, LPVOID *iface) = 0;
    virtual ULONG STDMETHODCALLTYPE AddRef() = 0;
    virtual ULONG STDMETHODCALLTYPE Release() = 0;
    virtual ~IUnknown() = default;
};

typedef uint32_t BlackmagicRawResourceFormat;
enum { blackmagicRawResourceFormatRGBAU8 = 0x72676261, blackmagicRawResourceFormatBGRAU8 = 0x62677261 };
typedef uint32_t BlackmagicRawResolutionScale;
enum {
    blackmagicRawResolutionScaleFull = 0x66756c6c,
    blackmagicRawResolutionScaleHalf = 0x68616c66,
    blackmagicRawResolutionScaleQuarter = 0x71727472,
    blackmagicRawResolutionScaleEighth = 0x65697468
};

class IBlackmagicRawClip;
class IBlackmagicRawCallback;
class IBlackmagicRawClipProcessingAttributes;
class IBlackmagicRawFrameProcessingAttributes;

class IBlackmagicRawJob : public IUnknown {
public:
    virtual HRESULT Submit() = 0;
    virtual HRESULT Abort() = 0;
    virtual HRESULT SetUserData(void *userData) = 0;
    virtual HRESULT GetUserData(void **userData) = 0;
};

class IBlackmagicRawProcessedImage : public IUnknown {
public:
    virtual HRESULT GetWidth(uint32_t *width) = 0;
    virtual HRESULT GetHeight(uint32_t *height) = 0;
    virtual HRESULT GetResource(void **resource) = 0;
};

class IBlackmagicRawFrame : public IUnknown {
public:
    virtual HRESULT SetResolutionScale(BlackmagicRawResolutionScale scale) = 0;
    virtual HRESULT SetResourceFormat(BlackmagicRawResourceFormat format) = 0;
    virtual HRESULT CreateJobDecodeAndProcessFrame(IBlackmagicRawClipProcessingAttributes *clipAttributes,
                                                   IBlackmagicRawFrameProcessingAttributes *frameAttributes, IBlackmagicRawJob **job) = 0;
};

class IBlackmagicRawClip : public IUnknown {
public:
    virtual HRESULT GetWidth(uint32_t *width) = 0;
    virtual HRESULT GetHeight(uint32_t *height) = 0;
    virtual HRESULT GetFrameRate(float *frameRate) = 0;
    virtual HRESULT GetFrameCount(uint64_t *frameCount) = 0;
    virtual HRESULT GetCameraType(const char **cameraType) = 0;
    virtual HRESULT CreateJobReadFrame(uint64_t frameIndex, IBlackmagicRawJob **job) = 0;
};

class IBlackmagicRawCallback : public IUnknown {
public:
    virtual void ReadComplete(IBlackmagicRawJob *job, HRESULT result, IBlackmagicRawFrame *frame) = 0;
    virtual void DecodeComplete(IBlackmagicRawJob *job, HRESULT result) = 0;
    virtual void ProcessComplete(IBlackmagicRawJob *job, HRESULT result, IBlackmagicRawProcessedImage *processedImage) = 0;
    virtual void TrimProgress(IBlackmagicRawJob *job, float progress) = 0;
    virtual void TrimComplete(IBlackmagicRawJob *job, HRESULT result) = 0;
    virtual void SidecarMetadataParseWarning(IBlackmagicRawClip *clip, const char *fileName, uint32_t lineNumber, const char *info) = 0;
    virtual void SidecarMetadataParseError(IBlackmagicRawClip *clip, const char *fileName, uint32_t lineNumber, const char *info) = 0;
    virtual void PreparePipelineComplete(void *userData, HRESULT result) = 0;
};

class IBlackmagicRaw : public IUnknown {
public:
    virtual HRESULT OpenClip(const char *fileName, IBlackmagicRawClip **clip) = 0;
    virtual HRESULT SetCallback(IBlackmagicRawCallback *callback) = 0;
    virtual HRESULT FlushJobs() = 0;
};

class IBlackmagicRawFactory : public IUnknown {
public:
    virtual HRESULT CreateCodec(IBlackmagicRaw **codec) = 0;
};

extern "C" {
IBlackmagicRawFactory *CreateBlackmagicRawFactoryInstance();
IBlackmagicRawFactory *CreateBlackmagicRawFactoryInstanceFromPath(const char *loadPath);
}
