#pragma once

#include <QString>

#include <functional>
#include <memory>

class QThread;

// Keeps a missing, slow or broken GPU from stalling or crashing A1Edit.
//
// A1EDIT_GPU picks the policy: "off" renders everything on the CPU (exports
// through the CPU compositor, the interface through Qt Quick's software
// renderer); "on" uses any GPU, software rasterizers too, and ignores the
// crash guard below; anything else is "auto": real GPUs only, so machines
// with nothing better than WARP or llvmpipe export through the CPU path,
// which is as fast there and has no shaders to compile.
//
// The crash guard remembers GPU steps that took the process down, as GPU
// drivers in virtual machines do (Apple's paravirtual Metal crashes creating
// a command queue). begin() marks a step as under way in a small state file;
// end() clears the mark. A mark left by a process that is gone means that
// process died in the step; after `crashesToBlock` such deaths in a row the
// step is blocked, until A1Edit's version changes.
namespace gpuguard {

enum class Mode { Auto, Off, On };
Mode mode();

// Whether a QRhi device named `deviceName` is a software rasterizer:
// Microsoft's WARP ("Basic Render Driver"), Mesa's llvmpipe, softpipe and
// lavapipe, or SwiftShader. `cpuType` is QRhiDriverInfo's CpuDevice.
bool isSoftwareDevice(const QString &deviceName, bool cpuType);

// Steps: "export" (an offscreen device and its first frame) and "ui"
// (Qt Quick's device and the window's first frame).
//
// Marks `step` as under way for this process; false (with the reason) when
// it is blocked and must not be tried. Only the first begin of a step in a
// process touches the state file; later ones answer from memory.
bool begin(const QString &step, QString *why = nullptr);
// The step finished, well or with a clean failure: no crash to remember.
void end(const QString &step);
// Blocks `step` for this version, e.g. after its device hung.
void block(const QString &step, const QString &why);
bool blocked(const QString &step, QString *why = nullptr);

// The state file (in the state folder, named after the application, so the
// test binary keeps its own). Tests point it elsewhere.
QString stateFile();
void setStateFile(const QString &path);

// A thread that runs tasks for a caller that will only wait so long: GPU
// work goes here so a driver that never returns costs a timeout instead of
// the export (or the whole application). Tasks run one at a time, in order.
// Once a wait gives up the worker is abandoned: it is never waited for
// again, and its thread is left to finish (or not) on its own.
class Worker {
public:
    explicit Worker(const QString &name = QStringLiteral("gpu worker"));
    ~Worker();

    Worker(const Worker &) = delete;
    Worker &operator=(const Worker &) = delete;

    // Runs `task` on the worker and waits up to `timeoutMs` for it, asking
    // `keepWaiting` (when given) every 100 ms; false when the wait ended
    // before the task did. `task` must only use what it owns: after a
    // timeout it may still run, long after the caller has moved on.
    bool call(std::function<void()> task, int timeoutMs, const std::function<bool()> &keepWaiting = {});
    // Queues `task` after the others without waiting; used for cleanup that
    // must happen on the worker's thread.
    void post(std::function<void()> task);
    bool abandoned() const { return m_abandoned; }

private:
    struct State;
    std::shared_ptr<State> m_state;
    QThread *m_thread = nullptr;
    bool m_abandoned = false;
};

}
