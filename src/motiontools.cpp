#include "motiontools.h"

#include "apppaths.h"
#include "behaviors.h"
#include "compositor.h"
#include "curves.h"
#include "expressions.h"
#include "mediainfo.h"
#include "motionblur.h"
#include "motiontrack.h"
#include "parenting.h"
#include "timeline.h"
#include "videodecoder.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPointer>
#include <QSet>
#include <QThread>
#include <QtMath>
#include <cmath>
#include <functional>

namespace {

// My own curves, kept next to the other settings as JSON:
// [{name, x1, y1, x2, y2}].
QString curvesFile()
{
    const QString dir = apppaths::writable(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + "/curves.json";
}

QJsonArray loadCurves()
{
    QFile file(curvesFile());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).array();
}

void saveCurves(const QJsonArray &list)
{
    QFile file(curvesFile());
    if (file.open(QIODevice::WriteOnly))
        file.write(QJsonDocument(list).toJson());
}

bool customCurve(const QString &preset, curves::Bezier *out)
{
    if (!preset.startsWith("custom:"))
        return false;
    const QJsonArray list = loadCurves();
    const int i = preset.mid(7).toInt();
    if (i < 0 || i >= list.size())
        return false;
    const QJsonObject o = list[i].toObject();
    *out = {o.value("x1").toDouble(), o.value("y1").toDouble(), o.value("x2").toDouble(), o.value("y2").toDouble()};
    return true;
}

// The key nearest `time` (source frames), within half a frame.
int keyAt(const Param &param, double time)
{
    for (int i = 0; i < param.keys.size(); ++i)
        if (std::abs(param.keys[i].time - time) < 0.5)
            return i;
    return -1;
}

}

MotionTools::MotionTools(Timeline *timeline, QObject *parent)
    : QObject(parent), m_timeline(timeline)
{
}

// ---- Motion blur and behaviors -------------------------------------------------

bool MotionTools::motionBlur(int id) const
{
    const Clip *clip = m_timeline->state().find(id);
    return clip && motionblur::switchedOn(*clip);
}

bool MotionTools::setMotionBlur(const QVariantList &ids, bool on)
{
    return m_timeline->editWith(on ? tr("Motion Blur On") : tr("Motion Blur Off"), [&](TimelineState &state) {
        for (const QVariant &value : ids)
            if (Clip *clip = state.find(value.toInt()); clip && clip->video) {
                if (on)
                    clip->item.insert(motionblur::switchKey(), true);
                else
                    clip->item.remove(motionblur::switchKey());
            }
    });
}

QVariantMap MotionTools::behaviorBlock(int id, int index) const
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !behaviors::handles(clip->effects[index].type))
        return {};
    const double fps = state.fps(), seconds = clip->duration / fps;
    const behaviors::Block block = behaviors::block(clip->effects[index], seconds);
    return {{"start", block.start * fps}, {"length", block.length * fps},
            {"fromOut", clip->effects[index].param("edge", 0) >= 0.5}};
}

bool MotionTools::setBehaviorBlock(int id, int index, double from, double to, const QString &mergeKey)
{
    const double fps = m_timeline->fps();
    return m_timeline->editWith(tr("Trim Behavior"), [&](TimelineState &state) {
        Clip *clip = state.find(id);
        if (!clip || index < 0 || index >= clip->effects.size() || !behaviors::handles(clip->effects[index].type))
            return;
        behaviors::setBlock(clip->effects[index], from / fps, to / fps, clip->duration / fps);
    }, mergeKey);
}

// ---- Property modifiers --------------------------------------------------------

QVariantMap MotionTools::modifiers(int id, int index, const QString &key, double frame) const
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size())
        return {};
    const Effect &effect = clip->effects[index];
    const QStringList wiggle = effect.strings.value(expressions::wiggleKey(key)).toString().split(';');
    return {{"loop", effect.strings.value(expressions::loopKey(key)).toString()},
            {"wiggleFrequency", wiggle.value(0).toDouble()},
            {"wiggleAmount", wiggle.value(1).toDouble()},
            {"expression", effect.strings.value(expressions::expressionKey(key)).toString()},
            {"error", expressions::check(state, *clip, effect, key, clip->sourceAt(frame))}};
}

bool MotionTools::modified(int id, int index, const QString &key) const
{
    const Clip *clip = m_timeline->state().find(id);
    if (!clip || index < 0 || index >= clip->effects.size())
        return false;
    const QVariantMap &s = clip->effects[index].strings;
    return s.contains(expressions::loopKey(key)) || s.contains(expressions::wiggleKey(key))
           || s.contains(expressions::expressionKey(key));
}

bool MotionTools::setModifier(int id, int index, const QString &stringKey, const QString &value, const QString &label)
{
    const double fps = m_timeline->fps();
    return m_timeline->editWith(label, [&](TimelineState &state) {
        Clip *clip = state.find(id);
        if (!clip || index < 0 || index >= clip->effects.size() || !state.editable(clip->track))
            return;
        Effect &effect = clip->effects[index];
        if (value.isEmpty())
            effect.strings.remove(stringKey);
        else
            effect.strings.insert(stringKey, value);
        // Seconds in wiggle and expressions follow the sequence's rate.
        bool any = false;
        for (auto it = effect.strings.begin(); it != effect.strings.end(); ++it)
            any |= it.key().startsWith('@') && it.key() != expressions::fpsKey();
        if (any)
            effect.strings.insert(expressions::fpsKey(), fps);
        else
            effect.strings.remove(expressions::fpsKey());
    });
}

bool MotionTools::setLoop(int id, int index, const QString &key, const QString &mode)
{
    const QString value = expressions::loopMode(mode) ? mode : QString();
    return setModifier(id, index, expressions::loopKey(key), value, value.isEmpty() ? tr("Stop Loop") : tr("Loop Keyframes"));
}

bool MotionTools::setWiggle(int id, int index, const QString &key, double frequency, double amount)
{
    const bool on = frequency > 0 && amount != 0 && std::isfinite(frequency) && std::isfinite(amount);
    return setModifier(id, index, expressions::wiggleKey(key),
                       on ? QString::number(frequency) + ';' + QString::number(amount) : QString(), tr("Wiggle"));
}

bool MotionTools::setExpression(int id, int index, const QString &key, const QString &expression)
{
    return setModifier(id, index, expressions::expressionKey(key), expression.trimmed().isEmpty() ? QString() : expression,
                       tr("Edit Expression"));
}

QVariantList MotionTools::linkTargets(int id) const
{
    QVariantList out;
    const TimelineState &state = m_timeline->state();
    auto quoted = [](const QString &s) { return QString("\"%1\"").arg(QString(s).replace('\\', "\\\\").replace('"', "\\\"")); };
    QVector<const Clip *> clips;
    if (const Clip *self = state.find(id))
        clips.append(self);
    QSet<QString> names;
    for (const Clip &clip : state.clips)
        if (clip.video && clip.id != id && !clip.name.isEmpty() && !names.contains(clip.name)) {
            names.insert(clip.name);
            clips.append(&clip);
        }
    for (const Clip *clip : clips) {
        const bool self = clip->id == id;
        for (const Effect &effect : clip->effects) {
            const EffectDef *def = effects::find(effect.type);
            if (!def || effects::isLayer(effect.type))
                continue;
            for (const ParamDef &p : def->params) {
                if (!p.choices.isEmpty())
                    continue;
                const QString path = QString("effect(%1)(%2)").arg(quoted(def->name), quoted(p.label));
                out.append(QVariantMap{
                    {"label", (self ? tr("This Clip") : clip->name) + " > " + def->name + " > " + p.label},
                    {"expression", self ? path : QString("thisComp.layer(%1).%2").arg(quoted(clip->name), path)}});
            }
        }
    }
    return out;
}

// ---- Curve library and keyframe assistants ----------------------------------------

QVariantList MotionTools::curvePresets() const
{
    QVariantList out;
    for (const QString &id : curves::presets())
        out.append(QVariantMap{{"id", id}, {"name", curves::presetName(id)}});
    const QJsonArray mine = loadCurves();
    for (int i = 0; i < mine.size(); ++i)
        out.append(QVariantMap{{"id", "custom:" + QString::number(i)}, {"name", mine[i].toObject().value("name").toString()}, {"custom", true}});
    return out;
}

bool MotionTools::applyCurve(const QVariantList &keys, const QString &preset)
{
    curves::Bezier custom;
    const bool isCustom = customCurve(preset, &custom);
    if (!isCustom && !curves::presets().contains(preset))
        return false;
    return m_timeline->editWith(tr("Apply Curve"), [&](TimelineState &state) {
        for (const QVariant &entry : keys) {
            const QVariantMap k = entry.toMap();
            Clip *clip = state.find(k.value("clipId").toInt());
            const int index = k.value("index").toInt();
            if (!clip || index < 0 || index >= clip->effects.size() || !state.editable(clip->track))
                continue;
            Param &param = clip->effects[index].params[k.value("key").toString()];
            const int at = keyAt(param, clip->sourceAt(k.value("frame").toDouble()));
            if (isCustom)
                curves::apply(param, at, custom);
            else
                curves::apply(param, at, preset);
        }
    });
}

bool MotionTools::saveCurve(int id, int index, const QString &key, double frame, const QString &name)
{
    const Clip *clip = m_timeline->state().find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || name.trimmed().isEmpty())
        return false;
    const Param param = clip->effects[index].params.value(key);
    curves::Bezier curve;
    if (!curves::read(param, keyAt(param, clip->sourceAt(frame)), &curve))
        return false;
    QJsonArray list = loadCurves();
    list.append(QJsonObject{{"name", name.trimmed()}, {"x1", curve.x1}, {"y1", curve.y1}, {"x2", curve.x2}, {"y2", curve.y2}});
    saveCurves(list);
    ++m_curvesRevision;
    emit curvesChanged();
    return true;
}

bool MotionTools::removeCurve(const QString &preset)
{
    if (!preset.startsWith("custom:"))
        return false;
    QJsonArray list = loadCurves();
    const int i = preset.mid(7).toInt();
    if (i < 0 || i >= list.size())
        return false;
    list.removeAt(i);
    saveCurves(list);
    ++m_curvesRevision;
    emit curvesChanged();
    return true;
}

bool MotionTools::reverseKeys(const QVariantList &keys)
{
    // Grouped by property, so each one's picked keys reverse among themselves.
    QMap<QString, QPair<double, double>> spans;
    QMap<QString, QVariantMap> first;
    for (const QVariant &entry : keys) {
        const QVariantMap k = entry.toMap();
        const QString property = QString("%1/%2/%3").arg(k.value("clipId").toInt()).arg(k.value("index").toInt()).arg(k.value("key").toString());
        const double frame = k.value("frame").toDouble();
        auto it = spans.find(property);
        if (it == spans.end()) {
            spans.insert(property, {frame, frame});
            first.insert(property, k);
        } else {
            it->first = std::min(it->first, frame);
            it->second = std::max(it->second, frame);
        }
    }
    return m_timeline->editWith(tr("Time-Reverse Keyframes"), [&](TimelineState &state) {
        for (auto it = spans.begin(); it != spans.end(); ++it) {
            const QVariantMap k = first.value(it.key());
            Clip *clip = state.find(k.value("clipId").toInt());
            const int index = k.value("index").toInt();
            if (!clip || index < 0 || index >= clip->effects.size() || !state.editable(clip->track))
                continue;
            Param &param = clip->effects[index].params[k.value("key").toString()];
            curves::reverse(param, clip->sourceAt(it->first), clip->sourceAt(it->second));
        }
    });
}

bool MotionTools::holdKeys(const QVariantList &keys)
{
    return m_timeline->editWith(tr("Convert to Hold"), [&](TimelineState &state) {
        for (const QVariant &entry : keys) {
            const QVariantMap k = entry.toMap();
            Clip *clip = state.find(k.value("clipId").toInt());
            const int index = k.value("index").toInt();
            if (!clip || index < 0 || index >= clip->effects.size() || !state.editable(clip->track))
                continue;
            clip->effects[index].params[k.value("key").toString()].setInterpolation(clip->sourceAt(k.value("frame").toDouble()), 1);
        }
    });
}

bool MotionTools::staggerKeys(const QVariantList &ids, double frames)
{
    // In the order the clips start, as After Effects sequences layers.
    QVector<int> order;
    for (const QVariant &v : ids)
        if (const Clip *clip = m_timeline->state().find(v.toInt()); clip && clip->video)
            order.append(clip->id);
    std::sort(order.begin(), order.end(), [this](int a, int b) {
        const Clip *x = m_timeline->state().find(a), *y = m_timeline->state().find(b);
        return x->start != y->start ? x->start < y->start : x->track < y->track;
    });
    if (order.size() < 2)
        return false;
    return m_timeline->editWith(tr("Stagger Keyframes"), [&](TimelineState &state) {
        for (int n = 1; n < order.size(); ++n) {
            Clip *clip = state.find(order[n]);
            if (!clip || !state.editable(clip->track))
                continue;
            // Key time is source time: a shift of n * frames of sequence
            // time at the clip's speed.
            const double shift = n * frames * std::abs(clip->speed);
            for (Effect &effect : clip->effects)
                for (Param &param : effect.params)
                    for (Keyframe &key : param.keys)
                        key.time += clip->reverse ? -shift : shift;
        }
    });
}

QVariantList MotionTools::relativeKeys(int id, const QVariantList &keys, double frame) const
{
    const Clip *clip = m_timeline->state().find(id);
    if (!clip)
        return keys;
    // Each property's first copied key lands on the value the clip has now;
    // the rest keep their distance from it.
    QMap<QString, double> start, shift;
    for (const QVariant &entry : keys) {
        const QVariantMap k = entry.toMap();
        const QString property = k.value("type").toString() + '/' + k.value("key").toString();
        const double offset = k.value("offset").toDouble();
        if (!start.contains(property) || offset < start.value(property)) {
            start.insert(property, offset);
            const Effect *effect = clip->effect(k.value("type").toString());
            const double now = effect ? effect->param(k.value("key").toString(), clip->sourceAt(frame + offset)) : k.value("value").toDouble();
            shift.insert(property, now - k.value("value").toDouble());
        }
    }
    QVariantList out;
    for (const QVariant &entry : keys) {
        QVariantMap k = entry.toMap();
        const QString property = k.value("type").toString() + '/' + k.value("key").toString();
        k.insert("value", k.value("value").toDouble() + shift.value(property));
        out.append(k);
    }
    return out;
}

// ---- Parenting, null objects, anchor point and motion sketch ---------------------

void MotionTools::setMonitorMode(const QString &mode)
{
    const QString next = mode == "sketch" || mode == "anchor" || mode == "track" ? mode : QString();
    if (next == m_monitorMode)
        return;
    m_monitorMode = next;
    emit monitorModeChanged();
}

int MotionTools::parentOf(int id) const
{
    const Clip *clip = m_timeline->state().find(id);
    return clip ? clip->item.value(parenting::parentKey()).toInt() : 0;
}

QVariantList MotionTools::parentChoices(int id) const
{
    const TimelineState &state = m_timeline->state();
    QVariantList out;
    for (const Clip &clip : state.clips)
        if (clip.video && clip.id != id && !parenting::wouldCycle(state, id, clip.id))
            out.append(QVariantMap{{"id", clip.id},
                                   {"name", QString("%1 (%2)").arg(clip.name.isEmpty() ? clip.kind : clip.name, state.trackName(clip.track))}});
    return out;
}

bool MotionTools::setParent(const QVariantList &ids, int parent, double frame)
{
    bool refused = false;
    const bool done = m_timeline->editWith(parent > 0 ? tr("Parent") : tr("Unparent"), [&](TimelineState &state) {
        for (const QVariant &v : ids) {
            const int id = v.toInt();
            if (id == parent)
                continue;
            if (parent > 0 && parenting::wouldCycle(state, id, parent))
                refused = true;
            else
                parenting::link(state, id, parent, frame);
        }
    });
    return done && !refused;
}

int MotionTools::addNull(double frame)
{
    const TimelineState &now = m_timeline->state();
    const qint64 at = qint64(std::max(0.0, frame));
    const qint64 frames = std::max<qint64>(qint64(std::round(now.fps() * 5)), now.duration() - at);
    int count = 1;
    for (const Clip &clip : now.clips)
        if (clip.kind == "transparent" && clip.name.startsWith(tr("Null")))
            ++count;
    int id = 0;
    m_timeline->editWith(tr("New Null Object"), [&](TimelineState &state) {
        // The null goes on the first video track, from the target up, that
        // is empty over its span, or on a new one: it must never overwrite
        // footage the way a plain insert at the playhead would.
        auto free = [&](int track) {
            if (track < 0 || track >= state.tracks.size() || !state.tracks[track].video || !state.editable(track))
                return false;
            for (const Clip &clip : state.clips)
                if (clip.track == track && clip.start < at + frames && clip.end() > at)
                    return false;
            return true;
        };
        int track = -1;
        for (int t = std::max(0, m_timeline->videoTarget()); t < state.tracks.size() && track < 0; ++t)
            if (free(t))
                track = t;
        if (track < 0) {
            if (!state.addTrack(true))
                return;
            track = int(state.tracks.size()) - 1;
        }
        for (int placed : state.placeSynthetic("transparent", at, track, -1, frames))
            if (Clip *clip = state.find(placed); clip && clip->video) {
                clip->name = tr("Null %1").arg(count);
                id = clip->id;
            }
    });
    return id;
}

QVariantMap MotionTools::pivot(int id, double frame) const
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (!clip || !clip->video)
        return {};
    const parenting::Pose pose = parenting::poseOf(state, *clip, frame);
    return {{"x", pose.pivot.x()}, {"y", pose.pivot.y()}, {"rotation", pose.rotation}};
}

bool MotionTools::moveAnchorTo(int id, double frame, double x, double y)
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    const Effect *motion = clip ? clip->effect("motion") : nullptr;
    if (!motion)
        return false;
    int index = -1;
    for (int i = 0; i < clip->effects.size(); ++i)
        if (clip->effects[i].type == "motion")
            index = i;
    const double time = clip->sourceAt(frame);
    // The picture sits at center + anchor - R(anchor), R the rotation; the
    // new anchor a' under the pointer q keeps it there when
    // a' = R^-1 (q - that) and the center becomes q - a'.
    const QPointF center(state.width / 2.0 + motion->param("x", time), state.height / 2.0 + motion->param("y", time));
    const QPointF anchor(motion->param("anchorX", time), motion->param("anchorY", time));
    const double r = qDegreesToRadians(motion->param("rotation", time)), c = std::cos(r), s = std::sin(r);
    const QPointF turned(anchor.x() * c - anchor.y() * s, anchor.x() * s + anchor.y() * c);
    const QPointF shown = center + anchor - turned;
    const QPointF d = QPointF(x, y) - shown;
    const QPointF next(d.x() * c + d.y() * s, -d.x() * s + d.y() * c);
    const QPointF nextCenter = QPointF(x, y) - next;
    return m_timeline->editWith(tr("Move Anchor Point"), [&](TimelineState &st) {
        st.setParam(id, index, "anchorX", next.x(), time);
        st.setParam(id, index, "anchorY", next.y(), time);
        st.setParam(id, index, "x", nextCenter.x() - st.width / 2.0, time);
        st.setParam(id, index, "y", nextCenter.y() - st.height / 2.0, time);
    });
}

bool MotionTools::writeSketch(int id, const QVariantList &path, double smoothing)
{
    const Clip *clip = m_timeline->state().find(id);
    if (!clip || path.isEmpty())
        return false;
    // One point a frame (the last the pointer reached in it), in order.
    QMap<qint64, QPointF> byFrame;
    for (const QVariant &v : path) {
        const QVariantMap p = v.toMap();
        const qint64 f = qint64(std::llround(p.value("frame").toDouble()));
        if (f >= clip->start && f < clip->end())
            byFrame.insert(f, QPointF(p.value("x").toDouble(), p.value("y").toDouble()));
    }
    if (byFrame.size() < 2)
        return false;
    const QVector<qint64> frames = byFrame.keys().toVector();
    const QVector<QPointF> points = byFrame.values().toVector();
    // Keeps the points the path can't do without (Ramer-Douglas-Peucker
    // over time): every dropped one lies within `smoothing` pixels of the
    // straight line between the keys around it.
    QVector<bool> keep(points.size(), false);
    keep.first() = keep.last() = true;
    const double tolerance = std::max(0.0, smoothing);
    std::function<void(int, int)> split = [&](int a, int b) {
        double worst = -1;
        int at = -1;
        for (int i = a + 1; i < b; ++i) {
            const double u = double(frames[i] - frames[a]) / double(frames[b] - frames[a]);
            const QPointF on = points[a] + (points[b] - points[a]) * u;
            const double off = std::hypot(points[i].x() - on.x(), points[i].y() - on.y());
            if (off > worst) {
                worst = off;
                at = i;
            }
        }
        if (at >= 0 && worst > tolerance) {
            keep[at] = true;
            split(a, at);
            split(at, b);
        }
    };
    split(0, int(points.size()) - 1);
    return m_timeline->editWith(tr("Motion Sketch"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        Effect *motion = c ? c->effect("motion") : nullptr;
        if (!motion || !state.editable(c->track))
            return;
        const double from = c->sourceAt(frames.first()), to = c->sourceAt(frames.last());
        for (const QString &key : {QStringLiteral("x"), QStringLiteral("y")}) {
            Param &param = motion->params[key];
            // The sketch replaces the keys it covers.
            param.keys.removeIf([&](const Keyframe &k) { return k.time >= std::min(from, to) - 0.5 && k.time <= std::max(from, to) + 0.5; });
            for (int i = 0; i < points.size(); ++i)
                if (keep[i]) {
                    // The pointer drags the anchor point, which sits at
                    // the frame's center plus Position plus Anchor.
                    const double t = c->sourceAt(frames[i]);
                    const double v = key == "x" ? points[i].x() - state.width / 2.0 - motion->param("anchorX", t)
                                                : points[i].y() - state.height / 2.0 - motion->param("anchorY", t);
                    param.setKey(t, v, 5);
                }
        }
    });
}

bool MotionTools::runTrack(int id, double frame, int step,
                           std::function<QVariant(const QImage &, const Pictures &, int, const Progress &)> work,
                           std::function<void(const QVector<double> &, const QVariant &)> done)
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (m_tracking || !clip || !clip->video || clip->kind != "media" || clip->path.isEmpty())
        return false;
    // From the frame to the clip's end, at most a minute at 30 fps.
    QVector<double> frames, times;
    for (qint64 f = std::clamp(qint64(std::floor(frame)), clip->start, clip->end() - 1); f < clip->end() && frames.size() < 1800; f += step) {
        frames.append(double(f));
        times.append(clip->sourceAt(double(f)));
    }
    if (frames.size() < 2)
        return false;
    const QString path = clip->path;
    const double usPerFrame = 1e6 * state.fpsDen / state.fpsNum * MediaInfo::interpretation(path);
    m_tracking = true;
    m_trackProgress = 0;
    m_trackCancel = std::make_shared<std::atomic<bool>>(false);
    emit trackingChanged();
    QPointer<MotionTools> self(this);
    const auto cancel = m_trackCancel;
    QThread *worker = QThread::create([self, cancel, path, usPerFrame, times, frames, work, done] {
        VideoDecoder decoder(path, false);
        const QSize size(480, 480);
        QVariant result;
        const QImage first = decoder.isOpen() ? decoder.frameAt(qint64(times[0] * usPerFrame), size) : QImage();
        if (!first.isNull()) {
            const Pictures next = [&](int i) { return decoder.frameAt(qint64(times[i + 1] * usPerFrame), size); };
            const Progress progress = [self, cancel](double value) {
                QMetaObject::invokeMethod(self, [self, value] {
                    if (self) {
                        self->m_trackProgress = value;
                        emit self->trackingChanged();
                    }
                }, Qt::QueuedConnection);
                return !cancel->load();
            };
            result = work(first, next, int(times.size()) - 1, progress);
        }
        QMetaObject::invokeMethod(self, [self, frames, result, done] {
            if (!self)
                return;
            self->m_tracking = false;
            emit self->trackingChanged();
            done(frames, result);
        }, Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
    return true;
}

bool MotionTools::trackPoint(int source, double frame, double x, double y, int target)
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(source);
    if (!clip || !state.find(target) || source == target)
        return false;
    // Where the point sits in the clip's own picture: through the layer
    // the clip alone makes at that frame.
    TimelineState alone = state;
    alone.clips.removeIf([source](const Clip &c) { return c.id != source; });
    Compositor compositor(RenderOptions{false});
    const FrameLayers layers = compositor.layers(alone, qint64(std::floor(frame)), 1.0);
    if (layers.layers.isEmpty())
        return false;
    Layer shown = layers.layers.first();
    shown.frame.reset();
    shown.image = QImage();
    shown.nested.reset();
    const QPointF start = motiontrack::toPicture(shown, QPointF(x, y));
    if (start.x() < 0 || start.x() > 1 || start.y() < 0 || start.y() > 1)
        return false;
    const double at = std::floor(frame);
    return runTrack(source, frame, 1,
        [start](const QImage &first, const Pictures &next, int count, const Progress &progress) {
            QVariantList out{start};
            for (const QPointF &p : motiontrack::trackPoint(first, start, next, count, progress))
                out.append(p);
            return QVariant(out);
        },
        [this, source, target, shown, at](const QVector<double> &frames, const QVariant &result) {
            const QVariantList found = result.toList();
            const Clip *clip = m_timeline->state().find(source);
            if (found.size() < 2 || !clip) {
                emit tracked(tr("The point could not be tracked."));
                return;
            }
            QVector<double> used;
            QVector<QPointF> points;
            for (int i = 0; i < found.size() && i < frames.size(); ++i) {
                used.append(frames[i]);
                points.append(motiontrack::toSequence(m_timeline->state(), *clip, shown, at, frames[i], found[i].toPointF()));
            }
            bool wrote = false;
            m_timeline->editWith(tr("Track Point"), [&](TimelineState &st) { wrote = motiontrack::attach(st, target, used, points); });
            emit tracked(wrote ? tr("Tracked %1 frames.").arg(points.size()) : tr("The tracked frames don't overlap the attached clip."));
        });
}

bool MotionTools::faceBlur(int id)
{
    const Clip *clip = m_timeline->state().find(id);
    if (!clip)
        return false;
    // Every other frame: faces move little in one, and it halves the work.
    return runTrack(id, double(clip->start), 2,
        [](const QImage &first, const Pictures &next, int count, const Progress &progress) {
            const QVector<QRectF> boxes = motiontrack::followFace([&](int i) { return i == 0 ? first : next(i - 1); }, count + 1, progress);
            QVariantList out;
            for (const QRectF &box : boxes)
                out.append(box);
            return QVariant(out);
        },
        [this, id](const QVector<double> &frames, const QVariant &result) {
            const QVariantList found = result.toList();
            if (found.isEmpty()) {
                emit tracked(tr("No face found in the clip."));
                return;
            }
            QVector<double> used;
            QVector<QRectF> boxes;
            for (int i = 0; i < found.size() && i < frames.size(); ++i) {
                used.append(frames[i]);
                boxes.append(found[i].toRectF());
            }
            int index = -1;
            m_timeline->editWith(tr("Auto Face Blur"), [&](TimelineState &st) { index = motiontrack::addFaceBlur(st, id, used, boxes); });
            emit tracked(index >= 0 ? tr("Face blurred over %1 keyframes.").arg(boxes.size()) : tr("The clip can't be changed."));
        });
}

void MotionTools::cancelTrack()
{
    if (m_trackCancel)
        m_trackCancel->store(true);
}
