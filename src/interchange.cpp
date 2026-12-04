#include "interchange.h"

#include "transitions.h"

#include "mediainfo.h"

#include <QFileInfo>
#include <QSet>
#include <QUrl>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <algorithm>
#include <cmath>
#include <functional>

namespace interchange {

namespace {

// Premiere's own (English) names; the legacy one-way wipes are its Wipe.
QString transitionName(const QString &type)
{
    if (type.startsWith("wipe"))
        return "Wipe";
    const transitions::Info *info = transitions::find(type);
    return info ? QString::fromLatin1(info->name) : QStringLiteral("Cross Dissolve");
}

QString clipName(const Clip &clip)
{
    if (!clip.name.isEmpty())
        return clip.name;
    return clip.path.isEmpty() ? clip.kind : QFileInfo(clip.path).fileName();
}

// Frames of a clip's source available at the sequence rate, or -1 when it
// has no end (stills, titles, generated items).
qint64 sourceLength(const TimelineState &state, const Clip &clip)
{
    if (clip.sourceUs < 0)
        return -1;
    return state.usToFrames(clip.sourceUs);
}

// ---- EDL ----------------------------------------------------------------------------

struct EdlEvent {
    QString channel;  // V, A, A2
    const Clip *clip = nullptr;
    qint64 recordIn = 0, recordOut = 0;
    qint64 sourceIn = 0, sourceOut = 0;
    qint64 dissolve = 0;          // frames of a dissolve into this event
    qint64 previousSourceOut = 0; // the outgoing clip's source at the dissolve start
    const Clip *previous = nullptr;
};

}

QString edl(const QString &title, const TimelineState &state, int videoTrack)
{
    const bool drop = state.usesDropFrame();
    // Drop-frame sequences write HH:MM:SS;FF, as their timecode reads.
    auto tc = [&](qint64 frame) { return state.timecode(qMax<qint64>(0, frame)); };
    if (!state.validTrack(videoTrack) || !state.tracks[videoTrack].video)
        videoTrack = state.trackOfKind(true, 1);
    const int audio1 = state.trackOfKind(false, 1), audio2 = state.trackOfKind(false, 2);

    QVector<EdlEvent> events;
    auto collect = [&](int track, const QString &channel, bool dissolves) {
        if (!state.validTrack(track))
            return;
        QVector<const Clip *> list;
        for (const int index : state.clipsOnTrack(track))
            if (state.clips[index].enabled)
                list.append(&state.clips[index]);
        std::sort(list.begin(), list.end(), [](const Clip *a, const Clip *b) { return a->start < b->start; });
        for (int i = 0; i < list.size(); ++i) {
            const Clip *clip = list[i];
            EdlEvent event;
            event.channel = channel;
            event.clip = clip;
            event.recordIn = clip->start;
            event.recordOut = clip->end();
            event.sourceIn = qint64(std::floor(clip->sourceAt(double(clip->reverse ? clip->end() - 1 : clip->start))));
            event.sourceOut = event.sourceIn + qint64(std::llround(clip->duration * clip->speed));
            // A dissolve centered on a cut between two touching clips: the
            // incoming event starts half its length early, the outgoing one
            // ends there.
            const Clip *before = i > 0 ? list[i - 1] : nullptr;
            const qint64 length = dissolves && before && before->end() == clip->start ? qMin(clip->transIn, clip->duration) : 0;
            if (length > 0 && clip->transInType != "dipBlack" && clip->transInType != "dipWhite") {
                const qint64 half = length / 2;
                event.dissolve = length;
                event.previous = before;
                event.recordIn -= half;
                event.sourceIn -= qint64(std::llround(half * clip->speed));
                EdlEvent &last = events.last();
                last.recordOut -= half;
                last.sourceOut -= qint64(std::llround(half * before->speed));
                event.previousSourceOut = last.sourceOut;
            }
            events.append(event);
        }
    };
    collect(videoTrack, "V", true);
    collect(audio1, "A", false);
    collect(audio2, "A2", false);

    QString out;
    out += "TITLE: " + title.left(70) + "\n";
    out += QString("FCM: %1\n").arg(drop ? "DROP FRAME" : "NON-DROP FRAME");
    int number = 0;
    for (EdlEvent &e : events) {
        // Without a handle before the media's first frame the source starts
        // at 0; its out follows the record length either way, so both
        // sides of an event always last as long.
        e.sourceIn = qMax<qint64>(0, e.sourceIn);
        e.sourceOut = e.sourceIn + qint64(std::llround((e.recordOut - e.recordIn) * e.clip->speed));
        ++number;
        const QString num = QString("%1").arg(number, 3, 10, QChar('0'));
        const QString reel = e.clip->kind == "media" ? "AX" : e.clip->kind == "black" ? "BL" : "AX";
        out += "\n";
        // CMX 3600 columns: event, reel (8), channel (5), transition (4)
        // and its length (3), then source and record in and out.
        auto line = [&](const QString &kind, const QString &length, qint64 a, qint64 b, qint64 c, qint64 d) {
            return QString("%1  %2 %3 %4 %5 %6 %7 %8 %9\n")
                .arg(num, reel.leftJustified(8), e.channel.leftJustified(5), kind.leftJustified(4), length.leftJustified(3),
                     tc(a), tc(b), tc(c), tc(d));
        };
        if (e.dissolve > 0 && e.previous) {
            // Two lines: a zero-length cut on the outgoing source, then the
            // dissolve to the incoming one over its length.
            out += line("C", "", e.previousSourceOut, e.previousSourceOut, e.recordIn, e.recordIn);
            out += line("D", QString("%1").arg(e.dissolve, 3, 10, QChar('0')), e.sourceIn, e.sourceOut, e.recordIn, e.recordOut);
            out += "* FROM CLIP NAME: " + clipName(*e.previous) + "\n";
            out += "* TO CLIP NAME: " + clipName(*e.clip) + "\n";
        } else {
            out += line("C", "", e.sourceIn, e.sourceOut, e.recordIn, e.recordOut);
            out += "* FROM CLIP NAME: " + clipName(*e.clip) + "\n";
        }
        if (!e.clip->path.isEmpty())
            out += "* SOURCE FILE: " + e.clip->path + "\n";
        if (std::abs(e.clip->speed - 1) > 1e-6 || e.clip->reverse) {
            // M2: reel, speed in source frames per second (negative reverses), first source frame.
            const double rate = (e.clip->reverse ? -1 : 1) * e.clip->speed * std::llround(state.fps());
            out += QString("M2   %1       %2                %3\n")
                       .arg(reel.leftJustified(8), QString::number(rate, 'f', 1).rightJustified(5), tc(e.sourceIn));
        }
    }
    return out;
}

// ---- Final Cut Pro XML ------------------------------------------------------------------

namespace {

struct XmlWriter {
    const SequenceSet &set;
    const QHash<int, QString> &names;
    QXmlStreamWriter xml;
    QString text;
    QHash<QString, QString> fileIds;   // path -> file-N
    QSet<int> writtenSequences;
    int nextClip = 1;

    XmlWriter(const SequenceSet &s, const QHash<int, QString> &n) : set(s), names(n), xml(&text) {}

    void rate(const TimelineState &state)
    {
        xml.writeStartElement("rate");
        xml.writeTextElement("timebase", QString::number(std::llround(state.fps())));
        xml.writeTextElement("ntsc", state.fpsDen == 1001 ? "TRUE" : "FALSE");
        xml.writeEndElement();
    }

    void file(const TimelineState &state, const Clip &clip)
    {
        const QString known = fileIds.value(clip.path);
        if (!known.isEmpty()) {
            xml.writeStartElement("file");
            xml.writeAttribute("id", known);
            xml.writeEndElement();
            return;
        }
        const QString id = QString("file-%1").arg(fileIds.size() + 1);
        fileIds.insert(clip.path, id);
        const MediaInfo info = MediaInfo::probe(clip.path);
        xml.writeStartElement("file");
        xml.writeAttribute("id", id);
        xml.writeTextElement("name", QFileInfo(clip.path).fileName());
        xml.writeTextElement("pathurl", QUrl::fromLocalFile(clip.path).toString(QUrl::FullyEncoded).replace("file:///", "file://localhost/"));
        rate(state);
        if (info.valid && info.durationUs > 0)
            xml.writeTextElement("duration", QString::number(state.usToFrames(info.durationUs)));
        xml.writeStartElement("media");
        if (info.hasVideo) {
            xml.writeStartElement("video");
            xml.writeStartElement("samplecharacteristics");
            rate(state);
            xml.writeTextElement("width", QString::number(info.width));
            xml.writeTextElement("height", QString::number(info.height));
            xml.writeEndElement();
            xml.writeEndElement();
        }
        if (info.hasAudio) {
            xml.writeStartElement("audio");
            xml.writeStartElement("samplecharacteristics");
            xml.writeTextElement("depth", "16");
            xml.writeTextElement("samplerate", QString::number(info.sampleRate > 0 ? info.sampleRate : 48000));
            xml.writeEndElement();
            xml.writeTextElement("channelcount", QString::number(qMax(1, info.channels)));
            xml.writeEndElement();
        }
        xml.writeEndElement(); // media
        xml.writeEndElement(); // file
    }

    void speedFilter(const Clip &clip)
    {
        if (std::abs(clip.speed - 1) < 1e-6 && !clip.reverse)
            return;
        xml.writeStartElement("filter");
        xml.writeStartElement("effect");
        xml.writeTextElement("name", "Time Remap");
        xml.writeTextElement("effectid", "timeremap");
        xml.writeTextElement("effectcategory", "motion");
        xml.writeTextElement("effecttype", "motion");
        xml.writeTextElement("mediatype", "video");
        auto parameter = [&](const QString &id, const QString &value) {
            xml.writeStartElement("parameter");
            xml.writeTextElement("parameterid", id);
            xml.writeTextElement("name", id);
            xml.writeTextElement("value", value);
            xml.writeEndElement();
        };
        parameter("variablespeed", "0");
        parameter("speed", QString::number(clip.speed * 100, 'f', 2));
        parameter("reverse", clip.reverse ? "TRUE" : "FALSE");
        parameter("frameblending", clip.interpolation == 1 ? "TRUE" : "FALSE");
        xml.writeEndElement();
        xml.writeEndElement();
    }

    void transition(const TimelineState &state, const Clip &clip, bool video)
    {
        const qint64 length = qMin(clip.transIn, clip.duration);
        const bool neighbor = state.adjacentBefore(clip) != nullptr;
        const qint64 from = neighbor ? clip.start - length / 2 : clip.start;
        xml.writeStartElement("transitionitem");
        rate(state);
        xml.writeTextElement("start", QString::number(from));
        xml.writeTextElement("end", QString::number(from + length));
        xml.writeTextElement("alignment", neighbor ? "center" : "start-black");
        xml.writeStartElement("effect");
        xml.writeTextElement("name", transitionName(clip.transInType));
        xml.writeTextElement("effectid", transitionName(clip.transInType));
        xml.writeTextElement("effectcategory", video ? "Dissolve" : "Crossfade");
        xml.writeTextElement("effecttype", "transition");
        xml.writeTextElement("mediatype", video ? "video" : "audio");
        xml.writeEndElement();
        xml.writeEndElement();
    }

    void outTransition(const TimelineState &state, const Clip &clip, bool video)
    {
        // A fade at a free tail: the clip goes to black.
        const qint64 length = qMin(clip.transOut, clip.duration);
        xml.writeStartElement("transitionitem");
        rate(state);
        xml.writeTextElement("start", QString::number(clip.end() - length));
        xml.writeTextElement("end", QString::number(clip.end()));
        xml.writeTextElement("alignment", "end-black");
        xml.writeStartElement("effect");
        xml.writeTextElement("name", transitionName(clip.transOutType));
        xml.writeTextElement("effectid", transitionName(clip.transOutType));
        xml.writeTextElement("effectcategory", video ? "Dissolve" : "Crossfade");
        xml.writeTextElement("effecttype", "transition");
        xml.writeTextElement("mediatype", video ? "video" : "audio");
        xml.writeEndElement();
        xml.writeEndElement();
    }

    void sequence(int id)
    {
        const TimelineState *state = set.find(id);
        if (!state)
            return;
        xml.writeStartElement("sequence");
        xml.writeAttribute("id", QString("sequence-%1").arg(id));
        if (writtenSequences.contains(id)) {
            xml.writeEndElement();
            return;
        }
        writtenSequences.insert(id);
        xml.writeTextElement("name", names.value(id, QString("Sequence %1").arg(id)));
        xml.writeTextElement("duration", QString::number(state->duration()));
        rate(*state);
        xml.writeStartElement("timecode");
        rate(*state);
        xml.writeTextElement("string", state->timecode(0));
        xml.writeTextElement("frame", "0");
        xml.writeTextElement("displayformat", state->usesDropFrame() ? "DF" : "NDF");
        xml.writeEndElement();

        // Clip ids first, so links can name clips on any track.
        QHash<int, QString> ids;
        QHash<int, QPair<int, int>> places; // clip id -> track number (1-based) and clip index (1-based)
        QVector<QVector<const Clip *>> videoTracks, audioTracks;
        for (const int track : state->displayOrder()) {
            QVector<const Clip *> list;
            for (const int index : state->clipsOnTrack(track))
                list.append(&state->clips[index]);
            std::sort(list.begin(), list.end(), [](const Clip *a, const Clip *b) { return a->start < b->start; });
            (state->tracks[track].video ? videoTracks : audioTracks).append(list);
        }
        // displayOrder runs top to bottom; xmeml counts video tracks from V1 up.
        std::reverse(videoTracks.begin(), videoTracks.end());
        auto number = [&](QVector<QVector<const Clip *>> &tracks) {
            for (int t = 0; t < tracks.size(); ++t)
                for (int c = 0; c < tracks[t].size(); ++c) {
                    ids.insert(tracks[t][c]->id, QString("clipitem-%1").arg(nextClip++));
                    places.insert(tracks[t][c]->id, {t + 1, c + 1});
                }
        };
        number(videoTracks);
        number(audioTracks);

        xml.writeStartElement("media");
        auto writeTracks = [&](const QVector<QVector<const Clip *>> &tracks, bool video) {
            for (const QVector<const Clip *> &list : tracks) {
                xml.writeStartElement("track");
                for (const Clip *clip : list) {
                    if (clip->transIn > 0)
                        transition(*state, *clip, video);
                    const bool generated = clip->kind != "media" && clip->kind != "sequence";
                    xml.writeStartElement(generated ? "generatoritem" : "clipitem");
                    xml.writeAttribute("id", ids.value(clip->id));
                    xml.writeTextElement("name", clipName(*clip));
                    xml.writeTextElement("enabled", clip->enabled ? "TRUE" : "FALSE");
                    const qint64 length = sourceLength(*state, *clip);
                    xml.writeTextElement("duration", QString::number(length >= 0 ? length : clip->duration));
                    rate(*state);
                    // Edges inside a transition are -1, as Final Cut writes them.
                    const bool headInside = clip->transIn > 0 && state->adjacentBefore(*clip);
                    const bool tailInside = clip->transOut > 0 && state->adjacentAfter(*clip);
                    xml.writeTextElement("start", QString::number(headInside ? -1 : clip->start));
                    xml.writeTextElement("end", QString::number(tailInside ? -1 : clip->end()));
                    const qint64 in = qint64(std::floor(clip->sourceAt(double(clip->reverse ? clip->end() - 1 : clip->start))));
                    xml.writeTextElement("in", QString::number(in));
                    xml.writeTextElement("out", QString::number(in + std::llround(clip->duration * clip->speed)));
                    if (clip->kind == "media") {
                        file(*state, *clip);
                        if (!video) {
                            xml.writeStartElement("sourcetrack");
                            xml.writeTextElement("mediatype", "audio");
                            xml.writeTextElement("trackindex", "1");
                            xml.writeEndElement();
                        }
                    } else if (clip->kind == "sequence") {
                        sequence(clip->sequenceId);
                    } else {
                        xml.writeStartElement("effect");
                        xml.writeTextElement("name", clipName(*clip));
                        xml.writeTextElement("effectid", clip->kind == "title" ? "Text" : clip->kind == "matte" ? "Color" : "Slug");
                        xml.writeTextElement("effectcategory", clip->kind == "title" ? "Text" : "Matte");
                        xml.writeTextElement("effecttype", "generator");
                        xml.writeTextElement("mediatype", "video");
                        xml.writeEndElement();
                    }
                    if (video)
                        speedFilter(*clip);
                    if (clip->link != 0) {
                        for (const Clip &other : state->clips) {
                            if (other.link != clip->link)
                                continue;
                            xml.writeStartElement("link");
                            xml.writeTextElement("linkclipref", ids.value(other.id));
                            xml.writeTextElement("mediatype", other.video ? "video" : "audio");
                            xml.writeTextElement("trackindex", QString::number(places.value(other.id).first));
                            xml.writeTextElement("clipindex", QString::number(places.value(other.id).second));
                            xml.writeEndElement();
                        }
                    }
                    xml.writeEndElement();
                    if (clip->transOut > 0 && !state->adjacentAfter(*clip))
                        outTransition(*state, *clip, video);
                }
                xml.writeTextElement("enabled", "TRUE");
                xml.writeTextElement("locked", "FALSE");
                xml.writeEndElement();
            }
        };
        xml.writeStartElement("video");
        xml.writeStartElement("format");
        xml.writeStartElement("samplecharacteristics");
        rate(*state);
        xml.writeTextElement("width", QString::number(state->width));
        xml.writeTextElement("height", QString::number(state->height));
        xml.writeTextElement("pixelaspectratio", "square");
        xml.writeEndElement();
        xml.writeEndElement();
        writeTracks(videoTracks, true);
        xml.writeEndElement();
        xml.writeStartElement("audio");
        xml.writeTextElement("numOutputChannels", "2");
        xml.writeStartElement("format");
        xml.writeStartElement("samplecharacteristics");
        xml.writeTextElement("depth", "16");
        xml.writeTextElement("samplerate", QString::number(state->sampleRate()));
        xml.writeEndElement();
        xml.writeEndElement();
        writeTracks(audioTracks, false);
        xml.writeEndElement();
        xml.writeEndElement(); // media

        for (const Marker &marker : state->markers) {
            xml.writeStartElement("marker");
            xml.writeTextElement("name", marker.name);
            xml.writeTextElement("comment", marker.comment);
            xml.writeTextElement("in", QString::number(marker.frame));
            xml.writeTextElement("out", QString::number(marker.duration > 0 ? marker.frame + marker.duration : -1));
            xml.writeEndElement();
        }
        xml.writeEndElement(); // sequence
    }
};

QString escapeCsv(const QString &text)
{
    if (!text.contains(',') && !text.contains('"') && !text.contains('\n'))
        return text;
    return '"' + QString(text).replace('"', "\"\"") + '"';
}

}

QString fcpXml(const SequenceSet &set, int root, const QHash<int, QString> &names)
{
    XmlWriter writer(set, names);
    writer.xml.setAutoFormatting(true);
    writer.xml.setAutoFormattingIndent(2);
    writer.xml.writeStartDocument();
    writer.xml.writeDTD("<!DOCTYPE xmeml>");
    writer.xml.writeStartElement("xmeml");
    writer.xml.writeAttribute("version", "4");
    writer.sequence(root);
    writer.xml.writeEndElement();
    writer.xml.writeEndDocument();
    return writer.text;
}

QString markersCsv(const TimelineState &state)
{
    QString out = "Marker Name,Description,In,Out,Duration,Marker Type\n";
    for (const Marker &marker : state.markers)
        out += QStringList{escapeCsv(marker.name), escapeCsv(marker.comment), state.timecode(marker.frame),
                           state.timecode(marker.frame + marker.duration), state.timecode(marker.duration),
                           escapeCsv(marker.type.isEmpty() ? "Comment" : marker.type)}
                   .join(',')
             + "\n";
    return out;
}

QString markersHtml(const QString &title, const TimelineState &state)
{
    QString rows;
    for (const Marker &marker : state.markers)
        rows += QString("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td><td>%6</td></tr>\n")
                    .arg(marker.name.toHtmlEscaped(), marker.comment.toHtmlEscaped(), state.timecode(marker.frame),
                         state.timecode(marker.frame + marker.duration), state.timecode(marker.duration),
                         (marker.type.isEmpty() ? QString("Comment") : marker.type).toHtmlEscaped());
    return QString("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>%1</title>\n"
                   "<style>body{font-family:sans-serif}table{border-collapse:collapse}"
                   "td,th{border:1px solid #999;padding:4px 8px;text-align:left}</style></head>\n"
                   "<body><h1>%1</h1>\n<table>\n<tr><th>Marker Name</th><th>Description</th><th>In</th><th>Out</th>"
                   "<th>Duration</th><th>Marker Type</th></tr>\n%2</table></body></html>\n")
        .arg(title.toHtmlEscaped(), rows);
}

// ---- Import ------------------------------------------------------------------

qint64 timecodeFrames(const QString &timecode, double fps)
{
    const QStringList parts = timecode.trimmed().split(QRegularExpression("[:;.]"));
    if (parts.size() != 4)
        return -1;
    const qint64 h = parts[0].toLongLong(), m = parts[1].toLongLong(), sec = parts[2].toLongLong(), f = parts[3].toLongLong();
    const int base = int(std::llround(fps > 0 ? fps : 30));
    qint64 frames = ((h * 60 + m) * 60 + sec) * base + f;
    // Drop frame: two frame numbers (four at 59.94) skipped each minute
    // but every tenth.
    if (timecode.contains(';') && (base == 30 || base == 60)) {
        const qint64 drop = base == 30 ? 2 : 4;
        const qint64 minutes = h * 60 + m;
        frames -= drop * (minutes - minutes / 10);
    }
    return frames;
}

Imported parseEdl(const QString &text, double fps)
{
    Imported out;
    static const QRegularExpression event(
        R"(^\s*(\d{1,6})\s+(\S+)\s+(\S+)\s+(C|D|W\d+|K\S*)\s+(\d{1,3}\s+)?(\d\d[:;.]\d\d[:;.]\d\d[:;.]\d\d)\s+(\d\d[:;.]\d\d[:;.]\d\d[:;.]\d\d)\s+(\d\d[:;.]\d\d[:;.]\d\d[:;.]\d\d)\s+(\d\d[:;.]\d\d[:;.]\d\d[:;.]\d\d))");
    static const QRegularExpression m2(R"(^\s*M2\s+(\S+)\s+(-?[\d.]+)\s+)");
    QVector<int> lastEvent; // the placements the newest event line made
    for (const QString &raw : text.split('\n')) {
        const QString line = raw.trimmed();
        if (line.startsWith("TITLE:")) {
            out.title = line.mid(6).trimmed();
            continue;
        }
        if (line.startsWith('*')) {
            const QString body = line.mid(1).trimmed();
            auto value = [&](const QString &key) { return body.mid(key.size()).trimmed(); };
            for (const int i : std::as_const(lastEvent)) {
                Placement &p = out.clips[i];
                if (body.startsWith("FROM CLIP NAME:", Qt::CaseInsensitive) && p.transIn == 0)
                    p.name = value("FROM CLIP NAME:");
                else if (body.startsWith("TO CLIP NAME:", Qt::CaseInsensitive))
                    p.name = value("TO CLIP NAME:");
                else if (body.startsWith("SOURCE FILE:", Qt::CaseInsensitive))
                    p.path = value("SOURCE FILE:");
            }
            continue;
        }
        if (const auto match = m2.match(line); match.hasMatch()) {
            const double rate = match.captured(2).toDouble();
            for (const int i : std::as_const(lastEvent))
                if (out.clips[i].reel == match.captured(1) && fps > 0 && rate != 0)
                    out.clips[i].speed = std::abs(rate) / std::llround(fps);
            continue;
        }
        const auto match = event.match(line);
        if (!match.hasMatch())
            continue;
        const QString channel = match.captured(3).toUpper();
        const QString kind = match.captured(4).toUpper();
        Placement p;
        p.reel = match.captured(2);
        p.sourceIn = timecodeFrames(match.captured(6), fps);
        p.sourceOut = timecodeFrames(match.captured(7), fps);
        p.recordIn = timecodeFrames(match.captured(8), fps);
        p.recordOut = timecodeFrames(match.captured(9), fps);
        // A zero-length cut is the outgoing side of the dissolve that follows.
        if (p.recordOut <= p.recordIn) {
            lastEvent.clear();
            continue;
        }
        const qint64 dissolve = kind == "D" ? match.captured(5).trimmed().toLongLong() : 0;
        if (p.reel == "BL" || p.reel == "BLK" || p.reel == "BLACK") {
            lastEvent.clear();
            continue;
        }
        lastEvent.clear();
        auto add = [&](bool video, int track) {
            Placement q = p;
            q.video = video;
            q.track = track;
            q.transIn = video ? dissolve : 0;
            out.clips.append(q);
            lastEvent.append(int(out.clips.size()) - 1);
        };
        // V, A, A2, A3..., B (picture and sound), AA (two sound tracks),
        // AA/V, A/V, A2/V.
        const QStringList parts = channel.split('/');
        for (const QString &part : parts) {
            if (part == "V")
                add(true, 1);
            else if (part == "B")
                add(true, 1), add(false, 1);
            else if (part == "AA")
                add(false, 1), add(false, 2);
            else if (part == "A")
                add(false, 1);
            else if (part.startsWith('A') && part.mid(1).toInt() > 0)
                add(false, part.mid(1).toInt());
        }
    }
    if (out.clips.isEmpty()) {
        out.error = QObject::tr("No events in this EDL.");
        return out;
    }
    // Record times start at the first event's hour.
    qint64 first = out.clips.first().recordIn;
    for (const Placement &p : std::as_const(out.clips))
        first = qMin(first, p.recordIn);
    const qint64 hour = qint64(std::llround(fps > 0 ? fps : 30)) * 3600;
    const qint64 origin = first / hour * hour;
    for (Placement &p : out.clips) {
        p.recordIn -= origin;
        p.recordOut -= origin;
        // A dissolve centered on the cut: the cut is half its length in,
        // where the outgoing clip (the one ending at this event's start on
        // the same track) gets its frames back.
        if (p.transIn > 0) {
            const qint64 half = p.transIn / 2;
            for (Placement &q : out.clips)
                if (&q != &p && q.video == p.video && q.track == p.track && q.recordOut == p.recordIn) {
                    q.recordOut += half;
                    q.sourceOut += qint64(std::llround(half * q.speed));
                }
            p.recordIn += half;
            p.sourceIn += qint64(std::llround(half * p.speed));
        }
    }
    return out;
}

Imported parseFcpXml(const QByteArray &bytes)
{
    Imported out;
    QXmlStreamReader xml(bytes);
    QHash<QString, QString> files; // file id -> path
    QHash<QString, QString> fileNames;
    bool inSequence = false, done = false;
    int depth = 0, sequenceDepth = -1;
    bool video = true;
    int track = 0;
    // The open clip item and the transition before it.
    struct Item { Placement p; qint64 start = 0, end = 0; QString fileId; bool open = false; int depth = 0; } item;
    int transitionDepth = -1;
    qint64 lastTransitionStart = -1, lastTransitionEnd = -1;
    QVector<Item> items;
    QStringList path;
    while (!xml.atEnd() && !done) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) {
            ++depth;
            const QString name = xml.name().toString();
            path.append(name);
            if (name == "sequence" && sequenceDepth < 0) {
                inSequence = true;
                sequenceDepth = depth;
                continue;
            }
            if (!inSequence)
                continue;
            // The sequence's own media and tracks (not a clip's file's, nor a
            // nested sequence's inside a clip).
            if (!item.open && name == "video" && path.size() >= 2 && path[path.size() - 2] == "media")
                video = true, track = 0;
            else if (!item.open && name == "audio" && path.size() >= 2 && path[path.size() - 2] == "media")
                video = false, track = 0;
            else if (!item.open && name == "track" && path.size() >= 2 && (path[path.size() - 2] == "video" || path[path.size() - 2] == "audio"))
                ++track;
            else if (name == "clipitem" && !item.open) {
                item = Item();
                item.open = true;
                item.depth = depth;
                item.p.video = video;
                item.p.track = track;
            } else if (name == "transitionitem" && !item.open) {
                lastTransitionStart = lastTransitionEnd = -1;
                transitionDepth = depth;
            } else if (name == "file" && item.open && depth == item.depth + 1) {
                const QString id = xml.attributes().value("id").toString();
                item.fileId = id;
            } else if (name == "timebase" && out.fps <= 0) {
                out.fps = xml.readElementText().toDouble();
                --depth;
                path.removeLast();
            } else if ((item.open && (depth == item.depth + 1 || depth == item.depth + 2)) || (transitionDepth > 0 && depth == transitionDepth + 1)) {
                const QString parent = path.size() >= 2 ? path[path.size() - 2] : QString();
                const bool own = (parent == "clipitem" && item.open && depth == item.depth + 1)
                              || (parent == "file" && item.open && depth == item.depth + 2)
                              || (parent == "transitionitem" && depth == transitionDepth + 1);
                if (own) {
                    const QString text = xml.readElementText(QXmlStreamReader::SkipChildElements);
                    --depth;
                    path.removeLast();
                    if (parent == "transitionitem") {
                        if (name == "start") lastTransitionStart = text.toLongLong();
                        else if (name == "end") lastTransitionEnd = text.toLongLong();
                    } else if (parent == "clipitem") {
                        if (name == "name") item.p.name = text;
                        else if (name == "start") item.start = text.toLongLong();
                        else if (name == "end") item.end = text.toLongLong();
                        else if (name == "in") item.p.sourceIn = text.toLongLong();
                        else if (name == "out") item.p.sourceOut = text.toLongLong();
                    } else if (parent == "file" && item.open) {
                        if (name == "pathurl") {
                            QString local = QUrl(text).toLocalFile();
                            if (local.isEmpty())
                                local = QUrl::fromPercentEncoding(text.toUtf8()).replace("file://localhost", "");
                            files.insert(item.fileId, local);
                        } else if (name == "name") {
                            fileNames.insert(item.fileId, text);
                        }
                    }
                }
            }
        } else if (token == QXmlStreamReader::EndElement) {
            const QString name = xml.name().toString();
            if (name == "transitionitem" && depth == transitionDepth)
                transitionDepth = -1;
            if (name == "clipitem" && item.open && depth == item.depth) {
                // -1 edges sit inside a transition: the cut is its middle.
                if (item.start < 0 && lastTransitionStart >= 0) {
                    item.start = (lastTransitionStart + lastTransitionEnd) / 2;
                    item.p.transIn = lastTransitionEnd - lastTransitionStart;
                } else if (lastTransitionEnd >= 0 && lastTransitionStart == item.start) {
                    item.p.transIn = lastTransitionEnd - lastTransitionStart; // from black
                }
                item.open = false;
                items.append(item);
                lastTransitionStart = lastTransitionEnd = -1;
            }
            if (name == "sequence" && depth == sequenceDepth)
                done = true;
            --depth;
            if (!path.isEmpty())
                path.removeLast();
        }
    }
    if (xml.hasError() && items.isEmpty()) {
        out.error = xml.errorString();
        return out;
    }
    // An edge left at -1 (a transition after it): the next clip's start.
    for (int i = 0; i < items.size(); ++i) {
        Item &it = items[i];
        if (it.end < 0) {
            for (int j = i + 1; j < items.size(); ++j)
                if (items[j].p.video == it.p.video && items[j].p.track == it.p.track) {
                    it.end = items[j].start;
                    break;
                }
        }
        if (it.end <= it.start)
            continue;
        it.p.recordIn = it.start;
        it.p.recordOut = it.end;
        it.p.path = files.value(it.fileId);
        if (it.p.name.isEmpty())
            it.p.name = fileNames.value(it.fileId);
        const qint64 length = it.end - it.start;
        if (it.p.sourceOut > it.p.sourceIn && length > 0)
            it.p.speed = double(it.p.sourceOut - it.p.sourceIn) / double(length);
        out.clips.append(it.p);
    }
    if (out.clips.isEmpty())
        out.error = QObject::tr("No clips in this XML's sequence.");
    return out;
}

}

