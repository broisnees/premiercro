#pragma once

#include <QHash>
#include <QObject>
#include <QVariantList>

class MediaPool;
class Player;
class Timeline;

// Glue between the panels: what the Source monitor shows, its In and Out
// marks, and the three-point edits that send it to the sequence.
class Session : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString sourcePath READ sourcePath NOTIFY sourceChanged)
    Q_PROPERTY(QString sourceName READ sourceName NOTIFY sourceChanged)
    Q_PROPERTY(qint64 sourceIn READ sourceIn NOTIFY sourceMarksChanged)
    Q_PROPERTY(qint64 sourceOut READ sourceOut NOTIFY sourceMarksChanged)
    // The Source Monitor's markers (on the media): [{frame, us, name, comment, color}].
    Q_PROPERTY(QVariantList sourceMarkers READ sourceMarkers NOTIFY sourceMarkersChanged)

public:
    Session(MediaPool *pool, Timeline *timeline, Player *program, Player *source, QObject *parent = nullptr);

    QString sourcePath() const { return m_sourcePath; }
    QString sourceName() const;
    qint64 sourceIn() const;
    qint64 sourceOut() const;

    Q_INVOKABLE void loadSource(const QString &path);
    // Preferences > Media > Timecode: count from the media's own start
    // timecode (true) or from zero.
    void setUseMediaTimecode(bool on) { m_useMediaTimecode = on; }
    // The Source monitor's file grew: reload it where it was, playing on
    // if it was playing (or, with `resume`, if it had stopped at the end).
    void sourceGrew(const QString &path, bool resume);
    // Media Browser: show a file in the Source monitor before importing it.
    Q_INVOKABLE bool previewFile(const QString &path);
    Q_INVOKABLE void markSourceIn();
    Q_INVOKABLE void markSourceOut();
    Q_INVOKABLE void clearSourceMarks();
    // M in the Source Monitor: a marker on the media at the playhead.
    Q_INVOKABLE bool addSourceMarker();
    Q_INVOKABLE bool removeSourceMarker(qint64 frame);
    QVariantList sourceMarkers() const;
    // In and Out as frames (-1 for none): the marks dragged on the ruler.
    Q_INVOKABLE void setSourceRangeFrames(qint64 in, qint64 out);
    Q_INVOKABLE bool editSource(bool overwrite);
    // Three- and four-point editing: Insert or Overwrite follow the
    // sequence In and Out as well as the source's. When both sides are
    // fully marked and differ in length, `fit` picks the Fit Clip answer
    // ("speed", "ignoreSourceIn", "ignoreSourceOut", "ignoreSequenceIn",
    // "ignoreSequenceOut"); left empty, fitClipNeeded asks for one.
    Q_INVOKABLE bool editSourceFit(bool overwrite, const QString &fit);

signals:
    void sourceChanged();
    void sourceMarksChanged();
    void sourceMarkersChanged();
    void sourceEdited(); // an Insert or Overwrite from the Source monitor landed
    void fitClipNeeded(bool overwrite, qint64 sourceFrames, qint64 sequenceFrames);
    void message(const QString &text);

private:
    MediaPool *m_pool;
    Timeline *m_timeline;
    Player *m_program;
    Player *m_source;
    // The source as the pool lists it (inUs, outUs, durationUs, isStill),
    // or a nested sequence opened in the Source monitor with its own marks.
    QVariantMap sourceItem() const;
    void setSourceMarks(qint64 inUs, qint64 outUs);
    QString m_sourcePath;
    QHash<QString, QPair<qint64, qint64>> m_sequenceMarks;
    bool m_useMediaTimecode = true;
};
