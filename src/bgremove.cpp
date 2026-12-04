#include "bgremove.h"

#include "compositor.h"
#include "mediainfo.h"
#include "parallel.h"
#include "timeline.h"
#include "timelinestate.h"
#include "videodecoder.h"

#include <QCache>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QThread>

#include <atomic>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <utility>

static QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

namespace bgremove {

namespace {

// The pictures kept beside each cut are this big (longer side): twice the
// cut's size, so the guided filter has detail to pull the edge onto.
constexpr int kGuideSize = matte::kWorkSize * 2;
constexpr int kMatteCut = 31, kMatteUnder = 32; // layerfx.frag kinds

enum Background { Transparent = 0, SolidColor, Gradient, Picture, VideoTrack, Blurred };

QStringList trackChoices()
{
    QStringList list;
    for (int i = 1; i <= 12; ++i)
        list << tr("Video %1").arg(i);
    return list;
}

QString folderFor(const QString &signature)
{
    return QDir(Compositor::cacheDirectoryPath()).filePath("matte-" + signature);
}
QString cutFile(const QString &folder, qint64 frame) { return folder + QString("/m%1.png").arg(frame, 7, 10, QChar('0')); }
QString guideFile(const QString &folder, qint64 frame) { return folder + QString("/g%1.jpg").arg(frame, 7, 10, QChar('0')); }
QString doneFile(const QString &folder) { return folder + "/done"; }

// What has been analyzed: the range a finished analysis covered.
bool covered(const QString &folder, qint64 first, qint64 last)
{
    QFile file(doneFile(folder));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QList<QByteArray> parts = file.readAll().trimmed().split(' ');
    return parts.size() == 2 && parts[0].toLongLong() <= first && parts[1].toLongLong() >= last;
}

struct State {
    QMutex mutex;
    QHash<QString, double> running; // signature to progress
    QHash<QString, std::shared_ptr<std::atomic<bool>>> stops;
    QSet<QThread *> threads;
    bool quitting = false;
    std::map<QString, std::shared_ptr<std::mutex>> locks;
    std::function<void(bool)> changed;
    QCache<QString, QImage> cuts{96};
    QCache<QString, QImage> guides{24};
    QCache<QString, QImage> finished{12};
    QHash<QString, QColor> backdrops;
};
State &state()
{
    static State s;
    return s;
}

std::shared_ptr<std::mutex> lockFor(const QString &signature)
{
    QMutexLocker lock(&state().mutex);
    auto &slot = state().locks[signature];
    if (!slot)
        slot = std::make_shared<std::mutex>();
    return slot;
}

void notify(bool finished)
{
    std::function<void(bool)> callback;
    {
        QMutexLocker lock(&state().mutex);
        callback = state().changed;
    }
    if (callback)
        callback(finished);
}

// On the way out, running analyses stop at their next frame and are
// waited for, so none outlives the application.
void shutdown()
{
    QList<QThread *> threads;
    {
        QMutexLocker lock(&state().mutex);
        state().quitting = true;
        for (const auto &stop : std::as_const(state().stops))
            stop->store(true);
        threads = state().threads.values();
    }
    for (QThread *thread : threads)
        thread->wait();
}

void queue(const Request &request)
{
    const QString signature = request.signature();
    auto stop = std::make_shared<std::atomic<bool>>(false);
    {
        QMutexLocker lock(&state().mutex);
        if (state().quitting || state().running.contains(signature))
            return;
        state().running.insert(signature, 0);
        state().stops.insert(signature, stop);
    }
    static const bool hooked = [] {
        if (QCoreApplication::instance())
            QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, [] { shutdown(); });
        return true;
    }();
    Q_UNUSED(hooked);
    QThread *worker = QThread::create([request, signature, stop] {
        becomeBackgroundThread();
        int step = 0;
        analyze(request, [signature, stop, &step](double value) {
            {
                QMutexLocker lock(&state().mutex);
                state().running[signature] = value;
            }
            // Now and then, so the monitor shows the cut-out filling in.
            if (++step % 24 == 0)
                notify(false);
            return !stop->load();
        });
        {
            QMutexLocker lock(&state().mutex);
            state().running.remove(signature);
            state().stops.remove(signature);
        }
        notify(true);
    });
    {
        QMutexLocker lock(&state().mutex);
        state().threads.insert(worker);
    }
    QObject::connect(worker, &QThread::finished, worker, [worker] {
        {
            QMutexLocker lock(&state().mutex);
            state().threads.remove(worker);
        }
        worker->deleteLater();
    });
    worker->start();
}

// Stops an analysis nobody needs any more (its strokes were changed).
void stop(const QString &signature)
{
    QMutexLocker lock(&state().mutex);
    if (const auto flag = state().stops.value(signature))
        flag->store(true);
}

QColor stringColor(const Effect &e, const char *key, const char *fallback)
{
    return QColor(e.strings.value(key, fallback).toString());
}

void put(layerfx::Pass &pass, int vec, float a, float b = 0, float c = 0, float d = 0)
{
    pass.p[vec * 4] = a;
    pass.p[vec * 4 + 1] = b;
    pass.p[vec * 4 + 2] = c;
    pass.p[vec * 4 + 3] = d;
}

// A background picture loaded once and drawn to cover the layer.
QImage coverPicture(const QString &path, QSizeF frame)
{
    static QMutex mutex;
    static QCache<QString, QImage> cache(4);
    const QSize size = frame.toSize().scaled(1920, 1920, Qt::KeepAspectRatio).expandedTo(QSize(16, 16));
    const QString key = path + QString("|%1x%2").arg(size.width()).arg(size.height());
    QMutexLocker lock(&mutex);
    if (QImage *hit = cache.object(key))
        return *hit;
    const QImage source(path);
    if (source.isNull())
        return {};
    const QImage scaled = source.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QImage out = scaled.copy((scaled.width() - size.width()) / 2, (scaled.height() - size.height()) / 2, size.width(), size.height())
                     .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    cache.insert(key, new QImage(out));
    return out;
}

} // namespace

QVector<EffectDef> effectDefs()
{
    QVector<EffectDef> d;
    // Remove Background: the analysis settings (method, clean plate) are
    // not animatable, since they decide the cut for the whole clip; the
    // matte controls and the background are.
    d.append({"bgRemove", tr("Remove Background"), "Video Effects/Keying", true, false,
              {{"method", tr("Method"), 0, 0, 1, 1, 0, "", {tr("Subject (click)"), tr("Clean Plate")}, false},
               {"threshold", tr("Plate Threshold"), 12, 0, 100, 0.5, 1, " %", {}, false},
               {"plateSoftness", tr("Plate Softness"), 8, 0, 100, 0.5, 1, " %", {}, false},
               {"refine", tr("Edge Refine"), 50, 0, 100, 1, 0, " %"},
               {"smoothing", tr("Temporal Smoothing"), 30, 0, 100, 1, 0, " %"},
               {"shift", tr("Shift Edge"), 0, -50, 50, 0.5, 1, ""},
               {"choke", tr("Choke"), 0, 0, 100, 0.5, 1, " %"},
               {"feather", tr("Feather"), 1, 0, 100, 0.5, 1, ""},
               {"spill", tr("Spill Suppression"), 40, 0, 100, 0.5, 1, " %"},
               {"background", tr("Background"), 0, 0, 5, 1, 0, "",
                {tr("Transparent"), tr("Color"), tr("Gradient"), tr("Image"), tr("Video Track"), tr("Blurred Original")}, false},
               {"blur", tr("Background Blur"), 30, 0, 100, 0.5, 1, ""},
               {"track", tr("Background Track"), 0, 0, 11, 1, 0, "", trackChoices(), false},
               {"view", tr("View"), 0, 0, 2, 1, 0, "", {tr("Composite"), tr("Alpha Channel"), tr("Red Overlay")}, false}},
              {{"color", tr("Background Color"), "#1f2a44", "color"},
               {"color2", tr("Gradient End"), "#6b7fa8", "color"},
               {"image", tr("Background Image"), "", "file"},
               {"strokes", tr("Subject Strokes"), "", "hidden"},
               {"plate", tr("Clean Plate Frame"), "", "hidden"}}});
    return d;
}

bool handles(const QString &type) { return type == "bgRemove"; }

int inputTrack(const Effect &effect, double time)
{
    if (effect.type != "bgRemove" || int(effect.param("background", time)) != VideoTrack || int(effect.param("view", time)) != 0)
        return 0;
    return int(effect.param("track", time)) + 1;
}

QString Request::signature() const
{
    // What the cuts depend on. The range is left out: a longer clip reuses
    // the frames already cut.
    QByteArray text = "matte1|" + path.toUtf8() + '|' + stamp + '|' + QByteArray::number(method);
    if (method == 0)
        text += '|' + matte::strokesToJson(keys).toUtf8();
    else
        text += '|' + QByteArray::number(plateTime) + '|' + QByteArray::number(threshold) + '|' + QByteArray::number(softness);
    return QString::fromLatin1(QCryptographicHash::hash(text, QCryptographicHash::Sha1).toHex().left(20));
}

Request request(const Effect &effect, const Clip &clip, double fps)
{
    Request r;
    r.path = clip.path;
    {
        const QFileInfo info(clip.path);
        r.stamp = QByteArray::number(info.size()) + ':' + QByteArray::number(info.lastModified().toMSecsSinceEpoch());
    }
    r.still = clip.sourceUs < 0;
    r.usPerFrame = 1e6 / std::max(1.0, fps) * MediaInfo::interpretation(clip.path);
    if (r.still) {
        r.first = r.last = 0;
    } else {
        const double a = clip.sourceAt(double(clip.start)), b = clip.sourceAt(double(clip.end() - 1));
        r.first = std::max<qint64>(0, std::llround(std::floor(std::min(a, b))));
        r.last = std::max<qint64>(r.first, std::llround(std::ceil(std::max(a, b))));
    }
    r.method = int(effect.param("method", 0));
    r.keys = matte::strokesFromJson(effect.strings.value("strokes").toString());
    const QString plate = effect.strings.value("plate").toString();
    r.plateTime = plate.isEmpty() ? -1 : plate.toDouble();
    r.threshold = effect.param("threshold", 0) / 100;
    r.softness = effect.param("plateSoftness", 0) / 100;
    return r;
}

bool analyze(const Request &request, const std::function<bool(double)> &progress)
{
    if (request.path.isEmpty())
        return false;
    const QString signature = request.signature();
    const QString folder = folderFor(signature);
    const std::shared_ptr<std::mutex> lock = lockFor(signature);
    std::lock_guard<std::mutex> guard(*lock);
    if (covered(folder, request.first, request.last))
        return true;
    QDir().mkpath(folder);
    VideoDecoder decoder(request.path, false);
    if (!decoder.isOpen())
        return false;
    const qint64 first = request.first, last = request.last;
    const double total = double(last - first + 1);
    auto report = [&](double value) { return !progress || progress(std::clamp(value, 0.0, 1.0)); };

    // The pictures first, in decode order, so the cuts can run both ways
    // without seeking.
    auto decode = [&](qint64 frame) {
        const qint64 us = request.still ? 0 : qint64(std::llround(double(frame) * request.usPerFrame));
        return decoder.frameAt(us, QSize(kGuideSize, kGuideSize)).convertToFormat(QImage::Format_RGB32);
    };
    for (qint64 n = first; n <= last; ++n) {
        const QString file = guideFile(folder, n);
        if (!QFileInfo::exists(file)) {
            const QImage picture = decode(n);
            if (picture.isNull())
                return false;
            picture.save(file, "JPG", 92);
        }
        if (!report(0.35 * double(n - first + 1) / total))
            return false;
    }
    auto picture = [&](qint64 n) { return matte::working(QImage(guideFile(folder, n))); };
    auto save = [&](qint64 n, const QImage &cut) {
        if (!cut.isNull())
            cut.save(cutFile(folder, n), "PNG");
        QMutexLocker lock(&state().mutex);
        state().cuts.remove(signature + ':' + QString::number(n));
    };

    if (request.method == 1) {
        // Clean plate: each frame on its own against the plate.
        QImage plate;
        if (request.plateTime >= 0) {
            const qint64 n = std::llround(request.plateTime);
            plate = (n >= first && n <= last) ? picture(n) : matte::working(decode(n));
        }
        if (plate.isNull())
            return false;
        for (qint64 n = first; n <= last; ++n) {
            save(n, matte::difference(picture(n), plate, request.threshold, request.softness));
            if (!report(0.35 + 0.65 * double(n - first + 1) / total))
                return false;
        }
    } else {
        // The strokes by frame. A still takes them all on its one frame.
        QMap<qint64, QVector<matte::Stroke>> byFrame;
        for (const matte::KeyStrokes &key : request.keys) {
            const qint64 n = request.still ? 0 : std::clamp<qint64>(std::llround(key.time), first, last);
            byFrame[n] += key.strokes;
        }
        // The anchor: the first frame whose strokes cut something on their
        // own. From it the cut runs forward to the end and back to the
        // start; frames with strokes on the way are fixed by them.
        qint64 anchor = -1;
        QImage anchorCut;
        matte::Models anchorModels;
        for (auto it = byFrame.cbegin(); it != byFrame.cend() && anchor < 0; ++it) {
            anchorCut = matte::cutKey(picture(it.key()), it.value(), &anchorModels);
            if (!anchorCut.isNull())
                anchor = it.key();
        }
        if (anchor >= 0) {
            save(anchor, anchorCut);
            double done = 1;
            for (int direction : {1, -1}) {
                QImage previous = anchorCut, previousPicture = picture(anchor);
                matte::Models models = anchorModels;
                for (qint64 n = anchor + direction; n >= first && n <= last; n += direction) {
                    const QImage current = picture(n);
                    const QImage cut = matte::cutNext(current, previousPicture, previous, models, byFrame.value(n));
                    save(n, cut);
                    previous = cut;
                    previousPicture = current;
                    if (!report(0.35 + 0.65 * ++done / total))
                        return false;
                }
            }
        }
    }
    QFile done(doneFile(folder));
    if (done.open(QIODevice::WriteOnly))
        done.write(QByteArray::number(first) + ' ' + QByteArray::number(last));
    return true;
}

bool cutFor(const Request &request, qint64 frame, bool run, QImage *cut, QImage *guide)
{
    const QString signature = request.signature();
    const QString folder = folderFor(signature);
    frame = request.still ? 0 : std::clamp(frame, request.first, request.last);
    const QString key = signature + ':' + QString::number(frame);
    auto load = [&]() {
        QMutexLocker lock(&state().mutex);
        QImage *c = state().cuts.object(key);
        QImage *g = guide ? state().guides.object(key) : nullptr;
        if (c && (!guide || g)) {
            *cut = *c;
            if (guide)
                *guide = *g;
            return true;
        }
        lock.unlock();
        const QImage loadedCut(cutFile(folder, frame));
        if (loadedCut.isNull())
            return false;
        QImage loadedGuide;
        if (guide) {
            loadedGuide = QImage(guideFile(folder, frame));
            if (loadedGuide.isNull())
                return false;
            *guide = loadedGuide;
        }
        *cut = loadedCut;
        lock.relock();
        state().cuts.insert(key, new QImage(loadedCut));
        if (guide)
            state().guides.insert(key, new QImage(loadedGuide));
        return true;
    };
    if (load())
        return true;
    if (covered(folder, request.first, request.last))
        return false; // analyzed, and nothing cut here
    if (!run) {
        queue(request);
        return false;
    }
    analyze(request);
    return load();
}

int running()
{
    QMutexLocker lock(&state().mutex);
    return int(state().running.size());
}

double progress()
{
    QMutexLocker lock(&state().mutex);
    if (state().running.isEmpty())
        return 0;
    double sum = 0;
    for (const double value : std::as_const(state().running))
        sum += value;
    return sum / state().running.size();
}

void onChanged(std::function<void(bool)> callback)
{
    QMutexLocker lock(&state().mutex);
    state().changed = std::move(callback);
}

void flush()
{
    QMutexLocker lock(&state().mutex);
    state().cuts.clear();
    state().guides.clear();
    state().finished.clear();
    state().backdrops.clear();
}

QImage finishedMatte(const Request &request, const Effect &effect, double time, qint64 frame, double framePixels, bool run,
                     QColor *backdrop)
{
    const QString signature = request.signature();
    const double refine = std::clamp(effect.param("refine", time), 0.0, 100.0);
    const double smoothing = request.still ? 0 : std::clamp(effect.param("smoothing", time), 0.0, 100.0);
    const double shift = effect.param("shift", time), choke = effect.param("choke", time) / 100, feather = effect.param("feather", time);
    const QString key = QString("%1:%2:%3:%4:%5:%6:%7:%8").arg(signature).arg(frame).arg(refine).arg(smoothing).arg(shift).arg(choke)
                            .arg(feather).arg(framePixels);
    {
        QMutexLocker lock(&state().mutex);
        if (QImage *hit = state().finished.object(key)) {
            if (backdrop)
                *backdrop = state().backdrops.value(key);
            return *hit;
        }
    }
    QImage cut, guide;
    if (!cutFor(request, frame, run, &cut, &guide))
        return {};
    // Temporal smoothing: the cuts of up to three frames each side, the
    // nearer ones counting more.
    const int span = int(std::lround(smoothing / 100 * 3));
    QVector<QImage> cuts{cut};
    QVector<double> weights{1};
    for (int d = 1; d <= span; ++d)
        for (const int side : {-1, 1}) {
            QImage other;
            if (cutFor(request, frame + side * d, run, &other, nullptr)) {
                cuts << other;
                weights << std::exp(-double(d * d) / (2 * std::max(0.5, span / 2.0) * std::max(0.5, span / 2.0))) * smoothing / 100;
            }
        }
    QImage blended = cuts.size() > 1 ? matte::blend(cuts, weights) : cut;
    QImage up = blended.scaled(guide.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    // Edge refine: the guided filter pulls the edge onto the picture's own.
    if (refine > 0)
        up = matte::guided(guide, up, 1 + int(std::lround(refine / 100 * 7)), 1e-4 + 2e-3 * (1 - refine / 100));
    // The controls are in sequence pixels; the matte is the guide's size.
    const double toGuide = guide.height() / std::max(1.0, framePixels);
    const QImage out = matte::adjust(up, shift * toGuide, choke, feather * toGuide);
    const QColor back = matte::backdrop(guide, out);
    QMutexLocker lock(&state().mutex);
    state().finished.insert(key, new QImage(out));
    state().backdrops.insert(key, back);
    if (backdrop)
        *backdrop = back;
    return out;
}

void add(QVector<layerfx::Pass> &passes, const Effect &e, const layerfx::Context &c)
{
    if (!c.clip || c.clip->kind != "media" || c.clip->path.isEmpty())
        return;
    const Request r = request(e, *c.clip, c.fps);
    if (r.method == 0 && r.keys.isEmpty())
        return; // nothing picked yet: the clip shows as it is
    if (r.method == 1 && r.plateTime < 0)
        return;
    const double t = c.time;
    QColor backdrop;
    const QImage matteImage = finishedMatte(r, e, t, std::llround(t), c.frame.height(), !c.background, &backdrop);
    if (matteImage.isNull())
        return;
    const int view = int(e.param("view", t));
    const int background = int(e.param("background", t));
    layerfx::Pass pass;
    pass.kind = kMatteCut;
    pass.image = matteImage;
    // Blur radius in frame heights, as Camera Blur's.
    put(pass, 0, float(view), float(background), float(std::clamp(e.param("spill", t), 0.0, 100.0) / 100),
        float(std::clamp(e.param("blur", t), 0.0, 100.0) / 100 * 0.08));
    const QColor a = stringColor(e, "color", "#1f2a44"), b = stringColor(e, "color2", "#6b7fa8");
    put(pass, 1, float(a.redF()), float(a.greenF()), float(a.blueF()));
    put(pass, 2, float(b.redF()), float(b.greenF()), float(b.blueF()));
    if (backdrop.isValid())
        put(pass, 3, float(backdrop.redF()), float(backdrop.greenF()), float(backdrop.blueF()), 1);
    passes.append(pass);
    if (view != 0)
        return;
    if (background == Picture) {
        const QImage picture = coverPicture(e.strings.value("image").toString(), c.frame * c.scale);
        if (picture.isNull())
            return;
        layerfx::Pass under;
        under.kind = kMatteUnder;
        under.image = picture;
        passes.append(under);
    } else if (background == VideoTrack) {
        // The compositor hands the track's picture to the last pass.
        layerfx::Pass under;
        under.kind = kMatteUnder;
        passes.append(under);
    }
}

// ---- MatteTool --------------------------------------------------------------------

MatteTool::MatteTool(Timeline *timeline, QObject *parent) : QObject(parent), m_timeline(timeline)
{
    QPointer<MatteTool> self(this);
    onChanged([self](bool finished) {
        QMetaObject::invokeMethod(self, [self, finished] {
            if (!self)
                return;
            emit self->changed();
            if (finished)
                emit self->analyzed();
        }, Qt::QueuedConnection);
    });
}

int MatteTool::target(qint64 frame) const
{
    if (!m_timeline)
        return 0;
    const TimelineState &st = m_timeline->state();
    int best = 0, bestTrack = -1;
    for (const Clip &clip : st.clips) {
        if (clip.start > frame || clip.end() <= frame || !st.tracks.value(clip.track).video || clip.kind != "media")
            continue;
        if (m_timeline->isSelected(clip.id))
            return clip.id;
        if (clip.track > bestTrack) {
            best = clip.id;
            bestTrack = clip.track;
        }
    }
    return best;
}

int MatteTool::effectIndex(int id) const
{
    if (!m_timeline)
        return -1;
    const Clip *clip = m_timeline->state().find(id);
    if (!clip)
        return -1;
    for (int i = 0; i < clip->effects.size(); ++i)
        if (clip->effects[i].type == "bgRemove")
            return i;
    return -1;
}

namespace {

// Where the clip's picture sits in the sequence frame at `frame`: a
// function from sequence-frame fractions to the picture's own fractions
// (through Motion's position, scale and turn), or an empty one.
std::function<bool(QPointF, QPointF *)> clipMapping(Timeline *timeline, int id, qint64 frame, double *heightRatio)
{
    const Clip *clip = timeline ? timeline->state().find(id) : nullptr;
    if (!clip || frame < clip->start || frame >= clip->end())
        return {};
    // The clip alone, only Motion and Opacity on, to find its picture.
    SequenceSet set = timeline->scene();
    TimelineState &st = set.sequences[set.root];
    st.clips.removeIf([id](const Clip &c) { return c.id != id; });
    if (Clip *copy = st.find(id))
        copy->effects.removeIf([](const Effect &e) { return e.type != "motion" && e.type != "opacity"; });
    Compositor compositor(RenderOptions{false});
    const double scale = 480.0 / std::max(1, std::max(st.width, st.height));
    const FrameLayers layers = compositor.layers(set, frame, scale);
    const Layer *found = nullptr;
    for (const Layer &l : layers.layers)
        if (l.kind == Layer::Frame || l.kind == Layer::Image || l.kind == Layer::Nested)
            found = &l;
    if (!found || found->size.isEmpty())
        return {};
    const Layer layer = *found;
    const double w = layers.width, h = layers.height;
    if (heightRatio)
        *heightRatio = h / layer.size.height();
    return [layer, w, h](QPointF at, QPointF *out) {
        // Back through Motion's turn about the anchor into the layer's frame.
        const QPointF q(at.x() * w, at.y() * h);
        const double turn = -layer.rotation * M_PI / 180, cs = std::cos(turn), sn = std::sin(turn);
        const QPointF d = q - layer.center - layer.anchor;
        const QPointF local(cs * d.x() - sn * d.y() + layer.anchor.x(), sn * d.x() + cs * d.y() + layer.anchor.y());
        const double u = local.x() / layer.size.width() + 0.5, v = local.y() / layer.size.height() + 0.5;
        if (u < -0.05 || v < -0.05 || u > 1.05 || v > 1.05)
            return false;
        *out = QPointF(std::clamp(u, 0.0, 1.0), std::clamp(v, 0.0, 1.0));
        return true;
    };
}

// The signature of the clip's Remove Background analysis as it stands.
QString currentSignature(Timeline *timeline, int id)
{
    const Clip *clip = timeline ? timeline->state().find(id) : nullptr;
    if (!clip)
        return {};
    for (const Effect &e : clip->effects)
        if (e.type == "bgRemove")
            return request(e, *clip, timeline->state().fps()).signature();
    return {};
}

// Calls `edit`, then stops the analysis it made out of date.
template <typename Edit>
auto supersede(Timeline *timeline, int id, Edit &&edit)
{
    const QString before = currentSignature(timeline, id);
    const auto result = edit();
    if (!before.isEmpty() && currentSignature(timeline, id) != before)
        stop(before);
    return result;
}

} // namespace

QVariantMap MatteTool::toClip(int id, qint64 frame, double fx, double fy) const
{
    double ratio = 1;
    const auto map = clipMapping(m_timeline, id, frame, &ratio);
    QPointF out;
    if (!map || !map(QPointF(fx, fy), &out))
        return {};
    return {{"x", out.x()}, {"y", out.y()}, {"heightRatio", ratio}};
}

int MatteTool::stroke(int id, qint64 frame, const QVariantList &points, bool include, double radius)
{
    if (!m_timeline || points.isEmpty())
        return -1;
    const Clip *clip = m_timeline->state().find(id);
    if (!clip || clip->kind != "media")
        return -1;
    matte::Stroke s;
    s.include = include;
    double ratio = 1;
    const auto map = clipMapping(m_timeline, id, frame, &ratio);
    if (!map)
        return -1;
    for (const QVariant &p : points) {
        const QVariantMap m = p.toMap();
        QPointF local;
        if (map(QPointF(m.value("x").toDouble(), m.value("y").toDouble()), &local))
            s.points.append(local);
    }
    if (s.points.isEmpty())
        return -1;
    // The radius was a fraction of the sequence frame's height.
    s.radius = std::clamp(radius * ratio, 0.002, 0.3);
    const double time = clip->sourceAt(double(std::clamp(frame, clip->start, clip->end() - 1)));
    int index = effectIndex(id);
    const bool added = index < 0;
    const bool done = supersede(m_timeline, id, [&] { return m_timeline->editWith(include ? tr("Select Subject") : tr("Exclude From Subject"), [&](TimelineState &st) {
        Clip *c = st.find(id);
        if (!c)
            return;
        if (added) {
            if (!st.addEffect(id, "bgRemove"))
                return;
            index = int(c->effects.size()) - 1;
        }
        Effect &e = c->effects[index];
        QVector<matte::KeyStrokes> keys = matte::strokesFromJson(e.strings.value("strokes").toString());
        auto it = std::find_if(keys.begin(), keys.end(), [&](const matte::KeyStrokes &k) { return std::abs(k.time - time) < 0.5; });
        if (it == keys.end()) {
            keys.append(matte::KeyStrokes{time, {}});
            it = keys.end() - 1;
        }
        it->strokes.append(s);
        e.strings["strokes"] = matte::strokesToJson(keys);
        e.params["method"] = Param{0, {}};
    }); });
    return done ? effectIndex(id) : -1;
}

bool MatteTool::clearStrokes(int id, qint64 frame, bool all)
{
    const int index = effectIndex(id);
    if (!m_timeline || index < 0)
        return false;
    const Clip *clip = m_timeline->state().find(id);
    if (!clip)
        return false;
    const double time = clip->sourceAt(double(std::clamp(frame, clip->start, clip->end() - 1)));
    return supersede(m_timeline, id, [&] { return m_timeline->editWith(all ? tr("Clear Subject") : tr("Clear Frame Strokes"), [&](TimelineState &st) {
        Effect &e = st.find(id)->effects[index];
        QVector<matte::KeyStrokes> keys = matte::strokesFromJson(e.strings.value("strokes").toString());
        if (all)
            keys.clear();
        else
            keys.removeIf([&](const matte::KeyStrokes &k) { return std::abs(k.time - time) < 0.5; });
        e.strings["strokes"] = keys.isEmpty() ? QString() : matte::strokesToJson(keys);
    }); });
}

int MatteTool::strokeCount(int id, qint64 frame) const
{
    const int index = effectIndex(id);
    if (!m_timeline || index < 0)
        return 0;
    const Clip *clip = m_timeline->state().find(id);
    const double time = clip->sourceAt(double(std::clamp(frame, clip->start, clip->end() - 1)));
    for (const matte::KeyStrokes &k : matte::strokesFromJson(clip->effects[index].strings.value("strokes").toString()))
        if (std::abs(k.time - time) < 0.5)
            return int(k.strokes.size());
    return 0;
}

bool MatteTool::setCleanPlate(int id, qint64 frame)
{
    if (!m_timeline)
        return false;
    const Clip *clip = m_timeline->state().find(id);
    if (!clip || clip->kind != "media")
        return false;
    const double time = clip->sourceAt(double(std::clamp(frame, clip->start, clip->end() - 1)));
    int index = effectIndex(id);
    const bool added = index < 0;
    return supersede(m_timeline, id, [&] { return m_timeline->editWith(tr("Set Clean Plate"), [&](TimelineState &st) {
        Clip *c = st.find(id);
        if (!c)
            return;
        if (added) {
            if (!st.addEffect(id, "bgRemove"))
                return;
            index = int(c->effects.size()) - 1;
        }
        Effect &e = c->effects[index];
        e.strings["plate"] = QString::number(std::round(time));
        e.params["method"] = Param{1, {}};
    }); });
}

QVariantMap MatteTool::smartKey(int id, qint64 frame)
{
    if (!m_timeline)
        return {};
    const Clip *clip = m_timeline->state().find(id);
    if (!clip || clip->kind != "media" || clip->path.isEmpty())
        return {};
    // The clip's own picture, before any effect, as the decoder gives it.
    VideoDecoder decoder(clip->path, false);
    const double time = clip->sourceAt(double(std::clamp(frame, clip->start, clip->end() - 1)));
    const double usPerFrame = 1e6 / std::max(1.0, m_timeline->state().fps()) * MediaInfo::interpretation(clip->path);
    const QImage picture = decoder.isOpen() ? decoder.frameAt(clip->sourceUs < 0 ? 0 : qint64(time * usPerFrame), QSize(640, 640)) : QImage();
    if (picture.isNull())
        return {};
    const matte::KeySetup setup = matte::smartKey(picture);
    if (!setup.color.isValid() || setup.coverage < 0.25) {
        emit m_timeline->message(tr("Smart Key: no even backdrop round the edges of this frame."));
        return {};
    }
    int index = -1;
    for (int i = 0; i < clip->effects.size(); ++i)
        if (clip->effects[i].type == "ultraKey") {
            index = i;
            break;
        }
    const bool added = index < 0;
    const bool done = m_timeline->editWith(tr("Smart Key"), [&](TimelineState &st) {
        Clip *c = st.find(id);
        if (!c)
            return;
        if (added) {
            if (!st.addEffect(id, "ultraKey"))
                return;
            index = int(c->effects.size()) - 1;
        }
        Effect &e = c->effects[index];
        e.strings["color"] = setup.color.name();
        e.params["tolerance"] = Param{setup.tolerance, {}};
        e.params["softness"] = Param{setup.softness, {}};
        e.params["spill"] = Param{setup.spill, {}};
    });
    if (!done)
        return {};
    return {{"index", index}, {"color", setup.color.name()}, {"tolerance", setup.tolerance}, {"softness", setup.softness},
            {"spill", setup.spill}};
}

bool MatteTool::analyzeClip(int id)
{
    const int index = effectIndex(id);
    if (!m_timeline || index < 0)
        return false;
    const Clip *clip = m_timeline->state().find(id);
    const Request r = request(clip->effects[index], *clip, m_timeline->state().fps());
    if ((r.method == 0 && r.keys.isEmpty()) || (r.method == 1 && r.plateTime < 0))
        return false;
    queue(r);
    emit changed();
    return true;
}

}
