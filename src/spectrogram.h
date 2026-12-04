#pragma once

#include <QColor>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QQuickPaintedItem>
#include <algorithm>
#include <QSet>
#include <QThreadPool>
#include <QVector>

// Spectrograms of audio files, as Audacity's spectrogram track view shows
// them: computed once per file in the background (the mid of both channels
// at 32 kHz, 1024- to 4096-point Hann frames every 20 ms), kept as dB levels on a
// fine log-frequency grid (kRows rows from 20 Hz to 16 kHz), so any
// display scale can be drawn from it.
class SpectrogramStore : public QObject {
    Q_OBJECT
public:
    static SpectrogramStore *instance();
    static constexpr int kRate = 32000;
    static constexpr int kFramesPerSecond = 50;
    static constexpr int kRows = 256;
    static constexpr double kLowHz = 20;
    static constexpr double kHighHz = 16000;
    // Hz at row `row` (0 the bottom) and back.
    static double rowHz(double row);
    static double rowOf(double hz);
    struct Data {
        // kRows dB values (clamped to -120..0, as signed bytes of -dB) per frame.
        QVector<qint8> levels;
        int frames = 0;
        bool isEmpty() const { return frames == 0; }
        double at(int frame, int row) const { return -double(levels[qsizetype(frame) * kRows + row]); }
    };
    // The spectrogram if ready, otherwise starts making it. `fftSize`
    // (1024, 2048 or 4096) trades time detail for frequency detail.
    Data spectrogram(const QString &path, int fftSize = 2048);
    static Data compute(const QString &path, int fftSize = 2048);
    // From samples already in memory (stereo interleaved at kRate).
    static Data computeFrom(const std::vector<float> &stereo, int fftSize = 2048);
    Q_INVOKABLE void forget(const QString &path);

signals:
    void ready(const QString &path);

private:
    QMutex m_mutex;
    QHash<QString, Data> m_data; // by path and size
    QSet<QString> m_running;
    QThreadPool *m_pool = nullptr;
};

// A clip's spectrogram for the timeline: frequency up the height (Linear,
// Logarithmic, Mel, Bark or ERB scale over Min..Max Frequency), level as
// color (Gain lifts it, Range sets how many dB down is black), in a
// Color, Inferno, Grayscale or Inverse Grayscale scheme.
class SpectrogramItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY changed)
    Q_PROPERTY(double startUs MEMBER m_startUs WRITE setStartUs NOTIFY changed)
    Q_PROPERTY(double endUs MEMBER m_endUs WRITE setEndUs NOTIFY changed)
    Q_PROPERTY(QString scale MEMBER m_scale WRITE setScale NOTIFY changed)       // linear, log, mel, bark, erb
    Q_PROPERTY(QString scheme MEMBER m_scheme WRITE setScheme NOTIFY changed)    // color, inferno, gray, inverse
    Q_PROPERTY(double minHz MEMBER m_minHz WRITE setMinHz NOTIFY changed)
    Q_PROPERTY(double maxHz MEMBER m_maxHz WRITE setMaxHz NOTIFY changed)
    Q_PROPERTY(double gainDb MEMBER m_gainDb WRITE setGainDb NOTIFY changed)
    Q_PROPERTY(double rangeDb MEMBER m_rangeDb WRITE setRangeDb NOTIFY changed)
    Q_PROPERTY(int fftSize MEMBER m_fftSize WRITE setFftSize NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)

public:
    explicit SpectrogramItem(QQuickItem *parent = nullptr);
    void paint(QPainter *painter) override;
    // The picture for this item's settings at `size`, as paint() draws it.
    QImage render(QSize size) const;
    // The frequency at `y` (0 the top) with this item's scale and range.
    Q_INVOKABLE double hzAt(double y) const { return frequency(m_scale, 1 - std::clamp(y / std::max(1.0, height()), 0.0, 1.0), m_minHz, m_maxHz); }

    QString path() const { return m_path; }
    void setPath(const QString &path);
    void setStartUs(double us);
    void setEndUs(double us);
    void setScale(const QString &scale);
    void setScheme(const QString &scheme);
    void setMinHz(double hz);
    void setMaxHz(double hz);
    void setGainDb(double db);
    void setRangeDb(double db);
    void setFftSize(int size);
    bool ready() const { return !m_data.isEmpty(); }
    // Height fraction (0 bottom, 1 top) for `hz` on a scale, and back.
    static double position(const QString &scale, double hz, double minHz, double maxHz);
    static double frequency(const QString &scale, double position, double minHz, double maxHz);
    static QRgb colorFor(const QString &scheme, double level); // level 0..1

signals:
    void changed();

private:
    void refresh();
    QString m_path;
    double m_startUs = 0, m_endUs = 0;
    QString m_scale = "log", m_scheme = "color";
    double m_minHz = 50, m_maxHz = 16000, m_gainDb = 20, m_rangeDb = 80;
    int m_fftSize = 2048;
    SpectrogramStore::Data m_data;
};
