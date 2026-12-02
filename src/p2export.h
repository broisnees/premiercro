#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>

// P2 Movie: what a Panasonic P2 card holds for one clip. AVC-Intra 100
// video and one file per audio channel, each MXF OP-Atom, in
// CONTENTS/VIDEO and CONTENTS/AUDIO, tied together by the clip's XML in
// CONTENTS/CLIP, with a thumbnail in CONTENTS/ICON.
namespace p2 {

struct Clip {
    QString name;      // 0001AB
    QString userName;  // the sequence's name
    qint64 frames = 0;
    int fpsNum = 30000;
    int fpsDen = 1001;
    bool interlaced = true;
    int height = 1080;
    QString startTimecode = "00:00:00:00";
    int bitsPerSample = 24;
    QDateTime created;
};

// Four digits and two letters, as a camera names clips.
QString clipName(const QString &seed);

// The card's folders under `root`; false if they can't be made.
bool makeFolders(const QString &root);
QString videoPath(const QString &root, const QString &clip);
QString audioPath(const QString &root, const QString &clip, int channel);

// Byte offset and length of an MXF file's essence: from the first essence
// element's key to the end of the last.
struct Range {
    qint64 offset = -1;
    qint64 size = 0;
};
Range essenceRange(const QString &mxf);

// The clip XML (P2 ClipMetadata v3.1) for the files already in place
// under `root`, with their essence offsets.
QByteArray clipXml(const QString &root, const Clip &clip, int audioChannels);

// Writes the clip XML and the thumbnail (80 × 60 BMP of the first frame).
bool finish(const QString &root, const Clip &clip, int audioChannels, QString *error);

}
