#pragma once

#include <QCoreApplication>
#include <QThread>
#include <QThreadPool>
#include <QtGlobal>
#include <algorithm>
#if defined(Q_OS_LINUX)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#include <atomic>
#include <thread>
#include <vector>

// Runs f(begin, end) over [0, count) split across the cores, for pixel
// loops whose rows (or columns) don't depend on each other. `work` is about
// how many pixels it touches: small jobs stay on the calling thread, where
// starting threads would cost more than they save.
template <typename F>
void parallelFor(int count, qint64 work, F &&f)
{
    const int cores = std::max(1, QThread::idealThreadCount());
    const int threads = work < 200000 ? 1 : std::min({cores, count, 16});
    if (threads <= 1) {
        f(0, count);
        return;
    }
    std::atomic<int> next{0};
    const int chunk = std::max(1, count / (threads * 4));
    auto run = [&] {
        for (;;) {
            const int begin = next.fetch_add(chunk);
            if (begin >= count)
                return;
            f(begin, std::min(count, begin + chunk));
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(size_t(threads - 1));
    for (int i = 1; i < threads; ++i)
        pool.emplace_back(run);
    run();
    for (std::thread &t : pool)
        t.join();
}

// Background work (thumbnails, waveforms, conforming audio): it runs at a
// lower priority so that on a two-core machine playback and the interface
// come first. Not idle priority, which a busy machine never gets around
// to; a job holding a lock the interface wants would then hang it. On
// Linux, where Qt's thread priorities do nothing for ordinary threads,
// the thread gets a nice value instead (inherited by the threads it
// starts, such as a decoder's). Call first thing in each job; it's cheap
// after the first time on a thread.
inline thread_local bool t_backgroundThread = false;
inline void becomeBackgroundThread()
{
    if (t_backgroundThread)
        return;
    t_backgroundThread = true;
#if defined(Q_OS_LINUX)
    setpriority(PRIO_PROCESS, pid_t(syscall(SYS_gettid)), 10);
#endif
}
inline bool isBackgroundThread()
{
    return t_backgroundThread;
}

// A pool for such work: half the cores at most, so one of two stays for
// playback. Decoders opened there decode with one thread (VideoDecoder)
// rather than starting as many again as there are cores.
inline QThreadPool *backgroundPool()
{
    static QThreadPool *pool = [] {
        // Owned by the application (which waits for it at exit) when made on
        // its thread; main() asks for it first thing so that it is.
        QCoreApplication *app = QCoreApplication::instance();
        auto *created = new QThreadPool(app && app->thread() == QThread::currentThread() ? app : nullptr);
        created->setMaxThreadCount(std::max(1, QThread::idealThreadCount() / 2));
        created->setThreadPriority(QThread::LowPriority);
        return created;
    }();
    return pool;
}
