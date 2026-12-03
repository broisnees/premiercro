#include "perfprobe.h"

#include "player.h"

#include <QQuickWindow>
#include <QTextStream>
#include <QThread>

namespace {
// The GUI timer's period: short enough that a stall of a frame (16 ms)
// shows, long enough not to cost anything measurable itself.
constexpr int kTickMs = 5;
}

bool PerfProbe::wanted()
{
    return qEnvironmentVariableIntValue("A1EDIT_PERF") > 0;
}

PerfProbe::PerfProbe(QQuickWindow *window, Player *program, QObject *parent)
    : QObject(parent), m_window(window), m_program(program)
{
    m_clock.start();
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(kTickMs);
    connect(&m_timer, &QTimer::timeout, this, &PerfProbe::tick);
    m_timer.start();
    if (window) {
        const auto raise = [](std::atomic<qint64> &worst, qint64 value) {
            qint64 seen = worst.load();
            while (value > seen && !worst.compare_exchange_weak(seen, value)) {
            }
        };
        // Both on the render thread: a frame's work starts with the sync
        // and ends once it's on screen.
        connect(window, &QQuickWindow::beforeSynchronizing, this, [this] { m_syncAtNs = m_clock.nsecsElapsed(); },
                Qt::DirectConnection);
        connect(window, &QQuickWindow::frameSwapped, this, [this, raise] {
            const qint64 now = m_clock.nsecsElapsed();
            const qint64 last = m_lastSwapNs.exchange(now);
            m_swaps.fetch_add(1);
            if (!m_playing.load())
                return;
            if (const qint64 began = m_syncAtNs.load(); began >= 0) {
                raise(m_drawMaxNs, now - began);
                m_drawSumNs.fetch_add(now - began);
                m_draws.fetch_add(1);
            }
            if (last >= 0) {
                raise(m_swapGapMaxNs, now - last);
                if (now - last > m_periodNs.load() * 3 / 2)
                    m_longGaps.fetch_add(1);
            }
        }, Qt::DirectConnection);
    }
    if (program)
        connect(program, &Player::playingChanged, this, [this] {
            // Frames count from when the clock runs: the wait for the
            // first one is a pause before playing, not a stall in it.
            m_playing = false;
            if (m_program && m_program->fps() > 0)
                m_periodNs = qint64(1e9 / m_program->fps());
        });
    if (program)
        connect(program, &Player::clockStarted, this, [this] {
            m_lastSwapNs = -1;
            m_playing = m_program && m_program->playing();
        });
    m_print.setInterval(2000);
    connect(&m_print, &QTimer::timeout, this, [this] { QTextStream(stderr) << "perf: " << report() << '\n'; });
    m_print.start();
}

void PerfProbe::tick()
{
    const qint64 now = m_clock.elapsed();
    if (m_lastTick >= 0) {
        const double late = double(now - m_lastTick - kTickMs);
        m_stallMax = qMax(m_stallMax, late);
        if (late > 50)
            ++m_stalls50;
        if (late > 100)
            ++m_stalls100;
    }
    m_lastTick = now;
}

void PerfProbe::reset()
{
    m_stallMax = 0;
    m_stalls50 = m_stalls100 = 0;
    m_lastTick = -1;
    m_swapGapMaxNs = 0;
    m_swaps = 0;
    m_lastSwapNs = -1;
    m_drawMaxNs = 0;
    m_drawSumNs = 0;
    m_draws = 0;
    m_longGaps = 0;
    if (m_program)
        m_program->resetPerf();
}

QVariantMap PerfProbe::stats() const
{
    QVariantMap map;
    map["guiStallMaxMs"] = m_stallMax;
    map["guiStalls50"] = m_stalls50;
    map["guiStalls100"] = m_stalls100;
    map["swaps"] = m_swaps.load();
    map["swapGapMaxMs"] = m_swapGapMaxNs.load() / 1e6;
    map["longGaps"] = m_longGaps.load();
    map["drawMaxMs"] = m_drawMaxNs.load() / 1e6;
    map["drawAvgMs"] = m_draws.load() ? m_drawSumNs.load() / 1e6 / m_draws.load() : 0.0;
    map["idealThreads"] = QThread::idealThreadCount();
    if (m_program) {
        const QVariantMap player = m_program->perfStats();
        for (auto it = player.begin(); it != player.end(); ++it)
            map.insert(it.key(), it.value());
        map["fps"] = m_program->measuredFps();
        map["dropped"] = m_program->droppedFrames();
    }
    return map;
}

QString PerfProbe::report() const
{
    const QVariantMap s = stats();
    auto ms = [&](const char *key) { return QString::number(s.value(key).toDouble(), 'f', 1); };
    return QStringLiteral("gui stall max %1 ms (>50ms: %2, >100ms: %3) | swaps %4, worst gap while playing %5 ms, late %13, "
                          "window frame avg %14 / max %15 ms | "
                          "play %6 fps, dropped %7, render avg %8 / max %9 ms, divisor %10 | seek-to-frame avg %11 / max %12 ms")
        .arg(ms("guiStallMaxMs"), s.value("guiStalls50").toString(), s.value("guiStalls100").toString(),
             s.value("swaps").toString(), ms("swapGapMaxMs"), ms("fps"), s.value("dropped").toString(), ms("renderAvgMs"),
             ms("renderMaxMs"), s.value("divisor").toString(), ms("seekAvgMs"))
        .arg(ms("seekMaxMs"), s.value("longGaps").toString(), ms("drawAvgMs"), ms("drawMaxMs"));
}
