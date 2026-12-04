#pragma once

#include <QImage>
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
class QQuickImageProvider;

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

    // The Audio Analysis panel's feed: the playing master mix (stereo),
    // kept while `watchMix` is on, apart from the track tap above.
    Q_INVOKABLE void setWatchMix(bool on);
    Q_INVOKABLE bool watchingMix() const { return m_watchMix.load(); }
    void pushMix(const float *stereo, int frames, int rate);
    Q_INVOKABLE QVariantList mixSpectrum(int bands = 96) const { return spectrumOf(2, bands); }
    Q_INVOKABLE QVariantList mixLevels() const { return levelsOf(2); }
    Q_INVOKABLE double mixCorrelation() const { return correlationOf(2); }
    Q_INVOKABLE double mixMonoLoss() const { return monoLossOf(2); }
    Q_INVOKABLE QVariantList mixGoniometer(int count) const { return goniometerOf(2, count); }
    // The spectrogram: mixSpectrum's bands as one more column of a
    // 256-column image (quiet black, then blue, red, yellow, white), served
    // as image://audiotap/spectrogram; returns the bands as mixSpectrum.
    Q_INVOKABLE QVariantList mixSpectrogramStep(int bands = 96);
    Q_INVOKABLE int spectrogramColumns() const { return m_gramColumns; }
    QImage spectrogramImage() const;
    // For QQmlEngine::addImageProvider("audiotap", ...).
    static QQuickImageProvider *imageProvider();

signals:
    void trackChanged();

private:
    // 0 the tapped track after its effects, 1 before, 2 the master mix.
    // (Call with the mutex held.)
    const std::vector<float> &kept(int which) const;
    QVariantList spectrumOf(int which, int bands) const;
    QVariantList levelsOf(int which) const;
    double correlationOf(int which) const;
    double monoLossOf(int which) const;
    QVariantList goniometerOf(int which, int count) const;
    std::atomic<bool> m_watchMix{false};
    std::atomic<int> m_mixRate{48000};
    // The mix: a ring allocated when watching starts, so the audio thread
    // only copies into it (and skips a block rather than wait on a reader);
    // readers get it in order through m_mixOrdered.
    std::vector<float> m_mix;
    size_t m_mixPos = 0, m_mixFill = 0; // in frames
    mutable std::vector<float> m_mixOrdered;
    QImage m_gram; // a ring of columns; m_gramNext is the oldest
    int m_gramNext = 0, m_gramColumns = 0;
    std::atomic<int> m_rate{48000}; // the mix rate the kept samples run at
    explicit AudioTap(QObject *parent = nullptr) : QObject(parent) {}
    std::atomic<int> m_track{-1};
    mutable QMutex m_mutex;
    std::vector<float> m_before, m_after; // the last 4096 stereo frames
    std::array<float, 4> m_reduction{};
};
