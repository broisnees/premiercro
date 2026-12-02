#pragma once

#include <QMutex>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

struct Effect;

// A render the compositor plays in place of a clip's own media once it
// exists in the cache: Warp Stabilizer's stabilized file (vid.stab's
// analysis, then its transform) or Optical Flow's retimed file
// (minterpolate). Both run the ffmpeg binary.
struct MediaJob {
    enum Kind { Stabilize, OpticalFlow };
    Kind kind = Stabilize;
    QString source; // the file read
    QString output; // the finished file in the cache

    // Warp Stabilizer
    QString analysis;       // vid.stab's motion file from step 1
    int smoothing = 15;     // frames each side the camera path is averaged over
    bool tripod = false;    // No Motion
    int framing = 1;        // 0 stabilize only, 1 crop and auto-scale, 2 synthesize edges
    double zoom = 0;        // Additional Scale over 100%, in percent

    // Optical Flow
    double factor = 1;      // source seconds per second of the output
    int fpsNum = 30, fpsDen = 1;
    bool deep = false;      // encode 10-bit, for 10-bit sources (runNow() finds out)

    QString label() const;
    int steps() const { return kind == Stabilize ? 2 : 1; }
    // ffmpeg's arguments for `step` (0-based), writing `target`, run in the
    // cache folder so the motion file needs no escaping in the filter.
    QStringList arguments(int step, const QString &target) const;

    static MediaJob stabilize(const QString &source, const Effect &warp);
    static MediaJob opticalFlow(const QString &source, double factor, int fpsNum, int fpsDen);
};

// Runs MediaJobs one at a time on a worker thread. The render threads ask
// for them as they meet clips that need one; the Progress panel and the
// monitors' banners read the state back.
class MediaJobs : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(int queued READ queued NOTIFY changed)

public:
    static MediaJobs *instance();

    // Thread safe. Queues the job unless its output exists or it is
    // already queued or running. Returns at once.
    void request(const MediaJob &job);
    // Thread safe. For a job's output: -1 not known, 0 queued, else the
    // step running (1 or 2), with its progress.
    int state(const QString &output, double *progress = nullptr) const;
    // Runs a job to the end on the calling thread (export, tests). The
    // result is written beside its final name and renamed into place.
    static bool runNow(const MediaJob &job, const std::function<bool(double)> &progress, QString *error);

    bool busy() const;
    double progress() const;
    QString current() const;
    int queued() const;
    Q_INVOKABLE void cancelAll();

signals:
    void changed();
    void finished(const QString &output);
    void message(const QString &text);

private:
    MediaJobs();
    void work();
    void shutdown();
    void notify();

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::thread m_thread;
    QVector<MediaJob> m_queue;
    QSet<QString> m_skip; // failed or stopped this session
    MediaJob m_running;
    bool m_hasRunning = false;
    int m_step = 0;
    double m_progress = 0;
    bool m_quit = false;
    std::atomic<bool> m_cancel{false};
};
