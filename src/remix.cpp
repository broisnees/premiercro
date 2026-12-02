#include "remix.h"

#include "audiodecoder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace remix {

namespace {

constexpr int kRate = 22050;
constexpr double kHop = 0.05; // seconds per feature
constexpr int kBands = 8;

struct Feature {
    std::array<float, kBands> bands{};
    float loudness = 0; // log energy
    float onset = 0;    // how much louder than just before
};

// One feature per hop: Goertzel magnitudes at octave-spaced frequencies,
// normalized, plus loudness.
std::vector<Feature> features(const QString &path, double in, double duration)
{
    AudioDecoder decoder(path, kRate);
    std::vector<Feature> out;
    if (!decoder.isOpen())
        return out;
    const int hop = int(kRate * kHop);
    const int count = int(duration / kHop);
    std::vector<float> stereo(size_t(hop) * 2);
    std::vector<float> mono(hop);
    static const double freqs[kBands] = {80, 160, 320, 640, 1280, 2560, 5120, 9000};
    out.reserve(count);
    const qint64 first = std::llround(in * kRate);
    for (int i = 0; i < count; ++i) {
        decoder.read(first + qint64(i) * hop, hop, stereo.data());
        double energy = 0;
        for (int s = 0; s < hop; ++s) {
            mono[s] = 0.5f * (stereo[2 * s] + stereo[2 * s + 1]);
            energy += double(mono[s]) * mono[s];
        }
        Feature f;
        double norm = 0;
        for (int b = 0; b < kBands; ++b) {
            const double w = 2 * M_PI * freqs[b] / kRate, coeff = 2 * std::cos(w);
            double s1 = 0, s2 = 0;
            for (int s = 0; s < hop; ++s) {
                const double s0 = mono[s] + coeff * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            const double power = std::max(0.0, s1 * s1 + s2 * s2 - coeff * s1 * s2);
            f.bands[b] = float(std::log1p(power));
            norm += double(f.bands[b]) * f.bands[b];
        }
        norm = std::sqrt(norm);
        if (norm > 1e-9)
            for (float &v : f.bands)
                v = float(v / norm);
        f.loudness = float(10 * std::log10(energy / hop + 1e-10));
        out.push_back(f);
    }
    for (size_t i = 1; i < out.size(); ++i)
        out[i].onset = std::max(0.0f, out[i].loudness - out[i - 1].loudness);
    return out;
}

double alike(const Feature &a, const Feature &b)
{
    double dot = 0;
    for (int i = 0; i < kBands; ++i)
        dot += double(a.bands[i]) * b.bands[i];
    const double level = std::exp(-std::abs(a.loudness - b.loudness) / 6);
    return dot * level;
}

}

Jump find(const QString &path, double in, double duration, double target)
{
    Jump best;
    if (duration <= 0 || target <= 0 || std::abs(duration - target) < kHop)
        return best;
    const std::vector<Feature> f = features(path, in, duration);
    const int n = int(f.size());
    const int shift = int(std::lround((duration - target) / kHop)); // hops skipped (negative: repeated)
    // Compare 2 s either side, and keep a second clear of the ends so the
    // music starts and ends as it did.
    const int window = 40, margin = 20;
    double bestScore = -1;
    int bestA = -1;
    for (int a = margin; a < n - margin; ++a) {
        const int b = a + shift;
        if (b < margin || b >= n - margin || std::abs(shift) < 2)
            continue;
        double sum = 0;
        int count = 0;
        for (int k = -window; k <= window; k += 2) {
            const int i = a + k, j = b + k;
            if (i < 0 || j < 0 || i >= n || j >= n)
                continue;
            sum += alike(f[i], f[j]);
            ++count;
        }
        if (!count)
            continue;
        // A jump on a beat (both sides rising) hides best.
        const double beat = std::min(1.0, double(f[a].onset + f[b].onset) / 12);
        const double score = sum / count * (0.9 + 0.1 * beat);
        if (score > bestScore) {
            bestScore = score;
            bestA = a;
        }
    }
    if (bestA < 0)
        return best;
    best.from = in + bestA * kHop;
    best.to = in + (bestA + shift) * kHop;
    best.score = std::clamp(bestScore, 0.0, 1.0);
    return best;
}

}
