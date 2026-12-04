#version 440

// One pass of a layer's stylize chain (fx_stylize.h), run over the layer's
// own texture after its source pass: Stylize, the Transition effects, the
// older Obsolete effects and the generators drawn over a clip. The kind is
// info.x; p0..p2 hold its numbers as StyleOp::p lists them. Keep every kind
// in step with stylize::apply() in fx_stylize.cpp, the software path.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Style {
    mat4 mvp;
    vec4 info; // kind, flip y, texel width, texel height (uv)
    vec4 p0;
    vec4 p1;
    vec4 p2;
    vec4 c1;
    vec4 c2;
    vec4 pad;  // room around the layer in the texture, a fraction per side (x, y); quarter turns clockwise (z); masked (w)
    vec4 tint; // a drop shadow's color (rgb), on in w: its shape in that color
};

layout(binding = 1) uniform sampler2D t0; // the layer, premultiplied
layout(binding = 2) uniform sampler2D t1; // another track's picture, for the kinds that use one
layout(binding = 3) uniform sampler2D t2; // the effect's mask coverage in red, when pad.w is set

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// Where a point of the picture as shown sits in the texture, which holds
// video stored on its side the way it's stored; and back.
vec2 toTexture(vec2 p)
{
    int turn = int(pad.z + 0.5);
    if (turn == 1)
        return vec2(p.y, 1.0 - p.x);
    if (turn == 2)
        return vec2(1.0) - p;
    if (turn == 3)
        return vec2(1.0 - p.y, p.x);
    return p;
}

vec2 toShown(vec2 t)
{
    int turn = int(pad.z + 0.5);
    if (turn == 1)
        return vec2(1.0 - t.y, t.x);
    if (turn == 2)
        return vec2(1.0) - t;
    if (turn == 3)
        return vec2(t.y, 1.0 - t.x);
    return t;
}

vec4 S(vec2 p)
{
    // Passes draw just the layer, inside any padding a blur will spread into.
    p = pad.xy + toTexture(p) * (vec2(1.0) - 2.0 * pad.xy);
    if (info.y > 0.5)
        p.y = 1.0 - p.y;
    return texture(t0, p);
}

vec4 M(vec2 p)
{
    if (info.y > 0.5)
        p.y = 1.0 - p.y;
    return texture(t1, p);
}

vec3 straight(vec4 c) { return c.a > 0.0 ? c.rgb / c.a : vec3(0.0); }

// Dave Hoskins' hash without sine, the same on every GPU and the CPU.
float hash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, vec3(p3.y, p3.z, p3.x) + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float valueNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash12(i), b = hash12(i + vec2(1.0, 0.0));
    float c = hash12(i + vec2(0.0, 1.0)), d = hash12(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float fbm(vec2 p, float octaves)
{
    float sum = 0.0, amp = 0.5, total = 0.0;
    for (int i = 0; i < 4; ++i) {
        if (float(i) >= octaves)
            break;
        sum += valueNoise(p) * amp;
        total += amp;
        p = p * 2.03 + vec2(17.0, 9.0);
        amp *= 0.5;
    }
    return sum / max(total, 0.0001);
}

// How much of a transition shows: `t` runs 0..1 across the picture,
// `feather` is the soft band, and Completion sweeps it from all to none.
float reveal(float t, float completion, float feather)
{
    if (feather <= 0.0001)
        return t >= completion ? 1.0 : 0.0;
    return clamp((feather + t - completion * (1.0 + feather)) / feather, 0.0, 1.0);
}

// The generators' blending: 0 None (the pattern alone), 1 Normal, 2 Add,
// 3 Multiply, 4 Screen, 5 Stencil Alpha.
vec4 overlay(vec4 under, vec3 color, float coverage, float opacity, int mode)
{
    float a = clamp(coverage * opacity, 0.0, 1.0);
    if (mode == 0)
        return vec4(color * a, a);
    if (mode == 1)
        return vec4(color * a, a) + under * (1.0 - a);
    if (mode == 5)
        return under * a;
    vec3 u = straight(under);
    vec3 b = mode == 2 ? min(u + color, vec3(1.0)) : mode == 3 ? u * color : u + color - u * color;
    return vec4(mix(u, b, a) * under.a, under.a);
}

vec3 rgbToHsl(vec3 c)
{
    float mx = max(c.r, max(c.g, c.b)), mn = min(c.r, min(c.g, c.b));
    float l = (mx + mn) * 0.5;
    float d = mx - mn;
    if (d < 0.00001)
        return vec3(0.0, 0.0, l);
    float s = l > 0.5 ? d / (2.0 - mx - mn) : d / (mx + mn);
    float h;
    if (mx == c.r)
        h = (c.g - c.b) / d + (c.g < c.b ? 6.0 : 0.0);
    else if (mx == c.g)
        h = (c.b - c.r) / d + 2.0;
    else
        h = (c.r - c.g) / d + 4.0;
    return vec3(h / 6.0, s, l);
}

float hueChannel(float p, float q, float t)
{
    t = fract(t);
    if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
    if (t < 0.5) return q;
    if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return p;
}

vec3 hslToRgb(vec3 hsl)
{
    if (hsl.y <= 0.0)
        return vec3(hsl.z);
    float q = hsl.z < 0.5 ? hsl.z * (1.0 + hsl.y) : hsl.z + hsl.y - hsl.z * hsl.y;
    float p = 2.0 * hsl.z - q;
    return vec3(hueChannel(p, q, hsl.x + 1.0 / 3.0), hueChannel(p, q, hsl.x), hueChannel(p, q, hsl.x - 1.0 / 3.0));
}

// Turns `v` by longitude (around y), latitude (around x), then roll.
vec3 turn(vec3 v, vec3 a)
{
    v = vec3(v.x * cos(a.x) + v.z * sin(a.x), v.y, -v.x * sin(a.x) + v.z * cos(a.x));
    v = vec3(v.x, v.y * cos(a.y) - v.z * sin(a.y), v.y * sin(a.y) + v.z * cos(a.y));
    return vec3(v.x * cos(a.z) - v.y * sin(a.z), v.x * sin(a.z) + v.y * cos(a.z), v.z);
}

// Arithmetic's operators on 8-bit values; the bitwise ones bit by bit,
// which every GLSL version can do.
float arith(int op, float x, float v)
{
    if (op <= 2) {
        float a = floor(x * 255.0 + 0.5), b = floor(v * 255.0 + 0.5), r = 0.0, bit = 128.0;
        for (int i = 0; i < 8; ++i) {
            float ba = a >= bit ? 1.0 : 0.0, bb = b >= bit ? 1.0 : 0.0;
            a -= ba * bit;
            b -= bb * bit;
            float o = op == 0 ? ba * bb : op == 1 ? max(ba, bb) : abs(ba - bb);
            r += o * bit;
            bit *= 0.5;
        }
        return r / 255.0;
    }
    if (op == 3) return x + v;
    if (op == 4) return x - v;
    if (op == 5) return abs(x - v);
    if (op == 6) return min(x, v);
    if (op == 7) return max(x, v);
    if (op == 8) return x > v ? 0.0 : x;
    if (op == 9) return x < v ? 0.0 : x;
    if (op == 10) return x > v ? 1.0 : 0.0;
    if (op == 11) return x * v;
    return x + v - x * v;
}

// A channel of `c` as grey (rgb) with the picture's alpha: 0 RGBA (as is),
// 1 grey, 2 red, 3 green, 4 blue, 5 alpha.
vec4 channelOf(vec4 c, int which)
{
    vec3 s = straight(c);
    if (which == 0) return vec4(s, c.a);
    float v = which == 1 ? luma(s) : which == 2 ? s.r : which == 3 ? s.g : which == 4 ? s.b : c.a;
    return vec4(vec3(v), which == 5 ? 1.0 : c.a);
}

// Blend modes for the older compositing effects: 0 normal, 1 multiply,
// 2 screen, 3 overlay, 4 difference, 5 add, 6 darken, 7 lighten.
vec3 mixMode(int mode, vec3 b, vec3 s)
{
    if (mode == 1) return b * s;
    if (mode == 2) return b + s - b * s;
    if (mode == 3) return mix(2.0 * b * s, vec3(1.0) - 2.0 * (vec3(1.0) - b) * (vec3(1.0) - s), step(vec3(0.5), b));
    if (mode == 4) return abs(b - s);
    if (mode == 5) return min(b + s, vec3(1.0));
    if (mode == 6) return min(b, s);
    if (mode == 7) return max(b, s);
    return s;
}

// Distance in from the layer's nearest side, in units of (u, v).
float edgeDistance(vec2 lv, vec2 unit)
{
    vec2 d = min(lv, vec2(1.0) - lv) / max(unit, vec2(0.000001));
    return min(d.x, d.y);
}

void main()
{
    vec2 lv = toShown(vUv);
    if (tint.w > 0.5) {
        // Last for a drop shadow, so the passes saw the picture and not
        // the shadow color, as in software.
        vec4 c = S(lv);
        fragColor = vec4(tint.rgb * c.a, c.a);
        return;
    }
    int kind = int(info.x + 0.5);
    vec2 texel = info.zw;
    vec4 orig = S(lv);
    vec4 result = orig;

    if (kind == 1) {
        // Find Edges: Sobel on each channel, dark lines on white (or the
        // reverse when inverted).
        vec4 tl = S(lv + texel * vec2(-1.0, -1.0)), tc = S(lv + texel * vec2(0.0, -1.0)), tr = S(lv + texel * vec2(1.0, -1.0));
        vec4 ml = S(lv + texel * vec2(-1.0, 0.0)), mr = S(lv + texel * vec2(1.0, 0.0));
        vec4 bl = S(lv + texel * vec2(-1.0, 1.0)), bc = S(lv + texel * vec2(0.0, 1.0)), br = S(lv + texel * vec2(1.0, 1.0));
        vec3 gx = (tr.rgb + 2.0 * mr.rgb + br.rgb) - (tl.rgb + 2.0 * ml.rgb + bl.rgb);
        vec3 gy = (bl.rgb + 2.0 * bc.rgb + br.rgb) - (tl.rgb + 2.0 * tc.rgb + tr.rgb);
        vec3 e = clamp(sqrt(gx * gx + gy * gy), 0.0, 1.0);
        vec3 lines = p0.x > 0.5 ? e : vec3(1.0) - e;
        result = vec4(mix(lines, straight(orig), p0.y) * orig.a, orig.a);
    } else if (kind == 2 || kind == 3) {
        // Emboss and Color Emboss: the difference across the light's
        // direction, on grey or on the picture.
        vec2 d = vec2(cos(p0.x) * p0.y, -sin(p0.x) * p0.z);
        vec3 diff = straight(S(lv + d)) - straight(S(lv - d));
        vec3 c = straight(orig);
        vec3 e = kind == 2 ? vec3(0.5 + luma(diff) * p0.w) : clamp(c + diff * p0.w, 0.0, 1.0);
        result = vec4(clamp(mix(e, c, p1.x), 0.0, 1.0) * orig.a, orig.a);
    } else if (kind == 4) {
        // Replicate: the picture tiled count x count.
        result = S(fract(lv * p0.x));
    } else if (kind == 5) {
        // Strobe Light, on this frame: a color over the picture or a hole.
        vec3 c = straight(orig);
        vec3 s = c1.rgb;
        int op = int(p0.y + 0.5);
        vec3 o = s;
        if (op == 1) o = c + s;
        else if (op == 2) o = c - s;
        else if (op == 3) o = c * s;
        else if (op == 4) o = abs(c - s);
        else if (op == 5) o = max(c, s);
        else if (op == 6) o = min(c, s);
        else if (op == 7) o = c + s - c * s;
        if (p0.x > 0.5)
            result = orig * p0.z;
        else
            result = vec4(clamp(mix(o, c, p0.z), 0.0, 1.0) * orig.a, orig.a);
    } else if (kind == 6) {
        // Alpha Glow: the alpha's edge grown outward in rings, colored
        // from Start to End, behind the layer.
        float g = 0.0;
        for (int r = 1; r <= 6; ++r)
            for (int k = 0; k < 12; ++k) {
                float a = float(k) * 0.52359877559 + float(r) * 0.3;
                vec2 o = vec2(cos(a) * p0.x, sin(a) * p0.y) * (float(r) / 6.0);
                float fall = p1.x > 0.5 ? 1.0 - (float(r) - 0.5) / 6.0 : 1.0;
                g = max(g, S(lv + o).a * fall);
            }
        g = clamp(g * p0.z, 0.0, 1.0);
        vec3 col = p0.w > 0.5 ? mix(c2.rgb, c1.rgb, g) : c1.rgb;
        result = orig + vec4(col * g, g) * (1.0 - orig.a);
    } else if (kind == 7) {
        // Brush Strokes: each cell smeared along its stroke angle.
        vec2 cell = floor(lv / max(vec2(p0.y, p0.z), vec2(0.0001)));
        float h = hash12(cell + vec2(p1.w));
        float a = p0.x + (h - 0.5) * p1.y * 1.5;
        vec2 dir = vec2(cos(a) * p0.w, -sin(a) * p1.x);
        vec4 sum = vec4(0.0);
        for (int i = -3; i <= 3; ++i)
            sum += S(lv + dir * (float(i) / 6.0));
        sum /= 7.0;
        result = mix(sum, orig, p1.z);
    } else if (kind == 8) {
        // Roughen Edges: a fractal border eats into the sides and the
        // alpha's edges.
        vec2 border = vec2(p0.x, p0.y);
        float n = fbm(lv / max(vec2(p0.w, p1.x), vec2(0.0001)) + vec2(p1.y * 3.7), p1.z);
        float soft = (1.0 - clamp(p0.z, 0.0, 1.0)) * 0.5 + 0.02;
        float d = edgeDistance(lv, border);
        float keep = smoothstep(n - soft, n + soft, d);
        float a2 = S(lv + (vec2(n, fbm(lv / max(vec2(p0.w, p1.x), vec2(0.0001)) + vec2(5.2), p1.z)) - 0.5) * border).a;
        result = orig * keep * (orig.a > 0.0 ? min(a2 / orig.a, 1.0) : 0.0);
    } else if (kind == 9) {
        // Texturize: another track's picture embossed into this one.
        vec2 d = vec2(cos(p0.x) * p0.z, -sin(p0.x) * p0.w);
        float m = luma(M(lv + d).rgb) - luma(M(lv - d).rgb);
        result = vec4(clamp(straight(orig) * (1.0 + m * p0.y * 2.0), 0.0, 1.0) * orig.a, orig.a);
    } else if (kind == 10) {
        // Block Dissolve: random blocks vanish as Completion rises.
        vec2 cell = floor(lv / max(vec2(p0.y, p0.z), vec2(0.0001)));
        float h = hash12(cell + vec2(p1.x));
        result = orig * reveal(h, p0.x, p0.w);
    } else if (kind == 11) {
        // Gradient Wipe: the darkest parts of the gradient go first.
        float g = p0.w > 0.5 ? luma(straight(M(lv))) : luma(straight(orig));
        if (p0.z > 0.5)
            g = 1.0 - g;
        result = orig * reveal(g, p0.x, p0.y);
    } else if (kind == 12) {
        // Linear Wipe: a straight edge travels along the angle.
        vec2 size = vec2(p0.w, p1.x);
        vec2 dir = vec2(sin(p0.y), -cos(p0.y));
        float extent = 0.5 * (abs(dir.x) * size.x + abs(dir.y) * size.y);
        float s = dot((lv - 0.5) * size, dir);
        float t = 0.5 + s / max(2.0 * extent, 0.0001);
        result = orig * reveal(t, p0.x, p0.z / max(2.0 * extent, 0.0001));
    } else if (kind == 13) {
        // Radial Wipe: a hand sweeps around the center.
        vec2 size = vec2(p1.z, p1.w);
        vec2 d = (lv - vec2(p0.z, p0.w)) * size;
        float theta = atan(d.x, -d.y);
        float t = fract((theta - p0.y) / 6.28318530718 + 1.0);
        int type = int(p1.x + 0.5);
        if (type == 1) t = 1.0 - t;
        else if (type == 2) t = min(t, 1.0 - t) * 2.0;
        result = orig * reveal(t, p0.x, p1.y);
    } else if (kind == 14) {
        // Venetian Blinds: stripes that close as Completion rises.
        vec2 size = vec2(p1.x, p1.y);
        vec2 dir = vec2(cos(p0.y), sin(p0.y));
        float t = fract(dot(lv * size, dir) / max(p0.z, 0.0001));
        result = orig * reveal(t, p0.x, p0.w / max(p0.z, 0.0001));
    } else if (kind == 15) {
        // Edge Feather: alpha falls off toward every side.
        float d = clamp(edgeDistance(lv, vec2(p0.x, p0.y)), 0.0, 1.0);
        result = orig * (d * d * (3.0 - 2.0 * d));
    } else if (kind == 16) {
        // Channel Blur, one direction: each channel its own Gaussian, its
        // radius in uv along `dir`.
        vec4 radius = p0;
        vec2 dir = vec2(p1.x, p1.y);
        vec4 sum = vec4(0.0), total = vec4(0.0);
        for (int i = -8; i <= 8; ++i) {
            vec4 x = float(i) / 8.0 * radius;
            vec4 sigma = max(radius / 3.0, vec4(0.0001));
            vec4 w = exp(-0.5 * x * x / (sigma * sigma));
            sum.r += S(lv + dir * x.r).r * w.r;
            sum.g += S(lv + dir * x.g).g * w.g;
            sum.b += S(lv + dir * x.b).b * w.b;
            sum.a += S(lv + dir * x.a).a * w.a;
            total += w;
        }
        result = sum / total;
        result.rgb = min(result.rgb, vec3(result.a));
    } else if (kind == 17) {
        // Convolution Kernel: 3 x 3 weights, divided by Scale, plus Offset.
        vec3 sum = vec3(0.0);
        sum += S(lv + texel * vec2(-1.0, -1.0)).rgb * p0.x + S(lv + texel * vec2(0.0, -1.0)).rgb * p0.y + S(lv + texel * vec2(1.0, -1.0)).rgb * p0.z;
        sum += S(lv + texel * vec2(-1.0, 0.0)).rgb * p0.w + orig.rgb * p1.x + S(lv + texel * vec2(1.0, 0.0)).rgb * p1.y;
        sum += S(lv + texel * vec2(-1.0, 1.0)).rgb * p1.z + S(lv + texel * vec2(0.0, 1.0)).rgb * p1.w + S(lv + texel * vec2(1.0, 1.0)).rgb * p2.x;
        vec3 c = clamp(sum / (abs(p2.z) > 0.0001 ? p2.z : 1.0) + vec3(p2.y), 0.0, 1.0);
        result = vec4(min(c, vec3(orig.a)), orig.a);
    } else if (kind == 18) {
        // Median, and Dust & Scratches (only where it changes enough): the
        // middle of nine taps per channel.
        vec2 r = vec2(p0.x, p0.y);
        vec4 v0 = S(lv + r * vec2(-1.0, -1.0)), v1 = S(lv + r * vec2(0.0, -1.0)), v2 = S(lv + r * vec2(1.0, -1.0));
        vec4 v3 = S(lv + r * vec2(-1.0, 0.0)), v4 = orig, v5 = S(lv + r * vec2(1.0, 0.0));
        vec4 v6 = S(lv + r * vec2(-1.0, 1.0)), v7 = S(lv + r * vec2(0.0, 1.0)), v8 = S(lv + r * vec2(1.0, 1.0));
        vec4 t;
        // Paeth's median-of-nine network.
        t = min(v1, v2); v2 = max(v1, v2); v1 = t;
        t = min(v4, v5); v5 = max(v4, v5); v4 = t;
        t = min(v7, v8); v8 = max(v7, v8); v7 = t;
        t = min(v0, v1); v1 = max(v0, v1); v0 = t;
        t = min(v3, v4); v4 = max(v3, v4); v3 = t;
        t = min(v6, v7); v7 = max(v6, v7); v6 = t;
        t = min(v1, v2); v2 = max(v1, v2); v1 = t;
        t = min(v4, v5); v5 = max(v4, v5); v4 = t;
        t = min(v7, v8); v8 = max(v7, v8); v7 = t;
        v3 = max(v0, v3);
        v5 = min(v5, v8);
        t = min(v4, v7); v7 = max(v4, v7); v4 = t;
        v6 = max(v3, v6);
        v4 = max(v1, v4);
        v2 = min(v2, v5);
        v4 = min(v4, v7);
        t = min(v4, v2); v2 = max(v4, v2); v4 = t;
        v4 = max(v6, v4);
        v4 = min(v4, v2);
        if (p0.z < 0.0 || abs(luma(v4.rgb) - luma(orig.rgb)) > p0.z)
            result = v4;
    } else if (kind == 19) {
        // Noise HLS: hue, lightness and saturation noise in grains.
        vec2 cell = floor(lv / max(vec2(p1.x, p1.y), vec2(0.000001)));
        float nh = hash12(cell + vec2(p1.z * 7.0, 1.0)) - 0.5;
        float nl = hash12(cell + vec2(p1.z * 7.0, 2.0)) - 0.5;
        float ns = hash12(cell + vec2(p1.z * 7.0, 3.0)) - 0.5;
        if (p1.w > 0.5) {
            nh *= abs(nh) * 2.0;
            nl *= abs(nl) * 2.0;
            ns *= abs(ns) * 2.0;
        }
        vec3 hsl = rgbToHsl(clamp(straight(orig), 0.0, 1.0));
        hsl.x = fract(hsl.x + nh * p0.x + 1.0);
        hsl.y = clamp(hsl.y + ns * p0.z * 2.0, 0.0, 1.0);
        hsl.z = clamp(hsl.z + nl * p0.y * 2.0, 0.0, 1.0);
        result = vec4(hslToRgb(hsl) * orig.a, orig.a);
    } else if (kind == 20) {
        // Horizontal Hold and Vertical Hold: the picture slips and wraps.
        result = S(vec2(fract(lv.x + p0.x + p0.y * lv.y + 1.0), fract(lv.y + p0.z + 1.0)));
    } else if (kind == 21) {
        // Bevel Edges: four lit slopes around the layer's sides.
        vec2 th = max(vec2(p0.x, p0.y), vec2(0.000001));
        vec2 d = min(lv, vec2(1.0) - lv) / th;
        vec2 n = vec2(0.0);
        if (min(d.x, d.y) < 1.0)
            n = d.x < d.y ? vec2(lv.x < 0.5 ? -1.0 : 1.0, 0.0) : vec2(0.0, lv.y < 0.5 ? -1.0 : 1.0);
        vec2 light = vec2(sin(p0.z), -cos(p0.z));
        float s = dot(n, light) * p0.w;
        vec3 c = straight(orig);
        c = clamp(c + c1.rgb * max(s, 0.0) - c * max(-s, 0.0), 0.0, 1.0);
        result = vec4(c * orig.a, orig.a);
    } else if (kind == 22) {
        // Bevel Alpha: the alpha's slope, lit.
        vec2 th = vec2(p0.x, p0.y);
        float gx = S(lv + vec2(th.x, 0.0)).a - S(lv - vec2(th.x, 0.0)).a;
        float gy = S(lv + vec2(0.0, th.y)).a - S(lv - vec2(0.0, th.y)).a;
        vec2 light = vec2(sin(p0.z), -cos(p0.z));
        float s = dot(-vec2(gx, gy), light) * p0.w;
        vec3 c = straight(orig);
        c = clamp(c + c1.rgb * max(s, 0.0) - c * max(-s, 0.0), 0.0, 1.0);
        result = vec4(c * orig.a, orig.a);
    } else if (kind == 23) {
        // Checkerboard.
        vec2 size = vec2(p1.x, p1.y);
        vec2 q = floor((lv - vec2(p0.x, p0.y)) * size / max(vec2(p0.z, p0.w), vec2(0.0001)));
        float on = mod(q.x + q.y, 2.0) < 0.5 ? 1.0 : 0.0;
        result = overlay(orig, c1.rgb, on, p1.z, int(p1.w + 0.5));
    } else if (kind == 24) {
        // Circle.
        vec2 size = vec2(p1.x, p1.y);
        float d = length((lv - vec2(p0.x, p0.y)) * size);
        float a = 1.0 - smoothstep(p0.z - p0.w * 0.5 - 0.5, p0.z + p0.w * 0.5 + 0.5, d);
        if (p1.z > 0.5)
            a = 1.0 - a;
        result = overlay(orig, c1.rgb, a, p1.w, int(p2.x + 0.5));
    } else if (kind == 25) {
        // Ellipse: a ring, Inside Color toward the middle, Outside Color out.
        vec2 size = vec2(p1.z, p1.w);
        vec2 radii = max(vec2(p0.z, p0.w) * 0.5, vec2(0.5));
        vec2 q = (lv - vec2(p0.x, p0.y)) * size / radii;
        float r = length(q);
        float ring = abs(r - 1.0) * min(radii.x, radii.y);
        float soft = p1.y * p1.x * 0.5 + 0.5;
        float a = 1.0 - smoothstep(p1.x * 0.5 - soft, p1.x * 0.5 + soft, ring);
        float inner = clamp((r - 1.0) * min(radii.x, radii.y) / max(p1.x, 1.0) + 0.5, 0.0, 1.0);
        result = overlay(orig, mix(c1.rgb, c2.rgb, inner), a, p2.x, int(p2.y + 0.5));
    } else if (kind == 26) {
        // Grid: lines Border wide every cell.
        vec2 size = vec2(p1.y, p1.z);
        vec2 m = mod((lv - vec2(p0.x, p0.y)) * size, max(vec2(p0.z, p0.w), vec2(1.0)));
        float line = max(1.0 - smoothstep(p1.x - 0.5, p1.x + 0.5, m.x), 1.0 - smoothstep(p1.x - 0.5, p1.x + 0.5, m.y));
        if (p2.y > 0.5)
            line = 1.0 - line;
        result = overlay(orig, c1.rgb, line, p1.w, int(p2.x + 0.5));
    } else if (kind == 27) {
        // Cell Pattern: Voronoi cells, as bubbles, crystals or plates.
        vec2 size = vec2(p0.y, p0.z);
        vec2 p = lv * size / max(p0.x, 1.0);
        vec2 base = floor(p);
        float f1 = 8.0, f2 = 8.0, id = 0.0;
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                vec2 c = base + vec2(float(i), float(j));
                vec2 point = c + vec2(hash12(c + vec2(p0.w * 13.0)), hash12(c + vec2(31.0 + p0.w * 13.0)));
                float d = length(p - point);
                if (d < f1) {
                    f2 = f1;
                    f1 = d;
                    id = hash12(c + vec2(71.0));
                } else if (d < f2) {
                    f2 = d;
                }
            }
        int type = int(p1.x + 0.5);
        float v = type == 1 ? id : type == 2 ? clamp((f2 - f1) * 2.0, 0.0, 1.0) : clamp(1.0 - f1, 0.0, 1.0);
        v = clamp((v - 0.5) * p1.y + 0.5, 0.0, 1.0);
        result = overlay(orig, vec3(v), 1.0, p1.z, int(p1.w + 0.5));
    } else if (kind == 28) {
        // Difference Matte: what matches the other track goes transparent.
        float d = length(straight(orig) - straight(M(lv))) / 1.7320508;
        float keep = smoothstep(p0.x, p0.x + max(p0.y, 0.001), d);
        result = p0.z > 0.5 ? vec4(vec3(keep), 1.0) : orig * keep;
    } else if (kind == 29) {
        // Non Red Key: keys out green and blue backgrounds.
        vec3 c = straight(orig);
        float k = max(c.g, c.b) - c.r;
        float keep = 1.0 - smoothstep(p0.x - max(p0.y, 0.001), p0.x, k);
        if (p0.z > 0.5)
            c.g = min(c.g, max(c.r, c.b));
        if (p0.w > 0.5)
            c.b = min(c.b, max(c.r, c.g));
        float a = orig.a * keep;
        result = p1.x > 0.5 ? vec4(vec3(a), 1.0) : vec4(c * a, a);
    } else if (kind == 30) {
        // Remove Matte: undo a picture premultiplied against black or white.
        vec3 c = straight(orig);
        if (orig.a > 0.0 && p0.x > 0.5)
            c = (c - vec3(1.0 - orig.a)) / orig.a;
        else if (orig.a > 0.0)
            c = c / orig.a;
        result = vec4(clamp(c, 0.0, 1.0) * orig.a, orig.a);
    } else if (kind == 31) {
        // Compound Blur: blur as deep as another track is bright.
        float g = luma(straight(M(lv)));
        if (p0.z > 0.5)
            g = 1.0 - g;
        vec2 r = vec2(p0.x, p0.y) * g;
        vec4 sum = orig;
        for (int i = 1; i < 24; ++i) {
            float f = sqrt(float(i) / 23.0);
            float a = float(i) * 2.39996323;
            sum += S(lv + vec2(cos(a), sin(a)) * r * f);
        }
        result = sum / 24.0;
    } else if (kind == 32) {
        // Camera View: the layer as a card turned in 3D and seen through a
        // lens, inside the layer's own frame.
        vec2 size = vec2(p1.z, p1.w);
        vec3 a = vec3(p0.x, p0.y, p0.z);
        vec3 ax = turn(vec3(1.0, 0.0, 0.0), a), ay = turn(vec3(0.0, 1.0, 0.0), a), n = turn(vec3(0.0, 0.0, 1.0), a);
        vec3 r = vec3((lv - 0.5) * size / max(p1.y, 0.001), p0.w);
        vec3 c = vec3(0.0, 0.0, p1.x);
        float denom = dot(r, n);
        result = vec4(0.0);
        if (abs(denom) > 0.00001) {
            float t = dot(c, n) / denom;
            vec3 hit = r * t - c;
            vec2 q = vec2(dot(hit, ax), dot(hit, ay)) / size + 0.5;
            if (t > 0.0 && q.x >= 0.0 && q.y >= 0.0 && q.x <= 1.0 && q.y <= 1.0)
                result = S(q);
        }
    } else if (kind == 33) {
        // Noise Alpha: grains of noise in the alpha channel.
        vec2 cell = floor(lv / max(vec2(p1.x, p1.y), vec2(0.000001)));
        float n = hash12(cell + vec2(p0.y * 7.0, 5.0));
        if (p0.w > 0.5)
            n = n * n;
        float a = p0.z > 0.5 ? clamp(orig.a + (n - 0.5) * 2.0 * p0.x, 0.0, 1.0) : orig.a * (1.0 - p0.x * n);
        result = vec4(straight(orig) * a, a);
    } else if (kind == 34) {
        // Write-on: the brush's strokes (t1) on the picture, alone, or
        // revealing it.
        vec4 m = M(lv);
        int style = int(p0.x + 0.5);
        result = style == 1 ? m : style == 2 ? orig * m.a : m + orig * (1.0 - m.a);
    } else if (kind == 35) {
        // Arithmetic: each channel against a value.
        vec3 c = straight(orig);
        vec3 v = vec3(p0.y, p0.z, p0.w);
        int op = int(p0.x + 0.5);
        vec3 o = vec3(arith(op, c.r, v.r), arith(op, c.g, v.g), arith(op, c.b, v.b));
        result = vec4(clamp(o, 0.0, 1.0) * orig.a, orig.a);
    } else if (kind == 36) {
        // Blend: with another track by crossfade, its color, its tint, or
        // the darker or lighter of the two.
        vec3 c = straight(orig);
        vec4 mm = M(lv);
        vec3 m = straight(mm);
        int mode = int(p0.x + 0.5);
        vec3 o = mode == 1 ? m - vec3(luma(m)) + vec3(luma(c)) : mode == 2 ? mix(c, m - vec3(luma(m)) + vec3(luma(c)), 0.5)
               : mode == 3 ? min(c, m) : mode == 4 ? max(c, m) : m;
        if (mode == 0)
            result = mix(mm, orig, p0.y);
        else
            result = vec4(clamp(mix(o, c, p0.y), 0.0, 1.0) * orig.a, orig.a);
    } else if (kind == 37) {
        // Calculations: a channel of this clip and one of another track,
        // combined by a blend mode.
        vec4 a = channelOf(orig, int(p0.x + 0.5));
        if (p0.y > 0.5)
            a.rgb = vec3(1.0) - a.rgb;
        vec4 b = channelOf(M(lv), int(p0.z + 0.5));
        if (p0.w > 0.5)
            b.rgb = vec3(1.0) - b.rgb;
        vec3 o = mixMode(int(p1.y + 0.5), a.rgb, b.rgb);
        vec3 c = mix(a.rgb, o, p1.x * b.a);
        float alpha = p1.z > 0.5 ? orig.a : max(orig.a, b.a * p1.x);
        result = vec4(clamp(c, 0.0, 1.0) * alpha, alpha);
    } else if (kind == 38) {
        // Compound Arithmetic: another track's picture against this one.
        vec3 c = straight(orig);
        vec4 mm = M(lv);
        vec3 m = straight(mm);
        int op = int(p0.x + 0.5);
        vec3 o = op == 0 ? m : op == 1 ? c + m : op == 2 ? c - m : op == 3 ? c * m : op == 4 ? abs(c - m)
               : op == 5 ? min(c, m) : op == 6 ? max(c, m) : c + m - c * m;
        o = clamp(o, 0.0, 1.0);
        float a = p0.y > 0.5 ? max(orig.a, mm.a) : orig.a;
        result = mix(vec4(o * a, a), orig, p0.z);
    } else if (kind == 39) {
        // Set Matte: alpha from a channel of another track.
        float k = channelOf(M(lv), int(p0.x + 0.5)).r;
        if (p0.y > 0.5)
            k = 1.0 - k;
        result = orig * k;
    } else if (kind == 40) {
        // Solid Composite: the clip over a solid color.
        vec4 under = vec4(c1.rgb * p0.y, p0.y);
        vec4 over = orig * p0.x;
        int mode = int(p0.z + 0.5);
        if (mode == 0) {
            result = over + under * (1.0 - over.a);
        } else {
            vec3 o = mixMode(mode, c1.rgb, straight(over));
            vec3 base = mix(c1.rgb, o, over.a);
            float a = max(over.a, under.a);
            result = vec4(base * a, a);
        }
    } else if (kind == 41) {
        // Eyedropper Fill: the average color around a point, over the clip.
        vec4 sum = vec4(0.0);
        for (int j = -2; j <= 2; ++j)
            for (int i = -2; i <= 2; ++i)
                sum += S(vec2(p0.x, p0.y) + vec2(float(i), float(j)) * 0.5 * vec2(p0.z, p0.w));
        vec3 fill = straight(sum / 25.0);
        float a = p1.x > 0.5 ? orig.a : 1.0;
        result = mix(vec4(fill * a, a), orig, p1.y);
    } else if (kind == 42) {
        // Image Matte Key: a still's alpha or luma decides what shows.
        vec4 m = M(lv);
        float k = p0.x > 0.5 ? luma(straight(m)) * m.a : m.a;
        if (p0.y > 0.5)
            k = 1.0 - k;
        result = orig * k;
    } else if (kind == 43) {
        // Grain: soft value noise a grain wide, strongest in the midtones,
        // with color noise per channel when asked (fx_stylize.cpp's twin).
        vec2 g = lv / max(vec2(p0.y, p0.z), vec2(0.000001)) + vec2(p0.w * 13.0, p0.w * 7.0);
        float nl = (valueNoise(g) - 0.5) * 2.0;
        vec3 c = straight(orig);
        float l = luma(c);
        float weight = 1.0 - p1.y * (2.0 * l - 1.0) * (2.0 * l - 1.0);
        float d = nl * p0.x * weight;
        vec3 outc;
        for (int i = 0; i < 3; ++i) {
            float k = float(i + 1);
            float nc = p1.x > 0.0 ? (valueNoise(g + vec2(31.7 * k, -17.3 * k)) - 0.5) * 2.0 : nl;
            outc[i] = clamp(c[i] + d + (nc - nl) * p1.x * p0.x * weight, 0.0, 1.0);
        }
        result = vec4(outc * orig.a, orig.a);
    } else if (kind == 44) {
        // Sharpen (masked): the layer draw's cross kernel.
        vec4 around = S(lv + vec2(texel.x, 0.0)) + S(lv - vec2(texel.x, 0.0)) + S(lv + vec2(0.0, texel.y)) + S(lv - vec2(0.0, texel.y));
        result = vec4(clamp(orig.rgb * (1.0 + 4.0 * p0.x) - around.rgb * p0.x, vec3(0.0), vec3(orig.a)), orig.a);
    } else if (kind == 45) {
        // Unsharp Mask (masked): away from a Gaussian of the neighborhood.
        float sigma = max(p0.y, 0.1);
        vec3 sum = vec3(0.0);
        float total = 0.0;
        for (int j = -3; j <= 3; ++j)
            for (int i = -3; i <= 3; ++i) {
                vec2 o = vec2(float(i), float(j)) * 0.75;
                float w = exp(-0.5 * dot(o, o));
                sum += S(lv + o * sigma * texel).rgb * w;
                total += w;
            }
        vec3 diff = orig.rgb - sum / total;
        result = orig;
        if (abs(luma(diff)) > p0.z)
            result.rgb = clamp(orig.rgb + diff * p0.x, vec3(0.0), vec3(orig.a));
    } else if (kind == 46) {
        // Mosaic (masked): blocks across and down.
        vec2 n = max(p0.xy, vec2(1.0));
        result = S((floor(lv * n) + 0.5) / n);
    } else if (kind == 47) {
        // Noise (masked): per pixel and per frame, grey or colored.
        vec2 q = floor(lv / texel) + vec2(p0.z * 17.0, p0.z * 31.0);
        float n1 = fract(sin(dot(q, vec2(12.9898, 78.233))) * 43758.5453) - 0.5;
        vec3 n = vec3(n1);
        if (p0.y > 0.5) {
            n.g = fract(sin(dot(q, vec2(39.3468, 11.1353))) * 24634.6345) - 0.5;
            n.b = fract(sin(dot(q, vec2(73.156, 52.235))) * 31415.9265) - 0.5;
        }
        result = vec4(clamp(straight(orig) + n * p0.x, 0.0, 1.0) * orig.a, orig.a);
    } else if (kind == 48) {
        // Vignette (masked).
        float d = length(lv - 0.5) * 1.4142;
        float edge = smoothstep(p0.y, p0.y + max(p0.z, 0.02), d);
        result = vec4(clamp(straight(orig) * (1.0 + p0.x * edge), 0.0, 1.0) * orig.a, orig.a);
    } else if (kind == 49) {
        // Directional Blur (masked): taps along the angle, Length long
        // (as fractions of the layer's width and height).
        vec2 dir = vec2(cos(p0.z) * p0.x, sin(p0.z) * p0.y);
        vec4 sum = vec4(0.0);
        for (int i = 0; i < 17; ++i)
            sum += S(lv + dir * (float(i) / 16.0 - 0.5));
        result = sum / 17.0;
    } else if (kind == 50) {
        // Mirror (masked): reflect what lies past the line.
        vec2 n = vec2(cos(p0.z), sin(p0.z));
        vec2 q = lv;
        float side = dot(q - p0.xy, n);
        if (side > 0.0)
            q -= 2.0 * side * n;
        result = S(q);
    }
    // The effect's mask: the pass shows only where it covers.
    if (pad.w > 0.5)
        result = mix(orig, result, texture(t2, vUv).r);
    fragColor = result;
}
