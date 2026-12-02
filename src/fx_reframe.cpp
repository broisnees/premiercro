#include "fx_reframe.h"

#include "facefind.h"

#include "compositor.h"
#include "mediainfo.h"
#include "videodecoder.h"

#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QSet>
#include <QThreadPool>
#include <algorithm>
#include <cmath>

// Auto Reframe: I look over the whole clip once, a few small frames a
// second, and find where each one's interest sits: what moves (the
// difference from the frame before) weighted over what merely stands out
// (distance from the frame's average color). The path is smoothed by the
// Motion Tracking preset, then the clip is scaled to fill the sequence frame
// and panned to keep that point as central as its edges allow. Faces win:
// where facefind sees one, the largest is the interest.

namespace {

struct Path {
    double step = 0.2;          // seconds between samples
    QVector<QPointF> points;    // interest per sample, fractions of the picture
};

QMutex &pathMutex() { static QMutex mutex; return mutex; }
QHash<QString, std::shared_ptr<const Path>> &paths() { static QHash<QString, std::shared_ptr<const Path>> map; return map; }
QSet<QString> &running() { static QSet<QString> set; return set; }
std::function<void()> &analyzed() { static std::function<void()> callback; return callback; }

QString keyFor(const QString &path)
{
    const QFileInfo info(path);
    return path + "|" + QString::number(info.size()) + "|" + QString::number(info.lastModified().toMSecsSinceEpoch());
}

std::shared_ptr<const Path> analyze(const QString &file)
{
    auto path = std::make_shared<Path>();
    VideoDecoder decoder(file, false);
    if (!decoder.isOpen())
        return path;
    const MediaInfo info = MediaInfo::probe(file);
    const double seconds = info.durationUs > 0 ? info.durationUs / 1e6 : 0;
    path->step = qMax(0.2, seconds / 600);
    QImage previous;
    for (double t = 0; t <= qMax(0.0, seconds - 0.001); t += path->step) {
        const QImage larger = decoder.frameAt(qint64(t * 1e6), QSize(240, 240));
        if (larger.isNull())
            break;
        // A face is what a reframe should keep: the biggest one, if any.
        const QVector<QRectF> faces = facefind::faces(larger);
        QImage image = larger.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
        if (!faces.isEmpty()) {
            const QRectF biggest = *std::max_element(faces.begin(), faces.end(), [](const QRectF &a, const QRectF &b) {
                return a.width() * a.height() < b.width() * b.height();
            });
            path->points.append(biggest.center());
            previous = image;
            continue;
        }
        const int w = image.width(), h = image.height();
        double mean[3] = {};
        for (int y = 0; y < h; ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < w; ++x) {
                mean[0] += qRed(line[x]);
                mean[1] += qGreen(line[x]);
                mean[2] += qBlue(line[x]);
            }
        }
        for (double &m : mean)
            m /= double(w) * h;
        double sx = 0, sy = 0, total = 0;
        const bool moving = !previous.isNull() && previous.size() == image.size();
        for (int y = 0; y < h; ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            const QRgb *before = moving ? reinterpret_cast<const QRgb *>(previous.constScanLine(y)) : nullptr;
            for (int x = 0; x < w; ++x) {
                const QRgb c = line[x];
                const double standout = std::abs(qRed(c) - mean[0]) + std::abs(qGreen(c) - mean[1]) + std::abs(qBlue(c) - mean[2]);
                const double motion = before ? std::abs(qRed(c) - qRed(before[x])) + std::abs(qGreen(c) - qGreen(before[x]))
                                                   + std::abs(qBlue(c) - qBlue(before[x]))
                                             : 0;
                // Squared, so a strong subject outweighs a busy background.
                const double weight = (standout * standout) / 1000.0 + motion * motion * 3 / 1000.0;
                sx += (x + 0.5) / w * weight;
                sy += (y + 0.5) / h * weight;
                total += weight;
            }
        }
        path->points.append(total > 1e-6 ? QPointF(sx / total, sy / total) : QPointF(0.5, 0.5));
        previous = image;
    }
    return path;
}

void store(const QString &key, std::shared_ptr<const Path> path)
{
    QMutexLocker lock(&pathMutex());
    paths().insert(key, std::move(path));
    running().remove(key);
}

}

namespace reframe {

bool ready(const QString &file, bool wait)
{
    const QString key = keyFor(file);
    {
        QMutexLocker lock(&pathMutex());
        if (paths().contains(key))
            return true;
        if (!wait) {
            if (!running().contains(key)) {
                running().insert(key);
                QThreadPool::globalInstance()->start([file, key] {
                    store(key, analyze(file));
                    std::function<void()> callback;
                    {
                        QMutexLocker lock(&pathMutex());
                        callback = analyzed();
                    }
                    if (callback)
                        callback();
                });
            }
            return false;
        }
    }
    store(key, analyze(file));
    return true;
}

void onAnalyzed(std::function<void()> callback)
{
    QMutexLocker lock(&pathMutex());
    analyzed() = std::move(callback);
}

QPointF interest(const QString &file, double seconds, int preset)
{
    std::shared_ptr<const Path> path;
    {
        QMutexLocker lock(&pathMutex());
        path = paths().value(keyFor(file));
    }
    if (!path || path->points.isEmpty())
        return QPointF(0.5, 0.5);
    // Slower Motion smooths over three seconds, Default over one and a
    // half, Faster Motion over half a second.
    const double window = preset == 0 ? 3.0 : preset == 2 ? 0.5 : 1.5;
    const double center = seconds / path->step;
    const int reach = qMax(1, int(std::ceil(window / path->step)));
    double sx = 0, sy = 0, total = 0;
    for (int i = int(std::floor(center)) - reach; i <= int(std::ceil(center)) + reach; ++i) {
        const int j = qBound(0, i, int(path->points.size()) - 1);
        const double d = (i - center) / reach;
        const double w = std::exp(-2 * d * d);
        sx += path->points[j].x() * w;
        sy += path->points[j].y() * w;
        total += w;
    }
    return QPointF(sx / total, sy / total);
}

void apply(const Effect &effect, double time, double fps, const QString &file, QSizeF frame, bool background, Layer *layer)
{
    if (layer->size.isEmpty())
        return;
    const int preset = int(effect.param("preset", time));
    // Fill the frame: the picture's short side meets the frame's.
    const double cover = qMax(frame.width() / layer->size.width(), frame.height() / layer->size.height())
                         * effect.param("scale", time) / 100;
    layer->size *= cover;
    QPointF point(0.5, 0.5);
    if (!file.isEmpty() && ready(file, !background))
        point = interest(file, time / qMax(1.0, fps) * MediaInfo::interpretation(file), preset);
    // Pan so the point sits in the middle, but never past the picture's edges.
    const double spareX = qMax(0.0, (layer->size.width() - frame.width()) / 2);
    const double spareY = qMax(0.0, (layer->size.height() - frame.height()) / 2);
    const double dx = qBound(-spareX, (0.5 - point.x()) * layer->size.width(), spareX);
    const double dy = qBound(-spareY, (0.5 - point.y()) * layer->size.height(), spareY);
    layer->center += QPointF(dx + effect.param("offsetX", time), dy + effect.param("offsetY", time));
}

}
