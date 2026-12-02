#include "cli.h"

#include "compositor.h"
#include "exporter.h"
#include "mediainfo.h"
#include "project.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextStream>
#include <cstdio>

namespace {

const QStringList kCommands{"probe", "new", "info", "frame", "presets", "export", "skill", "help", "--help", "-h",
                            "--version", "-v"};

struct Output {
    bool json = false;

    int ok(const QJsonObject &object, const QString &text) const
    {
        QTextStream out(stdout);
        if (json)
            out << QJsonDocument(object).toJson(QJsonDocument::Compact) << "\n";
        else if (!text.isEmpty())
            out << text << "\n";
        return 0;
    }

    int fail(const QString &message) const
    {
        QTextStream err(stderr);
        if (json)
            err << QJsonDocument(QJsonObject{{"error", message}}).toJson(QJsonDocument::Compact) << "\n";
        else
            err << "premiercro: " << message << "\n";
        return 1;
    }
};

QJsonObject mediaJson(const MediaInfo &info)
{
    return {{"path", info.path},           {"valid", info.valid},       {"error", info.error},
            {"durationUs", double(info.durationUs)}, {"hasVideo", info.hasVideo}, {"still", info.isStill},
            {"width", info.width},         {"height", info.height},     {"fps", info.fps()},
            {"videoCodec", info.videoCodec}, {"hasAudio", info.hasAudio}, {"sampleRate", info.sampleRate},
            {"channels", info.channels},   {"audioCodec", info.audioCodec}};
}

bool load(const QString &path, SequenceSet *scene, TimelineState *state, QStringList *media, QString *error)
{
    Project::Document document;
    if (!Project::readFile(path, &document, error))
        return false;
    *media = document.media;
    *state = document.state();
    scene->root = document.active;
    for (const SequenceEntry &entry : document.sequences)
        scene->sequences.insert(entry.id, entry.state);
    if (!scene->find(scene->root))
        scene->root = document.sequences.first().id;
    return true;
}

qint64 parseFrame(const TimelineState &state, const QString &text, bool *ok)
{
    *ok = true;
    if (QRegularExpression("^\\d+$").match(text).hasMatch())
        return text.toLongLong();
    const QStringList parts = text.split(QRegularExpression("[:;.]"));
    if (parts.size() != 4) {
        *ok = false;
        return 0;
    }
    const qint64 nominal = qMax<qint64>(1, qRound64(state.fps()));
    return ((parts[0].toLongLong() * 60 + parts[1].toLongLong()) * 60 + parts[2].toLongLong()) * nominal
           + parts[3].toLongLong();
}

int usage(const Output &out)
{
    return out.ok({{"commands", QJsonArray::fromStringList(kCommands.mid(0, 7))}},
                  "Usage: premiercro [open] [FILE]\n"
                  "       premiercro probe FILE [--json]\n"
                  "       premiercro new PROJECT.pcro MEDIA... [--json]\n"
                  "       premiercro info PROJECT.pcro [--json]\n"
                  "       premiercro frame PROJECT.pcro FRAME OUT.png [--json]\n"
                  "       premiercro presets [--json]\n"
                  "       premiercro export PROJECT.pcro OUT [--preset ID] [--in-out] [--size WxH] [--fps RATE]\n"
                  "                [--quality draft|good|high|best] [--bitrate MBPS] [--audio-bitrate KBPS] [--cpu] [--json]\n"
                  "       premiercro skill install");
}

}

namespace cli {

bool handles(int argc, char *argv[])
{
    return argc > 1 && kCommands.contains(QString::fromLocal8Bit(argv[1]));
}
