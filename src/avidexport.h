#pragma once

#include "timelinestate.h"

#include <QByteArray>
#include <QString>

// File > Export for Avid: an Avid Log Exchange (ALE) of the media a
// sequence uses, and the sequence itself as AAF.
namespace avidexport {

// Tab-delimited ALE: a Heading with the video format and rate, then one
// row per source file the sequence uses, with its tracks, length and the
// part of it the sequence plays as Mark IN and Mark OUT.
QString ale(const TimelineState &state);

// An AAF file (structured storage, AAF Edit Protocol) of the sequence:
// a composition with a timecode track, one picture track per video track
// and a mono sound track per channel of each audio track, cutting between
// master clips that link to the source files (nothing is embedded).
// Transitions come out as cuts and speed changes at normal speed.
QByteArray aaf(const QString &title, const TimelineState &state);

}
