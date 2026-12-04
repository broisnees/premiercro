#pragma once

#include <QColor>
#include <QQuickPaintedItem>
#include <map>
#include <memory>
#include <vector>

class AudioDecoder;

// The timeline's Sample View: a clip's sound at sample level (Audacity's
// waveform zoomed all the way in), both channels in two lanes. Below one
// pixel a sample the columns show each stretch's low and high; above it
// the samples join in a line; past six pixels each gets a stem and a dot.
// Drawn samples (the Draw tool) show over the media's until they are
// written; a selection shades its samples. Only what's on screen is read,
// from a decoder kept open for the clip.
class SampleViewItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY changed)
    Q_PROPERTY(int rate MEMBER m_rate WRITE setRate NOTIFY changed)
    Q_PROPERTY(int channels MEMBER m_channels WRITE setChannels NOTIFY changed) // the clip's channel mode
    // The media sample at the left edge, and how wide one sample is.
    Q_PROPERTY(double firstSample MEMBER m_first WRITE setFirstSample NOTIFY changed)
    Q_PROPERTY(double pixelsPerSample MEMBER m_pps WRITE setPixelsPerSample NOTIFY changed)
    // Shaded media samples [selectionFrom, selectionTo); -1 none.
    Q_PROPERTY(double selectionFrom MEMBER m_selFrom WRITE setSelectionFrom NOTIFY changed)
    Q_PROPERTY(double selectionTo MEMBER m_selTo WRITE setSelectionTo NOTIFY changed)
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY changed)
    Q_PROPERTY(int editCount READ editCount NOTIFY editsChanged)

public:
    explicit SampleViewItem(QQuickItem *parent = nullptr);
    ~SampleViewItem() override;
    void paint(QPainter *painter) override;

    QString path() const { return m_path; }
    void setPath(const QString &path);
    void setRate(int rate);
    void setChannels(int channels);
    void setFirstSample(double sample);
    void setPixelsPerSample(double pps);
    void setSelectionFrom(double sample);
    void setSelectionTo(double sample);
    int editCount() const { return int(m_edits.size()); }

    Q_INVOKABLE double sampleAt(double x) const { return m_first + x / m_pps; }
    Q_INVOKABLE double xOf(double sample) const { return (sample - m_first) * m_pps; }
    // The lane at `y` (0 left, 1 right) and the level there, -1..1.
    Q_INVOKABLE int laneAt(double y) const { return y < height() / 2 ? 0 : 1; }
    Q_INVOKABLE double valueAt(double y) const;
    // A sample's value as shown (drawn over the media's).
    Q_INVOKABLE double value(qint64 sample, int channel);
    // The zero crossing (both channels taken together) nearest `sample`
    // within `radius` samples, or `sample` itself when there is none.
    Q_INVOKABLE double nearestZeroCrossing(double sample, int radius = 4096);
    // Draw tool: one channel of one sample, or a straight run between two.
    Q_INVOKABLE void draw(qint64 from, double fromValue, qint64 to, double toValue, int channel);
    // [[media sample, left, right], ...] for every drawn sample, in order.
    Q_INVOKABLE QVariantList edits();
    Q_INVOKABLE void clearEdits();

signals:
    void changed();
    void editsChanged();

private:
    // Media samples [from, from + count) as the clip plays them, stereo.
    const float *samples(qint64 from, qint64 count);
    QString m_path;
    int m_rate = 48000;
    int m_channels = 0;
    double m_first = 0;
    double m_pps = 4;
    double m_selFrom = -1, m_selTo = -1;
    QColor m_color{"#9fe2b0"};
    std::unique_ptr<AudioDecoder> m_decoder;
    std::vector<float> m_buffer;
    qint64 m_bufferFrom = -1, m_bufferCount = 0;
    std::map<qint64, std::pair<float, float>> m_edits; // NaN: that channel untouched
};
