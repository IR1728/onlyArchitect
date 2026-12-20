#include "ea/diagram/DiagramLayout.hpp"
#include <algorithm>
#include "ea/core/Utils.hpp"
#include "ea/diagram/LayeredLayout.hpp"
#include "ea/diagram/SequenceModel.hpp"
#include <cmath>
#include <limits>
#include <unordered_map>
#include <vector>

namespace ea {

void DiagramLayout::Layout(Diagram& diagram, Repository& repo, LayoutAlgorithm algo) {
    switch (algo) {
        case LayoutAlgorithm::Layered:
            LayeredLayout(diagram, repo);
            break;
        case LayoutAlgorithm::ForceDirected:
            ForceDirectedLayout(diagram, repo);
            break;
        case LayoutAlgorithm::Hierarchical:
            HierarchicalLayout(diagram, repo);
            break;
        case LayoutAlgorithm::Grid:
            GridLayout(diagram);
            break;
    }
}

void DiagramLayout::GridLayout(Diagram& diagram, int columns, int cell_w, int cell_h) {
    if (columns <= 0) columns = 4;
    std::vector<std::shared_ptr<DiagramObject>> items;
    for (const auto& obj : diagram.GetDiagramObjects()) {
        if (obj) items.push_back(obj);
    }
    if (items.empty()) return;

    const int cols = std::max(1, std::min(columns, static_cast<int>(items.size())));
    const int rows = (static_cast<int>(items.size()) + cols - 1) / cols;
    std::vector<int> colW(static_cast<size_t>(cols), cell_w);
    std::vector<int> rowH(static_cast<size_t>(rows), cell_h);

    for (size_t i = 0; i < items.size(); ++i) {
        const int r = static_cast<int>(i) / cols;
        const int c = static_cast<int>(i) % cols;
        const int w = items[i]->GetWidth() > 0 ? items[i]->GetWidth() : 120;
        const int h = items[i]->GetHeight() > 0 ? items[i]->GetHeight() : 80;
        colW[static_cast<size_t>(c)] = std::max(colW[static_cast<size_t>(c)], w);
        rowH[static_cast<size_t>(r)] = std::max(rowH[static_cast<size_t>(r)], h);
    }

    constexpr int Gap = 60;
    std::vector<int> colX(static_cast<size_t>(cols), 40);
    for (int c = 1; c < cols; ++c) colX[static_cast<size_t>(c)] = colX[static_cast<size_t>(c - 1)] + colW[static_cast<size_t>(c - 1)] + Gap;
    std::vector<int> rowY(static_cast<size_t>(rows), 40);
    for (int r = 1; r < rows; ++r) rowY[static_cast<size_t>(r)] = rowY[static_cast<size_t>(r - 1)] + rowH[static_cast<size_t>(r - 1)] + Gap;

    for (size_t i = 0; i < items.size(); ++i) {
        const int r = static_cast<int>(i) / cols;
        const int c = static_cast<int>(i) % cols;
        const int w = items[i]->GetWidth() > 0 ? items[i]->GetWidth() : 120;
        const int h = items[i]->GetHeight() > 0 ? items[i]->GetHeight() : 80;

        const int left = colX[static_cast<size_t>(c)];
        const int top = -rowY[static_cast<size_t>(r)];
        items[i]->SetLeft(left);
        items[i]->SetTop(top);
        items[i]->SetRight(left + w);
        items[i]->SetBottom(top - h);
    }
}

void DiagramLayout::ForceDirectedLayout(Diagram& diagram, Repository& repo, int iterations) {
    struct Node {
        std::shared_ptr<DiagramObject> dobj;
        double x{0.0};
        double y{0.0};
        double vx{0.0};
        double vy{0.0};
        double width{120.0};
        double height{80.0};
    };

    std::vector<Node> nodes;
    std::unordered_map<int, size_t> elem_to_node;

    for (size_t i = 0; i < diagram.GetDiagramObjects().size(); ++i) {
        const auto& dobj = diagram.GetDiagramObjects()[i];
        if (!dobj) continue;

        Node n;
        n.dobj = dobj;
        n.width = dobj->GetWidth() > 0 ? dobj->GetWidth() : 120.0;
        n.height = dobj->GetHeight() > 0 ? dobj->GetHeight() : 80.0;
        n.x = dobj->GetLeft() + n.width / 2.0;
        n.y = dobj->GetTop() - n.height / 2.0;

        elem_to_node[dobj->GetElementID()] = nodes.size();
        nodes.push_back(n);
    }

    if (nodes.empty()) return;

    // Box-size-aware simulation parameters
    const double k_repulse = 65000.0;
    const double k_spring = 0.05;
    const double damping = 0.85;

    for (int iter = 0; iter < iterations; ++iter) {
        // 1. Repulsion between all pairs
        for (size_t i = 0; i < nodes.size(); ++i) {
            for (size_t j = i + 1; j < nodes.size(); ++j) {
                double dx = nodes[i].x - nodes[j].x;
                double dy = nodes[i].y - nodes[j].y;
                if (std::abs(dx) < 1.0 && std::abs(dy) < 1.0) {
                    dx = 10.0 * static_cast<double>(j - i);
                    dy = 5.0;
                }
                double dist_sq = dx * dx + dy * dy;
                if (dist_sq < 100.0) dist_sq = 100.0;
                double dist = std::sqrt(dist_sq);

                const double minSpan = (nodes[i].width + nodes[j].width + nodes[i].height + nodes[j].height) * 0.25 + 60.0;
                double force = k_repulse / dist_sq;
                if (dist < minSpan) force *= 1.8;
                double fx = (dx / dist) * force;
                double fy = (dy / dist) * force;

                nodes[i].vx += fx;
                nodes[i].vy += fy;
                nodes[j].vx -= fx;
                nodes[j].vy -= fy;
            }
        }

        // 2. Attraction along connectors (desired distance respects both box sizes)
        for (size_t i = 0; i < diagram.GetDiagramLinks().size(); ++i) {
            const auto& link = diagram.GetDiagramLinks()[i];
            if (!link) continue;
            auto conn = repo.GetConnectorByID(link->GetConnectorID());
            if (!conn) continue;

            auto it1 = elem_to_node.find(conn->GetClientID());
            auto it2 = elem_to_node.find(conn->GetSupplierID());
            if (it1 == elem_to_node.end() || it2 == elem_to_node.end()) continue;

            Node& n1 = nodes[it1->second];
            Node& n2 = nodes[it2->second];

            double dx = n2.x - n1.x;
            double dy = n2.y - n1.y;
            double dist = std::sqrt(dx * dx + dy * dy);
            if (dist < 1.0) dist = 1.0;

            const double desired = std::max(220.0, (n1.width + n2.width) * 0.5 + 70.0);
            double force = k_spring * (dist - desired);
            double fx = (dx / dist) * force;
            double fy = (dy / dist) * force;

            n1.vx += fx;
            n1.vy += fy;
            n2.vx -= fx;
            n2.vy -= fy;
        }

        // 3. Update positions with damping
        for (auto& n : nodes) {
            n.x += n.vx;
            n.y += n.vy;
            n.vx *= damping;
            n.vy *= damping;
        }
    }

    // 4. Short overlap-separation pass so boxes never sit on top of each other
    constexpr double Pad = 30.0;
    for (int pass = 0; pass < 12; ++pass) {
        bool anyOverlap = false;
        for (size_t i = 0; i < nodes.size(); ++i) {
            for (size_t j = i + 1; j < nodes.size(); ++j) {
                const double overlapX = (nodes[i].width + nodes[j].width) * 0.5 + Pad - std::abs(nodes[i].x - nodes[j].x);
                const double overlapY = (nodes[i].height + nodes[j].height) * 0.5 + Pad - std::abs(nodes[i].y - nodes[j].y);
                if (overlapX > 0 && overlapY > 0) {
                    anyOverlap = true;
                    if (overlapX < overlapY) {
                        const double push = overlapX * 0.5 + 1.0;
                        const double dir = nodes[i].x <= nodes[j].x ? -1.0 : 1.0;
                        nodes[i].x += dir * push;
                        nodes[j].x -= dir * push;
                    } else {
                        const double push = overlapY * 0.5 + 1.0;
                        const double dir = nodes[i].y <= nodes[j].y ? -1.0 : 1.0;
                        nodes[i].y += dir * push;
                        nodes[j].y -= dir * push;
                    }
                }
            }
        }
        if (!anyOverlap) break;
    }

    // 5. Normalize origin to (minLeft = 40, maxTop = -40) and snap to 10px grid
    double minLeft = std::numeric_limits<double>::max();
    double maxTop = -std::numeric_limits<double>::max();
    for (const auto& n : nodes) {
        minLeft = std::min(minLeft, n.x - n.width * 0.5);
        maxTop = std::max(maxTop, n.y + n.height * 0.5);
    }
    const double shiftX = 40.0 - minLeft;
    const double shiftY = -40.0 - maxTop;
    auto snap10 = [](double v) { return static_cast<int>(std::lround(v / 10.0) * 10); };

    for (const auto& n : nodes) {
        const int w = static_cast<int>(std::lround(n.width));
        const int h = static_cast<int>(std::lround(n.height));
        const int left = snap10(n.x - n.width * 0.5 + shiftX);
        const int top = snap10(n.y + n.height * 0.5 + shiftY);
        n.dobj->SetLeft(left);
        n.dobj->SetRight(left + w);
        n.dobj->SetTop(top);
        n.dobj->SetBottom(top - h);
    }
}

void DiagramLayout::HierarchicalLayout(Diagram& diagram, Repository& repo) {
    LayeredLayout(diagram, repo);
}

namespace {

// Symbols that can be drawn around others (their contents are laid out inside them)
bool is_container(ObjectType t) {
    switch (t) {
        case ObjectType::Boundary:
        case ObjectType::Package:
        case ObjectType::Node:
        case ObjectType::Device:
        case ObjectType::ExecutionEnvironment:
        case ObjectType::Component:
        case ObjectType::ActivityPartition:
        case ObjectType::State:
        case ObjectType::StateMachine:
        case ObjectType::Activity:
            return true;
        default:
            return false;
    }
}

// Removes the SX/SY/EX/EY anchor offsets: the new bend points decide where a line meets a symbol
std::string without_anchors(const std::string& geometry) {
    const auto dollar = geometry.find('$');
    const std::string head = dollar == std::string::npos ? geometry : geometry.substr(0, dollar);
    std::string out;
    for (const auto& part : utils::split(head, ';')) {
        const std::string key = part.substr(0, part.find('='));
        if (part.empty() || key == "SX" || key == "SY" || key == "EX" || key == "EY") continue;
        out += part + ";";
    }
    if (dollar != std::string::npos) out += geometry.substr(dollar);
    return out;
}

} // namespace

bool DiagramLayout::LayeredLayout(Diagram& diagram, Repository& repo) {
    if (diagram.GetType() == DiagramType::Sequence || diagram.GetType() == DiagramType::Timing) return false;

    struct Box {
        std::shared_ptr<DiagramObject> obj;
        int left, top, right, bottom; // screen coordinates
        bool container;
    };
    std::vector<Box> boxes;
    for (const auto& obj : diagram.GetDiagramObjects()) {
        if (!obj) continue;
        auto elem = repo.GetElementByID(obj->GetElementID());
        const int left = std::min(obj->GetLeft(), obj->GetRight()), right = std::max(obj->GetLeft(), obj->GetRight());
        const int top = -std::max(obj->GetTop(), obj->GetBottom()), bottom = -std::min(obj->GetTop(), obj->GetBottom());
        boxes.push_back({obj, left, top, right, bottom, elem && is_container(elem->GetType())});
    }
    if (boxes.empty()) return false;

    std::vector<layout::LayoutNode> nodes;
    for (size_t i = 0; i < boxes.size(); ++i) {
        const auto& b = boxes[i];
        const int bArea = std::max(1, b.right - b.left) * std::max(1, b.bottom - b.top);
        const int cx = (b.left + b.right) / 2;
        const int cy = (b.top + b.bottom) / 2;
        // The smallest container enclosing this symbol's center is drawn around it
        // (keeps children nested even if they poke slightly across a boundary edge).
        int parent = 0;
        long long parentArea = -1;
        for (size_t j = 0; j < boxes.size(); ++j) {
            const auto& c = boxes[j];
            if (i == j || !c.container) continue;
            const long long area = 1LL * (c.right - c.left) * (c.bottom - c.top);
            const bool centerInside = cx >= c.left && cx <= c.right && cy >= c.top && cy <= c.bottom && area > bArea;
            if (centerInside && (parentArea < 0 || area < parentArea)) {
                parent = c.obj->GetElementID();
                parentArea = area;
            }
        }
        nodes.push_back({b.obj->GetElementID(), std::max(b.right - b.left, 20), std::max(b.bottom - b.top, 20), parent});
    }

    std::vector<layout::LayoutEdge> edges;
    std::unordered_map<int, std::shared_ptr<DiagramLink>> links;
    for (const auto& link : diagram.GetDiagramLinks()) {
        if (!link || link->IsHidden()) continue;
        auto conn = repo.GetConnectorByID(link->GetConnectorID());
        if (!conn) continue;
        edges.push_back({link->GetConnectorID(), conn->GetClientID(), conn->GetSupplierID(),
                         layout::client_above(conn->GetType(), conn->GetStereotype())});
        links[link->GetConnectorID()] = link;
    }

    layout::LayoutOptions opts;
    const DiagramType dt = diagram.GetType();
    opts.leftToRight = (dt == DiagramType::UseCase || dt == DiagramType::Activity ||
                        dt == DiagramType::Statechart || dt == DiagramType::Component ||
                        dt == DiagramType::Deployment);

    const auto result = layout::layered_layout(nodes, edges, opts);
    std::unordered_map<int, const layout::NodePlacement*> placed;
    for (const auto& p : result.nodes) placed[p.id] = &p;
    for (const auto& b : boxes) {
        auto it = placed.find(b.obj->GetElementID());
        if (it == placed.end()) continue;
        const auto& p = *it->second;
        b.obj->SetLeft(p.x);
        b.obj->SetRight(p.x + p.width);
        b.obj->SetTop(-p.y);
        b.obj->SetBottom(-(p.y + p.height));
    }
    for (const auto& r : result.routes) {
        auto it = links.find(r.id);
        if (it == links.end()) continue;
        it->second->SetPath(layout::to_ea_path(r.points));
        it->second->SetGeometry(without_anchors(it->second->GetGeometry()));
    }
    return true;
}

bool DiagramLayout::SequenceLayout(Diagram& diagram, Repository& repo) {
    if (diagram.GetType() != DiagramType::Sequence && diagram.GetType() != DiagramType::Communication &&
        diagram.GetType() != DiagramType::Timing) {
        return false;
    }

    std::vector<std::shared_ptr<DiagramObject>> lifelines;
    for (const auto& obj : diagram.GetDiagramObjects()) {
        if (!obj) continue;
        auto elem = repo.GetElementByID(obj->GetElementID());
        if (elem && sequence::is_lifeline_kind(elem->GetType())) {
            lifelines.push_back(obj);
        }
    }
    if (lifelines.empty()) return false;

    std::stable_sort(lifelines.begin(), lifelines.end(), [](const auto& a, const auto& b) {
        return a->GetLeft() < b->GetLeft();
    });

    std::vector<std::shared_ptr<Connector>> messages;
    for (const auto& link : diagram.GetDiagramLinks()) {
        if (!link || link->IsHidden()) continue;
        auto conn = repo.GetConnectorByID(link->GetConnectorID());
        if (conn && conn->GetType() == ConnectorType::Message) {
            messages.push_back(conn);
        }
    }
    std::stable_sort(messages.begin(), messages.end(), [](const auto& a, const auto& b) {
        if (a->GetSequenceNo() != b->GetSequenceNo()) return a->GetSequenceNo() < b->GetSequenceNo();
        return sequence::message_y(*a) < sequence::message_y(*b);
    });

    constexpr int TopY = 48;
    constexpr int FirstMsgY = 140;
    constexpr int MsgStep = 52;
    constexpr int StartX = 60;
    constexpr int LifelineGap = 90;

    int lastMsgY = FirstMsgY;
    for (size_t i = 0; i < messages.size(); ++i) {
        const int y = FirstMsgY + static_cast<int>(i) * MsgStep;
        messages[i]->SetSequenceNo(static_cast<int>(i) + 1);
        sequence::set_message_y(*messages[i], y);
        messages[i]->SetDiagramID(diagram.GetDiagramID());
        lastMsgY = y;
    }

    const int lifelineHeight = std::max(340, lastMsgY + 60 - TopY);
    int cursorX = StartX;
    for (const auto& obj : lifelines) {
        const int w = std::max(obj->GetWidth(), 90);
        obj->SetLeft(cursorX);
        obj->SetRight(cursorX + w);
        obj->SetTop(-TopY);
        obj->SetBottom(-(TopY + lifelineHeight));
        cursorX += w + LifelineGap;
    }
    return true;
}

} // namespace ea
