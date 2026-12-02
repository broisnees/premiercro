#include "captionexport.h"

#include <QDateTime>
#include <QHash>
#include <QUuid>
#include <QXmlStreamWriter>

#include <algorithm>
#include <cmath>
#include <map>

namespace captionexport {

QStringList formats() { return {"srt", "vtt", "xml", "scc", "mcc", "stl"}; }

QString extension(const QString &format) { return formats().contains(format) ? format : QString("srt"); }

namespace {

QString clockStamp(double seconds, QChar separator)
{
    const qint64 ms = std::llround(std::max(0.0, seconds) * 1000);
    return QString("%1:%2:%3%4%5").arg(ms / 3'600'000, 2, 10, QChar('0')).arg(ms / 60'000 % 60, 2, 10, QChar('0'))
        .arg(ms / 1000 % 60, 2, 10, QChar('0')).arg(separator).arg(ms % 1000, 3, 10, QChar('0'));
}

// Timecode for frame `frame` counted at `fps`, drop-frame when asked (and
// the rate is 29.97 or 59.94).
QString timecode(qint64 frame, double fps, bool dropFrame)
{
    const int nominal = int(std::lround(fps));
    const bool drop = dropFrame && (nominal == 30 || nominal == 60) && std::abs(fps - nominal) > 0.001;
    if (drop) {
        const qint64 dropped = nominal / 15; // 2 at 29.97, 4 at 59.94
        const qint64 perTen = nominal * 600 - dropped * 9;
        const qint64 perMinute = nominal * 60 - dropped;
        const qint64 tens = frame / perTen, rest = frame % perTen;
        frame += dropped * 9 * tens + (rest > dropped ? dropped * ((rest - dropped) / perMinute) : 0);
    }
    const qint64 ff = frame % nominal, total = frame / nominal;
    return QString("%1:%2:%3%4%5").arg(total / 3600, 2, 10, QChar('0')).arg(total / 60 % 60, 2, 10, QChar('0'))
        .arg(total % 60, 2, 10, QChar('0')).arg(drop ? ';' : ':').arg(ff, 2, 10, QChar('0'));
}

QVector<Cue> sorted(QVector<Cue> cues)
{
    std::stable_sort(cues.begin(), cues.end(), [](const Cue &a, const Cue &b) { return a.start < b.start; });
    cues.erase(std::remove_if(cues.begin(), cues.end(), [](const Cue &c) { return c.end <= c.start || c.text.trimmed().isEmpty(); }),
               cues.end());
    return cues;
}

QByteArray srt(const QVector<Cue> &cues)
{
    QString out;
    int index = 1;
    for (const Cue &c : cues)
        out += QString("%1\n%2 --> %3\n%4\n\n").arg(index++).arg(clockStamp(c.start, ','), clockStamp(c.end, ','), c.text.trimmed());
    return out.toUtf8();
}

QByteArray vtt(const QVector<Cue> &cues)
{
    QString out = "WEBVTT\n\n";
    for (const Cue &c : cues) {
        QString text = c.text.trimmed();
        text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;");
        out += QString("%1 --> %2 line:85% align:center\n%3\n\n").arg(clockStamp(c.start, '.'), clockStamp(c.end, '.'), text);
    }
    return out.toUtf8();
}

// W3C Timed Text (TTML1), bottom centered, one <p> a caption.
QByteArray ttml(const QVector<Cue> &cues, const QString &title)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml.writeStartElement("tt");
    xml.writeDefaultNamespace("http://www.w3.org/ns/ttml");
    xml.writeNamespace("http://www.w3.org/ns/ttml#styling", "tts");
    xml.writeNamespace("http://www.w3.org/ns/ttml#metadata", "ttm");
    xml.writeAttribute("xml:lang", "en");
    xml.writeStartElement("head");
    xml.writeStartElement("metadata");
    xml.writeTextElement("http://www.w3.org/ns/ttml#metadata", "title", title);
    xml.writeEndElement();
    xml.writeStartElement("styling");
    xml.writeEmptyElement("style");
    xml.writeAttribute("xml:id", "caption");
    xml.writeAttribute("http://www.w3.org/ns/ttml#styling", "textAlign", "center");
    xml.writeAttribute("http://www.w3.org/ns/ttml#styling", "color", "white");
    xml.writeAttribute("http://www.w3.org/ns/ttml#styling", "backgroundColor", "black");
    xml.writeAttribute("http://www.w3.org/ns/ttml#styling", "fontFamily", "proportionalSansSerif");
    xml.writeEndElement();
    xml.writeStartElement("layout");
    xml.writeEmptyElement("region");
    xml.writeAttribute("xml:id", "bottom");
    xml.writeAttribute("http://www.w3.org/ns/ttml#styling", "origin", "10% 75%");
    xml.writeAttribute("http://www.w3.org/ns/ttml#styling", "extent", "80% 20%");
    xml.writeAttribute("http://www.w3.org/ns/ttml#styling", "displayAlign", "after");
    xml.writeEndElement();
    xml.writeEndElement(); // head
    xml.writeStartElement("body");
    xml.writeAttribute("style", "caption");
    xml.writeAttribute("region", "bottom");
    xml.writeStartElement("div");
    for (const Cue &c : cues) {
        xml.writeStartElement("p");
        xml.writeAttribute("begin", clockStamp(c.start, '.'));
        xml.writeAttribute("end", clockStamp(c.end, '.'));
        const QStringList lines = c.text.trimmed().split('\n');
        for (int i = 0; i < lines.size(); ++i) {
            if (i > 0)
                xml.writeEmptyElement("br");
            xml.writeCharacters(lines[i].trimmed());
        }
        xml.writeEndElement();
    }
    xml.writeEndDocument();
    return bytes;
}

// ---- CEA-608 ------------------------------------------------------------------------

// The 608 basic set is ASCII but for a few code points that hold accented
// letters; the special set (0x11 0x30..0x3f) holds a few more.
const QHash<QChar, quint8> &basicExceptions()
{
    static const QHash<QChar, quint8> map{{QChar(0xe1), 0x2a}, {QChar(0xe9), 0x5c}, {QChar(0xed), 0x5e}, {QChar(0xf3), 0x5f},
                                          {QChar(0xfa), 0x60}, {QChar(0xe7), 0x7b}, {QChar(0xf7), 0x7c}, {QChar(0xd1), 0x7d},
                                          {QChar(0xf1), 0x7e}, {QChar(0x2588), 0x7f}};
    return map;
}

const QHash<QChar, quint8> &specials()
{
    static const QHash<QChar, quint8> map{{QChar(0xae), 0x30}, {QChar(0xb0), 0x31}, {QChar(0xbd), 0x32}, {QChar(0xbf), 0x33},
                                          {QChar(0x2122), 0x34}, {QChar(0xa2), 0x35}, {QChar(0xa3), 0x36}, {QChar(0x266a), 0x37},
                                          {QChar(0xe0), 0x38}, {QChar(0xe8), 0x3a}, {QChar(0xe2), 0x3b}, {QChar(0xea), 0x3c},
                                          {QChar(0xee), 0x3d}, {QChar(0xf4), 0x3e}, {QChar(0xfb), 0x3f}};
    return map;
}

// The ASCII points the basic set gave to accented letters.
bool reserved608(char c) { return QByteArray("*\\^_`{|}~").contains(c); }

using Word = quint16;
Word word(quint8 a, quint8 b) { return Word(parity(a) << 8 | parity(b)); }

// A caption's character words, with special characters as control pairs.
QVector<Word> textWords(const QString &line)
{
    QVector<Word> words;
    QByteArray pending;
    auto flush = [&](bool pad) {
        while (pending.size() >= 2) {
            words.append(word(quint8(pending[0]), quint8(pending[1])));
            pending.remove(0, 2);
        }
        if (pad && pending.size() == 1) {
            words.append(Word(parity(quint8(pending[0])) << 8 | 0x80));
            pending.clear();
        }
    };
    for (const QChar ch : line) {
        if (basicExceptions().contains(ch)) {
            pending.append(char(basicExceptions().value(ch)));
        } else if (specials().contains(ch)) {
            flush(true);
            words.append(word(0x11, specials().value(ch)));
        } else if (ch.unicode() >= 0x20 && ch.unicode() < 0x7f) {
            const char c = char(ch.unicode());
            pending.append(reserved608(c) ? ' ' : c);
        } else {
            // Letters with marks 608 lacks lose the mark; anything else is a space.
            const QString base = QString(ch).normalized(QString::NormalizationForm_D);
            const QChar first = base.isEmpty() ? QChar(' ') : base.front();
            pending.append(first.unicode() >= 0x20 && first.unicode() < 0x7f && !reserved608(char(first.unicode())) ? char(first.unicode()) : ' ');
        }
        flush(false);
    }
    flush(true);
    return words;
}

// Preamble address code for `row` (1..15), indented `indent` columns in
// steps of four; the remainder goes in a tab offset.
QVector<Word> preamble(int row, int indent)
{
    static const quint8 first[16] = {0, 0x11, 0x11, 0x12, 0x12, 0x15, 0x15, 0x16, 0x16, 0x17, 0x17, 0x10, 0x13, 0x13, 0x14, 0x14};
    // Rows 1-10 pair up (odd rows take 0x40..), 11 is alone, then 12-15
    // pair up (even rows take 0x40..).
    const bool low = row <= 10 ? row % 2 == 1 : row == 11 ? true : row % 2 == 0;
    const int step = qBound(0, indent / 4, 7);
    QVector<Word> words{word(first[qBound(1, row, 15)], quint8((low ? 0x50 : 0x70) + step * 2))};
    words.append(words.back());
    if (const int tab = indent - step * 4; tab > 0) {
        words.append(word(0x17, quint8(0x20 + tab)));
        words.append(words.back());
    }
    return words;
}

Word control(quint8 code) { return word(0x14, code); }

// One caption, pop-on: Resume Caption Loading, Erase Non-displayed Memory,
// each line placed and written, then End Of Caption to show it.
QVector<Word> popOn(const QString &text)
{
    QVector<Word> words{control(0x20), control(0x20), control(0x2e), control(0x2e)};
    const QStringList lines = wrap608(text);
    for (int i = 0; i < lines.size(); ++i) {
        const int row = 15 - (int(lines.size()) - 1 - i);
        words += preamble(row, (32 - int(lines[i].size())) / 2);
        words += textWords(lines[i]);
    }
    words.append(control(0x2f));
    words.append(control(0x2f));
    return words;
}

// The 608 stream as words in 29.97 fps timeline. Pop-on loads into memory
// that isn't shown, so each caption is loaded while the one before it is
// still up, ending with End Of Caption on its start; Erase Displayed Memory
// clears the screen at a caption's end when nothing follows straight on.
std::map<qint64, Word> stream608(const QVector<Cue> &cues)
{
    constexpr double rate = 30000.0 / 1001;
    std::map<qint64, Word> timeline;
    qint64 free = 0;        // loading starts after the last End Of Caption
    qint64 lastErase = -1;  // and must end after the last Erase Displayed Memory
    for (int i = 0; i < cues.size(); ++i) {
        const QVector<Word> words = popOn(cues[i].text);
        const qint64 start = std::llround(cues[i].start * rate);
        const qint64 end = std::llround(cues[i].end * rate);
        // Fill backwards from the start, around anything already placed.
        const qint64 last = std::max({start, lastErase + 2, free + qint64(words.size()) - 1});
        QVector<qint64> places;
        for (qint64 s = last; s >= free && places.size() < words.size(); --s)
            if (!timeline.count(s))
                places.prepend(s);
        // Not enough room before it: everything goes in order from `free`.
        if (places.size() < words.size() || places.back() != last || places[places.size() - 2] != last - 1) {
            places.clear();
            for (qint64 s = free; places.size() < words.size(); ++s)
                if (!timeline.count(s) && s > lastErase)
                    places.append(s);
        }
        for (int w = 0; w < words.size(); ++w)
            timeline[places[w]] = words[w];
        free = places.back() + 1;
        const bool followed = i + 1 < cues.size() && std::llround(cues[i + 1].start * rate) <= end;
        if (!followed) {
            qint64 clear = std::max(free, end);
            while (timeline.count(clear) || timeline.count(clear + 1))
                ++clear;
            timeline[clear] = control(0x2c);
            timeline[clear + 1] = control(0x2c);
            lastErase = clear + 1;
        }
    }
    return timeline;
}

QByteArray scc(const QVector<Cue> &cues, bool dropFrame)
{
    constexpr double rate = 30000.0 / 1001;
    QString out = "Scenarist_SCC V1.0\n";
    const std::map<qint64, Word> timeline = stream608(cues);
    qint64 previous = -2;
    QStringList line;
    qint64 lineStart = 0;
    auto flush = [&] {
        if (!line.isEmpty())
            out += "\n" + timecode(lineStart, rate, dropFrame) + "\t" + line.join(' ') + "\n";
        line.clear();
    };
    for (const auto &[slot, w] : timeline) {
        if (slot != previous + 1) {
            flush();
            lineStart = slot;
        }
        line.append(QString("%1").arg(w, 4, 16, QChar('0')));
        previous = slot;
    }
    flush();
    return out.toLatin1();
}

// MacCaption: one SMPTE 334 ANC packet a frame carrying a CEA-708 caption
// data packet, with the 608 bytes in its field 1 timeline.
QByteArray mcc(const QVector<Cue> &cues, double fps, bool dropFrame)
{
    constexpr double rate608 = 30000.0 / 1001;
    struct RateCode { double fps; int code; int count; QString name; };
    static const RateCode codes[] = {{23.976, 1, 25, "24"}, {24, 2, 25, "24"}, {25, 3, 24, "25"}, {29.97, 4, 20, "30"},
                                     {30, 5, 20, "30"},     {50, 6, 12, "50"}, {59.94, 7, 10, "60"}, {60, 8, 10, "60"}};
    const RateCode *code = &codes[3];
    for (const RateCode &c : codes)
        if (std::abs(c.fps - fps) < 0.01)
            code = &c;
    const bool drop = dropFrame && (code->code == 4 || code->code == 7);
    const std::map<qint64, Word> timeline = stream608(cues);
    const qint64 lastSlot = timeline.empty() ? 0 : timeline.rbegin()->first;
    const qint64 frames = qint64(std::ceil((lastSlot + 1) / rate608 * fps)) + 1;

    QString out = "File Format=MacCaption_MCC V1.0\n\n"
                  "///////////////////////////////////////////////////////////////////////////////////\n"
                  "// Computer Prompting and Captioning Company\n"
                  "// Ancillary Data Packet Transfer File\n"
                  "//\n"
                  "// Permission to generate this format is granted provided that\n"
                  "//   1. This ANC Transfer file format is used on an as-is basis and no warranty is given, and\n"
                  "//   2. This entire descriptive information text is included in a generated .mcc file.\n"
                  "//\n"
                  "// General file format:\n"
                  "//   HH:MM:SS:FF(tab)[Hexadecimal ANC data in groups of 2 characters]\n"
                  "//     Hexadecimal data starts with the Ancillary Data Packet DID (Data ID defined in S291M)\n"
                  "//       and concludes with the Check Sum following the User Data Words.\n"
                  "//     Each time code line must contain at most one complete ancillary data packet.\n"
                  "//     To transfer additional ANC Data successive lines may contain identical time code.\n"
                  "//     Time Code Rate=[24, 25, 30, 30DF, 50, 60]\n"
                  "//\n"
                  "//   ANC data bytes may be represented by one ASCII character according to the following schema:\n"
                  "//     G  FAh 00h 00h\n"
                  "//     H  2 x (FAh 00h 00h)\n"
                  "//     I  3 x (FAh 00h 00h)\n"
                  "//     J  4 x (FAh 00h 00h)\n"
                  "//     K  5 x (FAh 00h 00h)\n"
                  "//     L  6 x (FAh 00h 00h)\n"
                  "//     M  7 x (FAh 00h 00h)\n"
                  "//     N  8 x (FAh 00h 00h)\n"
                  "//     O  9 x (FAh 00h 00h)\n"
                  "//     P  FBh 80h 80h\n"
                  "//     Q  FCh 80h 80h\n"
                  "//     R  FDh 80h 80h\n"
                  "//     S  96h 69h\n"
                  "//     T  61h 01h\n"
                  "//     U  E1h 00h 00h 00h\n"
                  "//     Z  00h\n"
                  "//\n"
                  "///////////////////////////////////////////////////////////////////////////////////\n\n";
    const QDateTime now = QDateTime::currentDateTime();
    out += "UUID=" + QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper() + "\n";
    out += "Creation Program=Premiercro\n";
    out += "Creation Date=" + now.toString("dddd, MMMM d, yyyy") + "\n";
    out += "Creation Time=" + now.toString("HH:mm:ss") + "\n";
    out += "Time Code Rate=" + code->name + (drop ? "DF" : "") + "\n\n";

    double carry = 0;
    qint64 slot = 0;
    for (qint64 f = 0; f < frames; ++f) {
        // 608 runs at 29.97 pairs a second whatever the video rate.
        carry += rate608 / fps;
        int pairs = int(carry);
        carry -= pairs;
        QByteArray cdp;
        cdp += char(0x96);
        cdp += char(0x69);
        cdp += char(0); // length, filled in below
        cdp += char(code->code << 4 | 0x0f);
        cdp += char(0x43); // cc_data present, caption service active
        cdp += char(f >> 8 & 0xff);
        cdp += char(f & 0xff);
        cdp += char(0x72);
        cdp += char(0xe0 | code->count);
        for (int i = 0; i < code->count; ++i) {
            if (i < pairs) {
                const auto it = timeline.find(slot + i);
                const Word w = it == timeline.end() ? Word(0x8080) : it->second;
                cdp += char(0xfc);
                cdp += char(w >> 8);
                cdp += char(w & 0xff);
            } else if (i == pairs && i < code->count) {
                cdp += char(0xf9); // field 2, empty
                cdp += char(0x80);
                cdp += char(0x80);
            } else {
                cdp += char(0xfa);
                cdp += char(0x00);
                cdp += char(0x00);
            }
        }
        slot += pairs;
        cdp += char(0x74);
        cdp += char(f >> 8 & 0xff);
        cdp += char(f & 0xff);
        cdp[2] = char(cdp.size() + 1);
        quint8 sum = 0;
        for (char c : cdp)
            sum = quint8(sum + quint8(c));
        cdp += char(quint8(256 - sum));
        QByteArray packet;
        packet += char(0x61);
        packet += char(0x01);
        packet += char(cdp.size());
        packet += cdp;
        quint8 check = 0;
        for (char c : packet)
            check = quint8(check + quint8(c));
        packet += char(check);
        out += timecode(f, fps, drop) + "\t" + QString::fromLatin1(packet.toHex().toUpper()) + "\n";
    }
    return out.toLatin1();
}

// ---- EBU N19 STL -----------------------------------------------------------------

// ISO 6937: plain ASCII, accented letters as a diacritic byte before the letter.
QByteArray iso6937(const QString &text)
{
    static const QHash<ushort, char> marks{{0x300, char(0xc1)}, {0x301, char(0xc2)}, {0x302, char(0xc3)}, {0x303, char(0xc4)},
                                           {0x304, char(0xc5)}, {0x306, char(0xc6)}, {0x307, char(0xc7)}, {0x308, char(0xc8)},
                                           {0x30a, char(0xca)}, {0x327, char(0xcb)}, {0x30b, char(0xcd)}, {0x328, char(0xce)},
                                           {0x30c, char(0xcf)}};
    QByteArray out;
    for (const QChar ch : text) {
        if (ch.unicode() < 0x80) {
            out += char(ch.unicode());
            continue;
        }
        const QString d = QString(ch).normalized(QString::NormalizationForm_D);
        if (d.size() == 2 && d[0].unicode() < 0x80 && marks.contains(d[1].unicode())) {
            out += marks.value(d[1].unicode());
            out += char(d[0].unicode());
        } else {
            out += d.isEmpty() || d[0].unicode() >= 0x80 ? '?' : char(d[0].unicode());
        }
    }
    return out;
}

void field(QByteArray &block, int offset, int size, const QByteArray &value, char fill = ' ')
{
    QByteArray v = value.left(size);
    v.append(QByteArray(size - v.size(), fill));
    block.replace(offset, size, v);
}

QByteArray stl(const QVector<Cue> &cues, double fps, const QString &title)
{
    const int rate = std::lround(fps) == 30 ? 30 : 25;
    const QByteArray date = QDate::currentDate().toString("yyMMdd").toLatin1();
    QByteArray gsi(1024, ' ');
    field(gsi, 0, 3, "850");
    field(gsi, 3, 8, rate == 25 ? "STL25.01" : "STL30.01");
    field(gsi, 11, 1, "0"); // open subtitling
    field(gsi, 12, 2, "00"); // Latin, ISO 6937
    field(gsi, 14, 2, "09"); // English
    field(gsi, 16, 32, iso6937(title));
    field(gsi, 48, 32, iso6937(title));
    field(gsi, 224, 6, date);
    field(gsi, 230, 6, date);
    field(gsi, 236, 2, "00");
    field(gsi, 238, 5, QByteArray::number(qMin<qsizetype>(cues.size(), 99999)).rightJustified(5, '0'));
    field(gsi, 243, 5, QByteArray::number(qMin<qsizetype>(cues.size(), 99999)).rightJustified(5, '0'));
    field(gsi, 248, 3, "001");
    field(gsi, 251, 2, "40");
    field(gsi, 253, 2, "23");
    field(gsi, 255, 1, "1");
    field(gsi, 256, 8, "00000000");
    field(gsi, 264, 8, "00000000");
    field(gsi, 272, 1, "1");
    field(gsi, 273, 1, "1");
    field(gsi, 274, 3, "USA");
    field(gsi, 277, 32, "Premiercro");

    QByteArray out = gsi;
    int number = 0;
    for (const Cue &c : cues) {
        QByteArray tti(128, char(0x8f));
        auto stamp = [&](int offset, double seconds) {
            const qint64 frames = std::llround(seconds * rate);
            tti[offset] = char(frames / rate / 3600);
            tti[offset + 1] = char(frames / rate / 60 % 60);
            tti[offset + 2] = char(frames / rate % 60);
            tti[offset + 3] = char(frames % rate);
        };
        tti[0] = 0;                        // subtitle group
        tti[1] = char(number & 0xff);      // subtitle number, little-endian
        tti[2] = char(number >> 8 & 0xff);
        tti[3] = char(0xff);               // last extension block
        tti[4] = 0;                        // not cumulative
        stamp(5, c.start);
        stamp(9, c.end);
        const QStringList lines = wrap608(c.text).mid(0, 2);
        tti[13] = char(22 - 2 * (lines.size() - 1)); // vertical position, rows from the top
        tti[14] = 2;                       // centered
        tti[15] = 0;                       // subtitle data
        QByteArray text;
        for (int i = 0; i < lines.size(); ++i) {
            if (i > 0)
                text += char(0x8a);
            text += iso6937(lines[i]);
        }
        tti.replace(16, qMin<qsizetype>(text.size(), 112), text.left(112));
        out += tti;
        ++number;
    }
    return out;
}

}

quint8 parity(quint8 byte)
{
    byte &= 0x7f;
    int ones = 0;
    for (int i = 0; i < 7; ++i)
        ones += byte >> i & 1;
    return ones % 2 == 0 ? quint8(byte | 0x80) : byte;
}

QByteArray sccBytes(const QString &text)
{
    QByteArray out;
    for (Word w : textWords(text)) {
        out += char(w >> 8);
        out += char(w & 0xff);
    }
    return out;
}

QStringList wrap608(const QString &text)
{
    QStringList lines;
    for (const QString &paragraph : text.trimmed().split('\n')) {
        QString line;
        for (const QString &w : paragraph.simplified().split(' ', Qt::SkipEmptyParts)) {
            QString piece = w;
            while (piece.size() > 32) {
                if (!line.isEmpty())
                    lines.append(line);
                lines.append(piece.left(32));
                piece = piece.mid(32);
                line.clear();
            }
            if (line.isEmpty())
                line = piece;
            else if (line.size() + 1 + piece.size() <= 32)
                line += " " + piece;
            else {
                lines.append(line);
                line = piece;
            }
        }
        if (!line.isEmpty())
            lines.append(line);
    }
    // Four rows at most; the last ones win, as they're what's read last.
    return lines.mid(qMax<qsizetype>(0, lines.size() - 4));
}

QByteArray write(const QString &format, const QVector<Cue> &input, double fps, bool dropFrame, const QString &title)
{
    const QVector<Cue> cues = sorted(input);
    if (format == "vtt")
        return vtt(cues);
    if (format == "xml")
        return ttml(cues, title);
    if (format == "scc")
        return scc(cues, dropFrame);
    if (format == "mcc")
        return mcc(cues, fps, dropFrame);
    if (format == "stl")
        return stl(cues, fps, title);
    return srt(cues);
}

}
