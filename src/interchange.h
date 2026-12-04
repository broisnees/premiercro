#pragma once

#include "timelinestate.h"

#include <QHash>
#include <QString>

// File > Export for other editors: a CMX 3600 EDL, Final Cut Pro XML
// (xmeml version 4, which Premiere, Resolve and Final Cut 7 read) and the
// sequence markers as CSV or an HTML table.
namespace interchange {

// One video track (V1 unless `videoTrack` names another) and the first two
// audio tracks as A and A2, cuts and dissolves, with clip names and source
// files as comments.
QString edl(const QString &title, const TimelineState &state, int videoTrack = -1);

// The sequence `root` of `set`, with its tracks, clips, links, speed
// changes, transitions, markers and any nested sequences; `names` holds
// the sequences' names by id.
QString fcpXml(const SequenceSet &set, int root, const QHash<int, QString> &names);

// ---- Import ----
// One clip of an imported EDL or XML sequence, in frames at the file's rate.
struct Placement {
    bool video = true;
    int track = 1;         // 1-based, per kind
    QString name;          // clip name (FROM CLIP NAME, <name>)
    QString reel;          // EDL reel
    QString path;          // source file when the file says (SOURCE FILE, <pathurl>)
    qint64 sourceIn = 0, sourceOut = 0;
    qint64 recordIn = 0, recordOut = 0;
    qint64 transIn = 0;    // a dissolve into this clip, centered on its head
    double speed = 1;
};
struct Imported {
    QString title;
    double fps = 0;        // the file's rate when it gives one (XML), else 0
    QVector<Placement> clips;
    QVector<Marker> markers; // at the file's rate (AAF comment markers)
    QString error;
};
// A CMX 3600 EDL: cuts and dissolves on V, A, A2... (B and AA/V both),
// with clip names, source files and M2 speeds from its comments. Record
// times count from the first event's hour (01:00:00:00 is frame 0).
Imported parseEdl(const QString &text, double fps);
// Final Cut Pro XML (xmeml, as Premiere and Resolve write it): the first
// sequence's clip items on each video and audio track, with their files.
Imported parseFcpXml(const QByteArray &xml);
// HH:MM:SS:FF (or ;FF for drop frame) to frames.
qint64 timecodeFrames(const QString &timecode, double fps);

// Marker Name, Description, In, Out, Duration, Marker Type.
QString markersCsv(const TimelineState &state);
QString markersHtml(const QString &title, const TimelineState &state);

}
