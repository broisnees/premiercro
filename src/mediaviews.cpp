#include "mediaviews.h"

#include "audiodecoder.h"
#include "videodecoder.h"

#include <QCoreApplication>
#include <QPainter>
#include <QPointer>
#include <QThreadPool>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QThread>
#include <QUrl>
#include <cmath>

namespace {

QCache<QString, QImage> &thumbnailCache()
{
    static QCache<QString, QImage> cache(400);
    return cache;
}

// .pek: "PCPK", version, the media's size and modification time (so a
// changed file is analyzed again), then the peaks.
QVector<float> readPeaks(const QString &file, const QFileInfo &media)
{
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly))
        return {};
    QDataStream stream(&in);
    quint32 magic = 0, version = 0;
    qint64 size = 0, modified = 0;
    QVector<float> peaks;
    stream >> magic >> version >> size >> modified >> peaks;
    if (stream.status() != QDataStream::Ok || magic != 0x5043504b || version != 1 || size != media.size()
        || modified != media.lastModified().toMSecsSinceEpoch())
        return {};
    return peaks;
}

void writePeaks(const QString &file, const QFileInfo &media, const QVector<float> &peaks)
{
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile out(file);
    if (!out.open(QIODevice::WriteOnly))
        return;
    QDataStream stream(&out);
    stream << quint32(0x5043504b) << quint32(1) << qint64(media.size()) << qint64(media.lastModified().toMSecsSinceEpoch()) << peaks;
    out.commit();
}
QMutex thumbnailMutex;

class ThumbnailResponse : public QQuickImageResponse {
public:
    ThumbnailResponse(const QString &id, QSize size)
    {
        const qint64 us = id.section('/', 0, 0).toLongLong();
        const QString path = QUrl::fromPercentEncoding(id.section('/', 1).toUtf8());
        QPointer<ThumbnailResponse> self(this);
        QThreadPool::globalInstance()->start([self, path, us, size] {
            const QImage image = ThumbnailProvider::render(path, us, size);
            QMetaObject::invokeMethod(qApp, [self, image] {
                if (!self)
                    return;
                self->m_image = image;
                emit self->finished();
            }, Qt::QueuedConnection);
        });
    }
    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }

private:
    QImage m_image;
};

}

QImage ThumbnailProvider::render(const QString &path, qint64 us, QSize size)
{
    // QML often asks for one side only; fit inside a box tall or wide enough
    // that the given side decides.
    if (size.width() <= 0 && size.height() <= 0)
        size = QSize(320, 180);
    else if (size.height() <= 0)
        size.setHeight(size.width() * 4);
    else if (size.width() <= 0)
        size.setWidth(size.height() * 4);
    size = size.boundedTo(QSize(640, 640));
    const QString key = QString("%1|%2|%3x%4").arg(path).arg(us).arg(size.width()).arg(size.height());
    {
        QMutexLocker lock(&thumbnailMutex);
        if (const QImage *cached = thumbnailCache().object(key))
            return *cached;
    }
    // Thumbnails decode in software: many small decodes in parallel would
    // only queue behind each other on the GPU.
    VideoDecoder decoder(path, false);
    QImage image = decoder.isOpen() ? decoder.frameAt(us, size) : QImage();
    if (image.isNull()) {
        image = QImage(size, QImage::Format_ARGB32_Premultiplied);
        image.fill(QColor("#2a2a2a"));
    }
    QMutexLocker lock(&thumbnailMutex);
    thumbnailCache().insert(key, new QImage(image));
    return image;
}

QQuickImageResponse *ThumbnailProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    return new ThumbnailResponse(id, requestedSize);
}

WaveformStore *WaveformStore::instance()
{
    static WaveformStore store;
    return &store;
}

void ThumbnailProvider::setCacheLimit(int count)
{
    QMutexLocker lock(&thumbnailMutex);
    thumbnailCache().setMaxCost(qBound(20, count, 20000));
}

void WaveformStore::setOptions(bool multithreaded, bool nextToMedia, const QString &cacheFolder)
{
    QMutexLocker lock(&m_mutex);
    if (!m_pool)
        m_pool = new QThreadPool(this);
    m_pool->setMaxThreadCount(multithreaded ? qMax(2, QThread::idealThreadCount() / 2) : 1);
    m_nextToMedia = nextToMedia;
    m_cacheFolder = cacheFolder;
}

QString WaveformStore::cacheFileFor(const QString &path) const
{
    if (m_nextToMedia && QFileInfo(QFileInfo(path).absolutePath()).isWritable())
        return path + ".pek";
    if (m_cacheFolder.isEmpty())
        return {};
    return m_cacheFolder + "/waveforms/" + QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex().left(24) + ".pek";
}

void WaveformStore::forget(const QString &path)
{
    QMutexLocker lock(&m_mutex);
    m_peaks.remove(path);
}

QVector<float> WaveformStore::compute(const QString &path)
{
    constexpr int kRate = 12000;
    constexpr int kBucket = kRate / kBucketsPerSecond;
    QVector<float> peaks;
    AudioDecoder decoder(path, kRate);
    if (!decoder.isOpen())
        return peaks;
    std::vector<float> chunk(size_t(kBucket) * 64 * 2);
    qint64 position = 0;
    // Cap at six hours so a broken length can't loop forever.
    for (int block = 0; block < 6 * 3600 * kBucketsPerSecond / 64; ++block) {
        decoder.read(position, kBucket * 64, chunk.data());
        for (int b = 0; b < 64; ++b) {
            float peak = 0;
            for (int i = b * kBucket * 2; i < (b + 1) * kBucket * 2; ++i)
                peak = qMax(peak, std::abs(chunk[i]));
            peaks.append(peak);
        }
        position += kBucket * 64;
        if (decoder.atEnd())
            break;
    }
    while (!peaks.isEmpty() && peaks.last() == 0)
        peaks.removeLast();
    return peaks;
}

QVector<float> WaveformStore::peaks(const QString &path)
{
    QMutexLocker lock(&m_mutex);
    if (m_peaks.contains(path))
        return m_peaks.value(path);
    if (!m_running.contains(path)) {
        m_running.insert(path);
        if (!m_pool) {
            m_pool = new QThreadPool(this);
            m_pool->setMaxThreadCount(1);
        }
        const QString file = cacheFileFor(path);
        m_pool->start([this, path, file] {
            // From the media cache when the file is unchanged since.
            const QFileInfo media(path);
            QVector<float> peaks = file.isEmpty() ? QVector<float>() : readPeaks(file, media);
            if (peaks.isEmpty()) {
                peaks = compute(path);
                if (!file.isEmpty() && !peaks.isEmpty())
                    writePeaks(file, media, peaks);
            }
            {
                QMutexLocker lock(&m_mutex);
                m_peaks.insert(path, peaks);
                m_running.remove(path);
            }
            QMetaObject::invokeMethod(this, [this, path] { emit ready(path); }, Qt::QueuedConnection);
        });
    }
    return {};
}

WaveformItem::WaveformItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAntialiasing(false);
    connect(this, &WaveformItem::changed, this, [this] { update(); });
    connect(WaveformStore::instance(), &WaveformStore::ready, this, [this](const QString &path) {
        if (path == m_path) {
            m_peaks = WaveformStore::instance()->peaks(path);
            update();
        }
    });
}

void WaveformItem::setPath(const QString &path)
{
    if (path == m_path)
        return;
    m_path = path;
    m_peaks = path.isEmpty() ? QVector<float>() : WaveformStore::instance()->peaks(path);
    emit changed();
    update();
}

void WaveformItem::setStartUs(double us)
{
    if (qFuzzyCompare(us, m_startUs))
        return;
    m_startUs = us;
    emit changed();
    update();
}

void WaveformItem::setEndUs(double us)
{
    if (qFuzzyCompare(us, m_endUs))
        return;
    m_endUs = us;
    emit changed();
    update();
}

void WaveformItem::setColor(const QColor &color)
{
    if (color == m_color)
        return;
    m_color = color;
    emit changed();
    update();
}

void WaveformItem::setGain(double gain)
{
    if (qFuzzyCompare(gain, m_gain))
        return;
    m_gain = gain;
    emit changed();
    update();
}

void WaveformItem::paint(QPainter *painter)
{
    const int w = int(width()), h = int(height());
    if (m_peaks.isEmpty() || w <= 0 || h <= 2 || m_endUs <= m_startUs)
        return;
    painter->setPen(m_color);
    const double bucketsPerPixel = (m_endUs - m_startUs) / 1e6 * WaveformStore::kBucketsPerSecond / w;
    const double first = m_startUs / 1e6 * WaveformStore::kBucketsPerSecond;
    const double middle = h / 2.0;
    for (int x = 0; x < w; ++x) {
        const int from = int(first + x * bucketsPerPixel);
        const int to = qMax(from + 1, int(first + (x + 1) * bucketsPerPixel));
        float peak = 0;
        for (int i = qMax(0, from); i < qMin(to, int(m_peaks.size())); ++i)
            peak = qMax(peak, m_peaks[i]);
        // Logarithmic: 48 dB up the height, as Premiere's scaling lifts quiet
        // material so dialogue reads; linear shows the peaks as they are.
        const double amplitude = qMin(1.0, double(peak) * m_gain);
        const double level = m_logarithmic ? (amplitude <= 0 ? 0.0 : qBound(0.0, 1 + 20 * std::log10(amplitude) / 48, 1.0))
                                           : amplitude;
        if (m_rectified) {
            // Premiere draws rectified waveforms rising from the bottom.
            const double top = h - level * (h - 1);
            if (h - top >= 0.5)
                painter->drawLine(QPointF(x + 0.5, top), QPointF(x + 0.5, h));
        } else {
            const double half = level * (middle - 1);
            if (half >= 0.5)
                painter->drawLine(QPointF(x + 0.5, middle - half), QPointF(x + 0.5, middle + half));
        }
    }
}
