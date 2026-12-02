#pragma once

#include <QPointF>
#include <QSizeF>
#include <QString>

#include <functional>

struct Effect;
struct Layer;

// Auto Reframe (fx_reframe.cpp): a clip scaled to fill the sequence frame
// and panned to follow where its interest is.
namespace reframe {
// Whether `file` has been analyzed; starts the analysis in the background
// unless `wait`, which runs it here.
bool ready(const QString &file, bool wait);
// Called, on the analyzing thread, each time a background analysis
// finishes, so the monitors can draw the clip again, now panned.
void onAnalyzed(std::function<void()> callback);
// Where the interest sits at `seconds` into the file, smoothed for the
// Motion Tracking preset (0 slower, 1 default, 2 faster), in fractions.
QPointF interest(const QString &file, double seconds, int preset);
// Scales and pans `layer` for a frame `frame` sequence pixels big. `time`
// is the clip's source time in sequence frames.
void apply(const Effect &effect, double time, double fps, const QString &file, QSizeF frame, bool background, Layer *layer);
}
