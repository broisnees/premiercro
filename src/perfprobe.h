#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>
#include <atomic>

class QQuickWindow;
class Player;

// A1EDIT_PERF=1: measures how smoothly the interface runs, for tuning on
// slow machines. It watches three things:
//   - the GUI thread: a timer that should fire every few milliseconds; a
//     late tick is time the event loop was blocked (a stall the user feels
//     as a frozen playhead or a click that doesn't answer);
//   - the window: the time between finished frames while the Program
//     monitor plays;
//   - the Program player's own counters (frames shown, dropped, how long a
//     frame takes to decode and compose, and how long a seek takes to show).
// Every two seconds a line goes to stderr; scripts read stats() as `perf`.
class PerfProbe : public QObject {
    Q_OBJECT
public:
    PerfProbe(QQuickWindow *window, Player *program, QObject *parent = nullptr);
    static bool wanted();

    // Clears every counter, to measure one stretch on its own.
    Q_INVOKABLE void reset();
    Q_INVOKABLE QVariantMap stats() const;
    // stats() as one line, for logs.
    Q_INVOKABLE QString report() const;

private:
    void tick();

    QPointer<QQuickWindow> m_window;
    QPointer<Player> m_program;
    QTimer m_timer;
    QTimer m_print;
    QElapsedTimer m_clock;
    qint64 m_lastTick = -1;
    double m_stallMax = 0;  // ms the GUI thread was late, worst
    int m_stalls50 = 0;     // late by over 50 ms
    int m_stalls100 = 0;    // late by over 100 ms
    // Written on the render thread (frameSwapped), read on the GUI thread.
    std::atomic<qint64> m_lastSwapNs{-1};
    std::atomic<qint64> m_swapGapMaxNs{0};
    std::atomic<int> m_swaps{0};
    std::atomic<qint64> m_syncAtNs{-1};       // when the render thread began this frame
    std::atomic<qint64> m_drawMaxNs{0};       // its longest frame, sync to swap, while playing
    std::atomic<qint64> m_drawSumNs{0};
    std::atomic<int> m_draws{0};
    std::atomic<int> m_longGaps{0};           // frames shown over 1.5 periods apart while playing
    std::atomic<bool> m_playing{false};
    std::atomic<qint64> m_periodNs{33'333'333}; // the sequence's frame period
};
