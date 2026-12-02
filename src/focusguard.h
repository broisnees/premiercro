#pragma once

#include <QEvent>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QQuickItem>
#include <QQuickWindow>

// Qt Quick leaves keyboard focus in a text field after a click lands on a
// plain MouseArea elsewhere, so the field keeps eating single-key shortcuts
// (V, C, Space, Delete). A press outside the focused field drops its focus,
// which hands it back to the enclosing focus scope (the window, or the dialog
// around the field), the way every desktop app behaves.
class FocusGuard : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::MouseButtonPress)
            return false;
        auto *window = qobject_cast<QQuickWindow *>(watched);
        if (!window)
            return false;
        QQuickItem *focus = window->activeFocusItem();
        if (!focus || !(focus->inherits("QQuickTextInput") || focus->inherits("QQuickTextEdit")))
            return false;
        const QPointF scene = static_cast<QMouseEvent *>(event)->scenePosition();
        if (!focus->contains(focus->mapFromScene(scene)))
            focus->setFocus(false);
        return false;
    }
};
