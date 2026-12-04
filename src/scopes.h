#pragma once

#include <QColor>
#include <QFont>
#include <QImage>
#include <QPainter>
#include <QTransform>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QQuickPaintedItem>
#include <QVariantMap>
#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>

class QThread;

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
    ScopeSource();
    static ScopeSource *instance();
    QImage frame() const { return m_frame; }
    bool hasFrame() const { return !m_frame.isNull(); }
    // Called from the render thread; hands the image to the main thread.
    // `covered` is the part of the frame it shows (0..1 across and down).
    void deliver(const QImage &image, const QRectF &covered = QRectF(0, 0, 1, 1));
    // Runs `job` (which ends in deliver()) on the scopes' worker thread, so
    // the render thread only queues it. The newest job wins: one arriving
    // while another runs replaces any still waiting, so slow work drops
    // frames instead of building a backlog.
    void deliverLater(std::function<void()> job);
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
    // for a frame when none has come back yet. `radius` -1 averages a small
    // area of the scopes' copy (Lumetri's droppers); 0 or more reads the
    // monitor's full picture, 0 one pixel and 2 a 5x5 average (Ctrl-click).
    Q_INVOKABLE void pick(double x, double y, int radius = -1);
    // The average color of a small square around (x, y), 0..1 across.
    Q_INVOKABLE QColor colorAt(double x, double y) const
    {
        return sample(m_frame, (x - m_covered.x()) / std::max(1e-9, m_covered.width()), (y - m_covered.y()) / std::max(1e-9, m_covered.height()), 2);
    }
    static QColor sample(const QImage &frame, double x, double y, int radius);
    // The same on any image format, reading exact pixels.
    static QColor samplePixels(const QImage &frame, double x, double y, int radius);
    // Luma levels of the frame for Auto: {low, high, median} (0..1), the
    // 0.5% and 99.5% points so a few stray pixels don't count.
    Q_INVOKABLE QVariantMap levels() const { return levelsOf(m_frame); }
    static QVariantMap levelsOf(const QImage &frame);

    // What the scopes cost the GUI thread, for A1EDIT_PERF runs and tests:
    // milliseconds spent there building plots, painting them (the render
    // thread paints while the GUI thread waits in sync) and the plots built.
    Q_INVOKABLE QVariantMap cost() const
    {
        return {{"guiMs", s_guiNs.load() / 1e6}, {"paintMs", s_paintNs.load() / 1e6}, {"plots", s_plots.load()}};
    }
    Q_INVOKABLE void resetCost() { s_guiNs = 0; s_paintNs = 0; s_plots = 0; }
    static inline std::atomic<qint64> s_guiNs{0}, s_paintNs{0}, s_plots{0};
    // The thread pool the scopes' work runs on, off the GUI and render threads.
    static class QThreadPool *pool();

signals:
    void frameChanged();
    void pickingChanged();
    void picked(const QString &purpose, const QColor &color);

private:
    QImage m_frame;
    // While an eyedropper is armed: the picture at the monitor's size and
    // the part of the frame it covers.
    QImage m_full;
    QRectF m_covered{0, 0, 1, 1};
    std::atomic<int> m_viewers{0};
    struct Feed;
    std::shared_ptr<Feed> m_feed;
    QString m_purpose;
    bool m_pending = false;
    QPointF m_pendingAt;
    int m_pendingRadius = -1;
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
    bool hasFrame() const { return !m_shown.image.isNull(); }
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
        bool operator==(const Options &) const = default;
    };
    // What to build: the frame, the mode and options, and (when `device` is
    // set) how the item last painted, so the worker can draw the finished
    // picture the same way.
    struct Request {
        QImage frame;
        QString mode;
        Options options;
        QString scale = "8bit";
        QSizeF size;
        QSize device;
        qreal devicePixelRatio = 1;
        QTransform transform;
        QPainter::RenderHints hints;
        QFont font;
    };
    // One built scope: the plot image (the histogram's four channels
    // instead), with the mode and options it was built for so painting
    // matches it; the finished picture (`view`, as paint() would draw it
    // for `drawn`); and the thread that built it (for tests).
    struct Plot {
        QImage image;
        QVector<int> hist[4];
        QString mode;
        Options options;
        QImage view;
        Request drawn;
        QThread *thread = nullptr;
    };
    // Builds the plot for a ScopeItem mode, as rebuild() shows it, and its
    // finished picture when the request says how. Pure, so it runs on any
    // thread.
    static Plot compute(const Request &request);
    static Plot compute(const QImage &frame, const QString &mode, const Options &options)
    {
        return compute(Request{frame, mode, options});
    }
    // Draws a plot with its graticule into `bounds`: what the item shows.
    static void draw(QPainter *painter, const QRectF &bounds, const Plot &plot, const QString &scale);
    // Runs compute() on the scopes' worker thread pool and hands the result
    // to `ready` on the thread that asked (the GUI thread). One plot at a
    // time: a request while one is building waits, and a newer request
    // replaces it, so the newest frame wins and nothing piles up.
    class Plotter {
    public:
        explicit Plotter(std::function<void(Plot &&)> ready);
        ~Plotter();
        void request(const Request &request);
        void request(const QImage &frame, const QString &mode, const Options &options)
        {
            request(Request{frame, mode, options});
        }
        bool busy() const;
    private:
        struct State;
        static void start(const std::shared_ptr<State> &state, const Request &request);
        std::shared_ptr<State> m_state;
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
    static void paintGraticule(QPainter *painter, const QRectF &area, const Plot &plot, const QString &scale);
    static void paintVectorscope(QPainter *painter, const QRectF &area, const Plot &plot);
    static void paintHistogram(QPainter *painter, const QRectF &area, const Plot &plot, const QString &scale);

    QString m_mode = "waveform";
    double m_brightness = 1;
    Options m_options;
    QString m_scale = "8bit";
    // The plot on screen, and the worker building the next one.
    Plot m_shown;
    Plotter m_plotter;
    bool m_viewing = false;
    // How the item last painted (written by paint() during the scene
    // graph's sync, while the GUI thread waits), and what was last asked of
    // the worker, so a resize asks once for a picture at the new size.
    Request m_painted;
    Request m_asked;
    bool m_redrawPosted = false;
};
