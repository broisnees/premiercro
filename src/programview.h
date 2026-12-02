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
    // View > Show Transparency Grid: a checkerboard where nothing covers
    // the frame, instead of black.
    Q_PROPERTY(bool transparencyGrid MEMBER m_transparencyGrid NOTIFY displayChanged)
    // View > Display Mode: "composite" or "alpha" (the picture's alpha as
    // white on black). The scope modes are drawn over this by the monitor.
    Q_PROPERTY(QString displayMode MEMBER m_displayMode NOTIFY displayChanged)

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
    // The frame as the display options show it: in "alpha" every layer is
    // its shape in white over black; with the grid, a checkerboard of
    // `gridSize` pixels goes under everything instead of black.
    static FrameLayers forDisplay(const FrameLayers &frame, const QString &mode, bool grid, QSize gridSize);

signals:
    void playerChanged();
    void frameRectChanged();
    void showSafeMarginsChanged();
    void feedsScopesChanged();
    void displayChanged();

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
    bool m_transparencyGrid = false;
    QString m_displayMode = "composite";
};
