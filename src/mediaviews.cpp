#include "mediaviews.h"

#include "audiodecoder.h"
#include "compositor.h"
#include "parallel.h"
#include "videodecoder.h"

#include <QCoreApplication>
#include <QPainter>
#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGImageNode>
#include <QSGRendererInterface>
#include <QSGVertexColorMaterial>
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
#include <algorithm>
#include <atomic>
#include <memory>
#include <QDateTime>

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
    // Version 2 keeps left and right apart.
    if (stream.status() != QDataStream::Ok || magic != 0x5043504b || version != 2 || size != media.size()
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
    stream << quint32(0x5043504b) << quint32(2) << qint64(media.size()) << qint64(media.lastModified().toMSecsSinceEpoch()) << peaks;
    out.commit();
}
QMutex thumbnailMutex;

// Thumbnails decode on a pool of their own, newest request first: when I
// scroll or zoom the timeline, the tiles now on screen come before the
// ones that already scrolled away (and those are cancelled if not started).
QThreadPool *thumbnailPool()
{
    static QThreadPool *pool = [] {
        auto *p = new QThreadPool(qApp);
        p->setMaxThreadCount(qBound(2, QThread::idealThreadCount() / 3, 6));
        p->setExpiryTimeout(30000);
        return p;
    }();
    return pool;
}
std::atomic<int> thumbnailOrder{0};

class ThumbnailResponse : public QQuickImageResponse {
public:
    ThumbnailResponse(const QString &id, QSize size)
    {
        // "k<us>": a timeline tile, the keyframe at or before the time is
        // enough; plain "<us>": that exact frame.
        QString time = id.section('/', 0, 0);
        const bool keyframe = time.startsWith('k');
        if (keyframe)
            time.remove(0, 1);
        const qint64 us = time.toLongLong();
        const QString path = QUrl::fromPercentEncoding(id.section('/', 1).toUtf8());
        QPointer<ThumbnailResponse> self(this);
        std::shared_ptr<std::atomic_bool> cancelled = m_cancelled;
        thumbnailPool()->start([self, path, us, size, keyframe, cancelled] {
            if (cancelled->load())
                return;
            becomeBackgroundThread();
            const QImage image = ThumbnailProvider::render(path, us, size, keyframe);
            QMetaObject::invokeMethod(qApp, [self, image] {
                if (!self)
                    return;
                self->m_image = image;
                emit self->finished();
            }, Qt::QueuedConnection);
        }, thumbnailOrder.fetch_add(1));
    }
    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }
    void cancel() override
    {
        m_cancelled->store(true);
        emit finished();
    }

private:
    QImage m_image;
    std::shared_ptr<std::atomic_bool> m_cancelled = std::make_shared<std::atomic_bool>(false);
};

// Each thumbnail thread keeps its last few files open: opening a long 4K
// file (its index, the codec) costs more than decoding one keyframe.
VideoDecoder *thumbnailDecoder(const QString &path)
{
    struct Open { QString path; QDateTime modified; std::unique_ptr<VideoDecoder> decoder; };
    static thread_local std::vector<Open> open;
    const QDateTime modified = QFileInfo(path).lastModified();
    for (size_t i = 0; i < open.size(); ++i)
        if (open[i].path == path) {
            if (open[i].modified == modified && open[i].decoder->isOpen()) {
                std::rotate(open.begin(), open.begin() + i, open.begin() + i + 1);
                return open.front().decoder.get();
            }
            open.erase(open.begin() + i);
            break;
        }
    auto decoder = std::make_unique<VideoDecoder>(path, false);
    if (!decoder->isOpen())
        return nullptr;
    // Newest request first means a thread keeps jumping back in the file:
    // each jump filled the decoder's 384 MB scrub cache with frames no
    // thumbnail reads (2.5 GB on a 500-clip 4K timeline).
    decoder->setScrubCache(false);
    open.insert(open.begin(), {path, modified, std::move(decoder)});
    if (open.size() > 3)
        open.pop_back();
    return open.front().decoder.get();
}

}

QImage ThumbnailProvider::render(const QString &path, qint64 us, QSize size, bool keyframe)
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
    auto keyFor = [&](const QString &time) { return QString("%1|%2|%3x%4").arg(path, time).arg(size.width()).arg(size.height()); };
    QString key = keyFor(QString::number(us));
    {
        QMutexLocker lock(&thumbnailMutex);
        if (const QImage *cached = thumbnailCache().object(key))
            return *cached;
    }
    // Thumbnails decode in software: many small decodes in parallel would
    // only queue behind each other on the GPU.
    VideoDecoder *decoder = thumbnailDecoder(path);
    QImage image;
    if (decoder && keyframe) {
        // Every time between two keyframes shares one picture (and one
        // cache entry), so a zoom or scroll mostly finds them ready.
        if (const qint64 k = decoder->keyframeBefore(us); k >= 0) {
            key = keyFor("k" + QString::number(k));
            QMutexLocker lock(&thumbnailMutex);
            if (const QImage *cached = thumbnailCache().object(key))
                return *cached;
        }
        image = decoder->keyframeAt(us, size);
    } else if (decoder) {
        image = decoder->frameAt(us, size);
    }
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

namespace {
QMutex sequenceSceneMutex;
SequenceSet &sequenceScene()
{
    static SequenceSet scene;
    return scene;
}

class SequenceThumbResponse : public QQuickImageResponse {
public:
    SequenceThumbResponse(const QString &id, QSize size)
    {
        const int sequenceId = id.section('/', 0, 0).toInt();
        const qint64 us = id.section('/', 1, 1).toLongLong();
        const QString mode = id.section('/', 2, 2);
        QPointer<SequenceThumbResponse> self(this);
        backgroundPool()->start([self, sequenceId, us, mode, size] {
            becomeBackgroundThread();
            const QImage image = SequenceThumbProvider::render(sequenceId, us, mode, size);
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

QQuickImageResponse *SequenceThumbProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    return new SequenceThumbResponse(id, requestedSize);
}

void SequenceThumbProvider::setScene(const SequenceSet &scene)
{
    QMutexLocker lock(&sequenceSceneMutex);
    sequenceScene() = scene;
}

QImage SequenceThumbProvider::render(int sequenceId, qint64 us, const QString &mode, QSize size)
{
    SequenceSet scene;
    {
        QMutexLocker lock(&sequenceSceneMutex);
        scene = sequenceScene();
    }
    const TimelineState *state = scene.find(sequenceId);
    if (size.width() <= 0)
        size.setWidth(320);
    size = QSize(std::min(size.width(), 640), 0);
    if (!state) {
        QImage blank(QSize(size.width(), size.width() * 9 / 16), QImage::Format_ARGB32_Premultiplied);
        blank.fill(QColor("#2a2a2a"));
        return blank;
    }
    size.setHeight(std::max(1, size.width() * state->height / std::max(1, state->width)));
    scene.root = sequenceId;
    const qint64 frame = std::clamp<qint64>(state->usToFrames(us), 0, std::max<qint64>(0, state->duration() - 1));
    const double scale = double(size.width()) / std::max(1, state->width);
    Compositor compositor(RenderOptions{false});
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::black);
    // The angles: video tracks with something on them, bottom up.
    QVector<int> angles;
    if (state->multicam)
        for (int t = 0; t < state->tracks.size(); ++t)
            if (state->tracks[t].video && std::any_of(state->clips.begin(), state->clips.end(), [t](const Clip &c) { return c.track == t; }))
                angles.append(t);
    auto alone = [&](int track) {
        SequenceSet copy = scene;
        TimelineState &s = copy.sequences[sequenceId];
        for (int t = 0; t < s.tracks.size(); ++t)
            if (s.tracks[t].video)
                s.tracks[t].hidden = t != track;
        return copy;
    };
    QPainter painter(&image);
    if (state->multicam && mode == "grid" && angles.size() > 1) {
        const int columns = int(std::ceil(std::sqrt(double(angles.size()))));
        const int rows = (int(angles.size()) + columns - 1) / columns;
        const QSize cell(size.width() / columns, size.height() / rows);
        for (int i = 0; i < angles.size(); ++i) {
            const QImage picture = Compositor::flatten(compositor.layers(alone(angles[i]), frame, scale / columns), cell);
            const QRect rect(QPoint((i % columns) * cell.width(), (i / columns) * cell.height()), cell);
            painter.drawImage(rect, picture);
            painter.setPen(QColor(255, 255, 255, 200));
            painter.drawText(rect.adjusted(3, 2, -3, -2), Qt::AlignLeft | Qt::AlignTop, QString::number(i + 1));
        }
    } else if (state->multicam && mode == "camera1" && !angles.isEmpty()) {
        painter.drawImage(QPoint(0, 0), Compositor::flatten(compositor.layers(alone(angles.first()), frame, scale), size));
    } else {
        painter.drawImage(QPoint(0, 0), Compositor::flatten(compositor.layers(scene, frame, scale), size));
    }
    return image;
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
    if (!m_pool) {
        m_pool = new QThreadPool(this);
        m_pool->setThreadPriority(QThread::LowPriority); // behind playback (and becomeBackgroundThread)
    }
    // Half the cores at most: on two, one stays for playback.
    m_pool->setMaxThreadCount(multithreaded ? qMax(1, QThread::idealThreadCount() / 2) : 1);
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
    m_stereo.remove(path);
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
            float left = 0, right = 0;
            for (int i = b * kBucket * 2; i < (b + 1) * kBucket * 2; i += 2) {
                left = qMax(left, std::abs(chunk[i]));
                right = qMax(right, std::abs(chunk[i + 1]));
            }
            peaks.append(left);
            peaks.append(right);
        }
        position += kBucket * 64;
        if (decoder.atEnd())
            break;
    }
    while (peaks.size() >= 2 && peaks[peaks.size() - 1] == 0 && peaks[peaks.size() - 2] == 0)
        peaks.resize(peaks.size() - 2);
    return peaks;
}

QVector<float> WaveformStore::peaks(const QString &path, int channel)
{
    QMutexLocker lock(&m_mutex);
    if (m_peaks.contains(path)) {
        if (channel < 0)
            return m_peaks.value(path);
        // One channel out of the interleaved pair.
        const QVector<float> &both = m_stereo[path];
        QVector<float> one(both.size() / 2);
        for (qsizetype i = 0; i < one.size(); ++i)
            one[i] = both[i * 2 + qBound(0, channel, 1)];
        return one;
    }
    if (!m_running.contains(path)) {
        m_running.insert(path);
        if (!m_pool) {
            m_pool = new QThreadPool(this);
            m_pool->setMaxThreadCount(1);
            m_pool->setThreadPriority(QThread::LowPriority);
        }
        const QString file = cacheFileFor(path);
        m_pool->start([this, path, file] {
            becomeBackgroundThread();
            // From the media cache when the file is unchanged since.
            const QFileInfo media(path);
            QVector<float> peaks = file.isEmpty() ? QVector<float>() : readPeaks(file, media);
            if (peaks.isEmpty()) {
                peaks = compute(path);
                if (!file.isEmpty() && !peaks.isEmpty())
                    writePeaks(file, media, peaks);
            }
            QVector<float> mix(peaks.size() / 2);
            for (qsizetype i = 0; i < mix.size(); ++i)
                mix[i] = qMax(peaks[i * 2], peaks[i * 2 + 1]);
            {
                QMutexLocker lock(&m_mutex);
                m_peaks.insert(path, mix);
                m_stereo.insert(path, peaks);
                m_running.remove(path);
            }
            QMetaObject::invokeMethod(this, [this, path] { emit ready(path); }, Qt::QueuedConnection);
        });
    }
    return {};
}

WaveformItem::WaveformItem(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    connect(this, &WaveformItem::changed, this, [this] { redraw(); });
    connect(WaveformStore::instance(), &WaveformStore::ready, this, [this](const QString &path) {
        if (path == m_path) {
            m_peaks = WaveformStore::instance()->peaks(path, m_channel);
            redraw();
        }
    });
}

void WaveformItem::redraw()
{
    polish(); // updatePolish() works out the columns and asks for the sync
}

void WaveformItem::geometryChange(const QRectF &next, const QRectF &last)
{
    QQuickItem::geometryChange(next, last);
    if (next.size() != last.size())
        redraw();
}

void WaveformItem::setPath(const QString &path)
{
    if (path == m_path)
        return;
    m_path = path;
    m_peaks = path.isEmpty() ? QVector<float>() : WaveformStore::instance()->peaks(path, m_channel);
    emit changed();
}

void WaveformItem::setChannel(int channel)
{
    channel = qBound(-1, channel, 1);
    if (channel == m_channel)
        return;
    m_channel = channel;
    m_peaks = m_path.isEmpty() ? QVector<float>() : WaveformStore::instance()->peaks(m_path, m_channel);
    emit changed();
}

void WaveformItem::setStartUs(double us)
{
    if (qFuzzyCompare(us, m_startUs))
        return;
    m_startUs = us;
    emit changed();
}

void WaveformItem::setEndUs(double us)
{
    if (qFuzzyCompare(us, m_endUs))
        return;
    m_endUs = us;
    emit changed();
}

void WaveformItem::setColor(const QColor &color)
{
    if (color == m_color)
        return;
    m_color = color;
    emit changed();
}

void WaveformItem::setGain(double gain)
{
    if (qFuzzyCompare(gain, m_gain))
        return;
    m_gain = gain;
    emit changed();
}

QVector<WaveformItem::Column> WaveformItem::columns()
{
    QVector<Column> out;
    m_clippedColumns = 0;
    const int w = int(width()), h = int(height());
    if (m_peaks.isEmpty() || w <= 0 || h <= 2 || m_endUs <= m_startUs)
        return out;
    const double bucketsPerPixel = (m_endUs - m_startUs) / 1e6 * WaveformStore::kBucketsPerSecond / w;
    const double first = m_startUs / 1e6 * WaveformStore::kBucketsPerSecond;
    const double middle = h / 2.0;
    out.reserve(w);
    const int count = int(m_peaks.size());
    const float *peaks = m_peaks.constData();
    for (int x = 0; x < w; ++x) {
        const int from = int(first + x * bucketsPerPixel);
        const int to = qMax(from + 1, int(first + (x + 1) * bucketsPerPixel));
        float peak = 0;
        for (int i = qMax(0, from); i < qMin(to, count); ++i)
            peak = qMax(peak, peaks[i]);
        // Logarithmic: 48 dB up the height, as Premiere's scaling lifts quiet
        // material so dialogue reads; linear shows the peaks as they are.
        const double amplitude = qMin(1.0, double(peak) * m_gain);
        const bool clipped = m_showClipping && double(peak) * m_gain >= 0.999;
        m_clippedColumns += clipped;
        const double level = m_logarithmic ? (amplitude <= 0 ? 0.0 : qBound(0.0, 1 + 20 * std::log10(amplitude) / 48, 1.0))
                                           : amplitude;
        if (m_rectified) {
            // Premiere draws rectified waveforms rising from the bottom.
            const double top = h - level * (h - 1);
            if (h - top >= 0.5)
                out.append({float(top), float(h), clipped});
            else
                out.append({0, 0, false});
        } else {
            const double half = level * (middle - 1);
            if (half >= 0.5)
                out.append({float(middle - half), float(middle + half), clipped});
            else
                out.append({0, 0, false});
        }
    }
    return out;
}

bool WaveformItem::software() const
{
    return window() && window()->rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
}

void WaveformItem::updatePolish()
{
    m_columns = columns();
    if (software()) {
        const int w = int(width()), h = int(height());
        if (m_columns.isEmpty() || w <= 0 || h <= 0) {
            m_picture = QImage();
        } else {
            if (m_picture.size() != QSize(w, h))
                m_picture = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
            m_picture.fill(Qt::transparent);
            QPainter painter(&m_picture);
            for (int x = 0; x < m_columns.size(); ++x) {
                const Column &c = m_columns[x];
                if (c.bottom > c.top)
                    painter.fillRect(QRectF(x, c.top, 1, c.bottom - c.top), c.red ? m_clipColor : m_color);
            }
        }
    }
    // The sync after this polish draws these columns.
    update();
}

QSGNode *WaveformItem::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    if (software()) {
        if (m_picture.isNull()) {
            delete old;
            return nullptr;
        }
        auto *image = static_cast<QSGImageNode *>(old);
        if (!image)
            image = window()->createImageNode();
        image->setTexture(window()->createTextureFromImage(m_picture));
        image->setOwnsTexture(true);
        image->setRect(QRectF(0, 0, m_picture.width(), m_picture.height()));
        return image;
    }
    // A one-pixel-wide quad (two triangles) per column with something in it,
    // colored per vertex: the clip color or the clipping red.
    int drawn = 0;
    for (const Column &c : std::as_const(m_columns))
        drawn += c.bottom > c.top;
    if (drawn == 0) {
        delete old;
        return nullptr;
    }
    auto *node = static_cast<QSGGeometryNode *>(old);
    if (!node) {
        node = new QSGGeometryNode;
        auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geometry);
        node->setFlag(QSGNode::OwnsGeometry);
        node->setMaterial(new QSGVertexColorMaterial);
        node->setFlag(QSGNode::OwnsMaterial);
    }
    QSGGeometry *geometry = node->geometry();
    geometry->allocate(drawn * 6);
    auto *v = geometry->vertexDataAsColoredPoint2D();
    // Premultiplied, as the vertex color material expects.
    const auto rgba = [](const QColor &c, uchar out[4]) {
        const float a = float(c.alphaF());
        out[0] = uchar(qRound(c.redF() * a * 255));
        out[1] = uchar(qRound(c.greenF() * a * 255));
        out[2] = uchar(qRound(c.blueF() * a * 255));
        out[3] = uchar(qRound(a * 255));
    };
    uchar normal[4], red[4];
    rgba(m_color, normal);
    rgba(m_clipColor, red);
    for (int x = 0, i = 0; x < m_columns.size(); ++x) {
        const Column &c = m_columns[x];
        if (c.bottom <= c.top)
            continue;
        const uchar *k = c.red ? red : normal;
        const float l = float(x), r = float(x + 1);
        v[i++].set(l, c.top, k[0], k[1], k[2], k[3]);
        v[i++].set(r, c.top, k[0], k[1], k[2], k[3]);
        v[i++].set(l, c.bottom, k[0], k[1], k[2], k[3]);
        v[i++].set(r, c.top, k[0], k[1], k[2], k[3]);
        v[i++].set(r, c.bottom, k[0], k[1], k[2], k[3]);
        v[i++].set(l, c.bottom, k[0], k[1], k[2], k[3]);
    }
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

void WaveformItem::paint(QPainter *painter)
{
    const QVector<Column> list = columns();
    for (int x = 0; x < list.size(); ++x) {
        const Column &c = list[x];
        if (c.bottom > c.top)
            painter->fillRect(QRectF(x, c.top, 1, c.bottom - c.top), c.red ? m_clipColor : m_color);
    }
}
