#include "ea/puml/PumlImport.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <unordered_map>
#include "ea/core/Utils.hpp"
#include "ea/diagram/LayeredLayout.hpp"
#include "ea/diagram/SequenceModel.hpp"
#include "ea/editor/FeatureText.hpp"
#include "ea/model/Attribute.hpp"
#include "ea/model/Method.hpp"

namespace ea::puml {

namespace {

using utils::trim;
using Visibility = ::ea::Scope;

constexpr int RootPackage = 0; // PackagePlan index of the package that holds the import
constexpr size_t MaxListedWarnings = 25;

// ------------------------------------------------------------------------------------ text helpers

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool starts_with(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

bool ends_with(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string first_word(std::string_view s) {
    size_t i = 0;
    while (i < s.size() && (std::isalpha(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
    return lower(s.substr(0, i));
}

// Identifier characters: letters, digits, '_', '.', '$' and any UTF-8 byte (accented names)
bool is_ident(char c) {
    const auto u = static_cast<unsigned char>(c);
    return std::isalnum(u) || c == '_' || c == '.' || c == '$' || u >= 0x80;
}

bool is_body(char c) {
    return c == '-' || c == '.';
}

bool is_direction(const std::string& w) {
    static const std::set<std::string> words = {"up", "down", "left", "right", "u", "d", "l", "r", "le", "ri", "do"};
    return words.count(w) > 0;
}

std::string unquote(std::string s) {
    s = trim(s);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') return s.substr(1, s.size() - 2);
    return s;
}

// PlantUML writes line breaks in names and labels as "\n"
std::string unescape(const std::string& s) {
    return utils::replace_all(utils::replace_all(s, "\\n", "\n"), "\\t", " ");
}

// Removes the first <<stereotype>> and returns it; further ones are dropped
std::string take_stereotype(std::string& s) {
    std::string stereotype;
    for (size_t a = s.find("<<"); a != std::string::npos; a = s.find("<<")) {
        const size_t b = s.find(">>", a + 2);
        if (b == std::string::npos) break;
        if (stereotype.empty()) stereotype = trim(s.substr(a + 2, b - a - 2));
        s.erase(a, b + 2 - a);
    }
    // "(S,#color) Name" spot syntax inside a stereotype
    if (!stereotype.empty() && stereotype.front() == '(') {
        const size_t close = stereotype.find(')');
        stereotype = close == std::string::npos ? "" : trim(stereotype.substr(close + 1));
    }
    return stereotype;
}

// Drops "#color", "##[style]color", "order 10" and similar decorations of a declaration
void strip_decorations(std::string& s) {
    std::string out;
    std::istringstream in(s);
    bool skipNext = false;
    for (std::string tok; in >> tok;) {
        if (skipNext) {
            skipNext = false;
            continue;
        }
        if (tok.front() == '#') continue;
        if (tok == "order") {
            skipNext = true;
            continue;
        }
        if (!out.empty()) out += ' ';
        out += tok;
    }
    // Quoted names with spaces survive because >> splits on whitespace but rejoins with one space
    s = out;
}

// ----------------------------------------------------------------------------- relation syntax

struct Endpoint {
    enum class Shape { Plain, Quoted, UseCase, Actor, Component, Pseudo } shape{Shape::Plain};
    std::string text;
};

std::optional<Endpoint> read_endpoint(std::string_view s, size_t& i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    if (i >= s.size()) return std::nullopt;
    Endpoint e;
    auto closed = [&](char close, Endpoint::Shape shape) -> std::optional<Endpoint> {
        const size_t end = s.find(close, i + 1);
        if (end == std::string_view::npos || end == i + 1) return std::nullopt;
        e.shape = shape;
        e.text = std::string(s.substr(i + 1, end - i - 1));
        i = end + 1;
        return e;
    };
    switch (s[i]) {
        case '"': return closed('"', Endpoint::Shape::Quoted);
        case '(': return closed(')', Endpoint::Shape::UseCase);
        case ':': return closed(':', Endpoint::Shape::Actor);
        case '[': {
            auto r = closed(']', Endpoint::Shape::Component);
            if (r && r->text == "*") r->shape = Endpoint::Shape::Pseudo;
            return r;
        }
        default: break;
    }
    const size_t start = i;
    while (i < s.size() && is_ident(s[i])) {
        // A '.' only belongs to the name when another name character follows ("pkg.Class", not "A ..> B")
        if (s[i] == '.' && (i + 1 >= s.size() || s[i + 1] == '.' || !is_ident(s[i + 1]))) break;
        ++i;
    }
    if (i == start) return std::nullopt;
    e.text = std::string(s.substr(start, i - start));
    return e;
}

std::optional<std::string> read_quoted(std::string_view s, size_t& i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    if (i >= s.size() || s[i] != '"') return std::nullopt;
    const size_t end = s.find('"', i + 1);
    if (end == std::string_view::npos) return std::nullopt;
    std::string q(s.substr(i + 1, end - i - 1));
    i = end + 1;
    return q;
}

// Arrow such as "<|--", "..>", "*--", "-[#red]->", "-up->", "->>", "--o"; empty when there is none
std::string read_arrow(std::string_view s, size_t& i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    const size_t start = i;
    std::string out;
    while (i < s.size()) {
        const char c = s[i];
        if (c == '[' && !out.empty() && (is_body(out.back()) || (i > 0 && std::isalpha(static_cast<unsigned char>(s[i - 1]))))) { // style: -[#red]-> -left[x]->
            const size_t end = s.find(']', i);
            if (end == std::string_view::npos) break;
            i = end + 1;
            continue;
        }
        if (std::strchr("<>|*#}{+^-./\\", c) != nullptr && c != '\0') {
            out += c;
            ++i;
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(c))) {
            size_t j = i;
            while (j < s.size() && std::isalpha(static_cast<unsigned char>(s[j]))) ++j;
            const std::string w = lower(s.substr(i, j - i));
            const bool prevBody = !out.empty() && is_body(out.back());
            const bool nextBody = j < s.size() && (is_body(s[j]) || s[j] == '[');
            const bool nextEnd = j >= s.size() || std::isspace(static_cast<unsigned char>(s[j])) || s[j] == '"';
            if (prevBody && nextBody && is_direction(w)) {
                i = j;
                continue;
            }
            if ((w == "o" || w == "x") && ((out.empty() && nextBody) || (prevBody && nextEnd))) {
                out += w;
                i = j;
                continue;
            }
        }
        break;
    }
    if (out.find_first_of("-.") == std::string::npos) {
        i = start;
        return "";
    }
    return out;
}

struct Arrow {
    std::string head; // left of the line
    std::string tail; // right of the line
    bool dashed{false};
    int dashes{0};
};

Arrow analyse(const std::string& token) {
    Arrow a;
    const size_t first = token.find_first_of("-.");
    const size_t last = token.find_last_of("-.");
    a.head = token.substr(0, first);
    a.tail = token.substr(last + 1);
    for (size_t k = first; k <= last; ++k) {
        if (token[k] == '.') a.dashed = true;
        if (token[k] == '-') ++a.dashes;
    }
    return a;
}

struct Relation {
    Endpoint left, right;
    std::string leftMult, rightMult, arrow, label;
};

std::optional<Relation> parse_relation(std::string_view line) {
    Relation r;
    size_t i = 0;
    auto left = read_endpoint(line, i);
    if (!left) return std::nullopt;
    r.left = *left;
    if (auto m = read_quoted(line, i)) r.leftMult = *m;
    r.arrow = read_arrow(line, i);
    if (r.arrow.empty()) return std::nullopt;
    if (auto m = read_quoted(line, i)) r.rightMult = *m;
    auto right = read_endpoint(line, i);
    if (!right) return std::nullopt;
    r.right = *right;
    std::string rest = trim(line.substr(i));
    // Sequence activation shortcuts after the target: ++ -- ** !!
    while (!rest.empty() && std::strchr("+-*!", rest.front()) != nullptr) rest.erase(0, 1);
    rest = trim(rest);
    if (!rest.empty() && rest.front() != ':') return std::nullopt;
    if (!rest.empty()) r.label = trim(rest.substr(1));
    return r;
}

// ----------------------------------------------------------------------------- diagram kind

enum class Kind { Class, UseCase, Component, State, Sequence, Activity };

DiagramType diagram_type(Kind k) {
    switch (k) {
        case Kind::UseCase: return DiagramType::UseCase;
        case Kind::Component: return DiagramType::Component;
        case Kind::State: return DiagramType::Statechart;
        case Kind::Sequence: return DiagramType::Sequence;
        case Kind::Activity: return DiagramType::Activity;
        case Kind::Class: break;
    }
    return DiagramType::Logical;
}

Kind detect_kind(const std::vector<std::string>& lines) {
    static const std::set<std::string> classWords = {"class", "interface", "enum", "abstract", "annotation", "struct",
                                                     "exception", "protocol", "namespace", "metaclass", "stereotype"};
    static const std::set<std::string> seqWords = {"participant", "boundary", "control", "collections", "queue", "activate",
                                                   "deactivate", "autonumber", "alt", "loop", "opt", "par", "critical",
                                                   "return", "ref", "destroy", "group", "break"};
    static const std::set<std::string> componentWords = {"component", "node", "artifact", "cloud", "port", "portin", "portout"};
    bool activity = false, state = false, sequence = false, cls = false, usecase = false, component = false;
    bool classArrows = false, arrows = false;
    for (const auto& t : lines) {
        const std::string w = first_word(t);
        if (t == "start" || t == "stop" || t == "endif" || t == "repeat" || starts_with(t, "if (") || starts_with(t, "while (") ||
            (t.size() > 2 && t.front() == ':' && t.back() == ';'))
            activity = true;
        if (t.find("[*]") != std::string::npos || w == "state") state = true;
        if (seqWords.count(w) || starts_with(t, "==") || t == "..." || t == "|||") sequence = true;
        if (classWords.count(w)) cls = true;
        if (w == "usecase") usecase = true;
        if (componentWords.count(w)) component = true;
        if (auto r = parse_relation(t)) {
            arrows = true;
            const Arrow a = analyse(r->arrow);
            const std::string ends = a.head + a.tail;
            if (ends.find('|') != std::string::npos || ends.find('*') != std::string::npos || ends.find('o') != std::string::npos ||
                a.dashed || (a.head.empty() && a.tail.empty()) || !r->leftMult.empty() || !r->rightMult.empty())
                classArrows = true;
            using S = Endpoint::Shape;
            if (r->left.shape == S::UseCase || r->right.shape == S::UseCase) usecase = true;
            if (r->left.shape == S::Component || r->right.shape == S::Component) component = true;
        } else if (t.size() > 2 && t.front() == '(' && t.find(')') != std::string::npos) {
            usecase = true;
        }
    }
    if (activity && !cls) return Kind::Activity;
    if (state) return Kind::State;
    if (sequence && !cls && !usecase) return Kind::Sequence;
    if (usecase) return Kind::UseCase;
    if (component && !cls) return Kind::Component;
    if (cls || classArrows) return Kind::Class;
    if (arrows) return Kind::Sequence; // as PlantUML: "A -> B" alone is a sequence diagram
    return Kind::Class;
}

// --------------------------------------------------------------------------------- the plans

struct PackagePlan {
    std::string name;
    int parent{RootPackage};
    int createdId{0};
};

struct ElementPlan {
    std::shared_ptr<Element> proto = std::make_shared<Element>();
    int package{RootPackage};
    int container{-1}; // element (boundary, node, ...) drawn around this one
    int createdId{0};
    int x{0}, y{0}, w{0}, h{0}; // layout, screen coordinates (y down)
    int order{0};               // declaration order inside its diagram
};

struct RelationshipPlan {
    int client{-1}, supplier{-1};
    Connector proto;
    std::string path; // bend points on the diagram (t_diagramlinks.Path)
};

struct DiagramPlan {
    std::string name;
    Kind kind{Kind::Class};
    std::vector<int> elements;      // drawing order: frames first
    std::vector<int> relationships;
};

// ----------------------------------------------------------------------------- the importer

class Importer {
public:
    Importer(Repository& repo, int target) : m_repo(repo), m_target(target) {}

    ImportResult run(std::string_view text, const std::string& defaultName) {
        m_packages.push_back({defaultName, -1, 0});
        auto blocks = split_blocks(text);
        if (blocks.empty()) {
            m_result.error = "El archivo no contiene ningún diagrama PlantUML (@startuml ... @enduml).";
            return m_result;
        }
        for (auto& b : blocks) {
            if (!parse_block(b)) return m_result;
        }
        if (m_diagrams.empty()) {
            if (m_result.error.empty()) m_result.error = "No se encontró ningún diagrama que importar.";
            return m_result;
        }
        if (!m_diagrams.front().name.empty()) m_packages[RootPackage].name = m_diagrams.front().name;
        if (!write()) return m_result;
        finish_warnings();
        m_result.ok = true;
        return m_result;
    }

private:
    struct Block {
        std::string name;
        std::vector<std::pair<int, std::string>> lines; // (line number, trimmed text)
    };

    // Splits the document into @startuml blocks, without comments. Text outside any block is ignored
    // unless the document has no @startuml at all.
    std::vector<Block> split_blocks(std::string_view text) {
        std::vector<Block> blocks;
        std::istringstream in{std::string(text)};
        bool any = text.find("@start") != std::string_view::npos;
        bool inside = !any;
        bool inComment = false;
        if (inside) blocks.emplace_back();
        int number = 0;
        for (std::string raw; std::getline(in, raw);) {
            ++number;
            if (!raw.empty() && raw.back() == '\r') raw.pop_back();
            std::string t = trim(raw);
            if (inComment) {
                const size_t end = t.find("'/");
                if (end == std::string::npos) continue;
                inComment = false;
                t = trim(t.substr(end + 2));
            }
            if (const size_t open = t.find("/'"); open != std::string::npos) {
                const size_t close = t.find("'/", open + 2);
                if (close == std::string::npos) {
                    inComment = true;
                    t = trim(t.substr(0, open));
                } else {
                    t = trim(t.substr(0, open) + t.substr(close + 2));
                }
            }
            if (t.empty() || t.front() == '\'') continue;
            const std::string w = lower(t);
            if (starts_with(w, "@start")) {
                if (!starts_with(w, "@startuml")) {
                    warn(number, "Bloque " + t + " no soportado: omitido.");
                    inside = false;
                    continue;
                }
                inside = true;
                blocks.emplace_back();
                blocks.back().name = unquote(t.substr(9));
                continue;
            }
            if (starts_with(w, "@end")) {
                inside = false;
                continue;
            }
            if (inside) blocks.back().lines.emplace_back(number, t);
        }
        return blocks;
    }

    // ------------------------------------------------------------------ per-block parse state
    struct Scope {
        enum class Type { Package, Container, Ignored } type;
        int index; // package plan or container element
    };

    Kind m_kind{Kind::Class};
    DiagramPlan* m_diagram{nullptr};
    std::unordered_map<std::string, int> m_keys; // alias / name → element plan
    std::vector<Scope> m_scopes;
    int m_initial{-1}, m_final{-1};

    // sequence state
    int m_cursorY{0};
    int m_messageNo{0};
    std::vector<std::pair<int, int>> m_calls; // (caller, callee) of open synchronous calls
    struct OpenFragment {
        int element;
        int top;
        std::set<int> lifelines;
    };
    std::vector<OpenFragment> m_fragments;

    int current_package() const {
        for (auto it = m_scopes.rbegin(); it != m_scopes.rend(); ++it) {
            if (it->type == Scope::Type::Package) return it->index;
        }
        return RootPackage;
    }

    int current_container() const {
        for (auto it = m_scopes.rbegin(); it != m_scopes.rend(); ++it) {
            if (it->type == Scope::Type::Container) return it->index;
        }
        return -1;
    }

    bool parse_block(Block& block) {
        std::vector<std::string> texts;
        texts.reserve(block.lines.size());
        for (const auto& [n, t] : block.lines) texts.push_back(t);
        m_kind = detect_kind(texts);
        if (m_kind == Kind::Activity) {
            m_result.error = "Los diagramas de actividad de PlantUML aún no se pueden importar. "
                             "Se admiten diagramas de clases, casos de uso, componentes, estados y secuencia.";
            return false;
        }

        m_diagrams.push_back({block.name, m_kind, {}, {}});
        m_diagram = &m_diagrams.back();
        m_keys.clear();
        m_scopes.clear();
        m_initial = m_final = -1;
        m_cursorY = 130;
        m_messageNo = 0;
        m_calls.clear();
        m_fragments.clear();

        int body = -1;      // class whose { member list } is open
        bool enumBody = false;
        int note = -1;      // note collecting lines until "end note"
        std::string skipUntil;
        int skipDepth = 0;   // skinparam { ... } blocks

        for (const auto& [number, t] : block.lines) {
            const std::string w = lower(t);
            if (skipDepth > 0) {
                if (t.find('{') != std::string::npos) ++skipDepth;
                if (t.find('}') != std::string::npos) --skipDepth;
                continue;
            }
            if (!skipUntil.empty()) {
                if (starts_with(w, skipUntil)) skipUntil.clear();
                continue;
            }
            if (note >= 0) {
                if (w == "end note" || w == "endnote" || w == "end rnote" || w == "end hnote") {
                    note = -1;
                    continue;
                }
                auto& n = *m_elements[static_cast<size_t>(note)].proto;
                n.SetNotes(n.GetNotes().empty() ? t : n.GetNotes() + "\n" + t);
                continue;
            }
            if (body >= 0) {
                if (t == "}") {
                    body = -1;
                    continue;
                }
                add_member(body, t, enumBody);
                continue;
            }
            if (parse_line(number, t, w, body, enumBody, note, skipUntil, skipDepth)) continue;
            warn(number, "no reconocida: " + t);
        }
        if (body >= 0) warn(block.lines.empty() ? 0 : block.lines.back().first, "falta '}' al final de un clasificador.");

        if (m_kind == Kind::Sequence) finish_sequence();
        else layout();
        return true;
    }

    // One statement outside member lists. Returns false when the line is not understood.
    bool parse_line(int number, const std::string& t, const std::string& w, int& body, bool& enumBody, int& note,
                    std::string& skipUntil, int& skipDepth) {
        const std::string word = first_word(t);

        // --- directives and decorations that carry no model
        if (t.front() == '!' || word == "hide" || word == "show" || word == "remove" || word == "restore" || word == "scale" ||
            word == "left" || word == "top" || word == "allowmixing" || word == "caption" || word == "newpage" ||
            word == "skin" || word == "set" || word == "mainframe" || word == "footbox" || word == "autoactivate" ||
            word == "activate" || word == "deactivate" || word == "autonumber" || word == "hnote" || word == "rnote" ||
            word == "delay" || t == "..." || t == "|||" || starts_with(t, "==") || starts_with(t, "||")) {
            if ((word == "hnote" || word == "rnote") && t.find(':') == std::string::npos) skipUntil = "end";
            return true;
        }
        if (word == "skinparam" || word == "style") {
            if (t.find('{') != std::string::npos && t.find('}') == std::string::npos) skipDepth = 1;
            return true;
        }
        if (w == "<style>") {
            skipUntil = "</style>";
            return true;
        }
        if (word == "title") {
            std::string title = trim(t.substr(5));
            if (title.empty()) {
                skipUntil = "end title";
                return true;
            }
            m_diagram->name = unescape(unquote(title));
            return true;
        }
        if (word == "legend" || ((word == "center" || word == "right") && w.find("legend") != std::string::npos)) {
            skipUntil = "endlegend";
            return true;
        }
        if (word == "header" || word == "footer" || word == "center" || word == "right") {
            const std::string what = w.find("footer") != std::string::npos ? "footer" : "header";
            if (w == what || ends_with(w, " " + what)) skipUntil = "end" + what; // multi-line form
            return true;
        }

        // --- scopes
        if (t == "}") {
            if (m_scopes.empty()) return true;
            m_scopes.pop_back();
            return true;
        }
        if (word == "together" || (t == "{")) {
            m_scopes.push_back({Scope::Type::Ignored, 0});
            return true;
        }

        // --- notes
        if (word == "note") return parse_note(number, t, note, skipUntil);
        if (word == "ref") {
            warn(number, "referencia a interacción (ref) omitida.");
            if (t.find(':') == std::string::npos) skipUntil = "end";
            return true;
        }

        // --- sequence specifics
        if (m_kind == Kind::Sequence) {
            if (parse_sequence_statement(number, t, word)) return true;
        }

        // --- declarations
        if (parse_declaration(number, t, w, body, enumBody)) return true;

        // --- relations / messages ("& A -> B": message in parallel with the previous one)
        if (auto r = parse_relation(starts_with(t, "& ") ? trim(t.substr(2)) : t)) {
            if (m_kind == Kind::Sequence) return add_message(*r);
            return add_relation(number, *r);
        }

        // --- shorthand declarations: ":Actor: as A", "(Use case) as UC", "[Component] as C"
        if (std::strchr(":([", t.front()) != nullptr) {
            size_t i = 0;
            auto e = read_endpoint(t, i);
            if (e && e->shape != Endpoint::Shape::Plain && e->shape != Endpoint::Shape::Pseudo) {
                std::string rest = trim(std::string_view(t).substr(i));
                const std::string stereotype = take_stereotype(rest);
                strip_decorations(rest);
                std::string alias;
                if (starts_with(lower(rest), "as ")) alias = trim(rest.substr(3));
                else if (!rest.empty()) return false;
                const ObjectType type = default_type(e->shape);
                const int idx = declare(unescape(e->text), alias, Declared{type, ""}, stereotype);
                const char open = t.front(), close = open == ':' ? ':' : open == '(' ? ')' : ']';
                m_keys[std::string(1, open) + unescape(e->text) + close] = idx;
                return true;
            }
        }

        // --- "Class : member"
        if (m_kind == Kind::Class || m_kind == Kind::State) {
            size_t i = 0;
            auto e = read_endpoint(t, i);
            std::string rest = e ? trim(std::string_view(t).substr(i)) : "";
            if (e && !rest.empty() && rest.front() == ':') {
                const int idx = resolve(*e, false);
                if (m_kind == Kind::State) {
                    auto& p = *m_elements[static_cast<size_t>(idx)].proto;
                    const std::string text = trim(rest.substr(1));
                    p.SetNotes(p.GetNotes().empty() ? text : p.GetNotes() + "\n" + text);
                } else {
                    add_member(idx, trim(rest.substr(1)), m_elements[static_cast<size_t>(idx)].proto->GetType() == ObjectType::Enumeration);
                }
                return true;
            }
        }
        return false;
    }

    // -------------------------------------------------------------------------- declarations

    struct Declared {
        ObjectType type;
        std::string stereotype;
        bool abstract{false};
        bool hasBody{false};   // { member list }
        bool container{false}; // { nested elements }
        bool package{false};   // package / namespace
    };

    std::optional<Declared> keyword_type(const std::string& keyword) const {
        const bool seq = m_kind == Kind::Sequence;
        const bool uc = m_kind == Kind::UseCase;
        if (keyword == "class") return Declared{ObjectType::Class, "", false, true};
        if (keyword == "abstract" || keyword == "abstract class") return Declared{ObjectType::Class, "", true, true};
        if (keyword == "interface") return Declared{ObjectType::Interface, "", false, !seq};
        if (keyword == "protocol") return Declared{ObjectType::Interface, "protocol", false, true};
        if (keyword == "enum") return Declared{ObjectType::Enumeration, "", false, true};
        if (keyword == "annotation") return Declared{ObjectType::Class, "annotation", false, true};
        if (keyword == "struct") return Declared{ObjectType::Class, "struct", false, true};
        if (keyword == "exception") return Declared{ObjectType::Class, "exception", false, true};
        if (keyword == "metaclass" || keyword == "stereotype") return Declared{ObjectType::Class, keyword, false, true};
        if (keyword == "object") return Declared{seq ? ObjectType::Lifeline : ObjectType::Object, "", false, !seq};
        if (keyword == "map" || keyword == "json") return Declared{ObjectType::Object, keyword, false, true};
        if (keyword == "entity") return seq ? Declared{ObjectType::Lifeline, "entity"} : Declared{ObjectType::Class, "entity", false, true};
        if (keyword == "participant") return Declared{ObjectType::Lifeline, ""};
        if (keyword == "actor") return Declared{ObjectType::Actor, ""};
        if (keyword == "boundary" || keyword == "control" || keyword == "collections" || keyword == "queue")
            return Declared{seq ? ObjectType::Lifeline : ObjectType::Class, keyword};
        if (keyword == "database")
            return seq ? Declared{ObjectType::Lifeline, "database"} : Declared{ObjectType::Component, "database", false, false, true};
        if (keyword == "usecase") return Declared{ObjectType::UseCase, ""};
        if (keyword == "component") return Declared{ObjectType::Component, "", false, false, true};
        if (keyword == "node") return Declared{ObjectType::Node, "", false, false, true};
        if (keyword == "artifact" || keyword == "file") return Declared{ObjectType::Artifact, ""};
        if (keyword == "port" || keyword == "portin" || keyword == "portout") return Declared{ObjectType::Port, ""};
        if (keyword == "state") return Declared{ObjectType::State, "", false, false, true};
        if (keyword == "rectangle") return uc ? Declared{ObjectType::Boundary, "", false, false, true}
                                               : Declared{ObjectType::Package, "", false, false, false, true};
        if (keyword == "package" || keyword == "namespace" || keyword == "folder" || keyword == "frame" || keyword == "cloud")
            return uc ? Declared{ObjectType::Boundary, "", false, false, true} : Declared{ObjectType::Package, "", false, false, false, true};
        return std::nullopt;
    }

    bool parse_declaration(int number, const std::string& t, const std::string& w, int& body, bool& enumBody) {
        std::string keyword = first_word(t);
        size_t pos = keyword.size();
        if (keyword == "abstract" && starts_with(w.substr(pos), " class")) {
            keyword = "abstract class";
            pos += 6;
        }
        auto decl = keyword_type(keyword);
        if (!decl || (pos < t.size() && !std::isspace(static_cast<unsigned char>(t[pos])))) return false;

        std::string rest = trim(t.substr(pos));
        if (rest.empty()) return false;
        bool opens = false;
        std::string inlineBody;
        if (const size_t brace = rest.find('{'); brace != std::string::npos && (decl->hasBody || decl->container || decl->package)) {
            const size_t close = rest.rfind('}');
            if (close != std::string::npos && close > brace) inlineBody = rest.substr(brace + 1, close - brace - 1);
            else opens = true;
            rest = trim(rest.substr(0, brace));
        }
        const std::string stereotype = take_stereotype(rest);
        if (!decl->package) {
            // extends / implements (Java-style class headers)
            for (const char* rel : {" implements ", " extends "}) {
                const size_t at = lower(rest).find(rel);
                if (at == std::string::npos) continue;
                m_pendingHeader.push_back({rel[2] == 'i', rest.substr(at + std::strlen(rel))});
                rest = trim(rest.substr(0, at));
            }
        }
        strip_decorations(rest);
        auto [name, alias] = split_alias(rest);
        if (name.empty()) return false;

        if (decl->package) {
            const int pkg = package_for(name);
            if (opens) m_scopes.push_back({Scope::Type::Package, pkg});
            m_pendingHeader.clear();
            return true;
        }

        const int idx = declare(name, alias, *decl, stereotype.empty() ? decl->stereotype : stereotype);
        for (auto& [implements, list] : m_pendingHeader) {
            for (auto& parent : utils::split(list, ',')) {
                Endpoint target;
                target.text = trim(parent);
                if (target.text.empty()) continue;
                const int p = resolve(target, true, implements ? ObjectType::Interface : ObjectType::Class);
                add_plan(idx, p, implements ? ConnectorType::Realization : ConnectorType::Generalization);
            }
        }
        m_pendingHeader.clear();

        if (!inlineBody.empty()) {
            for (auto& member : utils::split(inlineBody, ';')) {
                if (!trim(member).empty()) add_member(idx, trim(member), decl->type == ObjectType::Enumeration);
            }
        }
        if (opens) {
            if (decl->hasBody) {
                body = idx;
                enumBody = decl->type == ObjectType::Enumeration;
            } else {
                m_scopes.push_back({Scope::Type::Container, idx});
            }
        }
        (void)number;
        return true;
    }

    // "Name", "\"Long name\" as A", "A as \"Long name\"", "(Use case) as UC", ":Actor: as A"
    static std::pair<std::string, std::string> split_alias(const std::string& text) {
        auto clean = [](std::string s) {
            s = trim(s);
            if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '(' && s.back() == ')') ||
                                  (s.front() == ':' && s.back() == ':') || (s.front() == '[' && s.back() == ']')))
                s = s.substr(1, s.size() - 2);
            return unescape(trim(s));
        };
        const std::string l = lower(text);
        size_t at = std::string::npos;
        // " as " outside quotes
        bool quoted = false;
        for (size_t k = 0; k + 4 <= l.size(); ++k) {
            if (l[k] == '"') quoted = !quoted;
            if (!quoted && l.compare(k, 4, " as ") == 0) {
                at = k;
                break;
            }
        }
        if (at == std::string::npos) return {clean(text), ""};
        const std::string a = trim(text.substr(0, at)), b = trim(text.substr(at + 4));
        const bool aDisplay = !a.empty() && std::strchr("\"(:[", a.front()) != nullptr;
        const bool bDisplay = !b.empty() && std::strchr("\"(:[", b.front()) != nullptr;
        if (bDisplay && !aDisplay) return {clean(b), clean(a)};
        return {clean(a), clean(b)};
    }

    int package_for(const std::string& name) {
        int parent = current_package();
        // "a.b.c" namespaces nest
        const bool dotted = m_kind == Kind::Class && name.find(' ') == std::string::npos;
        for (auto& part : dotted ? utils::split(name, '.') : std::vector<std::string>{name}) {
            const std::string p = trim(part);
            if (p.empty()) continue;
            int found = -1;
            for (size_t k = 0; k < m_packages.size(); ++k) {
                if (m_packages[k].parent == parent && m_packages[k].name == p) found = static_cast<int>(k);
            }
            if (found < 0) {
                m_packages.push_back({p, parent, 0});
                found = static_cast<int>(m_packages.size()) - 1;
            }
            parent = found;
        }
        return parent;
    }

    int new_element(const std::string& name, ObjectType type, const std::string& stereotype) {
        ElementPlan plan;
        plan.proto->SetName(name);
        plan.proto->SetType(type);
        plan.proto->SetStereotype(stereotype);
        if (m_kind == Kind::State) {
            if (type == ObjectType::InitialNode) plan.proto->SetNType(3);
            if (type == ObjectType::FinalState) plan.proto->SetNType(4);
        }
        plan.package = current_package();
        plan.container = current_container();
        plan.order = static_cast<int>(m_diagram->elements.size());
        m_elements.push_back(std::move(plan));
        const int idx = static_cast<int>(m_elements.size()) - 1;
        m_diagram->elements.push_back(idx);
        return idx;
    }

    int declare(const std::string& name, const std::string& alias, const Declared& d, const std::string& stereotype) {
        // A declaration after an implicit use (relation first, "class X" later) refines that element
        int idx = -1;
        for (const auto& key : {alias, name}) {
            if (key.empty()) continue;
            if (auto it = m_keys.find(key); it != m_keys.end()) idx = it->second;
            if (idx >= 0) break;
        }
        if (idx < 0) {
            idx = new_element(name, d.type, stereotype);
        } else {
            auto& p = *m_elements[static_cast<size_t>(idx)].proto;
            p.SetName(name);
            p.SetType(d.type);
            if (!stereotype.empty()) p.SetStereotype(stereotype);
        }
        if (d.abstract) m_elements[static_cast<size_t>(idx)].proto->SetAbstract(true);
        m_keys[name] = idx;
        if (!alias.empty()) m_keys[alias] = idx;
        return idx;
    }

    ObjectType default_type(Endpoint::Shape shape) const {
        switch (shape) {
            case Endpoint::Shape::UseCase: return ObjectType::UseCase;
            case Endpoint::Shape::Actor: return ObjectType::Actor;
            case Endpoint::Shape::Component: return ObjectType::Component;
            default: break;
        }
        switch (m_kind) {
            case Kind::Sequence: return ObjectType::Lifeline;
            case Kind::State: return ObjectType::State;
            case Kind::Component: return ObjectType::Component;
            case Kind::UseCase: return ObjectType::UseCase;
            default: return ObjectType::Class;
        }
    }

    // Element for an endpoint, created on first use. `rightSide` picks the final state for [*].
    int resolve(const Endpoint& e, bool rightSide, std::optional<ObjectType> fallback = std::nullopt) {
        if (e.shape == Endpoint::Shape::Pseudo) {
            int& slot = rightSide ? m_final : m_initial;
            if (slot < 0) slot = new_element("", rightSide ? ObjectType::FinalState : ObjectType::InitialNode, "");
            return slot;
        }
        const std::string name = unescape(e.text);
        const std::string shaped = e.shape == Endpoint::Shape::UseCase   ? "(" + name + ")"
                                   : e.shape == Endpoint::Shape::Actor     ? ":" + name + ":"
                                   : e.shape == Endpoint::Shape::Component ? "[" + name + "]"
                                                                           : name;
        for (const auto& key : {shaped, name}) {
            if (auto it = m_keys.find(key); it != m_keys.end()) return it->second;
        }
        const int idx = new_element(name, fallback && e.shape == Endpoint::Shape::Plain ? *fallback : default_type(e.shape), "");
        m_keys[name] = idx;
        m_keys[shaped] = idx;
        return idx;
    }

    // ------------------------------------------------------------------------------- members

    static Visibility visibility_of(char c) {
        return c == '-' ? Visibility::Private : c == '#' ? Visibility::Protected : c == '~' ? Visibility::Package : Visibility::Public;
    }

    static bool take_modifier(std::string& s, const char* modifier) {
        const size_t at = s.find(modifier);
        if (at == std::string::npos) return false;
        s.erase(at, std::strlen(modifier));
        s = trim(s);
        return true;
    }

    static std::vector<Parameter> parse_params(const std::string& text) {
        const std::string inner = trim(text);
        if (inner.empty()) return {};
        auto parsed = editor::parse_parameters(inner);
        if (parsed.ok()) return parsed.parameters;
        std::vector<Parameter> out;
        for (auto& piece : utils::split(inner, ',')) {
            std::string p = trim(piece);
            if (p.empty()) continue;
            Parameter param;
            if (const size_t eq = p.find('='); eq != std::string::npos) {
                param.default_value = trim(p.substr(eq + 1));
                p = trim(p.substr(0, eq));
            }
            if (const size_t colon = p.find(':'); colon != std::string::npos) {
                param.name = trim(p.substr(0, colon));
                param.type = trim(p.substr(colon + 1));
            } else if (const size_t sp = p.find_last_of(' '); sp != std::string::npos) { // Java: "int a"
                param.type = trim(p.substr(0, sp));
                param.name = trim(p.substr(sp + 1));
            } else {
                param.name = p;
            }
            param.pos = static_cast<int>(out.size());
            out.push_back(std::move(param));
        }
        return out;
    }

    void add_member(int idx, std::string text, bool isEnum) {
        auto& e = *m_elements[static_cast<size_t>(idx)].proto;
        text = trim(text);
        if (text.empty() || text.front() == '\'') return;
        if (text.size() >= 2 && std::strchr("-=._", text[0]) && text[1] == text[0]) return; // separators -- == .. __
        if (isEnum && text.find('(') == std::string::npos) {
            while (!text.empty() && (text.back() == ',' || text.back() == ';')) text.pop_back();
            auto a = std::make_shared<Attribute>();
            a->SetName(trim(text));
            a->SetType("");
            a->SetPos(static_cast<int>(e.GetAttributes().size()));
            e.GetAttributes().AddExisting(a);
            return;
        }
        const bool isStatic = take_modifier(text, "{static}") || take_modifier(text, "{classifier}");
        const bool isAbstract = take_modifier(text, "{abstract}");
        take_modifier(text, "{field}");
        const bool forceMethod = take_modifier(text, "{method}");
        Visibility scope = Visibility::Public;
        bool explicitScope = false;
        if (!text.empty() && std::strchr("+-#~", text.front()) && text.size() > 1) {
            scope = visibility_of(text.front());
            explicitScope = true;
            text = trim(text.substr(1));
        }
        if (text.empty()) return;

        const size_t open = text.find('(');
        if (open != std::string::npos || forceMethod) {
            auto m = std::make_shared<Method>();
            const size_t close = text.rfind(')');
            std::string head = trim(text.substr(0, open));
            std::string params = open != std::string::npos && close != std::string::npos && close > open ? text.substr(open + 1, close - open - 1) : "";
            std::string after = close != std::string::npos ? trim(text.substr(close + 1)) : "";
            std::string ret;
            if (!after.empty() && after.front() == ':') ret = trim(after.substr(1));
            if (const size_t sp = head.find_last_of(' '); sp != std::string::npos) { // Java: "void foo()"
                if (ret.empty()) ret = trim(head.substr(0, sp));
                head = trim(head.substr(sp + 1));
            }
            m->SetName(head);
            m->SetVisibility(explicitScope ? scope : Visibility::Public);
            m->SetStatic(isStatic);
            m->SetAbstract(isAbstract);
            m->SetReturnType(ret.empty() ? "void" : ret);
            m->SetParameters(parse_params(params));
            m->SetPos(static_cast<int>(e.GetMethods().size()));
            e.GetMethods().AddExisting(m);
            return;
        }

        auto a = std::make_shared<Attribute>();
        std::string def;
        if (const size_t eq = text.find('='); eq != std::string::npos) {
            def = trim(text.substr(eq + 1));
            text = trim(text.substr(0, eq));
        }
        std::string name = text, type;
        if (const size_t colon = text.find(':'); colon != std::string::npos) {
            name = trim(text.substr(0, colon));
            type = trim(text.substr(colon + 1));
        } else if (const size_t sp = text.find_last_of(' '); sp != std::string::npos) { // Java: "String nombre"
            type = trim(text.substr(0, sp));
            name = trim(text.substr(sp + 1));
        }
        a->SetName(name);
        a->SetType(type);
        a->SetDefault(def);
        a->SetVisibility(explicitScope ? scope : Visibility::Public);
        a->SetStatic(isStatic);
        a->SetPos(static_cast<int>(e.GetAttributes().size()));
        e.GetAttributes().AddExisting(a);
    }

    // --------------------------------------------------------------------------------- notes

    bool parse_note(int number, const std::string& t, int& note, std::string& skipUntil) {
        const std::string l = lower(t);
        std::string text;
        std::string rest = t;
        const bool quotedForm = starts_with(trim(t.substr(4)), "\"");
        const size_t colon = quotedForm ? std::string::npos : t.find(':');
        if (colon != std::string::npos) {
            text = trim(t.substr(colon + 1));
            rest = trim(t.substr(0, colon));
        }
        const std::string lr = lower(rest);
        if (starts_with(lr, "note on link") || starts_with(lr, "note as link")) {
            if (colon == std::string::npos) skipUntil = "end note";
            return true;
        }
        std::vector<std::string> targets;
        std::string alias;
        // note "text" as N
        if (const size_t q = rest.find('"'); quotedForm && q != std::string::npos) {
            const size_t q2 = rest.find('"', q + 1);
            if (q2 != std::string::npos) {
                text = rest.substr(q + 1, q2 - q - 1);
                const std::string after = lower(trim(rest.substr(q2 + 1)));
                if (starts_with(after, "as ")) alias = trim(rest.substr(q2 + 1)).substr(3);
            }
        } else if (const size_t of = lr.find(" of "); of != std::string::npos) {
            targets.push_back(trim(rest.substr(of + 4)));
        } else if (const size_t over = lr.find(" over "); over != std::string::npos) {
            for (auto& p : utils::split(rest.substr(over + 6), ',')) targets.push_back(trim(p));
        } else if (const size_t as = lr.find(" as "); as != std::string::npos) {
            alias = trim(rest.substr(as + 4));
        }
        for (auto& target : targets) {
            strip_decorations(target);
        }
        strip_decorations(alias);

        const int idx = new_element("", ObjectType::Note, "");
        m_elements[static_cast<size_t>(idx)].proto->SetNotes(unescape(text));
        if (!alias.empty()) m_keys[alias] = idx;
        const bool multiLine = colon == std::string::npos && !quotedForm;
        if (multiLine) note = idx;

        if (m_kind == Kind::Sequence) {
            // Placed at the current height, beside the first lifeline it refers to
            auto& plan = m_elements[static_cast<size_t>(idx)];
            plan.y = m_cursorY;
            plan.x = -1; // resolved in finish_sequence from m_noteAnchors
            int anchor = -1;
            if (!targets.empty()) {
                Endpoint e;
                e.text = unquote(targets.front());
                anchor = resolve(e, false);
            }
            m_noteAnchors.push_back({idx, anchor, lr.find("left") != std::string::npos});
            m_cursorY += 70;
            return true;
        }
        for (const auto& target : targets) {
            size_t i = 0;
            auto e = read_endpoint(target, i);
            if (!e) {
                warn(number, "destino de nota no reconocido: " + target);
                continue;
            }
            add_plan(idx, resolve(*e, false), ConnectorType::NoteLink);
        }
        return true;
    }

    // ----------------------------------------------------------------------------- relations

    int add_plan(int client, int supplier, ConnectorType type, const std::string& name = "", const std::string& stereotype = "") {
        RelationshipPlan r;
        r.client = client;
        r.supplier = supplier;
        r.proto.SetType(type);
        r.proto.SetName(name);
        r.proto.SetStereotype(stereotype);
        m_relationships.push_back(std::move(r));
        const int idx = static_cast<int>(m_relationships.size()) - 1;
        m_diagram->relationships.push_back(idx);
        return idx;
    }

    bool add_relation(int number, const Relation& r) {
        const int a = resolve(r.left, false);
        const int b = resolve(r.right, true);
        const Arrow arrow = analyse(r.arrow);
        auto has = [](const std::string& s, const char* what) { return s.find(what) != std::string::npos; };

        std::string label = r.label;
        // Reading direction marks on labels: "owns >", "< belongs to"
        if (ends_with(label, ">") && !ends_with(label, ">>")) label = trim(label.substr(0, label.size() - 1));
        if (starts_with(label, "<") && !starts_with(label, "<<")) label = trim(label.substr(1));
        std::string stereotype = take_stereotype(label);
        label = unescape(trim(label));

        const ObjectType ta = m_elements[static_cast<size_t>(a)].proto->GetType();
        const ObjectType tb = m_elements[static_cast<size_t>(b)].proto->GetType();
        int client = a, supplier = b;
        ConnectorType type = ConnectorType::Association;
        std::string clientMult = r.leftMult, supplierMult = r.rightMult;
        auto swap = [&]() {
            std::swap(client, supplier);
            std::swap(clientMult, supplierMult);
        };

        if (ta == ObjectType::Note || tb == ObjectType::Note) {
            type = ConnectorType::NoteLink;
        } else if (m_kind == Kind::State) {
            type = ConnectorType::Transition;
            if (has(arrow.head, "<") && !has(arrow.tail, ">")) swap();
        } else if (has(arrow.head, "<|") || has(arrow.head, "^")) {
            type = arrow.dashed ? ConnectorType::Realization : ConnectorType::Generalization;
            swap();
        } else if (has(arrow.tail, "|>") || has(arrow.tail, "^")) {
            type = arrow.dashed ? ConnectorType::Realization : ConnectorType::Generalization;
        } else if (has(arrow.head, "*") || has(arrow.head, "o")) {
            type = has(arrow.head, "*") ? ConnectorType::Composition : ConnectorType::Aggregation; // diamond at the client
        } else if (has(arrow.tail, "*") || has(arrow.tail, "o")) {
            type = has(arrow.tail, "*") ? ConnectorType::Composition : ConnectorType::Aggregation;
            swap();
        } else if (has(arrow.head, "+") || has(arrow.tail, "+")) {
            type = ConnectorType::Nesting;
            if (has(arrow.head, "+")) swap();
        } else {
            const bool back = has(arrow.head, "<") && !has(arrow.tail, ">");
            type = arrow.dashed ? ConnectorType::Dependency : ConnectorType::Association;
            if (back) swap();
        }

        // Use case diagrams: <<include>> / <<extend>> (also written as the label)
        const std::string lowerStereo = lower(stereotype.empty() ? label : stereotype);
        if (lowerStereo == "include" || lowerStereo == "extend" || lowerStereo == "extends" || lowerStereo == "includes") {
            const auto tc = m_elements[static_cast<size_t>(client)].proto->GetType();
            const auto ts = m_elements[static_cast<size_t>(supplier)].proto->GetType();
            if (tc == ObjectType::UseCase && ts == ObjectType::UseCase) {
                type = ConnectorType::UseCaseLink;
                stereotype = lowerStereo.rfind("include", 0) == 0 ? "include" : "extend";
                if (lower(label) == lowerStereo) label.clear();
            }
        }
        if (type == ConnectorType::Dependency && lower(stereotype) == "use") type = ConnectorType::Usage;

        const int rel = add_plan(client, supplier, type, label, stereotype);
        auto& c = m_relationships[static_cast<size_t>(rel)].proto;
        c.SetClientMultiplicity(clientMult);
        c.SetSupplierMultiplicity(supplierMult);
        const bool directed = has(arrow.head, "<") || has(arrow.tail, ">");
        if (type == ConnectorType::Association && !directed) c.SetDirection("Unspecified");
        (void)number;
        return true;
    }

    // ------------------------------------------------------------------------------ sequence

    bool parse_sequence_statement(int number, const std::string& t, const std::string& word) {
        static const std::set<std::string> fragments = {"alt", "opt", "loop", "par", "break", "critical", "group",
                                                        "neg", "assert", "strict", "seq", "ignore", "consider"};
        if (fragments.count(word)) {
            std::string guard = trim(t.substr(word.size()));
            if (word == "group") {
                // group label [second label]
                if (const size_t b = guard.find('['); b != std::string::npos) guard = trim(guard.substr(0, b));
            }
            const int idx = new_element(unescape(guard), ObjectType::InteractionFragment, "");
            m_elements[static_cast<size_t>(idx)].proto->SetNType(fragment_ntype(word == "group" ? "critical" : word));
            if (word == "group") m_elements[static_cast<size_t>(idx)].proto->SetStereotype("group");
            m_fragments.push_back({idx, m_cursorY - 10, {}});
            m_cursorY += 30;
            return true;
        }
        if (word == "else") {
            if (m_fragments.empty()) {
                warn(number, "'else' fuera de un fragmento.");
                return true;
            }
            auto& f = *m_elements[static_cast<size_t>(m_fragments.back().element)].proto;
            const std::string guard = trim(t.substr(4));
            f.SetNotes(f.GetNotes() + (f.GetNotes().empty() ? "" : "\n") + "else|" + std::to_string(m_messageNo) + "|" + guard);
            m_cursorY += 25;
            return true;
        }
        if (word == "end" && (t == "end" || lower(t) == "end group")) {
            if (m_fragments.empty()) return true;
            auto f = m_fragments.back();
            m_fragments.pop_back();
            auto& plan = m_elements[static_cast<size_t>(f.element)];
            plan.y = f.top;
            plan.h = std::max(60, m_cursorY - f.top);
            m_fragmentLifelines[f.element] = f.lifelines;
            if (!m_fragments.empty()) m_fragments.back().lifelines.insert(f.lifelines.begin(), f.lifelines.end());
            m_cursorY += 20;
            return true;
        }
        if (word == "return") {
            if (m_calls.empty()) {
                warn(number, "'return' sin una llamada previa.");
                return true;
            }
            const auto [caller, callee] = m_calls.back();
            m_calls.pop_back();
            push_message(callee, caller, sequence::MessageSort::Reply, unescape(trim(t.substr(6))));
            return true;
        }
        if (word == "create") {
            std::string rest = trim(t.substr(6));
            const std::string kw = first_word(rest);
            if (keyword_type(kw)) rest = trim(rest.substr(kw.size()));
            strip_decorations(rest);
            auto [name, alias] = split_alias(rest);
            Declared d{ObjectType::Lifeline, ""};
            if (auto k = keyword_type(kw)) d = *k;
            declare(name, alias, d, d.stereotype);
            m_created.insert(alias.empty() ? name : alias);
            return true;
        }
        if (word == "destroy") return true;
        if (!t.empty() && (t.front() == '[' || t.front() == '?') && t.find("->") != std::string::npos) {
            warn(number, "mensaje encontrado/perdido ([ ->) omitido.");
            return true;
        }
        return false;
    }

    static int fragment_ntype(const std::string& op) {
        for (int n = 0; n < 12; ++n) {
            if (sequence::fragment_operator(n) == op) return n;
        }
        return 0;
    }

    void push_message(int from, int to, sequence::MessageSort sort, const std::string& label) {
        const int rel = add_plan(from, to, ConnectorType::Message, label);
        auto& c = m_relationships[static_cast<size_t>(rel)].proto;
        sequence::set_message_sort(c, sort);
        sequence::set_message_y(c, m_cursorY);
        c.SetSequenceNo(++m_messageNo);
        for (auto& f : m_fragments) {
            f.lifelines.insert(from);
            f.lifelines.insert(to);
        }
        m_cursorY += from == to ? 60 : 45;
    }

    bool add_message(const Relation& r) {
        int from = resolve(r.left, false);
        int to = resolve(r.right, true);
        const Arrow arrow = analyse(r.arrow);
        auto has = [](const std::string& s, const char* what) { return s.find(what) != std::string::npos; };
        const bool backwards = (has(arrow.head, "<") || has(arrow.head, "/") || has(arrow.head, "\\")) &&
                               !(has(arrow.tail, ">") || has(arrow.tail, "/") || has(arrow.tail, "\\"));
        if (backwards) std::swap(from, to);
        const std::string& end = backwards ? arrow.head : arrow.tail;
        const bool async = has(end, ">>") || has(end, "<<") || has(end, "/") || has(end, "\\");
        const bool reply = arrow.dashes >= 2 || arrow.dashed;

        sequence::MessageSort sort = sequence::MessageSort::Synchronous;
        const std::string targetKey = backwards ? r.left.text : r.right.text;
        if (m_created.count(targetKey)) {
            sort = sequence::MessageSort::Create;
            m_created.erase(targetKey);
        } else if (has(end, "x")) {
            sort = sequence::MessageSort::Delete;
        } else if (reply) {
            sort = sequence::MessageSort::Reply;
        } else if (async) {
            sort = sequence::MessageSort::Asynchronous;
        }

        if (sort == sequence::MessageSort::Reply) {
            // A reply closes the matching call (and anything left open inside it)
            for (size_t k = m_calls.size(); k-- > 0;) {
                if (m_calls[k].first == to && m_calls[k].second == from) {
                    m_calls.resize(k);
                    break;
                }
            }
        } else if (sort == sequence::MessageSort::Synchronous && from != to) {
            m_calls.emplace_back(from, to);
        }
        push_message(from, to, sort, unescape(r.label));
        return true;
    }

    void finish_sequence() {
        while (!m_fragments.empty()) {
            auto f = m_fragments.back();
            m_fragments.pop_back();
            auto& plan = m_elements[static_cast<size_t>(f.element)];
            plan.y = f.top;
            plan.h = std::max(60, m_cursorY - f.top);
            m_fragmentLifelines[f.element] = f.lifelines;
        }
        // Lifelines left to right in order of appearance; frames and notes are not lifelines
        std::vector<int> lifelines;
        for (int idx : m_diagram->elements) {
            const auto t = m_elements[static_cast<size_t>(idx)].proto->GetType();
            if (t != ObjectType::InteractionFragment && t != ObjectType::Note) lifelines.push_back(idx);
        }
        const int bottom = m_cursorY + 40;
        std::unordered_map<int, int> column;
        for (size_t k = 0; k < lifelines.size(); ++k) {
            auto& p = m_elements[static_cast<size_t>(lifelines[k])];
            p.x = 60 + static_cast<int>(k) * 200;
            p.y = 40;
            p.w = 120;
            p.h = std::max(sequence::default_symbol_size(ObjectType::Lifeline, DiagramType::Sequence).height, bottom - 40);
            column[lifelines[k]] = p.x;
        }
        for (const auto& [frag, members] : m_fragmentLifelines) {
            auto& p = m_elements[static_cast<size_t>(frag)];
            int left = 1 << 30, right = 0;
            for (int l : members) {
                if (!column.count(l)) continue;
                left = std::min(left, column[l]);
                right = std::max(right, column[l] + 120);
            }
            if (right == 0) {
                left = 60;
                right = 60 + std::max<int>(1, static_cast<int>(lifelines.size())) * 200 - 80;
            }
            const int depth = nesting_depth(frag);
            p.x = left - 30 + depth * 10;
            p.w = right - left + 60 - depth * 20;
        }
        for (const auto& n : m_noteAnchors) {
            auto& p = m_elements[static_cast<size_t>(n.note)];
            p.w = 150;
            p.h = 50;
            const int base = n.anchor >= 0 && column.count(n.anchor) ? column[n.anchor] : 60;
            p.x = n.left ? base - 160 : base + 130;
            if (p.x < 0) p.x = base + 130;
        }
        // Frames behind everything else
        std::stable_partition(m_diagram->elements.begin(), m_diagram->elements.end(), [&](int idx) {
            return m_elements[static_cast<size_t>(idx)].proto->GetType() == ObjectType::InteractionFragment;
        });
        m_fragmentLifelines.clear();
        m_noteAnchors.clear();
        m_created.clear();
    }

    int nesting_depth(int frag) const {
        const auto& p = m_elements[static_cast<size_t>(frag)];
        int depth = 0;
        for (const auto& [other, members] : m_fragmentLifelines) {
            if (other == frag) continue;
            const auto& o = m_elements[static_cast<size_t>(other)];
            if (o.y < p.y && o.y + o.h > p.y + p.h) ++depth;
        }
        return depth;
    }

    // -------------------------------------------------------------------------------- layout

    void size_of(ElementPlan& p) const {
        const Element& e = *p.proto;
        const int nameChars = static_cast<int>(e.GetName().size());
        switch (e.GetType()) {
            case ObjectType::Actor: p.w = 70; p.h = 100; return;
            case ObjectType::UseCase: p.w = std::clamp(nameChars * 8 + 40, 140, 260); p.h = 70; return;
            case ObjectType::InitialNode:
            case ObjectType::FinalState: p.w = 30; p.h = 30; return;
            case ObjectType::Note: {
                int lines = 1, longest = 0, current = 0;
                for (char c : e.GetNotes()) {
                    if (c == '\n') { ++lines; current = 0; continue; }
                    longest = std::max(longest, ++current);
                }
                p.w = std::clamp(longest * 7 + 30, 120, 320);
                p.h = 24 + lines * 16;
                return;
            }
            case ObjectType::State: p.w = std::clamp(nameChars * 8 + 40, 120, 260); p.h = e.GetNotes().empty() ? 60 : 80; return;
            case ObjectType::Component:
            case ObjectType::Node:
            case ObjectType::Artifact: p.w = std::clamp(nameChars * 8 + 50, 150, 280); p.h = 80; return;
            default: break;
        }
        int longest = nameChars + (e.GetStereotype().empty() ? 0 : 4);
        for (size_t k = 0; k < e.GetAttributes().size(); ++k) {
            const auto a = e.GetAttributes().GetAt(static_cast<short>(k));
            if (a) longest = std::max(longest, static_cast<int>(a->GetName().size() + a->GetType().size()) + 5);
        }
        for (size_t k = 0; k < e.GetMethods().size(); ++k) {
            const auto m = e.GetMethods().GetAt(static_cast<short>(k));
            if (!m) continue;
            int len = static_cast<int>(m->GetName().size() + m->GetReturnType().size()) + 6;
            for (const auto& prm : m->GetParameters()) len += static_cast<int>(prm.name.size() + prm.type.size()) + 4;
            longest = std::max(longest, len);
        }
        const int members = static_cast<int>(e.GetAttributes().size() + e.GetMethods().size());
        p.w = std::clamp(longest * 7 + 30, 130, 380);
        p.h = 44 + (e.GetStereotype().empty() ? 0 : 14) + members * 16 + (members > 0 ? 16 : 0);
    }

    // Layers and orthogonal routes (see ea::layout): few diagonal or crossing lines
    void layout() {
        std::vector<layout::LayoutNode> nodes;
        for (int idx : m_diagram->elements) {
            auto& p = m_elements[static_cast<size_t>(idx)];
            size_of(p);
            nodes.push_back({idx + 1, p.w, p.h, p.container >= 0 ? p.container + 1 : 0});
        }
        std::vector<layout::LayoutEdge> edges;
        for (int r : m_diagram->relationships) {
            const auto& rel = m_relationships[static_cast<size_t>(r)];
            edges.push_back({r, rel.client + 1, rel.supplier + 1, layout::client_above(rel.proto.GetType(), rel.proto.GetStereotype())});
        }
        const auto result = layout::layered_layout(nodes, edges);
        for (const auto& n : result.nodes) {
            auto& p = m_elements[static_cast<size_t>(n.id - 1)];
            p.x = n.x;
            p.y = n.y;
            p.w = n.width;
            p.h = n.height;
        }
        for (const auto& route : result.routes) m_relationships[static_cast<size_t>(route.id)].path = layout::to_ea_path(route.points);
        // Containers behind what they contain
        std::stable_partition(m_diagram->elements.begin(), m_diagram->elements.end(), [&](int idx) {
            for (int other : m_diagram->elements) {
                if (m_elements[static_cast<size_t>(other)].container == idx) return true;
            }
            return false;
        });
    }

    // ------------------------------------------------------------------------------- writing

    bool write() {
        if (!m_repo.Execute("BEGIN;")) {
            m_result.error = "No se pudo iniciar la transacción.";
            return false;
        }
        const bool ok = writePackages() && writeElements() && writeDiagrams();
        if (!ok) {
            m_repo.Execute("ROLLBACK;");
            m_result.repositoryReloadNeeded = true;
            if (m_result.error.empty()) m_result.error = "Error al escribir en el repositorio: " + m_repo.GetLastError();
            return false;
        }
        if (!m_repo.Execute("COMMIT;")) {
            m_repo.Execute("ROLLBACK;");
            m_result.repositoryReloadNeeded = true;
            m_result.error = "No se pudo confirmar la transacción.";
            return false;
        }
        return true;
    }

    bool writePackages() {
        for (auto& p : m_packages) {
            const int parent = p.parent < 0 ? m_target : m_packages[static_cast<size_t>(p.parent)].createdId;
            auto pkg = m_repo.CreatePackage(parent, p.name);
            if (!pkg) {
                m_result.error = "No se pudo crear el paquete \"" + p.name + "\".";
                return false;
            }
            p.createdId = pkg->GetPackageID();
            ++m_result.packages;
        }
        m_result.packageId = m_packages[RootPackage].createdId;
        return true;
    }

    bool writeElements() {
        for (auto& e : m_elements) {
            e.proto->SetPackageID(m_packages[static_cast<size_t>(e.package)].createdId);
            e.proto->SetElementGUID(utils::generate_guid());
            auto live = m_repo.AddElement(*e.proto);
            if (!live) {
                m_result.error = "No se pudo crear el elemento \"" + e.proto->GetName() + "\".";
                return false;
            }
            e.createdId = live->GetElementID();
            ++m_result.elements;
        }
        return true;
    }

    bool writeDiagrams() {
        for (auto& d : m_diagrams) {
            const std::string name = d.name.empty() ? m_packages[RootPackage].name : d.name;
            auto diagram = m_repo.CreateDiagram(m_packages[RootPackage].createdId, name, diagram_type(d.kind));
            if (!diagram) {
                m_result.error = "No se pudo crear el diagrama \"" + name + "\".";
                return false;
            }
            int seq = 1;
            for (int idx : d.elements) {
                const auto& e = m_elements[static_cast<size_t>(idx)];
                auto obj = std::make_shared<DiagramObject>();
                obj->SetDiagramID(diagram->GetDiagramID());
                obj->SetElementID(e.createdId);
                obj->SetLeft(e.x);
                obj->SetTop(-e.y);
                obj->SetRight(e.x + e.w);
                obj->SetBottom(-(e.y + e.h));
                obj->SetSequence(seq++);
                if (!m_repo.AddElementToDiagram(*diagram, obj)) return false;
            }
            for (int r : d.relationships) {
                auto& rel = m_relationships[static_cast<size_t>(r)];
                rel.proto.SetClientID(m_elements[static_cast<size_t>(rel.client)].createdId);
                rel.proto.SetSupplierID(m_elements[static_cast<size_t>(rel.supplier)].createdId);
                rel.proto.SetConnectorGUID(utils::generate_guid());
                if (rel.proto.GetType() == ConnectorType::Message) rel.proto.SetDiagramID(diagram->GetDiagramID());
                auto live = m_repo.AddConnector(rel.proto);
                if (!live) {
                    m_result.error = "No se pudo crear una relación " + to_string(rel.proto.GetType()) + ".";
                    return false;
                }
                auto link = std::make_shared<DiagramLink>();
                link->SetDiagramID(diagram->GetDiagramID());
                link->SetConnectorID(live->GetConnectorID());
                link->SetPath(rel.path);
                if (!m_repo.AddConnectorToDiagram(*diagram, link)) return false;
                ++m_result.relationships;
            }
            m_result.diagramIds.push_back(diagram->GetDiagramID());
            ++m_result.diagrams;
        }
        return true;
    }

    // ------------------------------------------------------------------------------ warnings

    void warn(int line, const std::string& text) {
        ++m_warningCount;
        if (m_result.warnings.size() < MaxListedWarnings) {
            m_result.warnings.push_back(line > 0 ? "Línea " + std::to_string(line) + ": " + text : text);
        }
    }

    void finish_warnings() {
        if (m_warningCount > m_result.warnings.size()) {
            m_result.warnings.push_back("… y " + std::to_string(m_warningCount - m_result.warnings.size()) + " líneas más.");
        }
    }

    struct NoteAnchor {
        int note, anchor;
        bool left;
    };

    Repository& m_repo;
    int m_target;
    ImportResult m_result;
    size_t m_warningCount{0};
    std::vector<PackagePlan> m_packages;
    std::vector<ElementPlan> m_elements;
    std::vector<RelationshipPlan> m_relationships;
    std::vector<DiagramPlan> m_diagrams;
    std::vector<std::pair<bool, std::string>> m_pendingHeader; // (implements?, parents) of a class header
    std::map<int, std::set<int>> m_fragmentLifelines;
    std::vector<NoteAnchor> m_noteAnchors;
    std::set<std::string> m_created;
};

} // namespace

ImportResult import_text(Repository& repo, int targetPackageId, std::string_view text, const std::string& defaultName) {
    if (!repo.IsOpen()) {
        ImportResult r;
        r.error = "No hay un repositorio abierto.";
        return r;
    }
    return Importer(repo, targetPackageId).run(text, defaultName.empty() ? "PlantUML" : defaultName);
}

ImportResult import_file(Repository& repo, int targetPackageId, const std::string& path) {
    constexpr std::uintmax_t kMaxPumlFileBytes = 16ull * 1024ull * 1024ull; // 16 MiB anti-OOM cap
    std::error_code ec;
    const std::filesystem::path fsPath = std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size()));
    const auto sz = std::filesystem::file_size(fsPath, ec);
    if (!ec && sz > kMaxPumlFileBytes) {
        ImportResult r;
        r.error = "El archivo PlantUML excede el límite seguro de 16 MiB.";
        return r;
    }
    std::ifstream in(fsPath, std::ios::binary);
    if (!in) {
        ImportResult r;
        r.error = "No se pudo abrir " + path;
        return r;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    std::string name;
    {
        const auto u8stem = fsPath.stem().u8string();
        name.assign(reinterpret_cast<const char*>(u8stem.data()), u8stem.size());
    }
    if (ends_with(name, ".plantuml") || ends_with(name, ".puml")) {
        const auto u8inner = std::filesystem::path(
            std::u8string(reinterpret_cast<const char8_t*>(name.data()), name.size())).stem().u8string();
        name.assign(reinterpret_cast<const char*>(u8inner.data()), u8inner.size());
    }
    return import_text(repo, targetPackageId, buffer.str(), name);
}

} // namespace ea::puml
