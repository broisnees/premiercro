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
    // CPU time the calling thread has used, in ms: costs measured with it
    // hold up on a busy machine, where wall time includes waiting.
    Q_INVOKABLE double threadCpuMs() const;
    // Every frame's pacing, for interaction (dragging, scrolling, zooming).
    Q_INVOKABLE QString uiReport() const;
    // When new playback pictures reached the screen, in refreshes apart.
    Q_INVOKABLE QString paceReport() const;
    // CPU time the GUI thread and the render thread have used since
    // reset(), in ms: unlike wall time, other busy processes on the machine
    // barely move it, so it compares runs on a loaded machine.
    Q_INVOKABLE double guiCpuMs() const;
    Q_INVOKABLE double renderCpuMs() const;
    // The probe's clock in seconds, the one A1EDIT_PERF=2's lines carry.
    Q_INVOKABLE double nowS() const;
    // Drag start latency. A press starts a measurement; markChange() says
    // the interface now holds the first change the drag made (a script
    // calls it from the changed property's signal). dragStart() returns, in
    // ms from the press: the first move, the change and the press or move
    // that caused it (a drag's threshold or a snap can hold the change back
    // for a few moves, which is not a delay); then, in ms from that cause,
    // the first frame drawn after the change and the first new Program
    // picture; and the longest wait between frames in the 300 ms after the
    // press. While a script runs, only its own (not spontaneous) presses count.
    Q_INVOKABLE void markChange();
    Q_INVOKABLE QVariantMap dragStart() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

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
    // Every frame, playing or not, for interaction: gaps between frames
    // drawn back to back (an idle window draws nothing, so a gap over
    // 250 ms is a new burst, not a slow frame), how many missed a refresh,
    // and the GUI thread's share of a frame (animations, polish, sync).
    std::atomic<qint64> m_refreshNs{16'666'667};
    std::atomic<int> m_uiFrames{0};
    std::atomic<int> m_uiMissed{0};
    std::atomic<qint64> m_uiGapMaxNs{0};
    std::atomic<qint64> m_uiGapSumNs{0};
    std::atomic<qint64> m_uiDrawMaxNs{0};
    std::atomic<qint64> m_animAtNs{-1};
    std::atomic<qint64> m_guiFrameMaxNs{0};
    std::atomic<qint64> m_lastGuiFrameNs{0};
    std::atomic<qint64> m_guiFrameSumNs{0};
    std::atomic<int> m_guiFrames{0};
    // Playback pacing: when a new picture reaches the screen. A frame that
    // arrived before a sync is on screen at that frame's swap; the gaps
    // between those swaps, in refreshes, show judder (30 fps on 60 Hz
    // should be 2, 2, 2; a 1 next to a 3 is a frame shown late).
    std::atomic<bool> m_newPicture{false};
    std::atomic<bool> m_pictureInFrame{false};
    std::atomic<qint64> m_lastPictureNs{-1};
    std::atomic<int> m_pictureGaps[6] = {};
    std::atomic<qint64> m_pictureGapSumNs{0};
    std::atomic<qint64> m_pictureGapSqUs{0};
    std::atomic<int> m_pictures{0};
    qint64 m_guiCpuAtReset = 0;
    // Drag start: set on the GUI thread, the two frame times on the render thread.
    std::atomic<qint64> m_pressNs{-1};
    qint64 m_firstMoveNs = -1;
    qint64 m_lastInputNs = -1;
    std::atomic<qint64> m_causeNs{-1};
    std::atomic<qint64> m_earlyGapMaxNs{0};
    std::atomic<qint64> m_changeNs{-1};
    std::atomic<qint64> m_changeFrameNs{-1};
    std::atomic<qint64> m_pictureFrameNs{-1};
    std::atomic<qint64> m_renderCpuNs{-1};      // the render thread's, at its last swap
    std::atomic<qint64> m_renderCpuAtReset{-1};
};
