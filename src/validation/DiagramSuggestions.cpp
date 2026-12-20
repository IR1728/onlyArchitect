#include "ea/validation/DiagramSuggestions.hpp"
#include "ea/validation/ConnectionRules.hpp"
#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>

namespace ea::validation {

namespace {

bool is_container_type(ObjectType t) {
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

bool is_robustness_stereotype(const std::string& st) {
    std::string lower = st;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower == "boundary" || lower == "control" || lower == "entity";
}

struct ScreenBox {
    int elementId{0};
    int left{0}, top{0}, right{0}, bottom{0};
    ObjectType type{ObjectType::Unknown};
    bool isContainer{false};

    int cx() const { return (left + right) / 2; }
    int cy() const { return (top + bottom) / 2; }
    long long area() const {
        return 1LL * std::max(1, right - left) * std::max(1, bottom - top);
    }
    bool containsCenterOf(const ScreenBox& other) const {
        return other.cx() >= left && other.cx() <= right &&
               other.cy() >= top && other.cy() <= bottom;
    }
};

std::string safe_name(const std::shared_ptr<Element>& e, const char* fallback) {
    return (e && !e->GetName().empty()) ? e->GetName() : fallback;
}

} // namespace

std::vector<DiagramSuggestion> analyze_diagram(const Diagram& diagram, Repository& repo) {
    std::vector<DiagramSuggestion> out;
    const DiagramType dt = diagram.GetType();

    // Collect visible symbols in screen coords (y downwards)
    std::vector<ScreenBox> boxes;
    std::unordered_map<int, std::shared_ptr<Element>> elemsById;
    for (const auto& obj : diagram.GetDiagramObjects()) {
        if (!obj) continue;
        auto elem = repo.GetElementByID(obj->GetElementID());
        if (!elem) continue;
        const int left = std::min(obj->GetLeft(), obj->GetRight());
        const int right = std::max(obj->GetLeft(), obj->GetRight());
        const int top = -std::max(obj->GetTop(), obj->GetBottom());
        const int bottom = -std::min(obj->GetTop(), obj->GetBottom());
        const ObjectType t = elem->GetType();
        boxes.push_back({obj->GetElementID(), left, top, right, bottom, t, is_container_type(t)});
        elemsById[obj->GetElementID()] = elem;
    }

    // Collect visible connectors on this diagram
    std::unordered_set<int> connectedElemIds;
    std::vector<std::shared_ptr<Connector>> visibleConns;
    for (const auto& link : diagram.GetDiagramLinks()) {
        if (!link || link->IsHidden()) continue;
        auto conn = repo.GetConnectorByID(link->GetConnectorID());
        if (!conn) continue;
        visibleConns.push_back(conn);
        connectedElemIds.insert(conn->GetClientID());
        connectedElemIds.insert(conn->GetSupplierID());
    }

    // 1. Overlapping non-container sibling symbols (> 8 px on both axes)
    // Skip sequence lifelines (their vertical stems naturally span height and stay checked separately)
    if (dt != DiagramType::Sequence && dt != DiagramType::Timing) {
        int overlapPairs = 0;
        for (size_t i = 0; i < boxes.size(); ++i) {
            if (boxes[i].isContainer || boxes[i].type == ObjectType::Note || boxes[i].type == ObjectType::Text) continue;
            for (size_t j = i + 1; j < boxes.size(); ++j) {
                if (boxes[j].isContainer || boxes[j].type == ObjectType::Note || boxes[j].type == ObjectType::Text) continue;
                const int ox = std::min(boxes[i].right, boxes[j].right) - std::max(boxes[i].left, boxes[j].left);
                const int oy = std::min(boxes[i].bottom, boxes[j].bottom) - std::max(boxes[i].top, boxes[j].top);
                if (ox > 8 && oy > 8) ++overlapPairs;
            }
        }
        if (overlapPairs > 0) {
            out.push_back({
                SuggestionSeverity::Warning,
                SuggestionQuickFix::AutoLayout,
                0, 0,
                overlapPairs == 1 ? "Hay 1 par de elementos encimados"
                                  : "Hay " + std::to_string(overlapPairs) + " pares de elementos encimados",
                "Usa Auto-Layout para separarlos automáticamente."
            });
        }
    }

    // 2. Empty Classes (0 attrs and 0 ops, skipping robustness stereotypes) on Class/Logical diagrams
    if (dt == DiagramType::Logical) {
        for (const auto& b : boxes) {
            if (b.type != ObjectType::Class) continue;
            auto e = elemsById[b.elementId];
            if (!e || is_robustness_stereotype(e->GetStereotype())) continue;
            if (e->GetAttributes().size() == 0 && e->GetMethods().size() == 0) {
                out.push_back({
                    SuggestionSeverity::Tip,
                    SuggestionQuickFix::EditElement,
                    b.elementId, 0,
                    "Clase sin atributos ni métodos: " + safe_name(e, "(sin nombre)"),
                    "Haz clic para agregar sus responsabilidades."
                });
            }
        }
    }

    // 3. Associations / Aggregations / Compositions without multiplicities on Class diagrams
    if (dt == DiagramType::Logical) {
        for (const auto& c : visibleConns) {
            if (!has_end_multiplicity(c->GetType())) continue;
            if (c->GetClientMultiplicity().empty() && c->GetSupplierMultiplicity().empty()) {
                const auto src = repo.GetElementByID(c->GetClientID());
                const auto dst = repo.GetElementByID(c->GetSupplierID());
                out.push_back({
                    SuggestionSeverity::Tip,
                    SuggestionQuickFix::EditConnector,
                    0, c->GetConnectorID(),
                    "Relación sin multiplicidad: " + safe_name(src, "?") + " — " + safe_name(dst, "?"),
                    "Define multiplicidades (ej. 1, 0..*, 1..*)."
                });
            }
        }
    }

    // 4 & 5. Use Case checks: unconnected actors + use cases outside system boundary
    if (dt == DiagramType::UseCase) {
        std::vector<ScreenBox> boundaries;
        for (const auto& b : boxes) {
            if (b.type == ObjectType::Boundary) boundaries.push_back(b);
        }
        for (const auto& b : boxes) {
            auto e = elemsById[b.elementId];
            if (b.type == ObjectType::Actor && !connectedElemIds.count(b.elementId)) {
                out.push_back({
                    SuggestionSeverity::Warning,
                    SuggestionQuickFix::EditElement,
                    b.elementId, 0,
                    "Actor sin conectar: " + safe_name(e, "Actor"),
                    "Asócialo con al menos un caso de uso."
                });
            }
            if (b.type == ObjectType::UseCase && !boundaries.empty()) {
                const bool insideAny = std::any_of(boundaries.begin(), boundaries.end(),
                                                   [&](const ScreenBox& bd) { return bd.containsCenterOf(b); });
                if (!insideAny) {
                    out.push_back({
                        SuggestionSeverity::Warning,
                        SuggestionQuickFix::AutoLayout,
                        b.elementId, 0,
                        "Caso de uso fuera de la frontera: " + safe_name(e, "Caso de uso"),
                        "Muévelo dentro del sistema o ajusta la frontera."
                    });
                }
            }
        }
    }

    // 6. Unnamed messages on Sequence diagrams
    if (dt == DiagramType::Sequence) {
        for (const auto& c : visibleConns) {
            if (c->GetType() != ConnectorType::Message) continue;
            if (c->GetName().empty()) {
                const std::string seq = c->GetSequenceNo() > 0 ? "#" + std::to_string(c->GetSequenceNo()) : "";
                out.push_back({
                    SuggestionSeverity::Warning,
                    SuggestionQuickFix::EditConnector,
                    0, c->GetConnectorID(),
                    "Mensaje sin nombre " + seq,
                    "Haz clic para describir la llamada o respuesta."
                });
            }
        }
    }

    // 7. Isolated Action / State nodes on Activity / Statechart diagrams (>= 2 elements)
    if ((dt == DiagramType::Activity || dt == DiagramType::Statechart) && boxes.size() >= 2) {
        for (const auto& b : boxes) {
            if (b.type != ObjectType::Action && b.type != ObjectType::State) continue;
            if (!connectedElemIds.count(b.elementId)) {
                auto e = elemsById[b.elementId];
                out.push_back({
                    SuggestionSeverity::Tip,
                    SuggestionQuickFix::EditElement,
                    b.elementId, 0,
                    std::string(b.type == ObjectType::Action ? "Acción aislada: " : "Estado aislado: ") +
                        safe_name(e, "(sin nombre)"),
                    "Conéctalo al flujo del diagrama."
                });
            }
        }
    }

    std::stable_sort(out.begin(), out.end(), [](const DiagramSuggestion& a, const DiagramSuggestion& b) {
        return static_cast<int>(a.severity) > static_cast<int>(b.severity); // Warnings first
    });
    return out;
}

} // namespace ea::validation
