#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariantList>
#include <memory>

#include "silence.h"

class Timeline;

// Preferences > Media Analysis & Transcription: speech to text on this
// computer with whisper (whisper.cpp's whisper-cli, or OpenAI Whisper /
// faster-whisper), one file at a time in the background. Each file's
// transcript is kept as JSON in the media cache, next to the media or only
// in memory, as the Analysis cache preference says; the Text panel shows
// the active sequence's transcript and makes captions from it.
class Transcriber : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(int queued READ queued NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(QString engine READ engine NOTIFY changed)
    Q_PROPERTY(QString model READ model NOTIFY changed)
    Q_PROPERTY(QString lastError READ lastError NOTIFY changed)

public:
    struct Options {
        QString command;      // the engine, or empty to look on PATH
        QString model;        // a ggml model file, or a model name for Whisper
        QString language = "en";
        bool autoLanguage = false;
        bool speakers = false;
        QString cache = "mediaCache"; // mediaCache, nextToMedia, none
        QString cacheFolder;
        // Ask the engine to keep "um" and "uh", which whisper otherwise
        // tidies away, so Filler words has them to find.
        bool keepFillers = true;
        // The project's custom vocabulary, sent as the prompt.
        QString vocabulary;
        // Skip silence before decoding: whisper-cli's --vad, else an
        // energy gate here.
        bool skipSilence = true;
    };
    explicit Transcriber(Timeline *timeline, QObject *parent = nullptr);
    ~Transcriber() override;

    void setOptions(const Options &options);
    bool busy() const { return !m_current.isEmpty(); }
    double progress() const { return m_progress; }
    QString current() const { return m_current; }
    int queued() const { return int(m_queue.size()); }
    int revision() const { return m_revision; }
    // The engine program found, or empty.
    QString engine() const;
    // The model it will use (a file for whisper.cpp), or empty when one is
    // needed and none was found.
    QString model() const;
    QString lastError() const { return m_lastError; }

    Q_INVOKABLE void transcribe(const QStringList &paths);
    // Every file under the active sequence's audio that has no transcript.
    Q_INVOKABLE int transcribeSequence();
    Q_INVOKABLE void cancelAll();
    Q_INVOKABLE bool hasTranscript(const QString &path) const;
    // [{start, end (seconds), text, speaker}] in the file's own time.
    Q_INVOKABLE QVariantList transcriptOf(const QString &path) const;
    Q_INVOKABLE bool clearTranscript(const QString &path);
    // A corrected transcript for a file (a word fixed, say), kept as the
    // engine's own would be.
    Q_INVOKABLE bool replaceTranscript(const QString &path, const QVariantList &segments);
    Options options() const { return m_options; }
    // The active sequence's transcript: each audio clip's segments placed
    // where the clip sits, in order: [{start, end (frames), text, speaker,
    // clipId, path}].
    Q_INVOKABLE QVariantList sequenceTranscript() const;
    // Text-based editing. Filler words ("um", "uh"...) in the sequence
    // transcript: [{start, end (frames), text, clipId}].
    Q_INVOKABLE QVariantList fillerWords() const;
    // Pauses: the silences between words of at least `minSeconds`,
    // [{start, end (frames)}].
    Q_INVOKABLE QVariantList pauses(double minSeconds) const;
    // Ripple-deletes the filler words or the pauses (less `handleFrames`
    // at each end, so the words beside them aren't clipped) from every
    // track, as one edit. Returns how many were deleted.
    Q_INVOKABLE int deleteFillerWords();
    Q_INVOKABLE int deletePauses(double minSeconds, int handleFrames = 2);
    // Ripple-deletes [{start, end}] ranges (frames) from every track with
    // Sync Lock on, as one edit named `label`.
    int deleteRanges(const QVariantList &ranges, const QString &label);
    static bool isFiller(const QString &word);
    // A segment's words with times, its own when the engine gave them,
    // else spread over the segment by length: [{start, end (seconds), text}].
    static QVariantList wordsOf(const QVariantMap &segment);

    // Captions from the sequence transcript, one edit; long segments are
    // split to at most `maxChars` per caption. Returns how many.
    Q_INVOKABLE int createCaptions(int maxChars = 42, bool replaceExisting = false);
    // {maxChars, lines (1 or 2), minSeconds, gapFrames, singleWord, replace}
    Q_INVOKABLE int createCaptionsWith(const QVariantMap &options);
    // The paths under the sequence's audio clips with nothing transcribed.
    QStringList sequencePathsWithout() const;

    // For tests and the CLI: parses an engine's JSON output.
    static QVariantList parseWhisperCpp(const QByteArray &json);
    static QVariantList parseWhisper(const QByteArray &json);

signals:
    void changed();
    void message(const QString &text);
    void transcribed(const QString &path);

private:
    void next();
    void startEngine();
    void finish(bool ok, const QString &error);
    bool loadStore(const QString &path) const;
    QString storePath(const QString &path) const;
    bool isCpp() const;
    void bump();
    void writeStore(const QString &path, const QVariantList &segments) const;
    QString promptText() const;
    QString vadModel() const;
    void gateSilence(const QString &wav);

    Timeline *m_timeline;
    Options m_options;
    QStringList m_queue;
    QString m_current;
    double m_progress = 0;
    int m_revision = 0;
    QString m_lastError;
    qint64 m_durationUs = 0;
    QProcess m_process;
    int m_step = 0; // 1 extracting audio, 2 transcribing
    std::unique_ptr<QTemporaryDir> m_work;
    QHash<QString, QVariantList> m_memory;   // transcripts, by media path
    QSet<QString> m_failed;
    QVector<silence::Range> m_gate; // the kept stretches of a gated file
    mutable QString m_vadChecked, m_vadFound;
};
