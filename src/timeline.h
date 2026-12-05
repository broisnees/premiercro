#pragma once

#include "timelinestate.h"

#include <QAbstractListModel>
#include <QJsonArray>
#include <QElapsedTimer>
#include <QUndoStack>
#include <atomic>
#include <functional>
#include <memory>

class MediaPool;

struct SequenceEntry {
    int id = 0;
    QString name;
    TimelineState state;
    bool operator==(const SequenceEntry &) const = default;
};

// The project's sequences as QML sees them. The list model holds the clips
// of the active sequence (the open Timeline tab); edits copy its state,
// apply one TimelineState operation and push before and after onto a single
// undo stack, so undo can also reach back into other sequences. Rows are
// diffed by clip id, so delegates survive edits.
// Timeline preferences the edits follow, set from Preferences.
struct EditPrefs {
    bool restoreOpen = true;    // reopen every sequence tab a project had
    bool mismatchWarning = true; // ask about a first clip unlike the sequence
    bool autoTracks = true;     // add the partner track an edit needs
    bool monoAsStereo = false;  // Default Audio Tracks: mono media as a stereo clip (both sides)
    bool stereoAsMono = false;  // stereo media as two mono clips
    bool surroundAsMono = false;  // 5.1 media as six mono clips
    bool multiAsMono = false;     // other multichannel media as a mono clip per channel
    bool multiAsStereo = false;   // ...or as stereo clips, channels paired 1+2, 3+4...
    // Media > Default Media Scaling: Set to Frame Size. Placed media fits
    // the frame through Motion > Scale, so it keeps its full resolution and
    // scales back up sharp; Scale to Frame Size instead renders it at frame size.
    bool setToFrame = false;
};

class Timeline : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(double fps READ fps NOTIFY formatChanged)
    // Project Settings > Display Format, for bindings that show times:
    // "timecode", "frames", "feet16" or "feet35"; and audio units.
    Q_PROPERTY(QString displayFormat READ displayFormat NOTIFY displayFormatChanged)
    Q_PROPERTY(QString audioDisplayFormat READ audioDisplayFormat NOTIFY displayFormatChanged)
    Q_PROPERTY(int frameWidth READ frameWidth NOTIFY formatChanged)
    Q_PROPERTY(int frameHeight READ frameHeight NOTIFY formatChanged)
    // The Sequence Style's clip id (TimelineState::kStyleClip): the effect,
    // key and mask calls take it like a clip's.
    Q_PROPERTY(int styleClipId READ styleClipId CONSTANT)
    Q_PROPERTY(QString formatText READ formatText NOTIFY formatChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList markers READ markers NOTIFY markersChanged)
    Q_PROPERTY(QVariantList captions READ captions NOTIFY captionsChanged)
    Q_PROPERTY(bool showCaptions READ showCaptions WRITE setShowCaptions NOTIFY showCaptionsChanged)
    Q_PROPERTY(bool maskTracking READ maskTracking NOTIFY maskTrackingChanged)
    // Project > Project Read-Only: no edits at all until it's lifted.
    Q_PROPERTY(bool readOnly MEMBER m_readOnly NOTIFY readOnlyChanged)
    Q_PROPERTY(double maskTrackProgress READ maskTrackProgress NOTIFY maskTrackingChanged)
    // The sequence frame tracking last reached (Mask Path > Preview follows it).
    Q_PROPERTY(qint64 maskTrackFrame READ maskTrackFrame NOTIFY maskTrackingChanged)
    Q_PROPERTY(qint64 inPoint READ inPoint NOTIFY inOutChanged)
    Q_PROPERTY(qint64 outPoint READ outPoint NOTIFY inOutChanged)
    Q_PROPERTY(double masterVolume READ masterVolume NOTIFY masterVolumeChanged)
    Q_PROPERTY(QVariantList selection READ selection NOTIFY selectionChanged)
    Q_PROPERTY(int videoTarget READ videoTarget NOTIFY targetsChanged)
    // Ctrl+0 / Ctrl+9 untarget (or retarget) every video / audio track.
    Q_PROPERTY(bool videoTargeted READ videoTargeted NOTIFY targetsChanged)
    Q_PROPERTY(bool audioTargeted READ audioTargeted NOTIFY targetsChanged)
    Q_PROPERTY(int audioTarget READ audioTarget NOTIFY targetsChanged)
    // Every lit target cell: the primary target of each kind plus any
    // extra tracks lit with Ctrl-click or Ctrl-drag.
    Q_PROPERTY(QVariantList targetedTracks READ targetedTracksVariant NOTIFY targetsChanged)
    Q_PROPERTY(bool linkedSelection READ linkedSelection WRITE setLinkedSelection NOTIFY selectionChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(QString undoText READ undoText NOTIFY historyChanged)
    Q_PROPERTY(QString redoText READ redoText NOTIFY historyChanged)
    Q_PROPERTY(QStringList history READ history NOTIFY historyChanged)
    Q_PROPERTY(int historyIndex READ historyIndex NOTIFY historyChanged)
    Q_PROPERTY(QVariantList sequences READ sequences NOTIFY sequencesChanged)
    Q_PROPERTY(QVariantList openSequences READ openSequences NOTIFY sequencesChanged)
    Q_PROPERTY(int activeSequence READ activeSequence NOTIFY sequencesChanged)
    Q_PROPERTY(QString activeName READ activeName NOTIFY sequencesChanged)

public:
    enum Role {
        IdRole = Qt::UserRole + 1, NameRole, PathRole, KindRole, TrackRole, RowRole, StartRole, DurationRole, InRole,
        VideoRole, LinkRole, SelectedRole, SourceUsRole, InUsRole, PrevRole, NextRole, TransInRole, TransOutRole,
        TransInTypeRole, TransOutTypeRole, SpeedRole, ReverseRole, LabelRole, EnabledRole, EffectCountRole,
        VolumeRole, KeyframedRole, SequenceIdRole, BandRole, ThroughRole, SyncOffsetRole, DuplicatesRole,
        ClipMarkersRole, SourceNameRole, LayoutRole, ChannelModeRole, SoundTypeRole, FxStateRole
    };

    explicit Timeline(MediaPool *pool = nullptr, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    const TimelineState &state() const { return m_state; }
    SequenceSet scene() const;
    QVector<SequenceEntry> library() const;
    int activeSequence() const { return m_active; }
    QString activeName() const;
    QList<int> openIds() const { return m_open; }

    // A whole project: replaces every sequence and clears undo.
    void reset(const QVector<SequenceEntry> &sequences, int active, const QList<int> &open = {});
    void reset(const TimelineState &state);
    QUndoStack *undoStack() { return &m_undo; }
    void applyState(int sequenceId, const TimelineState &state);
    void applyLibrary(const QVector<SequenceEntry> &sequences, int active);
    // One undoable edit of the open sequence made outside this class (the
    // Clip and Sequence menu commands in ClipOps, code in other files);
    // false if nothing changed.
    bool editWith(const QString &label, const std::function<void(TimelineState &)> &apply, const QString &mergeKey = {});
    MediaPool *pool() const { return m_pool; }
    const TimelineState *sequenceState(int id) const;
    // One undoable edit across every sequence at once; false if nothing changed.
    bool editAllWith(const QString &label, const std::function<void(QVector<SequenceEntry> &)> &apply);
    bool editMasterEffects(const QString &label, const std::function<bool(QVector<Effect> &)> &change, const QString &path,
                           const QString &mergeKey = {});

    double fps() const { return m_state.fps(); }
    // The sequence is the same but its media changed on disk: players draw and
    // mix it again.
    void touch() { emit stateChanged(); }
    int frameWidth() const { return m_state.width; }
    int frameHeight() const { return m_state.height; }
    QString formatText() const;
    qint64 duration() const { return m_state.duration(); }
    QVariantList tracks() const;
    QVariantList markers() const;
    // Every clip of the open sequence in brief, for the Search panel:
    // [{id, name, start, track, video, kind, effects: [names]}].
    Q_INVOKABLE QVariantList clipSummaries() const;
    QVariantList captions() const; // [{id, start, duration, text, timecode, endTimecode}]
    bool showCaptions() const { return m_state.showCaptions; }
    void setShowCaptions(bool on);
    Q_INVOKABLE int addCaption(qint64 start, qint64 duration, const QString &text);
    Q_INVOKABLE bool setCaption(int id, qint64 start, qint64 duration, const QString &text);
    Q_INVOKABLE bool removeCaption(int id);
    Q_INVOKABLE int importSrt(const QString &path);
    // Media > Include captions on import: where a placed file's own captions
    // come from (SubRip text, or empty). Set by main.
    static std::function<QString(const QString &)> &captionSource();
    // Where a file's captions came from: "" (subtitles), "cea608", or
    // "cea708" (closed captions brought in at the wide aspect, Preferences
    // > Graphics/Captions). Closed captions land on a track of that standard.
    static std::function<QString(const QString &)> &captionKindSource();
    // Adds `srt` (times in the clip's source) under clip `id`, as far as it
    // reaches; returns how many.
    Q_INVOKABLE int addClipCaptions(int id, const QString &srt, const QString &kind = QString());
    Q_INVOKABLE bool exportSrt(const QString &path) const;
    // File > Export > EDL ("edl"), Final Cut Pro XML ("xml") or Markers
    // ("markers", CSV or HTML by the file's extension) for the open sequence.
    Q_INVOKABLE bool exportInterchange(const QString &kind, const QString &path) const;
    // File > Import of an EDL (.edl) or Final Cut Pro XML (.xml): a new
    // sequence with its clips, found by the source file the list names,
    // else by clip name or reel among the project's media. Returns the new
    // sequence's id, or 0 with a message.
    Q_INVOKABLE int importInterchange(const QString &path);
    qint64 inPoint() const { return m_state.inPoint; }
    qint64 outPoint() const { return m_state.outPoint; }
    double masterVolume() const { return m_state.masterVolume; }
    // The Mix track's automation (track kMasterBus, -2, in the automation calls).
    Q_INVOKABLE double masterVolumeAt(qint64 frame) const { return m_state.masterAt(double(frame)); }
    Q_INVOKABLE QString masterAutomation() const { return m_state.masterAutomation; }
    Q_INVOKABLE QVariantList masterAutomationKeys() const;
    QVariantList selection() const;
    int videoTarget() const { return m_videoTarget; }
    bool videoTargeted() const { return m_videoTargeted; }
    bool audioTargeted() const { return m_audioTargeted; }
    Q_INVOKABLE void setTargeted(bool video, bool on);
    // The targeted track of a kind, or -1 while that kind is untargeted.
    int targetOf(bool video) const;
    // All targeted tracks of both kinds (primary first per kind).
    QList<int> targetedTracks() const;
    QVariantList targetedTracksVariant() const;
    Q_INVOKABLE bool isTrackTargeted(int track) const;
    // Lights or darkens one track's target cell without moving the primary
    // target, unless it is the primary being switched off.
    Q_INVOKABLE void setTrackTargeted(int track, bool on);
    int audioTarget() const { return m_audioTarget; }
    bool linkedSelection() const { return m_linkedSelection; }
    void setLinkedSelection(bool on);
    bool canUndo() const { return m_undo.canUndo(); }
    bool canRedo() const { return m_undo.canRedo(); }
    QString undoText() const { return m_undo.undoText(); }
    QString redoText() const { return m_undo.redoText(); }
    QStringList history() const;
    int historyIndex() const { return m_undo.index(); }
    QVariantList sequences() const;
    QVariantList openSequences() const;

    // Sequences
    Q_INVOKABLE int newSequence(const QString &name, int width, int height, int fpsNum, int fpsDen,
                                int videoTracks = 3, int audioTracks = 3);
    Q_INVOKABLE void openSequence(int id);
    Q_INVOKABLE void closeSequence(int id);
    // Sequence tabs dragged into a new order.
    Q_INVOKABLE void moveOpenSequence(int from, int to);
    Q_INVOKABLE bool renameSequence(int id, const QString &name);
    Q_INVOKABLE bool deleteSequence(int id);
    Q_INVOKABLE int duplicateSequence(int id);
    // Import Project: another project's sequences join this one under new
    // ids, nests pointing at their new ids. Returns old id -> new id.
    QHash<int, int> addSequences(const QVector<SequenceEntry> &entries, const QString &undoText);
    Q_INVOKABLE bool setSequenceFormat(int width, int height, int fpsNum, int fpsDen);
    // New Sequence > Settings beyond size and rate (SequenceSettings) as a
    // map, and Sequence Settings changing them with the format in one undo
    // step; `scaleMotion` scales Motion's position and scale with the frame.
    Q_PROPERTY(QVariantMap sequenceSettings READ sequenceSettings NOTIFY formatChanged)
    QVariantMap sequenceSettings() const { return m_state.settings.toMap(); }
    Q_INVOKABLE bool applySequenceSettings(int width, int height, int fpsNum, int fpsDen, const QVariantMap &settings,
                                           bool scaleMotion = false);
    // A sequence from the New Sequence dialog: name, width, height, fpsNum,
    // fpsDen, settings, videoTracks, and audioTracks as [{name, kind, pan}].
    Q_INVOKABLE int newSequenceFrom(const QVariantMap &spec);
    Q_INVOKABLE int nestSelection();
    // Make Subsequence (Shift+U): the selected clips copied into a new
    // sequence; the open one doesn't change.
    Q_INVOKABLE int makeSubsequence();
    // Clip > Video Options. Add Frame Hold turns the video from the playhead
    // on into a hold of that frame; Insert Frame Hold Segment opens a gap
    // (two seconds unless told) holding it; Set to Frame Size scales the
    // media to fill the frame through Motion's Scale.
    Q_INVOKABLE bool addFrameHold(qint64 frame);
    Q_INVOKABLE bool insertFrameHold(qint64 frame, qint64 frames = -1);
    Q_INVOKABLE bool setToFrameSize(const QVariantList &ids);
    Q_INVOKABLE bool fitToFrame(const QVariantList &ids, bool fill);
    Q_INVOKABLE bool setClipColor(const QVariantList &ids, const QVariantMap &values, bool allInstances);
    // Frame Hold Options: per clip the held source frame (-1 for none).
    Q_INVOKABLE bool setFrameHold(const QVariantList &ids, const QVariantList &holds, bool holdFilters);
    // Reverse Match Frame (Shift+R): the sequence frame where a source
    // frame of `path` plays, or -1.
    Q_INVOKABLE qint64 reverseMatchFrame(const QString &path, qint64 sourceFrame) const;
    // Points clips at media that moved: {old path: new path}, in every sequence.
    bool remapMedia(const QHash<QString, QString> &moves, bool undoable);
    // A growing file got longer: its clips may now trim out further.
    void updateSourceLength(const QString &path, qint64 durationUs);
    Q_INVOKABLE QVariantMap sequenceInfo(int id) const;

    // Editing
    // fitLength > 0 is Fit to Fill: the marked source plays at whatever
    // speed fills that many frames.
    // `streams`: 0 places video and audio as patched, 1 the video only and
    // 2 the audio only (the Source monitor's Drag Video/Audio Only).
    Q_INVOKABLE QVariantList placeMedia(const QString &path, qint64 frame, int track = -1, bool insert = false,
                                        qint64 inUs = -1, qint64 outUs = -1, qint64 fitLength = 0, int streams = 0);
    // A punch-in voice-over take: the file began at sequence frame
    // `takeFrame` (in the preroll); it's imported and its clip goes on audio
    // track `track` exactly from `in` to `out` (Out exclusive), overwriting
    // that range of that track only. With `takeSeconds` (the file's length)
    // a take stopped early ends where its sound does, and one stopped
    // before In is deleted and places nothing.
    Q_INVOKABLE QVariantList placePunchIn(const QString &path, int track, qint64 takeFrame, qint64 in, qint64 out,
                                          double takeSeconds = -1);
    // Dropping media on the Program Monitor's edit overlay: `zone` is
    // "insert" or "overwrite" (at `frame`, on the targeted tracks),
    // "placeOnTop" (at `frame`, on the first track above every clip in the
    // way), "appendAbove" (after the topmost clip under `frame`, one track
    // up) or "append" (at the sequence's end). Returns the placed clips.
    Q_INVOKABLE QVariantList dropEdit(const QString &zone, const QString &path, qint64 frame, qint64 inUs = -1,
                                      qint64 outUs = -1, int streams = 0);
    // Timeline's "Insert and overwrite sequences as nests or individual
    // clips": on (the default) a sequence goes in as one nested clip, off
    // as its own clips.
    Q_PROPERTY(bool nestSequences MEMBER m_nestSequences NOTIFY nestSequencesChanged)
    Q_INVOKABLE int addTitle(qint64 frame, const QString &text, qint64 frames = -1);
    // New Item: a synthetic clip with the dialog's settings (Clip::item).
    Q_INVOKABLE QVariantList addSynthetic(const QString &kind, qint64 frame, qint64 frames, const QVariantMap &item = {});
    // Re-editing one (double-clicking a counting leader): its settings, on
    // it and on the clips linked to it.
    Q_INVOKABLE bool setItemSettings(int id, const QVariantMap &item);
    Q_INVOKABLE bool slideClip(int id, qint64 delta);
    Q_INVOKABLE bool rateStretch(int id, bool head, qint64 delta);
    Q_INVOKABLE bool setAudioLevel(const QVariantList &ids, double db, bool relative);
    Q_INVOKABLE double peakDb(int id) const;
    // A gesture (a mouse press to its release; main.cpp watches for them):
    // every edit made inside it is one undo step.
    Q_INVOKABLE void beginGesture();
    Q_INVOKABLE void endGesture();
    bool inGesture() const { return m_gesture != 0; }
    // Audio Gain on master clips (the Project panel): a master Amplify
    // named Audio Gain, so every instance of the media plays at that gain;
    // relative adds to what it had. 0 dB set removes it.
    Q_INVOKABLE bool setMasterAudioGain(const QStringList &paths, double db, bool relative);
    Q_INVOKABLE double masterAudioGain(const QString &path) const;
    // The loudest sample in the whole file, in dB (-96 when silent).
    Q_INVOKABLE double mediaPeakDb(const QString &path) const;
    Q_INVOKABLE bool moveClips(const QVariantList &ids, qint64 frames, int rows);
    // Alt-drag: copies of the clips, moved by `frames` and `rows`.
    Q_INVOKABLE bool duplicateClips(const QVariantList &ids, qint64 frames, int rows);
    // Ctrl-drag: an insert edit at the drop point, pushing later clips on
    // the receiving tracks right; with `copy` the originals stay.
    Q_INVOKABLE bool insertMoveClips(const QVariantList &ids, qint64 frames, int rows, bool copy);
    // Ctrl+Alt-drag, Premiere's rearrange edit: the clips are extracted
    // (the gap closes on their tracks) and inserted where they're dropped,
    // so a clip dropped past its neighbor swaps places with it.
    Q_INVOKABLE bool rearrangeClips(const QVariantList &ids, qint64 frames, int rows);
    Q_INVOKABLE bool nudgeSelection(qint64 frames);
    Q_INVOKABLE bool trimClip(int id, bool head, qint64 delta, bool ripple = false);
    // Trims an audio clip's head or tail to a sample: `sourceSec` seconds
    // into its media. The frame edge moves to the frame holding that
    // sample and the sound starts (or stops) on it; linked clips stay put.
    // Normal-speed audio only; false when the edge can't go there.
    Q_INVOKABLE bool trimAudioToSample(int id, bool head, double sourceSec);
    // [head, tail]: where a clip's sound starts and stops, in fractional
    // sequence frames (its sample-accurate edges, else its frame edges).
    Q_INVOKABLE QVariantList clipAudioEdges(int id) const
    {
        const Clip *clip = m_state.find(id);
        if (!clip)
            return {};
        const auto [head, tail] = clip->audioEdges(m_state.fps());
        return {head, tail};
    }
    Q_INVOKABLE bool rollEdit(int id, bool head, qint64 delta);
    // The edit point nearest `frame` on `track` (-1: the video target):
    // {frame, outgoing, incoming} with clip ids, 0 where there's no clip.
    Q_INVOKABLE QVariantMap editPointAt(qint64 frame, int track = -1) const;
    // Trim an edit point: mode "roll", "out" (ripple the outgoing tail) or
    // "in" (ripple the incoming head), by `delta` frames.
    Q_INVOKABLE bool trimEdit(int outgoing, int incoming, const QString &mode, qint64 delta);
    // Whether trimEdit would change anything (dynamic trimming finds how far it can go).
    Q_INVOKABLE bool canTrimEdit(int outgoing, int incoming, const QString &mode, qint64 delta) const;
    Q_INVOKABLE bool slipClips(const QVariantList &ids, qint64 delta);
    // The out-of-sync badge's menu: Move into Sync slides the clip back
    // into line with its linked partner; Slip into Sync keeps it in place
    // and slips its source instead. The partner stays put.
    Q_INVOKABLE bool moveIntoSync(int id);
    // Clip > Rotate 90° Clockwise / Counterclockwise and Flip Horizontal /
    // Vertical, without Effect Controls: Motion's rotation turns (keys
    // and all); a flip adds the Flip effect, or takes it off again.
    Q_INVOKABLE bool rotateClips(const QVariantList &ids, double degrees);
    // Ken Burns: Motion keys from the clip's first frame to its last that
    // slowly zoom ("zoomIn", "zoomOut") or pan across ("panLeft", "panRight",
    // "panUp", "panDown": the way the view travels) a photo or any clip.
    Q_INVOKABLE bool kenBurns(const QVariantList &ids, const QString &style);
    Q_INVOKABLE bool flipClips(const QVariantList &ids, bool horizontal);
    Q_INVOKABLE bool slipIntoSync(int id);
    Q_INVOKABLE bool splitClip(int id, qint64 frame);
    // The clip alone, not its linked partner (the Razor with Alt).
    Q_INVOKABLE bool splitClipOnly(int id, qint64 frame);
    Q_INVOKABLE bool splitAt(qint64 frame);
    Q_INVOKABLE bool deleteSelection(bool ripple);
    Q_INVOKABLE bool rippleDeleteGap(int track, qint64 frame);
    // The empty span around frame on track, bounded by its neighbouring
    // clips: {start, end}, or an empty map over a clip or past the last one.
    Q_INVOKABLE QVariantMap gapAt(int track, qint64 frame) const;
    Q_INVOKABLE bool liftInOut(bool extract);
    Q_INVOKABLE bool addTransition(qint64 frame, bool video, bool audio, const QString &type = {}, qint64 frames = -1);
    Q_INVOKABLE bool applyTransitionToClip(int id, qint64 frame, const QString &type, qint64 frames = -1);
    Q_INVOKABLE bool removeTransitions();
    Q_INVOKABLE bool setClipTransition(int id, bool head, qint64 frames, const QString &type);
    // A transition's custom setting, for both clips at the cut; an undefined
    // value restores the default.
    Q_INVOKABLE bool setClipTransitionSetting(int id, bool head, const QString &key, const QVariant &value);
    Q_INVOKABLE QVariantList transitionSettings(const QString &type) const;
    // Frames of a clip's transition before its cut (see transitionLead()).
    Q_INVOKABLE qint64 transitionLead(int id, bool head) const;
    // Effect Controls' A or B preview of a clip's transition `at` (0..1) of
    // its way, from the clips' own pictures when `actual`, else A and B
    // stand-ins: a PNG data URL.
    Q_INVOKABLE QString transitionPreview(int id, bool head, double at, bool actual) const;
    Q_INVOKABLE bool setSpeed(const QVariantList &ids, double speed, bool reverse, bool ripple);
    Q_INVOKABLE bool setClipValue(const QVariantList &ids, const QString &key, const QVariant &value);
    Q_INVOKABLE bool setLinked(bool linked);
    Q_INVOKABLE bool setTrackFlag(int track, const QString &flag, const QVariant &value);
    // Toggle Mute / Solo / Track Output for All Targeted Tracks: `flag` on
    // the targeted tracks of a kind, turned on unless all of them have it
    // already. One undo step.
    Q_INVOKABLE bool toggleTargetedFlag(bool video, const QString &flag);
    // Track heights are how I look at the sequence, not edits: they save
    // with the project but stay out of undo.
    Q_INVOKABLE void setTrackHeight(int track, int height);
    // Audio Track Mixer: insert effects in five slots per track, and
    // volume/pan automation.
    // [{slot, type, name, enabled, params, strings}], each param's value at
    // sequence frame `frame` and whether it's automated.
    Q_INVOKABLE QVariantList trackEffects(int track, double frame = 0) const;
    // The channels an audio effect takes in and gives out, {in, out}, for
    // the "In: 2 | Out: 2" footers: a clip's effect when `clipId` is set
    // (`index` into its effects), else track `track`'s insert `index`.
    Q_INVOKABLE QVariantMap effectChannels(int clipId, int track, int index) const;
    Q_INVOKABLE bool setTrackEffect(int track, int slot, const QString &type); // empty type clears the slot
    Q_INVOKABLE bool setTrackEffectEnabled(int track, int slot, bool enabled);
    Q_INVOKABLE bool setTrackEffectParam(int track, int slot, const QString &key, double value);
    // Several values at once (a preset), as one undo step.
    Q_INVOKABLE bool setTrackEffectParams(int track, int slot, const QVariantMap &values, const QString &undoText = QString());
    Q_INVOKABLE bool setTrackEffectString(int track, int slot, const QString &key, const QString &value); // a file an effect reads
    // Effect chains: a track's inserts as JSON (static values; track
    // automation stays with the track), a clip's audio effects (not the
    // intrinsic Volume, Channel Volume and Panner) the same way, and a chain
    // pasted onto a track, replacing its inserts or filling the free slots
    // (five at most). Keys a clip effect had are dropped on a track.
    Q_INVOKABLE QJsonArray trackEffectsJson(int track) const;
    Q_INVOKABLE QJsonArray clipAudioEffectsJson(int id) const;
    Q_INVOKABLE bool pasteTrackEffects(int track, const QJsonArray &effects, bool replace);
    Q_INVOKABLE bool setTrackAutomation(int track, const QString &mode);
    // Writes a volume ("volume", dB) or pan ("pan") automation point at `frame`.
    Q_INVOKABLE bool writeTrackAutomation(int track, const QString &key, double value, qint64 frame);
    // Preferences > Audio > Automation Keyframe Optimization: drop points
    // that sit on the line between their neighbors, and points closer than
    // `minIntervalMs` to the one before (0 is off).
    void setAutomationThinning(bool linear, int minIntervalMs) { m_thinLinear = linear; m_thinIntervalMs = minIntervalMs; }
    static void writeThinned(Param &param, double frame, double value, bool linear, double tolerance, double minFrames);
    Q_INVOKABLE bool clearTrackAutomation(int track, qint64 frame = 0);
    // Writes an automation point for an insert effect's parameter.
    Q_INVOKABLE bool writeTrackEffectAutomation(int track, int slot, const QString &key, double value, qint64 frame);
    // Safe During Write: `id` is "volume", "pan" or "fx:<slot>:<key>"; the
    // Mix track (kMasterBus) has its volume only.
    Q_INVOKABLE bool trackSafe(int track, const QString &id) const;
    Q_INVOKABLE bool setTrackSafe(int track, const QString &id, bool on);
    Q_INVOKABLE QVariantList trackValues(qint64 frame) const; // [{index, volume, pan, automated}]
    Q_INVOKABLE QVariantList audioEffectCatalog() const;
    // Essential Sound. Loudness of a clip as it plays (its effects, not its
    // volume), in LUFS, approximated by K-weighting and 400 ms gated blocks.
    Q_INVOKABLE double measureLoudness(int id);
    // measureLoudness off the GUI thread: a long clip mixes for a few hundred
    // milliseconds. loudnessMeasured() answers the latest request only.
    Q_INVOKABLE void measureLoudnessLater(int id);
    // Noise Reduction's Get Noise Profile: listens to clip `id` (through the
    // effects before slot `index`) between the In and Out points, or over
    // the whole clip when they don't cover part of it, and stores the noise
    // spectrum in that effect as one undo step. Returns the seconds heard,
    // 0 when there was nothing to learn from. On a DeHummer it learns the
    // hum instead: 50 or 60 Hz and how many harmonics stand out.
    Q_INVOKABLE double captureNoiseProfile(int id, int index);
    // Sets each clip's volume so it plays at `target` LUFS; returns how many.
    Q_INVOKABLE int matchLoudness(const QVariantList &ids, double target);
    // Music and ambience dip under dialogue: volume keyframes `reduceDb`
    // down wherever a dialogue clip plays, fading over `fadeFrames`.
    // Essential Sound's Duration > Remix: makes a music clip `frames` long
    // by cutting it where it jumps to a moment that sounds the same, with a
    // short crossfade over the join. False (with a message) when the clip
    // can't take it: sped up, too short, or with no room to grow.
    Q_INVOKABLE bool remix(int id, qint64 frames);
    // Essential Sound's Ducking: dips the clips' volume wherever a clip of
    // a type in `against` plays ("dialogue", "music", "sfx", "ambience",
    // "" for untagged). With a sensitivity (0-10) it listens to them and
    // dips only where they're loud enough, more often the higher it is.
    Q_INVOKABLE int duck(const QVariantList &ids, double reduceDb, int fadeFrames,
                         const QStringList &against = {"dialogue"}, double sensitivity = -1);
    // Envelope follower to automation: the selected audio clip on the top
    // track is the key; every other selected audio clip gets volume keys
    // from its smoothed loudness, dipping by up to amountDb where the key
    // is loud (invert false) or where it is quiet (invert true).
    Q_INVOKABLE int followEnvelope(const QVariantList &ids, double amountDb, bool invert, int releaseFrames = 6);
    // Clip > Separate Crosstalk: two or more dialogue mics recorded at
    // once each pick up the other speakers. Wherever another mic is
    // `marginDb` louder than this one (and someone is speaking), this
    // one's volume dips `reduceDb`, with `fadeFrames` fades, as volume
    // keyframes (replacing any it had). Returns how many clips it changed.
    Q_INVOKABLE int separateCrosstalk(const QVariantList &ids, double reduceDb = 18, double marginDb = 6, int fadeFrames = 2);
    // The frames (indexes into the level lists, which line up) where mic
    // `index` hears crosstalk: another mic is `marginDb` louder and above
    // `floorDb`. Runs shorter than `minFrames` are dropped and gaps
    // shorter than `fillFrames` closed, so it doesn't flutter.
    static QVector<QPair<int, int>> crosstalkSpans(const QVector<QVector<float>> &levelsDb, int index, double marginDb,
                                                   double floorDb = -45, int minFrames = 3, int fillFrames = 6);
    // A stereo clip becomes two: left on its track, right on the next audio track.
    Q_INVOKABLE bool breakoutToMono(int id, int channels = 0);
    // Multichannel mono media as stereo clips: channels 1+2, 3+4..., each
    // pair on its own stereo track (an odd last channel stays mono).
    Q_INVOKABLE bool breakoutToStereoPairs(int id, int channels);
    // Multi-camera: a source sequence from media, one camera per video track,
    // lined up by their In points or by their sound. Returns its id.
    Q_INVOKABLE int createMulticam(const QStringList &paths, const QString &name, bool syncByAudio);
    // The cameras of a multicam clip and where each is at `frame`:
    // [{angle, name, path, us}] (us < 0 where that camera has no picture).
    Q_INVOKABLE QVariantList multicamAngles(int id, qint64 frame) const;
    // Cut to `angle` at `frame`: splits the multicam clip there (unless at
    // its start) and switches the part from `frame` on.
    Q_INVOKABLE bool switchAngle(int id, qint64 frame, int angle);
    // Clip > Multi-Camera > Enable: off, a multicam nest shows every camera
    // composited like any nest; on again, the angle it had.
    Q_INVOKABLE bool setMulticamEnabled(const QVariantList &ids, bool on);
    Q_INVOKABLE bool multicamEnabled(int id) const;
    Q_INVOKABLE bool isMulticamClip(int id) const;
    // Flatten: each multicam clip becomes the clips of its showing camera
    // (and the sound it plays), so the edit no longer needs the source.
    Q_INVOKABLE int flattenMulticam(const QVariantList &ids);
    Q_INVOKABLE int multicamClipAt(qint64 frame) const; // on the video target, else the topmost
    // Submix tracks: buses addressed as 1000 + index in the calls above.
    Q_PROPERTY(QVariantList submixes READ submixes NOTIFY tracksChanged)
    QVariantList submixes() const;
    Q_INVOKABLE int addSubmix();
    Q_INVOKABLE bool removeSubmix(int index);
    Q_INVOKABLE bool setTrackSend(int track, int slot, int target, double level, bool preFader);
    Q_INVOKABLE QVariantList trackSends(int track) const;     // [{type, name, category}] for the slot menus
    Q_INVOKABLE void setTrackHeights(int kind, int height); // kind: 0 video, 1 audio, 2 all
    Q_INVOKABLE bool setMasterVolume(double db);
    Q_INVOKABLE bool addTrack(bool video);
    // Add Tracks dialog: counts, and after which track of the kind (0
    // before the first, a large number after the last).
    // submixAfter: where the submixes go among those there (0 before the
    // first, n after the n-th; -1 after the last); submixKind as audioKind.
    Q_INVOKABLE bool addTracks(int videoCount, int videoAfter, int audioCount, int audioAfter, int submixCount, const QString &audioKind = {},
                               int submixAfter = -1, const QString &submixKind = {});
    // Delete Tracks: these tracks with their clips (one of each kind stays).
    Q_INVOKABLE bool deleteTracks(const QVariantList &tracks);
    Q_INVOKABLE bool deleteEmptyTracks();
    // The track header's keyframe button: "" clip keyframes, "track", "none".
    // A way of looking, like track heights: saved but not undone.
    Q_INVOKABLE void setTrackKeyframes(int track, const QString &mode);
    // Shift-click on a header button: every track of the kind at once.
    Q_INVOKABLE bool setSyncLockAll(bool video, bool on);
    Q_INVOKABLE bool setFlagAll(bool video, const QString &flag, bool on);
    // Through edits: join those touching `ids` (every one when empty).
    Q_INVOKABLE bool joinThroughEdits(const QVariantList &ids);
    Q_INVOKABLE int throughEditCount(const QVariantList &ids) const;
    // Work area bar; -1 follows the sequence's start or end.
    Q_PROPERTY(qint64 workIn READ workIn NOTIFY workAreaChanged)
    Q_PROPERTY(qint64 workOut READ workOut NOTIFY workAreaChanged)
    qint64 workIn() const { return m_state.workIn; }
    qint64 workOut() const { return m_state.workOut; }
    Q_INVOKABLE bool setWorkArea(qint64 in, qint64 out);
    // Clip markers, kept on the clip in source frames; `frame` is a sequence frame.
    Q_INVOKABLE bool addClipMarker(int id, qint64 frame);
    Q_INVOKABLE bool removeClipMarker(int id, qint64 sourceFrame);
    // Drags clip `id`'s marker at `sourceFrame` to sequence frame `to`
    // (kept inside the clip); repeated calls in one drag merge into one undo
    // step. Returns the marker's new source frame, or -1.
    Q_INVOKABLE qint64 moveClipMarker(int id, qint64 sourceFrame, qint64 to);
    // The Marker dialog on a clip marker: name, comment and color.
    Q_INVOKABLE bool editClipMarker(int id, qint64 sourceFrame, const QString &name, const QString &comment, int color);
    // The clip's markers: {frame (source), at (sequence frame), name, comment, color}.
    Q_INVOKABLE QVariantList clipMarkerList(int id) const;
    // Track keyframes in the timeline: the volume ("volume") or pan ("pan")
    // automation points of a track, [{frame, value}], and taking one away.
    Q_INVOKABLE QVariantList trackAutomationKeys(int track, const QString &key) const;
    Q_INVOKABLE bool removeTrackAutomationKey(int track, const QString &key, double frame);
    Q_INVOKABLE bool moveTrackAutomationKey(int track, const QString &key, double fromFrame, double toFrame, double value);
    // Source patching on or off per kind (Ctrl+Alt+0 / Ctrl+Alt+9, Alt-click
    // the patch): Insert and Overwrite leave an unpatched kind out.
    Q_PROPERTY(bool videoPatched READ videoPatched WRITE setVideoPatched NOTIFY targetsChanged)
    Q_PROPERTY(bool audioPatched READ audioPatched WRITE setAudioPatched NOTIFY targetsChanged)
    bool videoPatched() const { return m_videoPatched; }
    bool audioPatched() const { return m_audioPatched; }
    void setVideoPatched(bool on) { if (on != m_videoPatched) { m_videoPatched = on; emit targetsChanged(); } }
    void setAudioPatched(bool on) { if (on != m_audioPatched) { m_audioPatched = on; emit targetsChanged(); } }
    Q_INVOKABLE bool removeTrack(int track);
    Q_INVOKABLE bool toggleMarker(qint64 frame);
    Q_INVOKABLE bool addMarker(qint64 frame);
    Q_INVOKABLE bool editMarker(qint64 frame, qint64 newFrame, qint64 duration, const QString &name,
                                const QString &comment, int color);
    Q_INVOKABLE bool removeMarker(qint64 frame);
    // Marker types (Comment, Chapter, Segmentation, Web Link, Flash Cue);
    // a Web Link carries a URL and a frame target.
    Q_INVOKABLE bool setMarkerType(qint64 frame, const QString &type, const QString &url, const QString &target);
    // Add Chapter Marker, Add Flash Cue Marker: a marker of that type at frame.
    Q_INVOKABLE bool addTypedMarker(qint64 frame, const QString &type);
    Q_INVOKABLE bool clearMarkers();
    // Audacity label files: lines of start, end (seconds from the sequence
    // start) and text, tab-separated. Import makes a marker per label (a
    // range marker where end > start), replacing any on the same frame;
    // one undo step. Returns how many.
    Q_INVOKABLE int importLabels(const QString &path);
    // A named marker over `duration` frames (a label), one undo step.
    Q_INVOKABLE bool addLabel(qint64 frame, qint64 duration, const QString &name);
    Q_INVOKABLE bool exportLabels(const QString &path) const;
    Q_INVOKABLE int markerIndexAt(qint64 frame) const;
    Q_INVOKABLE bool setInPoint(qint64 frame);
    Q_INVOKABLE bool setOutPoint(qint64 frame);
    // Both at once, one undo step: the In/Out bar dragged on the ruler.
    Q_INVOKABLE bool setInOutRange(qint64 in, qint64 out);
    Q_INVOKABLE bool clearInOut();
    Q_INVOKABLE bool markClip(qint64 frame);
    Q_INVOKABLE bool copySelection();
    Q_INVOKABLE bool cutSelection(bool ripple);
    // With toTargets (Premiere's way, Preferences > Timeline) the copied
    // clips land on the lowest targeted track of their kind, keeping their
    // spacing across tracks; otherwise on the tracks they came from.
    Q_INVOKABLE bool paste(qint64 frame, bool insert, bool toTargets = false);
    Q_INVOKABLE bool pasteAttributes();
    // The Paste Attributes dialog: [{key, name, video}] the copied clips
    // offer (Motion, Opacity, Time Remapping, Volume, Channel Volume,
    // Panner, then each added effect), and pasting the checked ones. With
    // scaleTimes (Scale Attribute Times) keyframes stretch to the target's
    // length; without, they keep their distance from the clip's start.
    Q_INVOKABLE QVariantList clipboardAttributes() const;
    // One effect (or a few) copied in Effect Controls, then pasted onto
    // every selected clip of the same kind; copying clips clears it. And
    // the same straight from one clip to others, for an effect dragged out
    // of Effect Controls onto a clip.
    Q_INVOKABLE bool copyEffects(int clipId, const QVariantList &indices);
    Q_INVOKABLE bool hasEffectClipboard() const { return !m_effectClipboard.isEmpty(); }
    Q_INVOKABLE bool pasteEffects(const QVariantList &ids);
    Q_INVOKABLE bool applyEffectsFrom(int sourceId, const QVariantList &indices, const QVariantList &ids);
    Q_INVOKABLE bool pasteAttributesWith(const QStringList &keys, bool scaleTimes);
    // Edit > Remove Attributes: [{type, name, video}] the clips carry, and
    // taking the chosen ones off (fixed effects go back to defaults).
    Q_INVOKABLE QVariantList attributesOf(const QVariantList &ids) const;
    Q_INVOKABLE bool removeAttributes(const QVariantList &ids, const QStringList &types);
    // Media files any sequence uses, for Edit > Remove Unused.
    Q_INVOKABLE QStringList usedMedia() const;
    // Edit > Label > Select Label Group.
    Q_INVOKABLE void selectLabelGroup();
    Q_INVOKABLE bool hasClipboard() const { return !m_clipboard.isEmpty(); }
    Q_INVOKABLE void undo() { m_undo.undo(); }
    Q_INVOKABLE void redo() { m_undo.redo(); }
    Q_INVOKABLE void jumpToHistory(int index) { m_undo.setIndex(index); }

    // Effects and keyframes; `frame` is the playhead, turned into source time.
    Q_INVOKABLE bool addEffect(const QVariantList &ids, const QString &type);
    // Master clip effects (TimelineState::masterEffects), by media path, the
    // same in every sequence; each change is one undo step across them.
    Q_INVOKABLE QVariantList masterEffects(const QString &path) const;
    Q_INVOKABLE bool addMasterEffect(const QString &path, const QString &type);
    Q_INVOKABLE bool removeMasterEffect(const QString &path, int index);
    Q_INVOKABLE bool setMasterParam(const QString &path, int index, const QString &key, double value);
    Q_INVOKABLE bool setMasterEffectEnabled(const QString &path, int index, bool enabled);
    // Project panel > Disable/Enable Masterclip Effects: every master effect
    // of those media off or on.
    Q_INVOKABLE bool setMasterEffectsEnabled(const QStringList &paths, bool enabled);
    Q_INVOKABLE bool masterEffectsEnabled(const QString &path) const;
    // MasterCommand's undo and redo: the map into every sequence.
    void applyMasterEffects(const QHash<QString, QVector<Effect>> &map);
    Q_INVOKABLE bool removeEffect(int id, int index);
    Q_INVOKABLE bool moveEffect(int id, int index, int to);
    Q_INVOKABLE bool setEffectEnabled(int id, int index, bool enabled);
    // Every audio effect of the audio clips among `ids` on or off at once
    // (not Volume, Channel Volume or Panner), as one undo step; and whether
    // any of a clip's are on.
    Q_INVOKABLE bool setAudioEffectsEnabled(const QVariantList &ids, bool enabled);
    Q_INVOKABLE bool audioEffectsEnabled(const QVariantList &ids) const;
    Q_INVOKABLE bool setParam(int id, int index, const QString &key, double value, qint64 frame);
    // Several of one effect's values in one undo step.
    Q_INVOKABLE bool setParams(int id, int index, const QVariantMap &values, qint64 frame, const QString &undoText = QString());
    // Properties panel: the properties of the clips in `ids` (Motion,
    // Opacity, Volume, Panner, and graphic layers' own), each over the clips
    // that have it, with its value or `mixed` where they differ, as
    // [{type, name, clips, params:[...]}].
    // The Object Mask tool: masks the object under (fx, fy) (fractions of
    // the sequence frame) in clip `id`'s Opacity, with an ellipse or a
    // rectangle fitted to it and turned to match, as one undo step. Returns
    // the mask set ({maskShape, maskX, ...}), empty when nothing stood out.
    Q_INVOKABLE QVariantMap objectMask(int id, qint64 frame, double fx, double fy);
    // Program Monitor mask editing. Where clip `id`'s picture sits at
    // `frame`, in sequence pixels: {cx, cy, w, h, rotation, ax, ay}.
    Q_INVOKABLE QVariantMap layerGeometry(int id, qint64 frame) const;
    // The Opacity mask's outline and handles in the layer's fractions:
    // {shape, outline: [{x, y}], points: [{x, y}], center: {x, y}}.
    // `w` and `h` are the layer's size (layerGeometry), so turns keep shape.
    Q_INVOKABLE QVariantMap maskOutline(int id, qint64 frame, double w = 1000, double h = 1000, int effect = -1, int mask = 1) const;
    // Picks a mask shape (1 ellipse, 2 rectangle, 3 polygon, 4 path, 0
    // none), polygons and paths starting from the box's corners.
    Q_INVOKABLE bool setMaskShape(int id, qint64 frame, int shape, int effect = -1, int mask = 1);
    // A drawn path: `points` in the layer's fractions; the mask's box is
    // fitted around them. One undo step.
    Q_INVOKABLE bool setMaskPoints(int id, qint64 frame, const QVariantList &points, int shape, int effect = -1, int mask = 1);
    // Moves one polygon or path point to (u, v), layer fractions.
    Q_INVOKABLE bool moveMaskPoint(int id, qint64 frame, int point, double u, double v, double w = 1000, double h = 1000, int effect = -1, int mask = 1);
    // A vertex added on the mask's path where it's nearest (u, v), layer
    // fractions; an ellipse or rectangle becomes a path of points first, as
    // in Premiere. Removing one keeps at least three.
    Q_INVOKABLE bool insertMaskPoint(int id, qint64 frame, double u, double v, double w = 1000, double h = 1000, int effect = -1, int mask = 1);
    Q_INVOKABLE bool removeMaskPoint(int id, qint64 frame, int point, int effect = -1, int mask = 1);
    // `effect` in the mask calls: the effect whose mask (an index; -1 for
    // Opacity's). Lumetri Color has one too. `mask`: which of its masks,
    // 1 to effects::kMaxMasks (Mask (1), (2)...).
    // A new mask of `shape` in the effect's first free mask (Premiere's mask
    // buttons add one); returns its number, or 0 when all are taken.
    Q_INVOKABLE int addMask(int id, qint64 frame, int shape, int effect = -1);
    // The masks with a shape, by number ([1, 3] when (2) was deleted).
    Q_INVOKABLE QVariantList masksOf(int id, int effect = -1) const;
    // The mask's name: its own, or "Mask (n)".
    Q_INVOKABLE QString maskName(int id, int effect, int mask) const;
    Q_INVOKABLE bool renameMask(int id, int effect, int mask, const QString &name);
    // Deletes the mask: every value and key of it. One undo step.
    Q_INVOKABLE bool deleteMask(int id, int effect, int mask);
    // A copy in the next free mask; returns its number.
    Q_INVOKABLE int duplicateMask(int id, int effect, int mask);
    // Copy / Paste on the mask's heading: the mask's values and keys, pasted
    // as a new mask on any masked effect.
    Q_INVOKABLE bool copyMask(int id, int effect, int mask);
    Q_INVOKABLE int pasteMask(int id, int effect);
    Q_INVOKABLE bool hasCopiedMask() const { return !m_maskClipParams.isEmpty(); }
    // The clip the tool works on at `frame`: a selected video clip there,
    // else the topmost one. 0 if none.
    Q_INVOKABLE int objectMaskTarget(qint64 frame) const;
    // The Color panel. An Adjustment is a Color Mode effect named Adjust 1,
    // Adjust 2... (Sequence Style 1... on the style clip); its masks are the
    // colorMask effects after it. Each call is one undo step and returns
    // the new effect's index, or -1.
    Q_INVOKABLE int addColorAdjustment(int id);
    Q_INVOKABLE bool removeColorAdjustment(int id, int index);
    // A mask on the Adjustment at `adjustment`: kind 1 Ellipse, 2
    // Rectangle (in `box` {x, y, w, h}, layer fractions, when given), 4 Pen
    // (an empty path for the Program Monitor to draw), 5 Object (the
    // object under fx, fy, fractions of the frame), 6 HSL and 7 Luminance
    // (keyed on the color under fx, fy, or a default range without one).
    Q_INVOKABLE int addColorMask(int id, int adjustment, int kind, qint64 frame, double fx = -1, double fy = -1,
                                 const QVariantMap &box = {});
    int styleClipId() const { return TimelineState::kStyleClip; }
    Q_INVOKABLE QVariantList sharedProperties(const QVariantList &ids, qint64 frame) const;
    // A short key for what the Properties panel shows of `ids` at `frame`:
    // sharedProperties(), and each clip without its effects' values (their
    // type, name, index and state only). The panel fetches the rest only
    // when the key changed, so a drag on a value it doesn't show (Lumetri)
    // costs it a few bytes instead of the whole clip, twice, as JSON.
    Q_INVOKABLE QString propertiesKey(const QVariantList &ids, qint64 frame) const;
    // Sets one of them on every clip in `ids`, as one undo step.
    Q_INVOKABLE bool setSharedProperty(const QVariantList &ids, const QString &type, const QString &key, double value, qint64 frame);
    Q_INVOKABLE bool resetSharedProperties(const QVariantList &ids, const QString &type);
    Q_INVOKABLE bool setSharedEffectEnabled(const QVariantList &ids, const QString &type, bool enabled);
    // Lumetri's Apply Match: the color wheels that bring clip `id` at
    // `frame` to the look of the reference frame saved at `referencePath`
    // (colormatch.h); with `faces`, skin tones lead.
    Q_INVOKABLE QVariantMap matchColor(int id, qint64 frame, const QString &referencePath, bool faces);
    // Mask Path tracking on clip `id`'s opacity mask from `frame`: one frame
    // or on to the clip's edge (`all`), forward (direction 1) or backward
    // (-1), by method 0 Location, 1 Location and Scale, 2 Location, Scale
    // and Rotation. Runs in the background and keys the mask's center (and
    // size and rotation) on every frame in one undo step.
    Q_INVOKABLE bool trackMask(int id, qint64 frame, int direction, bool all, int method, int effect = -1, int mask = 1);
    Q_INVOKABLE void cancelMaskTracking() { *m_maskCancel = true; }
    bool maskTracking() const { return m_maskTracking; }
    double maskTrackProgress() const { return m_maskProgress; }
    qint64 maskTrackFrame() const { return m_maskFrame; }
    Q_INVOKABLE bool setAnimated(int id, int index, const QString &key, bool animated, qint64 frame);
    Q_INVOKABLE bool toggleKey(int id, int index, const QString &key, qint64 frame);
    Q_INVOKABLE bool setString(int id, int index, const QString &key, const QString &value);
    // A color string: with keys (its stopwatch on), a key at `frame`, as
    // any keyframed value; without, the fixed color.
    Q_INVOKABLE bool setColor(int id, int index, const QString &key, const QString &value, qint64 frame);
    // The color's stopwatch: on keys it at `frame` with its current color;
    // off drops the keys and keeps the color shown at `frame`.
    Q_INVOKABLE bool setColorAnimated(int id, int index, const QString &key, bool on, qint64 frame);
    Q_INVOKABLE bool removeColorKey(int id, int index, const QString &key, qint64 frame);
    Q_INVOKABLE bool resetEffect(int id, int index);
    // Presets and templates. Keyframe times in the JSON are relative to the
    // clip's in point, so they land the same way on any clip.
    Q_INVOKABLE QJsonArray effectsJson(int id, const QVariantList &indexes) const;
    // anchor is a preset's type: "scale" stretches the keys over span (the
    // key time they covered) to fit each clip, "out" keeps them that far
    // from the clip's end, and anything else from its start.
    Q_INVOKABLE bool applyEffects(const QVariantList &ids, const QJsonArray &effects, const QString &label,
                                  const QString &anchor = {}, double span = 0);
    Q_INVOKABLE int addGraphic(const QJsonArray &layers, qint64 frame, qint64 frames, const QString &name);
    Q_INVOKABLE bool addLayer(int id, const QString &type);
    Q_INVOKABLE qint64 nextKey(int id, qint64 frame, bool forward) const;
    // `fromFrame`/`toFrame` are sequence frames (keys sit on source time).
    Q_INVOKABLE bool moveKey(int id, int index, const QString &key, double fromFrame, double toFrame, double value);
    // Shifts every listed keyframe ({clipId, index, key, frame}) by delta
    // timeline frames as one undo step, clamped so none leaves its clip.
    // Returns the delta actually applied.
    Q_INVOKABLE double moveKeys(const QVariantList &keys, double delta);
    Q_INVOKABLE bool setKeyInterpolation(int id, int index, const QString &key, double frame, int interpolation);
    // Effect Controls graphs (timelinekeys.cpp). A property sampled over
    // its clip: {frames, values, velocities (per second), min, max, vmin,
    // vmax, keys: [{frame, value, interpolation, spatial, handles, inSpeed,
    // inInfluence, outSpeed, outInfluence}]}; speeds per sequence frame.
    Q_INVOKABLE QVariantMap paramGraph(int id, int index, const QString &key, int samples) const;
    Q_INVOKABLE bool setKeyHandles(int id, int index, const QString &key, double frame, double inSpeed,
                                   double inInfluence, double outSpeed, double outInfluence);
    Q_INVOKABLE bool setKeySpatial(int id, int index, const QString &key, double frame, int spatial);
    // Ctrl-click on a keyframe: Linear becomes Auto Bezier, anything else Linear.
    Q_INVOKABLE bool toggleKeyLinear(int id, int index, const QVariantList &keys, double frame);
    // Remove Effects: every effect that isn't intrinsic, from each clip.
    Q_INVOKABLE bool removeAllEffects(const QVariantList &ids);
    // Graphics text styles: create one from a text layer (linking it), link
    // layers to one (0 unlinks), push a layer's look to its style and every
    // layer linked to it, or sync a layer back to its style.
    Q_PROPERTY(QVariantList textStyles READ textStyles NOTIFY textStylesChanged)
    QVariantList textStyles() const;
    Q_INVOKABLE int createTextStyle(int id, int index, const QString &name, qint64 frame = -1);
    Q_INVOKABLE bool setLayerTextStyle(int id, const QVariantList &indexes, int styleId);
    Q_INVOKABLE bool pushTextStyle(int id, int index, qint64 frame = -1);
    Q_INVOKABLE bool syncTextStyle(int id, int index);
    Q_INVOKABLE bool renameTextStyle(int styleId, const QString &name);
    Q_INVOKABLE bool deleteTextStyle(int styleId);
    // Whether a linked layer still looks like its style.
    Q_INVOKABLE bool textStyleMatches(int id, int index) const;
    // Responsive Design - Position: pin a graphic's layer to the video frame
    // (target -1), another layer (its index) or nothing (-2), by the given
    // edges ("l", "t", "r", "b").
    Q_INVOKABLE bool pinLayer(int id, int index, int target, const QString &edges, qint64 frame);
    // Layer groups: name the picked layers' group (empty ungroups), show or
    // hide every member at once, rename a group.
    Q_INVOKABLE bool groupLayers(int id, const QVariantList &indexes, const QString &name);
    Q_INVOKABLE bool setLayerGroupEnabled(int id, const QString &group, bool enabled);
    Q_INVOKABLE bool renameLayerGroup(int id, const QString &from, const QString &to);
    // How much key time the clip covers, for effect presets.
    Q_INVOKABLE double keySpan(int id) const;
    // Graphics and Titles (timelinegraphics.cpp), on a graphic's layers by
    // effect index. Arrange: "front", "forward", "backward", "back";
    // returns the layer's new index, or -1.
    Q_INVOKABLE int arrangeLayer(int id, int index, const QString &how);
    // Align "left", "hcenter", "right", "top", "vcenter", "bottom" (one
    // layer to the video frame, several to their combined box) and
    // "distributeH", "distributeV" (three or more, even gaps).
    Q_INVOKABLE bool alignLayers(int id, const QVariantList &indexes, const QString &how, qint64 frame);
    Q_INVOKABLE QStringList fontsInUse() const;
    // Replace Fonts in Projects: every text layer and caption style using
    // `from`, in every sequence, as one undo step. Returns how many.
    Q_INVOKABLE int replaceFont(const QString &from, const QString &to);
    // Obsolete Audio Effects in every sequence (clips and tracks): how many,
    // and swapping them for their replacements in one undo step.
    Q_INVOKABLE int obsoleteAudioEffects() const;
    Q_INVOKABLE int replaceObsoleteAudioEffects();
    // Caption tracks and styles (captions.cpp). `captions` lists the active
    // track's captions; styles are maps as captionStyleToJson writes them.
    Q_PROPERTY(QVariantList captionTracks READ captionTracks NOTIFY captionTracksChanged)
    Q_PROPERTY(int activeCaptionTrack READ activeCaptionTrack NOTIFY captionTracksChanged)
    Q_PROPERTY(QVariantList captionStyles READ captionStyles NOTIFY captionStylesChanged)
    QVariantList captionTracks() const;
    int activeCaptionTrack() const { return m_state.activeCaptionTrack; }
    QVariantList captionStyles() const;
    Q_INVOKABLE int addCaptionTrack(const QString &name, const QString &format = QString(), const QString &stream = QString());
    // {maxChars, maxLines, sidecar, streams} for a caption standard.
    Q_INVOKABLE QVariantMap captionFormatInfo(const QString &format) const;
    Q_INVOKABLE bool removeCaptionTrack(int index);
    Q_INVOKABLE bool renameCaptionTrack(int index, const QString &name);
    Q_INVOKABLE bool setActiveCaptionTrack(int index);
    Q_INVOKABLE bool activateCaptionTrack(int step); // next (1) or previous (-1), wrapping
    Q_INVOKABLE int newCaptionStyle(const QString &name, const QVariantMap &values);
    Q_INVOKABLE bool updateCaptionStyle(int id, const QVariantMap &values);
    Q_INVOKABLE bool deleteCaptionStyle(int id);
    Q_INVOKABLE bool setCaptionTrackStyle(int index, int styleId);
    Q_INVOKABLE bool setCaptionsStyle(const QVariantList &ids, int styleId); // 0: back to the track's
    Q_INVOKABLE QVariantMap captionStyleOf(int captionId) const;
    // Upgrade Caption to Graphic: each caption becomes a title clip styled
    // like it on the highest free video track. Returns the new clip ids.
    Q_INVOKABLE QVariantList upgradeCaptionsToGraphics(const QVariantList &ids);
    // Restore Captions from Graphic: title clips back to captions (the
    // caption they were upgraded from, else their text), on the caption track.
    Q_INVOKABLE QVariantList restoreCaptionsFromGraphics(const QVariantList &ids);
    // Copied keyframes land at `atFrame`, keeping their spacing, on the
    // effect of the same type (the copied index first): [{type, index, key,
    // offset, value, interpolation}]. One undo step.
    Q_INVOKABLE bool pasteKeys(int id, const QVariantList &keys, qint64 atFrame);
    // [{index, key, frame}]
    Q_INVOKABLE bool deleteKeys(int id, const QVariantList &keys);
    // Rubber band: Opacity for video, Volume level for audio. `value` is the
    // band's height, 0..1.
    Q_INVOKABLE bool setBand(int id, double value, qint64 frame, bool addKey);
    Q_INVOKABLE bool moveBandKey(int id, double fromFrame, double toFrame, double value);
    // What a clip's rubber band edits: effect type, param key and kind
    // ("opacity", "volume" or "speed"), with the value <-> 0..1 mapping.
    struct BandTarget {
        QString type, key, kind;
        double toBand(double value) const;
        double fromBand(double band) const;
    };
    BandTarget bandTarget(const Clip &clip) const;
    static double bandFromValue(bool video, double value);
    static double valueFromBand(bool video, double band);

    // Selection and targets
    Q_INVOKABLE void select(int id, bool additive);
    Q_INVOKABLE void selectIds(const QVariantList &ids);
    Q_INVOKABLE void selectForward(qint64 frame, int track);
    Q_INVOKABLE void selectBackward(qint64 frame, int track);
    Q_INVOKABLE void selectSingle(int id, bool additive); // Alt-click: ignores links and groups
    Q_INVOKABLE void selectAllMatching();
    Q_INVOKABLE bool groupSelection(bool grouped);
    Q_INVOKABLE bool selectionGrouped() const;
    Q_INVOKABLE bool closeGaps();
    Q_INVOKABLE qint64 nextGap(qint64 frame) const;
    Q_INVOKABLE qint64 previousGap(qint64 frame) const;
    // Go to Gap > Next/Previous in Track: the next start of an empty span on
    // one track (the targeted one), between clips or before its first.
    Q_INVOKABLE qint64 gapOnTrack(int track, qint64 frame, bool forward) const;
    // Select Clip at Playhead (D): the clips under the playhead on the
    // targeted tracks, with their links.
    Q_INVOKABLE bool selectAtPlayhead(qint64 frame);
    // Select Next/Previous Clip (Ctrl+Down/Up): moves the selection to the
    // clip after or before it on the same track, or selects at the playhead.
    Q_INVOKABLE bool selectAdjacent(qint64 frame, bool forward);
    // Edit points on the targeted tracks only (Up/Down); nextEdit and
    // previousEdit look at every track (Shift+Up/Down).
    Q_INVOKABLE qint64 nextTargetedEdit(qint64 frame, bool forward) const;
    Q_INVOKABLE void selectAll();
    // Marquee: clips overlapping frames [from, to) on display rows [rowFrom, rowTo].
    Q_INVOKABLE void selectRange(qint64 from, qint64 to, int rowFrom, int rowTo, bool additive);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE bool isSelected(int id) const { return m_selection.contains(id); }
    // Undo Selection / Redo Selection: steps back through clip selections,
    // apart from edit undo. Changes within a moment (a marquee) count as one.
    Q_INVOKABLE bool undoSelection();
    Q_INVOKABLE bool redoSelection();
    Q_INVOKABLE bool canUndoSelection() const { return !m_selectionUndo.isEmpty(); }
    Q_INVOKABLE bool canRedoSelection() const { return !m_selectionRedo.isEmpty(); }
    Q_INVOKABLE QVariantList dragGroup(int id) const;
    Q_INVOKABLE void setTarget(int track);

    // Queries
    Q_INVOKABLE QVariantMap clip(int id, qint64 frame = -1) const;
    Q_INVOKABLE int sampleRate() const { return m_state.sampleRate(); }
    // clip() as JSON texts: the clip's own values, then one per effect.
    // Panels that refresh on every edit compare the texts and parse only
    // the parts that changed (Ui.shareParts), far cheaper than turning the
    // whole map into script objects each time.
    Q_INVOKABLE QStringList clipJson(int id, qint64 frame = -1) const;
    // clipJson() cut finer, for panels that refresh on every step of a
    // drag. The parts are the clip's own values, then for each effect its
    // own values (with paramCount and stringCount) followed by one text per
    // param and per string. Only the parts that differ from the one at the
    // same place in `known` (the texts the caller holds) are sent:
    // {count, at: [part indices], texts: [their texts]}. A drag on one value
    // then hands the script one small text instead of the whole clip, which
    // filled the script heap and ran the garbage collector mid-drag
    // (Ui.shareClip).
    Q_INVOKABLE QVariantMap clipParts(int id, qint64 frame, const QStringList &known) const;
    Q_INVOKABLE qint64 snap(qint64 frame, qint64 threshold, const QVariantList &exclude, qint64 playhead) const;
    Q_INVOKABLE qint64 nextEdit(qint64 frame) const { return m_state.nextEdit(frame); }
    Q_INVOKABLE qint64 previousEdit(qint64 frame) const { return m_state.previousEdit(frame); }
    Q_INVOKABLE qint64 nextMarker(qint64 frame) const;
    Q_INVOKABLE qint64 previousMarker(qint64 frame) const;
    Q_INVOKABLE QString timecode(qint64 frame) const { return m_state.displayTime(frame); }
    // Show Audio Time Units (the timeline menu): the sequence's ruler and
    // timecode count audio samples or milliseconds past each second, as
    // Project Settings' Audio Display Format says.
    Q_PROPERTY(bool audioUnits READ audioUnits NOTIFY audioUnitsChanged)
    bool audioUnits() const { return m_state.settings.audioSamples; }
    Q_INVOKABLE bool setAudioUnits(bool on);
    Q_INVOKABLE QString audioTimecode(double frame) const;
    // Real SMPTE timecode whatever the Display Format, for file names and interchange.
    QString displayFormat() const { return TimelineState::displayOptions().video; }
    QString audioDisplayFormat() const { return TimelineState::displayOptions().audio; }
    void setDisplayOptions(const QString &video, int frameStart, const QString &audio);
    Q_INVOKABLE QString smpteTimecode(qint64 frame) const { return m_state.timecode(frame); }
    // Drop-frame display for 29.97/59.94 sequences (Sequence Settings).
    Q_PROPERTY(bool dropFrame READ dropFrame WRITE setDropFrame NOTIFY formatChanged)
    Q_PROPERTY(bool dropFrameRate READ dropFrameRate NOTIFY formatChanged)
    bool dropFrame() const { return m_state.dropFrame; }
    bool dropFrameRate() const { return m_state.fpsDen == 1001 && (qRound64(m_state.fps()) == 30 || qRound64(m_state.fps()) == 60); }
    void setDropFrame(bool on);
    Q_INVOKABLE qint64 parseTimecode(const QString &text, qint64 fallback) const;
    // Start Time: the timecode the open sequence starts at ("01:00:00:00").
    Q_INVOKABLE bool setStartTimecode(const QString &text);
    Q_INVOKABLE QString startTimecodeText() const { return m_state.timecode(m_state.startTimecode); }
    Q_INVOKABLE int trackAtRow(int row) const;
    Q_INVOKABLE int clipAt(int track, qint64 frame) const;
    // The highest enabled video clip at `frame`: what the Program shows on top.
    Q_INVOKABLE int topVideoClipAt(qint64 frame) const;
    Q_INVOKABLE bool clipIsVideo(int id) const { const Clip *c = m_state.find(id); return c && c->video; }
    // One field of a clip, for checks that would otherwise convert the whole
    // clip (every effect and param) to script just to read it.
    Q_INVOKABLE QString clipKind(int id) const { const Clip *c = m_state.find(id); return c ? c->kind : QString(); }
    Q_INVOKABLE QString clipPath(int id) const { const Clip *c = m_state.find(id); return c ? c->path : QString(); }
    Q_INVOKABLE QVariantList effectCatalog() const;
    // Audio Plug-in Manager: scans the plug-in folders (`extra` first) for
    // LADSPA plug-ins and adds new ones to the catalog; returns how many
    // were new. audioPlugins lists every one found: {type, name, maker, file, channels}.
    Q_INVOKABLE int scanAudioPlugins(const QStringList &extra);
    Q_INVOKABLE QVariantList audioPlugins() const;
    Q_INVOKABLE QStringList audioPluginFolders(const QStringList &extra) const;
    Q_PROPERTY(int pluginRevision READ pluginRevision NOTIFY pluginsChanged)
    int pluginRevision() const { return m_pluginRevision; }
    // Where a video clip sits in the frame at `frame` (sequence pixels):
    // center, size and rotation, for the monitor's transform handles.
    Q_INVOKABLE QVariantMap clipBounds(int id, qint64 frame, bool fitToFrame) const;
    // The topmost video clip whose picture covers (x, y), sequence pixels,
    // at `frame`; 0 when none. A click in the Program Monitor selects it.
    Q_INVOKABLE int pictureClipAt(qint64 frame, double x, double y, bool fitToFrame) const;
    // clipBounds(), or null when it equals `previous` (what the last call
    // gave): the monitor's overlay asks on every edit, and an edit that
    // didn't move the clip then hands the script engine nothing to collect.
    Q_INVOKABLE QVariant clipBoundsIfChanged(int id, qint64 frame, bool fitToFrame, const QVariantMap &previous) const;
    // Where each layer of a graphic sits in the sequence frame at `frame`:
    // [{index, type, text, cx, cy, w, h, rotation, fontSize, font, weight,
    //   italic, align, color}], with the clip's Motion applied.
    Q_INVOKABLE QVariantList graphicLayers(int id, qint64 frame) const;
    // The path Position takes over the clip (sequence pixels) and its keys,
    // for the monitor's motion path.
    Q_INVOKABLE QVariantMap motionPath(int id) const;

    void setEditPrefs(const EditPrefs &prefs) { m_prefs = prefs; }

signals:
    // Each fires only when its value moved (checkProperties(), after
    // changed()), so bindings on them skip the edits that leave them be.
    void audioUnitsChanged();
    void captionStylesChanged();
    void captionTracksChanged();
    void captionsChanged();
    void durationChanged();
    void inOutChanged();
    void markersChanged();
    void masterVolumeChanged();
    void showCaptionsChanged();
    void textStylesChanged();
    void workAreaChanged();
    void pluginsChanged();
    void nestSequencesChanged();
    void maskTrackingChanged();
    void readOnlyChanged();
    void maskTracked(int id, int frames);
    void loudnessMeasured(int id, double lufs);
    // The first clip in an empty sequence differs from its settings (and
    // Preferences asks to be told): QML offers to change the sequence.
    void clipMismatch(const QString &name, int width, int height, int fpsNum, int fpsDen);
    void changed();
    void stateChanged();
    void displayFormatChanged();
    void formatChanged();
    void tracksChanged();
    void selectionChanged();
    void targetsChanged();
    void historyChanged();
    void sequencesChanged();
    void viewEdited(); // something to save that isn't an edit (track heights)
    void message(const QString &text);

private:
    const Clip *holdTarget(qint64 frame) const;
    // The Object Mask's outline of what is under (fx, fy) in clip `id` at
    // `frame`, as mask values ({maskShape, maskX, ..., maskPoints}); empty
    // (with a message) when nothing stands out.
    QVariantMap objectOutline(int id, qint64 frame, double fx, double fy);
    template <typename Edit>
    bool edit(const QString &label, Edit &&apply, const QString &mergeKey = {});
    bool editLibrary(const QString &label, const QVector<SequenceEntry> &next, int active);
    void switchTo(int id);
    void loadActive(const TimelineState &state);
    void setSelection(QSet<int> ids);
    QList<int> idList(const QVariantList &ids) const;
    QList<int> expand(const QList<int> &ids) const;
    void fixTargets();
    double keyTime(const Clip &clip, qint64 frame) const;
    int entryIndex(int id) const;

    MediaPool *m_pool;
    QVector<SequenceEntry> m_sequences; // the active one's state lives in m_state
    QList<int> m_open;
    int m_active = 1;
    int m_nextSequence = 2;
    TimelineState m_state;
    // Roles that depend on other clips (neighbours, through edits, sync,
    // duplicate frames): worked out for every clip at once after a change,
    // in one pass, instead of each row scanning the whole sequence; only rows
    // whose values moved are announced.
    struct Derived {
        bool prev = false, next = false, through = false;
        qint64 syncOffset = 0;
        QVariantList duplicates;
        bool operator==(const Derived &o) const
        {
            return prev == o.prev && next == o.next && through == o.through && syncOffset == o.syncOffset && duplicates == o.duplicates;
        }
    };
    QHash<int, Derived> computeDerived() const;
    // parseTimecode's work; `relative` for the +/- forms, which don't count
    // from the sequence's Start Time.
    qint64 parseTimecodeIn(const QString &text, qint64 fallback, bool relative) const;
    static QList<int> movedRoles(const Clip &was, const Clip &now);
    const Derived &derived(int clipId) const;
    mutable QHash<int, Derived> m_derived;
    mutable bool m_derivedValid = false;
    bool m_applying = false;
    // The values behind the per-property signals, as last announced.
    struct Announced {
        qint64 duration = -1, inPoint = -2, outPoint = -2, workIn = -2, workOut = -2;
        double masterVolume = -1e9;
        bool showCaptions = false, audioUnits = false;
        int activeCaptionTrack = -2;
        QVariantList markers, captions, textStyles, captionTracks, captionStyles;
        bool valid = false;
    } m_announced;
    QVariantList m_announcedSequences;
    void checkProperties();
    QUndoStack m_undo;
    std::atomic<int> m_loudnessRequest{0}; // measureLoudnessLater's latest
    int m_pluginRevision = 0;
    int m_gesture = 0;        // the press in progress, 0 outside one
    int m_gestureDepth = 0;
    int m_gestureSerial = 0;
    QSet<int> m_selection;
    QVector<QSet<int>> m_selectionUndo, m_selectionRedo;
    QElapsedTimer m_selectionPushed;
    bool m_restoringSelection = false;
    bool restoreSelection(QVector<QSet<int>> &from, QVector<QSet<int>> &to);
    QVector<Clip> m_clipboard;
    QVector<Effect> m_effectClipboard;
    Clip m_effectSource;
    int m_videoTarget = 0;
    bool m_videoTargeted = true;
    QSet<int> m_extraTargets;
    bool m_audioTargeted = true;
    int m_audioTarget = 0;
    bool m_linkedSelection = true;
    bool m_thinLinear = true;
    int m_thinIntervalMs = 0;
    bool m_videoPatched = true;
    bool m_nestSequences = true;
    QVariantList placeSequenceClips(const TimelineState &source, qint64 frame, int track, bool insert, qint64 inUs, qint64 outUs,
                                    int streams);
    EditPrefs m_prefs;
    bool m_audioPatched = true;
    bool m_maskTracking = false;
    bool m_readOnly = false;
    qint64 m_readOnlyToldMs = 0;
    qint64 m_maskFrame = -1;
    double m_maskProgress = 0;
    std::shared_ptr<std::atomic<bool>> m_maskCancel = std::make_shared<std::atomic<bool>>(false);
    // Copy on a mask's heading: its values and strings by suffix ("Shape", "X"...).
    QMap<QString, Param> m_maskClipParams;
    QVariantMap m_maskClipStrings;
};
