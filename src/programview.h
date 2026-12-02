#pragma once

#include "compositor.h"
#include "player.h"

#include <QPointer>
#include <QQuickRhiItem>
#include <QTimer>

// A monitor. Draws the player's layers with GpuRenderer inside Qt Quick's
// own graphics device, so decoding is the only CPU work per frame.
class ProgramView : public QQuickRhiItem {
    Q_OBJECT
    Q_PROPERTY(Player *player READ player WRITE setPlayer NOTIFY playerChanged)
    Q_PROPERTY(QRectF frameRect READ frameRect NOTIFY frameRectChanged)
    Q_PROPERTY(bool showSafeMargins READ showSafeMargins WRITE setShowSafeMargins NOTIFY showSafeMarginsChanged)
    Q_PROPERTY(double zoom READ zoom WRITE setZoom NOTIFY frameRectChanged) // 0 fits
    Q_PROPERTY(QPointF pan READ pan WRITE setPan NOTIFY frameRectChanged)
    // The Program monitor feeds Lumetri Scopes with what it shows.
    Q_PROPERTY(bool feedsScopes MEMBER m_feedsScopes NOTIFY feedsScopesChanged)

public:
    explicit ProgramView(QQuickItem *parent = nullptr);

    Player *player() const { return m_player; }
    void setPlayer(Player *player);
    QRectF frameRect() const;
    bool showSafeMargins() const { return m_safe; }
    void setShowSafeMargins(bool on);
    double zoom() const { return m_zoom; }
    void setZoom(double zoom);
    QPointF pan() const { return m_pan; }
    void setPan(QPointF pan);

    // Read by the renderer during synchronize.
    FrameLayers m_frame;

signals:
    void playerChanged();
    void frameRectChanged();
    void showSafeMarginsChanged();
    void feedsScopesChanged();

protected:
    QQuickRhiItemRenderer *createRenderer() override;
    void geometryChange(const QRectF &next, const QRectF &old) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    void pushViewSize();

    QPointer<Player> m_player;
    QTimer m_resize;
    QTimer m_scopeTick;
    bool m_safe = false;
    double m_zoom = 0;
    QPointF m_pan;
public:
    bool m_feedsScopes = false;
};
