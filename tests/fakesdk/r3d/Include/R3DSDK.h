// Stand-in for RED's R3DSDK.h: the same names and signatures, only what
// Premiercro uses. See ../../README.md.
#pragma once

#include <cstddef>

namespace R3DSDK {

enum InitializeStatus { ISInitializeOK = 0, ISLibraryNotLoaded = 1, ISRedCudaLibraryNotFound = 2 };
enum LoadStatus { LSClipLoaded = 0, LSPathIsNull = 1, LSFailedToOpenFile = 2, LSNotAnR3DFile = 3 };
enum DecodeStatus { DSDecodeOK = 0, DSOutputBufferInvalid = 1, DSRequestOutOfRange = 2, DSInvalidParameter = 3 };
enum VideoDecodeMode {
    DECODE_FULL_RES_PREMIUM = 0,
    DECODE_HALF_RES_PREMIUM = 1,
    DECODE_HALF_RES_GOOD = 2,
    DECODE_QUARTER_RES_GOOD = 3,
    DECODE_EIGHT_RES_GOOD = 4,
    DECODE_SIXTEENTH_RES_GOOD = 5
};
enum VideoPixelType { PixelType_16Bit_RGB_Planar = 0, PixelType_16Bit_RGB_Interleaved = 1, PixelType_8Bit_BGR_Interleaved = 2 };

class ImageProcessingSettings;

class VideoDecodeJob {
public:
    VideoDecodeMode Mode = DECODE_FULL_RES_PREMIUM;
    VideoPixelType PixelType = PixelType_16Bit_RGB_Interleaved;
    void *OutputBuffer = nullptr;
    size_t OutputBufferSize = 0;
    size_t BytesPerRow = 0;
    ImageProcessingSettings *ImageProcessing = nullptr;
};

class Clip {
public:
    explicit Clip(const char *pathToFile);
    ~Clip();
    LoadStatus Status() const;
    size_t Width() const;
    size_t Height() const;
    size_t VideoFrameCount() const;
    float VideoAudioFramerate() const;
    DecodeStatus DecodeVideoFrame(size_t videoFrameNo, const VideoDecodeJob &decodeJob) const;

private:
    LoadStatus m_status = LSFailedToOpenFile;
    size_t m_width = 0, m_height = 0, m_frames = 0;
    float m_fps = 0;
};

InitializeStatus InitializeSdk(const char *libraryPath, unsigned int optionalComponents);
void FinalizeSdk();

}
