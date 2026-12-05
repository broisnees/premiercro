#include "layerfx.h"

#include "bgremove.h"
#include "generators.h"
#include "colorlut.h"
#include "compositor.h"
#include "effects.h"
#include "maskshape.h"
#include "parallel.h"
#include "timelinestate.h"

#include <QColor>
#include <QDataStream>
#include <QIODevice>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <vector>

namespace layerfx {

namespace {

enum Kind {
    CornerPin = 1, Basic3D, Magnify, Offset, Spherize, Twirl, WaveWarp, Turbulent, Ramp, FourColor, LensFlare,
    Lightning, AlphaAdjust, ColorKey, LumaKey, Lighting, CameraBlur, Flicker, VrBlur, VrChroma, VrGradients,
    VrDenoise, VrGlitch, VrFractal, VrGlow, VrPlaneToSphere, VrRotate, VrSharpen, RollingShutter, VrView,
    MatteCut, MatteUnder, // Remove Background (bgremove.cpp)
    GlowBlur, Glow, Particles,
    ColorAdjust
};

// ---- A little GLSL in C++, so apply() reads like layerfx.frag ----------------

struct V2 { float x = 0, y = 0; };
struct V3 { float x = 0, y = 0, z = 0; };
struct V4 { float x = 0, y = 0, z = 0, w = 0; V3 rgb() const { return {x, y, z}; } };

inline V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
inline V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
inline V2 operator*(V2 a, V2 b) { return {a.x * b.x, a.y * b.y}; }
inline V2 operator/(V2 a, V2 b) { return {a.x / b.x, a.y / b.y}; }
inline V2 operator*(V2 a, float s) { return {a.x * s, a.y * s}; }
inline V2 operator/(V2 a, float s) { return {a.x / s, a.y / s}; }
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, V3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline V3 operator/(V3 a, float s) { return {a.x / s, a.y / s, a.z / s}; }
inline V3 operator+(V3 a, float s) { return {a.x + s, a.y + s, a.z + s}; }
inline V4 operator+(V4 a, V4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
inline V4 operator-(V4 a, V4 b) { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
inline V4 operator*(V4 a, float s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
inline V4 operator/(V4 a, float s) { return {a.x / s, a.y / s, a.z / s, a.w / s}; }
inline V4 v4(V3 c, float a) { return {c.x, c.y, c.z, a}; }

inline float fract(float x) { return x - std::floor(x); }
inline V2 fract(V2 v) { return {fract(v.x), fract(v.y)}; }
inline V3 fract(V3 v) { return {fract(v.x), fract(v.y), fract(v.z)}; }
inline V2 floor(V2 v) { return {std::floor(v.x), std::floor(v.y)}; }
inline V3 floor(V3 v) { return {std::floor(v.x), std::floor(v.y), std::floor(v.z)}; }
inline float clampf(float x, float a, float b) { return std::min(std::max(x, a), b); }
inline V3 clamp(V3 v, float a, float b) { return {clampf(v.x, a, b), clampf(v.y, a, b), clampf(v.z, a, b)}; }
inline V2 clamp(V2 v, V2 a, V2 b) { return {clampf(v.x, a.x, b.x), clampf(v.y, a.y, b.y)}; }
inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline V3 mix(V3 a, V3 b, float t) { return a + (b - a) * t; }
inline V4 mix(V4 a, V4 b, float t) { return a + (b - a) * t; }
inline V3 mix(V3 a, V3 b, V3 t) { return a + (b - a) * t; }
inline float dot(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(V2 v) { return std::sqrt(dot(v, v)); }
inline float length(V3 v) { return std::sqrt(dot(v, v)); }
inline float distance(V3 a, V3 b) { return length(a - b); }
inline float smoothstep(float a, float b, float x)
{
    const float t = clampf((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}
inline float step(float edge, float x) { return x < edge ? 0.0f : 1.0f; }
inline V3 vmin(V3 a, V3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
inline V3 vmax(V3 a, V3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
inline V3 vabs(V3 a) { return {std::abs(a.x), std::abs(a.y), std::abs(a.z)}; }
inline V3 splat(float s) { return {s, s, s}; }

constexpr float PI = 3.14159265358979f;

struct Img {
    int w = 0, h = 0;
    std::vector<V4> px;
    // texture() with a linear, clamp-to-edge sampler.
    V4 sample(V2 q) const
    {
        const float tx = q.x * w - 0.5f, ty = q.y * h - 0.5f;
        const float fx0 = std::floor(tx), fy0 = std::floor(ty);
        const float fx = tx - fx0, fy = ty - fy0;
        const int x0 = std::clamp(int(fx0), 0, w - 1), x1 = std::clamp(int(fx0) + 1, 0, w - 1);
        const int y0 = std::clamp(int(fy0), 0, h - 1), y1 = std::clamp(int(fy0) + 1, 0, h - 1);
        const V4 a = px[size_t(y0) * w + x0], b = px[size_t(y0) * w + x1];
        const V4 c = px[size_t(y1) * w + x0], d = px[size_t(y1) * w + x1];
        return mix(mix(a, b, fx), mix(c, d, fx), fy);
    }
};

Img toImg(const QImage &image)
{
    // ARGB32 premultiplied (what the layers mostly are) reads as it is.
    const bool argb = image.format() == QImage::Format_ARGB32_Premultiplied;
    const QImage in = argb ? image : image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    Img img;
    img.w = in.width();
    img.h = in.height();
    img.px.resize(size_t(img.w) * img.h);
    parallelFor(img.h, qint64(img.w) * img.h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            if (argb) {
                const QRgb *s = reinterpret_cast<const QRgb *>(in.constScanLine(y));
                for (int x = 0; x < img.w; ++x)
                    img.px[size_t(y) * img.w + x] = {qRed(s[x]) / 255.0f, qGreen(s[x]) / 255.0f, qBlue(s[x]) / 255.0f, qAlpha(s[x]) / 255.0f};
                continue;
            }
            const uchar *s = in.constScanLine(y);
            for (int x = 0; x < img.w; ++x, s += 4)
                img.px[size_t(y) * img.w + x] = {s[0] / 255.0f, s[1] / 255.0f, s[2] / 255.0f, s[3] / 255.0f};
        }
    });
    return img;
}

QImage fromImg(const Img &img)
{
    QImage out(img.w, img.h, QImage::Format_RGBA8888_Premultiplied);
    uchar *bits = out.bits();
    const qsizetype stride = out.bytesPerLine();
    parallelFor(img.h, qint64(img.w) * img.h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            uchar *d = bits + y * stride;
            for (int x = 0; x < img.w; ++x, d += 4) {
                const V4 c = img.px[size_t(y) * img.w + x];
                const float a = clampf(c.w, 0, 1);
                d[0] = uchar(clampf(c.x, 0, a) * 255 + 0.5f);
                d[1] = uchar(clampf(c.y, 0, a) * 255 + 0.5f);
                d[2] = uchar(clampf(c.z, 0, a) * 255 + 0.5f);
                d[3] = uchar(a * 255 + 0.5f);
            }
        }
    });
    return out;
}

inline V3 straight(V4 c) { return c.w > 0 ? c.rgb() / c.w : V3{}; }
inline float luma(V3 c) { return dot(c, {0.2126f, 0.7152f, 0.0722f}); }

float hash13(V3 p3)
{
    p3 = fract(p3 * 0.1031f);
    p3 = p3 + dot(p3, V3{p3.z, p3.y, p3.x} + 31.32f);
    return fract((p3.x + p3.y) * p3.z);
}
float noise3(V3 x)
{
    const V3 i = floor(x);
    V3 f = fract(x);
    f = f * f * (splat(3) - f * 2.0f);
    auto h = [&](float a, float b, float c) { return hash13(i + V3{a, b, c}); };
    const float a = mix(h(0, 0, 0), h(1, 0, 0), f.x), b = mix(h(0, 1, 0), h(1, 1, 0), f.x);
    const float c = mix(h(0, 0, 1), h(1, 0, 1), f.x), d = mix(h(0, 1, 1), h(1, 1, 1), f.x);
    return mix(mix(a, b, f.y), mix(c, d, f.y), f.z);
}
float fbm(V3 x, float octaves)
{
    float sum = 0, norm = 0, amp = 0.5f;
    for (int i = 0; i < 10; ++i) {
        const float w = clampf(octaves - float(i), 0, 1);
        if (w <= 0)
            break;
        sum += amp * w * noise3(x);
        norm += amp * w;
        x = x * 2.0f + V3{17.13f, 31.71f, 7.37f};
        amp *= 0.5f;
    }
    return norm > 0 ? sum / norm : 0.5f;
}

float hardF(float b, float s) { return s <= 0.5f ? 2 * b * s : 1 - 2 * (1 - b) * (1 - s); }
float softF(float b, float s) { return s <= 0.5f ? b - (1 - 2 * s) * b * (1 - b) : b + (2 * s - 1) * (std::sqrt(b) - b); }
float dodgeF(float b, float s) { return b <= 0 ? 0 : (s >= 1 ? 1 : std::min(1.0f, b / (1 - s))); }
float burnF(float b, float s) { return b >= 1 ? 1 : (s <= 0 ? 0 : 1 - std::min(1.0f, (1 - b) / s)); }
V3 blendFx(int m, V3 b, V3 s)
{
    b = clamp(b, 0, 1);
    s = clamp(s, 0, 1);
    auto each = [&](float (*f)(float, float), bool swap) {
        return swap ? V3{f(s.x, b.x), f(s.y, b.y), f(s.z, b.z)} : V3{f(b.x, s.x), f(b.y, s.y), f(b.z, s.z)};
    };
    switch (m) {
    case 2: return vmin(b + s, splat(1));
    case 3: return b * s;
    case 4: return b + s - b * s;
    case 5: return each(hardF, true);
    case 6: return each(softF, false);
    case 7: return each(hardF, false);
    case 8: return each(dodgeF, false);
    case 9: return each(burnF, false);
    case 10: return vmin(b, s);
    case 11: return vmax(b, s);
    case 12: return vabs(b - s);
    case 13: return b + s - b * s * 2.0f;
    default: return s;
    }
}

float waveShape(int type, float t)
{
    const float f = fract(t);
    if (type == 1) return f < 0.5f ? 1.0f : -1.0f;
    if (type == 2) return 1 - 4 * std::abs(fract(t + 0.25f) - 0.5f);
    if (type == 3) return 2 * f - 1;
    if (type == 4 || type == 5 || type == 6) {
        const float x = fract(f * 2) * 2 - 1;
        const float arc = std::sqrt(std::max(0.0f, 1 - x * x));
        if (type == 4) return f < 0.5f ? arc : -arc;
        if (type == 5) return arc * 2 - 1;
        return 1 - arc * 2;
    }
    if (type == 7) return hash13({std::floor(t * 4), 3.7f, 1.3f}) * 2 - 1;
    if (type == 8) {
        const float i = std::floor(t * 4);
        float g = fract(t * 4);
        g = g * g * (3 - 2 * g);
        return mix(hash13({i, 3.7f, 1.3f}), hash13({i + 1, 3.7f, 1.3f}), g) * 2 - 1;
    }
    return std::sin(t * 2 * PI);
}

float pinning(int pin, V2 uv)
{
    const float reach = 0.15f;
    const float l = smoothstep(0, reach, uv.x), r = smoothstep(0, reach, 1 - uv.x);
    const float t = smoothstep(0, reach, uv.y), b = smoothstep(0, reach, 1 - uv.y);
    switch (pin) {
    case 1: return l * r * t * b;
    case 2: return smoothstep(0, 0.5f, length(uv - V2{0.5f, 0.5f}));
    case 3: return l;
    case 4: return t;
    case 5: return r;
    case 6: return b;
    case 7: return t * b;
    case 8: return l * r;
    default: return 1;
    }
}

V3 dirOf(V2 local)
{
    const float lon = (local.x - 0.5f) * 2 * PI, lat = (0.5f - local.y) * PI;
    return {std::cos(lat) * std::sin(lon), std::sin(lat), std::cos(lat) * std::cos(lon)};
}
V2 localOf(V3 d)
{
    const float lon = std::atan2(d.x, d.z), lat = std::asin(clampf(d.y, -1, 1));
    return {lon / (2 * PI) + 0.5f, 0.5f - lat / PI};
}

// Hue, saturation and value of a straight color, each 0..1 (hsvOf() in
// layerfx.frag).
V3 hsvOf(V3 c)
{
    const float mx = std::max(c.x, std::max(c.y, c.z)), mn = std::min(c.x, std::min(c.y, c.z)), d = mx - mn;
    float h = 0;
    if (d > 1e-6f) {
        if (mx == c.x)
            h = (c.y - c.z) / d;
        else if (mx == c.y)
            h = (c.z - c.x) / d + 2;
        else
            h = (c.x - c.y) / d + 4;
        h = h / 6;
        if (h < 0)
            h += 1;
    }
    return {h, mx > 0 ? d / mx : 0.0f, mx};
}

// An HSL (kind 1) or Luminance (kind 2) mask's key on a straight color:
// b is hue center, half width, saturation min and max; c luminance min and
// max and softness, all 0..1.
float rangeKey(V3 col, int kind, V4 b, V4 c)
{
    const float soft = std::max(c.z, 0.001f);
    const float y = clampf(luma(col), 0, 1);
    float k = smoothstep(c.x - soft, c.x, y) * (1 - smoothstep(c.y, c.y + soft, y));
    if (kind == 1) {
        const V3 hsv = hsvOf(clamp(col, 0, 1));
        float d = std::abs(hsv.x - b.x);
        d = std::min(d, 1 - d);
        k *= 1 - smoothstep(b.y, b.y + soft * 0.5f, d);
        k *= smoothstep(b.z - soft, b.z, hsv.y) * (1 - smoothstep(b.w, b.w + soft, hsv.y));
    }
    return k;
}

// One pass over the whole picture, the CPU twin of layerfx.frag's main().
struct Runner {
    const Pass &pass;
    const Img &in;
    const Img *overlay;
    const float *p;
    float aspect;
    V2 texel;
    const Img *before; // the picture as it came into the pass before (Glow's second pass)
    // ColorAdjust's shape masks, one to a channel (channelCoverage()).
    const QImage *cover = nullptr;

    V4 src(V2 q) const { return in.sample(q); }
    V2 pv(int i) const { return {p[i * 4], p[i * 4 + 1]}; }
    V3 pc(int i) const { return {p[i * 4], p[i * 4 + 1], p[i * 4 + 2]}; }
    float pf(int i, int c) const { return p[i * 4 + c]; }

    V4 homography(V2 uv, V2 &q) const
    {
        const float sx = p[0] * uv.x + p[1] * uv.y + p[2];
        const float sy = p[4] * uv.x + p[5] * uv.y + p[6];
        const float sz = p[8] * uv.x + p[9] * uv.y + p[10];
        if (sz <= 1e-6f) {
            q = {-1, -1};
            return {};
        }
        q = {sx / sz, sy / sz};
        const V2 inside = V2{std::min(q.x, 1 - q.x), std::min(q.y, 1 - q.y)} / V2{std::max(texel.x, 1e-6f), std::max(texel.y, 1e-6f)};
        const float edge = clampf(std::min(inside.x, inside.y) + 0.5f, 0, 1);
        return edge > 0 ? src(clamp(q, {0, 0}, {1, 1})) * edge : V4{};
    }

    void eyeOf(V2 uv, int layout, V2 &org, V2 &size) const
    {
        org = {0, 0};
        size = {1, 1};
        if (layout == 1) {
            size = {1, 0.5f};
            org = {0, uv.y < 0.5f ? 0.0f : 0.5f};
        } else if (layout == 2) {
            size = {0.5f, 1};
            org = {uv.x < 0.5f ? 0.0f : 0.5f, 0};
        }
    }
    V4 vrSample(V2 local, V2 org, V2 size) const
    {
        if (local.y < 0) { local.y = -local.y; local.x += 0.5f; }
        if (local.y > 1) { local.y = 2 - local.y; local.x += 0.5f; }
        local.x = fract(local.x);
        const V2 half = texel * 0.5f / size;
        local = clamp(local, half, V2{1, 1} - half);
        return src(org + local * size);
    }
    V4 vrDisk(V2 local, V2 org, V2 size, float radius) const
    {
        const float stretch = 1 / std::max(std::cos((0.5f - local.y) * PI), 0.05f);
        V4 sum = vrSample(local, org, size);
        float total = 1;
        for (int i = 0; i < 48; ++i) {
            const float r = std::sqrt((float(i) + 0.5f) / 48) * radius;
            const float a = float(i) * 2.39996323f;
            const V2 o = V2{std::cos(a) * stretch * 0.5f, std::sin(a)} * r;
            const float w = std::exp(-2 * (r * r) / std::max(radius * radius, 1e-8f));
            sum = sum + vrSample(local + o, org, size) * w;
            total += w;
        }
        return sum / total;
    }

    // Glow's first pass reads what glows: the channels above the threshold
    // (or the alpha above it), with how much glows in alpha.
    V4 glowSource(V4 c) const
    {
        const float threshold = pf(1, 0), range = std::max(1 - threshold, 1e-3f);
        const V3 s = straight(c);
        if (pf(0, 3) > 0.5f) {
            const float k = clampf((c.w - threshold) / range, 0, 1);
            return v4(s * k, k);
        }
        const V3 b = vmax(s - splat(threshold), V3{}) / range * c.w;
        return v4(b, std::max({b.x, b.y, b.z}));
    }

    V4 run(V2 uv) const
    {
        const int kind = pass.kind;
        const V2 P{uv.x * aspect, uv.y};
        const V4 here = src(uv);
        V4 outc = here;

        if (kind == CornerPin || kind == Basic3D) {
            V2 q;
            outc = homography(uv, q);
            if (kind == Basic3D && outc.w > 0) {
                if (pf(3, 0) > 0.5f) {
                    const float d = length((q - V2{pf(3, 2), pf(3, 3)}) * V2{aspect, 1});
                    const float s = pf(3, 1) * std::exp(-d * d / 0.08f) * outc.w;
                    outc = outc + V4{s, s, s, 0};
                }
                if (pf(4, 0) > 0.5f) {
                    const V2 inside = V2{std::min(q.x, 1 - q.x), std::min(q.y, 1 - q.y)} / V2{std::max(texel.x, 1e-6f), std::max(texel.y, 1e-6f)};
                    if (std::min(inside.x, inside.y) < 2)
                        outc = {1, 1, 1, 1};
                }
            }
        } else if (kind == Magnify) {
            const V2 c = pv(0);
            const V2 d{(uv.x - c.x) * aspect, uv.y - c.y};
            const float dist = pf(0, 3) > 0.5f ? std::max(std::abs(d.x), std::abs(d.y)) : length(d);
            const float radius = pf(1, 0), feather = std::max(pf(1, 1), 1e-5f);
            const float inside = 1 - smoothstep(radius - feather, radius, dist);
            if (inside > 0) {
                const float mag = std::max(pf(0, 2), 0.01f);
                const V2 q = c + (uv - c) / mag;
                V4 m = src(q);
                const int scaling = int(pf(1, 3) + 0.5f);
                if (scaling == 1) {
                    const V2 t = texel / mag;
                    m = (m * 2 + src(q + V2{t.x, 0}) + src(q - V2{t.x, 0}) + src(q + V2{0, t.y}) + src(q - V2{0, t.y})) / 6;
                } else if (scaling == 2) {
                    const V2 cell = floor(uv / texel);
                    const V2 j = V2{hash13({cell.x, cell.y, 1}), hash13({cell.x, cell.y, 2})} - V2{0.5f, 0.5f};
                    m = src(q + j * texel * pf(0, 2));
                }
                const int mode = int(pf(2, 0) + 0.5f);
                const V3 mixed = mode == 0 ? straight(m) : blendFx(mode, straight(here), straight(m));
                const float a = mode == 0 ? m.w : here.w;
                outc = mix(here, v4(mixed * a, a), inside * pf(1, 2));
            }
        } else if (kind == Offset) {
            const V4 shifted = src(fract(uv - pv(0)));
            outc = mix(shifted, here, pf(0, 2));
        } else if (kind == Spherize) {
            V2 d{(uv.x - pf(0, 0)) * aspect, uv.y - pf(0, 1)};
            const float r = length(d), R = pf(0, 2);
            if (R > 0 && r < R && r > 0) {
                const float rs = R * std::asin(r / R) * 2 / PI;
                d = d * (rs / r);
                outc = src(pv(0) + V2{d.x / aspect, d.y});
            }
        } else if (kind == Twirl) {
            V2 d{(uv.x - pf(0, 0)) * aspect, uv.y - pf(0, 1)};
            const float r = length(d), R = pf(0, 2);
            if (R > 0 && r < R) {
                const float k = 1 - r / R;
                const float a = -pf(0, 3) * k * k;
                d = {d.x * std::cos(a) - d.y * std::sin(a), d.x * std::sin(a) + d.y * std::cos(a)};
                outc = src(pv(0) + V2{d.x / aspect, d.y});
            }
        } else if (kind == WaveWarp) {
            const V2 dir{std::sin(pf(0, 3)), -std::cos(pf(0, 3))};
            const V2 across{-dir.y, dir.x};
            const int samples = std::max(1, int(pf(1, 2) + 0.5f));
            outc = {};
            for (int i = 0; i < std::min(samples, 4); ++i) {
                V2 o = samples <= 1 ? V2{} : V2{i == 0 || i == 3 ? -0.25f : 0.25f, i < 2 ? -0.25f : 0.25f};
                if (samples == 2)
                    o = i == 0 ? V2{-0.25f, -0.25f} : V2{0.25f, 0.25f};
                const V2 at = uv + o * texel;
                const V2 Q{at.x * aspect, at.y};
                float offset = pf(0, 1) * waveShape(int(pf(0, 0) + 0.5f), dot(Q, dir) / std::max(pf(0, 2), 1e-4f) - pf(1, 0) / (2 * PI));
                offset *= pinning(int(pf(1, 1) + 0.5f), at);
                const V2 q = Q - across * offset;
                outc = outc + src({q.x / aspect, q.y});
            }
            outc = outc / float(std::min(samples, 4));
        } else if (kind == Turbulent) {
            const int type = int(pf(0, 0) + 0.5f);
            const float size = std::max(pf(0, 2), 1e-4f);
            float octaves = pf(0, 3);
            if (type == 3 || type == 4 || type == 5)
                octaves = std::max(1.0f, octaves - 1);
            const V2 base = (P - pv(1)) / size;
            const float z = pf(1, 2), cycle = pf(2, 2);
            const V3 seed{pf(1, 3) * 13.7f, pf(1, 3) * 7.3f, 0};
            const bool cycling = pf(2, 1) > 0.5f;
            const float t = cycling ? fract(z / std::max(cycle, 1e-4f)) : 0.0f;
            const float zz = cycling ? t * cycle : z;
            const float zz2 = zz - cycle;
            const float e = 0.02f;
            auto at = [&](V2 b, float w) { return V3{b.x, b.y, w} + seed; };
            V2 disp;
            if (type == 0 || type == 3 || type == 8 || type == 6 || type == 7) {
                const V2 shift{5.2f, 1.3f};
                float nx = fbm(at(base, zz), octaves) * 2 - 1;
                float ny = fbm(at(base + shift, zz), octaves) * 2 - 1;
                if (cycling) {
                    nx = mix(nx, fbm(at(base, zz2), octaves) * 2 - 1, t);
                    ny = mix(ny, fbm(at(base + shift, zz2), octaves) * 2 - 1, t);
                }
                disp = type == 6 ? V2{0, ny} : type == 7 ? V2{nx, 0} : type == 8 ? V2{nx, nx} : V2{nx, ny};
            } else {
                const float n0 = fbm(at(base, zz), octaves);
                const float gx = fbm(at(base + V2{e, 0}, zz), octaves) - n0;
                const float gy = fbm(at(base + V2{0, e}, zz), octaves) - n0;
                const V2 g = V2{gx, gy} / e * 0.25f;
                disp = (type == 2 || type == 5) ? V2{-g.y, g.x} : g;
            }
            disp = disp * (pf(0, 1) * pinning(int(pf(2, 0) + 0.5f), uv));
            const V2 q = P + disp;
            outc = src({q.x / aspect, q.y});
            if (pf(2, 3) > 0.5f) {
                const V2 c{q.x / aspect, q.y};
                outc = (src(c + V2{-0.25f, -0.25f} * texel) + src(c + V2{0.25f, -0.25f} * texel)
                        + src(c + V2{-0.25f, 0.25f} * texel) + src(c + V2{0.25f, 0.25f} * texel)) * 0.25f;
            }
        } else if (kind == Ramp) {
            const V2 S{pf(0, 0), pf(0, 1)}, E{pf(0, 2), pf(0, 3)};
            const V2 se = E - S;
            float t = pf(1, 3) > 0.5f ? length(P - S) / std::max(length(se), 1e-5f) : dot(P - S, se) / std::max(dot(se, se), 1e-8f);
            t = clampf(t, 0, 1);
            V3 ramp = mix(pc(1), pc(2), t);
            if (pf(2, 3) > 0) {
                const V2 cell = floor(uv / texel);
                ramp = ramp + (hash13({cell.x, cell.y, 5}) - 0.5f) * pf(2, 3);
            }
            ramp = clamp(ramp, 0, 1);
            outc = mix(v4(ramp, 1), here, pf(3, 0));
        } else if (kind == FourColor) {
            V3 sum;
            float total = 0;
            const float k = pf(8, 0);
            for (int i = 0; i < 4; ++i) {
                const float d = std::max(length(P - pv(i)), 1e-4f);
                const float w = std::pow(d, -k);
                sum = sum + pc(4 + i) * w;
                total += w;
            }
            V3 g = sum / total;
            if (pf(8, 1) > 0) {
                const V2 cell = floor(uv / texel);
                g = g + (hash13({cell.x, cell.y, 9}) - 0.5f) * pf(8, 1);
            }
            g = clamp(g, 0, 1);
            const int mode = int(pf(8, 3) + 0.5f);
            const V3 c = mode == 0 ? g : blendFx(mode, straight(here), g);
            const float a = mode == 0 ? 1.0f : here.w;
            outc = mix(here, v4(c * a, a), pf(8, 2));
        } else if (kind == LensFlare) {
            const V2 c = pv(0);
            const float bright = pf(0, 2);
            const int lens = int(pf(0, 3) + 0.5f);
            const V2 d = P - c;
            const float r = length(d);
            const float core = std::exp(-r * r / (0.0012f * (lens == 1 ? 0.6f : 1.0f)));
            const float glow = std::exp(-r / (lens == 2 ? 0.09f : 0.06f)) * 0.6f;
            const float ang = std::atan2(d.y, d.x);
            const float streaks = std::pow(std::abs(std::cos(ang * (lens == 1 ? 3.0f : 6.0f))), 40.0f) * std::exp(-r / 0.12f) * 0.5f;
            const float ringD = (r - (lens == 2 ? 0.2f : 0.16f)) / 0.012f;
            const float ring = std::exp(-ringD * ringD) * 0.12f;
            V3 flare = V3{1, 0.95f, 0.85f} * (core + glow + streaks) + V3{0.6f, 0.8f, 1} * ring;
            const V2 center{aspect * 0.5f, 0.5f};
            const V2 axis = center - c;
            static const V3 tints[6] = {{0.4f, 0.6f, 1}, {0.5f, 1, 0.6f}, {1, 0.6f, 0.3f}, {0.7f, 0.5f, 1}, {1, 0.9f, 0.5f}, {0.4f, 0.9f, 1}};
            for (int i = 0; i < 6; ++i) {
                const float at = lens == 1 ? 0.4f + float(i) * 0.32f : lens == 2 ? 0.55f + float(i) * 0.27f : 0.3f + float(i) * 0.35f;
                const float size = (lens == 2 ? 0.035f : 0.025f) + 0.02f * fract(float(i) * 0.618f);
                const V2 g = c + axis * (at * 2);
                const float gd = length(P - g);
                const float ghost = smoothstep(size, size * 0.7f, gd) * 0.12f;
                flare = flare + tints[i] * ghost;
            }
            flare = flare * (bright * (1 - pf(1, 0)));
            const V3 base = straight(here);
            outc = v4(clamp(base + flare, 0, 1) * here.w, here.w);
        } else if (kind == Lightning) {
            const V4 bolt = overlay ? overlay->sample(uv) : V4{};
            const int mode = int(pf(0, 0) + 0.5f);
            if (mode == 1)
                outc = v4(vmin(here.rgb() + bolt.rgb(), splat(here.w)), here.w);
            else if (mode == 2)
                outc = {here.x + bolt.x - here.x * bolt.x, here.y + bolt.y - here.y * bolt.y, here.z + bolt.z - here.z * bolt.z,
                        here.w + bolt.w - here.w * bolt.w};
            else
                outc = bolt + here * (1 - bolt.w);
        } else if (kind == AlphaAdjust) {
            V3 c = straight(here);
            float a = pf(0, 1) > 0.5f ? 1.0f : here.w;
            if (pf(0, 2) > 0.5f)
                a = 1 - a;
            a *= pf(0, 0);
            if (pf(0, 3) > 0.5f)
                c = splat(1);
            outc = v4(c * a, a);
        } else if (kind == ColorKey) {
            const float thin = pf(1, 0), feather = pf(1, 1);
            const V3 key = pc(0);
            const float tol = pf(0, 3);
            auto keyed = [&](V2 at) { return step(tol, distance(straight(src(at)), key)); };
            float sum = 0, total = 0;
            for (int j = -2; j <= 2; ++j)
                for (int i = -2; i <= 2; ++i) {
                    const V2 o = V2{float(i), float(j)} * (0.5f * feather) * texel;
                    if (feather <= 0 && (i != 0 || j != 0))
                        continue;
                    const V2 at = uv + o;
                    float k = keyed(at);
                    if (thin != 0) {
                        const V2 t = texel * std::abs(thin);
                        const float k1 = keyed(at + V2{t.x, 0}), k2 = keyed(at - V2{t.x, 0});
                        const float k3 = keyed(at + V2{0, t.y}), k4 = keyed(at - V2{0, t.y});
                        k = thin > 0 ? std::min({k, k1, k2, k3, k4}) : std::max({k, k1, k2, k3, k4});
                    }
                    sum += k;
                    total += 1;
                }
            outc = here * (sum / total);
        } else if (kind == LumaKey) {
            const float l = luma(straight(here));
            float k = smoothstep(pf(0, 0), pf(0, 0) + std::max(pf(0, 1), 1e-4f), l);
            if (pf(0, 0) <= 0)
                k = 1;
            outc = here * k;
        } else if (kind == Lighting) {
            const V3 c = straight(here);
            V3 light = pc(1) * pf(0, 0);
            V3 spec;
            // Bump: the input's channel as a height field; its slope tilts
            // the surface toward or away from each light.
            V3 normal{0, 0, 1};
            if (pf(17, 0) > 0.5f && overlay) {
                const int channel = int(pf(17, 1) + 0.5f);
                auto height = [&](V2 q) {
                    const V4 s = overlay->sample(q);
                    const V3 st = straight(s);
                    float h = channel == 0 ? st.x : channel == 1 ? st.y : channel == 2 ? st.z : channel == 3 ? s.w : luma(st);
                    if (channel != 3)
                        h *= s.w;
                    return pf(17, 3) > 0.5f ? h : 1 - h;
                };
                const float dx = height(uv + V2{texel.x, 0}) - height(uv - V2{texel.x, 0});
                const float dy = height(uv + V2{0, texel.y}) - height(uv - V2{0, texel.y});
                const float k = pf(17, 2) * 4;
                const V3 n{-dx * k, -dy * k, 1};
                normal = n / length(n);
            }
            for (int i = 0; i < 5; ++i) {
                const int a = 2 + 3 * i, b = 3 + 3 * i;
                const V3 color = pc(4 + 3 * i);
                const int type = int(pf(a, 0) + 0.5f);
                if (type == 0)
                    continue;
                float f = 1;
                const V2 center{pf(a, 1), pf(a, 2)};
                // Where the light comes from, for the bump's shading: a
                // directional light along its angle, the others from their
                // center, all a little above the picture.
                const float an = pf(b, 2);
                V3 L = type == 1 ? V3{-std::cos(an), -std::sin(an), 1} : V3{center.x - P.x, center.y - P.y, 0.5f};
                L = L / std::max(length(L), 1e-6f);
                const float shade = std::max(dot(normal, L), 0.0f) / std::max(L.z, 1e-3f);
                if (type == 2) {
                    f = 1 - smoothstep(0, std::max(pf(b, 0), 1e-4f), length(P - center));
                } else if (type == 3) {
                    const V2 d = P - center;
                    const V2 e{d.x * std::cos(an) + d.y * std::sin(an), -d.x * std::sin(an) + d.y * std::cos(an)};
                    const float r = length(e / V2{std::max(pf(b, 0), 1e-4f), std::max(pf(b, 1), 1e-4f)});
                    f = 1 - smoothstep(clampf(pf(b, 3), 0, 0.98f), 1, r);
                }
                light = light + color * (pf(a, 3) * f * shade);
                spec = spec + color * (pf(a, 3) * std::pow(f, 8.0f) * shade);
            }
            const float gloss = pf(0, 1), material = pf(0, 2);
            const V3 shine = spec * std::max(gloss, 0.0f) * mix(splat(1), c, clampf(material, 0, 1));
            const V3 lit = (c * light + shine) * std::exp2(pf(0, 3));
            outc = v4(clamp(lit, 0, 1) * here.w, here.w);
        } else if (kind == CameraBlur) {
            const V2 radius = pv(0);
            if (radius.x > 0) {
                V4 sum;
                float total = 0;
                for (int i = 0; i < 96; ++i) {
                    const float r = std::sqrt((float(i) + 0.5f) / 96);
                    const float a = float(i) * 2.39996323f;
                    const V4 s = src(uv + V2{std::cos(a), std::sin(a)} * r * radius);
                    const float w = 1 + 6 * std::pow(luma(straight(s)), 4.0f);
                    sum = sum + s * w;
                    total += w;
                }
                outc = sum / total;
            }
        } else if (kind == Flicker) {
            const float spread = pf(0, 0);
            if (spread > 0) {
                V4 sum;
                float total = 0;
                for (int i = -4; i <= 4; ++i) {
                    const float o = float(i) * 0.5f;
                    const float w = std::exp(-0.5f * o * o);
                    sum = sum + src(uv + V2{0, o * spread}) * w;
                    total += w;
                }
                outc = sum / total;
            }
        } else if (kind >= VrBlur && kind <= VrSharpen) {
            const int layout = int(pf(0, 0) + 0.5f);
            V2 org, size;
            eyeOf(uv, layout, org, size);
            const V2 local = (uv - org) / size;
            if (kind == VrBlur) {
                if (pf(0, 1) > 0)
                    outc = vrDisk(local, org, size, pf(0, 1));
            } else if (kind == VrChroma) {
                const V2 c = pv(1);
                V2 d = local - c;
                d.x -= std::floor(d.x + 0.5f);
                float falloff = clampf(length(d) / std::max(pf(1, 2), 1e-4f), 0, 1);
                if (pf(1, 3) > 0.5f)
                    falloff = 1 - falloff;
                const V3 amount = V3{pf(0, 1), pf(0, 2), pf(0, 3)} * falloff;
                const float r = straight(vrSample(c + d * (1 - amount.x), org, size)).x;
                const float g = straight(vrSample(c + d * (1 - amount.y), org, size)).y;
                const float b = straight(vrSample(c + d * (1 - amount.z), org, size)).z;
                outc = v4(V3{r, g, b} * here.w, here.w);
            } else if (kind == VrGradients) {
                const V3 dir = dirOf(local);
                V3 sum;
                float total = 0;
                for (int i = 0; i < 5; ++i) {
                    if (pf(2 + i, 2) < 0.5f)
                        continue;
                    const float ang = std::acos(clampf(dot(dir, dirOf(pv(2 + i))), -1, 1));
                    const float w = std::pow(std::max(ang, 1e-3f), -pf(0, 1));
                    sum = sum + pc(7 + i) * w;
                    total += w;
                }
                if (total > 0) {
                    V3 g = sum / total;
                    if (pf(1, 0) > 0) {
                        const V2 cell = floor(uv / (texel * std::max(pf(1, 1), 1.0f)));
                        g = g + (hash13({cell.x, cell.y, 11}) - 0.5f) * pf(1, 0);
                    }
                    g = clamp(g, 0, 1);
                    const int mode = int(pf(0, 3) + 0.5f);
                    const V3 c = mode == 0 ? g : blendFx(mode, straight(here), g);
                    const float a = mode == 0 ? 1.0f : here.w;
                    outc = mix(here, v4(c * a, a), pf(0, 2));
                }
            } else if (kind == VrDenoise) {
                const float radius = pf(0, 1), strength = pf(0, 2);
                if (radius > 0) {
                    const V3 center = straight(here);
                    V4 sum = here;
                    float total = 1;
                    for (int j = -3; j <= 3; ++j)
                        for (int i = -3; i <= 3; ++i) {
                            if (i == 0 && j == 0)
                                continue;
                            const V2 o = V2{float(i) * 0.5f, float(j)} * (radius / 3);
                            const V4 s = vrSample(local + o, org, size);
                            const float dc = distance(straight(s), center);
                            const float w = std::exp(-dc * dc / std::max(strength * strength, 1e-6f)) * std::exp(-0.25f * float(i * i + j * j));
                            sum = sum + s * w;
                            total += w;
                        }
                    outc = sum / total;
                }
            } else if (kind == VrGlitch) {
                const float amp = pf(0, 1), time = pf(0, 2), seed = pf(0, 3);
                const float rows = std::max(pf(2, 1), 1.0f);
                const float row = std::floor(local.y * rows);
                const float tick = std::floor(time);
                const float pick = hash13({row, tick, seed});
                const float shift = pick > 0.6f ? (hash13({row, tick, seed + 1}) - 0.5f) * pf(1, 0) * amp : 0.0f;
                const V2 q = local + V2{shift, 0};
                const float split = pf(1, 1) * amp * (pick > 0.6f ? 1.0f : 0.3f);
                const float r = straight(vrSample(q + V2{split, 0}, org, size)).x;
                const V4 gs = vrSample(q, org, size);
                const float b = straight(vrSample(q - V2{split, 0}, org, size)).z;
                V3 c{r, straight(gs).y, b};
                if (pf(1, 2) > 0) {
                    const float line = fract(local.y / std::max(texel.y / size.y, 1e-6f) * 0.5f);
                    c = c * (1 - pf(1, 2) * amp * step(0.5f, line));
                }
                if (pf(2, 0) > 0) {
                    const V2 cell = floor(uv / texel);
                    c = c + (hash13({cell.x, cell.y, tick + 3}) - 0.5f) * pf(2, 0) * amp;
                }
                outc = v4(clamp(c, 0, 1) * gs.w, gs.w);
            } else if (kind == VrFractal) {
                const V3 d = dirOf(local) * (4 / std::max(pf(1, 0), 0.01f));
                const V3 at = d + V3{pf(2, 2) * 11.3f, pf(1, 2), pf(2, 2) * 5.1f};
                float n = fbm(at, pf(1, 1));
                const int type = int(pf(0, 1) + 0.5f);
                if (type == 1) n = std::abs(n * 2 - 1);
                else if (type == 2) n = std::pow(std::abs(n * 2 - 1), 0.5f);
                else if (type == 3) n = 1 - std::abs(n * 2 - 1);
                n = (n - 0.5f) * pf(0, 2) + 0.5f + pf(0, 3);
                if (pf(1, 3) > 0.5f)
                    n = 1 - n;
                n = clampf(n, 0, 1);
                const int mode = int(pf(2, 1) + 0.5f);
                const V3 c = mode == 0 ? splat(n) : blendFx(mode, straight(here), splat(n));
                const float a = mode == 0 ? 1.0f : here.w;
                outc = mix(here, v4(c * a, a), pf(2, 0));
            } else if (kind == VrGlow) {
                const float radius = pf(0, 2);
                V3 glow;
                float total = 0;
                const float stretch = 1 / std::max(std::cos((0.5f - local.y) * PI), 0.05f);
                for (int i = 0; i < 48; ++i) {
                    const float r = std::sqrt((float(i) + 0.5f) / 48) * radius;
                    const float a = float(i) * 2.39996323f;
                    const V2 o = V2{std::cos(a) * stretch * 0.5f, std::sin(a)} * r;
                    const V3 s = straight(vrSample(local + o, org, size));
                    const float w = std::exp(-2 * (r * r) / std::max(radius * radius, 1e-8f));
                    glow = glow + vmax(s - splat(pf(0, 1)), V3{}) / std::max(1 - pf(0, 1), 1e-3f) * w;
                    total += w;
                }
                glow = glow / std::max(total, 1e-6f);
                const float gl = luma(glow);
                glow = mix(splat(gl), glow, pf(1, 0));
                if (pf(1, 1) > 0.5f)
                    glow = V3{pf(1, 2), pf(1, 3), pf(2, 0)} * gl;
                const V3 c = clamp(straight(here) + glow * pf(0, 3), 0, 1);
                outc = v4(c * here.w, here.w);
            } else if (kind == VrPlaneToSphere) {
                const V3 dir = dirOf(local);
                const V3 v{dot(pc(1), dir), dot(pc(2), dir), dot(pc(3), dir)};
                outc = {};
                if (v.z > 1e-4f) {
                    const V2 q = V2{v.x / v.z / pf(4, 0), -v.y / v.z / pf(4, 1)} * 0.5f + V2{0.5f, 0.5f};
                    if (q.x >= 0 && q.y >= 0 && q.x <= 1 && q.y <= 1) {
                        const float edge = std::min({q.x, q.y, 1 - q.x, 1 - q.y});
                        const float f = pf(4, 2) > 0 ? smoothstep(0, pf(4, 2), edge) : 1.0f;
                        outc = src(q) * f;
                    }
                }
            } else if (kind == VrRotate) {
                const V3 dir = dirOf(local);
                const V3 v{dot(pc(1), dir), dot(pc(2), dir), dot(pc(3), dir)};
                V2 q = localOf(v);
                const V2 fov = pv(4);
                q = (q - V2{0.5f, 0.5f}) / V2{std::max(fov.x, 1e-3f), std::max(fov.y, 1e-3f)} + V2{0.5f, 0.5f};
                outc = (q.y < 0 || q.y > 1 || (fov.x < 0.999f && (q.x < 0 || q.x > 1))) ? V4{} : vrSample(q, org, size);
            } else if (kind == VrSharpen) {
                const V4 blurred = vrDisk(local, org, size, pf(0, 2));
                const V3 c = straight(here) + (straight(here) - straight(blurred)) * pf(0, 1);
                outc = v4(clamp(c, 0, 1) * here.w, here.w);
            }
        } else if (kind == ColorAdjust) {
            // A Color Mode Adjustment: Sharpness and Texture (unsharp masks
            // one and three pixels wide), the grade's table, then its masks
            // in order, each mixed in by its blend mode.
            V4 c = here;
            const float sharp = pf(0, 0), texture = pf(0, 1);
            if (sharp != 0 || texture != 0) {
                const V2 tx{texel.x, 0}, ty{0, texel.y};
                const V4 n1 = (src(uv + tx) + src(uv - tx) + src(uv + ty) + src(uv - ty)) * 0.25f;
                const V4 n3 = (src(uv + tx * 3.0f) + src(uv - tx * 3.0f) + src(uv + ty * 3.0f) + src(uv - ty * 3.0f)) * 0.25f;
                c = here + (here - n1) * sharp + (here - n3) * texture;
                c = v4(clamp(c.rgb(), 0, here.w), here.w);
            }
            V3 col = straight(c);
            if (pass.lut && pf(1, 0) > 1.5f)
                pass.lut->apply(col.x, col.y, col.z);
            const V4 graded = v4(clamp(col, 0, 1) * here.w, here.w);
            const int count = int(pf(0, 2) + 0.5f);
            float m = 1;
            if (count > 0) {
                const V3 input = straight(here);
                const int x = std::clamp(int(uv.x * in.w), 0, in.w - 1), y = std::clamp(int(uv.y * in.h), 0, in.h - 1);
                const uchar *shapes = cover && !cover->isNull() ? cover->constScanLine(y) + x * 4 : nullptr;
                for (int k = 0; k < count; ++k) {
                    const V4 a{pf(2 + 3 * k, 0), pf(2 + 3 * k, 1), pf(2 + 3 * k, 2), pf(2 + 3 * k, 3)};
                    const V4 b{pf(3 + 3 * k, 0), pf(3 + 3 * k, 1), pf(3 + 3 * k, 2), pf(3 + 3 * k, 3)};
                    const V4 r{pf(4 + 3 * k, 0), pf(4 + 3 * k, 1), pf(4 + 3 * k, 2), pf(4 + 3 * k, 3)};
                    const int maskKind = int(a.x + 0.5f), mode = int(a.y + 0.5f);
                    float cover1;
                    if (maskKind == 0) {
                        cover1 = shapes ? shapes[std::clamp(int(r.w + 0.5f), 0, 3)] / 255.0f : 0.0f;
                    } else {
                        cover1 = rangeKey(input, maskKind, b, r);
                        if (a.z > 0.5f)
                            cover1 = 1 - cover1;
                        cover1 *= a.w;
                    }
                    if (k == 0)
                        m = mode == 1 ? 1 - cover1 : cover1;
                    else if (mode == 0)
                        m = std::max(m, cover1);
                    else if (mode == 1)
                        m = m * (1 - cover1);
                    else if (mode == 2)
                        m = std::min(m, cover1);
                    else
                        m = std::abs(m - cover1);
                }
            }
            outc = mix(here, graded, m);
        } else if (kind == VrView) {
            V3 d{(uv.x * 2 - 1) * pf(4, 0), (1 - uv.y * 2) * pf(4, 1), 1};
            d = d * (1 / std::sqrt(dot(d, d)));
            const V3 v{dot(pc(1), d), dot(pc(2), d), dot(pc(3), d)};
            V2 q = localOf(v);
            q.x -= std::floor(q.x);
            const int layout = int(pf(0, 0) + 0.5f);
            if (layout == 1)
                q.y *= 0.5f;
            else if (layout == 2)
                q.x *= 0.5f;
            outc = src(q);
        } else if (kind == GlowBlur || kind == Glow) {
            // Glow: a Gaussian over 2n + 1 taps, across in the first pass
            // (from the bright parts) and down in the second.
            const int n = int(pf(0, 2) + 0.5f);
            const V2 step = kind == GlowBlur ? V2{pf(0, 0), 0} : V2{0, pf(0, 1)};
            V4 sum;
            float total = 0;
            for (int j = 0; j <= 160 && j <= 2 * n; ++j) {
                const float o = float(j - n), x = 3 * o / float(std::max(n, 1));
                const float w = std::exp(-0.5f * x * x);
                const V4 s = src(uv + step * o);
                sum = sum + (kind == GlowBlur ? glowSource(s) : s) * w;
                total += w;
            }
            sum = sum / total;
            if (kind == GlowBlur) {
                outc = sum;
            } else {
                const V4 base = before ? before->sample(uv) : here;
                const float k = clampf(sum.w, 0, 1);
                V3 glow = sum.rgb();
                if (pf(1, 2) > 0.5f)
                    glow = mix(pc(4), pc(3), smoothstep(0, 1, k)) * k;
                glow = glow * pf(1, 1);
                const V3 g = clamp(glow, 0, 1);
                const float ga = std::max({g.x, g.y, g.z});
                const int composite = int(pf(1, 3) + 0.5f), mode = int(pf(2, 0) + 0.5f);
                if (composite == 0) {
                    const V3 b = base.rgb();
                    const V3 c = mode == 0 ? b + glow : mode == 1 ? b + g - b * g : vmax(b, g);
                    const float a = base.w + ga * (1 - base.w);
                    outc = v4(vmin(c, splat(a)), a);
                } else if (composite == 1) {
                    outc = base + v4(g, ga) * (1 - base.w);
                } else {
                    outc = v4(g, ga);
                }
            }
        } else if (kind == Particles) {
            // Particles: the picture drawn on the CPU over the layer, over
            // black, or alone.
            const V4 parts = overlay ? overlay->sample(uv) : V4{};
            const int composite = int(pf(0, 0) + 0.5f);
            if (composite == 1)
                outc = {parts.x, parts.y, parts.z, 1};
            else if (composite == 2)
                outc = parts;
            else
                outc = parts + here * (1 - parts.w);
        } else if (kind == RollingShutter) {
            const int scan = int(pf(0, 3) + 0.5f);
            const float along = scan == 0 ? uv.y : scan == 1 ? 1 - uv.y : scan == 2 ? uv.x : 1 - uv.x;
            V2 v = pv(0);
            if (pf(1, 0) > 0.5f) {
                const float radius = pf(1, 1);
                const V2 g{clampf(uv.x * 6 - 0.5f, 0, 5), clampf(uv.y * 4 - 0.5f, 0, 3)};
                V2 sum;
                float total = 0;
                for (int k = 0; k < 24; ++k) {
                    const float w = std::max(0.0f, 1 - std::abs(g.x - float(k % 6)) / radius)
                                    * std::max(0.0f, 1 - std::abs(g.y - float(k / 6)) / radius);
                    const V2 f = k % 2 == 0 ? V2{pf(2 + k / 2, 0), pf(2 + k / 2, 1)} : V2{pf(2 + k / 2, 2), pf(2 + k / 2, 3)};
                    sum = sum + f * w;
                    total += w;
                }
                if (total > 0)
                    v = sum / total;
            }
            outc = src(uv + v * (pf(0, 2) * (along - 0.5f)));
        } else if (kind == MatteCut) {
            // Remove Background: the finished matte in the overlay's red.
            const float a = overlay ? overlay->sample(uv).x : 1.0f;
            const int view = int(pf(0, 0) + 0.5f), mode = int(pf(0, 1) + 0.5f);
            V3 c = straight(here);
            if (view == 1) {
                outc = v4(splat(a) * here.w, here.w);
            } else if (view == 2) {
                outc = v4(mix(c, V3{1, 0, 0}, 0.5f * (1 - a)) * here.w, here.w);
            } else {
                // Spill: the backdrop's color taken out of the half-covered edge.
                if (pf(3, 3) > 0.5f && a > 0 && a < 1) {
                    const V3 f = clamp((c - pc(3) * (1 - a)) / std::max(a, 0.05f), 0, 1);
                    c = mix(c, f, pf(0, 2));
                }
                const V4 fg = v4(c * (here.w * a), here.w * a);
                V3 back{0, 0, 0};
                if (mode == 1) {
                    back = pc(1);
                } else if (mode == 2) {
                    back = mix(pc(1), pc(2), uv.y);
                } else if (mode == 5) {
                    // Portrait mode: the picture blurred, the subject left out
                    // of the blur so it doesn't halo.
                    const float radius = pf(0, 3);
                    V3 sum{0, 0, 0};
                    float total = 0;
                    for (int i = 0; i < 48; ++i) {
                        const float r = std::sqrt((float(i) + 0.5f) / 48) * radius;
                        const float t = float(i) * 2.39996323f;
                        const V2 q = uv + V2{std::cos(t) * r / aspect, std::sin(t) * r};
                        const float w = 1.02f - (overlay ? overlay->sample(q).x : 0.0f);
                        sum = sum + straight(src(q)) * w;
                        total += w;
                    }
                    back = sum / total;
                }
                const float under = (mode == 1 || mode == 2 || mode == 5) ? here.w * (1 - a) : 0.0f;
                outc = fg + v4(back * under, under);
            }
        } else if (kind == MatteUnder) {
            // Remove Background's image or track background, under the cut-out.
            const V4 b = overlay ? overlay->sample(uv) : V4{};
            outc = here + b * (1 - here.w);
        }
        return outc;
    }
};

// ---- Parameters ---------------------------------------------------------------------

const QStringList &types()
{
    static const QStringList list{"cornerPin", "basic3D", "magnify", "offset", "spherize", "twirl", "waveWarp",
                                  "turbulentDisplace", "ramp", "fourColorGradient", "lensFlare", "lightning",
                                  "alphaAdjust", "colorKey", "lumaKey", "lightingEffects", "cameraBlur",
                                  "reduceFlicker", "vrBlur", "vrChroma", "vrGradients", "vrDenoise", "vrGlitch",
                                  "vrFractalNoise", "vrGlow", "vrPlaneToSphere", "vrProjection", "vrRotateSphere",
                                  "vrSharpen", "rollingShutter", "glow", "particles"};
    return list;
}

void put(Pass &pass, int vec, float a, float b = 0, float c = 0, float d = 0)
{
    pass.p[vec * 4] = a;
    pass.p[vec * 4 + 1] = b;
    pass.p[vec * 4 + 2] = c;
    pass.p[vec * 4 + 3] = d;
}

void putColor(Pass &pass, int vec, const QColor &color, float w = 0)
{
    put(pass, vec, float(color.redF()), float(color.greenF()), float(color.blueF()), w);
}

// Writes the output-uv to source-uv homography into p[0..2], for a plane
// whose corners land at `quad` (in uv). False when it degenerates.
bool putHomography(Pass &pass, const QPointF quad[4])
{
    QPolygonF to;
    to << quad[0] << quad[1] << quad[2] << quad[3];
    QTransform forward;
    if (!QTransform::squareToQuad(to, forward))
        return false;
    bool invertible = false;
    const QTransform back = forward.inverted(&invertible);
    if (!invertible)
        return false;
    // QTransform maps row vectors: (x, y, 1) * M; its columns are my rows.
    // A homography holds up to scale; the sign is picked so w is positive
    // inside the plane, which the shader takes as "in front".
    const QPointF middle = (quad[0] + quad[1] + quad[2] + quad[3]) / 4;
    const double w = back.m13() * middle.x() + back.m23() * middle.y() + back.m33();
    const float sign = w < 0 ? -1.0f : 1.0f;
    put(pass, 0, sign * float(back.m11()), sign * float(back.m21()), sign * float(back.m31()));
    put(pass, 1, sign * float(back.m12()), sign * float(back.m22()), sign * float(back.m32()));
    put(pass, 2, sign * float(back.m13()), sign * float(back.m23()), sign * float(back.m33()));
    return true;
}

// Rotation about x (tilt), y (pan) and z (roll), as rows.
void rotationRows(double pan, double tilt, double roll, double m[3][3])
{
    const double cy = std::cos(pan), sy = std::sin(pan), cx = std::cos(tilt), sx = std::sin(tilt);
    const double cz = std::cos(roll), sz = std::sin(roll);
    const double ry[3][3] = {{cy, 0, sy}, {0, 1, 0}, {-sy, 0, cy}};
    const double rx[3][3] = {{1, 0, 0}, {0, cx, -sx}, {0, sx, cx}};
    const double rz[3][3] = {{cz, -sz, 0}, {sz, cz, 0}, {0, 0, 1}};
    double a[3][3] = {};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                a[i][j] += ry[i][k] * rx[k][j];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            m[i][j] = 0;
            for (int k = 0; k < 3; ++k)
                m[i][j] += a[i][k] * rz[k][j];
        }
}

QColor colorOf(const Effect &e, const char *key, const char *fallback)
{
    return QColor(e.strings.value(key, fallback).toString());
}

// Lightning: a bolt from start to end, its midpoints pushed aside again and
// again (midpoint displacement), with branches; drawn as a glow in the
// outside color under a core in the inside color.
QImage drawLightning(const Effect &e, const Context &c, QSize pixels)
{
    const double t = c.time;
    auto p = [&](const char *key) { return e.param(key, t); };
    const double sx = pixels.width() / std::max(1.0, c.frame.width()), sy = pixels.height() / std::max(1.0, c.frame.height());
    const QPointF start(p("startX") * sx, p("startY") * sy), end(p("endX") * sx, p("endY") * sy);
    const double length = std::hypot(end.x() - start.x(), end.y() - start.y());
    // Speed sets how often the bolt changes shape; Stability how much of it
    // holds from one shape to the next.
    const double speed = p("speed"), stability = std::clamp(p("stability"), 0.0, 1.0);
    const double phase = c.seconds * speed;
    const int step = int(std::floor(phase));
    const double between = phase - step;
    const quint32 seed = quint32(std::max(0.0, p("seed")));
    const double pull = p("pullForce"), pullAngle = qDegreesToRadians(p("pullDirection"));
    const QPointF pullBy(std::sin(pullAngle) * pull * length / 100, -std::cos(pullAngle) * pull * length / 100);

    QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    if (length < 1)
        return image;

    // A jagged path between two points: `segments` pieces, each detail level
    // splitting them again with smaller offsets.
    auto bolt = [&](QPointF a, QPointF b, int segments, double amplitude, quint32 s, int shape) {
        QRandomGenerator now(s * 7919u + quint32(shape) * 104729u), next(s * 7919u + quint32(shape + 1) * 104729u);
        const double hold = stability;
        auto offset = [&] {
            const double x = now.generateDouble() * 2 - 1, y = next.generateDouble() * 2 - 1;
            return x * (hold + (1 - hold) * (1 - between)) + y * (1 - hold) * between;
        };
        QVector<QPointF> points;
        const double len = std::hypot(b.x() - a.x(), b.y() - a.y());
        const QPointF n(-(b.y() - a.y()) / std::max(len, 1e-6), (b.x() - a.x()) / std::max(len, 1e-6));
        for (int i = 0; i <= segments; ++i) {
            const double f = double(i) / segments;
            QPointF q = a + (b - a) * f;
            if (i > 0 && i < segments)
                q += n * offset() * amplitude * len / 100 + pullBy * std::sin(f * M_PI);
            else if (i == segments && p("fixedEndpoint") < 0.5)
                q += n * offset() * amplitude * len / 200;
            points << q;
        }
        for (int level = 0; level < int(p("detailLevel")); ++level) {
            QVector<QPointF> finer;
            const double amp = amplitude * std::pow(p("detailAmplitude"), level + 1) / std::max(1, segments) * 2;
            for (int i = 0; i + 1 < points.size(); ++i) {
                const QPointF m = (points[i] + points[i + 1]) / 2;
                const double l = std::hypot(points[i + 1].x() - points[i].x(), points[i + 1].y() - points[i].y());
                finer << points[i] << m + n * offset() * amp * l / 10;
            }
            finer << points.last();
            points = finer;
        }
        return points;
    };

    struct Stroke { QVector<QPointF> points; double width; };
    QVector<Stroke> strokes;
    const int segments = std::max(1, int(p("segments")));
    const double width = p("width") * std::min(sx, sy);
    const QVector<QPointF> main = bolt(start, end, segments, p("amplitude"), seed, step);
    strokes.append({main, width});
    // Branches leave the main bolt at random points, at the branch angle.
    QRandomGenerator branchRandom(seed * 31u + quint32(step) * 17u);
    const double branching = p("branching"), rebranching = p("rebranching");
    const double branchLength = p("branchSegLength") * length, branchAngle = qDegreesToRadians(p("branchAngle"));
    const int branchSegments = std::max(1, int(p("branchSegments")));
    QVector<Stroke> pending{strokes.first()};
    for (int depth = 0; depth < 3 && !pending.isEmpty(); ++depth) {
        QVector<Stroke> born;
        const double chance = depth == 0 ? branching : rebranching;
        for (const Stroke &parent : pending)
            for (int i = 1; i + 1 < parent.points.size(); ++i) {
                if (branchRandom.generateDouble() >= chance / std::max(1.0, parent.points.size() / 8.0))
                    continue;
                const QPointF from = parent.points[i], along = parent.points[i + 1] - parent.points[i];
                const double heading = std::atan2(along.y(), along.x()) + (branchRandom.generateDouble() < 0.5 ? -1 : 1) * branchAngle;
                const QPointF to = from + QPointF(std::cos(heading), std::sin(heading)) * branchLength / (depth + 1);
                born.append({bolt(from, to, branchSegments, p("amplitude"), seed + quint32(i * 13 + depth * 101), step),
                             parent.width * p("branchWidth")});
            }
        strokes += born;
        pending = born;
    }

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor outside = colorOf(e, "outsideColor", "#6633ff"), inside = colorOf(e, "insideColor", "#ffffff");
    const double variation = p("widthVariation"), core = std::clamp(p("coreWidth"), 0.0, 1.0);
    QRandomGenerator widths(seed + 5u);
    for (int pass = 0; pass < 2; ++pass)
        for (const Stroke &s : strokes) {
            QPainterPath path;
            path.moveTo(s.points.first());
            for (int i = 1; i < s.points.size(); ++i)
                path.lineTo(s.points[i]);
            const double w = std::max(0.5, s.width * (1 + variation * (widths.generateDouble() - 0.5)));
            if (pass == 0) {
                // The glow: soft layers of the outside color.
                for (int g = 3; g >= 1; --g) {
                    QColor glow = outside;
                    glow.setAlphaF(0.25);
                    painter.setPen(QPen(glow, w * g, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    painter.drawPath(path);
                }
            } else {
                painter.setPen(QPen(inside, std::max(0.5, w * core), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter.drawPath(path);
            }
        }
    return image;
}

}

bool handles(const QString &type) { return types().contains(type) || bgremove::handles(type) || generators::handles(type); }

int inputTrack(const Effect &effect, double time)
{
    if (bgremove::handles(effect.type))
        return bgremove::inputTrack(effect, time);
    return effect.type == "lightingEffects" ? int(effect.param("bumpLayer", time)) : 0;
}

QStringList pointKeys(const QString &type)
{
    static const QHash<QString, QStringList> points{
        {"cornerPin", {"ulX,ulY", "urX,urY", "llX,llY", "lrX,lrY"}},
        {"magnify", {"centerX,centerY"}},
        {"offset", {"shiftX,shiftY"}},
        {"spherize", {"centerX,centerY"}},
        {"twirl", {"centerX,centerY"}},
        {"turbulentDisplace", {"offsetX,offsetY"}},
        {"ramp", {"startX,startY", "endX,endY"}},
        {"fourColorGradient", {"p1X,p1Y", "p2X,p2Y", "p3X,p3Y", "p4X,p4Y"}},
        {"lensFlare", {"centerX,centerY"}},
        {"lightning", {"startX,startY", "endX,endY"}},
        {"lightingEffects", {"l1X,l1Y", "l2X,l2Y", "l3X,l3Y", "l4X,l4Y", "l5X,l5Y"}},
        {"vrChroma", {"centerX,centerY"}},
        {"vrGradients", {"p1X,p1Y", "p2X,p2Y", "p3X,p3Y", "p4X,p4Y", "p5X,p5Y"}}};
    return points.value(type);
}

void fitDefaults(Effect &effect, QSizeF frame)
{
    if (frame.isEmpty())
        return;
    const double fx = frame.width() / 1920.0, fy = frame.height() / 1080.0;
    for (const QString &pair : pointKeys(effect.type)) {
        const QStringList keys = pair.split(',');
        if (effect.params.contains(keys[0]))
            effect.params[keys[0]].value *= fx;
        if (effect.params.contains(keys[1]))
            effect.params[keys[1]].value *= fy;
    }
}

void add(QVector<Pass> &passes, const Effect &e, const Context &c)
{
    if (bgremove::handles(e.type)) {
        bgremove::add(passes, e, c);
        return;
    }
    if (generators::handles(e.type)) {
        generators::add(passes, e, c);
        return;
    }
    const double t = c.time;
    auto p = [&](const char *key) { return e.param(key, t); };
    const double W = std::max(1.0, c.frame.width()), H = std::max(1.0, c.frame.height());
    // A point in frame pixels to uv, and to frame units (heights).
    auto uv = [&](const char *x, const char *y) { return QPointF(p(x) / W, p(y) / H); };
    auto units = [&](const char *x, const char *y) { return QPointF(p(x) / H, p(y) / H); };
    // The generators' and Magnify's blend mode lists, as layerfx.frag's codes.
    auto generatorMode = [](double index) { return float(qBound(0, int(index), 13)); };
    Pass pass;
    const QString &type = e.type;

    if (type == "cornerPin") {
        pass.kind = CornerPin;
        const QPointF quad[4] = {uv("ulX", "ulY"), uv("urX", "urY"), uv("lrX", "lrY"), uv("llX", "llY")};
        if (!putHomography(pass, quad))
            put(pass, 2, 0, 0, 0); // degenerate: nothing shows
    } else if (type == "basic3D") {
        // The plane turned about its center and seen through a lens whose
        // focal length frames it exactly at Distance 0.
        pass.kind = Basic3D;
        const double swivel = qDegreesToRadians(p("swivel")), tilt = qDegreesToRadians(p("tilt"));
        const double focal = 2.5 * H;
        const double depth = focal * (1 + std::max(-0.95, p("distance") / 100));
        double r[3][3];
        rotationRows(swivel, tilt, 0, r);
        QPointF quad[4];
        const double corners[4][2] = {{-W / 2, -H / 2}, {W / 2, -H / 2}, {W / 2, H / 2}, {-W / 2, H / 2}};
        bool behind = false;
        for (int i = 0; i < 4; ++i) {
            const double x = corners[i][0], y = corners[i][1];
            const double X = r[0][0] * x + r[0][1] * y, Y = r[1][0] * x + r[1][1] * y, Z = r[2][0] * x + r[2][1] * y + depth;
            if (Z < 1)
                behind = true;
            quad[i] = QPointF((W / 2 + focal * X / std::max(Z, 1.0)) / W, (H / 2 + focal * Y / std::max(Z, 1.0)) / H);
        }
        if (behind || !putHomography(pass, quad))
            put(pass, 2, 0, 0, 0);
        // The light sits up and left of the viewer; the highlight is
        // brightest when the turned plane mirrors it into the lens.
        const double nx = r[0][2], ny = r[1][2], nz = r[2][2];
        const double lx = -0.35, ly = -0.35, lz = -1, ll = std::hypot(lx, ly, lz);
        const double hx = lx / ll, hy = ly / ll, hz = (lz / ll - 1);
        const double hl = std::hypot(hx, hy, hz);
        const double facing = std::abs(-(nx * hx + ny * hy + nz * hz) / hl);
        put(pass, 3, p("specular") >= 0.5 ? 1 : 0, float(std::pow(facing, 30.0) * 0.9),
            float(0.5 + 0.5 * std::sin(swivel) - 0.15), float(0.5 - 0.5 * std::sin(tilt) - 0.15));
        put(pass, 4, p("wireframe") >= 0.5 ? 1 : 0);
        if (std::abs(p("swivel")) < 1e-6 && std::abs(p("tilt")) < 1e-6 && std::abs(p("distance")) < 1e-6
            && p("specular") < 0.5 && p("wireframe") < 0.5)
            return;
    } else if (type == "magnify") {
        pass.kind = Magnify;
        const double mag = std::max(1.0, p("magnification")) / 100;
        const int link = int(p("link"));
        const double size = p("size") * (link >= 1 ? mag : 1), feather = p("feather") * (link >= 2 ? mag : 1);
        const QPointF center = uv("centerX", "centerY");
        put(pass, 0, float(center.x()), float(center.y()), float(mag), float(p("shape")));
        put(pass, 1, float(size / H), float(feather / H), float(p("opacity") / 100), float(p("scaling")));
        const int mode = int(p("blendMode"));
        put(pass, 2, float(mode == 0 ? 0 : qBound(2, mode + 1, 13)));
    } else if (type == "offset") {
        pass.kind = Offset;
        put(pass, 0, float(p("shiftX") / W - 0.5), float(p("shiftY") / H - 0.5), float(p("blend") / 100));
        if (std::abs(p("shiftX") - W / 2) < 1e-6 && std::abs(p("shiftY") - H / 2) < 1e-6)
            return;
    } else if (type == "spherize") {
        pass.kind = Spherize;
        if (p("radius") <= 0)
            return;
        const QPointF center = uv("centerX", "centerY");
        put(pass, 0, float(center.x()), float(center.y()), float(p("radius") / H));
    } else if (type == "twirl") {
        pass.kind = Twirl;
        const QPointF center = uv("centerX", "centerY");
        put(pass, 0, float(center.x()), float(center.y()), float(p("radius") / 100 * std::min(W, H) / H),
            float(qDegreesToRadians(p("angle"))));
        if (std::abs(p("angle")) < 1e-6)
            return;
    } else if (type == "waveWarp") {
        pass.kind = WaveWarp;
        const double phase = qDegreesToRadians(p("phase") + p("speed") * c.seconds * 360);
        put(pass, 0, float(p("waveType")), float(p("height") / H), float(std::max(1.0, p("width")) / H),
            float(qDegreesToRadians(p("direction"))));
        static const float samples[3] = {1, 2, 4};
        put(pass, 1, float(phase), float(p("pinning")), samples[qBound(0, int(p("antialiasing")), 2)]);
    } else if (type == "turbulentDisplace") {
        pass.kind = Turbulent;
        static const int pins[8] = {0, 1, 7, 8, 3, 4, 5, 6};
        const QPointF offset = units("offsetX", "offsetY");
        put(pass, 0, float(p("displacement")), float(p("amount") / H), float(std::max(1.0, p("size")) / H), float(p("complexity")));
        put(pass, 1, float(offset.x() - W / H / 2), float(offset.y() - 0.5), float(p("evolution") / 360), float(p("seed")));
        put(pass, 2, float(pins[qBound(0, int(p("pinning")), 7)]), p("cycle") >= 0.5 ? 1 : 0, float(std::max(1.0, p("revolutions"))),
            p("antialiasing") >= 0.5 ? 1 : 0);
    } else if (type == "ramp") {
        pass.kind = Ramp;
        const QPointF s = units("startX", "startY"), end = units("endX", "endY");
        put(pass, 0, float(s.x()), float(s.y()), float(end.x()), float(end.y()));
        putColor(pass, 1, colorOf(e, "startColor", "#000000"), float(p("shape")));
        putColor(pass, 2, colorOf(e, "endColor", "#ffffff"), float(p("scatter") / 255));
        put(pass, 3, float(p("blend") / 100));
    } else if (type == "fourColorGradient") {
        pass.kind = FourColor;
        const char *xs[4] = {"p1X", "p2X", "p3X", "p4X"}, *ys[4] = {"p1Y", "p2Y", "p3Y", "p4Y"};
        const char *colors[4] = {"color1", "color2", "color3", "color4"};
        const char *fallback[4] = {"#ffff00", "#00ff00", "#ff00ff", "#0000ff"};
        for (int i = 0; i < 4; ++i) {
            const QPointF at = units(xs[i], ys[i]);
            put(pass, i, float(at.x()), float(at.y()));
            putColor(pass, 4 + i, colorOf(e, colors[i], fallback[i]));
        }
        // Blend smooths the color changes: the weights fall off less steeply.
        put(pass, 8, float(8.0 / (1 + p("blend") / 25)), float(p("jitter") / 100 * 0.2), float(p("opacity") / 100),
            generatorMode(p("blendMode")));
    } else if (type == "lensFlare") {
        pass.kind = LensFlare;
        const QPointF center = units("centerX", "centerY");
        put(pass, 0, float(center.x()), float(center.y()), float(p("brightness") / 100), float(p("lensType")));
        put(pass, 1, float(p("blend") / 100));
    } else if (type == "lightning") {
        pass.kind = Lightning;
        const QSize pixels = (c.frame * c.motionScale * c.scale).toSize().expandedTo(QSize(1, 1)).boundedTo(QSize(8192, 8192));
        pass.image = drawLightning(e, c, pixels);
        put(pass, 0, float(p("blendMode")));
    } else if (type == "glow") {
        // Radius is in the clip's frame pixels; the blur's sigma is half of
        // it and reaches three sigmas. The taps follow the rendered pixels
        // (up to 80 each side), so a small preview stays quick.
        const double radius = std::max(0.0, p("radius")), sigma = radius / 2;
        const double rendered = sigma * c.motionScale * c.scale;
        const int n = qBound(1, int(std::ceil(3 * rendered)), 80);
        const double step = 3 * sigma / n;
        const double intensity = std::max(0.0, p("intensity"));
        const int composite = qBound(0, int(p("composite")), 2);
        if (intensity <= 0 && composite < 2)
            return;
        put(pass, 0, float(step / W), float(step / H), float(n), p("basedOn") >= 0.5 ? 1 : 0);
        put(pass, 1, float(qBound(0.0, p("threshold"), 100.0) / 100), float(intensity), p("colors") >= 0.5 ? 1 : 0, float(composite));
        put(pass, 2, float(qBound(0, int(p("operation")), 2)));
        putColor(pass, 3, colorOf(e, "colorA", "#ffffff"));
        putColor(pass, 4, colorOf(e, "colorB", "#ffaa33"));
        Pass first = pass;
        first.kind = GlowBlur;
        first.intermediate = true;
        passes.append(first);
        pass.kind = Glow;
        pass.original = true;
    } else if (type == "particles") {
        pass.kind = Particles;
        const int composite = qBound(0, int(p("composite")), 2);
        if (composite == 0 && (p("birthRate") <= 0 || p("opacity") <= 0))
            return;
        const QSize pixels = (c.frame * c.motionScale * c.scale).toSize().expandedTo(QSize(1, 1)).boundedTo(QSize(8192, 8192));
        pass.image = drawParticles(e, c, pixels);
        put(pass, 0, float(composite));
    } else if (type == "alphaAdjust") {
        pass.kind = AlphaAdjust;
        put(pass, 0, float(p("opacity") / 100), p("ignoreAlpha") >= 0.5 ? 1 : 0, p("invertAlpha") >= 0.5 ? 1 : 0,
            p("maskOnly") >= 0.5 ? 1 : 0);
    } else if (type == "colorKey") {
        pass.kind = ColorKey;
        putColor(pass, 0, colorOf(e, "keyColor", "#0000ff"), float(p("tolerance") / 255 * std::sqrt(3.0)));
        put(pass, 1, float(p("edgeThin")), float(p("edgeFeather")));
        if (p("tolerance") <= 0)
            return;
    } else if (type == "lumaKey") {
        pass.kind = LumaKey;
        put(pass, 0, float(p("threshold") / 100), float(p("cutoff") / 100));
        if (p("threshold") <= 0)
            return;
    } else if (type == "lightingEffects") {
        pass.kind = Lighting;
        put(pass, 0, float(p("ambientIntensity") / 50), float(p("surfaceGloss") / 100), float((p("surfaceMaterial") + 100) / 200),
            float(p("exposure") / 50));
        putColor(pass, 1, colorOf(e, "ambientColor", "#ffffff"));
        for (int i = 0; i < 5; ++i) {
            const QString n = QString::number(i + 1);
            auto q = [&](const char *suffix) { return e.param("l" + n + suffix, t); };
            const QPointF center(q("X") / H, q("Y") / H);
            put(pass, 2 + 3 * i, float(q("Type")), float(center.x()), float(center.y()), float(q("Intensity") / 25));
            put(pass, 3 + 3 * i, float(q("Major") / 100), float(q("Minor") / 100), float(qDegreesToRadians(q("Angle"))),
                float((q("Focus") + 100) / 200 * 0.98));
            putColor(pass, 4 + 3 * i, QColor(e.strings.value("l" + n + "Color", "#ffffff").toString()));
        }
        put(pass, 17, inputTrack(e, t) > 0 ? 1 : 0, float(p("bumpChannel")), float(p("bumpHeight")), p("whiteIsHigh") >= 0.5 ? 1 : 0);
    } else if (type == "cameraBlur") {
        pass.kind = CameraBlur;
        // Percent Blur 100 opens the lens to a disk a tenth of the frame's height across.
        const double radius = p("percent") / 100 * 0.05 * H;
        if (radius < 0.25)
            return;
        put(pass, 0, float(radius / W), float(radius / H));
    } else if (type == "reduceFlicker") {
        pass.kind = Flicker;
        if (p("softness") <= 0)
            return;
        put(pass, 0, float(p("softness") / H));
    } else if (type.startsWith("vr")) {
        const float layout = float(p("layout"));
        // One eye's height in frame pixels, for sizes given in pixels.
        const double eye = int(layout) == 1 ? H / 2 : H;
        if (type == "vrBlur") {
            pass.kind = VrBlur;
            if (p("blurriness") <= 0)
                return;
            put(pass, 0, layout, float(p("blurriness") / eye));
        } else if (type == "vrChroma") {
            pass.kind = VrChroma;
            put(pass, 0, layout, float(p("red") / 400), float(p("green") / 400), float(p("blue") / 400));
            const double ex = int(layout) == 2 ? W / 2 : W;
            put(pass, 1, float(p("centerX") / ex), float(p("centerY") / eye), float(std::max(1.0, p("falloff")) / 100),
                p("reverse") >= 0.5 ? 1 : 0);
        } else if (type == "vrGradients") {
            pass.kind = VrGradients;
            put(pass, 0, layout, float(p("power")), float(p("opacity") / 100), generatorMode(p("blendMode")));
            put(pass, 1, float(p("grainAmount") / 100 * 0.3), float(std::max(1.0, p("grainSize"))));
            const int count = qBound(1, int(p("points")), 5);
            const double ex = int(layout) == 2 ? W / 2 : W;
            const char *fallback[5] = {"#ff5a36", "#ffd23f", "#3bceac", "#0ead69", "#540d6e"};
            for (int i = 0; i < 5; ++i) {
                const QString n = QString::number(i + 1);
                put(pass, 2 + i, float(e.param("p" + n + "X", t) / ex), float(e.param("p" + n + "Y", t) / eye), i < count ? 1 : 0);
                putColor(pass, 7 + i, QColor(e.strings.value("color" + n, fallback[i]).toString()));
            }
        } else if (type == "vrDenoise") {
            pass.kind = VrDenoise;
            if (p("amount") <= 0)
                return;
            put(pass, 0, layout, float((2 + p("amount") / 10) / eye), float(p("amount") / 100 * 0.3 + 0.02));
        } else if (type == "vrGlitch") {
            pass.kind = VrGlitch;
            put(pass, 0, layout, float(p("amplitude")), float(c.seconds * p("speed") * 12), float(p("seed")));
            put(pass, 1, float(p("horizontal") / 100 * 0.2), float(p("colorSplit") / 100 * 0.05), float(p("scanLines") / 100));
            put(pass, 2, float(p("noise") / 100 * 0.5), float(std::max(1.0, p("rows"))));
            if (p("amplitude") <= 0)
                return;
        } else if (type == "vrFractalNoise") {
            pass.kind = VrFractal;
            put(pass, 0, layout, float(p("fractalType")), float(p("contrast") / 100), float(p("brightness") / 100));
            put(pass, 1, float(std::max(1.0, p("scale")) / 100), float(p("complexity")), float(p("evolution") / 360),
                p("invert") >= 0.5 ? 1 : 0);
            put(pass, 2, float(p("opacity") / 100), generatorMode(p("blendMode")), float(p("seed")));
        } else if (type == "vrGlow") {
            pass.kind = VrGlow;
            const QColor tint = colorOf(e, "tintColor", "#ffffff");
            put(pass, 0, layout, float(p("threshold") / 100), float(std::max(1.0, p("radius")) / eye), float(p("brightness") / 100));
            put(pass, 1, float(p("saturation") / 100), p("useTint") >= 0.5 ? 1 : 0, float(tint.redF()), float(tint.greenF()));
            put(pass, 2, float(tint.blueF()));
        } else if (type == "vrPlaneToSphere") {
            // World to plane: the inverse (transpose) of the plane's turn.
            pass.kind = VrPlaneToSphere;
            double r[3][3];
            rotationRows(qDegreesToRadians(p("pan")), qDegreesToRadians(-p("tilt")), qDegreesToRadians(p("roll")), r);
            for (int i = 0; i < 3; ++i)
                put(pass, 1 + i, float(r[0][i]), float(r[1][i]), float(r[2][i]));
            const double halfX = std::tan(qDegreesToRadians(qBound(1.0, p("fov"), 170.0)) / 2);
            const double halfY = halfX * H / W;
            put(pass, 0, layout);
            put(pass, 4, float(halfX), float(halfY), float(p("feather") / 100 * 0.5));
        } else if (type == "vrProjection" || type == "vrRotateSphere") {
            pass.kind = VrRotate;
            const bool projection = type == "vrProjection";
            const double pan = p("pan"), tilt = p("tilt"), roll = p("roll");
            double r[3][3];
            rotationRows(qDegreesToRadians(pan), qDegreesToRadians(tilt), qDegreesToRadians(roll), r);
            for (int i = 0; i < 3; ++i)
                put(pass, 1 + i, float(r[i][0]), float(r[i][1]), float(r[i][2]));
            double fx = 1, fy = 1;
            if (projection && p("stretch") < 0.5) {
                fx = qBound(1.0, p("hfov"), 360.0) / 360;
                fy = qBound(1.0, p("vfov"), 180.0) / 180;
            }
            put(pass, 0, layout);
            put(pass, 4, float(fx), float(fy));
            if (!projection && std::abs(pan) < 1e-6 && std::abs(tilt) < 1e-6 && std::abs(roll) < 1e-6)
                return;
        } else if (type == "vrSharpen") {
            pass.kind = VrSharpen;
            if (p("amount") <= 0)
                return;
            put(pass, 0, layout, float(p("amount") / 20), float(2.5 / eye));
        }
    } else if (type == "rollingShutter") {
        pass.kind = RollingShutter;
        RollingMotion motion;
        if (!c.clip || c.clip->path.isEmpty()
            || !rollingMotion(c.clip->path, c.fps, c.time, p("detailed") >= 0.5, c.background, &motion))
            return;
        // The sensor reads its lines over Rolling Shutter Rate of a frame's
        // time; the motion during that read is what skews the picture.
        const double rate = p("rate") / 100;
        put(pass, 0, float(motion.velocity.x()), float(motion.velocity.y()), float(rate), float(p("scan")));
        // Pixel Motion: the block field, two blocks to a vec4. More Pixel
        // Motion Detail narrows how far each block's motion reaches.
        put(pass, 1, p("method") >= 0.5 ? 1 : 0, float(2 - std::clamp(p("detail"), 0.0, 100.0) / 100));
        for (int k = 0; k + 1 < int(motion.field.size()) && k / 2 < 12; k += 2)
            put(pass, 2 + k / 2, float(motion.field[k].x()), float(motion.field[k].y()), float(motion.field[k + 1].x()),
                float(motion.field[k + 1].y()));
    }
    if (pass.kind)
        passes.append(pass);
}

namespace {
void maskKey(QDataStream &out, const Pass::Mask &mask)
{
    out << mask.shape << mask.rect << mask.rotation << mask.expansion << mask.feather << mask.opacity << mask.invert << mask.points
        << mask.layerSize << quint32(mask.more.size());
    for (const Pass::Mask &other : mask.more)
        maskKey(out, other);
}
QImage drawCoverage(const Pass::Mask &mask, QSize size);
}

// A still mask is the same picture every frame: the last few are kept per
// thread (a feathered mask at 1024 pixels costs about 3 ms to draw).
QImage maskCoverage(const Pass::Mask &mask, QSize size)
{
    QByteArray key;
    {
        QDataStream out(&key, QIODevice::WriteOnly);
        out << size;
        maskKey(out, mask);
    }
    thread_local QList<std::pair<QByteArray, QImage>> recent;
    for (qsizetype i = 0; i < recent.size(); ++i)
        if (recent[i].first == key) {
            if (i > 0)
                recent.move(i, 0);
            return recent.first().second;
        }
    QImage cover = drawCoverage(mask, size);
    recent.prepend({key, cover});
    if (recent.size() > 6)
        recent.removeLast();
    return cover;
}

namespace {
QImage drawCoverage(const Pass::Mask &mask, QSize size)
{
    const QSizeF layer = mask.layerSize.isEmpty() ? QSizeF(size) : mask.layerSize;
    const QRectF box(mask.rect.x() * layer.width(), mask.rect.y() * layer.height(), mask.rect.width() * layer.width(),
                     mask.rect.height() * layer.height());
    QImage cover = maskshape::coverage(mask.shape, box, mask.rotation, mask.expansion, mask.feather, mask.points, layer, size)
                       .convertToFormat(QImage::Format_Grayscale8);
    const double opacity = std::clamp(mask.opacity, 0.0, 1.0);
    for (int y = 0; y < cover.height(); ++y) {
        uchar *line = cover.scanLine(y);
        for (int x = 0; x < cover.width(); ++x) {
            const int c = mask.invert ? 255 - line[x] : line[x];
            line[x] = uchar(std::lround(c * opacity));
        }
    }
    for (const Pass::Mask &other : mask.more) {
        const QImage add = drawCoverage(other, size);
        for (int y = 0; y < cover.height(); ++y) {
            uchar *line = cover.scanLine(y);
            const uchar *in = add.constScanLine(y);
            for (int x = 0; x < cover.width(); ++x)
                line[x] = std::max(line[x], in[x]);
        }
    }
    return cover;
}
}

QImage channelCoverage(const Pass &pass, QSize size)
{
    QImage out(size, QImage::Format_RGBA8888);
    out.fill(0);
    for (int k = 0; k < std::min<int>(4, pass.channels.size()); ++k) {
        if (pass.channels[k].shape <= 0)
            continue;
        const QImage cover = maskCoverage(pass.channels[k], size);
        for (int y = 0; y < size.height(); ++y) {
            const uchar *c = cover.constScanLine(y);
            uchar *d = out.scanLine(y) + k;
            for (int x = 0; x < size.width(); ++x, d += 4)
                *d = c[x];
        }
    }
    return out;
}

void addColorAdjust(QVector<Pass> &passes, const Effect &adjust, const QVector<const Effect *> &masks, double time,
                    QSizeF layerSize)
{
    Pass pass;
    pass.kind = ColorAdjust;
    const bool detail = adjust.param("detailOn", time) >= 0.5;
    const float sharpness = detail ? float(adjust.param("sharpness", time)) : 0;
    const float texture = detail ? float(adjust.param("texture", time)) : 0;
    // Positive values sharpen past the picture; negative ones soften
    // toward the neighbors' average, all the way at -1.
    const float sharp = sharpness > 0 ? sharpness * 1.5f : sharpness;
    const float coarse = texture > 0 ? texture : texture * 0.8f;
    pass.lut = lumetri::bakeStack({&adjust}, time);
    if (!pass.lut && sharp == 0 && coarse == 0)
        return;
    int count = 0;
    auto addShape = [&](const Pass::Mask &mask, int blend) {
        if (count >= kMaxAdjustMasks || pass.channels.size() >= kMaxAdjustShapes)
            return;
        put(pass, 2 + 3 * count, 0, float(blend), 0, 1);
        put(pass, 4 + 3 * count, 0, 0, 0, float(pass.channels.size()));
        pass.channels.append(mask);
        ++count;
    };
    // The Adjustment's own mask parameters (Effect Controls' mask tools).
    if (effects::hasMask(adjust, time)) {
        Pass::Mask own;
        readMask(adjust, time, layerSize, &own);
        addShape(own, 0);
    }
    for (const Effect *mask : masks) {
        if (!mask->enabled || count >= kMaxAdjustMasks)
            continue;
        const int kind = int(mask->param("maskKind", time));
        const int blend = std::clamp(int(mask->param("blend", time)), 0, 3);
        if (kind == 0) {
            Pass::Mask shape;
            readMask(*mask, time, layerSize, &shape);
            // A Pen mask not drawn yet covers nothing: its channel stays 0.
            addShape(shape, blend);
            continue;
        }
        const float softness = float(std::clamp(mask->param("softness", time) / 100, 0.0, 1.0));
        const float opacity = float(std::clamp(mask->param("maskOpacity", time) / 100, 0.0, 1.0));
        put(pass, 2 + 3 * count, kind == 1 ? 1 : 2, float(blend), mask->param("maskInvert", time) >= 0.5 ? 1 : 0, opacity);
        put(pass, 3 + 3 * count, float(std::fmod(mask->param("hueCenter", time) + 360, 360.0) / 360),
            float(std::clamp(mask->param("hueRange", time), 1.0, 360.0) / 720), float(mask->param("satMin", time) / 100),
            float(mask->param("satMax", time) / 100));
        put(pass, 4 + 3 * count, float(mask->param("lumMin", time) / 100), float(mask->param("lumMax", time) / 100), softness, 0);
        ++count;
    }
    put(pass, 0, sharp, coarse, float(count), colorpipe::options().tetrahedral ? 1 : 0);
    put(pass, 1, pass.lut ? float(pass.lut->size) : 0);
    passes.append(pass);
}

namespace {
void readSlot(const Effect &effect, int slot, double time, QSizeF layerSize, Pass::Mask *mask)
{
    *mask = {};
    auto key = [slot](const char *suffix) { return effects::maskKey(slot, QLatin1StringView(suffix)); };
    mask->shape = int(effect.param(key("Shape"), time));
    if (mask->shape <= 0) {
        mask->shape = 0;
        return;
    }
    const double w = effect.param(key("Width"), time) / 100, h = effect.param(key("Height"), time) / 100;
    mask->rect = QRectF(effect.param(key("X"), time) / 100 - w / 2, effect.param(key("Y"), time) / 100 - h / 2, w, h);
    mask->feather = effect.param(key("Feather"), time);
    mask->expansion = effect.param(key("Expansion"), time);
    mask->opacity = effect.param(key("Opacity"), time) / 100;
    mask->rotation = effect.param(key("Rotation"), time);
    mask->invert = effect.param(key("Invert"), time) >= 0.5;
    mask->layerSize = layerSize;
    if (mask->shape >= maskshape::Polygon)
        mask->points = maskshape::parsePoints(effect.strings.value(key("Points")).toString());
}
}

void readMask(const Effect &effect, double time, QSizeF layerSize, Pass::Mask *mask)
{
    readSlot(effect, 1, time, layerSize, mask);
    for (int slot = 2; slot <= effects::kMaxMasks; ++slot) {
        if (!effect.params.contains(effects::maskKey(slot, QLatin1String("Shape"))))
            continue;
        Pass::Mask other;
        readSlot(effect, slot, time, layerSize, &other);
        if (other.shape == 0)
            continue;
        if (mask->shape == 0) // mask 1 deleted: the first left leads
            *mask = std::move(other);
        else
            mask->more.push_back(std::move(other));
    }
}

void apply(QImage &image, const QVector<Pass> &passes)
{
    if (passes.isEmpty() || image.isNull())
        return;
    Img current = toImg(image);
    Img before; // what came into the pass before, for a pass that reads it
    for (int index = 0; index < passes.size(); ++index) {
        const Pass &pass = passes[index];
        if (index + 1 < passes.size() && passes[index + 1].original)
            before = current;
        Img overlay;
        QImage picture = pass.image;
        if (pass.input)
            picture = Compositor::flatten(*pass.input, QSize(current.w, current.h));
        if (!picture.isNull())
            overlay = toImg(picture.scaled(current.w, current.h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        Img next;
        next.w = current.w;
        next.h = current.h;
        next.px.resize(current.px.size());
        const QImage cover = pass.channels.isEmpty() ? QImage() : channelCoverage(pass, QSize(current.w, current.h));
        const Runner runner{pass, current, picture.isNull() ? nullptr : &overlay, pass.p,
                            float(current.w) / std::max(1, current.h), {1.0f / current.w, 1.0f / current.h},
                            pass.original && !before.px.empty() ? &before : nullptr, &cover};
        parallelFor(current.h, qint64(current.w) * current.h, [&](int first, int last) {
            for (int y = first; y < last; ++y)
                for (int x = 0; x < current.w; ++x)
                    next.px[size_t(y) * current.w + x] = runner.run({(x + 0.5f) / current.w, (y + 0.5f) / current.h});
        });
        if (pass.intermediate) {
            // The GPU keeps what passes between the two passes in 8 bits.
            for (V4 &c : next.px)
                c = {std::round(clampf(c.x, 0, 1) * 255) / 255, std::round(clampf(c.y, 0, 1) * 255) / 255,
                     std::round(clampf(c.z, 0, 1) * 255) / 255, std::round(clampf(c.w, 0, 1) * 255) / 255};
        } else if (pass.mask.shape > 0) {
            // Only inside the mask: the pass mixed over what came in (or,
            // for a second pass, over what came into the first).
            const Img &under = pass.original && !before.px.empty() ? before : current;
            const QImage cover = maskCoverage(pass.mask, QSize(current.w, current.h));
            for (int y = 0; y < current.h; ++y) {
                const uchar *c = cover.constScanLine(y);
                for (int x = 0; x < current.w; ++x) {
                    const float t = c[x] / 255.0f;
                    V4 &out = next.px[size_t(y) * current.w + x];
                    const V4 &in = under.px[size_t(y) * current.w + x];
                    out = {in.x + (out.x - in.x) * t, in.y + (out.y - in.y) * t, in.z + (out.z - in.z) * t, in.w + (out.w - in.w) * t};
                }
            }
        }
        current = std::move(next);
    }
    image = fromImg(current);
}

Pass viewPass(double pan, double tilt, double fov, double aspect, int layout)
{
    Pass pass;
    pass.kind = VrView;
    double r[3][3];
    rotationRows(qDegreesToRadians(pan), qDegreesToRadians(tilt), 0, r);
    for (int i = 0; i < 3; ++i)
        put(pass, 1 + i, float(r[i][0]), float(r[i][1]), float(r[i][2]));
    const double halfX = std::tan(qDegreesToRadians(qBound(10.0, fov, 150.0)) / 2);
    put(pass, 0, float(layout));
    put(pass, 4, float(halfX), float(halfX / std::max(0.1, aspect)));
    return pass;
}

} // namespace layerfx
