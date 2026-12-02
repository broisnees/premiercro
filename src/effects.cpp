#include "effects.h"

#include <QCoreApplication>
#include <algorithm>
#include <cmath>

static QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

namespace {
bool easesOut(int interpolation) { return interpolation == 2 || interpolation == 4; }
bool easesIn(int interpolation) { return interpolation == 2 || interpolation == 3; }
}

double Param::at(double time) const
{
    if (keys.isEmpty())
        return value;
    if (time <= keys.first().time)
        return keys.first().value;
    if (time >= keys.last().time)
        return keys.last().value;
    for (int i = 0; i + 1 < keys.size(); ++i) {
        const Keyframe &a = keys[i], &b = keys[i + 1];
        if (time < a.time || time > b.time)
            continue;
        if (a.interpolation == 1 || b.time <= a.time)
            return a.value;
        double t = (time - a.time) / (b.time - a.time);
        // Auto Bezier: a Catmull-Rom curve through the neighbors, so the
        // motion has no corner at the key.
        if (a.interpolation == 5 || b.interpolation == 5) {
            const double p0 = i > 0 ? keys[i - 1].value : a.value;
            const double p3 = i + 2 < keys.size() ? keys[i + 2].value : b.value;
            const double t2 = t * t, t3 = t2 * t;
            return 0.5 * (2 * a.value + (b.value - p0) * t + (2 * p0 - 5 * a.value + 4 * b.value - p3) * t2
                          + (3 * a.value - p0 - 3 * b.value + p3) * t3);
        }
        // Continuous Bezier: one smooth tangent through each key, flattened
        // where the motion turns so the curve never overshoots its keys.
        if (a.interpolation == 6 || b.interpolation == 6) {
            auto slope = [&](int k) {
                if (k <= 0 || k + 1 >= keys.size())
                    return 0.0;
                const double before = (keys[k].value - keys[k - 1].value) / qMax(1e-9, keys[k].time - keys[k - 1].time);
                const double after = (keys[k + 1].value - keys[k].value) / qMax(1e-9, keys[k + 1].time - keys[k].time);
                return before * after <= 0 ? 0.0 : 2.0 / (1.0 / before + 1.0 / after);
            };
            const double span = b.time - a.time;
            const double m0 = slope(i) * span, m1 = slope(i + 1) * span;
            const double t2 = t * t, t3 = t2 * t;
            return (2 * t3 - 3 * t2 + 1) * a.value + (t3 - 2 * t2 + t) * m0 + (-2 * t3 + 3 * t2) * b.value + (t3 - t2) * m1;
        }
        // Easing changes the speed along the segment, never its ends.
        const bool slowStart = easesOut(a.interpolation), slowEnd = easesIn(b.interpolation);
        if (slowStart && slowEnd)
            t = t * t * (3 - 2 * t);
        else if (slowStart)
            t = t * t;
        else if (slowEnd)
            t = 1 - (1 - t) * (1 - t);
        return a.value + (b.value - a.value) * t;
    }
    return keys.last().value;
}

void Param::setKey(double time, double v, int interpolation)
{
    for (Keyframe &key : keys)
        if (std::abs(key.time - time) < 0.5) {
            key.value = v;
            if (interpolation >= 0)
                key.interpolation = interpolation;
            return;
        }
    // A new key takes the interpolation of the key before it, so a run of
    // eased keys stays eased.
    int inherited = 0;
    for (const Keyframe &key : keys)
        if (key.time < time)
            inherited = key.interpolation;
    keys.append({time, v, interpolation >= 0 ? interpolation : inherited});
    std::sort(keys.begin(), keys.end(), [](const Keyframe &a, const Keyframe &b) { return a.time < b.time; });
}

bool Param::moveKey(double from, double to, double v)
{
    int best = -1;
    double distance = 0.5;
    for (int i = 0; i < keys.size(); ++i)
        if (std::abs(keys[i].time - from) < distance) {
            distance = std::abs(keys[i].time - from);
            best = i;
        }
    if (best < 0)
        return false;
    Keyframe key = keys[best];
    keys.removeAt(best);
    // Landing on another key replaces it.
    keys.removeIf([to](const Keyframe &k) { return std::abs(k.time - to) < 0.5; });
    key.time = to;
    key.value = v;
    keys.append(key);
    std::sort(keys.begin(), keys.end(), [](const Keyframe &a, const Keyframe &b) { return a.time < b.time; });
    return true;
}

bool Param::setInterpolation(double time, int interpolation)
{
    for (Keyframe &key : keys)
        if (std::abs(key.time - time) < 0.5) {
            key.interpolation = qBound(0, interpolation, 5);
            return true;
        }
    return false;
}

double Effect::param(const QString &key, double time) const
{
    const auto it = params.find(key);
    if (it != params.end())
        return it->at(time);
    if (const EffectDef *def = effects::find(type))
        for (const ParamDef &p : def->params)
            if (p.key == key)
                return p.defaultValue;
    return 0;
}

namespace effects {

QStringList blendModeNames()
{
    // Premiere's order; the renderer's blend codes follow it.
    return {tr("Normal"), tr("Dissolve"), tr("Darken"), tr("Multiply"), tr("Color Burn"), tr("Linear Burn"),
            tr("Darker Color"), tr("Lighten"), tr("Screen"), tr("Color Dodge"), tr("Linear Dodge (Add)"),
            tr("Lighter Color"), tr("Overlay"), tr("Soft Light"), tr("Hard Light"), tr("Vivid Light"),
            tr("Linear Light"), tr("Pin Light"), tr("Hard Mix"), tr("Difference"), tr("Exclusion"),
            tr("Subtract"), tr("Divide"), tr("Hue"), tr("Saturation"), tr("Color"), tr("Luminosity")};
}

const QVector<EffectDef> &catalog()
{
    static const QVector<EffectDef> list = [] {
        QVector<EffectDef> d;
        d.append({"motion", tr("Motion"), "", true, true,
                  {{"x", tr("Position X"), 0, -20000, 20000, 1, 1, ""},
                   {"y", tr("Position Y"), 0, -20000, 20000, 1, 1, ""},
                   {"scale", tr("Scale"), 100, 0, 2000, 1, 1, " %"},
                   {"scaleWidth", tr("Scale Width"), 100, 0, 2000, 1, 1, " %"},
                   {"uniform", tr("Uniform Scale"), 1, 0, 1, 1, 0, "", {}, false},
                   {"rotation", tr("Rotation"), 0, -36000, 36000, 1, 1, "°"},
                   {"anchorX", tr("Anchor X"), 0, -20000, 20000, 1, 1, ""},
                   {"anchorY", tr("Anchor Y"), 0, -20000, 20000, 1, 1, ""}},
                  {}});
        d.append({"opacity", tr("Opacity"), "", true, true,
                  {{"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
                   {"blend", tr("Blend Mode"), 0, 0, 26, 1, 0, "", blendModeNames(), false},
                   {"maskShape", tr("Mask"), 0, 0, 2, 1, 0, "", {tr("None"), tr("Ellipse"), tr("Rectangle")}, false},
                   {"maskX", tr("Mask Center X"), 50, -100, 200, 0.2, 1, " %"},
                   {"maskY", tr("Mask Center Y"), 50, -100, 200, 0.2, 1, " %"},
                   {"maskWidth", tr("Mask Width"), 50, 0, 300, 0.2, 1, " %"},
                   {"maskHeight", tr("Mask Height"), 50, 0, 300, 0.2, 1, " %"},
                   {"maskFeather", tr("Mask Feather"), 10, 0, 1000, 0.5, 1, ""},
                   {"maskExpansion", tr("Mask Expansion"), 0, -1000, 1000, 0.5, 1, ""},
                   {"maskInvert", tr("Inverted"), 0, 0, 1, 1, 0, "", {}, false}},
                  {}});
        // Graphic layers share a transform and Premiere's Appearance
        // (fill, stroke, shadow), all keyframable.
        const QVector<ParamDef> transform{
            {"x", tr("Position X"), 0, -20000, 20000, 1, 1, ""},
            {"y", tr("Position Y"), 0, -20000, 20000, 1, 1, ""},
            {"scale", tr("Scale"), 100, 0, 5000, 1, 1, " %"},
            {"rotation", tr("Rotation"), 0, -36000, 36000, 1, 1, "°"},
            {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"}};
        const QVector<ParamDef> appearance{
            {"fillOn", tr("Fill"), 1, 0, 1, 1, 0, "", {}, false},
            {"strokeOn", tr("Stroke"), 0, 0, 1, 1, 0, "", {}, false},
            {"outline", tr("Stroke Width"), 4, 0, 200, 0.5, 1, ""},
            {"shadowOn", tr("Shadow"), 0, 0, 1, 1, 0, "", {}, false},
            {"shadowOpacity", tr("Shadow Opacity"), 75, 0, 100, 0.5, 0, " %"},
            {"shadowAngle", tr("Shadow Angle"), 135, -360, 360, 1, 0, "°"},
            {"shadowDistance", tr("Shadow Distance"), 7, 0, 500, 0.5, 1, ""},
            {"shadowSize", tr("Shadow Blur"), 10, 0, 300, 0.5, 1, ""}};
        EffectDef text{"text", tr("Text"), "", true, false,
                       transform + QVector<ParamDef>{{"size", tr("Font Size"), 96, 4, 1000, 1, 0, ""},
                                                     {"tracking", tr("Tracking"), 0, -200, 1000, 1, 0, ""},
                                                     {"leading", tr("Leading"), 0, -500, 500, 1, 0, ""},
                                                     {"bgOpacity", tr("Background"), 0, 0, 100, 1, 0, " %"}} + appearance,
                       {{"text", tr("Text"), tr("Title"), "text"},
                        {"font", tr("Font"), "Noto Sans", "font"},
                        {"weight", tr("Weight"), "Bold", "choice", {"Regular", "Medium", "Bold", "Black"}},
                        {"style", tr("Style"), "Normal", "choice", {"Normal", "Italic"}},
                        {"align", tr("Alignment"), "Center", "choice", {"Left", "Center", "Right"}},
                        {"caps", tr("Case"), "Normal", "choice", {"Normal", "All Caps"}},
                        {"color", tr("Fill Color"), "#ffffff", "color"},
                        {"outlineColor", tr("Stroke Color"), "#000000", "color"},
                        {"shadowColor", tr("Shadow Color"), "#000000", "color"},
                        {"bgColor", tr("Background Color"), "#000000", "color"}}};
        text.layer = true;
        d.append(text);
        EffectDef shape{"shape", tr("Shape"), "", true, false,
                        transform + QVector<ParamDef>{{"width", tr("Width"), 600, 1, 20000, 1, 0, ""},
                                                      {"height", tr("Height"), 120, 1, 20000, 1, 0, ""},
                                                      {"corner", tr("Roundness"), 0, 0, 100, 0.5, 1, " %"}} + appearance,
                        {{"shape", tr("Shape"), "Rectangle", "choice", {"Rectangle", "Ellipse"}},
                         {"color", tr("Fill Color"), "#2d8ceb", "color"},
                         {"outlineColor", tr("Stroke Color"), "#ffffff", "color"},
                         {"shadowColor", tr("Shadow Color"), "#000000", "color"}}};
        shape.layer = true;
        d.append(shape);
        d.append({"matte", tr("Color"), "", true, true, {}, {{"color", tr("Color"), "#3a6ea5", "color"}}});
        d.append({"lumetri", tr("Lumetri Color"), "Video Effects/Color Correction", true, false,
                  {{"exposure", tr("Exposure"), 0, -5, 5, 0.02, 2, ""},
                   {"contrast", tr("Contrast"), 0, -100, 100, 0.5, 1, ""},
                   {"highlights", tr("Highlights"), 0, -100, 100, 0.5, 1, ""},
                   {"shadows", tr("Shadows"), 0, -100, 100, 0.5, 1, ""},
                   {"whites", tr("Whites"), 0, -100, 100, 0.5, 1, ""},
                   {"blacks", tr("Blacks"), 0, -100, 100, 0.5, 1, ""},
                   {"temperature", tr("Temperature"), 0, -100, 100, 0.5, 1, ""},
                   {"tint", tr("Tint"), 0, -100, 100, 0.5, 1, ""},
                   {"saturation", tr("Saturation"), 100, 0, 200, 0.5, 1, ""},
                   {"vibrance", tr("Vibrance"), 0, -100, 100, 0.5, 1, ""},
                   // Creative
                   {"lookIntensity", tr("Look Intensity"), 100, 0, 200, 0.5, 1, ""},
                   {"fadedFilm", tr("Faded Film"), 0, 0, 100, 0.5, 1, ""},
                   {"creativeSharpen", tr("Sharpen"), 0, 0, 100, 0.5, 1, ""},
                   {"creativeVibrance", tr("Creative Vibrance"), 0, -100, 100, 0.5, 1, ""},
                   {"creativeSaturation", tr("Creative Saturation"), 100, 0, 200, 0.5, 1, ""},
                   {"shadowTintX", tr("Shadow Tint X"), 0, -1, 1, 0.005, 3, ""},
                   {"shadowTintY", tr("Shadow Tint Y"), 0, -1, 1, 0.005, 3, ""},
                   {"highlightTintX", tr("Highlight Tint X"), 0, -1, 1, 0.005, 3, ""},
                   {"highlightTintY", tr("Highlight Tint Y"), 0, -1, 1, 0.005, 3, ""},
                   {"tintBalance", tr("Tint Balance"), 0, -100, 100, 0.5, 1, ""},
                   // Color Wheels
                   {"liftX", tr("Shadows X"), 0, -1, 1, 0.005, 3, ""},
                   {"liftY", tr("Shadows Y"), 0, -1, 1, 0.005, 3, ""},
                   {"liftL", tr("Shadows Level"), 0, -100, 100, 0.5, 1, ""},
                   {"gammaX", tr("Midtones X"), 0, -1, 1, 0.005, 3, ""},
                   {"gammaY", tr("Midtones Y"), 0, -1, 1, 0.005, 3, ""},
                   {"gammaL", tr("Midtones Level"), 0, -100, 100, 0.5, 1, ""},
                   {"gainX", tr("Highlights X"), 0, -1, 1, 0.005, 3, ""},
                   {"gainY", tr("Highlights Y"), 0, -1, 1, 0.005, 3, ""},
                   {"gainL", tr("Highlights Level"), 0, -100, 100, 0.5, 1, ""},
                   // HSL Secondary
                   {"hslOn", tr("HSL Secondary"), 0, 0, 1, 1, 0, "", {}, false},
                   {"hslHue", tr("Key Hue"), 0, 0, 360, 1, 0, "°"},
                   {"hslRange", tr("Key Hue Range"), 40, 1, 180, 0.5, 0, "°"},
                   {"hslSoftness", tr("Key Softness"), 30, 0, 100, 0.5, 1, ""},
                   {"hslSatMin", tr("Key Saturation Min"), 10, 0, 100, 0.5, 1, ""},
                   {"hslLumMin", tr("Key Lightness Min"), 0, 0, 100, 0.5, 1, ""},
                   {"hslLumMax", tr("Key Lightness Max"), 100, 0, 100, 0.5, 1, ""},
                   {"hslHueShift", tr("Hue Shift"), 0, -180, 180, 0.5, 1, "°"},
                   {"hslSaturation", tr("Key Saturation"), 100, 0, 200, 0.5, 1, ""},
                   {"hslLuminance", tr("Key Lightness"), 0, -100, 100, 0.5, 1, ""},
                   // Vignette
                   {"vignetteAmount", tr("Vignette Amount"), 0, -3, 3, 0.01, 2, ""},
                   {"vignetteMidpoint", tr("Vignette Midpoint"), 50, 0, 100, 0.5, 1, ""},
                   {"vignetteFeather", tr("Vignette Feather"), 50, 0, 100, 0.5, 1, ""}},
                  {{"look", tr("Look"), "", "look"},
                   {"curveMaster", tr("RGB Curve"), "0,0;1,1", "curve"},
                   {"curveRed", tr("Red Curve"), "0,0;1,1", "curve"},
                   {"curveGreen", tr("Green Curve"), "0,0;1,1", "curve"},
                   {"curveBlue", tr("Blue Curve"), "0,0;1,1", "curve"},
                   {"curveHueSat", tr("Hue Saturation Curve"), "", "curve"}}});
        d.append({"bw", tr("Black & White"), "Video Effects/Image Control", true, false,
                  {{"amount", tr("Amount"), 100, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"tint", tr("Tint"), "Video Effects/Image Control", true, false,
                  {{"amount", tr("Amount to Tint"), 100, 0, 100, 0.5, 1, " %"}},
                  {{"black", tr("Map Black To"), "#1a1030", "color"}, {"white", tr("Map White To"), "#ffe9c4", "color"}}});
        d.append({"invert", tr("Invert"), "Video Effects/Channel", true, false,
                  {{"amount", tr("Blend With Original"), 100, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"crop", tr("Crop"), "Video Effects/Transform", true, false,
                  {{"left", tr("Left"), 0, 0, 100, 0.2, 1, " %"},
                   {"top", tr("Top"), 0, 0, 100, 0.2, 1, " %"},
                   {"right", tr("Right"), 0, 0, 100, 0.2, 1, " %"},
                   {"bottom", tr("Bottom"), 0, 0, 100, 0.2, 1, " %"}},
                  {}});
        d.append({"blur", tr("Gaussian Blur"), "Video Effects/Blur & Sharpen", true, false,
                  {{"blurriness", tr("Blurriness"), 20, 0, 500, 0.5, 1, ""}}, {}});
        d.append({"brightness", tr("Brightness & Contrast"), "Video Effects/Color Correction", true, false,
                  {{"brightness", tr("Brightness"), 0, -100, 100, 0.5, 1, ""},
                   {"contrast", tr("Contrast"), 0, -100, 100, 0.5, 1, ""}}, {}});
        d.append({"gamma", tr("Gamma Correction"), "Video Effects/Image Control", true, false,
                  {{"gamma", tr("Gamma"), 10, 1, 28, 0.1, 1, ""}}, {}});
        d.append({"sharpen", tr("Sharpen"), "Video Effects/Blur & Sharpen", true, false,
                  {{"amount", tr("Sharpen Amount"), 30, 0, 400, 1, 0, ""}}, {}});
        d.append({"mosaic", tr("Mosaic"), "Video Effects/Stylize", true, false,
                  {{"horizontal", tr("Horizontal Blocks"), 10, 1, 4000, 1, 0, ""},
                   {"vertical", tr("Vertical Blocks"), 10, 1, 4000, 1, 0, ""}}, {}});
        d.append({"flipH", tr("Horizontal Flip"), "Video Effects/Transform", true, false, {}, {}});
        d.append({"flipV", tr("Vertical Flip"), "Video Effects/Transform", true, false, {}, {}});
        // Premiere's Roll and Crawl for graphics (Essential Graphics,
        // Responsive Design: Time): the whole graphic travels through the
        // frame over the clip's length.
        d.append({"roll", tr("Roll/Crawl"), "Video Effects/Generate", true, false,
                  {{"mode", tr("Direction"), 0, 0, 2, 1, 0, "", {tr("Roll"), tr("Crawl Left"), tr("Crawl Right")}, false},
                   {"startOff", tr("Start Off Screen"), 1, 0, 1, 1, 0, "", {}, false},
                   {"endOff", tr("End Off Screen"), 1, 0, 1, 1, 0, "", {}, false},
                   {"preroll", tr("Preroll"), 0, 0, 600, 1, 0, tr(" frames"), {}, false},
                   {"postroll", tr("Postroll"), 0, 0, 600, 1, 0, tr(" frames"), {}, false},
                   {"easeIn", tr("Ease In"), 0, 0, 600, 1, 0, tr(" frames"), {}, false},
                   {"easeOut", tr("Ease Out"), 0, 0, 600, 1, 0, tr(" frames"), {}, false}}, {}});
        d.append({"levels", tr("Levels"), "Video Effects/Adjust", true, false,
                  {{"inBlack", tr("Input Black Level"), 0, 0, 255, 1, 0, ""},
                   {"inWhite", tr("Input White Level"), 255, 0, 255, 1, 0, ""},
                   {"gamma", tr("Gamma"), 100, 10, 1000, 1, 0, ""},
                   {"outBlack", tr("Output Black Level"), 0, 0, 255, 1, 0, ""},
                   {"outWhite", tr("Output White Level"), 255, 0, 255, 1, 0, ""}}, {}});
        d.append({"colorBalance", tr("Color Balance"), "Video Effects/Color Correction", true, false,
                  {{"shadowRed", tr("Shadow Red Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"shadowGreen", tr("Shadow Green Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"shadowBlue", tr("Shadow Blue Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"midRed", tr("Midtone Red Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"midGreen", tr("Midtone Green Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"midBlue", tr("Midtone Blue Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"highRed", tr("Highlight Red Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"highGreen", tr("Highlight Green Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"highBlue", tr("Highlight Blue Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"preserve", tr("Preserve Luminosity"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"changeColor", tr("Change to Color"), "Video Effects/Obsolete", true, false,
                  {{"tolerance", tr("Hue Tolerance"), 15, 0, 100, 0.5, 1, " %"},
                   {"softness", tr("Softness"), 10, 0, 100, 0.5, 1, " %"}},
                  {{"from", tr("From"), "#d03030", "color"}, {"to", tr("To"), "#3060d0", "color"}}});
        d.append({"posterize", tr("Posterize"), "Video Effects/Stylize", true, false,
                  {{"levels", tr("Level"), 7, 2, 64, 1, 0, ""}}, {}});
        // Color effects that work on each pixel alone. They are folded into
        // the clip's color table (colorlut.cpp), so both renderers apply them
        // the same way and a stack of them costs one lookup.
        d.append({"procAmp", tr("ProcAmp"), "Video Effects/Adjust", true, false,
                  {{"brightness", tr("Brightness"), 0, -100, 100, 0.5, 1, ""},
                   {"contrast", tr("Contrast"), 100, 0, 200, 0.5, 1, ""},
                   {"hue", tr("Hue"), 0, -180, 180, 0.5, 1, "°"},
                   {"saturation", tr("Saturation"), 100, 0, 200, 0.5, 1, ""}}, {}});
        d.append({"extract", tr("Extract"), "Video Effects/Adjust", true, false,
                  {{"black", tr("Black Input Level"), 0, 0, 255, 1, 0, ""},
                   {"white", tr("White Input Level"), 255, 0, 255, 1, 0, ""},
                   {"softness", tr("Softness"), 0, 0, 100, 0.5, 1, ""},
                   {"invert", tr("Invert"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"ascCdl", tr("ASC CDL"), "Video Effects/Color Correction", true, false,
                  {{"redSlope", tr("Red Slope"), 1, 0, 10, 0.01, 3, ""},
                   {"redOffset", tr("Red Offset"), 0, -1, 1, 0.005, 3, ""},
                   {"redPower", tr("Red Power"), 1, 0.01, 10, 0.01, 3, ""},
                   {"greenSlope", tr("Green Slope"), 1, 0, 10, 0.01, 3, ""},
                   {"greenOffset", tr("Green Offset"), 0, -1, 1, 0.005, 3, ""},
                   {"greenPower", tr("Green Power"), 1, 0.01, 10, 0.01, 3, ""},
                   {"blueSlope", tr("Blue Slope"), 1, 0, 10, 0.01, 3, ""},
                   {"blueOffset", tr("Blue Offset"), 0, -1, 1, 0.005, 3, ""},
                   {"bluePower", tr("Blue Power"), 1, 0.01, 10, 0.01, 3, ""},
                   {"saturation", tr("Saturation"), 1, 0, 10, 0.01, 3, ""}}, {}});
        d.append({"videoLimiter", tr("Video Limiter"), "Video Effects/Color Correction", true, false,
                  {{"axis", tr("Reduction Axis"), 3, 0, 3, 1, 0, "",
                    {tr("Luma"), tr("Chroma"), tr("Luma and Chroma"), tr("Smart Limit")}, false},
                   {"min", tr("Signal Min"), 0, -10, 50, 0.5, 1, " %"},
                   {"max", tr("Signal Max"), 100, 50, 110, 0.5, 1, " %"},
                   {"chroma", tr("Chroma Max"), 100, 0, 150, 0.5, 1, " %"},
                   {"method", tr("Reduction Method"), 3, 0, 3, 1, 0, "",
                    {tr("Compress Highlights"), tr("Compress Shadows"), tr("Compress Highlights and Shadows"), tr("Compress All")}, false}},
                  {}});
        d.append({"broadcastColors", tr("Broadcast Colors"), "Video Effects/Color Correction", true, false,
                  {{"locale", tr("Broadcast Locale"), 0, 0, 1, 1, 0, "", {tr("NTSC"), tr("PAL")}, false},
                   {"method", tr("How to Make Color Safe"), 0, 0, 1, 1, 0, "", {tr("Reduce Luminance"), tr("Reduce Saturation")}, false},
                   {"max", tr("Maximum Signal Amplitude (IRE)"), 110, 90, 120, 0.5, 1, ""}}, {}});
        d.append({"colorPass", tr("Color Pass"), "Video Effects/Image Control", true, false,
                  {{"similarity", tr("Similarity"), 20, 0, 100, 0.5, 1, ""},
                   {"reverse", tr("Reverse"), 0, 0, 1, 1, 0, "", {}, false}},
                  {{"color", tr("Color"), "#d03030", "color"}}});
        d.append({"colorReplace", tr("Color Replace"), "Video Effects/Image Control", true, false,
                  {{"similarity", tr("Similarity"), 20, 0, 100, 0.5, 1, ""},
                   {"solid", tr("Solid Colors"), 0, 0, 1, 1, 0, "", {}, false}},
                  {{"target", tr("Target Color"), "#d03030", "color"}, {"replace", tr("Replace Color"), "#3060d0", "color"}}});
        d.append({"sdrConform", tr("SDR Conform"), "Video Effects/Video", true, false,
                  {{"brightness", tr("Brightness"), 0, -100, 100, 0.5, 1, ""},
                   {"contrast", tr("Contrast"), 0, -100, 100, 0.5, 1, ""},
                   {"softKnee", tr("Soft Knee"), 50, 0, 100, 0.5, 1, ""}}, {}});
        d.append({"cineon", tr("Cineon Converter"), "Video Effects/Utility", true, false,
                  {{"conversion", tr("Conversion Type"), 0, 0, 2, 1, 0, "", {tr("Log to Linear"), tr("Linear to Log"), tr("Log to Log")}, false},
                   {"black", tr("10 Bit Black Point"), 95, 0, 1023, 1, 0, ""},
                   {"internalBlack", tr("Internal Black Point"), 0, 0, 100, 0.5, 1, " %"},
                   {"white", tr("10 Bit White Point"), 685, 0, 1023, 1, 0, ""},
                   {"internalWhite", tr("Internal White Point"), 100, 0, 100, 0.5, 1, " %"},
                   {"gamma", tr("Gamma"), 1.7, 0.1, 5, 0.01, 2, ""},
                   {"rolloff", tr("Highlight Rolloff"), 0, 0, 100, 0.5, 1, ""}}, {}});
        // Premiere 25.x keeps the older color tools in Obsolete.
        d.append({"changeColorHls", tr("Change Color"), "Video Effects/Obsolete", true, false,
                  {{"hue", tr("Hue Transform"), 0, -180, 180, 0.5, 1, "°"},
                   {"lightness", tr("Lightness Transform"), 0, -100, 100, 0.5, 1, ""},
                   {"saturation", tr("Saturation Transform"), 0, -100, 100, 0.5, 1, ""},
                   {"tolerance", tr("Matching Tolerance"), 15, 0, 100, 0.5, 1, " %"},
                   {"softness", tr("Matching Softness"), 0, 0, 100, 0.5, 1, " %"},
                   {"match", tr("Match Colors"), 1, 0, 2, 1, 0, "", {tr("Using RGB"), tr("Using Hue"), tr("Using Chroma")}, false},
                   {"invert", tr("Invert Color Correction Mask"), 0, 0, 1, 1, 0, "", {}, false}},
                  {{"color", tr("Color To Change"), "#d03030", "color"}}});
        d.append({"channelMixer", tr("Channel Mixer"), "Video Effects/Obsolete", true, false,
                  {{"rr", tr("Red-Red"), 100, -200, 200, 0.5, 0, ""},
                   {"rg", tr("Red-Green"), 0, -200, 200, 0.5, 0, ""},
                   {"rb", tr("Red-Blue"), 0, -200, 200, 0.5, 0, ""},
                   {"rc", tr("Red-Const"), 0, -200, 200, 0.5, 0, ""},
                   {"gr", tr("Green-Red"), 0, -200, 200, 0.5, 0, ""},
                   {"gg", tr("Green-Green"), 100, -200, 200, 0.5, 0, ""},
                   {"gb", tr("Green-Blue"), 0, -200, 200, 0.5, 0, ""},
                   {"gc", tr("Green-Const"), 0, -200, 200, 0.5, 0, ""},
                   {"br", tr("Blue-Red"), 0, -200, 200, 0.5, 0, ""},
                   {"bg", tr("Blue-Green"), 0, -200, 200, 0.5, 0, ""},
                   {"bb", tr("Blue-Blue"), 100, -200, 200, 0.5, 0, ""},
                   {"bc", tr("Blue-Const"), 0, -200, 200, 0.5, 0, ""},
                   {"mono", tr("Monochrome"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"fastColor", tr("Fast Color Corrector"), "Video Effects/Obsolete", true, false,
                  {{"hueAngle", tr("Hue Angle"), 0, -180, 180, 0.5, 1, "°"},
                   {"balanceAngle", tr("Balance Angle"), 0, -180, 180, 0.5, 1, "°"},
                   {"balanceMagnitude", tr("Balance Magnitude"), 0, 0, 100, 0.5, 1, ""},
                   {"balanceGain", tr("Balance Gain"), 50, 0, 100, 0.5, 1, ""},
                   {"saturation", tr("Saturation"), 100, 0, 200, 0.5, 1, ""},
                   {"inBlack", tr("Input Black Level"), 0, 0, 255, 1, 0, ""},
                   {"inGray", tr("Input Gray Level"), 1, 0.1, 10, 0.01, 2, ""},
                   {"inWhite", tr("Input White Level"), 255, 0, 255, 1, 0, ""},
                   {"outBlack", tr("Output Black Level"), 0, 0, 255, 1, 0, ""},
                   {"outWhite", tr("Output White Level"), 255, 0, 255, 1, 0, ""}}, {}});
        d.append({"leaveColor", tr("Leave Color"), "Video Effects/Obsolete", true, false,
                  {{"amount", tr("Amount to Decolor"), 100, 0, 100, 0.5, 1, " %"},
                   {"tolerance", tr("Tolerance"), 15, 0, 100, 0.5, 1, " %"},
                   {"softness", tr("Edge Softness"), 0, 0, 100, 0.5, 1, " %"},
                   {"match", tr("Match Colors"), 0, 0, 1, 1, 0, "", {tr("Using RGB"), tr("Using Hue")}, false}},
                  {{"color", tr("Color To Leave"), "#d03030", "color"}}});
        d.append({"lumaCorrector", tr("Luma Corrector"), "Video Effects/Obsolete", true, false,
                  {{"brightness", tr("Brightness"), 0, -100, 100, 0.5, 1, ""},
                   {"contrast", tr("Contrast"), 0, -100, 100, 0.5, 1, ""},
                   {"contrastLevel", tr("Contrast Level"), 50, 0, 100, 0.5, 1, ""},
                   {"gamma", tr("Gamma"), 1, 0.1, 10, 0.01, 2, ""},
                   {"pedestal", tr("Pedestal"), 0, -100, 100, 0.5, 1, ""},
                   {"gain", tr("Gain"), 100, 0, 500, 0.5, 1, ""}}, {}});
        d.append({"lumaCurve", tr("Luma Curve"), "Video Effects/Obsolete", true, false, {},
                  {{"curveLuma", tr("Luma Curve"), "0,0;1,1", "curve"}}});
        d.append({"rgbCurves", tr("RGB Curves"), "Video Effects/Obsolete", true, false, {},
                  {{"curveMaster", tr("Master"), "0,0;1,1", "curve"},
                   {"curveRed", tr("Red"), "0,0;1,1", "curve"},
                   {"curveGreen", tr("Green"), "0,0;1,1", "curve"},
                   {"curveBlue", tr("Blue"), "0,0;1,1", "curve"}}});
        d.append({"rgbCorrector", tr("RGB Color Corrector"), "Video Effects/Obsolete", true, false,
                  {{"range", tr("Tonal Range"), 0, 0, 3, 1, 0, "", {tr("Master"), tr("Highlights"), tr("Midtones"), tr("Shadows")}, false},
                   {"gamma", tr("Gamma"), 1, 0.1, 10, 0.01, 2, ""},
                   {"pedestal", tr("Pedestal"), 0, -100, 100, 0.5, 1, ""},
                   {"gain", tr("Gain"), 100, 0, 500, 0.5, 1, ""},
                   {"redGamma", tr("Red Gamma"), 1, 0.1, 10, 0.01, 2, ""},
                   {"redPedestal", tr("Red Pedestal"), 0, -100, 100, 0.5, 1, ""},
                   {"redGain", tr("Red Gain"), 100, 0, 500, 0.5, 1, ""},
                   {"greenGamma", tr("Green Gamma"), 1, 0.1, 10, 0.01, 2, ""},
                   {"greenPedestal", tr("Green Pedestal"), 0, -100, 100, 0.5, 1, ""},
                   {"greenGain", tr("Green Gain"), 100, 0, 500, 0.5, 1, ""},
                   {"blueGamma", tr("Blue Gamma"), 1, 0.1, 10, 0.01, 2, ""},
                   {"bluePedestal", tr("Blue Pedestal"), 0, -100, 100, 0.5, 1, ""},
                   {"blueGain", tr("Blue Gain"), 100, 0, 500, 0.5, 1, ""}}, {}});
        d.append({"threeWay", tr("Three-Way Color Corrector"), "Video Effects/Obsolete", true, false,
                  {{"shadowAngle", tr("Shadow Balance Angle"), 0, -180, 180, 0.5, 1, "°"},
                   {"shadowMagnitude", tr("Shadow Balance Magnitude"), 0, 0, 100, 0.5, 1, ""},
                   {"midAngle", tr("Midtone Balance Angle"), 0, -180, 180, 0.5, 1, "°"},
                   {"midMagnitude", tr("Midtone Balance Magnitude"), 0, 0, 100, 0.5, 1, ""},
                   {"highAngle", tr("Highlight Balance Angle"), 0, -180, 180, 0.5, 1, "°"},
                   {"highMagnitude", tr("Highlight Balance Magnitude"), 0, 0, 100, 0.5, 1, ""},
                   {"saturation", tr("Master Saturation"), 100, 0, 200, 0.5, 1, ""},
                   {"inBlack", tr("Input Black Level"), 0, 0, 255, 1, 0, ""},
                   {"inGray", tr("Input Gray Level"), 1, 0.1, 10, 0.01, 2, ""},
                   {"inWhite", tr("Input White Level"), 255, 0, 255, 1, 0, ""},
                   {"outBlack", tr("Output Black Level"), 0, 0, 255, 1, 0, ""},
                   {"outWhite", tr("Output White Level"), 255, 0, 255, 1, 0, ""}}, {}});
        d.append({"threshold", tr("Threshold"), "Video Effects/Obsolete", true, false,
                  {{"level", tr("Level"), 128, 0, 255, 1, 0, ""}}, {}});
        d.append({"solarize", tr("Solarize"), "Video Effects/Obsolete", true, false,
                  {{"threshold", tr("Threshold"), 50, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"mirror", tr("Mirror"), "Video Effects/Distort", true, false,
                  {{"x", tr("Reflection Center X"), 0, -8000, 8000, 1, 1, ""},
                   {"y", tr("Reflection Center Y"), 0, -8000, 8000, 1, 1, ""},
                   {"angle", tr("Reflection Angle"), 0, -360, 360, 0.5, 1, "°"}}, {}});
        d.append({"lensDistortion", tr("Lens Distortion"), "Video Effects/Distort", true, false,
                  {{"curvature", tr("Curvature"), -30, -100, 100, 0.5, 1, ""}}, {}});
        d.append({"noise", tr("Noise"), "Video Effects/Noise & Grain", true, false,
                  {{"amount", tr("Amount of Noise"), 10, 0, 100, 0.5, 1, " %"},
                   {"color", tr("Use Color Noise"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"directionalBlur", tr("Directional Blur"), "Video Effects/Blur & Sharpen", true, false,
                  {{"direction", tr("Direction"), 0, -360, 360, 0.5, 1, "°"},
                   {"length", tr("Blur Length"), 10, 0, 500, 0.5, 1, ""}}, {}});
        d.append({"vignette", tr("Vignette"), "Video Effects/Stylize", true, false,
                  {{"amount", tr("Amount"), -40, -100, 100, 0.5, 1, ""},
                   {"midpoint", tr("Midpoint"), 50, 0, 100, 0.5, 1, ""},
                   {"feather", tr("Feather"), 50, 0, 100, 0.5, 1, ""}}, {}});
        d.append({"ultraKey", tr("Ultra Key"), "Video Effects/Keying", true, false,
                  {{"tolerance", tr("Tolerance"), 30, 0, 100, 0.5, 1, " %"},
                   {"softness", tr("Softness"), 12, 0, 100, 0.5, 1, " %"},
                   {"spill", tr("Spill Suppression"), 50, 0, 100, 0.5, 1, " %"}},
                  {{"color", tr("Key Color"), "#00b140", "color"}}});
        d.append({"transform", tr("Transform"), "Video Effects/Distort", true, false,
                  {{"x", tr("Position X"), 0, -20000, 20000, 1, 1, ""},
                   {"y", tr("Position Y"), 0, -20000, 20000, 1, 1, ""},
                   {"scale", tr("Scale"), 100, 0, 2000, 1, 1, " %"},
                   {"rotation", tr("Rotation"), 0, -36000, 36000, 1, 1, "°"},
                   {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"unsharpMask", tr("Unsharp Mask"), "Video Effects/Blur & Sharpen", true, false,
                  {{"amount", tr("Amount"), 50, 0, 500, 1, 0, " %"},
                   {"radius", tr("Radius"), 1, 0.1, 250, 0.1, 1, ""},
                   {"threshold", tr("Threshold"), 0, 0, 255, 1, 0, ""}}, {}});
        d.append({"dropShadow", tr("Drop Shadow"), "Video Effects/Perspective", true, false,
                  {{"opacity", tr("Opacity"), 50, 0, 100, 0.5, 1, " %"},
                   {"direction", tr("Direction"), 135, -36000, 36000, 1, 1, "°"},
                   {"distance", tr("Distance"), 5, 0, 4000, 0.5, 1, ""},
                   {"softness", tr("Softness"), 0, 0, 1000, 0.5, 1, ""},
                   {"shadowOnly", tr("Shadow Only"), 0, 0, 1, 1, 0, "", {}, false}},
                  {{"color", tr("Shadow Color"), "#000000", "color"}}});
        // Track Matte Key: another video track's picture decides where this
        // clip shows. Matte counts video tracks from the bottom, 0 is none.
        d.append({"trackMatte", tr("Track Matte Key"), "Video Effects/Keying", true, false,
                  {{"matte", tr("Matte"), 0, 0, 12, 1, 0, "",
                    {tr("None"), tr("Video 1"), tr("Video 2"), tr("Video 3"), tr("Video 4"), tr("Video 5"), tr("Video 6"),
                     tr("Video 7"), tr("Video 8"), tr("Video 9"), tr("Video 10"), tr("Video 11"), tr("Video 12")}, false},
                   {"composite", tr("Composite Using"), 0, 0, 1, 1, 0, "", {tr("Matte Alpha"), tr("Matte Luma")}, false},
                   {"reverse", tr("Reverse"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        // Warp Stabilizer runs ffmpeg's vid.stab in the background (analysis,
        // then the stabilized render) and plays the result once it is ready.
        // I offer three of Premiere's four framings: vid.stab has no way to
        // crop without scaling back up, so "Stabilize, Crop" has no honest
        // equivalent here.
        d.append({"warpStabilizer", tr("Warp Stabilizer"), "Video Effects/Distort", true, false,
                  {{"result", tr("Result"), 0, 0, 1, 1, 0, "", {tr("Smooth Motion"), tr("No Motion")}, false},
                   {"smoothness", tr("Smoothness"), 50, 0, 1000, 1, 0, " %", {}, false},
                   {"framing", tr("Framing"), 1, 0, 2, 1, 0, "",
                    {tr("Stabilize Only"), tr("Stabilize, Crop, Auto-scale"), tr("Stabilize, Synthesize Edges")}, false},
                   {"scale", tr("Additional Scale"), 100, 50, 200, 1, 0, " %", {}, false}}, {}});
        d.append({"volume", tr("Volume"), "", false, true,
                  {{"bypass", tr("Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"level", tr("Level"), 0, -96, 15, 0.1, 1, " dB"}}, {}});
        d.append({"panner", tr("Panner"), "", false, true,
                  {{"pan", tr("Balance"), 0, -100, 100, 0.5, 1, ""}}, {}});
        d.append({"gain", tr("Amplify"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"gain", tr("Gain"), 6, -96, 30, 0.1, 1, " dB"}}, {}});
        d.append({"compressor", tr("Dynamics Processing"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"threshold", tr("Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"ratio", tr("Ratio"), 4, 1, 30, 0.1, 1, ":1"},
                   {"attack", tr("Attack"), 10, 0.1, 500, 0.5, 1, " ms"},
                   {"release", tr("Release"), 150, 1, 3000, 1, 0, " ms"},
                   {"makeup", tr("Makeup Gain"), 0, 0, 30, 0.1, 1, " dB"}}, {}});
        d.append({"multiband", tr("Multiband Compressor"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"low", tr("Low Crossover"), 120, 20, 1000, 1, 0, " Hz"},
                   {"mid", tr("Mid Crossover"), 1000, 200, 8000, 1, 0, " Hz"},
                   {"high", tr("High Crossover"), 5000, 1000, 18000, 1, 0, " Hz"},
                   {"thresh1", tr("Band 1 Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"gain1", tr("Band 1 Gain"), 0, -18, 18, 0.1, 1, " dB"},
                   {"ratio1", tr("Band 1 Ratio"), 2, 1, 30, 0.1, 1, ":1"},
                   {"attack1", tr("Band 1 Attack"), 1, 0, 500, 0.5, 1, " ms"},
                   {"release1", tr("Band 1 Release"), 100, 1, 5000, 1, 0, " ms"},
                   {"solo1", tr("Band 1 Solo"), 0, 0, 1, 1, 0, "", {}, false},
                   {"bypass1", tr("Band 1 Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"thresh2", tr("Band 2 Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"gain2", tr("Band 2 Gain"), 0, -18, 18, 0.1, 1, " dB"},
                   {"ratio2", tr("Band 2 Ratio"), 2, 1, 30, 0.1, 1, ":1"},
                   {"attack2", tr("Band 2 Attack"), 1, 0, 500, 0.5, 1, " ms"},
                   {"release2", tr("Band 2 Release"), 100, 1, 5000, 1, 0, " ms"},
                   {"solo2", tr("Band 2 Solo"), 0, 0, 1, 1, 0, "", {}, false},
                   {"bypass2", tr("Band 2 Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"thresh3", tr("Band 3 Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"gain3", tr("Band 3 Gain"), 0, -18, 18, 0.1, 1, " dB"},
                   {"ratio3", tr("Band 3 Ratio"), 2, 1, 30, 0.1, 1, ":1"},
                   {"attack3", tr("Band 3 Attack"), 1, 0, 500, 0.5, 1, " ms"},
                   {"release3", tr("Band 3 Release"), 100, 1, 5000, 1, 0, " ms"},
                   {"solo3", tr("Band 3 Solo"), 0, 0, 1, 1, 0, "", {}, false},
                   {"bypass3", tr("Band 3 Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"thresh4", tr("Band 4 Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"gain4", tr("Band 4 Gain"), 0, -18, 18, 0.1, 1, " dB"},
                   {"ratio4", tr("Band 4 Ratio"), 2, 1, 30, 0.1, 1, ":1"},
                   {"attack4", tr("Band 4 Attack"), 1, 0, 500, 0.5, 1, " ms"},
                   {"release4", tr("Band 4 Release"), 100, 1, 5000, 1, 0, " ms"},
                   {"solo4", tr("Band 4 Solo"), 0, 0, 1, 1, 0, "", {}, false},
                   {"bypass4", tr("Band 4 Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"output", tr("Output Gain"), 0, -18, 18, 0.1, 1, " dB"},
                   {"limitBypass", tr("Limiter Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"limitThresh", tr("Limiter Threshold"), -10, -30, 0, 0.1, 1, " dB"},
                   {"margin", tr("Margin"), -0.1, -12, 0, 0.1, 1, " dB"},
                   {"limitAttack", tr("Limiter Attack"), 5, 0, 100, 0.5, 1, " ms"},
                   {"limitRelease", tr("Limiter Release"), 500, 1, 5000, 1, 0, " ms"},
                   {"spectrumInput", tr("Spectrum on Input"), 0, 0, 1, 1, 0, "", {}, false},
                   {"brickwall", tr("Brickwall Limiter"), 1, 0, 1, 1, 0, "", {}, false},
                   {"link", tr("Link Band Controls"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"limiter", tr("Hard Limiter"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"ceiling", tr("Maximum Amplitude"), -1, -30, 0, 0.1, 1, " dB"},
                   {"inputBoost", tr("Input Boost"), 0, 0, 30, 0.1, 1, " dB"},
                   {"release", tr("Release Time"), 80, 1, 1000, 1, 0, " ms"}}, {}});
        d.append({"eq", tr("Simple Parametric EQ"), "Audio Effects/Filter and EQ", false, false,
                  {{"low", tr("Low Gain"), 0, -24, 24, 0.1, 1, " dB"},
                   {"lowFrequency", tr("Low Frequency"), 200, 20, 1000, 1, 0, " Hz"},
                   {"mid", tr("Mid Gain"), 0, -24, 24, 0.1, 1, " dB"},
                   {"midFrequency", tr("Mid Frequency"), 1000, 100, 10000, 5, 0, " Hz"},
                   {"midQ", tr("Mid Q"), 1, 0.1, 10, 0.05, 2, ""},
                   {"high", tr("High Gain"), 0, -24, 24, 0.1, 1, " dB"},
                   {"highFrequency", tr("High Frequency"), 5000, 1000, 20000, 10, 0, " Hz"}}, {}});
        d.append({"highpass", tr("Highpass"), "Audio Effects/Filter and EQ", false, false,
                  {{"cutoff", tr("Cutoff"), 120, 20, 5000, 1, 0, " Hz"}}, {}});
        d.append({"lowpass", tr("Lowpass"), "Audio Effects/Filter and EQ", false, false,
                  {{"cutoff", tr("Cutoff"), 8000, 200, 20000, 10, 0, " Hz"}}, {}});
        d.append({"reverb", tr("Studio Reverb"), "Audio Effects/Reverb", false, false,
                  {{"roomSize", tr("Room Size"), 50, 0, 100, 0.5, 1, " %"},
                   {"damping", tr("Damping"), 50, 0, 100, 0.5, 1, " %"},
                   {"width", tr("Width"), 100, 0, 100, 0.5, 1, " %"},
                   {"mix", tr("Mix"), 25, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"denoise", tr("DeNoise"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"amount", tr("Amount"), 40, 0, 100, 0.5, 0, " %"},
                   {"focus", tr("Processing Focus"), 0, 0, 4, 1, 0, "",
                    {tr("All Frequencies"), tr("Lower Frequencies"), tr("Middle Frequencies"), tr("Low and High Frequencies"), tr("Higher Frequencies")}, false},
                   {"noiseOnly", tr("Output Noise Only"), 0, 0, 1, 1, 0, "", {}, false},
                   {"gain", tr("Gain"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"dehummer", tr("DeHummer"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"frequency", tr("Frequency"), 1, 0, 1, 1, 0, "", {tr("50 Hz"), tr("60 Hz")}, false},
                   {"harmonics", tr("Harmonics"), 4, 1, 8, 1, 0, ""},
                   {"reduction", tr("Reduction"), 30, 0, 60, 0.5, 1, " dB"}}, {}});
        d.append({"declick", tr("Automatic Click Remover"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"sensitivity", tr("Sensitivity"), 50, 0, 100, 0.5, 0, ""}}, {}});
        d.append({"deesser", tr("DeEsser"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"threshold", tr("Threshold"), -30, -60, 0, 0.5, 1, " dB"},
                   {"frequency", tr("Center Frequency"), 6000, 3000, 12000, 50, 0, " Hz"},
                   {"reduction", tr("Max Reduction"), 12, 0, 30, 0.5, 1, " dB"}}, {}});
        d.append({"dereverb", tr("DeReverb"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"amount", tr("Amount"), 40, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"chorus", tr("Chorus/Flanger"), "Audio Effects/Modulation", false, false,
                  {{"mode", tr("Mode"), 0, 0, 1, 1, 0, "", {tr("Chorus"), tr("Flanger")}, false},
                   {"rate", tr("Speed"), 0.8, 0.05, 10, 0.05, 2, " Hz"},
                   {"depth", tr("Depth"), 50, 0, 100, 0.5, 0, " %"},
                   {"feedback", tr("Feedback"), 20, 0, 90, 0.5, 0, " %"},
                   {"mix", tr("Mix"), 50, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"stereo", tr("Stereo Expander"), "Audio Effects/Stereo Imagery", false, false,
                  {{"width", tr("Stereo Width"), 100, 0, 300, 1, 0, " %"},
                   {"center", tr("Center Channel Pan"), 0, -100, 100, 0.5, 0, ""}}, {}});
        d.append({"distortion", tr("Distortion"), "Audio Effects/Special", false, false,
                  {{"drive", tr("Drive"), 30, 0, 100, 0.5, 0, " %"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"pitch", tr("Pitch Shifter"), "Audio Effects/Time and Pitch", false, false,
                  {{"semitones", tr("Semitones"), 0, -12, 12, 1, 0, ""},
                   {"cents", tr("Cents"), 0, -100, 100, 1, 0, ""}}, {}});
        d.append({"delay", tr("Delay"), "Audio Effects/Delay and Echo", false, false,
                  {{"time", tr("Delay"), 250, 1, 2000, 1, 0, " ms"},
                   {"feedback", tr("Feedback"), 30, 0, 95, 0.5, 1, " %"},
                   {"mix", tr("Mix"), 30, 0, 100, 0.5, 1, " %"}}, {}});
        return d;
    }();
    return list;
}

bool isLayer(const QString &type)
{
    const EffectDef *def = find(type);
    return def && def->layer;
}

const EffectDef *find(const QString &type)
{
    for (const EffectDef &def : catalog())
        if (def.type == type)
            return &def;
    return nullptr;
}

Effect make(const QString &type)
{
    Effect effect;
    effect.type = type;
    if (const EffectDef *def = find(type)) {
        for (const ParamDef &p : def->params)
            effect.params.insert(p.key, Param{p.defaultValue, {}});
        for (const StringDef &s : def->strings)
            effect.strings.insert(s.key, s.defaultValue);
    }
    // Preferences > Graphics > Default font for new text.
    if (type == "text" && !graphicsOptions().defaultFont.isEmpty())
        effect.strings.insert("font", graphicsOptions().defaultFont);
    return effect;
}

GraphicsOptions &graphicsOptions()
{
    static GraphicsOptions options;
    return options;
}

QString shapeText(const QString &text)
{
    const GraphicsOptions &o = graphicsOptions();
    if (!o.smartQuotes && !o.hindiDigits)
        return text;
    QString out;
    out.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        // A quote opens after a space, a line break or an opening bracket.
        const bool opening = i == 0 || text[i - 1].isSpace() || QStringLiteral("([{").contains(text[i - 1]);
        if (o.smartQuotes && c == '"')
            out += opening ? QChar(0x201C) : QChar(0x201D);
        else if (o.smartQuotes && c == '\'')
            out += opening ? QChar(0x2018) : QChar(0x2019);
        else if (o.hindiDigits && c >= '0' && c <= '9')
            out += QChar(0x0660 + (c.unicode() - '0'));
        else
            out += c;
    }
    return out;
}

QVariantMap defForQml(const QString &type)
{
    const EffectDef *def = find(type);
    if (!def)
        return {};
    QVariantList params, strings;
    for (const ParamDef &p : def->params)
        params.append(QVariantMap{{"key", p.key}, {"label", p.label}, {"defaultValue", p.defaultValue}, {"min", p.min},
                                  {"max", p.max}, {"step", p.step}, {"decimals", p.decimals}, {"suffix", p.suffix},
                                  {"choices", p.choices}, {"animatable", p.animatable}});
    for (const StringDef &s : def->strings)
        strings.append(QVariantMap{{"key", s.key}, {"label", s.label}, {"defaultValue", s.defaultValue},
                                   {"kind", s.kind}, {"choices", s.choices}});
    return {{"type", def->type}, {"name", def->name}, {"category", def->category}, {"video", def->video},
            {"intrinsic", def->intrinsic}, {"layer", def->layer}, {"params", params}, {"strings", strings}};
}

QVariantList catalogForQml()
{
    QVariantList list;
    for (const EffectDef &def : catalog())
        if (!def.intrinsic && !def.layer)
            list.append(defForQml(def.type));
    for (const bool video : {true, false})
        for (const QString &type : transitionTypes(video))
            list.append(QVariantMap{{"type", type}, {"name", transitionName(type)}, {"video", video},
                                    {"transition", true},
                                    {"category", transitionCategory(type)}});
    return list;
}

QStringList transitionTypes(bool video)
{
    return video ? QStringList{"dissolve", "additive", "film", "dipBlack", "dipWhite", "wipe", "wipeLeft", "wipeUp",
                               "wipeDown", "barnDoors", "clockWipe", "irisRound", "irisBox", "push", "slide", "crossZoom",
                               "pagePeel", "morphCut"}
                 : QStringList{"crossfade", "constantPower", "exponential"};
}

QString transitionCategory(const QString &type)
{
    if (type.startsWith("wipe") || type == "barnDoors" || type == "clockWipe") return QStringLiteral("Video Transitions/Wipe");
    if (type == "crossZoom") return QStringLiteral("Video Transitions/Zoom");
    if (type == "pagePeel") return QStringLiteral("Video Transitions/Page Peel");
    if (type == "irisRound" || type == "irisBox") return QStringLiteral("Video Transitions/Iris");
    if (type == "push" || type == "slide") return QStringLiteral("Video Transitions/Slide");
    if (type == "crossfade" || type == "constantPower" || type == "exponential") return QStringLiteral("Audio Transitions/Crossfade");
    return QStringLiteral("Video Transitions/Dissolve");
}

QString transitionName(const QString &type)
{
    if (type == "dipBlack") return tr("Dip to Black");
    if (type == "dipWhite") return tr("Dip to White");
    if (type == "wipe") return tr("Wipe");
    if (type == "additive") return tr("Additive Dissolve");
    if (type == "film") return tr("Film Dissolve");
    if (type == "barnDoors") return tr("Barn Doors");
    if (type == "irisRound") return tr("Iris Round");
    if (type == "irisBox") return tr("Iris Box");
    if (type == "push") return tr("Push");
    if (type == "slide") return tr("Slide");
    if (type == "constantPower") return tr("Constant Power");
    if (type == "exponential") return tr("Exponential Fade");
    if (type == "wipeLeft") return tr("Wipe Left");
    if (type == "wipeUp") return tr("Wipe Up");
    if (type == "wipeDown") return tr("Wipe Down");
    if (type == "clockWipe") return tr("Clock Wipe");
    if (type == "crossZoom") return tr("Cross Zoom");
    if (type == "crossfade") return tr("Constant Gain");
    if (type == "pagePeel") return tr("Page Peel");
    if (type == "morphCut") return tr("Morph Cut");
    return tr("Cross Dissolve");
}

}
