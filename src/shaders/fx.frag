#version 440

// Every pass of the renderer in one shader, picked by misc.x:
// 0 RGBA source, 1 YUV 4:2:0, 2 NV12 (8 or 16-bit planes): convert, crop and grade into a layer
// 3 solid color, 4 one direction of a Gaussian blur, 5 composite a layer,
// 6 blend a layer onto the backdrop with one of Premiere's blend modes.

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec2 vPos;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Fx {
    mat4 mvp;
    mat4 model;
    mat4 yuv;       // YUV to RGB, offsets in the last column
    vec4 crop;      // left, top, right, bottom as fractions
    vec4 c1;        // exposure, contrast, highlights, shadows
    vec4 c2;        // whites, blacks, temperature, tint
    vec4 c3;        // saturation, vibrance, black & white, invert
    vec4 tintBlack; // rgb, amount
    vec4 tintWhite; // rgb, size of the Lumetri look table in t3 (0 for none)
    vec4 misc;      // mode, flip y, opacity, grade on
    vec4 wipe;      // unused, unused, unused, premultiplied source
    vec4 solid;     // rgba
    vec4 blur;      // step x, step y, radius in texels
    vec4 seq;       // viewport x, y, width, height in target pixels
    vec4 fx1;       // mosaic x, mosaic y, flips (1 h, 2 v), sharpen
    vec4 fx2;       // key on, tolerance, softness, spill
    vec4 keyColor;  // rgb, dominant channel
    vec4 fx3;       // brightness, gamma, vignette amount, vignette midpoint
    vec4 fx4;       // vignette feather, source texel width and height, blend mode
    vec4 mask1;     // mask shape, Mask Opacity (negative inverted), feather and expansion in uv
    vec4 mask2;     // mask x, y, width, height in uv
    vec4 fx5;       // mirror on, mirror center x, y (uv), mirror angle (radians)
    vec4 fx6;       // noise amount, noise in color, noise seed, lens curvature
    vec4 fx7;       // unsharp amount (fraction), radius in source pixels, threshold (0..1), mask rotation (radians)
    vec4 fx8;       // track matte on, luma, reverse; Composite in Linear Color (1 gamma to linear, 2 linear to gamma)
    vec4 fx9;       // transfer (0 SDR, 1 PQ, 2 HLG), sample scale for 16-bit planes, LUT tetrahedral, HDR graphics white (nits)
    vec4 fx10;      // padding around the layer as a fraction of the texture (x, y), silhouette on, exposure in linear light
    vec4 fx11;      // silhouette color rgb, Field Options (1 keep upper field, 2 keep lower, 3 flicker removal)
    vec4 fx12;      // HDR tone mapping: method (0 clip, 1 neutral, 2 filmic), SDR Conform gain, contrast, knee
    vec4 fx13;      // HDR tone mapping: highlight saturation (1 keeps all), gamut compression on; vignette roundness
};

layout(binding = 1) uniform sampler2D t0;
layout(binding = 2) uniform sampler2D t1;
layout(binding = 3) uniform sampler2D t2;
layout(binding = 4) uniform sampler2D t3; // Lumetri look: N slices of N x N, blue picks the slice
layout(binding = 5) uniform sampler2D t4; // masks drawn across the layer: red Opacity's polygon or path, green Lumetri's

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// Keep in step with gradePixel() in compositor.cpp, the software path.
vec3 grade(vec3 c)
{
    if (fx10.w > 0.5)   // color space aware: exposure scales light, not the encoded signal
        c = pow(pow(max(c, vec3(0.0)), vec3(2.4)) * exp2(c1.x), vec3(1.0 / 2.4));
    else
        c *= exp2(c1.x);
    float l = luma(c);
    c += c1.z * 0.005 * smoothstep(0.4, 1.0, l);
    c += c1.w * 0.005 * (1.0 - smoothstep(0.0, 0.6, l));
    c = (c - 0.5) * (1.0 + c1.y * 0.01) + 0.5;
    c = c * (1.0 + c2.x * 0.005) + c2.y * 0.005;
    c.r += c2.z * 0.003;
    c.b -= c2.z * 0.003;
    c.g -= c2.w * 0.003;
    l = luma(c);
    c = vec3(l) + (c - vec3(l)) * (c3.x * 0.01);
    float mx = max(c.r, max(c.g, c.b));
    float mn = min(c.r, min(c.g, c.b));
    c = vec3(l) + (c - vec3(l)) * (1.0 + c3.y * 0.01 * (1.0 - clamp(mx - mn, 0.0, 1.0)));
    c += (vec3(l) - c) * c3.z;
    c += (vec3(1.0) - 2.0 * c) * c3.w;
    if (tintBlack.a > 0.0) {
        vec3 mapped = mix(tintBlack.rgb, tintWhite.rgb, clamp(l, 0.0, 1.0));
        c += (mapped - c) * tintBlack.a;
    }
    c += vec3(fx3.x);
    if (abs(fx3.y - 1.0) > 0.0001)
        c = pow(max(c, vec3(0.0)), vec3(1.0 / max(fx3.y, 0.01)));
    return clamp(c, 0.0, 1.0);
}

// Trilinear lookup in the 3D table laid out flat in t3: bilinear inside
// two neighboring blue slices, then mixed between them.
vec3 applyLut(vec3 c, float n)
{
    c = clamp(c, 0.0, 1.0) * (n - 1.0);
    float slice = floor(c.b);
    float next = min(slice + 1.0, n - 1.0);
    float f = c.b - slice;
    vec2 inSlice = vec2((c.r + 0.5) / (n * n), (c.g + 0.5) / n);
    vec3 a = texture(t3, inSlice + vec2(slice / n, 0.0)).rgb;
    vec3 b = texture(t3, inSlice + vec2(next / n, 0.0)).rgb;
    return mix(a, b, f);
}

// Project Settings > 3D LUT Interpolation: Tetrahedral. Each corner is read
// at its texel's center, so the bilinear sampler returns it exactly. Keep in
// step with ColorLut::applyTetrahedral() in colorlut.cpp.
vec3 lutAt(vec3 i, float n)
{
    return texture(t3, vec2((i.b * n + i.r + 0.5) / (n * n), (i.g + 0.5) / n)).rgb;
}
vec3 applyLutTetra(vec3 c, float n)
{
    c = clamp(c, 0.0, 1.0) * (n - 1.0);
    vec3 b = min(floor(c), vec3(n - 2.0));
    vec3 f = c - b;
    vec3 c000 = lutAt(b, n);
    vec3 c111 = lutAt(b + vec3(1.0), n);
    if (f.r > f.g) {
        if (f.g > f.b)
            return (1.0 - f.r) * c000 + (f.r - f.g) * lutAt(b + vec3(1, 0, 0), n) + (f.g - f.b) * lutAt(b + vec3(1, 1, 0), n) + f.b * c111;
        if (f.r > f.b)
            return (1.0 - f.r) * c000 + (f.r - f.b) * lutAt(b + vec3(1, 0, 0), n) + (f.b - f.g) * lutAt(b + vec3(1, 0, 1), n) + f.g * c111;
        return (1.0 - f.b) * c000 + (f.b - f.r) * lutAt(b + vec3(0, 0, 1), n) + (f.r - f.g) * lutAt(b + vec3(1, 0, 1), n) + f.g * c111;
    }
    if (f.b > f.g)
        return (1.0 - f.b) * c000 + (f.b - f.g) * lutAt(b + vec3(0, 0, 1), n) + (f.g - f.r) * lutAt(b + vec3(0, 1, 1), n) + f.r * c111;
    if (f.b > f.r)
        return (1.0 - f.g) * c000 + (f.g - f.b) * lutAt(b + vec3(0, 1, 0), n) + (f.b - f.r) * lutAt(b + vec3(0, 1, 1), n) + f.r * c111;
    return (1.0 - f.g) * c000 + (f.g - f.r) * lutAt(b + vec3(0, 1, 0), n) + (f.r - f.b) * lutAt(b + vec3(1, 1, 0), n) + f.b * c111;
}

// HDR to the Rec. 709 sequence. Keep in step with hdr::toSdr() in
// videodecoder.cpp, the software path.
float pqToNits(float e)
{
    float p = pow(clamp(e, 0.0, 1.0), 1.0 / 78.84375);
    return 10000.0 * pow(max(p - 0.8359375, 0.0) / (18.8515625 - 18.6875 * p), 1.0 / 0.1593017578125);
}
float hlgToScene(float e)
{
    e = clamp(e, 0.0, 1.0);
    return e <= 0.5 ? e * e / 3.0 : (exp((e - 0.55991073) / 0.17883277) + 0.28466892) / 12.0;
}
// Camera log to scene light. Keep in step with colorpipe::logToSdr() in
// colorlut.cpp.
float logToLinear(float decoded, int t)
{
    float x = (decoded * 876.0 + 64.0) / 1023.0; // back to code values over 1023
    if (t == 3) {
        float cv = x * 1023.0;
        return cv >= 171.2102946929 ? pow(10.0, (cv - 420.0) / 261.5) * 0.19 - 0.01
                                    : (cv - 95.0) * 0.01125 / (171.2102946929 - 95.0);
    }
    if (t == 4)
        return x < 0.181 ? (x - 0.125) / 5.6 : pow(10.0, (x - 0.598206) / 0.241514) - 0.00873;
    if (t == 5)
        return x > 5.367655 * 0.010591 + 0.092809 ? (pow(10.0, (x - 0.385537) / 0.247190) - 0.052272) / 5.555556
                                                  : (x - 0.092809) / 5.367655;
    if (t == 6)
        return x >= 0.100537775 ? (pow(10.0, (x - 0.790453) / 0.344676) - 0.009468) / 0.555556
                                : (x - 0.092864) / 8.735631;
    const float r0 = -0.05641088, c = 47.28711236, g = 0.08550479, be = 0.69336945;
    float pt = c * (0.01 - r0) * (0.01 - r0);
    return x >= pt ? exp2((x - be) / g) - 0.00964052 : (x >= 0.0 ? sqrt(x / c) + r0 : r0);
}
vec3 logToSdr(vec3 e, int t)
{
    vec3 l = vec3(logToLinear(e.r, t), logToLinear(e.g, t), logToLinear(e.b, t));
    mat3 m; // rows, camera gamut to Rec. 709
    if (t == 3)
        m = mat3(1.6269474, -0.5401385, -0.0868089, -0.1785155, 1.4179409, -0.2394254, -0.0444361, -0.1959199, 1.2403560);
    else if (t == 4)
        m = mat3(1.806576, -0.695697, -0.110879, -0.170090, 1.305955, -0.135865, -0.025206, -0.154468, 1.179674);
    else if (t == 5)
        m = mat3(1.617523, -0.537287, -0.080237, -0.070573, 1.334613, -0.264040, -0.021102, -0.226954, 1.248056);
    else
        m = mat3(1.6605, -0.5876, -0.0728, -0.1246, 1.1329, -0.0083, -0.0182, -0.1006, 1.1187);
    vec3 c = l * m; // row vector times the transposed columns = matrix rows applied
    const float knee = 0.8, white = 8.0;
    float mx = max(c.r, max(c.g, c.b));
    if (mx > knee) {
        float u = (mx - knee) / (1.0 - knee);
        float mapped = knee + (1.0 - knee) * u * (1.0 + u / (white * white)) / (1.0 + u);
        c *= mapped / mx;
    }
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.4));
}

vec3 toSdr(vec3 e, int transfer)
{
    if (transfer >= 3)
        return logToSdr(e, transfer);
    float refWhite = fx9.w > 0.0 ? fx9.w : 203.0;
    vec3 l;
    if (transfer == 1) {
        l = vec3(pqToNits(e.r), pqToNits(e.g), pqToNits(e.b)) / refWhite;
    } else {
        l = vec3(hlgToScene(e.r), hlgToScene(e.g), hlgToScene(e.b));
        float y = dot(l, vec3(0.2627, 0.6780, 0.0593));
        l *= 1000.0 * pow(max(y, 1e-6), 0.2) / refWhite;
    }
    vec3 c = vec3(dot(l, vec3(1.6605, -0.5876, -0.0728)),
                  dot(l, vec3(-0.1246, 1.1329, -0.0083)),
                  dot(l, vec3(-0.0182, -0.1006, 1.1187)));
    if (fx13.y > 0.5) {
        float y = luma(c), mn = min(c.r, min(c.g, c.b));
        if (mn < 0.0 && y > 0.0)
            c = y + (c - y) * (0.92 * y / (y - mn));
    }
    c = max(c, vec3(0.0)) * fx12.y;
    if (fx12.z != 0.0)
        c = 0.18 * pow(c / 0.18, vec3(1.0 + fx12.z));
    int method = int(fx12.x + 0.5);
    if (method == 2) {
        vec3 x = c * 0.6;
        c = x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14);
    } else if (method == 1) {
        float knee = clamp(fx12.w, 0.3, 0.98);
        float white = max(1.01, (1000.0 / refWhite - knee) / (1.0 - knee));
        float m = max(c.r, max(c.g, c.b));
        if (m > knee) {
            float u = (m - knee) / (1.0 - knee);
            float mapped = knee + (1.0 - knee) * u * (1.0 + u / (white * white)) / (1.0 + u);
            c *= mapped / m;
        }
    }
    if (fx13.x < 1.0 && method != 0) {
        float knee = clamp(fx12.w, 0.3, 0.98);
        float w = smoothstep(knee, 1.0, max(c.r, max(c.g, c.b)));
        float y = luma(c);
        c = y + (c - y) * (1.0 - (1.0 - max(fx13.x, 0.0)) * w);
    }
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.4));
}

vec4 sampleRaw(int mode, vec2 uv)
{
    if (mode == 1 || mode == 2) {
        vec3 s = mode == 1 ? vec3(texture(t0, uv).r, texture(t1, uv).r, texture(t2, uv).r)
                           : vec3(texture(t0, uv).r, texture(t1, uv).rg);
        if (fx9.y > 0.0)
            s *= fx9.y;
        vec3 rgb = (yuv * vec4(s, 1.0)).rgb;
        int transfer = int(fx9.x + 0.5);
        if (transfer > 0)
            rgb = toSdr(clamp(rgb, 0.0, 1.0), transfer);
        return vec4(rgb, 1.0);
    }
    vec4 c = texture(t0, uv);
    if (wipe.w > 0.5 && c.a > 0.0)
        c.rgb /= c.a;
    return c;
}

// Field Options on the way in: a dropped field's lines are the mean of the
// lines around them; flicker removal filters every line [1 2 1].
vec4 sampleSource(int mode, vec2 uv)
{
    int fields = int(fx11.w + 0.5);
    if (fields == 0 || fx4.z <= 0.0)
        return sampleRaw(mode, uv);
    vec2 dy = vec2(0.0, fx4.z);
    if (fields == 3)
        return 0.25 * sampleRaw(mode, uv - dy) + 0.5 * sampleRaw(mode, uv) + 0.25 * sampleRaw(mode, uv + dy);
    float row = floor(uv.y / fx4.z);
    bool dropped = mod(row, 2.0) == (fields == 1 ? 1.0 : 0.0);
    return dropped ? 0.5 * (sampleRaw(mode, uv - dy) + sampleRaw(mode, uv + dy)) : sampleRaw(mode, uv);
}

// Blend modes, after the W3C Compositing and Blending spec.
float lumOf(vec3 c) { return dot(c, vec3(0.3, 0.59, 0.11)); }
vec3 clipColor(vec3 c)
{
    float l = lumOf(c);
    float n = min(c.r, min(c.g, c.b));
    float x = max(c.r, max(c.g, c.b));
    if (n < 0.0) c = vec3(l) + (c - vec3(l)) * l / max(l - n, 0.0001);
    if (x > 1.0) c = vec3(l) + (c - vec3(l)) * (1.0 - l) / max(x - l, 0.0001);
    return c;
}
vec3 setLum(vec3 c, float l) { return clipColor(c + vec3(l - lumOf(c))); }
float satOf(vec3 c) { return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b)); }
vec3 setSat(vec3 c, float s)
{
    float mx = max(c.r, max(c.g, c.b));
    float mn = min(c.r, min(c.g, c.b));
    return mx > mn ? (c - vec3(mn)) * s / (mx - mn) : vec3(0.0);
}
float burn(float b, float s) { return b >= 1.0 ? 1.0 : (s <= 0.0 ? 0.0 : 1.0 - min(1.0, (1.0 - b) / s)); }
float dodge(float b, float s) { return b <= 0.0 ? 0.0 : (s >= 1.0 ? 1.0 : min(1.0, b / (1.0 - s))); }
float hard(float b, float s) { return s <= 0.5 ? 2.0 * b * s : 1.0 - 2.0 * (1.0 - b) * (1.0 - s); }
float soft(float b, float s)
{
    if (s <= 0.5)
        return b - (1.0 - 2.0 * s) * b * (1.0 - b);
    float d = b <= 0.25 ? ((16.0 * b - 12.0) * b + 4.0) * b : sqrt(b);
    return b + (2.0 * s - 1.0) * (d - b);
}
float vivid(float b, float s) { return s <= 0.5 ? burn(b, 2.0 * s) : dodge(b, 2.0 * s - 1.0); }
float pin(float b, float s) { return s <= 0.5 ? min(b, 2.0 * s) : max(b, 2.0 * s - 1.0); }
float divideBy(float b, float s) { return s <= 0.0 ? 1.0 : min(1.0, b / s); }
vec3 blendColor(int m, vec3 b, vec3 s)
{
    if (m == 2) return min(b, s);
    if (m == 3) return b * s;
    if (m == 4) return vec3(burn(b.r, s.r), burn(b.g, s.g), burn(b.b, s.b));
    if (m == 5) return max(b + s - vec3(1.0), vec3(0.0));
    if (m == 6) return lumOf(s) < lumOf(b) ? s : b;
    if (m == 7) return max(b, s);
    if (m == 8) return b + s - b * s;
    if (m == 9) return vec3(dodge(b.r, s.r), dodge(b.g, s.g), dodge(b.b, s.b));
    if (m == 10) return min(b + s, vec3(1.0));
    if (m == 11) return lumOf(s) > lumOf(b) ? s : b;
    if (m == 12) return vec3(hard(s.r, b.r), hard(s.g, b.g), hard(s.b, b.b));
    if (m == 13) return vec3(soft(b.r, s.r), soft(b.g, s.g), soft(b.b, s.b));
    if (m == 14) return vec3(hard(b.r, s.r), hard(b.g, s.g), hard(b.b, s.b));
    if (m == 15) return vec3(vivid(b.r, s.r), vivid(b.g, s.g), vivid(b.b, s.b));
    if (m == 16) return clamp(b + 2.0 * s - vec3(1.0), 0.0, 1.0);
    if (m == 17) return vec3(pin(b.r, s.r), pin(b.g, s.g), pin(b.b, s.b));
    if (m == 18) return step(vec3(1.0), b + s);
    if (m == 19) return abs(b - s);
    if (m == 20) return b + s - 2.0 * b * s;
    if (m == 21) return max(b - s, vec3(0.0));
    if (m == 22) return vec3(divideBy(b.r, s.r), divideBy(b.g, s.g), divideBy(b.b, s.b));
    if (m == 23) return setLum(setSat(s, satOf(b)), lumOf(b));
    if (m == 24) return setLum(setSat(b, satOf(s)), lumOf(b));
    if (m == 25) return setLum(s, lumOf(b));
    if (m == 26) return setLum(b, lumOf(s));
    return s;
}

void main()
{
    int mode = int(misc.x + 0.5);
    vec2 uv = vUv;
    if (misc.y > 0.5)
        uv.y = 1.0 - uv.y;

    if (mode == 3) {
        vec3 rgb = fx8.w > 0.5 ? pow(solid.rgb, vec3(2.2)) : solid.rgb;
        fragColor = vec4(rgb * solid.a, solid.a) * misc.z;
        return;
    }
    if (mode == 4) {
        float radius = max(blur.z, 0.001);
        float sigma = radius / 3.0;
        vec4 sum = vec4(0.0);
        float total = 0.0;
        for (int i = -16; i <= 16; ++i) {
            float x = float(i) * radius / 16.0;
            float w = exp(-0.5 * x * x / (sigma * sigma));
            sum += texture(t0, uv + blur.xy * x) * w;
            total += w;
        }
        fragColor = sum / total;
        return;
    }
    if (mode == 6) {
        // Blend a rendered layer (t1) onto the backdrop (t0).
        vec4 back = texture(t0, uv);
        vec4 src = texture(t1, uv);
        vec3 cb = back.a > 0.0 ? back.rgb / back.a : vec3(0.0);
        vec3 cs = src.a > 0.0 ? src.rgb / src.a : vec3(0.0);
        int m = int(fx4.w + 0.5);
        if (m == 1) {
            float n = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);
            fragColor = vec4(n < src.a ? cs : cb, 1.0);
            return;
        }
        fragColor = vec4(mix(cb, clamp(blendColor(m, cb, cs), 0.0, 1.0), src.a), 1.0);
        return;
    }
    if (mode == 5) {
        vec2 sp = (vPos - seq.xy) / max(seq.zw, vec2(1.0));
        vec4 c = texture(t0, uv);
        if (fx8.x > 0.5) {
            // Track Matte Key: the matte track's picture, rendered to a
            // sequence-sized texture, sets how much of this layer shows.
            vec2 mp = vec2(sp.x, misc.y > 0.5 ? 1.0 - sp.y : sp.y);
            vec4 m = texture(t1, mp);
            float k = fx8.y > 0.5 ? luma(m.rgb) : m.a;
            if (sp.x < 0.0 || sp.y < 0.0 || sp.x > 1.0 || sp.y > 1.0)
                k = 0.0;
            c *= fx8.z > 0.5 ? 1.0 - k : k;
        }
        if (fx8.w > 0.5 && c.a > 0.0)
            c.rgb = pow(max(c.rgb / c.a, vec3(0.0)), vec3(fx8.w > 1.5 ? 1.0 / 2.2 : 2.2)) * c.a;
        fragColor = c * misc.z;
        return;
    }

    // A layer with room around it (a drop shadow's blur spreads into it):
    // lv is the position inside the layer proper.
    vec2 lv = vUv;
    if (fx10.x > 0.0 || fx10.y > 0.0) {
        vec2 inner = vec2(1.0) - 2.0 * fx10.xy;
        lv = (vUv - fx10.xy) / inner;
        uv = (uv - fx10.xy) / inner;
        if (lv.x < 0.0 || lv.y < 0.0 || lv.x > 1.0 || lv.y > 1.0) {
            fragColor = vec4(0.0);
            return;
        }
    }
    if (lv.x < crop.x || lv.y < crop.y || lv.x > 1.0 - crop.z || lv.y > 1.0 - crop.w) {
        fragColor = vec4(0.0);
        return;
    }
    // Source-space effects: lens distortion, mirror, flips, mosaic, sharpen.
    vec2 suv = uv;
    if (fx6.w != 0.0) {
        // Barrel (positive) or pincushion (negative), from the center.
        vec2 d = suv - 0.5;
        suv = 0.5 + d * (1.0 + fx6.w * dot(d, d) * 1.6);
        if (suv.x < 0.0 || suv.y < 0.0 || suv.x > 1.0 || suv.y > 1.0) {
            fragColor = vec4(0.0);
            return;
        }
    }
    if (fx5.x > 0.5) {
        // Reflect what lies past the line through the center at the angle.
        vec2 n = vec2(cos(fx5.w), sin(fx5.w));
        float side = dot(suv - fx5.yz, n);
        if (side > 0.0)
            suv -= 2.0 * side * n;
    }
    int flips = int(fx1.z + 0.5);
    if (flips == 1 || flips == 3) suv.x = 1.0 - suv.x;
    if (flips >= 2) suv.y = 1.0 - suv.y;
    if (fx1.x > 0.5 && fx1.y > 0.5)
        suv = (floor(suv * fx1.xy) + 0.5) / fx1.xy;
    vec4 color = sampleSource(mode, suv);
    if (fx1.w != 0.0) {
        vec2 texel = fx4.yz;
        vec4 around = sampleSource(mode, suv + vec2(texel.x, 0.0)) + sampleSource(mode, suv - vec2(texel.x, 0.0))
                    + sampleSource(mode, suv + vec2(0.0, texel.y)) + sampleSource(mode, suv - vec2(0.0, texel.y));
        color.rgb = color.rgb * (1.0 + 4.0 * fx1.w) - around.rgb * fx1.w;
    }
    if (fx7.x != 0.0) {
        // Unsharp Mask: push each pixel away from a Gaussian blur of its
        // neighborhood, where the difference clears the threshold. A 7 x 7
        // grid of taps 0.75 sigma apart; the software path takes the same taps.
        float sigma = max(fx7.y, 0.1);
        vec3 sum = vec3(0.0);
        float total = 0.0;
        for (int j = -3; j <= 3; ++j)
            for (int i = -3; i <= 3; ++i) {
                vec2 o = vec2(float(i), float(j)) * 0.75;
                float w = exp(-0.5 * dot(o, o));
                sum += sampleSource(mode, suv + o * sigma * fx4.yz).rgb * w;
                total += w;
            }
        vec3 diff = color.rgb - sum / total;
        if (abs(luma(diff)) > fx7.z)
            color.rgb += diff * fx7.x;
    }
    color.rgb = clamp(color.rgb, 0.0, 1.0);
    if (fx6.x > 0.0) {
        // Noise: per pixel and per frame, grey or colored.
        vec2 p = gl_FragCoord.xy + vec2(fx6.z * 17.0, fx6.z * 31.0);
        float n1 = fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453) - 0.5;
        vec3 n = vec3(n1);
        if (fx6.y > 0.5) {
            n.g = fract(sin(dot(p, vec2(39.3468, 11.1353))) * 24634.6345) - 0.5;
            n.b = fract(sin(dot(p, vec2(73.156, 52.235))) * 31415.9265) - 0.5;
        }
        color.rgb = clamp(color.rgb + n * fx6.x, 0.0, 1.0);
    }
    if (fx2.x > 0.5) {
        // Ultra Key: distance in chroma from the key color sets alpha.
        float cb = dot(color.rgb, vec3(-0.1146, -0.3854, 0.5));
        float cr = dot(color.rgb, vec3(0.5, -0.4542, -0.0458));
        float kcb = dot(keyColor.rgb, vec3(-0.1146, -0.3854, 0.5));
        float kcr = dot(keyColor.rgb, vec3(0.5, -0.4542, -0.0458));
        float d = length(vec2(cb - kcb, cr - kcr)) * 2.0;
        float keep = smoothstep(fx2.y, fx2.y + max(fx2.z, 0.001), d);
        int dominant = int(keyColor.a + 0.5);
        vec3 c = color.rgb;
        if (dominant == 0) c.r -= max(0.0, c.r - max(c.g, c.b)) * fx2.w;
        else if (dominant == 1) c.g -= max(0.0, c.g - max(c.r, c.b)) * fx2.w;
        else c.b -= max(0.0, c.b - max(c.r, c.g)) * fx2.w;
        color = vec4(c, color.a * keep);
    }
    if (mask1.x > 2.5) {
        // Polygon and path masks come drawn, feathered, as a picture.
        float inside = texture(t4, lv).r;
        float shown = abs(mask1.y);
        color.a *= (mask1.y < 0.0 ? 1.0 - inside : inside) * shown;
    } else if (mask1.x > 0.5) {
        // Opacity mask: distance from the shape's edge, softened by feather.
        vec2 halfSize = max(mask2.zw * 0.5 + vec2(mask1.w), vec2(0.0001));
        vec2 offset = lv - (mask2.xy + mask2.zw * 0.5);
        if (fx7.w != 0.0) {
            // Mask Rotation, turned in pixels rather than uv.
            float aspect = fx4.y > 0.0 ? fx4.z / fx4.y : 1.0;
            vec2 px = vec2(offset.x * aspect, offset.y);
            float cs = cos(-fx7.w), sn = sin(-fx7.w);
            px = vec2(cs * px.x - sn * px.y, sn * px.x + cs * px.y);
            offset = vec2(px.x / aspect, px.y);
        }
        vec2 d = offset / halfSize;
        float edge = mask1.x < 1.5 ? length(d) : max(abs(d.x), abs(d.y));
        float soft = max(mask1.z / min(halfSize.x, halfSize.y), 0.0001);
        float inside = 1.0 - smoothstep(1.0 - soft, 1.0 + soft, edge);
        float shown = abs(mask1.y);
        color.a *= (mask1.y < 0.0 ? 1.0 - inside : inside) * shown;
    }
    if (fx10.z > 0.5) {
        // A drop shadow's silhouette: the layer's shape in one color.
        fragColor = vec4(fx11.rgb * color.a, color.a);
        return;
    }
    if (misc.w > 0.5) {
        vec3 ungraded = color.rgb;
        color.rgb = grade(color.rgb);
        if (tintWhite.a > 1.5)
            color.rgb = fx9.z > 0.5 ? applyLutTetra(color.rgb, tintWhite.a) : applyLut(color.rgb, tintWhite.a);
        if (fx3.z != 0.0) {
            // Roundness (fx13.z): the frame's oval at 0, a circle at 1, a
            // rounded rectangle toward -1 (compositor.cpp's twin).
            vec2 dv = lv - 0.5;
            float rnd = fx13.z;
            float aspect = fx4.z / max(fx4.y, 1e-6);
            float d;
            if (rnd > 0.0) {
                float sx = 1.0 + (aspect - 1.0) * rnd;
                d = length(vec2(dv.x * sx, dv.y)) / length(vec2(0.5 * sx, 0.5));
            } else if (rnd < 0.0) {
                float p = 2.0 - rnd * 10.0;
                d = pow(pow(abs(2.0 * dv.x), p) + pow(abs(2.0 * dv.y), p), 1.0 / p) / pow(2.0, 1.0 / p);
            } else {
                d = length(dv) * 1.4142;
            }
            float edge = smoothstep(fx3.w, fx3.w + max(fx4.x, 0.02), d);
            color.rgb = clamp(color.rgb * (1.0 + fx3.z * edge), 0.0, 1.0);
        }
        if (fx4.w != 0.0) {
            // A Lumetri mask: the grade only where it covers (green of the
            // mask picture), by its Mask Opacity (negative inverted).
            float covered = texture(t4, lv).g;
            if (fx4.w < 0.0)
                covered = 1.0 - covered;
            color.rgb = mix(ungraded, color.rgb, covered * abs(fx4.w));
        }
    }
    fragColor = vec4(color.rgb * color.a, color.a);
}
