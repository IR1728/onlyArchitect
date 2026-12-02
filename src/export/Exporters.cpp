#include "ea/export/Exporters.hpp"
#include "ea/diagram/SequenceModel.hpp"
#include "ea/editor/FeatureText.hpp"
#include "ea/xmi/Xmi.hpp"
#include "ea/core/Utils.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace ea {

// ============================================================================
// PlantUML Exporter
// ============================================================================

std::string PlantUMLExporter::ExportDiagram(const Diagram& diagram, Repository& repo) {
    std::ostringstream uml;
    uml << "@startuml\n";
    uml << "title " << diagram.GetName() << "\n\n";
    uml << "skinparam classAttributeIconSize 0\n";
    uml << "skinparam monochrome false\n\n";

    std::unordered_set<int> exported_element_ids;

    // Export Elements in this diagram
    for (size_t i = 0; i < diagram.GetDiagramObjects().size(); ++i) {
        auto dobj = diagram.GetDiagramObjects().GetAt(static_cast<short>(i));
        if (!dobj) continue;
        auto elem = repo.GetElementByID(dobj->GetElementID());
        if (!elem) continue;

        exported_element_ids.insert(elem->GetElementID());

        std::string type_kw = "class";
        if (elem->GetType() == ObjectType::Interface) type_kw = "interface";
        else if (elem->GetType() == ObjectType::Enumeration) type_kw = "enum";
        else if (elem->GetType() == ObjectType::Package) type_kw = "package";
        else if (elem->GetType() == ObjectType::Component) type_kw = "component";
        else if (elem->GetType() == ObjectType::UseCase) type_kw = "usecase";
        else if (elem->GetType() == ObjectType::Actor) type_kw = "actor";
        else if (elem->GetType() == ObjectType::Note) type_kw = "note";

        if (elem->GetType() == ObjectType::Note) {
            uml << "note \"" << utils::replace_all(elem->GetNotes(), "\n", "\\n") << "\" as E" << elem->GetElementID() << "\n\n";
            continue;
        }

        uml << type_kw << " \"" << elem->GetName() << "\" as E" << elem->GetElementID();
        if (!elem->GetStereotype().empty()) {
            uml << " <<" << elem->GetStereotype() << ">>";
        }
        uml << " {\n";

        // Attributes
        for (size_t a = 0; a < elem->GetAttributes().size(); ++a) {
            auto attr = elem->GetAttributes().GetAt(static_cast<short>(a));
            if (!attr) continue;
            char vis = '+';
            if (attr->GetVisibility() == Scope::Private) vis = '-';
            else if (attr->GetVisibility() == Scope::Protected) vis = '#';
            else if (attr->GetVisibility() == Scope::Package) vis = '~';
            uml << "  " << vis << " " << attr->GetName() << " : " << attr->GetType() << "\n";
        }

        // Methods
        for (size_t m = 0; m < elem->GetMethods().size(); ++m) {
            auto meth = elem->GetMethods().GetAt(static_cast<short>(m));
            if (!meth) continue;
            char vis = '+';
            if (meth->GetVisibility() == Scope::Private) vis = '-';
            else if (meth->GetVisibility() == Scope::Protected) vis = '#';
            else if (meth->GetVisibility() == Scope::Package) vis = '~';
            uml << "  " << vis << " " << meth->GetName() << "() : " << meth->GetReturnType() << "\n";
        }

        uml << "}\n\n";
    }

    // Export Connectors
    for (size_t i = 0; i < diagram.GetDiagramLinks().size(); ++i) {
        auto dlink = diagram.GetDiagramLinks().GetAt(static_cast<short>(i));
        if (!dlink || dlink->IsHidden()) continue;
        auto conn = repo.GetConnectorByID(dlink->GetConnectorID());
        if (!conn) continue;

        if (exported_element_ids.find(conn->GetClientID()) == exported_element_ids.end() ||
            exported_element_ids.find(conn->GetSupplierID()) == exported_element_ids.end()) {
            continue;
        }

        std::string arrow = "-->";
        switch (conn->GetType()) {
            case ConnectorType::Generalization: arrow = "--|>"; break;
            case ConnectorType::Realization: arrow = "..|>"; break;
            case ConnectorType::Dependency: arrow = "..>"; break;
            case ConnectorType::Composition: arrow = "*--"; break;
            case ConnectorType::Aggregation: arrow = "o--"; break;
            case ConnectorType::NoteLink: arrow = ".."; break;
            default: arrow = "-->"; break;
        }

        uml << "E" << conn->GetClientID() << " " << arrow << " E" << conn->GetSupplierID();
        if (!conn->GetName().empty()) {
            uml << " : " << conn->GetName();
        }
        uml << "\n";
    }

    uml << "@enduml\n";
    return uml.str();
}

std::string PlantUMLExporter::ExportPackage(const Package& package, [[maybe_unused]] Repository& repo) {
    std::ostringstream uml;
    uml << "@startuml\n";
    uml << "title Package: " << package.GetName() << "\n\n";

    for (size_t i = 0; i < package.GetElements().size(); ++i) {
        auto elem = package.GetElements().GetAt(static_cast<short>(i));
        if (!elem) continue;
        uml << "class \"" << elem->GetName() << "\" as E" << elem->GetElementID() << " {\n";
        for (size_t a = 0; a < elem->GetAttributes().size(); ++a) {
            auto attr = elem->GetAttributes().GetAt(static_cast<short>(a));
            if (attr) uml << "  + " << attr->GetName() << " : " << attr->GetType() << "\n";
        }
        for (size_t m = 0; m < elem->GetMethods().size(); ++m) {
            auto meth = elem->GetMethods().GetAt(static_cast<short>(m));
            if (meth) uml << "  + " << meth->GetName() << "() : " << meth->GetReturnType() << "\n";
        }
        uml << "}\n";
    }

    uml << "@enduml\n";
    return uml.str();
}

bool PlantUMLExporter::ExportDiagramToFile(const Diagram& diagram, Repository& repo, const std::string& path) {
    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << ExportDiagram(diagram, repo);
    return true;
}

// ============================================================================
// JSON Exporter
// ============================================================================

static void SerializePackageJSON(std::ostringstream& ss, const Package& pkg, Repository& repo, int indent = 2);

static void SerializeElementJSON(std::ostringstream& ss, const Element& elem, int indent = 4) {
    std::string ind(indent, ' ');
    ss << ind << "{\n";
    ss << ind << "  \"id\": " << elem.GetElementID() << ",\n";
    ss << ind << "  \"guid\": \"" << elem.GetElementGUID() << "\",\n";
    ss << ind << "  \"name\": \"" << utils::escape_json(elem.GetName()) << "\",\n";
    ss << ind << "  \"type\": \"" << to_string(elem.GetType()) << "\",\n";
    ss << ind << "  \"stereotype\": \"" << utils::escape_json(elem.GetStereotype()) << "\",\n";
    ss << ind << "  \"status\": \"" << utils::escape_json(elem.GetStatus()) << "\",\n";
    ss << ind << "  \"notes\": \"" << utils::escape_json(elem.GetNotes()) << "\",\n";

    // Attributes
    ss << ind << "  \"attributes\": [\n";
    for (size_t i = 0; i < elem.GetAttributes().size(); ++i) {
        auto a = elem.GetAttributes().GetAt(static_cast<short>(i));
        if (!a) continue;
        ss << ind << "    {\"id\": " << a->GetAttributeID()
           << ", \"name\": \"" << utils::escape_json(a->GetName()) << "\""
           << ", \"type\": \"" << utils::escape_json(a->GetType()) << "\""
           << ", \"scope\": \"" << to_string(a->GetVisibility()) << "\"}"
           << (i + 1 < elem.GetAttributes().size() ? "," : "") << "\n";
    }
    ss << ind << "  ],\n";

    // Methods
    ss << ind << "  \"methods\": [\n";
    for (size_t i = 0; i < elem.GetMethods().size(); ++i) {
        auto m = elem.GetMethods().GetAt(static_cast<short>(i));
        if (!m) continue;
        ss << ind << "    {\"id\": " << m->GetMethodID()
           << ", \"name\": \"" << utils::escape_json(m->GetName()) << "\""
           << ", \"return_type\": \"" << utils::escape_json(m->GetReturnType()) << "\""
           << ", \"scope\": \"" << to_string(m->GetVisibility()) << "\"}"
           << (i + 1 < elem.GetMethods().size() ? "," : "") << "\n";
    }
    ss << ind << "  ]\n";
    ss << ind << "}";
}

static void SerializePackageJSON(std::ostringstream& ss, const Package& pkg, Repository& repo, int indent) {
    std::string ind(indent, ' ');
    ss << ind << "{\n";
    ss << ind << "  \"id\": " << pkg.GetPackageID() << ",\n";
    ss << ind << "  \"guid\": \"" << pkg.GetPackageGUID() << "\",\n";
    ss << ind << "  \"name\": \"" << utils::escape_json(pkg.GetName()) << "\",\n";

    // Elements
    ss << ind << "  \"elements\": [\n";
    for (size_t i = 0; i < pkg.GetElements().size(); ++i) {
        auto elem = pkg.GetElements().GetAt(static_cast<short>(i));
        if (!elem) continue;
        SerializeElementJSON(ss, *elem, indent + 4);
        if (i + 1 < pkg.GetElements().size()) ss << ",";
        ss << "\n";
    }
    ss << ind << "  ],\n";

    // Sub-packages
    ss << ind << "  \"packages\": [\n";
    for (size_t i = 0; i < pkg.GetPackages().size(); ++i) {
        auto sub = pkg.GetPackages().GetAt(static_cast<short>(i));
        if (!sub) continue;
        SerializePackageJSON(ss, *sub, repo, indent + 4);
        if (i + 1 < pkg.GetPackages().size()) ss << ",";
        ss << "\n";
    }
    ss << ind << "  ]\n";
    ss << ind << "}";
}

std::string JSONExporter::ExportRepository(Repository& repo) {
    std::ostringstream ss;
    ss << "{\n  \"repository\": {\n    \"version\": \"" << repo.GetLibraryVersion() << "\",\n";
    ss << "    \"models\": [\n";
    for (size_t i = 0; i < repo.GetModels().size(); ++i) {
        auto m = repo.GetModels().GetAt(static_cast<short>(i));
        if (!m) continue;
        SerializePackageJSON(ss, *m, repo, 6);
        if (i + 1 < repo.GetModels().size()) ss << ",";
        ss << "\n";
    }
    ss << "    ]\n  }\n}\n";
    return ss.str();
}

bool JSONExporter::ExportRepositoryToFile(Repository& repo, const std::string& path) {
    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << ExportRepository(repo);
    return true;
}

// ============================================================================
// XMI Exporter (UML 2.5 / XMI 2.1)
// ============================================================================

std::string XMIExporter::ExportPackageXMI(const Package& package, Repository& repo) {
    return xmi::export_package(repo, package).xml; // full UML 2.5.1 / XMI 2.5.1 (see ea/xmi/Xmi.hpp)
}

bool XMIExporter::ExportPackageXMIToFile(const Package& package, Repository& repo, const std::string& path) {
    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << ExportPackageXMI(package, repo);
    return true;
}

// ============================================================================
// Mermaid Exporter (classDiagram, sequenceDiagram, stateDiagram-v2, flowchart)
// ============================================================================

namespace {

std::string mermaid_id(int elementId, const std::string& name) {
    std::string out;
    for (unsigned char ch : name) {
        if (std::isalnum(ch) || ch == '_') out.push_back(static_cast<char>(ch));
        else if (ch == ' ' || ch == '-') out.push_back('_');
    }
    if (out.empty() || !std::isalpha(static_cast<unsigned char>(out.front()))) {
        out = "E" + std::to_string(elementId) + (out.empty() ? "" : "_" + out);
    }
    return out;
}

std::string mermaid_escape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        if (ch == '"') out += "'";
        else if (ch == '\r') continue;
        else if (ch == '\n') out += " ";
        else out.push_back(ch);
    }
    return out;
}

char mermaid_vis(Scope s) {
    switch (s) {
        case Scope::Private: return '-';
        case Scope::Protected: return '#';
        case Scope::Package: return '~';
        case Scope::Public: break;
    }
    return '+';
}

} // namespace

std::string MermaidExporter::ExportDiagram(const Diagram& diagram, Repository& repo) {
    std::ostringstream ss;
    const DiagramType dtype = diagram.GetType();
    std::unordered_map<int, std::string> ids;
    std::vector<std::shared_ptr<Element>> elems;
    std::unordered_set<int> seenIds;

    for (size_t i = 0; i < diagram.GetDiagramObjects().size(); ++i) {
        auto dobj = diagram.GetDiagramObjects().GetAt(static_cast<short>(i));
        if (!dobj) continue;
        auto elem = repo.GetElementByID(dobj->GetElementID());
        if (!elem || !seenIds.insert(elem->GetElementID()).second) continue;
        elems.push_back(elem);
        std::string id = mermaid_id(elem->GetElementID(), elem->GetName());
        // Ensure unique identifier per element even if two elements share a name
        for (const auto& [otherId, otherStr] : ids) {
            if (otherStr == id) {
                id += "_" + std::to_string(elem->GetElementID());
                break;
            }
        }
        ids[elem->GetElementID()] = id;
    }

    auto collectLinks = [&]() {
        std::vector<std::shared_ptr<Connector>> conns;
        for (size_t i = 0; i < diagram.GetDiagramLinks().size(); ++i) {
            auto dlink = diagram.GetDiagramLinks().GetAt(static_cast<short>(i));
            if (!dlink || dlink->IsHidden()) continue;
            auto conn = repo.GetConnectorByID(dlink->GetConnectorID());
            if (!conn) continue;
            if (ids.count(conn->GetClientID()) && ids.count(conn->GetSupplierID())) {
                conns.push_back(conn);
            }
        }
        return conns;
    };

    if (dtype == DiagramType::Sequence || dtype == DiagramType::Communication) {
        ss << "sequenceDiagram\n";
        ss << "    %% " << mermaid_escape(diagram.GetName()) << "\n";
        for (const auto& e : elems) {
            if (!sequence::is_lifeline_kind(e->GetType())) continue;
            const std::string& id = ids[e->GetElementID()];
            const std::string kw = (e->GetType() == ObjectType::Actor) ? "actor" : "participant";
            ss << "    " << kw << " " << id << " as " << mermaid_escape(e->GetName()) << "\n";
        }
        auto conns = collectLinks();
        std::sort(conns.begin(), conns.end(), [](const auto& a, const auto& b) {
            if (a->GetSequenceNo() != b->GetSequenceNo()) return a->GetSequenceNo() < b->GetSequenceNo();
            return sequence::message_y(*a) < sequence::message_y(*b);
        });
        for (const auto& c : conns) {
            const std::string& src = ids[c->GetClientID()];
            const std::string& dst = ids[c->GetSupplierID()];
            const auto sort = sequence::message_sort(*c);
            std::string arrow = "->>";
            if (sort == sequence::MessageSort::Asynchronous) arrow = "-)";
            else if (sort == sequence::MessageSort::Reply) arrow = "-->>";
            const std::string label = mermaid_escape(c->GetName());
            ss << "    " << src << arrow << dst << ": " << (label.empty() ? "message" : label) << "\n";
        }
        return ss.str();
    }

    if (dtype == DiagramType::Statechart) {
        ss << "stateDiagram-v2\n";
        ss << "    %% " << mermaid_escape(diagram.GetName()) << "\n";
        for (const auto& e : elems) {
            if (e->GetType() == ObjectType::InitialNode || e->GetType() == ObjectType::FinalState) continue;
            ss << "    state \"" << mermaid_escape(e->GetName()) << "\" as " << ids[e->GetElementID()] << "\n";
        }
        for (const auto& c : collectLinks()) {
            auto srcElem = repo.GetElementByID(c->GetClientID());
            auto dstElem = repo.GetElementByID(c->GetSupplierID());
            const std::string src = (srcElem && srcElem->GetType() == ObjectType::InitialNode) ? "[*]" : ids[c->GetClientID()];
            const std::string dst = (dstElem && dstElem->GetType() == ObjectType::FinalState) ? "[*]" : ids[c->GetSupplierID()];
            ss << "    " << src << " --> " << dst;
            if (!c->GetName().empty()) ss << " : " << mermaid_escape(c->GetName());
            ss << "\n";
        }
        return ss.str();
    }

    if (dtype == DiagramType::Logical || dtype == DiagramType::Object || dtype == DiagramType::Package) {
        ss << "classDiagram\n";
        ss << "    %% " << mermaid_escape(diagram.GetName()) << "\n";
        for (const auto& e : elems) {
            const std::string& id = ids[e->GetElementID()];
            if (e->GetType() == ObjectType::Note) {
                const std::string body = mermaid_escape(e->GetNotes().empty() ? e->GetName() : e->GetNotes());
                ss << "    note \"" << body << "\"\n";
                continue;
            }
            ss << "    class " << id << " {\n";
            if (!e->GetStereotype().empty()) {
                ss << "        <<" << mermaid_escape(e->GetStereotype()) << ">>\n";
            } else if (e->GetType() == ObjectType::Interface) {
                ss << "        <<interface>>\n";
            } else if (e->GetType() == ObjectType::Enumeration) {
                ss << "        <<enumeration>>\n";
            }
            for (size_t j = 0; j < e->GetAttributes().size(); ++j) {
                if (auto a = e->GetAttributes().GetAt(static_cast<short>(j))) {
                    ss << "        " << mermaid_vis(a->GetVisibility()) << a->GetName();
                    if (!a->GetType().empty()) ss << " : " << a->GetType();
                    ss << "\n";
                }
            }
            for (size_t j = 0; j < e->GetMethods().size(); ++j) {
                if (auto m = e->GetMethods().GetAt(static_cast<short>(j))) {
                    const std::string params = editor::format_parameters(m->GetParameters());
                    ss << "        " << mermaid_vis(m->GetVisibility()) << m->GetName() << "(" << params << ")";
                    if (!m->GetReturnType().empty()) ss << " " << m->GetReturnType();
                    ss << "\n";
                }
            }
            ss << "    }\n";
        }
        for (const auto& c : collectLinks()) {
            const std::string& src = ids[c->GetClientID()];
            const std::string& dst = ids[c->GetSupplierID()];
            std::string arrow = "-->";
            switch (c->GetType()) {
                case ConnectorType::Generalization: arrow = "--|>"; break;
                case ConnectorType::Realization: arrow = "..|>"; break;
                case ConnectorType::Composition: arrow = "*--"; break;
                case ConnectorType::Aggregation: arrow = "o--"; break;
                case ConnectorType::Dependency:
                case ConnectorType::Usage:
                case ConnectorType::Abstraction: arrow = "..>"; break;
                default: arrow = (c->GetDirection() == "Unspecified") ? "--" : "-->"; break;
            }
            ss << "    " << src;
            if (!c->GetClientMultiplicity().empty()) ss << " \"" << mermaid_escape(c->GetClientMultiplicity()) << "\"";
            ss << " " << arrow << " ";
            if (!c->GetSupplierMultiplicity().empty()) ss << "\"" << mermaid_escape(c->GetSupplierMultiplicity()) << "\" ";
            ss << dst;
            if (!c->GetName().empty() || !c->GetStereotype().empty()) {
                ss << " : ";
                if (!c->GetStereotype().empty()) ss << "<<" << mermaid_escape(c->GetStereotype()) << ">> ";
                ss << mermaid_escape(c->GetName());
            }
            ss << "\n";
        }
        return ss.str();
    }

    // Activity, Use Case, Component, Deployment, Analysis, etc. -> flowchart TD
    ss << "flowchart TD\n";
    ss << "    %% " << mermaid_escape(diagram.GetName()) << "\n";
    for (const auto& e : elems) {
        if (e->GetType() == ObjectType::ActivityPartition || e->GetType() == ObjectType::Boundary) continue;
        const std::string& id = ids[e->GetElementID()];
        const std::string label = mermaid_escape(e->GetName().empty() ? to_string(e->GetType()) : e->GetName());
        switch (e->GetType()) {
            case ObjectType::Decision:
            case ObjectType::MergeNode:
                ss << "    " << id << "{\"" << label << "\"}\n";
                break;
            case ObjectType::InitialNode:
            case ObjectType::FinalState:
                ss << "    " << id << "((\"" << label << "\"))\n";
                break;
            case ObjectType::UseCase:
            case ObjectType::Activity:
            case ObjectType::Action:
            case ObjectType::ExceptionHandler:
                ss << "    " << id << "([\"" << label << "\"])\n";
                break;
            case ObjectType::Node:
            case ObjectType::Device:
            case ObjectType::ExecutionEnvironment:
                ss << "    " << id << "[[\"" << label << "\"]]\n";
                break;
            default:
                ss << "    " << id << "[\"" << label << "\"]\n";
                break;
        }
    }
    for (const auto& c : collectLinks()) {
        const std::string& src = ids[c->GetClientID()];
        const std::string& dst = ids[c->GetSupplierID()];
        const bool dashed = (c->GetType() == ConnectorType::Dependency || c->GetType() == ConnectorType::Realization ||
                             c->GetType() == ConnectorType::UseCaseLink || c->GetType() == ConnectorType::NoteLink);
        std::string label;
        if (!c->GetStereotype().empty()) label += "<<" + mermaid_escape(c->GetStereotype()) + ">> ";
        label += mermaid_escape(c->GetName());
        if (label.empty()) {
            ss << "    " << src << (dashed ? " -.-> " : " --> ") << dst << "\n";
        } else {
            ss << "    " << src << (dashed ? " -. \"" : " -- \"") << label << (dashed ? "\" .-> " : "\" --> ") << dst << "\n";
        }
    }
    return ss.str();
}

bool MermaidExporter::ExportDiagramToFile(const Diagram& diagram, Repository& repo, const std::string& path) {
    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << ExportDiagram(diagram, repo);
    return static_cast<bool>(out);
}

} // namespace ea
