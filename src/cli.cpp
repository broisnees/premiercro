#include "cli.h"

#include "agentcli.h"

#include "avidexport.h"
#include "interchange.h"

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

const QStringList kCommands{"probe", "new", "info", "frame", "presets", "export", "edl", "xml", "ale", "aaf", "markers", "skill",
                            "help", "--help", "-h", "--version", "-v", "mcp", "run"};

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
            err << "a1edit: " << message << "\n";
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
    return out.ok({{"commands", QJsonArray::fromStringList(kCommands.mid(0, 10))}},
                  "Usage: a1edit [open] [FILE]\n"
                  "       a1edit probe FILE [--json]\n"
                  "       a1edit new PROJECT.a1edit MEDIA... [--json]\n"
                  "       a1edit info PROJECT.a1edit [--json]\n"
                  "       a1edit frame PROJECT.a1edit FRAME OUT.png [--json]\n"
                  "       a1edit presets [--json]\n"
                  "       a1edit export PROJECT.a1edit OUT [--preset ID] [--in-out] [--size WxH] [--fps RATE]\n"
                  "                [--quality draft|good|high|best] [--bitrate MBPS] [--max-bitrate MBPS]\n"
                  "                [--bitrate-mode quality|cbr|vbr1|vbr2] [--profile P] [--level L] [--keyframes N]\n"
                  "                [--range IN-OUT] [--settings FILE.json] [--set KEY=VALUE]... [--cpu] [--json]\n"
                  "                (--set takes any Export Settings key, e.g. colorSpace=rec2100pq, captions=sidecar)\n"
                  "       a1edit edl PROJECT.a1edit OUT.edl [--json]\n"
                  "       a1edit xml PROJECT.a1edit OUT.xml [--json]\n"
                  "       a1edit ale PROJECT.a1edit OUT.ale [--json]\n"
                  "       a1edit aaf PROJECT.a1edit OUT.aaf [--json]\n"
                  "       a1edit markers PROJECT.a1edit OUT.csv|OUT.html [--json]\n"
                  "       a1edit skill install\n"
                  "       a1edit mcp PROJECT.a1edit [--read-only] [--http PORT]   (MCP server; --attach drives the open window)\n"
                  "       a1edit run list | COMMAND [PROJECT.a1edit | --attach] [--NAME VALUE]... [--dry-run] [--json]");
}

}

namespace cli {

bool handles(int argc, char *argv[])
{
    return argc > 1 && kCommands.contains(QString::fromLocal8Bit(argv[1]));
}

int run(int argc, char *argv[])
{
    QStringList args;
    for (int i = 1; i < argc; ++i)
        args.append(QString::fromLocal8Bit(argv[i]));
    Output out;
    out.json = args.removeAll("--json") > 0;
    const QString command = args.takeFirst();

    // The agent commands: every registry command by name, and the MCP server.
    if (command == "mcp")
        return agentcli::mcp(args);
    if (command == "run")
        return agentcli::run(args, out.json);

    if (command == "help" || command == "--help" || command == "-h")
        return usage(out);
    if (command == "--version" || command == "-v")
        return out.ok({{"version", QCoreApplication::applicationVersion()}}, QCoreApplication::applicationVersion());

    if (command == "probe") {
        if (args.size() != 1)
            return out.fail("probe takes one file");
        const MediaInfo info = MediaInfo::probe(args.first());
        if (!info.valid)
            return out.fail(info.error);
        return out.ok(mediaJson(info), QString("%1\n  %2\n  duration %3 s")
                                           .arg(info.name, info.summary())
                                           .arg(info.isStill ? QString("still") : QString::number(info.durationUs / 1e6, 'f', 3)));
    }

    if (command == "new") {
        if (args.size() < 2)
            return out.fail("new takes a project path and at least one media file");
        const QString path = args.takeFirst();
        TimelineState state = TimelineState::makeDefault();
        QStringList media;
        qint64 at = 0;
        for (const QString &file : args) {
            const MediaInfo info = MediaInfo::probe(QFileInfo(file).absoluteFilePath());
            if (!info.valid)
                return out.fail(info.error);
            media.append(info.path);
            state.place(info, -1, -1, at, state.trackOfKind(true, 1), state.trackOfKind(false, 1), false);
            at = state.duration();
        }
        QString error;
        if (!Project::writeFile(path, media, {}, state, &error))
            return out.fail(error);
        return out.ok({{"project", QFileInfo(path).absoluteFilePath()}, {"durationFrames", double(state.duration())},
                       {"clips", int(state.clips.size())}},
                      QString("Wrote %1: %2 clips, %3").arg(path).arg(state.clips.size()).arg(state.timecode(state.duration())));
    }

    if (command == "info") {
        if (args.size() != 1)
            return out.fail("info takes a project");
        SequenceSet scene;
        TimelineState state;
        QStringList media;
        QString error;
        if (!load(args.first(), &scene, &state, &media, &error))
            return out.fail(error);
        QJsonArray clips;
        QString text = QString("%1 × %2 · %3 fps · %4\n").arg(state.width).arg(state.height)
                           .arg(state.fps(), 0, 'f', 3).arg(state.timecode(state.duration()));
        for (const Clip &clip : state.clips) {
            clips.append(QJsonObject{{"id", clip.id}, {"track", state.trackName(clip.track)}, {"name", clip.name},
                                     {"start", double(clip.start)}, {"duration", double(clip.duration)},
                                     {"in", double(clip.in)}});
            text += QString("  %1  %2 %3 → %4\n").arg(state.trackName(clip.track), clip.name,
                                                    state.timecode(clip.start), state.timecode(clip.end()));
        }
        return out.ok({{"width", state.width}, {"height", state.height}, {"fps", state.fps()},
                       {"durationFrames", double(state.duration())}, {"media", QJsonArray::fromStringList(media)},
                       {"clips", clips}},
                      text.trimmed());
    }

    if (command == "edl" || command == "xml" || command == "ale" || command == "aaf" || command == "markers") {
        if (args.size() != 2)
            return out.fail(command + " takes a project and an output file");
        Project::Document document;
        QString error;
        if (!Project::readFile(args[0], &document, &error))
            return out.fail(error);
        SequenceSet scene;
        QHash<int, QString> names;
        for (const SequenceEntry &entry : document.sequences) {
            scene.sequences.insert(entry.id, entry.state);
            names.insert(entry.id, entry.name);
        }
        scene.root = scene.find(document.active) ? document.active : document.sequences.first().id;
        const TimelineState &state = *scene.find(scene.root);
        const QString output = args[1];
        const QString text = command == "edl" ? interchange::edl(names.value(scene.root), state)
                           : command == "xml" ? interchange::fcpXml(scene, scene.root, names)
                           : command == "ale" ? avidexport::ale(state)
                           : output.endsWith(".html", Qt::CaseInsensitive) ? interchange::markersHtml(names.value(scene.root), state)
                                                                          : interchange::markersCsv(state);
        const QByteArray bytes = command == "aaf" ? avidexport::aaf(names.value(scene.root), state) : text.toUtf8();
        QSaveFile file(output);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) < 0 || !file.commit())
            return out.fail("couldn't write " + output);
        return out.ok({{"output", output}, {"bytes", double(bytes.size())}}, "Wrote " + output);
    }

    if (command == "frame") {
        if (args.size() != 3)
            return out.fail("frame takes a project, a frame and an output image");
        SequenceSet scene;
        TimelineState state;
        QStringList media;
        QString error;
        if (!load(args[0], &scene, &state, &media, &error))
            return out.fail(error);
        bool ok = false;
        const qint64 frame = parseFrame(state, args[1], &ok);
        if (!ok || frame < 0)
            return out.fail("frame must be a number or HH:MM:SS:FF");
        Compositor compositor;
        const QImage image = Compositor::flatten(compositor.layers(scene, frame, 1.0), QSize(state.width, state.height));
        if (!image.save(args[2]))
            return out.fail("couldn't write " + args[2]);
        return out.ok({{"image", QFileInfo(args[2]).absoluteFilePath()}, {"frame", double(frame)}},
                      QString("Wrote %1").arg(args[2]));
    }

    if (command == "presets") {
        QJsonArray list;
        QString text;
        for (const Exporter::Preset &preset : Exporter::availablePresets()) {
            list.append(QJsonObject{{"id", preset.id}, {"label", preset.label}, {"extension", preset.extension},
                                    {"hardware", preset.hardware}, {"kind", preset.kind}});
            text += QString("%1\t%2\n").arg(preset.id, preset.label);
        }
        return out.ok({{"presets", list}}, text.trimmed());
    }

    if (command == "export") {
        const int presetFlag = args.indexOf("--preset");
        QString preset;
        if (presetFlag >= 0) {
            if (presetFlag + 1 >= args.size())
                return out.fail("--preset needs an id");
            preset = args.takeAt(presetFlag + 1);
            args.removeAt(presetFlag);
        }
        const bool inOut = args.removeAll("--in-out") > 0;
        const bool cpu = args.removeAll("--cpu") > 0;
        // Overrides: --size 1280x720, --fps 24 or 30000/1001, --quality
        // draft|good|high|best, --bitrate MBPS, --audio-bitrate KBPS.
        QVariantMap overrides;
        auto takeValue = [&](const QString &flag, QString *value) {
            const int at = args.indexOf(flag);
            if (at < 0)
                return true;
            if (at + 1 >= args.size())
                return false;
            *value = args.takeAt(at + 1);
            args.removeAt(at);
            return true;
        };
        QString size, fps, quality, bitrate, audioBitrate, maxBitrate, mode, profile, level, keyframes, rangeText, settingsFile;
        if (!takeValue("--size", &size) || !takeValue("--fps", &fps) || !takeValue("--quality", &quality)
            || !takeValue("--bitrate", &bitrate) || !takeValue("--audio-bitrate", &audioBitrate)
            || !takeValue("--max-bitrate", &maxBitrate) || !takeValue("--bitrate-mode", &mode) || !takeValue("--profile", &profile)
            || !takeValue("--level", &level) || !takeValue("--keyframes", &keyframes) || !takeValue("--range", &rangeText)
            || !takeValue("--settings", &settingsFile))
            return out.fail("an export option is missing its value");
        // Every Export Settings key, from a saved preset or settings file
        // first, then --set on top.
        if (!settingsFile.isEmpty()) {
            QFile file(settingsFile);
            if (!file.open(QIODevice::ReadOnly))
                return out.fail("couldn't read " + settingsFile);
            const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
            // A saved preset wraps its settings and names its format.
            const QJsonObject settings = json.contains("settings") ? json.value("settings").toObject() : json;
            overrides = settings.toVariantMap();
            if (preset.isEmpty() && json.contains("format"))
                preset = json.value("format").toString();
        }
        for (QString value; ; ) {
            value.clear();
            if (!args.contains("--set"))
                break;
            if (!takeValue("--set", &value) || !value.contains('='))
                return out.fail("--set takes KEY=VALUE");
            const QString key = value.section('=', 0, 0), text = value.section('=', 1);
            bool number = false;
            const double asNumber = text.toDouble(&number);
            overrides[key] = text == "true" ? QVariant(true) : text == "false" ? QVariant(false) : number ? QVariant(asNumber) : QVariant(text);
        }
        if (!maxBitrate.isEmpty())
            overrides["maxKbps"] = int(maxBitrate.toDouble() * 1000);
        if (!mode.isEmpty()) {
            if (!QStringList{"quality", "cbr", "vbr1", "vbr2"}.contains(mode))
                return out.fail("--bitrate-mode is quality, cbr, vbr1 or vbr2");
            overrides["bitrateMode"] = mode;
        }
        if (!profile.isEmpty())
            overrides["profile"] = profile;
        if (!level.isEmpty())
            overrides["level"] = level;
        if (!keyframes.isEmpty())
            overrides["keyframeDistance"] = keyframes.toInt();
        if (!size.isEmpty()) {
            const QStringList wh = size.toLower().split('x');
            if (wh.size() != 2 || wh[0].toInt() < 16 || wh[1].toInt() < 16)
                return out.fail("--size takes WIDTHxHEIGHT, like 1280x720");
            overrides["width"] = wh[0].toInt();
            overrides["height"] = wh[1].toInt();
        }
        if (!fps.isEmpty()) {
            const QStringList parts = fps.split('/');
            const int num = parts[0].toInt(), den = parts.size() > 1 ? parts[1].toInt() : 1;
            if (num <= 0 || den <= 0)
                return out.fail("--fps takes a rate like 24 or 30000/1001");
            overrides["fpsNum"] = num;
            overrides["fpsDen"] = den;
        }
        if (!quality.isEmpty()) {
            if (!QStringList{"draft", "good", "high", "best"}.contains(quality))
                return out.fail("--quality is draft, good, high or best");
            overrides["quality"] = quality;
        }
        if (!bitrate.isEmpty())
            overrides["videoKbps"] = int(bitrate.toDouble() * 1000);
        if (!audioBitrate.isEmpty())
            overrides["audioKbps"] = audioBitrate.toInt();
        if (args.size() != 2)
            return out.fail("export takes a project and an output file");
        if (preset.isEmpty()) {
            const auto presets = Exporter::availablePresets();
            if (presets.isEmpty())
                return out.fail("ffmpeg has none of the supported encoders");
            preset = presets.first().id;
        }
        SequenceSet scene;
        TimelineState state;
        QStringList media;
        QString error;
        if (!load(args[0], &scene, &state, &media, &error))
            return out.fail(error);
        if (!rangeText.isEmpty()) {
            const QStringList ends = rangeText.split('-');
            bool okIn = false, okOut = false;
            const qint64 in = ends.size() == 2 ? parseFrame(state, ends[0], &okIn) : 0;
            const qint64 outFrame = ends.size() == 2 ? parseFrame(state, ends[1], &okOut) : 0;
            if (!okIn || !okOut || outFrame <= in)
                return out.fail("--range takes IN-OUT as frames or HH:MM:SS:FF");
            overrides["rangeIn"] = in;
            overrides["rangeOut"] = outFrame;
        }
        qint64 from = 0, to = 0;
        Exporter::range(state, inOut, overrides, &from, &to);
        int lastPercent = -1;
        QString renderer;
        const bool ok = Exporter::run(scene, from, to, QFileInfo(args[1]).absoluteFilePath(), preset,
                                      [&](double progress) {
                                          const int percent = int(progress * 100);
                                          if (!out.json && percent != lastPercent) {
                                              lastPercent = percent;
                                              std::fprintf(stderr, "\r%3d%%", percent);
                                          }
                                          return true;
                                      },
                                      &error, !cpu, {}, &renderer, Exporter::Settings::fromMap(overrides));
        if (!out.json)
            std::fprintf(stderr, "\n");
        if (!ok)
            return out.fail(error);
        return out.ok({{"output", QFileInfo(args[1]).absoluteFilePath()}, {"preset", preset},
                       {"frames", double(to - from)}, {"renderer", renderer}},
                      QString("Exported %1 (%2 render)").arg(args[1], renderer));
    }

    if (command == "skill") {
        if (args != QStringList{"install"})
            return out.fail("usage: a1edit skill install");
        const QString directory = QDir::homePath() + "/.claude/skills/a1edit";
        QDir().mkpath(directory);
        QFile source(":/skill/SKILL.md");
        QSaveFile target(directory + "/SKILL.md");
        if (!source.open(QIODevice::ReadOnly) || !target.open(QIODevice::WriteOnly))
            return out.fail("couldn't write " + target.fileName());
        target.write(source.readAll());
        if (!target.commit())
            return out.fail(target.errorString());
        return out.ok({{"installed", target.fileName()}}, "Installed " + target.fileName());
    }
    return usage(out);
}

}
