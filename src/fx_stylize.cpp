#include "fx_stylize.h"

#include "compositor.h"
#include "fx_auto.h"
#include "effects.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QPainter>
#include <QRadialGradient>
#include <QSet>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <QThread>
#include <thread>
#include <vector>

static QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

namespace {

QStringList videoTracks(const QString &none)
{
    QStringList list{none};
    for (int i = 1; i <= 12; ++i)
        list << tr("Video %1").arg(i);
    return list;
}

QStringList generatorBlends()
{
    return {tr("None"), tr("Normal"), tr("Add"), tr("Multiply"), tr("Screen"), tr("Stencil Alpha")};
}

// ---- The shader's math on the CPU -------------------------------------------------

struct V4 {
    float r = 0, g = 0, b = 0, a = 0;
    V4 operator+(const V4 &o) const { return {r + o.r, g + o.g, b + o.b, a + o.a}; }
    V4 operator-(const V4 &o) const { return {r - o.r, g - o.g, b - o.b, a - o.a}; }
    V4 operator*(float k) const { return {r * k, g * k, b * k, a * k}; }
    V4 &operator+=(const V4 &o) { r += o.r; g += o.g; b += o.b; a += o.a; return *this; }
    float &operator[](int i) { return i == 0 ? r : i == 1 ? g : i == 2 ? b : a; }
};
V4 vmin(const V4 &x, const V4 &y) { return {std::min(x.r, y.r), std::min(x.g, y.g), std::min(x.b, y.b), std::min(x.a, y.a)}; }
V4 vmax(const V4 &x, const V4 &y) { return {std::max(x.r, y.r), std::max(x.g, y.g), std::max(x.b, y.b), std::max(x.a, y.a)}; }

inline float fract(float x) { return x - std::floor(x); }
inline float clamp01(float x) { return std::clamp(x, 0.0f, 1.0f); }
inline float smoothstep(float a, float b, float x)
{
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}
inline float luma(float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }
inline float luma(const V4 &c) { return luma(c.r, c.g, c.b); }
inline V4 straight(const V4 &c) { return c.a > 0 ? V4{c.r / c.a, c.g / c.a, c.b / c.a, c.a} : V4{0, 0, 0, c.a}; }
inline V4 premultiplied(float r, float g, float b, float a) { return {r * a, g * a, b * a, a}; }

float hash12(float x, float y)
{
    float p0 = fract(x * 0.1031f), p1 = fract(y * 0.1031f), p2 = fract(x * 0.1031f);
    const float d = p0 * (p1 + 33.33f) + p1 * (p2 + 33.33f) + p2 * (p0 + 33.33f);
    p0 += d;
    p1 += d;
    p2 += d;
    return fract((p0 + p1) * p2);
}

float valueNoise(float x, float y)
{
    const float ix = std::floor(x), iy = std::floor(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    const float a = hash12(ix, iy), b = hash12(ix + 1, iy), c = hash12(ix, iy + 1), d = hash12(ix + 1, iy + 1);
    const float top = a + (b - a) * fx, bottom = c + (d - c) * fx;
    return top + (bottom - top) * fy;
}

float fbm(float x, float y, float octaves)
{
    float sum = 0, amp = 0.5f, total = 0;
    for (int i = 0; i < 4 && float(i) < octaves; ++i) {
        sum += valueNoise(x, y) * amp;
        total += amp;
        x = x * 2.03f + 17;
        y = y * 2.03f + 9;
        amp *= 0.5f;
    }
    return sum / std::max(total, 0.0001f);
}

float reveal(float t, float completion, float feather)
{
    if (feather <= 0.0001f)
        return t >= completion ? 1.0f : 0.0f;
    return clamp01((feather + t - completion * (1 + feather)) / feather);
}

V4 overlay(const V4 &under, float cr, float cg, float cb, float coverage, float opacity, int mode)
{
    const float a = clamp01(coverage * opacity);
    if (mode == 0)
        return premultiplied(cr, cg, cb, a);
    if (mode == 1)
        return premultiplied(cr, cg, cb, a) + under * (1 - a);
    if (mode == 5)
        return under * a;
    const V4 u = straight(under);
    const float c[3] = {cr, cg, cb};
    float out[3];
    for (int i = 0; i < 3; ++i) {
        const float x = i == 0 ? u.r : i == 1 ? u.g : u.b;
        const float blended = mode == 2 ? std::min(x + c[i], 1.0f) : mode == 3 ? x * c[i] : x + c[i] - x * c[i];
        out[i] = x + (blended - x) * a;
    }
    return premultiplied(out[0], out[1], out[2], under.a);
}

void rgbToHsl(float r, float g, float b, float &h, float &s, float &l)
{
    const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
    l = (mx + mn) * 0.5f;
    const float d = mx - mn;
    if (d < 0.00001f) {
        h = s = 0;
        return;
    }
    s = l > 0.5f ? d / (2 - mx - mn) : d / (mx + mn);
    if (mx == r)
        h = (g - b) / d + (g < b ? 6 : 0);
    else if (mx == g)
        h = (b - r) / d + 2;
    else
        h = (r - g) / d + 4;
    h /= 6;
}

float hueChannel(float p, float q, float t)
{
    t = fract(t);
    if (t < 1.0f / 6) return p + (q - p) * 6 * t;
    if (t < 0.5f) return q;
    if (t < 2.0f / 3) return p + (q - p) * (2.0f / 3 - t) * 6;
    return p;
}

void hslToRgb(float h, float s, float l, float &r, float &g, float &b)
{
    if (s <= 0) {
        r = g = b = l;
        return;
    }
    const float q = l < 0.5f ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
    r = hueChannel(p, q, h + 1.0f / 3);
    g = hueChannel(p, q, h);
    b = hueChannel(p, q, h - 1.0f / 3);
}

float edgeDistance(float u, float v, float du, float dv)
{
    const float x = std::min(u, 1 - u) / std::max(du, 0.000001f), y = std::min(v, 1 - v) / std::max(dv, 0.000001f);
    return std::min(x, y);
}

float arith(int op, float x, float v)
{
    if (op <= 2) {
        float a = std::floor(x * 255 + 0.5f), b = std::floor(v * 255 + 0.5f), r = 0, bit = 128;
        for (int i = 0; i < 8; ++i) {
            const float ba = a >= bit ? 1 : 0, bb = b >= bit ? 1 : 0;
            a -= ba * bit;
            b -= bb * bit;
            const float o = op == 0 ? ba * bb : op == 1 ? std::max(ba, bb) : std::abs(ba - bb);
            r += o * bit;
            bit *= 0.5f;
        }
        return r / 255;
    }
    if (op == 3) return x + v;
    if (op == 4) return x - v;
    if (op == 5) return std::abs(x - v);
    if (op == 6) return std::min(x, v);
    if (op == 7) return std::max(x, v);
    if (op == 8) return x > v ? 0 : x;
    if (op == 9) return x < v ? 0 : x;
    if (op == 10) return x > v ? 1 : 0;
    if (op == 11) return x * v;
    return x + v - x * v;
}

V4 channelOf(const V4 &c, int which)
{
    const V4 s = straight(c);
    if (which == 0)
        return {s.r, s.g, s.b, c.a};
    const float v = which == 1 ? luma(s) : which == 2 ? s.r : which == 3 ? s.g : which == 4 ? s.b : c.a;
    return {v, v, v, which == 5 ? 1.0f : c.a};
}

float mixMode(int mode, float b, float s)
{
    if (mode == 1) return b * s;
    if (mode == 2) return b + s - b * s;
    if (mode == 3) return b < 0.5f ? 2 * b * s : 1 - 2 * (1 - b) * (1 - s);
    if (mode == 4) return std::abs(b - s);
    if (mode == 5) return std::min(b + s, 1.0f);
    if (mode == 6) return std::min(b, s);
    if (mode == 7) return std::max(b, s);
    return s;
}

V4 mix4(const V4 &a, const V4 &b, float t) { return a + (b - a) * t; }

// Bilinear reads with clamped edges, as the GPU's linear sampler does.
struct Sampler {
    const QImage &image;
    int w, h;
    explicit Sampler(const QImage &i) : image(i), w(i.width()), h(i.height()) {}
    V4 texel(int x, int y) const
    {
        const uchar *p = image.constScanLine(std::clamp(y, 0, h - 1)) + std::clamp(x, 0, w - 1) * 4;
        return {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f};
    }
    V4 operator()(float u, float v) const
    {
        const float x = u * w - 0.5f, y = v * h - 0.5f;
        const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
        const float fx = x - x0, fy = y - y0;
        const V4 top = texel(x0, y0) * (1 - fx) + texel(x0 + 1, y0) * fx;
        const V4 bottom = texel(x0, y0 + 1) * (1 - fx) + texel(x0 + 1, y0 + 1) * fx;
        return top * (1 - fy) + bottom * fy;
    }
};

V4 runPixel(const StyleOp &op, const Sampler &S, const Sampler *M, float u, float v)
{
    const float *p = op.p;
    const float tu = 1.0f / S.w, tv = 1.0f / S.h;
    const V4 orig = S(u, v);
    const V4 c = straight(orig);
    switch (op.kind) {
    case StyleOp::FindEdges: {
        const V4 tl = S(u - tu, v - tv), tc = S(u, v - tv), tr = S(u + tu, v - tv);
        const V4 ml = S(u - tu, v), mr = S(u + tu, v);
        const V4 bl = S(u - tu, v + tv), bc = S(u, v + tv), br = S(u + tu, v + tv);
        const V4 gx = (tr + mr * 2 + br) - (tl + ml * 2 + bl), gy = (bl + bc * 2 + br) - (tl + tc * 2 + tr);
        float out[3];
        for (int i = 0; i < 3; ++i) {
            const float x = i == 0 ? gx.r : i == 1 ? gx.g : gx.b, y = i == 0 ? gy.r : i == 1 ? gy.g : gy.b;
            const float e = clamp01(std::sqrt(x * x + y * y));
            const float line = p[0] > 0.5f ? e : 1 - e;
            const float o = i == 0 ? c.r : i == 1 ? c.g : c.b;
            out[i] = line + (o - line) * p[1];
        }
        return premultiplied(out[0], out[1], out[2], orig.a);
    }
    case StyleOp::Emboss:
    case StyleOp::ColorEmboss: {
        const float du = std::cos(p[0]) * p[1], dv = -std::sin(p[0]) * p[2];
        const V4 diff = straight(S(u + du, v + dv)) - straight(S(u - du, v - dv));
        float out[3];
        for (int i = 0; i < 3; ++i) {
            const float o = i == 0 ? c.r : i == 1 ? c.g : c.b;
            const float d = i == 0 ? diff.r : i == 1 ? diff.g : diff.b;
            const float e = op.kind == StyleOp::Emboss ? 0.5f + luma(diff) * p[3] : clamp01(o + d * p[3]);
            out[i] = clamp01(e + (o - e) * p[4]);
        }
        return premultiplied(out[0], out[1], out[2], orig.a);
    }
    case StyleOp::Replicate:
        return S(fract(u * p[0]), fract(v * p[0]));
    case StyleOp::Strobe: {
        if (p[0] > 0.5f)
            return orig * p[2];
        const float s[3] = {float(op.c1.redF()), float(op.c1.greenF()), float(op.c1.blueF())};
        const int which = int(p[1] + 0.5f);
        float out[3];
        for (int i = 0; i < 3; ++i) {
            const float x = i == 0 ? c.r : i == 1 ? c.g : c.b;
            float o = s[i];
            if (which == 1) o = x + s[i];
            else if (which == 2) o = x - s[i];
            else if (which == 3) o = x * s[i];
            else if (which == 4) o = std::abs(x - s[i]);
            else if (which == 5) o = std::max(x, s[i]);
            else if (which == 6) o = std::min(x, s[i]);
            else if (which == 7) o = x + s[i] - x * s[i];
            out[i] = clamp01(o + (x - o) * p[2]);
        }
        return premultiplied(out[0], out[1], out[2], orig.a);
    }
    case StyleOp::AlphaGlow: {
        float g = 0;
        for (int r = 1; r <= 6; ++r)
            for (int k = 0; k < 12; ++k) {
                const float a = float(k) * 0.52359877559f + float(r) * 0.3f;
                const float ou = std::cos(a) * p[0] * (float(r) / 6), ov = std::sin(a) * p[1] * (float(r) / 6);
                const float fall = p[4] > 0.5f ? 1 - (float(r) - 0.5f) / 6 : 1.0f;
                g = std::max(g, S(u + ou, v + ov).a * fall);
            }
        g = clamp01(g * p[2]);
        const float sr = op.c1.redF(), sg = op.c1.greenF(), sb = op.c1.blueF();
        float cr = sr, cg = sg, cb = sb;
        if (p[3] > 0.5f) {
            cr = float(op.c2.redF()) + (sr - float(op.c2.redF())) * g;
            cg = float(op.c2.greenF()) + (sg - float(op.c2.greenF())) * g;
            cb = float(op.c2.blueF()) + (sb - float(op.c2.blueF())) * g;
        }
        return orig + premultiplied(cr, cg, cb, g) * (1 - orig.a);
    }
    case StyleOp::BrushStrokes: {
        const float cu = std::floor(u / std::max(p[1], 0.0001f)), cv = std::floor(v / std::max(p[2], 0.0001f));
        const float h = hash12(cu + p[7], cv + p[7]);
        const float a = p[0] + (h - 0.5f) * p[5] * 1.5f;
        const float du = std::cos(a) * p[3], dv = -std::sin(a) * p[4];
        V4 sum;
        for (int i = -3; i <= 3; ++i)
            sum += S(u + du * (float(i) / 6), v + dv * (float(i) / 6));
        sum = sum * (1.0f / 7);
        return sum + (orig - sum) * p[6];
    }
    case StyleOp::RoughenEdges: {
        const float su = u / std::max(p[3], 0.0001f), sv = v / std::max(p[4], 0.0001f);
        const float n = fbm(su + p[5] * 3.7f, sv + p[5] * 3.7f, p[6]);
        const float soft = (1 - clamp01(p[2])) * 0.5f + 0.02f;
        const float d = edgeDistance(u, v, p[0], p[1]);
        const float keep = smoothstep(n - soft, n + soft, d);
        const float n2 = fbm(su + 5.2f, sv + 5.2f, p[6]);
        const float a2 = S(u + (n - 0.5f) * p[0], v + (n2 - 0.5f) * p[1]).a;
        return orig * (keep * (orig.a > 0 ? std::min(a2 / orig.a, 1.0f) : 0.0f));
    }
    case StyleOp::Texturize: {
        if (!M)
            return orig;
        const float du = std::cos(p[0]) * p[2], dv = -std::sin(p[0]) * p[3];
        const float m = luma((*M)(u + du, v + dv)) - luma((*M)(u - du, v - dv));
        const float k = 1 + m * p[1] * 2;
        return premultiplied(clamp01(c.r * k), clamp01(c.g * k), clamp01(c.b * k), orig.a);
    }
    case StyleOp::BlockDissolve: {
        const float cu = std::floor(u / std::max(p[1], 0.0001f)), cv = std::floor(v / std::max(p[2], 0.0001f));
        return orig * reveal(hash12(cu + p[4], cv + p[4]), p[0], p[3]);
    }
    case StyleOp::GradientWipe: {
        float g = p[3] > 0.5f && M ? luma(straight((*M)(u, v))) : luma(c);
        if (p[2] > 0.5f)
            g = 1 - g;
        return orig * reveal(g, p[0], p[1]);
    }
    case StyleOp::LinearWipe: {
        const float dx = std::sin(p[1]), dy = -std::cos(p[1]);
        const float extent = 0.5f * (std::abs(dx) * p[3] + std::abs(dy) * p[4]);
        const float s = (u - 0.5f) * p[3] * dx + (v - 0.5f) * p[4] * dy;
        const float t = 0.5f + s / std::max(2 * extent, 0.0001f);
        return orig * reveal(t, p[0], p[2] / std::max(2 * extent, 0.0001f));
    }
    case StyleOp::RadialWipe: {
        const float dx = (u - p[2]) * p[6], dy = (v - p[3]) * p[7];
        const float theta = std::atan2(dx, -dy);
        float t = fract((theta - p[1]) / 6.28318530718f + 1);
        const int type = int(p[4] + 0.5f);
        if (type == 1)
            t = 1 - t;
        else if (type == 2)
            t = std::min(t, 1 - t) * 2;
        return orig * reveal(t, p[0], p[5]);
    }
    case StyleOp::VenetianBlinds: {
        const float s = u * p[4] * std::cos(p[1]) + v * p[5] * std::sin(p[1]);
        const float t = fract(s / std::max(p[2], 0.0001f));
        return orig * reveal(t, p[0], p[3] / std::max(p[2], 0.0001f));
    }
    case StyleOp::EdgeFeather: {
        const float d = clamp01(edgeDistance(u, v, p[0], p[1]));
        return orig * (d * d * (3 - 2 * d));
    }
    case StyleOp::ChannelBlur: {
        V4 sum, total;
        for (int i = -8; i <= 8; ++i)
            for (int ch = 0; ch < 4; ++ch) {
                const float radius = p[ch], x = float(i) / 8 * radius, sigma = std::max(radius / 3, 0.0001f);
                const float w = std::exp(-0.5f * x * x / (sigma * sigma));
                V4 s = S(u + p[4] * x, v + p[5] * x);
                sum[ch] += s[ch] * w;
                total[ch] += w;
            }
        V4 out{sum.r / total.r, sum.g / total.g, sum.b / total.b, sum.a / total.a};
        out.r = std::min(out.r, out.a);
        out.g = std::min(out.g, out.a);
        out.b = std::min(out.b, out.a);
        return out;
    }
    case StyleOp::Convolution: {
        V4 sum;
        int k = 0;
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i, ++k)
                sum += (i == 0 && j == 0 ? orig : S(u + i * tu, v + j * tv)) * p[k];
        const float scale = std::abs(p[10]) > 0.0001f ? p[10] : 1.0f;
        auto ch = [&](float x) { return std::min(clamp01(x / scale + p[9]), orig.a); };
        return {ch(sum.r), ch(sum.g), ch(sum.b), orig.a};
    }
    case StyleOp::Median: {
        const float ru = p[0], rv = p[1];
        V4 v0 = S(u - ru, v - rv), v1 = S(u, v - rv), v2 = S(u + ru, v - rv);
        V4 v3 = S(u - ru, v), v4 = orig, v5 = S(u + ru, v);
        V4 v6 = S(u - ru, v + rv), v7 = S(u, v + rv), v8 = S(u + ru, v + rv);
        auto sort2 = [](V4 &a, V4 &b) { const V4 t = vmin(a, b); b = vmax(a, b); a = t; };
        sort2(v1, v2); sort2(v4, v5); sort2(v7, v8);
        sort2(v0, v1); sort2(v3, v4); sort2(v6, v7);
        sort2(v1, v2); sort2(v4, v5); sort2(v7, v8);
        v3 = vmax(v0, v3);
        v5 = vmin(v5, v8);
        sort2(v4, v7);
        v6 = vmax(v3, v6);
        v4 = vmax(v1, v4);
        v2 = vmin(v2, v5);
        v4 = vmin(v4, v7);
        sort2(v4, v2);
        v4 = vmax(v6, v4);
        v4 = vmin(v4, v2);
        if (p[2] < 0 || std::abs(luma(v4) - luma(orig)) > p[2])
            return v4;
        return orig;
    }
    case StyleOp::NoiseHls: {
        const float cu = std::floor(u / std::max(p[4], 0.000001f)), cv = std::floor(v / std::max(p[5], 0.000001f));
        float nh = hash12(cu + p[6] * 7, cv + 1) - 0.5f;
        float nl = hash12(cu + p[6] * 7, cv + 2) - 0.5f;
        float ns = hash12(cu + p[6] * 7, cv + 3) - 0.5f;
        if (p[7] > 0.5f) {
            nh *= std::abs(nh) * 2;
            nl *= std::abs(nl) * 2;
            ns *= std::abs(ns) * 2;
        }
        float h, s, l;
        rgbToHsl(clamp01(c.r), clamp01(c.g), clamp01(c.b), h, s, l);
        h = fract(h + nh * p[0] + 1);
        s = clamp01(s + ns * p[2] * 2);
        l = clamp01(l + nl * p[1] * 2);
        float r, g, b;
        hslToRgb(h, s, l, r, g, b);
        return premultiplied(r, g, b, orig.a);
    }
    case StyleOp::Grain: {
        // Film grain: soft value noise a grain wide, strongest in the
        // midtones (film's grain hides in deep shadow and clipped white),
        // with some color noise per channel when asked.
        const float gu = u / std::max(p[1], 0.000001f) + p[3] * 13, gv = v / std::max(p[2], 0.000001f) + p[3] * 7;
        const float nl = (valueNoise(gu, gv) - 0.5f) * 2;
        const float l = luma(c);
        const float weight = 1 - p[5] * (2 * l - 1) * (2 * l - 1);
        const float d = nl * p[0] * weight;
        float rgb[3] = {c.r, c.g, c.b};
        for (int i = 0; i < 3; ++i) {
            const float nc = p[4] > 0 ? (valueNoise(gu + 31.7f * (i + 1), gv - 17.3f * (i + 1)) - 0.5f) * 2 : nl;
            rgb[i] = clamp01(rgb[i] + d + (nc - nl) * p[4] * p[0] * weight);
        }
        return premultiplied(rgb[0], rgb[1], rgb[2], orig.a);
    }
    case StyleOp::Hold:
        return S(fract(u + p[0] + p[1] * v + 1), fract(v + p[2] + 1));
    case StyleOp::BevelEdges:
    case StyleOp::BevelAlpha: {
        float nx = 0, ny = 0;
        if (op.kind == StyleOp::BevelEdges) {
            const float du = std::min(u, 1 - u) / std::max(p[0], 0.000001f), dv = std::min(v, 1 - v) / std::max(p[1], 0.000001f);
            if (std::min(du, dv) < 1) {
                if (du < dv)
                    nx = u < 0.5f ? -1 : 1;
                else
                    ny = v < 0.5f ? -1 : 1;
            }
        } else {
            nx = -(S(u + p[0], v).a - S(u - p[0], v).a);
            ny = -(S(u, v + p[1]).a - S(u, v - p[1]).a);
        }
        const float s = (nx * std::sin(p[2]) - ny * std::cos(p[2])) * p[3];
        const float lc[3] = {float(op.c1.redF()), float(op.c1.greenF()), float(op.c1.blueF())};
        float out[3];
        for (int i = 0; i < 3; ++i) {
            const float x = i == 0 ? c.r : i == 1 ? c.g : c.b;
            out[i] = clamp01(x + lc[i] * std::max(s, 0.0f) - x * std::max(-s, 0.0f));
        }
        return premultiplied(out[0], out[1], out[2], orig.a);
    }
    case StyleOp::Checkerboard: {
        const float qx = std::floor((u - p[0]) * p[4] / std::max(p[2], 0.0001f));
        const float qy = std::floor((v - p[1]) * p[5] / std::max(p[3], 0.0001f));
        const float m = qx + qy - 2 * std::floor((qx + qy) / 2);
        return overlay(orig, op.c1.redF(), op.c1.greenF(), op.c1.blueF(), m < 0.5f ? 1 : 0, p[6], int(p[7] + 0.5f));
    }
    case StyleOp::Circle: {
        const float d = std::hypot((u - p[0]) * p[4], (v - p[1]) * p[5]);
        float a = 1 - smoothstep(p[2] - p[3] * 0.5f - 0.5f, p[2] + p[3] * 0.5f + 0.5f, d);
        if (p[6] > 0.5f)
            a = 1 - a;
        return overlay(orig, op.c1.redF(), op.c1.greenF(), op.c1.blueF(), a, p[7], int(p[8] + 0.5f));
    }
    case StyleOp::Ellipse: {
        const float rx = std::max(p[2] * 0.5f, 0.5f), ry = std::max(p[3] * 0.5f, 0.5f);
        const float r = std::hypot((u - p[0]) * p[6] / rx, (v - p[1]) * p[7] / ry);
        const float ring = std::abs(r - 1) * std::min(rx, ry);
        const float soft = p[5] * p[4] * 0.5f + 0.5f;
        const float a = 1 - smoothstep(p[4] * 0.5f - soft, p[4] * 0.5f + soft, ring);
        const float inner = clamp01((r - 1) * std::min(rx, ry) / std::max(p[4], 1.0f) + 0.5f);
        auto mixc = [&](float x, float y) { return x + (y - x) * inner; };
        return overlay(orig, mixc(op.c1.redF(), op.c2.redF()), mixc(op.c1.greenF(), op.c2.greenF()),
                       mixc(op.c1.blueF(), op.c2.blueF()), a, p[8], int(p[9] + 0.5f));
    }
    case StyleOp::Grid: {
        auto fmod = [](float x, float m) { return x - m * std::floor(x / m); };
        const float mx = fmod((u - p[0]) * p[5], std::max(p[2], 1.0f)), my = fmod((v - p[1]) * p[6], std::max(p[3], 1.0f));
        float line = std::max(1 - smoothstep(p[4] - 0.5f, p[4] + 0.5f, mx), 1 - smoothstep(p[4] - 0.5f, p[4] + 0.5f, my));
        if (p[9] > 0.5f)
            line = 1 - line;
        return overlay(orig, op.c1.redF(), op.c1.greenF(), op.c1.blueF(), line, p[7], int(p[8] + 0.5f));
    }
    case StyleOp::CellPattern: {
        const float px = u * p[1] / std::max(p[0], 1.0f), py = v * p[2] / std::max(p[0], 1.0f);
        const float bx = std::floor(px), by = std::floor(py);
        float f1 = 8, f2 = 8, id = 0;
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                const float cx = bx + i, cy = by + j;
                const float ptx = cx + hash12(cx + p[3] * 13, cy + p[3] * 13), pty = cy + hash12(cx + 31 + p[3] * 13, cy + 31 + p[3] * 13);
                const float d = std::hypot(px - ptx, py - pty);
                if (d < f1) {
                    f2 = f1;
                    f1 = d;
                    id = hash12(cx + 71, cy + 71);
                } else if (d < f2) {
                    f2 = d;
                }
            }
        const int type = int(p[4] + 0.5f);
        float g = type == 1 ? id : type == 2 ? clamp01((f2 - f1) * 2) : clamp01(1 - f1);
        g = clamp01((g - 0.5f) * p[5] + 0.5f);
        return overlay(orig, g, g, g, 1, p[6], int(p[7] + 0.5f));
    }
    case StyleOp::DifferenceMatte: {
        if (!M)
            return orig;
        const V4 m = straight((*M)(u, v));
        const float d = std::sqrt((c.r - m.r) * (c.r - m.r) + (c.g - m.g) * (c.g - m.g) + (c.b - m.b) * (c.b - m.b)) / 1.7320508f;
        const float keep = smoothstep(p[0], p[0] + std::max(p[1], 0.001f), d);
        return p[2] > 0.5f ? V4{keep, keep, keep, 1} : orig * keep;
    }
    case StyleOp::NonRedKey: {
        float r = c.r, g = c.g, b = c.b;
        const float k = std::max(g, b) - r;
        const float keep = 1 - smoothstep(p[0] - std::max(p[1], 0.001f), p[0], k);
        if (p[2] > 0.5f)
            g = std::min(g, std::max(r, b));
        if (p[3] > 0.5f)
            b = std::min(b, std::max(r, g));
        const float a = orig.a * keep;
        return p[4] > 0.5f ? V4{a, a, a, 1} : premultiplied(r, g, b, a);
    }
    case StyleOp::RemoveMatte: {
        float r = c.r, g = c.g, b = c.b;
        if (orig.a > 0 && p[0] > 0.5f) {
            r = (r - (1 - orig.a)) / orig.a;
            g = (g - (1 - orig.a)) / orig.a;
            b = (b - (1 - orig.a)) / orig.a;
        } else if (orig.a > 0) {
            r /= orig.a;
            g /= orig.a;
            b /= orig.a;
        }
        return premultiplied(clamp01(r), clamp01(g), clamp01(b), orig.a);
    }
    case StyleOp::CompoundBlur: {
        if (!M)
            return orig;
        float g = luma(straight((*M)(u, v)));
        if (p[2] > 0.5f)
            g = 1 - g;
        V4 sum = orig;
        for (int i = 1; i < 24; ++i) {
            const float f = std::sqrt(float(i) / 23), a = float(i) * 2.39996323f;
            sum += S(u + std::cos(a) * p[0] * g * f, v + std::sin(a) * p[1] * g * f);
        }
        return sum * (1.0f / 24);
    }
    case StyleOp::CameraView: {
        struct V3 { float x, y, z; };
        auto turn = [&](V3 v) {
            v = {v.x * std::cos(p[0]) + v.z * std::sin(p[0]), v.y, -v.x * std::sin(p[0]) + v.z * std::cos(p[0])};
            v = {v.x, v.y * std::cos(p[1]) - v.z * std::sin(p[1]), v.y * std::sin(p[1]) + v.z * std::cos(p[1])};
            return V3{v.x * std::cos(p[2]) - v.y * std::sin(p[2]), v.x * std::sin(p[2]) + v.y * std::cos(p[2]), v.z};
        };
        auto dot = [](V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
        const V3 ax = turn({1, 0, 0}), ay = turn({0, 1, 0}), n = turn({0, 0, 1});
        const float zoom = std::max(p[5], 0.001f);
        const V3 r{(u - 0.5f) * p[6] / zoom, (v - 0.5f) * p[7] / zoom, p[3]};
        const V3 c{0, 0, p[4]};
        const float denom = dot(r, n);
        if (std::abs(denom) <= 0.00001f)
            return {};
        const float t = dot(c, n) / denom;
        const V3 hit{r.x * t - c.x, r.y * t - c.y, r.z * t - c.z};
        const float qu = dot(hit, ax) / p[6] + 0.5f, qv = dot(hit, ay) / p[7] + 0.5f;
        if (t > 0 && qu >= 0 && qv >= 0 && qu <= 1 && qv <= 1)
            return S(qu, qv);
        return {};
    }
    case StyleOp::NoiseAlpha: {
        const float cu = std::floor(u / std::max(p[4], 0.000001f)), cv = std::floor(v / std::max(p[5], 0.000001f));
        float n = hash12(cu + p[1] * 7, cv + 5);
        if (p[3] > 0.5f)
            n = n * n;
        const float a = p[2] > 0.5f ? clamp01(orig.a + (n - 0.5f) * 2 * p[0]) : orig.a * (1 - p[0] * n);
        return premultiplied(c.r, c.g, c.b, a);
    }
    case StyleOp::WriteOn: {
        const V4 m = M ? (*M)(u, v) : V4{};
        const int style = int(p[0] + 0.5f);
        return style == 1 ? m : style == 2 ? orig * m.a : m + orig * (1 - m.a);
    }
    case StyleOp::Arithmetic: {
        const int which = int(p[0] + 0.5f);
        return premultiplied(clamp01(arith(which, c.r, p[1])), clamp01(arith(which, c.g, p[2])), clamp01(arith(which, c.b, p[3])), orig.a);
    }
    case StyleOp::Blend: {
        const V4 mm = M ? (*M)(u, v) : V4{};
        const V4 m = straight(mm);
        const int mode = int(p[0] + 0.5f);
        if (mode == 0)
            return mix4(mm, orig, p[1]);
        float o[3];
        const float cc[3] = {c.r, c.g, c.b}, mc[3] = {m.r, m.g, m.b};
        for (int i = 0; i < 3; ++i) {
            const float tinted = mc[i] - luma(m) + luma(c);
            o[i] = mode == 1 ? tinted : mode == 2 ? cc[i] + (tinted - cc[i]) * 0.5f : mode == 3 ? std::min(cc[i], mc[i]) : std::max(cc[i], mc[i]);
            o[i] = clamp01(o[i] + (cc[i] - o[i]) * p[1]);
        }
        return premultiplied(o[0], o[1], o[2], orig.a);
    }
    case StyleOp::Calculations: {
        V4 a = channelOf(orig, int(p[0] + 0.5f));
        if (p[1] > 0.5f)
            a = {1 - a.r, 1 - a.g, 1 - a.b, a.a};
        V4 b = channelOf(M ? (*M)(u, v) : V4{}, int(p[2] + 0.5f));
        if (p[3] > 0.5f)
            b = {1 - b.r, 1 - b.g, 1 - b.b, b.a};
        const int mode = int(p[5] + 0.5f);
        const float k = p[4] * b.a;
        const float alpha = p[6] > 0.5f ? orig.a : std::max(orig.a, b.a * p[4]);
        auto ch = [&](float x, float y) { return clamp01(x + (mixMode(mode, x, y) - x) * k); };
        return premultiplied(ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), alpha);
    }
    case StyleOp::CompoundArithmetic: {
        const V4 mm = M ? (*M)(u, v) : V4{};
        const V4 m = straight(mm);
        const int which = int(p[0] + 0.5f);
        auto ch = [&](float x, float y) {
            const float o = which == 0 ? y : which == 1 ? x + y : which == 2 ? x - y : which == 3 ? x * y : which == 4 ? std::abs(x - y)
                          : which == 5 ? std::min(x, y) : which == 6 ? std::max(x, y) : x + y - x * y;
            return clamp01(o);
        };
        const float a = p[1] > 0.5f ? std::max(orig.a, mm.a) : orig.a;
        return mix4(premultiplied(ch(c.r, m.r), ch(c.g, m.g), ch(c.b, m.b), a), orig, p[2]);
    }
    case StyleOp::SetMatte: {
        float k = channelOf(M ? (*M)(u, v) : V4{}, int(p[0] + 0.5f)).r;
        if (p[1] > 0.5f)
            k = 1 - k;
        return orig * k;
    }
    case StyleOp::SolidComposite: {
        const float cr = op.c1.redF(), cg = op.c1.greenF(), cb = op.c1.blueF();
        const V4 under = premultiplied(cr, cg, cb, p[1]);
        const V4 over = orig * p[0];
        const int mode = int(p[2] + 0.5f);
        if (mode == 0)
            return over + under * (1 - over.a);
        const V4 so = straight(over);
        const float a = std::max(over.a, under.a);
        auto ch = [&](float base, float x) { return base + (mixMode(mode, base, x) - base) * over.a; };
        return premultiplied(ch(cr, so.r), ch(cg, so.g), ch(cb, so.b), a);
    }
    case StyleOp::EyedropperFill: {
        V4 sum;
        for (int j = -2; j <= 2; ++j)
            for (int i = -2; i <= 2; ++i)
                sum += S(p[0] + i * 0.5f * p[2], p[1] + j * 0.5f * p[3]);
        const V4 fill = straight(sum * (1.0f / 25));
        const float a = p[4] > 0.5f ? orig.a : 1.0f;
        return mix4(premultiplied(fill.r, fill.g, fill.b, a), orig, p[5]);
    }
    case StyleOp::ImageMatte: {
        const V4 m = M ? (*M)(u, v) : V4{};
        float k = p[0] > 0.5f ? luma(straight(m)) * m.a : m.a;
        if (p[1] > 0.5f)
            k = 1 - k;
        return orig * k;
    }
    case StyleOp::Sharpen: {
        const V4 around = S(u + tu, v) + S(u - tu, v) + S(u, v + tv) + S(u, v - tv);
        const V4 r = orig * (1 + 4 * p[0]) - around * p[0];
        return {std::clamp(r.r, 0.f, orig.a), std::clamp(r.g, 0.f, orig.a), std::clamp(r.b, 0.f, orig.a), orig.a};
    }
    case StyleOp::Unsharp: {
        const float sigma = std::max(p[1], 0.1f);
        V4 sum{0, 0, 0, 0};
        float total = 0;
        for (int j = -3; j <= 3; ++j)
            for (int i = -3; i <= 3; ++i) {
                const float ox = i * 0.75f, oy = j * 0.75f, w = std::exp(-0.5f * (ox * ox + oy * oy));
                sum = sum + S(u + ox * sigma * tu, v + oy * sigma * tv) * w;
                total += w;
            }
        const V4 diff = orig - sum * (1 / total);
        if (std::abs(0.2126f * diff.r + 0.7152f * diff.g + 0.0722f * diff.b) <= p[2])
            return orig;
        const V4 r = orig + diff * p[0];
        return {std::clamp(r.r, 0.f, orig.a), std::clamp(r.g, 0.f, orig.a), std::clamp(r.b, 0.f, orig.a), orig.a};
    }
    case StyleOp::Mosaic: {
        const float nx = std::max(p[0], 1.f), ny = std::max(p[1], 1.f);
        return S((std::floor(u * nx) + 0.5f) / nx, (std::floor(v * ny) + 0.5f) / ny);
    }
    case StyleOp::Noise: {
        const float qx = std::floor(u / tu) + p[2] * 17, qy = std::floor(v / tv) + p[2] * 31;
        const auto h = [&](float a, float b, float k) { const float x = std::sin(qx * a + qy * b) * k; return x - std::floor(x) - 0.5f; };
        const float n1 = h(12.9898f, 78.233f, 43758.5453f);
        const float ng = p[1] > 0.5f ? h(39.3468f, 11.1353f, 24634.6345f) : n1;
        const float nb = p[1] > 0.5f ? h(73.156f, 52.235f, 31415.9265f) : n1;
        return premultiplied(clamp01(c.r + n1 * p[0]), clamp01(c.g + ng * p[0]), clamp01(c.b + nb * p[0]), orig.a);
    }
    case StyleOp::Vignette: {
        const float d = std::hypot(u - 0.5f, v - 0.5f) * 1.4142f;
        const float e0 = p[1], e1 = p[1] + std::max(p[2], 0.02f);
        const float t = clamp01((d - e0) / (e1 - e0)), edge = t * t * (3 - 2 * t);
        const float k = 1 + p[0] * edge;
        return premultiplied(clamp01(c.r * k), clamp01(c.g * k), clamp01(c.b * k), orig.a);
    }
    case StyleOp::DirectionalBlur: {
        const float dx = std::cos(p[2]) * p[0], dy = std::sin(p[2]) * p[1];
        V4 sum{0, 0, 0, 0};
        for (int i = 0; i < 17; ++i) {
            const float t = i / 16.0f - 0.5f;
            sum = sum + S(u + dx * t, v + dy * t);
        }
        return sum * (1 / 17.0f);
    }
    case StyleOp::Mirror: {
        const float nx = std::cos(p[2]), ny = std::sin(p[2]);
        float qu = u, qv = v;
        const float side = (qu - p[0]) * nx + (qv - p[1]) * ny;
        if (side > 0) {
            qu -= 2 * side * nx;
            qv -= 2 * side * ny;
        }
        return S(qu, qv);
    }
    default:
        return orig;
    }
}

// Image Matte Key's still, read once per file and change.
QImage matteImage(const QString &path)
{
    static QMutex mutex;
    static QHash<QString, QImage> cache;
    const QFileInfo info(path);
    const QString key = path + "|" + QString::number(info.lastModified().toMSecsSinceEpoch());
    QMutexLocker lock(&mutex);
    if (!cache.contains(key)) {
        if (cache.size() > 8)
            cache.clear();
        cache.insert(key, QImage(path).convertToFormat(QImage::Format_ARGB32_Premultiplied));
    }
    return cache.value(key);
}

std::shared_ptr<FrameLayers> imageMap(const QImage &image, float lw, float lh)
{
    auto map = std::make_shared<FrameLayers>();
    map->width = int(std::lround(lw));
    map->height = int(std::lround(lh));
    map->transparent = true;
    Layer picture;
    picture.kind = Layer::Image;
    picture.image = image;
    picture.size = QSizeF(map->width, map->height);
    picture.center = QPointF(map->width / 2.0, map->height / 2.0);
    map->layers.append(picture);
    return map;
}

// Write-on's strokes: a dab every Brush Spacing along the brush's path, from
// its first keyframe (or Stroke Length back) up to `time`, on a transparent
// picture the layer's size.
QImage writeOnStrokes(const Effect &e, double time, double fps, QSizeF layer)
{
    const double scale = qMin(1.0, 1280.0 / qMax(1.0, qMax(layer.width(), layer.height())));
    QImage image((layer * scale).toSize().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    double start = time;
    for (const char *key : {"x", "y"})
        if (const auto it = e.params.find(key); it != e.params.end() && it->animated())
            start = qMin(start, it->keys.first().time);
    if (const double length = e.param("length", time); length > 0)
        start = qMax(start, time - length * fps);
    const double spacing = qMax(0.001, e.param("spacing", time)) * fps;
    const double radius = qMax(0.5, e.param("size", time) / 2 * scale);
    const double hardness = qBound(0.0, e.param("hardness", time) / 100, 0.999);
    QColor color(e.strings.value("color", "#ffffff").toString());
    color.setAlphaF(qBound(0.0, e.param("opacity", time), 1.0));
    QColor clear = color;
    clear.setAlpha(0);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    const int steps = qMin(4000, int(std::floor((time - start) / spacing)) + 1);
    for (int i = 0; i < steps; ++i) {
        const double t = time - (steps - 1 - i) * spacing;
        const QPointF at((layer.width() / 2 + e.param("x", t)) * scale, (layer.height() / 2 + e.param("y", t)) * scale);
        QRadialGradient dab(at, radius);
        dab.setColorAt(0, color);
        dab.setColorAt(hardness, color);
        dab.setColorAt(1, clear);
        p.setBrush(dab);
        p.drawEllipse(at, radius, radius);
    }
    return image;
}

}

namespace stylize {

void appendCatalog(QVector<EffectDef> &d)
{
    const QString stylize = "Video Effects/Stylize", time = "Video Effects/Time", transform = "Video Effects/Transform";
    const QString transition = "Video Effects/Transition", video = "Video Effects/Video", obsolete = "Video Effects/Obsolete";
    const QStringList blends = generatorBlends();

    // ---- Stylize ----
    d.append({"alphaGlow", tr("Alpha Glow"), stylize, true, false,
              {{"glow", tr("Glow"), 10, 0, 255, 0.5, 1, ""},
               {"brightness", tr("Brightness"), 255, 0, 255, 1, 0, ""},
               {"useEnd", tr("Use End Color"), 0, 0, 1, 1, 0, "", {}, false},
               {"fadeOut", tr("Fade Out"), 1, 0, 1, 1, 0, "", {}, false}},
              {{"start", tr("Start Color"), "#ffffff", "color"}, {"end", tr("End Color"), "#ffd040", "color"}}});
    d.append({"brushStrokes", tr("Brush Strokes"), stylize, true, false,
              {{"angle", tr("Stroke Angle"), 135, -36000, 36000, 1, 1, "°"},
               {"size", tr("Brush Size"), 2, 0, 5, 0.1, 1, ""},
               {"length", tr("Stroke Length"), 4, 0, 40, 0.5, 1, ""},
               {"density", tr("Stroke Density"), 1, 0.1, 2, 0.05, 2, ""},
               {"randomness", tr("Stroke Randomness"), 1, 0, 2, 0.05, 2, ""},
               {"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"}}, {}});
    d.append({"colorEmboss", tr("Color Emboss"), stylize, true, false,
              {{"direction", tr("Direction"), 45, -36000, 36000, 1, 1, "°"},
               {"relief", tr("Relief"), 1.5, 0, 10, 0.05, 2, ""},
               {"contrast", tr("Contrast"), 100, 0, 500, 1, 0, ""},
               {"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"}}, {}});
    d.append({"findEdges", tr("Find Edges"), stylize, true, false,
              {{"invert", tr("Invert"), 0, 0, 1, 1, 0, "", {}, false},
               {"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"}}, {}});
    d.append({"replicate", tr("Replicate"), stylize, true, false,
              {{"count", tr("Count"), 2, 2, 16, 1, 0, ""}}, {}});
    d.append({"roughenEdges", tr("Roughen Edges"), stylize, true, false,
              {{"border", tr("Border"), 8, 0, 500, 0.5, 1, ""},
               {"sharpness", tr("Edge Sharpness"), 1, 0, 10, 0.05, 2, ""},
               {"scale", tr("Scale"), 100, 10, 2000, 1, 1, " %"},
               {"complexity", tr("Complexity"), 2, 1, 4, 1, 0, ""},
               {"evolution", tr("Evolution"), 0, -36000, 36000, 1, 1, "°"}}, {}});
    d.append({"strobeLight", tr("Strobe Light"), stylize, true, false,
              {{"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"},
               {"duration", tr("Strobe Duration"), 0.05, 0, 10, 0.01, 2, tr(" sec")},
               {"period", tr("Strobe Period"), 0.5, 0.01, 10, 0.01, 2, tr(" sec")},
               {"probability", tr("Random Strobe Probability"), 0, 0, 100, 0.5, 1, " %"},
               {"mode", tr("Strobe"), 0, 0, 1, 1, 0, "", {tr("Operates On Color Only"), tr("Makes Layer Transparent")}, false},
               {"operator", tr("Strobe Operator"), 0, 0, 7, 1, 0, "",
                {tr("Copy"), tr("Add"), tr("Subtract"), tr("Multiply"), tr("Difference"), tr("Maximum"), tr("Minimum"), tr("Screen")}, false}},
              {{"color", tr("Strobe Color"), "#ffffff", "color"}}});
    d.append({"emboss", tr("Emboss"), obsolete, true, false,
              {{"direction", tr("Direction"), 45, -36000, 36000, 1, 1, "°"},
               {"relief", tr("Relief"), 1, 0, 10, 0.05, 2, ""},
               {"contrast", tr("Contrast"), 100, 0, 500, 1, 0, ""},
               {"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"}}, {}});
    d.append({"texturize", tr("Texturize"), obsolete, true, false,
              {{"layer", tr("Texture Layer"), 0, 0, 12, 1, 0, "", videoTracks(tr("None")), false},
               {"direction", tr("Light Direction"), 135, -36000, 36000, 1, 1, "°"},
               {"contrast", tr("Texture Contrast"), 1, 0, 2, 0.05, 2, ""}}, {}});

    // ---- Time ----
    d.append({"echo", tr("Echo"), time, true, false,
              {{"time", tr("Echo Time (seconds)"), -0.033, -5, 5, 0.001, 3, ""},
               {"count", tr("Number Of Echoes"), 1, 0, 30, 1, 0, "", {}, false},
               {"start", tr("Starting Intensity"), 1, 0, 1, 0.01, 2, ""},
               {"decay", tr("Decay"), 1, 0, 1, 0.01, 2, ""},
               {"operator", tr("Echo Operator"), 0, 0, 6, 1, 0, "",
                {tr("Add"), tr("Maximum"), tr("Minimum"), tr("Screen"), tr("Composite In Back"), tr("Composite In Front"), tr("Blend")}, false}},
              {}});
    d.append({"posterizeTime", tr("Posterize Time"), time, true, false,
              {{"rate", tr("Frame Rate"), 12, 0.1, 99, 0.1, 1, ""}}, {}});

    // ---- Transform ----
    d.append({"autoReframe", tr("Auto Reframe"), transform, true, false,
              {{"preset", tr("Motion Tracking"), 1, 0, 2, 1, 0, "", {tr("Slower Motion"), tr("Default"), tr("Faster Motion")}, false},
               {"offsetX", tr("Reframe Offset X"), 0, -8000, 8000, 1, 1, ""},
               {"offsetY", tr("Reframe Offset Y"), 0, -8000, 8000, 1, 1, ""},
               {"scale", tr("Reframe Scale"), 100, 50, 400, 1, 1, " %"}}, {}});
    d.append({"edgeFeather", tr("Edge Feather"), transform, true, false,
              {{"amount", tr("Amount"), 50, 0, 1000, 0.5, 1, ""}}, {}});
    d.append({"horizontalHold", tr("Horizontal Hold"), obsolete, true, false,
              {{"offset", tr("Offset"), 0, -100, 100, 0.5, 1, " %"},
               {"skew", tr("Skew"), 0, -100, 100, 0.5, 1, " %"}}, {}});
    d.append({"verticalHold", tr("Vertical Hold"), obsolete, true, false,
              {{"speed", tr("Roll Speed"), 1, -10, 10, 0.05, 2, tr(" per sec")}}, {}});

    // ---- Transition ----
    d.append({"blockDissolve", tr("Block Dissolve"), transition, true, false,
              {{"completion", tr("Transition Completion"), 0, 0, 100, 0.5, 1, " %"},
               {"width", tr("Block Width"), 10, 1, 4000, 0.5, 1, ""},
               {"height", tr("Block Height"), 10, 1, 4000, 0.5, 1, ""},
               {"feather", tr("Feather"), 0, 0, 100, 0.5, 1, ""},
               {"seed", tr("Random Seed"), 0, 0, 1000, 1, 0, "", {}, false}}, {}});
    d.append({"gradientWipe", tr("Gradient Wipe"), transition, true, false,
              {{"completion", tr("Transition Completion"), 0, 0, 100, 0.5, 1, " %"},
               {"softness", tr("Transition Softness"), 0, 0, 100, 0.5, 1, " %"},
               {"layer", tr("Gradient Layer"), 0, 0, 12, 1, 0, "", videoTracks(tr("This Clip")), false},
               {"invert", tr("Invert Gradient"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
    d.append({"linearWipe", tr("Linear Wipe"), transition, true, false,
              {{"completion", tr("Transition Completion"), 0, 0, 100, 0.5, 1, " %"},
               {"angle", tr("Wipe Angle"), 90, -36000, 36000, 1, 1, "°"},
               {"feather", tr("Feather"), 0, 0, 2000, 0.5, 1, ""}}, {}});
    d.append({"radialWipe", tr("Radial Wipe"), obsolete, true, false,
              {{"completion", tr("Transition Completion"), 0, 0, 100, 0.5, 1, " %"},
               {"start", tr("Start Angle"), 0, -36000, 36000, 1, 1, "°"},
               {"x", tr("Wipe Center X"), 0, -8000, 8000, 1, 1, ""},
               {"y", tr("Wipe Center Y"), 0, -8000, 8000, 1, 1, ""},
               {"wipe", tr("Wipe"), 0, 0, 2, 1, 0, "", {tr("Clockwise"), tr("Counterclockwise"), tr("Both")}, false},
               {"feather", tr("Feather"), 0, 0, 2000, 0.5, 1, ""}}, {}});
    d.append({"venetianBlinds", tr("Venetian Blinds"), obsolete, true, false,
              {{"completion", tr("Transition Completion"), 0, 0, 100, 0.5, 1, " %"},
               {"direction", tr("Direction"), 0, -36000, 36000, 1, 1, "°"},
               {"width", tr("Width"), 20, 1, 2000, 0.5, 1, ""},
               {"feather", tr("Feather"), 0, 0, 1000, 0.5, 1, ""}}, {}});

    // ---- Video: burn-ins drawn over the clip (fx_time.cpp) ----
    const QStringList aligns{tr("Left"), tr("Center"), tr("Right")};
    d.append({"simpleText", tr("Simple Text"), video, true, false,
              {{"x", tr("Position X"), 50, -100, 200, 0.2, 1, " %"},
               {"y", tr("Position Y"), 50, -100, 200, 0.2, 1, " %"},
               {"size", tr("Size"), 15, 1, 100, 0.5, 1, " %"},
               {"align", tr("Text Alignment"), 1, 0, 2, 1, 0, "", aligns, false},
               {"background", tr("Background Opacity"), 0, 0, 100, 0.5, 1, " %"}},
              {{"text", tr("Text"), tr("Simple Text"), "text"}, {"color", tr("Color"), "#ffffff", "color"}}});
    d.append({"metadataBurnIn", tr("Metadata & Timecode Burn-in"), video, true, false,
              {{"topLeft", tr("Top Left"), 3, 0, 6, 1, 0, "", {}, false},
               {"topRight", tr("Top Right"), 1, 0, 6, 1, 0, "", {}, false},
               {"bottomLeft", tr("Bottom Left"), 0, 0, 6, 1, 0, "", {}, false},
               {"bottomRight", tr("Bottom Right"), 2, 0, 6, 1, 0, "", {}, false},
               {"size", tr("Size"), 10, 1, 100, 0.5, 1, " %"},
               {"opacity", tr("Background Opacity"), 50, 0, 100, 0.5, 1, " %"}}, {}});
    {
        // The four corners pick from the same list of fields.
        const QStringList fields{tr("None"), tr("Source Timecode"), tr("Sequence Timecode"), tr("Clip Name"),
                                 tr("File Name"), tr("Source Frame Number"), tr("Date")};
        for (int i = 0; i < 4; ++i)
            d.last().params[i].choices = fields;
    }
    d.append({"clipName", tr("Clip Name"), obsolete, true, false,
              {{"x", tr("Position X"), 50, -100, 200, 0.2, 1, " %"},
               {"y", tr("Position Y"), 86, -100, 200, 0.2, 1, " %"},
               {"align", tr("Alignment"), 1, 0, 2, 1, 0, "", aligns, false},
               {"size", tr("Size"), 15, 1, 100, 0.5, 1, " %"},
               {"opacity", tr("Opacity"), 50, 0, 100, 0.5, 1, " %"},
               {"display", tr("Display"), 0, 0, 1, 1, 0, "", {tr("Sequence Clip Name"), tr("Project Item Name")}, false}}, {}});
    d.append({"timecode", tr("Timecode"), obsolete, true, false,
              {{"x", tr("Position X"), 50, -100, 200, 0.2, 1, " %"},
               {"y", tr("Position Y"), 86, -100, 200, 0.2, 1, " %"},
               {"size", tr("Size"), 15, 1, 100, 0.5, 1, " %"},
               {"opacity", tr("Opacity"), 50, 0, 100, 0.5, 1, " %"},
               {"format", tr("Format"), 0, 0, 3, 1, 0, "", {tr("SMPTE"), tr("Frames"), tr("Feet + Frames 35mm"), tr("Feet + Frames 16mm")}, false},
               {"source", tr("Timecode Source"), 0, 0, 2, 1, 0, "", {tr("Media"), tr("Clip"), tr("Generate")}, false},
               {"offset", tr("Offset"), 0, -100000, 100000, 1, 0, tr(" frames"), {}, false},
               {"label", tr("Label Text"), 0, 0, 4, 1, 0, "", {tr("None"), tr("Auto"), "V1", "V2", "V3"}, false}}, {}});

    // ---- Obsolete: blurs, keys, adjustments and generators ----
    autofx::appendCatalog(d);
    d.append({"channelBlur", tr("Channel Blur"), obsolete, true, false,
              {{"red", tr("Red Blurriness"), 0, 0, 500, 0.5, 1, ""},
               {"green", tr("Green Blurriness"), 0, 0, 500, 0.5, 1, ""},
               {"blue", tr("Blue Blurriness"), 0, 0, 500, 0.5, 1, ""},
               {"alpha", tr("Alpha Blurriness"), 0, 0, 500, 0.5, 1, ""},
               {"dimensions", tr("Blur Dimensions"), 0, 0, 2, 1, 0, "", {tr("Horizontal and Vertical"), tr("Horizontal"), tr("Vertical")}, false}}, {}});
    d.append({"compoundBlur", tr("Compound Blur"), obsolete, true, false,
              {{"layer", tr("Blur Layer"), 0, 0, 12, 1, 0, "", videoTracks(tr("None")), false},
               {"maximum", tr("Maximum Blur"), 20, 0, 500, 0.5, 1, ""},
               {"invert", tr("Invert Blur"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
    d.append({"fastBlur", tr("Fast Blur"), obsolete, true, false,
              {{"blurriness", tr("Blurriness"), 0, 0, 500, 0.5, 1, ""},
               {"dimensions", tr("Blur Dimensions"), 0, 0, 2, 1, 0, "", {tr("Horizontal and Vertical"), tr("Horizontal"), tr("Vertical")}, false}}, {}});
    d.append({"ghosting", tr("Ghosting"), obsolete, true, false, {}, {}});
    d.append({"convolutionKernel", tr("Convolution Kernel"), obsolete, true, false,
              {{"m11", "M11", 0, -999, 999, 1, 0, ""}, {"m12", "M12", 0, -999, 999, 1, 0, ""}, {"m13", "M13", 0, -999, 999, 1, 0, ""},
               {"m21", "M21", 0, -999, 999, 1, 0, ""}, {"m22", "M22", 1, -999, 999, 1, 0, ""}, {"m23", "M23", 0, -999, 999, 1, 0, ""},
               {"m31", "M31", 0, -999, 999, 1, 0, ""}, {"m32", "M32", 0, -999, 999, 1, 0, ""}, {"m33", "M33", 0, -999, 999, 1, 0, ""},
               {"offset", tr("Offset"), 0, -255, 255, 1, 0, ""},
               {"scale", tr("Scale"), 1, -999, 999, 1, 0, ""}}, {}});
    d.append({"median", tr("Median"), obsolete, true, false,
              {{"radius", tr("Radius"), 1, 0, 100, 0.5, 1, ""}}, {}});
    d.append({"dustScratches", tr("Dust & Scratches"), obsolete, true, false,
              {{"radius", tr("Radius"), 1, 0, 100, 0.5, 1, ""},
               {"threshold", tr("Threshold"), 0, 0, 255, 1, 0, ""}}, {}});
    d.append({"noiseHls", tr("Noise HLS"), obsolete, true, false,
              {{"noise", tr("Noise"), 0, 0, 1, 1, 0, "", {tr("Uniform"), tr("Squared")}, false},
               {"hue", tr("Hue"), 0, 0, 100, 0.5, 1, " %"},
               {"lightness", tr("Lightness"), 0, 0, 100, 0.5, 1, " %"},
               {"saturation", tr("Saturation"), 0, 0, 100, 0.5, 1, " %"},
               {"grain", tr("Grain Size"), 1, 1, 100, 0.5, 1, ""},
               {"phase", tr("Noise Phase"), 0, -36000, 36000, 1, 1, "°"}}, {}});
    d.append({"noiseHlsAuto", tr("Noise HLS Auto"), obsolete, true, false,
              {{"noise", tr("Noise"), 0, 0, 1, 1, 0, "", {tr("Uniform"), tr("Squared")}, false},
               {"hue", tr("Hue"), 0, 0, 100, 0.5, 1, " %"},
               {"lightness", tr("Lightness"), 0, 0, 100, 0.5, 1, " %"},
               {"saturation", tr("Saturation"), 0, 0, 100, 0.5, 1, " %"},
               {"grain", tr("Grain Size"), 1, 1, 100, 0.5, 1, ""},
               {"speed", tr("Noise Animation Speed"), 10, 0, 100, 0.5, 1, ""}}, {}});
    d.append({"bevelAlpha", tr("Bevel Alpha"), obsolete, true, false,
              {{"thickness", tr("Edge Thickness"), 2, 0, 200, 0.1, 1, ""},
               {"angle", tr("Light Angle"), -60, -36000, 36000, 1, 1, "°"},
               {"intensity", tr("Light Intensity"), 0.4, 0, 1, 0.01, 2, ""}},
              {{"color", tr("Light Color"), "#ffffff", "color"}}});
    d.append({"bevelEdges", tr("Bevel Edges"), obsolete, true, false,
              {{"thickness", tr("Edge Thickness"), 0.1, 0, 0.5, 0.005, 3, ""},
               {"angle", tr("Light Angle"), -60, -36000, 36000, 1, 1, "°"},
               {"intensity", tr("Light Intensity"), 0.4, 0, 1, 0.01, 2, ""}},
              {{"color", tr("Light Color"), "#ffffff", "color"}}});
    d.append({"cellPattern", tr("Cell Pattern"), obsolete, true, false,
              {{"pattern", tr("Cell Pattern"), 0, 0, 2, 1, 0, "", {tr("Bubbles"), tr("Crystals"), tr("Plates")}, false},
               {"contrast", tr("Contrast"), 100, 0, 500, 1, 0, ""},
               {"size", tr("Size"), 60, 2, 1000, 0.5, 1, ""},
               {"evolution", tr("Evolution"), 0, -36000, 36000, 1, 1, "°"},
               {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
               {"blend", tr("Blending Mode"), 0, 0, 5, 1, 0, "", blends, false}}, {}});
    d.append({"checkerboard", tr("Checkerboard"), obsolete, true, false,
              {{"x", tr("Anchor X"), 0, -8000, 8000, 1, 1, ""},
               {"y", tr("Anchor Y"), 0, -8000, 8000, 1, 1, ""},
               {"width", tr("Width"), 64, 1, 4000, 0.5, 1, ""},
               {"height", tr("Height"), 64, 1, 4000, 0.5, 1, ""},
               {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
               {"blend", tr("Blending Mode"), 1, 0, 5, 1, 0, "", blends, false}},
              {{"color", tr("Color"), "#ffffff", "color"}}});
    d.append({"circle", tr("Circle"), obsolete, true, false,
              {{"x", tr("Center X"), 0, -8000, 8000, 1, 1, ""},
               {"y", tr("Center Y"), 0, -8000, 8000, 1, 1, ""},
               {"radius", tr("Radius"), 75, 0, 8000, 0.5, 1, ""},
               {"feather", tr("Feather Outer Edge"), 0, 0, 1000, 0.5, 1, ""},
               {"invert", tr("Invert Circle"), 0, 0, 1, 1, 0, "", {}, false},
               {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
               {"blend", tr("Blending Mode"), 1, 0, 5, 1, 0, "", blends, false}},
              {{"color", tr("Color"), "#ffffff", "color"}}});
    d.append({"ellipse", tr("Ellipse"), obsolete, true, false,
              {{"x", tr("Center X"), 0, -8000, 8000, 1, 1, ""},
               {"y", tr("Center Y"), 0, -8000, 8000, 1, 1, ""},
               {"width", tr("Width"), 200, 1, 8000, 0.5, 1, ""},
               {"height", tr("Height"), 200, 1, 8000, 0.5, 1, ""},
               {"thickness", tr("Thickness"), 10, 0, 1000, 0.5, 1, ""},
               {"softness", tr("Softness"), 25, 0, 100, 0.5, 1, " %"},
               {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
               {"blend", tr("Blending Mode"), 1, 0, 5, 1, 0, "", blends, false}},
              {{"inside", tr("Inside Color"), "#ffffff", "color"}, {"outside", tr("Outside Color"), "#ff3030", "color"}}});
    d.append({"grid", tr("Grid"), obsolete, true, false,
              {{"x", tr("Anchor X"), 0, -8000, 8000, 1, 1, ""},
               {"y", tr("Anchor Y"), 0, -8000, 8000, 1, 1, ""},
               {"width", tr("Width"), 64, 1, 4000, 0.5, 1, ""},
               {"height", tr("Height"), 64, 1, 4000, 0.5, 1, ""},
               {"border", tr("Border"), 2, 0, 500, 0.5, 1, ""},
               {"invert", tr("Invert Grid"), 0, 0, 1, 1, 0, "", {}, false},
               {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
               {"blend", tr("Blending Mode"), 1, 0, 5, 1, 0, "", blends, false}},
              {{"color", tr("Color"), "#ffffff", "color"}}});
    d.append({"differenceMatte", tr("Difference Matte"), obsolete, true, false,
              {{"view", tr("View"), 0, 0, 1, 1, 0, "", {tr("Final Output"), tr("Matte Only")}, false},
               {"layer", tr("Difference Layer"), 0, 0, 12, 1, 0, "", videoTracks(tr("None")), false},
               {"tolerance", tr("Matching Tolerance"), 15, 0, 100, 0.5, 1, " %"},
               {"softness", tr("Matching Softness"), 0, 0, 100, 0.5, 1, " %"}}, {}});
    d.append({"nonRedKey", tr("Non Red Key"), obsolete, true, false,
              {{"threshold", tr("Threshold"), 20, 0, 100, 0.5, 1, " %"},
               {"cutoff", tr("Cutoff"), 10, 0, 100, 0.5, 1, " %"},
               {"defringe", tr("Defringing"), 0, 0, 2, 1, 0, "", {tr("None"), tr("Green"), tr("Blue")}, false},
               {"maskOnly", tr("Mask Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
    d.append({"writeOn", tr("Write-on"), obsolete, true, false,
              {{"x", tr("Brush Position X"), 0, -8000, 8000, 1, 1, ""},
               {"y", tr("Brush Position Y"), 0, -8000, 8000, 1, 1, ""},
               {"size", tr("Brush Size"), 20, 1, 500, 0.5, 1, ""},
               {"hardness", tr("Brush Hardness"), 75, 0, 100, 0.5, 1, " %"},
               {"opacity", tr("Brush Opacity"), 1, 0, 1, 0.01, 2, ""},
               {"length", tr("Stroke Length (secs)"), 0, 0, 100, 0.1, 1, ""},
               {"spacing", tr("Brush Spacing (secs)"), 0.01, 0.001, 1, 0.001, 3, ""},
               {"style", tr("Paint Style"), 0, 0, 2, 1, 0, "",
                {tr("On Original Image"), tr("On Transparent"), tr("Reveal Original Image")}, false}},
              {{"color", tr("Color"), "#ffffff", "color"}}});
    d.append({"radialShadow", tr("Radial Shadow"), obsolete, true, false,
              {{"opacity", tr("Opacity"), 50, 0, 100, 0.5, 1, " %"},
               {"x", tr("Light Source X"), -300, -8000, 8000, 1, 1, ""},
               {"y", tr("Light Source Y"), -300, -8000, 8000, 1, 1, ""},
               {"distance", tr("Projection Distance"), 10, 0, 500, 0.5, 1, ""},
               {"softness", tr("Softness"), 0, 0, 1000, 0.5, 1, ""},
               {"shadowOnly", tr("Shadow Only"), 0, 0, 1, 1, 0, "", {}, false}},
              {{"color", tr("Shadow Color"), "#000000", "color"}}});
    const QStringList mixModes{tr("Normal"), tr("Multiply"), tr("Screen"), tr("Overlay"), tr("Difference"), tr("Add"),
                               tr("Darken"), tr("Lighten")};
    d.append({"arithmetic", tr("Arithmetic"), obsolete, true, false,
              {{"operator", tr("Operator"), 3, 0, 12, 1, 0, "",
                {tr("And"), tr("Or"), tr("Xor"), tr("Add"), tr("Subtract"), tr("Difference"), tr("Min"), tr("Max"),
                 tr("Block Above"), tr("Block Below"), tr("Slice"), tr("Multiply"), tr("Screen")}, false},
               {"red", tr("Red Value"), 0, 0, 255, 1, 0, ""},
               {"green", tr("Green Value"), 0, 0, 255, 1, 0, ""},
               {"blue", tr("Blue Value"), 0, 0, 255, 1, 0, ""}}, {}});
    d.append({"blendLayers", tr("Blend"), obsolete, true, false,
              {{"layer", tr("Blend With Layer"), 0, 0, 12, 1, 0, "", videoTracks(tr("None")), false},
               {"mode", tr("Mode"), 0, 0, 4, 1, 0, "", {tr("Crossfade"), tr("Color Only"), tr("Tint Only"), tr("Darken Only"), tr("Lighten Only")}, false},
               {"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"}}, {}});
    const QStringList channels{tr("RGBA"), tr("Gray"), tr("Red"), tr("Green"), tr("Blue"), tr("Alpha")};
    d.append({"calculations", tr("Calculations"), obsolete, true, false,
              {{"input", tr("Input Channel"), 0, 0, 5, 1, 0, "", channels, false},
               {"invertInput", tr("Invert Input"), 0, 0, 1, 1, 0, "", {}, false},
               {"layer", tr("Second Layer"), 0, 0, 12, 1, 0, "", videoTracks(tr("None")), false},
               {"secondChannel", tr("Second Layer Channel"), 0, 0, 5, 1, 0, "", channels, false},
               {"secondOpacity", tr("Second Layer Opacity"), 100, 0, 100, 0.5, 1, " %"},
               {"invertSecond", tr("Invert Second Layer"), 0, 0, 1, 1, 0, "", {}, false},
               {"mode", tr("Blending Mode"), 0, 0, 7, 1, 0, "", mixModes, false},
               {"preserve", tr("Preserve Transparency"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
    d.append({"compoundArithmetic", tr("Compound Arithmetic"), obsolete, true, false,
              {{"layer", tr("Second Source Layer"), 0, 0, 12, 1, 0, "", videoTracks(tr("None")), false},
               {"operator", tr("Operator"), 1, 0, 7, 1, 0, "",
                {tr("Copy"), tr("Add"), tr("Subtract"), tr("Multiply"), tr("Difference"), tr("Min"), tr("Max"), tr("Screen")}, false},
               {"channels", tr("Operate On Channels"), 0, 0, 1, 1, 0, "", {tr("RGB"), tr("ARGB")}, false},
               {"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"}}, {}});
    d.append({"setMatte", tr("Set Matte"), obsolete, true, false,
              {{"layer", tr("Take Matte From Layer"), 0, 0, 12, 1, 0, "", videoTracks(tr("None")), false},
               {"channel", tr("Use For Matte"), 3, 0, 5, 1, 0, "", {tr("Red Channel"), tr("Green Channel"), tr("Blue Channel"),
                                                                   tr("Alpha Channel"), tr("Luminance"), tr("Full")}, false},
               {"invert", tr("Invert Matte"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
    d.append({"solidComposite", tr("Solid Composite"), obsolete, true, false,
              {{"sourceOpacity", tr("Source Opacity"), 100, 0, 100, 0.5, 1, " %"},
               {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
               {"mode", tr("Blending Mode"), 0, 0, 7, 1, 0, "", mixModes, false}},
              {{"color", tr("Color"), "#000000", "color"}}});
    d.append({"eyedropperFill", tr("Eyedropper Fill"), obsolete, true, false,
              {{"x", tr("Sample Point X"), 0, -8000, 8000, 1, 1, ""},
               {"y", tr("Sample Point Y"), 0, -8000, 8000, 1, 1, ""},
               {"radius", tr("Sample Radius"), 2, 0, 500, 0.5, 1, ""},
               {"maintainAlpha", tr("Maintain Original Alpha"), 0, 0, 1, 1, 0, "", {}, false},
               {"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"}}, {}});
    d.append({"imageMatteKey", tr("Image Matte Key"), obsolete, true, false,
              {{"composite", tr("Composite Using"), 0, 0, 1, 1, 0, "", {tr("Matte Alpha"), tr("Matte Luma")}, false},
               {"reverse", tr("Reverse"), 0, 0, 1, 1, 0, "", {}, false}},
              {{"image", tr("Matte Image"), "", "file"}}});
    d.append({"cameraView", tr("Camera View"), obsolete, true, false,
              {{"longitude", tr("Longitude"), 0, -36000, 36000, 1, 1, "°"},
               {"latitude", tr("Latitude"), 0, -36000, 36000, 1, 1, "°"},
               {"roll", tr("Roll"), 0, -36000, 36000, 1, 1, "°"},
               {"focal", tr("Focal Length"), 500, 10, 10000, 1, 0, ""},
               {"distance", tr("Distance"), 10, 1, 100, 0.1, 1, ""},
               {"zoom", tr("Zoom"), 10, 1, 100, 0.1, 1, ""}}, {}});
    d.append({"grain", tr("Grain"), "Video Effects/Noise & Grain", true, false,
              {{"intensity", tr("Intensity"), 20, 0, 100, 0.5, 1, " %"},
               {"size", tr("Size"), 1.5, 0.5, 20, 0.1, 1, ""},
               {"color", tr("Color"), 0, 0, 100, 0.5, 1, " %"},
               {"midtones", tr("Midtone Weighting"), 60, 0, 100, 0.5, 1, " %"},
               {"animate", tr("Animate"), 1, 0, 1, 1, 0, "", {}, false},
               {"seed", tr("Random Seed"), 0, 0, 1000, 1, 0, ""}}, {}});
    d.append({"noiseAlpha", tr("Noise Alpha"), obsolete, true, false,
              {{"noise", tr("Noise"), 0, 0, 1, 1, 0, "", {tr("Uniform Random"), tr("Squared Random")}, false},
               {"amount", tr("Amount"), 0, 0, 100, 0.5, 1, " %"},
               {"original", tr("Original Alpha"), 0, 0, 1, 1, 0, "", {tr("Scale"), tr("Add")}, false},
               {"seed", tr("Random Seed"), 0, 0, 1000, 1, 0, ""},
               {"animate", tr("Animate Noise"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
    d.append({"removeMatte", tr("Remove Matte"), obsolete, true, false,
              {{"matte", tr("Matte Type"), 0, 0, 1, 1, 0, "", {tr("Black"), tr("White")}, false}}, {}});
}

std::shared_ptr<FrameLayers> imageMap(const QImage &image, QSizeF size)
{
    return ::imageMap(image, float(size.width()), float(size.height()));
}

bool handles(const QString &type)
{
    static const QSet<QString> types{"alphaGlow", "brushStrokes", "colorEmboss", "findEdges", "replicate", "roughenEdges",
                                     "strobeLight", "emboss", "texturize", "edgeFeather", "horizontalHold", "verticalHold",
                                     "blockDissolve", "gradientWipe", "linearWipe", "radialWipe", "venetianBlinds",
                                     "channelBlur", "compoundBlur", "convolutionKernel", "median", "dustScratches",
                                     "noiseHls", "noiseHlsAuto", "grain", "bevelAlpha", "bevelEdges", "cellPattern", "checkerboard",
                                     "circle", "ellipse", "grid", "differenceMatte", "nonRedKey", "removeMatte",
                                     "cameraView", "noiseAlpha", "writeOn", "arithmetic", "blendLayers", "calculations",
                                     "compoundArithmetic", "setMatte", "solidComposite", "eyedropperFill", "imageMatteKey"};
    return types.contains(type);
}

bool strobeOn(double seconds, double duration, double period, double probability)
{
    if (period <= 0)
        return false;
    const double index = std::floor(seconds / period);
    if (seconds - index * period < duration)
        return true;
    // Random flashes, one chance per Duration-long slot, the same on every pass.
    if (probability <= 0 || duration <= 0)
        return false;
    return hash12(float(std::floor(seconds / duration)), 19.0f) < probability;
}

QVector<StyleOp> make(const Effect &e, double time, double frame, double fps, QSizeF layer, int *mapTrack)
{
    *mapTrack = 0;
    const float lw = float(std::max(1.0, layer.width())), lh = float(std::max(1.0, layer.height()));
    auto P = [&](const char *key) { return float(e.param(key, time)); };
    auto rad = [&](const char *key) { return float(qDegreesToRadians(e.param(key, time))); };
    auto color = [&](const char *key, const char *fallback) { return QColor(e.strings.value(key, fallback).toString()); };
    StyleOp op;
    float *p = op.p;
    const QString &t = e.type;
    if (t == "findEdges") {
        op.kind = StyleOp::FindEdges;
        p[0] = P("invert");
        p[1] = P("blend") / 100;
    } else if (t == "emboss" || t == "colorEmboss") {
        op.kind = t == "emboss" ? StyleOp::Emboss : StyleOp::ColorEmboss;
        p[0] = rad("direction");
        p[1] = P("relief") / lw;
        p[2] = P("relief") / lh;
        p[3] = P("contrast") / 100;
        p[4] = P("blend") / 100;
    } else if (t == "replicate") {
        op.kind = StyleOp::Replicate;
        p[0] = std::max(1.0f, std::round(P("count")));
    } else if (t == "strobeLight") {
        const double seconds = time / std::max(1.0, fps);
        if (!strobeOn(seconds, P("duration"), P("period"), P("probability") / 100))
            return {};
        op.kind = StyleOp::Strobe;
        p[0] = P("mode");
        p[1] = P("operator");
        p[2] = P("blend") / 100;
        op.c1 = color("color", "#ffffff");
    } else if (t == "alphaGlow") {
        op.kind = StyleOp::AlphaGlow;
        p[0] = P("glow") / lw;
        p[1] = P("glow") / lh;
        p[2] = P("brightness") / 255 * 1.5f;
        p[3] = P("useEnd");
        p[4] = P("fadeOut");
        op.c1 = color("start", "#ffffff");
        op.c2 = color("end", "#ffd040");
    } else if (t == "brushStrokes") {
        op.kind = StyleOp::BrushStrokes;
        const float cell = (P("size") * 2 + 2) / std::max(0.1f, P("density"));
        const float length = P("length") * 2 + 1;
        p[0] = rad("angle");
        p[1] = cell / lw;
        p[2] = cell / lh;
        p[3] = length / lw;
        p[4] = length / lh;
        p[5] = P("randomness");
        p[6] = P("blend") / 100;
        p[7] = 0;
    } else if (t == "roughenEdges") {
        op.kind = StyleOp::RoughenEdges;
        const float cell = P("scale") / 100 * 40;
        p[0] = P("border") / lw;
        p[1] = P("border") / lh;
        p[2] = P("sharpness") / 10;
        p[3] = cell / lw;
        p[4] = cell / lh;
        p[5] = P("evolution") / 360;
        p[6] = P("complexity");
        if (p[0] <= 0)
            return {};
    } else if (t == "texturize") {
        op.kind = StyleOp::Texturize;
        *mapTrack = int(P("layer"));
        p[0] = rad("direction");
        p[1] = P("contrast");
        p[2] = 1 / lw;
        p[3] = 1 / lh;
        if (*mapTrack <= 0)
            return {};
    } else if (t == "edgeFeather") {
        op.kind = StyleOp::EdgeFeather;
        p[0] = P("amount") / lw;
        p[1] = P("amount") / lh;
        if (p[0] <= 0)
            return {};
    } else if (t == "horizontalHold" || t == "verticalHold") {
        op.kind = StyleOp::Hold;
        if (t == "horizontalHold") {
            p[0] = P("offset") / 100;
            p[1] = P("skew") / 100;
        } else {
            p[2] = float(std::fmod(frame / std::max(1.0, fps) * P("speed"), 1.0));
        }
    } else if (t == "blockDissolve") {
        op.kind = StyleOp::BlockDissolve;
        p[0] = P("completion") / 100;
        p[1] = P("width") / lw;
        p[2] = P("height") / lh;
        p[3] = P("feather") / 100;
        p[4] = P("seed") * 7.31f;
    } else if (t == "gradientWipe") {
        op.kind = StyleOp::GradientWipe;
        *mapTrack = int(P("layer"));
        p[0] = P("completion") / 100;
        p[1] = P("softness") / 100;
        p[2] = P("invert");
        p[3] = *mapTrack > 0 ? 1 : 0;
    } else if (t == "linearWipe") {
        op.kind = StyleOp::LinearWipe;
        p[0] = P("completion") / 100;
        p[1] = rad("angle");
        p[2] = P("feather");
        p[3] = lw;
        p[4] = lh;
    } else if (t == "radialWipe") {
        op.kind = StyleOp::RadialWipe;
        p[0] = P("completion") / 100;
        p[1] = rad("start");
        p[2] = 0.5f + P("x") / lw;
        p[3] = 0.5f + P("y") / lh;
        p[4] = P("wipe");
        p[5] = P("feather") / (float(M_PI) * std::min(lw, lh));
        p[6] = lw;
        p[7] = lh;
    } else if (t == "venetianBlinds") {
        op.kind = StyleOp::VenetianBlinds;
        p[0] = P("completion") / 100;
        p[1] = rad("direction");
        p[2] = P("width");
        p[3] = P("feather");
        p[4] = lw;
        p[5] = lh;
    } else if (t == "channelBlur") {
        const int dims = int(P("dimensions"));
        const float radii[4] = {P("red"), P("green"), P("blue"), P("alpha")};
        if (std::max({radii[0], radii[1], radii[2], radii[3]}) <= 0)
            return {};
        QVector<StyleOp> passes;
        for (int direction = 0; direction < 2; ++direction) {
            if ((dims == 1 && direction == 1) || (dims == 2 && direction == 0))
                continue;
            StyleOp pass;
            pass.kind = StyleOp::ChannelBlur;
            for (int i = 0; i < 4; ++i)
                pass.p[i] = radii[i] / (direction == 0 ? lw : lh);
            pass.p[4] = direction == 0 ? 1 : 0;
            pass.p[5] = direction == 1 ? 1 : 0;
            passes.append(pass);
        }
        return passes;
    } else if (t == "compoundBlur") {
        op.kind = StyleOp::CompoundBlur;
        *mapTrack = int(P("layer"));
        p[0] = P("maximum") / lw;
        p[1] = P("maximum") / lh;
        p[2] = P("invert");
        if (*mapTrack <= 0 || p[0] <= 0)
            return {};
    } else if (t == "convolutionKernel") {
        op.kind = StyleOp::Convolution;
        const char *keys[9] = {"m11", "m12", "m13", "m21", "m22", "m23", "m31", "m32", "m33"};
        for (int i = 0; i < 9; ++i)
            p[i] = P(keys[i]);
        p[9] = P("offset") / 255;
        p[10] = P("scale");
    } else if (t == "median" || t == "dustScratches") {
        op.kind = StyleOp::Median;
        p[0] = P("radius") / lw;
        p[1] = P("radius") / lh;
        p[2] = t == "median" ? -1 : P("threshold") / 255;
        if (p[0] <= 0)
            return {};
    } else if (t == "noiseHls" || t == "noiseHlsAuto") {
        op.kind = StyleOp::NoiseHls;
        p[0] = P("hue") / 100;
        p[1] = P("lightness") / 100;
        p[2] = P("saturation") / 100;
        p[4] = std::max(1.0f, P("grain")) / lw;
        p[5] = std::max(1.0f, P("grain")) / lh;
        // Noise HLS changes with its phase; the Auto one by itself.
        p[6] = t == "noiseHls" ? P("phase") / 360 : float(std::fmod(std::floor(frame * P("speed") / 10) * 0.137, 997.0));
        p[7] = P("noise");
        if (p[0] <= 0 && p[1] <= 0 && p[2] <= 0)
            return {};
    } else if (t == "bevelAlpha" || t == "bevelEdges") {
        op.kind = t == "bevelAlpha" ? StyleOp::BevelAlpha : StyleOp::BevelEdges;
        const float thickness = t == "bevelAlpha" ? P("thickness") : P("thickness") * std::min(lw, lh);
        p[0] = thickness / lw;
        p[1] = thickness / lh;
        p[2] = rad("angle");
        p[3] = P("intensity");
        op.c1 = color("color", "#ffffff");
        if (p[0] <= 0)
            return {};
    } else if (t == "checkerboard") {
        op.kind = StyleOp::Checkerboard;
        p[0] = 0.5f + P("x") / lw;
        p[1] = 0.5f + P("y") / lh;
        p[2] = P("width");
        p[3] = P("height");
        p[4] = lw;
        p[5] = lh;
        p[6] = P("opacity") / 100;
        p[7] = P("blend");
        op.c1 = color("color", "#ffffff");
    } else if (t == "circle") {
        op.kind = StyleOp::Circle;
        p[0] = 0.5f + P("x") / lw;
        p[1] = 0.5f + P("y") / lh;
        p[2] = P("radius");
        p[3] = P("feather");
        p[4] = lw;
        p[5] = lh;
        p[6] = P("invert");
        p[7] = P("opacity") / 100;
        p[8] = P("blend");
        op.c1 = color("color", "#ffffff");
    } else if (t == "ellipse") {
        op.kind = StyleOp::Ellipse;
        p[0] = 0.5f + P("x") / lw;
        p[1] = 0.5f + P("y") / lh;
        p[2] = P("width");
        p[3] = P("height");
        p[4] = P("thickness");
        p[5] = P("softness") / 100;
        p[6] = lw;
        p[7] = lh;
        p[8] = P("opacity") / 100;
        p[9] = P("blend");
        op.c1 = color("inside", "#ffffff");
        op.c2 = color("outside", "#ff3030");
    } else if (t == "grid") {
        op.kind = StyleOp::Grid;
        p[0] = 0.5f + P("x") / lw;
        p[1] = 0.5f + P("y") / lh;
        p[2] = P("width");
        p[3] = P("height");
        p[4] = P("border");
        p[5] = lw;
        p[6] = lh;
        p[7] = P("opacity") / 100;
        p[8] = P("blend");
        p[9] = P("invert");
        op.c1 = color("color", "#ffffff");
    } else if (t == "cellPattern") {
        op.kind = StyleOp::CellPattern;
        p[0] = P("size");
        p[1] = lw;
        p[2] = lh;
        p[3] = P("evolution") / 360;
        p[4] = P("pattern");
        p[5] = P("contrast") / 100;
        p[6] = P("opacity") / 100;
        p[7] = P("blend");
    } else if (t == "differenceMatte") {
        op.kind = StyleOp::DifferenceMatte;
        *mapTrack = int(P("layer"));
        p[0] = P("tolerance") / 100;
        p[1] = P("softness") / 100;
        p[2] = P("view");
        if (*mapTrack <= 0)
            return {};
    } else if (t == "nonRedKey") {
        op.kind = StyleOp::NonRedKey;
        p[0] = P("threshold") / 100;
        p[1] = P("cutoff") / 100;
        p[2] = int(P("defringe")) == 1 ? 1 : 0;
        p[3] = int(P("defringe")) == 2 ? 1 : 0;
        p[4] = P("maskOnly");
    } else if (t == "cameraView") {
        op.kind = StyleOp::CameraView;
        p[0] = rad("longitude");
        p[1] = rad("latitude");
        p[2] = rad("roll");
        p[3] = P("focal");
        p[4] = P("focal") * P("distance") / 10;
        p[5] = P("zoom") / 10;
        p[6] = lw;
        p[7] = lh;
    } else if (t == "grain") {
        op.kind = StyleOp::Grain;
        p[0] = P("intensity") / 100 * 0.35f;
        // A grain is `size` pixels of the picture across.
        p[1] = std::max(0.5f, P("size")) / lw;
        p[2] = std::max(0.5f, P("size")) / lh;
        p[3] = P("seed") + (P("animate") >= 0.5 ? float(std::fmod(std::floor(frame), 997.0)) * 0.61f : 0.0f);
        p[4] = P("color") / 100;
        p[5] = P("midtones") / 100;
        if (p[0] <= 0)
            return {};
    } else if (t == "noiseAlpha") {
        op.kind = StyleOp::NoiseAlpha;
        p[0] = P("amount") / 100;
        // Animated noise changes every frame; otherwise with its seed.
        p[1] = P("seed") + (P("animate") >= 0.5 ? float(std::fmod(std::floor(frame), 997.0)) * 0.37f : 0.0f);
        p[2] = P("original");
        p[3] = P("noise");
        p[4] = 1 / lw;
        p[5] = 1 / lh;
        if (p[0] <= 0)
            return {};
    } else if (t == "writeOn") {
        op.kind = StyleOp::WriteOn;
        p[0] = P("style");
        op.map = ::imageMap(writeOnStrokes(e, time, fps, QSizeF(lw, lh)), lw, lh);
    } else if (t == "arithmetic") {
        op.kind = StyleOp::Arithmetic;
        p[0] = P("operator");
        p[1] = P("red") / 255;
        p[2] = P("green") / 255;
        p[3] = P("blue") / 255;
    } else if (t == "blendLayers") {
        op.kind = StyleOp::Blend;
        *mapTrack = int(P("layer"));
        p[0] = P("mode");
        p[1] = P("blend") / 100;
        if (*mapTrack <= 0)
            return {};
    } else if (t == "calculations") {
        op.kind = StyleOp::Calculations;
        *mapTrack = int(P("layer"));
        p[0] = P("input");
        p[1] = P("invertInput");
        p[2] = P("secondChannel");
        p[3] = P("invertSecond");
        p[4] = P("secondOpacity") / 100;
        p[5] = P("mode");
        p[6] = P("preserve");
    } else if (t == "compoundArithmetic") {
        op.kind = StyleOp::CompoundArithmetic;
        *mapTrack = int(P("layer"));
        p[0] = P("operator");
        p[1] = P("channels");
        p[2] = P("blend") / 100;
        if (*mapTrack <= 0)
            return {};
    } else if (t == "setMatte") {
        op.kind = StyleOp::SetMatte;
        *mapTrack = int(P("layer"));
        static const int channels[6] = {2, 3, 4, 5, 1, -1};
        const int which = channels[qBound(0, int(P("channel")), 5)];
        p[0] = which;
        p[1] = P("invert");
        if (*mapTrack <= 0 || which < 0)
            return {};
    } else if (t == "solidComposite") {
        op.kind = StyleOp::SolidComposite;
        p[0] = P("sourceOpacity") / 100;
        p[1] = P("opacity") / 100;
        p[2] = P("mode");
        op.c1 = color("color", "#000000");
    } else if (t == "eyedropperFill") {
        op.kind = StyleOp::EyedropperFill;
        p[0] = 0.5f + P("x") / lw;
        p[1] = 0.5f + P("y") / lh;
        p[2] = P("radius") / lw;
        p[3] = P("radius") / lh;
        p[4] = P("maintainAlpha");
        p[5] = P("blend") / 100;
    } else if (t == "imageMatteKey") {
        op.kind = StyleOp::ImageMatte;
        const QImage matte = matteImage(e.strings.value("image").toString());
        if (matte.isNull())
            return {};
        p[0] = P("composite");
        p[1] = P("reverse");
        op.map = ::imageMap(matte, lw, lh);
    } else if (t == "removeMatte") {
        op.kind = StyleOp::RemoveMatte;
        p[0] = P("matte");
    }
    if (op.kind == StyleOp::None)
        return {};
    return {op};
}

void apply(QImage &image, const QVector<StyleOp> &ops)
{
    if (ops.isEmpty() || image.isNull())
        return;
    image = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    const int w = image.width(), h = image.height();
    for (const StyleOp &op : ops) {
        QImage mapImage;
        if (op.map)
            mapImage = Compositor::flatten(*op.map, image.size()).convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        const QImage source = image;
        const Sampler S(source);
        const Sampler M(mapImage.isNull() ? source : mapImage);
        uchar *const bits = image.bits(); // detached from `source` here, before the threads
        const qsizetype stride = image.bytesPerLine();
        auto rows = [&](int from, int to) {
            for (int y = from; y < to; ++y) {
                uchar *out = bits + y * stride;
                for (int x = 0; x < w; ++x) {
                    const V4 c = runPixel(op, S, mapImage.isNull() ? nullptr : &M, (x + 0.5f) / w, (y + 0.5f) / h);
                    out[x * 4 + 0] = uchar(std::lround(clamp01(c.r) * 255));
                    out[x * 4 + 1] = uchar(std::lround(clamp01(c.g) * 255));
                    out[x * 4 + 2] = uchar(std::lround(clamp01(c.b) * 255));
                    out[x * 4 + 3] = uchar(std::lround(clamp01(c.a) * 255));
                }
            }
        };
        // Every pixel stands alone, so big pictures go in bands over the cores.
        const int bands = w * h < 65536 ? 1 : qBound(1, QThread::idealThreadCount(), 16);
        std::vector<std::thread> threads;
        for (int i = 1; i < bands; ++i)
            threads.emplace_back(rows, h * i / bands, h * (i + 1) / bands);
        rows(0, h / bands);
        for (std::thread &thread : threads)
            thread.join();
        if (op.mask.shape > 0) {
            // Back to the picture as it came in, outside the mask.
            const QImage cover = layerfx::maskCoverage(op.mask, image.size());
            for (int y = 0; y < h; ++y) {
                const uchar *c = cover.constScanLine(y);
                const uchar *in = source.constScanLine(y);
                uchar *out = image.scanLine(y);
                for (int x = 0; x < w * 4; ++x) {
                    const int k = c[x / 4];
                    out[x] = uchar((out[x] * k + in[x] * (255 - k) + 127) / 255);
                }
            }
        }
    }
}

}
