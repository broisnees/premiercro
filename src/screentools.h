#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

class Timeline;

// The QML side of the screen recording tools: the zoom lane under each clip
// (add, move, trim, split, delete and cycle zoom blocks), the Program
// Monitor's zoom rectangle, auto zoom, and bypassing a clip's whole effect
// stack. Every change is one undoable timeline edit.
class ScreenTools : public QObject {
    Q_OBJECT
    // Bumped on every timeline change, so lanes re-read their blocks.
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    // The block being edited on the Program Monitor: {clipId, index}, or
    // clipId 0 for none. While set, that clip shows unzoomed.
    Q_PROPERTY(QVariantMap editing READ editing WRITE setEditing NOTIFY editingChanged)
    Q_PROPERTY(bool analyzing READ analyzing NOTIFY analyzingChanged)

public:
    explicit ScreenTools(Timeline *timeline, QObject *parent = nullptr);

    int revision() const { return m_revision; }
    QVariantMap editing() const { return m_editing; }
    void setEditing(const QVariantMap &editing);
    bool analyzing() const { return m_analyzing; }

    // The clip's blocks inside its span: [{index, start, length (sequence
    // frames), scale, x, y, follow, spotlight}].
    Q_INVOKABLE QVariantList zoomBlocks(int clipId) const;
    Q_INVOKABLE bool hasZoom(int clipId) const;
    // A new block at `frame`, two seconds long or to the clip's end (Smart
    // Zoom is added first if the clip has none); its index, or -1.
    Q_INVOKABLE int addZoom(int clipId, qint64 frame, double scale = 2);
    // Changes a block: start and length in sequence frames, scale, x, y,
    // follow, spotlight. Drags pass the same `merge` for one undo step.
    Q_INVOKABLE bool setZoomBlock(int clipId, int index, const QVariantMap &values, bool merge = false);
    Q_INVOKABLE bool removeZoom(int clipId, int index);
    Q_INVOKABLE bool splitZoom(int clipId, int index, qint64 frame);
    // Double-click: 1.5x, 2x, 3x and around.
    Q_INVOKABLE bool cycleZoom(int clipId, int index);
    // Where the clip's picture sits at `frame`, in fractions of the frame,
    // after Background Canvas: {x, y, w, h}.
    Q_INVOKABLE QVariantMap pictureRect(int clipId, qint64 frame) const;
    // The block under the playhead on a selected clip: {clipId, index}.
    Q_INVOKABLE QVariantMap blockAt(qint64 frame) const;

    Q_INVOKABLE bool hasSidecar(int clipId) const;
    // Replaces the clip's blocks with ones made from its recorded clicks
    // and keys; how many.
    Q_INVOKABLE int autoZoomFromClicks(int clipId, double scale = 2);
    // The same from the picture alone, in the background; `autoZoomDone`
    // reports how many.
    Q_INVOKABLE bool autoZoomFromMotion(int clipId);

    // One toggle for every effect on the clips (A/B against the original):
    // turning it on switches off the effects that were on and remembers
    // them; turning it off brings back just those.
    Q_INVOKABLE bool setStackBypassed(const QVariantList &ids, bool bypassed);
    Q_INVOKABLE bool stackBypassed(int clipId) const;
    Q_INVOKABLE bool toggleStackBypass(const QVariantList &ids);

signals:
    void changed();
    void editingChanged();
    void analyzingChanged();
    void autoZoomDone(int clipId, int count);

private:
    Timeline *m_timeline;
    int m_revision = 0;
    QVariantMap m_editing;
    bool m_analyzing = false;
};
