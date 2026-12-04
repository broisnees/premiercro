#include "audiotap.h"
#include "audiopresets.h"

#include "timelinestate.h"

#include <QCoreApplication>
#include <QPainter>
#include <QQuickImageProvider>
#include <algorithm>
#include <cmath>

namespace {
constexpr size_t kKeep = 4096;
}

AudioTap *AudioTap::instance()
{
    static AudioTap *tap = [] {
        auto *created = new AudioTap;
        if (QCoreApplication::instance())
            created->moveToThread(QCoreApplication::instance()->thread());
        return created;
    }();
    return tap;
}

void AudioTap::setTrack(int track)
{
    if (m_track.exchange(track) != track) {
        QMutexLocker lock(&m_mutex);
        m_before.clear();
        m_after.clear();
        m_reduction = {};
        emit trackChanged();
    }
}

void AudioTap::push(int track, const float *before, const float *after, int frames, const std::array<float, 4> &reduction,
                    int rate)
{
    if (track != m_track.load() || frames <= 0)
        return;
    m_rate = rate;
    QMutexLocker lock(&m_mutex);
    auto keep = [frames](std::vector<float> &into, const float *from) {
        into.insert(into.end(), from, from + size_t(frames) * 2);
        if (into.size() > kKeep * 2)
            into.erase(into.begin(), into.end() - kKeep * 2);
    };
    keep(m_before, before);
    keep(m_after, after);
    m_reduction = reduction;
}

QVariantList AudioTap::spectrum(bool input, int bands) const
{
    return spectrumOf(input ? 1 : 0, bands);
}

QVariantList AudioTap::spectrumOf(int which, int bands) const
{
    std::vector<float> mono;
    {
        QMutexLocker lock(&m_mutex);
        const std::vector<float> &from = kept(which);
        const size_t n = std::min<size_t>(2048, from.size() / 2);
        mono.resize(n);
        const size_t start = from.size() / 2 - n;
        for (size_t i = 0; i < n; ++i)
            mono[i] = (from[(start + i) * 2] + from[(start + i) * 2 + 1]) / 2;
    }
    QVariantList out;
    const int n = int(mono.size());
    if (n < 256) {
        for (int b = 0; b < bands; ++b)
            out.append(-90.0);
        return out;
    }
    // A windowed DFT at each band's center frequency (Goertzel), so the
    // log-spaced bands each get an exact bin.
    const double rate = which == 2 ? m_mixRate.load() : m_rate.load();
    double windowSum = 0;
    std::vector<double> windowed(n);
    for (int i = 0; i < n; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / (n - 1));
        windowed[i] = mono[i] * w;
        windowSum += w;
    }
    for (int b = 0; b < bands; ++b) {
        const double frequency = 20.0 * std::pow(1000.0, (b + 0.5) / bands);
        const double coefficient = 2 * std::cos(2 * M_PI * frequency / rate);
        double s1 = 0, s2 = 0;
        for (int i = 0; i < n; ++i) {
            const double s = windowed[i] + coefficient * s1 - s2;
            s2 = s1;
            s1 = s;
        }
        const double power = s1 * s1 + s2 * s2 - coefficient * s1 * s2;
        const double magnitude = 2 * std::sqrt(std::max(0.0, power)) / windowSum;
        out.append(std::max(-90.0, 20 * std::log10(std::max(magnitude, 1e-9))));
    }
    return out;
}

const std::vector<float> &AudioTap::kept(int which) const
{
    if (which != 2)
        return which == 1 ? m_before : m_after;
    m_mixOrdered.resize(m_mixFill * 2);
    const size_t ring = m_mix.size() / 2, first = (m_mixPos + ring - m_mixFill) % std::max<size_t>(1, ring);
    for (size_t i = 0; i < m_mixFill; ++i) {
        const size_t at = (first + i) % ring;
        m_mixOrdered[i * 2] = m_mix[at * 2];
        m_mixOrdered[i * 2 + 1] = m_mix[at * 2 + 1];
    }
    return m_mixOrdered;
}

void AudioTap::setWatchMix(bool on)
{
    QMutexLocker lock(&m_mutex);
    m_mix.assign(on ? kKeep * 2 : 0, 0.0f);
    m_mixPos = m_mixFill = 0;
    m_watchMix = on;
}

void AudioTap::pushMix(const float *stereo, int frames, int rate)
{
    if (!m_watchMix.load(std::memory_order_relaxed) || frames <= 0)
        return;
    m_mixRate = rate;
    // The device's thread: no waiting on a reader, no allocation.
    if (!m_mutex.tryLock())
        return;
    const size_t ring = m_mix.size() / 2;
    if (ring > 0) {
        const size_t n = std::min<size_t>(size_t(frames), ring);
        const float *from = stereo + (size_t(frames) - n) * 2;
        for (size_t i = 0; i < n; ++i) {
            m_mix[m_mixPos * 2] = from[i * 2];
            m_mix[m_mixPos * 2 + 1] = from[i * 2 + 1];
            m_mixPos = (m_mixPos + 1) % ring;
        }
        m_mixFill = std::min(ring, m_mixFill + n);
    }
    m_mutex.unlock();
}

QVariantList AudioTap::reduction() const
{
    QMutexLocker lock(&m_mutex);
    return {m_reduction[0], m_reduction[1], m_reduction[2], m_reduction[3]};
}

QVariantList AudioTap::levels(bool input) const
{
    return levelsOf(input ? 1 : 0);
}

QVariantList AudioTap::levelsOf(int which) const
{
    QMutexLocker lock(&m_mutex);
    const std::vector<float> &from = kept(which);
    float peak[2] = {0, 0};
    const size_t n = std::min<size_t>(1024, from.size() / 2);
    for (size_t i = from.size() / 2 - n; i < from.size() / 2; ++i)
        for (int c = 0; c < 2; ++c)
            peak[c] = std::max(peak[c], std::abs(from[i * 2 + c]));
    return {std::max(-90.0, 20.0 * std::log10(double(std::max(1e-9f, peak[0])))), std::max(-90.0, 20.0 * std::log10(double(std::max(1e-9f, peak[1]))))};
}

double AudioTap::correlation(bool input) const
{
    return correlationOf(input ? 1 : 0);
}

double AudioTap::correlationOf(int which) const
{
    QMutexLocker lock(&m_mutex);
    const std::vector<float> &from = kept(which);
    double lr = 0, ll = 0, rr = 0;
    for (size_t i = 0; i + 1 < from.size(); i += 2) {
        lr += double(from[i]) * from[i + 1];
        ll += double(from[i]) * from[i];
        rr += double(from[i + 1]) * from[i + 1];
    }
    const double norm = std::sqrt(ll * rr);
    return norm > 1e-12 ? std::clamp(lr / norm, -1.0, 1.0) : 0.0;
}

double AudioTap::monoLoss(bool input) const
{
    return monoLossOf(input ? 1 : 0);
}

double AudioTap::monoLossOf(int which) const
{
    QMutexLocker lock(&m_mutex);
    const std::vector<float> &from = kept(which);
    double stereo = 0, mono = 0;
    for (size_t i = 0; i + 1 < from.size(); i += 2) {
        const double l = from[i], r = from[i + 1];
        stereo += (l * l + r * r) / 2;
        mono += (l + r) * (l + r) / 4;
    }
    if (stereo < 1e-12)
        return 0;
    return std::min(60.0, -10 * std::log10(std::max(mono / stereo, 1e-6)));
}

QVariantList AudioTap::goniometer(bool input, int count) const
{
    return goniometerOf(input ? 1 : 0, count);
}

QVariantList AudioTap::goniometerOf(int which, int count) const
{
    QMutexLocker lock(&m_mutex);
    const std::vector<float> &from = kept(which);
    const size_t frames = from.size() / 2, n = std::min<size_t>(std::clamp(count, 0, 4096), frames);
    QVariantList out;
    out.reserve(int(n) * 2);
    for (size_t i = frames - n; i < frames; ++i) {
        const double l = from[i * 2], r = from[i * 2 + 1];
        out << (r - l) * M_SQRT1_2 << (l + r) * M_SQRT1_2;
    }
    return out;
}

QVariantList AudioTap::presets(const QString &type) const
{
    return audiopresets::forType(type);
}

QVariantList AudioTap::mixSpectrogramStep(int bands)
{
    const QVariantList levels = mixSpectrum(bands);
    constexpr int kColumns = 256;
    if (m_gram.height() != bands) {
        m_gram = QImage(kColumns, std::max(1, bands), QImage::Format_RGB32);
        m_gram.fill(Qt::black);
        m_gramNext = 0;
    }
    static const int stops[5][3] = {{0, 0, 0}, {20, 30, 140}, {200, 30, 60}, {250, 200, 40}, {255, 255, 255}};
    for (int b = 0; b < bands; ++b) {
        // -90..0 dB, the quietest quarter black.
        const double v = std::clamp((levels.value(b).toDouble() + 90) / 90, 0.0, 1.0);
        const double x = std::clamp((v - 0.25) / 0.75, 0.0, 0.9999) * 4;
        const int i = int(x);
        const double f = x - i;
        const QRgb rgb = qRgb(int(stops[i][0] + (stops[i + 1][0] - stops[i][0]) * f), int(stops[i][1] + (stops[i + 1][1] - stops[i][1]) * f),
                              int(stops[i][2] + (stops[i + 1][2] - stops[i][2]) * f));
        reinterpret_cast<QRgb *>(m_gram.scanLine(bands - 1 - b))[m_gramNext] = rgb; // low notes at the bottom
    }
    m_gramNext = (m_gramNext + 1) % kColumns;
    ++m_gramColumns;
    return levels;
}

QImage AudioTap::spectrogramImage() const
{
    if (m_gram.isNull())
        return {};
    // Oldest column on the left.
    QImage out(m_gram.size(), m_gram.format());
    QPainter painter(&out);
    const int w = m_gram.width();
    painter.drawImage(0, 0, m_gram, m_gramNext, 0, w - m_gramNext, m_gram.height());
    painter.drawImage(w - m_gramNext, 0, m_gram, 0, 0, m_gramNext, m_gram.height());
    return out;
}

namespace {
class TapImages : public QQuickImageProvider {
public:
    TapImages() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &, QSize *size, const QSize &) override
    {
        // The GUI thread owns the ring; images are asked for from it (Image
        // with asynchronous off), so this reads it directly.
        QImage image = AudioTap::instance()->spectrogramImage();
        if (image.isNull())
            image = QImage(1, 1, QImage::Format_RGB32), image.fill(Qt::black);
        if (size)
            *size = image.size();
        return image;
    }
};
}

QQuickImageProvider *AudioTap::imageProvider()
{
    return new TapImages;
}
