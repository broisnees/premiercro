#include "avidexport.h"

#include "mediainfo.h"

#include <QFileInfo>
#include <QMap>

#include <cmath>

namespace avidexport {

namespace {

// Avid names video formats by their lines; anything else is CUSTOM.
QString videoFormat(int width, int height, double fps)
{
    if (height == 1080)
        return "1080";
    if (height == 720)
        return "720";
    if (width == 720 && height == 480)
        return "NTSC";
    if (width == 720 && height == 576)
        return "PAL";
    if (height == 2160 && width == 3840)
        return "UHD";
    Q_UNUSED(fps);
    return "CUSTOM";
}

QString rate(double fps)
{
    QString text = QString::number(fps, 'f', 2);
    while (text.endsWith('0'))
        text.chop(1);
    if (text.endsWith('.'))
        text.chop(1);
    return text;
}

QString clean(QString text)
{
    // Tabs and line breaks would start a new field or row.
    return text.replace('\t', ' ').replace('\n', ' ').replace('\r', ' ');
}

}

QString ale(const TimelineState &state)
{
    struct Source {
        QString path, name;
        bool video = false;
        int audio = 0;
        qint64 markIn = -1, markOut = -1;
        QString comment;
    };
    // By path, so the rows come out in a stable order.
    QMap<QString, Source> sources;
    for (const Clip &clip : state.clips) {
        if (clip.kind != "media" || clip.path.isEmpty() || !state.validTrack(clip.track))
            continue;
        Source &source = sources[clip.path];
        source.path = clip.path;
        if (source.name.isEmpty())
            source.name = QFileInfo(clip.path).completeBaseName();
        const double a = clip.sourceAt(clip.start), b = clip.sourceAt(clip.end());
        const qint64 from = qMax<qint64>(0, qint64(std::floor(qMin(a, b)))), to = qint64(std::ceil(qMax(a, b)));
        source.markIn = source.markIn < 0 ? from : qMin(source.markIn, from);
        source.markOut = qMax(source.markOut, to);
        if (clip.video)
            source.video = true;
        else
            source.audio = 2;
        if (clip.name != QFileInfo(clip.path).fileName() && !clip.name.isEmpty() && source.comment.isEmpty())
            source.comment = clip.name;
    }

    auto tc = [&](qint64 frame) { return state.timecode(qMax<qint64>(0, frame)); };
    QStringList lines{"Heading", "FIELD_DELIM\tTABS", "VIDEO_FORMAT\t" + videoFormat(state.width, state.height, state.fps()),
                      "AUDIO_FORMAT\t48khz", "FPS\t" + rate(state.fps()), "", "Column",
                      "Name\tTracks\tStart\tEnd\tDuration\tMark IN\tMark OUT\tTape\tSource File\tSource Path\tVideo\tFrame Rate\tAudio SR\tComments",
                      "", "Data"};
    for (Source &source : sources) {
        const MediaInfo info = MediaInfo::probe(source.path);
        if (info.sampleRate > 0)
            source.audio = qMax(source.audio, qMin(info.channels, 8));
        if (info.width > 0)
            source.video = true;
        // The media's own length when it can be read, else what the sequence plays.
        qint64 length = source.markOut;
        for (const Clip &clip : state.clips)
            if (clip.path == source.path && clip.sourceUs >= 0)
                length = qMax(length, state.usToFrames(clip.sourceUs));
        QString tracks = source.video ? "V" : "";
        for (int i = 1; i <= source.audio; ++i)
            tracks += "A" + QString::number(i);
        const QString video = info.width > 0 ? QString("%1x%2 %3").arg(info.width).arg(info.height).arg(info.videoCodec) : QString();
        lines.append(QStringList{clean(source.name), tracks, tc(0), tc(length), tc(length), tc(source.markIn), tc(source.markOut),
                                 clean(source.name), clean(QFileInfo(source.path).fileName()), clean(source.path), clean(video),
                                 info.width > 0 ? rate(info.fps()) : QString(),
                                 info.sampleRate > 0 ? QString::number(info.sampleRate) : QString(), clean(source.comment)}
                         .join('\t'));
    }
    return lines.join('\n') + '\n';
}

}
