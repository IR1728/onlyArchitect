#include "ea/diagram/LayeredLayout.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numeric>
#include <queue>
#include <sstream>
#include <unordered_map>

namespace ea::layout {

namespace {

using Pt = std::pair<double, double>;

// Reflexive-transitive closure of a growing directed graph, kept both ways as bit rows in
// contiguous buffers: forward (what a node reaches) and reverse (what reaches it). reaches() is
// O(1); add_edge() touches only the rows of the nodes it connects, read sequentially. It replaces
// a depth-first search per query (which allocated its visited set and stack on every call) in a
// loop that asks O(n^2) questions: the cubic hot spot of the layered layout (Pikus, "The Art of
// Writing Efficient Programs", ch. 9 unnecessary computations/allocations, ch. 4 data locality:
// the reverse rows avoid scanning a bit column, one cache line per node).
class Reachability {
public:
    explicit Reachability(size_t n)
        : m_words((n + 63) / 64), m_fwd(n * m_words, 0), m_rev(n * m_words, 0), m_ancestors(m_words),
          m_descendants(m_words) {
        for (size_t i = 0; i < n; ++i) {
            set(m_fwd, i, i);
            set(m_rev, i, i);
        }
    }

    bool reaches(size_t from, size_t to) const noexcept { return test(m_fwd, from, to); }

    // The new pairs are exactly (everything reaching `from`) x (everything `to` reaches)
    void add_edge(size_t from, size_t to) {
        if (reaches(from, to)) return;
        std::copy_n(row(m_rev, from), m_words, m_ancestors.begin()); // snapshots: the loops below
        std::copy_n(row(m_fwd, to), m_words, m_descendants.begin()); // may write these very rows
        merge_into_rows(m_fwd, m_ancestors, m_descendants, to);
        merge_into_rows(m_rev, m_descendants, m_ancestors, from);
    }

private:
    // rows[x] |= bits for every x set in `which`. A row that already has bit `pivot` (the node
    // whose row `bits` is) already holds all of `bits` by transitivity, so it is skipped.
    void merge_into_rows(std::vector<uint64_t>& rows, const std::vector<uint64_t>& which,
                         const std::vector<uint64_t>& bits, size_t pivot) noexcept {
        for (size_t w = 0; w < m_words; ++w) {
            for (uint64_t pending = which[w]; pending != 0; pending &= pending - 1) {
                const size_t x = w * 64 + static_cast<size_t>(std::countr_zero(pending));
                if (test(rows, x, pivot)) continue;
                uint64_t* dst = row(rows, x);
                for (size_t k = 0; k < m_words; ++k) dst[k] |= bits[k];
            }
        }
    }
    bool test(const std::vector<uint64_t>& rows, size_t r, size_t c) const noexcept {
        return (rows[r * m_words + c / 64] >> (c % 64)) & 1U;
    }
    void set(std::vector<uint64_t>& rows, size_t r, size_t c) noexcept { rows[r * m_words + c / 64] |= uint64_t{1} << (c % 64); }
    uint64_t* row(std::vector<uint64_t>& rows, size_t i) noexcept { return rows.data() + i * m_words; }

    size_t m_words;
    std::vector<uint64_t> m_fwd, m_rev;
    std::vector<uint64_t> m_ancestors, m_descendants; // scratch, reused by every add_edge
};

// Weighted isotonic regression with minimum separations (pool adjacent violators): the positions
// closest to `target` (least squares, weighted) that keep x[i+1] >= x[i] + sep[i].
std::vector<double> place_in_order(const std::vector<double>& target, const std::vector<double>& weight,
                                   const std::vector<double>& sep) {
    const size_t n = target.size();
    std::vector<double> offset(n, 0.0);
    for (size_t i = 1; i < n; ++i) offset[i] = offset[i - 1] + sep[i - 1];
    struct Block {
        double sum, wsum;
        size_t count;
    };
    std::vector<Block> blocks;
    blocks.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        Block b{weight[i] * (target[i] - offset[i]), weight[i], 1};
        while (!blocks.empty() && blocks.back().sum / blocks.back().wsum > b.sum / b.wsum) {
            b.sum += blocks.back().sum;
            b.wsum += blocks.back().wsum;
            b.count += blocks.back().count;
            blocks.pop_back();
        }
        blocks.push_back(b);
    }
    std::vector<double> out(n);
    size_t i = 0;
    for (const auto& b : blocks) {
        const double mean = b.sum / b.wsum;
        for (size_t k = 0; k < b.count; ++k, ++i) out[i] = mean + offset[i];
    }
    return out;
}

// Crossings between the segments joining two adjacent layers, given as (position above, position below)
long long count_crossings(std::vector<std::pair<int, int>> segs, int width) {
    if (segs.size() < 2) return 0;
    std::sort(segs.begin(), segs.end());
    std::vector<int> tree(static_cast<size_t>(width) + 2, 0);
    long long crossings = 0, inserted = 0;
    for (const auto& [top, bottom] : segs) {
        long long notGreater = 0;
        for (int i = bottom + 1; i > 0; i -= i & -i) notGreater += tree[static_cast<size_t>(i)];
        crossings += inserted - notGreater;
        for (int i = bottom + 1; i <= width + 1; i += i & -i) ++tree[static_cast<size_t>(i)];
        ++inserted;
    }
    return crossings;
}

// Weighted median of (value, weight); an exact tie between two halves takes their middle
double weighted_median(std::vector<std::pair<double, double>> v) {
    std::sort(v.begin(), v.end());
    double total = 0;
    for (const auto& [x, w] : v) total += w;
    double acc = 0;
    for (size_t i = 0; i < v.size(); ++i) {
        acc += v[i].second;
        if (std::abs(acc - total / 2.0) < 1e-9 && i + 1 < v.size()) return (v[i].first + v[i + 1].first) / 2.0;
        if (acc > total / 2.0) return v[i].first;
    }
    return v.back().first;
}

// Drops repeated points and the middle one of three on the same vertical or horizontal line
void simplify(std::vector<Pt>& pts) {
    std::vector<Pt> out;
    for (const auto& p : pts) {
        if (!out.empty() && std::abs(out.back().first - p.first) < 0.5 && std::abs(out.back().second - p.second) < 0.5) continue;
        if (out.size() >= 2) {
            const auto& a = out[out.size() - 2];
            const auto& b = out.back();
            const bool vertical = std::abs(a.first - b.first) < 0.5 && std::abs(b.first - p.first) < 0.5;
            const bool horizontal = std::abs(a.second - b.second) < 0.5 && std::abs(b.second - p.second) < 0.5;
            if (vertical || horizontal) out.pop_back();
        }
        out.push_back(p);
    }
    pts = std::move(out);
}

struct Rect {
    double x, y, w, h;
    double r() const { return x + w; }
    double b() const { return y + h; }
    double cx() const { return x + w / 2.0; }
    double cy() const { return y + h / 2.0; }
    bool contains(double px, double py) const { return px > x + 0.5 && px < r() - 0.5 && py > y + 0.5 && py < b() - 0.5; }
};

struct Segment {
    Pt a, b;
};

// The segments the canvas draws for a route between two symbols (end legs included, as it attaches them)
std::vector<Segment> drawn_segments(const Rect& from, const Rect& to, const std::vector<Pt>& pts) {
    std::vector<Segment> out;
    if (pts.empty()) return out;
    auto attach = [](const Rect& r, const Pt& p) {
        if (p.first >= r.x && p.first <= r.r()) return Pt{p.first, p.second < r.cy() ? r.y : r.b()};
        if (p.second >= r.y && p.second <= r.b()) return Pt{p.first < r.cx() ? r.x : r.r(), p.second};
        return Pt{r.cx(), r.cy()};
    };
    std::vector<Pt> line{attach(from, pts.front())};
    line.insert(line.end(), pts.begin(), pts.end());
    line.push_back(attach(to, pts.back()));
    for (size_t k = 0; k + 1 < line.size(); ++k) out.push_back({line[k], line[k + 1]});
    return out;
}

// Crossings (and, much worse, overlapping runs) among drawn segments
double drawing_cost(const std::vector<std::vector<Segment>>& routes) {
    // A crossing or an overlap needs the two routes' bounding boxes to touch (within the 1px
    // tolerance used below): rejecting far-apart pairs first keeps the exact cost without the
    // all-segments-against-all-segments work for them.
    struct Box {
        double x0{1e300}, y0{1e300}, x1{-1e300}, y1{-1e300};
    };
    auto box_of = [](const Segment& g) {
        return Box{std::min(g.a.first, g.b.first), std::min(g.a.second, g.b.second), std::max(g.a.first, g.b.first),
                   std::max(g.a.second, g.b.second)};
    };
    std::vector<Box> boxes(routes.size());
    for (size_t i = 0; i < routes.size(); ++i) {
        for (const auto& g : routes[i]) {
            const Box b = box_of(g);
            boxes[i] = {std::min(boxes[i].x0, b.x0), std::min(boxes[i].y0, b.y0), std::max(boxes[i].x1, b.x1),
                        std::max(boxes[i].y1, b.y1)};
        }
    }
    constexpr double Tolerance = 1.0;
    auto apart = [&](const Box& a, const Box& b) {
        return a.x0 > b.x1 + Tolerance || b.x0 > a.x1 + Tolerance || a.y0 > b.y1 + Tolerance || b.y0 > a.y1 + Tolerance;
    };
    double cost = 0;
    for (size_t i = 0; i < routes.size(); ++i) {
        for (size_t j = i + 1; j < routes.size(); ++j) {
            if (apart(boxes[i], boxes[j])) continue;
            for (const auto& p : routes[i]) {
                if (apart(box_of(p), boxes[j])) continue; // same test, one segment against the other route
                for (const auto& q : routes[j]) {
                    const bool pv = std::abs(p.a.first - p.b.first) < 0.5, qv = std::abs(q.a.first - q.b.first) < 0.5;
                    if (pv != qv) {
                        const Segment& v = pv ? p : q;
                        const Segment& h = pv ? q : p;
                        const double x = v.a.first, y = h.a.second;
                        if (x > std::min(h.a.first, h.b.first) + 0.5 && x < std::max(h.a.first, h.b.first) - 0.5 &&
                            y > std::min(v.a.second, v.b.second) + 0.5 && y < std::max(v.a.second, v.b.second) - 0.5)
                            cost += 1;
                    } else if (pv ? std::abs(p.a.first - q.a.first) < 1 : std::abs(p.a.second - q.a.second) < 1) {
                        const auto lo = [&](const Segment& g) { return pv ? std::min(g.a.second, g.b.second) : std::min(g.a.first, g.b.first); };
                        const auto hi = [&](const Segment& g) { return pv ? std::max(g.a.second, g.b.second) : std::max(g.a.first, g.b.first); };
                        if (std::min(hi(p), hi(q)) > std::max(lo(p), lo(q)) + 1) cost += 10;
                    }
                }
            }
        }
    }
    return cost;
}

// ------------------------------------------------------------------------------------------------
// One connected group of symbols at one nesting level

struct LocalEdge {
    int edge;  // index into the input edges
    int upper; // node indices (global)
    int lower;
    bool direct; // both ends are symbols of this level (not something nested in them)
};

struct ComponentResult {
    std::vector<std::pair<int, Pt>> positions; // node index -> top-left
    std::vector<std::pair<int, std::vector<Pt>>> routes;
    double width{0}, height{0};
};

class LayeredComponent {
public:
    LayeredComponent(const std::vector<int>& nodes, const std::vector<LocalEdge>& edges, const std::vector<double>& w,
                     const std::vector<double>& h, const std::vector<int>& clientOf, const LayoutOptions& o)
        : m_nodes(nodes), m_edges(edges), m_w(w), m_h(h), m_clientOf(clientOf), m_o(o) {}

    // Several starting orders; the one whose drawing has the fewest crossings wins
    ComponentResult run() {
        index_nodes();
        orient();
        rank();
        build_layers();
        const auto initial = m_layers;
        ComponentResult best;
        double bestCost = -1;
        for (int variant = 0; variant < 3; ++variant) {
            m_layers = initial;
            if (variant == 1) {
                for (auto& layer : m_layers) std::reverse(layer.begin(), layer.end());
            } else if (variant == 2) { // input order (real symbols as given, bend points after)
                for (auto& layer : m_layers) {
                    std::stable_sort(layer.begin(), layer.end(), [&](int a, int b) {
                        const int ra = m_ln[static_cast<size_t>(a)].real, rb = m_ln[static_cast<size_t>(b)].real;
                        return (ra < 0 ? 1 << 30 : ra) < (rb < 0 ? 1 << 30 : rb);
                    });
                }
            }
            update_positions();
            order();
            assign_x();
            assign_ports();
            assign_tracks_and_y();
            auto result = collect();
            const double cost = drawing_cost(drawn(result));
            if (bestCost < 0 || cost < bestCost) {
                bestCost = cost;
                best = std::move(result);
            }
            if (bestCost == 0) break;
        }
        return best;
    }

    std::vector<std::vector<Segment>> drawn(const ComponentResult& r) const {
        std::unordered_map<int, Rect> rects;
        for (const auto& [node, p] : r.positions) {
            rects[node] = {p.first, p.second, m_w[static_cast<size_t>(node)], m_h[static_cast<size_t>(node)]};
        }
        std::vector<std::vector<Segment>> out;
        for (const auto& [edge, pts] : r.routes) {
            const int client = m_clientOf[static_cast<size_t>(edge)];
            for (const auto& le : m_edges) {
                if (le.edge != edge) continue;
                const int supplier = le.upper == client ? le.lower : le.upper;
                out.push_back(drawn_segments(rects[client], rects[supplier], pts));
                break;
            }
        }
        return out;
    }

private:
    struct LNode {
        int real;     // local real node, -1 for a bend point of a long edge
        double w, h;
        int layer;
        double x{0}; // left
        int pos{0};
        std::vector<int> up, down; // segment indices
        double center() const { return x + w / 2.0; }
    };
    struct Seg {
        int top, bottom; // LNode indices
        int chain;       // oriented edge
        double xTop{0}, xBottom{0}, y{0};
        bool horizontal{false};
    };
    struct Oriented {
        int local;   // index into m_edges
        int u, v;    // local real nodes, u above v
        std::vector<int> segs;
    };

    void index_nodes() {
        for (size_t k = 0; k < m_nodes.size(); ++k) m_local[m_nodes[k]] = static_cast<int>(k);
    }

    // Breaks cycles: an edge back to a node on the DFS stack is turned around
    void orient() {
        const size_t n = m_nodes.size();
        std::vector<std::vector<int>> out(n);
        for (size_t e = 0; e < m_edges.size(); ++e) out[static_cast<size_t>(m_local[m_edges[e].upper])].push_back(static_cast<int>(e));
        std::vector<int> state(n, 0);
        std::vector<bool> reversed(m_edges.size(), false);
        std::function<void(int)> dfs = [&](int u) {
            state[static_cast<size_t>(u)] = 1;
            for (int e : out[static_cast<size_t>(u)]) {
                const int v = m_local[m_edges[static_cast<size_t>(e)].lower];
                if (state[static_cast<size_t>(v)] == 1) reversed[static_cast<size_t>(e)] = true;
                else if (state[static_cast<size_t>(v)] == 0) dfs(v);
            }
            state[static_cast<size_t>(u)] = 2;
        };
        for (size_t u = 0; u < n; ++u) {
            if (state[u] == 0) dfs(static_cast<int>(u));
        }
        for (size_t e = 0; e < m_edges.size(); ++e) {
            int u = m_local[m_edges[e].upper], v = m_local[m_edges[e].lower];
            if (reversed[e]) std::swap(u, v);
            m_oriented.push_back({static_cast<int>(e), u, v, {}});
        }
    }

    // Longest path from the sources, then sources pulled down next to what they point at
    void rank() {
        const size_t n = m_nodes.size();
        std::vector<std::vector<int>> succ(n), pred(n);
        for (const auto& o : m_oriented) {
            succ[static_cast<size_t>(o.u)].push_back(o.v);
            pred[static_cast<size_t>(o.v)].push_back(o.u);
        }
        std::vector<int> indeg(n), topo;
        for (size_t v = 0; v < n; ++v) indeg[v] = static_cast<int>(pred[v].size());
        for (size_t v = 0; v < n; ++v) {
            if (indeg[v] == 0) topo.push_back(static_cast<int>(v));
        }
        for (size_t i = 0; i < topo.size(); ++i) {
            for (int v : succ[static_cast<size_t>(topo[i])]) {
                if (--indeg[static_cast<size_t>(v)] == 0) topo.push_back(v);
            }
        }
        m_rank.assign(n, 0);
        for (int u : topo) {
            for (int v : succ[static_cast<size_t>(u)]) m_rank[static_cast<size_t>(v)] = std::max(m_rank[static_cast<size_t>(v)], m_rank[static_cast<size_t>(u)] + 1);
        }
        for (auto it = topo.rbegin(); it != topo.rend(); ++it) {
            const auto u = static_cast<size_t>(*it);
            if (!pred[u].empty() || succ[u].empty()) continue;
            int lowest = 1 << 30;
            for (int v : succ[u]) lowest = std::min(lowest, m_rank[static_cast<size_t>(v)]);
            m_rank[u] = lowest - 1;
        }
        const int minRank = *std::min_element(m_rank.begin(), m_rank.end());
        for (auto& r : m_rank) r -= minRank;
        m_layerCount = *std::max_element(m_rank.begin(), m_rank.end()) + 1;
    }

    void build_layers() {
        for (size_t k = 0; k < m_nodes.size(); ++k) {
            const auto g = static_cast<size_t>(m_nodes[k]);
            m_ln.push_back({static_cast<int>(k), m_w[g], m_h[g], m_rank[k], 0, 0, {}, {}});
        }
        for (size_t c = 0; c < m_oriented.size(); ++c) {
            auto& o = m_oriented[c];
            int prev = o.u;
            for (int r = m_rank[static_cast<size_t>(o.u)] + 1; r <= m_rank[static_cast<size_t>(o.v)]; ++r) {
                int next = o.v;
                if (r < m_rank[static_cast<size_t>(o.v)]) {
                    m_ln.push_back({-1, 0, 0, r, 0, 0, {}, {}});
                    next = static_cast<int>(m_ln.size()) - 1;
                }
                m_segs.push_back({prev, next, static_cast<int>(c)});
                const int s = static_cast<int>(m_segs.size()) - 1;
                m_ln[static_cast<size_t>(prev)].down.push_back(s);
                m_ln[static_cast<size_t>(next)].up.push_back(s);
                o.segs.push_back(s);
                prev = next;
            }
        }
        m_layers.assign(static_cast<size_t>(m_layerCount), {});
        // Initial order: depth-first from the top, so related symbols start next to each other
        std::vector<bool> seen(m_ln.size(), false);
        std::function<void(int)> visit = [&](int ln) {
            if (seen[static_cast<size_t>(ln)]) return;
            seen[static_cast<size_t>(ln)] = true;
            m_layers[static_cast<size_t>(m_ln[static_cast<size_t>(ln)].layer)].push_back(ln);
            for (int s : m_ln[static_cast<size_t>(ln)].down) visit(m_segs[static_cast<size_t>(s)].bottom);
        };
        for (int r = 0; r < m_layerCount; ++r) {
            for (size_t ln = 0; ln < m_ln.size(); ++ln) {
                if (m_ln[ln].layer == r && m_ln[ln].real >= 0) visit(static_cast<int>(ln));
            }
        }
        for (size_t ln = 0; ln < m_ln.size(); ++ln) visit(static_cast<int>(ln));
        update_positions();
    }

    void update_positions() {
        for (auto& layer : m_layers) {
            for (size_t i = 0; i < layer.size(); ++i) m_ln[static_cast<size_t>(layer[i])].pos = static_cast<int>(i);
        }
    }

    long long total_crossings() const {
        long long total = 0;
        for (int r = 0; r + 1 < m_layerCount; ++r) {
            std::vector<std::pair<int, int>> segs;
            for (int ln : m_layers[static_cast<size_t>(r)]) {
                for (int s : m_ln[static_cast<size_t>(ln)].down) {
                    segs.emplace_back(m_ln[static_cast<size_t>(ln)].pos, m_ln[static_cast<size_t>(m_segs[static_cast<size_t>(s)].bottom)].pos);
                }
            }
            total += count_crossings(std::move(segs), static_cast<int>(m_layers[static_cast<size_t>(r + 1)].size()));
        }
        return total;
    }

    std::vector<int> neighbour_positions(int ln, bool above) const {
        std::vector<int> out;
        const auto& n = m_ln[static_cast<size_t>(ln)];
        for (int s : above ? n.up : n.down) {
            const auto& seg = m_segs[static_cast<size_t>(s)];
            out.push_back(m_ln[static_cast<size_t>(above ? seg.top : seg.bottom)].pos);
        }
        return out;
    }

    void sort_by_barycenter(int r, bool above) {
        auto& layer = m_layers[static_cast<size_t>(r)];
        std::vector<std::pair<double, int>> keyed;
        keyed.reserve(layer.size());
        for (int ln : layer) {
            const auto nb = neighbour_positions(ln, above);
            const double key = nb.empty() ? m_ln[static_cast<size_t>(ln)].pos
                                           : std::accumulate(nb.begin(), nb.end(), 0.0) / static_cast<double>(nb.size());
            keyed.emplace_back(key, ln);
        }
        std::stable_sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (size_t i = 0; i < keyed.size(); ++i) {
            layer[i] = keyed[i].second;
            m_ln[static_cast<size_t>(keyed[i].second)].pos = static_cast<int>(i);
        }
    }

    // Crossings among the edges of a and b if a stays left of b
    int pair_crossings(int a, int b) const {
        int c = 0;
        for (bool above : {true, false}) {
            const auto pa = neighbour_positions(a, above), pb = neighbour_positions(b, above);
            for (int x : pa) {
                for (int y : pb) c += x > y ? 1 : 0;
            }
        }
        return c;
    }

    void transpose() {
        for (int pass = 0; pass < 4; ++pass) {
            bool improved = false;
            for (auto& layer : m_layers) {
                for (size_t i = 0; i + 1 < layer.size(); ++i) {
                    const int a = layer[i], b = layer[i + 1];
                    if (pair_crossings(b, a) < pair_crossings(a, b)) {
                        std::swap(layer[i], layer[i + 1]);
                        m_ln[static_cast<size_t>(layer[i])].pos = static_cast<int>(i);
                        m_ln[static_cast<size_t>(layer[i + 1])].pos = static_cast<int>(i + 1);
                        improved = true;
                    }
                }
            }
            if (!improved) break;
        }
    }

    void order() {
        auto best = m_layers;
        long long bestCrossings = total_crossings();
        for (int iter = 0; iter < 24 && bestCrossings > 0; ++iter) {
            if (iter % 2 == 0) {
                for (int r = 1; r < m_layerCount; ++r) sort_by_barycenter(r, true);
            } else {
                for (int r = m_layerCount - 2; r >= 0; --r) sort_by_barycenter(r, false);
            }
            transpose();
            const long long c = total_crossings();
            if (c < bestCrossings) {
                bestCrossings = c;
                best = m_layers;
            }
        }
        m_layers = std::move(best);
        update_positions();
    }

    double gap_between(int a, int b) const {
        const bool real = m_ln[static_cast<size_t>(a)].real >= 0 && m_ln[static_cast<size_t>(b)].real >= 0;
        return real ? m_o.nodeGap : m_o.dummyGap;
    }

    // Each symbol as close as possible to the middle of its neighbours, without overlapping
    void place_layer(int r, int side) { // side: -1 above, +1 below, 0 both
        const auto& layer = m_layers[static_cast<size_t>(r)];
        if (layer.empty()) return;
        std::vector<double> target, weight, sep;
        for (size_t i = 0; i < layer.size(); ++i) {
            const auto& n = m_ln[static_cast<size_t>(layer[i])];
            // Neighbours: real symbols count more than bend points of long edges, so short relationships
            // come out straight and the long ones take the bends
            std::vector<std::pair<double, double>> centers;
            auto add = [&](int other) {
                const auto& o = m_ln[static_cast<size_t>(other)];
                centers.emplace_back(o.center(), o.real >= 0 ? 2.0 : 1.0);
            };
            if (side <= 0) {
                for (int s : n.up) add(m_segs[static_cast<size_t>(s)].top);
            }
            if (side >= 0) {
                for (int s : n.down) add(m_segs[static_cast<size_t>(s)].bottom);
            }
            double c = n.center(), wt = 0.2;
            if (!centers.empty()) {
                if (n.real >= 0) {
                    c = weighted_median(centers);
                } else {
                    c = 0;
                    for (const auto& [x, w] : centers) c += x;
                    c /= static_cast<double>(centers.size());
                }
                wt = n.real >= 0 ? 1.0 : 3.0; // long edges as straight as possible
            }
            target.push_back(c - n.w / 2.0);
            weight.push_back(wt);
            if (i + 1 < layer.size()) sep.push_back(n.w + gap_between(layer[i], layer[i + 1]));
        }
        const auto x = place_in_order(target, weight, sep);
        for (size_t i = 0; i < layer.size(); ++i) m_ln[static_cast<size_t>(layer[i])].x = x[i];
    }

    void assign_x() {
        for (const auto& layer : m_layers) {
            double x = 0;
            for (size_t i = 0; i < layer.size(); ++i) {
                m_ln[static_cast<size_t>(layer[i])].x = x;
                x += m_ln[static_cast<size_t>(layer[i])].w + (i + 1 < layer.size() ? gap_between(layer[i], layer[i + 1]) : 0);
            }
        }
        for (int iter = 0; iter < 10; ++iter) {
            if (iter % 2 == 0) {
                for (int r = 1; r < m_layerCount; ++r) place_layer(r, -1);
            } else {
                for (int r = m_layerCount - 2; r >= 0; --r) place_layer(r, +1);
            }
        }
        for (int r = 0; r < m_layerCount; ++r) place_layer(r, 0);
        double minX = 1e18;
        for (const auto& n : m_ln) minX = std::min(minX, n.x);
        for (auto& n : m_ln) n.x -= minX;
    }

    // Attachment points along one side of a symbol, as near as possible to `preferred`, kept apart
    std::vector<double> spread(const LNode& n, const std::vector<double>& preferred) const {
        const double lo = n.x + std::min(10.0, n.w / 4.0), hi = n.x + n.w - std::min(10.0, n.w / 4.0);
        std::vector<size_t> order(preferred.size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return preferred[a] < preferred[b]; });
        std::vector<double> target, weight(preferred.size(), 1.0), sep(preferred.size() > 0 ? preferred.size() - 1 : 0, m_o.portSpacing);
        for (size_t i : order) target.push_back(std::clamp(preferred[i], lo, hi));
        auto x = place_in_order(target, weight, sep);
        const double needed = static_cast<double>(m_o.portSpacing) * static_cast<double>(x.size() > 0 ? x.size() - 1 : 0);
        if (needed > hi - lo) { // too many: spread evenly over the side
            for (size_t i = 0; i < x.size(); ++i) x[i] = n.x + n.w * static_cast<double>(i + 1) / static_cast<double>(x.size() + 1);
        } else if (!x.empty()) { // inside the side, still apart (they fit, so both passes succeed)
            const double sp = m_o.portSpacing;
            x.front() = std::max(x.front(), lo);
            for (size_t i = 1; i < x.size(); ++i) x[i] = std::max(x[i], x[i - 1] + sp);
            x.back() = std::min(x.back(), hi);
            for (size_t i = x.size() - 1; i-- > 0;) x[i] = std::min(x[i], x[i + 1] - sp);
        }
        std::vector<double> out(preferred.size());
        for (size_t k = 0; k < order.size(); ++k) out[order[k]] = x[k];
        return out;
    }

    void assign_ports() {
        for (auto& seg : m_segs) {
            if (m_ln[static_cast<size_t>(seg.top)].real < 0) seg.xTop = m_ln[static_cast<size_t>(seg.top)].center();
            if (m_ln[static_cast<size_t>(seg.bottom)].real < 0) seg.xBottom = m_ln[static_cast<size_t>(seg.bottom)].center();
        }
        for (const auto& n : m_ln) { // bottom sides first, aiming at the other end
            if (n.real < 0 || n.down.empty()) continue;
            std::vector<double> pref;
            for (int s : n.down) pref.push_back(m_ln[static_cast<size_t>(m_segs[static_cast<size_t>(s)].bottom)].center());
            const auto x = spread(n, pref);
            for (size_t k = 0; k < n.down.size(); ++k) m_segs[static_cast<size_t>(n.down[k])].xTop = x[k];
        }
        for (const auto& n : m_ln) { // top sides aim at the attachment point above: straight when possible
            if (n.real < 0 || n.up.empty()) continue;
            std::vector<double> pref;
            for (int s : n.up) pref.push_back(m_segs[static_cast<size_t>(s)].xTop);
            const auto x = spread(n, pref);
            for (size_t k = 0; k < n.up.size(); ++k) m_segs[static_cast<size_t>(n.up[k])].xBottom = x[k];
        }
    }

    // Horizontal runs of one channel on tracks: none overlap, and the deeper one of each overlapping
    // pair is the one that crosses fewer verticals. Returns the number of tracks.
    int assign_tracks(const std::vector<int>& segs, std::vector<int>& track) const {
        struct Run {
            double lo, hi, start, end;
        };
        std::vector<Run> runs;
        runs.reserve(segs.size());
        for (int s : segs) {
            const auto& g = m_segs[static_cast<size_t>(s)];
            runs.push_back({std::min(g.xTop, g.xBottom), std::max(g.xTop, g.xBottom), g.xTop, g.xBottom});
        }
        const size_t n = runs.size();
        auto within = [](double x, const Run& r) { return x >= r.lo - 2.0 && x <= r.hi + 2.0; };
        std::vector<std::vector<int>> above(n); // runs that must be shallower
        Reachability reach(n);                  // reach.reaches(a, b): b is shallower than a already
        auto shallower = [&](size_t deep, size_t shallow) {
            above[deep].push_back(static_cast<int>(shallow));
            reach.add_edge(deep, shallow);
        };
        // Hard: one goes down where the other comes in, so the first one's run must be shallower,
        // or the two vertical pieces would lie on top of each other
        std::vector<char> fixed(n * n, 0); // flat n x n matrix: one allocation, row-major access
        for (size_t i = 0; i < n; ++i) {
            for (size_t j = 0; j < n; ++j) {
                if (i == j || std::abs(runs[i].start - runs[j].end) >= 3.0 || reach.reaches(i, j)) continue;
                shallower(j, i);
                fixed[i * n + j] = fixed[j * n + i] = 1;
            }
        }
        // Soft: of two overlapping runs, the deeper one is the one that crosses fewer verticals
        for (size_t i = 0; i < n; ++i) {
            for (size_t j = i + 1; j < n; ++j) {
                if (fixed[i * n + j] || runs[i].lo > runs[j].hi + 6.0 || runs[j].lo > runs[i].hi + 6.0) continue;
                // i deeper: j's run crosses i's upper vertical, i's run crosses j's lower vertical
                const int iDeeper = (within(runs[i].start, runs[j]) ? 1 : 0) + (within(runs[j].end, runs[i]) ? 1 : 0);
                const int jDeeper = (within(runs[j].start, runs[i]) ? 1 : 0) + (within(runs[i].end, runs[j]) ? 1 : 0);
                const bool preferI = iDeeper <= jDeeper;
                const size_t deep = preferI ? i : j, shallow = preferI ? j : i;
                if (!reach.reaches(shallow, deep)) shallower(deep, shallow);
                else if (!reach.reaches(deep, shallow)) shallower(shallow, deep);
            }
        }
        track.assign(n, -1);
        std::vector<int> state(n, 0);
        std::function<int(int)> depth = [&](int i) -> int {
            auto& t = track[static_cast<size_t>(i)];
            if (t >= 0) return t;
            if (state[static_cast<size_t>(i)] == 1) return 0; // cycle: give up on that constraint
            state[static_cast<size_t>(i)] = 1;
            int d = 0;
            for (int j : above[static_cast<size_t>(i)]) d = std::max(d, depth(j) + 1);
            state[static_cast<size_t>(i)] = 2;
            t = d;
            return d;
        };
        int count = 0;
        for (size_t i = 0; i < n; ++i) count = std::max(count, depth(static_cast<int>(i)) + 1);
        // A cycle may leave two overlapping runs on one track: push the later one down
        for (size_t i = 0; i < n; ++i) {
            for (size_t j = 0; j < i; ++j) {
                if (track[i] == track[j] && !(runs[i].lo > runs[j].hi + 6.0 || runs[j].lo > runs[i].hi + 6.0)) {
                    track[i] = count++;
                    break;
                }
            }
        }
        return count;
    }

    // A straight line through a channel would cover the vertical piece of another relationship at the
    // same x: move an attachment point on a symbol (not a bend point) a little to the side.
    void separate_verticals(const std::vector<int>& segs) {
        constexpr double Nudge = 7.0;
        auto straight = [&](const Seg& g) { return std::abs(g.xTop - g.xBottom) <= 0.5; };
        auto nudge = [&](double& x, int ln, double away) {
            const auto& n = m_ln[static_cast<size_t>(ln)];
            const double lo = n.x + 4, hi = n.x + n.w - 4;
            const double dir = x >= away ? 1.0 : -1.0;
            if (x + dir * Nudge >= lo && x + dir * Nudge <= hi) x += dir * Nudge;
            else if (x - dir * Nudge >= lo && x - dir * Nudge <= hi) x -= dir * Nudge;
        };
        for (int pass = 0; pass < 3; ++pass) {
            bool moved = false;
            for (int a : segs) {
                for (int b : segs) {
                    auto& A = m_segs[static_cast<size_t>(a)];
                    auto& B = m_segs[static_cast<size_t>(b)];
                    if (a == b || A.chain == B.chain || std::abs(A.xTop - B.xBottom) >= 3.0) continue;
                    if (!straight(A) && !straight(B)) continue; // tracks keep those apart
                    const double before = B.xBottom;
                    if (m_ln[static_cast<size_t>(B.bottom)].real >= 0) nudge(B.xBottom, B.bottom, A.xTop - 0.1);
                    else if (m_ln[static_cast<size_t>(A.top)].real >= 0) nudge(A.xTop, A.top, B.xBottom - 0.1);
                    moved = moved || before != B.xBottom || std::abs(A.xTop - B.xBottom) >= 3.0;
                }
            }
            if (!moved) break;
        }
    }

    void assign_tracks_and_y() {
        m_layerH.assign(static_cast<size_t>(m_layerCount), 0.0);
        for (const auto& n : m_ln) m_layerH[static_cast<size_t>(n.layer)] = std::max(m_layerH[static_cast<size_t>(n.layer)], n.h);
        double y = 0;
        for (int r = 0; r < m_layerCount; ++r) {
            for (int ln : m_layers[static_cast<size_t>(r)]) m_layerTop[ln] = y;
            if (r + 1 >= m_layerCount) break;
            std::vector<int> gapSegs;
            for (int ln : m_layers[static_cast<size_t>(r)]) {
                for (int s : m_ln[static_cast<size_t>(ln)].down) gapSegs.push_back(s);
            }
            separate_verticals(gapSegs);
            std::vector<int> horizontal, straight;
            for (int s : gapSegs) {
                auto& seg = m_segs[static_cast<size_t>(s)];
                seg.horizontal = std::abs(seg.xTop - seg.xBottom) > 0.5;
                (seg.horizontal ? horizontal : straight).push_back(s);
            }
            std::vector<int> track;
            const int tracks = assign_tracks(horizontal, track);
            const double gap = std::max<double>(m_o.layerGap, (tracks + 1) * m_o.trackSpacing + 16.0);
            const double bottom = y + m_layerH[static_cast<size_t>(r)];
            const double first = bottom + (gap - (tracks > 0 ? (tracks - 1) * m_o.trackSpacing : 0)) / 2.0;
            for (size_t k = 0; k < horizontal.size(); ++k) {
                m_segs[static_cast<size_t>(horizontal[k])].y = first + track[k] * m_o.trackSpacing;
            }
            for (int s : straight) m_segs[static_cast<size_t>(s)].y = bottom + gap / 2.0;
            y = bottom + gap;
        }
    }

    ComponentResult collect() {
        ComponentResult out;
        for (size_t ln = 0; ln < m_ln.size(); ++ln) {
            const auto& n = m_ln[ln];
            if (n.real < 0) continue;
            // Center smaller symbols vertically within their layer so short nodes (InitialNode,
            // Decision) line up with taller actions without shrinking inter-layer routing channels.
            const double layerHeight = m_layerH[static_cast<size_t>(n.layer)];
            const double top = m_layerTop[static_cast<int>(ln)] + (layerHeight - n.h) / 2.0;
            out.positions.emplace_back(m_nodes[static_cast<size_t>(n.real)], Pt{n.x, top});
            out.width = std::max(out.width, n.x + n.w);
            out.height = std::max(out.height, m_layerTop[static_cast<int>(ln)] + layerHeight);
        }
        for (const auto& o : m_oriented) {
            const auto& le = m_edges[static_cast<size_t>(o.local)];
            if (!le.direct) continue;
            std::vector<Pt> pts;
            for (int s : o.segs) {
                const auto& seg = m_segs[static_cast<size_t>(s)];
                pts.emplace_back(seg.xTop, seg.y);
                if (seg.horizontal) pts.emplace_back(seg.xBottom, seg.y);
            }
            simplify(pts);
            if (m_nodes[static_cast<size_t>(o.u)] != m_clientOf[static_cast<size_t>(le.edge)]) std::reverse(pts.begin(), pts.end());
            out.routes.emplace_back(le.edge, std::move(pts));
        }
        return out;
    }

    const std::vector<int>& m_nodes;
    const std::vector<LocalEdge>& m_edges;
    const std::vector<double>& m_w;
    const std::vector<double>& m_h;
    const std::vector<int>& m_clientOf;
    const LayoutOptions& m_o;
    std::unordered_map<int, int> m_local;
    std::vector<Oriented> m_oriented;
    std::vector<int> m_rank;
    int m_layerCount{1};
    std::vector<LNode> m_ln;
    std::vector<Seg> m_segs;
    std::vector<std::vector<int>> m_layers;
    std::unordered_map<int, double> m_layerTop;
    std::vector<double> m_layerH;
};

// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Orthogonal routing around obstacles (A* on the Hanan grid of the symbols' sides), for relationships
// the layering could not route through channels: to or from something nested in a container.

class OrthogonalRouter {
public:
    static constexpr double Clearance = 15.0;
    static constexpr double BendCost = 40.0;
    static constexpr double CrossCost = 80.0;
    static constexpr double OverlapCost = 400.0;

    OrthogonalRouter(std::vector<Rect> obstacles, const std::vector<Segment>& existing) : m_obstacles(std::move(obstacles)), m_existing(existing) {}

    // Bend points from `from` to `to` (the canvas adds the orthogonal end legs); empty if no route
    std::vector<Pt> route(const Rect& from, const Rect& to) {
        build_grid(from, to);
        const size_t nx = m_xs.size(), ny = m_ys.size();
        auto id = [&](size_t i, size_t j, int d) { return (j * nx + i) * 4 + static_cast<size_t>(d); };
        const int dx[4] = {1, 0, -1, 0}, dy[4] = {0, 1, 0, -1}; // right, down, left, up
        std::vector<double> cost(nx * ny * 4, 1e18);
        std::vector<long long> prev(nx * ny * 4, -1);
        using Item = std::pair<double, size_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
        auto heuristic = [&](size_t i, size_t j) { return std::abs(m_xs[i] - to.cx()) + std::abs(m_ys[j] - to.cy()); };

        // Starts: just outside each side of `from`, within its span, leaving outwards
        for (size_t i = 0; i < nx; ++i) {
            for (size_t j = 0; j < ny; ++j) {
                if (blocked(i, j)) continue;
                const int d = leaving(from, m_xs[i], m_ys[j]);
                if (d < 0) continue;
                const double c = 0.3 * (std::abs(m_xs[i] - from.cx()) + std::abs(m_ys[j] - from.cy()));
                const size_t k = id(i, j, d);
                if (c < cost[k]) {
                    cost[k] = c;
                    open.push({c + heuristic(i, j), k});
                }
            }
        }
        size_t best = SIZE_MAX;
        double bestCost = 1e18;
        constexpr int kMaxExpansions = 50000; // Guard against UI freeze on very dense obstacle grids
        int expansions = 0;
        while (!open.empty() && expansions < kMaxExpansions) {
            ++expansions;
            const auto [f, k] = open.top();
            open.pop();
            const double c = cost[k];
            if (f - heuristic((k / 4) % nx, (k / 4) / nx) > c + 1e-6) continue; // stale
            if (c >= bestCost) break;
            const size_t cell = k / 4, i = cell % nx, j = cell / nx;
            const int d = static_cast<int>(k % 4);
            const int in = arriving(to, m_xs[i], m_ys[j]);
            if (in >= 0) { // the canvas leg goes straight in: one more bend unless already heading there
                const double total = c + (in == d ? 0.0 : BendCost);
                if (total < bestCost) {
                    bestCost = total;
                    best = k;
                }
            }
            for (int nd = 0; nd < 4; ++nd) {
                if (nd == (d + 2) % 4) continue; // no U-turn
                const long long ni = static_cast<long long>(i) + dx[nd], nj = static_cast<long long>(j) + dy[nd];
                if (ni < 0 || nj < 0 || ni >= static_cast<long long>(nx) || nj >= static_cast<long long>(ny)) continue;
                if (blocked(static_cast<size_t>(ni), static_cast<size_t>(nj))) continue;
                const Pt a{m_xs[i], m_ys[j]}, b{m_xs[static_cast<size_t>(ni)], m_ys[static_cast<size_t>(nj)]};
                if (crosses_obstacle(a, b)) continue;
                const double step = std::abs(a.first - b.first) + std::abs(a.second - b.second) + (nd != d ? BendCost : 0.0) + penalty(a, b);
                const size_t nk = id(static_cast<size_t>(ni), static_cast<size_t>(nj), nd);
                if (c + step < cost[nk]) {
                    cost[nk] = c + step;
                    prev[nk] = static_cast<long long>(k);
                    open.push({c + step + heuristic(static_cast<size_t>(ni), static_cast<size_t>(nj)), nk});
                }
            }
        }
        if (best == SIZE_MAX) return {};
        std::vector<Pt> pts;
        for (long long k = static_cast<long long>(best); k >= 0; k = prev[static_cast<size_t>(k)]) {
            const size_t cell = static_cast<size_t>(k) / 4;
            pts.emplace_back(m_xs[cell % nx], m_ys[cell / nx]);
        }
        std::reverse(pts.begin(), pts.end());
        simplify(pts);
        return pts;
    }

private:
    void build_grid(const Rect& from, const Rect& to) {
        std::vector<double> xs, ys;
        double minX = std::min(from.x, to.x), maxX = std::max(from.r(), to.r());
        double minY = std::min(from.y, to.y), maxY = std::max(from.b(), to.b());
        for (const auto& o : m_obstacles) {
            xs.insert(xs.end(), {o.x - Clearance, o.r() + Clearance, o.cx()});
            ys.insert(ys.end(), {o.y - Clearance, o.b() + Clearance, o.cy()});
            minX = std::min(minX, o.x);
            maxX = std::max(maxX, o.r());
            minY = std::min(minY, o.y);
            maxY = std::max(maxY, o.b());
        }
        for (const Rect* e : {&from, &to}) {
            xs.insert(xs.end(), {e->x - Clearance, e->r() + Clearance, e->cx(), e->cx() - 20, e->cx() + 20});
            ys.insert(ys.end(), {e->y - Clearance, e->b() + Clearance, e->cy(), e->cy() - 15, e->cy() + 15});
        }
        xs.insert(xs.end(), {minX - 3 * Clearance, maxX + 3 * Clearance});
        ys.insert(ys.end(), {minY - 3 * Clearance, maxY + 3 * Clearance});
        auto dedupe = [](std::vector<double>& v) {
            std::sort(v.begin(), v.end());
            v.erase(std::unique(v.begin(), v.end(), [](double a, double b) { return std::abs(a - b) < 1.0; }), v.end());
        };
        dedupe(xs);
        dedupe(ys);
        m_xs = std::move(xs);
        m_ys = std::move(ys);
        m_from = from;
        m_to = to;
    }

    bool blocked(size_t i, size_t j) const {
        const double x = m_xs[i], y = m_ys[j];
        if (m_from.contains(x, y) || m_to.contains(x, y)) return true;
        for (const auto& o : m_obstacles) {
            if (o.contains(x, y)) return true;
        }
        return false;
    }

    bool crosses_obstacle(const Pt& a, const Pt& b) const {
        const double mx = (a.first + b.first) / 2.0, my = (a.second + b.second) / 2.0;
        if (m_from.contains(mx, my) || m_to.contains(mx, my)) return true;
        for (const auto& o : m_obstacles) {
            if (o.contains(mx, my)) return true;
        }
        return false;
    }

    // Direction leaving `r` from a point just outside one of its sides (within its span), or -1
    static int leaving(const Rect& r, double x, double y) {
        const bool inX = x > r.x + 4 && x < r.r() - 4, inY = y > r.y + 4 && y < r.b() - 4;
        if (inX && std::abs(y - (r.b() + Clearance)) < 0.5) return 1;
        if (inX && std::abs(y - (r.y - Clearance)) < 0.5) return 3;
        if (inY && std::abs(x - (r.r() + Clearance)) < 0.5) return 0;
        if (inY && std::abs(x - (r.x - Clearance)) < 0.5) return 2;
        return -1;
    }

    // Direction from such a point into `r`, or -1
    static int arriving(const Rect& r, double x, double y) {
        const int out = leaving(r, x, y);
        return out < 0 ? -1 : (out + 2) % 4;
    }

    double penalty(const Pt& a, const Pt& b) const {
        double p = 0;
        const bool vertical = std::abs(a.first - b.first) < 0.5;
        for (const auto& s : m_existing) {
            const bool sv = std::abs(s.a.first - s.b.first) < 0.5;
            if (vertical == sv) {
                const bool sameLine = vertical ? std::abs(a.first - s.a.first) < 4.0 : std::abs(a.second - s.a.second) < 4.0;
                if (!sameLine) continue;
                const double lo = vertical ? std::max(std::min(a.second, b.second), std::min(s.a.second, s.b.second))
                                           : std::max(std::min(a.first, b.first), std::min(s.a.first, s.b.first));
                const double hi = vertical ? std::min(std::max(a.second, b.second), std::max(s.a.second, s.b.second))
                                           : std::min(std::max(a.first, b.first), std::max(s.a.first, s.b.first));
                if (hi > lo + 1.0) p += OverlapCost;
            } else {
                const Segment& v = vertical ? Segment{a, b} : s;
                const Segment& h = vertical ? s : Segment{a, b};
                const double x = v.a.first, y = h.a.second;
                if (x > std::min(h.a.first, h.b.first) + 0.5 && x < std::max(h.a.first, h.b.first) - 0.5 &&
                    y > std::min(v.a.second, v.b.second) + 0.5 && y < std::max(v.a.second, v.b.second) - 0.5)
                    p += CrossCost;
            }
        }
        return p;
    }

    std::vector<Rect> m_obstacles;
    const std::vector<Segment>& m_existing;
    std::vector<double> m_xs, m_ys;
    Rect m_from{}, m_to{};
};

class Engine {
public:
    Engine(const std::vector<LayoutNode>& nodes, const std::vector<LayoutEdge>& edges, const LayoutOptions& o)
        : m_in(nodes), m_edges(edges), m_o(o), m_transposed(o.leftToRight) {}

    LayoutResult run() {
        const size_t n = m_in.size();
        for (size_t i = 0; i < n; ++i) m_index[m_in[i].id] = static_cast<int>(i);
        m_parent.assign(n, -1);
        m_children.assign(n, {});
        m_x.assign(n, 0);
        m_y.assign(n, 0);
        m_w.resize(n);
        m_h.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const double iw = std::max(m_in[i].width, 10);
            const double ih = std::max(m_in[i].height, 10);
            m_w[i] = m_transposed ? ih : iw;
            m_h[i] = m_transposed ? iw : ih;
            auto it = m_index.find(m_in[i].parent);
            if (m_in[i].parent != 0 && it != m_index.end() && it->second != static_cast<int>(i)) m_parent[i] = it->second;
        }
        // A parent chain that loops back is ignored
        for (size_t i = 0; i < n; ++i) {
            int p = m_parent[i];
            for (size_t steps = 0; p >= 0 && steps <= n; ++steps) p = m_parent[static_cast<size_t>(p)];
            if (p >= 0) m_parent[i] = -1;
        }
        std::vector<int> roots;
        for (size_t i = 0; i < n; ++i) {
            if (m_parent[i] >= 0) m_children[static_cast<size_t>(m_parent[i])].push_back(static_cast<int>(i));
            else roots.push_back(static_cast<int>(i));
        }
        m_clientOf.assign(m_edges.size(), -1);
        for (size_t e = 0; e < m_edges.size(); ++e) {
            auto c = m_index.find(m_edges[e].client);
            if (c != m_index.end()) m_clientOf[e] = c->second;
        }
        m_routes.assign(m_edges.size(), {});
        m_routeFrame.assign(m_edges.size(), -2); // -2: not routed yet

        layout_level(roots, -1);

        LayoutResult result;
        std::vector<Pt> abs(n);
        std::vector<bool> done(n, false);
        std::function<Pt(int)> absolute = [&](int i) -> Pt {
            if (done[static_cast<size_t>(i)]) return abs[static_cast<size_t>(i)];
            const Pt origin = content_origin(m_parent[static_cast<size_t>(i)], absolute);
            abs[static_cast<size_t>(i)] = {origin.first + m_x[static_cast<size_t>(i)], origin.second + m_y[static_cast<size_t>(i)]};
            done[static_cast<size_t>(i)] = true;
            return abs[static_cast<size_t>(i)];
        };
        for (size_t i = 0; i < n; ++i) {
            const Pt p = absolute(static_cast<int>(i));
            const int px = static_cast<int>(std::lround(m_transposed ? p.second : p.first));
            const int py = static_cast<int>(std::lround(m_transposed ? p.first : p.second));
            const int pw = static_cast<int>(std::lround(m_transposed ? m_h[i] : m_w[i]));
            const int ph = static_cast<int>(std::lround(m_transposed ? m_w[i] : m_h[i]));
            result.nodes.push_back({m_in[i].id, px, py, pw, ph});
        }
        // Routes through the channels first; what they draw is what the other routes must avoid
        auto rect = [&](size_t i) { return Rect{abs[i].first, abs[i].second, m_w[i], m_h[i]}; };
        std::vector<std::vector<Pt>> routes(m_edges.size());
        std::vector<Segment> drawn;
        for (size_t e = 0; e < m_edges.size(); ++e) {
            if (m_routeFrame[e] < -1) continue;
            const Pt origin = content_origin(m_routeFrame[e], absolute);
            for (const auto& p : m_routes[e]) routes[e].emplace_back(p.first + origin.first, p.second + origin.second);
            const auto seg = drawn_segments(rect(static_cast<size_t>(m_index.at(m_edges[e].client))),
                                            rect(static_cast<size_t>(m_index.at(m_edges[e].supplier))), routes[e]);
            drawn.insert(drawn.end(), seg.begin(), seg.end());
        }
        for (size_t e = 0; e < m_edges.size(); ++e) {
            if (m_routeFrame[e] >= -1) continue;
            routes[e] = obstacle_route(e, abs, drawn);
            auto c = m_index.find(m_edges[e].client), s = m_index.find(m_edges[e].supplier);
            if (c != m_index.end() && s != m_index.end()) {
                const auto seg = drawn_segments(rect(static_cast<size_t>(c->second)), rect(static_cast<size_t>(s->second)), routes[e]);
                drawn.insert(drawn.end(), seg.begin(), seg.end());
            }
        }
        for (size_t e = 0; e < m_edges.size(); ++e) {
            EdgeRoute route{m_edges[e].id, {}};
            for (const auto& p : routes[e]) {
                const int rx = static_cast<int>(std::lround(m_transposed ? p.second : p.first));
                const int ry = static_cast<int>(std::lround(m_transposed ? p.first : p.second));
                route.points.emplace_back(rx, ry);
            }
            result.routes.push_back(std::move(route));
        }
        return result;
    }

private:
    Pt content_origin(int frame, const std::function<Pt(int)>& absolute) const {
        if (frame < 0) return {static_cast<double>(m_o.margin), static_cast<double>(m_o.margin)};
        const Pt p = absolute(frame);
        if (m_transposed) return {p.first + m_o.containerPadding + m_o.containerTitle, p.second + m_o.containerPadding};
        return {p.first + m_o.containerPadding, p.second + m_o.containerPadding + m_o.containerTitle};
    }

    int ancestor_in(int node, int frame) const {
        int a = node;
        while (a >= 0 && m_parent[static_cast<size_t>(a)] != frame) a = m_parent[static_cast<size_t>(a)];
        return a;
    }

    // Lays out `members` (children of `frame`) relative to the frame's content origin; returns the size used
    Pt layout_level(const std::vector<int>& members, int frame) {
        for (int m : members) {
            const auto& kids = m_children[static_cast<size_t>(m)];
            if (kids.empty()) continue;
            const Pt size = layout_level(kids, m);
            if (m_transposed) {
                m_w[static_cast<size_t>(m)] = size.first + 2.0 * m_o.containerPadding + m_o.containerTitle;
                m_h[static_cast<size_t>(m)] = std::max(size.second + 2.0 * m_o.containerPadding, 120.0);
            } else {
                m_w[static_cast<size_t>(m)] = std::max(size.first + 2.0 * m_o.containerPadding, 120.0);
                m_h[static_cast<size_t>(m)] = size.second + 2.0 * m_o.containerPadding + m_o.containerTitle;
            }
        }

        std::unordered_map<int, int> local;
        for (size_t k = 0; k < members.size(); ++k) local[members[k]] = static_cast<int>(k);
        std::vector<LocalEdge> edges;
        for (size_t e = 0; e < m_edges.size(); ++e) {
            auto c = m_index.find(m_edges[e].client), s = m_index.find(m_edges[e].supplier);
            if (c == m_index.end() || s == m_index.end()) continue;
            const int a = ancestor_in(c->second, frame), b = ancestor_in(s->second, frame);
            if (a < 0 || b < 0 || a == b) continue;
            const bool direct = a == c->second && b == s->second;
            edges.push_back(m_edges[e].clientAbove ? LocalEdge{static_cast<int>(e), a, b, direct}
                                                   : LocalEdge{static_cast<int>(e), b, a, direct});
        }

        // Connected groups
        std::vector<int> uf(members.size());
        std::iota(uf.begin(), uf.end(), 0);
        std::function<int(int)> find = [&](int x) { return uf[static_cast<size_t>(x)] == x ? x : uf[static_cast<size_t>(x)] = find(uf[static_cast<size_t>(x)]); };
        for (const auto& le : edges) uf[static_cast<size_t>(find(local[le.upper]))] = find(local[le.lower]);
        std::vector<std::vector<int>> groups;
        std::unordered_map<int, size_t> groupOf;
        for (size_t k = 0; k < members.size(); ++k) {
            const int root = find(static_cast<int>(k));
            auto it = groupOf.find(root);
            if (it == groupOf.end()) {
                groupOf[root] = groups.size();
                groups.push_back({});
                it = groupOf.find(root);
            }
            groups[it->second].push_back(members[k]);
        }
        // Connected groups first (largest first), lone symbols after them
        std::stable_sort(groups.begin(), groups.end(), [](const auto& a, const auto& b) {
            const bool la = a.size() == 1, lb = b.size() == 1;
            if (la != lb) return lb;
            return a.size() > b.size();
        });

        double cursorX = 0, cursorY = 0, rowH = 0, width = 0, height = 0;
        for (const auto& g : groups) {
            std::vector<LocalEdge> ge;
            for (const auto& le : edges) {
                if (groupOf[find(local[le.upper])] == groupOf[find(local[g.front()])]) ge.push_back(le);
            }
            ComponentResult cr = LayeredComponent(g, ge, m_w, m_h, m_clientOf, m_o).run();
            if (cursorX > 0 && cursorX + cr.width > m_o.maxRowWidth) {
                cursorX = 0;
                cursorY += rowH + m_o.nodeGap;
                rowH = 0;
            }
            for (const auto& [node, p] : cr.positions) {
                m_x[static_cast<size_t>(node)] = p.first + cursorX;
                m_y[static_cast<size_t>(node)] = p.second + cursorY;
            }
            for (auto& [edge, pts] : cr.routes) {
                for (auto& p : pts) p = {p.first + cursorX, p.second + cursorY};
                m_routes[static_cast<size_t>(edge)] = std::move(pts);
                m_routeFrame[static_cast<size_t>(edge)] = frame;
            }
            width = std::max(width, cursorX + cr.width);
            height = std::max(height, cursorY + cr.height);
            rowH = std::max(rowH, cr.height);
            cursorX += cr.width + m_o.nodeGap;
        }
        return {width, height};
    }

    bool is_ancestor(int a, int b) const { // a contains b (directly or not)
        for (int p = m_parent[static_cast<size_t>(b)]; p >= 0; p = m_parent[static_cast<size_t>(p)]) {
            if (p == a) return true;
        }
        return false;
    }

    // Relationships to something nested elsewhere: around every other symbol, avoiding the lines already drawn
    std::vector<Pt> obstacle_route(size_t e, const std::vector<Pt>& abs, const std::vector<Segment>& drawn) const {
        auto c = m_index.find(m_edges[e].client), s = m_index.find(m_edges[e].supplier);
        if (c == m_index.end() || s == m_index.end() || c->second == s->second) return fallback_route(e, abs);
        const int ci = c->second, si = s->second;
        if (is_ancestor(ci, si) || is_ancestor(si, ci)) return {}; // drawn from inside: a straight line
        std::vector<Rect> obstacles;
        for (size_t i = 0; i < m_in.size(); ++i) {
            const int k = static_cast<int>(i);
            if (k == ci || k == si || is_ancestor(k, ci) || is_ancestor(k, si)) continue; // containers of the ends are crossed
            obstacles.push_back({abs[i].first, abs[i].second, m_w[i], m_h[i]});
        }
        const Rect from{abs[static_cast<size_t>(ci)].first, abs[static_cast<size_t>(ci)].second, m_w[static_cast<size_t>(ci)], m_h[static_cast<size_t>(ci)]};
        const Rect to{abs[static_cast<size_t>(si)].first, abs[static_cast<size_t>(si)].second, m_w[static_cast<size_t>(si)], m_h[static_cast<size_t>(si)]};
        auto pts = OrthogonalRouter(std::move(obstacles), drawn).route(from, to);
        return pts.empty() ? fallback_route(e, abs) : pts;
    }

    // Self-relationships, and the last resort when no route exists: one or two bends
    std::vector<Pt> fallback_route(size_t e, const std::vector<Pt>& abs) const {
        auto c = m_index.find(m_edges[e].client), s = m_index.find(m_edges[e].supplier);
        if (c == m_index.end() || s == m_index.end()) return {};
        const auto ci = static_cast<size_t>(c->second), si = static_cast<size_t>(s->second);
        const double ax = abs[ci].first, ay = abs[ci].second, aw = m_w[ci], ah = m_h[ci];
        const double bx = abs[si].first, by = abs[si].second, bw = m_w[si], bh = m_h[si];
        if (ci == si) {
            const double x = ax + aw + 25, cy = ay + ah / 2.0;
            return {{x, cy - 15}, {x, cy + 15}};
        }
        if (ay + ah + 10 <= by || by + bh + 10 <= ay) {
            const bool aTop = ay < by;
            const double midY = aTop ? (ay + ah + by) / 2.0 : (by + bh + ay) / 2.0;
            const double lo = std::max(ax, bx) + 10, hi = std::min(ax + aw, bx + bw) - 10;
            if (hi - lo > 10) return {{(lo + hi) / 2.0, midY}};
            return {{ax + aw / 2.0, midY}, {bx + bw / 2.0, midY}};
        }
        if (ax + aw + 10 <= bx || bx + bw + 10 <= ax) {
            const bool aLeft = ax < bx;
            const double midX = aLeft ? (ax + aw + bx) / 2.0 : (bx + bw + ax) / 2.0;
            const double lo = std::max(ay, by) + 10, hi = std::min(ay + ah, by + bh) - 10;
            if (hi - lo > 10) return {{midX, (lo + hi) / 2.0}};
            return {{midX, ay + ah / 2.0}, {midX, by + bh / 2.0}};
        }
        return {}; // one inside the other
    }

    const std::vector<LayoutNode>& m_in;
    const std::vector<LayoutEdge>& m_edges;
    const LayoutOptions& m_o;
    bool m_transposed{false};
    std::unordered_map<int, int> m_index;
    std::vector<int> m_parent;
    std::vector<std::vector<int>> m_children;
    std::vector<double> m_x, m_y, m_w, m_h;
    std::vector<int> m_clientOf;
    std::vector<std::vector<Pt>> m_routes;
    std::vector<int> m_routeFrame;
};

} // namespace

LayoutResult layered_layout(const std::vector<LayoutNode>& nodes, const std::vector<LayoutEdge>& edges, const LayoutOptions& options) {
    if (nodes.empty()) return {};
    return Engine(nodes, edges, options).run();
}

bool client_above(ConnectorType type, const std::string& stereotype) {
    switch (type) {
        case ConnectorType::Generalization:
        case ConnectorType::Realization: return false; // the parent goes on top
        case ConnectorType::UseCaseLink: return stereotype != "extend";
        default: return true;
    }
}

std::string to_ea_path(const std::vector<std::pair<int, int>>& points) {
    std::ostringstream out;
    for (const auto& [x, y] : points) out << x << ':' << -y << ';';
    return out.str();
}

} // namespace ea::layout
