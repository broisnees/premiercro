#pragma once

#include <QMap>
#include <QString>
#include <QStringList>

#include <memory>

// Image sequences: numbered stills (shot_0001.png, shot_0002.png ...) used as
// one video clip. The project keys such a clip by a printf pattern in place
// of a file name ("/renders/shot_%04d.png"), which is also how FFmpeg names
// them. The folder is read for the numbers that exist; a number missing in
// the middle holds the frame before it, as Premiere does. The frame rate is
// Preferences > Media > Indeterminate Media Timebase, and Interpret Footage
// changes it like any video's.
namespace imageseq {

struct Run {
    QString pattern;
    QMap<int, QString> files; // number -> file
    int first = 0;
    int last = -1;
    int frames() const { return files.isEmpty() ? 0 : last - first + 1; }
    // The file shown for frame `index` (0 is the first number), holding the
    // previous number over gaps; clamped to the run.
    QString fileFor(qint64 index) const;
};

// True for a sequence key: a "%d" or "%0Nd" in the file name and no file
// by that exact name.
bool isPattern(const QString &path);
// The pattern a numbered still belongs to ("" when it isn't an image whose
// name ends in digits, or the folder holds no other number of it).
QString patternFor(const QString &file);
// Whether a file name (no folder) is one of a pattern's numbers.
bool matches(const QString &pattern, const QString &fileName);
// The files of a pattern, read from its folder (cached while the folder
// doesn't change).
std::shared_ptr<const Run> scan(const QString &pattern);
// Folder import with Image Sequence on: each run of two or more numbered
// stills becomes its pattern, everything else passes through, in order.
QStringList group(const QStringList &files);
// The rate a sequence was probed at, which frame numbers count in.
void rememberRate(const QString &pattern, int num, int den);
double rate(const QString &pattern, double fallback);

}
