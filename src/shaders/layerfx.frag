#version 440

// Layer effects that run after a layer's source pass, one pass each, in
// the clip's effect order: distortions, generators, keys, lights, lens
// blur and the Immersive Video effects. Keep in step with layerfx.cpp,
// which does the same math on the CPU line for line.
//
// Positions are in layer uv (0..1, y down) or, where distances must be
// round, in "frame units": uv with x times the aspect, so one unit is the
// layer's height.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform LayerFx {
    mat4 mvp;
    vec4 info;  // kind, aspect (width / height), texel width, texel height
    vec4 info2; // flip t0 vertically, silhouette on, flip t1 vertically, masked
    vec4 sil;   // silhouette color
    vec4 p[24]; // the effect's numbers, laid out per kind in layerfx.cpp
};

layout(binding = 1) uniform sampler2D t0; // the layer so far (premultiplied)
layout(binding = 2) uniform sampler2D t1; // a picture drawn on the CPU (Lightning) or another track (Bump Layer)
layout(binding = 3) uniform sampler2D t2; // the effect's mask coverage in red, when info2.w is set
                                          // (a Color Mode Adjustment: four shape masks, one to a channel)
layout(binding = 4) uniform sampler2D t3; // a Color Mode Adjustment's grade, a 3D table laid out flat
layout(binding = 5) uniform sampler2D t4; // the layer as it came into the pass before (Glow's second pass)

const float PI = 3.14159265358979;

vec4 src(vec2 q)
{
    if (info2.x > 0.5)
        q.y = 1.0 - q.y;
    return texture(t0, q);
}
vec4 src1(vec2 q)
{
    if (info2.z > 0.5)
        q.y = 1.0 - q.y;
    return texture(t1, q);
}
vec4 src3(vec2 q)
{
    if (info2.x > 0.5)
        q.y = 1.0 - q.y;
    return texture(t4, q);
}
vec3 straight(vec4 c) { return c.a > 0.0 ? c.rgb / c.a : vec3(0.0); }
float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// Glow's first pass reads what glows: the channels above the threshold
// (or the alpha above it), with how much glows in alpha.
vec4 glowSource(vec4 c)
{
    float threshold = p[1].x, range = max(1.0 - threshold, 1e-3);
    vec3 s = straight(c);
    if (p[0].w > 0.5) {
        float k = clamp((c.a - threshold) / range, 0.0, 1.0);
        return vec4(s * k, k);
    }
    vec3 b = max(s - vec3(threshold), vec3(0.0)) / range * c.a;
    return vec4(b, max(b.r, max(b.g, b.b)));
}

// The Adjustment's table, read as fx.frag reads the layer's (trilinear, or
// tetrahedral by Project Settings); ColorLut::apply() is the CPU twin.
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

// Hue, saturation and value, each 0..1.
vec3 hsvOf(vec3 c)
{
    float mx = max(c.r, max(c.g, c.b)), mn = min(c.r, min(c.g, c.b)), d = mx - mn;
    float h = 0.0;
    if (d > 1e-6) {
        if (mx == c.r)
            h = (c.g - c.b) / d;
        else if (mx == c.g)
            h = (c.b - c.r) / d + 2.0;
        else
            h = (c.r - c.g) / d + 4.0;
        h = h / 6.0;
        if (h < 0.0)
            h += 1.0;
    }
    return vec3(h, mx > 0.0 ? d / mx : 0.0, mx);
}

// An HSL (kind 1) or Luminance (kind 2) mask's key on a straight color:
// b is hue center, half width, saturation min and max; c luminance min and
// max and softness, all 0..1.
float rangeKey(vec3 col, int kind, vec4 b, vec4 c)
{
    float soft = max(c.z, 0.001);
    float y = clamp(luma(col), 0.0, 1.0);
    float k = smoothstep(c.x - soft, c.x, y) * (1.0 - smoothstep(c.y, c.y + soft, y));
    if (kind == 1) {
        vec3 hsv = hsvOf(clamp(col, 0.0, 1.0));
        float d = abs(hsv.x - b.x);
        d = min(d, 1.0 - d);
        k *= 1.0 - smoothstep(b.y, b.y + soft * 0.5, d);
        k *= smoothstep(b.z - soft, b.z, hsv.y) * (1.0 - smoothstep(b.w, b.w + soft, hsv.y));
    }
    return k;
}

// Hash without sine (Dave Hoskins), the same in float on GPU and CPU.
float hash13(vec3 p3)
{
    p3 = fract(p3 * 0.1031);
    p3 += dot(p3, p3.zyx + 31.32);
    return fract((p3.x + p3.y) * p3.z);
}
float noise3(vec3 x)
{
    vec3 i = floor(x);
    vec3 f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    float a = mix(hash13(i), hash13(i + vec3(1.0, 0.0, 0.0)), f.x);
    float b = mix(hash13(i + vec3(0.0, 1.0, 0.0)), hash13(i + vec3(1.0, 1.0, 0.0)), f.x);
    float c = mix(hash13(i + vec3(0.0, 0.0, 1.0)), hash13(i + vec3(1.0, 0.0, 1.0)), f.x);
    float d = mix(hash13(i + vec3(0.0, 1.0, 1.0)), hash13(i + vec3(1.0, 1.0, 1.0)), f.x);
    return mix(mix(a, b, f.y), mix(c, d, f.y), f.z);
}
// Octaves of value noise, 0..1; a fractional count fades the last one in.
float fbm(vec3 x, float octaves)
{
    float sum = 0.0, norm = 0.0, amp = 0.5;
    for (int i = 0; i < 10; ++i) {
        float w = clamp(octaves - float(i), 0.0, 1.0);
        if (w <= 0.0)
            break;
        sum += amp * w * noise3(x);
        norm += amp * w;
        x = x * 2.0 + vec3(17.13, 31.71, 7.37);
        amp *= 0.5;
    }
    return norm > 0.0 ? sum / norm : 0.5;
}

// The blend modes the generators offer: 0 none (the generated picture
// alone), 1 normal, 2 add, 3 multiply, 4 screen, 5 overlay, 6 soft light,
// 7 hard light, 8 color dodge, 9 color burn, 10 darken, 11 lighten,
// 12 difference, 13 exclusion.
float hardF(float b, float s) { return s <= 0.5 ? 2.0 * b * s : 1.0 - 2.0 * (1.0 - b) * (1.0 - s); }
float softF(float b, float s) { return s <= 0.5 ? b - (1.0 - 2.0 * s) * b * (1.0 - b) : b + (2.0 * s - 1.0) * (sqrt(b) - b); }
float dodgeF(float b, float s) { return b <= 0.0 ? 0.0 : (s >= 1.0 ? 1.0 : min(1.0, b / (1.0 - s))); }
float burnF(float b, float s) { return b >= 1.0 ? 1.0 : (s <= 0.0 ? 0.0 : 1.0 - min(1.0, (1.0 - b) / s)); }
vec3 blendFx(int m, vec3 b, vec3 s)
{
    b = clamp(b, 0.0, 1.0);
    s = clamp(s, 0.0, 1.0);
    if (m == 2) return min(b + s, vec3(1.0));
    if (m == 3) return b * s;
    if (m == 4) return b + s - b * s;
    if (m == 5) return vec3(hardF(s.r, b.r), hardF(s.g, b.g), hardF(s.b, b.b));
    if (m == 6) return vec3(softF(b.r, s.r), softF(b.g, s.g), softF(b.b, s.b));
    if (m == 7) return vec3(hardF(b.r, s.r), hardF(b.g, s.g), hardF(b.b, s.b));
    if (m == 8) return vec3(dodgeF(b.r, s.r), dodgeF(b.g, s.g), dodgeF(b.b, s.b));
    if (m == 9) return vec3(burnF(b.r, s.r), burnF(b.g, s.g), burnF(b.b, s.b));
    if (m == 10) return min(b, s);
    if (m == 11) return max(b, s);
    if (m == 12) return abs(b - s);
    if (m == 13) return b + s - 2.0 * b * s;
    return s;
}

// A plane mapped through a homography (Corner Pin, Basic 3D): rows in
// p[0..2]. Outside the source the layer is clear; the edge is smoothed
// over a texel.
vec4 homography(vec2 uv, out vec2 q)
{
    vec3 s = vec3(dot(p[0].xyz, vec3(uv, 1.0)), dot(p[1].xyz, vec3(uv, 1.0)), dot(p[2].xyz, vec3(uv, 1.0)));
    if (s.z <= 1e-6) {
        q = vec2(-1.0);
        return vec4(0.0);
    }
    q = s.xy / s.z;
    vec2 inside = min(q, vec2(1.0) - q) / max(info.zw, vec2(1e-6));
    float edge = clamp(min(inside.x, inside.y) + 0.5, 0.0, 1.0);
    return edge > 0.0 ? src(clamp(q, vec2(0.0), vec2(1.0))) * edge : vec4(0.0);
}

// Wave Warp's shapes, one cycle per unit of t, -1..1.
float waveShape(int type, float t)
{
    float f = fract(t);
    if (type == 1) return f < 0.5 ? 1.0 : -1.0;                       // square
    if (type == 2) return 1.0 - 4.0 * abs(fract(t + 0.25) - 0.5);      // triangle
    if (type == 3) return 2.0 * f - 1.0;                               // sawtooth
    if (type == 4 || type == 5 || type == 6) {
        float x = fract(f * 2.0) * 2.0 - 1.0;
        float arc = sqrt(max(0.0, 1.0 - x * x));
        if (type == 4) return f < 0.5 ? arc : -arc;                    // circle
        if (type == 5) return arc * 2.0 - 1.0;                         // semicircle
        return 1.0 - arc * 2.0;                                        // uncircle
    }
    if (type == 7) return hash13(vec3(floor(t * 4.0), 3.7, 1.3)) * 2.0 - 1.0; // noise
    if (type == 8) {                                                   // smooth noise
        float i = floor(t * 4.0), g = fract(t * 4.0);
        g = g * g * (3.0 - 2.0 * g);
        return mix(hash13(vec3(i, 3.7, 1.3)), hash13(vec3(i + 1.0, 3.7, 1.3)), g) * 2.0 - 1.0;
    }
    return sin(t * 2.0 * PI);                                          // sine
}

// How much of a displacement survives near pinned edges: Wave Warp's and
// Turbulent Displace's pinning.
float pinning(int pin, vec2 uv)
{
    const float reach = 0.15;
    float l = smoothstep(0.0, reach, uv.x), r = smoothstep(0.0, reach, 1.0 - uv.x);
    float t = smoothstep(0.0, reach, uv.y), b = smoothstep(0.0, reach, 1.0 - uv.y);
    if (pin == 1) return l * r * t * b;                    // all edges
    if (pin == 2) return smoothstep(0.0, 0.5, length(uv - 0.5)); // center
    if (pin == 3) return l;
    if (pin == 4) return t;
    if (pin == 5) return r;
    if (pin == 6) return b;
    if (pin == 7) return t * b;                            // horizontal edges
    if (pin == 8) return l * r;                            // vertical edges
    return 1.0;
}

// ---- Immersive Video: equirectangular frames, mono or one eye of a
// stereo pair. The eye holding uv: its origin and size in the frame.
void eyeOf(vec2 uv, int frameLayout, out vec2 org, out vec2 size)
{
    org = vec2(0.0);
    size = vec2(1.0);
    if (frameLayout == 1) {
        size = vec2(1.0, 0.5);
        org = vec2(0.0, uv.y < 0.5 ? 0.0 : 0.5);
    } else if (frameLayout == 2) {
        size = vec2(0.5, 1.0);
        org = vec2(uv.x < 0.5 ? 0.0 : 0.5, 0.0);
    }
}
// Reads the eye at a local position, wrapping around the sphere sideways
// and over the poles.
vec4 vrSample(vec2 local, vec2 org, vec2 size)
{
    if (local.y < 0.0) { local.y = -local.y; local.x += 0.5; }
    if (local.y > 1.0) { local.y = 2.0 - local.y; local.x += 0.5; }
    local.x = fract(local.x);
    vec2 half_ = 0.5 * info.zw / size;
    local = clamp(local, half_, vec2(1.0) - half_);
    return src(org + local * size);
}
vec3 dirOf(vec2 local)
{
    float lon = (local.x - 0.5) * 2.0 * PI, lat = (0.5 - local.y) * PI;
    return vec3(cos(lat) * sin(lon), sin(lat), cos(lat) * cos(lon));
}
vec2 localOf(vec3 d)
{
    float lon = atan(d.x, d.z), lat = asin(clamp(d.y, -1.0, 1.0));
    return vec2(lon / (2.0 * PI) + 0.5, 0.5 - lat / PI);
}
// A disk of taps around a local position on the sphere, wide in longitude
// toward the poles so the blur covers the same solid angle everywhere.
vec4 vrDisk(vec2 local, vec2 org, vec2 size, float radius, out float weightSum)
{
    float stretch = 1.0 / max(cos((0.5 - local.y) * PI), 0.05);
    vec4 sum = vrSample(local, org, size);
    float total = 1.0;
    for (int i = 0; i < 48; ++i) {
        float r = sqrt((float(i) + 0.5) / 48.0) * radius;
        float a = float(i) * 2.39996323;
        vec2 o = vec2(cos(a) * stretch * 0.5, sin(a)) * r; // a degree of longitude is half the frame's of latitude
        float w = exp(-2.0 * (r * r) / max(radius * radius, 1e-8));
        sum += vrSample(local + o, org, size) * w;
        total += w;
    }
    weightSum = total;
    return sum / total;
}

void main()
{
    int kind = int(info.x + 0.5);
    float aspect = info.y;
    vec2 uv = vUv;
    vec2 P = vec2(uv.x * aspect, uv.y);
    vec4 here = src(uv);
    vec4 outc = here;

    if (kind == 1 || kind == 2) {
        // Corner Pin and Basic 3D.
        vec2 q;
        outc = homography(uv, q);
        if (kind == 2 && outc.a > 0.0) {
            if (p[3].x > 0.5) {
                // Specular Highlight: a soft white spot where the light
                // glances off the turned plane.
                float d = length((q - p[3].zw) * vec2(aspect, 1.0));
                outc.rgb += vec3(p[3].y * exp(-d * d / 0.08)) * outc.a;
            }
            if (p[4].x > 0.5) {
                // Draw Preview Wireframe: the plane's outline.
                vec2 inside = min(q, vec2(1.0) - q) / max(info.zw, vec2(1e-6));
                if (min(inside.x, inside.y) < 2.0)
                    outc = vec4(1.0);
            }
        }
    } else if (kind == 3) {
        // Magnify: center, factor, shape; radius, feather, opacity, scaling; blend mode.
        vec2 c = p[0].xy;
        vec2 d = vec2((uv.x - c.x) * aspect, uv.y - c.y);
        float dist = p[0].w > 0.5 ? max(abs(d.x), abs(d.y)) : length(d);
        float radius = p[1].x, feather = max(p[1].y, 1e-5);
        float inside = 1.0 - smoothstep(radius - feather, radius, dist);
        if (inside > 0.0) {
            vec2 q = c + (uv - c) / max(p[0].z, 0.01);
            vec4 m = src(q);
            int scaling = int(p[1].w + 0.5);
            if (scaling == 1) {
                // Soft: a little blur, as a big magnification would look.
                vec2 t = info.zw / max(p[0].z, 0.01);
                m = (m * 2.0 + src(q + vec2(t.x, 0.0)) + src(q - vec2(t.x, 0.0)) + src(q + vec2(0.0, t.y)) + src(q - vec2(0.0, t.y))) / 6.0;
            } else if (scaling == 2) {
                // Scatter: each pixel picks a neighbor at random.
                vec2 j = vec2(hash13(vec3(floor(uv / info.zw), 1.0)), hash13(vec3(floor(uv / info.zw), 2.0))) - 0.5;
                m = src(q + j * info.zw * p[0].z);
            }
            int mode = int(p[2].x + 0.5);
            vec3 mixed = mode == 0 ? straight(m) : blendFx(mode, straight(here), straight(m));
            float a = mode == 0 ? m.a : here.a;
            vec4 magnified = vec4(mixed * a, a);
            outc = mix(here, magnified, inside * p[1].z);
        }
    } else if (kind == 4) {
        // Offset: the picture slides and wraps around.
        vec4 shifted = src(fract(uv - p[0].xy));
        outc = mix(shifted, here, p[0].z);
    } else if (kind == 5) {
        // Spherize: inside the radius the picture bulges as if on a ball.
        vec2 d = vec2((uv.x - p[0].x) * aspect, uv.y - p[0].y);
        float r = length(d), R = p[0].z;
        if (R > 0.0 && r < R && r > 0.0) {
            float rs = R * asin(r / R) * 2.0 / PI;
            d *= rs / r;
            outc = src(p[0].xy + vec2(d.x / aspect, d.y));
        }
    } else if (kind == 6) {
        // Twirl: turns most at the center, not at all at the radius.
        vec2 d = vec2((uv.x - p[0].x) * aspect, uv.y - p[0].y);
        float r = length(d), R = p[0].z;
        if (R > 0.0 && r < R) {
            float k = 1.0 - r / R;
            float a = -p[0].w * k * k;
            d = vec2(d.x * cos(a) - d.y * sin(a), d.x * sin(a) + d.y * cos(a));
            outc = src(p[0].xy + vec2(d.x / aspect, d.y));
        }
    } else if (kind == 7) {
        // Wave Warp: type, height, width, direction; phase, pinning,
        // samples per pixel (Antialiasing).
        vec2 dir = vec2(sin(p[0].w), -cos(p[0].w));
        vec2 across = vec2(-dir.y, dir.x);
        int samples = int(p[1].z + 0.5);
        // No integer max(): GLSL 1.20 hasn't one, and the OpenGL backend
        // would fail to compile the whole shader.
        int count = samples < 1 ? 1 : samples;
        outc = vec4(0.0);
        for (int i = 0; i < 4; ++i) {
            if (i >= count)
                break;
            vec2 o = samples <= 1 ? vec2(0.0) : vec2(i == 0 || i == 3 ? -0.25 : 0.25, i < 2 ? -0.25 : 0.25);
            if (samples == 2)
                o = i == 0 ? vec2(-0.25) : vec2(0.25);
            vec2 at = uv + o * info.zw;
            vec2 Q = vec2(at.x * aspect, at.y);
            float offset = p[0].y * waveShape(int(p[0].x + 0.5), dot(Q, dir) / max(p[0].z, 1e-4) - p[1].x / (2.0 * PI));
            offset *= pinning(int(p[1].y + 0.5), at);
            vec2 q = Q - across * offset;
            outc += src(vec2(q.x / aspect, q.y));
        }
        outc /= float(count);
    } else if (kind == 8) {
        // Turbulent Displace: type, amount, size, complexity; offset,
        // evolution (turns), seed; pinning, cycle on, cycle length.
        int type = int(p[0].x + 0.5);
        float size = max(p[0].z, 1e-4);
        float octaves = p[0].w;
        if (type == 3 || type == 4 || type == 5)
            octaves = max(1.0, octaves - 1.0); // the Smoother kinds
        vec2 base = (P - p[1].xy) / size;
        float z = p[1].z;
        float cycle = p[2].z;
        vec3 seed = vec3(p[1].w * 13.7, p[1].w * 7.3, 0.0);
        // Cycling evolution loops back to its start after `cycle` turns.
        float t = p[2].y > 0.5 ? fract(z / max(cycle, 1e-4)) : 0.0;
        float zz = p[2].y > 0.5 ? t * cycle : z;
        float zz2 = zz - cycle;
        float e = 0.02;
        vec2 disp;
        if (type == 0 || type == 3 || type == 8 || type == 6 || type == 7) {
            float nx = fbm(vec3(base, zz) + seed, octaves) * 2.0 - 1.0;
            float ny = fbm(vec3(base + vec2(5.2, 1.3), zz) + seed, octaves) * 2.0 - 1.0;
            if (p[2].y > 0.5) {
                nx = mix(nx, fbm(vec3(base, zz2) + seed, octaves) * 2.0 - 1.0, t);
                ny = mix(ny, fbm(vec3(base + vec2(5.2, 1.3), zz2) + seed, octaves) * 2.0 - 1.0, t);
            }
            disp = type == 6 ? vec2(0.0, ny) : type == 7 ? vec2(nx, 0.0) : type == 8 ? vec2(nx, nx) : vec2(nx, ny);
        } else {
            // Bulge pushes away from the noise's peaks; Twist turns
            // around them.
            float n0 = fbm(vec3(base, zz) + seed, octaves);
            float gx = fbm(vec3(base + vec2(e, 0.0), zz) + seed, octaves) - n0;
            float gy = fbm(vec3(base + vec2(0.0, e), zz) + seed, octaves) - n0;
            vec2 g = vec2(gx, gy) / e * 0.25;
            disp = (type == 2 || type == 5) ? vec2(-g.y, g.x) : g;
        }
        disp *= p[0].y * pinning(int(p[2].x + 0.5), uv);
        vec2 q = P + disp;
        outc = src(vec2(q.x / aspect, q.y));
        if (p[2].w > 0.5) {
            // Antialiasing High: four reads a quarter pixel around.
            vec2 c = vec2(q.x / aspect, q.y);
            outc = (src(c + vec2(-0.25, -0.25) * info.zw) + src(c + vec2(0.25, -0.25) * info.zw)
                  + src(c + vec2(-0.25, 0.25) * info.zw) + src(c + vec2(0.25, 0.25) * info.zw)) * 0.25;
        }
    } else if (kind == 9) {
        // Ramp: start and end (frame units), colors, linear or radial,
        // scatter, blend with original.
        vec2 S = p[0].xy, E = p[0].zw;
        vec2 se = E - S;
        float t = p[1].w > 0.5 ? length(P - S) / max(length(se), 1e-5)
                               : dot(P - S, se) / max(dot(se, se), 1e-8);
        t = clamp(t, 0.0, 1.0);
        vec3 ramp = mix(p[1].rgb, p[2].rgb, t);
        if (p[2].w > 0.0)
            ramp += (hash13(vec3(floor(uv / info.zw), 5.0)) - 0.5) * p[2].w;
        ramp = clamp(ramp, 0.0, 1.0);
        vec4 generated = vec4(ramp, 1.0);
        outc = mix(generated, here, p[3].x);
    } else if (kind == 10) {
        // 4-Color Gradient: four points and colors, blend, jitter,
        // opacity, blend mode.
        vec3 sum = vec3(0.0);
        float total = 0.0;
        float k = p[8].x;
        for (int i = 0; i < 4; ++i) {
            float d = max(length(P - p[i].xy), 1e-4);
            float w = pow(d, -k);
            sum += p[4 + i].rgb * w;
            total += w;
        }
        vec3 g = sum / total;
        if (p[8].y > 0.0)
            g += (hash13(vec3(floor(uv / info.zw), 9.0)) - 0.5) * p[8].y;
        g = clamp(g, 0.0, 1.0);
        int mode = int(p[8].w + 0.5);
        vec3 c = mode == 0 ? g : blendFx(mode, straight(here), g);
        float a = mode == 0 ? 1.0 : here.a;
        outc = mix(here, vec4(c * a, a), p[8].z);
    } else if (kind == 11) {
        // Lens Flare: center (frame units), brightness, lens; blend with
        // original. A hot core with streaks, a halo and ghosts strung
        // along the line through the frame's center.
        vec2 c = p[0].xy;
        float bright = p[0].z;
        int lens = int(p[0].w + 0.5);
        vec2 d = P - c;
        float r = length(d);
        float core = exp(-r * r / (0.0012 * (lens == 1 ? 0.6 : 1.0)));
        float glow = exp(-r / (lens == 2 ? 0.09 : 0.06)) * 0.6;
        float ang = atan(d.y, d.x);
        float streaks = pow(abs(cos(ang * (lens == 1 ? 3.0 : 6.0))), 40.0) * exp(-r / 0.12) * 0.5;
        float ring = exp(-pow((r - (lens == 2 ? 0.2 : 0.16)) / 0.012, 2.0)) * 0.12;
        vec3 flare = vec3(1.0, 0.95, 0.85) * (core + glow + streaks) + vec3(0.6, 0.8, 1.0) * ring;
        vec2 center = vec2(aspect * 0.5, 0.5);
        vec2 axis = center - c;
        for (int i = 0; i < 6; ++i) {
            float at = lens == 1 ? 0.4 + float(i) * 0.32 : lens == 2 ? 0.55 + float(i) * 0.27 : 0.3 + float(i) * 0.35;
            float size = (lens == 2 ? 0.035 : 0.025) + 0.02 * fract(float(i) * 0.618);
            vec2 g = c + axis * at * 2.0;
            float gd = length(P - g);
            float ghost = smoothstep(size, size * 0.7, gd) * 0.12;
            vec3 tint = i == 0 ? vec3(0.4, 0.6, 1.0) : i == 1 ? vec3(0.5, 1.0, 0.6) : i == 2 ? vec3(1.0, 0.6, 0.3)
                      : i == 3 ? vec3(0.7, 0.5, 1.0) : i == 4 ? vec3(1.0, 0.9, 0.5) : vec3(0.4, 0.9, 1.0);
            flare += tint * ghost;
        }
        flare *= bright * (1.0 - p[1].x);
        vec3 base = straight(here);
        outc = vec4(clamp(base + flare, 0.0, 1.0) * here.a, here.a);
    } else if (kind == 12) {
        // Lightning: the bolt drawn on the CPU, laid over the layer.
        vec4 bolt = src1(uv);
        int mode = int(p[0].x + 0.5);
        if (mode == 1)
            outc = vec4(min(here.rgb + bolt.rgb, vec3(here.a)), here.a);
        else if (mode == 2)
            outc = vec4(here.rgb + bolt.rgb - here.rgb * bolt.rgb, here.a + bolt.a - here.a * bolt.a);
        else
            outc = bolt + here * (1.0 - bolt.a);
    } else if (kind == 13) {
        // Alpha Adjust: opacity, ignore alpha, invert alpha, mask only.
        vec3 c = straight(here);
        float a = p[0].y > 0.5 ? 1.0 : here.a;
        if (p[0].z > 0.5)
            a = 1.0 - a;
        a *= p[0].x;
        if (p[0].w > 0.5)
            c = vec3(1.0);
        outc = vec4(c * a, a);
    } else if (kind == 14) {
        // Color Key: key color, tolerance; edge thin and feather in texels.
        // A pixel within the tolerance of the key goes clear; Edge Thin
        // grows (positive) or shrinks the clear area, Edge Feather softens it.
        float thin = p[1].x, feather = p[1].y;
        float sum = 0.0, total = 0.0;
        for (int j = -2; j <= 2; ++j)
            for (int i = -2; i <= 2; ++i) {
                vec2 o = vec2(float(i), float(j)) * 0.5 * feather * info.zw;
                if (feather <= 0.0 && (i != 0 || j != 0))
                    continue;
                vec2 at = uv + o;
                float k = step(p[0].w, distance(straight(src(at)), p[0].rgb));
                if (thin != 0.0) {
                    vec2 t = abs(thin) * info.zw;
                    float k1 = step(p[0].w, distance(straight(src(at + vec2(t.x, 0.0))), p[0].rgb));
                    float k2 = step(p[0].w, distance(straight(src(at - vec2(t.x, 0.0))), p[0].rgb));
                    float k3 = step(p[0].w, distance(straight(src(at + vec2(0.0, t.y))), p[0].rgb));
                    float k4 = step(p[0].w, distance(straight(src(at - vec2(0.0, t.y))), p[0].rgb));
                    k = thin > 0.0 ? min(k, min(min(k1, k2), min(k3, k4))) : max(k, max(max(k1, k2), max(k3, k4)));
                }
                sum += k;
                total += 1.0;
            }
        outc = here * (sum / total);
    } else if (kind == 15) {
        // Luma Key: threshold, cutoff. Dark areas up to the threshold go
        // clear; cutoff softens the step above it.
        float l = luma(straight(here));
        float k = smoothstep(p[0].x, p[0].x + max(p[0].y, 1e-4), l);
        if (p[0].x <= 0.0)
            k = 1.0;
        outc = here * k;
    } else if (kind == 16) {
        // Lighting Effects: ambience intensity, gloss, material, exposure;
        // ambience color; then up to five lights of three vec4 each:
        // (type, center x, center y, intensity), (major, minor, angle,
        // focus), (color).
        vec3 c = straight(here);
        vec3 light = p[1].rgb * p[0].x;
        vec3 spec = vec3(0.0);
        // Bump: the input's channel as a height field; its slope tilts the
        // surface toward or away from each light.
        vec3 normal = vec3(0.0, 0.0, 1.0);
        if (p[17].x > 0.5) {
            vec2 tx = vec2(info.z, 0.0), ty = vec2(0.0, info.w);
            vec4 s1 = src1(uv + tx), s2 = src1(uv - tx), s3 = src1(uv + ty), s4 = src1(uv - ty);
            int channel = int(p[17].y + 0.5);
            vec4 h = channel == 0 ? vec4(straight(s1).r * s1.a, straight(s2).r * s2.a, straight(s3).r * s3.a, straight(s4).r * s4.a)
                   : channel == 1 ? vec4(straight(s1).g * s1.a, straight(s2).g * s2.a, straight(s3).g * s3.a, straight(s4).g * s4.a)
                   : channel == 2 ? vec4(straight(s1).b * s1.a, straight(s2).b * s2.a, straight(s3).b * s3.a, straight(s4).b * s4.a)
                   : channel == 3 ? vec4(s1.a, s2.a, s3.a, s4.a)
                   : vec4(luma(straight(s1)) * s1.a, luma(straight(s2)) * s2.a, luma(straight(s3)) * s3.a, luma(straight(s4)) * s4.a);
            if (p[17].w < 0.5)
                h = vec4(1.0) - h;
            float k = p[17].z * 4.0;
            normal = normalize(vec3(-(h.x - h.y) * k, -(h.z - h.w) * k, 1.0));
        }
        for (int i = 0; i < 5; ++i) {
            vec4 a = p[2 + 3 * i], b = p[3 + 3 * i];
            vec3 color = p[4 + 3 * i].rgb;
            int type = int(a.x + 0.5);
            if (type == 0)
                continue;
            float f = 1.0;
            vec3 L = type == 1 ? vec3(-cos(b.z), -sin(b.z), 1.0) : vec3(a.yz - P, 0.5);
            L /= max(length(L), 1e-6);
            float shade = max(dot(normal, L), 0.0) / max(L.z, 1e-3);
            if (type == 2) {
                float r = length(P - a.yz);
                f = 1.0 - smoothstep(0.0, max(b.x, 1e-4), r);
            } else if (type == 3) {
                vec2 d = P - a.yz;
                vec2 e = vec2(d.x * cos(b.z) + d.y * sin(b.z), -d.x * sin(b.z) + d.y * cos(b.z));
                float r = length(e / max(b.xy, vec2(1e-4)));
                f = 1.0 - smoothstep(clamp(b.w, 0.0, 0.98), 1.0, r);
            }
            light += color * a.w * f * shade;
            spec += color * a.w * pow(f, 8.0) * shade;
        }
        float gloss = p[0].y, material = p[0].z;
        vec3 shine = spec * max(gloss, 0.0) * mix(vec3(1.0), c, clamp(material, 0.0, 1.0));
        vec3 lit = (c * light + shine) * exp2(p[0].w);
        outc = vec4(clamp(lit, 0.0, 1.0) * here.a, here.a);
    } else if (kind == 17) {
        // Camera Blur: a lens's round bokeh, its taps spread evenly over a
        // disk (golden angle), highlights weighted up as a lens shows them.
        vec2 radius = p[0].xy;
        if (radius.x > 0.0) {
            vec4 sum = vec4(0.0);
            float total = 0.0;
            for (int i = 0; i < 96; ++i) {
                float r = sqrt((float(i) + 0.5) / 96.0);
                float a = float(i) * 2.39996323;
                vec4 s = src(uv + vec2(cos(a), sin(a)) * r * radius);
                float w = 1.0 + 6.0 * pow(luma(straight(s)), 4.0);
                sum += s * w;
                total += w;
            }
            outc = sum / total;
        }
    } else if (kind == 18) {
        // Reduce Interlace Flicker: a vertical blur across neighboring
        // lines; softness is the spread in uv.
        float spread = p[0].x;
        if (spread > 0.0) {
            vec4 sum = vec4(0.0);
            float total = 0.0;
            for (int i = -4; i <= 4; ++i) {
                float o = float(i) * 0.5;
                float w = exp(-0.5 * o * o);
                sum += src(uv + vec2(0.0, o * spread)) * w;
                total += w;
            }
            outc = sum / total;
        }
    } else if (kind >= 19 && kind <= 28) {
        int frameLayout = int(p[0].x + 0.5);
        vec2 org, size;
        eyeOf(uv, frameLayout, org, size);
        vec2 local = (uv - org) / size;
        if (kind == 19) {
            // VR Blur.
            float w;
            if (p[0].y > 0.0)
                outc = vrDisk(local, org, size, p[0].y, w);
        } else if (kind == 20) {
            // VR Chromatic Aberrations: each channel scaled about the center
            // by its own amount, growing with distance (or shrinking, reversed).
            vec2 c = p[1].xy;
            vec2 d = local - c;
            d.x -= floor(d.x + 0.5); // the short way around
            float falloff = clamp(length(d) / max(p[1].z, 1e-4), 0.0, 1.0);
            if (p[1].w > 0.5)
                falloff = 1.0 - falloff;
            vec3 amount = p[0].yzw * falloff;
            float r = straight(vrSample(c + d * (1.0 - amount.r), org, size)).r;
            float g = straight(vrSample(c + d * (1.0 - amount.g), org, size)).g;
            float b = straight(vrSample(c + d * (1.0 - amount.b), org, size)).b;
            outc = vec4(vec3(r, g, b) * here.a, here.a);
        } else if (kind == 21) {
            // VR Color Gradients: up to five colored points on the sphere,
            // mixed by great-circle distance.
            vec3 dir = dirOf(local);
            vec3 sum = vec3(0.0);
            float total = 0.0;
            for (int i = 0; i < 5; ++i) {
                if (p[2 + i].z < 0.5)
                    continue;
                float ang = acos(clamp(dot(dir, dirOf(p[2 + i].xy)), -1.0, 1.0));
                float w = pow(max(ang, 1e-3), -p[0].y);
                sum += p[7 + i].rgb * w;
                total += w;
            }
            if (total > 0.0) {
                vec3 g = sum / total;
                if (p[1].x > 0.0) {
                    vec2 cell = floor(uv / (info.zw * max(p[1].y, 1.0)));
                    g += (hash13(vec3(cell, 11.0)) - 0.5) * p[1].x;
                }
                g = clamp(g, 0.0, 1.0);
                int mode = int(p[0].w + 0.5);
                vec3 c = mode == 0 ? g : blendFx(mode, straight(here), g);
                float a = mode == 0 ? 1.0 : here.a;
                outc = mix(here, vec4(c * a, a), p[0].z);
            }
        } else if (kind == 22) {
            // VR De-Noise: an edge-preserving average of the neighborhood.
            float radius = p[0].y;
            float strength = p[0].z;
            if (radius > 0.0) {
                vec3 center = straight(here);
                vec4 sum = here;
                float total = 1.0;
                for (int j = -3; j <= 3; ++j)
                    for (int i = -3; i <= 3; ++i) {
                        if (i == 0 && j == 0)
                            continue;
                        vec2 o = vec2(float(i) * 0.5, float(j)) * radius / 3.0;
                        vec4 s = vrSample(local + o, org, size);
                        float dc = distance(straight(s), center);
                        float w = exp(-dc * dc / max(strength * strength, 1e-6)) * exp(-0.25 * float(i * i + j * j));
                        sum += s * w;
                        total += w;
                    }
                outc = sum / total;
            }
        } else if (kind == 23) {
            // VR Digital Glitch: amplitude, time, seed; horizontal shift,
            // color split, scan lines; noise, block rows.
            float amp = p[0].y, time = p[0].z, seed = p[0].w;
            float rows = max(p[2].y, 1.0);
            float row = floor(local.y * rows);
            float tick = floor(time);
            float pick = hash13(vec3(row, tick, seed));
            float shift = pick > 0.6 ? (hash13(vec3(row, tick, seed + 1.0)) - 0.5) * p[1].x * amp : 0.0;
            vec2 q = local + vec2(shift, 0.0);
            float split = p[1].y * amp * (pick > 0.6 ? 1.0 : 0.3);
            float r = straight(vrSample(q + vec2(split, 0.0), org, size)).r;
            vec4 gs = vrSample(q, org, size);
            float b = straight(vrSample(q - vec2(split, 0.0), org, size)).b;
            vec3 c = vec3(r, straight(gs).g, b);
            if (p[1].z > 0.0) {
                float line = fract(local.y / max(info.w / size.y, 1e-6) * 0.5);
                c *= 1.0 - p[1].z * amp * step(0.5, line);
            }
            if (p[2].x > 0.0)
                c += (hash13(vec3(floor(uv / info.zw), tick + 3.0)) - 0.5) * p[2].x * amp;
            outc = vec4(clamp(c, 0.0, 1.0) * gs.a, gs.a);
        } else if (kind == 24) {
            // VR Fractal Noise: noise on the sphere itself, so it has no
            // seam and no pinch at the poles. Type, contrast, brightness;
            // scale, complexity, evolution, invert; opacity, blend, seed.
            vec3 d = dirOf(local) * (4.0 / max(p[1].x, 0.01));
            vec3 at = d + vec3(p[2].z * 11.3, p[1].z, p[2].z * 5.1);
            float n = fbm(at, p[1].y);
            int type = int(p[0].y + 0.5);
            if (type == 1) n = abs(n * 2.0 - 1.0);                      // turbulent smooth
            else if (type == 2) n = pow(abs(n * 2.0 - 1.0), 0.5);       // turbulent basic
            else if (type == 3) n = 1.0 - abs(n * 2.0 - 1.0);           // turbulent sharp (ridges)
            n = (n - 0.5) * p[0].z + 0.5 + p[0].w;
            if (p[1].w > 0.5)
                n = 1.0 - n;
            n = clamp(n, 0.0, 1.0);
            int mode = int(p[2].y + 0.5);
            vec3 c = mode == 0 ? vec3(n) : blendFx(mode, straight(here), vec3(n));
            float a = mode == 0 ? 1.0 : here.a;
            outc = mix(here, vec4(c * a, a), p[2].x);
        } else if (kind == 25) {
            // VR Glow: what clears the threshold spreads and adds back.
            float radius = p[0].z;
            vec3 glow = vec3(0.0);
            float total = 0.0;
            float stretch = 1.0 / max(cos((0.5 - local.y) * PI), 0.05);
            for (int i = 0; i < 48; ++i) {
                float r = sqrt((float(i) + 0.5) / 48.0) * radius;
                float a = float(i) * 2.39996323;
                vec2 o = vec2(cos(a) * stretch * 0.5, sin(a)) * r;
                vec3 s = straight(vrSample(local + o, org, size));
                float w = exp(-2.0 * (r * r) / max(radius * radius, 1e-8));
                glow += max(s - vec3(p[0].y), vec3(0.0)) / max(1.0 - p[0].y, 1e-3) * w;
                total += w;
            }
            glow /= max(total, 1e-6);
            float gl = luma(glow);
            glow = mix(vec3(gl), glow, p[1].x);
            if (p[1].y > 0.5)
                glow = gl * vec3(p[1].z, p[1].w, p[2].x);
            vec3 c = clamp(straight(here) + glow * p[0].w, 0.0, 1.0);
            outc = vec4(c * here.a, here.a);
        } else if (kind == 26) {
            // VR Plane to Sphere: the flat layer seen from the sphere's
            // center, placed by rotation rows p[1..3]; tan of half the
            // field of view across and down, feather.
            vec3 dir = dirOf(local);
            vec3 v = vec3(dot(p[1].xyz, dir), dot(p[2].xyz, dir), dot(p[3].xyz, dir));
            outc = vec4(0.0);
            if (v.z > 1e-4) {
                vec2 q = vec2(v.x / v.z / p[4].x, -v.y / v.z / p[4].y) * 0.5 + 0.5;
                if (q.x >= 0.0 && q.y >= 0.0 && q.x <= 1.0 && q.y <= 1.0) {
                    vec2 edge = min(q, vec2(1.0) - q);
                    float f = p[4].z > 0.0 ? smoothstep(0.0, p[4].z, min(edge.x, edge.y)) : 1.0;
                    outc = src(q) * f;
                }
            }
        } else if (kind == 27) {
            // VR Rotate Sphere and VR Projection: each output direction
            // turned by the rows p[1..3], read from a source covering the
            // captured field of view (p[4].xy, as fractions of the sphere).
            vec3 dir = dirOf(local);
            vec3 v = vec3(dot(p[1].xyz, dir), dot(p[2].xyz, dir), dot(p[3].xyz, dir));
            vec2 q = localOf(v);
            vec2 fov = p[4].xy;
            q = (q - 0.5) / max(fov, vec2(1e-3)) + 0.5;
            outc = (q.y < 0.0 || q.y > 1.0 || (fov.x < 0.999 && (q.x < 0.0 || q.x > 1.0))) ? vec4(0.0)
                 : vrSample(q, org, size);
        } else if (kind == 28) {
            // VR Sharpen: away from a seam-aware blur.
            float w;
            vec4 blurred = vrDisk(local, org, size, p[0].z, w);
            vec3 c = straight(here) + (straight(here) - straight(blurred)) * p[0].y;
            outc = vec4(clamp(c, 0.0, 1.0) * here.a, here.a);
        }
    } else if (kind == 36) {
        // A Color Mode Adjustment: Sharpness and Texture (unsharp masks one
        // and three pixels wide), the grade's table, then its masks in
        // order, each mixed in by its blend mode (0 add, 1 subtract, 2
        // intersect, 3 difference).
        vec4 c = here;
        float sharp = p[0].x, texture1 = p[0].y;
        if (sharp != 0.0 || texture1 != 0.0) {
            vec2 tx = vec2(info.z, 0.0), ty = vec2(0.0, info.w);
            vec4 n1 = (src(uv + tx) + src(uv - tx) + src(uv + ty) + src(uv - ty)) * 0.25;
            vec4 n3 = (src(uv + tx * 3.0) + src(uv - tx * 3.0) + src(uv + ty * 3.0) + src(uv - ty * 3.0)) * 0.25;
            c = here + (here - n1) * sharp + (here - n3) * texture1;
            c = vec4(clamp(c.rgb, vec3(0.0), vec3(here.a)), here.a);
        }
        vec3 col = straight(c);
        if (p[1].x > 1.5)
            col = p[0].w > 0.5 ? applyLutTetra(col, p[1].x) : applyLut(col, p[1].x);
        vec4 graded = vec4(clamp(col, 0.0, 1.0) * here.a, here.a);
        int count = int(p[0].z + 0.5);
        float m = 1.0;
        if (count > 0) {
            vec3 inputColor = straight(here);
            vec4 shapes = texture(t2, vUv);
            for (int k = 0; k < 7; ++k) {
                if (k >= count)
                    break;
                vec4 a = p[2 + 3 * k], b = p[3 + 3 * k], r = p[4 + 3 * k];
                int maskKind = int(a.x + 0.5), mode = int(a.y + 0.5);
                float cover;
                if (maskKind == 0) {
                    int ch = int(r.w + 0.5);
                    cover = ch == 0 ? shapes.r : ch == 1 ? shapes.g : ch == 2 ? shapes.b : shapes.a;
                } else {
                    cover = rangeKey(inputColor, maskKind, b, r);
                    if (a.z > 0.5)
                        cover = 1.0 - cover;
                    cover *= a.w;
                }
                if (k == 0)
                    m = mode == 1 ? 1.0 - cover : cover;
                else if (mode == 0)
                    m = max(m, cover);
                else if (mode == 1)
                    m = m * (1.0 - cover);
                else if (mode == 2)
                    m = min(m, cover);
                else
                    m = abs(m - cover);
            }
        }
        outc = mix(here, graded, m);
    } else if (kind == 30) {
        // The monitors' VR view: a flat camera at the sphere's center,
        // turned by the rows p[1..3], tan of half its field of view across
        // and down in p[4].xy, reading the equirectangular picture (one eye
        // of a stereo layout: p[0].x 1 over/under, 2 side by side).
        vec3 d = normalize(vec3((uv.x * 2.0 - 1.0) * p[4].x, (1.0 - uv.y * 2.0) * p[4].y, 1.0));
        vec3 v = vec3(dot(p[1].xyz, d), dot(p[2].xyz, d), dot(p[3].xyz, d));
        vec2 q = localOf(v);
        q.x = fract(q.x);
        int eyes = int(p[0].x + 0.5);
        if (eyes == 1) q.y *= 0.5;
        else if (eyes == 2) q.x *= 0.5;
        outc = src(q);
    } else if (kind == 33 || kind == 34) {
        // Glow: a Gaussian over 2n + 1 taps, across in the first pass (from
        // the bright parts) and down in the second, which lays it over the
        // picture from before the first: on top (add, screen or lighten),
        // behind, or alone.
        int n = int(p[0].z + 0.5);
        vec2 stepUv = kind == 33 ? vec2(p[0].x, 0.0) : vec2(0.0, p[0].y);
        vec4 sum = vec4(0.0);
        float total = 0.0;
        for (int j = 0; j <= 160; ++j) {
            if (j > 2 * n)
                break;
            float o = float(j - n), x = 3.0 * o / max(float(n), 1.0);
            float w = exp(-0.5 * x * x);
            vec4 s = src(uv + stepUv * o);
            sum += (kind == 33 ? glowSource(s) : s) * w;
            total += w;
        }
        sum /= total;
        if (kind == 33) {
            outc = sum;
        } else {
            vec4 base = src3(uv);
            float k = clamp(sum.a, 0.0, 1.0);
            vec3 glow = sum.rgb;
            if (p[1].z > 0.5)
                glow = mix(p[4].rgb, p[3].rgb, smoothstep(0.0, 1.0, k)) * k;
            glow *= p[1].y;
            vec3 g = clamp(glow, 0.0, 1.0);
            float ga = max(g.r, max(g.g, g.b));
            int composite = int(p[1].w + 0.5), mode = int(p[2].x + 0.5);
            if (composite == 0) {
                vec3 b = base.rgb;
                vec3 c = mode == 0 ? b + glow : mode == 1 ? b + g - b * g : max(b, g);
                float a = base.a + ga * (1.0 - base.a);
                outc = vec4(min(c, vec3(a)), a);
            } else if (composite == 1) {
                outc = base + vec4(g, ga) * (1.0 - base.a);
            } else {
                outc = vec4(g, ga);
            }
        }
    } else if (kind == 35) {
        // Particles: the picture drawn on the CPU over the layer, over
        // black, or alone.
        vec4 parts = src1(uv);
        int composite = int(p[0].x + 0.5);
        if (composite == 1)
            outc = vec4(parts.rgb, 1.0);
        else if (composite == 2)
            outc = parts;
        else
            outc = parts + here * (1.0 - parts.a);
    } else if (kind == 29) {
        // Rolling Shutter Repair: each line was read a little later than
        // the one before; move it back by the camera's motion over that
        // time. Motion per frame in uv, rate, scan direction.
        int scan = int(p[0].w + 0.5);
        float along = scan == 0 ? uv.y : scan == 1 ? 1.0 - uv.y : scan == 2 ? uv.x : 1.0 - uv.x;
        vec2 v = p[0].xy;
        if (p[1].x > 0.5) {
            // Pixel Motion: the 6 x 4 block field, two blocks to a vec4,
            // blended with a tent over the block centers.
            float radius = p[1].y;
            vec2 g = vec2(clamp(uv.x * 6.0 - 0.5, 0.0, 5.0), clamp(uv.y * 4.0 - 0.5, 0.0, 3.0));
            vec2 sum = vec2(0.0);
            float total = 0.0;
            for (int k = 0; k < 24; ++k) {
                float w = max(0.0, 1.0 - abs(g.x - float(k - (k / 6) * 6)) / radius)
                          * max(0.0, 1.0 - abs(g.y - float(k / 6)) / radius);
                vec4 pair = p[2 + k / 2];
                vec2 f = (k - (k / 2) * 2) == 0 ? pair.xy : pair.zw;
                sum += f * w;
                total += w;
            }
            if (total > 0.0)
                v = sum / total;
        }
        vec2 q = uv + v * p[0].z * (along - 0.5);
        outc = src(q);
    } else if (kind == 31) {
        // Remove Background (bgremove.cpp): the finished matte in t1's red.
        // View, background, spill, blur radius; colors 1 and 2; backdrop.
        float a = src1(uv).r;
        int view = int(p[0].x + 0.5);
        int mode = int(p[0].y + 0.5);
        vec3 c = straight(here);
        if (view == 1) {
            outc = vec4(vec3(a) * here.a, here.a);
        } else if (view == 2) {
            outc = vec4(mix(c, vec3(1.0, 0.0, 0.0), 0.5 * (1.0 - a)) * here.a, here.a);
        } else {
            // Spill: the backdrop's color taken out of the half-covered edge.
            if (p[3].w > 0.5 && a > 0.0 && a < 1.0) {
                vec3 f = clamp((c - p[3].rgb * (1.0 - a)) / max(a, 0.05), 0.0, 1.0);
                c = mix(c, f, p[0].z);
            }
            vec4 fg = vec4(c * (here.a * a), here.a * a);
            vec3 back = vec3(0.0);
            if (mode == 1) {
                back = p[1].rgb;
            } else if (mode == 2) {
                back = mix(p[1].rgb, p[2].rgb, uv.y);
            } else if (mode == 5) {
                // Portrait mode: the picture blurred, the subject left out
                // of the blur so it doesn't halo.
                float radius = p[0].w;
                vec3 sum = vec3(0.0);
                float total = 0.0;
                for (int i = 0; i < 48; ++i) {
                    float r = sqrt((float(i) + 0.5) / 48.0) * radius;
                    float t = float(i) * 2.39996323;
                    vec2 q = uv + vec2(cos(t) * r / info.y, sin(t) * r);
                    float w = 1.02 - src1(q).r;
                    sum += straight(src(q)) * w;
                    total += w;
                }
                back = sum / total;
            }
            float under = (mode == 1 || mode == 2 || mode == 5) ? here.a * (1.0 - a) : 0.0;
            outc = fg + vec4(back * under, under);
        }
    } else if (kind == 32) {
        // Remove Background's image or track background, under the cut-out.
        outc = here + src1(uv) * (1.0 - here.a);
    }

    // The effect's mask: the pass shows only where it covers (over the
    // picture from before the first pass, for Glow's second).
    if (info2.w > 0.5)
        outc = mix(kind == 34 ? src3(uv) : here, outc, texture(t2, vUv).r);
    if (info2.y > 0.5)
        outc = vec4(sil.rgb * outc.a, outc.a);
    fragColor = outc;
}
