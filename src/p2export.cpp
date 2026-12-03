#include "p2export.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSaveFile>
#include <QUuid>
#include <QXmlStreamWriter>

#include <cmath>

namespace p2 {

QString clipName(const QString &seed)
{
    const QByteArray hash = QCryptographicHash::hash(seed.toUtf8(), QCryptographicHash::Sha1);
    return QString("0001%1%2").arg(QChar('A' + quint8(hash[0]) % 26)).arg(QChar('A' + quint8(hash[1]) % 26));
}

bool makeFolders(const QString &root)
{
    for (const QString &name : QStringList{"CLIP", "VIDEO", "AUDIO", "ICON", "PROXY", "VOICE"})
        if (!QDir().mkpath(root + "/CONTENTS/" + name))
            return false;
    return true;
}

QString videoPath(const QString &root, const QString &clip) { return root + "/CONTENTS/VIDEO/" + clip + ".MXF"; }

QString audioPath(const QString &root, const QString &clip, int channel)
{
    return root + "/CONTENTS/AUDIO/" + clip + QString("%1").arg(channel, 2, 10, QChar('0')) + ".MXF";
}

Range essenceRange(const QString &mxf)
{
    QFile file(mxf);
    Range range;
    if (!file.open(QIODevice::ReadOnly))
        return range;
    // KLV packets back to back: a 16-byte key, a BER length, the value.
    // Essence elements' keys start 06 0e 2b 34 01 02 01 01 0d 01 03 01.
    static const QByteArray essence = QByteArray::fromHex("060e2b34010201010d010301");
    qint64 at = 0;
    const qint64 size = file.size();
    while (at + 17 <= size) {
        file.seek(at);
        const QByteArray key = file.read(16);
        const QByteArray first = file.read(1);
        if (key.size() < 16 || first.isEmpty() || !key.startsWith(QByteArray::fromHex("060e2b34")))
            break;
        qint64 length = quint8(first[0]);
        int header = 17;
        if (length & 0x80) {
            const int bytes = length & 0x7f;
            const QByteArray more = file.read(bytes);
            if (bytes > 8 || more.size() < bytes)
                break;
            length = 0;
            for (const char b : more)
                length = (length << 8) | quint8(b);
            header += bytes;
        }
        if (key.startsWith(essence)) {
            if (range.offset < 0)
                range.offset = at;
            range.size = at + header + length - range.offset;
        }
        at += header + length;
    }
    return range;
}

namespace {

QString rateName(const Clip &clip)
{
    const double rate = double(clip.fpsNum) / clip.fpsDen;
    const double shown = clip.interlaced ? rate * 2 : rate;
    QString text = std::abs(shown - std::round(shown)) < 0.01 ? QString::number(qRound(shown)) : QString::number(shown, 'f', 2);
    return text + (clip.interlaced ? "i" : "p");
}

}

QByteArray clipXml(const QString &root, const Clip &clip, int audioChannels)
{
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(true);
    xml.setAutoFormattingIndent(-1); // tabs, as cameras write it
    xml.writeStartDocument("1.0", false);
    xml.writeStartElement("P2Main");
    xml.writeDefaultNamespace("urn:schemas-Professional-Plug-in:P2:ClipMetadata:v3.1");
    xml.writeStartElement("ClipContent");
    xml.writeTextElement("ClipName", clip.name);
    // A SMPTE UMID, like the MXF files' own.
    const QByteArray umid = QByteArray::fromHex("060a2b340101010501010d4313000000") + QUuid::createUuid().toRfc4122();
    xml.writeTextElement("GlobalClipID", QString::fromLatin1(umid.toHex().toUpper()));
    xml.writeTextElement("Duration", QString::number(clip.frames));
    xml.writeTextElement("EditUnit", QString("%1/%2").arg(clip.fpsDen).arg(clip.fpsNum));
    xml.writeStartElement("EssenceList");
    auto index = [&](const char *name, const QString &path) {
        const Range range = essenceRange(path);
        xml.writeStartElement(name);
        xml.writeTextElement("StartByteOffset", QString::number(qMax<qint64>(0, range.offset)));
        xml.writeTextElement("DataSize", QString::number(range.size));
        xml.writeEndElement();
    };
    xml.writeStartElement("Video");
    xml.writeTextElement("VideoFormat", "MXF");
    xml.writeStartElement("Codec");
    xml.writeAttribute("Class", "100");
    xml.writeCharacters(QString("AVC-I_%1/%2").arg(clip.height).arg(rateName(clip)));
    xml.writeEndElement();
    // NTSC rates say on FrameRate whether the timecode drops frames (P2
    // writes the timecode with colons either way; readers such as Adobe's
    // put the semicolon back from the flag).
    xml.writeStartElement("FrameRate");
    if (clip.fpsDen == 1001)
        xml.writeAttribute("DropFrameFlag", clip.startTimecode.contains(';') ? "true" : "false");
    xml.writeCharacters(rateName(clip));
    xml.writeEndElement();
    xml.writeTextElement("StartTimecode", QString(clip.startTimecode).replace(';', ':'));
    xml.writeTextElement("StartBinaryGroup", "00000000");
    xml.writeTextElement("AspectRatio", "16:9");
    index("VideoIndex", videoPath(root, clip.name));
    xml.writeEndElement();
    for (int c = 0; c < audioChannels; ++c) {
        xml.writeStartElement("Audio");
        xml.writeTextElement("AudioFormat", "MXF");
        xml.writeTextElement("SamplingRate", "48000");
        xml.writeTextElement("BitsPerSample", QString::number(clip.bitsPerSample));
        index("AudioIndex", audioPath(root, clip.name, c));
        xml.writeEndElement();
    }
    xml.writeEndElement(); // EssenceList
    xml.writeStartElement("ClipMetadata");
    xml.writeTextElement("UserClipName", clip.userName);
    xml.writeStartElement("Access");
    xml.writeTextElement("Creator", "Premiercro");
    xml.writeTextElement("CreationDate", clip.created.toString(Qt::ISODate));
    xml.writeTextElement("LastUpdateDate", clip.created.toString(Qt::ISODate));
    xml.writeEndElement();
    xml.writeStartElement("Device");
    xml.writeTextElement("Manufacturer", "Premiercro");
    xml.writeTextElement("ModelName", "P2 Movie export");
    xml.writeEndElement();
    xml.writeEndElement(); // ClipMetadata
    xml.writeEndElement(); // ClipContent
    xml.writeEndElement(); // P2Main
    xml.writeEndDocument();
    return out;
}

bool finish(const QString &root, const Clip &clip, int audioChannels, QString *error)
{
    QSaveFile file(root + "/CONTENTS/CLIP/" + clip.name + ".XML");
    if (!file.open(QIODevice::WriteOnly) || file.write(clipXml(root, clip, audioChannels)) < 0 || !file.commit()) {
        *error = QCoreApplication::translate("Exporter", "Couldn't write the P2 clip file.");
        return false;
    }
    // The card's thumbnail: the first frame, 80 × 60.
    QProcess ffmpeg;
    ffmpeg.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-y", "-i", videoPath(root, clip.name), "-frames:v", "1", "-vf",
                            "scale=80:60", "-pix_fmt", "bgr24", root + "/CONTENTS/ICON/" + clip.name + ".BMP"});
    ffmpeg.waitForFinished(60'000);
    return true;
}

}
