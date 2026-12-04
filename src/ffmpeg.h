#pragma once

// One place for the libav headers and the small helpers every decoder needs.

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/display.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <QString>

namespace ff {

QString errorString(int code);

// libav prints every recoverable glitch in a broken file; only real errors
// are worth the terminal.
void quietLogs();

// Clockwise rotation in degrees (0, 90, 180, 270) from the stream's display
// matrix, which phones use for portrait video.
int displayRotation(const AVStream *stream);
// A still photo's EXIF orientation as a clockwise rotation (0, 90, 180,
// 270): cameras and phones store portrait shots sideways and say so there.
// Mirrored orientations keep their rotation part.
int exifRotation(const QString &path);

// Hardware decoding shares one device context per type across every decoder,
// because creating a CUDA context costs far more than opening a file.
// Returns a new reference or null when the type is unavailable.
AVBufferRef *sharedHardwareDevice(AVHWDeviceType type);

// The hardware types worth trying on this machine, best first. VAAPI is left
// out on NVIDIA, where the VA driver can hang instead of failing.
QList<AVHWDeviceType> preferredHardware();

// Preferences > Media > Enable hardware accelerated ProRes encoding: when
// on and the ffmpeg program offers VideoToolbox's ProRes encoder (Apple
// silicon), ProRes is encoded there instead of in software (prores_ks).
void setProresHardware(bool on);
// Whether the ffmpeg command-line program has `encoder` (checked once).
bool cliHasEncoder(const QString &encoder);
// True when ProRes will be encoded in hardware.
bool proresHardwareActive();
// The ProRes encoder arguments for `profile` (proxy, lt, standard, hq,
// 4444, 4444xq), hardware when allowed and available. `pixelFormat` is
// the software encoder's input format; the hardware one swaps it for its own.
// allowHardware false: always prores_ks (VideoToolbox's ProRes can't be
// muxed into MXF by FFmpeg 9).
QStringList proresArguments(const QString &profile, const QString &pixelFormat, bool allowHardware = true);

}
