#include "captionanim.h"

#include "effects.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace captionanim {

namespace {

struct Word {
    QString text;
    double start = 0; // frames from the caption's start
    double end = 0;
    int line = 0;
    bool emphasis = false;
    QString emoji;
};

QString bare(const QString &word)
{
    static const QRegularExpression edges("^[^\\w']+|[^\\w']+$");
    QString w = word.toLower();
    w.remove(edges);
    return w;
}

QVector<Word> wordsOf(const Caption &caption, const CaptionStyle &style)
{
    QVector<Word> out;
    if (!caption.words.isEmpty()) {
        for (const QJsonValue v : caption.words) {
            const QJsonObject o = v.toObject();
            out.append({o.value("text").toString(), o.value("start").toDouble(), o.value("end").toDouble(), o.value("line").toInt()});
        }
    } else {
        // Plain captions: the words share the time by their length, lines
        // as the text breaks them.
        const QStringList lines = caption.text.split('\n');
        qsizetype letters = 0;
        for (const QString &line : lines)
            for (const QString &w : line.split(' ', Qt::SkipEmptyParts))
                letters += w.size() + 1;
        double at = 0;
        for (int l = 0; l < lines.size(); ++l)
            for (const QString &w : lines[l].split(' ', Qt::SkipEmptyParts)) {
                const double length = letters ? double(caption.duration) * (w.size() + 1) / letters : 0;
                out.append({w, at, at + length, l});
                at += length;
            }
    }
    // The longest word is the one auto emphasis picks.
    int longest = -1;
    for (int i = 0; i < out.size(); ++i)
        if (longest < 0 || bare(out[i].text).size() > bare(out[longest].text).size())
            longest = i;
    for (int i = 0; i < out.size(); ++i) {
        if (style.uppercase)
            out[i].text = out[i].text.toUpper();
        out[i].emphasis = emphasized(style, out[i].text, i == longest && bare(out[i].text).size() >= 6, &out[i].emoji);
    }
    return out;
}

QFont fontFor(const CaptionStyle &style, int height)
{
    QString family = style.font;
    if (style.id == 0 && !effects::graphicsOptions().captionFont.isEmpty())
        family = effects::graphicsOptions().captionFont;
    QFont font(QFontDatabase::hasFamily(family) ? family : QStringLiteral("Noto Sans"));
    font.setPixelSize(std::max(6, int(height * style.size / 100.0)));
    font.setWeight(style.bold ? QFont::Bold : QFont::Medium);
    font.setItalic(style.italic);
    return font;
}

double easeOutBack(double t)
{
    const double c1 = 1.70158, c3 = c1 + 1;
    return 1 + c3 * std::pow(t - 1, 3) + c1 * std::pow(t - 1, 2);
}

struct Layout {
    QVector<QRectF> boxes; // each word's box, at rest
    QRectF bounds;
    double space = 0;
};

Layout layOut(const QVector<Word> &words, const QFont &font, const CaptionStyle &style, QSize size, const QString &place)
{
    Layout layout;
    const QFontMetricsF metrics(font);
    QFont big = font;
    big.setPixelSize(int(font.pixelSize() * style.emphasisScale));
    const QFontMetricsF bigMetrics(big);
    layout.space = metrics.horizontalAdvance(' ');
    int lines = 0;
    for (const Word &w : words)
        lines = std::max(lines, w.line + 1);
    QVector<double> lineWidth(lines, 0), lineHeight(lines, metrics.height());
    QVector<double> widths;
    for (const Word &w : words) {
        const QString shown = w.emoji.isEmpty() ? w.text : w.text + " " + w.emoji;
        const double width = (w.emphasis ? bigMetrics : metrics).horizontalAdvance(shown);
        widths.append(width);
        lineWidth[w.line] += width + (lineWidth[w.line] > 0 ? layout.space : 0);
        if (w.emphasis)
            lineHeight[w.line] = std::max(lineHeight[w.line], bigMetrics.height());
    }
    double total = 0;
    for (double h : lineHeight)
        total += h;
    const QRectF safe = safeArea(size);
    const double margin = size.height() * style.margin / 100.0;
    const double left = std::max(safe.left() * size.width(), size.width() * 0.05);
    const double right = std::min(safe.right() * size.width(), size.width() * 0.95);
    const double top = std::max(safe.top() * size.height(), margin);
    const double bottom = std::min(safe.bottom() * size.height(), size.height() - margin);
    double y = place == "Top" ? top : place == "Middle" ? (top + bottom - total) / 2 : bottom - total;
    QVector<double> x(lines);
    for (int l = 0; l < lines; ++l)
        x[l] = style.align == "Left" ? left : style.align == "Right" ? right - lineWidth[l] : (left + right - lineWidth[l]) / 2;
    QVector<double> lineTop(lines);
    for (int l = 0; l < lines; ++l) {
        lineTop[l] = y;
        y += lineHeight[l];
    }
    for (int i = 0; i < words.size(); ++i) {
        const int l = words[i].line;
        const double h = lineHeight[l];
        layout.boxes.append(QRectF(x[l], lineTop[l], widths[i], h));
        x[l] += widths[i] + layout.space;
        layout.bounds = layout.bounds.isNull() ? layout.boxes.last() : layout.bounds.united(layout.boxes.last());
    }
    return layout;
}

QString placeOf(const Caption &caption, const CaptionStyle &style)
{
    return caption.place.isEmpty() ? style.position : caption.place;
}

} // namespace

bool animated(const Caption &caption, const CaptionStyle &style)
{
    return style.animation != "none" || !caption.words.isEmpty() || !caption.place.isEmpty() || !style.keywords.isEmpty()
           || style.autoEmphasis || style.uppercase;
}

bool emphasized(const CaptionStyle &style, const QString &word, bool longestInCaption, QString *emoji)
{
    const QString w = bare(word);
    for (const QString &k : style.keywords) {
        const QString key = bare(k.section('=', 0, 0));
        if (!key.isEmpty() && key == w) {
            if (emoji)
                *emoji = k.section('=', 1).trimmed();
            return true;
        }
    }
    return style.autoEmphasis && longestInCaption;
}

QRectF safeArea(QSize frame)
{
    // Vertical video: the platforms' overlays cover the top (account and
    // tabs), the bottom (description, sound) and the right (buttons).
    if (frame.height() > frame.width() * 1.3)
        return QRectF(0.06, 0.14, 0.78, 0.58);
    return QRectF(0.05, 0.05, 0.9, 0.9);
}

QRectF captionBox(const Caption &caption, const CaptionStyle &style, QSize frame, const QString &place)
{
    const QVector<Word> words = wordsOf(caption, style);
    const QFont font = fontFor(style, frame.height());
    const Layout layout = layOut(words, font, style, frame, place);
    const double pad = font.pixelSize() * 0.3;
    const QRectF r = layout.bounds.adjusted(-pad, -pad, pad, pad);
    return QRectF(r.x() / frame.width(), r.y() / frame.height(), r.width() / frame.width(), r.height() / frame.height());
}

QString dodge(const Caption &caption, const CaptionStyle &style, QSize frame, const QVector<QRectF> &faces)
{
    auto clear = [&](const QString &place) {
        const QRectF box = captionBox(caption, style, frame, place);
        for (const QRectF &face : faces)
            if (box.intersects(face))
                return false;
        return true;
    };
    const QString own = style.position;
    if (clear(own))
        return {};
    for (const QString &place : {QStringLiteral("Bottom"), QStringLiteral("Top"), QStringLiteral("Middle")})
        if (place != own && clear(place))
            return place;
    return {};
}

QImage render(const Caption &caption, const CaptionStyle &style, qint64 frame, double fps, QSize size)
{
    QImage image(size.expandedTo(QSize(16, 9)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    const QVector<Word> words = wordsOf(caption, style);
    if (words.isEmpty())
        return image;
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    const QFont font = fontFor(style, image.height());
    const Layout layout = layOut(words, font, style, image.size(), placeOf(caption, style));
    const QFontMetricsF metrics(font);
    const double t = double(frame);
    const double pad = font.pixelSize() * 0.3;
    // The word being said: the last one started.
    int current = -1;
    for (int i = 0; i < words.size(); ++i)
        if (words[i].start <= t)
            current = i;
    const QString animation = style.animation;
    const double fpsSafe = std::max(1.0, fps);

    if (style.backgroundOpacity > 0 && animation != "box") {
        QColor bg(style.background);
        bg.setAlphaF(std::clamp(style.backgroundOpacity / 100.0, 0.0, 1.0));
        QRectF box = layout.bounds;
        if (animation == "typewriter") {
            // The box grows with the words typed so far.
            box = QRectF();
            for (int i = 0; i <= current && i < words.size(); ++i)
                box = box.isNull() ? layout.boxes[i] : box.united(layout.boxes[i]);
        }
        if (!box.isNull())
            painter.fillRect(box.adjusted(-pad, -pad * 0.5, pad, pad * 0.5), bg);
    }

    const QColor base(style.color), lit(style.highlight), accent(style.emphasisColor);
    for (int i = 0; i < words.size(); ++i) {
        const Word &w = words[i];
        if (animation == "typewriter" && i > current)
            continue;
        QFont f = font;
        if (w.emphasis)
            f.setPixelSize(int(font.pixelSize() * style.emphasisScale));
        QString text = w.emoji.isEmpty() ? w.text : w.text + " " + w.emoji;
        const double length = std::max(1.0, w.end - w.start);
        const double progress = std::clamp((t - w.start) / length, 0.0, 1.0);
        const double since = (t - w.start) / fpsSafe; // seconds into the word
        QRectF box = layout.boxes[i];
        double scale = 1, lift = 0;
        QColor color = w.emphasis ? accent : base;
        const bool now = i == current;
        if (now && animation == "pop") {
            scale = 1 + 0.18 * easeOutBack(std::clamp(since / 0.12, 0.0, 1.0)) - 0.06 * std::clamp((since - 0.12) / 0.1, 0.0, 1.0);
            color = lit;
        } else if (now && animation == "bounce") {
            lift = -std::sin(M_PI * std::clamp(since / 0.22, 0.0, 1.0)) * f.pixelSize() * 0.28;
            color = lit;
        } else if (now && animation == "box") {
            QColor fill = lit;
            painter.setPen(Qt::NoPen);
            painter.setBrush(fill);
            painter.drawRoundedRect(box.adjusted(-pad * 0.6, -pad * 0.2, pad * 0.6, pad * 0.2), pad * 0.6, pad * 0.6);
        } else if (animation == "typewriter" && now) {
            // Letters of the word being said appear as it goes.
            text = text.left(std::max<qsizetype>(1, qsizetype(std::ceil(text.size() * std::min(1.0, progress * 1.6)))));
        }
        const QFontMetricsF fm(f);
        QPainterPath path;
        path.addText(0, fm.ascent(), f, text);
        painter.save();
        const QPointF center = box.center();
        painter.translate(center.x(), center.y() + lift);
        painter.scale(scale, scale);
        painter.translate(-box.width() / 2, -box.height() / 2 + (box.height() - fm.height()) / 2);
        if (style.outline > 0) {
            QPen pen(QColor(style.outlineColor), f.pixelSize() * style.outline / 100.0 * 2);
            pen.setJoinStyle(Qt::RoundJoin);
            painter.strokePath(path, pen);
        }
        if (animation == "karaoke" && (now || i < current)) {
            // Said words are filled; the current one fills left to right.
            painter.fillPath(path, color);
            const double fill = i < current ? 1.0 : progress;
            painter.setClipRect(QRectF(0, -box.height(), fm.horizontalAdvance(text) * fill, box.height() * 3));
            painter.fillPath(path, lit);
        } else {
            painter.fillPath(path, color);
        }
        painter.restore();
    }
    return image;
}

QVector<Caption> build(const QVariantList &words, const Rules &rules, double fps)
{
    QVector<Caption> out;
    fps = std::max(1.0, fps);
    const qint64 pauseFrames = std::llround(rules.pauseSeconds * fps);
    const qint64 minFrames = std::max<qint64>(1, std::llround(rules.minSeconds * fps));
    const qint64 fillFrames = std::llround(rules.fillGapSeconds * fps);
    struct Pending {
        QVector<QVariantMap> words;
        QVector<int> lines;
    } pending;
    int line = 0, lineWords = 0, lineChars = 0;
    auto flush = [&] {
        if (pending.words.isEmpty())
            return;
        Caption c;
        c.start = pending.words.first().value("start").toLongLong();
        const qint64 end = pending.words.last().value("end").toLongLong();
        c.duration = std::max(minFrames, end - c.start);
        QStringList lineText;
        QJsonArray timed;
        for (int i = 0; i < pending.words.size(); ++i) {
            const QVariantMap &w = pending.words[i];
            const QString text = w.value("text").toString();
            while (lineText.size() <= pending.lines[i])
                lineText.append(QString());
            lineText[pending.lines[i]] += (lineText[pending.lines[i]].isEmpty() ? "" : " ") + text;
            timed.append(QJsonObject{{"text", text},
                                     {"start", double(w.value("start").toLongLong() - c.start)},
                                     {"end", double(w.value("end").toLongLong() - c.start)},
                                     {"line", pending.lines[i]}});
        }
        c.text = lineText.join('\n');
        c.words = timed;
        out.append(c);
        pending = {};
        line = lineWords = lineChars = 0;
    };
    for (int i = 0; i < words.size(); ++i) {
        const QVariantMap w = words[i].toMap();
        const QString text = w.value("text").toString().trimmed();
        if (text.isEmpty())
            continue;
        if (!pending.words.isEmpty()) {
            const QVariantMap &prev = pending.words.last();
            const bool pause = w.value("start").toLongLong() - prev.value("end").toLongLong() >= pauseFrames;
            const bool turn = w.value("speaker") != prev.value("speaker");
            if (pause || turn)
                flush();
        }
        // A word that would overflow the line starts the next one, or the
        // next caption when the lines are used up.
        if (lineWords > 0 && (lineWords >= rules.maxWordsPerLine || lineChars + 1 + text.size() > rules.maxCharsPerLine)) {
            if (line + 1 >= std::max(1, rules.linesPerCaption))
                flush();
            else {
                ++line;
                lineWords = lineChars = 0;
            }
        }
        pending.words.append(w);
        pending.lines.append(line);
        lineChars += (lineWords ? 1 : 0) + int(text.size());
        ++lineWords;
        if (rules.breakAtPunctuation) {
            if (text.endsWith('.') || text.endsWith('?') || text.endsWith('!'))
                flush();
            else if ((text.endsWith(',') || text.endsWith(';') || text.endsWith(':')) && lineWords > 1) {
                if (line + 1 >= std::max(1, rules.linesPerCaption))
                    flush();
                else {
                    ++line;
                    lineWords = lineChars = 0;
                }
            }
        }
    }
    flush();
    // No overlaps, and short gaps closed so captions don't blink.
    for (int i = 0; i + 1 < out.size(); ++i) {
        Caption &c = out[i];
        const qint64 next = out[i + 1].start;
        if (c.end() > next)
            c.duration = std::max<qint64>(1, next - c.start);
        else if (next - c.end() <= fillFrames)
            c.duration = next - c.start;
    }
    return out;
}

QStringList presetNames()
{
    return {"pop", "bounce", "typewriter", "box", "karaoke"};
}

CaptionStyle preset(const QString &name)
{
    CaptionStyle s;
    s.name = name;
    s.font = "Noto Sans";
    s.bold = true;
    s.size = 6.5;
    s.backgroundOpacity = 0;
    s.outline = 14;
    s.outlineColor = "#000000";
    s.position = "Bottom";
    s.margin = 18;
    s.uppercase = true;
    s.animation = presetNames().contains(name) ? name : "pop";
    if (name == "pop") {
        s.highlight = "#ffd23f";
    } else if (name == "bounce") {
        s.highlight = "#5ce07a";
    } else if (name == "typewriter") {
        s.font = "Noto Sans Mono";
        s.uppercase = false;
        s.bold = false;
        s.outline = 0;
        s.background = "#000000";
        s.backgroundOpacity = 70;
        s.size = 5;
        s.highlight = "#ffffff";
    } else if (name == "box") {
        s.highlight = "#7c4dff";
        s.outline = 0;
    } else if (name == "karaoke") {
        s.uppercase = false;
        s.highlight = "#ffd23f";
        s.outline = 10;
    }
    return s;
}

int install(TimelineState &state, const QVector<Caption> &made, CaptionStyle style, const QString &name)
{
    state.ensureCaptionTrack();
    const int track = state.activeCaptionTrack;
    int styleId = 0;
    for (const CaptionStyle &s : state.captionStyles)
        styleId = std::max(styleId, s.id);
    style.id = styleId + 1;
    style.name = name;
    state.captionStyles.append(style);
    state.captionTracks[track].style = style.id;
    state.captions.erase(std::remove_if(state.captions.begin(), state.captions.end(), [&](const Caption &c) { return c.track == track; }),
                         state.captions.end());
    int count = 0;
    for (const Caption &c : made) {
        const int id = state.addCaption(c.start, c.duration, c.text);
        for (Caption &added : state.captions)
            if (added.id == id) {
                added.words = c.words;
                added.track = track;
            }
        ++count;
    }
    state.showCaptions = true;
    return count;
}

} // namespace captionanim
