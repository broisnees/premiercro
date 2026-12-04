#pragma once

#include "commandregistry.h"

#include <QJsonArray>
#include <QJsonObject>
#include <atomic>
#include <functional>
#include <memory>

// Background jobs an agent starts and polls: transcription, silence
// analysis and exports run here, and any feature can add its own kind
// (matte, auto zoom, tracking) with jobs::addKind, which job_start then
// takes with no other change.
namespace jobs {

struct Job {
    int id = 0;
    QString kind;
    QString state = "running"; // running, done, failed, cancelled
    QString message;
    QJsonValue result;
    QString error;
    std::shared_ptr<std::atomic<double>> progress = std::make_shared<std::atomic<double>>(0.0);
    std::shared_ptr<std::atomic<bool>> cancelled = std::make_shared<std::atomic<bool>>(false);
    // Polled on the main thread while running: may finish the job.
    std::function<void(Job &)> poll;
    std::function<void()> onCancel;
};

// Starts a job of `kind`; fills it or returns false with an error. Runs
// on the main thread; use runThreaded for work that may block.
using Starter = std::function<bool(agent::Context &, const QJsonObject &args, Job &job, QString *error)>;
void addKind(const QString &kind, const Starter &starter);
QStringList kinds();

// Runs `work` on a worker thread; its return value becomes the result
// and an error string set through `error` fails the job.
void runThreaded(Job &job, const std::function<QJsonValue(std::atomic<double> &progress, std::atomic<bool> &cancel, QString *error)> &work);

int start(agent::Context &context, const QString &kind, const QJsonObject &args, QString *error);
QJsonObject status(int id);
QJsonArray all();
bool cancel(int id);
// Keeps events flowing until the job ends or `timeoutSeconds` pass.
QJsonObject wait(int id, double timeoutSeconds, const std::function<bool(double, const QString &)> &progress);

} // namespace jobs
