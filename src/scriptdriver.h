#pragma once

#include <QJsonArray>
#include <QObject>
#include <QPointer>
#include <QQuickWindow>
#include <QStringList>

class QQmlEngine;

// Replays a JSON list of input steps against the window, for interaction
// checks without a person at the keyboard:
//   [{"click": [x, y]}, {"drag": [x1, y1, x2, y2, "ctrl", "held.png"]}, {"key": "Ctrl+K"},
//    {"wait": 300}, {"shot": "out.png"}, {"check": "timeline.duration === 90"},
//    {"run": "edit.selectAll"}, {"quit": 0}]
// Coordinates are window pixels. A failing check prints and exits with 1.
class ScriptDriver : public QObject {
    Q_OBJECT
public:
    ScriptDriver(QQuickWindow *window, QQmlEngine *engine, const QJsonArray &steps, QObject *parent = nullptr);
    void start();

private:
    void next();
    QWindow *keyWindow() const;
    void mouse(QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons buttons,
               Qt::KeyboardModifiers modifiers = Qt::NoModifier);

    QPointer<QQuickWindow> m_window;
    QQmlEngine *m_engine;
    QJsonArray m_steps;
    int m_index = 0;
    int m_failures = 0;
};
