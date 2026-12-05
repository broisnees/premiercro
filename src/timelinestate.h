#pragma once

#include <functional>

#include <limits>

#include "effects.h"
#include "sequencesettings.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QVariant>
#include <QVector>

struct MediaInfo;

// A send: a copy of a track's sound into a submix, before or after its
// fader, at its own level.
struct Send {
    int target = -1;      // submix index; -1 is an empty send
    double level = 0;     // dB
    bool preFader = false;
    bool operator==(const Send &) const = default;
};

struct Track {
    bool video = true;
    bool hidden = false; // video: output off
    bool muted = false;  // audio
    bool solo = false;   // audio
    bool locked = false;
    // Sync Lock: insert, extract and ripple edits on other tracks shift this
    // one too, so it stays in step with them.
    bool syncLock = true;
    // What the track's clips show as their keyframe line: "" their own
    // (Opacity or Volume), "track" the track's volume automation, "none".
    QString keyframes;
    double volume = 0;   // audio, dB
    double pan = 0;      // audio, -100 left to 100 right
    QString name;        // empty: "Video 1", "Audio 2"
    int height = 0;      // pixels in the timeline; 0 uses the default
    // Audio Track Mixer: insert effects on the track's bus (up to five, in
    // order), and volume/pan automation in sequence frames, followed when
    // the mode isn't "off" and written in Write, Latch and Touch.
    QVector<Effect> effects;
    Param volumeAuto;
    Param panAuto;
    QString automation = "read"; // off, read, latch, touch, write
    // Safe During Write: what automation writing leaves alone, as "volume",
    // "pan" or "fx:<slot>:<key>" for an insert effect's parameter.
    QStringList safe;
    QString kind;                // audio track type: "" standard, mono, adaptive, 5.1
    // In a 5.1 sequence: the panner's front (100) to rear (-100) position,
    // how much goes to the center channel (0..100 %) and the LFE send (dB,
    // -96 off). An Adaptive track routes each source channel to an output
    // channel (routes[source] = output 0..31, -1 off; empty: in order).
    double surroundY = 100;
    double center = 0;
    double lfe = -96;
    QVector<int> routes;
    int output = -1;             // -1 the Mix, else a submix index
    QVector<Send> sends;         // up to five
    // Freeze Track: the track's clips and inserts rendered to this file
    // (from the sequence's start); it plays instead, the fader, pan and
    // sends still live, and the track can't be edited until unfrozen.
    QString frozen;
    double volumeAt(double frame) const { return automation != "off" && volumeAuto.animated() ? volumeAuto.at(frame) : volume; }
    double panAt(double frame) const { return automation != "off" && panAuto.animated() ? panAuto.at(frame) : pan; }
    bool operator==(const Track &) const = default;
};

// A sequence marker, as Premiere's: a point or a range with a name,
// comment and one of eight colors.
struct Marker {
    qint64 frame = 0;
    qint64 duration = 0;
    QString name;
    QString comment;
    int color = 0; // 0 green, 1 red, 2 purple, 3 orange, 4 yellow, 5 white, 6 blue, 7 cyan
    // Premiere's marker types: "" (Comment), "Chapter", "Segmentation",
    // "Web Link" (url and a frame target) and "Flash Cue".
    QString type;
    QString url;
    QString target;
    // Stable while the marker moves or is edited, so lists can key on it
    // (the frame changes with a move). Not saved: assignMarkerIds() numbers
    // markers on load and gives new ones the next free id after each edit.
    int id = 0;
    // The same marker by content: the id is a handle for the interface.
    bool operator==(const Marker &o) const
    {
        return frame == o.frame && duration == o.duration && name == o.name && comment == o.comment && color == o.color
               && type == o.type && url == o.url && target == o.target;
    }
};

// A caption on the sequence's caption track: text shown from `start` for
// `duration` frames, burned in at the bottom of the frame when captions show.
struct Caption {
    int id = 0;
    qint64 start = 0;
    qint64 duration = 0;
    QString text;
    int track = 0; // which caption track
    int style = 0; // a caption style of its own, or 0 for its track's
    // Animated captions: each word's time, in frames from `start`
    // ([{text, start, end}]), so the current word can be lit as it is said.
    QJsonArray words;
    // Where it sits when moved off a face: "" as its style says, or
    // "Top", "Middle", "Bottom".
    QString place;
    qint64 end() const { return start + duration; }
    bool operator==(const Caption &) const = default;
};

// A caption style, Premiere's Track Style: how captions burn in. Sizes and
// margins are in percent of the frame height so they hold at any size.
struct CaptionStyle {
    int id = 0;
    QString name;
    QString font = "Noto Sans";
    double size = 4.5;
    bool bold = false;
    bool italic = false;
    QString color = "#ffffff";
    QString background = "#000000";
    double backgroundOpacity = 75; // percent; 0 for none
    QString outlineColor = "#000000";
    double outline = 0;            // percent of the text size
    QString align = "Center";      // Left, Center, Right
    QString position = "Bottom";   // Bottom, Top
    double margin = 7;
    // Animated captions (captionanim.h): how the current word shows (none,
    // pop, bounce, typewriter, box, karaoke), in which color, and the
    // words to emphasize ("word" or "word=emoji"), plus the longest word of
    // each caption when autoEmphasis is on.
    QString animation = "none";
    QString highlight = "#ffd23f";
    QStringList keywords;
    bool autoEmphasis = false;
    double emphasisScale = 1.25;
    QString emphasisColor = "#ff5c5c";
    bool uppercase = false;
    bool operator==(const CaptionStyle &) const = default;
};

// A caption track (Subtitle, or one per language). Only the active one
// shows in the Program monitor and burns in, as in Premiere.
struct CaptionTrack {
    QString name;
    int style = 0; // its Track Style, 0 for the default look
    // File > New > Captions: the standard (subtitle, cea608, cea708,
    // teletext, opensubtitling, op47) and its stream (CC1..CC4, Service
    // 1..6, a Teletext page).
    QString format = "subtitle";
    QString stream;
    bool operator==(const CaptionTrack &) const = default;
};

// What a caption standard allows: characters per line and lines (0 has no
// limit), the sidecar it exports as, and its streams.
struct CaptionFormat {
    int maxChars = 0;
    int maxLines = 0;
    QString sidecar;
    QStringList streams;
};
CaptionFormat captionFormat(const QString &format);

struct Clip {
    int id = 0;
    QString kind = "media"; // media, title, sequence, matte, black, transparent, bars, adjustment
    QString path;            // media file; empty for titles
    int sequenceId = 0;      // kind == sequence
    QString name;
    int track = 0;
    qint64 start = 0;     // sequence frames
    qint64 duration = 0;  // sequence frames
    qint64 in = 0;        // source frames (at the sequence rate) where the clip begins
    qint64 sourceUs = -1; // source length; -1 for stills and titles
    double speed = 1;     // 2 plays twice as fast
    bool reverse = false;
    // Sample-accurate audio edges: where the sound starts and stops, in
    // source seconds, inside the clip's first and last frames (-1 none,
    // the frame edge). Kept in source time, they stay right when the clip
    // moves; a trim or split that moves the frame edge leaves them outside
    // that frame, where they are ignored (see audioEdges()).
    double headSec = -1, tailSec = -1;
    bool maintainPitch = false; // speed changes keep the audio's pitch
    // How Maintain Audio Pitch stretches: 0 Legacy (plain grains), 1
    // Rendered Medium, 2 Rendered High (grains lined up with the sound);
    // algorithm 0 Polyphonic (music), 1 Monophonic (a single voice).
    int stretchQuality = 0;
    int stretchMode = 0; // 0 Polyphonic, 1 Monophonic, 2 Percussive (keeps transients)
    QString soundType;          // Essential Sound: dialogue, music, sfx, ambience, or empty
    bool ignoreTranscript = false; // left out of the sequence's transcript (Text panel, captions)
    int channels = 0;           // 0 stereo, 1 left only, 2 right only, 3 mono mix, 4 swapped, PickChannel + n source channel n alone
    static constexpr int PickChannel = 16;
    // Modify > Audio Channels > 5.1: the media's first six channels as one
    // 5.1 clip (L, R, C, LFE, Ls, Rs), whatever layout the file names.
    static constexpr int Surround51 = 5;
    // PairChannel + n: source channels 2n and 2n+1 as left and right, a
    // stereo pair from multichannel mono media.
    static constexpr int PairChannel = 64;
    // How many channels the media has (0 unknown: taken as stereo), for the
    // track-type rules.
    int sourceChannels = 0;
    // The clip's audio layout: 1 mono, 2 stereo, 6 5.1, else that many.
    int layout() const
    {
        if (channels == Surround51 && sourceChannels >= 6)
            return 6;
        if (channels >= PairChannel)
            return 2;
        if ((channels >= 1 && channels <= 3) || channels >= PickChannel)
            return 1;
        return sourceChannels > 0 ? sourceChannels : 2;
    }
    // Time Interpolation: 0 frame sampling, 1 frame blending, 2 optical flow
    // (for speed changes), 3 shutter emulation (high frame rates averaged
    // to the sequence's shutter angle; frame blending otherwise).
    int interpolation = 0;
    // Field Options: 0 none, 1 always deinterlace, 2 flicker removal; with
    // reverseFields the other field leads.
    int fieldMode = 0;
    bool reverseFields = false;
    // A nested multicam sequence: which camera shows. Multi-Camera > Enable
    // off stores -1 - angle, and the nest then shows all its tracks.
    int angle = 0;
    // Frame Hold: the source time (frames) a video clip shows throughout,
    // or -1; with holdFilters its effects freeze on that frame too.
    double holdAt = -1;
    bool holdFilters = false;
    // Scale to Frame Size for this clip: -1 follows Preferences > Media,
    // 0 shows the media at its own size, 1 fits it to the frame.
    int fit = -1;
    // Color Management > Sequence Clip: gamutCompress, exposure (stops),
    // highlightSat (0..1) and knee (0.3..0.98) for an HDR clip's conversion
    // to the sequence; keys left out follow the sequence.
    QVariantMap colorClip;
    bool video = true;
    int link = 0;
    int group = 0;        // Premiere's Group: grouped clips select and move together
    int label = -1;       // label color; -1 picks by kind
    bool enabled = true;  // Premiere's Enable: off renders nothing
    QVector<Effect> effects;
    // Clip markers: on the media, so `frame` counts source frames at the
    // sequence rate (the same scale as `in`).
    QVector<Marker> markers;

    qint64 transIn = 0;
    qint64 transOut = 0;
    QString transInType = "dissolve";
    QString transOutType = "dissolve";
    // A transition's custom settings (direction, border, reverse...), by
    // key; missing keys take the defaults in transitions::settingsFor().
    QVariantMap transInSettings;
    QVariantMap transOutSettings;
    // New Item's settings for synthetic clips (bars, mattes, the counting
    // leader...): width, height, pixelAspect, fps, sampleRate, toneDb, and
    // the leader's colors and cue blips. Missing keys take the sequence's
    // values or the defaults.
    QVariantMap item;

    qint64 end() const { return start + duration; }
    // Source time (frames into the media) shown at sequence frame `frame`.
    double sourceAt(double frame) const;
    double frameAt(double sourceTime) const; // inverse of sourceAt
    // Where the sound starts and stops, in sequence frames (fractional):
    // the sample-accurate edges when they lie in the first and last
    // frames, else the frame edges. Audio at normal speed only.
    std::pair<double, double> audioEdges(double fps) const;
    // Time Remapping's Speed when it changes anything (keyed, or not 100%),
    // which sourceAt and frameAt then follow; video only, not reversed.
    const Param *remap() const;
    // A graphic's Responsive Design - Time: frames into the clip mapped so
    // the intro (item "introFrames") keeps its timing from the start and the
    // outro ("outroFrames") from the end however long the clip is made; the
    // middle stretches. "responsiveLength" and "responsiveIn" are the length and
    // In point they were set at, so trimming either end keeps them.
    double responsiveFrames(double framesIn) const;
    const Effect *effect(const QString &type) const;
    Effect *effect(const QString &type);
    double param(const QString &type, const QString &key, double sourceTime, double fallback) const;
    bool operator==(const Clip &) const = default;
};

// How much of a transition between two clips falls before the cut, in
// frames, from its Alignment setting: Center at Cut (half), Start at Cut
// (none), End at Cut (all) or Custom Start.
qint64 transitionLead(const Clip &clip, bool head);

struct TimelineState {
    // Start Time (the timeline's menu): the timecode the sequence's first
    // frame shows, in frames. Every timecode it shows or reads counts from it.
    qint64 startTimecode = 0;
    int fpsNum = 30;
    int fpsDen = 1;
    int width = 1920;
    int height = 1080;
    static constexpr int defaultSampleRate = 48000;
    // Sequence Settings > Audio > Sample Rate: what the sequence mixes at
    // (32, 44.1, 48 or 96 kHz; 48 kHz for anything else).
    int sampleRate() const;

    QVector<Track> tracks;
    QVector<Clip> clips;
    QVector<Marker> markers;
    QVector<Caption> captions;   // in time order
    // Submix tracks: audio buses fed by other tracks' outputs and sends,
    // with their own effects and fader, mixed into the Mix. Addressed as
    // bus 1000 + index next to the tracks' own indexes.
    QVector<Track> submixes;
    static constexpr int kSubmixBase = 1000;
    Track *bus(int id);
    const Track *bus(int id) const;
    bool showCaptions = true;    // burn them into the picture and exports
    QVector<CaptionTrack> captionTracks; // empty until captions exist: one "Subtitle"
    int activeCaptionTrack = 0;
    QVector<CaptionStyle> captionStyles;
    // Graphics text styles (Premiere's Master Styles): a text layer's look,
    // without its words or its place. Layers linked to one carry its id in
    // their "styleId" string.
    struct TextStyle {
        int id = 0;
        QString name;
        Effect look;
        bool operator==(const TextStyle &) const = default;
    };
    QVector<TextStyle> textStyles;
    // Master clip effects, by media path: effects on the master clip that
    // every clip of that media gets ahead of its own (kept the same in every
    // sequence of a project). A clip with masterOff set goes without.
    QHash<QString, QVector<Effect>> masterEffects;
    // The markers on a media file (the Source Monitor's: {us, name,
    // comment, color}), which a clip placed from it takes as its clip
    // markers. Set by the app (MediaPool); empty in tests.
    static std::function<QVariantList(const QString &path)> mediaMarkers;
    // `stored` with its media's master effects after its fixed ones, in
    // `scratch`; `stored` itself when there are none.
    const Clip &withMasterEffects(const Clip &stored, Clip &scratch) const;
    // Sequence Style (the Color panel's Sequence tab): a look over the whole
    // sequence. It is an adjustment clip on no track that spans any length;
    // find(kStyleClip) returns it, so effect edits, keyframes (on sequence
    // frames) and undo work on it as on any clip, and the compositor draws
    // it as an adjustment layer over every track (styled()).
    static constexpr int kStyleClip = 1 << 30;
    static constexpr int kStyleTrack = -100;
    static Clip makeStyleClip();
    Clip style = makeStyleClip();
    bool hasStyle() const;
    // A copy with the style placed as an adjustment clip on a new top video
    // track, so rendering needs nothing else to draw it.
    TimelineState styled() const;
    // The style a caption burns in with: its own, its track's, or the default.
    CaptionStyle captionStyleFor(const Caption &caption) const;
    const CaptionStyle *findCaptionStyle(int id) const;
    void ensureCaptionTrack();
    int addCaption(qint64 start, qint64 duration, const QString &text);
    bool setCaption(int id, qint64 start, qint64 duration, const QString &text);
    bool removeCaption(int id);
    const Caption *captionAt(qint64 frame) const;
    // SubRip: "1\n00:00:01,000 --> 00:00:03,500\nText\n\n".
    QString toSrt() const;
    // Returns how many captions it read. With a window, only captions inside
    // [from, to) (clipped to it) are added, moved by `shift` frames: a
    // clip's own captions placed where the clip sits.
    int addSrt(const QString &srt, qint64 shift = 0, qint64 from = std::numeric_limits<qint64>::min(),
               qint64 to = std::numeric_limits<qint64>::max());
    qint64 inPoint = -1;
    qint64 outPoint = -1;
    // The work area bar: what render commands cover while it shows; -1
    // follows the sequence's start or end.
    qint64 workIn = -1;
    qint64 workOut = -1;
    double masterVolume = 0; // dB
    // The Mix track's volume automation (dB, in sequence frames) and its
    // mode, written from the Audio Track Mixer's master strip and shown on
    // the timeline's Mix row; addressed as track kMasterBus.
    Param masterAuto;
    QString masterAutomation = "read";
    bool masterSafe = false; // the Mix fader's Safe During Write
    static constexpr int kMasterBus = -2;
    double masterAt(double frame) const { return masterAutomation != "off" && masterAuto.animated() ? masterAuto.at(frame) : masterVolume; }
    int nextId = 1;
    int nextLink = 1;
    bool formatSet = false;
    // 29.97 and 59.94 fps count time in drop-frame timecode (HH:MM:SS;FF),
    // skipping frame numbers so the clock keeps up with real time.
    bool dropFrame = true;
    // A Multi-Camera Source Sequence: one camera per video track. Nested in
    // another sequence it shows one angle at a time (the clip's `angle`).
    bool multicam = false;
    // New Sequence > Settings beyond size and rate: pixel aspect, fields,
    // previews, audio and VR.
    SequenceSettings settings;
    bool usesDropFrame() const;
    // Frames from a timecode's parts, honoring drop-frame.
    qint64 framesFromTimecode(qint64 hours, qint64 minutes, qint64 seconds, qint64 frames) const;

    static TimelineState makeDefault(int videoTracks = 3, int audioTracks = 3);

    // How ripple edits treat what isn't part of them, from Preferences and
    // the Markers menu. Edits happen on the main thread, which sets these.
    struct EditOptions {
        bool rippleMarkers = false;    // sequence markers move with ripples and inserts
        bool shiftOverlapping = false; // ripple trims shift clips that straddle the trim point
        bool addEdits = false;         // ripple trims cut straddling clips to keep sync
        QString videoTransition = "dissolve"; // Set Selected as Default Transition
        QString audioTransition = "crossfade";
    };
    static EditOptions &editOptions();

    // How times are shown in the interface (Project Settings > General >
    // Display Format, Preferences > Media > Frame Count). Interchange files,
    // burn-ins and exports keep real timecode from timecode().
    struct DisplayOptions {
        QString video = "timecode"; // "timecode", "frames", "feet16" or "feet35"
        int frameStart = 0;         // Frames: count from 0 or 1; -1 converts the timecode
        QString audio = "samples";  // Show Audio Time Units: "samples" or "ms"
    };
    static DisplayOptions &displayOptions();

    // Time
    double fps() const { return double(fpsNum) / fpsDen; }
    qint64 framesToUs(qint64 frames) const;
    qint64 usToFrames(qint64 us) const;
    double usToFramesF(double us) const;
    qint64 framesToSamples(qint64 frames) const;
    double samplesToFrames(double samples) const;
    qint64 sourceFrames(const Clip &clip) const;
    qint64 roomBefore(const Clip &clip) const; // frames a head trim can grow
    qint64 roomAfter(const Clip &clip) const;  // frames a tail trim can grow
    qint64 duration() const;
    QString timecode(qint64 frame) const;
    // `frame` as the Display Format shows it. `timecodeStart` is the
    // media's own start, counted in by timecode and Timecode Conversion.
    QString displayTime(qint64 frame, qint64 timecodeStart = 0) const;
    // The frame number a timecode label carries: `frame` itself unless
    // drop-frame skips numbers.
    qint64 timecodeNumber(qint64 frame) const;
    // Typed text in the Display Format back to a frame; -1 when it doesn't read.
    qint64 parseDisplay(const QString &text, qint64 timecodeStart = 0) const;

    // Lookup
    int indexOf(int id) const;
    Clip *find(int id);
    const Clip *find(int id) const;
    QList<int> withLinked(const QList<int> &ids) const;
    QVector<int> clipsOnTrack(int track) const;
    const Clip *clipAt(int track, qint64 frame) const;
    const Clip *adjacentBefore(const Clip &clip) const;
    const Clip *adjacentAfter(const Clip &clip) const;

    // Tracks
    QVector<int> displayOrder() const;
    int displayRow(int track) const;
    QString trackName(int track) const;
    QString trackLabel(int track) const;
    int trackNumber(int track) const;
    int trackOfKind(bool video, int number) const;
    bool validTrack(int track) const { return track >= 0 && track < tracks.size(); }
    bool editable(int track) const { return track == kStyleTrack || (validTrack(track) && !tracks[track].locked && tracks[track].frozen.isEmpty()); }

    // Edits. Each returns whether it changed anything.
    void adoptFormat(const MediaInfo &info);
    void setFormat(int width, int height, int fpsNum, int fpsDen);
    void clearRange(int track, qint64 from, qint64 to, const QSet<int> &keep = {}, QHash<int, int> *links = nullptr);
    // Splits and shifts the tracks at `at`: the `receivers` always, other
    // tracks while their Sync Lock is on.
    void openGap(qint64 at, qint64 length, const QSet<int> &receivers = {});
    // Markers from `from` on move by `delta` (Ripple Sequence Markers);
    // a removal (delta < 0) drops those in the removed span.
    void rippleMarkers(qint64 from, qint64 delta);
    // A cut whose two sides play on from each other: same media, speed
    // and direction, source time continuing and no transition between.
    bool isThroughEdit(const Clip &left, const Clip &right) const;
    // Joins through edits at either end of `ids` (and their linked clips).
    bool joinThroughEdits(const QList<int> &ids);
    // Audio track types: Standard and Mono hold mono and stereo clips, 5.1
    // only 5.1 clips, Adaptive anything up to 32 channels but 5.1.
    static bool kindAccepts(const QString &kind, int layout);
    static QString kindFor(int layout); // the track type a layout needs
    bool accepts(int track, const Clip &clip) const;
    // An audio track that takes `layout` and is free over [from, to):
    // `preferred` if it will do, else the next one down, else -1.
    int compatibleAudioTrack(int preferred, int layout, qint64 from, qint64 to) const;
    // Add Tracks: `count` tracks of a kind after the `after`-th track of
    // that kind (0 before the first, past the last appends).
    bool addTracks(bool video, int count, int after, const QString &kind = {});
    // Delete Tracks: these tracks and their clips; one of each kind stays.
    bool deleteTracks(const QList<int> &list);
    bool setWorkArea(qint64 in, qint64 out);
    QList<int> place(const MediaInfo &info, qint64 inUs, qint64 outUs, qint64 at, int videoTrack, int audioTrack,
                     bool insert, bool wantVideo = true, bool wantAudio = true, double stillSeconds = 5);
    int placeTitle(qint64 at, int track, qint64 length, const QString &text);
    // Color Matte ("matte"), Black Video ("black"), Transparent Video
    // ("transparent"), Bars and Tone ("bars"), HD Bars and Tone ("hdBars"),
    // Adjustment Layer ("adjustment").
    QList<int> placeSynthetic(const QString &kind, qint64 at, int videoTrack, int audioTrack, qint64 length,
                              const QVariantMap &item = {});
    bool slide(int id, qint64 delta);
    bool rateStretch(int id, bool head, qint64 delta);
    bool setLevel(const QList<int> &ids, double db, bool relative);
    bool move(const QList<int> &ids, qint64 frames, int rows);
    bool trim(int id, bool head, qint64 delta, bool ripple);
    bool roll(int id, bool head, qint64 delta);
    bool slip(const QList<int> &ids, qint64 delta);
    bool nudge(const QList<int> &ids, qint64 frames);
    QList<int> split(const QList<int> &ids, qint64 frame);
    bool remove(const QList<int> &ids, bool ripple);
    bool lift(qint64 from, qint64 to, bool extract);
    bool setSpeed(const QList<int> &ids, double speed, bool reverse, bool ripple);
    bool setTransition(int id, bool head, qint64 frames, const QString &type = {});
    // One of a transition's settings (transitions::settingsFor()); an invalid
    // value goes back to the default. Shared with the clip across the cut.
    bool setTransitionSetting(int id, bool head, const QString &key, const QVariant &value);
    bool link(const QList<int> &ids, bool linked);
    bool group(const QList<int> &ids, bool grouped);
    QList<int> withGroups(const QList<int> &ids) const;
    // Frame ranges where no track has a clip, before the last clip ends.
    QVector<QPair<qint64, qint64>> gaps() const;
    bool closeGaps(qint64 from = 0, qint64 to = -1);
    bool addTrack(bool video);
    bool removeTrack(int track);
    bool setTrackFlag(int track, const QString &flag, const QVariant &value);
    bool toggleMarker(qint64 frame);
    bool setMarker(qint64 frame, const Marker &marker); // replaces the marker at `frame`
    bool removeMarker(qint64 frame);
    int markerAt(qint64 frame) const;
    // Gives every sequence marker without an id (or with a duplicate) a new one.
    void assignMarkerIds();
    bool setInOut(qint64 in, qint64 out);
    // Clips copied from any sequence, starts relative to the first one.
    QList<int> paste(const QVector<Clip> &clips, qint64 at, bool insert);

    // Effects
    bool addEffect(int id, const QString &type);
    bool removeEffect(int id, int index);
    bool moveEffect(int id, int index, int to);
    bool setEffectEnabled(int id, int index, bool enabled);
    bool setParam(int id, int index, const QString &key, double value, double keyTime);
    bool setAnimated(int id, int index, const QString &key, bool animated, double keyTime);
    bool toggleKey(int id, int index, const QString &key, double keyTime);
    bool setString(int id, int index, const QString &key, const QString &value);
    bool moveKey(int id, int index, const QString &key, double fromTime, double toTime, double value);
    bool setKeyInterpolation(int id, int index, const QString &key, double time, int interpolation);
    bool setClipValue(int id, const QString &key, const QVariant &value);

    // Navigation and snapping
    qint64 snap(qint64 frame, qint64 threshold, const QSet<int> &exclude, qint64 playhead, bool *snapped = nullptr) const;
    qint64 nextEdit(qint64 frame) const;
    qint64 previousEdit(qint64 frame) const;

    // Files
    QJsonObject toJson() const;
    static TimelineState fromJson(const QJsonObject &json, QString *error = nullptr);
    void sanitize();

    bool operator==(const TimelineState &) const = default;
};

// Clips that sit inside other sequences need those sequences to render; the
// renderers get the whole set.
struct SequenceSet {
    int root = 0;
    QHash<int, TimelineState> sequences;
    const TimelineState *find(int id) const
    {
        const auto it = sequences.find(id);
        return it == sequences.end() ? nullptr : &it.value();
    }
};

QJsonObject effectToJson(const Effect &effect);
// Caption tracks and styles in the sequence's JSON (captions.cpp).
QJsonObject captionToJson(const Caption &caption);
QJsonObject captionStyleToJson(const CaptionStyle &style);
CaptionStyle captionStyleFromJson(const QJsonObject &json);
QJsonArray captionTracksToJson(const TimelineState &state);
QJsonArray captionStylesToJson(const TimelineState &state);
void captionsFromJson(TimelineState &state, const QJsonObject &json);
Effect effectFromJson(const QJsonObject &json);
