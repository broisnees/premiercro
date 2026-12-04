#include "compositor.h"
#include "timeline.h"

#include <QJsonArray>
#include <algorithm>
#include <cmath>

// Caption tracks and caption styles. A sequence can hold several caption
// tracks (a language each, say); the active one shows in the Program
// monitor, burns in and goes out as SubRip. Styles are Premiere's Track
// Styles: a track has one, and a caption can take another of its own.

// ---- TimelineState ---------------------------------------------------------------

void TimelineState::ensureCaptionTrack()
{
    if (captionTracks.isEmpty())
        captionTracks.append({QStringLiteral("Subtitle"), 0});
    activeCaptionTrack = std::clamp(activeCaptionTrack, 0, int(captionTracks.size()) - 1);
}

const CaptionStyle *TimelineState::findCaptionStyle(int id) const
{
    for (const CaptionStyle &style : captionStyles)
        if (style.id == id)
            return &style;
    return nullptr;
}

CaptionStyle TimelineState::captionStyleFor(const Caption &caption) const
{
    if (const CaptionStyle *own = findCaptionStyle(caption.style))
        return *own;
    if (caption.track >= 0 && caption.track < captionTracks.size())
        if (const CaptionStyle *track = findCaptionStyle(captionTracks[caption.track].style))
            return *track;
    return CaptionStyle();
}

QJsonObject captionToJson(const Caption &c)
{
    QJsonObject o{{"id", c.id}, {"start", double(c.start)}, {"duration", double(c.duration)}, {"text", c.text}};
    if (c.track)
        o.insert("track", c.track);
    if (c.style)
        o.insert("style", c.style);
    if (!c.words.isEmpty())
        o.insert("words", c.words);
    if (!c.place.isEmpty())
        o.insert("place", c.place);
    return o;
}

QJsonObject captionStyleToJson(const CaptionStyle &s)
{
    QJsonObject o{{"id", s.id}, {"name", s.name}, {"font", s.font}, {"size", s.size}, {"bold", s.bold}, {"italic", s.italic},
                  {"color", s.color}, {"background", s.background}, {"backgroundOpacity", s.backgroundOpacity},
                  {"outlineColor", s.outlineColor}, {"outline", s.outline}, {"align", s.align}, {"position", s.position},
                  {"margin", s.margin}};
    // Animation keys only when used, so older files read the same.
    if (s.animation != "none") {
        o.insert("animation", s.animation);
        o.insert("highlight", s.highlight);
    }
    if (!s.keywords.isEmpty())
        o.insert("keywords", QJsonArray::fromStringList(s.keywords));
    if (s.autoEmphasis)
        o.insert("autoEmphasis", true);
    if (!s.keywords.isEmpty() || s.autoEmphasis) {
        o.insert("emphasisScale", s.emphasisScale);
        o.insert("emphasisColor", s.emphasisColor);
    }
    if (s.uppercase)
        o.insert("uppercase", true);
    return o;
}

CaptionStyle captionStyleFromJson(const QJsonObject &o)
{
    CaptionStyle s;
    s.id = o.value("id").toInt();
    s.name = o.value("name").toString().left(80);
    s.font = o.value("font").toString(s.font);
    s.size = std::clamp(o.value("size").toDouble(s.size), 1.0, 30.0);
    s.bold = o.value("bold").toBool();
    s.italic = o.value("italic").toBool();
    s.color = o.value("color").toString(s.color);
    s.background = o.value("background").toString(s.background);
    s.backgroundOpacity = std::clamp(o.value("backgroundOpacity").toDouble(s.backgroundOpacity), 0.0, 100.0);
    s.outlineColor = o.value("outlineColor").toString(s.outlineColor);
    s.outline = std::clamp(o.value("outline").toDouble(s.outline), 0.0, 50.0);
    const QString align = o.value("align").toString(s.align);
    s.align = QStringList{"Left", "Center", "Right"}.contains(align) ? align : "Center";
    s.position = o.value("position").toString() == "Top" ? "Top" : "Bottom";
    s.margin = std::clamp(o.value("margin").toDouble(s.margin), 0.0, 45.0);
    const QString animation = o.value("animation").toString();
    s.animation = QStringList{"pop", "bounce", "typewriter", "box", "karaoke"}.contains(animation) ? animation : "none";
    s.highlight = o.value("highlight").toString(s.highlight);
    for (const QJsonValue k : o.value("keywords").toArray())
        if (!k.toString().trimmed().isEmpty())
            s.keywords.append(k.toString().trimmed().left(60));
    s.autoEmphasis = o.value("autoEmphasis").toBool();
    s.emphasisScale = std::clamp(o.value("emphasisScale").toDouble(s.emphasisScale), 1.0, 3.0);
    s.emphasisColor = o.value("emphasisColor").toString(s.emphasisColor);
    s.uppercase = o.value("uppercase").toBool();
    return s;
}

CaptionFormat captionFormat(const QString &format)
{
    // CEA-608 rows hold 32 characters, four rows on screen; CEA-708 42 at
    // the wide aspect; Teletext, OP-47 and EBU (Open Subtitling) rows 37.
    if (format == "cea608")
        return {32, 4, "scc", {"CC1", "CC2", "CC3", "CC4"}};
    if (format == "cea708")
        return {42, 4, "mcc", {"Service 1", "Service 2", "Service 3", "Service 4", "Service 5", "Service 6"}};
    if (format == "teletext")
        return {37, 2, "stl", {"801", "888"}};
    if (format == "op47")
        return {37, 2, "stl", {"801", "888"}};
    if (format == "opensubtitling")
        return {37, 2, "stl", {}};
    return {0, 0, "srt", {}};
}

QJsonArray captionTracksToJson(const TimelineState &state)
{
    QJsonArray list;
    for (const CaptionTrack &t : state.captionTracks) {
        QJsonObject o{{"name", t.name}, {"style", t.style}};
        if (t.format != "subtitle")
            o.insert("format", t.format);
        if (!t.stream.isEmpty())
            o.insert("stream", t.stream);
        list.append(o);
    }
    return list;
}

QJsonArray captionStylesToJson(const TimelineState &state)
{
    QJsonArray list;
    for (const CaptionStyle &s : state.captionStyles)
        list.append(captionStyleToJson(s));
    return list;
}

void captionsFromJson(TimelineState &state, const QJsonObject &json)
{
    for (const QJsonValue value : json.value("captionTracks").toArray()) {
        const QJsonObject o = value.toObject();
        CaptionTrack track{o.value("name").toString(QStringLiteral("Subtitle")).left(80), o.value("style").toInt()};
        const QString format = o.value("format").toString();
        if (QStringList{"cea608", "cea708", "teletext", "opensubtitling", "op47"}.contains(format))
            track.format = format;
        track.stream = o.value("stream").toString().left(20);
        state.captionTracks.append(track);
    }
    for (const QJsonValue value : json.value("captionStyles").toArray()) {
        const CaptionStyle style = captionStyleFromJson(value.toObject());
        if (style.id > 0 && !state.findCaptionStyle(style.id))
            state.captionStyles.append(style);
    }
    // Projects from before caption tracks have captions and no tracks.
    int highest = -1;
    for (const Caption &c : state.captions)
        highest = std::max(highest, c.track);
    while (state.captionTracks.size() <= highest)
        state.captionTracks.append({state.captionTracks.isEmpty() ? QStringLiteral("Subtitle")
                                                                  : QStringLiteral("Subtitle %1").arg(state.captionTracks.size() + 1), 0});
    state.activeCaptionTrack = std::clamp(json.value("activeCaptionTrack").toInt(), 0, std::max(0, int(state.captionTracks.size()) - 1));
}

// ---- Timeline ----------------------------------------------------------------------

QVariantList Timeline::captionTracks() const
{
    QVariantList list;
    for (int i = 0; i < m_state.captionTracks.size(); ++i) {
        const CaptionTrack &t = m_state.captionTracks[i];
        const int count = int(std::count_if(m_state.captions.begin(), m_state.captions.end(), [i](const Caption &c) { return c.track == i; }));
        const CaptionFormat f = captionFormat(t.format);
        list.append(QVariantMap{{"index", i}, {"name", t.name}, {"style", t.style}, {"count", count}, {"format", t.format},
                                {"stream", t.stream}, {"maxChars", f.maxChars}, {"maxLines", f.maxLines}, {"sidecar", f.sidecar}});
    }
    return list;
}

QVariantList Timeline::captionStyles() const
{
    QVariantList list;
    for (const CaptionStyle &s : m_state.captionStyles)
        list.append(captionStyleToJson(s).toVariantMap());
    return list;
}

QVariantMap Timeline::captionFormatInfo(const QString &format) const
{
    const CaptionFormat f = captionFormat(format);
    return {{"maxChars", f.maxChars}, {"maxLines", f.maxLines}, {"sidecar", f.sidecar}, {"streams", f.streams}};
}

int Timeline::addCaptionTrack(const QString &name, const QString &format, const QString &stream)
{
    int index = -1;
    const QString standard = QStringList{"cea608", "cea708", "teletext", "opensubtitling", "op47"}.contains(format) ? format : QString("subtitle");
    editWith(tr("Add Caption Track"), [&](TimelineState &state) {
        // The first track a sequence gets is plain "Subtitle".
        const QString fallback = state.captionTracks.isEmpty() ? QStringLiteral("Subtitle")
                                                               : QStringLiteral("Subtitle %1").arg(state.captionTracks.size() + 1);
        CaptionTrack track{name.trimmed().isEmpty() ? fallback : name.trimmed().left(80), 0};
        track.format = standard;
        const QStringList streams = captionFormat(standard).streams;
        track.stream = streams.contains(stream) ? stream : streams.value(0);
        state.captionTracks.append(track);
        index = int(state.captionTracks.size()) - 1;
        state.activeCaptionTrack = index;
    });
    return index;
}

bool Timeline::removeCaptionTrack(int index)
{
    if (index < 0 || index >= m_state.captionTracks.size())
        return false;
    return editWith(tr("Delete Caption Track"), [&](TimelineState &state) {
        state.captions.removeIf([index](const Caption &c) { return c.track == index; });
        for (Caption &c : state.captions)
            if (c.track > index)
                --c.track;
        state.captionTracks.removeAt(index);
        if (state.activeCaptionTrack >= index && state.activeCaptionTrack > 0)
            --state.activeCaptionTrack;
        if (state.captionTracks.isEmpty())
            state.activeCaptionTrack = 0;
    });
}

bool Timeline::renameCaptionTrack(int index, const QString &name)
{
    if (index < 0 || index >= m_state.captionTracks.size() || name.trimmed().isEmpty())
        return false;
    return editWith(tr("Rename Caption Track"), [&](TimelineState &state) { state.captionTracks[index].name = name.trimmed().left(80); });
}

bool Timeline::setActiveCaptionTrack(int index)
{
    if (index < 0 || index >= m_state.captionTracks.size() || index == m_state.activeCaptionTrack)
        return false;
    return editWith(tr("Activate Caption Track"), [&](TimelineState &state) { state.activeCaptionTrack = index; });
}

bool Timeline::activateCaptionTrack(int step)
{
    const int count = int(m_state.captionTracks.size());
    if (count < 2)
        return false;
    return setActiveCaptionTrack(((m_state.activeCaptionTrack + step) % count + count) % count);
}

int Timeline::newCaptionStyle(const QString &name, const QVariantMap &values)
{
    int id = 0;
    editWith(tr("New Caption Style"), [&](TimelineState &state) {
        for (const CaptionStyle &s : state.captionStyles)
            id = std::max(id, s.id);
        ++id;
        QJsonObject json = QJsonObject::fromVariantMap(values);
        json.insert("id", id);
        json.insert("name", name.trimmed().isEmpty() ? tr("Caption Style %1").arg(id) : name.trimmed());
        state.captionStyles.append(captionStyleFromJson(json));
    });
    return id;
}

bool Timeline::updateCaptionStyle(int id, const QVariantMap &values)
{
    const CaptionStyle *existing = m_state.findCaptionStyle(id);
    if (!existing)
        return false;
    QJsonObject json = captionStyleToJson(*existing);
    for (auto it = values.begin(); it != values.end(); ++it)
        if (it.key() != "id")
            json.insert(it.key(), QJsonValue::fromVariant(it.value()));
    const CaptionStyle next = captionStyleFromJson(json);
    return editWith(tr("Caption Style"), [&](TimelineState &state) {
        for (CaptionStyle &s : state.captionStyles)
            if (s.id == id)
                s = next;
    }, QString("captionStyle:%1").arg(id));
}

bool Timeline::deleteCaptionStyle(int id)
{
    if (!m_state.findCaptionStyle(id))
        return false;
    return editWith(tr("Delete Caption Style"), [&](TimelineState &state) {
        state.captionStyles.removeIf([id](const CaptionStyle &s) { return s.id == id; });
        for (CaptionTrack &t : state.captionTracks)
            if (t.style == id)
                t.style = 0;
        for (Caption &c : state.captions)
            if (c.style == id)
                c.style = 0;
    });
}

bool Timeline::setCaptionTrackStyle(int index, int styleId)
{
    if (index < 0 || index >= m_state.captionTracks.size() || (styleId && !m_state.findCaptionStyle(styleId)))
        return false;
    return editWith(tr("Track Style"), [&](TimelineState &state) { state.captionTracks[index].style = styleId; });
}

bool Timeline::setCaptionsStyle(const QVariantList &ids, int styleId)
{
    if (styleId && !m_state.findCaptionStyle(styleId))
        return false;
    QSet<int> wanted;
    for (const QVariant &v : ids)
        wanted.insert(v.toInt());
    return editWith(tr("Caption Style"), [&](TimelineState &state) {
        for (Caption &c : state.captions)
            if (wanted.contains(c.id))
                c.style = styleId;
    });
}

QVariantMap Timeline::captionStyleOf(int captionId) const
{
    for (const Caption &c : m_state.captions)
        if (c.id == captionId)
            return captionStyleToJson(m_state.captionStyleFor(c)).toVariantMap();
    if (!m_state.captionTracks.isEmpty())
        if (const CaptionStyle *s = m_state.findCaptionStyle(m_state.captionTracks.value(m_state.activeCaptionTrack).style))
            return captionStyleToJson(*s).toVariantMap();
    return captionStyleToJson(CaptionStyle()).toVariantMap();
}

QVariantList Timeline::upgradeCaptionsToGraphics(const QVariantList &ids)
{
    QSet<int> wanted;
    for (const QVariant &v : ids)
        wanted.insert(v.toInt());
    QVariantList made;
    editWith(tr("Upgrade Caption to Graphic"), [&](TimelineState &state) {
        const QVector<Caption> picked = [&] {
            QVector<Caption> list;
            for (const Caption &c : state.captions)
                if (wanted.contains(c.id))
                    list.append(c);
            return list;
        }();
        for (const Caption &c : picked) {
            // The highest free video track over the caption, or a new one.
            auto freeTrack = [&]() {
                for (int t = state.tracks.size() - 1; t >= 0; --t)
                    if (state.tracks[t].video && state.editable(t)
                        && std::none_of(state.clips.begin(), state.clips.end(), [&](const Clip &clip) {
                               return clip.track == t && clip.start < c.end() && clip.end() > c.start;
                           }))
                        return t;
                return -1;
            };
            int track = freeTrack();
            if (track < 0 && state.addTrack(true))
                track = freeTrack();
            if (track < 0)
                continue;
            const int id = state.placeTitle(c.start, track, c.duration, c.text);
            Clip *clip = state.find(id);
            if (!clip)
                continue;
            // The text layer looks as the caption did: its style's font,
            // colors and box, at the same place in the frame.
            const CaptionStyle style = state.captionStyleFor(c);
            for (Effect &e : clip->effects) {
                if (e.type != "text")
                    continue;
                const double size = std::max(6.0, state.height * style.size / 100.0);
                e.params["size"].value = std::round(size);
                e.strings["font"] = style.font;
                e.strings["weight"] = style.bold ? "Bold" : "Medium";
                e.strings["style"] = style.italic ? "Italic" : "Normal";
                e.strings["align"] = style.align;
                e.strings["color"] = style.color;
                e.strings["bgColor"] = style.background;
                e.params["bgOpacity"].value = style.backgroundOpacity;
                e.params["strokeOn"].value = style.outline > 0 ? 1 : 0;
                e.params["outline"].value = size * style.outline / 100.0;
                e.strings["outlineColor"] = style.outlineColor;
                const QRectF box = Compositor::layerBox(e, 0);
                const double margin = state.height * style.margin / 100.0;
                const double y = style.position == "Top" ? -state.height / 2.0 + margin + box.height() / 2
                                                         : state.height / 2.0 - margin - box.height() / 2;
                const double x = style.align == "Left" ? -state.width * 0.4 + box.width() / 2
                               : style.align == "Right" ? state.width * 0.4 - box.width() / 2 : 0;
                e.params["x"].value = std::round(x);
                e.params["y"].value = std::round(y);
                break;
            }
            // Kept so Restore Captions from Graphic can bring it back.
            clip->item.insert("fromCaption", QVariantMap{{"track", c.track}, {"style", c.style}, {"text", c.text}});
            state.removeCaption(c.id);
            made.append(id);
        }
    });
    if (!made.isEmpty())
        selectIds(made);
    return made;
}

QVariantList Timeline::restoreCaptionsFromGraphics(const QVariantList &ids)
{
    QSet<int> wanted;
    for (const QVariant &v : ids)
        wanted.insert(v.toInt());
    QVariantList made;
    editWith(tr("Restore Captions from Graphic"), [&](TimelineState &state) {
        QList<int> gone;
        for (const Clip &clip : std::as_const(state.clips)) {
            if (!wanted.contains(clip.id) || clip.kind != "title")
                continue;
            // The caption it came from, or one from its text layers.
            const QVariantMap from = clip.item.value("fromCaption").toMap();
            QString text = from.value("text").toString();
            if (text.isEmpty()) {
                QStringList lines;
                for (const Effect &e : clip.effects)
                    if (e.type == "text" && !e.strings.value("text").toString().trimmed().isEmpty())
                        lines.append(e.strings.value("text").toString().trimmed());
                text = lines.join('\n');
            }
            if (text.isEmpty())
                continue;
            const int keepTrack = state.activeCaptionTrack;
            if (from.contains("track") && from.value("track").toInt() < state.captionTracks.size())
                state.activeCaptionTrack = from.value("track").toInt();
            const int id = state.addCaption(clip.start, clip.duration, text);
            for (Caption &c : state.captions)
                if (c.id == id)
                    c.style = from.value("style").toInt();
            state.activeCaptionTrack = keepTrack;
            made.append(id);
            gone.append(clip.id);
        }
        state.clips.removeIf([&](const Clip &c) { return gone.contains(c.id); });
    });
    return made;
}
