#include "mediainfo.h"

#include "imageseq.h"
#include "rawsdk.h"

#include <atomic>

#include "ffmpeg.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QScopeGuard>

#include <cmath>
#include <numeric>

static QMutex sizesMutex;
static QHash<QString, QSize> sizes;
static QHash<QString, QString> knownFields; // path -> field order as probed (after Interpret Footage)
static QHash<QString, double> knownRates;   // path -> the file's own frame rate

QSize MediaInfo::knownDisplaySize(const QString &path)
{
    QMutexLocker lock(&sizesMutex);
    return sizes.value(path);
}

QString MediaInfo::knownFieldOrder(const QString &path)
{
    QMutexLocker lock(&sizesMutex);
    return knownFields.value(path);
}

static QHash<QString, QPair<int, int>> interpreted; // path -> assumed rate
// Preferences > Media > Indeterminate Media Timebase: the rate for stills,
// image sequences and streams that don't say.
static std::atomic<int> indeterminateNum{30000}, indeterminateDen{1001};

void MediaInfo::setIndeterminateRate(int num, int den)
{
    if (num > 0 && den > 0) {
        indeterminateNum = num;
        indeterminateDen = den;
    }
}
static QHash<QString, double> ratios;               // path -> assumed / native

void MediaInfo::setInterpretedRate(const QString &path, int num, int den)
{
    QMutexLocker lock(&sizesMutex);
    if (num <= 0 || den <= 0) {
        interpreted.remove(path);
        ratios.remove(path);
    } else {
        interpreted.insert(path, {num, den});
    }
}

double MediaInfo::knownFps(const QString &path)
{
    QMutexLocker lock(&sizesMutex);
    return knownRates.value(path, 0.0);
}

double MediaInfo::interpretation(const QString &path)
{
    QMutexLocker lock(&sizesMutex);
    return ratios.value(path, 1.0);
}

static QHash<QString, double> aspects;     // path -> assumed pixel aspect
static QHash<QString, QString> fieldOrders; // path -> assumed field order

void MediaInfo::setInterpretedAspect(const QString &path, double pixelAspect)
{
    QMutexLocker lock(&sizesMutex);
    if (pixelAspect > 0)
        aspects.insert(path, pixelAspect);
    else
        aspects.remove(path);
}

void MediaInfo::setInterpretedFieldOrder(const QString &path, const QString &order)
{
    QMutexLocker lock(&sizesMutex);
    if (order == "none" || order == "upper" || order == "lower")
        fieldOrders.insert(path, order);
    else
        fieldOrders.remove(path);
}

static QHash<QString, QString> alphaModes; // path -> Interpret Footage alpha

void MediaInfo::setInterpretedAlpha(const QString &path, const QString &mode)
{
    QMutexLocker lock(&sizesMutex);
    if (mode == "ignore" || mode == "invert" || mode == "premultiplied")
        alphaModes.insert(path, mode);
    else
        alphaModes.remove(path);
}

QString MediaInfo::interpretedAlpha(const QString &path)
{
    QMutexLocker lock(&sizesMutex);
    return alphaModes.value(path);
}

static QString tr(const char *text) { return QCoreApplication::translate("MediaInfo", text); }

QString MediaInfo::summary() const
{
    QStringList parts;
    if (hasVideo)
        parts << (isStill ? QString("%1 × %2").arg(width).arg(height)
                          : QString("%1 × %2 · %3 fps").arg(width).arg(height).arg(fps(), 0, 'f', fps() == int(fps()) ? 0 : 2));
    if (hasVideo && !hdr.isEmpty())
        parts << QString("HDR %1 · %2-bit").arg(hdr).arg(bitDepth);
    if (hasAudio)
        parts << QString("%1 Hz").arg(sampleRate) + (channels == 1 ? " mono" : channels == 2 ? " stereo" : QString(" %1 ch").arg(channels));
    return parts.join(" · ");
}

// The end of every probe: the native rate kept, the size remembered, and
// Interpret Footage's rate applied.
static MediaInfo finishProbe(MediaInfo info)
{
    const QString &path = info.path;
    info.valid = true;
    info.nativeFpsNum = info.fpsNum;
    info.nativeFpsDen = info.fpsDen;
    QMutexLocker lock(&sizesMutex);
    if (info.hasVideo)
        sizes.insert(path, QSize(info.width, info.height));
    knownFields.insert(path, info.fieldOrder);
    if (info.hasVideo && !info.isStill && info.fpsDen > 0)
        knownRates.insert(path, double(info.fpsNum) / info.fpsDen);
    if (const auto rate = interpreted.value(path, {0, 1}); rate.first > 0 && info.hasVideo && !info.isStill) {
        const double ratio = (double(rate.first) / rate.second) / (double(info.fpsNum) / std::max(1, info.fpsDen));
        ratios.insert(path, ratio);
        info.fpsNum = rate.first;
        info.fpsDen = rate.second;
        info.durationUs = qint64(info.durationUs / ratio);
    } else {
        ratios.remove(path);
    }
    return info;
}

MediaInfo MediaInfo::probe(const QString &path)
{
    MediaInfo info;
    info.path = path;
    info.name = QFileInfo(path).fileName();

    // An image sequence: the first still says the size and format; the
    // numbers it spans say how long it runs at the indeterminate rate.
    if (imageseq::isPattern(path)) {
        const std::shared_ptr<const imageseq::Run> run = imageseq::scan(path);
        if (run->files.isEmpty()) {
            info.error = tr("%1 is missing.").arg(path);
            return info;
        }
        MediaInfo first = probe(run->files.first());
        if (!first.valid || !first.hasVideo) {
            info.error = first.error.isEmpty() ? tr("%1 has no picture.").arg(info.name) : first.error;
            return info;
        }
        first.path = path;
        first.name = QFileInfo(run->files.first()).fileName();
        first.isStill = false;
        first.hasAudio = false;
        first.fpsNum = indeterminateNum;
        first.fpsDen = indeterminateDen;
        first.durationUs = qint64(std::llround(run->frames() * 1e6 * first.fpsDen / first.fpsNum));
        imageseq::rememberRate(path, first.fpsNum, first.fpsDen);
        {
            // Interpret Footage's pixel aspect and field order, as for any file.
            QMutexLocker lock(&sizesMutex);
            first.pixelAspect = aspects.value(path, first.nativePixelAspect);
            first.fieldOrder = fieldOrders.value(path, first.nativeFieldOrder);
        }
        first.width = qMax(2, int(first.codedWidth * first.pixelAspect + 0.5));
        return finishProbe(first);
    }

    if (!QFileInfo(path).isFile()) {
        info.error = tr("%1 is missing.").arg(path);
        return info;
    }

    // Camera RAW goes through its vendor's SDK.
    if (const rawsdk::Vendor vendor = rawsdk::vendorFor(path); vendor != rawsdk::None) {
        QString error;
        const std::unique_ptr<rawsdk::Clip> clip = rawsdk::open(path, &error);
        if (!clip) {
            info.error = tr("%1: %2").arg(info.name, error);
            return info;
        }
        const rawsdk::ClipInfo raw = clip->info();
        info.hasVideo = true;
        info.width = info.codedWidth = raw.width;
        info.height = raw.height;
        const double fps = raw.fps > 0 ? raw.fps : 24;
        // Exact rates for the usual NTSC ones (23.976, 29.97, 59.94).
        if (std::abs(fps * 1.001 - std::round(fps * 1.001)) < 0.002 && std::abs(fps - std::round(fps)) > 0.01) {
            info.fpsNum = int(std::round(fps * 1.001)) * 1000;
            info.fpsDen = 1001;
        } else {
            info.fpsNum = int(std::round(fps * 1000));
            info.fpsDen = 1000;
            const int g = std::gcd(info.fpsNum, info.fpsDen);
            info.fpsNum /= g;
            info.fpsDen /= g;
        }
        info.isStill = raw.frames == 1;
        info.durationUs = info.isStill ? -1 : qint64(std::llround(raw.frames * 1e6 / fps));
        info.videoCodec = vendor == rawsdk::Braw ? "braw" : "r3d";
        return finishProbe(info);
    }

    AVFormatContext *format = nullptr;
    int result = avformat_open_input(&format, path.toUtf8().constData(), nullptr, nullptr);
    if (result < 0) {
        info.error = tr("Can't open %1: %2").arg(info.name, ff::errorString(result));
        return info;
    }
    auto close = qScopeGuard([&] { avformat_close_input(&format); });

    if ((result = avformat_find_stream_info(format, nullptr)) < 0) {
        info.error = tr("Can't read %1: %2").arg(info.name, ff::errorString(result));
        return info;
    }

    int video = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    // Album art in a song is a picture stream, not video.
    if (video >= 0 && (format->streams[video]->disposition & AV_DISPOSITION_ATTACHED_PIC))
        video = -1;
    const int audio = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (video < 0 && audio < 0) {
        info.error = tr("%1 has no video or audio.").arg(info.name);
        return info;
    }

    if (format->duration != AV_NOPTS_VALUE && format->duration > 0)
        info.durationUs = format->duration;
    // Embedded start timecode: on the video stream, a tmcd track or the file.
    for (unsigned i = 0; i < format->nb_streams && info.startTimecode.isEmpty(); ++i)
        if (const AVDictionaryEntry *tc = av_dict_get(format->streams[i]->metadata, "timecode", nullptr, 0))
            info.startTimecode = QString::fromUtf8(tc->value);
    if (info.startTimecode.isEmpty())
        if (const AVDictionaryEntry *tc = av_dict_get(format->metadata, "timecode", nullptr, 0))
            info.startTimecode = QString::fromUtf8(tc->value);

    if (video >= 0) {
        const AVStream *stream = format->streams[video];
        const AVCodecParameters *par = stream->codecpar;
        if (par->width <= 0 || par->height <= 0) {
            info.error = tr("%1 has a video stream without a size.").arg(info.name);
            return info;
        }
        info.hasVideo = true;
        info.videoCodec = QString::fromUtf8(avcodec_get_name(par->codec_id));

        const AVRational sar = av_guess_sample_aspect_ratio(format, const_cast<AVStream *>(stream), nullptr);
        if (sar.num > 0 && sar.den > 0)
            info.nativePixelAspect = double(sar.num) / sar.den;
        info.pixelAspect = info.nativePixelAspect;
        info.codedWidth = par->width;
        switch (par->field_order) {
        case AV_FIELD_TT:
        case AV_FIELD_TB:
            info.nativeFieldOrder = "upper";
            break;
        case AV_FIELD_BB:
        case AV_FIELD_BT:
            info.nativeFieldOrder = "lower";
            break;
        default:
            info.nativeFieldOrder = "none";
        }
        info.fieldOrder = info.nativeFieldOrder;
        {
            // Interpret Footage overrides what the file says.
            QMutexLocker lock(&sizesMutex);
            info.pixelAspect = aspects.value(path, info.nativePixelAspect);
            info.fieldOrder = fieldOrders.value(path, info.nativeFieldOrder);
        }
        info.width = qMax(2, int(par->width * info.pixelAspect + 0.5));
        info.height = par->height;
        if (const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get(AVPixelFormat(par->format))) {
            info.bitDepth = descriptor->comp[0].depth;
            info.hasAlpha = (descriptor->flags & AV_PIX_FMT_FLAG_ALPHA) != 0;
        }
        info.hdr = par->color_trc == AVCOL_TRC_SMPTE2084 ? QStringLiteral("PQ")
                 : par->color_trc == AVCOL_TRC_ARIB_STD_B67 ? QStringLiteral("HLG") : QString();
        const QString demuxer = QString::fromUtf8(format->iformat->name);
        info.isStill = demuxer.startsWith("image2") || demuxer.endsWith("_pipe") || stream->nb_frames == 1;
        // Photos say their orientation in EXIF rather than a display matrix.
        int rotation = ff::displayRotation(stream);
        if (rotation == 0 && info.isStill)
            rotation = ff::exifRotation(path);
        if (rotation == 90 || rotation == 270)
            std::swap(info.width, info.height);

        const AVRational rate = av_guess_frame_rate(format, const_cast<AVStream *>(stream), nullptr);
        if (!info.isStill && rate.num > 0 && rate.den > 0 && av_q2d(rate) <= 240) {
            info.fpsNum = rate.num;
            info.fpsDen = rate.den;
        } else {
            info.fpsNum = indeterminateNum;
            info.fpsDen = indeterminateDen;
        }
        if (info.durationUs <= 0 && stream->duration != AV_NOPTS_VALUE)
            info.durationUs = av_rescale_q(stream->duration, stream->time_base, AV_TIME_BASE_Q);
    }

    if (audio >= 0) {
        const AVStream *stream = format->streams[audio];
        info.hasAudio = true;
        info.sampleRate = stream->codecpar->sample_rate;
        info.channels = stream->codecpar->ch_layout.nb_channels;
        info.audioCodec = QString::fromUtf8(avcodec_get_name(stream->codecpar->codec_id));
        if (info.durationUs <= 0 && stream->duration != AV_NOPTS_VALUE)
            info.durationUs = av_rescale_q(stream->duration, stream->time_base, AV_TIME_BASE_Q);
    }

    if (info.isStill) {
        info.durationUs = -1;
        info.hasAudio = false;
    } else if (info.durationUs <= 0) {
        info.error = tr("%1 has no readable duration.").arg(info.name);
        return info;
    }

    return finishProbe(info);
}
