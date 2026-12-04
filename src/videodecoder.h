#pragma once

#include <map>

#include "ffmpeg.h"

#include <QImage>
#include <QSize>
#include <QString>
#include <memory>

namespace rawsdk { class Clip; }
namespace imageseq { struct Run; }

// HDR to the Rec. 709 sequence, the same math as toSdr() in shaders/fx.frag.
// `rgb` holds non-linear Rec. 2020 R'G'B' (PQ or HLG encoded); it comes back
// as display-referred Rec. 709 in 0..1. HDR reference white (203 nits, BT.2408)
// lands near SDR white and highlights up to the 1000 nit peak roll off into it.
namespace hdr {
constexpr float kReferenceWhite = 203.0f;
constexpr float kPeak = 1000.0f;
// How HDR fits into SDR: the sequence's Auto Tone Map Media and method, and
// at export Tone Mapping and SDR Conform.
struct ToneMap {
    enum Method { Clip, Neutral, Filmic };
    int method = Neutral; // Clip cuts at white; Neutral rolls the brightest channel off (hues hold); Filmic curves each channel
    float gain = 1;       // SDR Conform brightness, on linear light
    float contrast = 0;   // SDR Conform contrast, -1..1 around mid grey
    float knee = 0.8f;    // SDR Conform soft knee: where Neutral starts rolling off
    // Color Management > Sequence Clip (Premiere 26): how much color the
    // rolled-off highlights keep (1 all, 0 none), and Input Gamut
    // Compression, which pulls Rec. 2020 colors past Rec. 709 back inside
    // toward their own brightness instead of cutting channels at zero.
    float highlightSat = 1;
    bool gamutCompress = false;
    bool operator==(const ToneMap &) const = default;
};
void toSdr(float rgb[3], int transfer, const ToneMap &map = {});
}

// A decoded picture ready for the GPU: 8-bit YUV 4:2:0 planes, NV12 (from
// hardware decoders) or RGBA for sources with alpha or RGB content. Sources
// deeper than 8 bits keep their precision as 16-bit samples: 4:2:0 planes
// with the value in the low bits (yuv420p10, yuv420p12) or P010, the
// hardware decoders' layout, with the value in the high bits. The planes are
// shared with libav, so passing a frame around never copies it.
struct VideoFrame {
    enum Format { RGBA, YUV420P, NV12, YUV420P16, P010 };
    enum Transfer { Sdr = 0, Pq = 1, Hlg = 2 }; // 3 and up: camera log (colorpipe::LogTransfer)
    Format format = YUV420P;
    int width = 0;
    int height = 0;
    int colorspace = 709; // 601, 709 or 2020
    bool fullRange = false;
    int bits = 8;          // significant bits per sample
    int transfer = Sdr;    // HDR frames are tone-mapped to Rec. 709 when drawn
    bool deep() const { return format == YUV420P16 || format == P010; }
    // What a 16-bit texture's normalized sample is multiplied by to read as
    // a fraction of the source's own code range.
    float sampleScale() const;
    int rotation = 0;
    QSize display;        // after pixel aspect and rotation
    std::shared_ptr<AVFrame> frame;
    const uint8_t *data(int plane) const { return frame->data[plane]; }
    int stride(int plane) const { return frame->linesize[plane]; }
    QImage toImage(QSize maxSize = {}, const hdr::ToneMap &map = {}) const;
};
using VideoFramePtr = std::shared_ptr<const VideoFrame>;


// Decodes one video file for one reader. Sequential requests decode forward;
// anything else seeks to the keyframe before it. Frames come back as QImage
// scaled down on the way out, so a 4K source costs a 4K decode but only a
// preview-sized conversion. Hardware decoding (NVDEC or VAAPI) is used when
// the codec allows and falls back to software on any failure.
class VideoDecoder {
public:
    explicit VideoDecoder(const QString &path, bool hardware = true);
    // Stepping back keeps the frames decoded on the way (up to 384 MB) for
    // the monitors' frame-by-frame scrubbing. Thumbnail decoders turn it
    // off: they jump about a file and never read those frames back.
    void setScrubCache(bool on) { m_scrubCache = on; if (!on) { m_back.clear(); m_backBytes = 0; } }
    ~VideoDecoder();

    VideoDecoder(const VideoDecoder &) = delete;
    VideoDecoder &operator=(const VideoDecoder &) = delete;

    bool isOpen() const { return m_open; }
    bool isHardware() const { return m_hardware; }
    bool isStill() const { return m_still; }
    QString error() const { return m_error; }
    QSize displaySize() const { return m_display; }

    // The frame shown at `us` (microseconds from the start of the media):
    // the last one whose timestamp is not after it. Past the end it holds the
    // last frame. Never scales up beyond the native size.
    QImage frameAt(qint64 us, QSize maxSize = {});
    // The same frame, unscaled and in a GPU-friendly layout.
    VideoFramePtr frame(qint64 us);
    // The keyframe at or before `us`, from the container's index, in
    // microseconds (-1 when the file has no index, or is a still or RAW).
    qint64 keyframeBefore(qint64 us) const;
    // That keyframe's picture, decoding no other frame: a timeline thumbnail
    // costs one decode instead of up to a whole group of pictures.
    QImage keyframeAt(qint64 us, QSize maxSize = {});
    // Scrubbing: frame() lands on the keyframe before a target that would
    // need a long decode (a seek back, a jump past the next keyframe, or a
    // long way ahead), so a drag across long-GOP 4K stays live. The monitor
    // turns it off when the drag rests and shows the exact frame.
    void setDraft(bool on) { m_draft = on; }

    static AVPixelFormat pickFormat(AVCodecContext *context, const AVPixelFormat *formats);

private:
    bool openCodec(bool hardware);
    void closeCodec();
    void seek(qint64 us);
    bool decodeInto(AVFrame *frame, qint64 *us);
    void fallBackToSoftware();
    QImage convert(const AVFrame *frame, qint64 us, QSize maxSize);
    bool position(qint64 us);
    VideoFramePtr normalize();

    QString m_path;
    QString m_alphaMode; // Interpret Footage > Alpha Channel, read when opened
    // Camera RAW (.braw, .r3d) through the vendor's SDK instead of FFmpeg.
    std::unique_ptr<rawsdk::Clip> m_raw;
    double m_rawFps = 0;
    qint64 m_rawFrames = 0;
    qint64 rawIndex(qint64 us) const;
    // Image sequences (imageseq.h): each number is a still of its own,
    // decoded by a still decoder kept for the file last shown.
    std::shared_ptr<const imageseq::Run> m_sequence;
    double m_sequenceFps = 30;
    QString m_sequenceFile;
    std::unique_ptr<VideoDecoder> m_sequenceStill;
    VideoDecoder *sequenceStill(qint64 us);
    int m_logTransfer = -1; // the file's camera log encoding, once looked up
    int m_logOverride = -1; // Source Settings' choice, -1 for none
    int m_logGeneration = -1;
    QString m_error;
    AVFormatContext *m_format = nullptr;
    AVCodecContext *m_codec = nullptr;
    AVPacket *m_packet = nullptr;
    AVFrame *m_cur = nullptr;
    AVFrame *m_next = nullptr;
    AVFrame *m_transfer = nullptr;
    SwsContext *m_sws = nullptr;
    AVPixelFormat m_hwFormat = AV_PIX_FMT_NONE;

    int m_stream = -1;
    AVRational m_timeBase{1, 1};
    qint64 m_startPts = 0;
    // A frame's length, for decoding ahead to a far target: the frames
    // nothing refers to are skipped until the last stretch (position()).
    qint64 m_framePeriodUs = 0;
    bool m_skippable = false; // the codec has such frames (B-frames)
    int m_rotation = 0;
    QSize m_display;

    bool m_open = false;
    bool m_hardware = false;
    bool m_still = false;
    bool m_inputDone = false;
    bool m_eof = false;
    bool m_hasCur = false;
    bool m_hasNext = false;
    bool m_promoted = false;
    qint64 m_curUs = 0;
    qint64 m_nextUs = 0;
    qint64 m_seekUs = 0;
    qint64 m_lastUs = 0;
    int m_failures = 0;

    QImage m_image;
    qint64 m_imageUs = -1;
    QSize m_imageSize;
    SwsContext *m_normalizeSws = nullptr;
    VideoFramePtr m_frame;
    qint64 m_frameUs = -1;
    // Scrubbing backward: a seek goes back to the keyframe and decodes up
    // to the target, so the frames passed on the way are kept here (start
    // us -> frame and the us it lasts until) and the next steps back are
    // free. Bounded by bytes, the frames nearest the last target kept.
    struct Cached { VideoFramePtr frame; qint64 until; qint64 bytes; };
    std::map<qint64, Cached> m_back;
    qint64 m_backBytes = 0;
    bool m_refill = false;
    bool m_scrubCache = true;
    bool m_draft = false;
    void keepBehind(qint64 from, qint64 until);
    VideoFramePtr cachedBehind(qint64 us, qint64 *start) const;
};
