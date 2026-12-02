#pragma once

#include <QColor>
#include <QImage>
#include <QObject>
#include <QPointF>
#include <QQuickPaintedItem>
#include <QVariantMap>
#include <atomic>

// The picture the scopes measure: a small copy of the Program monitor's
// frame, read back from the GPU a few times a second while a scope is open.
// Lumetri's eyedroppers and Auto read the same copy.
class ScopeSource : public QObject {
    Q_OBJECT
    // An eyedropper is armed: the Program monitor's next click samples.
    Q_PROPERTY(bool picking READ picking NOTIFY pickingChanged)
    Q_PROPERTY(QString pickPurpose READ pickPurpose NOTIFY pickingChanged)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY frameChanged)

public:
    static ScopeSource *instance();
    QImage frame() const { return m_frame; }
    bool hasFrame() const { return !m_frame.isNull(); }
    // Called from the render thread; hands the image to the main thread.
    void deliver(const QImage &image);
    // How many scopes are showing: the monitor reads back only when any are.
    bool wanted() const { return m_viewers.load() > 0; }
    void addViewer() { ++m_viewers; }
    void removeViewer() { --m_viewers; }
    // Keeps the copy coming without a scope open (Auto, eyedroppers).
    Q_INVOKABLE void watch(bool on) { on ? addViewer() : removeViewer(); }

    bool picking() const { return !m_purpose.isEmpty(); }
    QString pickPurpose() const { return m_purpose; }
    // Arms the eyedropper; `purpose` comes back with the color.
    Q_INVOKABLE void startPick(const QString &purpose);
    Q_INVOKABLE void cancelPick();
    // Samples at (x, y), 0..1 across the picture, and emits picked(). Waits
    // for a frame when none has come back yet.
    Q_INVOKABLE void pick(double x, double y);
    // The average color of a small square around (x, y), 0..1 across.
    Q_INVOKABLE QColor colorAt(double x, double y) const { return sample(m_frame, x, y, 2); }
    static QColor sample(const QImage &frame, double x, double y, int radius);
    // Luma levels of the frame for Auto: {low, high, median} (0..1), the
    // 0.5% and 99.5% points so a few stray pixels don't count.
    Q_INVOKABLE QVariantMap levels() const { return levelsOf(m_frame); }
    static QVariantMap levelsOf(const QImage &frame);

signals:
    void frameChanged();
    void pickingChanged();
    void picked(const QString &purpose, const QColor &color);

private:
    QImage m_frame;
    std::atomic<int> m_viewers{0};
    QString m_purpose;
    bool m_pending = false;
    QPointF m_pendingAt;
};

// Lumetri Scopes: waveform (luma, RGB, YC, YC without chroma), parade (RGB
// or YUV), vectorscope (YUV or HLS) and histogram, drawn from ScopeSource
// with Premiere's graticules.
class ScopeItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(double brightness READ brightness WRITE setBrightness NOTIFY brightnessChanged)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY hasFrameChanged)
    // rgb, yuv, rgbWhite, yuvWhite
    Q_PROPERTY(QString paradeType READ paradeType WRITE setParadeType NOTIFY optionsChanged)
    // auto, rec601, rec709, rec2100: the luma and color difference weights
    Q_PROPERTY(QString colorspace READ colorspace WRITE setColorspace NOTIFY optionsChanged)
    // 8bit or float: the right-hand labels on waveforms and parades
    Q_PROPERTY(QString scale READ scale WRITE setScale NOTIFY optionsChanged)
    // On, levels outside 0..100 IRE are cut off; off, the plot runs -20..120.
    Q_PROPERTY(bool clamp READ clamp WRITE setClamp NOTIFY optionsChanged)

public:
    explicit ScopeItem(QQuickItem *parent = nullptr);
    ~ScopeItem() override;

    QString mode() const { return m_mode; }
    void setMode(const QString &mode);
    double brightness() const { return m_brightness; }
    void setBrightness(double value);
    bool hasFrame() const { return !m_plot.isNull(); }
    QString paradeType() const { return m_options.paradeType; }
    void setParadeType(const QString &type);
    QString colorspace() const { return m_options.colorspace; }
    void setColorspace(const QString &space);
    QString scale() const { return m_scale; }
    void setScale(const QString &scale);
    bool clamp() const { return m_options.clamp; }
    void setClamp(bool on);

    void paint(QPainter *painter) override;

    struct Options {
        QString colorspace = "rec709";
        bool clamp = true;
        double brightness = 1;
        QString paradeType = "rgb";
    };
    // Kr and Kb of a colorspace; Automatic is the sequence's Rec. 709.
    static void weights(const QString &colorspace, float &kr, float &kb);

    // The plots without painting: for tests. Each is a 256-high (or
    // 256 x 256 for the vectorscope) image of hit counts turned to light;
    // unclamped waveforms and parades are 358 high, -20 to 120 IRE.
    static QImage waveform(const QImage &frame, bool rgb, double brightness);
    // RGB, or with `ycbcr` the YCbCr parade (Y, Cb, Cr) the Program
    // Monitor's Display Mode offers.
    static QImage parade(const QImage &frame, double brightness, bool ycbcr = false);
    static QImage vectorscope(const QImage &frame, double brightness);
    static QVector<int> histogram(const QImage &frame, int channel); // 0 r, 1 g, 2 b, 3 luma
    // type: luma, rgb, yc, ycNoChroma
    static QImage waveform(const QImage &frame, const QString &type, const Options &options);
    static QImage parade(const QImage &frame, const Options &options);
    static QImage vectorscope(const QImage &frame, bool hls, const Options &options);
    static QVector<int> histogram(const QImage &frame, int channel, const QString &colorspace);

signals:
    void modeChanged();
    void brightnessChanged();
    void hasFrameChanged();
    void optionsChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    void rebuild();
    void paintGraticule(QPainter *painter, const QRectF &area);
    void paintVectorscope(QPainter *painter, const QRectF &area);
    void paintHistogram(QPainter *painter, const QRectF &area);

    QString m_mode = "waveform";
    double m_brightness = 1;
    Options m_options;
    QString m_scale = "8bit";
    QImage m_plot;
    QVector<int> m_hist[4];
    bool m_viewing = false;
};
