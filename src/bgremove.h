#pragma once

#include "effects.h"
#include "layerfx.h"
#include "matte.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QVariantMap>

#include <functional>

class Timeline;
struct Clip;

// Remove Background (A1): an effect that cuts the subject out of a clip.
// A click (or brush strokes) on the Program Monitor seeds a GrabCut cut on
// that frame; a background analysis carries it through the clip, frame to
// frame, and keeps each frame's cut on disk with the picture it was cut
// from. Rendering reads them back, refines the edge with a guided filter,
// smooths it over neighboring frames, applies the matte controls and
// draws the cut-out over the chosen background, on the GPU (layerfx.frag
// kinds 31 and 32) or the CPU (layerfx.cpp) alike.
namespace bgremove {

// The effect's catalog entries (effects.cpp adds them).
QVector<EffectDef> effectDefs();
bool handles(const QString &type);
// Appends the effect's passes for this frame (layerfx::add calls this).
void add(QVector<layerfx::Pass> &passes, const Effect &effect, const layerfx::Context &context);
// The video track a Video Track background draws, or 0.
int inputTrack(const Effect &effect, double time);

// What an analysis needs from a clip and its effect.
struct Request {
    QString path;
    bool still = false;
    double usPerFrame = 33333; // microseconds of media per source frame
    qint64 first = 0, last = 0; // source frames to cover
    int method = 0;             // 0 subject, 1 clean plate
    QVector<matte::KeyStrokes> keys;
    double plateTime = -1;
    double threshold = 0.12, softness = 0.08;
    // The file's size and modification time: a file replaced at the same
    // path is cut again rather than showing the old file's cut-outs.
    QByteArray stamp;
    QString signature() const;
};
Request request(const Effect &effect, const Clip &clip, double fps);

// The frame's cut (working size, 0/255) and the picture it was cut from
// (guide size); false when it isn't analyzed yet. With `run`, a missing
// analysis runs now on this thread (export, tests); otherwise it is queued.
bool cutFor(const Request &request, qint64 frame, bool run, QImage *cut, QImage *guide);
// Runs (or finishes) the analysis now. `progress` gets 0..1 and may stop it.
bool analyze(const Request &request, const std::function<bool(double)> &progress = {});
// Analysis state for the interface: running count and overall progress.
int running();
double progress();
// Called (on a worker thread) whenever an analysis advances or finishes.
void onChanged(std::function<void(bool finished)> callback);
// Forgets cached cuts in memory (tests).
void flush();

// The finished matte at render time: cut, guided refine, temporal blend
// and the matte controls, at the guide's size.
QImage finishedMatte(const Request &request, const Effect &effect, double time, qint64 frame, double framePixels, bool run,
                     QColor *backdrop = nullptr);

// The interface's side: picking the subject on the Program Monitor,
// fix-a-frame strokes, clean plates, the smart key and the analysis'
// progress. Registered as "matteTool".
class MatteTool : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(double progress READ progressValue NOTIFY changed)

public:
    explicit MatteTool(Timeline *timeline, QObject *parent = nullptr);
    bool busy() const { return running() > 0; }
    double progressValue() const { return progress(); }

    // The clip a click at `frame` works on: the selected clip, else the
    // topmost video clip there.
    Q_INVOKABLE int target(qint64 frame) const;
    // The clip's Remove Background effect index, or -1.
    Q_INVOKABLE int effectIndex(int id) const;
    // A click or brush stroke on the Program Monitor, its points in
    // fractions of the sequence frame: adds Remove Background when the
    // clip has none, and keys the stroke on this frame. `radius` is a
    // fraction of the frame's height. Returns the effect index or -1.
    Q_INVOKABLE int stroke(int id, qint64 frame, const QVariantList &points, bool include, double radius = 0.02);
    // Fix a frame: drops this frame's strokes (or all of them).
    Q_INVOKABLE bool clearStrokes(int id, qint64 frame, bool all = false);
    Q_INVOKABLE int strokeCount(int id, qint64 frame) const;
    // Clean plate: this frame is the backdrop without the subject.
    Q_INVOKABLE bool setCleanPlate(int id, qint64 frame);
    // One-click smart key: samples the backdrop at `frame` and adds Ultra
    // Key tuned to it (or retunes the clip's first one).
    Q_INVOKABLE QVariantMap smartKey(int id, qint64 frame);
    // Starts the clip's analysis now rather than when the monitor needs it.
    Q_INVOKABLE bool analyzeClip(int id);
    // A point in sequence-frame fractions to the clip's own picture
    // fractions at `frame` (through Motion), {x, y}; empty if off the clip.
    Q_INVOKABLE QVariantMap toClip(int id, qint64 frame, double fx, double fy) const;

signals:
    void changed();
    void analyzed();

private:
    QPointer<Timeline> m_timeline;
};

}
