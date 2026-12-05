#pragma once

#include "timelinestate.h"

#include <QImage>
#include <QRectF>
#include <QVariantList>

struct SequenceSet;

// Animated captions: word-by-word highlighting from the transcript's word
// times, the style presets that drive it (pop, bounce, typewriter,
// highlight box, karaoke fill), the line rules that cut a transcript into
// captions, keyword emphasis, and placement that moves a caption off a
// face while staying inside a vertical video's platform safe zone.
namespace captionanim {

// Whether a caption needs this renderer rather than the plain one.
bool animated(const Caption &caption, const CaptionStyle &style);

// The caption as it looks `frame` frames after it starts.
QImage render(const Caption &caption, const CaptionStyle &style, qint64 frame, double fps, QSize size);

// Where captions may go: the whole frame inset by the style's margin, or
// for a vertical (9x16) frame the area the TikTok, Reels and Shorts
// buttons and descriptions leave free. Fractions of the frame.
QRectF safeArea(QSize frame);

// The rectangle (in fractions of the frame) a caption covers at a placement:
// "Bottom", "Top" or "Middle".
QRectF captionBox(const Caption &caption, const CaptionStyle &style, QSize frame, const QString &place);

// The placement that keeps the caption off every face box (fractions of
// the frame), preferring the style's own position; "" when that one is
// already clear.
QString dodge(const Caption &caption, const CaptionStyle &style, QSize frame, const QVector<QRectF> &faces);

struct Rules {
    int maxWordsPerLine = 5;
    int maxCharsPerLine = 32;
    int linesPerCaption = 1;
    bool breakAtPunctuation = true;
    double pauseSeconds = 0.5;   // a pause this long starts a new caption
    double minSeconds = 0.4;
    double fillGapSeconds = 0.3; // a shorter gap between captions is closed
};

// Captions with word times from transcript words ({start, end (frames),
// text, speaker}), cut by the rules.
QVector<Caption> build(const QVariantList &words, const Rules &rules, double fps);

// A preset's look: pop, bounce, typewriter, box, karaoke.
QStringList presetNames();
CaptionStyle preset(const QString &name);

// Replaces the active caption track's captions with `made` in a new
// caption style named `name` (the track takes it) and shows captions;
// returns how many.
int install(TimelineState &state, const QVector<Caption> &made, CaptionStyle style, const QString &name);

// Whether a word is emphasized by the style, and its emoji if any.
bool emphasized(const CaptionStyle &style, const QString &word, bool longestInCaption, QString *emoji = nullptr);

} // namespace captionanim
