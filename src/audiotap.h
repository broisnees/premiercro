#pragma once

#include <QMutex>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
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
    void push(int track, const float *before, const float *after, int frames, const std::array<float, 4> &reduction,
              int rate = 48000);

    // Log-spaced levels in dB from 20 Hz to 20 kHz, `bands` of them.
    Q_INVOKABLE QVariantList spectrum(bool input, int bands = 96) const;
    Q_INVOKABLE QVariantList reduction() const;      // per multiband band, dB
    Q_INVOKABLE QVariantList levels(bool input) const; // [left, right] peak in dB
    // Left/right phase correlation of the kept audio, -1 to +1 (0 if silent).
    Q_INVOKABLE double correlation(bool input) const;
    // How much quieter the kept audio gets summed to mono, in dB
    // (0 for mono, 3 for unrelated channels, large when they cancel).
    Q_INVOKABLE double monoLoss(bool input) const;
    // Goniometer points: the last `count` frames as [side, mid, side, mid...],
    // mid up and side across, each scaled so full scale reaches 1.
    Q_INVOKABLE QVariantList goniometer(bool input, int count) const;
    // Loudness meter readings by key ("c<clip>:<index>" or "t<bus>:<slot>"),
    // and an EQ's response at `hz` for the editors' curves (audiorack.cpp).
    Q_INVOKABLE QVariantMap loudness(const QString &key) const;
    Q_INVOKABLE void resetLoudness(const QString &key);
    Q_INVOKABLE QVariantList response(const QString &type, const QVariantMap &values, const QVariantList &hz) const;
    // A dynamics effect's static curve: output dB for each input dB.
    Q_INVOKABLE QVariantList transfer(const QString &type, const QVariantMap &values, const QVariantList &inDb) const;
    // Distortion's waveshaper curve: output for each input value in -1..1.
    Q_INVOKABLE QVariantList waveshape(const QString &type, const QVariantMap &values, const QVariantList &x) const;
    // A reverb's measured energy decay in dB at `points` steps over `seconds`.
    Q_INVOKABLE QVariantList decayCurve(const QString &type, const QVariantMap &values, double seconds, int points) const;
    // A captured noise profile (Noise Reduction's "profile" string) as dB at
    // `points` log-spaced frequencies from 20 Hz to 20 kHz; {} if none.
    Q_INVOKABLE QVariantList noiseProfileCurve(const QString &profile, int points) const;
    // The effect's built-in presets: [{name, values}] (audiopresets.h).
    Q_INVOKABLE QVariantList presets(const QString &type) const;

signals:
    void trackChanged();

private:
    std::atomic<int> m_rate{48000}; // the mix rate the kept samples run at
    explicit AudioTap(QObject *parent = nullptr) : QObject(parent) {}
    std::atomic<int> m_track{-1};
    mutable QMutex m_mutex;
    std::vector<float> m_before, m_after; // the last 4096 stereo frames
    std::array<float, 4> m_reduction{};
};
