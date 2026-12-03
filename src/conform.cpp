#include "conform.h"

#include "ffmpeg.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QSet>
#include "parallel.h"

#include <QThread>
#include <QThreadPool>
#include <QtEndian>
#include <cstring>
#include <vector>

namespace conform {
namespace {

QMutex mutex;
bool nextTo = false;
QString folder;
QSet<QString> running;

QThreadPool *pool()
{
    static QThreadPool *p = [] {
        auto *created = new QThreadPool;
        created->setMaxThreadCount(1); // one at a time, behind playback
        created->setThreadPriority(QThread::LowPriority);
        return created;
    }();
    return p;
}

// A WAVE file's "pcro" chunk payload: the media's size and modification time.
QByteArray stamp(const QFileInfo &media)
{
    QByteArray out(16, '\0');
    qToLittleEndian<qint64>(media.size(), out.data());
    qToLittleEndian<qint64>(media.lastModified().toMSecsSinceEpoch(), out.data() + 8);
    return out;
}

void put16(QByteArray &b, quint16 v) { char c[2]; qToLittleEndian(v, c); b.append(c, 2); }
void put32(QByteArray &b, quint32 v) { char c[4]; qToLittleEndian(v, c); b.append(c, 4); }

// RIFF/WAVE header up to the data chunk's size field: fmt (extensible,
// IEEE float), then the stamp.
QByteArray header(int channels, int rate, quint64 mask, const QByteArray &mark, quint32 dataBytes)
{
    QByteArray b;
    b.append("RIFF", 4);
    put32(b, 4 + (8 + 40) + (8 + 16) + 8 + dataBytes);
    b.append("WAVE", 4);
    b.append("fmt ", 4);
    put32(b, 40);
    put16(b, 0xFFFE);
    put16(b, quint16(channels));
    put32(b, quint32(rate));
    put32(b, quint32(rate * channels * 4));
    put16(b, quint16(channels * 4));
    put16(b, 32);
    put16(b, 22);
    put16(b, 32);
    put32(b, quint32(mask));
    static const unsigned char floatGuid[16] = {3, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71};
    b.append(reinterpret_cast<const char *>(floatGuid), 16);
    b.append("pcro", 4);
    put32(b, 16);
    b.append(mark);
    b.append("data", 4);
    put32(b, dataBytes);
    return b;
}

} // namespace

void setOptions(bool nextToMedia, const QString &cacheFolder)
{
    QMutexLocker lock(&mutex);
    nextTo = nextToMedia;
    folder = cacheFolder;
}

bool enabled()
{
    QMutexLocker lock(&mutex);
    return nextTo || !folder.isEmpty();
}

QString fileFor(const QString &path, int rate)
{
    QMutexLocker lock(&mutex);
    if (nextTo && QFileInfo(QFileInfo(path).absolutePath()).isWritable())
        return path + (rate == 48000 ? QString() : "." + QString::number(rate)) + ".cfa";
    if (folder.isEmpty())
        return {};
    return folder + "/conformed/" + QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex().left(24) + "-"
         + QString::number(rate) + ".cfa";
}

QString ready(const QString &path, int rate)
{
    const QString file = fileFor(path, rate);
    if (file.isEmpty())
        return {};
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly))
        return {};
    const QByteArray head = in.read(84);
    if (head.size() < 84 || !head.startsWith("RIFF") || head.mid(8, 4) != "WAVE" || head.mid(60, 4) != "pcro"
        || head.mid(68, 16) != stamp(QFileInfo(path)))
        return {};
    return file;
}

bool make(const QString &path, int rate, const QString &out)
{
    AVFormatContext *format = nullptr;
    if (avformat_open_input(&format, path.toUtf8().constData(), nullptr, nullptr) < 0)
        return false;
    bool ok = false;
    AVCodecContext *codec = nullptr;
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    SwrContext *swr = nullptr;
    AVChannelLayout layout{};
    QFile file(out + ".part");
    do {
        if (avformat_find_stream_info(format, nullptr) < 0)
            break;
        const AVCodec *decoder = nullptr;
        const int index = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, &decoder, 0);
        if (index < 0 || !decoder)
            break;
        for (unsigned i = 0; i < format->nb_streams; ++i)
            if (int(i) != index)
                format->streams[i]->discard = AVDISCARD_ALL;
        const AVStream *stream = format->streams[index];
        const qint64 startPts = stream->start_time != AV_NOPTS_VALUE ? stream->start_time : 0;
        codec = avcodec_alloc_context3(decoder);
        if (!codec || avcodec_parameters_to_context(codec, stream->codecpar) < 0)
            break;
        codec->pkt_timebase = stream->time_base;
        if (avcodec_open2(codec, decoder, nullptr) < 0 || !packet || !frame)
            break;
        // WAVE sizes are 32-bit: leave anything longer to the decoder.
        const int channels = codec->ch_layout.nb_channels;
        if (channels <= 0 || (format->duration > 0 && double(format->duration) / AV_TIME_BASE * rate * channels * 4 > 4.0e9))
            break;
        QDir().mkpath(QFileInfo(out).absolutePath());
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            break;
        quint64 mask = codec->ch_layout.order == AV_CHANNEL_ORDER_NATIVE ? codec->ch_layout.u.mask : 0;
        const QByteArray mark = stamp(QFileInfo(path));
        file.write(header(channels, rate, mask, mark, 0));

        qint64 written = 0;    // frames written
        qint64 skip = 0;       // frames to drop (audio before the media's start)
        bool positioned = false, failed = false;
        std::vector<float> buffer;
        auto convert = [&](const AVFrame *in) {
            const int capacity = swr_get_out_samples(swr, in ? in->nb_samples : 0);
            if (capacity <= 0)
                return;
            buffer.resize(size_t(capacity) * size_t(channels));
            uint8_t *dst[1] = {reinterpret_cast<uint8_t *>(buffer.data())};
            int got = in ? swr_convert(swr, dst, capacity, const_cast<const uint8_t **>(in->extended_data), in->nb_samples)
                         : swr_convert(swr, dst, capacity, nullptr, 0);
            int from = 0;
            if (skip > 0 && got > 0) {
                from = int(qMin<qint64>(skip, got));
                skip -= from;
            }
            if (got > from) {
                const qint64 bytes = qint64(got - from) * channels * 4;
                if (file.write(reinterpret_cast<const char *>(buffer.data() + size_t(from) * size_t(channels)), bytes) != bytes)
                    failed = true;
                written += got - from;
            }
        };
        auto take = [&]() {
            if (!swr) {
                av_channel_layout_copy(&layout, &frame->ch_layout);
                if (layout.nb_channels != channels
                    || swr_alloc_set_opts2(&swr, &layout, AV_SAMPLE_FMT_FLT, rate, &layout, AVSampleFormat(frame->format),
                                           frame->sample_rate, 0, nullptr) < 0
                    || swr_init(swr) < 0) {
                    failed = true;
                    return;
                }
            } else if (frame->ch_layout.nb_channels != channels) {
                failed = true; // a layout change mid-stream: leave it to the decoder
                return;
            }
            if (!positioned) {
                positioned = true;
                qint64 pts = frame->best_effort_timestamp != AV_NOPTS_VALUE ? frame->best_effort_timestamp : frame->pts;
                if (pts != AV_NOPTS_VALUE) {
                    const qint64 us = av_rescale_q(pts - startPts, stream->time_base, AV_TIME_BASE_Q);
                    const qint64 offset = av_rescale(us, rate, 1'000'000);
                    if (offset > 0) {
                        const std::vector<float> silence(size_t(offset) * size_t(channels), 0.f);
                        file.write(reinterpret_cast<const char *>(silence.data()), qint64(silence.size()) * 4);
                        written += offset;
                    } else {
                        skip = -offset;
                    }
                }
            }
            convert(frame);
        };
        bool inputDone = false;
        for (;;) {
            const int result = avcodec_receive_frame(codec, frame);
            if (result == 0) {
                if (frame->sample_rate > 0)
                    take();
                av_frame_unref(frame);
                if (failed)
                    break;
                continue;
            }
            if (result == AVERROR_EOF)
                break;
            if (result != AVERROR(EAGAIN) || inputDone) {
                if (inputDone)
                    break;
                continue;
            }
            if (av_read_frame(format, packet) < 0) {
                avcodec_send_packet(codec, nullptr);
                inputDone = true;
                continue;
            }
            if (packet->stream_index == index)
                avcodec_send_packet(codec, packet);
            av_packet_unref(packet);
        }
        if (failed || !swr)
            break;
        convert(nullptr);
        const qint64 dataBytes = written * channels * 4;
        if (failed || dataBytes <= 0 || dataBytes > 0xFFFFFF00LL)
            break;
        file.seek(0);
        file.write(header(channels, rate, mask, mark, quint32(dataBytes)));
        file.close();
        QFile::remove(out);
        ok = file.rename(out);
    } while (false);
    if (!ok && file.exists())
        file.remove();
    av_channel_layout_uninit(&layout);
    swr_free(&swr);
    av_frame_free(&frame);
    av_packet_free(&packet);
    if (codec)
        avcodec_free_context(&codec);
    avformat_close_input(&format);
    return ok;
}

void request(const QString &path, int rate)
{
    const QString out = fileFor(path, rate);
    if (out.isEmpty())
        return;
    const QString key = out;
    {
        QMutexLocker lock(&mutex);
        if (running.contains(key))
            return;
        running.insert(key);
    }
    pool()->start([path, rate, out, key] {
        becomeBackgroundThread();
        if (ready(path, rate).isEmpty())
            make(path, rate, out);
        QMutexLocker lock(&mutex);
        running.remove(key);
    });
}

void waitForAll()
{
    pool()->waitForDone();
}

} // namespace conform
