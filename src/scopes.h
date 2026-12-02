#pragma once

#include <QImage>
#include <QObject>
#include <QQuickPaintedItem>
#include <atomic>

// The picture the scopes measure: a small copy of the Program monitor's
// frame, read back from the GPU a few times a second while a scope is open.
class ScopeSource : public QObject {
    Q_OBJECT
public:
    static ScopeSource *instance();
    QImage frame() const { return m_frame; }
    // Called from the render thread; hands the image to the main thread.
    void deliver(const QImage &image);
    // How many scopes are showing: the monitor reads back only when any are.
    bool wanted() const { return m_viewers.load() > 0; }
    void addViewer() { ++m_viewers; }
    void removeViewer() { --m_viewers; }

signals:
    void frameChanged();

private:
    QImage m_frame;
    std::atomic<int> m_viewers{0};
};

// Lumetri Scopes: waveform (luma or RGB), RGB parade, vectorscope (YUV)
// and histogram, drawn from ScopeSource with Premiere's graticules.
class ScopeItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(double brightness READ brightness WRITE setBrightness NOTIFY brightnessChanged)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY hasFrameChanged)

public:
    explicit ScopeItem(QQuickItem *parent = nullptr);
    ~ScopeItem() override;

    QString mode() const { return m_mode; }
    void setMode(const QString &mode);
    double brightness() const { return m_brightness; }
    void setBrightness(double value);
    bool hasFrame() const { return !m_plot.isNull(); }

    void paint(QPainter *painter) override;

    // The plots without painting: for tests. Each is a 256-high (or
    // 256 x 256 for the vectorscope) image of hit counts turned to light.
    static QImage waveform(const QImage &frame, bool rgb, double brightness);
    // RGB, or with `ycbcr` the YCbCr parade (Y, Cb, Cr) the Program
    // Monitor's Display Mode offers.
    static QImage parade(const QImage &frame, double brightness, bool ycbcr = false);
    static QImage vectorscope(const QImage &frame, double brightness);
    static QVector<int> histogram(const QImage &frame, int channel); // 0 r, 1 g, 2 b, 3 luma

signals:
    void modeChanged();
    void brightnessChanged();
    void hasFrameChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    void rebuild();
    void paintGraticule(QPainter *painter, const QRectF &area);
    void paintVectorscope(QPainter *painter, const QRectF &area);
    void paintHistogram(QPainter *painter, const QRectF &area);

    QString m_mode = "waveform";
    double m_brightness = 1;
    QImage m_plot;
    QVector<int> m_hist[4];
    bool m_viewing = false;
};
