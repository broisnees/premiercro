#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVector>

class Timeline;

// Preferences > Audio > Auto-tag audio types in the timeline: a clip that
// lands in a sequence gets Essential Sound's Dialogue, Music, SFX or
// Ambience tag from a listen to its first seconds. Premiere asks a trained
// model; I measure what tells them apart well enough by ear: speech comes in
// syllables (energy swinging three to eight times a second) with pauses and
// a voice's pitch, music is pitched and keeps going, ambience is steady
// noise, and effects are short or sporadic bursts.
class AudioAutoTagger : public QObject {
    Q_OBJECT

public:
    explicit AudioAutoTagger(Timeline *timeline, QObject *parent = nullptr);
    void setEnabled(bool on) { m_enabled = on; }
    // Always override audio tags: re-tag clips that came with one.
    void setOverride(bool on) { m_override = on; }
    // Forget what's been seen (a project opened): its clips stay as they are.
    void reset();
    // The clip menu's Auto-Tag Audio Types: listens to the given audio clips
    // now and tags each, replacing any tag they had.
    Q_INVOKABLE void tag(const QVariantList &ids);

    // "dialogue", "music", "sfx", "ambience", or empty for silence. `mono`
    // is `count` samples at `rate`.
    static QString classify(const float *mono, int count, int rate);
    // Decodes up to 20 seconds from `fromSeconds` and classifies them.
    static QString classifyFile(const QString &path, double fromSeconds, double seconds);

private:
    struct Job { int id; QString path; double from; double seconds; };
    void scan();
    void run(const QVector<Job> &jobs, int sequence, bool replace);

    Timeline *m_timeline;
    bool m_enabled = false;
    bool m_override = false;
    QHash<int, QSet<int>> m_seen; // sequence id -> clip ids
    int m_lastIndex = 0;          // the history step at the last look
};
