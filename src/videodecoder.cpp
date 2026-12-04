#include "videodecoder.h"
#include "mediainfo.h"

#include "colorlut.h"
#include "imageseq.h"
#include "parallel.h"
#include "rawsdk.h"

#include <QThread>
#include <QTransform>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
// Jumping further ahead than this seeks rather than decoding every frame.
constexpr qint64 kForwardDecodeLimitUs = 3'000'000;
constexpr int kMaxFramesPerRequest = 20'000;
}

VideoDecoder::VideoDecoder(const QString &path, bool hardware)
    : m_path(path)
{
    if (imageseq::isPattern(path)) {
        m_sequence = imageseq::scan(path);
        // The rate the pool probed it at; a decoder opened before any probe
        // counts at 30.
        m_sequenceFps = imageseq::rate(path, 30);
        VideoDecoder *first = sequenceStill(0);
        if (!first || !first->isOpen()) {
            m_error = first ? first->error() : QStringLiteral("no files");
            return;
        }
        m_display = first->displaySize();
        m_open = true;
        return;
    }
    if (rawsdk::vendorFor(path) != rawsdk::None) {
        m_raw = rawsdk::open(path, &m_error);
        if (!m_raw)
            return;
        const rawsdk::ClipInfo info = m_raw->info();
        m_rawFps = info.fps > 0 ? info.fps : 24;
        m_rawFrames = info.frames;
        m_display = QSize(info.width, info.height);
        m_still = info.frames == 1;
        m_open = true;
        return;
    }
    int result = avformat_open_input(&m_format, path.toUtf8().constData(), nullptr, nullptr);
    if (result < 0) {
        m_error = ff::errorString(result);
        m_format = nullptr;
        return;
    }
    if ((result = avformat_find_stream_info(m_format, nullptr)) < 0) {
        m_error = ff::errorString(result);
        return;
    }
    m_stream = av_find_best_stream(m_format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (m_stream < 0) {
        m_error = "no video stream";
        return;
    }
    // Only the chosen stream is read; the demuxer skips the rest cheaply.
    for (unsigned i = 0; i < m_format->nb_streams; ++i)
        if (int(i) != m_stream)
            m_format->streams[i]->discard = AVDISCARD_ALL;

    const AVStream *stream = m_format->streams[m_stream];
    m_timeBase = stream->time_base;
    m_startPts = stream->start_time != AV_NOPTS_VALUE ? stream->start_time : 0;
    m_rotation = ff::displayRotation(stream);
    m_alphaMode = MediaInfo::interpretedAlpha(m_path);
    if (stream->avg_frame_rate.num > 0 && stream->avg_frame_rate.den > 0)
        m_framePeriodUs = av_rescale(1'000'000, stream->avg_frame_rate.den, stream->avg_frame_rate.num);
    {
        const AVCodecID id = stream->codecpar->codec_id;
        m_skippable = id == AV_CODEC_ID_H264 || id == AV_CODEC_ID_HEVC || id == AV_CODEC_ID_MPEG2VIDEO || id == AV_CODEC_ID_MPEG4;
    }

    const AVCodecParameters *par = stream->codecpar;
    double width = par->width;
    const AVRational sar = av_guess_sample_aspect_ratio(m_format, const_cast<AVStream *>(stream), nullptr);
    if (sar.num > 0 && sar.den > 0)
        width = width * sar.num / sar.den;
    m_display = QSize(qMax(2, int(width + 0.5)), qMax(2, par->height));
    const QString demuxer = QString::fromUtf8(m_format->iformat->name);
    m_still = demuxer.startsWith("image2") || demuxer.endsWith("_pipe") || stream->nb_frames == 1;
    if (m_rotation == 0 && m_still)
        m_rotation = ff::exifRotation(m_path);
    if (m_rotation == 90 || m_rotation == 270)
        m_display.transpose();

    m_packet = av_packet_alloc();
    m_cur = av_frame_alloc();
    m_next = av_frame_alloc();
    m_transfer = av_frame_alloc();
    if (!m_packet || !m_cur || !m_next || !m_transfer) {
        m_error = "out of memory";
        return;
    }
    if (!openCodec(hardware && !m_still) && !(hardware && openCodec(false)))
        return;
    m_open = true;
}

VideoDecoder::~VideoDecoder()
{
    closeCodec();
    sws_freeContext(m_sws);
    sws_freeContext(m_normalizeSws);
    av_frame_free(&m_cur);
    av_frame_free(&m_next);
    av_frame_free(&m_transfer);
    av_packet_free(&m_packet);
    if (m_format)
        avformat_close_input(&m_format);
}

AVPixelFormat VideoDecoder::pickFormat(AVCodecContext *context, const AVPixelFormat *formats)
{
    const auto *self = static_cast<const VideoDecoder *>(context->opaque);
    for (const AVPixelFormat *format = formats; *format != AV_PIX_FMT_NONE; ++format)
        if (*format == self->m_hwFormat)
            return *format;
    // The hardware can't take this profile (10-bit 4:2:2 H.264, say), so take
    // the first software format and decode on the CPU instead.
    for (const AVPixelFormat *format = formats; *format != AV_PIX_FMT_NONE; ++format) {
        const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get(*format);
        if (descriptor && !(descriptor->flags & AV_PIX_FMT_FLAG_HWACCEL))
            return *format;
    }
    return AV_PIX_FMT_NONE;
}

bool VideoDecoder::openCodec(bool hardware)
{
    closeCodec();
    const AVStream *stream = m_format->streams[m_stream];
    const AVCodec *decoder = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!decoder) {
        m_error = "no decoder for " + QString::fromUtf8(avcodec_get_name(stream->codecpar->codec_id));
        return false;
    }
    m_codec = avcodec_alloc_context3(decoder);
    if (!m_codec || avcodec_parameters_to_context(m_codec, stream->codecpar) < 0) {
        m_error = "can't set up the decoder";
        closeCodec();
        return false;
    }
    m_codec->pkt_timebase = stream->time_base;

    m_hardware = false;
    if (hardware) {
        for (const AVHWDeviceType type : ff::preferredHardware()) {
            AVPixelFormat format = AV_PIX_FMT_NONE;
            for (int i = 0;; ++i) {
                const AVCodecHWConfig *config = avcodec_get_hw_config(decoder, i);
                if (!config)
                    break;
                if ((config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) && config->device_type == type) {
                    format = config->pix_fmt;
                    break;
                }
            }
            if (format == AV_PIX_FMT_NONE)
                continue;
            AVBufferRef *device = ff::sharedHardwareDevice(type);
            if (!device)
                continue;
            m_codec->hw_device_ctx = device;
            m_codec->get_format = &VideoDecoder::pickFormat;
            m_codec->opaque = this;
            m_hwFormat = format;
            m_hardware = true;
            break;
        }
    }
    if (!m_hardware) {
        // As many threads as cores, but one on a background thread
        // (parallel.h): thumbnails and waveforms already run side by side
        // there, and threads of their own would crowd out playback.
        m_codec->thread_count = isBackgroundThread() ? 1 : qBound(1, QThread::idealThreadCount(), 8);
        m_codec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    }

    const int result = avcodec_open2(m_codec, decoder, nullptr);
    if (result < 0) {
        m_error = ff::errorString(result);
        closeCodec();
        return false;
    }
    m_inputDone = false;
    m_eof = false;
    return true;
}

void VideoDecoder::closeCodec()
{
    if (m_codec)
        avcodec_free_context(&m_codec);
    m_hardware = false;
    m_hwFormat = AV_PIX_FMT_NONE;
}

void VideoDecoder::fallBackToSoftware()
{
    if (!m_hardware)
        return;
    if (!openCodec(false)) {
        m_open = false;
        return;
    }
    seek(m_seekUs);
}

void VideoDecoder::seek(qint64 us)
{
    const qint64 target = av_rescale_q(qMax<qint64>(0, us), AV_TIME_BASE_Q, m_timeBase) + m_startPts;
    if (av_seek_frame(m_format, m_stream, target, AVSEEK_FLAG_BACKWARD) < 0)
        av_seek_frame(m_format, m_stream, target, AVSEEK_FLAG_BACKWARD | AVSEEK_FLAG_ANY);
    if (m_codec)
        avcodec_flush_buffers(m_codec);
    av_frame_unref(m_cur);
    av_frame_unref(m_next);
    m_hasCur = m_hasNext = m_promoted = false;
    m_inputDone = m_eof = false;
    m_seekUs = us;
}

bool VideoDecoder::decodeInto(AVFrame *frame, qint64 *us)
{
    for (int guard = 0; guard < 100'000; ++guard) {
        int result = avcodec_receive_frame(m_codec, frame);
        if (result == 0) {
            if (m_hardware && frame->format == m_hwFormat) {
                av_frame_unref(m_transfer);
                if (av_hwframe_transfer_data(m_transfer, frame, 0) < 0) {
                    av_frame_unref(frame);
                    fallBackToSoftware();
                    return false;
                }
                av_frame_copy_props(m_transfer, frame);
                av_frame_unref(frame);
                av_frame_move_ref(frame, m_transfer);
            }
            qint64 pts = frame->best_effort_timestamp;
            if (pts == AV_NOPTS_VALUE)
                pts = frame->pts;
            *us = pts == AV_NOPTS_VALUE ? m_lastUs + 1 : av_rescale_q(pts - m_startPts, m_timeBase, AV_TIME_BASE_Q);
            m_lastUs = *us;
            m_failures = 0;
            return true;
        }
        if (result == AVERROR_EOF) {
            m_eof = true;
            return false;
        }
        if (result != AVERROR(EAGAIN)) {
            // A hardware decoder that errors is retried in software; a
            // software one that keeps erroring is a broken file, so stop.
            if (m_hardware) {
                fallBackToSoftware();
                return false;
            }
            if (++m_failures > 64) {
                m_eof = true;
                return false;
            }
            continue;
        }
        if (m_inputDone) {
            m_eof = true;
            return false;
        }
        result = av_read_frame(m_format, m_packet);
        if (result < 0) {
            avcodec_send_packet(m_codec, nullptr);
            m_inputDone = true;
            continue;
        }
        if (m_packet->stream_index == m_stream && avcodec_send_packet(m_codec, m_packet) < 0 && m_hardware
            && ++m_failures > 8) {
            av_packet_unref(m_packet);
            fallBackToSoftware();
            return false;
        }
        av_packet_unref(m_packet);
    }
    m_eof = true;
    return false;
}

bool VideoDecoder::position(qint64 us)
{
    if (!m_open || !m_codec)
        return false;

    if (m_still) {
        if (!m_hasCur) {
            seek(0);
            qint64 at = 0;
            m_hasCur = decodeInto(m_cur, &at);
            m_curUs = 0;
        }
        return m_hasCur;
    }

    us = qMax<qint64>(0, us);
    const bool before = m_hasCur && us < m_curUs && !(m_promoted && us >= m_seekUs);
    const bool farAhead = m_hasCur && us > m_curUs + kForwardDecodeLimitUs && !(m_eof && !m_hasNext);
    if ((!m_hasCur && !m_hasNext) || before || farAhead) {
        seek(us);
        m_refill = before && m_scrubCache;
    }

    // Decoding far ahead (a seek lands on the keyframe before the target,
    // a fast scrub runs ahead of the decoder) passes frames nobody will
    // see. Those no other frame refers to (most B-frames) needn't be
    // decoded at all, which saves a third or more of the way on long-GOP
    // camera files. The last stretch decodes everything, with room for the
    // frames still inside a threaded decoder and B-frame reordering, so
    // the target itself is never one skipped.
    qint64 margin = m_framePeriodUs * (2 * qMax(1, m_codec->thread_count) + 16);
    // Stepping back fills the scrub cache on the way: decode everything
    // that may be kept there (about what fits in its budget), so a cached
    // frame never stands in for one that was skipped.
    if (m_refill && m_codec->width > 0 && m_codec->height > 0)
        margin = qMax(margin, m_framePeriodUs * qMin<qint64>(240, (384ll << 20) / (qint64(m_codec->width) * m_codec->height * 3 / 2)));
    const bool skipAhead = m_skippable && !m_hardware && m_framePeriodUs > 0;
    for (int i = 0; i < kMaxFramesPerRequest && m_open; ++i) {
        if (!m_hasNext) {
            if (m_eof)
                break;
            if (skipAhead)
                m_codec->skip_frame = m_hasCur && us - m_curUs > margin ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
            qint64 at = 0;
            if (!decodeInto(m_next, &at)) {
                if (!m_open)
                    return false;
                if (!m_eof) // fell back to software, which reseeked
                    continue;
                break;
            }
            m_hasNext = true;
            m_nextUs = at;
        }
        if (m_nextUs <= us) {
            if (m_refill && m_hasCur && m_codec->skip_frame == AVDISCARD_DEFAULT)
                keepBehind(m_curUs, m_nextUs);
            av_frame_unref(m_cur);
            av_frame_move_ref(m_cur, m_next);
            m_hasCur = true;
            m_hasNext = false;
            m_promoted = false;
            m_curUs = m_nextUs;
            continue;
        }
        break;
    }
    if (skipAhead && m_codec)
        m_codec->skip_frame = AVDISCARD_DEFAULT;
    if (!m_hasCur && m_hasNext) {
        // Asked for a time before the first frame (or the seek landed late):
        // show the first frame we have.
        av_frame_unref(m_cur);
        av_frame_move_ref(m_cur, m_next);
        m_hasCur = true;
        m_hasNext = false;
        m_promoted = true;
        m_curUs = m_nextUs;
    }
    return m_hasCur;
}

VideoDecoder *VideoDecoder::sequenceStill(qint64 us)
{
    const QString file = m_sequence->fileFor(qint64(std::floor(qMax<qint64>(0, us) * m_sequenceFps / 1e6 + 1e-3)));
    if (file.isEmpty())
        return nullptr;
    if (file != m_sequenceFile || !m_sequenceStill) {
        auto still = std::make_unique<VideoDecoder>(file, false);
        // A still that won't decode keeps the frame before it on screen.
        if (!still->isOpen() && m_sequenceStill)
            return m_sequenceStill.get();
        m_sequenceStill = std::move(still);
        m_sequenceFile = file;
    }
    return m_sequenceStill.get();
}

qint64 VideoDecoder::rawIndex(qint64 us) const
{
    return qBound<qint64>(0, qint64(std::floor(us * m_rawFps / 1e6 + 1e-3)), std::max<qint64>(0, m_rawFrames - 1));
}

QImage VideoDecoder::frameAt(qint64 us, QSize maxSize)
{
    if (m_sequence) {
        VideoDecoder *still = m_open ? sequenceStill(us) : nullptr;
        if (still) {
            const QImage image = still->frameAt(0, maxSize);
            if (!image.isNull())
                m_image = image;
        }
        return m_image;
    }
    if (m_raw) {
        const qint64 index = rawIndex(us);
        if (m_imageUs == index && m_imageSize == maxSize && !m_image.isNull())
            return m_image;
        QImage image = m_raw->frame(index, maxSize);
        if (image.isNull())
            return m_image;
        if (!maxSize.isEmpty() && (image.width() > maxSize.width() || image.height() > maxSize.height()))
            image = image.scaled(maxSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        m_image = image.convertToFormat(QImage::Format_RGB32);
        m_imageUs = index;
        m_imageSize = maxSize;
        return m_image;
    }
    if (!position(us))
        return m_image;
    return convert(m_cur, m_still ? 0 : m_curUs, maxSize);
}

qint64 VideoDecoder::keyframeBefore(qint64 us) const
{
    if (!m_open || m_still || m_raw || !m_format || m_stream < 0)
        return -1;
    AVStream *stream = m_format->streams[m_stream];
    const int64_t ts = av_rescale_q(qMax<qint64>(0, us), AV_TIME_BASE_Q, m_timeBase) + m_startPts;
    const int index = av_index_search_timestamp(stream, ts, AVSEEK_FLAG_BACKWARD);
    const AVIndexEntry *entry = index >= 0 ? avformat_index_get_entry(stream, index) : nullptr;
    if (!entry)
        return -1;
    return qMax<qint64>(0, av_rescale_q(entry->timestamp - m_startPts, m_timeBase, AV_TIME_BASE_Q));
}

QImage VideoDecoder::keyframeAt(qint64 us, QSize maxSize)
{
    if (m_raw || m_still || !m_open || !m_codec)
        return frameAt(us, maxSize);
    seek(us);
    // Only keyframes reach the decoder's output: the first one out is the
    // keyframe the seek landed on.
    m_codec->skip_frame = AVDISCARD_NONKEY;
    qint64 at = 0;
    const bool decoded = decodeInto(m_cur, &at);
    if (m_codec)
        m_codec->skip_frame = AVDISCARD_DEFAULT;
    if (!decoded) {
        m_hasCur = m_hasNext = false;
        return m_open ? frameAt(us, maxSize) : QImage();
    }
    m_curUs = at; // normalize() (HDR) reads the current frame
    const QImage image = convert(m_cur, at, maxSize);
    // The next request (keyframe or exact) starts from a fresh seek.
    av_frame_unref(m_cur);
    m_hasCur = m_hasNext = false;
    return image;
}

VideoFramePtr VideoDecoder::frame(qint64 us)
{
    if (m_sequence) {
        VideoDecoder *still = m_open ? sequenceStill(us) : nullptr;
        if (still)
            if (VideoFramePtr picture = still->frame(0))
                m_frame = picture;
        return m_frame;
    }
    if (m_raw) {
        // The SDK's RGBA picture as a frame the renderers take as it is.
        const qint64 index = rawIndex(us);
        if (m_frame && m_frameUs == index)
            return m_frame;
        const QImage image = m_raw->frame(index).convertToFormat(QImage::Format_RGBA8888);
        if (image.isNull())
            return m_frame;
        std::shared_ptr<AVFrame> av(av_frame_alloc(), [](AVFrame *f) { av_frame_free(&f); });
        if (!av)
            return m_frame;
        av->format = AV_PIX_FMT_RGBA;
        av->width = image.width();
        av->height = image.height();
        if (av_frame_get_buffer(av.get(), 32) < 0)
            return m_frame;
        for (int y = 0; y < image.height(); ++y)
            std::memcpy(av->data[0] + size_t(y) * av->linesize[0], image.constScanLine(y), size_t(image.width()) * 4);
        auto result = std::make_shared<VideoFrame>();
        result->format = VideoFrame::RGBA;
        result->width = image.width();
        result->height = image.height();
        result->fullRange = true;
        result->display = m_display;
        result->frame = av;
        m_frame = result;
        m_frameUs = index;
        return m_frame;
    }
    if (!m_still && m_hasCur && us < m_curUs) {
        qint64 start = 0;
        if (VideoFramePtr hit = cachedBehind(qMax<qint64>(0, us), &start)) {
            m_frame = hit;
            m_frameUs = start;
            return m_frame;
        }
    }
    if (m_draft && !m_still && m_codec && m_framePeriodUs > 0) {
        const qint64 key = keyframeBefore(us);
        const bool seeking = !m_hasCur || us < m_curUs || key > m_curUs;
        if (key >= 0 && seeking && us - key > m_framePeriodUs * 8)
            us = key;
        else if (!seeking && us - m_curUs > m_framePeriodUs * 24 && m_frame)
            return m_frame; // the drag outruns the decoder: hold the frame
    }
    const bool ok = position(us);
    m_refill = false;
    if (!ok)
        return m_frame;
    const qint64 at = m_still ? 0 : m_curUs;
    if (m_frame && m_frameUs == at)
        return m_frame;
    VideoFramePtr normalized = normalize();
    if (normalized) {
        m_frame = normalized;
        m_frameUs = at;
    }
    return m_frame;
}

void VideoDecoder::keepBehind(qint64 from, qint64 until)
{
    constexpr qint64 kBudget = 384ll << 20;
    if (m_back.count(from))
        return;
    VideoFramePtr frame = normalize();
    if (!frame)
        return;
    const qint64 bytes = qint64(frame->width) * frame->height * (frame->format == VideoFrame::RGBA ? 4 : frame->deep() ? 3 : 2) * 3 / 4;
    m_back.emplace(from, Cached{frame, until, bytes});
    m_backBytes += bytes;
    // Keep the frames nearest the one just decoded: drop from whichever end
    // lies farther from it.
    while (m_backBytes > kBudget && m_back.size() > 1) {
        auto first = m_back.begin();
        auto last = std::prev(m_back.end());
        auto drop = (from - first->first) >= (last->first - from) ? first : last;
        m_backBytes -= drop->second.bytes;
        m_back.erase(drop);
    }
}

VideoFramePtr VideoDecoder::cachedBehind(qint64 us, qint64 *start) const
{
    auto it = m_back.upper_bound(us);
    if (it == m_back.begin())
        return nullptr;
    --it;
    if (us >= it->second.until)
        return nullptr;
    *start = it->first;
    return it->second.frame;
}

VideoFramePtr VideoDecoder::normalize()
{
    const AVFrame *src = m_cur;
    if (src->width <= 0 || src->height <= 0 || src->format < 0)
        return nullptr;
    auto result = std::make_shared<VideoFrame>();
    result->width = src->width;
    result->height = src->height;
    result->rotation = m_rotation;
    result->display = m_display;
    switch (src->colorspace) {
    case AVCOL_SPC_BT470BG:
    case AVCOL_SPC_SMPTE170M:
        result->colorspace = 601;
        break;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL:
        result->colorspace = 2020;
        break;
    case AVCOL_SPC_BT709:
        result->colorspace = 709;
        break;
    default:
        result->colorspace = src->height >= 720 ? 709 : 601;
    }
    const AVPixelFormat format = AVPixelFormat(src->format);
    result->fullRange = src->color_range == AVCOL_RANGE_JPEG || format == AV_PIX_FMT_YUVJ420P;
    result->transfer = src->color_trc == AVCOL_TRC_SMPTE2084 ? VideoFrame::Pq
                     : src->color_trc == AVCOL_TRC_ARIB_STD_B67 ? VideoFrame::Hlg : VideoFrame::Sdr;
    // HDR without a matrix tag is Rec. 2020 in practice.
    if (result->transfer != VideoFrame::Sdr && src->colorspace == AVCOL_SPC_UNSPECIFIED)
        result->colorspace = 2020;
    // Project Settings > Color Manage Auto Detected Log: camera log footage
    // is converted to the Rec. 709 sequence like HDR is.
    // Source Settings can say otherwise, for this file only.
    if (const int generation = colorpipe::logGeneration(); generation != m_logGeneration) {
        m_logGeneration = generation;
        m_logOverride = colorpipe::logOverride(m_path);
    }
    // Color Management > Preserve RGB: no input color management at all,
    // HDR and log files taken as the plain values they hold.
    if (m_logOverride == colorpipe::PreserveRgb) {
        result->transfer = VideoFrame::Sdr;
    } else if (result->transfer == VideoFrame::Sdr) {
        if (m_logOverride >= 0) {
            if (m_logOverride > 0)
                result->transfer = m_logOverride;
        } else if (colorpipe::options().manageLog) {
            if (m_logTransfer < 0)
                m_logTransfer = colorpipe::logTransferFor(m_path);
            if (m_logTransfer > 0)
                result->transfer = m_logTransfer;
        }
    }

    auto shared = [](AVFrame *frame) { return std::shared_ptr<AVFrame>(frame, [](AVFrame *f) { av_frame_free(&f); }); };
    if (format == AV_PIX_FMT_YUV420P || format == AV_PIX_FMT_YUVJ420P || format == AV_PIX_FMT_NV12) {
        AVFrame *copy = av_frame_clone(src);
        if (!copy)
            return nullptr;
        result->format = format == AV_PIX_FMT_NV12 ? VideoFrame::NV12 : VideoFrame::YUV420P;
        result->frame = shared(copy);
        return result;
    }
    // 10 and 12-bit 4:2:0 and P010 go to the GPU as they are, as 16-bit
    // textures, so the extra precision survives until the shader grades it.
    if (format == AV_PIX_FMT_YUV420P10LE || format == AV_PIX_FMT_YUV420P12LE || format == AV_PIX_FMT_P010LE) {
        AVFrame *copy = av_frame_clone(src);
        if (!copy)
            return nullptr;
        result->format = format == AV_PIX_FMT_P010LE ? VideoFrame::P010 : VideoFrame::YUV420P16;
        result->bits = format == AV_PIX_FMT_YUV420P12LE ? 12 : 10;
        result->frame = shared(copy);
        return result;
    }

    // Everything else is converted once on the CPU: RGB and alpha sources to
    // RGBA, other 8-bit YUV layouts (4:2:2, 4:4:4) to 4:2:0, and deeper YUV
    // ones (10-bit 4:2:2 ProRes, say) to 10 or 12-bit 4:2:0, keeping their depth.
    const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get(format);
    const bool rgba = descriptor && (descriptor->flags & (AV_PIX_FMT_FLAG_RGB | AV_PIX_FMT_FLAG_ALPHA | AV_PIX_FMT_FLAG_PAL));
    const int depth = descriptor ? descriptor->comp[0].depth : 8;
    const AVPixelFormat target = rgba ? AV_PIX_FMT_RGBA
                               : depth > 10 ? AV_PIX_FMT_YUV420P12LE : depth > 8 ? AV_PIX_FMT_YUV420P10LE : AV_PIX_FMT_YUV420P;
    m_normalizeSws = sws_getCachedContext(m_normalizeSws, src->width, src->height, format, src->width, src->height,
                                          target, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!m_normalizeSws)
        return nullptr;
    AVFrame *out = av_frame_alloc();
    if (!out)
        return nullptr;
    out->format = target;
    out->width = src->width;
    out->height = src->height;
    if (av_frame_get_buffer(out, 32) < 0
        || sws_scale(m_normalizeSws, src->data, src->linesize, 0, src->height, out->data, out->linesize) <= 0) {
        av_frame_free(&out);
        return nullptr;
    }
    if (rgba && !m_alphaMode.isEmpty() && (descriptor->flags & AV_PIX_FMT_FLAG_ALPHA)) {
        // Interpret Footage > Alpha Channel: opaque, inverted, or colors
        // that were stored multiplied by alpha, divided back out.
        const int mode = m_alphaMode == "ignore" ? 0 : m_alphaMode == "invert" ? 1 : 2;
        for (int y = 0; y < out->height; ++y) {
            uint8_t *row = out->data[0] + size_t(y) * size_t(out->linesize[0]);
            for (int x = 0; x < out->width; ++x) {
                uint8_t *px = row + x * 4;
                if (mode == 0) {
                    px[3] = 255;
                } else if (mode == 1) {
                    px[3] = uint8_t(255 - px[3]);
                } else if (px[3] > 0 && px[3] < 255) {
                    for (int c = 0; c < 3; ++c)
                        px[c] = uint8_t(std::min(255, (px[c] * 255 + px[3] / 2) / px[3]));
                }
            }
        }
    }
    result->format = rgba ? VideoFrame::RGBA : target == AV_PIX_FMT_YUV420P ? VideoFrame::YUV420P : VideoFrame::YUV420P16;
    result->bits = target == AV_PIX_FMT_YUV420P12LE ? 12 : target == AV_PIX_FMT_YUV420P10LE ? 10 : 8;
    result->fullRange = rgba ? true : result->fullRange;
    if (rgba)
        result->transfer = VideoFrame::Sdr;
    result->frame = shared(out);
    return result;
}

float VideoFrame::sampleScale() const
{
    if (format == YUV420P16)
        return 65535.0f / float((1 << bits) - 1);
    if (format == P010)
        return 65535.0f / (1023.0f * 64.0f);
    return 1.0f;
}

namespace hdr {

namespace {
float pqToNits(float e)
{
    constexpr float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    const float p = std::pow(std::clamp(e, 0.0f, 1.0f), 1.0f / m2);
    return 10000.0f * std::pow(std::max(p - c1, 0.0f) / (c2 - c3 * p), 1.0f / m1);
}
float hlgToScene(float e)
{
    constexpr float a = 0.17883277f, b = 0.28466892f, c = 0.55991073f;
    e = std::clamp(e, 0.0f, 1.0f);
    return e <= 0.5f ? e * e / 3.0f : (std::exp((e - c) / a) + b) / 12.0f;
}
}

void toSdr(float rgb[3], int transfer, const ToneMap &map)
{
    if (transfer >= colorpipe::SLog3) {
        colorpipe::logToSdr(rgb, transfer);
        return;
    }
    // Project Settings > HDR Graphics White: the nits sequence white is.
    const float kReferenceWhite = std::clamp(colorpipe::options().hdrWhite.load(), 50.0f, 1000.0f);
    float l[3];
    if (transfer == VideoFrame::Pq) {
        for (int i = 0; i < 3; ++i)
            l[i] = pqToNits(rgb[i]) / kReferenceWhite;
    } else {
        // HLG: scene light through the BT.2100 OOTF for a 1000 nit display
        // (system gamma 1.2).
        for (int i = 0; i < 3; ++i)
            l[i] = hlgToScene(rgb[i]);
        const float y = 0.2627f * l[0] + 0.6780f * l[1] + 0.0593f * l[2];
        const float gain = kPeak * std::pow(std::max(y, 1e-6f), 0.2f) / kReferenceWhite;
        for (float &v : l)
            v *= gain;
    }
    // Rec. 2020 primaries to Rec. 709, in linear light.
    float c[3] = {1.6605f * l[0] - 0.5876f * l[1] - 0.0728f * l[2],
                  -0.1246f * l[0] + 1.1329f * l[1] - 0.0083f * l[2],
                  -0.0182f * l[0] - 0.1006f * l[1] + 1.1187f * l[2]};
    if (map.gamutCompress) {
        // Out of gamut (a channel below zero): toward the color's own
        // luma, landing a little inside the Rec. 709 edge so the
        // weakest channel keeps a trace of itself.
        const float y = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        const float mn = std::min({c[0], c[1], c[2]});
        if (mn < 0 && y > 0) {
            const float t = 0.92f * y / (y - mn);
            for (float &v : c)
                v = y + (v - y) * t;
        }
    }
    // SDR Conform: brightness as a gain, contrast as a power around mid grey.
    for (float &v : c) {
        v = std::max(v, 0.0f) * map.gain;
        if (map.contrast != 0)
            v = 0.18f * std::pow(v / 0.18f, 1.0f + map.contrast);
    }
    if (map.method == ToneMap::Filmic) {
        // A filmic curve on each channel (Narkowicz's ACES fit): a toe, a
        // shoulder, and bright colors run toward white.
        for (float &v : c) {
            const float x = v * 0.6f;
            v = x * (2.51f * x + 0.03f) / (x * (2.43f * x + 0.59f) + 0.14f);
        }
    } else if (map.method == ToneMap::Neutral) {
        // Highlights roll off on the brightest channel, so hues hold: linear
        // up to the knee, then an extended Reinhard curve that reaches 1 at
        // the peak.
        const float knee = std::clamp(map.knee, 0.3f, 0.98f);
        const float white = std::max(1.01f, (kPeak / kReferenceWhite - knee) / (1.0f - knee));
        const float m = std::max({c[0], c[1], c[2]});
        if (m > knee) {
            const float u = (m - knee) / (1.0f - knee);
            const float mapped = knee + (1.0f - knee) * u * (1.0f + u / (white * white)) / (1.0f + u);
            for (float &v : c)
                v *= mapped / m;
        }
    } // Clip: whatever passes white is cut there.
    if (map.highlightSat < 1 && map.method != ToneMap::Clip) {
        // Highlight Saturation: the rolled-off top end toward white.
        const float knee = std::clamp(map.knee, 0.3f, 0.98f);
        const float m = std::max({c[0], c[1], c[2]});
        const float w = std::clamp((m - knee) / (1.0f - knee), 0.0f, 1.0f);
        const float keep = 1 - (1 - std::max(map.highlightSat, 0.0f)) * w * w * (3 - 2 * w);
        const float y = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        for (float &v : c)
            v = y + (v - y) * keep;
    }
    // Display-referred Rec. 709 (BT.1886, gamma 2.4).
    for (int i = 0; i < 3; ++i)
        rgb[i] = std::pow(std::clamp(c[i], 0.0f, 1.0f), 1.0f / 2.4f);
}

}

QImage VideoFrame::toImage(QSize maxSize, const hdr::ToneMap &map) const
{
    if (!frame)
        return {};
    QSize target = display.isValid() ? display : QSize(width, height);
    if (maxSize.isValid() && (target.width() > maxSize.width() || target.height() > maxSize.height()))
        target = target.scaled(maxSize, Qt::KeepAspectRatio);
    target = target.expandedTo(QSize(2, 2));
    const QSize scaled = (rotation == 90 || rotation == 270) ? target.transposed() : target;
    const AVPixelFormat source = format == RGBA ? AV_PIX_FMT_RGBA : format == NV12 ? AV_PIX_FMT_NV12
                               : format == P010 ? AV_PIX_FMT_P010LE
                               : format == YUV420P16 ? (bits == 12 ? AV_PIX_FMT_YUV420P12LE : AV_PIX_FMT_YUV420P10LE)
                               : AV_PIX_FMT_YUV420P;
    // HDR goes through 16-bit R'G'B' so tone mapping starts from the full
    // precision, then down to 8 bits after it.
    const bool toneMap = transfer != Sdr && format != RGBA;
    SwsContext *sws = sws_getContext(width, height, source, scaled.width(), scaled.height(),
                                     toneMap ? AV_PIX_FMT_RGBA64LE : AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!sws)
        return {};
    if (format != RGBA) {
        const int *coefficients = sws_getCoefficients(colorspace == 601 ? SWS_CS_ITU601 : colorspace == 2020 ? SWS_CS_BT2020 : SWS_CS_ITU709);
        sws_setColorspaceDetails(sws, coefficients, fullRange ? 1 : 0, sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
    }
    QImage image(scaled, toneMap ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
    uint8_t *planes[4] = {image.bits(), nullptr, nullptr, nullptr};
    int strides[4] = {int(image.bytesPerLine()), 0, 0, 0};
    sws_scale(sws, frame->data, frame->linesize, 0, height, planes, strides);
    sws_freeContext(sws);
    if (toneMap) {
        QImage sdr(image.size(), QImage::Format_RGBA8888);
        for (int y = 0; y < image.height(); ++y) {
            const quint16 *in = reinterpret_cast<const quint16 *>(image.constScanLine(y));
            uchar *out = sdr.scanLine(y);
            for (int x = 0; x < image.width(); ++x, in += 4, out += 4) {
                float rgb[3] = {in[0] / 65535.0f, in[1] / 65535.0f, in[2] / 65535.0f};
                hdr::toSdr(rgb, transfer, map);
                out[0] = uchar(std::lround(rgb[0] * 255));
                out[1] = uchar(std::lround(rgb[1] * 255));
                out[2] = uchar(std::lround(rgb[2] * 255));
                out[3] = 255;
            }
        }
        image = sdr;
    }
    if (rotation)
        image = image.transformed(QTransform().rotate(rotation));
    return image;
}

QImage VideoDecoder::convert(const AVFrame *frame, qint64 us, QSize maxSize)
{
    QSize target = m_display;
    if (maxSize.isValid() && (target.width() > maxSize.width() || target.height() > maxSize.height()))
        target = target.scaled(maxSize, Qt::KeepAspectRatio);
    target = target.expandedTo(QSize(2, 2));
    if (us == m_imageUs && target == m_imageSize && !m_image.isNull())
        return m_image;
    if (frame->width <= 0 || frame->height <= 0 || frame->format < 0)
        return m_image;

    // HDR thumbnails and monitor stills get the same tone mapping as the
    // renderers, rather than looking washed out.
    if (frame->color_trc == AVCOL_TRC_SMPTE2084 || frame->color_trc == AVCOL_TRC_ARIB_STD_B67) {
        if (const VideoFramePtr normalized = normalize()) {
            const QImage image = normalized->toImage(target).convertToFormat(QImage::Format_ARGB32);
            if (!image.isNull()) {
                m_image = image;
                m_imageUs = us;
                m_imageSize = target;
            }
        }
        return m_image;
    }
    const QSize scaled = (m_rotation == 90 || m_rotation == 270) ? target.transposed() : target;
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
    constexpr AVPixelFormat outFormat = AV_PIX_FMT_BGRA;
#else
    constexpr AVPixelFormat outFormat = AV_PIX_FMT_ARGB;
#endif
    m_sws = sws_getCachedContext(m_sws, frame->width, frame->height, AVPixelFormat(frame->format), scaled.width(),
                                 scaled.height(), outFormat, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!m_sws)
        return m_image;
    QImage image(scaled, QImage::Format_ARGB32);
    if (image.isNull())
        return m_image;
    uint8_t *planes[4] = {image.bits(), nullptr, nullptr, nullptr};
    int strides[4] = {int(image.bytesPerLine()), 0, 0, 0};
    if (sws_scale(m_sws, frame->data, frame->linesize, 0, frame->height, planes, strides) <= 0)
        return m_image;
    if (m_rotation)
        image = image.transformed(QTransform().rotate(m_rotation));

    m_image = image;
    m_imageUs = us;
    m_imageSize = target;
    return m_image;
}
