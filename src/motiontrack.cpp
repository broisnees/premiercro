#include "motiontrack.h"

#include "compositor.h"
#include "effects.h"
#include "facefind.h"
#include "masktracker.h"
#include "motionblur.h"
#include "timelinestate.h"

#include <QTransform>
#include <algorithm>
#include <cmath>

namespace motiontrack {

QVector<QPointF> trackPoint(const QImage &first, QPointF start, const Picture &picture, int count, const Progress &progress)
{
    if (first.isNull() || count <= 0)
        return {};
    // A patch about 6% of the picture wide and as tall in pixels: big
    // enough to hold some texture, small enough to stay on one object.
    masktrack::Mask patch;
    patch.x = start.x();
    patch.y = start.y();
    patch.width = 0.06;
    patch.height = 0.06 * first.width() / std::max(1, first.height());
    const QVector<masktrack::Mask> found = masktrack::track(first, patch, picture, count, masktrack::Location, progress);
    QVector<QPointF> out;
    out.reserve(found.size());
    for (const masktrack::Mask &m : found)
        out.append(QPointF(m.x, m.y));
    return out;
}

QVector<QRectF> followFace(const Picture &picture, int count, const Progress &progress, const Finder &finder)
{
    const Finder find = finder ? finder : Finder(facefind::faces);
    QVector<QRectF> found(count);
    QVector<bool> seen(count, false);
    QRectF last;
    for (int i = 0; i < count; ++i) {
        const QVector<QRectF> faces = find(picture(i));
        if (!faces.isEmpty()) {
            QRectF pick = faces.first();
            if (!last.isNull()) {
                // The one nearest where the face was, so a second face
                // walking in doesn't steal the blur.
                double best = 1e9;
                for (const QRectF &f : faces) {
                    const QPointF d = f.center() - last.center();
                    const double distance = std::hypot(d.x(), d.y());
                    if (distance < best) {
                        best = distance;
                        pick = f;
                    }
                }
                // Too far for one frame: a different face, not this one.
                if (best > 0.25 + last.width())
                    pick = QRectF();
            }
            if (!pick.isNull()) {
                last = pick;
                seen[i] = true;
            }
        }
        found[i] = last;
        if (progress && !progress(double(i + 1) / count)) {
            found.resize(i + 1);
            seen.resize(i + 1);
            break;
        }
    }
    int firstSeen = int(std::find(seen.begin(), seen.end(), true) - seen.begin());
    if (firstSeen >= found.size())
        return {};
    // Frames before the face is first found take its first box, and every
    // box is steadied over three frames so the blur doesn't shiver.
    for (int i = 0; i < firstSeen; ++i)
        found[i] = found[firstSeen];
    QVector<QRectF> out(found.size());
    for (int i = 0; i < found.size(); ++i) {
        QPointF c;
        double w = 0, h = 0;
        int n = 0;
        for (int j = std::max(0, i - 1); j <= std::min(int(found.size()) - 1, i + 1); ++j, ++n) {
            c += found[j].center();
            w += found[j].width();
            h += found[j].height();
        }
        c /= n;
        // Cascade boxes stop at the brows and the lip: 30% wider and 50%
        // taller covers the head.
        w = w / n * 1.3;
        h = h / n * 1.5;
        out[i] = QRectF(c.x() - w / 2, c.y() - h / 2, w, h);
    }
    return out;
}

namespace {

// The layer's place at `frame`: the one shown at `atFrame`, moved, turned
// and scaled by how far the clip's own Motion has gone since.
struct Place {
    QPointF center, anchor;
    QSizeF size;
    double rotation = 0;
};

Place placeAt(const TimelineState &state, const Clip &clip, const Layer &shown, double atFrame, double frame)
{
    const double fps = state.fps();
    auto poseAt = [&](double f) {
        return motionblur::pose(clip, clip.sourceAt(f), (f - clip.start) / fps, fps, motionblur::MotionPart | motionblur::TransformPart);
    };
    const motionblur::Pose then = poseAt(atFrame), now = poseAt(frame);
    Place p;
    p.center = shown.center + (now.position - then.position);
    p.anchor = shown.anchor + (now.anchor - then.anchor);
    p.size = QSizeF(shown.size.width() * (std::abs(then.scaleX) > 1e-9 ? now.scaleX / then.scaleX : 1),
                    shown.size.height() * (std::abs(then.scaleY) > 1e-9 ? now.scaleY / then.scaleY : 1));
    p.rotation = shown.rotation + (now.rotation - then.rotation);
    return p;
}

// Picture offsets from the layer's center to sequence pixels: as the
// compositor draws it, turned about center + anchor.
QTransform drawing(const Place &p)
{
    QTransform t;
    t.translate(p.center.x() + p.anchor.x(), p.center.y() + p.anchor.y());
    t.rotate(p.rotation);
    t.translate(-p.anchor.x(), -p.anchor.y());
    return t;
}

}

QPointF toSequence(const TimelineState &state, const Clip &clip, const Layer &shown, double atFrame, double frame, QPointF fraction)
{
    const Place p = placeAt(state, clip, shown, atFrame, frame);
    return drawing(p).map(QPointF((fraction.x() - 0.5) * p.size.width(), (fraction.y() - 0.5) * p.size.height()));
}

QPointF toPicture(const Layer &shown, QPointF point)
{
    Place p;
    p.center = shown.center;
    p.anchor = shown.anchor;
    p.size = shown.size;
    p.rotation = shown.rotation;
    const QPointF local = drawing(p).inverted().map(point);
    return QPointF(local.x() / std::max(1e-9, p.size.width()) + 0.5, local.y() / std::max(1e-9, p.size.height()) + 0.5);
}

bool attach(TimelineState &state, int target, const QVector<double> &frames, const QVector<QPointF> &points)
{
    Clip *clip = state.find(target);
    if (!clip || !clip->video || frames.isEmpty() || frames.size() != points.size() || !state.editable(clip->track))
        return false;
    int index = -1;
    for (int i = 0; i < clip->effects.size() && index < 0; ++i)
        if (clip->effects[i].type == "motion")
            index = i;
    if (index < 0) {
        clip->effects.prepend(effects::make("motion"));
        index = 0;
    }
    const double atStart = clip->sourceAt(std::clamp(frames.first(), double(clip->start), double(clip->end() - 1)));
    const QPointF from(clip->effects[index].param("x", atStart), clip->effects[index].param("y", atStart));
    bool wrote = false;
    for (const QString &key : {QStringLiteral("x"), QStringLiteral("y")}) {
        // The track replaces the Position keys it covers.
        Param &param = clip->effects[index].params[key];
        const double a = clip->sourceAt(frames.first()), b = clip->sourceAt(frames.last());
        param.keys.removeIf([&](const Keyframe &k) { return k.time >= std::min(a, b) - 0.5 && k.time <= std::max(a, b) + 0.5; });
    }
    for (int i = 0; i < frames.size(); ++i) {
        if (frames[i] < clip->start || frames[i] >= clip->end())
            continue;
        const QPointF moved = points[i] - points.first();
        const double time = clip->sourceAt(frames[i]);
        clip->effects[index].params["x"].setKey(time, from.x() + moved.x(), 0);
        clip->effects[index].params["y"].setKey(time, from.y() + moved.y(), 0);
        wrote = true;
    }
    return wrote;
}

int addFaceBlur(TimelineState &state, int id, const QVector<double> &frames, const QVector<QRectF> &boxes, double blurriness)
{
    Clip *clip = state.find(id);
    if (!clip || !clip->video || frames.isEmpty() || frames.size() != boxes.size() || !state.editable(clip->track))
        return -1;
    Effect blur = effects::make("blur");
    blur.params["blurriness"] = Param{blurriness, {}};
    blur.params["maskShape"] = Param{1, {}};
    for (int i = 0; i < frames.size(); ++i) {
        const double time = clip->sourceAt(frames[i]);
        const QRectF &box = boxes[i];
        blur.params["maskX"].setKey(time, box.center().x() * 100, 0);
        blur.params["maskY"].setKey(time, box.center().y() * 100, 0);
        blur.params["maskWidth"].setKey(time, box.width() * 100, 0);
        blur.params["maskHeight"].setKey(time, box.height() * 100, 0);
    }
    clip->effects.append(blur);
    return int(clip->effects.size()) - 1;
}

}
