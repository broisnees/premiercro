#pragma once

#include <QString>

// Essential Sound's Remix: a piece of music made shorter or longer by
// jumping, once, from one moment to another that sounds like it, so the
// music carries on without a seam. The search compares the sound around
// every pair of moments the right distance apart (a coarse spectrum and
// loudness every 50 ms over a few seconds) and favors jumps on a beat.
namespace remix {

struct Jump {
    double from = -1; // seconds into the media where the first part ends
    double to = -1;   // where the second part picks up
    double score = 0; // how alike the two sides sound, 0..1
    bool valid() const { return from >= 0; }
};

// The best jump in the media between `in` and `in + duration` seconds that
// makes it `target` seconds long: `to - from` is `duration - target`, so a
// shorter target skips ahead and a longer one jumps back.
Jump find(const QString &path, double in, double duration, double target);

}
