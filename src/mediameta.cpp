#include "mediameta.h"
#include "colorlut.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <QXmlStreamReader>
#include <QtEndian>
#include <algorithm>
#include <cstring>

namespace mediameta {

QString sidecarPath(const QString &path)
{
    const QFileInfo info(path);
    return info.dir().filePath(info.completeBaseName() + ".xmp");
}

namespace {

QString escaped(const QString &text) { return text.toHtmlEscaped(); }

QString newId(const char *kind) { return QString("xmp.%1:%2").arg(kind, QUuid::createUuid().toString(QUuid::WithoutBraces)); }

// Seconds in an xmpDM time with its track's frame rate ("f1000" counts
// milliseconds, "f30" frames at 30 fps, "f30000s1001" 29.97).
double secondsOf(const QString &value, const QString &frameRate)
{
    double rate = 1000;
    static const QRegularExpression pattern("^f(\\d+)(?:s(\\d+))?$");
    const QRegularExpressionMatch m = pattern.match(frameRate);
    if (m.hasMatch())
        rate = m.captured(1).toDouble() / (m.captured(2).isEmpty() ? 1.0 : m.captured(2).toDouble());
    return value.toDouble() / qMax(1e-6, rate);
}

} // namespace

Xmp readXmp(const QString &mediaPath, bool *found)
{
    Xmp xmp;
    QFile file(sidecarPath(mediaPath));
    if (found)
        *found = file.exists();
    if (!file.open(QIODevice::ReadOnly))
        return xmp;
    QXmlStreamReader xml(&file);
    QStringList path; // local names from the root
    QString frameRate = "f1000";
    XmpMarker marker;
    bool inMarker = false;
    auto attribute = [&](const QString &name) {
        for (const QXmlStreamAttribute &a : xml.attributes())
            if (a.name() == name)
                return a.value().toString();
        return QString();
    };
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            const QString name = xml.name().toString();
            path.append(name);
            // IDs and the rating are often attributes of rdf:Description.
            if (name == "Description") {
                if (const QString v = attribute("InstanceID"); !v.isEmpty()) xmp.instanceId = v;
                if (const QString v = attribute("DocumentID"); !v.isEmpty()) xmp.documentId = v;
                if (const QString v = attribute("Rating"); !v.isEmpty()) xmp.rating = v.toInt();
                if (const QString v = attribute("logComment"); !v.isEmpty()) xmp.logComment = v;
            }
            if (name == "li" && path.size() >= 3 && path[path.size() - 3] == "markers") {
                inMarker = true;
                marker = {};
                // Markers can be written as attributes of the li too.
                if (const QString v = attribute("startTime"); !v.isEmpty()) marker.startSeconds = secondsOf(v, frameRate);
                if (const QString v = attribute("duration"); !v.isEmpty()) marker.durationSeconds = secondsOf(v, frameRate);
                marker.name = attribute("name");
                marker.comment = attribute("comment");
            }
        } else if (xml.isCharacters() && !xml.isWhitespace() && !path.isEmpty()) {
            const QString text = xml.text().toString();
            const QString name = path.last();
            const QString parent = path.size() >= 2 ? path[path.size() - 2] : QString();
            const QString grand = path.size() >= 3 ? path[path.size() - 3] : QString();
            if (inMarker) {
                if (name == "startTime") marker.startSeconds = secondsOf(text, frameRate);
                else if (name == "duration") marker.durationSeconds = secondsOf(text, frameRate);
                else if (name == "name") marker.name = text;
                else if (name == "comment") marker.comment = text;
            } else if (name == "InstanceID") {
                xmp.instanceId = text;
            } else if (name == "DocumentID") {
                xmp.documentId = text;
            } else if (name == "frameRate") {
                frameRate = text;
            } else if (name == "Rating") {
                xmp.rating = text.toInt();
            } else if (name == "logComment") {
                xmp.logComment = text;
            } else if (name == "li" && grand == "title") {
                xmp.title = text;
            } else if (name == "li" && grand == "description") {
                xmp.description = text;
            } else if (name == "li" && grand == "subject") {
                xmp.keywords.append(text);
            }
            Q_UNUSED(parent)
        } else if (xml.isEndElement()) {
            if (inMarker && xml.name() == QLatin1String("li") && path.size() >= 3 && path[path.size() - 3] == "markers") {
                xmp.markers.append(marker);
                inMarker = false;
            }
            if (!path.isEmpty())
                path.removeLast();
        }
    }
    return xmp;
}

bool writeXmp(const QString &mediaPath, const Xmp &xmp)
{
    QString body;
    body += "<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n";
    body += "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\" x:xmptk=\"A1Edit\">\n";
    body += " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n";
    body += "  <rdf:Description rdf:about=\"\"\n"
            "    xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\"\n"
            "    xmlns:xmpMM=\"http://ns.adobe.com/xap/1.0/mm/\"\n"
            "    xmlns:xmpDM=\"http://ns.adobe.com/xmp/1.0/DynamicMedia/\"\n"
            "    xmlns:dc=\"http://purl.org/dc/elements/1.1/\"\n";
    body += QString("    xmpMM:InstanceID=\"%1\"\n    xmpMM:DocumentID=\"%2\"\n").arg(escaped(xmp.instanceId), escaped(xmp.documentId));
    if (xmp.rating != 0)
        body += QString("    xmp:Rating=\"%1\"\n").arg(xmp.rating);
    body += "    xmp:MetadataDate=\"" + QDateTime::currentDateTime().toString(Qt::ISODate) + "\">\n";
    if (!xmp.title.isEmpty())
        body += "   <dc:title><rdf:Alt><rdf:li xml:lang=\"x-default\">" + escaped(xmp.title) + "</rdf:li></rdf:Alt></dc:title>\n";
    if (!xmp.description.isEmpty())
        body += "   <dc:description><rdf:Alt><rdf:li xml:lang=\"x-default\">" + escaped(xmp.description) + "</rdf:li></rdf:Alt></dc:description>\n";
    if (!xmp.keywords.isEmpty()) {
        body += "   <dc:subject><rdf:Bag>\n";
        for (const QString &k : xmp.keywords)
            body += "    <rdf:li>" + escaped(k) + "</rdf:li>\n";
        body += "   </rdf:Bag></dc:subject>\n";
    }
    if (!xmp.logComment.isEmpty())
        body += "   <xmpDM:logComment>" + escaped(xmp.logComment) + "</xmpDM:logComment>\n";
    if (!xmp.markers.isEmpty()) {
        // One Comment track, timed in milliseconds.
        body += "   <xmpDM:Tracks><rdf:Bag><rdf:li rdf:parseType=\"Resource\">\n"
                "    <xmpDM:trackName>Comment</xmpDM:trackName>\n"
                "    <xmpDM:trackType>Comment</xmpDM:trackType>\n"
                "    <xmpDM:frameRate>f1000</xmpDM:frameRate>\n"
                "    <xmpDM:markers><rdf:Seq>\n";
        for (const XmpMarker &m : xmp.markers) {
            body += "     <rdf:li rdf:parseType=\"Resource\">\n";
            body += QString("      <xmpDM:startTime>%1</xmpDM:startTime>\n").arg(qRound64(m.startSeconds * 1000));
            body += QString("      <xmpDM:duration>%1</xmpDM:duration>\n").arg(qRound64(m.durationSeconds * 1000));
            if (!m.name.isEmpty())
                body += "      <xmpDM:name>" + escaped(m.name) + "</xmpDM:name>\n";
            if (!m.comment.isEmpty())
                body += "      <xmpDM:comment>" + escaped(m.comment) + "</xmpDM:comment>\n";
            body += "     </rdf:li>\n";
        }
        body += "    </rdf:Seq></xmpDM:markers>\n   </rdf:li></rdf:Bag></xmpDM:Tracks>\n";
    }
    body += "  </rdf:Description>\n </rdf:RDF>\n</x:xmpmeta>\n<?xpacket end=\"w\"?>\n";

    QSaveFile file(sidecarPath(mediaPath));
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(body.toUtf8());
    return file.commit();
}

bool ensureXmpId(const QString &mediaPath)
{
    bool found = false;
    Xmp xmp = readXmp(mediaPath, &found);
    if (found && !xmp.instanceId.isEmpty())
        return true;
    if (xmp.documentId.isEmpty())
        xmp.documentId = newId("did");
    if (xmp.instanceId.isEmpty())
        xmp.instanceId = newId("iid");
    return writeXmp(mediaPath, xmp);
}

bool writeMarkers(const QString &mediaPath, const QVector<XmpMarker> &markers)
{
    bool found = false;
    Xmp xmp = readXmp(mediaPath, &found);
    auto same = [](const QVector<XmpMarker> &a, const QVector<XmpMarker> &b) {
        if (a.size() != b.size())
            return false;
        for (int i = 0; i < a.size(); ++i)
            if (qAbs(a[i].startSeconds - b[i].startSeconds) > 0.0015 || qAbs(a[i].durationSeconds - b[i].durationSeconds) > 0.0015
                || a[i].name != b[i].name || a[i].comment != b[i].comment)
                return false;
        return true;
    };
    if (found && same(xmp.markers, markers))
        return true;
    if (!found && markers.isEmpty())
        return true;
    xmp.markers = markers;
    if (xmp.documentId.isEmpty())
        xmp.documentId = newId("did");
    if (xmp.instanceId.isEmpty())
        xmp.instanceId = newId("iid");
    return writeXmp(mediaPath, xmp);
}

QStringList ixmlTrackNames(const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix != "wav" && suffix != "bwf" && suffix != "rf64" && suffix != "w64")
        return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray head = file.read(12);
    if (head.size() < 12 || (!head.startsWith("RIFF") && !head.startsWith("RF64") && !head.startsWith("BW64")) || head.mid(8, 4) != "WAVE")
        return {};
    auto u32 = [](const QByteArray &b, int at) {
        quint32 v;
        std::memcpy(&v, b.constData() + at, 4);
        return qFromLittleEndian(v);
    };
    auto u64 = [](const QByteArray &b, int at) {
        quint64 v;
        std::memcpy(&v, b.constData() + at, 8);
        return qFromLittleEndian(v);
    };
    quint64 bigData = 0;
    QByteArray ixml;
    // Walk the chunks; iXML is often after the audio, at the end.
    for (int guard = 0; guard < 4096 && !file.atEnd(); ++guard) {
        const QByteArray chunk = file.read(8);
        if (chunk.size() < 8)
            break;
        const QByteArray id = chunk.left(4);
        quint64 size = u32(chunk, 4);
        if (id == "ds64") {
            const QByteArray ds = file.peek(qMin<quint64>(size, 64));
            if (ds.size() >= 16)
                bigData = u64(ds, 8);
        }
        if (id == "data" && size == 0xFFFFFFFFu && bigData > 0)
            size = bigData;
        if (id == "iXML") {
            ixml = file.read(qMin<quint64>(size, 4 << 20));
            break;
        }
        if (!file.seek(file.pos() + qint64(size + (size & 1))))
            break;
    }
    if (ixml.isEmpty())
        return {};
    // TRACK_LIST: each TRACK's NAME at its INTERLEAVE_INDEX (1-based).
    QMap<int, QString> names;
    QXmlStreamReader xml(ixml);
    QString element;
    int index = 0;
    QString name;
    bool inTrack = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            element = xml.name().toString().toUpper();
            if (element == "TRACK") {
                inTrack = true;
                index = 0;
                name.clear();
            }
        } else if (xml.isCharacters() && inTrack) {
            if (element == "INTERLEAVE_INDEX" || (element == "CHANNEL_INDEX" && index == 0))
                index = xml.text().toString().trimmed().toInt();
            else if (element == "NAME")
                name = xml.text().toString().trimmed();
        } else if (xml.isEndElement()) {
            if (xml.name().toString().toUpper() == "TRACK" && inTrack) {
                if (index > 0 && !name.isEmpty())
                    names.insert(index, name);
                inTrack = false;
            }
            element.clear();
        }
    }
    if (names.isEmpty())
        return {};
    QStringList list;
    const int last = names.lastKey();
    for (int i = 1; i <= qMin(last, 64); ++i)
        list.append(names.value(i, QString("Channel %1").arg(i)));
    return list;
}

QVariantMap contentCredentials(const QString &path)
{
    QVariantMap result{{"present", false}};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return result;
    // A C2PA manifest store is a JUMBF box labelled "c2pa": in JPEG APP11,
    // a PNG caBX chunk, an ISO BMFF uuid box or a .c2pa sidecar. Its label
    // sits right after the jumb/jumd headers, so look for both together
    // in the head and tail of the file (where muxers put it).
    auto search = [](const QByteArray &bytes) {
        for (qsizetype at = bytes.indexOf("jumd"); at >= 0; at = bytes.indexOf("jumd", at + 4))
            if (bytes.mid(at, 64).contains("c2pa"))
                return true;
        return bytes.contains("caBX");
    };
    const qint64 window = 8 << 20;
    bool present = search(file.read(window));
    if (!present && file.size() > window) {
        file.seek(qMax<qint64>(window, file.size() - window));
        present = search(file.read(window));
    }
    const QString sidecar = QFileInfo(path).dir().filePath(QFileInfo(path).completeBaseName() + ".c2pa");
    if (!present && QFileInfo::exists(sidecar))
        present = true;
    result["present"] = present;
    if (!present)
        return result;
    // c2patool (from the Content Authenticity Initiative) reads the details.
    const QString tool = QStandardPaths::findExecutable("c2patool");
    if (tool.isEmpty()) {
        result["detail"] = QObject::tr("Install c2patool to see who signed it.");
        return result;
    }
    QProcess process;
    process.start(tool, {path});
    if (!process.waitForFinished(10000)) {
        process.kill();
        return result;
    }
    const QJsonObject store = QJsonDocument::fromJson(process.readAllStandardOutput()).object();
    const QString active = store.value("active_manifest").toString();
    const QJsonObject manifest = store.value("manifests").toObject().value(active).toObject();
    result["generator"] = manifest.value("claim_generator").toString();
    const QJsonObject signature = manifest.value("signature_info").toObject();
    result["signer"] = signature.value("issuer").toString();
    result["signed"] = signature.value("time").toString();
    QStringList actions;
    for (const QJsonValue &assertion : manifest.value("assertions").toArray()) {
        const QJsonObject a = assertion.toObject();
        if (a.value("label").toString().startsWith("c2pa.actions"))
            for (const QJsonValue &action : a.value("data").toObject().value("actions").toArray())
                actions.append(action.toObject().value("action").toString().remove("c2pa."));
    }
    actions.removeDuplicates();
    result["detail"] = actions.join(", ");
    const QJsonArray failures = store.value("validation_status").toArray();
    result["valid"] = failures.isEmpty();
    return result;
}

namespace {

// WebVTT to SubRip: the cue times use a comma, and the header and styling
// blocks go.
QString vttToSrt(const QString &vtt)
{
    static const QRegularExpression time("(\\d{2}:)?(\\d{2}):(\\d{2})\\.(\\d{3})");
    QStringList out;
    int number = 0;
    QString text = vtt;
    text.replace("\r\n", "\n");
    for (const QString &block : text.split(QRegularExpression("\\n\\s*\\n"), Qt::SkipEmptyParts)) {
        QStringList lines = block.trimmed().split('\n');
        const int cue = int(std::find_if(lines.begin(), lines.end(), [](const QString &l) { return l.contains("-->"); }) - lines.begin());
        if (cue >= lines.size())
            continue;
        QString timing = lines[cue].section(' ', 0, 2);
        timing.replace(time, "\\1\\2:\\3,\\4");
        // Hours are optional in WebVTT.
        const QStringList ends = timing.split(" --> ");
        QStringList fixed;
        for (QString end : ends)
            fixed.append(end.count(':') == 1 ? "00:" + end : end);
        out.append(QString::number(++number) + "\n" + fixed.join(" --> ") + "\n" + lines.mid(cue + 1).join('\n'));
    }
    return out.join("\n\n") + "\n";
}

QString runFfmpeg(const QStringList &args)
{
    QProcess process;
    process.start("ffmpeg", args);
    if (!process.waitForFinished(30000)) {
        process.kill();
        process.waitForFinished(1000);
        return {};
    }
    return process.exitCode() == 0 ? QString::fromUtf8(process.readAllStandardOutput()) : QString();
}

} // namespace

QString captionsFor(const QString &path, bool *closed)
{
    if (closed)
        *closed = false;
    const QFileInfo info(path);
    for (const QString &suffix : {QStringLiteral("srt"), QStringLiteral("SRT"), QStringLiteral("vtt"), QStringLiteral("VTT")}) {
        QFile file(info.dir().filePath(info.completeBaseName() + "." + suffix));
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString text = QString::fromUtf8(file.readAll());
        return suffix.compare("vtt", Qt::CaseInsensitive) == 0 ? vttToSrt(text) : text;
    }
    // Ask ffprobe first what the file carries: the CEA-608 pass below
    // decodes every frame of the video, minutes of CPU for a long 4K clip,
    // so it runs only when the video stream says it has captions.
    bool hasSubtitles = false, hasClosedCaptions = false;
    {
        QProcess probe;
        probe.start("ffprobe", {"-v", "error", "-show_entries", "stream=codec_type,closed_captions", "-of", "csv=p=0", path});
        if (!probe.waitForFinished(15000)) {
            probe.kill();
            probe.waitForFinished(1000);
            return {};
        }
        for (const QString &line : QString::fromUtf8(probe.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts)) {
            const QStringList fields = line.trimmed().split(',');
            if (fields.value(0) == "subtitle")
                hasSubtitles = true;
            else if (fields.value(0) == "video" && fields.value(1) == "1")
                hasClosedCaptions = true;
        }
    }
    QString text;
    // A text subtitle stream (mov_text, SubRip, WebVTT, ASS) in the file.
    if (hasSubtitles) {
        text = runFfmpeg({"-v", "error", "-i", path, "-map", "0:s:0", "-f", "srt", "-"});
        if (!text.trimmed().isEmpty())
            return text;
    }
    if (!hasClosedCaptions)
        return {};
    // CEA-608 closed captions carried in the video stream.
    QString escapedPath = path;
    escapedPath.replace("\\", "\\\\\\\\").replace("'", "\\\\\\'").replace(":", "\\\\:").replace(",", "\\\\,");
    text = runFfmpeg({"-v", "error", "-f", "lavfi", "-i", "movie=" + escapedPath + "[out+subcc]", "-map", "0:1", "-f", "srt", "-"});
    if (text.trimmed().isEmpty())
        return {};
    if (closed)
        *closed = true;
    return text;
}

} // namespace mediameta

#include <QPointer>
#include <QThreadPool>

MediaMetaService::MediaMetaService(QObject *parent)
    : QObject(parent)
{
}

MediaMetaService::~MediaMetaService()
{
    QThreadPool::globalInstance()->waitForDone(3000);
}

void MediaMetaService::bump()
{
    ++m_revision;
    emit changed();
}

void MediaMetaService::imported(const QStringList &paths, bool writeId, bool includeCaptions)
{
    if (!writeId && !includeCaptions)
        return;
    QPointer<MediaMetaService> self(this);
    for (const QString &path : paths) {
        QThreadPool::globalInstance()->start([self, path, writeId, includeCaptions] {
            if (writeId)
                mediameta::ensureXmpId(path);
            if (!includeCaptions)
                return;
            bool closed = false;
            const QString srt = mediameta::captionsFor(path, &closed);
            if (srt.isEmpty())
                return;
            QMetaObject::invokeMethod(self, [self, path, srt, closed] {
                if (!self)
                    return;
                {
                    QMutexLocker lock(&self->m_mutex);
                    self->m_captions.insert(path, srt);
                    if (closed)
                        self->m_closedCaptions.insert(path);
                }
                self->bump();
                emit self->captionsFound(path, int(srt.count("-->")));
            }, Qt::QueuedConnection);
        });
    }
}

QString MediaMetaService::captions(const QString &path) const
{
    QMutexLocker lock(&m_mutex);
    return m_captions.value(path);
}

bool MediaMetaService::closedCaptions(const QString &path) const
{
    QMutexLocker lock(&m_mutex);
    return m_closedCaptions.contains(path);
}

void MediaMetaService::syncMarkers(const QHash<QString, QVector<mediameta::XmpMarker>> &markers)
{
    // Only files whose markers changed since the last write, and files that
    // lost all theirs.
    QHash<QString, QVector<mediameta::XmpMarker>> work;
    for (auto it = markers.begin(); it != markers.end(); ++it) {
        const auto old = m_writtenMarkers.constFind(it.key());
        bool same = old != m_writtenMarkers.constEnd() && old->size() == it->size();
        for (int i = 0; same && i < it->size(); ++i)
            same = qAbs((*old)[i].startSeconds - (*it)[i].startSeconds) < 0.001 && (*old)[i].name == (*it)[i].name
                   && (*old)[i].comment == (*it)[i].comment && qAbs((*old)[i].durationSeconds - (*it)[i].durationSeconds) < 0.001;
        if (!same)
            work.insert(it.key(), it.value());
    }
    for (auto it = m_writtenMarkers.begin(); it != m_writtenMarkers.end(); ++it)
        if (!markers.contains(it.key()) && !it->isEmpty())
            work.insert(it.key(), {});
    for (auto it = work.begin(); it != work.end(); ++it)
        m_writtenMarkers.insert(it.key(), it.value());
    if (work.isEmpty())
        return;
    QThreadPool::globalInstance()->start([work] {
        for (auto it = work.begin(); it != work.end(); ++it)
            if (QFileInfo::exists(it.key()))
                mediameta::writeMarkers(it.key(), it.value());
    });
}

QVariantMap MediaMetaService::xmp(const QString &path)
{
    bool found = false;
    const mediameta::Xmp x = mediameta::readXmp(path, &found);
    if (!found)
        return {};
    QVariantList markers;
    for (const auto &m : x.markers)
        markers.append(QVariantMap{{"start", m.startSeconds}, {"duration", m.durationSeconds}, {"name", m.name}, {"comment", m.comment}});
    return {{"sidecar", mediameta::sidecarPath(path)}, {"instanceId", x.instanceId}, {"documentId", x.documentId},
            {"title", x.title}, {"description", x.description}, {"logComment", x.logComment},
            {"keywords", x.keywords}, {"rating", x.rating}, {"markers", markers}};
}

QStringList MediaMetaService::channelNames(const QString &path)
{
    QMutexLocker lock(&m_mutex);
    auto it = m_channelNames.constFind(path);
    if (it != m_channelNames.constEnd())
        return *it;
    lock.unlock();
    const QStringList names = mediameta::ixmlTrackNames(path); // reads chunk headers only
    lock.relock();
    m_channelNames.insert(path, names);
    return names;
}

QVariantMap MediaMetaService::credentials(const QString &path)
{
    QMutexLocker lock(&m_mutex);
    if (auto it = m_credentials.constFind(path); it != m_credentials.constEnd())
        return *it;
    if (m_credentialsPending.contains(path) || path.isEmpty())
        return {};
    m_credentialsPending.insert(path);
    lock.unlock();
    QPointer<MediaMetaService> self(this);
    QThreadPool::globalInstance()->start([self, path] {
        const QVariantMap result = mediameta::contentCredentials(path);
        QMetaObject::invokeMethod(self, [self, path, result] {
            if (!self)
                return;
            {
                QMutexLocker lock(&self->m_mutex);
                self->m_credentials.insert(path, result);
                self->m_credentialsPending.remove(path);
            }
            self->bump();
        }, Qt::QueuedConnection);
    });
    return {};
}

QString MediaMetaService::logProfile(const QString &path) const
{
    return colorpipe::logTransferName(colorpipe::logTransferFor(path));
}
