#include "formattemplates.h"

#include "captionanim.h"
#include "effects.h"
#include "mediainfo.h"
#include "timeline.h"
#include "transcriptedit.h"

#include <QCoreApplication>
#include <climits>
#include <algorithm>
#include <cmath>

namespace formats {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("FormatTemplates", text);
}

Effect &motionOf(Clip &clip)
{
    if (!clip.effect("motion"))
        clip.effects.prepend(effects::make("motion"));
    return *clip.effect("motion");
}

void setStill(Effect &effect, const char *key, double value)
{
    effect.params[QString::fromLatin1(key)] = Param{value, {}};
}

}

QVariantMap Template::toMap() const
{
    return {{"id", id},
            {"name", name},
            {"description", description},
            {"width", width},
            {"height", height},
            {"fpsNum", fpsNum},
            {"fpsDen", fpsDen},
            {"captionPreset", captionPreset},
            {"safeZone", safeZone},
            {"exportName", exportName},
            {"exportPreset", exportPreset},
            {"exportSettings", exportSettings}};
}

QVector<Template> all()
{
    static const QVector<Template> list = [] {
        Template tutorial;
        tutorial.id = "youtubeTutorial";
        tutorial.name = tr("YouTube Tutorial");
        tutorial.description = tr("1920x1080. The screen recording fills the frame and the webcam above it sits in the corner; "
                                  "two-line subtitles; YouTube 1080p export.");
        tutorial.layout = "pip";
        tutorial.exportName = tr("YouTube Tutorial 1080p");
        tutorial.exportSettings = {{"width", 1920}, {"height", 1080}, {"scaling", "fit"}, {"bitrateMode", "vbr1"},
                                   {"videoKbps", 16000}, {"maxKbps", 24000}, {"audioKbps", 320}, {"sampleRate", 48000},
                                   {"loudness", true}, {"loudnessTarget", -14.0}};

        Template shorts;
        shorts.id = "short";
        shorts.name = tr("Short (9:16)");
        shorts.description = tr("1080x1920 for Shorts, Reels and TikTok. Clips reframed to follow faces; pop captions, three words "
                                "a line, mid-frame inside the safe zone; 1080x1920 export.");
        shorts.width = 1080;
        shorts.height = 1920;
        shorts.layout = "reframe";
        shorts.captionPreset = "pop";
        shorts.wordsPerLine = 3;
        shorts.charsPerLine = 18;
        shorts.lines = 1;
        shorts.captionMargin = 30;
        shorts.safeZone = "shorts";
        shorts.exportName = tr("Short 1080x1920");
        shorts.exportSettings = {{"width", 1080}, {"height", 1920}, {"scaling", "fit"}, {"bitrateMode", "vbr1"},
                                 {"videoKbps", 12000}, {"maxKbps", 18000}, {"audioKbps", 320}, {"sampleRate", 48000},
                                 {"loudness", true}, {"loudnessTarget", -14.0}};

        Template podcast;
        podcast.id = "podcastClip";
        podcast.name = tr("Podcast Clip (1:1)");
        podcast.description = tr("1080x1080. Clips reframed on the speaker; karaoke captions; loudness normalized to -16 LUFS on "
                                 "export.");
        podcast.width = 1080;
        podcast.height = 1080;
        podcast.layout = "reframe";
        podcast.captionPreset = "karaoke";
        podcast.wordsPerLine = 4;
        podcast.charsPerLine = 24;
        podcast.lines = 2;
        podcast.captionMargin = 12;
        podcast.exportName = tr("Podcast Clip 1080x1080");
        podcast.exportSettings = {{"width", 1080}, {"height", 1080}, {"scaling", "fit"}, {"bitrateMode", "vbr1"},
                                  {"videoKbps", 10000}, {"maxKbps", 15000}, {"audioKbps", 320}, {"sampleRate", 48000},
                                  {"loudness", true}, {"loudnessTarget", -16.0}};
        return QVector<Template>{tutorial, shorts, podcast};
    }();
    return list;
}

const Template *find(const QString &id)
{
    for (const Template &t : all())
        if (t.id == id)
            return &t;
    return nullptr;
}

QVariantMap apply(TimelineState &state, const Template &t, const std::function<QSizeF(const Clip &)> &nativeSize,
                  const QVariantList &words)
{
    // An empty sequence takes the template's rate; one with edits keeps
    // its own, so the footage isn't conformed.
    const bool empty = std::none_of(state.clips.begin(), state.clips.end(), [](const Clip &c) { return c.video; });
    state.setFormat(t.width, t.height, empty ? t.fpsNum : state.fpsNum, empty ? t.fpsDen : state.fpsDen);
    state.settings.formatTemplate = t.id;
    const double W = state.width, H = state.height;

    // The lowest video track with picture: the main picture in "pip".
    int baseNumber = INT_MAX;
    for (const Clip &clip : state.clips)
        if (clip.video && clip.kind == "media" && state.validTrack(clip.track))
            baseNumber = std::min(baseNumber, state.trackNumber(clip.track));

    int laidOut = 0, inset = 0;
    for (Clip &clip : state.clips) {
        if (!clip.video || (clip.kind != "media" && clip.kind != "sequence") || !state.validTrack(clip.track))
            continue;
        QSizeF native = nativeSize ? nativeSize(clip) : QSizeF();
        if (native.isEmpty())
            native = QSizeF(W, H);
        const double fit = std::min(W / native.width(), H / native.height());
        const double cover = std::max(W / native.width(), H / native.height());
        clip.effects.removeIf([](const Effect &e) { return e.type == "autoReframe"; });
        Effect &motion = motionOf(clip);
        for (const char *key : {"x", "y", "scale"})
            motion.params[QString::fromLatin1(key)].keys.clear();
        setStill(motion, "x", 0);
        setStill(motion, "y", 0);
        setStill(motion, "scale", 100);
        if (t.layout == "pip" && state.trackNumber(clip.track) > baseNumber) {
            // The corner inset: 30 % of the frame's width, a 3 % margin.
            const double width = W * 0.30;
            const double scale = width / (native.width() * fit);
            const double height = native.height() * fit * scale;
            const double margin = W * 0.03;
            setStill(motion, "scale", scale * 100);
            setStill(motion, "x", W / 2 - margin - width / 2);
            setStill(motion, "y", H / 2 - margin - height / 2);
            if (!clip.effect("dropShadow")) {
                Effect shadow = effects::make("dropShadow");
                setStill(shadow, "opacity", 45);
                setStill(shadow, "distance", std::round(W * 0.004));
                setStill(shadow, "softness", std::round(W * 0.015));
                clip.effects.append(shadow);
            }
            ++inset;
        } else if (t.layout == "reframe" && std::abs(native.width() / native.height() - W / H) > 0.01) {
            // Media follows the action with Auto Reframe; a nest has no one
            // file to follow, so it is filled and centered.
            if (clip.kind == "media") {
                Effect reframe = effects::make("autoReframe");
                setStill(reframe, "preset", 1);
                clip.effects.append(reframe);
            } else {
                setStill(motion, "scale", cover / fit * 100);
            }
        }
        ++laidOut;
    }

    // Captions: the look for the track, and the captions themselves when
    // there are words to build them from.
    CaptionStyle style;
    if (!t.captionPreset.isEmpty()) {
        style = captionanim::preset(t.captionPreset);
    } else {
        style.size = 4.5;
        style.backgroundOpacity = 60;
    }
    style.position = t.captionPosition;
    style.margin = t.captionMargin;
    QVector<Caption> made;
    if (!words.isEmpty()) {
        captionanim::Rules rules;
        if (t.wordsPerLine > 0)
            rules.maxWordsPerLine = t.wordsPerLine;
        rules.maxCharsPerLine = t.charsPerLine;
        rules.linesPerCaption = t.lines;
        made = captionanim::build(words, rules, state.fps());
    }
    int captions = 0;
    if (!made.isEmpty()) {
        captions = captionanim::install(state, made, style, t.name);
    } else {
        // No transcript yet: the active caption track keeps its captions and
        // takes the look, so captions made later wear it.
        state.ensureCaptionTrack();
        int styleId = 0;
        for (const CaptionStyle &s : state.captionStyles)
            styleId = std::max(styleId, s.id);
        style.id = styleId + 1;
        style.name = t.name;
        state.captionStyles.append(style);
        state.captionTracks[state.activeCaptionTrack].style = style.id;
    }
    return {{"clips", laidOut}, {"pictureInPicture", inset}, {"captions", captions}};
}

QVariantMap exportDefaults(const TimelineState &state, QString *preset)
{
    const Template *t = find(state.settings.formatTemplate);
    if (!t || (!preset->isEmpty() && *preset != t->exportPreset))
        return {};
    *preset = t->exportPreset;
    return t->exportSettings;
}

FormatTemplates::FormatTemplates(Timeline *timeline, TranscriptTools *transcript, QObject *parent)
    : QObject(parent)
    , m_timeline(timeline)
    , m_transcript(transcript)
{
}

QVariantList FormatTemplates::list()
{
    QVariantList out;
    for (const Template &t : all())
        out.append(t.toMap());
    return out;
}

QVariantMap FormatTemplates::active() const
{
    if (!m_timeline)
        return {};
    const Template *t = find(m_timeline->state().settings.formatTemplate);
    return t ? t->toMap() : QVariantMap();
}

QVariantMap FormatTemplates::apply(const QString &id, bool asNewSequence)
{
    const Template *t = find(id);
    if (!m_timeline || !t)
        return {};
    const QVariantList words = m_transcript ? m_transcript->words() : QVariantList();
    if (asNewSequence) {
        const int copy = m_timeline->duplicateSequence(m_timeline->activeSequence());
        if (copy <= 0)
            return {};
        m_timeline->renameSequence(copy, m_timeline->activeName() + " - " + t->name);
        m_timeline->openSequence(copy);
    }
    QVariantMap result;
    const bool changed = m_timeline->editWith(tr("Apply %1 Template").arg(t->name), [&](TimelineState &state) {
        Timeline *timeline = m_timeline;
        result = formats::apply(state, *t, [timeline](const Clip &clip) -> QSizeF {
            if (clip.kind == "media")
                return MediaInfo::knownDisplaySize(clip.path);
            const TimelineState *inner = timeline->sequenceState(clip.sequenceId);
            return inner ? QSizeF(inner->width, inner->height) : QSizeF();
        }, words);
    });
    if (!changed)
        return {};
    result.insert("sequence", m_timeline->activeSequence());
    emit applied(id, result);
    return result;
}

} // namespace formats
