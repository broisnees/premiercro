#include "perfprobe.h"

#include "player.h"

#include <QMouseEvent>
#include <QQuickWindow>
#include <QScreen>
#include <QTextStream>
#include <QThread>
#include <cmath>
#include <ctime>

#ifdef Q_OS_UNIX
#include <ctime>
#endif

namespace {
qint64 threadCpuNs()
{
#ifdef CLOCK_THREAD_CPUTIME_ID
    timespec t{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) == 0)
        return qint64(t.tv_sec) * 1'000'000'000 + t.tv_nsec;
#endif
    return 0;
}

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
        connect(window, &QQuickWindow::beforeSynchronizing, this, [this] {
            m_syncAtNs = m_clock.nsecsElapsed();
            if (m_newPicture.exchange(false))
                m_pictureInFrame = true;
        }, Qt::DirectConnection);
        // The GUI thread's part of a frame: from its animations tick to the
        // end of the sync, when the render thread lets it go.
        connect(window, &QQuickWindow::afterAnimating, this, [this] { m_animAtNs = m_clock.nsecsElapsed(); },
                Qt::DirectConnection);
        connect(window, &QQuickWindow::afterSynchronizing, this, [this, raise] {
            const qint64 began = m_animAtNs.exchange(-1);
            if (began < 0)
                return;
            const qint64 spent = m_clock.nsecsElapsed() - began;
            m_lastGuiFrameNs = spent;
            raise(m_guiFrameMaxNs, spent);
            m_guiFrameSumNs.fetch_add(spent);
            m_guiFrames.fetch_add(1);
        }, Qt::DirectConnection);
        const auto readRefresh = [this] {
            if (QScreen *screen = m_window ? m_window->screen() : nullptr; screen && screen->refreshRate() > 1)
                m_refreshNs = qint64(1e9 / screen->refreshRate());
        };
        readRefresh();
        connect(window, &QWindow::screenChanged, this, readRefresh);
        connect(window, &QQuickWindow::frameSwapped, this, [this, raise] {
            const qint64 now = m_clock.nsecsElapsed();
            const qint64 last = m_lastSwapNs.exchange(now);
            m_swaps.fetch_add(1);
            m_renderCpuNs = threadCpuNs();
            if (m_renderCpuAtReset.load() < 0)
                m_renderCpuAtReset = m_renderCpuNs.load();
            if (const qint64 began = m_syncAtNs.load(); began >= 0) {
                raise(m_uiDrawMaxNs, now - began);
                // The first frame synchronized after the change shows it.
                if (const qint64 change = m_changeNs.load(); change >= 0 && began >= change && m_changeFrameNs.load() < 0)
                    m_changeFrameNs = now;
                if (const qint64 change = m_changeNs.load(); change >= 0 && began >= change && m_pictureInFrame.load()
                    && m_pictureFrameNs.load() < 0)
                    m_pictureFrameNs = now;
            }
            if (const qint64 press = m_pressNs.load(); press >= 0 && now - press < 300'000'000)
                raise(m_earlyGapMaxNs, now - qMax(press, last));
            if (last >= 0 && now - last < 250'000'000) {
                // A1EDIT_PERF=2: each slow frame on its own, to tell a GUI
                // stall (gui) from a slow render (render) from a frame the
                // window simply wasn't asked for (neither).
                if (now - last > 40'000'000 && qEnvironmentVariableIntValue("A1EDIT_PERF") > 1) {
                    const qint64 began = m_syncAtNs.load();
                    qInfo("perf: slow frame %.1f ms (gui part %.1f ms, render %.1f ms) at %.3f s", (now - last) / 1e6,
                          m_lastGuiFrameNs.load() / 1e6, began >= 0 ? (now - began) / 1e6 : -1.0, now / 1e9);
                }
                m_uiFrames.fetch_add(1);
                m_uiGapSumNs.fetch_add(now - last);
                raise(m_uiGapMaxNs, now - last);
                if (now - last > m_refreshNs.load() * 3 / 2)
                    m_uiMissed.fetch_add(1);
            }
            if (m_pictureInFrame.exchange(false) && m_playing.load()) {
                const qint64 lastPicture = m_lastPictureNs.exchange(now);
                if (lastPicture >= 0) {
                    const qint64 gap = now - lastPicture;
                    const int refreshes = int(qBound<qint64>(qint64(0), (gap + m_refreshNs.load() / 2) / m_refreshNs.load(), qint64(5)));
                    m_pictureGaps[refreshes].fetch_add(1);
                    m_pictureGapSumNs.fetch_add(gap);
                    m_pictureGapSqUs.fetch_add((gap / 1000) * (gap / 1000) / 1000);
                    m_pictures.fetch_add(1);
                }
            }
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
        connect(program, &Player::frameReady, this, [this] { m_newPicture = true; });
    if (program)
        connect(program, &Player::clockStarted, this, [this] {
            m_lastSwapNs = -1;
            m_lastPictureNs = -1;
            m_playing = m_program && m_program->playing();
        });
    if (window)
        window->installEventFilter(this);
    m_print.setInterval(2000);
    connect(&m_print, &QTimer::timeout, this, [this] { QTextStream(stderr) << "perf: " << report() << '\n'; });
    m_print.start();
}

bool PerfProbe::eventFilter(QObject *watched, QEvent *event)
{
    // A pointer resting over the window must not restart a script's measurement.
    static const bool scripted = qEnvironmentVariableIsSet("A1EDIT_SCRIPT");
    if (scripted && event->spontaneous())
        return QObject::eventFilter(watched, event);
    if (event->type() == QEvent::MouseButtonPress) {
        m_changeNs = -1;
        m_causeNs = -1;
        m_changeFrameNs = -1;
        m_pictureFrameNs = -1;
        m_firstMoveNs = -1;
        m_earlyGapMaxNs = 0;
        m_pressNs = m_lastInputNs = m_clock.nsecsElapsed();
    } else if (event->type() == QEvent::MouseMove && m_pressNs.load() >= 0
               && static_cast<QMouseEvent *>(event)->buttons() != Qt::NoButton) {
        m_lastInputNs = m_clock.nsecsElapsed();
        if (m_firstMoveNs < 0)
            m_firstMoveNs = m_lastInputNs;
    }
    return QObject::eventFilter(watched, event);
}

void PerfProbe::markChange()
{
    if (m_pressNs.load() >= 0 && m_changeNs.load() < 0) {
        m_causeNs = m_lastInputNs;
        m_changeNs = m_clock.nsecsElapsed();
    }
}

QVariantMap PerfProbe::dragStart() const
{
    const qint64 press = m_pressNs.load();
    const qint64 cause = m_causeNs.load();
    const auto since = [](qint64 from, qint64 at) { return from < 0 || at < 0 ? -1.0 : (at - from) / 1e6; };
    return {{"moveMs", since(press, m_firstMoveNs)},
            {"changeMs", since(press, m_changeNs.load())},
            {"causeMs", since(press, cause)},
            {"frameMs", since(cause, m_changeFrameNs.load())},
            {"pictureMs", since(cause, m_pictureFrameNs.load())},
            {"earlyGapMaxMs", m_earlyGapMaxNs.load() / 1e6},
            // The press on CLOCK_MONOTONIC, in s, to line it up with `perf record -k CLOCK_MONOTONIC`.
            {"pressMonoS", press < 0 ? -1.0 : (m_clock.msecsSinceReference() * 1'000'000 + press) / 1e9}};
}

void PerfProbe::tick()
{
    const qint64 now = m_clock.elapsed();
    if (m_lastTick >= 0) {
        const double late = double(now - m_lastTick - kTickMs);
        m_stallMax = qMax(m_stallMax, late);
        if (late > 30 && qEnvironmentVariableIntValue("A1EDIT_PERF") > 1)
            qInfo("perf: gui stall %.0f ms ending at %.3f s", late, now / 1e3);
        if (late > 50)
            ++m_stalls50;
        if (late > 100)
            ++m_stalls100;
    }
    m_lastTick = now;
}

double PerfProbe::nowS() const
{
    return m_clock.nsecsElapsed() / 1e9;
}

double PerfProbe::guiCpuMs() const
{
    return (threadCpuNs() - m_guiCpuAtReset) / 1e6;
}

double PerfProbe::renderCpuMs() const
{
    const qint64 at = m_renderCpuAtReset.load();
    return at < 0 ? 0.0 : (m_renderCpuNs.load() - at) / 1e6;
}

void PerfProbe::reset()
{
    m_guiCpuAtReset = threadCpuNs();
    m_renderCpuAtReset = m_renderCpuNs.load();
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
    m_uiFrames = m_uiMissed = 0;
    m_uiGapMaxNs = m_uiGapSumNs = m_uiDrawMaxNs = 0;
    m_guiFrameMaxNs = m_guiFrameSumNs = 0;
    m_guiFrames = 0;
    for (auto &bucket : m_pictureGaps)
        bucket = 0;
    m_pictureGapSumNs = m_pictureGapSqUs = 0;
    m_pictures = 0;
    m_lastPictureNs = -1;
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
    map["uiFrames"] = m_uiFrames.load();
    map["uiMissed"] = m_uiMissed.load();
    map["uiGapMaxMs"] = m_uiGapMaxNs.load() / 1e6;
    map["uiGapAvgMs"] = m_uiFrames.load() ? m_uiGapSumNs.load() / 1e6 / m_uiFrames.load() : 0.0;
    map["uiDrawMaxMs"] = m_uiDrawMaxNs.load() / 1e6;
    map["guiFrameMaxMs"] = m_guiFrameMaxNs.load() / 1e6;
    map["guiFrameAvgMs"] = m_guiFrames.load() ? m_guiFrameSumNs.load() / 1e6 / m_guiFrames.load() : 0.0;
    map["refreshHz"] = 1e9 / m_refreshNs.load();
    {
        QVariantList gaps;
        for (const auto &bucket : m_pictureGaps)
            gaps.append(bucket.load());
        map["pictureGaps"] = gaps;
        const int n = m_pictures.load();
        const double mean = n ? m_pictureGapSumNs.load() / 1e6 / n : 0.0;
        const double meanSq = n ? m_pictureGapSqUs.load() / 1e3 / n : 0.0; // ms^2
        map["pictureGapAvgMs"] = mean;
        map["pictureGapSdMs"] = n ? std::sqrt(std::max(0.0, meanSq - mean * mean)) : 0.0;
    }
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

double PerfProbe::threadCpuMs() const
{
#ifdef Q_OS_UNIX
    timespec now{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now) == 0)
        return now.tv_sec * 1e3 + now.tv_nsec / 1e6;
#endif
    return 0;
}

QString PerfProbe::paceReport() const
{
    const QVariantMap s = stats();
    QStringList gaps;
    for (const QVariant &v : s.value("pictureGaps").toList())
        gaps.append(v.toString());
    return QStringLiteral("pictures by refreshes apart [0..5+] %1, gap avg %2 / sd %3 ms (refresh %4 Hz), play %5 fps, dropped %6")
        .arg(gaps.join(','), QString::number(s.value("pictureGapAvgMs").toDouble(), 'f', 2),
             QString::number(s.value("pictureGapSdMs").toDouble(), 'f', 2), QString::number(s.value("refreshHz").toDouble(), 'f', 1),
             QString::number(s.value("fps").toDouble(), 'f', 1), s.value("dropped").toString());
}

QString PerfProbe::uiReport() const
{
    const QVariantMap s = stats();
    auto ms = [&](const char *key) { return QString::number(s.value(key).toDouble(), 'f', 1); };
    return QStringLiteral("frames %1, missed %2 (refresh %3 Hz), gap avg %4 / max %5 ms, render max %6 ms, "
                          "gui frame avg %7 / max %8 ms, gui stall max %9 ms, cpu gui %10 / render %11 ms")
        .arg(s.value("uiFrames").toString(), s.value("uiMissed").toString(), ms("refreshHz"), ms("uiGapAvgMs"),
             ms("uiGapMaxMs"), ms("uiDrawMaxMs"), ms("guiFrameAvgMs"), ms("guiFrameMaxMs"), ms("guiStallMaxMs"))
        .arg(QString::number(guiCpuMs(), 'f', 0), QString::number(renderCpuMs(), 'f', 0));
}
