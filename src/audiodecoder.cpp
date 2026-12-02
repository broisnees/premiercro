#include "audiodecoder.h"

#include <algorithm>
#include <cmath>
#include <cstring>

AudioDecoder::AudioDecoder(const QString &path, int sampleRate)
    : m_rate(sampleRate)
{
    if (avformat_open_input(&m_format, path.toUtf8().constData(), nullptr, nullptr) < 0) {
        m_format = nullptr;
        return;
    }
    if (avformat_find_stream_info(m_format, nullptr) < 0)
        return;
    const AVCodec *decoder = nullptr;
    m_stream = av_find_best_stream(m_format, AVMEDIA_TYPE_AUDIO, -1, -1, &decoder, 0);
    if (m_stream < 0 || !decoder)
        return;
    for (unsigned i = 0; i < m_format->nb_streams; ++i)
        if (int(i) != m_stream)
            m_format->streams[i]->discard = AVDISCARD_ALL;

    const AVStream *stream = m_format->streams[m_stream];
    m_timeBase = stream->time_base;
    m_startPts = stream->start_time != AV_NOPTS_VALUE ? stream->start_time : 0;

    m_codec = avcodec_alloc_context3(decoder);
    if (!m_codec || avcodec_parameters_to_context(m_codec, stream->codecpar) < 0)
        return;
    m_codec->pkt_timebase = stream->time_base;
    if (avcodec_open2(m_codec, decoder, nullptr) < 0)
        return;
    m_packet = av_packet_alloc();
    m_frame = av_frame_alloc();
    m_open = m_packet && m_frame;
}

AudioDecoder::~AudioDecoder()
{
    swr_free(&m_swr);
    av_channel_layout_uninit(&m_swrLayout);
    av_frame_free(&m_frame);
    av_packet_free(&m_packet);
    if (m_codec)
        avcodec_free_context(&m_codec);
    if (m_format)
        avformat_close_input(&m_format);
}

void AudioDecoder::seek(qint64 sample)
{
    const qint64 us = av_rescale(qMax<qint64>(0, sample), 1'000'000, m_rate);
    const qint64 target = av_rescale_q(us, AV_TIME_BASE_Q, m_timeBase) + m_startPts;
    if (av_seek_frame(m_format, m_stream, target, AVSEEK_FLAG_BACKWARD) < 0)
        av_seek_frame(m_format, m_stream, target, AVSEEK_FLAG_BACKWARD | AVSEEK_FLAG_ANY);
    avcodec_flush_buffers(m_codec);
    if (m_swr) {
        swr_close(m_swr);
        swr_init(m_swr);
    }
    m_fifo.clear();
    m_head = 0;
    m_fifoStart = sample;
    m_floor = sample;
    m_positioned = false;
    m_inputDone = m_eof = false;
}

bool AudioDecoder::setUpResampler(const AVFrame *frame)
{
    AVChannelLayout layout{};
    if (frame->ch_layout.nb_channels > 0 && frame->ch_layout.order != AV_CHANNEL_ORDER_UNSPEC)
        av_channel_layout_copy(&layout, &frame->ch_layout);
    else
        av_channel_layout_default(&layout, qMax(1, frame->ch_layout.nb_channels > 0 ? frame->ch_layout.nb_channels
                                                                                     : m_codec->ch_layout.nb_channels));

    const bool same = m_swr && m_swrFormat == frame->format && m_swrRate == frame->sample_rate
                      && av_channel_layout_compare(&layout, &m_swrLayout) == 0;
    if (same) {
        av_channel_layout_uninit(&layout);
        return true;
    }

    swr_free(&m_swr);
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    if (swr_alloc_set_opts2(&m_swr, &stereo, AV_SAMPLE_FMT_FLT, m_rate, &layout, AVSampleFormat(frame->format),
                            frame->sample_rate, 0, nullptr) < 0
        || swr_init(m_swr) < 0) {
        swr_free(&m_swr);
        av_channel_layout_uninit(&layout);
        return false;
    }
    av_channel_layout_uninit(&m_swrLayout);
    m_swrLayout = layout;
    m_swrFormat = frame->format;
    m_swrRate = frame->sample_rate;
    return true;
}

void AudioDecoder::append(const AVFrame *frame)
{
    const int capacity = frame ? swr_get_out_samples(m_swr, frame->nb_samples) : swr_get_out_samples(m_swr, 0);
    if (capacity <= 0)
        return;
    const size_t old = m_fifo.size();
    m_fifo.resize(old + size_t(capacity) * 2);
    uint8_t *out[1] = {reinterpret_cast<uint8_t *>(m_fifo.data() + old)};
    const int got = frame ? swr_convert(m_swr, out, capacity, const_cast<const uint8_t **>(frame->extended_data),
                                        frame->nb_samples)
                          : swr_convert(m_swr, out, capacity, nullptr, 0);
    m_fifo.resize(old + size_t(qMax(0, got)) * 2);
}

bool AudioDecoder::decodeMore()
{
    for (int guard = 0; guard < 10'000; ++guard) {
        int result = avcodec_receive_frame(m_codec, m_frame);
        if (result == 0) {
            if (m_frame->sample_rate > 0 && setUpResampler(m_frame)) {
                if (!m_positioned) {
                    qint64 pts = m_frame->best_effort_timestamp;
                    if (pts == AV_NOPTS_VALUE)
                        pts = m_frame->pts;
                    if (pts != AV_NOPTS_VALUE) {
                        const qint64 us = av_rescale_q(pts - m_startPts, m_timeBase, AV_TIME_BASE_Q);
                        m_fifoStart = av_rescale(us, m_rate, 1'000'000);
                    }
                    m_positioned = true;
                }
                append(m_frame);
            }
            av_frame_unref(m_frame);
            return true;
        }
        if (result == AVERROR_EOF) {
            if (m_swr && m_positioned)
                append(nullptr);
            m_eof = true;
            return false;
        }
        if (result != AVERROR(EAGAIN)) {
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
        if (m_packet->stream_index == m_stream)
            avcodec_send_packet(m_codec, m_packet);
        av_packet_unref(m_packet);
    }
    m_eof = true;
    return false;
}

void AudioDecoder::read(qint64 sample, int frames, float *out)
{
    std::memset(out, 0, sizeof(float) * size_t(frames) * 2);
    if (!m_open || frames <= 0)
        return;

    const qint64 end = m_fifoStart + available();
    const bool fresh = !m_positioned && m_fifo.empty() && !m_eof && m_floor == 0 && sample != 0;
    if (fresh || sample < m_floor || sample > end + m_rate)
        seek(sample);

    for (int i = 0; i < 100'000 && !m_eof && (!m_positioned || m_fifoStart + available() < sample + frames); ++i)
        if (!decodeMore())
            break;

    const qint64 have = available();
    const float *data = m_fifo.data() + m_head * 2;
    const qint64 from = qMax(sample, m_fifoStart);
    const qint64 to = qMin(sample + frames, m_fifoStart + have);
    if (to > from)
        std::memcpy(out + (from - sample) * 2, data + (from - m_fifoStart) * 2, sizeof(float) * size_t(to - from) * 2);

    // Drop what is behind the read position so the buffer stays small during
    // playback, and remember that it's gone.
    if (m_positioned && sample > m_fifoStart) {
        const qint64 drop = qMin(sample - m_fifoStart, have);
        m_head += drop;
        m_fifoStart += drop;
        m_floor = qMax(m_floor, m_fifoStart);
        if (m_head > 65536) {
            m_fifo.erase(m_fifo.begin(), m_fifo.begin() + m_head * 2);
            m_head = 0;
        }
    }
}
