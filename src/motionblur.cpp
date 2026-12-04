#include "motionblur.h"

#include "behaviors.h"
#include "parenting.h"
#include "timelinestate.h"

#include <QPainter>
#include <QtMath>
#include <algorithm>
#include <array>
#include <cmath>

namespace motionblur {

namespace {

// The software renderer redraws the whole layer for every sample, so it
// keeps to fewer of them than the GPU does.
constexpr int kSoftwareSamples = 12;

QPointF rotated(QPointF p, double degrees)
{
    const double r = qDegreesToRadians(degrees), c = std::cos(r), s = std::sin(r);
    return {p.x() * c - p.y() * s, p.x() * s + p.y() * c};
}

// The layer's four corners in sequence pixels, as both renderers place it:
// about the pivot (center plus anchor), turned, then offset by the anchor.
std::array<QPointF, 4> corners(const Placement &s)
{
    const QPointF pivot = s.center + s.anchor;
    const double w = s.size.width() / 2, h = s.size.height() / 2;
    std::array<QPointF, 4> out;
    const QPointF local[4] = {{-w, -h}, {w, -h}, {w, h}, {-w, h}};
    for (int i = 0; i < 4; ++i)
        out[i] = pivot + rotated(local[i] - s.anchor, s.rotation);
    return out;
}

Layer::Sample sampleFrom(const Pose &base, const Pose &at)
{
    Layer::Sample s;
    s.offset = at.position - base.position;
    s.scaleX = std::abs(base.scaleX) > 1e-9 ? at.scaleX / base.scaleX : 1;
    s.scaleY = std::abs(base.scaleY) > 1e-9 ? at.scaleY / base.scaleY : 1;
    s.rotation = at.rotation - base.rotation;
    s.anchorOffset = at.anchor - base.anchor;
    return s;
}

}

Placement place(const Layer &layer, const Layer::Sample &sample)
{
    return {layer.center + sample.offset, QSizeF(layer.size.width() * sample.scaleX, layer.size.height() * sample.scaleY),
            layer.rotation + sample.rotation, layer.anchor + sample.anchorOffset};
}

bool switchedOn(const Clip &clip) { return clip.item.value(switchKey()).toBool(); }

QVector<double> offsets(double angle, double phase, int count)
{
    QVector<double> out;
    if (count <= 0 || angle <= 0)
        return out;
    out.reserve(count);
    for (int i = 0; i < count; ++i)
        out.append((phase + angle * (i + 0.5) / count) / 360.0);
    return out;
}

Pose pose(const Clip &clip, double time, double seconds, double fps, int parts)
{
    Pose p;
    if (parts & MotionPart) {
        if (const Effect *motion = clip.effect("motion"); motion && motion->enabled) {
            const double scale = motion->param("scale", time) / 100;
            p.position = QPointF(motion->param("x", time), motion->param("y", time));
            p.scaleY = scale;
            p.scaleX = motion->param("uniform", time) >= 0.5 ? scale : motion->param("scaleWidth", time) / 100;
            p.rotation = motion->param("rotation", time);
            p.anchor = QPointF(motion->param("anchorX", time), motion->param("anchorY", time));
        }
    }
    if (parts & TransformPart)
        for (const Effect &effect : clip.effects)
            if (effect.enabled && effect.type == "transform") {
                p.position += QPointF(effect.param("x", time), effect.param("y", time));
                const double scale = effect.param("scale", time) / 100;
                p.scaleX *= scale;
                p.scaleY *= scale;
                p.rotation += effect.param("rotation", time);
            }
    if (parts & BehaviorPart) {
        const behaviors::Change change = behaviors::combined(clip, seconds, clip.duration / std::max(1e-6, fps));
        p.position += change.offset;
        p.scaleX *= change.scale;
        p.scaleY *= change.scale;
        p.rotation += change.rotation;
    }
    return p;
}

int adaptiveCount(double travel, int minimum, int limit)
{
    if (!(travel >= 0.5))
        return 0;
    limit = std::max(2, limit);
    minimum = std::clamp(minimum, 2, limit);
    return std::clamp(int(std::ceil(travel)), minimum, limit);
}

void apply(const TimelineState &state, const Clip &clip, double frame, double time, double scale, int cap, Layer *layer)
{
    if (!layer || layer->kind == Layer::Transition || (clip.holdAt >= 0 && clip.holdFilters))
        return;
    const SequenceSettings &settings = state.settings;
    // The switch blurs everything that moves the layer at the sequence's
    // shutter; without it a Transform effect can still blur its own move,
    // at the sequence's shutter or its own angle.
    int parts = 0;
    double angle = settings.shutterAngle, phase = settings.shutterPhase;
    if (switchedOn(clip)) {
        parts = MotionPart | TransformPart | BehaviorPart;
    } else {
        for (const Effect &effect : clip.effects)
            if (effect.enabled && effect.type == "transform") {
                const bool comp = effect.param("compShutter", time) >= 0.5;
                const double own = effect.param("shutterAngle", time);
                if (comp || own > 0) {
                    parts = TransformPart;
                    if (!comp) {
                        angle = own;
                        phase = -own / 2;
                    }
                }
            }
    }
    if (!parts || angle <= 0)
        return;
    const double fps = state.fps();
    const double seconds = (frame - clip.start) / fps;
    const double shown = clip.sourceAt(frame);
    auto poseAt = [&](double offset) {
        const double t = time + (clip.sourceAt(frame + offset) - shown);
        return pose(clip, t, seconds + offset / fps, fps, parts);
    };
    const Pose base = poseAt(0);
    // A parent's move blurs the child too (parenting.cpp): the parent's
    // change since the frame, applied on top of the layer's own.
    const bool parented = parts & MotionPart && clip.item.value(parenting::parentKey()).toInt() > 0;
    const parenting::Delta parentNow = parented ? parenting::delta(state, clip, frame) : parenting::Delta();
    bool invertible = false;
    const QTransform parentBack = parentNow.map.inverted(&invertible);
    auto sampleAt = [&](double offset) {
        Layer::Sample s = sampleFrom(base, poseAt(offset));
        if (!parentNow.active || !invertible)
            return s;
        const parenting::Delta then = parenting::delta(state, clip, frame + offset);
        const QPointF pivot = layer->center + layer->anchor + s.offset;
        s.offset += (parentBack * then.map).map(pivot) - pivot;
        s.rotation += then.rotation - parentNow.rotation;
        s.scaleX *= std::abs(parentNow.scaleX) > 1e-9 ? then.scaleX / parentNow.scaleX : 1;
        s.scaleY *= std::abs(parentNow.scaleY) > 1e-9 ? then.scaleY / parentNow.scaleY : 1;
        return s;
    };

    // How far the layer's corners travel while the shutter is open, in
    // output pixels, measured over a few probes along the way.
    const QVector<double> probes = offsets(angle, phase, 8);
    double travel = 0;
    std::array<QPointF, 4> previous{};
    for (int i = 0; i < probes.size(); ++i) {
        const std::array<QPointF, 4> now = corners(place(*layer, sampleAt(probes[i])));
        if (i > 0) {
            double most = 0;
            for (int c = 0; c < 4; ++c)
                most = std::max(most, std::hypot(now[c].x() - previous[c].x(), now[c].y() - previous[c].y()));
            travel += most;
        }
        previous = now;
    }
    // The probes cover the middle of the shutter; stretch to its full span.
    travel *= scale * double(probes.size()) / std::max(1, int(probes.size()) - 1);
    int count = adaptiveCount(travel, settings.blurSamples, settings.blurSampleLimit);
    if (cap > 0)
        count = std::min(count, std::max(2, cap));
    if (count < 2)
        return;
    layer->motionSamples.clear();
    layer->motionSamples.reserve(count);
    for (const double offset : offsets(angle, phase, count))
        layer->motionSamples.append(sampleAt(offset));
}

Layer flattened(const Layer &layer, const FrameLayers &frame, QSize size)
{
    Layer flat;
    flat.kind = Layer::Image;
    flat.size = QSizeF(frame.width, frame.height);
    flat.center = QPointF(frame.width / 2.0, frame.height / 2.0);
    flat.opacity = layer.opacity;
    flat.blend = layer.blend;
    flat.matte = layer.matte;
    flat.matteLuma = layer.matteLuma;
    flat.matteInvert = layer.matteInvert;
    if (size.isEmpty() || layer.motionSamples.isEmpty())
        return flat;
    QVector<Layer::Sample> samples = layer.motionSamples;
    if (samples.size() > kSoftwareSamples) {
        QVector<Layer::Sample> fewer;
        for (int i = 0; i < kSoftwareSamples; ++i)
            fewer.append(samples[(i * 2 + 1) * samples.size() / (2 * kSoftwareSamples)]);
        samples = fewer;
    }
    const int w = size.width(), h = size.height();
    QVector<float> sum(qsizetype(w) * h * 4, 0.0f);
    for (const Layer::Sample &s : samples) {
        FrameLayers one;
        one.width = frame.width;
        one.height = frame.height;
        one.transparent = true;
        Layer alone = layer;
        alone.motionSamples.clear();
        alone.matte.reset();
        alone.opacity = 1;
        alone.blend = 0;
        const Placement at = place(layer, s);
        alone.center = at.center;
        alone.size = at.size;
        alone.rotation = at.rotation;
        alone.anchor = at.anchor;
        one.layers.append(alone);
        const QImage image = Compositor::flatten(one, size).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < h; ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            float *out = sum.data() + qsizetype(y) * w * 4;
            for (int x = 0; x < w; ++x) {
                out[x * 4] += qRed(line[x]);
                out[x * 4 + 1] += qGreen(line[x]);
                out[x * 4 + 2] += qBlue(line[x]);
                out[x * 4 + 3] += qAlpha(line[x]);
            }
        }
    }
    QImage average(size, QImage::Format_ARGB32_Premultiplied);
    const float n = float(samples.size());
    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(average.scanLine(y));
        const float *in = sum.constData() + qsizetype(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            auto c = [&](int k) { return std::clamp(int(std::lround(in[x * 4 + k] / n)), 0, 255); };
            const int a = c(3);
            line[x] = qRgba(std::min(c(0), a), std::min(c(1), a), std::min(c(2), a), a);
        }
    }
    flat.image = average;
    return flat;
}

}
