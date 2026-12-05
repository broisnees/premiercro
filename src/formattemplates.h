#pragma once

#include "timelinestate.h"

#include <QObject>
#include <QPointer>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

class Timeline;
class TranscriptTools;

// Format templates (A1 113): a ready start for one kind of video. Each sets
// the sequence's frame and rate, lays out the clips already in it, gives the
// caption track its look and line rules (building the captions now when the
// sequence has a transcript), and names the export preset and safe zone the
// Export dialog and Program Monitor then use.
//
//   youtubeTutorial  1920x1080: the lowest video track fills the frame (the
//                    screen recording); clips on the tracks above it become
//                    a picture-in-picture in the bottom right corner with a
//                    drop shadow (the webcam). Plain two-line subtitles.
//   short            1080x1920: every clip gets Auto Reframe, which fills
//                    the portrait frame and follows the faces. Pop captions,
//                    three words a line, mid-frame; the Shorts safe zone.
//   podcastClip      1080x1080: Auto Reframe on each clip, karaoke captions,
//                    the loudness normalized to -16 LUFS on export.
namespace formats {

struct Template {
    QString id;
    QString name;
    QString description;
    int width = 1920, height = 1080, fpsNum = 30, fpsDen = 1;
    QString layout;        // "pip", "reframe"
    QString captionPreset; // captionanim preset, or "" for plain subtitles
    int wordsPerLine = 0, charsPerLine = 42, lines = 2;
    QString captionPosition = "Bottom";
    double captionMargin = 7;
    QString safeZone;      // SafeZoneOverlay platform, or ""
    QString exportName;
    QString exportPreset = "h264";
    QVariantMap exportSettings;
    QVariantMap toMap() const;
};

QVector<Template> all();
const Template *find(const QString &id);

// The template applied to `state` in place. `nativeSize` gives a media
// clip's picture size (empty when unknown); `words` are transcript words
// ({start, end, text} in frames) to build captions from, may be empty.
// Returns what it did: {clips, pictureInPicture, captions}.
QVariantMap apply(TimelineState &state, const Template &t, const std::function<QSizeF(const Clip &)> &nativeSize,
                  const QVariantList &words);

// The export a sequence made from a template defaults to: fills `preset`
// (when empty) and returns the template's settings; empty without one.
QVariantMap exportDefaults(const TimelineState &state, QString *preset);

// The QML side: formatTemplates.list, apply(id, asNewSequence).
class FormatTemplates : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList list READ list CONSTANT)

public:
    FormatTemplates(Timeline *timeline, TranscriptTools *transcript, QObject *parent = nullptr);
    static QVariantList list();
    // The template the active sequence was made with, as a map, or empty.
    Q_INVOKABLE QVariantMap active() const;
    // Applies the template to the active sequence (one undo step), or to a
    // copy of it opened as a new sequence named after the template. Returns
    // {sequence, clips, pictureInPicture, captions}, empty on failure.
    Q_INVOKABLE QVariantMap apply(const QString &id, bool asNewSequence);

signals:
    void applied(const QString &id, const QVariantMap &result);

private:
    QPointer<Timeline> m_timeline;
    QPointer<TranscriptTools> m_transcript;
};

} // namespace formats
