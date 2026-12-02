#include "layerfx.h"

#include "compositor.h"
#include "mediainfo.h"
#include "videodecoder.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QSet>
#include <QtConcurrent/QtConcurrentRun>
#include <cmath>
#include <memory>

// Rolling Shutter Repair needs the camera's motion. I measure it the way a
// stabilizer's first pass does, only cheaper: every frame comes down to a
// small grey picture, and the shift that best lines it up with the one
// before (a coarse-to-fine block search over the whole frame) is the
// motion for that frame. Global motion is what a rolling shutter turns
// into skew and wobble, so that is all the repair uses.

namespace layerfx {

namespace {

struct Motion {
    QVector<QPointF> velocity; // per frame, in frame fractions per frame
};

QMutex &motionMutex() { static QMutex mutex; return mutex; }
QHash<QString, std::shared_ptr<const Motion>> &motionCache() { static QHash<QString, std::shared_ptr<const Motion>> cache; return cache; }
QSet<QString> &motionRunning() { static QSet<QString> running; return running; }

QString motionKey(const QString &path, double fps)
{
    const QFileInfo info(path);
    return path + '|' + QString::number(fps, 'f', 4) + '|' + QString::number(info.size()) + '|'
           + QString::number(info.lastModified().toMSecsSinceEpoch());
}

QString motionFile(const QString &key)
{
    const QByteArray hash = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex().left(16);
    return QDir(Compositor::cacheDirectoryPath()).filePath("rolling-" + QString::fromLatin1(hash) + ".json");
}

QVector<float> grey(const QImage &image, int w, int h)
{
    const QImage small = image.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
    QVector<float> out(w * h);
    for (int y = 0; y < h; ++y) {
        const uchar *line = small.constScanLine(y);
        for (int x = 0; x < w; ++x)
            out[y * w + x] = line[x];
    }
    return out;
}

// Mean absolute difference between `a` and `b` shifted by (dx, dy), over
// the part they share, in a picture `w` x `h`; `step` skips pixels.
float difference(const QVector<float> &a, const QVector<float> &b, int w, int h, int dx, int dy, int step)
{
    double sum = 0;
    int count = 0;
    const int margin = std::max(std::abs(dx), std::abs(dy));
    for (int y = margin; y < h - margin; y += step)
        for (int x = margin; x < w - margin; x += step) {
            sum += std::abs(a[y * w + x] - b[(y + dy) * w + (x + dx)]);
            ++count;
        }
    return count ? float(sum / count) : 1e9f;
}

// The shift of `b` against `a` with sub-pixel accuracy (a parabola through
// the best match and its neighbors).
QPointF shiftBetween(const QVector<float> &a, const QVector<float> &b, int w, int h)
{
    int bx = 0, by = 0;
    float best = difference(a, b, w, h, 0, 0, 2);
    const int reach = 12;
    // Coarse: every other shift; then the neighbors of the best one.
    for (int dy = -reach; dy <= reach; dy += 2)
        for (int dx = -reach; dx <= reach; dx += 2) {
            const float d = difference(a, b, w, h, dx, dy, 2);
            if (d < best) {
                best = d;
                bx = dx;
                by = dy;
            }
        }
    // Fine: every pixel, around the coarse winner.
    const int cx = bx, cy = by;
    best = 1e9f;
    for (int dy = cy - 1; dy <= cy + 1; ++dy)
        for (int dx = cx - 1; dx <= cx + 1; ++dx)
            if (const float d = difference(a, b, w, h, dx, dy, 1); d < best) {
                best = d;
                bx = dx;
                by = dy;
            }
    auto refine = [&](float minus, float plus) {
        const float denominator = minus - 2 * best + plus;
        return denominator > 1e-6f ? std::clamp(0.5f * (minus - plus) / denominator, -0.5f, 0.5f) : 0.0f;
    };
    const float fx = refine(difference(a, b, w, h, bx - 1, by, 1), difference(a, b, w, h, bx + 1, by, 1));
    const float fy = refine(difference(a, b, w, h, bx, by - 1, 1), difference(a, b, w, h, bx, by + 1, 1));
    return QPointF(bx + fx, by + fy);
}

std::shared_ptr<const Motion> analyze(const QString &path, double fps)
{
    auto motion = std::make_shared<Motion>();
    VideoDecoder decoder(path, false);
    if (!decoder.isOpen())
        return motion;
    const int w = 192, h = 108;
    QVector<float> previous;
    QVector<QPointF> shifts;
    // Frames at the sequence's rate, as the clip's source times count them.
    const MediaInfo info = MediaInfo::probe(path);
    const int frames = info.durationUs > 0 ? std::min(216000, int(std::ceil(info.durationUs / 1e6 * fps))) : 1;
    for (int frame = 0; frame < frames; ++frame) {
        const qint64 us = qint64(std::llround(frame / fps * 1e6));
        const QImage image = decoder.frameAt(us, QSize(w * 2, h * 2));
        if (image.isNull())
            break;
        const QVector<float> current = grey(image, w, h);
        if (!previous.isEmpty()) {
            // Content moved by the shift that lines the new frame up with
            // the old one, in frame fractions.
            const QPointF s = shiftBetween(previous, current, w, h);
            shifts.append(QPointF(s.x() / w, s.y() / h));
        } else {
            shifts.append(QPointF());
        }
        previous = current;
    }
    // A frame's velocity: the mean of the moves into and out of it.
    motion->velocity.resize(shifts.size());
    for (int i = 0; i < shifts.size(); ++i) {
        const QPointF in = shifts[i], out = i + 1 < shifts.size() ? shifts[i + 1] : shifts[i];
        motion->velocity[i] = i == 0 ? out : (in + out) / 2;
    }
    return motion;
}

void save(const QString &file, const Motion &motion)
{
    QJsonArray list;
    for (const QPointF &v : motion.velocity)
        list.append(QJsonArray{v.x(), v.y()});
    QDir().mkpath(QFileInfo(file).absolutePath());
    QFile out(file + ".part");
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(QJsonObject{{"velocity", list}}).toJson(QJsonDocument::Compact));
        out.close();
        QFile::remove(file);
        out.rename(file);
    }
}

std::shared_ptr<const Motion> load(const QString &file)
{
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly))
        return nullptr;
    const QJsonArray list = QJsonDocument::fromJson(in.readAll()).object().value("velocity").toArray();
    auto motion = std::make_shared<Motion>();
    for (const QJsonValue &v : list)
        motion->velocity.append(QPointF(v.toArray().at(0).toDouble(), v.toArray().at(1).toDouble()));
    return motion;
}

}

bool rollingMotion(const QString &path, double fps, double time, double *vx, double *vy, bool background)
{
    const QString key = motionKey(path, fps);
    std::shared_ptr<const Motion> motion;
    {
        QMutexLocker lock(&motionMutex());
        motion = motionCache().value(key);
    }
    if (!motion) {
        const QString file = motionFile(key);
        motion = load(file);
        if (!motion) {
            if (background) {
                QMutexLocker lock(&motionMutex());
                if (!motionRunning().contains(key)) {
                    motionRunning().insert(key);
                    (void)QtConcurrent::run([key, path, fps, file] {
                        const auto result = analyze(path, fps);
                        save(file, *result);
                        QMutexLocker lock(&motionMutex());
                        motionCache().insert(key, result);
                        motionRunning().remove(key);
                    });
                }
                return false;
            }
            motion = analyze(path, fps);
            save(file, *motion);
        }
        QMutexLocker lock(&motionMutex());
        motionCache().insert(key, motion);
    }
    if (motion->velocity.isEmpty())
        return false;
    const int i = std::clamp(int(std::floor(time)), 0, int(motion->velocity.size()) - 1);
    const int j = std::min(i + 1, int(motion->velocity.size()) - 1);
    const double f = std::clamp(time - std::floor(time), 0.0, 1.0);
    *vx = motion->velocity[i].x() * (1 - f) + motion->velocity[j].x() * f;
    *vy = motion->velocity[i].y() * (1 - f) + motion->velocity[j].y() * f;
    return true;
}

}
