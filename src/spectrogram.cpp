#include "spectrogram.h"

#include "audiodecoder.h"
#include "audiodsp.h"
#include "parallel.h"

#include <QImage>
#include <QPainter>
#include <QPointer>
#include <cmath>
#include <complex>

namespace {
constexpr int kHop = SpectrogramStore::kRate / SpectrogramStore::kFramesPerSecond;

struct Stop {
    double at;
    int r, g, b;
};

QRgb gradient(const Stop *stops, int count, double level)
{
    level = std::clamp(level, 0.0, 1.0);
    for (int i = 1; i < count; ++i) {
        if (level <= stops[i].at || i == count - 1) {
            const Stop &a = stops[i - 1], &b = stops[i];
            const double t = b.at > a.at ? std::clamp((level - a.at) / (b.at - a.at), 0.0, 1.0) : 1.0;
            return qRgb(int(std::lround(a.r + (b.r - a.r) * t)), int(std::lround(a.g + (b.g - a.g) * t)),
                        int(std::lround(a.b + (b.b - a.b) * t)));
        }
    }
    return qRgb(stops[count - 1].r, stops[count - 1].g, stops[count - 1].b);
}

double toScale(const QString &scale, double hz)
{
    hz = std::max(hz, 1.0);
    if (scale == "linear")
        return hz;
    if (scale == "mel")
        return 2595.0 * std::log10(1.0 + hz / 700.0);
    if (scale == "bark") // Traunmüller's
        return 26.81 * hz / (1960.0 + hz) - 0.53;
    if (scale == "erb")
        return 21.4 * std::log10(1.0 + 0.00437 * hz);
    return std::log(hz);
}

double fromScale(const QString &scale, double v)
{
    if (scale == "linear")
        return v;
    if (scale == "mel")
        return 700.0 * (std::pow(10.0, v / 2595.0) - 1.0);
    if (scale == "bark")
        return 1960.0 * (v + 0.53) / (26.28 - v);
    if (scale == "erb")
        return (std::pow(10.0, v / 21.4) - 1.0) / 0.00437;
    return std::exp(v);
}
} // namespace

SpectrogramStore *SpectrogramStore::instance()
{
    static SpectrogramStore *store = new SpectrogramStore;
    return store;
}

double SpectrogramStore::rowHz(double row)
{
    return kLowHz * std::pow(kHighHz / kLowHz, row / (kRows - 1));
}

double SpectrogramStore::rowOf(double hz)
{
    return std::log(std::max(hz, 1.0) / kLowHz) / std::log(kHighHz / kLowHz) * (kRows - 1);
}

SpectrogramStore::Data SpectrogramStore::computeFrom(const std::vector<float> &stereo, int fftSize)
{
    const int kFftSize = fftSize == 1024 || fftSize == 4096 ? fftSize : 2048;
    Data data;
    const qint64 samples = qint64(stereo.size() / 2);
    if (samples == 0)
        return data;
    dsp::Fft fft;
    fft.setup(kFftSize);
    std::vector<float> window(kFftSize);
    for (int i = 0; i < kFftSize; ++i)
        window[size_t(i)] = float(0.5 - 0.5 * std::cos(2 * M_PI * i / kFftSize));
    // Bin range each row takes the strongest of; rows narrower than a bin
    // interpolate between the two bins around their center.
    const double binHz = double(kRate) / kFftSize;
    std::vector<int> lo(kRows), hi(kRows);
    std::vector<double> center(kRows);
    for (int r = 0; r < kRows; ++r) {
        center[size_t(r)] = rowHz(r) / binHz;
        lo[size_t(r)] = int(std::ceil(rowHz(r - 0.5) / binHz));
        hi[size_t(r)] = std::min(kFftSize / 2, int(std::floor(rowHz(r + 0.5) / binHz)));
    }
    data.frames = int((samples + kHop - 1) / kHop);
    data.levels.resize(qsizetype(data.frames) * kRows);
    std::vector<std::complex<float>> buffer(kFftSize);
    std::vector<float> power(kFftSize / 2 + 1);
    // A full-scale sine reads 0 dB: a Hann window's sum is N/2, a sine's peak half that.
    const double norm = 4.0 / kFftSize;
    for (int f = 0; f < data.frames; ++f) {
        const qint64 start = qint64(f) * kHop - kFftSize / 2;
        for (int i = 0; i < kFftSize; ++i) {
            const qint64 s = start + i;
            const float mid = s >= 0 && s < samples ? 0.5f * (stereo[size_t(s * 2)] + stereo[size_t(s * 2 + 1)]) : 0.0f;
            buffer[size_t(i)] = {mid * window[size_t(i)], 0.0f};
        }
        fft.forward(buffer.data());
        for (int k = 0; k <= kFftSize / 2; ++k)
            power[size_t(k)] = std::norm(buffer[size_t(k)]);
        qint8 *out = data.levels.data() + qsizetype(f) * kRows;
        for (int r = 0; r < kRows; ++r) {
            double p = 0;
            if (hi[size_t(r)] >= lo[size_t(r)]) {
                for (int k = lo[size_t(r)]; k <= hi[size_t(r)]; ++k)
                    p = std::max(p, double(power[size_t(k)]));
            } else {
                const double c = std::min(center[size_t(r)], double(kFftSize / 2 - 1));
                const int k = int(c);
                const double t = c - k;
                p = power[size_t(k)] * (1 - t) + power[size_t(k + 1)] * t;
            }
            const double db = 10.0 * std::log10(p * norm * norm + 1e-14);
            out[r] = qint8(-std::clamp(std::lround(db), -120L, 0L));
        }
    }
    return data;
}

SpectrogramStore::Data SpectrogramStore::compute(const QString &path, int fftSize)
{
    AudioDecoder decoder(path, kRate);
    if (!decoder.isOpen())
        return {};
    std::vector<float> stereo;
    constexpr int kChunk = kRate; // a second at a time
    std::vector<float> chunk(size_t(kChunk) * 2);
    qint64 position = 0;
    // Cap at six hours so a broken length can't loop forever.
    for (int block = 0; block < 6 * 3600; ++block) {
        decoder.read(position, kChunk, chunk.data());
        stereo.insert(stereo.end(), chunk.begin(), chunk.end());
        position += kChunk;
        if (decoder.atEnd())
            break;
    }
    while (stereo.size() >= 2 && stereo[stereo.size() - 1] == 0 && stereo[stereo.size() - 2] == 0)
        stereo.resize(stereo.size() - 2);
    return computeFrom(stereo, fftSize);
}

SpectrogramStore::Data SpectrogramStore::spectrogram(const QString &path, int fftSize)
{
    const QString key = path + QLatin1Char('#') + QString::number(fftSize);
    QMutexLocker lock(&m_mutex);
    if (m_data.contains(key))
        return m_data.value(key);
    if (!m_running.contains(key)) {
        m_running.insert(key);
        if (!m_pool) {
            m_pool = new QThreadPool(this);
            m_pool->setMaxThreadCount(1);
            m_pool->setThreadPriority(QThread::LowPriority);
        }
        m_pool->start([this, path, key, fftSize] {
            becomeBackgroundThread();
            Data data = compute(path, fftSize);
            {
                QMutexLocker lock(&m_mutex);
                m_data.insert(key, data);
                m_running.remove(key);
            }
            QMetaObject::invokeMethod(this, [this, path] { emit ready(path); }, Qt::QueuedConnection);
        });
    }
    return {};
}

void SpectrogramStore::forget(const QString &path)
{
    QMutexLocker lock(&m_mutex);
    for (auto it = m_data.begin(); it != m_data.end();)
        it = it.key().section(QLatin1Char('#'), 0, -2) == path ? m_data.erase(it) : std::next(it);
}

SpectrogramItem::SpectrogramItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    connect(SpectrogramStore::instance(), &SpectrogramStore::ready, this, [this](const QString &path) {
        if (path == m_path)
            refresh();
    });
}

void SpectrogramItem::refresh()
{
    m_data = m_path.isEmpty() ? SpectrogramStore::Data() : SpectrogramStore::instance()->spectrogram(m_path, m_fftSize);
    emit changed();
    update();
}

void SpectrogramItem::setPath(const QString &path)
{
    if (path == m_path)
        return;
    m_path = path;
    refresh();
}

#define SPECTRO_SETTER(name, member, type)                                                                             \
    void SpectrogramItem::name(type value)                                                                             \
    {                                                                                                                  \
        if (member == value)                                                                                           \
            return;                                                                                                    \
        member = value;                                                                                                \
        emit changed();                                                                                                \
        update();                                                                                                      \
    }
SPECTRO_SETTER(setStartUs, m_startUs, double)
SPECTRO_SETTER(setEndUs, m_endUs, double)
SPECTRO_SETTER(setScale, m_scale, const QString &)
SPECTRO_SETTER(setScheme, m_scheme, const QString &)
SPECTRO_SETTER(setMinHz, m_minHz, double)
SPECTRO_SETTER(setMaxHz, m_maxHz, double)
SPECTRO_SETTER(setGainDb, m_gainDb, double)
SPECTRO_SETTER(setRangeDb, m_rangeDb, double)

void SpectrogramItem::setFftSize(int size)
{
    if (size == m_fftSize)
        return;
    m_fftSize = size;
    refresh();
}
#undef SPECTRO_SETTER

double SpectrogramItem::position(const QString &scale, double hz, double minHz, double maxHz)
{
    const double a = toScale(scale, minHz), b = toScale(scale, maxHz);
    return b > a ? (toScale(scale, hz) - a) / (b - a) : 0.0;
}

double SpectrogramItem::frequency(const QString &scale, double position, double minHz, double maxHz)
{
    const double a = toScale(scale, minHz), b = toScale(scale, maxHz);
    return fromScale(scale, a + (b - a) * position);
}

QRgb SpectrogramItem::colorFor(const QString &scheme, double level)
{
    static const Stop color[] = {{0.0, 0, 0, 0},       {0.2, 20, 20, 110},  {0.4, 120, 30, 160},
                                 {0.6, 220, 50, 70},   {0.8, 250, 160, 30}, {1.0, 255, 255, 220}};
    static const Stop inferno[] = {{0.0, 0, 0, 4},       {0.25, 87, 16, 110},  {0.5, 188, 55, 84},
                                   {0.75, 249, 142, 9}, {1.0, 252, 255, 164}};
    static const Stop gray[] = {{0.0, 0, 0, 0}, {1.0, 255, 255, 255}};
    static const Stop inverse[] = {{0.0, 255, 255, 255}, {1.0, 0, 0, 0}};
    if (scheme == "inferno")
        return gradient(inferno, 5, level);
    if (scheme == "gray")
        return gradient(gray, 2, level);
    if (scheme == "inverse")
        return gradient(inverse, 2, level);
    return gradient(color, 6, level);
}

QImage SpectrogramItem::render(QSize size) const
{
    QImage image(size, QImage::Format_RGB32);
    image.fill(colorFor(m_scheme, 0));
    if (m_data.isEmpty() || size.isEmpty() || m_endUs <= m_startUs)
        return image;
    const int w = size.width(), h = size.height();
    // Store rows under each pixel row, top to bottom: the fractional row at
    // its center, and the whole rows it spans (a tall pixel shows the
    // loudest of them, so a tone never falls between pixels).
    std::vector<double> rows(static_cast<size_t>(h));
    std::vector<int> spanLo(static_cast<size_t>(h)), spanHi(static_cast<size_t>(h));
    const double minHz = std::clamp(m_minHz, 1.0, SpectrogramStore::kHighHz - 1);
    const double maxHz = std::clamp(m_maxHz, minHz + 1, double(SpectrogramStore::kRate) / 2);
    const double lastRow = SpectrogramStore::kRows - 1;
    auto rowAt = [&](double y) {
        return std::clamp(SpectrogramStore::rowOf(frequency(m_scale, 1.0 - y / h, minHz, maxHz)), 0.0, lastRow);
    };
    for (int y = 0; y < h; ++y) {
        rows[size_t(y)] = rowAt(y + 0.5);
        spanLo[size_t(y)] = int(std::ceil(rowAt(y + 1)));
        spanHi[size_t(y)] = int(std::floor(rowAt(y)));
    }
    const double range = std::max(1.0, m_rangeDb);
    const double framesPerUs = SpectrogramStore::kFramesPerSecond / 1e6;
    std::vector<double> column(static_cast<size_t>(SpectrogramStore::kRows));
    for (int x = 0; x < w; ++x) {
        const double us0 = m_startUs + (m_endUs - m_startUs) * x / w;
        const double us1 = m_startUs + (m_endUs - m_startUs) * (x + 1) / w;
        int f0 = int(std::floor(us0 * framesPerUs));
        int f1 = std::max(f0, int(std::ceil(us1 * framesPerUs)) - 1);
        if (f0 >= m_data.frames || f1 < 0)
            continue;
        f0 = std::max(f0, 0);
        f1 = std::min(f1, m_data.frames - 1);
        // Zoomed out, a column shows the loudest of its frames.
        for (int r = 0; r < SpectrogramStore::kRows; ++r) {
            double db = -120;
            for (int f = f0; f <= f1; ++f)
                db = std::max(db, m_data.at(f, r));
            column[size_t(r)] = db;
        }
        for (int y = 0; y < h; ++y) {
            double db;
            if (spanHi[size_t(y)] > spanLo[size_t(y)]) {
                db = -120;
                for (int r = spanLo[size_t(y)]; r <= spanHi[size_t(y)]; ++r)
                    db = std::max(db, column[size_t(r)]);
            } else {
                const double row = rows[size_t(y)];
                const int r = std::min(int(row), SpectrogramStore::kRows - 2);
                const double t = row - r;
                db = column[size_t(r)] * (1 - t) + column[size_t(r + 1)] * t;
            }
            const double level = (db + m_gainDb + range) / range;
            image.setPixel(x, y, colorFor(m_scheme, level));
        }
    }
    return image;
}

void SpectrogramItem::paint(QPainter *painter)
{
    const QSize size(int(std::ceil(width())), int(std::ceil(height())));
    if (size.isEmpty())
        return;
    painter->drawImage(QPoint(0, 0), render(size));
}
