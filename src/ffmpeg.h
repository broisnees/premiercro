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

// Hardware decoding shares one device context per type across every decoder,
// because creating a CUDA context costs far more than opening a file.
// Returns a new reference or null when the type is unavailable.
AVBufferRef *sharedHardwareDevice(AVHWDeviceType type);

// The hardware types worth trying on this machine, best first. VAAPI is left
// out on NVIDIA, where the VA driver can hang instead of failing.
QList<AVHWDeviceType> preferredHardware();

}
