// Space: Surround Reverb (a feedback delay network), Convolution Reverb
// (zero-latency partitioned convolution, built-in rooms or a file), and the
// binaural Panner - Ambisonics and Binauralizer - Ambisonics, and Doppler.
#include "audiodecoder.h"
#include "audiorack.h"

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

// ---- Surround Reverb -------------------------------------------------------------------
// Sequences mix to stereo here, so it takes stereo in and gives stereo out:
// pre-delay, early reflections, input diffusion, then eight delay lines fed
// back through a Hadamard matrix with damping in the loop.

class SurroundReverbNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            setup(rate);
            m_rate = rate;
        }
        static const double lineMs[8] = {29.7, 37.1, 41.1, 43.7, 53.3, 59.9, 67.1, 73.7};
        static const double diffuserMs[4] = {4.7, 3.6, 12.7, 9.3};
        static const double earlyMs[6] = {7.1, 11.3, 17.9, 23.3, 31.7, 41.9};
        const double size = 0.4 + e.param(u"roomSize"_s, time) / 100 * 2.6; // up to ~3x the base lines
        const double dimension = std::clamp(e.param(u"dimension"_s, time), 0.2, 4.0);
        const double decay = std::max(0.1, e.param(u"decay"_s, time) / 1000);
        const double diffusion = e.param(u"diffusion"_s, time) / 100 * 0.7;
        const double perception = e.param(u"perception"_s, time) / 100;
        const double location = e.param(u"location"_s, time) / 100;
        const double lowK = std::exp(-2 * M_PI * std::clamp(e.param(u"lowPass"_s, time), 200.0, rate * 0.45) / rate);
        const double highK = std::exp(-2 * M_PI * std::clamp(e.param(u"highPass"_s, time), 10.0, 2000.0) / rate);
        m_dry.set(e.param(u"dry"_s, time) / 100);
        m_wet.set(e.param(u"wet"_s, time) / 100);
        m_width.set(e.param(u"width"_s, time) / 100);
        m_preDelay.set(std::max(1.0, e.param(u"preDelay"_s, time) * 0.001 * rate));
        double length[8], gain[8];
        for (int l = 0; l < 8; ++l) {
            // Dimension stretches the later lines against the earlier ones.
            const double stretch = std::pow(dimension, (l / 7.0 - 0.5) * 0.8);
            length[l] = std::min(lineMs[l] * 0.001 * rate * size * stretch, double(m_lines[l].length - 4));
            gain[l] = std::pow(10.0, -3 * length[l] / (decay * rate));
        }
        const double k = std::exp(-1.0 / (0.01 * rate)), glide = std::exp(-1.0 / (0.05 * rate));
        for (int i = 0; i < frames; ++i) {
            const double dry = m_dry.next(k), wetGain = m_wet.next(k), width = m_width.next(k);
            const float l = samples[i * 2], r = samples[i * 2 + 1];
            m_pre.write(l, r);
            const double pre = m_preDelay.next(glide);
            double in[2] = {m_pre.read(0, pre), m_pre.read(1, pre)};
            m_pre.advance();
            // Early reflections off the walls, leaning toward the location.
            double early[2] = {0, 0};
            for (int t = 0; t < 6; ++t) {
                const double d = pre + earlyMs[t] * 0.001 * rate * size;
                const double g = perception * 0.5 * (t % 2 ? 0.8 : 1.0) / (1 + t * 0.4);
                early[0] += m_pre.read(t % 2, d) * g * (1 - location);
                early[1] += m_pre.read(1 - t % 2, d) * g * (1 + location);
            }
            // High pass on what goes in, then diffusion.
            double mono[2];
            for (int c = 0; c < 2; ++c) {
                m_high[c] = in[c] + (m_high[c] - in[c]) * highK;
                double x = in[c] - m_high[c];
                for (int a = 0; a < 2; ++a) {
                    DelayLine &ap = m_diffusers[c * 2 + a];
                    const double delayed = ap.read(c, diffuserMs[c * 2 + a] * 0.001 * rate);
                    const double v = x + delayed * diffusion;
                    ap.write(float(v), float(v));
                    ap.advance();
                    x = delayed - v * diffusion;
                }
                mono[c] = x;
            }
            // The network: read, damp, mix (Hadamard), feed back.
            double out[8];
            for (int n = 0; n < 8; ++n) {
                const double y = m_lines[n].read(0, length[n]);
                m_damp[n] = y + (m_damp[n] - y) * lowK;
                out[n] = m_damp[n] * gain[n];
            }
            double mixed[8];
            for (int n = 0; n < 8; ++n)
                mixed[n] = out[n];
            for (int span = 1; span < 8; span *= 2)
                for (int a = 0; a < 8; a += span * 2)
                    for (int b = a; b < a + span; ++b) {
                        const double x = mixed[b], y = mixed[b + span];
                        mixed[b] = x + y;
                        mixed[b + span] = x - y;
                    }
            for (int n = 0; n < 8; ++n) {
                const double feed = mixed[n] * 0.35355339059327373 + mono[n % 2] * 0.5;
                m_lines[n].write(float(feed), 0.0f);
                m_lines[n].advance();
            }
            double tail[2] = {0, 0};
            for (int n = 0; n < 8; ++n)
                tail[n % 2] += (n & 2 ? -out[n] : out[n]) * 0.5;
            const double mid = (tail[0] + tail[1]) / 2, side = (tail[0] - tail[1]) / 2 * width;
            samples[i * 2] = float(l * dry + (mid + side + early[0]) * wetGain);
            samples[i * 2 + 1] = float(r * dry + (mid - side + early[1]) * wetGain);
        }
    }
    // On a 5.1 bus: a front room fed by L, R and the center, a rear room by
    // the surrounds (each hearing a little of the other), the center taking
    // the front's tail; the LFE stays dry.
    bool wide() const override { return true; }
    void processWide(const Effect &e, double time, float *samples, int frames, int channels, int rate) override
    {
        if (channels < 6) {
            std::vector<float> pair(size_t(frames) * 2);
            for (int i = 0; i < frames; ++i) {
                pair[size_t(i) * 2] = samples[size_t(i) * channels];
                pair[size_t(i) * 2 + 1] = samples[size_t(i) * channels + std::min(1, channels - 1)];
            }
            process(e, time, pair.data(), frames, rate);
            for (int i = 0; i < frames; ++i) {
                samples[size_t(i) * channels] = pair[size_t(i) * 2];
                if (channels > 1)
                    samples[size_t(i) * channels + 1] = pair[size_t(i) * 2 + 1];
            }
            return;
        }
        if (!m_front) {
            m_front = std::make_unique<SurroundReverbNode>();
            m_rear = std::make_unique<SurroundReverbNode>();
        }
        Effect wetOnly = e;
        wetOnly.params[u"dry"_s] = Param{0, {}};
        const double dry = e.param(u"dry"_s, time) / 100;
        std::vector<float> front(size_t(frames) * 2), rear(size_t(frames) * 2);
        for (int i = 0; i < frames; ++i) {
            const float *s = samples + size_t(i) * channels;
            front[size_t(i) * 2] = s[0] + 0.7071f * s[2] + 0.3f * s[4];
            front[size_t(i) * 2 + 1] = s[1] + 0.7071f * s[2] + 0.3f * s[5];
            rear[size_t(i) * 2] = s[4] + 0.5f * s[0];
            rear[size_t(i) * 2 + 1] = s[5] + 0.5f * s[1];
        }
        m_front->process(wetOnly, time, front.data(), frames, rate);
        m_rear->process(wetOnly, time, rear.data(), frames, rate);
        for (int i = 0; i < frames; ++i) {
            float *s = samples + size_t(i) * channels;
            const float fl = front[size_t(i) * 2], fr = front[size_t(i) * 2 + 1];
            s[0] = float(s[0] * dry) + fl;
            s[1] = float(s[1] * dry) + fr;
            s[2] = float(s[2] * dry) + 0.5f * (fl + fr) * 0.7071f;
            s[4] = float(s[4] * dry) + rear[size_t(i) * 2];
            s[5] = float(s[5] * dry) + rear[size_t(i) * 2 + 1];
        }
    }
    void reset() override
    {
        if (m_front) {
            m_front->reset();
            m_rear->reset();
        }
        m_pre.clear();
        for (DelayLine &l : m_lines)
            l.clear();
        for (DelayLine &d : m_diffusers)
            d.clear();
        m_damp = {};
        m_high = {};
        for (Smoothed *s : {&m_dry, &m_wet, &m_width, &m_preDelay})
            s->reset();
    }

private:
    void setup(int rate)
    {
        m_pre.resize(size_t(rate * 0.45));
        for (DelayLine &l : m_lines)
            l.resize(size_t(rate * 0.3));
        for (DelayLine &d : m_diffusers)
            d.resize(size_t(rate * 0.02));
    }
    int m_rate = 0;
    DelayLine m_pre, m_lines[8], m_diffusers[4];
    std::array<double, 8> m_damp{};
    std::array<double, 2> m_high{};
    Smoothed m_dry, m_wet, m_width, m_preDelay;
    std::unique_ptr<SurroundReverbNode> m_front, m_rear; // the 5.1 rooms
};

// ---- Convolution Reverb ----------------------------------------------------------------
// The impulse runs through three stages so the wet signal has no latency:
// its first 64 taps directly, the rest of its first 1024 samples in 64-sample
// partitions, and everything after in 1024-sample partitions. A stage with
// block B answers B samples late, which is exactly where its slice of the
// impulse starts (Gardner's trick).

struct Impulse {
    double decay;   // RT60 in seconds
    double bright;  // where the tail's high end starts, Hz
    double early;   // early reflection spacing, ms
    double density; // how many early reflections
};
const Impulse kImpulses[6] = {
    {0.45, 9000, 3, 10}, // Small Room
    {0.9, 8000, 5, 12},  // Medium Room
    {1.6, 7000, 9, 14},  // Large Room
    {2.4, 6000, 14, 16}, // Concert Hall
    {4.0, 4500, 21, 18}, // Cathedral
    {1.8, 12000, 0.7, 40}, // Plate
};
constexpr int kCustomImpulse = 6;
constexpr double kMaxImpulseSeconds = 6;

// An impulse file, decoded once to stereo at the mix rate and kept.
struct ImpulseFile {
    std::vector<float> samples[2];
};
std::shared_ptr<const ImpulseFile> impulseFile(const QString &path, int rate)
{
    static QMutex mutex;
    static QHash<QString, std::shared_ptr<const ImpulseFile>> cache;
    QMutexLocker lock(&mutex);
    const QString key = path + '@' + QString::number(rate);
    if (const auto it = cache.find(key); it != cache.end())
        return *it;
    auto file = std::make_shared<ImpulseFile>();
    AudioDecoder decoder(path, rate);
    if (decoder.isOpen()) {
        const int most = int(kMaxImpulseSeconds * rate), chunk = 4096;
        std::vector<float> buffer(size_t(chunk) * 2);
        for (int at = 0; at < most && !decoder.atEnd(); at += chunk) {
            decoder.read(at, chunk, buffer.data());
            for (int i = 0; i < chunk; ++i)
                for (int c = 0; c < 2; ++c)
                    file->samples[c].push_back(buffer[size_t(i) * 2 + c]);
        }
        // Trailing silence costs partitions for nothing.
        size_t end = file->samples[0].size();
        while (end > 0 && std::abs(file->samples[0][end - 1]) < 1e-5f && std::abs(file->samples[1][end - 1]) < 1e-5f)
            --end;
        for (auto &side : file->samples)
            side.resize(end);
    }
    cache.insert(key, file);
    return file;
}

// One uniformly partitioned stage (overlap-save, stereo): its output lags
// its input by exactly one block.
class PartitionedStage {
public:
    void setup(int block, int maxParts)
    {
        m_block = block;
        m_maxParts = maxParts;
        m_fft.setup(block * 2);
        const int bins = block + 1;
        for (int c = 0; c < 2; ++c) {
            m_input[c].assign(size_t(block) * 2, 0.0f);
            m_output[c].assign(size_t(block), 0.0f);
            m_parts[c].assign(size_t(maxParts) * bins, {});
            m_history[c].assign(size_t(maxParts) * bins, {});
        }
        m_work.assign(size_t(block) * 2, {});
        m_sum.assign(size_t(bins), {});
        m_used = m_fill = m_newest = 0;
    }
    // Takes taps [0, length) of `ir` for channel `c`.
    void load(int c, const float *ir, int length, float scale)
    {
        const int bins = m_block + 1;
        const int parts = std::min(m_maxParts, std::max(0, (length + m_block - 1) / m_block));
        for (int part = 0; part < parts; ++part) {
            for (int n = 0; n < m_block * 2; ++n) {
                const int at = part * m_block + n;
                m_work[size_t(n)] = n < m_block && at < length ? std::complex<float>(ir[at] * scale, 0) : 0.0f;
            }
            m_fft.forward(m_work.data());
            std::copy(m_work.begin(), m_work.begin() + bins, m_parts[c].begin() + size_t(part) * bins);
        }
        m_used = c == 0 ? parts : std::max(m_used, parts);
        // Partitions past this channel's end stay silent.
        std::fill(m_parts[c].begin() + size_t(parts) * bins, m_parts[c].end(), std::complex<float>{});
    }
    void clear()
    {
        for (int c = 0; c < 2; ++c) {
            std::fill(m_input[c].begin(), m_input[c].end(), 0.0f);
            std::fill(m_output[c].begin(), m_output[c].end(), 0.0f);
            std::fill(m_history[c].begin(), m_history[c].end(), std::complex<float>{});
        }
        m_fill = 0;
    }
    inline void run(float l, float r, float &outL, float &outR)
    {
        m_input[0][size_t(m_block + m_fill)] = l;
        m_input[1][size_t(m_block + m_fill)] = r;
        outL = m_output[0][size_t(m_fill)];
        outR = m_output[1][size_t(m_fill)];
        if (++m_fill == m_block) {
            m_fill = 0;
            convolve();
        }
    }

private:
    void convolve()
    {
        const int bins = m_block + 1, size = m_block * 2;
        const float scale = 1.0f / size;
        m_newest = (m_newest + 1) % m_maxParts;
        for (int c = 0; c < 2; ++c) {
            if (m_used == 0) {
                std::fill(m_output[c].begin(), m_output[c].end(), 0.0f);
                continue;
            }
            for (int n = 0; n < size; ++n)
                m_work[size_t(n)] = {m_input[c][size_t(n)], 0.0f};
            m_fft.forward(m_work.data());
            std::copy(m_work.begin(), m_work.begin() + bins, m_history[c].begin() + size_t(m_newest) * bins);
            std::fill(m_sum.begin(), m_sum.end(), std::complex<float>{});
            for (int part = 0; part < m_used; ++part) {
                const int slot = (m_newest - part + m_maxParts) % m_maxParts;
                const std::complex<float> *x = m_history[c].data() + size_t(slot) * bins;
                const std::complex<float> *h = m_parts[c].data() + size_t(part) * bins;
                for (int b = 0; b < bins; ++b)
                    m_sum[size_t(b)] += x[b] * h[b];
            }
            for (int b = 0; b < bins; ++b)
                m_work[size_t(b)] = m_sum[size_t(b)];
            for (int b = 1; b < m_block; ++b)
                m_work[size_t(size - b)] = std::conj(m_sum[size_t(b)]);
            m_fft.inverse(m_work.data());
            for (int n = 0; n < m_block; ++n)
                m_output[c][size_t(n)] = m_work[size_t(m_block + n)].real() * scale;
            std::copy(m_input[c].begin() + m_block, m_input[c].end(), m_input[c].begin());
        }
    }

    int m_block = 0, m_maxParts = 1, m_used = 0, m_fill = 0, m_newest = 0;
    Fft m_fft;
    std::vector<float> m_input[2], m_output[2];
    std::vector<std::complex<float>> m_parts[2], m_history[2], m_work, m_sum;
};

class ConvolutionNode : public AudioNode {
public:
    static constexpr int kHead = 64, kSmall = 64, kLarge = 1024;

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            m_small.setup(kSmall, (kLarge - kHead) / kSmall);
            m_large.setup(kLarge, int(std::ceil(kMaxImpulseSeconds * rate / kLarge)) + 1);
            for (auto &ir : m_ir)
                ir.assign(size_t(kMaxImpulseSeconds * rate) + kLarge, 0.0f);
            m_rate = rate;
            m_designed[0] = NAN;
        }
        static const QString keys[5] = {u"impulse"_s, u"roomSize"_s, u"dampLow"_s, u"dampHigh"_s, u"preDelay"_s};
        double now[5];
        // Designing takes milliseconds: a new impulse at once, but a
        // keyframed room size or damping only in steps you'd hear (2 %,
        // 2 points, 1 ms), at most ten times a second.
        static const double steps[5] = {0.5, 2, 2, 2, 1};
        bool changed = false, now0Changed = false;
        for (int i = 0; i < 5; ++i) {
            now[i] = e.param(keys[i], time);
            if (std::isnan(m_designed[i]) || std::abs(now[i] - m_designed[i]) >= steps[i] || (now[i] != m_designed[i] && m_sinceDesign >= rate / 2))
                changed = true;
        }
        now0Changed = std::isnan(m_designed[0]) || now[0] != m_designed[0];
        const QString file = int(now[0]) == kCustomImpulse ? e.strings.value(u"impulseFile"_s).toString() : QString();
        if (now0Changed || file != m_file || (changed && m_sinceDesign >= rate / 10)) {
            m_file = file;
            makeImpulse(now, rate);
            std::copy(now, now + 5, m_designed);
            m_sinceDesign = 0;
        }
        m_sinceDesign += frames;
        m_mix.set(e.param(u"mix"_s, time) / 100);
        m_width.set(e.param(u"width"_s, time) / 100);
        m_gain.set(dbToGain(e.param(u"gain"_s, time)));
        const double k = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            const float l = samples[i * 2], r = samples[i * 2 + 1];
            // The head, directly.
            m_recent[0][size_t(m_recentAt)] = l;
            m_recent[1][size_t(m_recentAt)] = r;
            double wet[2] = {0, 0};
            for (int c = 0; c < 2; ++c) {
                const float *h = m_headTaps[c].data(), *x = m_recent[c].data();
                double sum = 0;
                for (int t = 0; t < m_headLength; ++t)
                    sum += h[t] * x[(m_recentAt - t) & (kHead - 1)];
                wet[c] = sum;
            }
            m_recentAt = (m_recentAt + 1) & (kHead - 1);
            float sl, sr, ll, lr;
            m_small.run(l, r, sl, sr);
            m_large.run(l, r, ll, lr);
            wet[0] += sl + ll;
            wet[1] += sr + lr;
            const double mix = m_mix.next(k), width = m_width.next(k), gain = m_gain.next(k);
            const double mid = (wet[0] + wet[1]) / 2, side = (wet[0] - wet[1]) / 2 * width;
            samples[i * 2] = float(l * (1 - mix) + (mid + side) * gain * mix);
            samples[i * 2 + 1] = float(r * (1 - mix) + (mid - side) * gain * mix);
        }
    }
    void reset() override
    {
        m_small.clear();
        m_large.clear();
        for (auto &side : m_recent)
            side.fill(0);
        m_mix.reset(); m_width.reset(); m_gain.reset();
    }

private:
    // Builds the stereo impulse (a built-in room, or the file stretched by
    // Room Size), shapes it with the damping and pre-delay, and splits it
    // across the three stages.
    void makeImpulse(const double *p, int rate)
    {
        const double scale = std::clamp(p[1], 25.0, 200.0) / 100;
        const double dampLow = p[2] / 100, dampHigh = p[3] / 100;
        const int offset = int(std::max(0.0, p[4]) * 0.001 * rate);
        const int room = int(m_ir[0].size()) - kLarge - offset;
        const std::shared_ptr<const ImpulseFile> loaded = m_file.isEmpty() ? nullptr : impulseFile(m_file, rate);
        const bool fromFile = loaded && !loaded->samples[0].empty();
        int length = 0;
        float norm[2] = {1, 1};
        for (int c = 0; c < 2; ++c) {
            std::vector<float> &ir = m_ir[c];
            std::fill(ir.begin(), ir.end(), 0.0f);
            if (fromFile) {
                // Room Size stretches the recorded room, read with linear steps.
                const std::vector<float> &source = loaded->samples[c];
                length = std::min(room, int(double(source.size()) * scale));
                double lp = 0, hp = 0;
                const double lk = std::exp(-2 * M_PI * std::max(500.0, 20000 * (1 - dampHigh * 0.9)) / rate);
                const double hk = std::exp(-2 * M_PI * (20 + dampLow * 400) / rate);
                for (int n = 0; n < length; ++n) {
                    const double at = n / scale;
                    const size_t a = std::min(source.size() - 1, size_t(at)), b = std::min(source.size() - 1, a + 1);
                    const double v = source[a] + (source[b] - source[a]) * (at - double(a));
                    lp = v + (lp - v) * lk;
                    hp = lp + (hp - lp) * hk;
                    ir[size_t(offset + n)] = float(lp - hp);
                }
                continue;
            }
            // A custom impulse with no file to read plays the Medium Room.
            const int kind = int(p[0]) == kCustomImpulse ? 1 : std::clamp(int(p[0]), 0, 5);
            const Impulse &imp = kImpulses[kind];
            const bool plate = kind == 5;
            const double decay = imp.decay * scale;
            length = std::min(room, int(std::min(kMaxImpulseSeconds, decay * 1.1 + 0.05) * rate));
            quint32 seed = 0x9e3779b9u * quint32(c + 1) + quint32(p[0]) * 7919u;
            auto noise = [&seed] {
                seed = seed * 1664525u + 1013904223u;
                return (double(seed >> 8) / double(1u << 24)) * 2 - 1;
            };
            // The diffuse tail: octave bands of noise, each dying at its own
            // rate (air and walls take the highs sooner, more so with HF
            // damping), summed. Unlike one filter sweeping down over the
            // tail, the bands keep their colour and the decay stays smooth.
            static const double centres[9] = {63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
            std::vector<double> tail(size_t(length), 0.0);
            for (const double fc : centres) {
                if (fc > rate * 0.45)
                    break;
                const double over = fc / std::max(500.0, imp.bright * (1 - dampHigh * 0.8));
                const double bandDecay = decay / (1 + over * over * (1 + dampHigh * 3)) * (fc < 200 ? 1.0 + 0.15 * (1 - dampLow) : 1.0);
                // RBJ band pass, an octave wide, peak gain 1.
                const double w0 = 2 * M_PI * fc / rate, alpha = std::sin(w0) * std::sinh(std::log(2.0) / 2 * 1.0 * w0 / std::sin(w0));
                const double a0 = 1 + alpha, b0 = alpha / a0, a1 = -2 * std::cos(w0) / a0, a2 = (1 - alpha) / a0;
                double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
                const double fall = std::exp(-6.907755 / (bandDecay * rate));
                double envelope = 1;
                for (int n = 0; n < length; ++n) {
                    const double x = noise();
                    const double y = b0 * x - b0 * x2 - a1 * y1 - a2 * y2;
                    x2 = x1; x1 = x; y2 = y1; y1 = y;
                    tail[size_t(n)] += y * envelope;
                    envelope *= fall;
                }
            }
            // Echo density builds up: sparse at first, diffuse by the mixing
            // time (a plate is dense almost at once).
            const double build = plate ? 0.002 : 0.012 * std::sqrt(scale) * (imp.early / 9);
            double lp = 0, hp = 0, energy = 0;
            const double hk = std::exp(-2 * M_PI * (20 + dampLow * 400) / rate);
            for (int n = 0; n < length; ++n) {
                const double t = double(n) / rate;
                lp = tail[size_t(n)] * (1 - std::exp(-t / build) * 0.9);
                hp = lp + (hp - lp) * hk;
                const double v = lp - hp;
                ir[size_t(offset + n)] = float(v);
                energy += v * v;
            }
            // Early reflections: an image-source shoebox (sides 1 : 1.4 : 1.9,
            // sized by Sabine from the decay, absorption 0.3), heard by two
            // ears 17 cm apart from a source off-centre; up to third order,
            // each tap 1/distance and the wall's reflection per bounce.
            if (!plate) {
                const double ra = 1.0, rb = 1.4, rc = 1.9, absorb = 0.3;
                const double unit = imp.decay * 2 * (ra * rb + rb * rc + rc * ra) * absorb / (0.161 * ra * rb * rc) * scale;
                const double L[3] = {ra * unit, rb * unit, rc * unit};
                const double src[3] = {L[0] * 0.3, L[1] * 0.62, L[2] * 0.35};
                const double ear[3] = {L[0] * 0.55 + (c == 0 ? -0.085 : 0.085), L[1] * 0.4, L[2] * 0.6};
                const double reflect = std::sqrt(1 - absorb);
                const double direct = std::hypot(std::hypot(src[0] - ear[0], src[1] - ear[1]), src[2] - ear[2]);
                double erEnergy = 0;
                std::vector<std::pair<double, double>> taps; // delay s, amplitude
                for (int i = -3; i <= 3; ++i)
                    for (int j = -3; j <= 3; ++j)
                        for (int k = -3; k <= 3; ++k) {
                            const int order = std::abs(i) + std::abs(j) + std::abs(k);
                            if (order == 0 || order > 3)
                                continue;
                            double d2 = 0;
                            const int m[3] = {i, j, k};
                            for (int axis = 0; axis < 3; ++axis) {
                                // Mirror images: even m keep the source side, odd m flip it.
                                const double pos = (m[axis] % 2 == 0) ? m[axis] * L[axis] + src[axis] : (m[axis] + 1) * L[axis] - src[axis];
                                d2 += (pos - ear[axis]) * (pos - ear[axis]);
                            }
                            const double d = std::sqrt(d2);
                            const double delay = (d - direct) / 343.0; // after the direct sound
                            if (delay <= 0 || delay > 0.12)
                                continue;
                            const double amp = std::pow(reflect, order) * direct / d;
                            taps.push_back({delay, amp});
                            erEnergy += amp * amp;
                        }
                // The reflections carry about a third of the tail's energy.
                const double erGain = std::sqrt(energy * 0.35 / std::max(erEnergy, 1e-12));
                for (const auto &[delay, amp] : taps) {
                    // Fractional delay: shared between the two nearest samples.
                    const double at = delay * rate;
                    const int n = int(at);
                    const double f = at - n;
                    if (n + 1 < length) {
                        ir[size_t(offset + n)] += float(amp * erGain * (1 - f));
                        ir[size_t(offset + n + 1)] += float(amp * erGain * f);
                    }
                }
                energy *= 1.35;
            }
            norm[c] = float(0.35 / std::sqrt(std::max(energy, 1e-9)) * std::sqrt(decay));
        }
        if (fromFile) {
            // A recorded room comes in at its own level: bring its energy to
            // about that of a built-in one, the same on both sides.
            double energy = 0;
            for (const auto &ir : m_ir)
                for (float v : ir)
                    energy += double(v) * v;
            norm[0] = norm[1] = float(0.35 / std::sqrt(std::max(energy / 2, 1e-9)));
        }
        const int total = offset + length;
        for (int c = 0; c < 2; ++c) {
            const float *ir = m_ir[c].data();
            m_headLength = std::min(kHead, total);
            for (int t = 0; t < kHead; ++t)
                m_headTaps[c][size_t(t)] = t < total ? ir[t] * norm[c] : 0.0f;
            m_small.load(c, ir + kHead, std::min(total, kLarge) - kHead, norm[c]);
            m_large.load(c, ir + kLarge, total - kLarge, norm[c]);
        }
    }

    int m_rate = 0, m_headLength = 0, m_recentAt = 0;
    PartitionedStage m_small, m_large;
    std::array<std::array<float, kHead>, 2> m_headTaps{}, m_recent{};
    std::vector<float> m_ir[2];
    QString m_file;
    double m_designed[5] = {NAN, NAN, NAN, NAN, NAN};
    qint64 m_sinceDesign = 0; // samples since the impulse was last designed
    Smoothed m_mix, m_width, m_gain;
};

// ---- Panner - Ambisonics and Binauralizer - Ambisonics ---------------------------------
// Sequences mix to stereo, so there is no four-channel ambisonic track to
// pan into or decode. Both place the clip's two channels as sources around
// the listener and render them for headphones with a spherical head
// (Brown and Duda): a delay for the time between the ears, a one-pole
// head shadow, and a pinna notch and back-of-head shelf per source.
// Panner sets where the pair sits; Binauralizer turns the whole field
// (two speakers at ±30°) by Pan, Tilt and Roll.

class BinauralNode : public AudioNode {
public:
    explicit BinauralNode(bool rotate) : m_rotate(rotate) {}
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            m_line.resize(size_t(rate * 0.002) + 8);
            m_rate = rate;
        }
        if (m_rotate) {
            m_a.set(e.param(u"pan"_s, time));
            m_b.set(e.param(u"tilt"_s, time));
            m_c.set(e.param(u"roll"_s, time));
        } else {
            m_a.set(e.param(u"pan"_s, time));
            m_b.set(e.param(u"elevation"_s, time));
            m_c.set(e.param(u"spread"_s, time));
        }
        const double glide = SmoothFilter::glide(32, rate);
        for (int start = 0; start < frames; start += 32) {
            place(m_a.next(glide), m_b.next(glide), m_c.next(glide), rate);
            const int end = std::min(frames, start + 32);
            for (int i = start; i < end; ++i) {
                float source[2] = {samples[i * 2], samples[i * 2 + 1]};
                for (int s = 0; s < 2; ++s)
                    for (SmoothFilter &f : m_pinna[s])
                        source[s] = f.filter.run(source[s], 0);
                m_line.write(source[0], source[1]);
                double ear[2] = {0, 0};
                for (int s = 0; s < 2; ++s)
                    for (int side = 0; side < 2; ++side) {
                        const double delayed = m_line.read(s, m_delay[s][side].next(m_delayGlide));
                        ear[side] += m_shadow[s][side].run(float(delayed), 0);
                    }
                m_line.advance();
                samples[i * 2] = float(ear[0] * 0.7071);
                samples[i * 2 + 1] = float(ear[1] * 0.7071);
            }
        }
    }
    // With an ambisonic bus (first order, ACN channel order W, Y, Z, X with
    // SN3D weights, as Premiere's ambisonic tracks): Panner encodes the
    // clip's pair into it; Binauralizer turns the field by Pan, Tilt and
    // Roll and decodes it for headphones on the first two channels, through
    // eight virtual speakers at the corners of a cube, each heard through
    // the same spherical head.
    bool wide() const override { return true; }
    void processWide(const Effect &e, double time, float *samples, int frames, int channels, int rate) override
    {
        if (channels < 4) {
            std::vector<float> pair(size_t(frames) * 2);
            for (int i = 0; i < frames; ++i) {
                pair[size_t(i) * 2] = samples[size_t(i) * channels];
                pair[size_t(i) * 2 + 1] = samples[size_t(i) * channels + std::min(1, channels - 1)];
            }
            process(e, time, pair.data(), frames, rate);
            for (int i = 0; i < frames; ++i) {
                samples[size_t(i) * channels] = pair[size_t(i) * 2];
                if (channels > 1)
                    samples[size_t(i) * channels + 1] = pair[size_t(i) * 2 + 1];
            }
            return;
        }
        if (!m_rotate) {
            // Encode: each side of the pair a point source, Spread apart.
            const double el = std::clamp(e.param(u"elevation"_s, time), -90.0, 90.0) * M_PI / 180;
            const double pan = e.param(u"pan"_s, time), spread = e.param(u"spread"_s, time);
            double g[2][4];
            for (int s = 0; s < 2; ++s) {
                const double az = (pan + (s == 0 ? spread / 2 : -spread / 2)) * M_PI / 180;
                g[s][0] = 1;
                g[s][1] = std::sin(az) * std::cos(el);
                g[s][2] = std::sin(el);
                g[s][3] = std::cos(az) * std::cos(el);
            }
            for (int i = 0; i < frames; ++i) {
                float *x = samples + size_t(i) * channels;
                const double l = x[0] * 0.7071, r = x[1] * 0.7071;
                for (int c = 0; c < 4; ++c)
                    x[c] = float(l * g[0][c] + r * g[1][c]);
            }
            return;
        }
        if (m_speakerRate != rate)
            setUpSpeakers(rate);
        // The field's turn: roll about x, tilt about y, pan about z.
        const double roll = e.param(u"roll"_s, time) * M_PI / 180, tilt = e.param(u"tilt"_s, time) * M_PI / 180,
                     pan = e.param(u"pan"_s, time) * M_PI / 180;
        const double cr = std::cos(roll), sr = std::sin(roll), ct = std::cos(tilt), st = std::sin(tilt), cp = std::cos(pan), sp = std::sin(pan);
        for (int i = 0; i < frames; ++i) {
            float *x = samples + size_t(i) * channels;
            const double w = x[0];
            double vx = x[3], vy = x[1], vz = x[2];
            double y1 = vy * cr - vz * sr, z1 = vy * sr + vz * cr;
            double x2 = vx * ct - z1 * st, z2 = vx * st + z1 * ct;
            vx = x2 * cp - y1 * sp;
            vy = x2 * sp + y1 * cp;
            vz = z2;
            double ear[2] = {0, 0};
            for (int k = 0; k < 8; ++k) {
                Speaker &s = m_speakers[size_t(k)];
                const double feed = (w + 3 * (vx * s.dir[0] + vy * s.dir[1] + vz * s.dir[2])) / 8;
                float v = float(feed);
                for (Biquad &p : s.pinna)
                    v = p.run(v, 0);
                s.line[s.index] = v;
                for (int side = 0; side < 2; ++side) {
                    const double at = double(s.index) - s.delay[side];
                    const size_t n = s.line.size();
                    const double wrapped = at < 0 ? at + double(n) : at;
                    const size_t a = size_t(wrapped) % n, b = (a + n - 1) % n;
                    const double f = wrapped - std::floor(wrapped);
                    const double delayed = s.line[a] * (1 - f) + s.line[b] * f;
                    ear[side] += s.shadow[side].run(float(delayed), 0);
                }
                s.index = (s.index + 1) % s.line.size();
            }
            x[0] = float(ear[0] * 1.4);
            x[1] = float(ear[1] * 1.4);
            for (int c = 2; c < channels; ++c)
                x[c] = 0;
        }
    }
    void reset() override
    {
        for (Speaker &s : m_speakers) {
            std::fill(s.line.begin(), s.line.end(), 0.0f);
            for (Biquad &b : s.shadow)
                b.clear();
            for (Biquad &b : s.pinna)
                b.clear();
        }
        m_line.clear();
        for (int s = 0; s < 2; ++s) {
            for (SmoothFilter &f : m_pinna[s])
                f.reset();
            for (int side = 0; side < 2; ++side) {
                m_shadow[s][side].clear();
                m_delay[s][side].reset();
            }
        }
        m_a.reset(); m_b.reset(); m_c.reset();
    }

private:
    // Works out each source's direction, then its filters and delays.
    void place(double a, double b, double c, int rate)
    {
        double dir[2][3];
        if (m_rotate) {
            // Speakers at ±30°, turned by roll (x), tilt (y), then pan (z).
            const double roll = c * M_PI / 180, tilt = b * M_PI / 180, pan = a * M_PI / 180;
            for (int s = 0; s < 2; ++s) {
                const double az = (s == 0 ? 30 : -30) * M_PI / 180;
                double x = std::cos(az), y = std::sin(az), z = 0;
                double y1 = y * std::cos(roll) - z * std::sin(roll), z1 = y * std::sin(roll) + z * std::cos(roll);
                double x2 = x * std::cos(tilt) - z1 * std::sin(tilt), z2 = x * std::sin(tilt) + z1 * std::cos(tilt);
                dir[s][0] = x2 * std::cos(pan) - y1 * std::sin(pan);
                dir[s][1] = x2 * std::sin(pan) + y1 * std::cos(pan);
                dir[s][2] = z2;
            }
        } else {
            const double el = std::clamp(b, -90.0, 90.0) * M_PI / 180;
            for (int s = 0; s < 2; ++s) {
                const double az = (a + (s == 0 ? c / 2 : -c / 2)) * M_PI / 180;
                dir[s][0] = std::cos(el) * std::cos(az);
                dir[s][1] = std::cos(el) * std::sin(az);
                dir[s][2] = std::sin(el);
            }
        }
        constexpr double radius = 0.0875, sound = 343;
        const double w0 = sound / radius;
        m_delayGlide = std::exp(-1.0 / (0.005 * rate));
        for (int s = 0; s < 2; ++s) {
            for (int side = 0; side < 2; ++side) {
                // Angle from this ear's axis (left ear +y, right ear -y).
                const double cosine = std::clamp(side == 0 ? dir[s][1] : -dir[s][1], -1.0, 1.0);
                const double angle = std::acos(cosine);
                const double tau = angle < M_PI / 2 ? -radius / sound * cosine : radius / sound * (angle - M_PI / 2);
                m_delay[s][side].set((tau + radius / sound) * rate + 1);
                // Brown-Duda head shadow, through the bilinear transform.
                const double alpha = 1.05 + 0.95 * std::cos(std::min(angle * 180 / M_PI / 150, 1.0) * M_PI);
                const double k = 2.0 * rate / (2 * w0);
                Biquad &f = m_shadow[s][side];
                const double a0 = 1 + k;
                f.b0 = (1 + alpha * k) / a0;
                f.b1 = (1 - alpha * k) / a0;
                f.b2 = 0;
                f.a1 = (1 - k) / a0;
                f.a2 = 0;
            }
            // Pinna: a notch that climbs with elevation, and highs that
            // fall away behind the head.
            const double elevation = std::asin(std::clamp(dir[s][2], -1.0, 1.0)) * 180 / M_PI;
            m_pinna[s][0].set(Peak, 8000 + elevation * 40, -8 * (1 - std::abs(elevation) / 180), 2.5);
            m_pinna[s][1].set(HighShelf, 4000, dir[s][0] < 0 ? 5 * dir[s][0] : 0, 0.707);
            for (SmoothFilter &f : m_pinna[s])
                f.step(0.5, rate);
        }
    }

    // The decoder's virtual speakers: fixed directions, so fixed filters.
    struct Speaker {
        double dir[3];
        std::vector<float> line;
        size_t index = 0;
        double delay[2];
        Biquad shadow[2], pinna[2];
    };
    void setUpSpeakers(int rate)
    {
        m_speakerRate = rate;
        m_speakers.clear();
        constexpr double radius = 0.0875, sound = 343;
        const double w0 = sound / radius;
        const double el = std::atan(1 / std::sqrt(2.0));
        for (int k = 0; k < 8; ++k) {
            Speaker s;
            const double az = (45 + 90 * (k % 4)) * M_PI / 180, e = k < 4 ? el : -el;
            s.dir[0] = std::cos(e) * std::cos(az);
            s.dir[1] = std::cos(e) * std::sin(az);
            s.dir[2] = std::sin(e);
            s.line.assign(size_t(rate * 0.002) + 8, 0.0f);
            for (int side = 0; side < 2; ++side) {
                const double cosine = std::clamp(side == 0 ? s.dir[1] : -s.dir[1], -1.0, 1.0);
                const double angle = std::acos(cosine);
                const double tau = angle < M_PI / 2 ? -radius / sound * cosine : radius / sound * (angle - M_PI / 2);
                s.delay[side] = (tau + radius / sound) * rate + 1;
                const double alpha = 1.05 + 0.95 * std::cos(std::min(angle * 180 / M_PI / 150, 1.0) * M_PI);
                const double k2 = 2.0 * rate / (2 * w0), a0 = 1 + k2;
                Biquad &f = s.shadow[side];
                f.b0 = (1 + alpha * k2) / a0;
                f.b1 = (1 - alpha * k2) / a0;
                f.b2 = 0;
                f.a1 = (1 - k2) / a0;
                f.a2 = 0;
            }
            const double elevation = e * 180 / M_PI;
            s.pinna[0].design(Peak, 8000 + elevation * 40, -8 * (1 - std::abs(elevation) / 180), 2.5, rate);
            s.pinna[1].design(HighShelf, 4000, s.dir[0] < 0 ? 5 * s.dir[0] : 0, 0.707, rate);
            m_speakers.push_back(std::move(s));
        }
    }
    std::vector<Speaker> m_speakers;
    int m_speakerRate = 0;

    bool m_rotate;
    int m_rate = 0;
    DelayLine m_line;
    Smoothed m_a, m_b, m_c, m_delay[2][2];
    double m_delayGlide = 0.99;
    Biquad m_shadow[2][2];
    SmoothFilter m_pinna[2][2];
};

// ---- Upmix to 5.1 -------------------------------------------------------------------------
// A passive matrix, as the old surround decoders did: the center hears
// what the two sides share (taking that much out of them, so it isn't
// doubled), the surrounds what differs (delayed 12 and 15 ms, low-passed
// at 7 kHz and opposite in sign, so they open the room without pulling
// the front image back), the LFE the lows under 120 Hz. On a bus of fewer
// than six channels it does nothing.
class UpmixNode : public AudioNode {
public:
    void process(const Effect &, double, float *, int, int) override {}
    bool wide() const override { return true; }
    void processWide(const Effect &e, double time, float *samples, int frames, int channels, int rate) override
    {
        if (channels < 6)
            return;
        if (rate != m_rate) {
            m_rate = rate;
            m_delay.resize(size_t(rate * 0.02) + 4);
            m_delay.clear();
            for (auto &f : m_surroundLp)
                f.design(LowPass, 7000, 0, M_SQRT1_2, rate);
            m_lfe.design(120, rate);
        }
        const double center = std::clamp(e.param(u"center"_s, time) / 100, 0.0, 1.0);
        const double surround = dbToGain(e.param(u"surround"_s, time));
        const double lfe = e.param(u"lfe"_s, time) <= -60 ? 0.0 : dbToGain(e.param(u"lfe"_s, time));
        const double front = std::clamp(e.param(u"front"_s, time) / 100, 0.0, 1.0);
        const int left = int(0.012 * rate), right = int(0.015 * rate);
        for (int i = 0; i < frames; ++i) {
            float *s = samples + size_t(i) * channels;
            const double l = s[0], r = s[1], mid = 0.5 * (l + r), side = 0.5 * (l - r);
            m_delay.write(float(side), float(side));
            const double ls = m_surroundLp[0].run(m_delay.read(0, left), 0);
            const double rs = m_surroundLp[1].run(m_delay.read(1, right), 0);
            m_delay.advance();
            float low, high;
            m_lfe.run(float(mid), 0, low, high);
            s[0] = float(s[0] * (1 - front) + (l - center * mid) * front);
            s[1] = float(s[1] * (1 - front) + (r - center * mid) * front);
            s[2] += float(center * mid * M_SQRT2);
            s[3] += float(low * lfe);
            s[4] += float(ls * surround);
            s[5] -= float(rs * surround);
        }
    }
    void reset() override
    {
        m_delay.clear();
        for (auto &f : m_surroundLp)
            f.clear();
        m_lfe.clear();
    }

private:
    int m_rate = 0;
    DelayLine m_delay;
    Biquad m_surroundLp[2];
    Lr4Split m_lfe;
};

// ---- Doppler -----------------------------------------------------------------------------
// A source passing the listener in a straight line: at `t` seconds it is
// sqrt(d² + (v (t - passAt))²) metres away, so what's heard left it that
// distance over the speed of sound earlier (less the closest approach's
// delay, so that moment plays undelayed). The moving delay is the pitch rise and fall;
// the level follows the inverse distance and the pan the direction.
//
// The clock is the clip's source time while it moves (playback, export),
// and the node's own count from where it started otherwise (offline
// processing, which counts from the selection's start).

class DopplerNode : public AudioNode {
public:
    static constexpr double kSound = 343.0, kLongest = 1.5;
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (m_rate != rate) {
            m_line.resize(size_t(rate * kLongest) + 8);
            m_line.clear();
            m_rate = rate;
            m_clock = time;
        }
        if (time != m_lastArg && std::abs(time - m_clock) > 0.05)
            m_clock = time;
        m_lastArg = time;
        const double speed = std::max(0.1, e.param(u"speed"_s, time)), closest = std::max(0.5, e.param(u"distance"_s, time));
        const double passAt = e.param(u"passAt"_s, time);
        const bool leftToRight = e.param(u"direction"_s, time) < 0.5;
        const double fade = std::clamp(e.param(u"attenuation"_s, time) / 100, 0.0, 1.0);
        const double width = std::clamp(e.param(u"width"_s, time) / 100, 0.0, 1.0);
        m_mix.set(std::clamp(e.param(u"mix"_s, time) / 100, 0.0, 1.0));
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const double k = std::exp(-1.0 / (0.01 * rate));
        for (int i = 0; i < frames; ++i) {
            // Heard at t, the sound left at t - P where P = r(t - P) / c:
            // a few fixed-point steps from the last sample's P (each step
            // shrinks the error by v / c).
            const double t = m_clock + double(i) / rate;
            double travel = m_travel, along = 0, r = closest;
            for (int step = 0; step < 4; ++step) {
                along = speed * (t - travel - passAt);
                r = std::hypot(closest, along);
                travel = r / kSound;
            }
            m_travel = travel;
            const double delay = std::min(travel - closest / kSound, kLongest - 0.01) * rate;
            const double gain = 1 - fade + fade * closest / r;
            // Pan by the bearing: -1 far left, +1 far right.
            const double x = (leftToRight ? 1 : -1) * along / r * width;
            const double angle = (x + 1) * M_PI / 4;
            const double gl = std::cos(angle) * M_SQRT2, gr = std::sin(angle) * M_SQRT2;
            m_line.write(samples[i * 2], samples[i * 2 + 1]);
            const double mono = 0.5 * (m_line.readCubic(0, std::max(1.0, delay)) + m_line.readCubic(1, std::max(1.0, delay)));
            const double mix = m_mix.next(k), out = m_output.next(k);
            const double wet[2] = {mono * gain * gl, mono * gain * gr};
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = float((samples[i * 2 + c] * (1 - mix) + wet[c] * mix) * out);
            m_line.advance();
        }
        m_clock += double(frames) / rate;
    }
    void reset() override
    {
        m_line.clear();
        m_mix.reset();
        m_output.reset();
        m_rate = 0;
    }

private:
    DelayLine m_line;
    Smoothed m_mix, m_output;
    double m_clock = 0, m_lastArg = -1, m_travel = 0;
    int m_rate = 0;
};

}

std::unique_ptr<AudioNode> makeSpaceNode(const QString &type)
{
    if (type == "doppler")
        return std::make_unique<DopplerNode>();
    if (type == "upmix51")
        return std::make_unique<UpmixNode>();
    if (type == "surroundReverb")
        return std::make_unique<SurroundReverbNode>();
    if (type == "convolutionReverb")
        return std::make_unique<ConvolutionNode>();
    if (type == "pannerAmbisonics")
        return std::make_unique<BinauralNode>(false);
    if (type == "binauralizer")
        return std::make_unique<BinauralNode>(true);
    return nullptr;
}
