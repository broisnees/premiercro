#pragma once

#include "interchange.h"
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
// master clips that link to the source files (nothing is embedded), and
// the markers as comment markers. Dissolves become transitions when the
// media has handles; speed changes come out at normal speed.
QByteArray aaf(const QString &title, const TimelineState &state);

// File > Import of an AAF (Avid, Premiere, Resolve, Pro Tools, or ours):
// the top-level composition's picture and sound tracks, cut by cut, at
// its picture rate. Each clip follows its master clip to the source
// file's locator (else its name finds the project's media); dissolves
// come back centered on their cuts, nested compositions flattened, an
// effect's first input kept, the two sides of a stereo pair as one
// track, and comment markers as markers.
interchange::Imported parseAaf(const QByteArray &bytes);

}
