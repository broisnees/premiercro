#pragma once

#include "silence.h"

#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

class Transcriber;
class Timeline;
class Project;

// Text-based editing on the sequence transcript, by word: every word gets
// an index so an edit can say "cut words 120 to 145", plus the finders
// that feed ripple deletes (filler words, repeated takes, silences) and the
// small transcript fixes (a word's spelling, a speaker's name).
namespace transcript {

// The sequence transcript flattened to words in time order:
// [{index, start, end (frames), text, speaker, clipId, path, segment, word, p, filler, line}].
QVariantList words(const QVariantList &sequenceLines);

// Word index ranges [{from, to, start, end, text}] where `phrase` is said
// (case and punctuation ignored).
QVariantList find(const QVariantList &words, const QString &phrase);

// The frames words `from`..`to` (inclusive) cover, as one range.
QVariantMap span(const QVariantList &words, int from, int to);

// Fillers: the hesitations Transcriber::isFiller knows plus multi-word
// ones ("you know", "I mean") and any extra phrases given. Each hit is
// {from, to, start, end, text}.
QVariantList fillers(const QVariantList &words, const QStringList &extra = {});
QStringList defaultFillerPhrases();

// Sentences: words split at sentence punctuation or pauses longer than
// `pauseFrames`. [{from, to, start, end, text}]
QVariantList sentences(const QVariantList &words, qint64 pauseFrames);

// Repeated takes: a sentence said again within the next `lookahead`
// sentences, similar by at least `threshold` (0..1 of shared words, in
// order). The earlier takes are returned, to drop; the last one stays.
// [{from, to, start, end, text, keptFrom, keptTo, similarity}]
QVariantList repeatedTakes(const QVariantList &words, double threshold = 0.6, int lookahead = 2, qint64 pauseFrames = 15);
// Word-order similarity of two sentences: their longest common
// subsequence of words over the longer one's length.
double similarity(const QString &a, const QString &b);

// Align a pasted script to the speech: the script's words lined up with
// the transcript's (an edit-distance alignment, so misheard, missing and
// extra words are bridged), then cut into captions at sentence ends, long
// pauses and `maxChars` a line (two lines a caption). Each caption keeps
// the script's own wording: [{start, end (frames), text}].
QVariantList alignScript(const QVariantList &words, const QString &script, int maxChars = 42, qint64 pauseFrames = 30);

// Whisper's word confidence: words under `threshold` are worth a look.
QVariantList lowConfidence(const QVariantList &words, double threshold = 0.5);

// Maps segment times decoded from a gated (silences cut out) file back to
// the original: `regions` are the kept sample ranges, in order.
QVariantList ungate(const QVariantList &segments, const QVector<silence::Range> &regions, int rate);

// Speaker names kept in Project Settings ("speakerNames": {"1": "Ana"}).
QString speakerName(const QVariantMap &names, const QVariant &speaker);

// Changes one word in a media file's transcript (by segment and word
// index), keeping its timing; the segment text follows. False when the
// indexes don't exist.
bool fixWordInSegments(QVariantList &segments, int segment, int word, const QString &text);

// Whole-word replacement in caption text, first match only.
QString replaceWord(const QString &text, const QString &from, const QString &to);

} // namespace transcript

// The QML and agent face of the above: lives beside the Transcriber.
class TranscriptTools : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList previewRanges READ previewRanges NOTIFY previewChanged)
    Q_PROPERTY(QString previewKind READ previewKind NOTIFY previewChanged)

public:
    TranscriptTools(Transcriber *transcriber, Timeline *timeline, Project *project = nullptr, QObject *parent = nullptr);

    Q_INVOKABLE QVariantList words() const;
    Q_INVOKABLE QVariantList find(const QString &phrase) const;
    // Transcript search across source media: every line of these files'
    // transcripts holding `phrase` (any case), [{path, start, end (seconds),
    // text, speaker}], file by file, at most `limit` of them.
    Q_INVOKABLE QVariantList searchMedia(const QString &phrase, const QStringList &paths, int limit = 500) const;
    Q_INVOKABLE QVariantList fillerHits(const QStringList &extra = {}) const;
    Q_INVOKABLE QVariantList repeatedTakes(double threshold = 0.6) const;
    Q_INVOKABLE QVariantList lowConfidence(double threshold = 0.5) const;
    // Silences from the mix's levels: threshold dB, minimum length and
    // padding in seconds. [{start, end}] in frames.
    Q_INVOKABLE QVariantList silences(double thresholdDb = -45, double minSeconds = 0.5, double padSeconds = 0.1) const;

    // Ripple-deletes words from..to (inclusive), one undo step.
    Q_INVOKABLE bool cutWords(int from, int to);
    // Captions from a pasted script, timed by the sequence transcript (see
    // transcript::alignScript); one undo step. Returns how many were made.
    Q_INVOKABLE int alignScript(const QString &script, int maxChars = 42, bool replaceExisting = true);
    Q_INVOKABLE int deleteRanges(const QVariantList &ranges, const QString &label);
    Q_INVOKABLE bool fixWord(int index, const QString &text);
    Q_INVOKABLE bool renameSpeaker(const QVariant &speaker, const QString &name);
    Q_INVOKABLE QString speakerName(const QVariant &speaker) const;
    Q_INVOKABLE QVariantMap speakerNames() const;
    // Transcribe only what I pick: "inout", "selection" or a bin id.
    Q_INVOKABLE int transcribeScope(const QString &scope, int bin = 0);

    // Red ranges the timeline and Text panel draw before a cut.
    QVariantList previewRanges() const { return m_preview; }
    QString previewKind() const { return m_previewKind; }
    Q_INVOKABLE void setPreview(const QVariantList &ranges, const QString &kind);
    Q_INVOKABLE void clearPreview() { setPreview({}, {}); }
    Q_INVOKABLE int applyPreview();

signals:
    void previewChanged();
    void speakersChanged();

private:
    Transcriber *m_transcriber;
    Timeline *m_timeline;
    Project *m_project;
    QVariantList m_preview;
    QString m_previewKind;
};
