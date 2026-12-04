#pragma once

#include <QFileSystemWatcher>
#include <QSet>
#include <QTimer>

#include "timelinestate.h"

#include <QObject>
#include <QVariant>
#include <atomic>
#include <functional>
#include <memory>

class MediaPool;
class QProcess;
class Timeline;

// The Clip and Sequence menu commands that need more than one edit or a
// trip through ffmpeg: Replace With Clip, Synchronize, Multi-Camera Enable
// and Flatten, Render and Replace / Restore Unrendered, Extract Audio,
// Scene Edit Detection, Normalize Master Track, Simplify Sequence and Auto
// Reframe Sequence. Each timeline change is one undo step.
class ClipOps : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString task READ task NOTIFY busyChanged)
    // The running background task's progress 0..1, -1 when none reports any.
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)

public:
    ClipOps(Timeline *timeline, MediaPool *pool, QObject *parent = nullptr);
    ~ClipOps() override;

    bool busy() const { return m_process != nullptr || m_measuring; }
    QString task() const { return m_task; }
    double progress() const { return m_progress; }
    // Stops the running background task (Process Audio); nothing changes.
    Q_INVOKABLE void cancelTask();

    // Replace With Clip: the clips play `path` instead, lined up so the
    // sequence frame `frame` shows source time `sourceUs` (frame -1: each
    // clip's first frame does). Length, effects and links stay. False, with
    // a message, when the media is too short to cover a clip.
    Q_INVOKABLE bool replaceWithClip(const QVariantList &ids, const QString &path, qint64 sourceUs, qint64 frame = -1);

    // Synchronize: the selected clips move so their sync points line up
    // with the reference clip's (the one on the targeted video track, else
    // the topmost): "start", "end", "timecode" (sources' own start
    // timecodes, in `timecodes` as path -> seconds), or "audio" (sound).
    Q_INVOKABLE bool synchronize(const QVariantList &ids, const QString &mode, const QVariantMap &timecodes = {});
    // The offset in 1/100 s by which `b`'s sound lags `a`'s, each read from
    // its own start (microseconds); 0 when either has no sound.
    static int audioLag(const QString &a, qint64 aStartUs, const QString &b, qint64 bStartUs);
    // Drift between two recordings of the same sound (a camera's and a
    // recorder's, whose clocks differ a little): how many seconds of `b`
    // pass for each second of `a`, from the lag measured near the start and
    // again `spanUs` later. 1 when they keep time, 0 when it can't tell
    // (no sound, or under 30 s to measure over).
    static double audioDrift(const QString &a, qint64 aStartUs, const QString &b, qint64 bStartUs, qint64 spanUs);
    // Synchronize > Audio with drift correction: each selected sound clip
    // recorded apart from the reference is sped up or slowed (a few parts
    // in ten thousand, pitch unchanged to the ear) to keep in step with it,
    // then lined up by sound. Measuring runs on a worker (busy meanwhile);
    // returns how many clips are being measured, the edit lands after.
    Q_INVOKABLE int correctDrift(const QVariantList &ids);

    // Clip > Merge Clips: a video file and the sound recorded apart from it
    // in a new sequence (the merged clip), lined up by In points ("in"),
    // Out points ("out") or sound ("audio"); the camera's own sound stays
    // on A1 unless `removeCameraAudio`. Returns the sequence's id.
    Q_INVOKABLE int mergeClips(const QStringList &paths, const QString &name, const QString &mode, bool removeCameraAudio);

    // (Clip > Multi-Camera > Enable and Flatten are Timeline's.)
    Q_INVOKABLE bool isMulticam(int id) const; // a nested multi-camera source sequence
    Q_INVOKABLE int cameraCount(int id) const;
    // Clip > Multi-Camera > Camera N: the whole clip shows that camera.
    Q_INVOKABLE bool setMulticamAngle(const QVariantList &ids, int angle);

    // Render and Replace: each media clip's stretch (with a second of
    // handles) is transcoded into `folder` and the clip plays the new file;
    // Restore Unrendered puts the original back, trims and all.
    // With `includeEffects`, a video clip's effects (its own and its master
    // clip's) are rendered into the file and come off the clip; Motion,
    // Opacity and Time Remapping stay live. Restore Unrendered puts them back.
    Q_INVOKABLE bool renderAndReplace(const QVariantList &ids, const QString &folder, bool includeEffects = false);
    Q_INVOKABLE int restoreUnrendered(const QVariantList &ids);
    Q_INVOKABLE bool isRendered(int id) const;
    // Edit in Audio Editor: renders the audio clip's stretch of its file
    // (with a second of handles) to a WAV in `folder`, swaps the clip onto
    // it and opens it in `command` (or the first editor found, else the
    // desktop's choice for WAV). Saving in the editor updates the clip.
    Q_INVOKABLE bool editInAudioEditor(int id, const QString &folder, const QString &command);
    // Live link to a compositor (Dynamic Link style): the clip's media,
    // handles included, goes out as source.mov in a link folder under
    // `folder` with a link.json naming render.mov beside it, and `command`
    // runs ({source}, {output}, {dir}, {link}, {fps}, {frames}, {width},
    // {height} filled in; empty opens the folder). Whenever the compositor
    // writes render.mov and it settles, the clip plays it, in sync, no
    // undo step after the first. Restore Unrendered goes back. Sending a
    // linked clip again just reopens its comp.
    Q_INVOKABLE bool sendToCompositor(int id, const QString &folder, const QString &command);
    // Arms the links of every linked clip in the project (after opening
    // one); returns how many links are watched.
    Q_INVOKABLE int watchCompositorLinks();
    // The editor that would open, for the menu: a program name, or "".
    Q_INVOKABLE static QString audioEditor(const QString &command);

    // Audio Options > Extract Audio: each file's sound as a WAV beside it
    // (or in `fallbackFolder` when that folder can't be written), imported
    // into `bin`.
    Q_INVOKABLE bool extractAudio(const QStringList &paths, const QString &fallbackFolder, int bin);

    // Scene Edit Detection on the selected video clips: cuts at every
    // scene change, and/or subclips of each scene in `bin`, and/or
    // sequence markers at the changes. `threshold` 0..1 (0.3 is ffmpeg's
    // usual).
    Q_INVOKABLE bool detectScenes(const QVariantList &ids, bool cut, bool subclips, bool markers, double threshold, int bin);
    // Scene changes ffmpeg finds in a file between two times, in seconds
    // from the file's start; runs synchronously (for tests and the CLI).
    static QVector<double> sceneChanges(const QString &path, double fromSeconds, double toSeconds, double threshold);

    // Sequence > Normalize Master Track: measures the mix's loudest sample
    // (master at 0 dB) and sets the master so it peaks at `targetDb`.
    Q_INVOKABLE bool normalizeMaster(double targetDb);
    // The open sequence's mix peak in dB with its master at 0 dB.
    double mixPeakDb() const;
    static double peakOf(SequenceSet scene);
    // Sequence > Analyze Loudness: the whole mix (master included) through
    // a BS.1770 meter, rendered in 10 s segments across every core (each
    // with 2 s of pre-roll so effects settle). Runs in the background; the
    // result lands in lastLoudness and a message.
    Q_INVOKABLE bool analyzeSequenceLoudness();
    Q_INVOKABLE QVariantMap lastLoudness() const { return m_lastLoudness; }
    // {lufs, range, truePeakDb, maxMomentary, maxShortTerm, seconds, and
    // dialogueLufs over dialogueSeconds: the mix only where clips marked
    // Dialogue play, as dialogue-gated loudness specs (ATSC A/85) ask}.
    static QVariantMap loudnessOf(SequenceSet scene, int threads = 0);

    // Sequence > Simplify Sequence: a copy named "<name>_Simplified" without
    // disabled clips, with gaps closed, without empty tracks and without
    // clips on hidden or muted tracks, as chosen. Returns its id.
    Q_INVOKABLE int simplifySequence(bool removeDisabled, bool closeGaps, bool removeEmptyTracks, bool removeMuted);
    static void simplify(TimelineState &state, bool removeDisabled, bool closeGaps, bool removeEmptyTracks, bool removeMuted);

    // Sequence > Auto Reframe Sequence: a copy at width x height whose video
    // clips are scaled to fill it, centered, as a start for a vertical or
    // square cut. Returns its id.
    // Motion Tracking preset: 0 slower, 1 default, 2 faster.
    Q_INVOKABLE int autoReframe(int width, int height, const QString &name, int motionPreset = 1);

    // Audacity's Effect menu on clip audio, rendered into a new WAV in
    // `folder` that the clip then plays (Restore Unrendered goes back).
    // `op`: normalize {peak, removeDc, independent}, loudness {target, rms},
    // amplify {gain}, reverse, fadeIn / fadeOut / studioFadeOut {seconds,
    // curve 0 linear 1 log 2 exp 3 S 4 equal power}, adjustableFade {start,
    // end, curve}, silence, repair, clipFix {threshold, reduce}, dropouts,
    // removeDc, truncateSilence {threshold, minDuration, mode, truncateTo,
    // compress}, applyEffects (bakes the clip's audio effects in),
    // changeSpeed {percent}, changeTempo {percent, endPercent (Sliding
    // Stretch)}, changePitch {semitones, formant}, paulstretch {factor,
    // resolution}. Range
    // operations (adjustableFade, silence, repair) take the In/Out points
    // inside the clip, else the whole clip. One undo step; how many clips.
    Q_INVOKABLE int processAudio(const QVariantList &ids, const QString &op, const QVariantMap &options, const QString &folder);
    // The same on a worker, with progress and Cancel; audioProcessed(name,
    // clips changed, -1 if cancelled) when done. False while busy.
    // Batch Process (Audacity's Macros on files): each audio file in
    // `paths` through `steps` ([{op, options}], Process Audio's ops, whole
    // file), written as "<name> <macro>.wav" in `folder` and added beside
    // the original; on a worker, audioProcessed(name, files made) after.
    Q_INVOKABLE bool processFilesLater(const QStringList &paths, const QVariantList &steps, const QString &folder, const QString &name);
    // Freeze Track: the audio track's clips and inserts rendered (on a
    // worker, with progress) to a file that plays instead, so heavy
    // effects cost nothing; the track can't be edited until unfrozen.
    // One undo step each.
    Q_INVOKABLE bool freezeTrackLater(int track, const QString &folder);
    Q_INVOKABLE bool unfreezeTrack(int track);
    // Process Audio's Preview: a few seconds of clip `id` from `frame`
    // through the op, rendered on a worker to a scratch file;
    // audioPreviewReady(path, empty if it changed nothing) after. The clip
    // is untouched.
    Q_INVOKABLE bool previewAudioLater(int id, const QString &op, const QVariantMap &options, qint64 frame, double seconds = 6);
    Q_INVOKABLE bool processAudioLater(const QVariantList &ids, const QString &op, const QVariantMap &options, const QString &folder, const QString &name);
    // Analyze > Find Clipping / Label Sounds / Silence Finder / Beat Finder
    // on clip audio, as sequence markers: `op` clipping {startRun, stopRun},
    // sounds {threshold, minSilence, minSound}, silences {threshold,
    // minDuration}, beats {threshold}, clicks (the Automatic Click Remover's
    // detector). How many markers were added.
    Q_INVOKABLE int markAudio(const QVariantList &ids, const QString &op, const QVariantMap &options);
    // The same on a worker, for long clips: audioMarked(name, added) when
    // done (busy meanwhile); false when another measurement is running.
    Q_INVOKABLE bool markAudioLater(const QVariantList &ids, const QString &op, const QVariantMap &options, const QString &name);
    // markAudio's analysis alone, on a copy of the sequence (any thread).
    static QVector<struct Marker> findAudioMarkers(const TimelineState &state, const QVariantList &ids, const QString &op,
                                                   const QVariantMap &options);
    // Removes the silences of the clips' sound from the sequence: spans at
    // least `minDuration` seconds under `threshold` dB in every selected
    // clip that covers them, less `padding` seconds kept at each side,
    // extracted (ripple, closing up, on Sync Lock tracks) or lifted
    // (leaving gaps), across all tracks so linked picture goes with them.
    // One undo step; how many spans were removed.
    Q_INVOKABLE int removeSilences(const QVariantList &ids, const QVariantMap &options);
    // Auto EQ for speech: each clip's long-term spectrum is measured and a
    // Parametric Equalizer added with cuts where mud (120-350 Hz) and
    // boxiness (350-900 Hz) build up (audioprocess::speechEqMoves); clips
    // that need none get none. One undo step; how many clips got one.
    Q_INVOKABLE int autoEqSpeech(const QVariantList &ids);
    // Audacity's Align Tracks, with each track's chosen clips moving as one
    // block: "startToZero", "startToCursor", "endToCursor", "together"
    // (every block starts where the earliest does) or "endToEnd" (blocks
    // follow one another in track order). Returns how many tracks moved.
    // Audacity's Trim Audio: the chosen audio clips keep only what lies
    // between In and Out (linked video trims along); clips wholly outside go.
    // Returns how many clips changed.
    Q_INVOKABLE int trimToRange(const QVariantList &ids);
    // Audacity's Duplicate: the chosen audio (just In..Out when both are set)
    // copied onto a new track per source track, at the same time, with the
    // source track's mix settings. Returns the new tracks' indexes.
    Q_INVOKABLE QVariantList duplicateToNewTrack(const QVariantList &ids);
    // Audacity's Crossfade Tracks: of two chosen audio clips on different
    // tracks that overlap, the one that starts first fades out across the
    // overlap and the other fades in, along `type`'s audio transition curve.
    Q_INVOKABLE bool crossfadeTracks(const QVariantList &ids, const QString &type);
    // Audacity's Mix and Render to New Track: the tracks of the chosen audio
    // clips mixed as they play (clip and track effects, volume, pan; the
    // master left out) to a WAV in `folder`, placed on a new track where the
    // mix starts. Returns the new clip's id, or -1.
    Q_INVOKABLE int mixAndRender(const QVariantList &ids, const QString &folder);
    Q_INVOKABLE int alignClips(const QVariantList &ids, const QString &mode, qint64 cursor);
    // Clip statistics: {peakDb, rmsDb, dcLeft, dcRight, lufs, truePeakDb,
    // lra, clipped, seconds} of the clip's sound as its media has it.
    Q_INVOKABLE QVariantMap audioStats(int id);
    // The clip's integrated loudness and true peak ({lufs, truePeakDb}) for
    // the timeline's tooltip: from a cache, or {} while it's measured on a
    // worker thread (loudnessMeasured() says when to ask again).
    Q_INVOKABLE QVariantMap clipLoudness(int id);
    // How many samples of the clips reach each level: 201 counts, entry i
    // for |sample| in [i/200, (i+1)/200) of full scale, the last at or over
    // it. Clip Fix's dialog sums them to show what a threshold catches.
    Q_INVOKABLE QVariantList levelHistogram(const QVariantList &ids);
    // Foreground (In/Out, or the clip) vs background (its quietest second):
    // {foregroundDb, backgroundDb, differenceDb, passes (WCAG 20 dB), backgroundStart}.
    Q_INVOKABLE QVariantMap audioContrast(int id);
    // Plot Spectrum: the clip's (In/Out over it, or all of it) spectrum in
    // dB per bin ("db", "binHz") with its peak ("peakHz", "peakDb", "note",
    // "cents"); size a power of two, window as audioprocess::SpectrumWindow.
    Q_INVOKABLE QVariantMap audioSpectrum(int id, int size, int window);
    // The same written as text: "Frequency (Hz)<tab>Level (dB)" per bin.
    Q_INVOKABLE bool exportSpectrum(const QString &path, int id, int size, int window);
    // Writes `text` to `path` (UTF-8): analysis reports saved as CSV.
    Q_INVOKABLE static bool writeText(const QString &path, const QString &text);
    // Generate: `kind` tone, chirp, noise, dtmf, rhythm, pluck, risset,
    // silence, as a WAV in `folder` imported into `bin`. Returns its path.
    Q_INVOKABLE QString generateAudio(const QString &kind, const QVariantMap &options, const QString &folder, int bin);
    static std::vector<float> generate(const QString &kind, const QVariantMap &options, int rate);

    Q_INVOKABLE void cancel();

    // Project panel: how often each item is used over every sequence, as
    // {key: {video, audio}} (the Video/Audio Usage columns, the usage badge).
    Q_INVOKABLE QVariantMap usageCounts() const;
    // Where one item is used: [{sequenceId, sequence, frame, track, video,
    // clipId}], by sequence then time.
    Q_INVOKABLE QVariantList usesOf(const QString &key) const;
    // Delete with Options: takes every clip of these items (media paths,
    // sequence://id) out of every sequence in one undo step; the count removed.
    Q_INVOKABLE int removeUses(const QStringList &keys);
    // Project panel > Automate to Sequence: `items` ([{path, inUs, outUs}],
    // in order) go into the open sequence in one undo step. Options:
    // placement "sequential" (from `at`) or "markers" (unnamed sequence
    // markers), insert, overlap (frames), stillFrames (0 keeps the still's
    // In/Out or the default length), videoTransitions, audioTransitions,
    // ignoreVideo, ignoreAudio. Returns the new clips' ids.
    Q_INVOKABLE QVariantList automateToSequence(const QVariantList &items, const QVariantMap &options);

    // Insert or Overwrite with split marks (Markers > Mark Split): the
    // picture from videoIn to videoOut and the sound from audioIn to
    // audioOut, laid in at `at` as one edit, so one leads the other (a J
    // or L cut). Returns the new clips' ids.
    Q_INVOKABLE QVariantList splitEdit(const QString &path, qint64 at, bool insert, qint64 videoInUs, qint64 videoOutUs,
                                       qint64 audioInUs, qint64 audioOutUs);
    // Copy Paste including Sequence Markers: the markers from `markers`
    // ([{offset, duration, name, comment, color, type, url, target}]) put
    // back at `at` + offset, in one undo step. Returns how many.
    Q_INVOKABLE int pasteMarkers(const QVariantList &markers, qint64 at);
    // History panel > Delete: drops history state `index` (1 is the first
    // edit) and every one after it, going back to the state before.
    Q_INVOKABLE bool deleteHistory(int index);

signals:
    void busyChanged();
    void message(const QString &text);
    void finished(const QString &task);
    void loudnessMeasured();
    void sequenceLoudnessReady(const QVariantMap &result);
    void audioMarked(const QString &name, int added);
    void audioProcessed(const QString &name, int changed);
    void audioPreviewReady(const QString &path);
    void progressChanged();

private:
    struct Job {
        QString program;
        QStringList arguments;
        QString output;
        std::function<void(bool ok, const QString &output, const QByteArray &log)> done;
    };
    bool bakeEffects(const struct Clip &clip, const QString &folder);
    int addAudioMarkers(const QVector<struct Marker> &found);
    int applyProcessed(const QString &op, struct ProcessedBatch batch);
    void enqueue(const QString &task, const Job &job);
    void runNext();
    void finishJob(bool ok);

    Timeline *m_timeline;
    MediaPool *m_pool;
    QProcess *m_process = nullptr;
    struct CompositorLink {
        QString dir, original;
        qint64 offsetUs = 0;
        QPair<qint64, qint64> seen{-1, -1}, applied{-1, -1}; // render's size and mtime
    };
    void armCompositorLink(const CompositorLink &link);
    void launchCompositor(const QString &dir, const QString &command);
    void checkCompositorLinks();
    QHash<QString, CompositorLink> m_links; // by render file
    QFileSystemWatcher *m_linkWatcher = nullptr;
    QTimer *m_linkTimer = nullptr;
    QFileSystemWatcher *m_watcher = nullptr; // files out for editing
    QTimer *m_editedTimer = nullptr;
    QSet<QString> m_edited;
    QList<Job> m_queue;
    Job m_current;
    QString m_task;
    bool m_measuring = false;
    double m_progress = -1;
    bool m_previewing = false;
    std::shared_ptr<std::atomic_bool> m_cancel;
    QVariantMap m_lastLoudness;
    QHash<QString, QVariantMap> m_loudness; // by clipLoudness's key; {} while measuring
};
