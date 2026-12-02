#version 440

// Two-sided transitions: the outgoing clip (t0) and the incoming one (t1),
// each drawn alone into a picture the size of the frame, mixed here pixel by
// pixel. Keep in step with transitions.cpp, the software path, which runs
// the same code line for line.

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec2 vPos;
layout(location = 0) out vec4 fragColor;

// The renderer's uniform buffer, read with this shader's own layout after
// the vertex shader's two matrices.
layout(std140, binding = 0) uniform Tr {
    mat4 mvp;
    mat4 model;
    vec4 timing;      // kind, progress, reverse, anti-aliasing width in pixels
    vec4 shape;       // per kind a, b, c; border width in pixels
    vec4 borderColor; // rgba
    vec4 direction;   // transpose, flip x, flip y, direction index
    vec4 center;      // x, y as fractions, gradient picture on
    vec4 fill;        // rgba
    vec4 frame;       // width, height in pixels
    vec4 view;        // viewport x, y in target pixels, pictures upside down, composite in linear light
};

layout(binding = 1) uniform sampler2D t0; // outgoing
layout(binding = 2) uniform sampler2D t1; // incoming
layout(binding = 3) uniform sampler2D t2; // Gradient Wipe's picture

const float PI = 3.14159265359;
const float BIG = 100000.0;

// Composite in Linear Color: both sides come in gamma-encoded and mix in
// linear light (premultiplied, so through straight color).
vec4 linearized(vec4 c)
{
    if (view.w < 0.5 || c.a <= 0.0)
        return c;
    return vec4(pow(max(c.rgb / c.a, vec3(0.0)), vec3(2.2)) * c.a, c.a);
}

vec4 pictureA(vec2 p)
{
    if (p.x < 0.0 || p.y < 0.0 || p.x > 1.0 || p.y > 1.0)
        return vec4(0.0);
    return linearized(texture(t0, view.z > 0.5 ? vec2(p.x, 1.0 - p.y) : p));
}

vec4 pictureB(vec2 p)
{
    if (p.x < 0.0 || p.y < 0.0 || p.x > 1.0 || p.y > 1.0)
        return vec4(0.0);
    return linearized(texture(t1, view.z > 0.5 ? vec2(p.x, 1.0 - p.y) : p));
}

float gradientAt(vec2 p) { return dot(texture(t2, p).rgb, vec3(0.2126, 0.7152, 0.0722)); }

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// A hash of a cell, the same on every GPU and on the CPU (no sin()).
float hash(vec2 p)
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, vec3(p3.y, p3.z, p3.x) + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Directions are symmetries of the frame: the picture is flipped and turned
// into the one direction each transition is written for, and back. Reverse
// on a moving transition is folded into the flips.
vec2 toCanonical(vec2 p)
{
    if (direction.y > 0.5) p.x = 1.0 - p.x;
    if (direction.z > 0.5) p.y = 1.0 - p.y;
    if (direction.x > 0.5) p = p.yx;
    return p;
}

vec2 fromCanonical(vec2 c)
{
    if (direction.x > 0.5) c = c.yx;
    if (direction.z > 0.5) c.y = 1.0 - c.y;
    if (direction.y > 0.5) c.x = 1.0 - c.x;
    return c;
}

vec2 canonicalSize() { return direction.x > 0.5 ? frame.yx : frame.xy; }

vec4 canonicalA(vec2 c) { return pictureA(fromCanonical(c)); }
vec4 canonicalB(vec2 c) { return pictureB(fromCanonical(c)); }

// Distance from a point at `angle` radians off a ray from the center, `r` out.
float arcDistance(float r, float angle) { return angle < PI * 0.5 ? r * sin(angle) : r; }

float boxDistance(vec2 q, vec2 extent)
{
    vec2 d = abs(q) - extent;
    return length(max(d, vec2(0.0))) + min(max(d.x, d.y), 0.0);
}

// Grid transitions: the order (0..1) a cell's turn comes in.
float cellOrder(int kind, float i, float j, float cols, float rows)
{
    if (kind == 16)
        return hash(vec2(i, j) + 0.5);
    if (kind == 17)
        return j / rows * 0.7 + hash(vec2(i, j) + 0.5) * 0.3;
    if (kind == 21) {
        float index = j * cols + (mod(j, 2.0) < 0.5 ? i : cols - 1.0 - i);
        return (index + 0.5) / (cols * rows);
    }
    // Spiral Boxes: clockwise round the edge, ring by ring inwards.
    float k = min(min(i, j), min(cols - 1.0 - i, rows - 1.0 - j));
    float before = cols * rows - (cols - 2.0 * k) * (rows - 2.0 * k);
    float w = cols - 2.0 * k, h = rows - 2.0 * k;
    float x = i - k, y = j - k;
    float along;
    if (h < 1.5) along = x;
    else if (w < 1.5) along = y;
    else if (y < 0.5) along = x;
    else if (x > w - 1.5) along = (w - 1.0) + y;
    else if (y > h - 1.5) along = (w - 1.0) + (h - 1.0) + (w - 1.0 - x);
    else along = 2.0 * (w - 1.0) + (h - 1.0) + (h - 1.0 - y);
    return (before + along + 0.5) / (cols * rows);
}

// Signed distance in pixels from the edge of what the incoming clip has
// uncovered, negative inside it.
float maskDistance(int kind, vec2 p, float t)
{
    vec2 size = frame.xy;
    vec2 P = p * size;
    vec2 C = center.xy * size;
    vec2 reach = max(C, size - C);
    if (kind == 1) {
        int index = int(direction.w + 0.5);
        vec2 u = index == 0 ? vec2(1.0, 0.0) : index == 1 ? vec2(-1.0, 0.0) : index == 2 ? vec2(0.0, 1.0)
               : index == 3 ? vec2(0.0, -1.0) : index == 4 ? vec2(0.7071068, 0.7071068)
               : index == 5 ? vec2(-0.7071068, 0.7071068) : index == 6 ? vec2(0.7071068, -0.7071068)
               : vec2(-0.7071068, -0.7071068);
        float s0 = 0.0, s1 = dot(vec2(size.x, 0.0), u), s2 = dot(vec2(0.0, size.y), u), s3 = dot(size, u);
        float lo = min(min(s0, s1), min(s2, s3)), hi = max(max(s0, s1), max(s2, s3));
        return dot(P, u) - (lo + t * (hi - lo));
    }
    if (kind == 3)
        return length(P - C) - t * length(reach);
    if (kind == 4)
        return boxDistance(P - C, t * reach);
    if (kind == 6) {
        vec2 arm = min(2.0 * t, 1.0) * reach, thick = t * t * reach;
        return min(boxDistance(P - C, vec2(arm.x, thick.y)), boxDistance(P - C, vec2(thick.x, arm.y)));
    }
    if (kind == 7) {
        vec2 h = max(2.0 * t * reach, vec2(0.001));
        vec2 q = abs(P - C);
        return (q.x / h.x + q.y / h.y - 1.0) * (h.x * h.y / length(h));
    }
    if (kind == 5 || kind == 14 || kind == 20) {
        vec2 v = P - C;
        float r = length(v);
        float a = atan(v.x, -v.y); // from twelve o'clock, clockwise
        if (kind == 20) {
            float diff = abs(a) - t * PI;
            return sign(diff) * arcDistance(r, abs(diff));
        }
        a = a < 0.0 ? a + 2.0 * PI : a;
        float segment = kind == 14 ? 2.0 * PI / max(shape.x, 1.0) : 2.0 * PI;
        float local = mod(a, segment);
        float sweep = t * segment;
        if (local <= sweep)
            return -arcDistance(r, min(local, sweep - local));
        return arcDistance(r, min(local - sweep, segment - local));
    }

    // The rest work in the canonical direction.
    vec2 cs = canonicalSize();
    vec2 c = toCanonical(p);
    vec2 Q = c * cs;
    if (kind == 2)
        return abs(Q.x - cs.x * 0.5) - t * cs.x * 0.5;
    if (kind == 15) {
        float diff = atan(Q.y, max(Q.x, 0.0001)) - t * PI * 0.5;
        return sign(diff) * arcDistance(length(Q), abs(diff));
    }
    if (kind == 12) {
        vec2 q = Q - t * cs;
        return length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0);
    }
    if (kind == 8) {
        float band = floor(c.y * max(shape.x, 1.0));
        return mod(band, 2.0) < 0.5 ? Q.x - t * cs.x : (cs.x - Q.x) - t * cs.x;
    }
    if (kind == 19) {
        float bandHeight = cs.y / max(shape.x, 1.0);
        return mod(Q.y, bandHeight) - t * (bandHeight + 2.0) + 1.0; // a pixel over at either end
    }
    if (kind == 9 || kind == 10) {
        vec2 cell = cs / max(shape.xy, vec2(1.0));
        vec2 index = min(floor(Q / cell), max(shape.xy, vec2(1.0)) - 1.0);
        float parity = mod(index.x + index.y, 2.0);
        vec2 local = Q - index * cell;
        float share = clamp(2.0 * t - parity, 0.0, 1.0);
        if (kind == 9)
            return local.x - (2.0 * t - parity) * cell.x;
        return boxDistance(local - cell * 0.5, share * (cell * 0.5 + 4.0)); // a little over, so whole cells close up
    }
    if (kind == 16 || kind == 17 || kind == 18 || kind == 21) {
        vec2 grid = max(floor(shape.xy + 0.5), vec2(1.0));
        vec2 cell = cs / grid;
        vec2 index = clamp(floor(Q / cell), vec2(0.0), grid - 1.0);
        bool shown = cellOrder(kind, index.x, index.y, grid.x, grid.y) < t;
        float nearest = BIG;
        for (int dj = -1; dj <= 1; ++dj)
            for (int di = -1; di <= 1; ++di) {
                vec2 other = index + vec2(float(di), float(dj));
                if ((di == 0 && dj == 0) || other.x < 0.0 || other.y < 0.0 || other.x > grid.x - 1.0 || other.y > grid.y - 1.0)
                    continue;
                if ((cellOrder(kind, other.x, other.y, grid.x, grid.y) < t) != shown)
                    nearest = min(nearest, boxDistance(Q - (other + 0.5) * cell, cell * 0.5));
            }
        return shown ? -nearest : nearest;
    }
    if (kind == 13) {
        // Paint Splatter: ragged blots landing one after another and
        // spreading until they cover the frame.
        float best = BIG;
        float diagonal = length(cs);
        for (int k = 0; k < 24; ++k) {
            float fk = float(k);
            vec2 at = vec2(hash(vec2(fk, 1.5)), hash(vec2(fk, 7.25))) * cs;
            float start = hash(vec2(fk, 13.75)) * 0.55;
            float grow = clamp((t - start) / (1.0 - start), 0.0, 1.0);
            float radius = pow(grow, 3.0) * diagonal * 0.7;
            vec2 v = Q - at;
            float a = atan(v.y, v.x);
            float phase = hash(vec2(fk, 3.5)) * 6.2831853;
            float ragged = 1.0 + 0.09 * (sin(5.0 * a + phase) + sin(9.0 * a + 2.0 * phase));
            best = min(best, length(v) - radius * ragged);
        }
        return best;
    }
    return -BIG;
}

// Page Peel and Page Turn: the outgoing picture curls back from a corner
// around a cylinder lying square to the diagonal, rolling over itself as it
// goes. Seen from above at each point: the page still flat, the near side
// of the roll (the picture, shaded as it turns away), then the far side of
// the roll and the part lying back on top, which show paper (Peel) or the
// picture seen through from behind (Turn). Where nothing is left, the
// incoming clip.
float coverAt(float pixels, float aa)
{
    return aa > 0.0 ? clamp(0.5 + pixels / aa, 0.0, 1.0) : (pixels >= 0.0 ? 1.0 : 0.0);
}

vec4 page(int kind, vec2 p, float t)
{
    vec2 cs = canonicalSize();
    vec2 c = toCanonical(p);
    float aspect = cs.x / cs.y;
    vec2 P = vec2(c.x * aspect, c.y);
    vec2 n = normalize(vec2(aspect, 1.0));
    float R = 0.12;
    float reach = t * (length(vec2(aspect, 1.0)) + R + 4.0 / cs.y);
    float x = dot(P, n);
    // How far along the diagonal the page begins on the line through P:
    // where that line enters at the edges by the peeling corner.
    float start = x + max(-P.x / n.x, -P.y / n.y);
    float aa = timing.w;
    float rim = coverAt((x - (reach - R)) * cs.y, aa);
    float theta = asin(clamp((reach - x) / R, 0.0, 1.0));
    vec4 color = canonicalB(c);
    // The page lying flat and the near side of the roll.
    float lower = x >= reach ? x : reach - R * theta;
    vec2 q = P + n * (lower - x);
    float cover = x >= reach ? 1.0 : rim * coverAt((lower - start) * cs.y, aa);
    color = mix(color, canonicalA(vec2(q.x / aspect, q.y)) * vec4(vec3(0.7 + 0.3 * cos(theta)), 1.0), cover);
    // The far side of the roll and the part lying back on top of the page.
    float upper = x >= reach ? 2.0 * reach - PI * R - x : reach - R * (PI - theta);
    q = P + n * (upper - x);
    cover = rim * coverAt((upper - start) * cs.y, aa);
    float shade = x >= reach ? 0.0 : sin(theta);
    vec4 back = kind == 22 ? vec4(vec3(mix(0.93, 0.68, shade)), 1.0)
                           : canonicalA(vec2(q.x / aspect, q.y)) * vec4(vec3(mix(0.92, 0.7, shade)), 1.0);
    return mix(color, back, cover);
}

// Push and its kin: where each picture has moved to at `t`, canonical uv.
vec4 pushAt(vec2 c, float t)
{
    float x = c.x + t;
    return x < 1.0 ? canonicalA(vec2(x, c.y)) : canonicalB(vec2(x - 1.0, c.y));
}

vec4 motion(int kind, vec2 p, float t)
{
    vec2 c = toCanonical(p);
    vec2 cs = canonicalSize();
    if (kind == 30)
        return pushAt(c, t);
    if (kind == 31)
        return c.x >= 1.0 - t ? canonicalB(vec2(c.x - 1.0 + t, c.y)) : canonicalA(c);
    if (kind == 32) {
        bool fromLeft = mod(floor(c.y * max(shape.x, 1.0)), 2.0) > 0.5;
        if (fromLeft)
            return c.x <= t ? canonicalB(vec2(c.x + 1.0 - t, c.y)) : canonicalA(c);
        return c.x >= 1.0 - t ? canonicalB(vec2(c.x - 1.0 + t, c.y)) : canonicalA(c);
    }
    if (kind == 33) {
        if (c.x < 0.5 - t * 0.5) return canonicalA(vec2(c.x + t * 0.5, c.y));
        if (c.x > 0.5 + t * 0.5) return canonicalA(vec2(c.x - t * 0.5, c.y));
        return canonicalB(c);
    }
    if (kind == 34) {
        vec2 shift = vec2(c.x < 0.5 ? -0.5 : 0.5, c.y < 0.5 ? -0.5 : 0.5) * t;
        vec2 from = c - shift;
        if ((from.x < 0.5) == (c.x < 0.5) && (from.y < 0.5) == (c.y < 0.5))
            return canonicalA(from);
        return canonicalB(c);
    }
    if (kind == 35) {
        // Whip: a push that speeds up and slows down, smeared along the
        // way it moves by how fast it is going.
        float eased = t * t * (3.0 - 2.0 * t);
        float smear = 0.18 * 6.0 * t * (1.0 - t);
        vec4 sum = vec4(0.0);
        for (int k = 0; k < 13; ++k) {
            float x = clamp(c.x + smear * (float(k) / 12.0 - 0.5), 0.0, 1.0);
            sum += pushAt(vec2(x, c.y), eased);
        }
        return sum / 13.0;
    }
    float aspect = cs.x / cs.y;
    float distance = 2.5;
    vec3 eye = vec3(0.0, 0.0, -distance);
    vec3 ray = vec3((c.x - 0.5) * aspect, c.y - 0.5, distance);
    if (kind == 36) {
        // Cube Spin: the pictures on two faces of a box turning about its
        // middle, pulled back so its near edge stays in the frame.
        float h = aspect * 0.5;
        float angle = t * PI * 0.5;
        float ca = cos(angle), sa = sin(angle);
        vec3 o = eye - vec3(0.0, 0.0, h * (ca + sa));
        vec3 lo = vec3(o.x * ca - o.z * sa, o.y, o.x * sa + o.z * ca);
        vec3 ld = vec3(ray.x * ca - ray.z * sa, ray.y, ray.x * sa + ray.z * ca);
        float best = BIG;
        vec4 color = vec4(0.0);
        if (abs(ld.z) > 0.00001) {
            float s = (-h - lo.z) / ld.z;
            vec3 hit = lo + s * ld;
            if (s > 0.0 && abs(hit.x) <= h && abs(hit.y) <= 0.5) {
                best = s;
                color = canonicalA(vec2((hit.x + h) / aspect, hit.y + 0.5)) * vec4(vec3(1.0 - 0.3 * sa), 1.0);
            }
        }
        if (abs(ld.x) > 0.00001) {
            float s = (h - lo.x) / ld.x;
            vec3 hit = lo + s * ld;
            if (s > 0.0 && s < best && abs(hit.z) <= h && abs(hit.y) <= 0.5)
                color = canonicalB(vec2((hit.z + h) / aspect, hit.y + 0.5)) * vec4(vec3(1.0 - 0.3 * ca), 1.0);
        }
        return color;
    }
    // Flip Over: the frame in bands, each turning over about its middle,
    // the outgoing picture on the front and the incoming one on the back.
    float bands = max(floor(shape.x + 0.5), 1.0);
    float angle = t * PI;
    bool back = angle > PI * 0.5;
    float turn = back ? angle - PI : angle;
    float ct = cos(turn), st = sin(turn);
    vec3 normal = vec3(-st, 0.0, ct);
    float halfWidth = aspect / (2.0 * bands);
    float own = clamp(floor(c.x * bands), 0.0, bands - 1.0);
    float best = BIG;
    vec4 color = vec4(fill.rgb * fill.a, fill.a);
    for (int k = -1; k <= 1; ++k) {
        float band = own + float(k);
        if (band < 0.0 || band > bands - 1.0)
            continue;
        float middle = ((band + 0.5) / bands - 0.5) * aspect;
        float facing = dot(normal, ray);
        if (abs(facing) < 0.00001)
            continue;
        float s = dot(normal, vec3(middle, 0.0, distance)) / facing;
        vec3 hit = eye + s * ray;
        float u = (hit.x - middle) * ct + hit.z * st;
        if (s > 0.0 && s < best && abs(u) <= halfWidth && abs(hit.y) <= 0.5) {
            best = s;
            vec2 at = vec2((middle + u) / aspect + 0.5, hit.y + 0.5);
            color = back ? canonicalB(at) : canonicalA(at);
        }
    }
    return color;
}

// Immersive video: equirectangular pictures, so shapes are drawn on the
// sphere and everything wraps round at the left and right edges.
vec3 sphereAt(vec2 p)
{
    float lon = (p.x - 0.5) * 2.0 * PI, lat = (0.5 - p.y) * PI;
    return vec3(cos(lat) * sin(lon), sin(lat), cos(lat) * cos(lon));
}

vec2 equirectAt(vec3 d)
{
    return vec2(atan(d.x, d.z) / (2.0 * PI) + 0.5, 0.5 - asin(clamp(d.y, -1.0, 1.0)) / PI);
}

vec4 wrapA(vec2 p) { return pictureA(vec2(fract(p.x), clamp(p.y, 0.0, 1.0))); }
vec4 wrapB(vec2 p) { return pictureB(vec2(fract(p.x), clamp(p.y, 0.0, 1.0))); }

vec3 hue(float h)
{
    return clamp(abs(fract(h + vec3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0, 0.0, 1.0);
}

vec4 addLight(vec4 base, vec3 light)
{
    vec3 rgb = min(base.rgb + light, vec3(1.0));
    return vec4(rgb, max(base.a, max(rgb.r, max(rgb.g, rgb.b))));
}

// Where Mobius Zoom samples for `d`: `s` of the way into its zoom and twist.
vec2 mobius(vec3 d, vec3 middle, float apart, float s, float way)
{
    float zoom = 1.0 + 4.0 * s * s;
    float twist = way * shape.x * PI / 180.0 * s;
    if (apart <= 0.0001)
        return equirectAt(middle);
    vec3 side = normalize(d - middle * cos(apart));
    side = side * cos(twist) + cross(middle, side) * sin(twist);
    float a = apart / zoom;
    return equirectAt(middle * cos(a) + side * sin(a));
}

vec4 immersive(int kind, vec2 p, float t)
{
    vec3 d = sphereAt(p);
    vec3 middle = sphereAt(center.xy);
    float apart = acos(clamp(dot(d, middle), -1.0, 1.0));
    float blend = smoothstep(0.25, 0.75, t);
    if (kind == 50) {
        float feather = shape.x * PI / 180.0;
        float edge = t * (PI + feather);
        float cover = feather > 0.0 ? clamp((edge - apart) / feather, 0.0, 1.0) : (apart < edge ? 1.0 : 0.0);
        return mix(pictureA(p), pictureB(p), cover);
    }
    if (kind == 51) {
        vec4 a = pictureA(p);
        float g = a.a > 0.0 ? luma(a.rgb / a.a) : 0.0;
        if (shape.y > 0.5) g = 1.0 - g;
        float soft = shape.x;
        float cover = soft > 0.0 ? clamp((t * (1.0 + soft) - g) / soft, 0.0, 1.0) : (g < t ? 1.0 : 0.0);
        return mix(a, pictureB(p), cover);
    }
    if (kind == 52) {
        vec2 grid = max(floor(shape.xy + 0.5), vec2(1.0));
        vec2 index = clamp(floor(p * grid), vec2(0.0), grid - 1.0);
        float order = hash(index + 0.5);
        float soft = shape.z;
        float cover = soft > 0.0 ? clamp((t * (1.0 + soft) - order) / soft, 0.0, 1.0) : (order < t ? 1.0 : 0.0);
        return mix(pictureA(p), pictureB(p), cover);
    }
    vec4 base = mix(pictureA(p), pictureB(p), blend);
    float swell = sin(PI * t) * shape.x;
    if (kind == 53 || kind == 54) {
        // Chroma Leaks and Light Leaks: soft blooms of color drifting over
        // the cross-fade, strongest half way.
        float f1 = 0.5 + 0.5 * sin(dot(d, vec3(3.1, 1.7, -2.3)) * 2.0 + t * 4.0);
        float f2 = 0.5 + 0.5 * sin(dot(d, vec3(-1.3, 2.9, 1.1)) * 3.0 - t * 3.0);
        float f = f1 * f2;
        vec3 tint = kind == 53 ? hue(fract(f1 * 0.7 + t * 0.5 + dot(d, vec3(0.2, 0.3, 0.1))))
                               : mix(vec3(1.0, 0.42, 0.08), vec3(1.0, 0.85, 0.5), f2);
        return addLight(base, tint * pow(f, 1.5) * swell);
    }
    if (kind == 55) {
        // Light Rays: streaks out from the center, brightest in the middle.
        vec3 up = abs(middle.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        vec3 e1 = normalize(cross(up, middle));
        vec3 e2 = cross(middle, e1);
        float around = atan(dot(d, e2), dot(d, e1));
        float rays = pow(abs(sin(around * max(floor(shape.y + 0.5), 1.0) * 0.5)), 6.0);
        float glow = exp(-apart * 1.5);
        return addLight(base, vec3(1.0, 0.95, 0.85) * (rays * 0.7 + 0.3) * glow * swell * 1.5);
    }
    if (kind == 56) {
        // Mobius Zoom: into the center with a twist for the outgoing clip,
        // out of it untwisting for the incoming one.
        vec2 from = mobius(d, middle, apart, t, 1.0), to = mobius(d, middle, apart, 1.0 - t, -1.0);
        return mix(wrapA(from), wrapB(to), blend);
    }
    // Spherical Blur: blur up to the middle, cross, blur back down.
    float radius = shape.x * sin(PI * t);
    vec4 a = vec4(0.0), b = vec4(0.0);
    for (int k = 0; k < 16; ++k) {
        float r = sqrt((float(k) + 0.5) / 16.0) * radius;
        float angle = float(k) * 2.39996323;
        vec2 at = p + vec2(cos(angle) * r / frame.x, sin(angle) * r / frame.y);
        a += wrapA(at);
        b += wrapB(at);
    }
    return mix(a / 16.0, b / 16.0, blend);
}

vec4 dissolve(int kind, vec2 p, float t)
{
    vec4 a = pictureA(p), b = pictureB(p);
    float wa = clamp(2.0 * (1.0 - t), 0.0, 1.0), wb = clamp(2.0 * t, 0.0, 1.0);
    if (kind == 40)
        return max(a * wa, b * wb);
    if (kind == 41)
        return min(a * wa + b * wb, vec4(1.0));
    // Film Dissolve: mixed in linear light, gamma 2.2 undone first (already
    // done when the whole sequence composites in linear light).
    if (view.w > 0.5)
        return mix(a, b, t);
    vec3 la = a.a > 0.0 ? pow(a.rgb / a.a, vec3(2.2)) * a.a : vec3(0.0);
    vec3 lb = b.a > 0.0 ? pow(b.rgb / b.a, vec3(2.2)) * b.a : vec3(0.0);
    float alpha = mix(a.a, b.a, t);
    vec3 mixed = mix(la, lb, t);
    return alpha > 0.0 ? vec4(pow(mixed / alpha, vec3(1.0 / 2.2)) * alpha, alpha) : vec4(0.0);
}

void main()
{
    vec2 p = (vPos - view.xy) / max(frame.xy, vec2(1.0));
    int kind = int(timing.x + 0.5);
    float t = clamp(timing.y, 0.0, 1.0);
    if (kind >= 50) {
        fragColor = immersive(kind, p, t);
        return;
    }
    if (kind >= 40) {
        fragColor = dissolve(kind, p, t);
        return;
    }
    if (kind >= 30) {
        fragColor = motion(kind, p, t);
        return;
    }
    if (kind == 22 || kind == 23) {
        fragColor = page(kind, p, t);
        return;
    }
    vec4 a = pictureA(p), b = pictureB(p);
    if (kind == 11) {
        // Gradient Wipe: dark parts of the gradient first.
        vec2 c = toCanonical(p);
        float g = center.z > 0.5 ? gradientAt(p) : (c.x + c.y) * 0.5;
        if (timing.z > 0.5) g = 1.0 - g;
        float soft = shape.x;
        float cover = soft > 0.0 ? clamp((t * (1.0 + soft) - g) / soft, 0.0, 1.0) : (g < t ? 1.0 : 0.0);
        fragColor = mix(a, b, cover);
        return;
    }
    // Reverse plays the shape backwards: the outgoing clip closes in.
    bool reverse = timing.z > 0.5;
    float d = maskDistance(kind, p, reverse ? 1.0 - t : t);
    if (reverse) d = -d;
    float aa = timing.w;
    float cover = aa > 0.0 ? clamp(0.5 - d / aa, 0.0, 1.0) : (d < 0.0 ? 1.0 : 0.0);
    vec4 color = a;
    float border = shape.w;
    if (border > 0.0) {
        float edge = aa > 0.0 ? clamp(0.5 - (d - border) / aa, 0.0, 1.0) : (d < border ? 1.0 : 0.0);
        color = mix(color, vec4(borderColor.rgb * borderColor.a, borderColor.a), edge);
    }
    fragColor = mix(color, b, cover);
}
