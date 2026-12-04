#include "sampleview.h"

#include "audiodecoder.h"
#include "timelinestate.h"

#include <QPainter>
#include <algorithm>
#include <cmath>

SampleViewItem::SampleViewItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    connect(this, &SampleViewItem::changed, this, [this] { update(); });
    connect(this, &SampleViewItem::editsChanged, this, [this] { update(); });
}

SampleViewItem::~SampleViewItem() = default;

void SampleViewItem::setPath(const QString &path)
{
    if (path == m_path)
        return;
    m_path = path;
    m_decoder.reset();
    m_bufferFrom = -1;
    m_edits.clear();
    emit changed();
    emit editsChanged();
}

void SampleViewItem::setRate(int rate)
{
    if (rate <= 0 || rate == m_rate)
        return;
    m_rate = rate;
    m_decoder.reset();
    m_bufferFrom = -1;
    emit changed();
}

void SampleViewItem::setChannels(int channels)
{
    if (channels == m_channels)
        return;
    m_channels = channels;
    m_decoder.reset();
    m_bufferFrom = -1;
    emit changed();
}

void SampleViewItem::setFirstSample(double sample)
{
    if (sample == m_first)
        return;
    m_first = sample;
    emit changed();
}

void SampleViewItem::setPixelsPerSample(double pps)
{
    pps = std::clamp(pps, 1.0 / 64, 64.0);
    if (pps == m_pps)
        return;
    m_pps = pps;
    emit changed();
}

void SampleViewItem::setSelectionFrom(double sample)
{
    if (sample == m_selFrom)
        return;
    m_selFrom = sample;
    emit changed();
}

void SampleViewItem::setSelectionTo(double sample)
{
    if (sample == m_selTo)
        return;
    m_selTo = sample;
    emit changed();
}

const float *SampleViewItem::samples(qint64 from, qint64 count)
{
    from = std::max<qint64>(0, from);
    if (m_bufferFrom >= 0 && from >= m_bufferFrom && from + count <= m_bufferFrom + m_bufferCount)
        return m_buffer.data() + size_t(from - m_bufferFrom) * 2;
    if (!m_decoder && !m_path.isEmpty()) {
        m_decoder = std::make_unique<AudioDecoder>(m_path, m_rate);
        // As the clip plays it (readClip's choice of channels).
        if (m_channels >= Clip::PairChannel)
            m_decoder->setPick(2 * (m_channels - Clip::PairChannel), 2 * (m_channels - Clip::PairChannel) + 1);
        else
            m_decoder->setPick(m_channels >= Clip::PickChannel ? m_channels - Clip::PickChannel : -1);
        m_decoder->setSurround(m_channels == Clip::Surround51);
    }
    // A margin either side, so a small scroll reads nothing.
    const qint64 margin = std::max<qint64>(1024, count / 2);
    m_bufferFrom = std::max<qint64>(0, from - margin);
    m_bufferCount = count + 2 * margin;
    m_buffer.assign(size_t(m_bufferCount) * 2, 0.0f);
    if (m_decoder && m_decoder->isOpen())
        for (qint64 at = 0; at < m_bufferCount; at += 8192) {
            const int n = int(std::min<qint64>(8192, m_bufferCount - at));
            m_decoder->read(m_bufferFrom + at, n, m_buffer.data() + size_t(at) * 2);
        }
    return m_buffer.data() + size_t(from - m_bufferFrom) * 2;
}

double SampleViewItem::valueAt(double y) const
{
    const double lane = height() / 2;
    const double local = y < lane ? y : y - lane;
    return std::clamp(1 - 2 * local / std::max(1.0, lane), -1.0, 1.0);
}

double SampleViewItem::value(qint64 sample, int channel)
{
    channel = std::clamp(channel, 0, 1);
    if (auto it = m_edits.find(sample); it != m_edits.end()) {
        const float v = channel == 0 ? it->second.first : it->second.second;
        if (!std::isnan(v))
            return v;
    }
    if (sample < 0)
        return 0;
    return samples(sample, 1)[channel];
}

double SampleViewItem::nearestZeroCrossing(double sample, int radius)
{
    const qint64 center = qint64(std::llround(sample));
    radius = std::clamp(radius, 1, 1 << 20);
    const qint64 from = std::max<qint64>(0, center - radius);
    const qint64 count = center + radius - from;
    const float *s = samples(from, count + 1);
    auto mid = [&](qint64 i) { return s[size_t(i) * 2] + s[size_t(i) * 2 + 1]; };
    // A crossing at i: the sound changes sign between i - 1 and i (or is
    // exactly zero at i); the nearer of the two samples is taken.
    qint64 best = -1;
    for (qint64 d = 0; d <= radius && best < 0; ++d)
        for (const qint64 i : {center - d, center + d}) {
            const qint64 k = i - from;
            if (k < 1 || k > count)
                continue;
            const float a = mid(k - 1), b = mid(k);
            if (b == 0 || (a < 0) != (b < 0)) {
                best = std::abs(a) < std::abs(b) ? i - 1 : i;
                break;
            }
        }
    return best < 0 ? sample : double(best);
}

void SampleViewItem::draw(qint64 from, double fromValue, qint64 to, double toValue, int channel)
{
    channel = std::clamp(channel, 0, 1);
    if (to < from) {
        std::swap(from, to);
        std::swap(fromValue, toValue);
    }
    from = std::max<qint64>(0, from);
    if (to - from > 1 << 16)
        return; // a stroke is a few thousand samples at the very most
    for (qint64 s = from; s <= to; ++s) {
        const double t = to > from ? double(s - from) / double(to - from) : 0;
        const float v = float(std::clamp(fromValue + (toValue - fromValue) * t, -1.0, 1.0));
        auto it = m_edits.find(s);
        if (it == m_edits.end())
            it = m_edits.emplace(s, std::make_pair(std::nanf(""), std::nanf(""))).first;
        (channel == 0 ? it->second.first : it->second.second) = v;
    }
    emit editsChanged();
}

QVariantList SampleViewItem::edits()
{
    QVariantList list;
    for (const auto &[sample, lr] : m_edits) {
        const float *original = samples(sample, 1);
        const double l = std::isnan(lr.first) ? original[0] : lr.first;
        const double r = std::isnan(lr.second) ? original[1] : lr.second;
        list.append(QVariant(QVariantList{double(sample), l, r}));
    }
    return list;
}

void SampleViewItem::clearEdits()
{
    if (m_edits.empty())
        return;
    m_edits.clear();
    emit editsChanged();
}

void SampleViewItem::paint(QPainter *painter)
{
    const double w = width(), h = height(), lane = h / 2;
    painter->fillRect(QRectF(0, 0, w, h), QColor(14, 14, 14));
    if (m_path.isEmpty() || w <= 0 || h <= 0)
        return;
    const qint64 first = qint64(std::floor(m_first)) - 1;
    const qint64 count = qint64(std::ceil(w / m_pps)) + 3;
    const float *s = samples(first, count);
    auto shown = [&](qint64 i, int c) {
        if (auto it = m_edits.find(first + i); it != m_edits.end()) {
            const float v = c == 0 ? it->second.first : it->second.second;
            if (!std::isnan(v))
                return v;
        }
        return first + i < 0 ? 0.0f : s[size_t(i) * 2 + size_t(c)];
    };
    // Selection.
    if (m_selFrom >= 0 && m_selTo > m_selFrom) {
        const double a = xOf(m_selFrom), b = xOf(m_selTo);
        painter->fillRect(QRectF(a, 0, b - a, h), QColor(255, 255, 255, 34));
    }
    // Antialiasing only where the line is few enough segments to afford it.
    painter->setRenderHint(QPainter::Antialiasing, m_pps >= 3);
    std::vector<QPointF> points(static_cast<size_t>(count));
    for (int c = 0; c < 2; ++c) {
        const double top = c * lane, middle = top + lane / 2, scale = lane / 2 - 2;
        painter->setPen(QColor(60, 60, 60));
        painter->drawLine(QPointF(0, middle), QPointF(w, middle));
        painter->setPen(QColor(38, 38, 38));
        painter->drawLine(QPointF(0, top + 2), QPointF(w, top + 2));
        painter->drawLine(QPointF(0, top + lane - 2), QPointF(w, top + lane - 2));
        painter->setPen(QPen(m_color, 1.2));
        auto y = [&](float v) { return middle - double(std::clamp(v, -1.0f, 1.0f)) * scale; };
        if (m_pps < 1) {
            // Each pixel column: the low and high of the samples in it.
            for (int x = 0; x < int(w); ++x) {
                const qint64 a = qint64(std::floor(sampleAt(x))) - first, b = qint64(std::floor(sampleAt(x + 1))) - first;
                float lo = 1, hi = -1;
                for (qint64 i = std::max<qint64>(0, a); i < std::min(count, std::max(b, a + 1)); ++i) {
                    lo = std::min(lo, shown(i, c));
                    hi = std::max(hi, shown(i, c));
                }
                if (hi >= lo)
                    painter->drawLine(QPointF(x + 0.5, y(hi)), QPointF(x + 0.5, y(lo) + 0.01));
            }
        } else {
            for (qint64 i = 0; i < count; ++i)
                points[size_t(i)] = QPointF(xOf(double(first + i)), y(shown(i, c)));
            painter->drawPolyline(points.data(), int(count));
            if (m_pps >= 6) {
                painter->setPen(QPen(m_color.darker(150), 1));
                for (qint64 i = 0; i < count; ++i) {
                    const double x = xOf(double(first + i)), v = y(shown(i, c));
                    painter->drawLine(QPointF(x, middle), QPointF(x, v));
                }
                painter->setPen(Qt::NoPen);
                painter->setBrush(m_color);
                const double r = std::min(3.0, m_pps / 4);
                for (qint64 i = 0; i < count; ++i)
                    painter->drawEllipse(QPointF(xOf(double(first + i)), y(shown(i, c))), r, r);
                painter->setBrush(Qt::NoBrush);
            }
        }
    }
    painter->setPen(QColor(70, 70, 70));
    painter->drawLine(QPointF(0, lane), QPointF(w, lane));
}
