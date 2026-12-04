#pragma once

#include <QObject>
#include <QImage>
#include <QVariantList>

#include <atomic>
#include <functional>
#include <memory>

class Timeline;

// The motion features' commands for the interface (QML's `motionTools`):
// the per-layer Motion Blur switch, Behavior blocks, property modifiers
// (loop, wiggle, expressions), the curve library and keyframe assistants.
// Every change goes through Timeline::editWith(), so it undoes like any
// other edit.
class MotionTools : public QObject {
    Q_OBJECT
    // Bumped when my own curves change, so menus listing them refresh.
    Q_PROPERTY(int curvesRevision READ curvesRevision NOTIFY curvesChanged)
    // What drags in the Program Monitor do: "" the usual, "sketch" (Motion
    // Sketch records Position), "anchor" (the Anchor Point tool) or "track"
    // (a click picks the point the point tracker follows).
    Q_PROPERTY(QString monitorMode READ monitorMode WRITE setMonitorMode NOTIFY monitorModeChanged)
    // Motion Sketch's Smoothing: how far (sequence pixels) a key may be
    // dropped from the drawn path.
    Q_PROPERTY(double sketchSmoothing MEMBER m_sketchSmoothing NOTIFY sketchSmoothingChanged)
    // A point track or face search running on a worker thread, and how far
    // it has got (0 to 1).
    Q_PROPERTY(bool tracking READ tracking NOTIFY trackingChanged)
    Q_PROPERTY(double trackProgress READ trackProgress NOTIFY trackingChanged)

public:
    int curvesRevision() const { return m_curvesRevision; }
    explicit MotionTools(Timeline *timeline, QObject *parent = nullptr);

    // Motion Blur switch: on for `id`.
    Q_INVOKABLE bool motionBlur(int id) const;
    // Turns the switch on or off for the video clips among `ids`.
    Q_INVOKABLE bool setMotionBlur(const QVariantList &ids, bool on);

    // A Behavior's block on clip `id`, effect `index`: {start, length} in
    // frames from the clip's start, and whether it counts from the Out.
    Q_INVOKABLE QVariantMap behaviorBlock(int id, int index) const;
    // Moves the block to cover clip frames [from, to).
    Q_INVOKABLE bool setBehaviorBlock(int id, int index, double from, double to, const QString &mergeKey = {});

    // A property's modifiers: {loop ("", "cycle", "pingpong", "continue"),
    // wiggleFrequency, wiggleAmount, expression, error}; the error is the
    // expression's at sequence frame `frame`, with its line number.
    Q_INVOKABLE QVariantMap modifiers(int id, int index, const QString &key, double frame) const;
    // True when the property has any modifier.
    Q_INVOKABLE bool modified(int id, int index, const QString &key) const;
    Q_INVOKABLE bool setLoop(int id, int index, const QString &key, const QString &mode);
    // Wiggle: `frequency` wiggles a second, `amount` in the property's units;
    // a frequency or amount of 0 removes it.
    Q_INVOKABLE bool setWiggle(int id, int index, const QString &key, double frequency, double amount);
    // An empty expression removes it.
    Q_INVOKABLE bool setExpression(int id, int index, const QString &key, const QString &expression);
    // Pick whip: every property of the sequence's video clips that an
    // expression on clip `id` can link to, as {label, expression}.
    Q_INVOKABLE QVariantList linkTargets(int id) const;

    // Curve library: [{id, name}] built in, then my own ({id "custom:N"}).
    Q_INVOKABLE QVariantList curvePresets() const;
    // Applies a preset to the segment that starts at the key at sequence
    // frame `frame` (every key in `keys`, as Effect Controls selects them:
    // {clipId, index, key, frame}).
    Q_INVOKABLE bool applyCurve(const QVariantList &keys, const QString &preset);
    // Saves the segment's ease from the key at `frame` as my own curve.
    Q_INVOKABLE bool saveCurve(int id, int index, const QString &key, double frame, const QString &name);
    Q_INVOKABLE bool removeCurve(const QString &preset);

    // Keyframe assistants. Time-Reverse Keyframes over the picked keys of
    // each property; Convert to Hold; Stagger: each clip's keyframes after
    // the first start `frames` later than the clip before.
    Q_INVOKABLE bool reverseKeys(const QVariantList &keys);
    Q_INVOKABLE bool holdKeys(const QVariantList &keys);
    Q_INVOKABLE bool staggerKeys(const QVariantList &ids, double frames);
    // Copy keyframes relative: the clipboard's keys (Main.qml's format)
    // moved in value so each property starts from what clip `id` has at
    // `frame`. Pass the result to Timeline::pasteKeys.
    Q_INVOKABLE QVariantList relativeKeys(int id, const QVariantList &keys, double frame) const;

    QString monitorMode() const { return m_monitorMode; }
    void setMonitorMode(const QString &mode);

    // Parenting (parenting.h): the parent of `id` (0 none), the clips it can
    // take as one ({id, name}), and the link, made at sequence frame `frame`.
    Q_INVOKABLE int parentOf(int id) const;
    Q_INVOKABLE QVariantList parentChoices(int id) const;
    Q_INVOKABLE bool setParent(const QVariantList &ids, int parent, double frame);
    // A null object: an empty video clip to parent others to, from `frame`
    // on the first free video track above the target. Returns its id.
    Q_INVOKABLE int addNull(double frame);

    // Anchor Point tool: where the clip's anchor sits on the frame
    // ({x, y} in sequence pixels) at `frame`, and moving it to (x, y)
    // without the picture moving.
    Q_INVOKABLE QVariantMap pivot(int id, double frame) const;
    Q_INVOKABLE bool moveAnchorTo(int id, double frame, double x, double y);

    // Motion Sketch: the pointer's path ([{frame, x, y}] in sequence pixels
    // and frames) becomes Position keys on `id`, thinned so none is further
    // than `smoothing` pixels from the path.
    Q_INVOKABLE bool writeSketch(int id, const QVariantList &path, double smoothing);

    // Point tracker: follows the point (x, y) (sequence pixels) of media
    // clip `source` from `frame` to the clip's end, then moves `target`
    // along with it. Auto face blur: follows the clip's main face and keys
    // a masked Gaussian Blur over it. Both run in the background, one at a
    // time; `tracked` reports the result.
    Q_INVOKABLE bool trackPoint(int source, double frame, double x, double y, int target);
    Q_INVOKABLE bool faceBlur(int id);
    Q_INVOKABLE void cancelTrack();
    bool tracking() const { return m_tracking; }
    double trackProgress() const { return m_trackProgress; }

signals:
    void curvesChanged();
    void monitorModeChanged();
    void sketchSmoothingChanged();
    void trackingChanged();
    void tracked(const QString &message);

private:
    bool setModifier(int id, int index, const QString &stringKey, const QString &value, const QString &label);
    Timeline *m_timeline;
    int m_curvesRevision = 0;
    QString m_monitorMode;
    double m_sketchSmoothing = 4;
    bool m_tracking = false;
    double m_trackProgress = 0;
    std::shared_ptr<std::atomic<bool>> m_trackCancel;
    // Starts a tracking job on media clip `id` over the sequence frames
    // from `frame` to its end; `work` gets the decoded pictures and returns
    // what `done` applies on this thread.
    using Pictures = std::function<QImage(int)>;
    using Progress = std::function<bool(double)>;
    bool runTrack(int id, double frame, int step, std::function<QVariant(const QImage &, const Pictures &, int, const Progress &)> work,
                  std::function<void(const QVector<double> &, const QVariant &)> done);
};
