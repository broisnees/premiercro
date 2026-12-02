#include "videodecoder.h"

#include <QThread>
#include <QTransform>

namespace {
// Jumping further ahead than this seeks rather than decoding every frame.
constexpr qint64 kForwardDecodeLimitUs = 3'000'000;
constexpr int kMaxFramesPerRequest = 20'000;
}

VideoDecoder::VideoDecoder(const QString &path, bool hardware)
    : m_path(path)
{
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

    const AVCodecParameters *par = stream->codecpar;
    double width = par->width;
    const AVRational sar = av_guess_sample_aspect_ratio(m_format, const_cast<AVStream *>(stream), nullptr);
    if (sar.num > 0 && sar.den > 0)
        width = width * sar.num / sar.den;
    m_display = QSize(qMax(2, int(width + 0.5)), qMax(2, par->height));
    if (m_rotation == 90 || m_rotation == 270)
        m_display.transpose();

    const QString demuxer = QString::fromUtf8(m_format->iformat->name);
    m_still = demuxer.startsWith("image2") || demuxer.endsWith("_pipe") || stream->nb_frames == 1;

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
        m_codec->thread_count = qBound(1, QThread::idealThreadCount(), 8);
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
