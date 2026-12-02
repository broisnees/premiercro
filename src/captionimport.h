#pragma once

#include "captionexport.h"

// Caption files read back in, every format Export writes: SubRip, WebVTT,
// W3C Timed Text / DFXP, Scenarist SCC and MacCaption MCC (CEA-608 decoded:
// pop-on, roll-up and paint-on) and EBU N19 STL.
namespace captionimport {

// "srt", "vtt", "xml", "scc", "mcc" or "stl" from the file's name and its
// first bytes, or empty when it's none of them.
QString detect(const QString &fileName, const QByteArray &data);
// The cues, sorted, times in seconds. STL times count from its start of
// programme.
QVector<captionexport::Cue> read(const QByteArray &data, const QString &format);

// CEA-608 field 1, channel 1, as (seconds, two bytes with parity) pairs.
struct Pair { double time; quint8 a, b; };
QVector<captionexport::Cue> decode608(const QVector<Pair> &pairs);

}
