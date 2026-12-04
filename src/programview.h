#pragma once

#include "compositor.h"
#include "player.h"

#include <QPointer>
#include <QQuickRhiItem>
#include <QTimer>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

class QPainter;

// A monitor. Draws the player's layers with GpuRenderer inside Qt Quick's
// own graphics device, so decoding is the only CPU work per frame. When Qt
// Quick draws in software (no usable GPU: see interfacebackend.h), the
// layers are flattened on the CPU instead, on a thread of the view's own,
// and shown as an image.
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
    // Project Settings > Action and Title Safe Areas, in percent of the
    // frame (horizontal, vertical).
    Q_PROPERTY(QSizeF titleSafe MEMBER m_titleSafe NOTIFY displayChanged)
    Q_PROPERTY(QSizeF actionSafe MEMBER m_actionSafe NOTIFY displayChanged)
    // Display Color Management: what the monitor raises its picture to
    // (Viewer Gamma / 2.2); 1 leaves it as the signal is.
    Q_PROPERTY(double displayGamma MEMBER m_displayGamma NOTIFY displayChanged)
    // Display First Field (1), Second Field (2) or Both Fields (0): an
    // interlaced sequence's picture one field at a time.
    Q_PROPERTY(int displayField MEMBER m_displayField NOTIFY displayChanged)
    // VR Video > Enable: an equirectangular sequence seen through a flat
    // camera, turned by vrPan and vrTilt (degrees), vrFov degrees across;
    // vrLayout "mono", "overUnder" or "sideBySide".
    Q_PROPERTY(bool vrView MEMBER m_vrView NOTIFY displayChanged)
    Q_PROPERTY(double vrPan MEMBER m_vrPan NOTIFY displayChanged)
    Q_PROPERTY(double vrTilt MEMBER m_vrTilt NOTIFY displayChanged)
    Q_PROPERTY(double vrFov MEMBER m_vrFov NOTIFY displayChanged)
    Q_PROPERTY(QString vrLayout MEMBER m_vrLayout NOTIFY displayChanged)
    // Aspect Ratio Correction: a pixel's width over its height, so
    // anamorphic and DV frames show at their real shape; 1 is square.
    Q_PROPERTY(double pixelAspect READ pixelAspect WRITE setPixelAspect NOTIFY frameRectChanged)

public:
    explicit ProgramView(QQuickItem *parent = nullptr);
    ~ProgramView() override;

    Player *player() const { return m_player; }
    void setPlayer(Player *player);
    QRectF frameRect() const;
    bool showSafeMargins() const { return m_safe; }
    void setShowSafeMargins(bool on);
    double zoom() const { return m_zoom; }
    void setZoom(double zoom);
    QPointF pan() const { return m_pan; }
    double pixelAspect() const { return m_pixelAspect; }
    void setPixelAspect(double aspect);
    void setPan(QPointF pan);
    // The software path's picture, for the item that shows it.
    void paintFlat(QPainter *painter);

    // Read by the renderer during synchronize.
    FrameLayers m_frame;
    // The frame as the display options show it: in "alpha" every layer is
    // its shape in white over black; with the grid, a checkerboard of
    // `gridSize` pixels goes under everything instead of black.
    static FrameLayers forDisplay(const FrameLayers &frame, const QString &mode, bool grid, QSize gridSize, float gamma = 1.0f, int field = 0);
    // The VR view of a finished frame: `fx` is a layerfx::viewPass.
    static FrameLayers vrViewOf(const FrameLayers &frame, double pan, double tilt, double fov, double aspect, int layout);
    static FrameLayers layersForDisplay(const FrameLayers &frame, const QString &mode, bool grid, QSize gridSize);
    // Hands the Lumetri Scopes the picture as the signal is: `image` is
    // what the monitor shows, through a Viewer Gamma of `gamma`; `covered`
    // is the part of the frame it holds (0..1), less than all when zoomed in.
    static void feedScopes(QImage image, float gamma, const QRectF &covered = QRectF(0, 0, 1, 1));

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
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *data) override;

private:
    void pushViewSize();
    void refresh(); // update(), and the software picture's too
    // The software path: whether Qt Quick draws without a GPU, and asking
    // the flattening thread for the current frame as an image.
    bool software() const;
    void flattenLater();
    void flattenLoop();
    QQuickItem *m_picture = nullptr; // shows m_flat
    QImage m_flat;            // the last flattened frame (GUI thread)
    bool m_flatFedScopes = false;
    std::thread m_flatThread;
    std::mutex m_flatMutex;
    std::condition_variable m_flatWake;
    std::function<void()> m_flatJob; // the newest frame to flatten; older ones are dropped
    bool m_flatQuit = false;

    QPointer<Player> m_player;
    QTimer m_resize;
    QTimer m_scopeTick;
    bool m_safe = false;
    double m_zoom = 0;
    double m_pixelAspect = 1;
    QPointF m_pan;
public:
    bool m_feedsScopes = false;
    // Bumped by every refresh; the scopes were last fed at m_scopeStamp. The
    // scope tick renders only when they differ, not every 110 ms while open.
    quint64 m_frameStamp = 1;
    quint64 m_scopeStamp = 0;
    bool m_scopesWanted = false; // at the last tick: opening them asks for a frame
    bool m_transparencyGrid = false;
    QString m_displayMode = "composite";
    QSizeF m_titleSafe{20, 20};
    QSizeF m_actionSafe{10, 10};
    double m_displayGamma = 1.0;
    int m_displayField = 0;
    bool m_vrView = false;
    double m_vrPan = 0, m_vrTilt = 0, m_vrFov = 90;
    QString m_vrLayout = "mono";
};
