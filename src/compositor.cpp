#include "compositor.h"
#include "ofxhost.h"
#include "imageedit.h"
#include "shapelayer.h"
#include "captionanim.h"
#include "audiorack.h"
#include "apppaths.h"

#include "maskshape.h"
#include "colorlut.h"
#include <atomic>
#include <QHash>

#include "audiopreview.h"
#include "audiotap.h"
#include "fx_auto.h"
#include "fx_reframe.h"
#include "screenfx.h"
#include "behaviors.h"
#include "motionblur.h"
#include "parenting.h"
#include "expressions.h"
#include "previewcache.h"

#include "audiodecoder.h"
#include "audiofx.h"
#include "mediainfo.h"
#include "mediajobs.h"
#include "videodecoder.h"
#include "parallel.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QDateTime>
#include <QImageReader>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QtMath>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>

namespace {

QString &cacheDirectory()
{
    static QString directory = apppaths::writable(QStandardPaths::GenericCacheLocation) + "/a1edit";
    return directory;
}

qint64 decoderKey(int sequenceId, int clipId) { return (qint64(sequenceId) << 32) | quint32(clipId); }

}

// ---- Transitions ------------------------------------------------------------------

ClipSpan clipSpan(const TimelineState &state, const Clip &clip)
{
    ClipSpan span{clip.start, clip.end()};
    const qint64 in = qMin(clip.transIn, clip.duration);
    const qint64 out = qMin(clip.transOut, clip.duration);
    if (in > 0 && state.adjacentBefore(clip))
        span.from = qMax<qint64>(0, clip.start - transitionLead(clip, true));
    if (out > 0 && state.adjacentAfter(clip))
        span.to = clip.end() + (out - transitionLead(clip, false));
    return span;
}

EdgeState edgeState(const TimelineState &state, const Clip &clip, double frame, bool audio)
{
    EdgeState s;
    const qint64 inLength = qMin(clip.transIn, clip.duration);
    const qint64 outLength = qMin(clip.transOut, clip.duration);
    auto dip = [&](const QString &type) { return type == "dipBlack" || type == "dipWhite"; };

    // The incoming side: the clip appears.
    if (inLength > 0) {
        const bool neighbor = state.adjacentBefore(clip);
        const double from = neighbor ? double(clip.start - transitionLead(clip, true)) : double(clip.start);
        if (frame >= from && frame < from + inLength) {
            const QString &type = clip.transInType;
            double t = qBound(0.0, (frame - from + 0.5) / inLength, 1.0);
            if (!audio)
                t = transitions::shapedProgress(clip.transInSettings, t);
            if (audio) {
                s.opacity *= transitions::audioFadeGain(type, t, true);
            } else if (transitions::twoSided(type)) {
                // Drawn from both pictures by transitions::pairLayers().
            } else if (dip(type)) {
                s.dipColor = type == "dipWhite" ? Qt::white : Qt::black;
                if (neighbor) {
                    if (t < 0.5)
                        s.opacity = 0;
                    else
                        s.dip = qMax(s.dip, 2 * (1 - t));
                } else {
                    s.dip = qMax(s.dip, 1 - t);
                }
            } else if (type == "crossZoom") {
                // Zooms out from close-up while the cut happens mid-way.
                s.zoom = 1 + 3 * (1 - t);
                s.opacity *= qBound(0.0, (t - 0.4) / 0.2, 1.0);
            } else if (type == "morphCut" && neighbor) {
                // Morph Cut: once its background render is ready, the
                // build shows motion-compensated in-betweens of the frames
                // either side of the cut, face-aligned and with the face
                // carried from one place to the other (MediaJobs). Until then
                // both sides hold their frame at the cut (the last outgoing
                // one, the first incoming one) and cross-fade with an ease
                // while both push in slightly and back out.
                s.hold = double(clip.start);
                s.opacity *= t * t * (3 - 2 * t);
                s.zoom = 1 + 0.04 * std::sin(t * M_PI);
                // Once its render is in the cache, the build shows that
                // instead (see morphCutJob()).
                s.morph = t;
            } else {
                s.opacity *= t;
            }
        }
    }
    // The outgoing side: the clip leaves.
    if (outLength > 0) {
        const bool neighbor = state.adjacentAfter(clip);
        const double from = neighbor ? double(clip.end() - transitionLead(clip, false)) : double(clip.end() - outLength);
        if (frame >= from && frame < from + outLength) {
            const QString &type = clip.transOutType;
            double t = qBound(0.0, (frame - from + 0.5) / outLength, 1.0);
            if (!audio)
                t = transitions::shapedProgress(clip.transOutSettings, t);
            if (audio) {
                s.opacity *= transitions::audioFadeGain(type, t, false);
            } else if (dip(type)) {
                s.dipColor = type == "dipWhite" ? Qt::white : Qt::black;
                if (neighbor) {
                    if (t < 0.5)
                        s.dip = qMax(s.dip, 2 * t);
                    else
                        s.opacity = 0;
                } else {
                    s.dip = qMax(s.dip, t);
                }
            } else if (transitions::twoSided(type)) {
                // Drawn from both pictures by transitions::pairLayers().
            } else if (!neighbor) {
                s.opacity *= 1 - t; // a free edge fades out
            } else if (type == "crossZoom") {
                s.zoom = 1 + 3 * t;
            } else if (type == "morphCut") {
                s.hold = double(clip.end() - 1);
                s.zoom = 1 + 0.04 * std::sin(t * M_PI);
            }
            // Other types: the incoming clip draws over this one, which stays.
        }
    }
    return s;
}

bool morphCutJob(const TimelineState &state, const Clip &clip, MediaJob *job)
{
    const Clip *before = state.adjacentBefore(clip);
    if (!before || clip.transInType != "morphCut" || clip.kind != "media" || before->kind != "media" || clip.sourceUs < 0
        || before->sourceUs < 0 || clip.path.isEmpty() || before->path.isEmpty())
        return false;
    const double frameSeconds = double(state.fpsDen) / qMax(1, state.fpsNum);
    auto seconds = [&](const Clip &c, double frame) {
        const double source = qBound(0.0, c.sourceAt(frame), double(state.sourceFrames(c) - 1));
        return source * frameSeconds * MediaInfo::interpretation(c.path);
    };
    *job = MediaJob::morphCut(before->path, seconds(*before, double(before->end() - 1)), clip.path,
                              seconds(clip, double(clip.start)), int(qMax<qint64>(1, qMin(clip.transIn, clip.duration))),
                              state.width, state.height);
    return true;
}

double clipStrength(const TimelineState &state, const Clip &clip, double frame, bool audio)
{
    return edgeState(state, clip, frame, audio).opacity;
}

// ---- Compositor -------------------------------------------------------------------

Compositor::Compositor(RenderOptions options)
    : m_options(options)
{
}

Compositor::~Compositor() = default;

namespace {
QMutex &offlineMutex() { static QMutex mutex; return mutex; }
QSet<QString> &offlineSet() { static QSet<QString> set; return set; }
}

void Compositor::setForcedOffline(const QSet<QString> &paths)
{
    QMutexLocker lock(&offlineMutex());
    offlineSet() = paths;
}

bool Compositor::forcedOffline(const QString &path)
{
    QMutexLocker lock(&offlineMutex());
    return offlineSet().contains(path);
}

QString Compositor::cacheDirectoryPath()
{
    return cacheDirectory();
}

void Compositor::setCacheDirectory(const QString &directory)
{
    if (!directory.isEmpty())
        cacheDirectory() = directory;
}

QString Compositor::proxyPathFor(const QString &path)
{
    const QFileInfo info(path);
    const QByteArray key = (path + QString::number(info.size()) + QString::number(info.lastModified().toMSecsSinceEpoch())).toUtf8();
    return cacheDirectory() + "/proxies/" + QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex().left(20) + ".mp4";
}

namespace {
std::atomic<quint64> g_fileEpoch{1};
QMutex g_changedMutex;
QHash<QString, quint64> g_changedAt;
quint64 g_allChangedAt = 0; // every file, e.g. a color pipeline change
}

void Compositor::flushFrames()
{
    QMutexLocker lock(&g_changedMutex);
    g_allChangedAt = ++g_fileEpoch;
}

void Compositor::fileChanged(const QString &path)
{
    QMutexLocker lock(&g_changedMutex);
    g_changedAt.insert(path, ++g_fileEpoch);
}

bool Compositor::stale(const QString &path, quint64 *epoch)
{
    // The common case costs one atomic read: nothing changed since.
    const quint64 now = g_fileEpoch.load(std::memory_order_relaxed);
    if (*epoch == now)
        return false;
    QMutexLocker lock(&g_changedMutex);
    const bool changed = g_allChangedAt > *epoch || g_changedAt.value(path, 0) > *epoch;
    *epoch = now;
    return changed;
}

VideoDecoder *Compositor::video(qint64 key, const QString &path)
{
    auto it = m_video.find(key);
    if (it == m_video.end() || it->second.path != path || stale(path, &it->second.epoch)) {
        VideoEntry entry{std::make_unique<VideoDecoder>(path, m_options.hardwareDecode), path, 0, g_fileEpoch.load()};
        it = m_video.insert_or_assign(key, std::move(entry)).first;
    }
    it->second.used = m_tick;
    return it->second.decoder.get();
}

AudioDecoder *Compositor::audio(qint64 key, const QString &path, int channels, bool raw)
{
    auto it = m_audio.find(key);
    if (it == m_audio.end() || it->second.path != path || stale(path, &it->second.epoch)
        || it->second.decoder->raw() != raw || (raw && it->second.decoder->outputChannels() != channels)) {
        AudioEntry entry{std::make_unique<AudioDecoder>(path, m_rate, channels, raw), path, 0, g_fileEpoch.load()};
        it = m_audio.insert_or_assign(key, std::move(entry)).first;
    }
    it->second.used = m_tick;
    return it->second.decoder.get();
}

void Compositor::trim(quint64 keepAfter)
{
    auto prune = [keepAfter](auto &map, size_t limit) {
        while (map.size() > limit) {
            auto oldest = map.end();
            for (auto it = map.begin(); it != map.end(); ++it)
                if (it->second.used < keepAfter && (oldest == map.end() || it->second.used < oldest->second.used))
                    oldest = it;
            if (oldest == map.end())
                break;
            map.erase(oldest);
        }
    };
    prune(m_video, size_t(qMax(2, m_options.maxDecoders)));
    prune(m_audio, size_t(qMax(4, m_options.maxDecoders * 2)));
    while (m_titles.size() > 64)
        m_titles.erase(m_titles.begin());
    // Echo frames of clips that weren't drawn lately.
    for (auto it = m_echoFrames.begin(); it != m_echoFrames.end();)
        it = it->second.used < keepAfter ? m_echoFrames.erase(it) : std::next(it);
}

QImage Compositor::captionImage(const QString &text, QSize size)
{
    return captionImage(text, size, CaptionStyle());
}

QImage Compositor::captionImage(const QString &text, QSize size, const CaptionStyle &style)
{
    QImage image(size.expandedTo(QSize(16, 9)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    // Captions without a style of their own use Graphics > Closed
    // Captions' default font.
    QString family = style.font;
    if (style.id == 0 && !effects::graphicsOptions().captionFont.isEmpty())
        family = effects::graphicsOptions().captionFont;
    QFont font(QFontDatabase::hasFamily(family) ? family : QStringLiteral("Noto Sans"));
    font.setPixelSize(std::max(6, int(image.height() * style.size / 100.0)));
    font.setWeight(style.bold ? QFont::Bold : QFont::Medium);
    font.setItalic(style.italic);
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    const double margin = image.height() * style.margin / 100.0;
    const bool top = style.position == "Top";
    const int halign = style.align == "Left" ? Qt::AlignLeft : style.align == "Right" ? Qt::AlignRight : Qt::AlignHCenter;
    const int flags = halign | (top ? Qt::AlignTop : Qt::AlignBottom) | Qt::TextWordWrap;
    const QRectF textArea(image.width() * 0.1, top ? margin : 0, image.width() * 0.8, image.height() - margin);
    QRectF box = metrics.boundingRect(textArea, flags, text);
    const double pad = font.pixelSize() * 0.3;
    if (style.backgroundOpacity > 0) {
        QColor bg(style.background);
        bg.setAlphaF(std::clamp(style.backgroundOpacity / 100.0, 0.0, 1.0));
        painter.fillRect(box.adjusted(-pad, -pad * 0.5, pad, pad * 0.5), bg);
    }
    if (style.outline > 0) {
        // Outlined text: the lines as paths, stroked under the fill.
        QPainterPath path;
        const QStringList lines = text.split('\n');
        const double lineHeight = metrics.lineSpacing();
        double y = box.top() + metrics.ascent();
        for (const QString &line : lines) {
            const double w = metrics.horizontalAdvance(line);
            const double x = halign == Qt::AlignLeft ? box.left() : halign == Qt::AlignRight ? box.right() - w : box.center().x() - w / 2;
            path.addText(x, y, font, line);
            y += lineHeight;
        }
        QPen pen(QColor(style.outlineColor), font.pixelSize() * style.outline / 100.0 * 2);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.strokePath(path, pen);
        painter.fillPath(path, QColor(style.color));
        return image;
    }
    painter.setPen(QColor(style.color));
    painter.drawText(textArea, flags, text);
    return image;
}

// A synthetic clip's picture size in sequence pixels: its New Item width
// and height (the sequence's when unset), widened by its pixel aspect
// over the sequence's.
static QSizeF itemSize(const Clip &clip, const TimelineState &state)
{
    const double w = clip.item.value("width", state.width).toDouble(), h = clip.item.value("height", state.height).toDouble();
    const double par = clip.item.value("pixelAspect", state.settings.pixelAspect).toDouble();
    if (w < 1 || h < 1)
        return QSizeF(state.width, state.height);
    return QSizeF(w * par / std::max(0.1, state.settings.pixelAspect), h);
}

Compositor::LeaderStyle Compositor::LeaderStyle::from(const QVariantMap &item)
{
    LeaderStyle style;
    auto color = [&](const char *key, QColor &out) {
        const QColor c(item.value(key).toString());
        if (c.isValid())
            out = c;
    };
    color("wipeColor", style.wipe);
    color("backgroundColor", style.background);
    color("lineColor", style.line);
    color("targetColor", style.target);
    color("numeralColor", style.numeral);
    return style;
}

QImage Compositor::leaderImage(QSize size, double seconds, double fps, double total, const LeaderStyle &style)
{
    QImage image(size.expandedTo(QSize(64, 36)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::black);
    const double pop = std::max(0.0, total - 2);
    const int count = 2 + int(std::ceil(pop - seconds - 1e-9));
    // After the "2" frame: black until the program starts.
    if (count < 2 || (count == 2 && seconds - pop >= 1.0 / std::max(1.0, fps)))
        return image;
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF bounds(QPointF(0, 0), QSizeF(image.size()));
    const QPointF center = bounds.center();
    const double radius = std::min(bounds.width(), bounds.height()) * 0.42;
    painter.fillRect(bounds, style.background);
    const bool counting = count <= 8;
    if (counting) {
        // The sweep: the wipe color turning clockwise from twelve o'clock.
        const double turn = 1 - (pop - seconds - std::floor(pop - seconds));
        const QRectF circle(center.x() - radius * 2, center.y() - radius * 2, radius * 4, radius * 4);
        painter.setPen(Qt::NoPen);
        painter.setBrush(style.wipe);
        painter.drawPie(circle, 90 * 16, -int((turn >= 1 ? 0 : turn) * 360 * 16));
    }
    const double line = std::max(1.0, bounds.height() / 300);
    painter.setPen(QPen(style.line, line));
    painter.setBrush(Qt::NoBrush);
    painter.drawLine(QPointF(center.x(), 0), QPointF(center.x(), bounds.height()));
    painter.drawLine(QPointF(0, center.y()), QPointF(bounds.width(), center.y()));
    painter.setPen(QPen(style.target, line));
    painter.drawEllipse(center, radius, radius);
    painter.drawEllipse(center, radius * 0.86, radius * 0.86);
    if (!counting)
        return image;
    QFont font("Noto Sans");
    font.setPixelSize(std::max(8, int(radius * 1.2)));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(style.numeral);
    painter.drawText(bounds, Qt::AlignCenter, QString::number(count));
    return image;
}

QImage Compositor::barsImage(QSize size)
{
    // SMPTE-style bars: seven 75% bars over the PLUGE strip.
    QImage image(size.expandedTo(QSize(64, 36)), QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&image);
    const QColor top[] = {QColor(191, 191, 191), QColor(191, 191, 0), QColor(0, 191, 191), QColor(0, 191, 0),
                          QColor(191, 0, 191), QColor(191, 0, 0), QColor(0, 0, 191)};
    const double w = image.width() / 7.0, h = image.height();
    for (int i = 0; i < 7; ++i)
        painter.fillRect(QRectF(i * w, 0, w + 1, h * 0.67), top[i]);
    const QColor middle[] = {QColor(0, 0, 191), QColor(19, 19, 19), QColor(191, 0, 191), QColor(19, 19, 19),
                             QColor(0, 191, 191), QColor(19, 19, 19), QColor(191, 191, 191)};
    for (int i = 0; i < 7; ++i)
        painter.fillRect(QRectF(i * w, h * 0.67, w + 1, h * 0.08), middle[i]);
    const QColor bottom[] = {QColor(0, 33, 76), QColor(255, 255, 255), QColor(50, 0, 106), QColor(19, 19, 19),
                             QColor(9, 9, 9), QColor(19, 19, 19), QColor(29, 29, 29), QColor(19, 19, 19)};
    const double bw[] = {1.25, 1.25, 1.25, 1.5, 0.33, 0.33, 0.34, 1.0};
    double x = 0;
    for (int i = 0; i < 8; ++i) {
        painter.fillRect(QRectF(x * w, h * 0.75, bw[i] * w + 1, h * 0.25), bottom[i]);
        x += bw[i];
    }
    return image;
}

QImage Compositor::hdBarsImage(QSize size)
{
    // ARIB STD-B28 / SMPTE RP 219: 40% gray sides around seven 75% bars,
    // then a 100% cyan / 75% white / blue row, a yellow / ramp / red row,
    // and the bottom row with 100% white and the PLUGE steps.
    QImage image(size.expandedTo(QSize(64, 36)), QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&image);
    const double W = image.width(), H = image.height();
    const double d = W / 8, c = W * 3 / 28; // side width, bar width
    const QColor gray40(104, 104, 104), gray15(41, 41, 41), black(16, 16, 16);
    // Row 1, 7/12 of the height.
    const double h1 = H * 7 / 12, h2 = H / 12, h3 = H / 12;
    painter.fillRect(QRectF(0, 0, d + 1, h1), gray40);
    const QColor bars[] = {QColor(180, 180, 180), QColor(180, 180, 16), QColor(16, 180, 180), QColor(16, 180, 16),
                           QColor(180, 16, 180), QColor(180, 16, 16), QColor(16, 16, 180)};
    for (int i = 0; i < 7; ++i)
        painter.fillRect(QRectF(d + i * c, 0, c + 1, h1), bars[i]);
    painter.fillRect(QRectF(W - d, 0, d + 1, h1), gray40);
    // Row 2: 100% cyan, 75% white, 100% blue.
    painter.fillRect(QRectF(0, h1, d + 1, h2), QColor(16, 235, 235));
    painter.fillRect(QRectF(d, h1, 7 * c + 1, h2), QColor(180, 180, 180));
    painter.fillRect(QRectF(W - d, h1, d + 1, h2), QColor(16, 16, 235));
    // Row 3: 100% yellow, a black-to-white ramp, 100% red.
    painter.fillRect(QRectF(0, h1 + h2, d + 1, h3), QColor(235, 235, 16));
    QLinearGradient ramp(d, 0, d + 7 * c, 0);
    ramp.setColorAt(0, black);
    ramp.setColorAt(1, QColor(235, 235, 235));
    painter.fillRect(QRectF(d, h1 + h2, 7 * c + 1, h3), ramp);
    painter.fillRect(QRectF(W - d, h1 + h2, d + 1, h3), QColor(235, 16, 16));
    // Row 4: 15% gray, black, 100% white, black, PLUGE (-2%, 0, +2%, 0, +4%), black, 15% gray.
    const double y4 = h1 + h2 + h3, h4 = H - y4;
    struct Step { double width; QColor color; };
    const Step steps[] = {{d, gray15}, {c * 1.5, black}, {c * 2, QColor(235, 235, 235)}, {c * 5 / 6, black},
                          {c / 3, QColor(12, 12, 12)}, {c / 3, black}, {c / 3, QColor(20, 20, 20)}, {c / 3, black},
                          {c / 3, QColor(25, 25, 25)}, {c, black}, {d, gray15}};
    double x = 0;
    for (const Step &step : steps) {
        painter.fillRect(QRectF(x, y4, step.width + 1, h4), step.color);
        x += step.width;
    }
    return image;
}

QImage Compositor::offlineImage(const QString &name, QSize size)
{
    QImage image(size.expandedTo(QSize(64, 36)), QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor("#7a1f1f"));
    QPainter painter(&image);
    painter.setPen(Qt::white);
    QFont font = painter.font();
    font.setPixelSize(qMax(10, image.height() / 14));
    painter.setFont(font);
    painter.drawText(image.rect(), Qt::AlignCenter, QObject::tr("Media offline") + "\n" + QFileInfo(name).fileName());
    return image;
}

namespace {

// Three box blurs approximate a Gaussian; runs on premultiplied ARGB.
void boxBlur(QImage &image, int radius)
{
    if (radius < 1 || image.isNull())
        return;
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int w = image.width(), h = image.height();
    // One detach, then raw rows: scanLine() on a shared image checks each call.
    uchar *bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    auto pass = [&](bool horizontal) {
        const int count = horizontal ? h : w, length = horizontal ? w : h;
        parallelFor(count, qint64(w) * h, [&](int first, int last) {
            std::vector<quint32> line(static_cast<size_t>(length));
            for (int i = first; i < last; ++i) {
                auto at = [&](int j) -> quint32 & {
                    return horizontal ? reinterpret_cast<quint32 *>(bits + i * stride)[j]
                                      : reinterpret_cast<quint32 *>(bits + j * stride)[i];
                };
                for (int j = 0; j < length; ++j)
                    line[size_t(j)] = at(j);
                int sum[4] = {0, 0, 0, 0};
                const int window = radius * 2 + 1;
                for (int j = -radius; j <= radius; ++j) {
                    const quint32 p = line[size_t(qBound(0, j, length - 1))];
                    for (int c = 0; c < 4; ++c)
                        sum[c] += (p >> (c * 8)) & 0xff;
                }
                for (int j = 0; j < length; ++j) {
                    quint32 out = 0;
                    for (int c = 0; c < 4; ++c)
                        out |= quint32(sum[c] / window) << (c * 8);
                    at(j) = out;
                    const quint32 add = line[size_t(qBound(0, j + radius + 1, length - 1))],
                                  drop = line[size_t(qBound(0, j - radius, length - 1))];
                    for (int c = 0; c < 4; ++c)
                        sum[c] += int((add >> (c * 8)) & 0xff) - int((drop >> (c * 8)) & 0xff);
                }
            }
        });
    };
    for (int k = 0; k < 3; ++k) {
        pass(true);
        pass(false);
    }
}

// A separable Gaussian with the given sigma in pixels, on premultiplied
// ARGB, matching the GPU's blur pass (sigma = radius / 3). Wide blurs fall
// back to three box blurs, which are close enough and much cheaper.
void gaussianBlur(QImage &image, double sigma)
{
    if (sigma < 0.2 || image.isNull())
        return;
    if (sigma > 6) {
        // Three box passes of radius r have a variance of r(r + 1).
        boxBlur(image, qMax(1, int(std::lround((-1 + std::sqrt(1 + 4 * sigma * sigma)) / 2))));
        return;
    }
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int reach = qMax(1, int(std::ceil(sigma * 3)));
    std::vector<float> kernel(size_t(reach * 2 + 1));
    float total = 0;
    for (int i = -reach; i <= reach; ++i)
        total += kernel[size_t(i + reach)] = float(std::exp(-0.5 * i * i / (sigma * sigma)));
    for (float &k : kernel)
        k /= total;
    const int w = image.width(), h = image.height();
    uchar *bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    auto pass = [&](bool horizontal) {
        const int count = horizontal ? h : w, length = horizontal ? w : h;
        parallelFor(count, qint64(w) * h * reach, [&](int first, int last) {
            std::vector<quint32> line(static_cast<size_t>(length));
            for (int i = first; i < last; ++i) {
                auto at = [&](int j) -> quint32 & {
                    return horizontal ? reinterpret_cast<quint32 *>(bits + i * stride)[j]
                                      : reinterpret_cast<quint32 *>(bits + j * stride)[i];
                };
                for (int j = 0; j < length; ++j)
                    line[size_t(j)] = at(j);
                for (int j = 0; j < length; ++j) {
                    float sum[4] = {0, 0, 0, 0};
                    for (int k = -reach; k <= reach; ++k) {
                        // Edges repeat, as the GPU's clamped sampler does.
                        const quint32 p = line[size_t(qBound(0, j + k, length - 1))];
                        const float weight = kernel[size_t(k + reach)];
                        for (int c = 0; c < 4; ++c)
                            sum[c] += weight * float((p >> (c * 8)) & 0xff);
                    }
                    quint32 out = 0;
                    for (int c = 0; c < 4; ++c)
                        out |= quint32(qBound(0, int(sum[c] + 0.5f), 255)) << (c * 8);
                    at(j) = out;
                }
            }
        });
    };
    pass(true);
    pass(false);
}

// A text layer's font as Preferences > Graphics has it: missing families
// replaced, the emoji font behind it, ligatures on or off.
QFont graphicsFont(const QString &family)
{
    const effects::GraphicsOptions &o = effects::graphicsOptions();
    const QString wanted = family.isEmpty() ? o.defaultFont : family;
    QFont font(QFontDatabase::hasFamily(wanted) || o.missingFont.isEmpty() ? wanted : o.missingFont);
    if (!o.emojiFont.isEmpty())
        font.setFamilies({font.family(), o.emojiFont});
    if (!o.ligatures) {
        font.setFeature(QFont::Tag("liga"), 0);
        font.setFeature(QFont::Tag("clig"), 0);
    }
    return font;
}

QPen graphicsPen(const QColor &color, double width, bool text)
{
    const effects::GraphicsOptions &o = effects::graphicsOptions();
    QPen pen(color, width);
    const int join = text ? o.textJoin : o.shapeJoin, cap = text ? o.textCap : o.shapeCap;
    pen.setJoinStyle(join == 0 ? Qt::MiterJoin : join == 2 ? Qt::BevelJoin : Qt::RoundJoin);
    pen.setMiterLimit(o.miterLimit);
    pen.setCapStyle(cap == 0 ? Qt::FlatCap : cap == 2 ? Qt::SquareCap : Qt::RoundCap);
    return pen;
}

// A clip layer can be a video file: it plays with the graphic, from the
// graphic's first frame. Each render thread keeps its own decoders so the
// preview and an export don't seek each other's.
bool isVideoLayerFile(const QString &path)
{
    static const QStringList kinds{"mp4", "mov", "mkv", "webm", "avi", "m4v", "mxf", "mts", "m2ts",
                                   "mpg", "mpeg", "wmv", "flv", "ogv", "3gp"};
    return kinds.contains(QFileInfo(path).suffix().toLower());
}

static VideoDecoder *layerDecoder(const QString &path)
{
    thread_local QHash<QString, std::shared_ptr<VideoDecoder>> decoders;
    auto it = decoders.find(path);
    if (it == decoders.end()) {
        if (decoders.size() >= 4)
            decoders.clear();
        it = decoders.insert(path, std::make_shared<VideoDecoder>(path, false));
    }
    return it.value()->isOpen() ? it.value().get() : nullptr;
}

QImage layerVideoFrame(const QString &path, double seconds)
{
    VideoDecoder *decoder = path.isEmpty() ? nullptr : layerDecoder(path);
    if (!decoder)
        return {};
    return decoder->frameAt(qint64(std::max(0.0, seconds) * 1e6)).convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

static QSize layerVideoSize(const QString &path)
{
    VideoDecoder *decoder = path.isEmpty() ? nullptr : layerDecoder(path);
    return decoder ? decoder->displaySize() : QSize();
}

// The outline of one layer in its own coordinates (centered on 0,0).
// An image layer's picture, read once per file and kept while it doesn't change.
QImage layerImage(const QString &path)
{
    static QMutex mutex;
    static QHash<QString, QPair<QDateTime, QImage>> cache;
    if (path.isEmpty())
        return {};
    const QDateTime modified = QFileInfo(path).lastModified();
    QMutexLocker lock(&mutex);
    auto it = cache.find(path);
    if (it != cache.end() && it->first == modified)
        return it->second;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage image = reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (cache.size() > 32)
        cache.clear();
    cache.insert(path, {modified, image});
    return image;
}

// `lineBoxes` gets each text line's box, for per-line backgrounds.
QPainterPath layerPath(const Effect &e, double time, QRectF *background, QVector<QRectF> *lineBoxes = nullptr)
{
    QPainterPath path;
    if (e.type == "image") {
        // Missing files keep a placeholder's size so the layer can be found.
        const QString file = e.strings.value("path").toString();
        const QSize found = isVideoLayerFile(file) ? layerVideoSize(file) : layerImage(file).size();
        const QSizeF size = found.isEmpty() ? QSizeF(320, 180) : QSizeF(found);
        path.addRect(QRectF(QPointF(-size.width() / 2, -size.height() / 2), size));
        return path;
    }
    if (e.type == "shape") {
        const double w = e.param("width", time), h = e.param("height", time);
        const QRectF box(-w / 2, -h / 2, w, h);
        const QString kind = e.strings.value("shape").toString();
        if (kind == "Ellipse") {
            path.addEllipse(box);
        } else if (kind == "Path") {
            // The Pen tool's outline: corner points join straight, a point
            // with a handle bends both sides of it (mirrored).
            struct Point { QPointF at, out; };
            QVector<Point> points;
            for (const QString &item : e.strings.value("path").toString().split(';', Qt::SkipEmptyParts)) {
                const QStringList v = item.split(',');
                if (v.size() < 2)
                    continue;
                const QPointF at(v[0].toDouble() * w, v[1].toDouble() * h);
                const QPointF out = v.size() >= 4 ? QPointF(v[2].toDouble() * w, v[3].toDouble() * h) : QPointF();
                points.append({at, out});
            }
            if (points.size() >= 2) {
                path.moveTo(points[0].at);
                for (int i = 1; i <= points.size(); ++i) {
                    const Point &a = points[i - 1], &b = points[i % points.size()];
                    if (a.out.isNull() && b.out.isNull())
                        path.lineTo(b.at);
                    else
                        path.cubicTo(a.at + a.out, b.at - b.out, b.at);
                }
                path.closeSubpath();
            } else {
                path.addRect(box);
            }
        } else if (kind == "Polygon" || kind == "Star") {
            // A regular polygon or star inscribed in the box, a point at the top.
            path = shapelayer::regular(e, time, w, h, kind == "Star");
        } else {
            const double r = e.param("corner", time) / 100.0 * qMin(w, h) / 2;
            path.addRoundedRect(box, r, r);
        }
        // Offset, Wiggle and Trim Paths and the Repeater (shapelayer.h).
        return shapelayer::operators(path, e, time);
    }
    QString content = effects::shapeText(e.strings.value("text").toString());
    const QString caps = e.strings.value("caps").toString();
    if (caps == "All Caps")
        content = content.toUpper();
    const double pixels = qMax(1.0, e.param("size", time));
    QFont font = graphicsFont(e.strings.value("font").toString());
    const QString weight = e.strings.value("weight", "Bold").toString();
    font.setWeight(weight == "Black" ? QFont::Black : weight == "Bold" ? QFont::Bold : weight == "Medium" ? QFont::Medium : QFont::Normal);
    font.setItalic(e.strings.value("style").toString() == "Italic");
    if (caps == "Small Caps")
        font.setCapitalization(QFont::SmallCaps);
    font.setKerning(e.strings.value("kerning", "Metrics").toString() != "None");
    // Superscript and subscript: smaller, raised or lowered.
    const QString script = e.strings.value("script", "Normal").toString();
    const double scriptScale = script == "Normal" ? 1.0 : 0.6;
    const double glyphPixels = pixels * scriptScale;
    font.setPixelSize(qMax(1, int(std::lround(glyphPixels))));
    // Tracking in thousandths of an em; Tsume takes space from around each
    // character, up to a tenth of an em at 100%.
    const double spacing = e.param("tracking", time) * pixels / 1000.0 - e.param("tsume", time) / 100.0 * pixels * 0.1;
    font.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    const QFontMetricsF metrics(font);
    // Lines keep the full size's spacing so a superscript sits in it.
    QFont full = font;
    full.setPixelSize(qMax(1, int(std::lround(pixels))));
    const QFontMetricsF fullMetrics(full);
    const double shift = -e.param("baselineShift", time) + (script == "Superscript" ? -pixels * 0.33 : script == "Subscript" ? pixels * 0.14 : 0);
    QStringList lines = content.split('\n');
    // Tabs jump to the next multiple of Tab Width, made of spaces so every
    // path below lays them out alike.
    const double tabWidth = qMax(1.0, e.param("tabWidth", time));
    const double spaceWidth = qMax(0.5, metrics.horizontalAdvance(QChar(' ')));
    for (QString &line : lines) {
        if (!line.contains('\t'))
            continue;
        QString out;
        for (const QChar ch : std::as_const(line)) {
            if (ch != '\t') {
                out += ch;
                continue;
            }
            const double x = metrics.horizontalAdvance(out);
            const double next = (std::floor(x / tabWidth + 1e-6) + 1) * tabWidth;
            out += QString(qMax(1, int(std::lround((next - x) / spaceWidth))), QChar(' '));
        }
        line = out;
    }
    const double lineHeight = fullMetrics.lineSpacing() + e.param("leading", time);
    const QString align = e.strings.value("align", "Center").toString();
    const bool vertical = e.strings.value("orientation").toString() == "Vertical";
    const bool rtl = effects::graphicsOptions().rightToLeft;
    const double pad = pixels * e.param("bgPadding", time) / 100.0;
    double width = 1, height = 1;
    if (vertical) {
        // Vertical text: a column per line, characters stacked, the first
        // column on the right.
        const double columnWidth = lineHeight;
        const double charHeight = fullMetrics.height() + spacing;
        int longest = 1;
        for (const QString &line : lines)
            longest = qMax(longest, int(line.size()));
        width = columnWidth * lines.size();
        height = charHeight * longest;
        for (int c = 0; c < lines.size(); ++c) {
            const double cx = width / 2 - columnWidth * (c + 0.5);
            const double top = -height / 2 + (align == "Left" ? 0 : align == "Right" ? height - charHeight * lines[c].size()
                                                                                     : (height - charHeight * lines[c].size()) / 2);
            for (int i = 0; i < lines[c].size(); ++i) {
                const QString glyph = lines[c].mid(i, 1);
                path.addText(cx - metrics.horizontalAdvance(glyph) / 2, top + i * charHeight + fullMetrics.ascent(), font, glyph);
            }
        }
    } else {
        for (const QString &line : lines)
            width = qMax(width, metrics.horizontalAdvance(line));
        height = lineHeight * lines.size();
        const bool justify = align.startsWith("Justify");
        for (int i = 0; i < lines.size(); ++i) {
            const QString &line = lines[i];
            const double lineWidth = metrics.horizontalAdvance(line);
            const double baseline = -height / 2 + i * lineHeight + fullMetrics.ascent() + shift;
            const bool lastLine = i == lines.size() - 1;
            const QStringList words = line.split(' ');
            // Justified lines spread their words to the block's width; the
            // last line follows its own alignment unless Justify All.
            if (justify && words.size() > 1 && (!lastLine || align == "Justify All")) {
                double wordsWidth = 0;
                for (const QString &word : words)
                    wordsWidth += metrics.horizontalAdvance(word);
                const double gap = (width - wordsWidth) / (words.size() - 1);
                double x = -width / 2;
                for (const QString &word : words) {
                    path.addText(x, baseline, font, word);
                    x += metrics.horizontalAdvance(word) + gap;
                }
            } else {
                const QString lastAlign = align == "Justify Center" ? "Center" : align == "Justify Right" ? "Right"
                                        : align == "Justify Left" || align == "Justify All" ? "Left" : align;
                const double x = -width / 2 + (lastAlign == "Left" ? 0 : lastAlign == "Right" ? width - lineWidth : (width - lineWidth) / 2);
                // A right-to-left mark sets the paragraph direction for the bidi run.
                path.addText(x, baseline, font, rtl ? QChar(0x200F) + line : line);
                if (e.param("underline", time) >= 0.5 && lineWidth > 0)
                    path.addRect(x, baseline + metrics.underlinePos(), lineWidth, qMax(1.0, metrics.lineWidth()));
            }
            if (justify && e.param("underline", time) >= 0.5 && words.size() > 1 && (!lastLine || align == "Justify All"))
                path.addRect(-width / 2, baseline + metrics.underlinePos(), width, qMax(1.0, metrics.lineWidth()));
            if (lineBoxes && !line.isEmpty()) {
                const bool spread = justify && words.size() > 1 && (!lastLine || align == "Justify All");
                const QString lastAlign = align == "Justify Center" ? "Center" : align == "Justify Right" ? "Right"
                                        : align.startsWith("Justify") ? "Left" : align;
                const double boxWidth = spread ? width : lineWidth;
                const double x = spread ? -width / 2
                                        : -width / 2 + (lastAlign == "Left" ? 0 : lastAlign == "Right" ? width - lineWidth : (width - lineWidth) / 2);
                lineBoxes->append(QRectF(x - pad, -height / 2 + i * lineHeight - pad * 0.3, boxWidth + 2 * pad, lineHeight + pad * 0.6));
            }
        }
    }
    // Faux Italic slants upright letters about the block's middle.
    if (e.param("fauxItalic", time) >= 0.5)
        path = QTransform().shear(-0.21, 0).map(path);
    if (background)
        *background = QRectF(-width / 2 - pad, -height / 2 - pad * 0.6, width + 2 * pad, height + 1.2 * pad);
    return path;
}

}

QPointF Compositor::rollOffset(const Clip &clip, double framesIn, double time, QSizeF frame)
{
    const Effect *roll = clip.effect("roll");
    if (!roll || !roll->enabled)
        return {};
    // The graphic's extent in the frame: every layer's box, transformed.
    QRectF content;
    for (const Effect &e : pinLayers(clip.effects, time, frame)) {
        if (!e.enabled || !effects::isLayer(e.type))
            continue;
        QTransform t;
        t.translate(frame.width() / 2 + e.param("x", time), frame.height() / 2 + e.param("y", time));
        t.rotate(e.param("rotation", time));
        t.scale(e.param("scale", time) / 100.0, e.param("scale", time) / 100.0);
        content = content.united(t.mapRect(layerBox(e, time)));
    }
    if (content.isEmpty())
        return {};
    const int mode = int(roll->param("mode", 0));
    const bool startOff = roll->param("startOff", 0) >= 0.5, endOff = roll->param("endOff", 0) >= 0.5;
    double from = 0, to = 0;
    if (mode == 0) { // up the screen
        from = startOff ? frame.height() - content.top() : 0;
        to = endOff ? -content.bottom() : std::min(0.0, frame.height() - content.bottom());
    } else if (mode == 1) { // to the left
        from = startOff ? frame.width() - content.left() : 0;
        to = endOff ? -content.right() : std::min(0.0, frame.width() - content.right());
    } else { // to the right
        from = startOff ? -content.right() : 0;
        to = endOff ? frame.width() - content.left() : std::max(0.0, -content.left());
    }
    const double preroll = roll->param("preroll", 0), postroll = roll->param("postroll", 0);
    const double travel = std::max(1.0, clip.duration - preroll - postroll);
    double u = std::clamp((framesIn - preroll) / travel, 0.0, 1.0);
    // Ease in and out over the given frames, joining a constant speed.
    const double easeIn = std::clamp(roll->param("easeIn", 0) / travel, 0.0, 0.5);
    const double easeOut = std::clamp(roll->param("easeOut", 0) / travel, 0.0, 0.5);
    if (easeIn > 0 || easeOut > 0) {
        const double speed = 1.0 / (1.0 - easeIn / 2 - easeOut / 2);
        if (u < easeIn)
            u = speed * u * u / (2 * easeIn);
        else if (u > 1 - easeOut)
            u = 1 - speed * (1 - u) * (1 - u) / (2 * easeOut);
        else
            u = speed * (u - easeIn / 2);
    }
    const double offset = from + (to - from) * u;
    return mode == 0 ? QPointF(0, offset) : QPointF(offset, 0);
}

QRectF Compositor::layerFrameRect(const Effect &layer, double time)
{
    QTransform t;
    t.translate(layer.param("x", time), layer.param("y", time));
    t.rotate(layer.param("rotation", time));
    t.scale(layer.param("scale", time) / 100.0, layer.param("scale", time) / 100.0);
    return t.mapRect(layerBox(layer, time));
}

QVector<Effect> Compositor::pinLayers(const QVector<Effect> &layers, double time, QSizeF frame)
{
    QVector<Effect> out = layers;
    // 0 not looked at, 1 being resolved (a loop: stays put), 2 done.
    QVector<int> state(layers.size(), 0);
    const auto still = [time](Effect &e, const QString &key, double value) {
        Param p = e.params.value(key);
        p.keys.clear();
        p.value = value;
        e.params.insert(key, p);
    };
    std::function<void(int)> resolve = [&](int i) {
        if (state[i] != 0)
            return;
        state[i] = 1;
        Effect &e = out[i];
        const QString to = e.strings.value("pinTo").toString();
        const QString edges = e.strings.value("pinEdges").toString();
        const QStringList ref = e.strings.value("pinRef").toString().split(',');
        if (!effects::isLayer(e.type) || to.isEmpty() || edges.isEmpty() || ref.size() != 4) {
            state[i] = 2;
            return;
        }
        QRectF parent;
        if (to == "frame") {
            parent = QRectF(-frame.width() / 2, -frame.height() / 2, frame.width(), frame.height());
        } else {
            int p = -1;
            for (int j = 0; j < out.size(); ++j)
                if (j != i && effects::isLayer(out[j].type) && out[j].strings.value("uid").toString() == to)
                    p = j;
            if (p < 0 || state[p] == 1) {
                state[i] = 2;
                return;
            }
            resolve(p);
            if (!out[p].enabled) {
                state[i] = 2;
                return;
            }
            parent = layerFrameRect(out[p], time);
        }
        const QRectF was(QPointF(ref[0].toDouble(), ref[1].toDouble()), QPointF(ref[2].toDouble(), ref[3].toDouble()));
        const double dl = parent.left() - was.left(), dr = parent.right() - was.right();
        const double dt = parent.top() - was.top(), db = parent.bottom() - was.bottom();
        const bool l = edges.contains('l'), r = edges.contains('r'), t = edges.contains('t'), b = edges.contains('b');
        // Both edges pinned: a shape stretches between them, anything else
        // keeps its size and stays centred between the two.
        const bool stretch = e.type == "shape";
        const double scale = std::max(0.01, e.param("scale", time) / 100.0);
        double x = e.param("x", time), y = e.param("y", time);
        if (l && r) {
            x += (dl + dr) / 2;
            if (stretch)
                still(e, "width", std::max(1.0, e.param("width", time) + (dr - dl) / scale));
        } else if (l || r) {
            x += l ? dl : dr;
        }
        if (t && b) {
            y += (dt + db) / 2;
            if (stretch)
                still(e, "height", std::max(1.0, e.param("height", time) + (db - dt) / scale));
        } else if (t || b) {
            y += t ? dt : db;
        }
        still(e, "x", x);
        still(e, "y", y);
        state[i] = 2;
    };
    for (int i = 0; i < out.size(); ++i)
        resolve(i);
    return out;
}

QRectF Compositor::layerBox(const Effect &layer, double time)
{
    QRectF background;
    const QPainterPath path = layerPath(layer, time, &background);
    if (layer.type == "shape" || layer.type == "image")
        return path.boundingRect();
    // The text's own block: the background box less its padding.
    const double pad = qMax(1.0, layer.param("size", time)) * 0.3;
    return background.adjusted(pad, pad * 0.6, -pad, -pad * 0.6);
}

QImage Compositor::renderGraphic(const QVector<Effect> &unpinned, double time, double scale, QSize frame, double fps)
{
    const QVector<Effect> effectList = pinLayers(unpinned, time, QSizeF(frame));
    QImage image((QSizeF(frame) * scale).toSize().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (const Effect &e : effectList) {
        if (!e.enabled || !effects::isLayer(e.type))
            continue;
        const double opacity = e.param("opacity", time) / 100.0;
        if (opacity <= 0.001)
            continue;
        QRectF background;
        QVector<QRectF> lineBoxes;
        const QPainterPath path = layerPath(e, time, &background, &lineBoxes);
        QTransform transform;
        transform.scale(scale, scale);
        transform.translate(frame.width() / 2.0 + e.param("x", time), frame.height() / 2.0 + e.param("y", time));
        transform.rotate(e.param("rotation", time));
        const double layerScale = e.param("scale", time) / 100.0;
        transform.scale(layerScale, layerScale);

        const bool stroke = e.param("strokeOn", time) >= 0.5 && e.param("outline", time) > 0;
        const double strokeWidth = e.param("outline", time);
        const bool stroke2 = e.param("stroke2On", time) >= 0.5 && e.param("outline2", time) > 0;
        const double stroke2Width = e.param("outline2", time);
        const QColor fill(e.strings.value("color", "#ffffff").toString());
        const QColor strokeColor(e.strings.value("outlineColor", "#000000").toString());

        // The drop shadows: the layer's silhouette, offset and blurred; the
        // second (when on) under the first.
        for (const QString &prefix : {QStringLiteral("shadow2"), QStringLiteral("shadow")}) {
            if (e.param(prefix + "On", time) < 0.5)
                continue;
            QColor shadow(e.strings.value(prefix + "Color", "#000000").toString());
            shadow.setAlphaF(qBound(0.0, e.param(prefix + "Opacity", time) / 100.0, 1.0));
            const double angle = qDegreesToRadians(e.param(prefix + "Angle", time));
            const double distance = e.param(prefix + "Distance", time);
            QPainterPath silhouette = path;
            if (stroke || stroke2) {
                QPainterPathStroker stroker;
                stroker.setWidth((stroke ? strokeWidth : 0) * 2 + (stroke2 ? stroke2Width : 0) * 2);
                const QPen pen = graphicsPen(Qt::black, strokeWidth * 2, e.type == "text");
                stroker.setJoinStyle(pen.joinStyle());
                stroker.setCapStyle(pen.capStyle());
                stroker.setMiterLimit(pen.miterLimit());
                silhouette = silhouette.united(stroker.createStroke(path));
            }
            const QPainterPath device = transform.map(silhouette);
            const int blur = qMax(0, int(e.param(prefix + "Size", time) * scale * layerScale / 2));
            const QRectF bounds = device.boundingRect().adjusted(-blur * 3 - 2, -blur * 3 - 2, blur * 3 + 2, blur * 3 + 2);
            QImage shadowImage(bounds.size().toSize().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
            shadowImage.fill(Qt::transparent);
            {
                QPainter sp(&shadowImage);
                sp.setRenderHint(QPainter::Antialiasing);
                sp.translate(-bounds.topLeft());
                sp.fillPath(device, shadow);
            }
            boxBlur(shadowImage, blur);
            painter.save();
            painter.setOpacity(opacity);
            painter.drawImage(bounds.topLeft() + QPointF(std::sin(angle), -std::cos(angle)) * distance * scale * layerScale,
                              shadowImage);
            painter.restore();
        }

        painter.save();
        painter.setOpacity(opacity);
        painter.setTransform(transform);
        if (e.type == "image") {
            const QString file = e.strings.value("path").toString();
            const QImage picture = isVideoLayerFile(file) ? layerVideoFrame(file, time / (fps > 0 ? fps : 30)) : layerImage(file);
            if (picture.isNull()) {
                // Offline: a hatched box where the picture was.
                painter.fillPath(path, QBrush(QColor(200, 60, 60, 160), Qt::BDiagPattern));
                painter.strokePath(path, QPen(QColor(200, 60, 60), 2));
            } else {
                painter.drawImage(path.boundingRect(), picture);
            }
            painter.restore();
            continue;
        }
        if (e.type == "text" && e.param("bgOpacity", time) > 0) {
            QColor bg(e.strings.value("bgColor", "#000000").toString());
            bg.setAlphaF(qBound(0.0, e.param("bgOpacity", time) / 100.0, 1.0));
            // Graphics > Background fill: one box, or a box per line.
            const double radius = e.param("bgRadius", time);
            auto fillBox = [&](const QRectF &box) {
                if (radius <= 0) {
                    painter.fillRect(box, bg);
                    return;
                }
                QPainterPath rounded;
                const double r = qMin(radius, qMin(box.width(), box.height()) / 2);
                rounded.addRoundedRect(box, r, r);
                painter.fillPath(rounded, bg);
            };
            if (effects::graphicsOptions().backgroundPerLine)
                for (const QRectF &box : std::as_const(lineBoxes))
                    fillBox(box);
            else
                fillBox(background);
        }
        // Mask with Text: the text cuts its shape out of the layers under
        // it (or, inverted, keeps only that shape), showing the video below.
        if (e.type == "text" && e.param("maskWithText", time) >= 0.5) {
            painter.setCompositionMode(e.param("maskInvert", time) >= 0.5 ? QPainter::CompositionMode_DestinationIn
                                                                           : QPainter::CompositionMode_DestinationOut);
            painter.fillPath(path, Qt::black);
            painter.restore();
            continue;
        }
        // Depth: the layer's silhouette (strokes included) stacked back
        // along the angle, nearest copy last, solid under the face.
        if (e.param("depthOn", time) >= 0.5 && e.param("depthSize", time) > 0) {
            QPainterPath silhouette = path;
            if (stroke || stroke2) {
                QPainterPathStroker stroker;
                stroker.setWidth((stroke ? strokeWidth : 0) * 2 + (stroke2 ? stroke2Width : 0) * 2);
                const QPen outline = graphicsPen(Qt::black, strokeWidth * 2, e.type == "text");
                stroker.setJoinStyle(outline.joinStyle());
                stroker.setCapStyle(outline.capStyle());
                stroker.setMiterLimit(outline.miterLimit());
                silhouette = silhouette.united(stroker.createStroke(path));
            }
            const double depth = e.param("depthSize", time);
            const double angle = qDegreesToRadians(e.param("depthAngle", time));
            const QPointF step(std::sin(angle), -std::cos(angle));
            const QColor depthColor(e.strings.value("depthColor", "#404040").toString());
            // A copy every device pixel or so, at most 96: smooth edges
            // without hundreds of fills on a deep extrusion.
            const int copies = qBound(1, int(std::ceil(depth * scale * layerScale)), 96);
            for (int i = copies; i >= 1; --i)
                painter.fillPath(silhouette.translated(step * (depth * i / copies)), depthColor);
        }
        // Stroke position: Outer (Premiere's default) under the fill,
        // Center on the outline, Inner clipped inside it.
        const int strokePosition = int(e.param("strokePosition", time));
        const bool fillOn = e.param("fillOn", time) >= 0.5;
        // Joins, caps and miter limit follow Preferences > Graphics.
        const QPen pen = graphicsPen(strokeColor, strokeWidth * (strokePosition == 1 ? 1 : 2), e.type == "text");
        // The second stroke rings the first from outside.
        if (stroke2) {
            const double inner = stroke && strokePosition == 0 ? strokeWidth : stroke && strokePosition == 1 ? strokeWidth / 2 : 0;
            painter.strokePath(path, graphicsPen(QColor(e.strings.value("outlineColor2", "#ffffff").toString()),
                                                 (inner + stroke2Width) * 2, e.type == "text"));
        }
        if (stroke && strokePosition == 0)
            painter.strokePath(path, pen);
        // Fill: a color, or a linear or radial gradient across the layer.
        QBrush fillBrush(fill);
        const QString fillType = e.strings.value("fillType", "Solid").toString();
        if (fillType != "Solid") {
            const QRectF box = path.boundingRect();
            const QColor end(e.strings.value("color2", "#000000").toString());
            if (fillType == "Radial Gradient") {
                QRadialGradient gradient(box.center(), qMax(1.0, qMax(box.width(), box.height()) / 2));
                gradient.setColorAt(0, fill);
                gradient.setColorAt(1, end);
                fillBrush = QBrush(gradient);
            } else {
                const double a = qDegreesToRadians(e.param("gradientAngle", time) - 90);
                const QPointF dir(std::cos(a), std::sin(a));
                const double half = (std::abs(box.width() * dir.x()) + std::abs(box.height() * dir.y())) / 2;
                QLinearGradient gradient(box.center() - dir * half, box.center() + dir * half);
                gradient.setColorAt(0, fill);
                gradient.setColorAt(1, end);
                fillBrush = QBrush(gradient);
            }
        }
        if (fillOn) {
            painter.fillPath(path, fillBrush);
            // Faux Bold thickens the letters with a stroke of their own color.
            if (e.type == "text" && e.param("fauxBold", time) >= 0.5) {
                QPen bold(fillBrush, qMax(0.5, e.param("size", time) * 0.035));
                bold.setJoinStyle(Qt::RoundJoin);
                painter.strokePath(path, bold);
            }
        }
        if (stroke && strokePosition == 1) {
            painter.strokePath(path, pen);
        } else if (stroke && strokePosition == 2) {
            painter.save();
            painter.setClipPath(path);
            painter.strokePath(path, pen);
            painter.restore();
        }
        painter.restore();
    }
    return image;
}

QImage Compositor::renderTitle(const Effect &text, double time, double scale, QSizeF *size)
{
    const QString content = effects::shapeText(text.strings.value("text").toString());
    const double pixels = qMax(1.0, text.param("size", time) * scale);
    QFont font = graphicsFont(text.strings.value("font").toString());
    font.setPixelSize(qMax(1, int(std::lround(pixels))));
    const QString weight = text.strings.value("weight", "Bold").toString();
    font.setWeight(weight == "Black" ? QFont::Black : weight == "Bold" ? QFont::Bold : weight == "Medium" ? QFont::Medium : QFont::Normal);
    font.setLetterSpacing(QFont::AbsoluteSpacing, text.param("tracking", time) * pixels / 1000.0);
    const QFontMetricsF metrics(font);
    const QStringList lines = content.split('\n');
    double width = 1;
    for (const QString &line : lines)
        width = qMax(width, metrics.horizontalAdvance(line));
    const double lineHeight = metrics.lineSpacing();
    const double height = qMax(1.0, lineHeight * lines.size());
    const double stroke = text.param("outline", time) * scale;
    const double bgOpacity = text.param("bgOpacity", time) / 100.0;
    const double pad = bgOpacity > 0 ? pixels * 0.3 : stroke + 2;

    QImage image(qMax(1, int(std::ceil(width + 2 * pad))), qMax(1, int(std::ceil(height + 2 * pad))),
                 QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    if (bgOpacity > 0) {
        QColor bg(text.strings.value("bgColor", "#000000").toString());
        bg.setAlphaF(qBound(0.0, bgOpacity, 1.0));
        painter.fillRect(image.rect(), bg);
    }
    const QString align = text.strings.value("align", "Center").toString();
    QPainterPath path;
    for (int i = 0; i < lines.size(); ++i) {
        const double lineWidth = metrics.horizontalAdvance(lines[i]);
        const double x = pad + (align == "Left" ? 0 : align == "Right" ? width - lineWidth : (width - lineWidth) / 2);
        path.addText(x, pad + i * lineHeight + metrics.ascent(), font, lines[i]);
    }
    if (stroke > 0) {
        painter.strokePath(path, graphicsPen(QColor(text.strings.value("outlineColor", "#000000").toString()), stroke * 2, true));
    }
    painter.fillPath(path, QColor(text.strings.value("color", "#ffffff").toString()));
    painter.end();
    if (size)
        *size = QSizeF(image.width() / scale, image.height() / scale);
    return image;
}

Compositor::MediaSource Compositor::mediaSource(const TimelineState &state, const Clip &clip, QVector<MediaJob> *missing)
{
    MediaSource source;
    source.path = clip.path;
    // A still edited in the Image editor shows as its rendered recipe.
    if (clip.kind == "media" && clip.sourceUs < 0 && !clip.path.isEmpty() && !forcedOffline(clip.path))
        if (const QString edited = imageedit::renderedFor(clip.path); !edited.isEmpty()) {
            source.path = edited;
            return source;
        }
    if (clip.kind != "media" || clip.sourceUs < 0 || clip.path.isEmpty() || forcedOffline(clip.path))
        return source;
    const Effect *warp = clip.effect("warpStabilizer");
    if (warp && warp->enabled) {
        const MediaJob job = MediaJob::stabilize(clip.path, *warp);
        if (!QFileInfo::exists(job.output)) {
            // Optical Flow waits for the stabilized file it would read.
            source.stabilizing = job.output;
            if (missing)
                missing->append(job);
            return source;
        }
        source.path = job.output;
    }
    if (clip.interpolation == 2 && std::abs(clip.speed - 1) > 1e-6) {
        const double factor = clip.speed * MediaInfo::interpretation(clip.path);
        const MediaJob job = MediaJob::opticalFlow(source.path, factor, state.fpsNum, state.fpsDen);
        if (QFileInfo::exists(job.output)) {
            source.path = job.output;
            source.flowFactor = factor;
        } else if (missing) {
            missing->append(job);
        }
    }
    return source;
}

QVector<MediaJob> Compositor::missingJobs(const SequenceSet &scene, qint64 from, qint64 to)
{
    QVector<MediaJob> jobs;
    for (auto it = scene.sequences.begin(); it != scene.sequences.end(); ++it) {
        const TimelineState &state = it.value();
        for (const Clip &clip : state.clips) {
            if (!clip.enabled || !state.validTrack(clip.track) || !state.tracks[clip.track].video)
                continue;
            // Nested sequences may show any of their clips; the root only
            // what the range covers.
            const ClipSpan span = clipSpan(state, clip);
            if (it.key() == scene.root && (span.to <= from || span.from >= to))
                continue;
            QVector<MediaJob> wanted;
            mediaSource(state, clip, &wanted);
            if (MediaJob morph; morphCutJob(state, clip, &morph) && !QFileInfo::exists(morph.output))
                wanted.append(morph);
            for (const MediaJob &job : wanted) {
                const bool seen = std::any_of(jobs.begin(), jobs.end(), [&](const MediaJob &j) { return j.output == job.output; });
                if (!seen)
                    jobs.append(job);
            }
        }
    }
    // An Optical Flow render of a stabilized clip is named after the
    // stabilized file, so it shows up here only once that exists: callers
    // ask again after running these.
    return jobs;
}

QImage Compositor::banner(const QString &text, QSize size)
{
    const QString key = text + QString::number(size.width()) + "x" + QString::number(size.height());
    if (key == m_bannerKey)
        return m_bannerImage;
    // Premiere's blue strip across the middle of the clip in the monitor.
    QImage image(size.expandedTo(QSize(64, 36)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const double band = std::max(14.0, image.height() * 0.09);
    const QRectF strip(0, (image.height() - band) / 2, image.width(), band);
    painter.fillRect(strip, QColor(35, 110, 200, 220));
    QFont font("Noto Sans");
    font.setPixelSize(std::max(8, int(band * 0.42)));
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(strip, Qt::AlignCenter, text);
    painter.end();
    m_bannerKey = key;
    m_bannerImage = image;
    return image;
}

hdr::ToneMap Compositor::toneMapFor(const TimelineState &state) const
{
    if (m_options.toneMap)
        return *m_options.toneMap;
    hdr::ToneMap map;
    const QString &method = state.settings.toneMapMethod;
    map.method = !state.settings.autoToneMap || method == "clip" ? hdr::ToneMap::Clip
               : method == "filmic"                              ? hdr::ToneMap::Filmic
                                                                 : hdr::ToneMap::Neutral;
    return map;
}

FrameLayers Compositor::layers(const TimelineState &state, qint64 frame, double scale)
{
    SequenceSet set;
    set.root = 0;
    set.sequences.insert(0, state);
    return layers(set, frame, scale);
}

FrameLayers Compositor::layers(const SequenceSet &set, qint64 frame, double scale)
{
    ++m_tick;
    FrameLayers result;
    result.frame = frame;
    // Captions go over everything, previews included.
    auto addCaption = [&](FrameLayers &into) {
        const TimelineState *state = set.find(set.root);
        if (!state || !state->showCaptions)
            return;
        if (const Caption *caption = state->captionAt(frame)) {
            const QSize pixels = (QSizeF(state->width, state->height) * qBound(0.05, scale, 1.0)).toSize();
            const CaptionStyle style = state->captionStyleFor(*caption);
            // Animated captions change every frame; the key carries the
            // frame only for them, so plain ones are still drawn once.
            const bool moving = captionanim::animated(*caption, style);
            const QString key = caption->text + QString::number(pixels.width())
                                + QJsonDocument(captionStyleToJson(style)).toJson(QJsonDocument::Compact)
                                + (moving ? QJsonDocument(captionToJson(*caption)).toJson(QJsonDocument::Compact)
                                                + QString::number(frame - caption->start) : QString());
            if (m_captionKey != key) {
                m_captionImage = moving ? captionanim::render(*caption, style, frame - caption->start, state->fps(), pixels)
                                        : captionImage(caption->text, pixels, style);
                m_captionKey = key;
            }
            Layer layer;
            layer.kind = Layer::Image;
            layer.image = m_captionImage;
            layer.size = QSizeF(state->width, state->height);
            layer.center = QPointF(state->width / 2.0, state->height / 2.0);
            into.layers.append(layer);
        }
    };
    // A current render preview stands in for the whole stack of layers.
    if (m_options.usePreviews) {
        QString path;
        qint64 us = 0;
        const TimelineState *state = set.find(set.root);
        if (state && PreviewCache::instance()->lookup(set.root, frame, &path, &us)) {
            VideoDecoder *decoder = video(qint64(qHash(path)) | (qint64(1) << 62), path);
            if (const VideoFramePtr picture = decoder->isOpen() ? (decoder->setDraft(m_options.draft), decoder->frame(us)) : nullptr) {
                Layer layer;
                layer.kind = Layer::Frame;
                layer.frame = picture;
                layer.size = QSizeF(state->width, state->height);
                layer.center = QPointF(state->width / 2.0, state->height / 2.0);
                result.width = state->width;
                result.height = state->height;
                result.layers.append(layer);
                addCaption(result);
                trim(m_tick > 4 ? m_tick - 4 : 0);
                return result;
            }
        }
    }
    build(set, set.root, frame, qBound(0.05, scale, 1.0), 0, &result);
    if (const TimelineState *root = set.find(set.root))
        result.linear = root->settings.compositeLinear;
    addCaption(result);
    trim(m_tick > 4 ? m_tick - 4 : 0);
    return result;
}

static void refineKey(Layer &layer);
static void applyOpenFx(Layer &layer, const Clip &clip, double time, double fps);

void Compositor::build(const SequenceSet &set, int sequenceId, qint64 frame, double scale, int depth, FrameLayers *out,
                       int onlyTrack, bool matteSource)
{
    const TimelineState *state = set.find(sequenceId);
    if (!state || depth > 6)
        return;
    // Sequence Style: an adjustment clip on a track of its own over all the
    // others (TimelineState::styled()); not on a track drawn as a matte.
    if (onlyTrack < 0 && !matteSource && state->hasStyle()) {
        SequenceSet styled = set;
        styled.sequences[sequenceId] = state->styled();
        build(styled, sequenceId, frame, scale, depth, out, onlyTrack, matteSource);
        return;
    }
    out->width = state->width;
    out->height = state->height;
    out->frame = frame;
    const double W = state->width, H = state->height;

    // Track Matte Key: "Video N" counted from the bottom, -1 when there's none.
    auto matteTrackOf = [&](const Clip &clip, double time) {
        const Effect *key = clip.effect("trackMatte");
        const int number = key && key->enabled ? int(key->param("matte", time)) : 0;
        for (int i = 0, seen = 0; number > 0 && i < state->tracks.size(); ++i)
            if (state->tracks[i].video && ++seen == number)
                return i == clip.track ? -1 : i;
        return -1;
    };
    // A track serving as a matte at this frame doesn't show itself, as in
    // Premiere since 2022.
    QSet<int> matteTracks;
    if (onlyTrack < 0)
        for (const Clip &clip : state->clips)
            if (clip.enabled && state->validTrack(clip.track) && state->tracks[clip.track].video
                && clipSpan(*state, clip).active(frame))
                if (const int matte = matteTrackOf(clip, clip.sourceAt(frame)); matte >= 0)
                    matteTracks.insert(matte);

    for (int track = 0; track < state->tracks.size(); ++track) {
        const Track &t = state->tracks[track];
        if (!t.video || (t.hidden && !(matteSource && track == onlyTrack)) || (onlyTrack >= 0 && track != onlyTrack)
            || matteTracks.contains(track))
            continue;
        // Where each clip's layers start, for transitions::pairLayers().
        QVector<QPair<int, int>> starts;
        for (const int index : state->clipsOnTrack(track)) {
            Clip masterScratch, colorScratch;
            const Clip &mastered = state->withMasterEffects(state->clips[index], masterScratch);
            // Keyframed colors (Effect::resolveColors): this frame's color in
            // each animated string, so every effect reads it as it reads a
            // fixed one. Only a clip that has some is copied.
            const Clip &clip = [&]() -> const Clip & {
                if (!std::any_of(mastered.effects.cbegin(), mastered.effects.cend(), [](const Effect &e) { return e.hasColorKeys(); }))
                    return mastered;
                colorScratch = mastered;
                const double at = colorScratch.sourceAt(double(frame));
                for (Effect &e : colorScratch.effects)
                    e.resolveColors(at);
                return colorScratch;
            }();
            // Expressions on this clip see it as thisLayer (expressions.cpp).
            expressions::Scope expressionScope(state, &clip);
            starts.append({index, int(out->layers.size())});
            if (!clip.enabled || !clipSpan(*state, clip).active(frame))
                continue;
            EdgeState edge = edgeState(*state, clip, frame, false);
            // Morph Cut: the motion-compensated in-betweens, once rendered,
            // replace both held pictures; until then they cross-fade.
            QString morphPath, morphWaiting;
            if (edge.morph >= 0) {
                MediaJob job;
                if (!forcedOffline(clip.path) && morphCutJob(*state, clip, &job)) {
                    if (QFileInfo::exists(job.output)) {
                        morphPath = job.output;
                        edge.opacity = 1;
                        edge.zoom = 1;
                    } else if (m_options.backgroundJobs) {
                        MediaJobs::instance()->request(job);
                        morphWaiting = job.output;
                    }
                }
            }
            const double shownFrame = posterizeTime(*state, clip, double(frame));
            double time = clip.sourceAt(edge.hold >= 0 ? edge.hold : shownFrame);
            if (clip.sourceUs >= 0)
                time = qBound(0.0, time, double(state->sourceFrames(clip) - 1));
            // Frame Hold: the picture stays on one source frame; with Hold
            // Filters the effects stop there too.
            double pictureTime = time;
            if (clip.holdAt >= 0) {
                pictureTime = clip.sourceUs >= 0 ? qBound(0.0, clip.holdAt, double(state->sourceFrames(clip) - 1)) : clip.holdAt;
                if (clip.holdFilters)
                    time = pictureTime;
            }
            // A graphic's Responsive Design - Time keeps its intro and outro
            // timed from their own ends of the clip, its fades included.
            if (clip.kind == "title" && clip.holdAt < 0 && !clip.reverse && edge.hold < 0
                && (clip.item.contains("introFrames") || clip.item.contains("outroFrames")))
                time = clip.item.value("responsiveIn", clip.in).toDouble() + clip.responsiveFrames(shownFrame - clip.start) * clip.speed;
            const double opacity = clip.param("opacity", "opacity", time, 100) / 100.0 * edge.opacity;

            Layer layer;
            layer.opacity = qBound(0.0, opacity, 1.0);
            layer.blend = int(clip.param("opacity", "blend", time, 0));
            const double motionScale = clip.param("motion", "scale", time, 100) / 100.0;
            // Without Uniform Scale, Scale sets the height and Scale Width
            // the width.
            const double widthScale = clip.param("motion", "uniform", time, 1) >= 0.5
                                      ? 1.0 : clip.param("motion", "scaleWidth", time, 100) / 100.0 / qMax(1e-6, motionScale);
            layer.rotation = clip.param("motion", "rotation", time, 0);
            layer.center = QPointF(W / 2 + clip.param("motion", "x", time, 0), H / 2 + clip.param("motion", "y", time, 0));
            layer.anchor = QPointF(clip.param("motion", "anchorX", time, 0), clip.param("motion", "anchorY", time, 0));

            bool ok = true;
            QString stabilizing, mediaPath = clip.path;
            double flowFactor = 0;
            // Shutter Emulation: the decoder and time of the picture shown, for
            // the frames after it inside the shutter.
            VideoDecoder *shownDecoder = nullptr;
            double shownUs = -1;
            // Clip > Adjustment Layer on a synthetic item makes it one.
            const bool adjusts = clip.kind == "adjustment"
                                 || (clip.kind != "media" && clip.kind != "sequence" && clip.item.value("adjustmentLayer").toBool());
            if (adjusts) {
                // An adjustment layer re-renders everything below it with
                // its own effects on top, at its opacity.
                auto below = std::make_shared<FrameLayers>();
                below->layers = out->layers;
                below->width = state->width;
                below->height = state->height;
                layer.kind = Layer::Nested;
                layer.nested = below;
                layer.size = QSizeF(W, H) * motionScale;
            } else if (clip.kind == "transparent") {
                continue;
            } else if (clip.kind == "matte" || clip.kind == "black") {
                layer.kind = Layer::Solid;
                layer.solid = clip.kind == "black" ? QColor(Qt::black) : QColor(clip.effect("matte") ? clip.effect("matte")->strings.value("color").toString() : "#3a6ea5");
                layer.size = itemSize(clip, *state) * motionScale;
            } else if (clip.kind == "bars" || clip.kind == "hdBars") {
                layer.kind = Layer::Image;
                const QSizeF item = itemSize(clip, *state);
                layer.image = clip.kind == "hdBars" ? hdBarsImage((item * scale).toSize()) : barsImage((item * scale).toSize());
                layer.size = item * motionScale;
            } else if (clip.kind == "leader") {
                layer.kind = Layer::Image;
                const QSizeF item = itemSize(clip, *state);
                layer.image = leaderImage((item * scale).toSize(), (clip.in + frame - clip.start) / state->fps(), state->fps(),
                                          (clip.in + clip.duration) / state->fps(), LeaderStyle::from(clip.item));
                layer.size = item * motionScale;
            } else if (clip.kind == "title") {
                // A graphic: every layer drawn into one frame-sized image,
                // re-rendered only when a layer or its keyframed values change.
                const qint64 key = decoderKey(sequenceId, clip.id);
                QString cacheKey = QString::number(scale);
                for (const Effect &e : clip.effects)
                    if (effects::isLayer(e.type)) {
                        cacheKey += QString::fromUtf8(QJsonDocument(effectToJson(e)).toJson(QJsonDocument::Compact));
                        // Keyframed layers and video clip layers depend on time; still ones don't.
                        if (e.type == "image" && isVideoLayerFile(e.strings.value("path").toString())) {
                            cacheKey += QString::number(time);
                            continue;
                        }
                        for (const Param &p : e.params)
                            if (p.animated()) {
                                cacheKey += QString::number(time);
                                break;
                            }
                    }
                auto cached = m_titles.find(key);
                if (cached != m_titles.end() && cached->second.key == cacheKey) {
                    layer.image = cached->second.image;
                } else {
                    layer.image = renderGraphic(clip.effects, time, scale, QSize(state->width, state->height), state->fps());
                    m_titles[key] = {cacheKey, layer.image, QSizeF(W, H)};
                }
                layer.kind = Layer::Image;
                layer.size = QSizeF(W, H) * motionScale;
                layer.center += rollOffset(clip, frame - clip.start, time, QSizeF(W, H)) * motionScale;
            } else if (clip.kind == "sequence") {
                const TimelineState *inner = set.find(clip.sequenceId);
                if (!inner || clip.sequenceId == sequenceId) {
                    ok = false;
                } else {
                    auto nested = std::make_shared<FrameLayers>();
                    const qint64 innerFrame = inner->usToFrames(state->framesToUs(qint64(std::floor(pictureTime))));
                    // A multicam source shows only the clip's angle: its Nth video track.
                    int onlyTrack = -1;
                    if (inner->multicam && clip.angle >= 0) { // Clip > Multi-Camera > Enable off shows every track
                        int seen = 0;
                        for (int t = 0; t < inner->tracks.size(); ++t)
                            if (inner->tracks[t].video && seen++ == clip.angle)
                                onlyTrack = t;
                        if (onlyTrack < 0)
                            onlyTrack = 0;
                    }
                    build(set, clip.sequenceId, innerFrame, scale, depth + 1, nested.get(), onlyTrack);
                    layer.kind = Layer::Nested;
                    layer.nested = nested;
                    const double fit = qMin(W / inner->width, H / inner->height);
                    layer.size = QSizeF(inner->width, inner->height) * fit * motionScale;
                }
            } else {
                // Warp Stabilizer and Optical Flow renders stand in for the
                // media once they're in the cache.
                QVector<MediaJob> missing;
                const MediaSource resolved = mediaSource(*state, clip, m_options.backgroundJobs ? &missing : nullptr);
                for (const MediaJob &job : missing)
                    MediaJobs::instance()->request(job);
                stabilizing = resolved.stabilizing;
                QString path = resolved.path;
                mediaPath = path;
                flowFactor = resolved.flowFactor;
                // The display size I know from probing (after pixel aspect and
                // rotation) wins over the decoded picture's, so interpreted
                // pixel aspect and proxies both fit like the original.
                QSize native = MediaInfo::knownDisplaySize(clip.path);
                if (QSize edited; path != clip.path && !imageedit::renderedFor(clip.path, &edited).isEmpty())
                    native = edited;
                if (m_options.useProxies && path == clip.path) {
                    const QString proxy = proxyPathFor(clip.path);
                    if (QFileInfo::exists(proxy))
                        path = proxy;
                }
                VideoDecoder *decoder = forcedOffline(clip.path) ? nullptr : video(decoderKey(sequenceId, clip.id), path);
                double us = pictureTime * 1e6 * state->fpsDen / state->fpsNum * MediaInfo::interpretation(clip.path);
                if (!morphPath.isEmpty()) {
                    // Its k-th of N + 1 pictures sits at k / N seconds and
                    // fills the frame.
                    const int steps = int(qMax<qint64>(1, qMin(clip.transIn, clip.duration)));
                    decoder = video(decoderKey(sequenceId, clip.id) | (qint64(1) << 60), morphPath);
                    us = (std::round(qBound(0.0, edge.morph, 1.0) * steps) + 0.25) * 1e6 / steps;
                    native = QSize(state->width, state->height);
                    flowFactor = 0;
                    mediaPath = morphPath;
                }
                // An Optical Flow file runs at the sequence rate with the speed
                // change baked in; aim half a frame late so the nearest of its
                // frames is the one shown.
                if (flowFactor > 0)
                    us = us / flowFactor + 0.5e6 * state->fpsDen / state->fpsNum;
                const VideoFramePtr picture = decoder && decoder->isOpen() ? (decoder->setDraft(m_options.draft), decoder->frame(std::llround(us))) : nullptr;
                if (picture && flowFactor <= 0 && morphPath.isEmpty()) {
                    shownDecoder = decoder;
                    shownUs = us;
                }
                if (!picture) {
                    layer.kind = Layer::Image;
                    layer.size = QSizeF(W, H) * motionScale;
                    layer.image = offlineImage(clip.path, (layer.size * scale).toSize());
                } else {
                    layer.kind = Layer::Frame;
                    layer.frame = picture;
                    layer.toneMap = toneMapFor(*state);
                    if (!clip.colorClip.isEmpty()) {
                        // Color Management > Sequence Clip overrides.
                        const QVariantMap &cc = clip.colorClip;
                        layer.toneMap.gamutCompress = cc.value("gamutCompress", layer.toneMap.gamutCompress).toBool();
                        layer.toneMap.gain *= float(std::exp2(cc.value("exposure", 0.0).toDouble()));
                        layer.toneMap.highlightSat = float(cc.value("highlightSat", layer.toneMap.highlightSat).toDouble());
                        layer.toneMap.knee = float(cc.value("knee", layer.toneMap.knee).toDouble());
                    }
                    const QSizeF size = native.isValid() ? QSizeF(native) : QSizeF(picture->display);
                    const bool fitClip = clip.fit < 0 ? m_options.fitToFrame : clip.fit == 1;
                    const double fit = fitClip ? qMin(W / size.width(), H / size.height()) : 1.0;
                    layer.size = size * fit * motionScale;
                }
            }
            if (!ok)
                continue;
            if (clip.kind == "media" && clip.holdAt < 0)
                echo(*state, sequenceId, clip, mediaPath, shownFrame, &layer);
            layer.size.setWidth(layer.size.width() * widthScale);

            if (clip.fieldMode > 0 && layer.kind == Layer::Frame) {
                // Field Options: which field leads comes from the file (upper
                // when it doesn't say), swapped by Reverse Field Dominance.
                const bool lower = (MediaInfo::knownFieldOrder(clip.path) == "lower") != clip.reverseFields;
                layer.source.fields = clip.fieldMode == 2 ? 3 : lower ? 2 : 1;
            }
            // Appends an effect's pass over the layer, with `masked`'s mask;
            // points and sizes are in the clip's frame before Motion's
            // scale. Returns where its passes start.
            const auto addLayerPass = [&](const Effect &effect, const Effect &masked) {
                layerfx::Context context;
                context.time = time;
                context.seconds = (frame - clip.start) / state->fps();
                context.frame = QSizeF(layer.size.width() / qMax(1e-6, motionScale * widthScale),
                                       layer.size.height() / qMax(1e-6, motionScale));
                context.scale = scale;
                context.motionScale = motionScale;
                context.clip = &clip;
                context.fps = state->fps();
                context.background = m_options.backgroundJobs;
                const int before = layer.fx.size();
                layerfx::add(layer.fx, effect, context);
                if (effects::hasMask(masked, time)) {
                    layerfx::Pass::Mask mask;
                    layerfx::readMask(masked, time, layer.size, &mask);
                    for (int i = before; i < layer.fx.size(); ++i)
                        layer.fx[i].mask = mask;
                }
                return before;
            };
            QVector<const Effect *> colorStack; // baked into one table after the loop
            std::deque<Effect> measured;        // the auto corrections' curves (fx_auto.cpp)
            std::deque<Effect> sectioned;       // Lumetri with its turned-off sections neutral
            // Color Mode Adjustments with masks of their own (colorMask
            // effects after them) grade as layer passes, each kept to its
            // masks; every Adjustment after the first of those does too, so
            // they stay in order.
            QVector<bool> adjustPass(clip.effects.size(), false);
            for (int i = 0, routed = 0; i < clip.effects.size(); ++i)
                if (clip.effects[i].type == "colorMode" && clip.effects[i].enabled) {
                    if (!routed)
                        for (const int m : effects::adjustmentMasks(clip.effects, i))
                            routed |= clip.effects[m].enabled;
                    adjustPass[i] = routed;
                }
            for (const Effect &stored : clip.effects) {
                if (!stored.enabled || stored.type == "colorMask")
                    continue;
                if (const int at = int(&stored - clip.effects.constData()); adjustPass.value(at)) {
                    QVector<const Effect *> masks;
                    for (const int m : effects::adjustmentMasks(clip.effects, at))
                        masks.append(&clip.effects[m]);
                    layerfx::addColorAdjust(layer.fx, stored, masks, time, layer.size);
                    continue;
                }
                const Effect &effect = stored.type == "lumetri" ? sectioned.emplace_back(lumetri::withSections(stored)) : stored;
                ColorParams &c = layer.color;
                SourceParams &src = layer.source;
                if (lumetri::isColorEffect(effect.type)) {
                    colorStack.append(&effect);
                    c.active = true;
                }
                if (effect.type == "lumetri") {
                    c.active = true;
                    c.exposure += effect.param("exposure", time);
                    c.contrast += effect.param("contrast", time);
                    c.highlights += effect.param("highlights", time);
                    c.shadows += effect.param("shadows", time);
                    c.whites += effect.param("whites", time);
                    c.blacks += effect.param("blacks", time);
                    c.temperature += effect.param("temperature", time);
                    c.tint += effect.param("tint", time);
                    c.saturation = c.saturation * effect.param("saturation", time) / 100;
                    c.vibrance += effect.param("vibrance", time);
                    src.sharpen += effect.param("creativeSharpen", time) / 100;
                    if (const double amount = effect.param("vignetteAmount", time); amount != 0) {
                        c.vignette = float(amount / 3);
                        c.vignetteMid = float(effect.param("vignetteMidpoint", time) / 100);
                        c.vignetteFeather = float(effect.param("vignetteFeather", time) / 100);
                        c.vignetteRound = float(effect.param("vignetteRoundness", time) / 100);
                    }
                } else if (effect.type == "brightness") {
                    c.active = true;
                    c.brightness += effect.param("brightness", time) / 100;
                    c.contrast += effect.param("contrast", time);
                } else if (effect.type == "gamma") {
                    c.active = true;
                    c.gamma *= effect.param("gamma", time) / 10;
                } else if (effects::masksAsStyle(effect.type) && effects::hasMask(effect, time)) {
                    // A masked Sharpen, Unsharp Mask, Mosaic, Noise, Vignette,
                    // Directional Blur or Mirror runs as a pass of its own,
                    // so it changes the picture only inside its mask.
                    StyleOp op;
                    const QString &t = effect.type;
                    if (t == "sharpen") {
                        op.kind = StyleOp::Sharpen;
                        op.p[0] = float(effect.param("amount", time) / 100);
                    } else if (t == "unsharpMask") {
                        op.kind = StyleOp::Unsharp;
                        op.p[0] = float(effect.param("amount", time) / 100);
                        op.p[1] = float(effect.param("radius", time));
                        op.p[2] = float(effect.param("threshold", time) / 255);
                    } else if (t == "mosaic") {
                        op.kind = StyleOp::Mosaic;
                        op.p[0] = float(effect.param("horizontal", time));
                        op.p[1] = float(effect.param("vertical", time));
                    } else if (t == "noise") {
                        op.kind = StyleOp::Noise;
                        op.p[0] = float(effect.param("amount", time) / 100);
                        op.p[1] = effect.param("color", time) >= 0.5 ? 1 : 0;
                        op.p[2] = float(frame % 997);
                    } else if (t == "vignette") {
                        op.kind = StyleOp::Vignette;
                        op.p[0] = float(effect.param("amount", time) / 100);
                        op.p[1] = float(effect.param("midpoint", time) / 100);
                        op.p[2] = float(effect.param("feather", time) / 100);
                    } else if (t == "directionalBlur") {
                        op.kind = StyleOp::DirectionalBlur;
                        const double length = effect.param("length", time);
                        op.p[0] = float(length / qMax(1.0, layer.size.width()));
                        op.p[1] = float(length / qMax(1.0, layer.size.height()));
                        op.p[2] = float(qDegreesToRadians(effect.param("direction", time)));
                    } else {
                        op.kind = StyleOp::Mirror;
                        op.p[0] = float(0.5 + effect.param("x", time) / W);
                        op.p[1] = float(0.5 + effect.param("y", time) / H);
                        op.p[2] = float(qDegreesToRadians(effect.param("angle", time)));
                    }
                    layerfx::readMask(effect, time, layer.size, &op.mask);
                    layer.styles += op;
                } else if (effect.type == "vignette") {
                    c.active = true;
                    c.vignette = effect.param("amount", time) / 100;
                    c.vignetteMid = effect.param("midpoint", time) / 100;
                    c.vignetteFeather = effect.param("feather", time) / 100;
                } else if (effect.type == "bw") {
                    c.active = true;
                    c.bw = qMax(c.bw, float(effect.param("amount", time) / 100));
                } else if (effect.type == "invert") {
                    c.active = true;
                    c.invert = qMax(c.invert, float(effect.param("amount", time) / 100));
                } else if (effect.type == "tint") {
                    c.active = true;
                    c.tintAmount = float(effect.param("amount", time) / 100);
                    c.tintBlack = QColor(effect.strings.value("black").toString());
                    c.tintWhite = QColor(effect.strings.value("white").toString());
                } else if (effect.type == "sharpen") {
                    src.sharpen += effect.param("amount", time) / 100;
                } else if (effect.type == "colorMode" && effect.param("detailOn", time) >= 0.5) {
                    // Color Mode's Detail: Sharpness is the fine edges (a
                    // negative value softens them), Texture the mid-size
                    // detail through a wide unsharp mask.
                    const double sharpness = effect.param("sharpness", time);
                    src.sharpen += float(sharpness > 0 ? sharpness * 0.6 : sharpness * 0.2);
                    if (const double texture = effect.param("texture", time); texture != 0 && src.unsharpAmount == 0) {
                        src.unsharpAmount = float(texture > 0 ? texture * 1.2 : texture * 0.8);
                        src.unsharpRadius = 4;
                        src.unsharpThreshold = 0;
                    }
                } else if (effect.type == "mosaic") {
                    src.mosaicX = effect.param("horizontal", time);
                    src.mosaicY = effect.param("vertical", time);
                } else if (effect.type == "flipH") {
                    src.flipH = !src.flipH;
                } else if (effect.type == "flipV") {
                    src.flipV = !src.flipV;
                } else if (effect.type == "ultraKey") {
                    src.key = true;
                    src.keyColor = QColor(effect.strings.value("color", "#00b140").toString());
                    src.keyTolerance = effect.param("tolerance", time) / 100;
                    src.keySoftness = effect.param("softness", time) / 100;
                    src.keySpill = effect.param("spill", time) / 100;
                } else if (effect.type == "transform") {
                    layer.center += QPointF(effect.param("x", time), effect.param("y", time));
                    layer.size *= effect.param("scale", time) / 100;
                    layer.rotation += effect.param("rotation", time);
                    layer.opacity *= effect.param("opacity", time) / 100;
                } else if (behaviors::handles(effect.type)) {
                    // Behaviors (behaviors.cpp): keyframe-free animation.
                    const behaviors::Change change = behaviors::evaluate(effect, (shownFrame - clip.start) / state->fps(),
                                                                         clip.duration / state->fps());
                    layer.center += change.offset;
                    layer.size *= change.scale;
                    layer.rotation += change.rotation;
                    layer.opacity *= change.opacity;
                } else if (effect.type == "crop") {
                    layer.crop = QMarginsF(effect.param("left", time) / 100, effect.param("top", time) / 100,
                                           effect.param("right", time) / 100, effect.param("bottom", time) / 100);
                } else if ((effect.type == "blur" || effect.type == "fastBlur") && effects::hasMask(effect, time)) {
                    // A masked blur runs as a lens-blur pass of its own, so it
                    // blurs only inside its mask: a disk as wide as the
                    // Gaussian's spread (sigma is a third of Blurriness).
                    Effect lens = effects::make("cameraBlur");
                    const double frameHeight = layer.size.height() / qMax(1e-6, motionScale);
                    lens.params["percent"] = Param{2 * effect.param("blurriness", time) / 3 / qMax(1.0, 0.05 * frameHeight) * 100, {}};
                    addLayerPass(lens, effect);
                } else if (effect.type == "blur") {
                    layer.blur += effect.param("blurriness", time);
                } else if (effect.type == "directionalBlur") {
                    layer.blur += effect.param("length", time);
                    layer.blurAngle = std::fmod(effect.param("direction", time) + 360.0, 180.0);
                } else if (effect.type == "mirror") {
                    src.mirror = true;
                    src.mirrorX = float(0.5 + effect.param("x", time) / W);
                    src.mirrorY = float(0.5 + effect.param("y", time) / H);
                    src.mirrorAngle = float(qDegreesToRadians(effect.param("angle", time)));
                } else if (effect.type == "noise") {
                    src.noise = float(effect.param("amount", time) / 100);
                    src.noiseColor = effect.param("color", time) >= 0.5;
                    src.noiseSeed = float(frame % 997);
                } else if (stylize::handles(effect.type)) {
                    // Stylize, Transition and older effects: passes over the
                    // picture after its grade (fx_stylize.cpp). A few read
                    // another track's picture, built here like a track matte.
                    int mapTrack = 0;
                    QVector<StyleOp> ops = stylize::make(effect, time, frame, state->fps(),
                                                         layer.size / qMax(1e-6, motionScale), &mapTrack);
                    if (mapTrack > 0 && !ops.isEmpty()) {
                        for (int i = 0, seen = 0; i < state->tracks.size(); ++i)
                            if (state->tracks[i].video && ++seen == mapTrack && i != clip.track) {
                                auto map = std::make_shared<FrameLayers>();
                                map->transparent = true;
                                build(set, sequenceId, frame, scale, depth + 1, map.get(), i, true);
                                ops.first().map = map;
                            }
                        if (!ops.first().map) {
                            if (ops.first().kind == StyleOp::GradientWipe)
                                ops.first().p[3] = 0; // its own picture, then
                            else
                                ops.clear();
                        }
                    }
                    if (effects::hasMask(effect, time)) {
                        layerfx::Pass::Mask mask;
                        layerfx::readMask(effect, time, layer.size, &mask);
                        for (StyleOp &op : ops)
                            op.mask = mask;
                    }
                    layer.styles += ops;
                } else if (autofx::handles(effect.type)) {
                    // Auto Color, Contrast and Levels, Equalize and
                    // Shadow/Highlight read this picture, then grade it with
                    // curves in the color table.
                    Effect curves;
                    if (autofx::curves(effect, time, layer, &curves)) {
                        measured.push_back(curves);
                        colorStack.append(&measured.back());
                        c.active = true;
                    }
                } else if (effect.type == "paintBucket") {
                    // A flood fill of this picture (fx_auto.cpp), painted on
                    // as a stylize pass.
                    if (StyleOp fill; autofx::paintBucket(effect, time, layer, layer.size / qMax(1e-6, motionScale), &fill))
                        layer.styles.append(fill);
                } else if (effect.type == "autoReframe") {
                    // Fill the frame and follow the action (fx_reframe.cpp).
                    reframe::apply(effect, time, state->fps(), clip.kind == "media" ? mediaPath : QString(), QSizeF(W, H),
                                   m_options.backgroundJobs, &layer);
                } else if (effect.type == "fastBlur") {
                    // Fast Blur is Gaussian Blur with a choice of direction.
                    layer.blur += effect.param("blurriness", time);
                    if (const int dimensions = int(effect.param("dimensions", time)); dimensions > 0)
                        layer.blurAngle = dimensions == 1 ? 0 : 90;
                } else if (effect.type == "lensDistortion") {
                    src.lens = float(effect.param("curvature", time) / 100);
                } else if (effect.type == "unsharpMask") {
                    src.unsharpAmount = float(effect.param("amount", time) / 100);
                    src.unsharpRadius = float(effect.param("radius", time));
                    src.unsharpThreshold = float(effect.param("threshold", time) / 255);
                } else if (layerfx::handles(effect.type)) {
                    // Effects with a pass of their own over the layer.
                    const int before = addLayerPass(effect, effect);
                    if (const int number = layerfx::inputTrack(effect, time); number > 0 && layer.fx.size() > before)
                        for (int i = 0, seen = 0; i < state->tracks.size(); ++i)
                            if (state->tracks[i].video && ++seen == number) {
                                auto input = std::make_shared<FrameLayers>();
                                input->transparent = true;
                                build(set, sequenceId, frame, scale, depth + 1, input.get(), i, true);
                                layer.fx.last().input = input;
                                break;
                            }
                }
            }
            // Motion's Anti-flicker Filter: a slight vertical blur, as
            // Premiere softens thin lines that flicker on interlaced
            // displays; only where no other blur is on the layer.
            if (const double flicker = clip.param("motion", "antiFlicker", time, 0); flicker > 0 && layer.blur <= 0.5) {
                layer.blur = 0.6 + 1.4 * flicker;
                layer.blurAngle = 90;
            }
            // The numbers and the stack's table, with the input LUT folded in.
            const auto finishColor = [&](ColorParams c, const QVector<const Effect *> &stack) {
            if (auto lut = lumetri::bakeStack(stack, time))
                c.lut = lut;
            // Input LUT: Lumetri's Basic Correction one, or the source
            // clip's from Color Management. It runs first, so the numbers
            // the shader would apply ahead of the table go into it too.
            {
                QString inputLut;
                for (const Effect &effect : clip.effects)
                    if (effect.type == "lumetri" && effect.enabled && !effect.strings.value("inputLut").toString().isEmpty()
                        && effect.param("basicOn", time) >= 0.5) {
                        inputLut = effect.strings.value("inputLut").toString();
                        break;
                    }
                if (inputLut.isEmpty() && clip.kind == "media")
                    inputLut = colorpipe::inputLut(mediaPath);
                if (!inputLut.isEmpty()) {
                    const ColorParams numbers = c;
                    const QString key = QString("%1,%2,%3,%4,%5,%6,%7,%8,%9,%10,%11,%12,%13,%14,%15,%16,%17,%18,%19")
                                            .arg(numbers.exposure).arg(numbers.contrast).arg(numbers.highlights).arg(numbers.shadows)
                                            .arg(numbers.whites).arg(numbers.blacks).arg(numbers.temperature).arg(numbers.tint)
                                            .arg(numbers.saturation).arg(numbers.vibrance).arg(numbers.bw).arg(numbers.invert)
                                            .arg(numbers.tintAmount).arg(numbers.tintBlack.name()).arg(numbers.tintWhite.name())
                                            .arg(numbers.brightness).arg(numbers.gamma).arg(numbers.active).arg(QString());
                    auto combined = lumetri::bakeWithInput(inputLut, [numbers](float &r, float &g, float &b) {
                        if (numbers.active)
                            gradeColor(r, g, b, numbers);
                    }, key, numbers.lut);
                    if (combined && combined != numbers.lut) {
                        ColorParams neutral;
                        neutral.active = true;
                        neutral.vignette = numbers.vignette;
                        neutral.vignetteMid = numbers.vignetteMid;
                        neutral.vignetteFeather = numbers.vignetteFeather;
                        neutral.vignetteRound = numbers.vignetteRound;
                        neutral.lut = combined;
                        c = neutral;
                    }
                }
            }
            return c;
            };
            const ColorParams numbers = layer.color;
            layer.color = finishColor(numbers, colorStack);
            // HSL Secondary > Refine (Denoise, Blur) works on the key as a
            // picture: the grade without the secondary and the key alone,
            // so the layer can be mixed by a smoothed matte (refineKey()).
            layer.keyRefine = {};
            for (int i = 0; i < colorStack.size(); ++i) {
                const Effect &e = *colorStack[i];
                if (e.type != "lumetri" || e.param("hslOn", time) < 0.5)
                    continue;
                const float denoise = float(e.param("hslDenoise", time)), blurAmount = float(e.param("hslBlur", time));
                if (denoise <= 0 && blurAmount <= 0)
                    break;
                Effect &without = sectioned.emplace_back(e), &inside = sectioned.emplace_back(e), &keyOnly = sectioned.emplace_back(e);
                without.params["hslOn"] = Param{0, {}};
                inside.params["hslForceKey"] = Param{1, {}};
                inside.params["hslPreview"] = Param{0, {}};
                keyOnly.params["hslPreview"] = Param{3, {}};
                QVector<const Effect *> withoutStack = colorStack, insideStack = colorStack, keyStack = colorStack.mid(0, i + 1);
                withoutStack[i] = &without;
                insideStack[i] = &inside;
                keyStack[i] = &keyOnly;
                ColorParams keyNumbers = numbers;
                keyNumbers.vignette = 0;
                layer.keyRefine.active = true;
                layer.keyRefine.without = finishColor(numbers, withoutStack);
                layer.keyRefine.inside = finishColor(numbers, insideStack);
                layer.keyRefine.preview = int(std::lround(e.param("hslPreview", time)));
                layer.keyRefine.key = finishColor(keyNumbers, keyStack);
                layer.keyRefine.denoise = std::clamp(denoise / 100, 0.0f, 1.0f);
                layer.keyRefine.blur = std::clamp(blurAmount / 100, 0.0f, 1.0f);
                break;
            }
            // A masked Lumetri or color effect keeps the grade to its mask
            // (the first one masked: the stack is graded as one). Adjustments
            // drawn as passes keep to their own masks.
            for (const Effect &effect : clip.effects)
                if (effects::gradesColor(effect.type) && effect.enabled && effects::hasMask(effect, time)
                    && !adjustPass.value(int(&effect - clip.effects.constData()))) {
                    layerfx::readMask(effect, time, layer.size, &layer.colorMask);
                    break;
                }
            applyOpenFx(layer, clip, time, state->fps());
            if (layer.keyRefine.active)
                refineKey(layer);
            if (const Effect *op = clip.effect("opacity"); op && op->enabled && effects::hasMask(*op, time)) {
                layerfx::Pass::Mask mask;
                layerfx::readMask(*op, time, layer.size, &mask);
                layer.maskShape = mask.shape;
                layer.maskRect = mask.rect;
                layer.maskFeather = mask.feather;
                layer.maskExpansion = mask.expansion;
                layer.maskInvert = mask.invert;
                layer.maskOpacity = std::clamp(mask.opacity, 0.0, 1.0);
                layer.maskRotation = mask.rotation;
                layer.maskPoints = mask.points;
                layer.maskMore = std::move(mask.more);
            }
            layer.size *= edge.zoom;
            if (const int matteTrack = matteTrackOf(clip, time); matteTrack >= 0) {
                const Effect *key = clip.effect("trackMatte");
                auto matte = std::make_shared<FrameLayers>();
                matte->transparent = true;
                build(set, sequenceId, frame, scale, depth + 1, matte.get(), matteTrack, true);
                layer.matte = matte;
                layer.matteLuma = key->param("composite", time) >= 0.5;
                layer.matteInvert = key->param("reverse", time) >= 0.5;
            }
            // Motion blur (motionblur.cpp): where the layer stands across the
            // shutter, so its shadow and the layer blur alike.
            parenting::apply(parenting::delta(*state, clip, shownFrame), &layer);
            // A color matte with a stylize pass (Grain, Noise HLS...) needs
            // pixels for the pass to work on.
            if (layer.kind == Layer::Solid && !layer.styles.isEmpty()) {
                QImage fill((layer.size * scale).toSize().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
                fill.fill(layer.solid);
                layer.kind = Layer::Image;
                layer.image = fill;
            }
            motionblur::apply(*state, clip, shownFrame, time, scale, m_options.motionBlurCap, &layer);
            // Screen recording effects (screenfx.cpp): the canvas and bubble
            // shape the layer here; the cursor, zoom and keystrokes follow below.
            const int screenFirst = int(out->layers.size());
            screenfx::beforeLayer(*state, clip, time, frame, QSizeF(W, H), scale, m_options.backgroundJobs, layer, &out->layers);
            bool shadowOnly = false;
            if (const Effect *shadow = clip.effect("dropShadow"); shadow && shadow->enabled && layer.opacity > 0.001
                && layer.kind != Layer::Solid) {
                // Drop Shadow: the layer's shape in the shadow color, moved
                // along the direction (0 is up, clockwise) and softened, under
                // the layer. Distance and softness scale with Motion's Scale.
                Layer silhouette = layer;
                const double angle = qDegreesToRadians(shadow->param("direction", time));
                const double distance = shadow->param("distance", time) * motionScale;
                const double softness = shadow->param("softness", time) * motionScale;
                silhouette.silhouette = true;
                silhouette.silhouetteColor = QColor(shadow->strings.value("color", "#000000").toString());
                silhouette.opacity = layer.opacity * shadow->param("opacity", time) / 100;
                silhouette.center += QPointF(std::sin(angle), -std::cos(angle)) * distance;
                silhouette.blur = layer.blur + softness;
                silhouette.blurAngle = -1;
                silhouette.pad = silhouette.blur;
                silhouette.color = ColorParams();
                if (silhouette.opacity > 0.001)
                    out->layers.append(silhouette);
                shadowOnly = shadow->param("shadowOnly", time) >= 0.5;
            }
            shadowOnly = radialShadow(clip, time, motionScale, layer, QSizeF(W, H), &out->layers) || shadowOnly;
            if (layer.opacity > 0.001 && !shadowOnly) {
                out->layers.append(layer);
                // Frame Blending: a speed change lands between source
                // frames; lay the next one over at the fraction it's due.
                // Optical Flow blends too until its render is ready.
                // Shutter Emulation: source frames come faster than the
                // sequence's (120 fps in 24, or a speed-up); the ones the
                // shutter would have stayed open for are averaged, each laid
                // over at 1/k so all count the same, as a camera at that
                // shutter angle would have caught the motion.
                const int shutterFrames = clip.interpolation == 3 && clip.holdAt < 0 && shownDecoder && shownUs >= 0
                                              && layer.kind == Layer::Frame && layer.frame
                                              // Interpret Footage (120 played as 24) slows it: count by the rate it plays at.
                                              ? shutterSamples(MediaInfo::knownFps(clip.path) * MediaInfo::interpretation(clip.path),
                                                               state->fps(), std::abs(clip.speed), state->settings.shutterAngle)
                                              : 1;
                if (shutterFrames > 1) {
                    const double step = 1e6 / MediaInfo::knownFps(clip.path) * (clip.reverse ? -1 : 1);
                    for (int k = 1; k < shutterFrames; ++k) {
                        const qint64 at = std::llround(shownUs + k * step);
                        if (at < 0)
                            break;
                        const VideoFramePtr picture = shownDecoder->frame(at);
                        if (!picture)
                            break;
                        Layer sample = layer;
                        sample.frame = picture;
                        sample.opacity = layer.opacity / (k + 1);
                        out->layers.append(sample);
                    }
                } else if (clip.interpolation >= 1 && clip.holdAt < 0 && flowFactor <= 0 && clip.kind == "media" && layer.kind == Layer::Frame
                    && layer.frame && std::abs(clip.speed - 1) > 1e-6) {
                    const double whole = std::floor(time), fraction = time - whole;
                    if (fraction > 0.02 && fraction < 0.98) {
                        VideoDecoder *second = video(decoderKey(sequenceId, clip.id) | (qint64(1) << 61), mediaPath);
                        const double next = clip.reverse ? whole : whole + 1;
                        const qint64 us = std::llround(next * 1e6 * state->fpsDen / state->fpsNum * MediaInfo::interpretation(clip.path));
                        if (const VideoFramePtr picture = second->isOpen() ? (second->setDraft(m_options.draft), second->frame(us)) : nullptr) {
                            Layer blended = layer;
                            blended.frame = picture;
                            blended.opacity = layer.opacity * (clip.reverse ? 1 - fraction : fraction);
                            out->layers.append(blended);
                        }
                    }
                }
            }
            if (layer.opacity > 0.001)
                burnIns(*state, clip, shownFrame, time, scale, layer, &out->layers);
            screenfx::afterLayer(*state, clip, time, frame, QSizeF(W, H), scale, m_options.backgroundJobs, layer, screenFirst, &out->layers);
            if (!morphWaiting.isEmpty() && stabilizing.isEmpty()) {
                Layer note;
                note.kind = Layer::Image;
                note.image = banner(QObject::tr("Analyzing in background"), (QSizeF(W, H) * scale).toSize());
                note.size = QSizeF(W, H);
                note.center = QPointF(W / 2, H / 2);
                out->layers.append(note);
            }
            if (!stabilizing.isEmpty() && m_options.backgroundJobs) {
                // Premiere's banner over a clip Warp Stabilizer is still working on.
                const int step = MediaJobs::instance()->state(stabilizing);
                Layer note;
                note.kind = Layer::Image;
                note.image = banner(step >= 2 ? QObject::tr("Stabilizing (step 2 of 2)")
                                              : QObject::tr("Analyzing in background (step 1 of 2)"),
                                    (QSizeF(W, H) * scale).toSize());
                note.size = QSizeF(W, H);
                note.center = QPointF(W / 2, H / 2);
                out->layers.append(note);
            }
            if (edge.dip > 0.001) {
                Layer dip;
                dip.kind = Layer::Solid;
                dip.solid = edge.dipColor;
                dip.opacity = qBound(0.0, edge.dip, 1.0);
                dip.size = QSizeF(W, H);
                dip.center = QPointF(W / 2, H / 2);
                out->layers.append(dip);
            }
        }
        transitions::pairLayers(*state, double(frame), starts, out);
    }
}

// ---- Audio ------------------------------------------------------------------------

namespace {
// What a Time Remapping curve is, for caching what depends on it.
quint64 remapKey(const Param &speed)
{
    quint64 key = qHash(speed.value);
    for (const Keyframe &k : speed.keys)
        key = key * 1099511628211ull ^ qHash(k.time) ^ (qHash(k.value) << 1) ^ (quint64(k.interpolation) << 3);
    return key;
}
}

void Compositor::mixAudio(const TimelineState &state, qint64 startSample, int frames, float *out)
{
    SequenceSet set;
    set.root = 0;
    set.sequences.insert(0, state);
    mixAudio(set, startSample, frames, out);
}

int Compositor::mixChannels(const SequenceSettings &settings)
{
    if (settings.audioMix == QLatin1String("5.1"))
        return 6;
    if (settings.audioMix == QLatin1String("multichannel"))
        return std::clamp(settings.audioChannels, 2, 32);
    return 2;
}

void Compositor::mixAudio(const SequenceSet &set, qint64 startSample, int frames, float *out, QVector<float> *trackPeaks, int channels)
{
    const TimelineState *root = set.find(set.root);
    const int mixCh = root ? mixChannels(root->settings) : 2;
    if (const int rate = root ? root->sampleRate() : TimelineState::defaultSampleRate; rate != m_rate) {
        m_rate = rate;
        m_audio.clear();
        m_audioFx.clear();
        m_frozen.clear();
        m_lfeState.clear();
    }
    channels = std::clamp(channels, 1, 32);
    m_masterChannels = mixCh;
    m_masterPeaks.fill(0.0f);
    // Rendered audio previews play where they're current (Preferences >
    // Audio > Render audio when rendering video); they hold the stereo mix.
    if (mixCh == 2 && channels == 2 && m_options.usePreviews
        && AudioPreviews::instance()->read(set.root, startSample, frames, out, trackPeaks))
        return;
    ++m_tick;
    const auto notePeaks = [&](const float *mixed) {
        const int n = std::min(mixCh, int(m_masterPeaks.size()));
        for (int i = 0; i < frames; ++i)
            for (int c = 0; c < n; ++c)
                m_masterPeaks[size_t(c)] = std::max(m_masterPeaks[size_t(c)], std::abs(mixed[size_t(i) * mixCh + c]));
    };
    if (mixCh == channels) {
        mix(set, set.root, startSample, frames, out, trackPeaks, 0, mixCh);
        if (mixCh > 2)
            notePeaks(out);
    } else {
        std::vector<float> wide(size_t(frames) * mixCh);
        mix(set, set.root, startSample, frames, wide.data(), trackPeaks, 0, mixCh);
        notePeaks(wide.data());
        std::fill(out, out + size_t(frames) * channels, 0.0f);
        constexpr float k = 0.70710678f;
        for (int i = 0; i < frames; ++i) {
            const float *in = wide.data() + size_t(i) * mixCh;
            float l = in[0], r = mixCh > 1 ? in[1] : in[0];
            if (mixCh == 6) {
                // ITU-R BS.775 fold-down: center and surrounds at -3 dB, no LFE.
                l += k * (in[2] + in[4]);
                r += k * (in[2] + in[5]);
            } else {
                for (int c = 2; c < mixCh; ++c)
                    (c % 2 ? r : l) += k * in[c];
            }
            float *o = out + size_t(i) * channels;
            if (channels == 1) {
                o[0] = 0.5f * (l + r);
            } else if (mixCh == 2) {
                // A stereo mix asked for more channels: on the first two.
                o[0] = l;
                o[1] = r;
            } else if (channels == 2) {
                o[0] = l;
                o[1] = r;
            } else {
                for (int c = 0; c < std::min(channels, mixCh); ++c)
                    o[c] = in[c];
            }
        }
    }
    for (int i = 0; i < frames * channels; ++i)
        out[i] = std::clamp(out[i], -1.0f, 1.0f);
    trim(m_tick > 4 ? m_tick - 4 : 0);
}

void Compositor::readClipAudio(const SequenceSet &set, int sequenceId, const TimelineState &state, const Clip &clip,
                               double sourceSample, int frames, float *out, int depth)
{
    std::fill(out, out + size_t(frames) * 2, 0.0f);
    if (clip.kind == "sequence") {
        if (clip.sequenceId != sequenceId)
            mix(set, clip.sequenceId, std::llround(sourceSample), frames, out, nullptr, depth + 1);
        return;
    }
    if (clip.kind == "leader") {
        // Cue blips, a frame of 1 kHz each: the 2-pop two seconds before
        // the end, and as the leader's settings ask, one on its last frame
        // and one at the start of every counted second.
        const double rate = m_rate;
        const double frameSamples = rate * state.fpsDen / state.fpsNum;
        const double end = (clip.in + clip.duration) * frameSamples;
        const double pop = end - 2 * rate;
        QVector<double> blips;
        if (clip.item.value("cueBlipOn2", true).toBool())
            blips.append(pop);
        if (clip.item.value("cueBlipOnOut", false).toBool())
            blips.append(end - frameSamples);
        if (clip.item.value("cueBlipAllSeconds", false).toBool())
            for (int n = 3; n <= 8; ++n)
                if (pop - (n - 2) * rate >= 0)
                    blips.append(pop - (n - 2) * rate);
        for (int i = 0; i < frames; ++i) {
            const double at = sourceSample + i;
            for (const double start : std::as_const(blips))
                if (at >= start && at < start + frameSamples) {
                    const float v = float(0.5 * std::sin(2 * M_PI * 1000 * at / rate));
                    out[i * 2] = out[i * 2 + 1] = v;
                    break;
                }
        }
        return;
    }
    if (clip.kind == "bars" || clip.kind == "hdBars") {
        // 1 kHz reference tone.
        for (int i = 0; i < frames; ++i) {
            const float v = float(std::sin(2 * M_PI * 1000 * (sourceSample + i) / m_rate));
            out[i * 2] = out[i * 2 + 1] = v;
        }
        return;
    }
    if (clip.kind != "media" || forcedOffline(clip.path))
        return;
    AudioDecoder *decoder = audio(decoderKey(sequenceId, clip.id), clip.path);
    // A clip broken out of multichannel media hears one source channel.
    if (clip.channels >= Clip::PairChannel)
        decoder->setPick(2 * (clip.channels - Clip::PairChannel), 2 * (clip.channels - Clip::PairChannel) + 1);
    else
        decoder->setPick(clip.channels >= Clip::PickChannel ? clip.channels - Clip::PickChannel : -1);
    decoder->setSurround(clip.channels == Clip::Surround51);
    if (decoder->isOpen())
    {
        // Interpreted footage plays its sound at the same new speed.
        const double ratio = MediaInfo::interpretation(clip.path);
        if (std::abs(ratio - 1) < 1e-6) {
            decoder->read(std::llround(sourceSample), frames, out);
        } else {
            const int need = int(std::ceil(frames * ratio)) + 2;
            std::vector<float> raw(size_t(need) * 2);
            decoder->read(std::llround(sourceSample * ratio), need, raw.data());
            for (int i = 0; i < frames; ++i) {
                const double at = i * ratio;
                const int a = std::min(int(at), need - 1), b = std::min(a + 1, need - 1);
                const float f = float(at - a);
                out[i * 2] = raw[size_t(a) * 2] * (1 - f) + raw[size_t(b) * 2] * f;
                out[i * 2 + 1] = raw[size_t(a) * 2 + 1] * (1 - f) + raw[size_t(b) * 2 + 1] * f;
            }
        }
    }
    Q_UNUSED(state)
}

void Compositor::mix(const SequenceSet &set, int sequenceId, qint64 startSample, int frames, float *out,
                     QVector<float> *trackPeaks, int depth, int outChannels)
{
    const int outCh = std::clamp(outChannels, 2, 32);
    std::fill(out, out + size_t(frames) * outCh, 0.0f);
    const TimelineState *state = set.find(sequenceId);
    if (!state || frames <= 0 || depth > 6)
        return;
    if (trackPeaks)
        trackPeaks->fill(0.0f, state->tracks.size());

    bool anySolo = false;
    for (const Track &track : state->tracks)
        anySolo |= !track.video && track.solo;

    std::vector<float> source;
    std::vector<float> scratch(size_t(frames) * 2);
    std::vector<std::vector<float>> buses(state->tracks.size());
    // 5.1 and Adaptive tracks in a 5.1 or Multichannel mix: a bus as wide
    // as the mix, fed every source channel.
    std::vector<std::vector<float>> wide(state->tracks.size());
    const double samplesPerFrame = double(m_rate) * state->fpsDen / state->fpsNum;
    const QString &law = state->settings.panLaw;
    const int panLaw = law == QLatin1String("-3") ? 1 : law == QLatin1String("-4.5") ? 2 : law == QLatin1String("-6") ? 3 : 0;
    const qint64 endSample = startSample + frames;
    // Plugin delay compensation: a track whose inserts delay the sound by
    // L samples has its clips mixed L samples ahead, so what comes out of
    // the inserts lines up with the picture (stereo buses).
    std::vector<int> trackShift(state->tracks.size(), 0);
    if (outCh <= 2)
        for (int t = 0; t < int(state->tracks.size()); ++t)
            if (!state->tracks[t].video)
                trackShift[size_t(t)] = state->tracks[t].frozen.isEmpty() ? AudioFx::latency(state->tracks[t].effects, startSample / samplesPerFrame, m_rate) : 0;

    for (const Clip &stored : state->clips) {
        const Track &track = state->tracks[stored.track];
        if (track.video || track.muted || (anySolo && !track.solo) || !stored.enabled || !track.frozen.isEmpty())
            continue;
        Clip masterScratch;
        const Clip &clip = state->withMasterEffects(stored, masterScratch);
        const ClipSpan span = clipSpan(*state, clip);
        qint64 spanFrom = toSamples(*state, span.from), spanTo = toSamples(*state, span.to);
        // Sample-accurate edges, where no transition spans the edge.
        if (clip.headSec >= 0 || clip.tailSec >= 0) {
            const auto [head, tail] = clip.audioEdges(state->fps());
            if (span.from == clip.start && head > double(clip.start))
                spanFrom = std::llround(head * samplesPerFrame);
            if (span.to == clip.end() && tail < double(clip.end()))
                spanTo = std::llround(tail * samplesPerFrame);
        }
        const bool wideClip = outCh > 2 && (track.kind == QLatin1String("5.1") || track.kind == QLatin1String("adaptive"))
                              && clip.kind == "media" && !forcedOffline(clip.path);
        // The clip's own effects' delay: its audio is read that far ahead,
        // and its effects start that early, so nothing at its head is lost.
        const int clipLatency = wideClip ? 0 : AudioFx::latency(clip.effects, clip.sourceAt(span.from), m_rate);
        const qint64 shift = wideClip ? 0 : trackShift[size_t(clip.track)];
        const qint64 windowStart = startSample + shift, windowEnd = endSample + shift;
        // Reverbs and delays among its effects ring on past its end (fed
        // silence), as when the sound was printed with its tail.
        const int clipTail = wideClip ? 0 : AudioFx::tail(clip.effects, clip.sourceAt(span.to), m_rate);
        const qint64 from = qMax(windowStart, spanFrom - clipLatency);
        const qint64 to = qMin(windowEnd, spanTo + clipTail);
        if (to <= from)
            continue;
        const int count = int(to - from);
        const qint64 readFrom = from + clipLatency; // where the input is, in sequence samples

        // Where the clip's audio starts, in source samples, and how fast it runs.
        const double firstFrame = readFrom / samplesPerFrame;
        const double sourceStart = clip.reverse ? (clip.in + (clip.end() - firstFrame) * clip.speed) * samplesPerFrame
                                                : clip.sourceAt(firstFrame) * samplesPerFrame;
        if (wideClip) {
            // Every channel of the media: 5.1 as L, R, C, LFE, Ls, Rs; an
            // Adaptive track's source channels in order, through its routes.
            const bool adaptive = track.kind == QLatin1String("adaptive");
            const int srcCh = adaptive ? std::clamp(track.routes.isEmpty() ? outCh : int(track.routes.size()), 1, 32) : 6;
            AudioDecoder *decoder = audio(decoderKey(sequenceId, clip.id) ^ (qint64(adaptive ? 0x5a : 0x51) << 48), clip.path, srcCh, adaptive);
            decoder->setSurround(clip.channels == Clip::Surround51);
            std::vector<float> multi(size_t(count) * srcCh);
            if (decoder->isOpen()) {
                if (std::abs(clip.speed - 1) < 1e-9 && !clip.reverse) {
                    decoder->read(std::llround(sourceStart), count, multi.data());
                } else {
                    const int need = int(std::ceil(count * clip.speed)) + 2;
                    std::vector<float> raw(size_t(need) * srcCh);
                    decoder->read(std::llround(clip.reverse ? sourceStart - need + 1 : sourceStart), need, raw.data());
                    for (int i = 0; i < count; ++i) {
                        const double position = clip.reverse ? (need - 1) - i * clip.speed : i * clip.speed;
                        const int a = qBound(0, int(position), need - 1), b = qMin(a + 1, need - 1);
                        const float f = float(position - a);
                        for (int c = 0; c < srcCh; ++c)
                            multi[size_t(i) * srcCh + c] = raw[size_t(a) * srcCh + c] * (1 - f) + raw[size_t(b) * srcCh + c] * f;
                    }
                }
            }
            // The clip's effects, on all its channels where they can.
            bool clipFx = false;
            for (const Effect &effect : clip.effects)
                clipFx |= effect.enabled && effect.type != "volume" && effect.type != "panner" && effect.type != "gain"
                          && effect.type != "channelGain";
            if (clipFx && srcCh >= 2) {
                FxEntry &entry = m_audioFx[decoderKey(sequenceId, clip.id) ^ (qint64(0x77) << 48)];
                if (!entry.fx) {
                    entry.fx = std::make_unique<AudioFx>();
                    if (depth == 0)
                        entry.fx->setTag(QStringLiteral("c%1").arg(clip.id));
                }
                if (entry.nextSample != from)
                    entry.fx->reset();
                entry.fx->processWide(clip.effects, clip.sourceAt(from / samplesPerFrame), multi.data(), count, srcCh, m_rate);
                entry.nextSample = to;
            }
            std::vector<float> &bus = wide[clip.track];
            if (bus.empty())
                bus.assign(size_t(frames) * outCh, 0.0f);
            float *target = bus.data() + (from - startSample) * outCh;
            // Gain at a sample of the chunk; ramped between 64-sample
            // points so automation and fades never step (zipper).
            auto gainAt = [&](int at) {
                const double frame = (from + at) / samplesPerFrame;
                const double time = clip.sourceAt(frame);
                const bool bypass = clip.param("volume", "bypass", time, 0) >= 0.5;
                double gain = (bypass ? 1.0 : dbToGain(clip.param("volume", "level", time, 0))) * edgeState(*state, clip, frame, true).opacity;
                for (const Effect &effect : clip.effects)
                    if (effect.enabled && effect.type == "gain")
                        gain *= dbToGain(effect.param("gain", time));
                return gain;
            };
            double gainStart = gainAt(0);
            for (int i = 0; i < count; i += 64) {
                const int end = qMin(count, i + 64);
                const double gainEnd = gainAt(end);
                const double slope = (gainEnd - gainStart) / (end - i);
                for (int c = 0; c < srcCh; ++c) {
                    const int o = adaptive ? (c < track.routes.size() ? track.routes[c] : (c < outCh ? c : -1)) : (c < outCh ? c : -1);
                    if (o < 0 || o >= outCh)
                        continue;
                    for (int j = i; j < end; ++j)
                        target[size_t(j) * outCh + o] += float(multi[size_t(j) * srcCh + c] * (gainStart + slope * (j - i)));
                }
                gainStart = gainEnd;
            }
            continue;
        }
        // Time Remapping is the picture's (as in Premiere); asked to keep
        // its pitch (Maintain Audio Pitch on the audio), linked audio follows
        // its picture's remap too, through the grains below.
        const Clip *remapped = nullptr;
        if (clip.maintainPitch && clip.link != 0 && !clip.reverse)
            for (const Clip &other : state->clips)
                if (other.link == clip.link && other.video && other.start == clip.start && other.remap()) {
                    remapped = &other;
                    break;
                }
        if (std::abs(clip.speed - 1) < 1e-9 && !clip.reverse && !remapped) {
            readClipAudio(set, sequenceId, *state, clip, sourceStart, count, scratch.data(), depth);
        } else if (clip.maintainPitch && !clip.reverse) {
            // Maintain Audio Pitch: overlap-add of Hann-windowed grains.
            // Grains sit on a fixed grid of the clip's own timeline samples,
            // each reading the source where the clip is at that moment, so
            // the sound keeps its pitch, and chunks join seamlessly because
            // every call agrees on the grid. The Rendered qualities line each
            // grain up with the sound running on from the grain before it
            // (the best cross-correlation within a search window), which
            // keeps phases together; Monophonic uses short grains for one
            // voice, Polyphonic long ones for music.
            const int quality = clip.stretchQuality;
            const bool percussive = clip.stretchMode == 2;
            const int kGrain = quality == 0 || percussive ? 2048 : clip.stretchMode == 1 ? 1024 : 4096;
            const int kHop = kGrain / 2;
            const int search = quality == 0 ? 0 : quality == 1 ? kGrain / 4 : kGrain / 2;
            const int stride = quality == 2 ? 1 : 2;
            const int compare = std::min(kHop, 1024); // samples correlated
            std::fill(scratch.begin(), scratch.begin() + size_t(count) * 2, 0.0f);
            const qint64 origin = toSamples(*state, clip.start);
            const qint64 relFrom = readFrom - origin, relTo = readFrom + count - origin;
            auto floorDiv = [](qint64 a, qint64 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
            source.resize(size_t(kGrain) * 2);
            std::vector<float> window, reference;
            auto sourceAtGrain = [&](qint64 grainStart) {
                const double frame = clip.start + double(grainStart) / samplesPerFrame;
                if (remapped) // the picture's source frame, moved to the audio's own In
                    return (remapped->sourceAt(frame) - remapped->in + clip.in) * samplesPerFrame;
                return clip.sourceAt(frame) * samplesPerFrame;
            };
            // Grain j lines up with what grain j - 1 (as shifted) plays next:
            // a chain, restarted unshifted every kAnchor grains so a jump
            // into the clip works out only a few.
            constexpr qint64 kAnchor = 48;
            const quint64 stretchKey = qHash(QByteArray::number(clip.id) + ':' + QByteArray::number(clip.speed, 'g', 12) + ':'
                                             + QByteArray::number(clip.in) + ':' + QByteArray::number(clip.start) + ':'
                                             + QByteArray::number(quality * 2 + clip.stretchMode) + ':'
                                             + QByteArray::number(qHash(clip.path)) + ':'
                                             + QByteArray::number(remapped ? remapKey(*remapped->remap()) : 0));
            auto bestShift = [&](qint64 j, int previous) {
                const double next = sourceAtGrain((j - 1) * kHop) + previous + kHop;
                const double at = sourceAtGrain(j * kHop);
                reference.resize(size_t(compare) * 2);
                window.resize(size_t(compare + 2 * search) * 2);
                readClipAudio(set, sequenceId, *state, clip, next, compare, reference.data(), depth);
                readClipAudio(set, sequenceId, *state, clip, at - search, compare + 2 * search, window.data(), depth);
                double best = -1e30;
                int shift = 0;
                for (int d = 0; d <= 2 * search; d += stride) {
                    double sum = 0, energy = 1e-9;
                    for (int i = 0; i < compare; i += 2) {
                        const float w = window[size_t(d + i) * 2] + window[size_t(d + i) * 2 + 1];
                        sum += w * (reference[size_t(i) * 2] + reference[size_t(i) * 2 + 1]);
                        energy += w * w;
                    }
                    const double score = sum / std::sqrt(energy);
                    if (score > best) {
                        best = score;
                        shift = d - search;
                    }
                }
                return shift;
            };
            auto shiftFor = [&](qint64 k) {
                if (search == 0 || k <= 0)
                    return 0;
                if (m_stretchShifts.size() > 200000)
                    m_stretchShifts.clear();
                const qint64 anchor = k - k % kAnchor;
                int shift = 0;
                for (qint64 j = anchor + 1; j <= k; ++j) {
                    const quint64 key = stretchKey ^ (quint64(j) * 0x9E3779B97F4A7C15ull);
                    const auto found = m_stretchShifts.constFind(key);
                    if (found != m_stretchShifts.constEnd()) {
                        shift = found.value();
                        continue;
                    }
                    shift = bestShift(j, shift);
                    m_stretchShifts.insert(key, shift);
                }
                return shift;
            };
            const qint64 firstGrain = floorDiv(relFrom - kGrain + 1, kHop), lastGrain = floorDiv(relTo - 1, kHop);
            // Percussive: each onset (a jump in short-term energy) plays once,
            // from the grain that holds it nearest its middle, at full level
            // for a moment; the other grains holding it drop it, so a slowed
            // drum hit doesn't flam. Regions are in clip samples (output).
            struct Region { qint64 from, to; qint64 grain; bool own; };
            std::vector<Region> regions;
            if (percussive) {
                constexpr int kBlock = 128, kBefore = 32, kAfter = 384;
                std::vector<float> grainAudio;
                std::vector<double> onsets; // source samples
                if (m_stretchOnsets.size() > 20000)
                    m_stretchOnsets.clear();
                // Grains a little past the chunk too, so every call agrees;
                // each grain's onsets are found once and kept.
                for (qint64 k = firstGrain - 2; k <= lastGrain + 2; ++k) {
                    const quint64 key = stretchKey ^ (quint64(k) * 0xC2B2AE3D27D4EB4Full) ^ 0x6f6e736574ull;
                    auto found = m_stretchOnsets.constFind(key);
                    if (found == m_stretchOnsets.constEnd()) {
                        QVector<double> mine;
                        const double at = sourceAtGrain(k * kHop) + shiftFor(k);
                        grainAudio.resize(size_t(kGrain) * 2);
                        readClipAudio(set, sequenceId, *state, clip, at, kGrain, grainAudio.data(), depth);
                        double e1 = 0, e2 = 0;
                        for (int b = 0; b * kBlock < kGrain; ++b) {
                            double e = 0;
                            for (int i = b * kBlock; i < (b + 1) * kBlock; ++i)
                                e += double(grainAudio[size_t(i) * 2]) * grainAudio[size_t(i) * 2]
                                     + double(grainAudio[size_t(i) * 2 + 1]) * grainAudio[size_t(i) * 2 + 1];
                            if (b >= 2 && e > 8 * std::max(e1, e2) && e > 1e-5 * kBlock) {
                                // Within the block, the first sample over a tenth of its peak.
                                float peak = 0;
                                for (int i = b * kBlock; i < (b + 1) * kBlock; ++i)
                                    peak = std::max(peak, std::abs(grainAudio[size_t(i) * 2]) + std::abs(grainAudio[size_t(i) * 2 + 1]));
                                int start = b * kBlock;
                                while (start < (b + 1) * kBlock - 1
                                       && std::abs(grainAudio[size_t(start) * 2]) + std::abs(grainAudio[size_t(start) * 2 + 1]) < peak * 0.1f)
                                    ++start;
                                mine.append(std::round(at) + start);
                            }
                            e2 = e1;
                            e1 = e;
                        }
                        found = m_stretchOnsets.insert(key, mine);
                    }
                    for (const double p : found.value())
                        if (std::none_of(onsets.begin(), onsets.end(), [&](double o) { return std::abs(o - p) < kBlock * 2; }))
                            onsets.push_back(p);
                }
                for (const double p : onsets) {
                    qint64 owner = 0;
                    double best = -1;
                    std::vector<std::pair<qint64, qint64>> holders; // grain, where it plays the onset
                    for (qint64 k = firstGrain - 4; k <= lastGrain + 4; ++k) {
                        const double i = p - std::round(sourceAtGrain(k * kHop) + shiftFor(k));
                        if (i < kBefore || i >= kGrain - kAfter)
                            continue;
                        holders.push_back({k, k * kHop + qint64(i)});
                        const double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / kGrain);
                        if (w > best) {
                            best = w;
                            owner = k;
                        }
                    }
                    for (const auto &[k, o] : holders)
                        regions.push_back({o - kBefore, o + kAfter, k, k == owner});
                }
            }
            // A grain's weight at clip sample t: its Hann window, unless an
            // onset region says otherwise (with 32-sample ramps at the end).
            auto weight = [&](qint64 k, qint64 t, double hann) {
                double w = hann;
                for (const Region &r : regions) {
                    if (t < r.from || t >= r.to)
                        continue;
                    const double ramp = std::min(1.0, double(r.to - t) / 32.0);
                    if (r.own)
                        w = k == r.grain ? hann + (1 - hann) * ramp : hann * (1 - ramp);
                    else if (k == r.grain)
                        w = hann * (1 - ramp);
                }
                return w;
            };
            for (qint64 k = firstGrain; k * kHop < relTo; ++k) {
                const qint64 grainStart = k * kHop;
                const qint64 a = std::max(grainStart, relFrom), b = std::min(grainStart + kGrain, relTo);
                if (b <= a)
                    continue;
                const double at = sourceAtGrain(grainStart) + shiftFor(k);
                const int length = int(b - a);
                readClipAudio(set, sequenceId, *state, clip, at + double(a - grainStart), length, source.data(), depth);
                for (int i = 0; i < length; ++i) {
                    const double phase = double(a - grainStart + i) / kGrain;
                    const double hann = 0.5 - 0.5 * std::cos(2 * M_PI * phase);
                    const float w = float(regions.empty() ? hann : weight(k, a + i, hann));
                    const size_t into = size_t(a - relFrom + i) * 2;
                    scratch[into] += source[size_t(i) * 2] * w;
                    scratch[into + 1] += source[size_t(i) * 2 + 1] * w;
                }
            }
        } else {
            // Varispeed: read the span the clip covers in the source and
            // resample it linearly (pitch follows speed, as in Premiere
            // without Maintain Audio Pitch).
            const int need = int(std::ceil(count * clip.speed)) + 2;
            source.resize(size_t(need) * 2);
            const double readAt = clip.reverse ? sourceStart - need + 1 : sourceStart;
            readClipAudio(set, sequenceId, *state, clip, readAt, need, source.data(), depth);
            for (int i = 0; i < count; ++i) {
                const double position = clip.reverse ? (need - 1) - i * clip.speed : i * clip.speed;
                const int a = qBound(0, int(position), need - 1);
                const int b = qMin(a + 1, need - 1);
                const float f = float(position - a);
                scratch[i * 2] = source[a * 2] * (1 - f) + source[b * 2] * f;
                scratch[i * 2 + 1] = source[a * 2 + 1] * (1 - f) + source[b * 2 + 1] * f;
            }
        }

        // Read ahead past the clip's end (or into its tail): silence, not
        // the media's handle.
        if (readFrom + count > spanTo)
            std::fill(scratch.begin() + std::max<qint64>(0, spanTo - readFrom) * 2, scratch.begin() + size_t(count) * 2, 0.0f);

        // Channel mapping: which source channel feeds which side.
        if (clip.channels != 0 && clip.channels < Clip::PickChannel)
            for (int i = 0; i < count; ++i) {
                const float l = scratch[i * 2], r = scratch[i * 2 + 1];
                switch (clip.channels) {
                case 1: scratch[i * 2 + 1] = l; break;
                case 2: scratch[i * 2] = r; break;
                case 3: scratch[i * 2] = scratch[i * 2 + 1] = (l + r) * 0.5f; break;
                case 4: scratch[i * 2] = r; scratch[i * 2 + 1] = l; break;
                }
            }

        // Stateful effects (EQ, dynamics, delay) run on the clip's own
        // audio before its volume and pan, as Premiere's clip effects do.
        bool hasFx = false;
        for (const Effect &effect : clip.effects)
            hasFx |= effect.enabled && effect.type != "volume" && effect.type != "panner" && effect.type != "gain"
                     && effect.type != "channelGain";
        if (hasFx) {
            FxEntry &entry = m_audioFx[decoderKey(sequenceId, clip.id)];
            if (!entry.fx) {
                entry.fx = std::make_unique<AudioFx>();
                if (depth == 0)
                    entry.fx->setTag(QStringLiteral("c%1").arg(clip.id));
            }
            if (entry.nextSample != from)
                entry.fx->reset();
            {
                const double startTime = clip.sourceAt(readFrom / samplesPerFrame);
                const double perSample = count > 0 ? (clip.sourceAt((readFrom + count) / samplesPerFrame) - startTime) / count : 0;
                entry.fx->process(clip.effects, startTime, scratch.data(), count, m_rate, std::abs(perSample) > 0 ? perSample : 0);
            }
            entry.nextSample = to;
        }

        // Into the track's bus; the track's own effects, volume and pan
        // come after every clip on it is in.
        std::vector<float> &bus = buses[clip.track];
        if (bus.empty())
            bus.assign(size_t(frames) * 2, 0.0f);
        float *target = bus.data() + (from - windowStart) * 2;
        // Left and right gains at a sample of the chunk (volume, fades,
        // Gain, Channel Volume, pan), ramped between 64-sample points so
        // automation and fades never step (zipper).
        auto gainsAt = [&](int at, float &left, float &right) {
            // A tail keeps the gain the clip ended on.
            const double frame = double(std::min(from + at, spanTo - 1)) / samplesPerFrame;
            const double time = clip.sourceAt(frame);
            const bool bypass = clip.param("volume", "bypass", time, 0) >= 0.5;
            double gain = (bypass ? 1.0 : dbToGain(clip.param("volume", "level", time, 0)))
                          * edgeState(*state, clip, frame, true).opacity;
            for (const Effect &effect : clip.effects)
                if (effect.enabled && effect.type == "gain")
                    gain *= dbToGain(effect.param("gain", time));
            double sideLeft = 1, sideRight = 1;
            if (const Effect *sides = clip.effect("channelGain"); sides && sides->enabled && sides->param("bypass", time) < 0.5) {
                sideLeft = dbToGain(sides->param("left", time));
                sideRight = dbToGain(sides->param("right", time));
            }
            double panLeft, panRight;
            dsp::panGains(clip.param("panner", "pan", time, 0) / 100.0, panLaw, panLeft, panRight);
            left = float(gain * sideLeft * panLeft);
            right = float(gain * sideRight * panRight);
        };
        float leftStart, rightStart;
        gainsAt(0, leftStart, rightStart);
        for (int i = 0; i < count; i += 64) {
            const int end = qMin(count, i + 64);
            float leftEnd, rightEnd;
            gainsAt(end, leftEnd, rightEnd);
            const float leftStep = (leftEnd - leftStart) / float(end - i), rightStep = (rightEnd - rightStart) / float(end - i);
            for (int j = i; j < end; ++j) {
                const float k = float(j - i);
                target[j * 2] += scratch[j * 2] * (leftStart + leftStep * k);
                target[j * 2 + 1] += scratch[j * 2 + 1] * (rightStart + rightStep * k);
            }
            leftStart = leftEnd;
            rightStart = rightEnd;
        }
    }

    // Frozen tracks: their render (clips and inserts, already lined up)
    // fills the bus instead.
    for (int t = 0; t < int(state->tracks.size()); ++t) {
        const Track &track = state->tracks[t];
        if (track.video || track.frozen.isEmpty() || track.muted || (anySolo && !track.solo))
            continue;
        auto &decoder = m_frozen[track.frozen];
        if (!decoder)
            decoder = std::make_shared<AudioDecoder>(track.frozen, m_rate);
        if (!decoder->isOpen())
            continue;
        std::vector<float> &bus = buses[t];
        bus.assign(size_t(frames) * 2, 0.0f);
        decoder->read(startSample, frames, bus.data());
    }

    // The buses: insert effects (they keep ringing after the last clip, so a
    // track with effects runs even when silent), then automated volume and
    // pan, then into the mix.
    // Submix buses fill from tracks' outputs and sends, then mix in last.
    const int submixCount = int(state->submixes.size());
    std::vector<std::vector<float>> submixBuses(submixCount, std::vector<float>(size_t(frames) * 2, 0.0f));
    std::vector<bool> submixFed(submixCount, false);
    if (trackPeaks && trackPeaks->size() < state->tracks.size() + submixCount)
        trackPeaks->resize(state->tracks.size() + submixCount);
    // Sidechain keys: each audio track's sound before its effects and fader,
    // copied for the tracks some effect listens to.
    std::vector<std::vector<float>> keyCopies;
    std::vector<const float *> keys;
    {
        std::vector<int> audioTracks;
        for (int t = 0; t < state->tracks.size(); ++t)
            if (!state->tracks[t].video)
                audioTracks.push_back(t);
        auto want = [&](const QVector<Effect> &chain) {
            for (const Effect &effect : chain) {
                const int n = effect.enabled ? audiorack::sidechainOf(effect) : 0;
                if (n <= 0 || n > int(audioTracks.size()))
                    continue;
                if (keys.empty()) {
                    keys.assign(audioTracks.size(), nullptr);
                    keyCopies.resize(audioTracks.size());
                }
                const int t = audioTracks[size_t(n - 1)];
                if (!keys[size_t(n - 1)] && !buses[t].empty() && !(anySolo && !state->tracks[t].solo) && !state->tracks[t].muted) {
                    keyCopies[size_t(n - 1)] = buses[t];
                    keys[size_t(n - 1)] = keyCopies[size_t(n - 1)].data();
                }
            }
        };
        for (const Track &track : state->tracks)
            want(track.effects);
        for (const Track &submix : state->submixes)
            want(submix.effects);
    }
    auto runBus = [&](const Track &track, int busId, std::vector<float> &bus, float *destination, int peakIndex,
                      const QVector<Send> &sends, bool toMix) {
        bool hasFx = false;
        for (const Effect &effect : track.effects)
            hasFx |= effect.enabled && track.frozen.isEmpty(); // a frozen track's are in its render
        const bool tapped = depth == 0 && AudioTap::instance()->track() == busId;
        std::vector<float> before;
        if (tapped)
            before = bus;
        std::array<float, 4> reduction{};
        if (hasFx) {
            FxEntry &entry = m_audioFx[(qint64(sequenceId) << 32) | 0x7fff0000 | busId];
            if (!entry.fx) {
                entry.fx = std::make_unique<AudioFx>();
                if (depth == 0)
                    entry.fx->setTag(QStringLiteral("t%1").arg(busId));
            }
            if (entry.nextSample != startSample)
                entry.fx->reset();
            entry.fx->setSidechains(keys);
            entry.fx->process(track.effects, startSample / samplesPerFrame, bus.data(), frames, m_rate, 1.0 / samplesPerFrame);
            entry.nextSample = endSample;
            reduction = entry.fx->bandReduction;
        }
        if (tapped)
            AudioTap::instance()->push(busId, before.data(), bus.data(), frames, reduction, m_rate);
        // Pre-fader sends take the sound before the track's volume and pan.
        for (const Send &send : sends)
            if (send.preFader && send.target >= 0 && send.target < submixCount) {
                const float g = float(dbToGain(send.level));
                std::vector<float> &into = submixBuses[send.target];
                for (int j = 0; j < frames * 2; ++j)
                    into[j] += bus[size_t(j)] * g;
                submixFed[send.target] = true;
            }
        float peak = 0;
        // Fader (and Mix) and pan, ramped between 64-sample points.
        auto gainsAt = [&](int at, float &left, float &right) {
            const double frame = (startSample + at) / samplesPerFrame;
            const double gain = dbToGain(track.volumeAt(frame)) * (toMix ? dbToGain(state->masterAt(frame)) : 1.0);
            double panLeft, panRight;
            dsp::panGains(track.panAt(frame) / 100.0, panLaw, panLeft, panRight);
            left = float(gain * panLeft);
            right = float(gain * panRight);
        };
        float leftStart, rightStart;
        gainsAt(0, leftStart, rightStart);
        const bool mono = track.kind == QLatin1String("mono");
        for (int i = 0; i < frames; i += 64) {
            const int end = qMin(frames, i + 64);
            float leftEnd, rightEnd;
            gainsAt(end, leftEnd, rightEnd);
            const float leftStep = (leftEnd - leftStart) / float(end - i), rightStep = (rightEnd - rightStart) / float(end - i);
            for (int j = i; j < end; ++j) {
                const float left = leftStart + leftStep * float(j - i), right = rightStart + rightStep * float(j - i);
                // A Mono track type sums its channels before the pan.
                if (mono)
                    bus[size_t(j) * 2] = bus[size_t(j) * 2 + 1] = 0.5f * (bus[size_t(j) * 2] + bus[size_t(j) * 2 + 1]);
                const float l = bus[size_t(j) * 2] * left, r = bus[size_t(j) * 2 + 1] * right;
                bus[size_t(j) * 2] = l;
                bus[size_t(j) * 2 + 1] = r;
                destination[j * 2] += l;
                destination[j * 2 + 1] += r;
                peak = qMax(peak, qMax(std::abs(l), std::abs(r)));
            }
            leftStart = leftEnd;
            rightStart = rightEnd;
        }
        for (const Send &send : sends)
            if (!send.preFader && send.target >= 0 && send.target < submixCount) {
                const float g = float(dbToGain(send.level));
                std::vector<float> &into = submixBuses[send.target];
                for (int j = 0; j < frames * 2; ++j)
                    into[j] += bus[size_t(j)] * g;
                submixFed[send.target] = true;
            }
        if (trackPeaks && peakIndex < trackPeaks->size())
            (*trackPeaks)[peakIndex] = qMax((*trackPeaks)[peakIndex], peak);
    };
    // A stereo bus into a wider mix. 5.1: the surround panner, its left
    // and right (the bus's own pan) split front to rear, some to the
    // center, and the LFE fed low-passed at 120 Hz. Multichannel: channels 1 and 2.
    std::vector<float> front(outCh > 2 ? size_t(frames) * 2 : 0);
    // 5.1 and Adaptive submixes in a wide mix: buses as wide as the mix.
    std::vector<std::vector<float>> wideSubmixes(submixCount);
    for (int i = 0; i < submixCount; ++i)
        if (outCh > 2 && (state->submixes[i].kind == QLatin1String("5.1") || state->submixes[i].kind == QLatin1String("adaptive")))
            wideSubmixes[i].assign(size_t(frames) * outCh, 0.0f);
    auto place = [&](const Track &track, int busId, float *into) {
        if (outCh != 6) {
            for (int j = 0; j < frames; ++j) {
                into[size_t(j) * outCh] += front[size_t(j) * 2];
                into[size_t(j) * outCh + 1] += front[size_t(j) * 2 + 1];
            }
            return;
        }
        const double y = qBound(-1.0, track.surroundY / 100.0, 1.0);
        const float f = float(std::sqrt((1 + y) / 2)), r = float(std::sqrt((1 - y) / 2));
        const float c = float(qBound(0.0, track.center / 100.0, 1.0));
        const float lfe = track.lfe <= -95.9 ? 0.0f : float(dbToGain(track.lfe));
        float &state = m_lfeState[(qint64(sequenceId) << 32) | busId];
        const float a = float(1 - std::exp(-2 * M_PI * 120.0 / m_rate));
        for (int j = 0; j < frames; ++j) {
            const float l = front[size_t(j) * 2], rt = front[size_t(j) * 2 + 1];
            float *o = into + size_t(j) * 6;
            o[0] += l * (1 - c) * f;
            o[1] += rt * (1 - c) * f;
            o[2] += 0.5f * (l + rt) * c * f;
            state += a * (0.5f * (l + rt) - state);
            o[3] += state * lfe;
            o[4] += l * r;
            o[5] += rt * r;
        }
    };
    for (int t = 0; t < state->tracks.size(); ++t) {
        const Track &track = state->tracks[t];
        if (track.video || track.muted || (anySolo && !track.solo))
            continue;
        if (!wide[t].empty()) {
            // A 5.1 or Adaptive track: its effects (Surround Reverb and the
            // ambisonics pair on every channel, the rest on the front pair),
            // then its volume (and the Mix's) on every channel.
            std::vector<float> &bus = wide[t];
            bool hasFx = false;
            for (const Effect &effect : track.effects)
                hasFx |= effect.enabled;
            if (hasFx) {
                FxEntry &entry = m_audioFx[(qint64(sequenceId) << 32) | 0x7fff0000 | t];
                if (!entry.fx) {
                    entry.fx = std::make_unique<AudioFx>();
                    if (depth == 0)
                        entry.fx->setTag(QStringLiteral("t%1").arg(t));
                }
                if (entry.nextSample != startSample)
                    entry.fx->reset();
                entry.fx->processWide(track.effects, startSample / samplesPerFrame, bus.data(), frames, outCh, m_rate);
                entry.nextSample = endSample;
            }
            // Into the Mix, a wide submix, or folded into a stereo one.
            const int sub = track.output >= 0 && track.output < submixCount ? track.output : -1;
            float *into = sub < 0 ? out : !wideSubmixes[sub].empty() ? wideSubmixes[sub].data() : nullptr;
            if (sub >= 0)
                submixFed[sub] = true;
            float peak = 0;
            for (int i = 0; i < frames; i += 64) {
                const double frame = (startSample + i) / samplesPerFrame;
                const float gain = float(dbToGain(track.volumeAt(frame)) * (sub < 0 ? dbToGain(state->masterAt(frame)) : 1.0));
                const int end = qMin(frames, i + 64);
                for (int j = i; j < end; ++j) {
                    const float *in = bus.data() + size_t(j) * outCh;
                    if (into) {
                        for (int c = 0; c < outCh; ++c) {
                            const float v = in[c] * gain;
                            into[size_t(j) * outCh + c] += v;
                            peak = qMax(peak, std::abs(v));
                        }
                    } else {
                        float l = in[0], r = in[1];
                        if (outCh == 6) {
                            l += 0.70710678f * (in[2] + in[4]);
                            r += 0.70710678f * (in[2] + in[5]);
                        }
                        float *s = submixBuses[sub].data() + size_t(j) * 2;
                        s[0] += l * gain;
                        s[1] += r * gain;
                        peak = qMax(peak, qMax(std::abs(l * gain), std::abs(r * gain)));
                    }
                }
            }
            if (trackPeaks && t < trackPeaks->size())
                (*trackPeaks)[t] = qMax((*trackPeaks)[t], peak);
        }
        bool hasFx = false;
        for (const Effect &effect : track.effects)
            hasFx |= effect.enabled;
        std::vector<float> &bus = buses[t];
        if (bus.empty() && (!hasFx || !wide[t].empty()))
            continue;
        if (bus.empty())
            bus.assign(size_t(frames) * 2, 0.0f);
        const bool toSubmix = track.output >= 0 && track.output < submixCount;
        if (toSubmix)
            submixFed[track.output] = true;
        if (outCh == 2 || (toSubmix && wideSubmixes[track.output].empty())) {
            runBus(track, t, bus, toSubmix ? submixBuses[track.output].data() : out, t, track.sends, !toSubmix);
        } else {
            std::fill(front.begin(), front.end(), 0.0f);
            runBus(track, t, bus, front.data(), t, track.sends, !toSubmix);
            place(track, t, toSubmix ? wideSubmixes[track.output].data() : out);
        }
    }
    for (int i = 0; i < submixCount; ++i) {
        const Track &submix = state->submixes[i];
        bool hasFx = false;
        for (const Effect &effect : submix.effects)
            hasFx |= effect.enabled;
        if (submix.muted || (!submixFed[i] && !hasFx))
            continue;
        if (outCh == 2) {
            runBus(submix, TimelineState::kSubmixBase + i, submixBuses[i], out, int(state->tracks.size()) + i, {}, true);
        } else if (!wideSubmixes[i].empty()) {
            // A wide submix: what sends brought in on its first pair, its
            // effects on every channel they take, its fader, into the Mix.
            std::vector<float> &wideBus = wideSubmixes[i];
            for (int j = 0; j < frames; ++j) {
                wideBus[size_t(j) * outCh] += submixBuses[i][size_t(j) * 2];
                wideBus[size_t(j) * outCh + 1] += submixBuses[i][size_t(j) * 2 + 1];
            }
            if (hasFx) {
                FxEntry &entry = m_audioFx[(qint64(sequenceId) << 32) | 0x7fff0000 | (TimelineState::kSubmixBase + i)];
                if (!entry.fx) {
                    entry.fx = std::make_unique<AudioFx>();
                    if (depth == 0)
                        entry.fx->setTag(QStringLiteral("t%1").arg(TimelineState::kSubmixBase + i));
                }
                if (entry.nextSample != startSample)
                    entry.fx->reset();
                entry.fx->processWide(submix.effects, startSample / samplesPerFrame, wideBus.data(), frames, outCh, m_rate);
                entry.nextSample = endSample;
            }
            float peak = 0;
            for (int k = 0; k < frames; k += 64) {
                const double frame = (startSample + k) / samplesPerFrame;
                const float gain = float(dbToGain(submix.volumeAt(frame)) * dbToGain(state->masterAt(frame)));
                const int end = qMin(frames, k + 64);
                for (int j = k * outCh; j < end * outCh; ++j) {
                    const float v = wideBus[size_t(j)] * gain;
                    out[j] += v;
                    peak = qMax(peak, std::abs(v));
                }
            }
            const int peakIndex = int(state->tracks.size()) + i;
            if (trackPeaks && peakIndex < trackPeaks->size())
                (*trackPeaks)[peakIndex] = qMax((*trackPeaks)[peakIndex], peak);
        } else {
            std::fill(front.begin(), front.end(), 0.0f);
            runBus(submix, TimelineState::kSubmixBase + i, submixBuses[i], front.data(), int(state->tracks.size()) + i, {}, true);
            place(submix, TimelineState::kSubmixBase + i, out);
        }
    }
}

// ---- Software rendering --------------------------------------------------------------

namespace {

inline float luma(float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }
inline float smooth(float a, float b, float x)
{
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// The same math as shaders/fx.frag's grade().
void gradePixel(float &r, float &g, float &b, const ColorParams &c)
{
    const float exposure = std::exp2(c.exposure);
    if (colorpipe::options().linearEffects && c.exposure != 0) {
        // Color space aware: exposure scales light, not the encoded signal.
        auto lin = [&](float &v) { v = std::pow(std::pow(std::max(v, 0.0f), 2.4f) * exposure, 1.0f / 2.4f); };
        lin(r); lin(g); lin(b);
    } else {
        r *= exposure; g *= exposure; b *= exposure;
    }
    float l = luma(r, g, b);
    const float highlights = c.highlights * 0.005f * smooth(0.4f, 1.0f, l);
    const float shadows = c.shadows * 0.005f * (1 - smooth(0.0f, 0.6f, l));
    r += highlights + shadows; g += highlights + shadows; b += highlights + shadows;
    const float contrast = 1 + c.contrast * 0.01f;
    r = (r - 0.5f) * contrast + 0.5f; g = (g - 0.5f) * contrast + 0.5f; b = (b - 0.5f) * contrast + 0.5f;
    const float whites = 1 + c.whites * 0.005f, blacks = c.blacks * 0.005f;
    r = r * whites + blacks; g = g * whites + blacks; b = b * whites + blacks;
    r += c.temperature * 0.003f; b -= c.temperature * 0.003f; g -= c.tint * 0.003f;
    l = luma(r, g, b);
    const float saturation = c.saturation * 0.01f;
    r = l + (r - l) * saturation; g = l + (g - l) * saturation; b = l + (b - l) * saturation;
    const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
    const float vibrance = 1 + c.vibrance * 0.01f * (1 - std::clamp(mx - mn, 0.0f, 1.0f));
    r = l + (r - l) * vibrance; g = l + (g - l) * vibrance; b = l + (b - l) * vibrance;
    r += (l - r) * c.bw; g += (l - g) * c.bw; b += (l - b) * c.bw;
    r += (1 - 2 * r) * c.invert; g += (1 - 2 * g) * c.invert; b += (1 - 2 * b) * c.invert;
    if (c.tintAmount > 0) {
        const float t = std::clamp(l, 0.0f, 1.0f);
        const float tr = float(c.tintBlack.redF() + (c.tintWhite.redF() - c.tintBlack.redF()) * t);
        const float tg = float(c.tintBlack.greenF() + (c.tintWhite.greenF() - c.tintBlack.greenF()) * t);
        const float tb = float(c.tintBlack.blueF() + (c.tintWhite.blueF() - c.tintBlack.blueF()) * t);
        r += (tr - r) * c.tintAmount; g += (tg - g) * c.tintAmount; b += (tb - b) * c.tintAmount;
    }
    r += c.brightness; g += c.brightness; b += c.brightness;
    if (std::abs(c.gamma - 1) > 1e-4) {
        const float inverse = 1.0f / std::max(0.01f, c.gamma);
        r = std::pow(std::max(r, 0.0f), inverse); g = std::pow(std::max(g, 0.0f), inverse); b = std::pow(std::max(b, 0.0f), inverse);
    }
    r = std::clamp(r, 0.0f, 1.0f); g = std::clamp(g, 0.0f, 1.0f); b = std::clamp(b, 0.0f, 1.0f);
}

// How far out (0 the centre, 1 a corner) a point is for the vignette, by
// its Roundness: the frame's oval at 0, a circle at 1, toward a rounded
// rectangle below 0. The GPU's twin is in fx.frag.
float vignetteDistance(float u, float v, float roundness, float aspect)
{
    float dx = u - 0.5f, dy = v - 0.5f;
    if (roundness > 0) {
        const float sx = 1 + (aspect - 1) * roundness;
        return std::hypot(dx * sx, dy) / std::hypot(0.5f * sx, 0.5f);
    }
    if (roundness < 0) {
        const float p = 2 - roundness * 10;
        return std::pow(std::pow(std::abs(2 * dx), p) + std::pow(std::abs(2 * dy), p), 1 / p) / std::pow(2.0f, 1 / p);
    }
    return std::hypot(dx, dy) * 1.4142f;
}

float vignetteFactor(float u, float v, const ColorParams &c, float aspect = 16.0f / 9.0f)
{
    if (c.vignette == 0)
        return 1;
    const float d = vignetteDistance(u, v, c.vignetteRound, aspect);
    const float edge = smooth(c.vignetteMid, c.vignetteMid + std::max(0.02f, c.vignetteFeather), d);
    return c.vignette < 0 ? 1 + c.vignette * edge : 1 + c.vignette * edge; // positive brightens the edge
}

QImage sourceImage(const Layer &layer, QSize pixels)
{
    switch (layer.kind) {
    case Layer::Frame:
        return layer.frame ? layer.frame->toImage(pixels, layer.toneMap).convertToFormat(QImage::Format_RGBA8888) : QImage();
    case Layer::Image:
        return layer.image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    case Layer::Nested:
        return layer.nested ? Compositor::flatten(*layer.nested, pixels).convertToFormat(QImage::Format_RGBA8888_Premultiplied) : QImage();
    case Layer::Solid:
    case Layer::Transition:
        break;
    }
    return {};
}

}

// Sharpen, mosaic, flips and keying for the software path. `pixelScale` is
// image pixels per source pixel, for effects sized in source pixels.
static void processSource(QImage &image, const SourceParams &p, double pixelScale)
{
    image = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    // Lens distortion and mirror move pixels: read each output pixel from
    // where the shader would.
    if (p.lens != 0 || p.mirror) {
        const QImage source = image;
        const int w = image.width(), h = image.height();
        const float nx = std::cos(p.mirrorAngle), ny = std::sin(p.mirrorAngle);
        uchar *bits = image.bits(); // detaches from `source` once, before the threads
        const qsizetype stride = image.bytesPerLine();
        parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            uchar *out = bits + y * stride;
            for (int x = 0; x < w; ++x) {
                float u = (x + 0.5f) / w, v = (y + 0.5f) / h;
                if (p.lens != 0) {
                    const float dx = u - 0.5f, dy = v - 0.5f;
                    const float k = 1 + p.lens * (dx * dx + dy * dy) * 1.6f;
                    u = 0.5f + dx * k;
                    v = 0.5f + dy * k;
                }
                if (p.mirror) {
                    const float side = (u - p.mirrorX) * nx + (v - p.mirrorY) * ny;
                    if (side > 0) {
                        u -= 2 * side * nx;
                        v -= 2 * side * ny;
                    }
                }
                uchar *px = out + x * 4;
                if (u < 0 || v < 0 || u >= 1 || v >= 1) {
                    px[0] = px[1] = px[2] = px[3] = 0;
                    continue;
                }
                const uchar *from = source.constScanLine(std::min(h - 1, int(v * h))) + std::min(w - 1, int(u * w)) * 4;
                std::memcpy(px, from, 4);
            }
        }
        });
    }
    if (p.noise > 0) {
        quint32 state = quint32(p.noiseSeed * 2654435761u) | 1u;
        auto next = [&state] {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return float(state & 0xffff) / 65535.0f - 0.5f;
        };
        for (int y = 0; y < image.height(); ++y) {
            uchar *px = image.scanLine(y);
            for (int x = 0; x < image.width(); ++x, px += 4) {
                const float grey = next();
                for (int c = 0; c < 3; ++c) {
                    const float n = p.noiseColor ? next() : grey;
                    px[c] = uchar(std::clamp(px[c] + n * p.noise * px[3], 0.0f, float(px[3])));
                }
            }
        }
    }
    if (p.fields > 0 && image.height() > 2) {
        // Deinterlace: lines of the dropped field become the mean of their
        // neighbors. Flicker removal: every line [1 2 1] with its neighbors.
        const QImage source = image;
        const int h = image.height(), bytes = image.width() * 4;
        uchar *bits = image.bits();
        const qsizetype stride = image.bytesPerLine();
        parallelFor(h, qint64(image.width()) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            const uchar *up = source.constScanLine(qMax(0, y - 1)), *mid = source.constScanLine(y),
                        *down = source.constScanLine(qMin(h - 1, y + 1));
            uchar *out = bits + y * stride;
            if (p.fields == 3) {
                for (int i = 0; i < bytes; ++i)
                    out[i] = uchar((up[i] + 2 * mid[i] + down[i] + 2) / 4);
            } else if ((y & 1) == (p.fields == 1 ? 1 : 0)) {
                for (int i = 0; i < bytes; ++i)
                    out[i] = uchar((up[i] + down[i] + 1) / 2);
            }
        }
        });
    }
    if (p.flipH || p.flipV)
        image = image.flipped((p.flipH ? Qt::Horizontal : Qt::Orientations()) | (p.flipV ? Qt::Vertical : Qt::Orientations()));
    if (p.mosaicX > 0 && p.mosaicY > 0) {
        const QSize small(qMax(1, int(p.mosaicX)), qMax(1, int(p.mosaicY)));
        image = image.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).scaled(image.size());
    }
    if (p.sharpen != 0) {
        const QImage source = image;
        uchar *bits = image.bits();
        const qsizetype stride = image.bytesPerLine();
        const int w = image.width();
        parallelFor(std::max(0, image.height() - 2), qint64(w) * image.height(), [&](int first, int last) {
        for (int y = first + 1; y < last + 1; ++y) {
            uchar *out = bits + y * stride;
            const uchar *up = source.constScanLine(y - 1), *mid = source.constScanLine(y), *down = source.constScanLine(y + 1);
            for (int x = 1; x < w - 1; ++x)
                for (int ch = 0; ch < 3; ++ch) {
                    const float v = mid[x * 4 + ch] * (1 + 4 * p.sharpen)
                                    - p.sharpen * (mid[(x - 1) * 4 + ch] + mid[(x + 1) * 4 + ch] + up[x * 4 + ch] + down[x * 4 + ch]);
                    out[x * 4 + ch] = uchar(std::clamp(v, 0.0f, float(mid[x * 4 + 3])));
                }
        }
        });
    }
    if (p.unsharpAmount != 0) {
        // The shader's 7 x 7 taps, 0.75 sigma apart, read bilinearly. The
        // weights and the bilinear reads both separate by axis, so this is
        // a row pass then a column pass of 7 taps, with the same sums.
        const QImage source = image;
        const int w = image.width(), h = image.height();
        const float sigma = std::max(0.1f, p.unsharpRadius) * float(pixelScale);
        float weight[7], total1 = 0;
        for (int i = -3; i <= 3; ++i)
            total1 += weight[i + 3] = std::exp(-0.5f * 0.5625f * float(i * i));
        const float total = total1 * total1;
        // Where a tap lands along one axis: the two pixels and the blend.
        struct Tap { int a, b; float f; };
        auto tapAt = [](float pos, int size) {
            pos = std::clamp(pos - 0.5f, 0.0f, float(size - 1));
            const int a = int(pos);
            return Tap{a, std::min(a + 1, size - 1), pos - a};
        };
        std::vector<float> rows(size_t(w) * h * 3);
        parallelFor(h, qint64(w) * h * 7, [&](int first, int last) {
            for (int y = first; y < last; ++y) {
                const uchar *line = source.constScanLine(y);
                for (int x = 0; x < w; ++x) {
                    float sum[3] = {0, 0, 0};
                    for (int i = -3; i <= 3; ++i) {
                        const Tap t = tapAt(x + 0.5f + i * 0.75f * sigma, w);
                        for (int ch = 0; ch < 3; ++ch)
                            sum[ch] += weight[i + 3] * (line[t.a * 4 + ch] * (1 - t.f) + line[t.b * 4 + ch] * t.f);
                    }
                    float *out = &rows[(size_t(y) * w + x) * 3];
                    out[0] = sum[0];
                    out[1] = sum[1];
                    out[2] = sum[2];
                }
            }
        });
        uchar *bits = image.bits();
        const qsizetype stride = image.bytesPerLine();
        parallelFor(h, qint64(w) * h * 7, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            uchar *out = bits + y * stride;
            Tap taps[7];
            for (int j = -3; j <= 3; ++j)
                taps[j + 3] = tapAt(y + 0.5f + j * 0.75f * sigma, h);
            for (int x = 0; x < w; ++x) {
                float blurred[3] = {0, 0, 0};
                for (int j = 0; j < 7; ++j) {
                    const float *a = &rows[(size_t(taps[j].a) * w + x) * 3], *b = &rows[(size_t(taps[j].b) * w + x) * 3];
                    for (int ch = 0; ch < 3; ++ch)
                        blurred[ch] += weight[j] * (a[ch] * (1 - taps[j].f) + b[ch] * taps[j].f);
                }
                const uchar *mid = source.constScanLine(y) + x * 4;
                float diff[3];
                for (int ch = 0; ch < 3; ++ch)
                    diff[ch] = (mid[ch] - blurred[ch] / total) / 255.0f;
                if (std::abs(luma(diff[0], diff[1], diff[2])) <= p.unsharpThreshold)
                    continue;
                for (int ch = 0; ch < 3; ++ch)
                    out[x * 4 + ch] = uchar(std::clamp(mid[ch] + diff[ch] * 255.0f * p.unsharpAmount, 0.0f, float(mid[3])));
            }
        }
        });
    }
    if (p.key) {
        const float kr = p.keyColor.redF(), kg = p.keyColor.greenF(), kb = p.keyColor.blueF();
        const float kcb = -0.1146f * kr - 0.3854f * kg + 0.5f * kb, kcr = 0.5f * kr - 0.4542f * kg - 0.0458f * kb;
        uchar *bits = image.bits();
        const qsizetype stride = image.bytesPerLine();
        const int w = image.width();
        parallelFor(image.height(), qint64(w) * image.height(), [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            uchar *px = bits + y * stride;
            for (int x = 0; x < w; ++x, px += 4) {
                const float a = px[3] / 255.0f;
                if (a <= 0)
                    continue;
                const float r = px[0] / 255.0f / a, g = px[1] / 255.0f / a, b = px[2] / 255.0f / a;
                const float cb = -0.1146f * r - 0.3854f * g + 0.5f * b, cr = 0.5f * r - 0.4542f * g - 0.0458f * b;
                const float d = std::hypot(cb - kcb, cr - kcr) * 2;
                const float keep = smooth(p.keyTolerance, p.keyTolerance + std::max(0.001f, p.keySoftness), d);
                const float na = a * keep;
                // Spill: pull the key's strongest channel down toward the others.
                float rgb[3] = {r, g, b};
                const int dominant = kg >= kr && kg >= kb ? 1 : kb >= kr ? 2 : 0;
                const float limit = std::max(rgb[(dominant + 1) % 3], rgb[(dominant + 2) % 3]);
                rgb[dominant] -= std::max(0.0f, rgb[dominant] - limit) * p.keySpill;
                px[0] = uchar(std::clamp(rgb[0] * na, 0.0f, 1.0f) * 255);
                px[1] = uchar(std::clamp(rgb[1] * na, 0.0f, 1.0f) * 255);
                px[2] = uchar(std::clamp(rgb[2] * na, 0.0f, 1.0f) * 255);
                px[3] = uchar(na * 255);
            }
        }
        });
    }
}

// A float plane blurred with a box of `radius` pixels each way, rows then
// columns (running sums, so any radius costs the same).
static void boxBlur(std::vector<float> &plane, int w, int h, int radius)
{
    if (radius < 1 || w < 2 || h < 2)
        return;
    std::vector<float> line;
    auto pass = [&](int count, int length, auto at) {
        line.resize(size_t(length));
        for (int i = 0; i < count; ++i) {
            double sum = 0;
            for (int k = -radius; k <= radius; ++k)
                sum += at(i, std::clamp(k, 0, length - 1));
            for (int j = 0; j < length; ++j) {
                line[size_t(j)] = float(sum / (2 * radius + 1));
                sum += at(i, std::min(j + radius + 1, length - 1)) - at(i, std::max(j - radius, 0));
            }
            for (int j = 0; j < length; ++j)
                at(i, j) = line[size_t(j)];
        }
    };
    pass(h, w, [&](int y, int x) -> float & { return plane[size_t(y) * w + x]; });
    pass(w, h, [&](int x, int y) -> float & { return plane[size_t(y) * w + x]; });
}

// HSL Secondary > Refine: grades the layer's source three ways (in full,
// without the secondary, and to its key), denoises and blurs the key, mixes
// the two grades by it, and leaves the layer an Image with nothing else to
// grade. Denoise blurs a little and pulls the key back to hard, so specks
// drop out and pinholes fill; Blur softens its edge.
// OpenFX plug-ins run on the CPU over the clip's picture, in their order,
// before the built-in effects (which then grade and move the result).
static void applyOpenFx(Layer &layer, const Clip &clip, double time, double fps)
{
    QVector<const Effect *> plugins;
    for (const Effect &e : clip.effects)
        if (e.enabled && ofx::isPlugin(e.type))
            plugins.append(&e);
    if (plugins.isEmpty() || layer.silhouette || layer.kind == Layer::Solid || layer.kind == Layer::Transition)
        return;
    QSize pixels = layer.kind == Layer::Frame && layer.frame ? layer.frame->display
                   : layer.kind == Layer::Image                ? layer.image.size()
                                                               : layer.size.toSize();
    pixels = pixels.boundedTo(QSize(4096, 4096)).expandedTo(QSize(1, 1));
    QImage picture = sourceImage(layer, pixels);
    if (picture.isNull())
        return;
    if (layer.source.active())
        processSource(picture, layer.source, 1.0);
    picture = picture.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    bool changed = false;
    for (const Effect *e : plugins)
        changed |= ofx::render(*e, picture, time, fps);
    if (!changed)
        return;
    layer.kind = Layer::Image;
    layer.image = picture;
    layer.frame.reset();
    layer.nested.reset();
    layer.source = {};
}

static void refineKey(Layer &layer)
{
    const Layer::KeyRefine refine = layer.keyRefine;
    layer.keyRefine = {};
    if (layer.silhouette || layer.kind == Layer::Solid || layer.kind == Layer::Transition)
        return;
    QSize pixels = layer.kind == Layer::Frame && layer.frame ? layer.frame->display
                   : layer.kind == Layer::Image                ? layer.image.size()
                                                               : layer.size.toSize();
    pixels = pixels.boundedTo(QSize(4096, 4096)).expandedTo(QSize(1, 1));
    QImage source = sourceImage(layer, pixels);
    if (source.isNull())
        return;
    if (layer.source.active())
        processSource(source, layer.source, 1.0);
    source = source.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    QImage inside = source, without = source, key = source;
    Compositor::grade(inside, refine.inside);
    Compositor::grade(without, refine.without);
    Compositor::grade(key, refine.key);
    const int w = source.width(), h = source.height();
    std::vector<float> matte(size_t(w) * h);
    for (int y = 0; y < h; ++y) {
        const uchar *p = key.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            const int a = p[x * 4 + 3];
            matte[size_t(y) * w + x] = a > 0 ? std::min(1.0f, p[x * 4] / float(a)) : 0.0f;
        }
    }
    const int size = std::max(w, h);
    if (refine.denoise > 0) {
        boxBlur(matte, w, h, std::max(1, int(std::lround(refine.denoise * size * 0.004))));
        const float t = 0.3f * refine.denoise;
        for (float &v : matte)
            v = std::clamp((v - t) / std::max(0.05f, 1 - 2 * t), 0.0f, 1.0f);
    }
    if (refine.blur > 0) {
        const int radius = std::max(1, int(std::lround(refine.blur * size * 0.04 / 1.7)));
        for (int i = 0; i < 3; ++i) // three boxes: close to a Gaussian
            boxBlur(matte, w, h, radius);
    }
    // A Lumetri mask still keeps the whole grade inside it.
    QImage cover;
    const Layer::ColorMask &m = layer.colorMask;
    if (m.shape > 0) {
        Layer::ColorMask sized = m;
        sized.layerSize = layer.size;
        cover = layerfx::maskCoverage(sized, source.size()); // inverted and faded already
    }
    QImage out(source.size(), QImage::Format_RGBA8888_Premultiplied);
    parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            const uchar *a = without.constScanLine(y), *b = inside.constScanLine(y), *o = source.constScanLine(y);
            const uchar *c = cover.isNull() ? nullptr : cover.constScanLine(y);
            uchar *d = out.scanLine(y);
            for (int x = 0; x < w; ++x) {
                const float k = matte[size_t(y) * w + x];
                float t = 1;
                if (c)
                    t = c[x] / 255.0f;
                float graded[3];
                for (int ch = 0; ch < 3; ++ch)
                    graded[ch] = a[x * 4 + ch] + (b[x * 4 + ch] - a[x * 4 + ch]) * k;
                // The key previews, on the refined key.
                const float alpha = o[x * 4 + 3];
                if (refine.preview == 1) {
                    const float gray = 0.2126f * graded[0] + 0.7152f * graded[1] + 0.0722f * graded[2];
                    for (float &v : graded)
                        v = gray + (v - gray) * k;
                } else if (refine.preview == 2) {
                    for (float &v : graded)
                        v *= k;
                } else if (refine.preview == 3) {
                    for (float &v : graded)
                        v = k * alpha;
                }
                for (int ch = 0; ch < 3; ++ch)
                    d[x * 4 + ch] = uchar(std::clamp(std::lround(o[x * 4 + ch] + (graded[ch] - o[x * 4 + ch]) * t), 0L, 255L));
                d[x * 4 + 3] = o[x * 4 + 3];
            }
        }
    });
    layer.kind = Layer::Image;
    layer.image = out;
    layer.frame.reset();
    layer.nested.reset();
    layer.source = {};
    layer.color = {};
    layer.colorMask = {};
    layer.toneMap = {};
}

void Compositor::grade(QImage &image, const ColorParams &color)
{
    const bool premultiplied = image.format() == QImage::Format_RGBA8888_Premultiplied;
    if (image.format() != QImage::Format_RGBA8888 && !premultiplied)
        image = image.convertToFormat(QImage::Format_RGBA8888);
    uchar *bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    const int width = image.width(), height = image.height();
    parallelFor(height, qint64(width) * height, [&](int first, int last) {
    for (int y = first; y < last; ++y) {
        uchar *p = bits + y * stride;
        for (int x = 0; x < width; ++x, p += 4) {
            const float a = p[3] / 255.0f;
            if (a <= 0)
                continue;
            const float unpremultiply = premultiplied ? 1.0f / a : 1.0f;
            float r = p[0] / 255.0f * unpremultiply, g = p[1] / 255.0f * unpremultiply, b = p[2] / 255.0f * unpremultiply;
            gradePixel(r, g, b, color);
            if (color.lut)
                color.lut->apply(r, g, b);
            const float v = vignetteFactor((x + 0.5f) / width, (y + 0.5f) / height, color, float(width) / std::max(1, height));
            r = std::clamp(r * v, 0.0f, 1.0f); g = std::clamp(g * v, 0.0f, 1.0f); b = std::clamp(b * v, 0.0f, 1.0f);
            const float scale = premultiplied ? a : 1.0f;
            p[0] = uchar(std::lround(r * scale * 255));
            p[1] = uchar(std::lround(g * scale * 255));
            p[2] = uchar(std::lround(b * scale * 255));
        }
    }
    });
}

QImage Compositor::flatten(const FrameLayers &frame, QSize size)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(frame.transparent ? Qt::transparent : Qt::black);
    QPainter painter(&image);
    const double sx = double(size.width()) / qMax(1, frame.width);
    const double sy = double(size.height()) / qMax(1, frame.height);
    // QPainter has the separable modes; the rest draw Normal here and
    // exactly on the GPU.
    static const QHash<int, QPainter::CompositionMode> modes{
        {effects::Darken, QPainter::CompositionMode_Darken}, {effects::Multiply, QPainter::CompositionMode_Multiply},
        {effects::ColorBurn, QPainter::CompositionMode_ColorBurn}, {effects::Lighten, QPainter::CompositionMode_Lighten},
        {effects::Screen, QPainter::CompositionMode_Screen}, {effects::ColorDodge, QPainter::CompositionMode_ColorDodge},
        {effects::LinearDodge, QPainter::CompositionMode_Plus}, {effects::Overlay, QPainter::CompositionMode_Overlay},
        {effects::SoftLight, QPainter::CompositionMode_SoftLight}, {effects::HardLight, QPainter::CompositionMode_HardLight},
        {effects::Difference, QPainter::CompositionMode_Difference}, {effects::Exclusion, QPainter::CompositionMode_Exclusion}};

    // Draws one layer with `p`, which is set to the layer's opacity; the
    // caller has picked the blend mode.
    auto drawLayer = [&](QPainter &p, const Layer &layer) {
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setRenderHint(QPainter::Antialiasing);
        // Mask Opacity: the masked area at that much (software masks are
        // hard-edged, so it's the whole layer's).
        p.setOpacity(layer.opacity * (layer.maskShape > 0 ? layer.maskOpacity : 1.0));
        if (layer.kind == Layer::Solid) {
            p.scale(sx, sy);
            p.translate(layer.center + layer.anchor);
            p.rotate(layer.rotation);
            p.translate(-layer.anchor);
            p.fillRect(QRectF(-layer.size.width() / 2, -layer.size.height() / 2, layer.size.width(), layer.size.height()), layer.solid);
            return;
        }
        const QSize pixels = QSizeF(layer.size.width() * sx, layer.size.height() * sy).toSize().expandedTo(QSize(1, 1));
        QImage source = sourceImage(layer, pixels);
        if (source.isNull())
            return;
        if (layer.source.active()) {
            const double native = layer.kind == Layer::Frame && layer.frame ? double(layer.frame->display.width()) : double(source.width());
            processSource(source, layer.source, source.width() / std::max(1.0, native));
        }
        if (layer.color.active && !layer.silhouette) {
            if (layer.colorMask.shape > 0) {
                // A Lumetri mask: graded inside, as it was outside.
                const QImage before = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                grade(source, layer.color);
                source = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                Layer::ColorMask m = layer.colorMask;
                m.layerSize = layer.size;
                const QImage cover = layerfx::maskCoverage(m, source.size()); // inverted and faded already
                uchar *bits = source.bits();
                const qsizetype stride = source.bytesPerLine();
                const int w = source.width();
                parallelFor(source.height(), qint64(w) * source.height(), [&](int first, int last) {
                for (int y = first; y < last; ++y) {
                    QRgb *out = reinterpret_cast<QRgb *>(bits + y * stride);
                    const QRgb *in = reinterpret_cast<const QRgb *>(before.constScanLine(y));
                    const uchar *c = cover.constScanLine(y);
                    for (int x = 0; x < w; ++x) {
                        const double t = c[x] / 255.0;
                        auto mix = [t](int a, int b) { return int(std::lround(a + (b - a) * t)); };
                        out[x] = qRgba(mix(qRed(in[x]), qRed(out[x])), mix(qGreen(in[x]), qGreen(out[x])), mix(qBlue(in[x]), qBlue(out[x])),
                                       qAlpha(in[x]));
                    }
                }
                });
            } else {
                grade(source, layer.color);
            }
        }
        // Shadows too, so they take the shape the stylize passes leave.
        if (!layer.styles.isEmpty())
            stylize::apply(source, layer.styles);
        const QRectF rect(-layer.size.width() / 2, -layer.size.height() / 2, layer.size.width(), layer.size.height());
        // The opacity mask in layer coordinates; software masks are
        // hard-edged, the GPU feathers them.
        QPainterPath maskShape;
        if (layer.maskShape > 0) {
            const QRectF box(rect.x() + layer.maskRect.x() * rect.width(), rect.y() + layer.maskRect.y() * rect.height(),
                             layer.maskRect.width() * rect.width(), layer.maskRect.height() * rect.height());
            maskShape = maskshape::path(layer.maskShape, box, layer.maskRotation, layer.maskExpansion, layer.maskPoints);
            QPainterPath all;
            all.addRect(rect.adjusted(-1, -1, 1, 1));
            if (layer.maskInvert)
                maskShape = all.subtracted(maskShape);
            // The other masks add their areas.
            for (const layerfx::Pass::Mask &other : layer.maskMore) {
                const QRectF otherBox(rect.x() + other.rect.x() * rect.width(), rect.y() + other.rect.y() * rect.height(),
                                      other.rect.width() * rect.width(), other.rect.height() * rect.height());
                const QPainterPath shape = maskshape::path(other.shape, otherBox, other.rotation, other.expansion, other.points);
                maskShape = maskShape.united(other.invert ? all.subtracted(shape) : shape);
            }
        }
        QRectF drawRect = rect;
        if (layer.silhouette || layer.pad > 0 || !layer.fx.isEmpty()) {
            // Crop and mask go into the picture itself here, before the
            // blur spreads it into the padding or a layer effect moves it,
            // as the GPU's source pass does.
            source = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            if (!layer.crop.isNull() || layer.maskShape > 0) {
                QImage keep(source.size(), QImage::Format_ARGB32_Premultiplied);
                keep.fill(Qt::transparent);
                QPainter kp(&keep);
                kp.setRenderHint(QPainter::Antialiasing);
                kp.scale(source.width() / rect.width(), source.height() / rect.height());
                kp.translate(-rect.topLeft());
                QPainterPath area;
                area.addRect(rect.adjusted(rect.width() * layer.crop.left(), rect.height() * layer.crop.top(),
                                           -rect.width() * layer.crop.right(), -rect.height() * layer.crop.bottom()));
                if (layer.maskShape > 0)
                    area = area.intersected(maskShape);
                kp.fillPath(area, Qt::white);
                kp.end();
                QPainter sp(&source);
                sp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                sp.drawImage(0, 0, keep);
            }
            if (layer.silhouette) {
                QPainter sp(&source);
                sp.setCompositionMode(QPainter::CompositionMode_SourceIn);
                sp.fillRect(source.rect(), layer.silhouetteColor);
            }
            if (layer.pad > 0) {
                const int px = int(std::ceil(layer.pad * source.width() / std::max(1.0, rect.width())));
                const int py = int(std::ceil(layer.pad * source.height() / std::max(1.0, rect.height())));
                QImage padded(source.width() + 2 * px, source.height() + 2 * py, QImage::Format_ARGB32_Premultiplied);
                padded.fill(Qt::transparent);
                QPainter pp(&padded);
                pp.drawImage(px, py, source);
                pp.end();
                drawRect = rect.adjusted(-px * rect.width() / source.width(), -py * rect.height() / source.height(),
                                         px * rect.width() / source.width(), py * rect.height() / source.height());
                source = padded;
            }
        }
        if (layer.blur > 0.5 && layer.blurAngle < 0) {
            // Blurriness is in sequence pixels; the picture may be larger
            // or smaller than it's drawn, so the sigma follows its pixels.
            // Very wide blurs work on a smaller copy to stay fast.
            const double perUnit = source.width() / qMax(1.0, drawRect.width());
            double sigma = layer.blur / 3 * perUnit;
            const double shrink = qMax(1.0, sigma / 4);
            if (shrink > 1.5) {
                const QSize full = source.size();
                source = source.scaled((QSizeF(full) / shrink).toSize().expandedTo(QSize(1, 1)), Qt::IgnoreAspectRatio,
                                       Qt::SmoothTransformation);
                gaussianBlur(source, sigma / shrink);
                source = source.scaled(full, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            } else {
                gaussianBlur(source, sigma);
            }
        } else if (layer.blur > 0.5) {
            // Directional Blur: a box downscale along any angle is close
            // enough for the software path.
            const double factor = qMax(1.0, layer.blur * sx / 2);
            const QSize small = (QSizeF(source.size()) / factor).toSize().expandedTo(QSize(1, 1));
            source = source.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                         .scaled(source.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
        if (!layer.fx.isEmpty()) {
            layerfx::apply(source, layer.fx);
            if (layer.silhouette) {
                QPainter sp(&source);
                sp.setCompositionMode(QPainter::CompositionMode_SourceIn);
                sp.fillRect(source.rect(), layer.silhouetteColor);
            }
        }
        p.save();
        p.scale(sx, sy);
        p.translate(layer.center + layer.anchor);
        p.rotate(layer.rotation);
        p.translate(-layer.anchor);
        if (!(layer.silhouette || layer.pad > 0 || !layer.fx.isEmpty())) {
            if (!layer.crop.isNull())
                p.setClipRect(rect.adjusted(rect.width() * layer.crop.left(), rect.height() * layer.crop.top(),
                                            -rect.width() * layer.crop.right(), -rect.height() * layer.crop.bottom()),
                              Qt::IntersectClip);
            if (layer.maskShape > 0)
                p.setClipPath(maskShape, Qt::IntersectClip);
        }
        p.drawImage(drawRect, source);
        p.restore();
    };

    for (const Layer &drawn : frame.layers) {
        // A motion-blurred layer draws as the average of its samples.
        Layer blurred;
        if (!drawn.motionSamples.isEmpty())
            blurred = motionblur::flattened(drawn, frame, size);
        const Layer &layer = drawn.motionSamples.isEmpty() ? drawn : blurred;
        if (layer.kind == Layer::Transition) {
            // Both sides drawn alone, then mixed pixel by pixel.
            const QImage from = layer.from ? flatten(*layer.from, size) : QImage();
            const QImage to = layer.to ? flatten(*layer.to, size) : QImage();
            if (!from.isNull() && !to.isNull()) {
                painter.save();
                painter.setOpacity(layer.opacity);
                painter.drawImage(0, 0, transitions::render(from, to, layer.transition, QSizeF(frame.width, frame.height)));
                painter.restore();
            }
            continue;
        }
        if (!layer.matte) {
            painter.save();
            painter.setCompositionMode(modes.value(layer.blend, QPainter::CompositionMode_SourceOver));
            drawLayer(painter, layer);
            painter.restore();
            continue;
        }
        // Track Matte Key: the layer alone, cut by the matte's alpha or
        // luma, then blended in.
        QImage alone(size, QImage::Format_ARGB32_Premultiplied);
        alone.fill(Qt::transparent);
        {
            QPainter p(&alone);
            drawLayer(p, layer);
        }
        const QImage matte = flatten(*layer.matte, size).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < size.height(); ++y) {
            QRgb *px = reinterpret_cast<QRgb *>(alone.scanLine(y));
            const QRgb *m = reinterpret_cast<const QRgb *>(matte.constScanLine(y));
            for (int x = 0; x < size.width(); ++x) {
                float k = layer.matteLuma ? luma(qRed(m[x]), qGreen(m[x]), qBlue(m[x])) / 255.0f : qAlpha(m[x]) / 255.0f;
                if (layer.matteInvert)
                    k = 1 - k;
                const QRgb c = px[x];
                px[x] = qRgba(int(qRed(c) * k + 0.5f), int(qGreen(c) * k + 0.5f), int(qBlue(c) * k + 0.5f), int(qAlpha(c) * k + 0.5f));
            }
        }
        painter.save();
        painter.setCompositionMode(modes.value(layer.blend, QPainter::CompositionMode_SourceOver));
        painter.drawImage(0, 0, alone);
        painter.restore();
    }
    return image;
}

void gradeColor(float &r, float &g, float &b, const ColorParams &c)
{
    gradePixel(r, g, b, c);
}

int shutterSamples(double sourceFps, double sequenceFps, double speed, double angle)
{
    if (sourceFps <= 0 || sequenceFps <= 0 || speed <= 0)
        return 1;
    const double perFrame = sourceFps * speed / sequenceFps;
    if (perFrame < 1.5)
        return 1;
    return std::clamp(int(std::floor(perFrame * std::clamp(angle, 0.0, 360.0) / 360.0 + 0.5)), 1, 16);
}
