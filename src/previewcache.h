#pragma once

#include "timelinestate.h"

#include <QByteArray>
#include <QMutex>
#include <QObject>
#include <QVariantList>
#include <atomic>

class QThread;

// Render previews, as Premiere's Render In to Out: a stretch of the sequence
// rendered once to a file, then played from that file while nothing in the
// stretch changes. Each preview is keyed by a signature of everything that
// shapes its frames, so any edit inside it (and only inside it) puts it out
// of date. Also computes the render bar: red where playback is likely to
// drop frames, yellow where effects run live, green where previews cover it.
class PreviewCache : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList renderBar READ renderBar NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)

public:
    static PreviewCache *instance();
    ~PreviewCache() override;
    // Stops a render still running and waits for its thread: at quit, before
    // the application it draws with goes away.
    void shutdown();

    // The current scene, from the main thread on every edit.
    void setScene(const SequenceSet &scene);
    QVariantList renderBar() const; // [{from, to, state: "rendered" | "heavy" | "live"}]
    bool busy() const { return m_busy; }
    double progress() const { return m_progress; }

    // Renders [from, to) of the open sequence in the background; only the
    // parts not already covered and not plain media get rendered. minCost 2
    // renders red stretches only (Render Effects In to Out).
    Q_INVOKABLE void render(qint64 from, qint64 to, int minCost = 1);
    // Sequence > Render Audio: the mix of [from, to) alone, to an audio
    // preview the program monitor plays instead of mixing live.
    Q_INVOKABLE void renderAudio(qint64 from, qint64 to);
    Q_INVOKABLE int audioPreviewCount() const;
    Q_INVOKABLE void cancel() { m_cancel = true; }
    Q_INVOKABLE void deleteAll();
    Q_INVOKABLE void deleteRange(qint64 from, qint64 to);

    // Any thread: the preview file showing `frame` of sequence `root`, and
    // the microsecond to read from it.
    bool lookup(int root, qint64 frame, QString *path, qint64 *us) const;

    static QByteArray signature(const SequenceSet &scene, qint64 from, qint64 to);
    // 2 heavy, 1 live effects, 0 plain media, for one frame of the root.
    static int cost(const SequenceSet &scene, qint64 frame);
    // cost() at each of a sorted list of frames, in one pass.
    static QVector<int> costs(const SequenceSet &scene, const QVector<qint64> &points);

    // Scratch Disks > Video Previews and Audio Previews: empty keeps them
    // in the media cache's previews folder. Previews already rendered
    // elsewhere stay there and are found again if the folder comes back.
    void setFolders(const QString &video, const QString &audio);
    QString audioDirectory() const;

signals:
    void changed();
    void busyChanged();
    void progressChanged();
    void message(const QString &text);

private:
    struct Segment {
        qint64 from = 0;
        qint64 to = 0;
        QByteArray signature;
        QString path;
    };
    explicit PreviewCache(QObject *parent = nullptr);
    void revalidate();
    QString directory() const;
    void loadIndex();
    void saveIndex() const;
    bool m_indexLoaded = false;
    QString m_videoFolder;
    QString m_audioFolder;

    SequenceSet m_scene;
    QVector<Segment> m_all;            // every preview on disk (main thread)
    mutable QMutex m_mutex;
    QVector<Segment> m_valid;          // the ones the current scene can use
    int m_validRoot = -1;
    QVariantList m_bar;
    QThread *m_thread = nullptr;
    std::atomic<bool> m_cancel{false};
    bool m_busy = false;
    double m_progress = 0;
};
