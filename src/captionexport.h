#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

// Captions written beside an export (Export Settings > Captions > Create
// Sidecar File) in Premiere's sidecar formats: SubRip, WebVTT, W3C Timed
// Text, Scenarist SCC (CEA-608), MacCaption MCC (CEA-708 carrying 608) and
// EBU N19 STL.
namespace captionexport {

struct Cue {
    double start = 0; // seconds from the export's first frame
    double end = 0;
    QString text;
};

// "srt", "vtt", "xml", "scc", "mcc" or "stl".
QStringList formats();
QString extension(const QString &format);
// `fps` is the caption frame rate (SCC is always 29.97; STL takes 25 or
// 30; MCC any rate), `dropFrame` its timecode for 29.97 and 59.94.
QByteArray write(const QString &format, const QVector<Cue> &cues, double fps, bool dropFrame, const QString &title = {});

// CEA-608 pieces, public for the tests.
QByteArray sccBytes(const QString &text); // the characters with odd parity, no control codes
quint8 parity(quint8 byte);
// Lines of at most 32 characters, at most four of them.
QStringList wrap608(const QString &text);

}
