#pragma once

#include <QSize>
#include <QString>

// What a media file holds, read once on import with libavformat.
struct MediaInfo {
    QString path;
    QString name;
    bool valid = false;
    QString error;

    qint64 durationUs = 0; // -1 for stills, which last as long as they're stretched

    bool hasVideo = false;
    bool isStill = false;
    int width = 0;  // display size, after pixel aspect and rotation
    int height = 0;
    int fpsNum = 30;
    int fpsDen = 1;
    QString videoCodec;

    bool hasAudio = false;
    int sampleRate = 0;
    int channels = 0;
    QString audioCodec;

    double fps() const { return fpsDen ? double(fpsNum) / fpsDen : 0; }
    QString summary() const;

    static MediaInfo probe(const QString &path);
    // Display sizes of everything probed so far; proxies borrow them so a
    // smaller proxy still fills the frame like its original.
    static QSize knownDisplaySize(const QString &path);
    // Interpret Footage: play a file as if shot at another frame rate.
    // num 0 clears it. Probes after this report the assumed rate and the
    // longer or shorter duration it gives.
    static void setInterpretedRate(const QString &path, int num, int den);
    // Assumed rate over the file's own: below 1 plays slower.
    static double interpretation(const QString &path);
    int nativeFpsNum = 0;
    int nativeFpsDen = 1;
};
