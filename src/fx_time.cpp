#include "compositor.h"

#include "mediainfo.h"

#include <QDate>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <cmath>

// Time effects (Echo, Ghosting, Posterize Time) and the Video category's
// burn-ins (Simple Text, Clip Name, Timecode, Metadata & Timecode Burn-in).

namespace {

qint64 decoderKey(int sequenceId, int clipId) { return (qint64(sequenceId) << 32) | quint32(clipId); }

}

double Compositor::posterizeTime(const TimelineState &state, const Clip &clip, double frame)
{
    const Effect *poster = clip.effect("posterizeTime");
    if (!poster || !poster->enabled)
        return frame;
    // Steps of the chosen rate, counted from the sequence's start, so
    // clips side by side step together as in Premiere.
    const double rate = qMax(0.1, poster->param("rate", clip.sourceAt(frame)));
    const double step = state.fps() / rate;
    if (step <= 1)
        return frame;
    return qMax(double(clip.start), std::floor(frame / step + 1e-6) * step);
}

bool Compositor::echo(const TimelineState &state, int sequenceId, const Clip &clip, const QString &mediaPath, double frame,
                      Layer *layer)
{
    const Effect *echoFx = clip.effect("echo");
    const Effect *ghost = clip.effect("ghosting");
    if ((!echoFx || !echoFx->enabled) && (!ghost || !ghost->enabled))
        return false;
    if (layer->kind != Layer::Frame || !layer->frame)
        return false;
    // Ghosting is a fixed Echo: three fading pictures of the frames just
    // gone, laid over the current one.
    double seconds = -2 / state.fps(), start = 1, decay = 0.5;
    int count = 3, op = 5;
    if (echoFx && echoFx->enabled) {
        const double time = clip.sourceAt(frame);
        seconds = echoFx->param("time", time);
        count = qBound(0, int(echoFx->param("count", time)), 30);
        start = echoFx->param("start", time);
        decay = echoFx->param("decay", time);
        op = int(echoFx->param("operator", time));
    }
    if (count <= 0 || std::abs(seconds) < 1e-6)
        return false;

    // Frames of this clip already decoded stay around while it echoes, so
    // playing forward mostly finds the past ones here.
    const qint64 key = decoderKey(sequenceId, clip.id);
    EchoCache &echo = m_echoFrames[key];
    echo.used = m_tick;
    auto &cache = echo.frames;
    const qint64 last = qMax<qint64>(0, state.sourceFrames(clip) - 1);
    auto sourceFrame = [&](double f) {
        const double t = clip.sourceAt(f);
        return clip.sourceUs >= 0 ? qBound<qint64>(0, qint64(std::floor(t)), last) : qint64(std::floor(t));
    };
    const qint64 now = sourceFrame(frame);
    cache[now] = layer->frame;
    auto fetch = [&](int k) -> VideoFramePtr {
        const qint64 wanted = sourceFrame(frame + k * seconds * state.fps());
        if (auto it = cache.find(wanted); it != cache.end())
            return it->second;
        VideoDecoder *decoder = video(key | (qint64(k) << 52), mediaPath);
        if (!decoder || !decoder->isOpen())
            return nullptr;
        const qint64 us = std::llround(wanted * 1e6 * state.fpsDen / state.fpsNum * MediaInfo::interpretation(clip.path));
        VideoFramePtr picture = decoder->frame(us);
        if (picture)
            cache[wanted] = picture;
        return picture;
    };

    auto nested = std::make_shared<FrameLayers>();
    const QSizeF size = layer->size;
    nested->width = qMax(1, int(std::lround(size.width())));
    nested->height = qMax(1, int(std::lround(size.height())));
    // Composites keep the clip's transparency; the arithmetic operators
    // work on black, as Premiere's do.
    nested->transparent = op >= 4;
    auto picture = [&](const VideoFramePtr &f, double opacity, int blend) {
        Layer l;
        l.kind = Layer::Frame;
        l.frame = f;
        l.size = QSizeF(nested->width, nested->height);
        l.center = QPointF(nested->width / 2.0, nested->height / 2.0);
        l.opacity = qBound(0.0, opacity, 1.0);
        l.blend = blend;
        return l;
    };
    static const int blends[4] = {effects::LinearDodge, effects::Lighten, effects::Darken, effects::Screen};
    QVector<Layer> echoes;
    for (int k = 1; k <= count; ++k)
        if (VideoFramePtr f = fetch(k)) {
            const double intensity = start * std::pow(decay, k);
            if (op <= 3)
                echoes.append(picture(f, intensity, blends[op]));
            else if (op == 6)
                echoes.append(picture(f, 1.0 / (k + 1), effects::Normal));
            else
                echoes.append(picture(f, intensity, effects::Normal));
        }
    const Layer current = picture(layer->frame, op == 6 ? 1.0 : start, effects::Normal);
    if (op == 4) {
        // Composite In Back: the oldest echo at the bottom, now on top.
        for (int i = echoes.size() - 1; i >= 0; --i)
            nested->layers.append(echoes[i]);
        nested->layers.append(current);
    } else if (op == 5) {
        nested->layers.append(current);
        for (int i = echoes.size() - 1; i >= 0; --i)
            nested->layers.append(echoes[i]);
    } else {
        nested->layers.append(current);
        nested->layers += echoes;
    }
    // Forget frames further back (or ahead) than the echoes reach.
    const qint64 reach = qint64(std::ceil(std::abs(count * seconds * state.fps() * clip.speed))) + 2;
    for (auto it = cache.begin(); it != cache.end();)
        it = std::abs(it->first - now) > reach ? cache.erase(it) : std::next(it);
    // A long echo reaches far, but only `count` frames are drawn at a time:
    // keep those and a few either side, not every frame in between (each is a
    // whole decoded picture).
    const size_t keep = size_t(count) * 2 + 8;
    while (cache.size() > keep) {
        auto first = cache.begin(), last = std::prev(cache.end());
        cache.erase(std::abs(first->first - now) > std::abs(last->first - now) ? first : last);
    }
    layer->kind = Layer::Nested;
    layer->nested = nested;
    layer->frame.reset();
    return true;
}

namespace {

QString burnTimecode(const TimelineState &state, qint64 frame, int format)
{
    if (format == 1)
        return QString::number(frame);
    if (format == 2 || format == 3) {
        // Feet and frames: 16 frames a foot on 35mm, 40 on 16mm.
        const int perFoot = format == 2 ? 16 : 40;
        return QString("%1+%2").arg(frame / perFoot).arg(frame % perFoot, 2, 10, QChar('0'));
    }
    return state.timecode(frame);
}

// One line of text on a dark box, `height` pixels tall.
QImage textBox(const QString &text, double height, double boxOpacity, const QColor &color, Qt::Alignment align, double width = 0)
{
    QFont font("Noto Sans Mono");
    font.setStyleHint(QFont::Monospace);
    font.setPixelSize(qMax(4, int(std::lround(height * 0.72))));
    // Measured on an image like the one it's drawn on, so the box fits.
    QImage probe(1, 1, QImage::Format_ARGB32_Premultiplied);
    const QFontMetricsF metrics(font, &probe);
    const double pad = height * 0.18;
    const double textWidth = metrics.boundingRect(text).width() * 1.04 + 2;
    const QSize size(qMax(1, int(std::ceil(qMax(width, textWidth + 2 * pad)))), qMax(1, int(std::ceil(height))));
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    if (boxOpacity > 0)
        p.fillRect(image.rect(), QColor(0, 0, 0, qBound(0, int(boxOpacity * 255), 255)));
    p.setFont(font);
    p.setPen(color);
    p.drawText(QRectF(pad, 0, size.width() - 2 * pad, size.height()), int(align | Qt::AlignVCenter), text);
    return image;
}

}

void Compositor::burnIns(const TimelineState &state, const Clip &clip, double frame, double time, double scale,
                         const Layer &layer, QVector<Layer> *out)
{
    const double motionScale = clip.param("motion", "scale", time, 100) / 100.0;
    // The clip's own size before Motion's scale: burn-ins are sized in it.
    const QSizeF base = layer.size / qMax(1e-6, motionScale);
    auto place = [&](const QImage &image, double fx, double fy, Qt::Alignment align) {
        // `image` is drawn at `scale` output pixels per clip pixel; (fx, fy)
        // is its anchor point as fractions of the clip.
        if (image.isNull())
            return;
        Layer l;
        l.kind = Layer::Image;
        l.image = image;
        l.size = QSizeF(image.size()) / qMax(1e-6, scale) * motionScale;
        double x = (fx - 0.5) * layer.size.width(), y = (fy - 0.5) * layer.size.height();
        if (align & Qt::AlignLeft)
            x += l.size.width() / 2;
        else if (align & Qt::AlignRight)
            x -= l.size.width() / 2;
        const QPointF offset(x, y);
        // Same pivot and turn as the clip, so the text moves with it.
        l.center = layer.center + offset;
        l.anchor = layer.anchor - offset;
        l.rotation = layer.rotation;
        l.opacity = layer.opacity;
        out->append(l);
    };
    auto alignment = [](double choice) {
        return choice < 0.5 ? Qt::AlignLeft : choice < 1.5 ? Qt::AlignHCenter : Qt::AlignRight;
    };
    const QString name = clip.name.isEmpty() ? QFileInfo(clip.path).completeBaseName() : clip.name;

    for (const Effect &e : clip.effects) {
        if (!e.enabled)
            continue;
        const double height = base.height() * scale;
        if (e.type == "simpleText") {
            const QString text = e.strings.value("text").toString();
            if (text.isEmpty())
                continue;
            const Qt::Alignment align = alignment(e.param("align", time));
            const double size = e.param("size", time) / 100 * height * 0.4;
            place(textBox(text, size, e.param("background", time) / 100, QColor(e.strings.value("color", "#ffffff").toString()), align),
                  e.param("x", time) / 100, e.param("y", time) / 100, align);
        } else if (e.type == "clipName") {
            const Qt::Alignment align = alignment(e.param("align", time));
            const QString text = e.param("display", time) >= 0.5 ? QFileInfo(clip.path).fileName() : name;
            place(textBox(text, e.param("size", time) / 100 * height * 0.4, e.param("opacity", time) / 100, Qt::white, align),
                  e.param("x", time) / 100, e.param("y", time) / 100, align);
        } else if (e.type == "timecode") {
            const int source = int(e.param("source", time));
            const int format = int(e.param("format", time));
            qint64 number = source == 0 ? qint64(std::floor(time)) : source == 1 ? qint64(std::floor(frame - clip.start))
                                                                              : qint64(std::floor(frame));
            number += qint64(e.param("offset", time));
            QString text = burnTimecode(state, number, format);
            const int label = int(e.param("label", time));
            if (label > 0) {
                // Auto names the clip's own video track.
                int number = label - 1;
                if (label == 1) {
                    number = 0;
                    for (int t = 0; t <= clip.track && t < state.tracks.size(); ++t)
                        number += state.tracks[t].video;
                }
                text = QString("V%1 %2").arg(number).arg(text);
            }
            place(textBox(text, e.param("size", time) / 100 * height * 0.4, e.param("opacity", time) / 100, Qt::white, Qt::AlignHCenter),
                  e.param("x", time) / 100, e.param("y", time) / 100, Qt::AlignHCenter);
        } else if (e.type == "metadataBurnIn") {
            const double size = e.param("size", time) / 100 * height * 0.4;
            const double box = e.param("opacity", time) / 100;
            const char *keys[4] = {"topLeft", "topRight", "bottomLeft", "bottomRight"};
            for (int corner = 0; corner < 4; ++corner) {
                QString text;
                switch (int(e.param(keys[corner], time))) {
                case 1: text = burnTimecode(state, qint64(std::floor(time)), 0); break;
                case 2: text = state.timecode(qint64(std::floor(frame))); break;
                case 3: text = name; break;
                case 4: text = QFileInfo(clip.path).fileName(); break;
                case 5: text = QString::number(qint64(std::floor(time))); break;
                case 6: text = QDate::currentDate().toString(Qt::ISODate); break;
                default: continue;
                }
                const bool right = corner % 2 == 1, bottom = corner >= 2;
                const double margin = 0.03;
                place(textBox(text, size, box, Qt::white, right ? Qt::AlignRight : Qt::AlignLeft),
                      right ? 1 - margin : margin, bottom ? 1 - margin - size / qMax(1.0, height) / 2 : margin + size / qMax(1.0, height) / 2,
                      right ? Qt::AlignRight : Qt::AlignLeft);
            }
        }
    }
}

bool Compositor::radialShadow(const Clip &clip, double time, double motionScale, const Layer &layer, QSizeF frame,
                              QVector<Layer> *out)
{
    const Effect *e = clip.effect("radialShadow");
    if (!e || !e->enabled || layer.opacity <= 0.001 || layer.kind == Layer::Solid)
        return false;
    // The clip's shape, enlarged away from the light by the projection
    // distance, as a point light throws it onto a wall behind.
    const QPointF light(frame.width() / 2 + e->param("x", time), frame.height() / 2 + e->param("y", time));
    const double k = 1 + e->param("distance", time) / 100;
    Layer shadow = layer;
    shadow.silhouette = true;
    shadow.silhouetteColor = QColor(e->strings.value("color", "#000000").toString());
    shadow.opacity = layer.opacity * e->param("opacity", time) / 100;
    shadow.center = light + (layer.center + layer.anchor - light) * k - layer.anchor * k;
    shadow.anchor = layer.anchor * k;
    shadow.size = layer.size * k;
    shadow.blur = layer.blur + e->param("softness", time) * motionScale;
    shadow.blurAngle = -1;
    shadow.pad = shadow.blur;
    shadow.color = ColorParams();
    if (shadow.opacity > 0.001)
        out->append(shadow);
    return e->param("shadowOnly", time) >= 0.5;
}
