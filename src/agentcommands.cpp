// The built-in commands of the registry: what an agent reads and edits.
// Each is a thin, typed wrapper over the same Timeline, MediaPool and
// Transcriber calls the panels make, so an agent's edit is exactly the edit
// I would make by hand (and undoes the same way).

#include "agentjobs.h"
#include "captionanim.h"
#include "commandregistry.h"
#include "compositor.h"
#include "effects.h"
#include "exporter.h"
#include "facefind.h"
#include "mediainfo.h"
#include "mediapool.h"
#include "presetlibrary.h"
#include "project.h"
#include "silence.h"
#include "formattemplates.h"
#include "timeline.h"
#include "transcriber.h"
#include "transcriptedit.h"

#include <QBuffer>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonDocument>
#include <QPainter>
#include <QThread>
#include <QTimer>
#include <QUndoStack>
#include <algorithm>
#include <atomic>
#include <cmath>

namespace agent {

namespace {

QJsonValue failed(Call &call, const QString &message)
{
    call.fail(message);
    return {};
}

bool need(Call &call, bool ok, const QString &what)
{
    if (!ok)
        call.fail(what + " is not available here");
    return ok;
}

Timeline *tl(Call &call)
{
    return need(call, call.context.timeline, "the timeline") ? call.context.timeline.data() : nullptr;
}

QJsonObject trackJson(const TimelineState &state, int index)
{
    const Track &t = state.tracks[index];
    return {{"index", index}, {"name", state.trackName(index)}, {"video", t.video}, {"hidden", t.hidden},
            {"muted", t.muted}, {"solo", t.solo}, {"locked", t.locked}, {"syncLock", t.syncLock}};
}

// A clip's effects with every parameter's value at `frame` and its keys in
// sequence frames, from the same map Effect Controls shows.
QJsonArray effectsJson(Timeline *timeline, int id, qint64 frame)
{
    QJsonArray out;
    const QVariantMap clip = timeline->clip(id, frame);
    for (const QVariant &e : clip.value("effects").toList()) {
        const QVariantMap effect = e.toMap();
        QJsonObject params;
        for (const QVariant &p : effect.value("params").toList()) {
            const QVariantMap param = p.toMap();
            QJsonObject o{{"value", param.value("value").toDouble()}, {"default", param.value("defaultValue").toDouble()},
                          {"min", param.value("min").toDouble()}, {"max", param.value("max").toDouble()}};
            if (!param.value("choices").toStringList().isEmpty())
                o.insert("choices", QJsonArray::fromStringList(param.value("choices").toStringList()));
            if (param.value("animated").toBool()) {
                QJsonArray keys;
                for (const QVariant &k : param.value("keys").toList())
                    keys.append(QJsonObject{{"frame", k.toMap().value("frame").toDouble()}, {"value", k.toMap().value("value").toDouble()}});
                o.insert("keys", keys);
            }
            params.insert(param.value("key").toString(), o);
        }
        QJsonObject strings;
        for (const QVariant &s : effect.value("strings").toList())
            strings.insert(s.toMap().value("key").toString(), QJsonValue::fromVariant(s.toMap().value("value")));
        QJsonObject o{{"index", effect.value("index").toInt()}, {"type", effect.value("type").toString()},
                      {"name", effect.value("name").toString()}, {"enabled", effect.value("enabled").toBool()},
                      {"intrinsic", effect.value("intrinsic").toBool()}, {"params", params}};
        if (!strings.isEmpty())
            o.insert("strings", strings);
        out.append(o);
    }
    return out;
}

QJsonObject clipJson(Timeline *timeline, const TimelineState &state, const Clip &c, bool withEffects)
{
    QJsonObject o{{"id", c.id}, {"name", c.name}, {"kind", c.kind}, {"track", c.track}, {"trackName", state.trackName(c.track)},
                  {"video", c.video}, {"start", double(c.start)}, {"duration", double(c.duration)}, {"end", double(c.end())},
                  {"in", double(c.in)}, {"enabled", c.enabled}, {"speed", c.speed}, {"reverse", c.reverse},
                  {"startTimecode", state.timecode(c.start)}};
    if (!c.path.isEmpty())
        o.insert("path", c.path);
    if (withEffects)
        o.insert("effects", effectsJson(timeline, c.id, c.start));
    return o;
}

QJsonObject sequenceJson(Timeline *timeline, bool effects)
{
    const TimelineState &state = timeline->state();
    QJsonArray tracks, clips, markers, captions;
    for (int i = 0; i < state.tracks.size(); ++i)
        tracks.append(trackJson(state, i));
    for (const Clip &c : state.clips)
        clips.append(clipJson(timeline, state, c, effects));
    for (const Marker &m : state.markers)
        markers.append(QJsonObject{{"frame", double(m.frame)}, {"duration", double(m.duration)}, {"name", m.name},
                                   {"comment", m.comment}, {"color", m.color}, {"type", m.type}});
    for (const Caption &c : state.captions) {
        QJsonObject o{{"id", c.id}, {"start", double(c.start)}, {"duration", double(c.duration)}, {"text", c.text}, {"track", c.track}};
        if (!c.words.isEmpty())
            o.insert("words", c.words);
        captions.append(o);
    }
    return {{"id", timeline->activeSequence()}, {"name", timeline->activeName()}, {"width", state.width}, {"height", state.height},
            {"fps", state.fps()}, {"durationFrames", double(state.duration())}, {"duration", state.timecode(state.duration())},
            {"inPoint", double(state.inPoint)}, {"outPoint", double(state.outPoint)}, {"tracks", tracks}, {"clips", clips},
            {"markers", markers}, {"captions", captions}, {"sampleRate", state.sampleRate()}};
}

QString pngBase64(const QImage &image)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return QString::fromLatin1(bytes.toBase64());
}

QImage renderFrame(Timeline *timeline, qint64 frame, int width)
{
    const SequenceSet scene = timeline->scene();
    const TimelineState &state = timeline->state();
    const double scale = width > 0 ? std::min(1.0, double(width) / std::max(1, state.width)) : 1.0;
    const QSize size = (QSizeF(state.width, state.height) * scale).toSize().expandedTo(QSize(16, 9));
    Compositor compositor;
    return Compositor::flatten(compositor.layers(scene, frame, scale), size);
}

// Runs `work` on a worker thread while this one keeps serving events and
// reports `progress` (0..1, written by the worker).
bool runInThread(Call &call, const std::function<bool(std::atomic<double> &, std::atomic<bool> &)> &work, const QString &label)
{
    std::atomic<double> progress{0};
    std::atomic<bool> cancel{false};
    bool ok = false;
    QThread *thread = QThread::create([&] { ok = work(progress, cancel); });
    QEventLoop loop;
    QObject::connect(thread, &QThread::finished, &loop, &QEventLoop::quit);
    QTimer tick;
    QObject::connect(&tick, &QTimer::timeout, &loop, [&] {
        if (!call.progress(progress.load(), label))
            cancel = true;
    });
    tick.start(250);
    thread->start();
    loop.exec();
    thread->wait();
    delete thread;
    return ok;
}

QVariantList transcriptWords(Call &call)
{
    if (!call.context.transcriber)
        return {};
    return transcript::words(call.context.transcriber->sequenceTranscript());
}

QJsonArray rangesJson(const QVariantList &ranges, double fps)
{
    QJsonArray out;
    for (const QVariant &r : ranges) {
        QJsonObject o = QJsonObject::fromVariantMap(r.toMap());
        o.insert("seconds", std::round((o.value("end").toDouble() - o.value("start").toDouble()) / std::max(1.0, fps) * 100) / 100);
        out.append(o);
    }
    return out;
}

int rippleDelete(Call &call, const QVariantList &ranges, const QString &label)
{
    if (!call.context.transcriber)
        return 0;
    return call.context.transcriber->deleteRanges(ranges, label);
}

void registerReads(Registry &r)
{
    r.add({"project.info", "Project info",
           "The open project: file, sequences (id, name, format, duration), active sequence, media count and bins.",
           {}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               QJsonArray sequences;
               for (const SequenceEntry &e : timeline->library())
                   sequences.append(QJsonObject{{"id", e.id}, {"name", e.name}, {"width", e.state.width}, {"height", e.state.height},
                                                {"fps", e.state.fps()}, {"durationFrames", double(e.state.duration())},
                                                {"clips", int(e.state.clips.size())}});
               QJsonObject o{{"sequences", sequences}, {"activeSequence", timeline->activeSequence()},
                             {"canUndo", timeline->undoStack()->canUndo()}, {"undoText", timeline->undoStack()->undoText()}};
               if (call.context.project) {
                   o.insert("path", call.context.project->path());
                   o.insert("dirty", call.context.project->dirty());
               }
               if (call.context.pool)
                   o.insert("mediaCount", int(call.context.pool->paths().size()));
               o.insert("headless", call.context.headless);
               o.insert("readOnly", call.context.readOnly);
               return o;
           }});

    r.add({"media.list", "List media and bins",
           "Every item in the Project panel with its bin, duration, size, frame rate and audio, plus the bin tree.",
           {opt("bin", "integer", "Only this bin (and below); 0 is the root", 0)}, Reads, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.pool, "the media pool"))
                   return {};
               MediaPool *pool = call.context.pool;
               const int bin = int(call.integer("bin"));
               QJsonArray items;
               QSet<int> bins;
               for (const QVariant &v : pool->items()) {
                   QVariantMap item = v.toMap();
                   const QString key = item.value("path").toString();
                   const int itemBin = pool->binOf(key);
                   if (bin && !pool->isInside(itemBin, bin))
                       continue;
                   bins.insert(itemBin);
                   QJsonObject o;
                   for (const char *k : {"path", "name", "durationUs", "mediaWidth", "mediaHeight", "fps", "hasAudio", "hasVideo", "still", "offline"})
                       if (item.contains(k))
                           o.insert(k, QJsonValue::fromVariant(item.value(k)));
                   o.insert("bin", itemBin);
                   items.append(o);
               }
               QJsonArray binList;
               for (int id : bins)
                   if (id)
                       binList.append(QJsonObject{{"id", id}, {"name", pool->binName(id)}, {"parent", pool->binParent(id)}});
               return QJsonObject{{"media", items}, {"bins", binList}};
           }});

    r.add({"sequence.get", "Read the sequence",
           "The active sequence as JSON: format, tracks, clips (id, track, start, duration, in, path), markers, captions and "
           "In/Out. Frames are sequence frames. With effects, each clip's effects and every parameter's value and keyframes.",
           {opt("effects", "boolean", "Include each clip's effects and parameters", false)}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               return timeline ? sequenceJson(timeline, call.boolean("effects")) : QJsonValue();
           }});

    r.add({"sequence.activate", "Open a sequence", "Makes another sequence the active one (the open Timeline tab).",
           {arg("sequence", "integer", "Sequence id from project_info")}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->sequenceState(int(call.integer("sequence"))))
                   return failed(call, "no such sequence");
               timeline->openSequence(int(call.integer("sequence")));
               return QJsonObject{{"activeSequence", timeline->activeSequence()}};
           }});

    r.add({"sequence.applyTemplate", "Apply a format template",
           "Sets the sequence up for one kind of video: youtubeTutorial (1920x1080, webcam picture-in-picture over the screen "
           "recording, two-line subtitles), short (1080x1920, Auto Reframe, pop captions in the safe zone) or podcastClip "
           "(1080x1080, Auto Reframe, karaoke captions, -16 LUFS). Builds captions from the transcript when there is one; "
           "export_run then defaults to the template's preset settings. With newSequence, works on a copy.",
           {arg("template", "string", "Template", [] {
                QStringList ids;
                for (const formats::Template &t : formats::all())
                    ids.append(t.id);
                return ids;
            }()),
            opt("newSequence", "boolean", "Apply to a new copy of the sequence", false)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               formats::FormatTemplates templates(timeline, qobject_cast<TranscriptTools *>(call.context.objects.value("transcriptTools").data()));
               const QVariantMap result = templates.apply(call.string("template"), call.boolean("newSequence"));
               if (result.isEmpty())
                   return failed(call, "no such template, or nothing changed");
               QJsonObject out = QJsonObject::fromVariantMap(result);
               out.insert("template", QJsonObject::fromVariantMap(templates.active()));
               return out;
           }});

    r.add({"clip.get", "Read a clip", "One clip with all its effects, every parameter's value at `frame` and its keyframes.",
           {arg("clip", "integer", "Clip id"), opt("frame", "integer", "Sequence frame to read animated values at (default: clip start)", -1)},
           Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const Clip *c = timeline->state().find(int(call.integer("clip")));
               if (!c)
                   return failed(call, "no such clip");
               QJsonObject o = clipJson(timeline, timeline->state(), *c, false);
               o.insert("effects", effectsJson(timeline, c->id, call.integer("frame") < 0 ? c->start : call.integer("frame")));
               return o;
           }});

    r.add({"effect.catalog", "List effects", "Every effect type that effect_add takes, with its parameters, ranges and defaults.",
           {opt("video", "boolean", "Only video (true) or only audio (false) effects"), opt("search", "string", "Name contains")},
           Reads, [](Call &call) -> QJsonValue {
               QJsonArray out;
               const QString search = call.string("search").toLower();
               for (const EffectDef &def : effects::catalog()) {
                   if (def.intrinsic || def.layer)
                       continue;
                   if (call.args.contains("video") && def.video != call.boolean("video"))
                       continue;
                   if (!search.isEmpty() && !def.name.toLower().contains(search) && !def.type.toLower().contains(search))
                       continue;
                   QJsonArray params;
                   for (const ParamDef &p : def.params) {
                       QJsonObject o{{"key", p.key}, {"label", p.label}, {"default", p.defaultValue}, {"min", p.min}, {"max", p.max}};
                       if (!p.choices.isEmpty())
                           o.insert("choices", QJsonArray::fromStringList(p.choices));
                       params.append(o);
                   }
                   out.append(QJsonObject{{"type", def.type}, {"name", def.name}, {"category", def.category}, {"video", def.video},
                                          {"params", params}});
               }
               return out;
           }});

    r.add({"preset.list", "List effect presets", "Saved and built-in effect presets that preset_apply takes, by path.", {}, Reads,
           [](Call &call) -> QJsonValue {
               if (!need(call, call.context.presets, "the preset library"))
                   return {};
               QJsonArray out;
               for (const QVariant &p : call.context.presets->presets() + call.context.presets->builtInPresets()) {
                   const QVariantMap m = p.toMap();
                   out.append(QJsonObject{{"name", m.value("name").toString()}, {"path", m.value("path").toString()},
                                          {"video", m.value("video").toBool()}, {"description", m.value("description").toString()}});
               }
               return out;
           }});

    r.add({"history.list", "Undo history", "The undo steps, oldest first, and which one is current.", {}, Reads,
           [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               QUndoStack *stack = timeline->undoStack();
               QJsonArray steps;
               for (int i = 0; i < stack->count(); ++i)
                   steps.append(stack->text(i));
               return QJsonObject{{"steps", steps}, {"index", stack->index()}};
           }});

    r.add({"transcript.get", "Read the transcript",
           "The active sequence's transcript. With words, every word with its index (for transcript_cut), start and end "
           "frames, speaker and whisper's confidence p (0..1).",
           {opt("words", "boolean", "Return words with indexes instead of lines", true)}, Reads, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.transcriber, "the transcriber"))
                   return {};
               if (!call.boolean("words"))
                   return QJsonArray::fromVariantList(call.context.transcriber->sequenceTranscript());
               QJsonArray out;
               for (const QVariant &w : transcriptWords(call)) {
                   const QVariantMap m = w.toMap();
                   out.append(QJsonObject{{"index", m.value("index").toInt()}, {"text", m.value("text").toString()},
                                          {"start", m.value("start").toDouble()}, {"end", m.value("end").toDouble()},
                                          {"speaker", QJsonValue::fromVariant(m.value("speaker"))}, {"p", m.value("p", 1.0).toDouble()},
                                          {"filler", m.value("filler").toBool()}});
               }
               return out;
           }});

    r.add({"transcript.find", "Find words", "Where a phrase is said: word index ranges and frames, for transcript_cut.",
           {arg("text", "string", "Phrase to find (case and punctuation ignored)")}, Reads, [](Call &call) -> QJsonValue {
               return QJsonArray::fromVariantList(transcript::find(transcriptWords(call), call.string("text")));
           }});

    r.add({"transcript.fillers", "Find filler words",
           "Every filler word hit (um, uh, you know, I mean, plus extra phrases) as word ranges and frames, to preview "
           "before transcript_remove_fillers.",
           {list("extra", "string", "More filler phrases, like \"like\" or \"sort of\"", false)}, Reads, [](Call &call) -> QJsonValue {
               QStringList extra;
               for (const QJsonValue v : call.array("extra"))
                   extra.append(v.toString());
               return QJsonArray::fromVariantList(transcript::fillers(transcriptWords(call), extra));
           }});

    r.add({"transcript.takes", "Find repeated takes",
           "Sentences said again soon after (a retake). Each hit is an earlier take to drop, with the kept take's word range.",
           {opt("threshold", "number", "How alike (0..1) two sentences must be", 0.6)}, Reads, [](Call &call) -> QJsonValue {
               const double fps = call.context.timeline ? call.context.timeline->state().fps() : 30;
               return QJsonArray::fromVariantList(
                   transcript::repeatedTakes(transcriptWords(call), call.number("threshold"), 2, std::llround(fps * 0.6)));
           }});

    r.add({"transcript.lowConfidence", "Unsure words", "Words whisper was unsure of (confidence p below the threshold).",
           {opt("threshold", "number", "Confidence below which a word is listed", 0.5)}, Reads, [](Call &call) -> QJsonValue {
               return QJsonArray::fromVariantList(transcript::lowConfidence(transcriptWords(call), call.number("threshold")));
           }});

    r.add({"audio.summary", "Audio summary",
           "Measures the sequence's mix (or a frame range): integrated loudness (LUFS), true and sample peak, loudness range, "
           "silent ranges and a coarse waveform of peak dB, so the sound can be judged without listening.",
           {opt("start", "integer", "First frame", 0), opt("end", "integer", "End frame (default: sequence end)", -1),
            opt("threshold", "number", "Silence threshold in dBFS", -45.0), opt("minSeconds", "number", "Shortest silence listed", 0.5),
            opt("padSeconds", "number", "Kept either side of a silence", 0.0), opt("buckets", "integer", "Waveform points", 60)},
           Reads | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const TimelineState &state = timeline->state();
               const double fps = std::max(1.0, state.fps());
               const qint64 from = std::max<qint64>(0, call.integer("start"));
               const qint64 to = call.integer("end") > from ? call.integer("end") : state.duration();
               const SequenceSet scene = timeline->scene();
               silence::Levels levels;
               runInThread(call, [&](std::atomic<double> &progress, std::atomic<bool> &cancel) {
                   levels = silence::measure(scene, from, to, [&](double p) {
                       progress = p;
                       return !cancel.load();
                   });
                   return true;
               }, "Measuring audio");
               return silence::summary(levels, call.number("threshold"), std::llround(call.number("minSeconds") * fps),
                                       std::llround(call.number("padSeconds") * fps), int(call.integer("buckets")));
           }});

    r.add({"audio.silences", "Find silences",
           "Silent stretches of the mix from its levels: quieter than the threshold for at least minSeconds, shrunk by "
           "padSeconds each side. Shown as red ranges in the app before audio_remove_silences.",
           {opt("threshold", "number", "dBFS", -45.0), opt("minSeconds", "number", "Shortest silence", 0.5),
            opt("padSeconds", "number", "Kept either side", 0.1)},
           Reads | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const double fps = std::max(1.0, timeline->state().fps());
               const SequenceSet scene = timeline->scene();
               const qint64 to = timeline->state().duration();
               silence::Levels levels;
               runInThread(call, [&](std::atomic<double> &progress, std::atomic<bool> &cancel) {
                   levels = silence::measure(scene, 0, to, [&](double p) {
                       progress = p;
                       return !cancel.load();
                   });
                   return true;
               }, "Measuring audio");
               QVariantList ranges;
               for (const silence::Range &range : silence::silentRanges(levels.rmsDb, 0, call.number("threshold"),
                                                                        std::llround(call.number("minSeconds") * fps),
                                                                        std::llround(call.number("padSeconds") * fps)))
                   ranges.append(QVariantMap{{"start", range.start}, {"end", range.end}});
               if (auto *tools = call.context.objects.value("transcriptTools").data())
                   QMetaObject::invokeMethod(tools, "setPreview", Q_ARG(QVariantList, ranges), Q_ARG(QString, QStringLiteral("silence")));
               return rangesJson(ranges, fps);
           }});

    r.add({"frame.render", "Render a frame",
           "Renders one frame of the sequence to PNG and returns it as an image, so the result can be looked at.",
           {arg("frame", "integer", "Sequence frame"), opt("width", "integer", "Output width in pixels (0 full size)", 640),
            opt("path", "string", "Also save the PNG here")},
           Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const QImage image = renderFrame(timeline, call.integer("frame"), int(call.integer("width")));
               QJsonObject o{{"frame", double(call.integer("frame"))}, {"width", image.width()}, {"height", image.height()},
                             {"timecode", timeline->state().timecode(call.integer("frame"))}};
               if (!call.string("path").isEmpty()) {
                   if (!image.save(call.string("path")))
                       return failed(call, "couldn't write " + call.string("path"));
                   o.insert("path", QFileInfo(call.string("path")).absoluteFilePath());
               }
               call.content.append(QJsonObject{{"type", "image"}, {"data", pngBase64(image)}, {"mimeType", "image/png"}});
               return o;
           }});

    r.add({"frame.contactSheet", "Contact sheet",
           "A grid of frames spread over the sequence (or a range) with their timecodes, as one PNG image.",
           {opt("count", "integer", "How many frames", 12), opt("columns", "integer", "Frames per row", 4),
            opt("width", "integer", "Width of each frame in pixels", 240), opt("start", "integer", "First frame", 0),
            opt("end", "integer", "End frame (default: sequence end)", -1), opt("path", "string", "Also save the PNG here")},
           Reads | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const TimelineState &state = timeline->state();
               const qint64 from = std::max<qint64>(0, call.integer("start"));
               const qint64 to = call.integer("end") > from ? call.integer("end") : state.duration();
               const int count = int(std::clamp<qint64>(call.integer("count"), 1, 64));
               const int columns = int(std::clamp<qint64>(call.integer("columns"), 1, count));
               const int cell = int(std::clamp<qint64>(call.integer("width"), 64, 960));
               const int cellH = int(std::round(cell * double(state.height) / std::max(1, state.width)));
               const int label = 18, rows = (count + columns - 1) / columns;
               QImage sheet(columns * cell, rows * (cellH + label), QImage::Format_RGB32);
               sheet.fill(QColor("#1e1e1e"));
               QPainter painter(&sheet);
               QFont font = painter.font();
               font.setPixelSize(12);
               painter.setFont(font);
               QJsonArray frames;
               for (int i = 0; i < count; ++i) {
                   const qint64 frame = from + (to - from) * (2 * i + 1) / (2 * count);
                   const QImage image = renderFrame(timeline, frame, cell);
                   const int x = (i % columns) * cell, y = (i / columns) * (cellH + label);
                   painter.drawImage(QRect(x, y, cell, cellH), image);
                   painter.setPen(QColor("#d0d0d0"));
                   painter.drawText(QRect(x + 4, y + cellH, cell - 8, label), Qt::AlignVCenter | Qt::AlignLeft,
                                    QStringLiteral("%1  #%2").arg(state.timecode(frame)).arg(frame));
                   frames.append(double(frame));
                   if (!call.progress(double(i + 1) / count, "Rendering frames"))
                       break;
               }
               painter.end();
               QJsonObject o{{"frames", frames}, {"width", sheet.width()}, {"height", sheet.height()}};
               if (!call.string("path").isEmpty()) {
                   if (!sheet.save(call.string("path")))
                       return failed(call, "couldn't write " + call.string("path"));
                   o.insert("path", QFileInfo(call.string("path")).absoluteFilePath());
               }
               call.content.append(QJsonObject{{"type", "image"}, {"data", pngBase64(sheet)}, {"mimeType", "image/png"}});
               return o;
           }});

    r.add({"export.presets", "Export presets", "The export presets this machine's ffmpeg can encode (ids for export_run).", {},
           Reads, [](Call &) -> QJsonValue {
               QJsonArray list;
               for (const Exporter::Preset &p : Exporter::availablePresets())
                   list.append(QJsonObject{{"id", p.id}, {"label", p.label}, {"extension", p.extension}, {"kind", p.kind}});
               return list;
           }});
}

void registerEdits(Registry &r)
{
    r.add({"media.import", "Import media", "Adds files to the Project panel (into a bin, if given). Returns what came in.",
           {list("paths", "string", "Absolute file paths"), opt("bin", "integer", "Bin id", 0)}, Edits, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.pool, "the media pool"))
                   return {};
               QJsonArray added, failedPaths;
               for (const QJsonValue v : call.array("paths")) {
                   const QString path = QFileInfo(v.toString()).absoluteFilePath();
                   const MediaInfo info = MediaInfo::probe(path);
                   if (!info.valid) {
                       failedPaths.append(QJsonObject{{"path", path}, {"error", info.error}});
                       continue;
                   }
                   // Media import isn't on the undo stack: a dry run only checks.
                   if (call.dryRun || call.context.pool->addNow(path, int(call.integer("bin"))))
                       added.append(QJsonObject{{"path", path}, {"durationUs", double(info.durationUs)}, {"hasVideo", info.hasVideo},
                                                {"hasAudio", info.hasAudio}, {"width", info.width}, {"height", info.height}});
               }
               if (added.isEmpty() && !failedPaths.isEmpty())
                   return failed(call, failedPaths.first().toObject().value("error").toString());
               return QJsonObject{{"imported", added}, {"failed", failedPaths}};
           }});

    r.add({"media.remove", "Remove media", "Removes items from the project; clips using them go offline. Destructive.",
           {list("paths", "string", "Media paths")}, Edits | Destructive, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.pool, "the media pool"))
                   return {};
               int n = 0;
               for (const QJsonValue v : call.array("paths"))
                   if (call.context.pool->paths().contains(v.toString())) {
                       if (!call.dryRun)
                           call.context.pool->remove(v.toString());
                       ++n;
                   }
               return QJsonObject{{"removed", n}};
           }});

    r.add({"clip.place", "Place media",
           "Puts a media file (imported first if needed) on the timeline at a frame: overwrite, or insert to push later clips "
           "along. Video and audio land on the targeted tracks unless a track is given. Returns the new clips.",
           {arg("path", "string", "Media path"), opt("frame", "integer", "Sequence frame (default: the end)", -1),
            opt("track", "integer", "Track index (default: targeted)", -1), opt("insert", "boolean", "Insert instead of overwrite", false),
            opt("inSeconds", "number", "Source In point in seconds", -1.0), opt("outSeconds", "number", "Source Out point in seconds", -1.0)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const QString path = QFileInfo(call.string("path")).absoluteFilePath();
               if (call.context.pool && !call.context.pool->paths().contains(path) && !call.context.pool->addNow(path))
                   return failed(call, "couldn't import " + path);
               const qint64 frame = call.integer("frame") >= 0 ? call.integer("frame") : timeline->duration();
               const qint64 inUs = call.number("inSeconds") >= 0 ? qint64(call.number("inSeconds") * 1e6) : -1;
               const qint64 outUs = call.number("outSeconds") >= 0 ? qint64(call.number("outSeconds") * 1e6) : -1;
               const QVariantList placed = timeline->placeMedia(path, frame, int(call.integer("track")), call.boolean("insert"), inUs, outUs);
               if (placed.isEmpty())
                   return failed(call, "nothing was placed (locked or missing track?)");
               QJsonArray clips;
               for (const QVariant &id : placed)
                   if (const Clip *c = timeline->state().find(id.toInt()))
                       clips.append(clipJson(timeline, timeline->state(), *c, false));
               return QJsonObject{{"clips", clips}};
           }});

    r.add({"clip.trim", "Trim a clip",
           "Moves a clip's head (start) or tail (end) edge by delta frames (positive moves it later). With ripple, later "
           "clips follow.",
           {arg("clip", "integer", "Clip id"), arg("edge", "string", "Which edge", {"head", "tail"}), arg("delta", "integer", "Frames"),
            opt("ripple", "boolean", "Ripple trim", false)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->trimClip(int(call.integer("clip")), call.string("edge") == "head", call.integer("delta"), call.boolean("ripple")))
                   return failed(call, "the trim didn't apply (no media left, or blocked)");
               const Clip *c = timeline->state().find(int(call.integer("clip")));
               return c ? QJsonValue(clipJson(timeline, timeline->state(), *c, false)) : QJsonValue(true);
           }});

    r.add({"clip.split", "Split", "Cuts one clip (or, without a clip, every clip on unlocked tracks) at a frame.",
           {arg("frame", "integer", "Sequence frame"), opt("clip", "integer", "Clip id (default: all tracks)", -1)}, Edits,
           [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const bool ok = call.integer("clip") >= 0 ? timeline->splitClip(int(call.integer("clip")), call.integer("frame"))
                                                         : timeline->splitAt(call.integer("frame"));
               if (!ok)
                   return failed(call, "nothing to split there");
               return QJsonObject{{"clips", int(timeline->state().clips.size())}};
           }});

    r.add({"clip.delete", "Delete clips", "Removes clips; with ripple the gap closes.",
           {list("clips", "integer", "Clip ids"), opt("ripple", "boolean", "Ripple delete", false)}, Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               timeline->selectIds(call.ids("clips"));
               if (timeline->selection().isEmpty())
                   return failed(call, "no such clips");
               if (!timeline->deleteSelection(call.boolean("ripple")))
                   return failed(call, "couldn't delete");
               return QJsonObject{{"clips", int(timeline->state().clips.size())}};
           }});

    r.add({"range.delete", "Delete a range",
           "Takes frames [start, end) out of every unlocked track: ripple (extract, later clips move up) or lift (leave a gap).",
           {arg("start", "integer", "First frame"), arg("end", "integer", "End frame (exclusive)"), opt("ripple", "boolean", "Extract", true)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const qint64 a = call.integer("start"), b = call.integer("end");
               if (b <= a)
                   return failed(call, "end must be after start");
               const bool ok = timeline->editWith(QObject::tr("Delete Range"), [&](TimelineState &state) {
                   state.lift(a, b, call.boolean("ripple"));
               });
               if (!ok)
                   return failed(call, "nothing in that range");
               return QJsonObject{{"durationFrames", double(timeline->duration())}};
           }});

    r.add({"clip.move", "Move clips", "Moves clips by frames in time and by tracks up (negative) or down.",
           {list("clips", "integer", "Clip ids"), arg("frames", "integer", "Frames later (negative: earlier)"),
            opt("tracks", "integer", "Tracks to move by", 0)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->moveClips(call.ids("clips"), call.integer("frames"), int(call.integer("tracks"))))
                   return failed(call, "the move didn't apply (overlap with a locked track or before frame 0?)");
               QJsonArray clips;
               for (const QVariant &id : call.ids("clips"))
                   if (const Clip *c = timeline->state().find(id.toInt()))
                       clips.append(clipJson(timeline, timeline->state(), *c, false));
               return QJsonObject{{"clips", clips}};
           }});

    r.add({"clip.set", "Set a clip property",
           "Sets one clip property on clips: opacity, scale, x, y, rotation, volume, enabled, name and the other keys "
           "sequence_get shows.",
           {list("clips", "integer", "Clip ids"), arg("key", "string", "Property"), arg("value", "any", "New value")}, Edits,
           [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->setClipValue(call.ids("clips"), call.string("key"), call.args.value("value").toVariant()))
                   return failed(call, "nothing changed");
               return true;
           }});

    r.add({"effect.add", "Add an effect", "Adds an effect (a type from effect_catalog) to the end of each clip's effect list.",
           {list("clips", "integer", "Clip ids"), arg("type", "string", "Effect type")}, Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!effects::find(call.string("type")))
                   return failed(call, "no effect type \"" + call.string("type") + "\" (see effect_catalog)");
               if (!timeline->addEffect(call.ids("clips"), call.string("type")))
                   return failed(call, "couldn't add it (a video effect on audio, or the reverse?)");
               QJsonArray out;
               for (const QVariant &id : call.ids("clips"))
                   if (const Clip *c = timeline->state().find(id.toInt()))
                       out.append(QJsonObject{{"clip", c->id}, {"index", int(c->effects.size()) - 1}});
               return QJsonObject{{"added", out}};
           }});

    r.add({"effect.remove", "Remove an effect", "Removes the effect at an index from a clip.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index")}, Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->removeEffect(int(call.integer("clip")), int(call.integer("effect"))))
                   return failed(call, "no such effect");
               return true;
           }});

    r.add({"effect.setParam", "Set a parameter",
           "Sets an effect parameter. On an animated parameter the value goes in as a keyframe at `frame`.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index (clip_get lists them)"),
            arg("param", "string", "Parameter key"), arg("value", "number", "Value"), opt("frame", "integer", "Sequence frame for animated values", -1)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const Clip *c = timeline->state().find(int(call.integer("clip")));
               if (!c)
                   return failed(call, "no such clip");
               const qint64 frame = call.integer("frame") >= 0 ? call.integer("frame") : c->start;
               if (!timeline->setParam(c->id, int(call.integer("effect")), call.string("param"), call.number("value"), frame))
                   return failed(call, "nothing changed (wrong effect index or parameter key?)");
               return true;
           }});

    r.add({"keyframe.add", "Add a keyframe", "Animates a parameter (if it wasn't) and sets a keyframe at a sequence frame.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index"), arg("param", "string", "Parameter key"),
            arg("frame", "integer", "Sequence frame"), arg("value", "number", "Value")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int id = int(call.integer("clip")), index = int(call.integer("effect"));
               const Clip *c = timeline->state().find(id);
               if (!c || index < 0 || index >= c->effects.size())
                   return failed(call, "no such clip or effect");
               const qint64 frame = call.integer("frame");
               bool animatable = false;
               if (const EffectDef *def = effects::find(c->effects[index].type))
                   for (const ParamDef &p : def->params)
                       animatable |= p.key == call.string("param") && p.animatable;
               if (!animatable)
                   return failed(call, "\"" + call.string("param") + "\" can't be animated on this effect");
               if (!c->effects[index].params.value(call.string("param")).animated())
                   timeline->setAnimated(id, index, call.string("param"), true, frame);
               timeline->setParam(id, index, call.string("param"), call.number("value"), frame);
               return QJsonObject{{"clip", id}, {"effect", index}, {"param", call.string("param")}, {"frame", double(frame)}};
           }});

    r.add({"preset.apply", "Apply a preset", "Applies an effect preset (a path from preset_list) to clips.",
           {arg("preset", "string", "Preset path"), list("clips", "integer", "Clip ids")}, Edits, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.presets, "the preset library"))
                   return {};
               if (!call.context.presets->applyPreset(call.string("preset"), call.ids("clips")))
                   return failed(call, "couldn't apply it");
               return true;
           }});

    r.add({"caption.add", "Add a caption", "Adds a caption on the active caption track.",
           {arg("start", "integer", "First frame"), arg("duration", "integer", "Frames"), arg("text", "string", "Text")}, Edits,
           [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int id = timeline->addCaption(call.integer("start"), call.integer("duration"), call.string("text"));
               if (id <= 0)
                   return failed(call, "couldn't add the caption");
               return QJsonObject{{"id", id}};
           }});

    r.add({"marker.add", "Add a marker", "Adds a sequence marker at a frame, with a name and comment.",
           {arg("frame", "integer", "Sequence frame"), opt("name", "string", "Name", ""), opt("comment", "string", "Comment", ""),
            opt("duration", "integer", "Frames", 0), opt("color", "integer", "0 green, 1 red, 2 purple, 3 orange, 4 yellow, 5 white, 6 blue, 7 cyan", 0)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const qint64 frame = call.integer("frame");
               timeline->addMarker(frame);
               timeline->editMarker(frame, frame, call.integer("duration"), call.string("name"), call.string("comment"), int(call.integer("color")));
               return QJsonObject{{"frame", double(frame)}};
           }});

    r.add({"inout.set", "Set In and Out", "Sets the sequence In and Out points (frames); -1 clears one.",
           {opt("in", "integer", "In frame", -1), opt("out", "integer", "Out frame", -1)}, Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (call.integer("in") < 0 && call.integer("out") < 0)
                   timeline->clearInOut();
               if (call.integer("in") >= 0)
                   timeline->setInPoint(call.integer("in"));
               if (call.integer("out") >= 0)
                   timeline->setOutPoint(call.integer("out"));
               return QJsonObject{{"in", double(timeline->state().inPoint)}, {"out", double(timeline->state().outPoint)}};
           }});

    // Undo and redo move along the stack rather than add to it, so they
    // run outside a request's undo step (flagged Reads) and check
    // read-only mode themselves.
    r.add({"edit.undo", "Undo", "Undoes the last step (an agent request is one step).", {}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (call.context.readOnly)
                   return failed(call, "read-only mode");
               if (!timeline->undoStack()->canUndo())
                   return failed(call, "nothing to undo");
               const QString text = timeline->undoStack()->undoText();
               timeline->undo();
               return QJsonObject{{"undid", text}};
           }});

    r.add({"edit.redo", "Redo", "Redoes the last undone step.", {}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (call.context.readOnly)
                   return failed(call, "read-only mode");
               if (!timeline->undoStack()->canRedo())
                   return failed(call, "nothing to redo");
               const QString text = timeline->undoStack()->redoText();
               timeline->redo();
               return QJsonObject{{"redid", text}};
           }});

    // ---- Transcript-addressed edits ---------------------------------------------

    r.add({"transcript.cut", "Cut words",
           "Ripple-deletes the words from index `from` to `to` (inclusive, from transcript_get) out of every sync-locked track.",
           {arg("from", "integer", "First word index"), arg("to", "integer", "Last word index")}, Edits, [](Call &call) -> QJsonValue {
               const QVariantList words = transcriptWords(call);
               if (words.isEmpty())
                   return failed(call, "the sequence has no transcript");
               if (call.integer("from") < 0 || call.integer("from") >= words.size() || call.integer("to") < call.integer("from"))
                   return failed(call, QStringLiteral("word indexes run 0 to %1").arg(words.size() - 1));
               const QVariantMap range = transcript::span(words, int(call.integer("from")), int(call.integer("to")));
               if (rippleDelete(call, {range}, QObject::tr("Cut Words")) == 0)
                   return failed(call, "nothing was cut");
               return QJsonObject::fromVariantMap(range);
           }});

    r.add({"transcript.removeFillers", "Remove filler words", "Ripple-deletes every filler word hit transcript_fillers finds.",
           {list("extra", "string", "More filler phrases", false)}, Edits, [](Call &call) -> QJsonValue {
               QStringList extra;
               for (const QJsonValue v : call.array("extra"))
                   extra.append(v.toString());
               const QVariantList hits = transcript::fillers(transcriptWords(call), extra);
               const int n = rippleDelete(call, hits, QObject::tr("Delete Filler Words"));
               return QJsonObject{{"removed", n}};
           }});

    r.add({"transcript.removeTakes", "Remove repeated takes", "Ripple-deletes the earlier takes transcript_takes finds, keeping the last.",
           {opt("threshold", "number", "How alike (0..1)", 0.6)}, Edits, [](Call &call) -> QJsonValue {
               const double fps = call.context.timeline ? call.context.timeline->state().fps() : 30;
               const QVariantList takes = transcript::repeatedTakes(transcriptWords(call), call.number("threshold"), 2, std::llround(fps * 0.6));
               return QJsonObject{{"removed", rippleDelete(call, takes, QObject::tr("Remove Repeated Takes"))}};
           }});

    r.add({"audio.removeSilences", "Remove silences",
           "Ripple-deletes the silent stretches of the mix (threshold dBFS, shortest silence, padding kept either side).",
           {opt("threshold", "number", "dBFS", -45.0), opt("minSeconds", "number", "Shortest silence", 0.5),
            opt("padSeconds", "number", "Kept either side", 0.1)},
           Edits | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const double fps = std::max(1.0, timeline->state().fps());
               const SequenceSet scene = timeline->scene();
               const qint64 to = timeline->state().duration();
               silence::Levels levels;
               runInThread(call, [&](std::atomic<double> &progress, std::atomic<bool> &cancel) {
                   levels = silence::measure(scene, 0, to, [&](double p) {
                       progress = p;
                       return !cancel.load();
                   });
                   return true;
               }, "Measuring audio");
               QVariantList ranges;
               for (const silence::Range &range : silence::silentRanges(levels.rmsDb, 0, call.number("threshold"),
                                                                        std::llround(call.number("minSeconds") * fps),
                                                                        std::llround(call.number("padSeconds") * fps)))
                   ranges.append(QVariantMap{{"start", range.start}, {"end", range.end}});
               // Ripple deletes need sync-locked tracks, not the transcriber.
               QVector<QPair<qint64, qint64>> spans;
               for (const QVariant &v : ranges)
                   spans.append({v.toMap().value("start").toLongLong(), v.toMap().value("end").toLongLong()});
               int n = 0;
               timeline->editWith(QObject::tr("Remove Silences"), [&](TimelineState &state) {
                   for (auto it = spans.crbegin(); it != spans.crend(); ++it)
                       if (state.lift(it->first, it->second, true))
                           ++n;
               });
               return QJsonObject{{"removed", n}, {"ranges", rangesJson(ranges, fps)}};
           }});

    r.add({"transcript.fixWord", "Fix a word",
           "Corrects one transcript word (by index) in place; its timing stays, and captions showing it change too.",
           {arg("index", "integer", "Word index"), arg("text", "string", "Correct spelling")}, Edits, [](Call &call) -> QJsonValue {
               auto *tools = qobject_cast<TranscriptTools *>(call.context.objects.value("transcriptTools").data());
               if (!need(call, tools, "transcript tools"))
                   return {};
               if (call.dryRun)
                   return QJsonObject{{"wouldFix", int(call.integer("index"))}};
               if (!tools->fixWord(int(call.integer("index")), call.string("text")))
                   return failed(call, "no such word");
               return true;
           }});

    r.add({"transcript.renameSpeaker", "Rename a speaker", "Names a speaker (\"1\" to \"Ana\") everywhere the transcript shows it.",
           {arg("speaker", "string", "Speaker number"), arg("name", "string", "Name (empty to reset)")}, Edits, [](Call &call) -> QJsonValue {
               auto *tools = qobject_cast<TranscriptTools *>(call.context.objects.value("transcriptTools").data());
               if (!need(call, tools, "transcript tools"))
                   return {};
               if (!call.dryRun)
                   tools->renameSpeaker(call.string("speaker"), call.string("name"));
               return QJsonObject{{"speaker", call.string("speaker")}, {"name", call.string("name")}};
           }});

    r.add({"transcript.vocabulary", "Set the vocabulary",
           "Words whisper should spell my way (names, product terms), sent as its prompt on the next transcription.",
           {arg("words", "string", "Comma or space separated terms")}, Edits, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.project, "the project"))
                   return {};
               if (!call.dryRun)
                   call.context.project->setSettings({{"transcriptVocabulary", call.string("words").trimmed()}});
               return true;
           }});

    // ---- Animated captions ---------------------------------------------------------

    r.add({"captions.animate", "Animated captions",
           "Makes captions from the transcript's word times with a style preset that lights the current word (pop, bounce, "
           "typewriter, box, karaoke), cut by line rules, replacing the active caption track's captions.",
           {opt("preset", "string", "Look", "pop", captionanim::presetNames()), opt("maxWordsPerLine", "integer", "Words a line", 4),
            opt("maxCharsPerLine", "integer", "Characters a line", 28), opt("lines", "integer", "Lines a caption", 1),
            opt("breakAtPunctuation", "boolean", "End lines at commas and captions at full stops", true),
            opt("pauseSeconds", "number", "A pause this long starts a new caption", 0.5),
            list("keywords", "string", "Words to emphasize; \"word=emoji\" adds an emoji", false),
            opt("autoEmphasis", "boolean", "Also emphasize each caption's longest word", false)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const QVariantList words = transcriptWords(call);
               if (words.isEmpty())
                   return failed(call, "the sequence has no transcript with words");
               captionanim::Rules rules;
               rules.maxWordsPerLine = int(std::max<qint64>(1, call.integer("maxWordsPerLine")));
               rules.maxCharsPerLine = int(std::max<qint64>(4, call.integer("maxCharsPerLine")));
               rules.linesPerCaption = int(std::clamp<qint64>(call.integer("lines"), 1, 3));
               rules.breakAtPunctuation = call.boolean("breakAtPunctuation");
               rules.pauseSeconds = call.number("pauseSeconds");
               CaptionStyle style = captionanim::preset(call.string("preset"));
               for (const QJsonValue v : call.array("keywords"))
                   style.keywords.append(v.toString());
               style.autoEmphasis = call.boolean("autoEmphasis");
               const QVector<Caption> made = captionanim::build(words, rules, timeline->state().fps());
               int count = 0;
               timeline->editWith(QObject::tr("Animated Captions"), [&](TimelineState &state) {
                   count = captionanim::install(state, made, style, QObject::tr("Animated %1").arg(call.string("preset")));
               });
               return QJsonObject{{"captions", count}, {"preset", call.string("preset")}};
           }});

    r.add({"captions.dodgeFaces", "Move captions off faces",
           "Looks for faces under each caption (at its middle frame) and moves the caption to the top or middle when it "
           "would cover one, inside the 9x16 safe zone on vertical video.",
           {}, Edits | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const TimelineState &state = timeline->state();
               const QSize frameSize(state.width, state.height);
               QHash<int, QString> places;
               int moved = 0, i = 0;
               for (const Caption &c : state.captions) {
                   if (c.track != state.activeCaptionTrack)
                       continue;
                   // Faces from the picture without its captions.
                   TimelineState bare = state;
                   bare.showCaptions = false;
                   SequenceSet scene = timeline->scene();
                   scene.sequences[scene.root] = bare;
                   Compositor compositor;
                   const double scale = std::min(1.0, 480.0 / std::max(1, state.width));
                   const QImage picture = Compositor::flatten(compositor.layers(scene, c.start + c.duration / 2, scale),
                                                              (QSizeF(frameSize) * scale).toSize());
                   const QString place = captionanim::dodge(c, state.captionStyleFor(c), frameSize, facefind::faces(picture));
                   places.insert(c.id, place);
                   if (!place.isEmpty())
                       ++moved;
                   if (!call.progress(double(++i) / std::max<qsizetype>(1, state.captions.size()), "Finding faces"))
                       break;
               }
               timeline->editWith(QObject::tr("Move Captions off Faces"), [&](TimelineState &next) {
                   for (Caption &c : next.captions)
                       if (places.contains(c.id))
                           c.place = places.value(c.id);
               });
               return QJsonObject{{"moved", moved}, {"checked", int(places.size())}};
           }});

    r.add({"export.run", "Export",
           "Renders and encodes the sequence (or its In to Out, or a range) to a file with an export preset, reporting progress. "
           "Overwriting an existing file is destructive.",
           {arg("output", "string", "Output file"), opt("preset", "string", "Preset id from export_presets"),
            opt("inOut", "boolean", "Only In to Out", false), opt("start", "integer", "First frame", -1), opt("end", "integer", "End frame", -1),
            opt("overwrite", "boolean", "Replace an existing file", false)},
           Reads | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const QString output = QFileInfo(call.string("output")).absoluteFilePath();
               if (QFileInfo::exists(output) && !call.boolean("overwrite"))
                   return failed(call, output + " exists: pass \"overwrite\": true to replace it");
               if (QFileInfo::exists(output) && call.context.confirm && !call.context.confirm("An agent wants to overwrite " + output + "."))
                   return failed(call, "declined in the app");
               if (call.context.readOnly)
                   return failed(call, "read-only mode: export writes a file");
               QString preset = call.string("preset");
               // A sequence set up from a format template exports with its preset.
               QVariantMap overrides = formats::exportDefaults(timeline->state(), &preset);
               if (preset.isEmpty()) {
                   const auto presets = Exporter::availablePresets();
                   if (presets.isEmpty())
                       return failed(call, "ffmpeg has none of the supported encoders");
                   preset = presets.first().id;
               }
               if (call.integer("start") >= 0 && call.integer("end") > call.integer("start")) {
                   overrides["rangeIn"] = call.integer("start");
                   overrides["rangeOut"] = call.integer("end");
               }
               qint64 from = 0, to = 0;
               Exporter::range(timeline->state(), call.boolean("inOut"), overrides, &from, &to);
               const SequenceSet scene = timeline->scene();
               QString error, renderer;
               const bool ok = runInThread(call, [&](std::atomic<double> &progress, std::atomic<bool> &cancel) {
                   return Exporter::run(scene, from, to, output, preset, [&](double p) {
                       progress = p;
                       return !cancel.load();
                   }, &error, true, {}, &renderer, Exporter::Settings::fromMap(overrides));
               }, "Exporting");
               if (!ok)
                   return failed(call, error.isEmpty() ? QStringLiteral("the export stopped") : error);
               return QJsonObject{{"output", output}, {"preset", preset}, {"frames", double(to - from)}, {"renderer", renderer}};
           }});
}

void registerApp(Registry &r)
{
    r.add({"project.save", "Save the project", "Saves the project (to a new path, if given). Headless sessions save after each edit anyway.",
           {opt("path", "string", "Save as this file")}, Reads, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.project, "the project"))
                   return {};
               if (call.context.readOnly)
                   return failed(call, "read-only mode");
               if (!call.context.project->save(call.string("path")))
                   return failed(call, "couldn't save");
               return QJsonObject{{"path", call.context.project->path()}};
           }});

    r.add({"commands.list", "List every command",
           "Every command this session can run, with its JSON Schema: the tools listed here plus the app's own methods "
           "(timeline.*, mediaPool.*...) and, in the running app, its menu commands. Filter by prefix or text.",
           {opt("filter", "string", "Only ids containing this"), opt("schemas", "boolean", "Include argument schemas", false)}, Reads,
           [](Call &call) -> QJsonValue {
               QJsonArray out;
               const QString filter = call.string("filter").toLower();
               for (const Command &c : Registry::instance().commandsFor(call.context)) {
                   if (!filter.isEmpty() && !c.id.toLower().contains(filter) && !c.description.toLower().contains(filter))
                       continue;
                   QJsonObject o{{"id", c.id}, {"name", Registry::toolName(c.id)}, {"title", c.title},
                                 {"edits", bool(c.flags & (Edits | Destructive))}};
                   if (call.boolean("schemas")) {
                       o.insert("description", c.description);
                       o.insert("inputSchema", Registry::inputSchema(c));
                   }
                   out.append(o);
               }
               if (call.context.uiCommands)
                   for (const QJsonValue v : call.context.uiCommands()) {
                       const QJsonObject ui = v.toObject();
                       if (filter.isEmpty() || ui.value("id").toString().toLower().contains(filter)
                           || ui.value("label").toString().toLower().contains(filter))
                           out.append(QJsonObject{{"id", "ui:" + ui.value("id").toString()}, {"title", ui.value("label").toString()},
                                                  {"category", ui.value("category").toString()}, {"runWith", "ui_run"}});
                   }
               return out;
           }});

    r.add({"command.run", "Run any command",
           "Runs any command commands_list shows by id, with its arguments: the app's own methods (\"timeline.splitClip\") "
           "and everything else in the registry.",
           {arg("id", "string", "Command id"), opt("args", "object", "Arguments", QJsonObject())}, Edits, [](Call &call) -> QJsonValue {
               if (call.string("id") == "command.run" || call.string("id") == "command_run")
                   return failed(call, "command_run can't run itself");
               // Already inside this request's undo step: no second one.
               Outcome o = Registry::instance().call(call.context, call.string("id"), call.args.value("args").toObject(), {}, call.progress);
               if (!o.ok)
                   return failed(call, o.error);
               for (const QJsonValue v : o.content)
                   call.content.append(v);
               return o.value;
           }});

    r.add({"ui.run", "Run a menu command",
           "Runs one of the app window's own commands by id (\"edit.selectAll\", \"clip.toggleLink\"...; commands_list with "
           "a filter shows them). Only when attached to the running app.",
           // Not wrapped in an Agent step: a menu command is one step of its
           // own, and Undo and Redo can't run inside an open step.
           {arg("id", "string", "Command id without the ui: prefix")}, Reads | NeedsWindow, [](Call &call) -> QJsonValue {
               if (!call.context.runUiCommand)
                   return failed(call, "only in the running app");
               if (call.context.readOnly)
                   return failed(call, "read-only mode");
               if (call.dryRun)
                   return QJsonObject{{"wouldRun", call.string("id")}};
               if (!call.context.runUiCommand(call.string("id")))
                   return failed(call, "no such command, or it is disabled now");
               return true;
           }});

    r.add({"job.start", "Start a background job",
           "Starts long analysis in the background and returns a job id to poll with job_status: transcribe (scope: sequence, "
           "selection, inout or bin), silences, export; matte (clip, mode subject|plate|key, frame, points [{x, y, include}] in "
           "frame fractions: Remove Background, analyzed through the clip), autozoom (clip, from clicks|motion, scale) and "
           "track (clip, target, frame, x, y in sequence pixels; or face: true for the auto face blur).",
           {arg("kind", "string", "What to run", jobs::kinds()), opt("args", "object", "Arguments for it", QJsonObject())}, Reads,
           [](Call &call) -> QJsonValue {
               QString error;
               const int id = jobs::start(call.context, call.string("kind"), call.args.value("args").toObject(), &error);
               if (id <= 0)
                   return failed(call, error);
               return jobs::status(id);
           }});

    r.add({"job.status", "Job status", "A job's state (running, done, failed, cancelled), progress 0..1 and, when done, its result.",
           {opt("id", "integer", "Job id (default: all jobs)", 0)}, Reads, [](Call &call) -> QJsonValue {
               if (call.integer("id") > 0) {
                   const QJsonObject o = jobs::status(int(call.integer("id")));
                   if (o.isEmpty())
                       return failed(call, "no such job");
                   return o;
               }
               return jobs::all();
           }});

    r.add({"job.wait", "Wait for a job", "Waits (up to timeoutSeconds) for a job to finish, reporting its progress, and returns its status.",
           {arg("id", "integer", "Job id"), opt("timeoutSeconds", "number", "Longest wait", 600.0)}, Reads | LongRunning,
           [](Call &call) -> QJsonValue {
               const QJsonObject o = jobs::wait(int(call.integer("id")), call.number("timeoutSeconds"), call.progress);
               if (o.isEmpty())
                   return failed(call, "no such job");
               return o;
           }});

    r.add({"job.cancel", "Cancel a job", "Stops a running job.", {arg("id", "integer", "Job id")}, Reads, [](Call &call) -> QJsonValue {
               if (!jobs::cancel(int(call.integer("id"))))
                   return failed(call, "no such running job");
               return true;
           }});
}

} // namespace

void registerBuiltIns(Registry &registry)
{
    registerReads(registry);
    registerEdits(registry);
    registerApp(registry);
}

} // namespace agent
