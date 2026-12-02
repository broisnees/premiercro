#pragma once

#include "ffmpeg.h"

#include <QImage>
#include <QSize>
#include <QString>
#include <memory>

// A decoded picture ready for the GPU: 8-bit YUV 4:2:0 planes, NV12 (from
// hardware decoders) or RGBA for sources with alpha or RGB content. The
// planes are shared with libav, so passing a frame around never copies it.
struct VideoFrame {
    enum Format { RGBA, YUV420P, NV12 };
    Format format = YUV420P;
    int width = 0;
    int height = 0;
    int colorspace = 709; // 601, 709 or 2020
    bool fullRange = false;
    int rotation = 0;
    QSize display;        // after pixel aspect and rotation
    std::shared_ptr<AVFrame> frame;
    const uint8_t *data(int plane) const { return frame->data[plane]; }
    int stride(int plane) const { return frame->linesize[plane]; }
    QImage toImage(QSize maxSize = {}) const;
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
};
