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

}
