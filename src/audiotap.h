#pragma once

#include <QMutex>
#include <QObject>
#include <QVariantList>
#include <array>
#include <atomic>
#include <vector>

// What the Track Fx Editor shows: the audio on one track's bus before and
// after its effects, kept from the playing mix, and measured on request
// (spectrum, levels, multiband gain reduction).
class AudioTap : public QObject {
    Q_OBJECT
    Q_PROPERTY(int track READ track WRITE setTrack NOTIFY trackChanged)

public:
    static AudioTap *instance();
    int track() const { return m_track.load(); }
    void setTrack(int track);

    // From the mixing thread.
    void push(int track, const float *before, const float *after, int frames, const std::array<float, 4> &reduction);

    // Log-spaced levels in dB from 20 Hz to 20 kHz, `bands` of them.
    Q_INVOKABLE QVariantList spectrum(bool input, int bands = 96) const;
    Q_INVOKABLE QVariantList reduction() const;      // per multiband band, dB
    Q_INVOKABLE QVariantList levels(bool input) const; // [left, right] peak in dB

signals:
    void trackChanged();

private:
    explicit AudioTap(QObject *parent = nullptr) : QObject(parent) {}
    std::atomic<int> m_track{-1};
    mutable QMutex m_mutex;
    std::vector<float> m_before, m_after; // the last 4096 stereo frames
    std::array<float, 4> m_reduction{};
};
