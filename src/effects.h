#pragma once

#include <QColor>
#include <QJsonArray>
#include <QMap>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

// A keyframe sits on the clip's source time (sequence frames into the
// media), so trimming or splitting a clip never moves its animation off the
// content, as in Premiere.
struct Keyframe {
    double time = 0;
    double value = 0;
    // 0 linear, 1 hold, 2 Bezier (eases in and out until I drag its
    // handles), 3 ease in, 4 ease out, 5 auto Bezier, 6 continuous Bezier.
    // A key's interpolation shapes how the value arrives at it (in) and
    // leaves it (out), as Premiere's temporal interpolation does.
    int interpolation = 0;
    // Bezier handles I drag in the value or velocity graph: the speed
    // (value per unit of key time) arriving and leaving, and how far into
    // the segment (0..1) each handle reaches. An influence of 0 means no
    // handle was set and the interpolation shapes that side.
    double inSpeed = 0;
    double inInfluence = 0;
    double outSpeed = 0;
    double outInfluence = 0;
    // Spatial interpolation, for Position-like pairs: 0 linear (a straight
    // path between keys), 1 auto Bezier (a curved path through them).
    int spatial = 0;
    bool operator==(const Keyframe &) const = default;
};

struct Param {
    double value = 0;
    QVector<Keyframe> keys;
    double at(double time) const;
    // Rate of change at `time`, in value per unit of key time.
    double velocityAt(double time) const;
    bool animated() const { return !keys.isEmpty(); }
    void setKey(double time, double value, int interpolation = -1);
    // Moves the key nearest `from` to `to` with `value`; false if none.
    bool moveKey(double from, double to, double value);
    // Setting an interpolation drops any handles I dragged on that key.
    bool setInterpolation(double time, int interpolation);
    bool setSpatial(double time, int spatial);
    // Drags a key's handles. Auto Bezier becomes Continuous (the two sides
    // stay in line) and Linear or an ease becomes Bezier, as in Premiere.
    bool setHandles(double time, double inSpeed, double inInfluence, double outSpeed, double outInfluence);
    // The handles a key has now, set or implied by its interpolation:
    // speed in value per unit of key time, influence 0..1.
    struct Handle { double speed = 0; double influence = 0; };
    Handle inHandle(int index) const;
    Handle outHandle(int index) const;
    bool operator==(const Param &) const = default;
};

// Keys in project and preset JSON: [time, value, interpolation], then the
// handles and spatial interpolation only when they aren't the defaults, so
// files without them read the same as before.
QJsonArray keyframeToJson(const Keyframe &key);
bool keyframeFromJson(const QJsonArray &array, Keyframe &key);

struct Effect {
    QString type;
    bool enabled = true;
    QMap<QString, Param> params;
    QVariantMap strings; // text, font names and colors for titles and tints
    double param(const QString &key, double time) const;
    // Keyframed colors: a color string animates through three hidden params,
    // "<key>@r", "@g" and "@b" (0..255), so undo, saving, presets and paste
    // carry the keys as they carry any param's. The string keeps the color
    // shown with no keys.
    static QString colorChannel(const QString &key, int channel);
    bool colorAnimated(const QString &key) const;
    QColor colorAt(const QString &key, double time, const QString &fallback = QStringLiteral("#ffffff")) const;
    void setColorKey(const QString &key, double time, const QColor &color);
    void clearColorKeys(const QString &key);
    // The keys' times (all three channels share them).
    QVector<double> colorKeyTimes(const QString &key) const;
    bool hasColorKeys() const;
    // Each animated color string set to its color at `time`, for the renderer.
    void resolveColors(double time);
    bool operator==(const Effect &) const = default;
};

// What an effect exposes: shown by Effect Controls, applied by the renderer.
struct ParamDef {
    QString key;
    QString label;
    double defaultValue = 0;
    double min = -1e6;
    double max = 1e6;
    double step = 1;
    int decimals = 1;
    QString suffix;
    QStringList choices; // a menu instead of a number
    bool animatable = true;
};

struct StringDef {
    QString key;
    QString label;
    QString defaultValue;
    QString kind; // text, color, font, choice
    QStringList choices;
};

struct EffectDef {
    QString type;
    QString name;
    QString category; // e.g. "Video Effects/Color Correction"
    bool video = true;
    bool intrinsic = false; // Motion, Opacity, Volume, Panner: always there
    QVector<ParamDef> params;
    QVector<StringDef> strings;
    bool layer = false;     // a graphic layer (text, shape), not an effect
};

namespace effects {
QStringList blendModeNames();
bool isLayer(const QString &type);
enum Blend { Normal = 0, Dissolve, Darken, Multiply, ColorBurn, LinearBurn, DarkerColor, Lighten, Screen, ColorDodge,
             LinearDodge, LighterColor, Overlay, SoftLight, HardLight, VividLight, LinearLight, PinLight, HardMix,
             Difference, Exclusion, Subtract, Divide, Hue, Saturation, Color, Luminosity };
const QVector<EffectDef> &catalog();
// Adds audio plug-ins found by a scan (Audio Plug-in Manager's Scan, or the
// folders it was given at startup); returns how many were new.
int addPlugins(const QVector<EffectDef> &defs);
// The effects that go into the clip's one color grade (Lumetri, the color
// correctors, Tint, Brightness...).
bool gradesColor(const QString &type);
// The source-space effects that run as a stylize pass when masked (Sharpen,
// Unsharp Mask, Mosaic, Noise, Vignette, Directional Blur, Mirror).
bool masksAsStyle(const QString &type);
// Several masks on one effect, as Premiere's Mask (1), (2)...: mask 1 keeps
// the plain keys ("maskShape", "maskX", ...), mask k the keys with its
// number ("mask2Shape", "mask2X", ...). `suffix` is the part after "mask".
constexpr int kMaxMasks = 4;
QString maskKey(int slot, QLatin1StringView suffix);
// True when any of the effect's masks has a shape at `time`.
bool hasMask(const Effect &effect, double time);
// The colorMask effects that belong to the Color Mode Adjustment (colorMode)
// at `index`: those after it, up to the next colorMode.
QVector<int> adjustmentMasks(const QVector<Effect> &list, int index);
const EffectDef *find(const QString &type);
Effect make(const QString &type);
// Obsolete Audio Effects (Premiere's legacy DeNoiser, Reverb, Pitch Shifter
// and Dynamics): they still play, through their modern replacement. True
// when `effect` is one; `modern` gets the replacement with its settings
// and keyframes carried over.
bool isObsoleteAudio(const QString &type);
bool modernize(const Effect &effect, Effect *modern);
QVariantList catalogForQml();
QVariantMap defForQml(const QString &type);
QStringList searchAliases(const QString &type);

// Video and audio transitions, applied at a clip edge.
QStringList transitionTypes(bool video);
QString transitionName(const QString &type);
QString transitionCategory(const QString &type);

// Preferences > Graphics: how text and shape layers draw, for every render.
struct GraphicsOptions {
    bool ligatures = true;
    bool hindiDigits = false;     // 0-9 drawn as Arabic-Indic digits
    bool smartQuotes = false;     // straight quotes drawn curly
    bool rightToLeft = false;     // default paragraph direction
    int textJoin = 1;             // stroke line join: 0 miter, 1 round, 2 bevel
    double miterLimit = 4;
    int textCap = 1;              // stroke line cap: 0 butt, 1 round, 2 square
    bool backgroundPerLine = false;
    int shapeJoin = 0;
    int shapeCap = 0;
    QString defaultFont = "Noto Sans";   // new text layers
    QString missingFont = "Noto Sans";   // stands in for fonts not installed
    QString emojiFont = "Noto Color Emoji";
    QString captionFont = "Noto Sans";
};
GraphicsOptions &graphicsOptions();
// The text a layer draws, after smart quotes and digit shaping.
QString shapeText(const QString &text);
}
