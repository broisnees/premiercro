#pragma once

#include <QString>

// Conformed audio (.cfa), as Premiere keeps it: compressed audio (AAC, MP3,
// Opus, FLAC...) decoded once, in the background, to 32-bit float at the
// sequence rate with every channel kept. Decoders open the .cfa instead of
// the original from then on, so scrubbing and seeking cost a file read, not
// a decode. A .cfa is a WAVE file (WAVE_FORMAT_EXTENSIBLE, the original's
// channel mask) with a "pcro" chunk holding the media's size and
// modification time, so a changed original is conformed again.
namespace conform {

// Where .cfa files go: next to the media when asked and the folder is
// writable, otherwise <cacheFolder>/conformed. No cache folder turns
// conforming off (the default, so tests and tools don't write any).
void setOptions(bool nextToMedia, const QString &cacheFolder);
bool enabled();

QString fileFor(const QString &path, int rate);
// The up-to-date .cfa for `path` at `rate`, or empty.
QString ready(const QString &path, int rate);
// Starts conforming `path` on the conform thread unless it's done or running.
void request(const QString &path, int rate);
// Conforms now; true when `out` was written.
bool make(const QString &path, int rate, const QString &out);
// Waits for queued conforms to finish (tests, quitting).
void waitForAll();

} // namespace conform
