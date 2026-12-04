#include "screentools.h"

#include "compositor.h"
#include "effects.h"
#include "screenfx.h"
#include "timeline.h"
#include "timelinestate.h"

#include <QFileInfo>
#include <QPointer>
#include <QtConcurrent>

using screenfx::ZoomBlock;

namespace {

// The clip's blocks, or none; `effect` gets the Smart Zoom on it.
QVector<ZoomBlock> blocksOf(const Clip *clip, const Effect **effect = nullptr)
{
    const Effect *zoom = clip ? clip->effect("smartZoom") : nullptr;
    if (effect)
        *effect = zoom;
    return zoom ? screenfx::zoomBlocks(*zoom) : QVector<ZoomBlock>();
}

// Changes a clip's blocks as one undo step, adding Smart Zoom if needed.
bool editBlocks(Timeline *timeline, int clipId, const QString &label, const std::function<bool(QVector<ZoomBlock> &, const Clip &)> &change,
                const QString &merge = {})
{
    return timeline->editWith(label, [&](TimelineState &state) {
        Clip *clip = state.find(clipId);
        if (!clip || !clip->video)
            return;
        QVector<ZoomBlock> blocks = blocksOf(clip);
        if (!change(blocks, *clip))
            return;
        if (!clip->effect("smartZoom") && !state.addEffect(clipId, "smartZoom"))
            return;
        screenfx::setZoomBlocks(*clip->effect("smartZoom"), blocks);
    }, merge);
}

}

ScreenTools::ScreenTools(Timeline *timeline, QObject *parent)
    : QObject(parent), m_timeline(timeline)
{
    connect(timeline, &Timeline::changed, this, [this] {
        ++m_revision;
        emit changed();
    });
}

void ScreenTools::setEditing(const QVariantMap &editing)
{
    if (editing == m_editing)
        return;
    m_editing = editing;
    screenfx::setEditingClip(editing.value("clipId").toInt());
    emit editingChanged();
    // The monitors draw the clip again, now with or without its zoom.
    m_timeline->touch();
}

QVariantList ScreenTools::zoomBlocks(int clipId) const
{
    QVariantList list;
    const Clip *clip = m_timeline->state().find(clipId);
    if (!clip)
        return list;
    const QVector<ZoomBlock> blocks = blocksOf(clip);
    for (int i = 0; i < blocks.size(); ++i) {
        const ZoomBlock &b = blocks[i];
        const double from = clip->frameAt(b.start), to = clip->frameAt(b.start + b.length);
        const double start = qMin(from, to), end = qMax(from, to);
        if (end <= clip->start || start >= clip->end())
            continue;
        list.append(QVariantMap{{"index", i}, {"start", start}, {"length", end - start}, {"scale", b.scale}, {"x", b.x}, {"y", b.y},
                                {"follow", b.follow}, {"spotlight", b.spotlight}});
    }
    return list;
}

bool ScreenTools::hasZoom(int clipId) const
{
    const Clip *clip = m_timeline->state().find(clipId);
    return clip && clip->effect("smartZoom");
}

int ScreenTools::addZoom(int clipId, qint64 frame, double scale)
{
    int added = -1;
    editBlocks(m_timeline, clipId, tr("Add Zoom"), [&](QVector<ZoomBlock> &blocks, const Clip &clip) {
        if (frame < clip.start || frame >= clip.end())
            return false;
        // Two seconds, cut short by the clip's end or the next block.
        double end = qMin(double(clip.end()), frame + 2 * m_timeline->fps());
        for (const ZoomBlock &b : blocks) {
            const double at = clip.frameAt(b.start);
            if (at > frame)
                end = qMin(end, at);
            else if (clip.frameAt(b.start + b.length) > frame)
                return false; // already inside one
        }
        if (end - frame < 2)
            return false;
        ZoomBlock b;
        b.start = clip.sourceAt(double(frame));
        b.length = clip.sourceAt(end) - b.start;
        b.scale = scale;
        if (b.length <= 0)
            return false;
        blocks.append(b);
        std::sort(blocks.begin(), blocks.end(), [](const ZoomBlock &x, const ZoomBlock &y) { return x.start < y.start; });
        added = int(std::find(blocks.begin(), blocks.end(), b) - blocks.begin());
        return true;
    });
    return added;
}

bool ScreenTools::setZoomBlock(int clipId, int index, const QVariantMap &values, bool merge)
{
    return editBlocks(m_timeline, clipId, tr("Edit Zoom"), [&](QVector<ZoomBlock> &blocks, const Clip &clip) {
        if (index < 0 || index >= blocks.size())
            return false;
        ZoomBlock &b = blocks[index];
        const ZoomBlock before = b;
        double start = clip.frameAt(b.start), end = clip.frameAt(b.start + b.length);
        if (values.contains("start"))
            start = values.value("start").toDouble();
        if (values.contains("length"))
            end = start + values.value("length").toDouble();
        else if (values.contains("start"))
            end = start + (clip.frameAt(before.start + before.length) - clip.frameAt(before.start));
        start = qMax(double(clip.start), start);
        end = qMin(double(clip.end()), end);
        if (end - start < 1)
            return false;
        b.start = clip.sourceAt(start);
        b.length = clip.sourceAt(end) - b.start;
        if (values.contains("scale"))
            b.scale = qBound(1.0, values.value("scale").toDouble(), 10.0);
        if (values.contains("x"))
            b.x = qBound(0.0, values.value("x").toDouble(), 1.0);
        if (values.contains("y"))
            b.y = qBound(0.0, values.value("y").toDouble(), 1.0);
        if (values.contains("follow"))
            b.follow = values.value("follow").toBool();
        if (values.contains("spotlight"))
            b.spotlight = values.value("spotlight").toBool();
        return !(b == before);
    }, merge ? QString("zoom:%1:%2").arg(clipId).arg(index) : QString());
}

bool ScreenTools::removeZoom(int clipId, int index)
{
    return editBlocks(m_timeline, clipId, tr("Delete Zoom"), [&](QVector<ZoomBlock> &blocks, const Clip &) {
        if (index < 0 || index >= blocks.size())
            return false;
        blocks.remove(index);
        return true;
    });
}

bool ScreenTools::splitZoom(int clipId, int index, qint64 frame)
{
    return editBlocks(m_timeline, clipId, tr("Split Zoom"), [&](QVector<ZoomBlock> &blocks, const Clip &clip) {
        return screenfx::splitBlock(blocks, index, clip.sourceAt(double(frame)));
    });
}

bool ScreenTools::cycleZoom(int clipId, int index)
{
    return editBlocks(m_timeline, clipId, tr("Change Zoom Amount"), [&](QVector<ZoomBlock> &blocks, const Clip &) {
        if (index < 0 || index >= blocks.size())
            return false;
        blocks[index].scale = screenfx::nextZoomAmount(blocks[index].scale);
        return true;
    });
}

QVariantMap ScreenTools::pictureRect(int clipId, qint64 frame) const
{
    const Clip *clip = m_timeline->state().find(clipId);
    if (!clip || frame < clip->start || frame >= clip->end())
        return {};
    // The clip drawn alone, without the effects that move or cover it
    // after its canvas: its own layer is where the picture is.
    SequenceSet set = m_timeline->scene();
    TimelineState &state = set.sequences[set.root];
    state.clips.removeIf([clipId](const Clip &c) { return c.id != clipId; });
    if (Clip *copy = state.find(clipId))
        copy->effects.removeIf([](const Effect &e) { return e.type == "smartZoom" || e.type == "cursorFx" || e.type == "keystrokes"; });
    Compositor compositor(RenderOptions{false});
    const FrameLayers layers = compositor.layers(set, frame, 0.25);
    const bool media = clip->kind == "media";
    for (int i = layers.layers.size() - 1; i >= 0; --i) {
        const Layer &l = layers.layers[i];
        if (media ? l.kind == Layer::Frame : (l.kind == Layer::Image || l.kind == Layer::Nested || l.kind == Layer::Frame)) {
            const double W = qMax(1, state.width), H = qMax(1, state.height);
            return QVariantMap{{"x", (l.center.x() - l.size.width() / 2) / W}, {"y", (l.center.y() - l.size.height() / 2) / H},
                               {"w", l.size.width() / W}, {"h", l.size.height() / H}};
        }
    }
    return QVariantMap{{"x", 0.0}, {"y", 0.0}, {"w", 1.0}, {"h", 1.0}};
}

QVariantMap ScreenTools::blockAt(qint64 frame) const
{
    const TimelineState &state = m_timeline->state();
    for (const QVariant &id : m_timeline->selection()) {
        const Clip *clip = state.find(id.toInt());
        if (!clip || frame < clip->start || frame >= clip->end())
            continue;
        for (const QVariant &v : zoomBlocks(clip->id)) {
            const QVariantMap b = v.toMap();
            if (frame >= b.value("start").toDouble() && frame < b.value("start").toDouble() + b.value("length").toDouble())
                return QVariantMap{{"clipId", clip->id}, {"index", b.value("index")}};
        }
    }
    return QVariantMap{{"clipId", 0}, {"index", -1}};
}

bool ScreenTools::hasSidecar(int clipId) const
{
    const Clip *clip = m_timeline->state().find(clipId);
    return clip && clip->kind == "media" && screenfx::sidecar(clip->path).valid();
}

int ScreenTools::autoZoomFromClicks(int clipId, double scale)
{
    const Clip *clip = m_timeline->state().find(clipId);
    if (!clip || clip->kind != "media")
        return 0;
    const QVector<ZoomBlock> made = screenfx::autoZoomFromEvents(screenfx::sidecar(clip->path), m_timeline->fps(), scale);
    if (made.isEmpty())
        return 0;
    editBlocks(m_timeline, clipId, tr("Auto Zoom"), [&](QVector<ZoomBlock> &blocks, const Clip &) {
        blocks = made;
        return true;
    });
    return int(made.size());
}

bool ScreenTools::autoZoomFromMotion(int clipId)
{
    const Clip *clip = m_timeline->state().find(clipId);
    if (!clip || clip->kind != "media" || m_analyzing)
        return false;
    m_analyzing = true;
    emit analyzingChanged();
    const QString path = clip->path;
    const double fps = m_timeline->fps();
    QPointer<ScreenTools> self(this);
    auto future = QtConcurrent::run([path, fps] { return screenfx::analyzeMotion(path, fps); });
    auto *watcher = new QFutureWatcher<QVector<ZoomBlock>>(this);
    connect(watcher, &QFutureWatcher<QVector<ZoomBlock>>::finished, this, [this, watcher, clipId] {
        const QVector<ZoomBlock> made = watcher->result();
        watcher->deleteLater();
        if (!made.isEmpty())
            editBlocks(m_timeline, clipId, tr("Auto Zoom"), [&](QVector<ZoomBlock> &blocks, const Clip &) {
                blocks = made;
                return true;
            });
        m_analyzing = false;
        emit analyzingChanged();
        emit autoZoomDone(clipId, int(made.size()));
    });
    watcher->setFuture(future);
    return true;
}

bool ScreenTools::setStackBypassed(const QVariantList &ids, bool bypassed)
{
    return m_timeline->editWith(bypassed ? tr("Bypass Effects") : tr("Restore Effects"), [&](TimelineState &state) {
        for (const QVariant &id : ids) {
            Clip *clip = state.find(id.toInt());
            if (!clip || clip->item.contains("fxBypass") == bypassed)
                continue;
            if (bypassed) {
                QStringList off;
                for (int i = 0; i < clip->effects.size(); ++i) {
                    Effect &e = clip->effects[i];
                    const EffectDef *def = effects::find(e.type);
                    if (!e.enabled || (def && def->intrinsic))
                        continue;
                    e.enabled = false;
                    off.append(QString::number(i));
                }
                clip->item.insert("fxBypass", off.join(','));
            } else {
                for (const QString &n : clip->item.value("fxBypass").toString().split(',', Qt::SkipEmptyParts)) {
                    const int i = n.toInt();
                    if (i >= 0 && i < clip->effects.size())
                        clip->effects[i].enabled = true;
                }
                clip->item.remove("fxBypass");
            }
        }
    });
}

bool ScreenTools::stackBypassed(int clipId) const
{
    const Clip *clip = m_timeline->state().find(clipId);
    return clip && clip->item.contains("fxBypass");
}

bool ScreenTools::toggleStackBypass(const QVariantList &ids)
{
    bool any = false;
    for (const QVariant &id : ids)
        any = any || stackBypassed(id.toInt());
    return setStackBypassed(ids, !any);
}
