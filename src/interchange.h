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

// Marker Name, Description, In, Out, Duration, Marker Type.
QString markersCsv(const TimelineState &state);
QString markersHtml(const QString &title, const TimelineState &state);

}
