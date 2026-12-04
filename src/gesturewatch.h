#pragma once

#include <QEvent>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>

#include "timeline.h"

// One mouse press, held until it is let go, is one gesture: every edit a
// drag makes on the way (a transform or mask handle in the Program Monitor,
// a slider, a scrubbed number, a clip) becomes a single undo step. The
// gesture closes just after the release, so whatever the release itself
// commits is part of it. Losing the application's focus mid-drag closes it
// too, as no release will come.
//
// After a drag (a press that moved), once input has been quiet for a moment,
// it calls the idle hook (main.cpp: a script garbage collection when nothing
// plays), so the next drag starts with the heap's budget fresh instead of
// paying for this one's garbage in its first frames.
class GestureWatch : public QObject {
public:
    explicit GestureWatch(Timeline *timeline, QObject *parent = nullptr) : QObject(parent), m_timeline(timeline)
    {
        connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state != Qt::ApplicationActive)
                close();
        });
        m_idle.setSingleShot(true);
        m_idle.setInterval(500);
        connect(&m_idle, &QTimer::timeout, this, [this] {
            if (m_afterDrag)
                m_afterDrag();
        });
    }
    // Called once input has been quiet for half a second after a drag.
    void setAfterDrag(std::function<void()> hook) { m_afterDrag = std::move(hook); }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        // Each event reaches the filter once per object it passes through;
        // only the window's copy counts.
        if (!watched->isWindowType())
            return false;
        switch (event->type()) {
        case QEvent::MouseMove:
        case QEvent::TabletMove:
        case QEvent::TouchUpdate:
            if (m_open)
                m_dragged = true;
            break;
        case QEvent::KeyPress:
        case QEvent::Wheel:
            m_idle.stop(); // not quiet yet; this is no drag of its own
            break;
        default:
            break;
        }
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::TabletPress:
        case QEvent::TouchBegin:
            // A press right after a release whose gesture hasn't closed yet
            // (a double-click) starts a new one.
            if (m_closing)
                close();
            m_idle.stop();
            if (!m_open && m_timeline) {
                m_open = true;
                m_dragged = false;
                m_timeline->beginGesture();
            }
            break;
        case QEvent::MouseButtonRelease:
            if (static_cast<QMouseEvent *>(event)->buttons() == Qt::NoButton)
                closeSoon();
            break;
        case QEvent::TabletRelease:
        case QEvent::TouchEnd:
        case QEvent::TouchCancel:
            closeSoon();
            break;
        default:
            break;
        }
        return false;
    }

private:
    void closeSoon()
    {
        if (!m_open)
            return;
        m_closing = true;
        const int generation = ++m_generation;
        QTimer::singleShot(0, this, [this, generation] {
            if (generation == m_generation)
                close();
        });
    }
    void close()
    {
        m_closing = false;
        ++m_generation;
        if (m_open && m_timeline) {
            m_open = false;
            m_timeline->endGesture();
            if (m_dragged && m_afterDrag)
                m_idle.start();
        }
        m_dragged = false;
    }
    QPointer<Timeline> m_timeline;
    bool m_open = false;
    bool m_closing = false;
    bool m_dragged = false;
    QTimer m_idle;
    std::function<void()> m_afterDrag;
    int m_generation = 0;
};
