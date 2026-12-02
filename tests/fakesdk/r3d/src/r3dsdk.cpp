// The stand-in static part of the R3D SDK: InitializeSdk dlopens
// REDR3D-x64.so from the folder it's given, and decoding goes through it.
#include "R3DSDK.h"

#include <cstdint>
#include <cstdio>
#include <dlfcn.h>
#include <string>

namespace R3DSDK {

namespace {
typedef int (*DecodeFunction)(size_t index, size_t width, size_t height, uint16_t *out, size_t bytesPerRow);
void *g_library = nullptr;
DecodeFunction g_decode = nullptr;
}

InitializeStatus InitializeSdk(const char *libraryPath, unsigned int)
{
    if (g_decode)
        return ISInitializeOK;
    g_library = dlopen((std::string(libraryPath) + "/REDR3D-x64.so").c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!g_library)
        return ISLibraryNotLoaded;
    g_decode = reinterpret_cast<DecodeFunction>(dlsym(g_library, "redr3d_decode"));
    return g_decode ? ISInitializeOK : ISLibraryNotLoaded;
}

void FinalizeSdk()
{
    if (g_library)
        dlclose(g_library);
    g_library = nullptr;
    g_decode = nullptr;
}

Clip::Clip(const char *path)
{
    if (!path) {
        m_status = LSPathIsNull;
        return;
    }
    FILE *f = std::fopen(path, "r");
    if (!f)
        return;
    unsigned w = 0, h = 0, n = 0;
    float fps = 0;
    const int read = std::fscanf(f, "FAKER3D %u %u %f %u", &w, &h, &fps, &n);
    std::fclose(f);
    if (read != 4) {
        m_status = LSNotAnR3DFile;
        return;
    }
    m_width = w;
    m_height = h;
    m_fps = fps;
    m_frames = n;
    m_status = LSClipLoaded;
}

Clip::~Clip() = default;
LoadStatus Clip::Status() const { return m_status; }
size_t Clip::Width() const { return m_width; }
size_t Clip::Height() const { return m_height; }
size_t Clip::VideoFrameCount() const { return m_frames; }
float Clip::VideoAudioFramerate() const { return m_fps; }

DecodeStatus Clip::DecodeVideoFrame(size_t index, const VideoDecodeJob &job) const
{
    if (!g_decode || m_status != LSClipLoaded || index >= m_frames)
        return DSRequestOutOfRange;
    const size_t scale = job.Mode == DECODE_EIGHT_RES_GOOD ? 8 : job.Mode == DECODE_QUARTER_RES_GOOD ? 4
                       : job.Mode == DECODE_HALF_RES_GOOD || job.Mode == DECODE_HALF_RES_PREMIUM ? 2 : 1;
    const size_t width = m_width / scale, height = m_height / scale;
    if (job.PixelType != PixelType_16Bit_RGB_Interleaved || !job.OutputBuffer || (reinterpret_cast<uintptr_t>(job.OutputBuffer) & 15)
        || job.BytesPerRow < width * 6 || job.OutputBufferSize < job.BytesPerRow * height)
        return DSOutputBufferInvalid;
    return g_decode(index, width, height, static_cast<uint16_t *>(job.OutputBuffer), job.BytesPerRow) == 0 ? DSDecodeOK : DSInvalidParameter;
}

}
