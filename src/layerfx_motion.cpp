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
#include <QRect>
#include <QSet>
#include <QtConcurrent/QtConcurrentRun>
#include <cmath>
#include <memory>

// Rolling Shutter Repair needs the camera's motion. I measure it the way a
// stabilizer's first pass does, only cheaper: every frame comes down to a
// small grey picture, and the shift that best lines it up with the one
// before (a coarse-to-fine block search over the whole frame) is the
// motion for that frame. For Pixel Motion the same search runs again on a
// grid of blocks around that shift, giving a coarse motion field that
// follows things moving on their own. Detailed Analysis searches a picture
// twice the size.

namespace layerfx {

namespace {

struct Motion {
    QVector<QPointF> velocity;        // per frame, in frame fractions per frame
    QVector<QVector<QPointF>> field;  // per frame, kFieldColumns x kFieldRows blocks, row by row
};

QMutex &motionMutex() { static QMutex mutex; return mutex; }
QHash<QString, std::shared_ptr<const Motion>> &motionCache() { static QHash<QString, std::shared_ptr<const Motion>> cache; return cache; }
QSet<QString> &motionRunning() { static QSet<QString> running; return running; }

QString motionKey(const QString &path, double fps, bool detailed)
{
    const QFileInfo info(path);
    return path + '|' + QString::number(fps, 'f', 4) + '|' + QString::number(info.size()) + '|'
           + QString::number(info.lastModified().toMSecsSinceEpoch()) + (detailed ? "|detailed" : "");
}

QString motionFile(const QString &key)
{
    const QByteArray hash = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex().left(16);
    return QDir(Compositor::cacheDirectoryPath()).filePath("rolling2-" + QString::fromLatin1(hash) + ".json");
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
// the part of `area` they share, in a picture `w` x `h`; `step` skips pixels.
float difference(const QVector<float> &a, const QVector<float> &b, int w, int h, const QRect &area, int dx, int dy, int step)
{
    double sum = 0;
    int count = 0;
    const int x0 = std::max(area.left(), -dx), x1 = std::min(area.right(), w - 1 - dx);
    const int y0 = std::max(area.top(), -dy), y1 = std::min(area.bottom(), h - 1 - dy);
    for (int y = y0; y <= y1; y += step)
        for (int x = x0; x <= x1; x += step) {
            sum += std::abs(a[y * w + x] - b[(y + dy) * w + (x + dx)]);
            ++count;
        }
    return count * step * step * 4 >= area.width() * area.height() ? float(sum / count) : 1e9f;
}

// The shift of `b` against `a` within `area`, searched `reach` pixels
// around `around`, with sub-pixel accuracy (a parabola through the best
// match and its neighbors).
QPointF shiftBetween(const QVector<float> &a, const QVector<float> &b, int w, int h, const QRect &area, QPoint around, int reach)
{
    int bx = around.x(), by = around.y();
    float best = 1e9f;
    // Coarse: every other shift; then the neighbors of the best one.
    for (int dy = around.y() - reach; dy <= around.y() + reach; dy += 2)
        for (int dx = around.x() - reach; dx <= around.x() + reach; dx += 2)
            if (const float d = difference(a, b, w, h, area, dx, dy, 2); d < best) {
                best = d;
                bx = dx;
                by = dy;
            }
    // Fine: every pixel, around the coarse winner.
    const int cx = bx, cy = by;
    best = 1e9f;
    for (int dy = cy - 1; dy <= cy + 1; ++dy)
        for (int dx = cx - 1; dx <= cx + 1; ++dx)
            if (const float d = difference(a, b, w, h, area, dx, dy, 1); d < best) {
                best = d;
                bx = dx;
                by = dy;
            }
    auto refine = [&](float minus, float plus) {
        const float denominator = minus - 2 * best + plus;
        return denominator > 1e-6f && minus < 1e8f && plus < 1e8f ? std::clamp(0.5f * (minus - plus) / denominator, -0.5f, 0.5f) : 0.0f;
    };
    const float fx = refine(difference(a, b, w, h, area, bx - 1, by, 1), difference(a, b, w, h, area, bx + 1, by, 1));
    const float fy = refine(difference(a, b, w, h, area, bx, by - 1, 1), difference(a, b, w, h, area, bx, by + 1, 1));
    return QPointF(bx + fx, by + fy);
}

std::shared_ptr<const Motion> analyze(const QString &path, double fps, bool detailed)
{
    auto motion = std::make_shared<Motion>();
    VideoDecoder decoder(path, false);
    if (!decoder.isOpen())
        return motion;
    const int w = detailed ? 384 : 192, h = detailed ? 216 : 108;
    const int reach = detailed ? 24 : 12;
    QVector<float> previous;
    QVector<QPointF> shifts;
    QVector<QVector<QPointF>> fields;
    // Frames at the sequence's rate, as the clip's source times count them.
    const MediaInfo info = MediaInfo::probe(path);
    const int frames = info.durationUs > 0 ? std::min(216000, int(std::ceil(info.durationUs / 1e6 * fps))) : 1;
    const QRect all(0, 0, w, h);
    for (int frame = 0; frame < frames; ++frame) {
        const qint64 us = qint64(std::llround(frame / fps * 1e6));
        const QImage image = decoder.frameAt(us, QSize(w * 2, h * 2));
        if (image.isNull())
            break;
        const QVector<float> current = grey(image, w, h);
        QVector<QPointF> field(kFieldColumns * kFieldRows);
        if (!previous.isEmpty()) {
            // Content moved by the shift that lines the new frame up with
            // the old one, in frame fractions.
            const QPointF s = shiftBetween(previous, current, w, h, all, QPoint(0, 0), reach);
            shifts.append(QPointF(s.x() / w, s.y() / h));
            const QPoint around(qRound(s.x()), qRound(s.y()));
            for (int j = 0; j < kFieldRows; ++j)
                for (int i = 0; i < kFieldColumns; ++i) {
                    const QRect block(i * w / kFieldColumns, j * h / kFieldRows, w / kFieldColumns, h / kFieldRows);
                    const QPointF b = shiftBetween(previous, current, w, h, block, around, reach / 3);
                    // A flat block matches anywhere; it keeps the frame's
                    // shift unless its own clearly fits better.
                    const float global = difference(previous, current, w, h, block, around.x(), around.y(), 1);
                    const float own = difference(previous, current, w, h, block, qRound(b.x()), qRound(b.y()), 1);
                    const QPointF chosen = own < global * 0.75f && global - own > 1 ? b : s;
                    field[j * kFieldColumns + i] = QPointF(chosen.x() / w, chosen.y() / h);
                }
        } else {
            shifts.append(QPointF());
        }
        fields.append(field);
        previous = current;
    }
    // A frame's velocity: the mean of the moves into and out of it.
    const int n = shifts.size();
    motion->velocity.resize(n);
    motion->field.resize(n);
    for (int i = 0; i < n; ++i) {
        const int next = std::min(i + 1, n - 1);
        motion->velocity[i] = i == 0 ? shifts[next] : (shifts[i] + shifts[next]) / 2;
        QVector<QPointF> field(kFieldColumns * kFieldRows);
        for (int k = 0; k < field.size(); ++k)
            field[k] = i == 0 ? fields[next][k] : (fields[i][k] + fields[next][k]) / 2;
        motion->field[i] = field;
    }
    return motion;
}

QJsonArray pointsToJson(const QVector<QPointF> &points)
{
    QJsonArray list;
    for (const QPointF &v : points)
        list.append(QJsonArray{v.x(), v.y()});
    return list;
}

QVector<QPointF> pointsFromJson(const QJsonArray &list)
{
    QVector<QPointF> points;
    for (const QJsonValue &v : list)
        points.append(QPointF(v.toArray().at(0).toDouble(), v.toArray().at(1).toDouble()));
    return points;
}

void save(const QString &file, const Motion &motion)
{
    QJsonArray fields;
    for (const QVector<QPointF> &field : motion.field)
        fields.append(pointsToJson(field));
    QDir().mkpath(QFileInfo(file).absolutePath());
    QFile out(file + ".part");
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(QJsonObject{{"velocity", pointsToJson(motion.velocity)}, {"field", fields}})
                      .toJson(QJsonDocument::Compact));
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
    const QJsonObject object = QJsonDocument::fromJson(in.readAll()).object();
    auto motion = std::make_shared<Motion>();
    motion->velocity = pointsFromJson(object.value("velocity").toArray());
    for (const QJsonValue &field : object.value("field").toArray())
        motion->field.append(pointsFromJson(field.toArray()));
    if (motion->field.size() != motion->velocity.size())
        return nullptr; // written by an older build: measure again
    return motion;
}

}

bool rollingMotion(const QString &path, double fps, double time, bool detailed, bool background, RollingMotion *out)
{
    const QString key = motionKey(path, fps, detailed);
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
                    (void)QtConcurrent::run([key, path, fps, file, detailed] {
                        const auto result = analyze(path, fps, detailed);
                        save(file, *result);
                        QMutexLocker lock(&motionMutex());
                        motionCache().insert(key, result);
                        motionRunning().remove(key);
                    });
                }
                return false;
            }
            motion = analyze(path, fps, detailed);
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
    out->velocity = motion->velocity[i] * (1 - f) + motion->velocity[j] * f;
    out->field.resize(kFieldColumns * kFieldRows);
    for (int k = 0; k < out->field.size(); ++k)
        out->field[k] = motion->field[i].value(k) * (1 - f) + motion->field[j].value(k) * f;
    return true;
}

}
