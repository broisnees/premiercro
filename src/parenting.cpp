#include "parenting.h"

#include "compositor.h"
#include "motionblur.h"
#include "timelinestate.h"

#include <QVariantMap>
#include <algorithm>
#include <cmath>

namespace parenting {

namespace {

constexpr int kMaxDepth = 16;

QTransform frameTransform(const Pose &p)
{
    QTransform t;
    t.translate(p.pivot.x(), p.pivot.y());
    t.rotate(p.rotation);
    t.scale(p.scaleX, p.scaleY);
    return t;
}

}

Pose poseOf(const TimelineState &state, const Clip &clip, double frame, int depth)
{
    // A parent outside its own span holds its first or last pose.
    const double at = std::clamp(frame, double(clip.start), double(std::max(clip.start, clip.end() - 1)));
    const double fps = state.fps();
    const motionblur::Pose own = motionblur::pose(clip, clip.sourceAt(at), (at - clip.start) / fps, fps,
                                                  motionblur::MotionPart | motionblur::TransformPart | motionblur::BehaviorPart);
    Pose p;
    p.pivot = QPointF(state.width / 2.0, state.height / 2.0) + own.position + own.anchor;
    p.rotation = own.rotation;
    p.scaleX = own.scaleX;
    p.scaleY = own.scaleY;
    const Delta up = delta(state, clip, frame, depth + 1);
    if (up.active) {
        p.pivot = up.map.map(p.pivot);
        p.rotation += up.rotation;
        p.scaleX *= up.scaleX;
        p.scaleY *= up.scaleY;
    }
    return p;
}

Delta delta(const TimelineState &state, const Clip &clip, double frame, int depth)
{
    Delta d;
    const int parentId = clip.item.value(parentKey()).toInt();
    if (parentId <= 0 || parentId == clip.id || depth > kMaxDepth)
        return d;
    const Clip *parent = state.find(parentId);
    if (!parent)
        return d;
    const QVariantMap rest = clip.item.value(restKey()).toMap();
    Pose then;
    then.pivot = QPointF(rest.value("x").toDouble(), rest.value("y").toDouble());
    then.rotation = rest.value("rotation").toDouble();
    then.scaleX = rest.value("scaleX", 1.0).toDouble();
    then.scaleY = rest.value("scaleY", 1.0).toDouble();
    if (std::abs(then.scaleX) < 1e-9 || std::abs(then.scaleY) < 1e-9)
        return d;
    const Pose now = poseOf(state, *parent, frame, depth);
    bool invertible = false;
    const QTransform back = frameTransform(then).inverted(&invertible);
    if (!invertible)
        return d;
    d.active = true;
    d.map = back * frameTransform(now);
    d.rotation = now.rotation - then.rotation;
    d.scaleX = now.scaleX / then.scaleX;
    d.scaleY = now.scaleY / then.scaleY;
    return d;
}

void apply(const Delta &delta, Layer *layer)
{
    if (!delta.active || !layer)
        return;
    const QPointF pivot = delta.map.map(layer->center + layer->anchor);
    layer->center = pivot - layer->anchor;
    layer->rotation += delta.rotation;
    layer->size = QSizeF(layer->size.width() * delta.scaleX, layer->size.height() * delta.scaleY);
}

bool wouldCycle(const TimelineState &state, int child, int parent)
{
    for (int id = parent, steps = 0; id > 0 && steps <= kMaxDepth; ++steps) {
        if (id == child)
            return true;
        const Clip *clip = state.find(id);
        id = clip ? clip->item.value(parentKey()).toInt() : 0;
    }
    return false;
}

bool link(TimelineState &state, int child, int parent, double frame)
{
    Clip *clip = state.find(child);
    if (!clip || !clip->video)
        return false;
    if (parent <= 0) {
        const bool had = clip->item.contains(parentKey());
        clip->item.remove(parentKey());
        clip->item.remove(restKey());
        return had;
    }
    const Clip *target = state.find(parent);
    if (!target || !target->video || wouldCycle(state, child, parent))
        return false;
    const Pose rest = poseOf(state, *target, frame);
    clip->item.insert(parentKey(), parent);
    clip->item.insert(restKey(), QVariantMap{{"x", rest.pivot.x()}, {"y", rest.pivot.y()}, {"rotation", rest.rotation},
                                             {"scaleX", rest.scaleX}, {"scaleY", rest.scaleY}});
    return true;
}

}
