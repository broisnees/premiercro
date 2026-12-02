#include "compositor.h"

#include "audiotap.h"
#include "previewcache.h"

#include "audiodecoder.h"
#include "audiofx.h"
#include "mediainfo.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QtMath>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

namespace {

QString &cacheDirectory()
{
    static QString directory = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/premiercro";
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
        span.from = qMax<qint64>(0, clip.start - in / 2);
    if (out > 0 && state.adjacentAfter(clip))
        span.to = clip.end() + (out - out / 2);
    return span;
}

EdgeState edgeState(const TimelineState &state, const Clip &clip, double frame, bool audio)
{
    EdgeState s;
    const qint64 inLength = qMin(clip.transIn, clip.duration);
    const qint64 outLength = qMin(clip.transOut, clip.duration);
    auto maskFor = [](const QString &type) {
        return type == "wipe" ? 1 : type == "barnDoors" ? 2 : type == "irisRound" ? 3 : type == "irisBox" ? 4
             : type == "clockWipe" ? 5 : type == "wipeUp" ? 6 : type == "wipeDown" ? 7 : type == "wipeLeft" ? 8 : 0;
    };
    auto dip = [&](const QString &type) { return type == "dipBlack" || type == "dipWhite"; };

    // The incoming side: the clip appears.
    if (inLength > 0) {
        const bool neighbor = state.adjacentBefore(clip);
        const double from = neighbor ? double(clip.start - inLength / 2) : double(clip.start);
        if (frame >= from && frame < from + inLength) {
            const double t = qBound(0.0, (frame - from + 0.5) / inLength, 1.0);
            const QString &type = clip.transInType;
            if (audio) {
                s.opacity *= type == "constantPower" ? std::sin(t * M_PI / 2) : type == "exponential" ? t * t : t;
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
            } else if (maskFor(type)) {
                s.mask = maskFor(type);
                s.maskProgress = t;
            } else if (type == "push" || type == "slide") {
                s.shift = 1 - t;
            } else if (type == "crossZoom") {
                // Zooms out from close-up while the cut happens mid-way.
                s.zoom = 1 + 3 * (1 - t);
                s.opacity *= qBound(0.0, (t - 0.4) / 0.2, 1.0);
            } else if (type == "film") {
                s.opacity *= t * t * (3 - 2 * t);
            } else {
                s.opacity *= t;
                if (type == "additive" && neighbor)
                    s.blend = effects::LinearDodge;
            }
        }
    }
    // The outgoing side: the clip leaves.
    if (outLength > 0) {
        const bool neighbor = state.adjacentAfter(clip);
        const double from = neighbor ? double(clip.end() - outLength / 2) : double(clip.end() - outLength);
        if (frame >= from && frame < from + outLength) {
            const double t = qBound(0.0, (frame - from + 0.5) / outLength, 1.0);
            const QString &type = clip.transOutType;
            if (audio) {
                s.opacity *= type == "constantPower" ? std::cos(t * M_PI / 2) : type == "exponential" ? (1 - t) * (1 - t) : 1 - t;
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
            } else if (!neighbor) {
                s.opacity *= 1 - t; // a free edge fades out whatever the type
            } else if (type == "push") {
                s.shift = -t;
            } else if (type == "crossZoom") {
                s.zoom = 1 + 3 * t;
            } else if (type == "additive") {
                s.opacity *= 1 - t;
            }
            // Other types: the incoming clip draws over this one, which stays.
        }
    }
    return s;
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

VideoDecoder *Compositor::video(qint64 key, const QString &path)
{
    auto it = m_video.find(key);
    if (it == m_video.end() || it->second.path != path) {
        VideoEntry entry{std::make_unique<VideoDecoder>(path, m_options.hardwareDecode), path, 0};
        it = m_video.insert_or_assign(key, std::move(entry)).first;
    }
    it->second.used = m_tick;
    return it->second.decoder.get();
}
