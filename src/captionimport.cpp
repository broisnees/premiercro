#include "captionimport.h"

#include <QMap>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>

namespace captionimport {

using captionexport::Cue;

namespace {

QVector<Cue> tidy(QVector<Cue> cues)
{
    for (Cue &c : cues)
        c.text = c.text.trimmed();
    cues.erase(std::remove_if(cues.begin(), cues.end(), [](const Cue &c) { return c.end <= c.start || c.text.isEmpty(); }), cues.end());
    std::stable_sort(cues.begin(), cues.end(), [](const Cue &a, const Cue &b) { return a.start < b.start; });
    return cues;
}

// SubRip and WebVTT: numbered or not, hours optional (WebVTT), cue
// settings after the times ignored, and inline tags (<i>, <c.x>, <v Name>) dropped.
QVector<Cue> textCues(const QByteArray &data)
{
    static const QRegularExpression timing(
        "(?:(\\d+):)?(\\d{1,2}):(\\d{1,2})[,.](\\d{1,3})\\s*-->\\s*(?:(\\d+):)?(\\d{1,2}):(\\d{1,2})[,.](\\d{1,3})");
    static const QRegularExpression tags("<[^>]*>");
    auto seconds = [](const QRegularExpressionMatch &m, int first) {
        return m.captured(first).toDouble() * 3600 + m.captured(first + 1).toDouble() * 60 + m.captured(first + 2).toDouble()
             + m.captured(first + 3).leftJustified(3, '0').left(3).toDouble() / 1000;
    };
    QString text = QString::fromUtf8(data);
    if (text.startsWith(QChar(0xfeff)))
        text.remove(0, 1);
    text.replace("\r\n", "\n").replace('\r', '\n');
    QVector<Cue> cues;
    for (const QString &block : text.split(QRegularExpression("\\n\\s*\\n"), Qt::SkipEmptyParts)) {
        const QStringList lines = block.trimmed().split('\n');
        for (int i = 0; i < lines.size(); ++i) {
            const QRegularExpressionMatch m = timing.match(lines[i]);
            if (!m.hasMatch())
                continue;
            QString body = lines.mid(i + 1).join('\n');
            body.remove(tags);
            body.replace("&amp;", "&").replace("&lt;", "<").replace("&gt;", ">").replace("&nbsp;", " ");
            cues.append({seconds(m, 1), seconds(m, 5), body});
            break;
        }
    }
    return cues;
}

// TTML time expressions: clock time (with frames or a fraction) or an
// offset in h, m, s, ms, f or t.
double ttmlTime(const QString &value, double frameRate, double tickRate, bool *ok)
{
    *ok = true;
    const QString v = value.trimmed();
    static const QRegularExpression clock("^(\\d+):(\\d{2}):(\\d{2})(?:([.:])(\\d+)(?:\\.(\\d+))?)?$");
    static const QRegularExpression offset("^([\\d.]+)(h|ms|m|s|f|t)$");
    if (const auto m = clock.match(v); m.hasMatch()) {
        double t = m.captured(1).toDouble() * 3600 + m.captured(2).toDouble() * 60 + m.captured(3).toDouble();
        if (m.captured(4) == ".")
            t += ("0." + m.captured(5)).toDouble();
        else if (m.captured(4) == ":")
            t += m.captured(5).toDouble() / frameRate;
        return t;
    }
    if (const auto m = offset.match(v); m.hasMatch()) {
        const double n = m.captured(1).toDouble();
        const QString unit = m.captured(2);
        return unit == "h" ? n * 3600 : unit == "m" ? n * 60 : unit == "s" ? n : unit == "ms" ? n / 1000 : unit == "f" ? n / frameRate : n / tickRate;
    }
    *ok = false;
    return 0;
}

QVector<Cue> ttml(const QByteArray &data)
{
    QXmlStreamReader xml(data);
    double frameRate = 30, tickRate = 1;
    QVector<Cue> cues;
    Cue current;
    int depth = 0; // inside a <p>
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            const QString name = xml.name().toString();
            const QXmlStreamAttributes attributes = xml.attributes();
            if (name == "tt") {
                for (const QXmlStreamAttribute &a : attributes) {
                    if (a.name() == QLatin1String("frameRate"))
                        frameRate = qMax(1.0, a.value().toDouble());
                    else if (a.name() == QLatin1String("frameRateMultiplier")) {
                        const QStringList parts = a.value().toString().split(' ', Qt::SkipEmptyParts);
                        if (parts.size() == 2 && parts[1].toDouble() > 0)
                            frameRate *= parts[0].toDouble() / parts[1].toDouble();
                    } else if (a.name() == QLatin1String("tickRate"))
                        tickRate = qMax(1.0, a.value().toDouble());
                }
            } else if (name == "p" && depth == 0) {
                bool okBegin = false, okEnd = false, okDur = false;
                current = {};
                current.start = ttmlTime(attributes.value("begin").toString(), frameRate, tickRate, &okBegin);
                current.end = ttmlTime(attributes.value("end").toString(), frameRate, tickRate, &okEnd);
                const double dur = ttmlTime(attributes.value("dur").toString(), frameRate, tickRate, &okDur);
                if (!okEnd && okDur)
                    current.end = current.start + dur;
                if (!okBegin)
                    current.end = -1; // dropped
                depth = 1;
            } else if (depth > 0) {
                if (name == "br")
                    current.text += '\n';
                ++depth;
            }
        } else if (xml.isEndElement() && depth > 0) {
            if (--depth == 0)
                cues.append(current);
        } else if (xml.isCharacters() && depth > 0) {
            current.text += xml.text().toString().simplified().isEmpty() && xml.isWhitespace() ? QString() : xml.text().toString();
        }
    }
    for (Cue &c : cues) {
        QStringList lines = c.text.split('\n');
        for (QString &line : lines)
            line = line.simplified();
        c.text = lines.join('\n');
    }
    return cues;
}

// Timecode to seconds: drop-frame when it says so (';' or '.'), at 29.97
// for SCC; `fps` the nominal rate.
double timecodeSeconds(const QString &tc, double fps, bool forceDrop = false)
{
    static const QRegularExpression pattern("^(\\d+):(\\d+):(\\d+)([:;.,])(\\d+)$");
    const auto m = pattern.match(tc.trimmed());
    if (!m.hasMatch())
        return -1;
    const qint64 nominal = qMax<qint64>(1, std::llround(fps));
    const qint64 h = m.captured(1).toLongLong(), mm = m.captured(2).toLongLong(), s = m.captured(3).toLongLong(),
                 f = m.captured(5).toLongLong();
    qint64 frames = ((h * 60 + mm) * 60 + s) * nominal + f;
    const bool drop = forceDrop || m.captured(4) == ";" || m.captured(4) == ".";
    if (drop && (nominal == 30 || nominal == 60)) {
        const qint64 minutes = h * 60 + mm, dropped = nominal / 15;
        frames -= dropped * (minutes - minutes / 10);
    }
    const bool ntsc = nominal == 30 || nominal == 60 || nominal == 24;
    return double(frames) / (ntsc && std::abs(fps - nominal) > 0.001 ? nominal * 1000.0 / 1001 : fps);
}

QVector<Cue> scc(const QByteArray &data)
{
    QVector<Pair> pairs;
    for (const QString &line : QString::fromLatin1(data).split(QRegularExpression("[\\r\\n]+"), Qt::SkipEmptyParts)) {
        const QStringList parts = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
        if (parts.size() < 2)
            continue;
        const double start = timecodeSeconds(parts[0], 30000.0 / 1001);
        if (start < 0)
            continue;
        for (int i = 1; i < parts.size(); ++i) {
            bool ok = false;
            const uint word = parts[i].toUInt(&ok, 16);
            if (ok && parts[i].size() == 4)
                pairs.append({start + (i - 1) * 1001.0 / 30000, quint8(word >> 8), quint8(word & 0xff)});
        }
    }
    return decode608(pairs);
}

// MacCaption: ANC packets with a CEA-708 CDP each, letters standing for
// runs of common bytes; field 1 608 pairs go to the 608 decoder.
QVector<Cue> mcc(const QByteArray &data)
{
    double fps = 30000.0 / 1001;
    bool drop = false;
    QVector<Pair> pairs;
    static const QHash<QChar, QByteArray> runs = [] {
        QHash<QChar, QByteArray> map;
        const QByteArray fa = QByteArray::fromHex("FA0000");
        for (int n = 1; n <= 9; ++n)
            map.insert(QChar('G' + n - 1), fa.repeated(n));
        map.insert('P', QByteArray::fromHex("FB8080"));
        map.insert('Q', QByteArray::fromHex("FC8080"));
        map.insert('R', QByteArray::fromHex("FD8080"));
        map.insert('S', QByteArray::fromHex("9669"));
        map.insert('T', QByteArray::fromHex("6101"));
        map.insert('U', QByteArray::fromHex("E1000000"));
        map.insert('Z', QByteArray::fromHex("00"));
        return map;
    }();
    for (const QString &raw : QString::fromLatin1(data).split(QRegularExpression("[\\r\\n]+"), Qt::SkipEmptyParts)) {
        const QString line = raw.trimmed();
        if (line.startsWith("Time Code Rate=")) {
            const QString rate = line.mid(15).trimmed();
            drop = rate.endsWith("DF");
            const int nominal = rate.left(2).toInt();
            fps = nominal == 30 || nominal == 60 ? nominal * 1000.0 / 1001 : (nominal > 0 ? nominal : fps);
            if (!drop && (nominal == 30 || nominal == 60))
                fps = nominal * 1000.0 / 1001; // MCC's 30 is 29.97 non-drop in practice
            continue;
        }
        const int tab = int(line.indexOf('\t'));
        if (tab < 0 || line.startsWith("//"))
            continue;
        const double at = timecodeSeconds(line.left(tab), fps, drop);
        if (at < 0)
            continue;
        QByteArray bytes;
        QString hex;
        for (const QChar c : line.mid(tab + 1).trimmed()) {
            if (runs.contains(c)) {
                bytes += QByteArray::fromHex(hex.toLatin1());
                hex.clear();
                bytes += runs.value(c);
            } else if (c.isLetterOrNumber()) {
                hex += c;
            }
        }
        bytes += QByteArray::fromHex(hex.toLatin1());
        // DID 61, SDID 01, count, then the CDP: 96 69 length rate flags seq seq.
        if (bytes.size() < 12 || quint8(bytes[0]) != 0x61 || quint8(bytes[1]) != 0x01 || quint8(bytes[3]) != 0x96 || quint8(bytes[4]) != 0x69)
            continue;
        int pos = 3 + 7;
        if (pos < bytes.size() && quint8(bytes[pos]) == 0x71)
            pos += 5;
        if (pos + 1 >= bytes.size() || quint8(bytes[pos]) != 0x72)
            continue;
        const int count = quint8(bytes[pos + 1]) & 0x1f;
        pos += 2;
        for (int i = 0; i < count && pos + 2 < bytes.size(); ++i, pos += 3) {
            const quint8 marker = quint8(bytes[pos]);
            if ((marker & 0x04) && (marker & 0x03) == 0)
                pairs.append({at, quint8(bytes[pos + 1]), quint8(bytes[pos + 2])});
        }
    }
    return decode608(pairs);
}

// EBU N19: a 1024-byte GSI block (its frame rate and start of programme),
// then 128-byte TTI blocks; extension blocks carry on a subtitle's text.
QVector<Cue> stl(const QByteArray &data)
{
    if (data.size() < 1024)
        return {};
    const QByteArray dfc = data.mid(3, 8);
    const double fps = dfc.startsWith("STL30") ? 30 : dfc.startsWith("STL24") ? 24 : 25;
    const QByteArray tcp = data.mid(256, 8);
    double programme = 0;
    if (tcp.size() == 8 && std::all_of(tcp.begin(), tcp.end(), [](char c) { return c >= '0' && c <= '9'; }))
        programme = tcp.mid(0, 2).toInt() * 3600 + tcp.mid(2, 2).toInt() * 60 + tcp.mid(4, 2).toInt() + tcp.mid(6, 2).toInt() / fps;
    static const QHash<quint8, ushort> marks{{0xc1, 0x300}, {0xc2, 0x301}, {0xc3, 0x302}, {0xc4, 0x303}, {0xc5, 0x304},
                                             {0xc6, 0x306}, {0xc7, 0x307}, {0xc8, 0x308}, {0xca, 0x30a}, {0xcb, 0x327},
                                             {0xcd, 0x30b}, {0xce, 0x328}, {0xcf, 0x30c}};
    QVector<Cue> cues;
    int lastNumber = -1;
    for (qsizetype offset = 1024; offset + 128 <= data.size(); offset += 128) {
        const auto *b = reinterpret_cast<const quint8 *>(data.constData() + offset);
        if (b[3] == 0xfe || b[15] == 1) // user data, or a comment
            continue;
        const int number = b[1] | b[2] << 8;
        const auto stamp = [&](int at) { return b[at] * 3600.0 + b[at + 1] * 60.0 + b[at + 2] + b[at + 3] / fps; };
        QString text;
        ushort pendingMark = 0;
        for (int i = 16; i < 128; ++i) {
            const quint8 c = b[i];
            if (c == 0x8f)
                break;
            if (c == 0x8a) {
                if (!text.endsWith('\n'))
                    text += '\n';
            } else if (marks.contains(c)) {
                pendingMark = marks.value(c);
            } else if (c >= 0x20 && c < 0x7f) {
                QString ch = QString(QChar(c));
                if (pendingMark)
                    ch = (ch + QChar(pendingMark)).normalized(QString::NormalizationForm_C);
                pendingMark = 0;
                text += ch;
            } else if (c < 0x20 && !text.isEmpty() && !text.endsWith(' ') && !text.endsWith('\n')) {
                text += ' '; // teletext colour and box codes show as spaces
            }
        }
        if (number == lastNumber && !cues.isEmpty()) {
            cues.back().text += text;
        } else {
            cues.append({stamp(5) - programme, stamp(9) - programme, text});
            lastNumber = number;
        }
    }
    QStringList lines;
    for (Cue &c : cues) {
        lines = c.text.split('\n');
        for (QString &line : lines)
            line = line.simplified();
        lines.removeAll(QString());
        c.text = lines.join('\n');
    }
    return cues;
}

// The 608 basic set's accented letters, and the special set.
QChar basic608(quint8 c)
{
    switch (c) {
    case 0x2a: return QChar(0xe1);
    case 0x5c: return QChar(0xe9);
    case 0x5e: return QChar(0xed);
    case 0x5f: return QChar(0xf3);
    case 0x60: return QChar(0xfa);
    case 0x7b: return QChar(0xe7);
    case 0x7c: return QChar(0xf7);
    case 0x7d: return QChar(0xd1);
    case 0x7e: return QChar(0xf1);
    case 0x7f: return QChar(0x2588);
    default: return QChar(c);
    }
}

QChar special608(quint8 c)
{
    static const ushort table[16] = {0xae, 0xb0, 0xbd, 0xbf, 0x2122, 0xa2, 0xa3, 0x266a, 0xe0, 0x20, 0xe8, 0xe2, 0xea, 0xee, 0xf4, 0xfb};
    return QChar(table[c & 0x0f]);
}

} // namespace

QVector<Cue> decode608(const QVector<Pair> &pairs)
{
    enum Mode { PopOn, RollUp, PaintOn };
    Mode mode = PopOn;
    int rollRows = 2;
    QMap<int, QString> displayed, buffer;
    int row = 15;
    double shownAt = -1;
    quint16 lastControl = 0;
    QVector<Cue> cues;
    auto textOf = [](const QMap<int, QString> &rows) {
        QStringList lines;
        for (const QString &line : rows)
            if (!line.trimmed().isEmpty())
                lines.append(line.simplified());
        return lines.join('\n');
    };
    // What's on screen ends now; a new showing starts if anything's left.
    auto close = [&](double now) {
        const QString text = textOf(displayed);
        if (shownAt >= 0 && !text.isEmpty() && now > shownAt)
            cues.append({shownAt, now, text});
        shownAt = -1;
    };
    auto target = [&]() -> QMap<int, QString> & { return mode == PopOn ? buffer : displayed; };
    auto put = [&](double now, QChar ch) {
        if (mode != PopOn && shownAt < 0)
            shownAt = now;
        target()[row] += ch;
    };

    for (const Pair &p : pairs) {
        const quint8 a = p.a & 0x7f, b = p.b & 0x7f;
        if (a == 0 && b == 0)
            continue;
        if (a >= 0x10 && a <= 0x1f) {
            const quint16 code = quint16(a << 8 | b);
            // Control codes come twice for safety; the repeat does nothing.
            if (code == lastControl) {
                lastControl = 0;
                continue;
            }
            lastControl = code;
            if (a & 0x08) // channel 2
                continue;
            if ((a == 0x14 || a == 0x15) && b >= 0x20 && b <= 0x2f) {
                switch (b) {
                case 0x20: mode = PopOn; break;
                case 0x21: if (!target()[row].isEmpty()) target()[row].chop(1); break;
                case 0x25: case 0x26: case 0x27:
                    if (mode != RollUp) {
                        close(p.time);
                        displayed.clear();
                    }
                    mode = RollUp;
                    rollRows = b - 0x23;
                    row = 15;
                    break;
                case 0x29: mode = PaintOn; break;
                case 0x2c: close(p.time); displayed.clear(); break;
                case 0x2d:
                    if (mode == RollUp) {
                        close(p.time);
                        QMap<int, QString> rolled;
                        for (auto it = displayed.begin(); it != displayed.end(); ++it)
                            if (it.key() - 1 > row - rollRows)
                                rolled.insert(it.key() - 1, it.value());
                        displayed = rolled;
                        if (!textOf(displayed).isEmpty())
                            shownAt = p.time;
                    }
                    break;
                case 0x2e: buffer.clear(); break;
                case 0x2f:
                    close(p.time);
                    std::swap(displayed, buffer);
                    mode = PopOn;
                    if (!textOf(displayed).isEmpty())
                        shownAt = p.time;
                    break;
                default: break;
                }
            } else if (a == 0x11 && b >= 0x30 && b <= 0x3f) {
                put(p.time, special608(b));
            } else if (a == 0x11 && b >= 0x20 && b <= 0x2f) {
                put(p.time, ' '); // a mid-row style change takes a space
            } else if ((a == 0x12 || a == 0x13) && b >= 0x20 && b <= 0x3f) {
                // Extended characters replace the standard one sent before them.
                if (!target()[row].isEmpty())
                    target()[row].chop(1);
                static const QString extended = QString::fromUtf8(
                    "ÁÉÓÚÜü‘¡*'—©℠•“”ÀÂÇÈÊËëÎÏïÔÙùÛ«»"
                    "ÃãÍÌìÒòÕõ{}\\^_|~ÄäÖöß¥¤¦ÅåØø┌┐└┘");
                const int index = (a == 0x13 ? 32 : 0) + (b - 0x20);
                if (index < extended.size())
                    put(p.time, extended[index]);
            } else if (b >= 0x40 && b <= 0x7f && a <= 0x17) {
                // A preamble address: which row the text goes on.
                static const int base[8] = {11, 1, 3, 12, 14, 5, 7, 9};
                const int next = a == 0x10 ? 11 : base[a & 7] + ((b & 0x20) ? 1 : 0);
                if (mode == RollUp) {
                    // Roll-up text moves to the new base row.
                    if (next != row) {
                        QMap<int, QString> moved;
                        for (auto it = displayed.begin(); it != displayed.end(); ++it)
                            moved.insert(it.key() - row + next, it.value());
                        displayed = moved;
                    }
                } else if (target().contains(next) == false) {
                    target()[next] = QString();
                }
                row = next;
            }
            continue;
        }
        lastControl = 0;
        if (a >= 0x20)
            put(p.time, basic608(a));
        if (b >= 0x20)
            put(p.time, basic608(b));
    }
    if (!pairs.isEmpty())
        close(pairs.back().time + 2);
    return tidy(cues);
}

QString detect(const QString &fileName, const QByteArray &data)
{
    const QString suffix = fileName.section('.', -1).toLower();
    if (data.startsWith("Scenarist_SCC"))
        return "scc";
    if (data.startsWith("File Format=MacCaption_MCC"))
        return "mcc";
    if (data.size() >= 1024 && data.mid(3, 3) == "STL")
        return "stl";
    const QByteArray head = data.left(512).trimmed();
    if (head.startsWith("WEBVTT") || head.startsWith("\xEF\xBB\xBFWEBVTT"))
        return "vtt";
    if (head.startsWith("<?xml") || head.startsWith("<tt"))
        return "xml";
    if (suffix == "dfxp" || suffix == "ttml")
        return "xml";
    if (QStringList{"srt", "vtt", "xml", "scc", "mcc", "stl"}.contains(suffix))
        return suffix;
    return data.contains("-->") ? "srt" : QString();
}

QVector<Cue> read(const QByteArray &data, const QString &format)
{
    if (format == "srt" || format == "vtt")
        return tidy(textCues(data));
    if (format == "xml")
        return tidy(ttml(data));
    if (format == "scc")
        return scc(data);
    if (format == "mcc")
        return mcc(data);
    if (format == "stl")
        return tidy(stl(data));
    return {};
}

}
