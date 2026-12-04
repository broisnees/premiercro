#include "layerfx.h"

#include "effects.h"

#include <QColor>
#include <algorithm>
#include <cmath>
#include <vector>

// Particles (Video Effects > Generate). Nothing carries over from one frame
// to the next: every particle is a slot that is born again and again, once
// per lifetime, at a phase of its own. Where it was born, how it moves and
// how it looks come from a hash of the seed, the slot and which birth it is
// on, so any frame can be drawn on its own (scrubbing, export, both
// renderers) and always comes out the same. Positions are in frame heights
// with the origin top-left; the picture is drawn here on the CPU, and the
// GPU only lays it over the layer (layerfx.frag, kind 33).

namespace layerfx {

namespace {

enum Type { Snow, Rain, Sparks, Dust, Bokeh, Custom };

// How each type moves and looks at the effect's defaults.
struct Nature {
    float density;        // particles per frame height squared at Birth Rate 100%
    float radius;         // frame heights
    float speed;          // frame heights per second
    float heading;        // degrees clockwise from straight up
    float spread;         // degrees across
    float gravity;        // frame heights per second squared, down
    float wind;           // how much of the wind it follows
    float drag;           // per second: how fast a spark's burst slows
    float life;           // seconds
    float softness;       // 0 a hard edge, 1 soft all the way to the middle
    float sway, swayY;    // side to side drift (frame heights), and how much of it is up and down
    float swayRate;       // cycles per second
    float twinkle;        // how much its brightness flickers
    float streak;         // seconds of travel smeared into one frame
    int group;            // particles born together at one point (a burst of sparks)
    float opacity;
    float r, g, b;
    bool light;           // adds like light (sparks, bokeh) instead of covering (snow, rain, dust)
};

constexpr Nature kNature[6] = {
    // Snow: soft flakes falling slowly, swaying side to side; the bigger
    // (nearer) ones fall faster.
    {150, 0.0045f, 0.10f, 180, 20, 0, 1.0f, 0, 16, 0.55f, 0.02f, 0.25f, 0.3f, 0, 0.015f, 1, 0.95f, 1, 1, 1, false},
    // Rain: thin fast streaks, slightly slanted.
    {130, 0.0007f, 2.4f, 188, 3, 0, 0.35f, 0, 1.4f, 0.25f, 0, 0, 0, 0, 0.03f, 1, 0.55f, 0.80f, 0.86f, 0.96f, false},
    // Sparks: bursts thrown up and out, pulled back down, cooling from white
    // through orange to red as they die.
    {140, 0.0013f, 0.85f, 0, 80, 1.0f, 0.4f, 1.4f, 1.3f, 0.1f, 0, 0, 0, 0.35f, 0.04f, 20, 1, 1, 0.55f, 0.16f, true},
    // Dust: tiny motes floating and wandering, catching the light (so they
    // add like light, with a little halo).
    {90, 0.0022f, 0.012f, 0, 360, -0.002f, 1.0f, 0, 7, 0.6f, 0.02f, 1, 0.12f, 0.5f, 0, 1, 0.9f, 1, 0.93f, 0.8f, true},
    // Bokeh: big soft out-of-focus discs of light, drifting.
    {6, 0.05f, 0.012f, 0, 360, 0, 0.3f, 0, 9, 0.25f, 0.012f, 1, 0.06f, 0.15f, 0, 1, 0.5f, 1, 0.82f, 0.55f, true},
    // Custom: plain soft dots falling, to shape with the controls.
    {80, 0.004f, 0.2f, 180, 30, 0, 1.0f, 0, 5, 0.3f, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, false},
};

constexpr float kTau = 6.28318530718f;

struct P2 {
    float x = 0, y = 0;
};
inline P2 operator+(P2 a, P2 b) { return {a.x + b.x, a.y + b.y}; }
inline P2 operator-(P2 a, P2 b) { return {a.x - b.x, a.y - b.y}; }
inline P2 operator*(P2 a, float s) { return {a.x * s, a.y * s}; }

inline float clamp01(float x) { return std::min(std::max(x, 0.0f), 1.0f); }
inline float smooth(float a, float b, float x)
{
    const float t = clamp01((x - a) / (b - a));
    return t * t * (3 - 2 * t);
}

// A 32-bit integer mix (lowbias32): the same numbers on every machine.
inline quint32 mix32(quint32 h)
{
    h ^= h >> 16;
    h *= 0x7feb352dU;
    h ^= h >> 15;
    h *= 0x846ca68bU;
    h ^= h >> 16;
    return h;
}

// A stream of numbers in [0, 1) for one particle's birth.
struct Dice {
    quint32 state;
    Dice(quint32 seed, quint32 slot, quint32 birth, quint32 salt)
        : state(mix32(seed * 0x9e3779b1U ^ mix32(slot * 0x85ebca77U ^ mix32(birth * 0xc2b2ae3dU ^ salt))))
    {
    }
    float operator()()
    {
        state = mix32(state + 0x9e3779b9U);
        return float(state >> 8) * (1.0f / 16777216.0f);
    }
};

// A saturated color around the hue wheel, for Color Random.
void hue(float h, float rgb[3])
{
    for (int i = 0; i < 3; ++i) {
        const float k = std::fmod(h * 6 + (i == 0 ? 0.0f : i == 1 ? 4.0f : 2.0f), 6.0f);
        rgb[i] = 1 - clamp01(std::min(k, 4 - k));
    }
}

// Accumulates particles in floats, premultiplied.
struct Canvas {
    int w, h;
    std::vector<float> px;
    Canvas(int width, int height) : w(width), h(height), px(size_t(width) * height * 4, 0.0f) {}

    // A round dot (a == b) or a streak from a (faint tail) to b (bright
    // head), `radius` pixels thick, its edge soft over `soft` of the
    // radius. `rim` brightens the edge (bokeh); `halo` adds a wide faint
    // glow `haloRadius` pixels across (sparks).
    void draw(P2 a, P2 b, float radius, float soft, const float rgb[3], float alpha, bool light, float rim, float halo,
              float haloRadius)
    {
        const float reach = std::max(radius + 1, halo > 0 ? haloRadius * 3 : 0.0f);
        const int x0 = std::max(0, int(std::floor(std::min(a.x, b.x) - reach)));
        const int x1 = std::min(w - 1, int(std::ceil(std::max(a.x, b.x) + reach)));
        const int y0 = std::max(0, int(std::floor(std::min(a.y, b.y) - reach)));
        const int y1 = std::min(h - 1, int(std::ceil(std::max(a.y, b.y) + reach)));
        if (x0 > x1 || y0 > y1)
            return;
        const P2 ab = b - a;
        const float length2 = ab.x * ab.x + ab.y * ab.y;
        const bool streak = length2 > 0.25f;
        const float inner = radius * (1 - soft) - 0.5f, outer = radius + 0.5f;
        for (int y = y0; y <= y1; ++y) {
            float *row = px.data() + size_t(y) * w * 4;
            for (int x = x0; x <= x1; ++x) {
                const P2 q{x + 0.5f, y + 0.5f};
                const P2 aq = q - a;
                const float t = streak ? clamp01((aq.x * ab.x + aq.y * ab.y) / length2) : 1.0f;
                const P2 d = aq - ab * t;
                const float dist = std::sqrt(d.x * d.x + d.y * d.y);
                float cover = 1 - smooth(inner, outer, dist);
                if (rim > 0)
                    cover *= 1 - rim + rim * smooth(radius * 0.5f, radius * 0.95f, dist);
                if (streak)
                    cover *= 0.2f + 0.8f * t;
                if (halo > 0)
                    cover += halo * std::exp(-0.5f * dist * dist / (haloRadius * haloRadius));
                const float k = clamp01(cover * alpha);
                if (k <= 0)
                    continue;
                float *p = row + x * 4;
                if (light) {
                    p[0] += rgb[0] * k;
                    p[1] += rgb[1] * k;
                    p[2] += rgb[2] * k;
                    p[3] += k - p[3] * k;
                } else {
                    p[0] = rgb[0] * k + p[0] * (1 - k);
                    p[1] = rgb[1] * k + p[1] * (1 - k);
                    p[2] = rgb[2] * k + p[2] * (1 - k);
                    p[3] = k + p[3] * (1 - k);
                }
            }
        }
    }

    QImage image() const
    {
        QImage out(w, h, QImage::Format_RGBA8888_Premultiplied);
        for (int y = 0; y < h; ++y) {
            uchar *d = out.scanLine(y);
            const float *s = px.data() + size_t(y) * w * 4;
            for (int x = 0; x < w; ++x, d += 4, s += 4) {
                const float r = clamp01(s[0]), g = clamp01(s[1]), b = clamp01(s[2]);
                // Added light can outshine its coverage; it stays a valid
                // premultiplied pixel by taking at least its brightest channel.
                const float a = std::max({clamp01(s[3]), r, g, b});
                d[0] = uchar(r * 255 + 0.5f);
                d[1] = uchar(g * 255 + 0.5f);
                d[2] = uchar(b * 255 + 0.5f);
                d[3] = uchar(a * 255 + 0.5f);
            }
        }
        return out;
    }
};

} // namespace

QImage drawParticles(const Effect &e, const Context &c, QSize pixels)
{
    const double time = c.time;
    auto p = [&](const char *key) { return float(e.param(key, time)); };
    const int type = std::clamp(int(p("type")), 0, 5);
    const Nature &n = kNature[type];
    Canvas canvas(std::max(1, pixels.width()), std::max(1, pixels.height()));
    const float unit = float(canvas.h);           // pixels per frame height
    const float aspect = float(canvas.w) / unit;  // the frame's width in frame heights

    const float rate = std::max(0.0f, p("birthRate") / 100);
    const float sizeK = std::max(0.0f, p("size") / 100), sizeRandom = clamp01(p("sizeRandom") / 100);
    const float speedK = std::max(0.0f, p("speed") / 100);
    const float heading = n.heading + p("direction");
    const float spread = std::min(360.0f, n.spread * std::max(0.0f, p("spread") / 100));
    const float gravity = n.gravity + p("gravity") / 100;
    const float wind = p("wind") / 100 * n.wind;
    const float life = n.life * std::max(0.01f, p("lifetime") / 100);
    const float opacity = clamp01(p("opacity") / 100) * n.opacity;
    const float fadeIn = clamp01(p("fadeIn") / 100), fadeOut = clamp01(p("fadeOut") / 100);
    const float colorRandom = clamp01(p("colorRandom") / 100);
    const float soft = clamp01(n.softness + p("softness") / 100);
    const quint32 seed = quint32(std::max(0.0f, p("seed")));
    const QColor tint(e.strings.value("color", "#ffffff").toString());
    const float tr = float(tint.redF()), tg = float(tint.greenF()), tb = float(tint.blueF());
    const float seconds = float(c.seconds);
    if (rate <= 0 || opacity <= 0 || sizeK <= 0)
        return canvas.image();

    // How far a particle can stray from the middle of its life, each way, so
    // the field it is born over covers the frame at every moment. A burst
    // (sparks) is born inside the frame, upstream of where it heads.
    const float fastest = n.speed * speedK * 1.6f;
    float acrossX = 0, acrossY = 0;
    for (int i = 0; i <= 12; ++i) {
        const float a = (heading + (i / 12.0f - 0.5f) * spread) * kTau / 360;
        acrossX = std::max(acrossX, std::abs(std::sin(a)));
        acrossY = std::max(acrossY, std::abs(std::cos(a)));
    }
    const float maxRadius = n.radius * sizeK * 2.6f * (n.light ? 3 : 1);
    const float reachX = fastest * acrossX * life / 2 + std::abs(wind) * life / 2 + n.sway * 1.8f + maxRadius;
    const float reachY = fastest * acrossY * life / 2 + 0.375f * std::abs(gravity) * life * life + n.sway * 1.8f + maxRadius
                         + n.speed * speedK * 1.6f * n.streak;
    const bool burst = n.group > 1;
    const float fieldW = burst ? aspect + 0.2f : aspect + 2 * reachX;
    const float fieldH = burst ? 1.2f : 1 + 2 * reachY;
    const int count = int(std::min(30000.0f, std::round(n.density * rate * fieldW * fieldH)));
    const float up = heading * kTau / 360;
    const P2 ahead{std::sin(up), -std::cos(up)};

    for (int slot = 0; slot < count; ++slot) {
        const int group = slot / n.group;
        // Which birth the slot is on, and how old it is.
        const float phase = Dice(seed, quint32(group), 0, 1)();
        const float cycles = seconds / life + phase;
        const float birth = std::floor(cycles);
        const float age = (cycles - birth) * life;
        const quint32 b = quint32(qint64(birth));
        Dice roll(seed, quint32(slot), b, 2);

        // Snow and bokeh: mostly small (far) ones and a few big near ones;
        // the rest spread evenly around their size.
        const float sizeRoll = roll();
        const bool skewed = type == Snow || type == Bokeh;
        const float sizeF = skewed ? 1 + sizeRandom * (0.35f + 2.2f * sizeRoll * sizeRoll * sizeRoll - 1)
                                   : 1 + sizeRandom * (sizeRoll * 2 - 1) * 0.8f;
        // Near snow, rain and bokeh (bigger) move faster across the frame.
        const bool depth = type == Snow || type == Rain || type == Bokeh || type == Custom;
        const float speed = n.speed * speedK * (depth ? 0.5f + 0.5f * sizeF : 1.0f)
                            * (type == Sparks ? 0.3f + 0.9f * roll() : 0.85f + 0.3f * roll());
        const float angle = (heading + (roll() - 0.5f) * spread) * kTau / 360;
        const P2 v{std::sin(angle) * speed, -std::cos(angle) * speed};
        const float span = life * (type == Sparks ? 0.45f + 0.55f * roll() : 0.85f + 0.15f * roll());
        const float swayPhase = roll() * kTau, swayRate = n.swayRate * (0.7f + 0.6f * roll());
        const float twinklePhase = roll();
        const float hueRoll = roll(), paletteRoll = roll();
        const float ox = roll(), oy = roll();
        if (age > span)
            continue;

        // Where it is `a` seconds after its birth, from where it was born.
        auto travel = [&](float a) {
            const float along = n.drag > 0 ? (1 - std::exp(-n.drag * a)) / n.drag : a;
            P2 at = v * along;
            at.x += wind * a + n.sway * sizeF * std::sin(kTau * swayRate * a + swayPhase);
            at.y += 0.5f * gravity * a * a + n.sway * n.swayY * sizeF * std::sin(kTau * swayRate * 0.73f * a + swayPhase * 1.3f);
            return at;
        };
        P2 origin;
        if (burst) {
            // A burst's point, shared by its group, a little upstream.
            Dice place(seed, quint32(group), b, 3);
            origin = P2{place() * fieldW - 0.1f, place() * fieldH - 0.1f} - ahead * 0.3f;
        } else {
            // Spread evenly over the field at the middle of its life.
            origin = P2{ox * fieldW - reachX, oy * fieldH - reachY} - travel(span / 2);
        }
        const P2 head = origin + travel(age);
        const P2 tail = n.streak > 0 ? origin + travel(std::max(0.0f, age - n.streak)) : head;

        // Fading in after birth and out before it dies.
        float alpha = opacity;
        if (fadeIn > 0)
            alpha *= clamp01(age / (fadeIn * span));
        if (fadeOut > 0)
            alpha *= clamp01((span - age) / (fadeOut * span));
        if (n.twinkle > 0)
            alpha *= 1 - n.twinkle * (0.5f + 0.5f * std::sin(kTau * (twinklePhase + age * (type == Sparks ? 9.0f : 0.6f))));
        if (type == Snow)
            alpha *= 0.55f + 0.45f * std::min(sizeF, 1.0f);
        if (alpha <= 0.001f)
            continue;

        float rgb[3] = {n.r, n.g, n.b};
        float radius = n.radius * sizeK * sizeF;
        if (type == Sparks) {
            // White hot at birth, orange, then dull red as it cools and shrinks.
            const float heat = age / std::max(span, 1e-4f);
            const float w = smooth(0, 0.3f, heat), red = smooth(0.55f, 1, heat);
            const float hot[3] = {1, 0.95f, 0.75f}, cold[3] = {0.75f, 0.12f, 0.03f};
            for (int i = 0; i < 3; ++i)
                rgb[i] = (hot[i] + (rgb[i] - hot[i]) * w) * (1 - red) + cold[i] * red;
            radius *= 1 - 0.45f * heat;
        } else if (type == Bokeh) {
            // Out-of-focus lights: mostly warm, some cooler.
            const float warm[3] = {1, 0.62f, 0.38f}, cool[3] = {0.55f, 0.78f, 1};
            const float *pick = paletteRoll < 0.3f ? cool : paletteRoll < 0.55f ? warm : nullptr;
            if (pick)
                for (int i = 0; i < 3; ++i)
                    rgb[i] = pick[i];
        }
        rgb[0] *= tr;
        rgb[1] *= tg;
        rgb[2] *= tb;
        if (colorRandom > 0) {
            float h[3];
            hue(hueRoll, h);
            const float bright = std::max({rgb[0], rgb[1], rgb[2]});
            for (int i = 0; i < 3; ++i)
                rgb[i] += (h[i] * bright - rgb[i]) * colorRandom;
        }

        // Thinner than a pixel: a pixel wide and fainter, so rain at small
        // sizes still reads.
        float px = radius * unit;
        if (px < 0.6f) {
            alpha *= px / 0.6f;
            px = 0.6f;
        }
        const float edge = type == Snow ? std::min(1.0f, soft + 0.25f * std::max(0.0f, sizeF - 1)) : soft;
        const P2 a{tail.x * unit, tail.y * unit}, h{head.x * unit, head.y * unit};
        canvas.draw(a, h, px, edge, rgb, alpha, n.light, type == Bokeh ? 0.35f : 0.0f, type == Sparks ? 0.4f : type == Dust ? 0.15f : 0.0f,
                    px * 5 + 1);
    }
    return canvas.image();
}

} // namespace layerfx
