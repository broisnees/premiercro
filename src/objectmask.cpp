#include "objectmask.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>

namespace objectmask {

namespace {

// Boykov-Kolmogorov max flow, for the graph cut: two search trees grown
// from the object (source) and background (sink) sides, reused between
// augmentations, which suits picture grids. Each node's terminal capacity
// is one signed number: positive joins it to the source, negative to the
// sink.
class MaxFlow {
public:
    explicit MaxFlow(int nodes) : m_nodes(size_t(nodes)) {}
    void terminal(int node, float toSource, float toSink) { m_nodes[size_t(node)].tr = toSource - toSink; }
    void add(int from, int to, float forward, float backward)
    {
        const int a = int(m_arcs.size());
        m_arcs.push_back({to, m_nodes[size_t(from)].first, forward});
        m_nodes[size_t(from)].first = a;
        m_arcs.push_back({from, m_nodes[size_t(to)].first, backward});
        m_nodes[size_t(to)].first = a + 1;
    }
    void run();
    // The object's side of the cut.
    bool sourceSide(int node) const { return m_nodes[size_t(node)].tree == Source; }

private:
    enum Tree : uint8_t { Free, Source, Sink };
    static constexpr int kTerminal = -2, kOrphan = -3, kNone = -1;
    struct Arc { int head, next; float cap; };
    struct Node {
        int first = -1;
        int parent = kNone; // arc to the parent, or kTerminal / kOrphan
        float tr = 0;
        Tree tree = Free;
        bool active = false;
        int time = 0, dist = 0; // origin checks, cached
    };
    void activate(int n)
    {
        if (!m_nodes[size_t(n)].active) {
            m_nodes[size_t(n)].active = true;
            m_active.push_back(n);
        }
    }
    int sister(int a) const { return a ^ 1; }
    std::vector<Node> m_nodes;
    std::vector<Arc> m_arcs;
    std::deque<int> m_active;
    std::deque<int> m_orphans;
    int m_time = 0;
};

void MaxFlow::run()
{
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        Node &n = m_nodes[i];
        if (n.tr > 0) {
            n.tree = Source;
            n.parent = kTerminal;
            n.dist = 1;
            activate(int(i));
        } else if (n.tr < 0) {
            n.tree = Sink;
            n.parent = kTerminal;
            n.dist = 1;
            activate(int(i));
        }
    }
    while (!m_active.empty()) {
        const int p = m_active.front();
        Node &np = m_nodes[size_t(p)];
        if (np.tree == Free) {
            m_active.pop_front();
            np.active = false;
            continue;
        }
        // Grow: find an arc into the other tree.
        int meet = -1; // arc from the source side to the sink side
        for (int a = np.first; a >= 0 && meet < 0; a = m_arcs[size_t(a)].next) {
            const int q = m_arcs[size_t(a)].head;
            Node &nq = m_nodes[size_t(q)];
            const float cap = np.tree == Source ? m_arcs[size_t(a)].cap : m_arcs[size_t(sister(a))].cap;
            if (cap <= 0)
                continue;
            if (nq.tree == Free) {
                nq.tree = np.tree;
                nq.parent = sister(a); // the arc from q back to p
                nq.time = np.time;
                nq.dist = np.dist + 1;
                activate(q);
            } else if (nq.tree != np.tree) {
                meet = np.tree == Source ? a : sister(a);
            } else if (nq.time <= np.time && nq.dist > np.dist) {
                // A shorter way to the terminal.
                nq.parent = sister(a);
                nq.time = np.time;
                nq.dist = np.dist + 1;
            }
        }
        if (meet < 0) {
            m_active.pop_front();
            np.active = false;
            continue;
        }
        ++m_time;
        // Augment along source ... -> u -meet-> v ... -> sink.
        const int u = m_arcs[size_t(sister(meet))].head, v = m_arcs[size_t(meet)].head;
        float bottleneck = m_arcs[size_t(meet)].cap;
        for (int n = u; m_nodes[size_t(n)].parent != kTerminal;) {
            const int a = m_nodes[size_t(n)].parent; // arc from n to its parent
            bottleneck = std::min(bottleneck, m_arcs[size_t(sister(a))].cap);
            n = m_arcs[size_t(a)].head;
            if (m_nodes[size_t(n)].parent == kTerminal)
                bottleneck = std::min(bottleneck, m_nodes[size_t(n)].tr);
        }
        if (m_nodes[size_t(u)].parent == kTerminal)
            bottleneck = std::min(bottleneck, m_nodes[size_t(u)].tr);
        for (int n = v; m_nodes[size_t(n)].parent != kTerminal;) {
            const int a = m_nodes[size_t(n)].parent;
            bottleneck = std::min(bottleneck, m_arcs[size_t(a)].cap);
            n = m_arcs[size_t(a)].head;
            if (m_nodes[size_t(n)].parent == kTerminal)
                bottleneck = std::min(bottleneck, -m_nodes[size_t(n)].tr);
        }
        if (m_nodes[size_t(v)].parent == kTerminal)
            bottleneck = std::min(bottleneck, -m_nodes[size_t(v)].tr);
        m_arcs[size_t(meet)].cap -= bottleneck;
        m_arcs[size_t(sister(meet))].cap += bottleneck;
        for (int n = u;;) {
            Node &nn = m_nodes[size_t(n)];
            if (nn.parent == kTerminal) {
                nn.tr -= bottleneck;
                if (nn.tr <= 0) {
                    nn.parent = kOrphan;
                    m_orphans.push_front(n);
                }
                break;
            }
            const int a = nn.parent;
            m_arcs[size_t(a)].cap += bottleneck;
            m_arcs[size_t(sister(a))].cap -= bottleneck;
            const int next = m_arcs[size_t(a)].head;
            if (m_arcs[size_t(sister(a))].cap <= 0) {
                nn.parent = kOrphan;
                m_orphans.push_front(n);
            }
            n = next;
        }
        for (int n = v;;) {
            Node &nn = m_nodes[size_t(n)];
            if (nn.parent == kTerminal) {
                nn.tr += bottleneck;
                if (nn.tr >= 0) {
                    nn.parent = kOrphan;
                    m_orphans.push_front(n);
                }
                break;
            }
            const int a = nn.parent;
            m_arcs[size_t(sister(a))].cap += bottleneck;
            m_arcs[size_t(a)].cap -= bottleneck;
            const int next = m_arcs[size_t(a)].head;
            if (m_arcs[size_t(a)].cap <= 0) {
                nn.parent = kOrphan;
                m_orphans.push_front(n);
            }
            n = next;
        }
        // Adopt the orphans: a new parent in the same tree that still
        // reaches the terminal, or out of the tree.
        while (!m_orphans.empty()) {
            const int o = m_orphans.front();
            m_orphans.pop_front();
            Node &no = m_nodes[size_t(o)];
            const Tree tree = no.tree;
            int bestArc = kNone, bestDist = std::numeric_limits<int>::max();
            for (int a = no.first; a >= 0; a = m_arcs[size_t(a)].next) {
                const int q = m_arcs[size_t(a)].head;
                const Node &nq = m_nodes[size_t(q)];
                const float cap = tree == Source ? m_arcs[size_t(sister(a))].cap : m_arcs[size_t(a)].cap;
                if (nq.tree != tree || cap <= 0 || nq.parent == kNone)
                    continue;
                // Walk up to see whether q's chain ends at the terminal.
                int d = 0, n = q;
                bool valid = false;
                for (;;) {
                    const Node &w = m_nodes[size_t(n)];
                    if (w.time == m_time) {
                        d += w.dist;
                        valid = true;
                        break;
                    }
                    ++d;
                    if (w.parent == kTerminal) {
                        valid = true;
                        break;
                    }
                    if (w.parent == kOrphan || w.parent == kNone)
                        break;
                    n = m_arcs[size_t(w.parent)].head;
                }
                if (!valid)
                    continue;
                if (d < bestDist) {
                    bestDist = d;
                    bestArc = a;
                }
                // Stamp the chain with its distances.
                for (n = q; m_nodes[size_t(n)].time != m_time; ) {
                    Node &w = m_nodes[size_t(n)];
                    w.time = m_time;
                    w.dist = d--;
                    if (w.parent == kTerminal)
                        break;
                    n = m_arcs[size_t(w.parent)].head;
                }
            }
            if (bestArc != kNone) {
                no.parent = bestArc;
                no.time = m_time;
                no.dist = bestDist + 1;
                continue;
            }
            // No parent: free it; its children become orphans, and neighbors
            // that could reach it become active again.
            no.tree = Free;
            no.parent = kNone;
            for (int a = no.first; a >= 0; a = m_arcs[size_t(a)].next) {
                const int q = m_arcs[size_t(a)].head;
                Node &nq = m_nodes[size_t(q)];
                if (nq.tree != tree)
                    continue;
                const float cap = tree == Source ? m_arcs[size_t(sister(a))].cap : m_arcs[size_t(a)].cap;
                if (cap > 0)
                    activate(q);
                if (nq.parent >= 0 && m_arcs[size_t(nq.parent)].head == o) {
                    nq.parent = kOrphan;
                    m_orphans.push_back(q);
                }
            }
        }
    }
}

// Whatever outside can't reach the picture's edge goes inside.
void fillHoles(std::vector<uint8_t> &inside, int w, int h)
{
    std::vector<uint8_t> reached(inside.size(), 0);
    std::vector<int> stack;
    auto seed = [&](int x, int y) {
        const size_t i = size_t(y) * w + x;
        if (!inside[i] && !reached[i]) {
            reached[i] = 1;
            stack.push_back(int(i));
        }
    };
    for (int x = 0; x < w; ++x) {
        seed(x, 0);
        seed(x, h - 1);
    }
    for (int y = 0; y < h; ++y) {
        seed(0, y);
        seed(w - 1, y);
    }
    while (!stack.empty()) {
        const int p = stack.back();
        stack.pop_back();
        const int x = p % w, y = p / w;
        for (const int q : {x > 0 ? p - 1 : -1, x < w - 1 ? p + 1 : -1, y > 0 ? p - w : -1, y < h - 1 ? p + w : -1})
            if (q >= 0 && !inside[size_t(q)] && !reached[size_t(q)]) {
                reached[size_t(q)] = 1;
                stack.push_back(q);
            }
    }
    for (size_t i = 0; i < inside.size(); ++i)
        if (!reached[i])
            inside[i] = 1;
}

// Only the piece joined to `start`.
void keepComponent(std::vector<uint8_t> &inside, int w, int h, int start)
{
    if (!inside[size_t(start)])
        return;
    std::vector<uint8_t> keep(inside.size(), 0);
    std::vector<int> stack{start};
    keep[size_t(start)] = 1;
    while (!stack.empty()) {
        const int p = stack.back();
        stack.pop_back();
        const int x = p % w, y = p / w;
        for (const int q : {x > 0 ? p - 1 : -1, x < w - 1 ? p + 1 : -1, y > 0 ? p - w : -1, y < h - 1 ? p + w : -1})
            if (q >= 0 && inside[size_t(q)] && !keep[size_t(q)]) {
                keep[size_t(q)] = 1;
                stack.push_back(q);
            }
    }
    inside.swap(keep);
}

// GrabCut: the grown region seeds color models of object and background
// (16-level-per-channel histograms) in a box round it; a graph cut then
// labels each pixel by those models and by edges, where neighbors of
// unlike color part cheaply. Twice, the models refit to the last cut.
// Outside the box is background; a few pixels round the click are object.
void graphCut(const std::vector<float> &rgb, int w, int h, int seedIndex, std::vector<uint8_t> &inside)
{
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (inside[size_t(y) * w + x]) {
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
            }
    if (x1 < 0)
        return;
    const int mx = std::max(4, (x1 - x0) / 4), my = std::max(4, (y1 - y0) / 4);
    x0 = std::max(0, x0 - mx);
    y0 = std::max(0, y0 - my);
    x1 = std::min(w - 1, x1 + mx);
    y1 = std::min(h - 1, y1 + my);
    const int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
    auto bin = [&](size_t i) {
        const float *p = &rgb[i * 3];
        return (std::min(15, int(p[0]) / 16) * 16 + std::min(15, int(p[1]) / 16)) * 16 + std::min(15, int(p[2]) / 16);
    };
    // Contrast: beta from the mean squared color step between neighbors.
    auto step2 = [&](size_t a, size_t b) {
        float s = 0;
        for (int k = 0; k < 3; ++k)
            s += (rgb[a * 3 + k] - rgb[b * 3 + k]) * (rgb[a * 3 + k] - rgb[b * 3 + k]);
        return s;
    };
    double meanStep = 0;
    int steps = 0;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const size_t i = size_t(y) * w + x;
            if (x < x1) { meanStep += step2(i, i + 1); ++steps; }
            if (y < y1) { meanStep += step2(i, i + size_t(w)); ++steps; }
        }
    const float beta = float(1.0 / (2 * std::max(1e-6, meanStep / std::max(1, steps))));
    const float gamma = 50;
    const int seedX = seedIndex % w, seedY = seedIndex / w;
    for (int round = 0; round < 2; ++round) {
        // The two color models, from the current labels inside the box and
        // (for the background) a band of the picture just outside it.
        std::vector<float> fg(4096, 1.0f), bg(4096, 1.0f);
        float fgTotal = 4096, bgTotal = 4096;
        for (int y = std::max(0, y0 - my); y <= std::min(h - 1, y1 + my); ++y)
            for (int x = std::max(0, x0 - mx); x <= std::min(w - 1, x1 + mx); ++x) {
                const size_t i = size_t(y) * w + x;
                if (inside[i]) {
                    fg[size_t(bin(i))] += 1;
                    ++fgTotal;
                } else {
                    bg[size_t(bin(i))] += 1;
                    ++bgTotal;
                }
            }
        MaxFlow flow(bw * bh);
        const float infinite = 1e9f;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const size_t i = size_t(y) * w + x;
                const int node = (y - y0) * bw + (x - x0);
                const int b = bin(i);
                float toSource = -std::log(bg[size_t(b)] / bgTotal); // paid when labeled background
                float toSink = -std::log(fg[size_t(b)] / fgTotal);   // paid when labeled object
                // The box's own border is background; round the click, object.
                if ((x == x0 && x0 > 0) || (y == y0 && y0 > 0) || (x == x1 && x1 < w - 1) || (y == y1 && y1 < h - 1)) {
                    toSource = 0;
                    toSink = infinite;
                }
                if (std::abs(x - seedX) <= 1 && std::abs(y - seedY) <= 1) {
                    toSource = infinite;
                    toSink = 0;
                }
                flow.terminal(node, toSource, toSink);
                if (x < x1) {
                    const float c = gamma * std::exp(-beta * step2(i, i + 1));
                    flow.add(node, node + 1, c, c);
                }
                if (y < y1) {
                    const float c = gamma * std::exp(-beta * step2(i, i + size_t(w)));
                    flow.add(node, node + bw, c, c);
                }
            }
        flow.run();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                inside[size_t(y) * w + x] = x >= x0 && x <= x1 && y >= y0 && y <= y1 && flow.sourceSide((y - y0) * bw + (x - x0));
    }
}

// Douglas-Peucker on an open run of points, keeping the ends.
void simplify(const QVector<QPointF> &points, int first, int last, double tolerance, QVector<int> *keep)
{
    if (last <= first + 1)
        return;
    const QPointF a = points[first], b = points[last];
    const double length = std::hypot(b.x() - a.x(), b.y() - a.y());
    double worst = -1;
    int index = -1;
    for (int i = first + 1; i < last; ++i) {
        const QPointF p = points[i];
        const double d = length < 1e-9 ? std::hypot(p.x() - a.x(), p.y() - a.y())
                                        : std::abs((b.x() - a.x()) * (a.y() - p.y()) - (a.x() - p.x()) * (b.y() - a.y())) / length;
        if (d > worst) {
            worst = d;
            index = i;
        }
    }
    if (worst > tolerance) {
        simplify(points, first, index, tolerance, keep);
        keep->append(index);
        simplify(points, index, last, tolerance, keep);
    }
}

} // namespace

QVector<QPointF> outline(const Selection &selection, int maxPoints)
{
    const int w = selection.width, h = selection.height;
    auto in = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && selection.inside[size_t(y) * w + x]; };
    int startX = -1, startY = -1;
    for (int y = 0; y < h && startX < 0; ++y)
        for (int x = 0; x < w; ++x)
            if (in(x, y)) {
                startX = x;
                startY = y;
                break;
            }
    if (startX < 0)
        return {};
    // Moore-neighbor tracing, clockwise, from the topmost-leftmost pixel.
    static const int dx[8] = {-1, -1, 0, 1, 1, 1, 0, -1}, dy[8] = {0, -1, -1, -1, 0, 1, 1, 1};
    QVector<QPointF> contour{QPointF(startX + 0.5, startY + 0.5)};
    int x = startX, y = startY, back = 0; // the west neighbor is outside
    const int startBack = back;
    for (int guard = 0; guard < 4 * w * h + 8; ++guard) {
        int found = -1;
        for (int k = 1; k <= 8; ++k) {
            const int d = (back + k) % 8;
            if (in(x + dx[d], y + dy[d])) {
                found = d;
                break;
            }
        }
        if (found < 0)
            break; // a single pixel
        const int px = x + dx[(found + 7) % 8], py = y + dy[(found + 7) % 8];
        x += dx[found];
        y += dy[found];
        for (int j = 0; j < 8; ++j)
            if (x + dx[j] == px && y + dy[j] == py) {
                back = j;
                break;
            }
        if (x == startX && y == startY && back == startBack)
            break;
        contour.append(QPointF(x + 0.5, y + 0.5));
    }
    if (contour.size() < 3)
        return contour;
    // Simplified to at most `maxPoints`, the tolerance growing until it fits.
    // The ring is split at the start and the point farthest from it.
    int far = 0;
    double farthest = -1;
    for (int i = 0; i < contour.size(); ++i) {
        const double d = std::hypot(contour[i].x() - contour[0].x(), contour[i].y() - contour[0].y());
        if (d > farthest) {
            farthest = d;
            far = i;
        }
    }
    QVector<QPointF> ring = contour;
    ring.append(contour[0]);
    for (double tolerance = 1.5;; tolerance *= 1.3) {
        QVector<int> keep{0};
        simplify(ring, 0, far, tolerance, &keep);
        keep.append(far);
        simplify(ring, far, ring.size() - 1, tolerance, &keep);
        if (keep.size() <= maxPoints || tolerance > std::max(w, h)) {
            QVector<QPointF> out;
            for (const int i : keep)
                out.append(ring[i]);
            return out;
        }
    }
}


Selection select(const QImage &picture, QPoint seed)
{
    Selection out;
    if (picture.isNull())
        return out;
    const double factor = std::min(1.0, 360.0 / std::max(picture.width(), picture.height()));
    const QImage image = picture.scaled(QSize(std::max(1, int(picture.width() * factor)), std::max(1, int(picture.height() * factor))),
                                        Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                             .convertToFormat(QImage::Format_RGB32);
    const int w = image.width(), h = image.height();
    out.width = w;
    out.height = h;
    out.inside.assign(size_t(w) * h, 0);
    const int sx = std::clamp(int(seed.x() * factor), 0, w - 1), sy = std::clamp(int(seed.y() * factor), 0, h - 1);
    // A little blur so noise and texture don't stop the growth.
    std::vector<float> rgb(size_t(w) * h * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float sum[3] = {0, 0, 0};
            int n = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int xx = std::clamp(x + dx, 0, w - 1), yy = std::clamp(y + dy, 0, h - 1);
                    const QRgb c = reinterpret_cast<const QRgb *>(image.constScanLine(yy))[xx];
                    sum[0] += qRed(c);
                    sum[1] += qGreen(c);
                    sum[2] += qBlue(c);
                    ++n;
                }
            for (int k = 0; k < 3; ++k)
                rgb[(size_t(y) * w + x) * 3 + k] = sum[k] / n;
        }
    auto distance = [&](size_t a, const float *b) {
        const float *p = &rgb[a * 3];
        return std::sqrt((p[0] - b[0]) * (p[0] - b[0]) + (p[1] - b[1]) * (p[1] - b[1]) + (p[2] - b[2]) * (p[2] - b[2]));
    };
    // Grow from the seed: a neighbor joins when it's near the region's
    // running color and not across a sharp step from the pixel it's
    // reached from.
    const size_t start = size_t(sy) * w + sx;
    double mean[3] = {rgb[start * 3], rgb[start * 3 + 1], rgb[start * 3 + 2]};
    std::vector<int> stack{int(start)};
    out.inside[start] = 1;
    int area = 1;
    const float near = 42, step = 22;
    while (!stack.empty()) {
        const int p = stack.back();
        stack.pop_back();
        const int x = p % w, y = p / w;
        const float m[3] = {float(mean[0]), float(mean[1]), float(mean[2])};
        for (const int q : {x > 0 ? p - 1 : -1, x < w - 1 ? p + 1 : -1, y > 0 ? p - w : -1, y < h - 1 ? p + w : -1}) {
            if (q < 0 || out.inside[q])
                continue;
            if (distance(size_t(q), m) > near || distance(size_t(q), &rgb[size_t(p) * 3]) > step)
                continue;
            out.inside[q] = 1;
            ++area;
            for (int k = 0; k < 3; ++k)
                mean[k] += (rgb[size_t(q) * 3 + k] - mean[k]) / area;
            stack.push_back(q);
        }
    }
    // Then the graph cut, which follows the object's edges past where the
    // growth stopped; one piece, holes filled.
    graphCut(rgb, w, h, int(start), out.inside);
    keepComponent(out.inside, w, h, int(start));
    fillHoles(out.inside, w, h);
    out.area = int(std::count(out.inside.begin(), out.inside.end(), uint8_t(1)));
    return out;
}

std::vector<uint8_t> cutGrid(int w, int h, const std::vector<float> &objectCost, const std::vector<float> &backgroundCost,
                             const std::vector<float> &right, const std::vector<float> &down)
{
    MaxFlow flow(w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int i = y * w + x;
            // Labeled background pays the source link, object the sink link.
            flow.terminal(i, backgroundCost[size_t(i)], objectCost[size_t(i)]);
            if (x + 1 < w && right[size_t(i)] > 0)
                flow.add(i, i + 1, right[size_t(i)], right[size_t(i)]);
            if (y + 1 < h && down[size_t(i)] > 0)
                flow.add(i, i + w, down[size_t(i)], down[size_t(i)]);
        }
    flow.run();
    std::vector<uint8_t> out(size_t(w) * h);
    for (int i = 0; i < w * h; ++i)
        out[size_t(i)] = flow.sourceSide(i) ? 1 : 0;
    return out;
}

} // namespace objectmask
