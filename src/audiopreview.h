#pragma once

#include "timelinestate.h"

#include <QByteArray>
#include <QMutex>
#include <QString>
#include <QVector>
#include <atomic>
#include <functional>

// Preferences > Audio > Render audio when rendering video: Render In to
// Out also mixes the sequence's sound over each rendered stretch, once, to
// a raw 48 kHz float file, with the track meters' peaks beside it. The
// program monitor then plays those files instead of mixing live, while the
// stretch's sound is unchanged. A stretch is keyed by everything audible in
// it, so any audio edit there (and only there) puts it out of date.
class AudioPreviews {
public:
    static AudioPreviews *instance();

    void setEnabled(bool on) { m_enabled = on; }
    // Where the index and rendered mixes live (Scratch Disks > Audio Previews).
    void setFolder(const QString &folder);
    bool enabled() const { return m_enabled; }
    // The current scene, from the main thread on every edit.
    void setScene(const SequenceSet &scene);
    // Renders frames [from, to) of the root into `folder`; false when it
    // stopped (`progress` returned false) or couldn't write.
    bool render(const SequenceSet &scene, qint64 from, qint64 to, const QString &folder,
                const std::function<bool(double)> &progress);
    // Any thread: fills `frames` stereo frames from `sample` of sequence
    // `root` when one rendered stretch covers them all; `trackPeaks` gets
    // the meters' values as the live mix would have.
    bool read(int root, qint64 sample, int frames, float *out, QVector<float> *trackPeaks) const;
    // Rendered stretches overlapping frames [from, to) of the root, or all.
    void remove(qint64 from, qint64 to);
    void removeAll();
    int validCount() const;

    static QByteArray signature(const SequenceSet &scene, qint64 from, qint64 to);
    static constexpr int kPeakBlock = 1024; // samples per stored meter reading

private:
    struct Segment {
        qint64 from = 0, to = 0;  // sequence frames
        qint64 first = 0, count = 0; // samples
        int tracks = 0;           // meter readings per block
        QByteArray signature;
        QString path;
    };
    void loadIndex(const QString &folder);
    void saveIndex() const;
    void revalidate();

    std::atomic<bool> m_enabled{false};
    QString m_folder;
    QString m_base;
    QVector<Segment> m_all;   // main thread
    SequenceSet m_scene;      // main thread
    mutable QMutex m_mutex;
    QVector<Segment> m_valid; // for the current scene, any thread
    int m_validRoot = -1;
};
