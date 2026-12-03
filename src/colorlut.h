#pragma once

#include <atomic>

#include <QImage>
#include <QPointF>
#include <QString>
#include <QVector>
#include <functional>
#include <memory>

struct Effect;

// Color choices from Project Settings > Color and Preferences > Color that
// the renderers (GPU and software) read while drawing.
namespace colorpipe {
// Set on the GUI thread, read by the render and decode threads: atomics,
// so a change mid-frame is never a torn read.
struct Options {
    std::atomic<bool> tetrahedral{true};    // 3D LUT Interpolation: tetrahedral, or trilinear
    std::atomic<float> hdrWhite{203.0f};    // HDR Graphics White: the nits that sequence white stands for
    std::atomic<bool> manageLog{false};     // Color Manage Auto Detected Log and Raw Media
    std::atomic<bool> linearEffects{false}; // Enable Color Space Aware Effects: exposure in linear light
};
Options &options();

// Camera log encodings, as frame transfers after Sdr/Pq/Hlg (1, 2):
// each is decoded to scene light, its gamut taken to Rec. 709 and the
// highlights rolled off into the Rec. 709 sequence.
enum LogTransfer { SLog3 = 3, VLog = 4, LogC3 = 5, FLog = 6, AppleLog = 7 };
// An override that turns input color management off for a file (Color
// Management > Preserve RGB): HDR and log values pass through as they are.
constexpr int PreserveRgb = 99;
// The log encoding a file says it was shot in (its metadata, or the camera
// XML some put inside), 0 for none. Read once per file and remembered.
int logTransferFor(const QString &path);
QString logTransferName(int transfer);
// Source Settings > Color Space Override: what a file is taken to be,
// whatever its metadata says: 0 Rec. 709, a LogTransfer, or -1 to go back
// to detection. Overrides apply with or without Color Manage Log.
void setLogOverride(const QString &path, int transfer);
int logOverride(const QString &path);
// Bumps on every override change, so decoders look again.
int logGeneration();
// Color Management > Source Clip > Input LUT: a .cube every use of the
// file goes through first ("" for none).
void setInputLut(const QString &path, const QString &lut);
QString inputLut(const QString &path);
// Software path of the conversion, the same math as the shader's.
void logToSdr(float rgb[3], int transfer);
}

// A 3D color lookup table stored as a 2D image, so every GPU backend and
// GLSL version can sample it: N slices of N x N side by side, blue picks the
// slice, red runs across a slice and green down it. The shader and the CPU
// path both read it with trilinear filtering.
struct ColorLut {
    int size = 0;
    QImage image; // (size * size) x size, Format_RGBA8888

    bool isNull() const { return size < 2 || image.isNull(); }
    void apply(float &r, float &g, float &b) const;
    void applyTetrahedral(float &r, float &g, float &b) const;
};

// A tone curve through control points in 0..1, monotone cubic between them
// so it never overshoots. Stored in effects as "x,y;x,y;...".
struct ToneCurve {
    QVector<QPointF> points;
    static ToneCurve parse(const QString &text);
    QString toString() const;
    bool isIdentity() const;
    double at(double x) const;
    // Hue curves wrap around: the last point continues into the first.
    double atPeriodic(double x) const;
    // Curves whose neutral is a flat line at 0.5 (Luma vs Saturation,
    // Saturation vs Saturation): 0.5 with no points, flat past the ends.
    double atFlat(double x) const;
};

namespace lumetri {

// Everything past Basic Correction (Creative, Curves, Color Wheels, HSL
// Secondary and a look file) baked into one table at `time`. Returns null
// when none of it is set, so plain clips cost nothing. Results are cached,
// so an unchanged grade is baked once.
std::shared_ptr<const ColorLut> bake(const Effect &lumetri, double time);
// Every color-only effect on a clip (Lumetri's look, Levels, Color Balance,
// Change to Color, Posterize), in order, baked into one table.
std::shared_ptr<const ColorLut> bakeStack(const QVector<const Effect *> &effects, double time);
bool isColorEffect(const QString &type);
// A Lumetri effect with the sections the panel turned off (basicOn,
// creativeOn, curvesOn, wheelsOn, hslOn, vignetteOn) put back to neutral,
// so every renderer reads it the same way.
Effect withSections(const Effect &lumetri);

// Writes `effects` as a 3D .cube LUT of `size` (Adobe's format, red
// fastest). `before` runs first on every entry: the Basic Correction
// numbers, which the renderer applies in its shader ahead of the table.
bool writeCube(const QString &path, const QVector<const Effect *> &effects, double time,
               const std::function<void(float &, float &, float &)> &before, int size = 33,
               const QString &title = {}, QString *error = nullptr);
// The same table as a SpeedGrade .look (Lumetri's Save .look): XML with
// the 3D LUT in <LUT><size>"N"</size><data>"…"</data></LUT>, its entries
// 32-bit little-endian floats in hex, red fastest. loadCube() reads these.
bool writeLook(const QString &path, const QVector<const Effect *> &effects, double time,
               const std::function<void(float &, float &, float &)> &before, int size = 33,
               const QString &title = {}, QString *error = nullptr);

// An Input LUT ahead of everything: `input` (a .cube), then `middle` (the
// Basic Correction numbers the shader would apply), then `after` (the rest
// of the grade, may be null), as one table. `middleKey` names `middle` for
// the cache. Without a readable input LUT it returns `after`.
std::shared_ptr<const ColorLut> bakeWithInput(const QString &inputPath, const std::function<void(float &, float &, float &)> &middle,
                                              const QString &middleKey, const std::shared_ptr<const ColorLut> &after);

// Reads an Adobe/Resolve .cube 3D LUT; empty on failure. Cached by path and
// modification time.
std::shared_ptr<const ColorLut> loadCube(const QString &path, QString *error = nullptr);

// The color a wheel at (x, y), radius 1, pushes toward: zero luma, so the
// wheel shifts hue without brightening.
void wheelColor(double x, double y, float rgb[3]);

}
