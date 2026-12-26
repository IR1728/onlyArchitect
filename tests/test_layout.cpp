#ifdef NDEBUG
#undef NDEBUG
#endif
// Layered layout with orthogonal routes (no Qt): connectors drawn as the canvas draws them have no
// diagonal segment, symbols never overlap, lines do not pass through symbols, crossings stay low,
// containers enclose their contents, and the repository adapter writes bend points.
#include <cassert>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include "ea/diagram/DiagramLayout.hpp"
#include "ea/diagram/LayeredLayout.hpp"

using namespace ea;
using namespace ea::layout;

namespace {

struct Box {
    double x, y, w, h;
};
using P = std::pair<double, double>;

// Where the canvas attaches a connector to a symbol, given the nearest bend point (DiagramConnectorItem)
std::optional<P> attach(const Box& b, const P& wp) {
    const bool inX = wp.first >= b.x - 2 && wp.first <= b.x + b.w + 2;
    const bool inY = wp.second >= b.y - 2 && wp.second <= b.y + b.h + 2;
    if (inX && !inY) return P{std::clamp(wp.first, b.x + 2, b.x + b.w - 2), wp.second < b.y + b.h / 2 ? b.y : b.y + b.h};
    if (inY && !inX) return P{wp.first < b.x + b.w / 2 ? b.x : b.x + b.w, std::clamp(wp.second, b.y + 2, b.y + b.h - 2)};
    return std::nullopt; // the canvas would draw a diagonal from the centre
}

struct Metrics {
    int diagonals{0}, crossings{0}, overlaps{0}, throughNodes{0}, collinear{0};
};

Metrics measure(const std::vector<LayoutNode>& nodes, const std::vector<LayoutEdge>& edges, const LayoutResult& r) {
    std::map<int, Box> box;
    for (const auto& n : r.nodes) box[n.id] = {double(n.x), double(n.y), double(n.width), double(n.height)};
    std::map<int, int> parent;
    for (const auto& n : nodes) parent[n.id] = n.parent;
    auto ancestor = [&](int a, int b) { // is a an ancestor of b?
        for (int p = parent[b]; p != 0; p = parent[p]) if (p == a) return true;
        return false;
    };
    Metrics m;
    struct Seg {
        P a, b;
        int edge;
    };
    std::vector<Seg> segs;
    for (size_t e = 0; e < edges.size(); ++e) {
        const auto& route = r.routes[e];
        assert(route.id == edges[e].id);
        if (edges[e].client == edges[e].supplier) continue;
        std::vector<P> pts;
        for (const auto& [x, y] : route.points) pts.emplace_back(x, y);
        const Box& c = box[edges[e].client];
        const Box& s = box[edges[e].supplier];
        if (pts.empty()) { ++m.diagonals; continue; }
        auto start = attach(c, pts.front());
        auto end = attach(s, pts.back());
        if (!start || !end) { ++m.diagonals; if (getenv("LAYOUT_DEBUG")) std::cerr << "    no attach edge " << edges[e].id << " first=" << pts.front().first << "," << pts.front().second << " last=" << pts.back().first << "," << pts.back().second << " c=" << c.x << "," << c.y << "," << c.w << "," << c.h << " s=" << s.x << "," << s.y << "," << s.w << "," << s.h << "\n"; continue; }
        std::vector<P> line{*start};
        line.insert(line.end(), pts.begin(), pts.end());
        line.push_back(*end);
        for (size_t k = 0; k + 1 < line.size(); ++k) {
            const P a = line[k], b = line[k + 1];
            if (std::abs(a.first - b.first) > 1 && std::abs(a.second - b.second) > 1) { ++m.diagonals; if (getenv("LAYOUT_DEBUG")) std::cerr << "    diagonal edge " << edges[e].id << " " << a.first << "," << a.second << " -> " << b.first << "," << b.second << "\n"; }
            segs.push_back({a, b, int(e)});
            // through a symbol other than its own ends (and their containers)
            for (const auto& [id, bx] : box) {
                if (id == edges[e].client || id == edges[e].supplier || ancestor(id, edges[e].client) || ancestor(id, edges[e].supplier)) continue;
                const double lo = std::min(a.first, b.first), hi = std::max(a.first, b.first);
                const double top = std::min(a.second, b.second), bot = std::max(a.second, b.second);
                if (hi > bx.x + 1 && lo < bx.x + bx.w - 1 && bot > bx.y + 1 && top < bx.y + bx.h - 1) ++m.throughNodes;
            }
        }
    }
    for (size_t i = 0; i < segs.size(); ++i) {
        for (size_t j = i + 1; j < segs.size(); ++j) {
            if (segs[i].edge == segs[j].edge) continue;
            const auto& p = segs[i];
            const auto& q = segs[j];
            const bool pv = std::abs(p.a.first - p.b.first) < 1, qv = std::abs(q.a.first - q.b.first) < 1;
            auto inside = [](double v, double a, double b) { return v > std::min(a, b) + 1 && v < std::max(a, b) - 1; };
            if (pv != qv) {
                const Seg& v = pv ? p : q;
                const Seg& h = pv ? q : p;
                if (inside(v.a.first, h.a.first, h.b.first) && inside(h.a.second, v.a.second, v.b.second)) ++m.crossings;
            } else if (pv && std::abs(p.a.first - q.a.first) < 1) {
                if (std::max(std::min(p.a.second, p.b.second), std::min(q.a.second, q.b.second)) + 1 <
                    std::min(std::max(p.a.second, p.b.second), std::max(q.a.second, q.b.second))) {
                    ++m.collinear;
                    if (getenv("LAYOUT_DEBUG")) std::cerr << "    collinear V x=" << p.a.first << " edges " << edges[size_t(p.edge)].id << "(" << p.a.second << ".." << p.b.second << ") " << edges[size_t(q.edge)].id << "(" << q.a.second << ".." << q.b.second << ")\n";
                }
            } else if (!pv && std::abs(p.a.second - q.a.second) < 1) {
                if (std::max(std::min(p.a.first, p.b.first), std::min(q.a.first, q.b.first)) + 1 <
                    std::min(std::max(p.a.first, p.b.first), std::max(q.a.first, q.b.first))) {
                    ++m.collinear;
                    if (getenv("LAYOUT_DEBUG")) std::cerr << "    collinear H y=" << p.a.second << " edges " << edges[size_t(p.edge)].id << " " << edges[size_t(q.edge)].id << "\n";
                }
            }
        }
    }
    std::vector<LayoutNode> flat(nodes);
    for (size_t i = 0; i < r.nodes.size(); ++i) {
        for (size_t j = i + 1; j < r.nodes.size(); ++j) {
            const auto& a = r.nodes[i];
            const auto& b = r.nodes[j];
            if (ancestor(a.id, b.id) || ancestor(b.id, a.id)) continue;
            if (a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height) ++m.overlaps;
        }
    }
    return m;
}

void print(const char* name, const Metrics& m) {
    std::cout << "  " << name << ": diagonals=" << m.diagonals << " crossings=" << m.crossings << " overlaps=" << m.overlaps
              << " through=" << m.throughNodes << " collinear=" << m.collinear << "\n";
}

// Crossings of straight centre-to-centre lines on a plain grid: what a naive layout gives
int naive_crossings(const std::vector<LayoutNode>& nodes, const std::vector<LayoutEdge>& edges) {
    std::map<int, P> c;
    for (size_t i = 0; i < nodes.size(); ++i) c[nodes[i].id] = {double(i % 5) * 200, double(i / 5) * 150};
    auto cross = [](P a, P b, P p, P q) {
        auto o = [](P u, P v, P w) { return (v.first - u.first) * (w.second - u.second) - (v.second - u.second) * (w.first - u.first); };
        return o(a, b, p) * o(a, b, q) < 0 && o(p, q, a) * o(p, q, b) < 0;
    };
    int n = 0;
    for (size_t i = 0; i < edges.size(); ++i)
        for (size_t j = i + 1; j < edges.size(); ++j)
            n += cross(c[edges[i].client], c[edges[i].supplier], c[edges[j].client], c[edges[j].supplier]) ? 1 : 0;
    return n;
}

} // namespace

int main() {
    std::cout << "Running layered layout tests\n";

    // --- class hierarchy with associations
    {
        std::vector<LayoutNode> nodes = {{1, 140, 80}, {2, 120, 60}, {3, 120, 60}, {4, 120, 60}, {5, 100, 60},
                                         {6, 110, 50}, {7, 140, 90}, {8, 120, 60}};
        std::vector<LayoutEdge> edges = {
            {101, 2, 1, false}, {102, 3, 1, false}, {103, 4, 1, false}, // Perro, Gato, Ave --|> Animal
            {104, 5, 4, false},                                         // Loro --|> Ave
            {105, 2, 6, true},  {106, 3, 6, true},                      // Perro, Gato --> Hueso
            {107, 7, 2, true},                                          // Persona *-- Perro
            {108, 8, 1, false},                                         // Pez --|> Animal
            {109, 7, 5, true},                                          // Persona --> Loro (skips a layer)
        };
        const auto r = layered_layout(nodes, edges);
        const auto m = measure(nodes, edges, r);
        print("hierarchy", m);
        assert(m.diagonals == 0 && m.overlaps == 0 && m.throughNodes == 0 && m.collinear == 0);
        assert(m.crossings <= 1);
        std::map<int, NodePlacement> at;
        for (const auto& n : r.nodes) at[n.id] = n;
        assert(at[1].y < at[2].y && at[4].y < at[5].y); // parents above children
    }

    // --- a pure tree: every single-child chain is a straight vertical line, nothing crosses
    {
        std::vector<LayoutNode> nodes = {{1, 140, 80}, {2, 120, 60}, {3, 120, 60}, {4, 120, 60}, {5, 100, 60}, {6, 100, 60}};
        std::vector<LayoutEdge> edges = {{1, 2, 1, false}, {2, 3, 1, false}, {3, 4, 1, false}, {4, 5, 4, false}, {5, 6, 5, false}};
        const auto r = layered_layout(nodes, edges);
        const auto m = measure(nodes, edges, r);
        print("tree", m);
        assert(m.diagonals == 0 && m.crossings == 0 && m.overlaps == 0 && m.throughNodes == 0 && m.collinear == 0);
        assert(r.routes[3].points.size() == 1 && r.routes[4].points.size() == 1); // straight
    }

    // --- a tangled graph: much better than a naive grid
    {
        std::vector<LayoutNode> nodes;
        std::vector<LayoutEdge> edges;
        for (int i = 1; i <= 24; ++i) nodes.push_back({i, 100 + (i * 37) % 60, 50 + (i * 13) % 40});
        unsigned seed = 7;
        auto rnd = [&]() { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7fff; };
        for (int e = 0; e < 36; ++e) {
            const int a = 1 + int(rnd() % 24), b = 1 + int(rnd() % 24);
            if (a != b) edges.push_back({1000 + e, a, b, (rnd() % 3) != 0});
        }
        const auto r = layered_layout(nodes, edges);
        const auto m = measure(nodes, edges, r);
        const int naive = naive_crossings(nodes, edges);
        print("tangled", m);
        std::cout << "    (naive grid with straight lines: " << naive << " crossings, all diagonal)\n";
        assert(m.diagonals == 0 && m.overlaps == 0 && m.throughNodes == 0 && m.collinear == 0);
        assert(m.crossings < naive && m.crossings <= 15);
    }

    // --- cycle, parallel relationships, self relationship
    {
        std::vector<LayoutNode> nodes = {{1, 100, 50}, {2, 100, 50}, {3, 100, 50}};
        std::vector<LayoutEdge> edges = {{1, 1, 2, true}, {2, 2, 3, true}, {3, 3, 1, true}, {4, 1, 2, true}, {5, 2, 2, true}};
        const auto r = layered_layout(nodes, edges);
        const auto m = measure(nodes, edges, r);
        print("cycle", m);
        assert(m.diagonals == 0 && m.overlaps == 0 && m.collinear == 0);
        assert(r.routes[4].points.size() == 2); // loop beside the symbol
    }

    // --- containers enclose their contents (use case boundary)
    {
        std::vector<LayoutNode> nodes = {{1, 70, 100}, {2, 300, 200}, {3, 150, 70, 2}, {4, 150, 70, 2}, {5, 150, 70, 2}, {6, 70, 100}};
        std::vector<LayoutEdge> edges = {{1, 1, 3, true}, {2, 1, 4, true}, {3, 3, 5, true}, {4, 6, 5, true}};
        const auto r = layered_layout(nodes, edges);
        const auto m = measure(nodes, edges, r);
        print("container", m);
        std::map<int, NodePlacement> at;
        for (const auto& n : r.nodes) at[n.id] = n;
        for (int child : {3, 4, 5}) {
            assert(at[child].x > at[2].x && at[child].x + at[child].width < at[2].x + at[2].width);
            assert(at[child].y > at[2].y && at[child].y + at[child].height < at[2].y + at[2].height);
        }
        assert(m.overlaps == 0 && m.diagonals == 0 && m.throughNodes == 0 && m.collinear == 0);
    }

    // --- repository adapter: bounds and bend points are written, sequence diagrams are left alone
    {
        const auto file = std::filesystem::temp_directory_path() / "onlyarchitect_test_layout.qea";
        std::filesystem::remove(file);
        Repository repo;
        assert(repo.CreateRepository(file.string()));
        const int pkg = repo.GetModels().GetAt(0)->GetPackageID();
        auto diagram = repo.CreateDiagram(pkg, "Clases", DiagramType::Logical);
        std::vector<std::shared_ptr<Element>> els;
        for (const char* name : {"Base", "A", "B", "C"}) {
            Element e;
            e.SetName(name);
            e.SetType(ObjectType::Class);
            e.SetPackageID(pkg);
            els.push_back(repo.AddElement(e));
            auto obj = std::make_shared<DiagramObject>();
            obj->SetElementID(els.back()->GetElementID());
            const int i = int(els.size());
            obj->SetLeft(i * 37);
            obj->SetRight(i * 37 + 120);
            obj->SetTop(-i * 11);
            obj->SetBottom(-i * 11 - 60);
            repo.AddElementToDiagram(*diagram, obj);
        }
        for (int i = 1; i <= 3; ++i) {
            Connector c;
            c.SetType(ConnectorType::Generalization);
            c.SetClientID(els[size_t(i)]->GetElementID());
            c.SetSupplierID(els[0]->GetElementID());
            auto live = repo.AddConnector(c);
            auto link = std::make_shared<DiagramLink>();
            link->SetConnectorID(live->GetConnectorID());
            link->SetGeometry("SX=10;SY=-5;EX=0;EY=0;EDGE=2;$LLB=;");
            repo.AddConnectorToDiagram(*diagram, link);
        }
        assert(DiagramLayout::LayeredLayout(*diagram, repo));
        int baseBottom = 0, childTop = 1 << 30;
        for (const auto& o : diagram->GetDiagramObjects()) {
            if (o->GetElementID() == els[0]->GetElementID()) baseBottom = -o->GetBottom();
            else childTop = std::min(childTop, -o->GetTop());
        }
        assert(baseBottom < childTop); // the parent above its children
        for (const auto& l : diagram->GetDiagramLinks()) {
            assert(!l->GetPath().empty() && l->GetPath().find(':') != std::string::npos);
            assert(l->GetGeometry().find("SX=") == std::string::npos && l->GetGeometry().find("EDGE=2") != std::string::npos);
        }
        // Saving the diagram keeps the bend points
        assert(repo.SaveDiagram(*diagram));
        const std::string path = diagram->GetDiagramLinks().GetAt(0)->GetPath();
        auto reloaded = repo.GetDiagramByID(diagram->GetDiagramID());
        bool found = false;
        for (const auto& l : reloaded->GetDiagramLinks()) found = found || l->GetPath() == path;
        assert(found);

        auto seq = repo.CreateDiagram(pkg, "Secuencia", DiagramType::Sequence);
        assert(!DiagramLayout::LayeredLayout(*seq, repo));

        // --- left-to-right flow layout preserves orthogonality and zero overlap
        {
            std::vector<LayoutNode> lrNodes = {{1, 30, 30}, {2, 140, 60}, {3, 50, 50}, {4, 150, 60}, {5, 150, 60}, {6, 30, 30}};
            std::vector<LayoutEdge> lrEdges = {{1, 1, 2, true}, {2, 2, 3, true}, {3, 3, 4, true}, {4, 3, 5, true}, {5, 4, 6, true}, {6, 5, 6, true}};
            LayoutOptions lrOpts;
            lrOpts.leftToRight = true;
            const auto lrRes = layered_layout(lrNodes, lrEdges, lrOpts);
            const auto lrM = measure(lrNodes, lrEdges, lrRes);
            print("left-to-right", lrM);
            assert(lrM.diagonals == 0 && lrM.overlaps == 0 && lrM.throughNodes == 0 && lrM.collinear == 0);
            std::map<int, NodePlacement> at;
            for (const auto& n : lrRes.nodes) at[n.id] = n;
            assert(at[1].x < at[2].x && at[2].x < at[3].x && at[3].x < at[4].x && at[4].x < at[6].x);
        }

        // --- SequenceLayout aligns lifelines horizontally & spaces messages strictly in SeqNo order
        {
            auto addLL = [&](const char* name, int x) {
                Element e;
                e.SetName(name);
                e.SetType(ObjectType::Lifeline);
                e.SetPackageID(pkg);
                auto s = repo.AddElement(e);
                auto o = std::make_shared<DiagramObject>();
                o->SetElementID(s->GetElementID());
                o->SetLeft(x); o->SetRight(x + 110); o->SetTop(-20); o->SetBottom(-260);
                repo.AddElementToDiagram(*seq, o);
                return s;
            };
            auto l1 = addLL("Actor", 500);
            auto l2 = addLL("Control", 10);
            Connector m1, m2;
            m1.SetType(ConnectorType::Message); m1.SetClientID(l2->GetElementID()); m1.SetSupplierID(l1->GetElementID());
            m1.SetName("pedir()"); m1.SetSequenceNo(1); m1.SetStartY(-90); m1.SetEndY(-90); m1.SetDiagramID(seq->GetDiagramID());
            m2.SetType(ConnectorType::Message); m2.SetClientID(l1->GetElementID()); m2.SetSupplierID(l2->GetElementID());
            m2.SetName("ok"); m2.SetSequenceNo(2); m2.SetStartY(-100); m2.SetEndY(-100); m2.SetDiagramID(seq->GetDiagramID());
            auto c1 = repo.AddConnector(m1);
            auto c2 = repo.AddConnector(m2);
            auto lk1 = std::make_shared<DiagramLink>(); lk1->SetConnectorID(c1->GetConnectorID()); repo.AddConnectorToDiagram(*seq, lk1);
            auto lk2 = std::make_shared<DiagramLink>(); lk2->SetConnectorID(c2->GetConnectorID()); repo.AddConnectorToDiagram(*seq, lk2);
            assert(DiagramLayout::SequenceLayout(*seq, repo));
            assert(c1->GetStartY() == -140 && c2->GetStartY() == -192);
        }

        // --- ForceDirectedLayout normalizes origin to (minLeft=40, maxTop=-40)
        {
            DiagramLayout::ForceDirectedLayout(*diagram, repo, 40);
            int minL = 1 << 30, maxT = -(1 << 30);
            for (const auto& o : diagram->GetDiagramObjects()) {
                minL = std::min(minL, o->GetLeft());
                maxT = std::max(maxT, o->GetTop());
            }
            assert(minL >= 30 && minL <= 50 && maxT <= -30 && maxT >= -50);
        }

        repo.CloseFile();
        std::filesystem::remove(file);
        std::cout << "  [OK] repository adapter + LR + SequenceLayout + ForceDirected normalization\n";
    }

    std::cout << "All layered layout tests passed\n";
    return 0;
}
