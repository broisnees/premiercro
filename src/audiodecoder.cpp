#include "audiodecoder.h"

#include "conform.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <atomic>
#include <mutex>

namespace {
std::mutex mixdownMutex;
QString mixdownType = QStringLiteral("all");
std::atomic<int> mixdownGeneration{0};
}

AudioDecoder::AudioDecoder(const QString &path, int sampleRate, int channels, bool raw)
    : m_rate(sampleRate), m_out(raw ? std::clamp(channels, 1, 32) : channels == 6 ? 6 : 2), m_raw(raw)
{
    // Compressed audio conformed earlier reads from its .cfa instead (a
    // stereo fold, so 5.1 reads decode the media itself).
    const QString conformed = m_out == 2 ? conform::ready(path, sampleRate) : QString();
    m_conformed = !conformed.isEmpty();
    const QString file = m_conformed ? conformed : path;
    if (avformat_open_input(&m_format, file.toUtf8().constData(), nullptr, nullptr) < 0) {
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
    // Anything but plain PCM gets conformed in the background for next time.
    const bool pcm = m_codec->codec_id >= AV_CODEC_ID_PCM_S16LE && m_codec->codec_id < AV_CODEC_ID_ADPCM_IMA_QT;
    if (m_open && m_out == 2 && !m_conformed && !pcm && conform::enabled())
        conform::request(path, sampleRate);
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

    const int generation = mixdownGeneration.load();
    const bool same = m_swr && m_swrFormat == frame->format && m_swrRate == frame->sample_rate
                      && av_channel_layout_compare(&layout, &m_swrLayout) == 0 && m_swrMixdown == generation
                      && m_swrPick == m_pick && m_swrPickRight == m_pickRight && m_swrSurround == m_surround;
    if (same) {
        av_channel_layout_uninit(&layout);
        return true;
    }

    swr_free(&m_swr);
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    std::vector<double> matrix;
    const bool surround = m_surround && layout.nb_channels >= 6 && !m_raw && m_pick < 0;
    if (surround) {
        // The first six channels read as 5.1, the rest left out: as they
        // are onto a 5.1 bus, or folded to stereo by the mixdown type.
        const int n = layout.nb_channels;
        if (m_out == 6) {
            stereo = AV_CHANNEL_LAYOUT_5POINT1;
            matrix.assign(size_t(n) * 6, 0.0);
            for (int i = 0; i < 6; ++i)
                matrix[size_t(i) * n + i] = 1.0;
        } else {
            const AVChannelLayout six = AV_CHANNEL_LAYOUT_5POINT1;
            const std::vector<double> fold = mixdownMatrix(six, mixdown());
            matrix.assign(size_t(n) * 2, 0.0);
            for (int row = 0; row < 2; ++row)
                for (int i = 0; i < 6; ++i)
                    matrix[size_t(row) * n + i] = fold[size_t(row) * 6 + i];
        }
    } else if (m_raw) {
        // Source channel i to output i.
        av_channel_layout_default(&stereo, m_out);
        matrix.assign(size_t(layout.nb_channels) * m_out, 0.0);
        for (int i = 0; i < std::min(m_out, layout.nb_channels); ++i)
            matrix[size_t(i) * layout.nb_channels + i] = 1.0;
    } else if (m_out == 6) {
        // libswresample's own mapping between layouts; stereo lands on L and R.
        stereo = AV_CHANNEL_LAYOUT_5POINT1;
    } else if (m_pick >= 0 && m_pick < layout.nb_channels) {
        // The picked channel, at full level, on both sides; or a pair, one
        // to each side.
        matrix.assign(size_t(layout.nb_channels) * 2, 0.0);
        const int right = m_pickRight >= 0 && m_pickRight < layout.nb_channels ? m_pickRight : m_pick;
        matrix[size_t(m_pick)] = 1.0;
        matrix[size_t(layout.nb_channels + right)] = 1.0;
    } else {
        matrix = mixdownMatrix(layout, mixdown());
    }
    if (swr_alloc_set_opts2(&m_swr, &stereo, AV_SAMPLE_FMT_FLT, m_rate, &layout, AVSampleFormat(frame->format),
                            frame->sample_rate, 0, nullptr) < 0
        || (!matrix.empty() && swr_set_matrix(m_swr, matrix.data(), layout.nb_channels) < 0)
        || swr_init(m_swr) < 0) {
        swr_free(&m_swr);
        av_channel_layout_uninit(&layout);
        return false;
    }
    av_channel_layout_uninit(&m_swrLayout);
    m_swrLayout = layout;
    m_swrFormat = frame->format;
    m_swrRate = frame->sample_rate;
    m_swrMixdown = generation;
    m_swrPick = m_pick;
    m_swrPickRight = m_pickRight;
    m_swrSurround = m_surround;
    return true;
}

void AudioDecoder::setSurround(bool on)
{
    if (on == m_surround)
        return;
    m_surround = on;
    if (m_open)
        seek(m_fifoStart);
}

void AudioDecoder::setPick(int channel, int right)
{
    if (channel == m_pick && right == m_pickRight)
        return;
    m_pick = channel;
    m_pickRight = right;
    // What's buffered was folded the old way: decode it again.
    if (m_open)
        seek(m_fifoStart);
}

void AudioDecoder::setMixdown(const QString &type)
{
    std::lock_guard lock(mixdownMutex);
    if (mixdownType == type)
        return;
    mixdownType = type;
    ++mixdownGeneration;
}

QString AudioDecoder::mixdown()
{
    std::lock_guard lock(mixdownMutex);
    return mixdownType;
}

// Premiere's four folds: the front three always, the surrounds and the LFE
// when asked for, each at -3 dB into its side (the center and LFE into
// both). Rows are scaled down together so a full-scale 5.1 can't clip.
std::vector<double> AudioDecoder::mixdownMatrix(const AVChannelLayout &layout, const QString &type)
{
    const int n = layout.nb_channels;
    if (n <= 2)
        return {};
    const bool rear = type == "frontRear" || type == "all", lfe = type == "frontLfe" || type == "all";
    const double half = M_SQRT1_2;
    std::vector<double> m(size_t(n) * 2, 0.0);
    for (int i = 0; i < n; ++i) {
        const AVChannel channel = av_channel_layout_channel_from_index(&layout, unsigned(i));
        double left = 0, right = 0;
        switch (channel) {
        case AV_CHAN_FRONT_LEFT: case AV_CHAN_FRONT_LEFT_OF_CENTER: case AV_CHAN_WIDE_LEFT: left = 1; break;
        case AV_CHAN_FRONT_RIGHT: case AV_CHAN_FRONT_RIGHT_OF_CENTER: case AV_CHAN_WIDE_RIGHT: right = 1; break;
        case AV_CHAN_FRONT_CENTER: left = right = half; break;
        case AV_CHAN_LOW_FREQUENCY: case AV_CHAN_LOW_FREQUENCY_2: left = right = lfe ? half : 0; break;
        case AV_CHAN_BACK_LEFT: case AV_CHAN_SIDE_LEFT: case AV_CHAN_SURROUND_DIRECT_LEFT: left = rear ? half : 0; break;
        case AV_CHAN_BACK_RIGHT: case AV_CHAN_SIDE_RIGHT: case AV_CHAN_SURROUND_DIRECT_RIGHT: right = rear ? half : 0; break;
        case AV_CHAN_BACK_CENTER: left = right = rear ? 0.5 : 0; break;
        default:
            // Unnamed channels (an unknown order): odd ones left, even right.
            if (layout.order != AV_CHANNEL_ORDER_NATIVE && layout.order != AV_CHANNEL_ORDER_CUSTOM)
                (i % 2 ? right : left) = i < 2 ? 1 : (rear ? half : 0);
            break;
        }
        m[size_t(i)] = left;
        m[size_t(n + i)] = right;
    }
    double sum = 0;
    for (int row = 0; row < 2; ++row) {
        double s = 0;
        for (int i = 0; i < n; ++i)
            s += m[size_t(row * n + i)];
        sum = std::max(sum, s);
    }
    if (sum > 1)
        for (double &v : m)
            v /= sum;
    return m;
}

void AudioDecoder::append(const AVFrame *frame)
{
    const int capacity = frame ? swr_get_out_samples(m_swr, frame->nb_samples) : swr_get_out_samples(m_swr, 0);
    if (capacity <= 0)
        return;
    const size_t old = m_fifo.size();
    m_fifo.resize(old + size_t(capacity) * m_out);
    uint8_t *out[1] = {reinterpret_cast<uint8_t *>(m_fifo.data() + old)};
    const int got = frame ? swr_convert(m_swr, out, capacity, const_cast<const uint8_t **>(frame->extended_data),
                                        frame->nb_samples)
                          : swr_convert(m_swr, out, capacity, nullptr, 0);
    m_fifo.resize(old + size_t(qMax(0, got)) * m_out);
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
    std::memset(out, 0, sizeof(float) * size_t(frames) * m_out);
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
    const float *data = m_fifo.data() + m_head * m_out;
    const qint64 from = qMax(sample, m_fifoStart);
    const qint64 to = qMin(sample + frames, m_fifoStart + have);
    if (to > from)
        std::memcpy(out + (from - sample) * m_out, data + (from - m_fifoStart) * m_out, sizeof(float) * size_t(to - from) * m_out);

    // Drop what is behind the read position so the buffer stays small during
    // playback, and remember that it's gone.
    if (m_positioned && sample > m_fifoStart) {
        const qint64 drop = qMin(sample - m_fifoStart, have);
        m_head += drop;
        m_fifoStart += drop;
        m_floor = qMax(m_floor, m_fifoStart);
        if (m_head > 65536) {
            m_fifo.erase(m_fifo.begin(), m_fifo.begin() + m_head * m_out);
            m_head = 0;
        }
    }
}
