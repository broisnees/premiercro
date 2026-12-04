#include "agentjobs.h"

#include "exporter.h"
#include "silence.h"
#include "timeline.h"
#include "transcriber.h"
#include "transcriptedit.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QPointer>
#include <QThread>
#include <cmath>

namespace jobs {

namespace {

QMap<int, Job> &table()
{
    static QMap<int, Job> jobs;
    return jobs;
}

QMap<QString, Starter> &starters()
{
    static QMap<QString, Starter> map;
    return map;
}

int &serial()
{
    static int n = 0;
    return n;
}

QJsonObject toJson(const Job &job)
{
    QJsonObject o{{"id", job.id}, {"kind", job.kind}, {"state", job.state},
                  {"progress", std::round(job.progress->load() * 1000) / 1000}};
    if (!job.message.isEmpty())
        o.insert("message", job.message);
    if (job.state == "done")
        o.insert("result", job.result);
    if (!job.error.isEmpty())
        o.insert("error", job.error);
    return o;
}

void pollAll()
{
    for (Job &job : table())
        if (job.state == "running" && job.poll)
            job.poll(job);
}

void builtIns()
{
    static bool done = false;
    if (done)
        return;
    done = true;

    addKind("transcribe", [](agent::Context &context, const QJsonObject &args, Job &job, QString *error) {
        Transcriber *transcriber = context.transcriber;
        if (!transcriber) {
            *error = "no transcriber here";
            return false;
        }
        if (transcriber->engine().isEmpty()) {
            *error = "whisper isn't installed (whisper.cpp's whisper-cli, or OpenAI Whisper)";
            return false;
        }
        const QString scope = args.value("scope").toString("sequence");
        int queued = 0;
        if (args.contains("paths")) {
            QStringList paths;
            for (const QJsonValue v : args.value("paths").toArray())
                paths.append(QFileInfo(v.toString()).absoluteFilePath());
            transcriber->transcribe(paths);
            queued = int(paths.size());
        } else if (auto *tools = qobject_cast<TranscriptTools *>(context.objects.value("transcriptTools").data())) {
            queued = tools->transcribeScope(scope, args.value("bin").toInt());
        } else {
            queued = transcriber->transcribeSequence();
        }
        job.message = QStringLiteral("%1 file(s) to transcribe").arg(queued);
        QPointer<Transcriber> watched(transcriber);
        job.poll = [watched](Job &j) {
            if (!watched) {
                j.state = "failed";
                j.error = "the transcriber went away";
                return;
            }
            *j.progress = watched->busy() ? watched->progress() : 1.0;
            if (watched->busy() || watched->queued() > 0)
                return;
            j.state = watched->lastError().isEmpty() ? "done" : "failed";
            j.error = watched->lastError();
            j.result = QJsonObject{{"lines", int(watched->sequenceTranscript().size())}};
        };
        job.onCancel = [watched] {
            if (watched)
                watched->cancelAll();
        };
        return true;
    });

    addKind("silences", [](agent::Context &context, const QJsonObject &args, Job &job, QString *error) {
        if (!context.timeline) {
            *error = "no timeline here";
            return false;
        }
        const SequenceSet scene = context.timeline->scene();
        const TimelineState &state = context.timeline->state();
        const double fps = std::max(1.0, state.fps());
        const qint64 to = state.duration();
        const double threshold = args.value("threshold").toDouble(-45);
        const qint64 minFrames = std::llround(args.value("minSeconds").toDouble(0.5) * fps);
        const qint64 pad = std::llround(args.value("padSeconds").toDouble(0.1) * fps);
        runThreaded(job, [=](std::atomic<double> &progress, std::atomic<bool> &cancel, QString *) -> QJsonValue {
            const silence::Levels levels = silence::measure(scene, 0, to, [&](double p) {
                progress = p;
                return !cancel.load();
            });
            return silence::summary(levels, threshold, minFrames, pad, 60);
        });
        return true;
    });

    addKind("export", [](agent::Context &context, const QJsonObject &args, Job &job, QString *error) {
        if (!context.timeline) {
            *error = "no timeline here";
            return false;
        }
        if (context.readOnly) {
            *error = "read-only mode: export writes a file";
            return false;
        }
        const QString output = QFileInfo(args.value("output").toString()).absoluteFilePath();
        if (args.value("output").toString().isEmpty()) {
            *error = "export needs \"output\"";
            return false;
        }
        if (QFileInfo::exists(output) && !args.value("overwrite").toBool()) {
            *error = output + " exists: pass \"overwrite\": true";
            return false;
        }
        QString preset = args.value("preset").toString();
        if (preset.isEmpty() && !Exporter::availablePresets().isEmpty())
            preset = Exporter::availablePresets().first().id;
        qint64 from = 0, to = 0;
        Exporter::range(context.timeline->state(), args.value("inOut").toBool(), {}, &from, &to);
        const SequenceSet scene = context.timeline->scene();
        runThreaded(job, [=](std::atomic<double> &progress, std::atomic<bool> &cancel, QString *err) -> QJsonValue {
            QString renderer;
            const bool ok = Exporter::run(scene, from, to, output, preset, [&](double p) {
                progress = p;
                return !cancel.load();
            }, err, true, {}, &renderer);
            if (!ok && err->isEmpty())
                *err = "the export stopped";
            return QJsonObject{{"output", output}, {"preset", preset}, {"renderer", renderer}};
        });
        return true;
    });
}

} // namespace

void addKind(const QString &kind, const Starter &starter)
{
    starters().insert(kind, starter);
}

QStringList kinds()
{
    builtIns();
    return starters().keys();
}

void runThreaded(Job &job, const std::function<QJsonValue(std::atomic<double> &, std::atomic<bool> &, QString *)> &work)
{
    auto progress = job.progress;
    auto cancelled = job.cancelled;
    auto result = std::make_shared<QJsonValue>();
    auto error = std::make_shared<QString>();
    auto finished = std::make_shared<std::atomic<bool>>(false);
    QThread *thread = QThread::create([=] {
        *result = work(*progress, *cancelled, error.get());
        *finished = true;
    });
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
    job.poll = [=](Job &j) {
        if (!finished->load())
            return;
        j.result = *result;
        j.error = *error;
        j.state = cancelled->load() ? "cancelled" : error->isEmpty() ? "done" : "failed";
        *j.progress = 1.0;
    };
}

int start(agent::Context &context, const QString &kind, const QJsonObject &args, QString *error)
{
    builtIns();
    const auto it = starters().constFind(kind);
    if (it == starters().constEnd()) {
        *error = QStringLiteral("no job kind \"%1\" (%2)").arg(kind, kinds().join(", "));
        return 0;
    }
    Job job;
    job.id = ++serial();
    job.kind = kind;
    if (!(*it)(context, args, job, error))
        return 0;
    table().insert(job.id, job);
    return job.id;
}

QJsonObject status(int id)
{
    pollAll();
    const auto it = table().constFind(id);
    return it == table().constEnd() ? QJsonObject() : toJson(*it);
}

QJsonArray all()
{
    pollAll();
    QJsonArray list;
    for (const Job &job : table())
        list.append(toJson(job));
    return list;
}

bool cancel(int id)
{
    auto it = table().find(id);
    if (it == table().end() || it->state != "running")
        return false;
    *it->cancelled = true;
    if (it->onCancel)
        it->onCancel();
    if (!it->poll || it->onCancel)
        it->state = "cancelled";
    return true;
}

QJsonObject wait(int id, double timeoutSeconds, const std::function<bool(double, const QString &)> &progress)
{
    QDeadlineTimer deadline(qint64(timeoutSeconds * 1000));
    for (;;) {
        const QJsonObject o = status(id);
        if (o.isEmpty() || o.value("state").toString() != "running" || deadline.hasExpired())
            return o;
        if (progress && !progress(o.value("progress").toDouble(), o.value("kind").toString()))
            return o;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
        QThread::msleep(20);
    }
}

} // namespace jobs
