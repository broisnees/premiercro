#include "mediaviews.h"

#include "audiodecoder.h"
#include "videodecoder.h"

#include <QCoreApplication>
#include <QPainter>
#include <QPointer>
#include <QThreadPool>
#include <QUrl>
#include <cmath>

namespace {

QCache<QString, QImage> &thumbnailCache()
{
    static QCache<QString, QImage> cache(400);
    return cache;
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
