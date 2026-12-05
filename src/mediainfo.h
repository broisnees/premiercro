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
    // The start timecode the camera or recorder wrote ("01:00:00:00"),
    // or empty; Preferences > Media decides whether monitors count from it.
    QString startTimecode;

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
    // The field order of a probed file (upper, lower, none), or empty.
    static QString knownFieldOrder(const QString &path);
    // Interpret Footage: play a file as if shot at another frame rate.
    // num 0 clears it. Probes after this report the assumed rate and the
    // longer or shorter duration it gives.
    static void setInterpretedRate(const QString &path, int num, int den);
    // Preferences > Media > Indeterminate Media Timebase.
    static void setIndeterminateRate(int num, int den);
    // Assumed rate over the file's own: below 1 plays slower.
    static double interpretation(const QString &path);
    // The file's own frame rate as probed (before Interpret Footage), 0 if
    // it hasn't been probed or has no moving picture.
    static double knownFps(const QString &path);
    int nativeFpsNum = 0;
    int nativeFpsDen = 1;

    // Interpret Footage > Pixel Aspect Ratio and Field Order. pixelAspect is
    // what width was computed with; the native ones are what the file says.
    double pixelAspect = 1.0;
    double nativePixelAspect = 1.0;
    QString fieldOrder = "none";       // "none", "upper" or "lower"
    QString nativeFieldOrder = "none";
    int codedWidth = 0;                // stored pixels across, before aspect
    // Pixel aspect to assume for a file (0.9091 for D1/DV NTSC); 0 clears it
    // and goes back to what the file says. Probes after this report the new
    // display width, and knownDisplaySize follows, so pictures fit by it.
    static void setInterpretedAspect(const QString &path, double pixelAspect);
    // Field order to assume: "upper", "lower" or "none"; empty clears it.
    static void setInterpretedFieldOrder(const QString &path, const QString &order);
    // Interpret Footage > Alpha Channel: "ignore" (opaque), "invert", or
    // "premultiplied" (colors already multiplied by alpha, to be undone);
    // empty uses the file's alpha as it is. Decoders opened after read it.
    static void setInterpretedAlpha(const QString &path, const QString &mode);
    static QString interpretedAlpha(const QString &path);

    // Bits per sample of the picture, and its HDR transfer: "" for SDR,
    // "PQ" (SMPTE ST 2084) or "HLG". HDR is tone-mapped to the Rec. 709
    // sequence when drawn.
    int bitDepth = 8;
    bool hasAlpha = false; // the picture carries an alpha channel
    QString hdr;
};
