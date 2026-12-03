#pragma once

#include <QThread>
#include <QtGlobal>
#include <algorithm>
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
