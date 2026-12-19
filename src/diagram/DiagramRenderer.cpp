#include "ea/diagram/DiagramRenderer.hpp"
#include "ea/diagram/SymbolGeometry.hpp"
#include "ea/diagram/ObjectStyle.hpp"
#include "ea/diagram/CoordinateSystem.hpp"
#include "ea/diagram/SequenceModel.hpp"
#include "ea/core/Utils.hpp"
#include "ea/tikz/TikzDocument.hpp"
#include <sstream>
#include <fstream>
#include <cmath>
#include <numbers>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <utility>
#include <string_view>
#include <vector>
#include <iostream>
#include <memory>
#include <cairo.h>

namespace ea {

namespace {

// Material Design 3 for exported diagrams (diseño/ guide): the same tokens and 4 px grid metrics as
// the interactive canvas (gui/DarkTheme.hpp), kept here because the core has no Qt. Dark is Nord,
// light is Gemini (plan_de_implementación_modo_claro §2-3); DiagramRenderer::SetTheme picks one.
struct ExportTokens {
    const char* SurfaceLowest;    // canvas
    const char* Surface;          // package body
    const char* SurfaceContainer; // node body
    const char* SurfaceHigh;      // node header (gradient start)
    const char* HeaderEnd;        // node header (gradient end)
    const char* Outline;
    const char* OutlineVariant;
    const char* OnSurface;
    const char* OnSurfaceVariant;
    const char* Primary;
    const char* Secondary;        // connectors
    const char* Tertiary;
    const char* Error;
    const char* Warning;
    const char* Success;
    const char* NoteBody;
    const char* PrimaryContainer;
    const char* ShadowColor;
    const char* ShadowOpacity;
    bool light;
};

constexpr ExportTokens DarkTokens{"#1E222A", "#2E3440", "#3B4252", "#434C5E", "#3E485B", "#4C566A", "#3D4555",
                                  "#ECEFF4", "#D8DEE9", "#88C0D0", "#81A1C1", "#B48EAD", "#BF616A", "#EBCB8B",
                                  "#A3BE8C", "#3E4250", "#475B68", "#0F1218", "0.43", false};
constexpr ExportTokens LightTokens{"#FFFFFF", "#F8FAFD", "#FFFFFF", "#E9EEF6", "#F0F4F9", "#747775", "#C4C7C5",
                                   "#1F1F1F", "#444746", "#0B57D0", "#444746", "#7438C9", "#B3261E", "#B06000",
                                   "#146C2E", "#FEF9E7", "#D3E3FD", "#1F1F1F", "0.12", true};

thread_local const ExportTokens* g_tokens = &DarkTokens;
const ExportTokens& tok() { return *g_tokens; }

// The renderer's theme for the duration of one public call
class TokenScope {
public:
    explicit TokenScope(DiagramRenderer::Theme theme) : m_previous(g_tokens) {
        g_tokens = theme == DiagramRenderer::Theme::Light ? &LightTokens : &DarkTokens;
    }
    ~TokenScope() { g_tokens = m_previous; }
    TokenScope(const TokenScope&) = delete;
    TokenScope& operator=(const TokenScope&) = delete;

private:
    const ExportTokens* m_previous;
};

constexpr const char* SansFamily = "Inter, 'Plus Jakarta Sans', 'Segoe UI', 'Noto Sans', Cantarell, sans-serif";
constexpr const char* MonoFamily = "'JetBrains Mono', 'Fira Code', 'Cascadia Code', 'Noto Sans Mono', monospace";

namespace m3 {
constexpr double CornerRadius = 12.0;   // shape medium
constexpr double PadX = 12.0;           // compartment indentation
constexpr double PadY = 8.0;            // compartment padding
constexpr double Gutter = 16.0;         // visibility column
constexpr double LineH = 20.0;          // feature line height
constexpr double HeaderH = 36.0;        // name only
constexpr double HeaderStereoH = 44.0;  // «stereotype» + name
constexpr double TextBaseline = 14.0;   // baseline inside a 20 px line (12 px mono)
} // namespace m3

struct NodeStyle {
    std::string body;   // "#rrggbb"
    std::string accent;
    std::string ink{};
    bool customFill{false};
    NodeStyle(std::string b, std::string a) : body(std::move(b)), accent(std::move(a)) {}
};

// Light: the canvas' pastel family colors (plan §3), same as gui/UmlSymbolPainter
NodeStyle light_node_style(ObjectType type) {
    switch (type) {
        case ObjectType::Interface:
        case ObjectType::Enumeration: return {"#F4FAF6", "#188038"};
        case ObjectType::UseCase:
        case ObjectType::Actor: return {"#F0F6FF", "#0B57D0"};
        case ObjectType::Component:
        case ObjectType::Artifact:
        case ObjectType::Node: return {"#F6F2FD", "#6750A4"};
        case ObjectType::Activity:
        case ObjectType::Action:
        case ObjectType::State: return {"#FFF8F0", "#B55908"};
        case ObjectType::Package:
        case ObjectType::Boundary: return {"#F8FAFD", "#747775"};
        case ObjectType::Note: return {"#FEF9E7", "#B06000"};
        default: return {"#FFFFFF", "#5F6368"};
    }
}

NodeStyle node_style(ObjectType type) {
    if (tok().light) return light_node_style(type);
    switch (type) {
        case ObjectType::Package: return {tok().Surface, tok().Secondary};
        case ObjectType::Note: return {tok().NoteBody, tok().Warning};
        case ObjectType::Interface: return {tok().SurfaceContainer, tok().Tertiary};
        case ObjectType::Enumeration: return {tok().SurfaceContainer, tok().Secondary};
        case ObjectType::UseCase: return {tok().SurfaceContainer, tok().Primary};
        case ObjectType::Component: return {tok().PrimaryContainer, tok().Primary};
        case ObjectType::Actor: return {tok().SurfaceContainer, tok().Success};
        default: return {tok().SurfaceContainer, tok().Outline};
    }
}

// With the symbol's own colors on this diagram (right click → relleno / contorno; EA's BCol / LCol)
NodeStyle node_style(ObjectType type, const DiagramObject& obj) {
    NodeStyle st = node_style(type);
    st.ink = tok().OnSurface;
    const auto colors = ea::style::symbol_colors(obj.GetStyle());
    if (colors.fill) {
        st.customFill = true;
        st.body = ea::style::to_hex(*colors.fill);
        st.ink = ea::style::to_hex(ea::style::is_dark(*colors.fill) ? ea::style::kLightText : ea::style::kDarkText);
    }
    if (colors.line) st.accent = ea::style::to_hex(*colors.line);
    return st;
}

std::string format_end_label(const std::string& role, const std::string& mult) {
    std::string out;
    if (!role.empty()) out += "+" + role;
    if (!mult.empty()) {
        if (!out.empty()) out += ' ';
        out += mult;
    }
    return out;
}

ScreenPoint end_label_pos(const ScreenPoint& anchor, const ScreenPoint& neighbor) {
    const double dx = neighbor.x - anchor.x;
    const double dy = neighbor.y - anchor.y;
    const double len = std::hypot(dx, dy);
    if (len < 1.0) return {anchor.x, anchor.y - 12.0};
    const double ux = dx / len;
    const double uy = dy / len;
    const double nx = -uy;
    const double ny = ux;
    const double along = std::min(20.0, len * 0.45);
    return {anchor.x + ux * along + nx * 12.0, anchor.y + uy * along + ny * 12.0};
}

// Fill / outline / text of a symbol drawn with fixed theme colors (action, decision, nodes, bars)
struct ShapeColors {
    std::string fill, line, ink;
    bool customFill{false};
    // A one-color shape (fork / join bar): the chosen fill, else the chosen or theme outline
    const std::string& single() const { return customFill ? fill : line; }
};
ShapeColors shape_colors(const DiagramObject& obj, const char* fill, const char* line, const char* ink) {
    const auto colors = ea::style::symbol_colors(obj.GetStyle());
    ShapeColors out{fill, line, ink};
    if (colors.fill) {
        out.customFill = true;
        out.fill = ea::style::to_hex(*colors.fill);
        out.ink = ea::style::to_hex(ea::style::is_dark(*colors.fill) ? ea::style::kLightText : ea::style::kDarkText);
    }
    if (colors.line) out.line = ea::style::to_hex(*colors.line);
    return out;
}

char visibility_char(Scope scope) {
    switch (scope) {
        case Scope::Private: return '-';
        case Scope::Protected: return '#';
        case Scope::Package: return '~';
        case Scope::Public: break;
    }
    return '+';
}

const char* visibility_color(Scope scope) {
    switch (scope) {
        case Scope::Private: return tok().Error;
        case Scope::Protected: return tok().Warning;
        case Scope::Package: return tok().Secondary;
        case Scope::Public: break;
    }
    return tok().Success;
}

// One feature line: visibility at x + 12, signature at x + 28, type in the secondary accent
void svg_feature(std::ostringstream& svg, const ScreenRect& r, double top, Scope scope, const std::string& signature,
                 const std::string& type, const char* signature_color, const char* custom_ink = nullptr) {
    const double baseline = top + m3::TextBaseline;
    svg << "<text x=\"" << (r.x + m3::PadX) << "\" y=\"" << baseline << "\" font-family=\"" << MonoFamily
        << "\" font-size=\"12\" fill=\"" << (custom_ink ? custom_ink : visibility_color(scope)) << "\">" << visibility_char(scope) << "</text>\n";
    svg << "<text x=\"" << (r.x + m3::PadX + m3::Gutter) << "\" y=\"" << baseline << "\" font-family=\"" << MonoFamily
        << "\" font-size=\"12\" fill=\"" << (custom_ink ? custom_ink : signature_color) << "\">" << utils::escape_xml(signature);
    if (!type.empty()) svg << "<tspan fill=\"" << (custom_ink ? custom_ink : tok().Secondary) << "\"> : " << utils::escape_xml(type) << "</tspan>";
    svg << "</text>\n";
}

// ---- Note text wrapping (no font metrics in the core: average glyph advance of the sans face)
constexpr double NoteFontSize = 13.0;
constexpr double NoteLineH = 20.0;           // body medium line height
constexpr double SansAdvanceEm = 0.55;       // average advance of Inter / Noto Sans, in em
constexpr const char* Ellipsis = "\u2026";

size_t utf8_length(std::string_view text) {
    size_t n = 0;
    for (unsigned char ch : text) n += (ch & 0xC0) != 0x80;
    return n;
}

// Byte offset of the first `count` code points of `text`
size_t utf8_prefix(std::string_view text, size_t count) {
    size_t i = 0;
    for (size_t seen = 0; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80 && seen++ == count) break;
    }
    return i;
}

// Greedy word wrap at `max_chars` per line; explicit line breaks are kept and words longer than
// a line are split. At most `max_lines`, the last one ending in an ellipsis when text is cut.
std::vector<std::string> wrap_text(std::string_view text, size_t max_chars, size_t max_lines) {
    std::vector<std::string> lines;
    if (max_chars == 0 || max_lines == 0) return lines;
    bool truncated = false;

    auto push = [&](std::string line) {
        if (lines.size() == max_lines) { truncated = true; return; }
        lines.push_back(std::move(line));
    };

    size_t start = 0;
    while (start <= text.size() && !truncated) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        std::string_view paragraph = text.substr(start, end - start);
        if (!paragraph.empty() && paragraph.back() == '\r') paragraph.remove_suffix(1);

        std::string line;
        size_t pos = 0;
        while (pos < paragraph.size() && !truncated) {
            const size_t space = paragraph.find(' ', pos);
            std::string_view word = paragraph.substr(pos, space == std::string_view::npos ? std::string_view::npos : space - pos);
            pos = space == std::string_view::npos ? paragraph.size() : space + 1;
            if (word.empty()) continue;

            const size_t needed = utf8_length(line) + (line.empty() ? 0 : 1) + utf8_length(word);
            if (needed <= max_chars) {
                if (!line.empty()) line += ' ';
                line += word;
                continue;
            }
            if (!line.empty()) push(std::exchange(line, std::string()));
            while (utf8_length(word) > max_chars && !truncated) { // a word wider than the note
                const size_t cut = utf8_prefix(word, max_chars);
                push(std::string(word.substr(0, cut)));
                word.remove_prefix(cut);
            }
            line = std::string(word);
        }
        if (!truncated) push(std::move(line));
        start = end + 1;
    }

    if (truncated && !lines.empty()) {
        std::string& last = lines.back();
        const size_t keep = max_chars > 1 ? max_chars - 1 : 0;
        if (utf8_length(last) > keep) last.resize(utf8_prefix(last, keep));
        last += Ellipsis;
    }
    while (!lines.empty() && lines.back().empty()) lines.pop_back();
    return lines;
}

void svg_note_text(std::ostringstream& svg, const ScreenRect& r, const std::string& text, double fold,
                   const char* ink = nullptr) {
    const double width = r.width - 2 * m3::PadX - fold / 2.0;
    const double height = r.height - 2 * m3::PadY;
    const auto max_chars = static_cast<size_t>(std::max(0.0, width / (NoteFontSize * SansAdvanceEm)));
    const auto max_lines = static_cast<size_t>(std::max(0.0, height / NoteLineH));
    const std::vector<std::string> lines = wrap_text(text, max_chars, max_lines);
    if (lines.empty()) return;

    // One <text> per line: SVG Tiny viewers (QtSvg) ignore tspan dy, so lines must be positioned absolutely
    const double x = r.x + m3::PadX;
    double baseline = r.y + m3::PadY + m3::TextBaseline;
    for (const std::string& line : lines) {
        svg << "<text x=\"" << x << "\" y=\"" << baseline << "\" font-family=\"" << SansFamily << "\" font-size=\"" << NoteFontSize
            << "\" fill=\"" << (ink ? ink : tok().OnSurfaceVariant) << "\">" << utils::escape_xml(line) << "</text>\n";
        baseline += NoteLineH;
    }
}

// UML actor: stick figure filling the symbol above its name (UML 2.5 §18.1.4)
void svg_actor(std::ostringstream& svg, const ScreenRect& r, const std::string& name, const char* accent) {
    constexpr double NameBand = 20.0;
    const double cx = r.x + r.width / 2.0;
    const double figure_h = std::max(0.0, r.height - NameBand);
    const double head = std::min(r.width, figure_h) * 0.13;
    const double head_cy = r.y + head + 1.0;
    const double neck = head_cy + head;
    const double hip = r.y + figure_h * 0.62;
    const double arms = neck + (hip - neck) * 0.3;
    const double span = std::min(r.width / 2.0, figure_h * 0.25);
    const double foot = r.y + figure_h - 1.0;

    svg << "<g fill=\"none\" stroke=\"" << accent << "\" stroke-width=\"1.5\" stroke-linecap=\"round\">"
        << "<circle cx=\"" << cx << "\" cy=\"" << head_cy << "\" r=\"" << head << "\" fill=\"" << tok().SurfaceContainer << "\" />"
        << "<line x1=\"" << cx << "\" y1=\"" << neck << "\" x2=\"" << cx << "\" y2=\"" << hip << "\" />"
        << "<line x1=\"" << (cx - span) << "\" y1=\"" << arms << "\" x2=\"" << (cx + span) << "\" y2=\"" << arms << "\" />"
        << "<line x1=\"" << cx << "\" y1=\"" << hip << "\" x2=\"" << (cx - span * 0.8) << "\" y2=\"" << foot << "\" />"
        << "<line x1=\"" << cx << "\" y1=\"" << hip << "\" x2=\"" << (cx + span * 0.8) << "\" y2=\"" << foot << "\" />"
        << "</g>\n";
    svg << "<text x=\"" << cx << "\" y=\"" << (r.y + r.height - 5.0) << "\" font-family=\"" << SansFamily
        << "\" font-size=\"13\" font-weight=\"500\" text-anchor=\"middle\" fill=\"" << tok().OnSurface << "\">"
        << utils::escape_xml(name) << "</text>\n";
}

// UML 2 component glyph (box with two tabs) in the top-right corner of the header
void svg_component_glyph(std::ostringstream& svg, const ScreenRect& r, const char* accent) {
    constexpr double W = 14.0, H = 16.0, TabW = 8.0, TabH = 4.0;
    const double x = r.x + r.width - m3::PadX - W + TabW / 2.0;
    const double y = r.y + m3::PadY + 2.0;
    svg << "<g fill=\"" << tok().SurfaceContainer << "\" stroke=\"" << accent << "\" stroke-width=\"1\">"
        << "<rect x=\"" << x << "\" y=\"" << y << "\" width=\"" << W << "\" height=\"" << H << "\" rx=\"1.5\" />";
    for (double tab_y : {y + 3.0, y + H - 3.0 - TabH}) {
        svg << "<rect x=\"" << (x - TabW / 2.0) << "\" y=\"" << tab_y << "\" width=\"" << TabW << "\" height=\"" << TabH << "\" rx=\"1\" />";
    }
    svg << "</g>\n";
}

void svg_divider(std::ostringstream& svg, const ScreenRect& r, double y) {
    svg << "<line x1=\"" << r.x << "\" y1=\"" << y << "\" x2=\"" << (r.x + r.width) << "\" y2=\"" << y
        << "\" stroke=\"" << tok().OutlineVariant << "\" stroke-width=\"1\" />\n";
}

void cairo_hex(cairo_t* cr, const char* hex) {
    if (!hex || hex[0] != '#' || std::strlen(hex) < 7) {
        cairo_set_source_rgb(cr, 0.5, 0.5, 0.5);
        return;
    }
    unsigned v = 0;
    try {
        v = std::stoul(std::string(hex + 1, 6), nullptr, 16);
    } catch (...) {
        v = 0x888888;
    }
    cairo_set_source_rgb(cr, ((v >> 16) & 0xFF) / 255.0, ((v >> 8) & 0xFF) / 255.0, (v & 0xFF) / 255.0);
}

void cairo_rounded_rect(cairo_t* cr, double x, double y, double w, double h, double radius) {
    radius = std::min(radius, std::min(w, h) / 2.0);
    constexpr double Quarter = std::numbers::pi / 2.0;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - radius, y + radius, radius, -Quarter, 0);
    cairo_arc(cr, x + w - radius, y + h - radius, radius, 0, Quarter);
    cairo_arc(cr, x + radius, y + h - radius, radius, Quarter, 2 * Quarter);
    cairo_arc(cr, x + radius, y + radius, radius, 2 * Quarter, 3 * Quarter);
    cairo_close_path(cr);
}

void cairo_hex_alpha(cairo_t* cr, const char* hex, double alpha) {
    if (!hex || hex[0] != '#' || std::strlen(hex) < 7) {
        cairo_set_source_rgba(cr, 0.5, 0.5, 0.5, alpha);
        return;
    }
    unsigned v = 0;
    try {
        v = std::stoul(std::string(hex + 1, 6), nullptr, 16);
    } catch (...) {
        v = 0x888888;
    }
    cairo_set_source_rgba(cr, ((v >> 16) & 0xFF) / 255.0, ((v >> 8) & 0xFF) / 255.0, (v & 0xFF) / 255.0, alpha);
}

bool diagram_object_contains_child(const DiagramObject& parentObj,
                                   const std::vector<std::shared_ptr<DiagramObject>>& allObjs,
                                   Repository& repo) {
    const int parentId = parentObj.GetElementID();
    const double areaA = static_cast<double>(parentObj.GetWidth()) * static_cast<double>(parentObj.GetHeight());
    for (const auto& other : allObjs) {
        if (!other || other->GetElementID() == parentId) continue;
        auto otherElem = repo.GetElementByID(other->GetElementID());
        if (!otherElem) continue;
        const ObjectType ot = otherElem->GetType();
        if (ot == ObjectType::ActivityPartition || ot == ObjectType::Boundary) continue;
        if (otherElem->GetParentID() == parentId) return true;
        const double areaB = static_cast<double>(other->GetWidth()) * static_cast<double>(other->GetHeight());
        const double cx = (other->GetLeft() + other->GetRight()) * 0.5;
        const double cy = (other->GetTop() + other->GetBottom()) * 0.5; // EA Y-up: Top > Bottom
        if (areaB < areaA * 0.92 &&
            cx > parentObj.GetLeft() + 4.0 && cx < parentObj.GetRight() - 4.0 &&
            cy < parentObj.GetTop() - 4.0 && cy > parentObj.GetBottom() + 4.0) {
            return true;
        }
    }
    return false;
}

int z_layer_order(const DiagramObject& dobj, const std::vector<std::shared_ptr<DiagramObject>>& allObjs, Repository& repo) {
    auto elem = repo.GetElementByID(dobj.GetElementID());
    const ObjectType t = elem ? elem->GetType() : ObjectType::Unknown;
    const int seq = dobj.GetSequence();
    // Smaller return value is drawn FIRST (further in the back).
    if (t == ObjectType::ActivityPartition) return -20000 - seq;
    if (t == ObjectType::Boundary) return -15000 - seq;
    if (t == ObjectType::Package && (diagram_object_contains_child(dobj, allObjs, repo) ||
                                     (dobj.GetWidth() >= 260 && dobj.GetHeight() >= 180))) return -8000 - seq;
    if (t == ObjectType::Activity && diagram_object_contains_child(dobj, allObjs, repo)) return -4000 - seq;
    if (t == ObjectType::InteractionFragment || t == ObjectType::InteractionOccurrence) return -2000 - seq;
    if (t == ObjectType::ObjectNode && dobj.GetWidth() <= 28 && dobj.GetHeight() <= 28) return 2000 - seq;
    return -seq;
}

void cairo_draw_wrapped_centered(cairo_t* cr, const ScreenRect& r, const std::string& text,
                                 double max_font_px, const char* hex_color) {
    if (text.empty() || r.width <= 4.0 || r.height <= 4.0) return;
    double font_px = max_font_px;
    std::vector<std::string> lines;
    const double pad_x = 6.0, pad_y = 4.0;
    const double avail_w = std::max(8.0, r.width - 2.0 * pad_x);
    const double avail_h = std::max(8.0, r.height - 2.0 * pad_y);

    while (font_px >= 7.0) {
        const auto max_chars = static_cast<size_t>(std::max(1.0, avail_w / (font_px * SansAdvanceEm)));
        const double line_h = font_px * 1.25;
        const auto max_lines = static_cast<size_t>(std::max(1.0, avail_h / line_h));
        lines = wrap_text(text, max_chars, max_lines + 1);
        if (lines.size() <= max_lines) break;
        font_px -= 1.0;
    }
    const double line_h = font_px * 1.25;
    const auto max_lines = static_cast<size_t>(std::max(1.0, avail_h / line_h));
    if (lines.size() > max_lines) lines.resize(max_lines);

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, font_px);
    cairo_hex(cr, hex_color);

    const double total_h = static_cast<double>(lines.size()) * line_h;
    double y = r.y + (r.height - total_h) / 2.0 + font_px * 0.85;
    for (const auto& line : lines) {
        cairo_text_extents_t ext;
        cairo_text_extents(cr, line.c_str(), &ext);
        cairo_move_to(cr, r.x + (r.width - ext.width) / 2.0, y);
        cairo_show_text(cr, line.c_str());
        y += line_h;
    }
}

ScreenPoint clip_to_rect_border(const ScreenRect& rect, const ScreenPoint& target) {
    const double cx = rect.x + rect.width / 2.0;
    const double cy = rect.y + rect.height / 2.0;
    const double dx = target.x - cx;
    const double dy = target.y - cy;
    if (std::abs(dx) < 1e-4 && std::abs(dy) < 1e-4) return {cx, cy};

    double t_min = 1.0;
    if (dx > 0) {
        double t = (rect.x + rect.width - cx) / dx;
        double y = cy + t * dy;
        if (t >= 0 && t < t_min && y >= rect.y - 1.0 && y <= rect.y + rect.height + 1.0) t_min = t;
    } else if (dx < 0) {
        double t = (rect.x - cx) / dx;
        double y = cy + t * dy;
        if (t >= 0 && t < t_min && y >= rect.y - 1.0 && y <= rect.y + rect.height + 1.0) t_min = t;
    }
    if (dy > 0) {
        double t = (rect.y + rect.height - cy) / dy;
        double x = cx + t * dx;
        if (t >= 0 && t < t_min && x >= rect.x - 1.0 && x <= rect.x + rect.width + 1.0) t_min = t;
    } else if (dy < 0) {
        double t = (rect.y - cy) / dy;
        double x = cx + t * dx;
        if (t >= 0 && t < t_min && x >= rect.x - 1.0 && x <= rect.x + rect.width + 1.0) t_min = t;
    }
    return {cx + t_min * dx, cy + t_min * dy};
}

using ActivationMap = std::unordered_map<int, std::vector<sequence::Activation>>;

ActivationMap collect_sequence_activations(const Diagram& diagram, Repository& repo) {
    ActivationMap result;
    if (diagram.GetType() != DiagramType::Sequence) return result;
    std::vector<std::shared_ptr<Connector>> keep;
    std::vector<const Connector*> raw;
    for (size_t i = 0; i < diagram.GetDiagramLinks().size(); ++i) {
        auto link = diagram.GetDiagramLinks().GetAt(static_cast<short>(i));
        if (!link || link->IsHidden()) continue;
        auto conn = repo.GetConnectorByID(link->GetConnectorID());
        if (conn && conn->GetType() == ConnectorType::Message) {
            keep.push_back(conn);
            raw.push_back(conn.get());
        }
    }
    for (const auto& act : sequence::compute_activations(raw)) {
        result[act.lifelineId].push_back(act);
    }
    return result;
}

std::vector<ScreenPoint> build_connector_screen_points(const Diagram& diagram, const DiagramLink& dlink,
                                                       const Connector& conn, const CoordinateSystem& coords) {
    const DiagramObject* start_dobj = nullptr;
    const DiagramObject* end_dobj = nullptr;
    for (const auto& obj : diagram.GetDiagramObjects()) { // by reference: no atomic ref-count traffic per object
        if (!obj) continue;
        if (obj->GetElementID() == conn.GetClientID()) start_dobj = obj.get();
        if (obj->GetElementID() == conn.GetSupplierID()) end_dobj = obj.get();
    }
    std::vector<ScreenPoint> pts;
    const auto waypoints = dlink.ParseWaypoints();
    if (start_dobj && end_dobj) {
        const ScreenRect r1 = coords.ToScreenRect(*start_dobj);
        const ScreenRect r2 = coords.ToScreenRect(*end_dobj);

        // UML 2.5.1 Sequence Messages: horizontal line between lifeline centerlines (or self-call loop)
        if (diagram.GetType() == DiagramType::Sequence && conn.GetType() == ConnectorType::Message) {
            const double cx1 = r1.x + r1.width / 2.0;
            const double cx2 = r2.x + r2.width / 2.0;
            const int msgY = sequence::message_y(conn);
            double sy = (msgY > 0)
                ? coords.ToScreenPoint(0, -msgY).y
                : (std::min(r1.y, r2.y) + 88.0 + std::max(0, conn.GetSequenceNo() - 1) * 44.0);
            if (start_dobj->GetElementID() == end_dobj->GetElementID()) {
                // Self-call loop on the right side of the lifeline
                constexpr double LoopW = 46.0;
                constexpr double LoopH = 26.0;
                pts.push_back({cx1, sy});
                pts.push_back({cx1 + LoopW, sy});
                pts.push_back({cx1 + LoopW, sy + LoopH});
                pts.push_back({cx1, sy + LoopH});
            } else {
                pts.push_back({cx1, sy});
                pts.push_back({cx2, sy});
            }
            return pts;
        }

        if (!waypoints.empty()) {
            ScreenPoint firstWp = coords.ToScreenPoint(waypoints.front().x, waypoints.front().y);
            pts.push_back(clip_to_rect_border(r1, firstWp));
            for (const auto& wp : waypoints) pts.push_back(coords.ToScreenPoint(wp.x, wp.y));
            ScreenPoint lastWp = coords.ToScreenPoint(waypoints.back().x, waypoints.back().y);
            pts.push_back(clip_to_rect_border(r2, lastWp));
        } else {
            pts.push_back(clip_to_rect_border(r1, {r2.x + r2.width / 2.0, r2.y + r2.height / 2.0}));
            pts.push_back(clip_to_rect_border(r2, {r1.x + r1.width / 2.0, r1.y + r1.height / 2.0}));
        }
    } else if (waypoints.size() >= 2) {
        for (const auto& wp : waypoints) pts.push_back(coords.ToScreenPoint(wp.x, wp.y));
    }
    return pts;
}

void cairo_draw_connector(cairo_t* cr, const Diagram& diagram, const DiagramLink& dlink,
                          Repository& repo, const CoordinateSystem& coords) {
    auto conn = repo.GetConnectorByID(dlink.GetConnectorID());
    if (!conn) return;
    const auto pts = build_connector_screen_points(diagram, dlink, *conn, coords);
    if (pts.size() < 2) return;

    const ConnectorType type = conn->GetType();
    const bool isSeqMsg = (diagram.GetType() == DiagramType::Sequence && type == ConnectorType::Message);
    const auto msgSort = isSeqMsg ? sequence::message_sort(*conn) : sequence::MessageSort::Synchronous;

    cairo_save(cr);
    cairo_hex(cr, isSeqMsg ? tok().OnSurfaceVariant : tok().Secondary);
    cairo_set_line_width(cr, 1.5);
    if (type == ConnectorType::Realization || type == ConnectorType::Dependency ||
        type == ConnectorType::Usage || type == ConnectorType::Abstraction ||
        type == ConnectorType::UseCaseLink || type == ConnectorType::PackageImport ||
        type == ConnectorType::PackageMerge ||
        (isSeqMsg && (msgSort == sequence::MessageSort::Reply || msgSort == sequence::MessageSort::Create))) {
        const double dashes[] = {6.0, 4.0};
        cairo_set_dash(cr, dashes, 2, 0.0);
    } else if (type == ConnectorType::NoteLink) {
        const double dashes[] = {3.0, 3.0};
        cairo_set_dash(cr, dashes, 2, 0.0);
    }

    cairo_move_to(cr, pts[0].x, pts[0].y);
    for (size_t i = 1; i < pts.size(); ++i) cairo_line_to(cr, pts[i].x, pts[i].y);
    cairo_stroke(cr);
    cairo_set_dash(cr, nullptr, 0, 0.0);

    const ScreenPoint& prev = pts[pts.size() - 2];
    const ScreenPoint& tip = pts.back();
    const double angle = std::atan2(tip.y - prev.y, tip.x - prev.x);
    constexpr double ArrowSize = 11.0;
    const double x1 = tip.x - std::cos(angle - std::numbers::pi / 6.0) * ArrowSize;
    const double y1 = tip.y - std::sin(angle - std::numbers::pi / 6.0) * ArrowSize;
    const double x2 = tip.x - std::cos(angle + std::numbers::pi / 6.0) * ArrowSize;
    const double y2 = tip.y - std::sin(angle + std::numbers::pi / 6.0) * ArrowSize;

    if (type == ConnectorType::Generalization || type == ConnectorType::Realization) {
        cairo_move_to(cr, tip.x, tip.y);
        cairo_line_to(cr, x1, y1);
        cairo_line_to(cr, x2, y2);
        cairo_close_path(cr);
        cairo_hex(cr, tok().SurfaceLowest);
        cairo_fill_preserve(cr);
        cairo_hex(cr, tok().Secondary);
        cairo_stroke(cr);
    } else if (type == ConnectorType::Composition || type == ConnectorType::Aggregation) {
        const ScreenPoint& s = pts[0];
        const ScreenPoint& sNext = pts[1];
        const double dx = sNext.x - s.x, dy = sNext.y - s.y;
        const double len = std::hypot(dx, dy);
        if (len > 1e-4) {
            const double ux = dx / len, uy = dy / len;
            const double nx = -uy, ny = ux;
            cairo_move_to(cr, s.x, s.y);
            cairo_line_to(cr, s.x + ux * 7.0 + nx * 4.5, s.y + uy * 7.0 + ny * 4.5);
            cairo_line_to(cr, s.x + ux * 14.0, s.y + uy * 14.0);
            cairo_line_to(cr, s.x + ux * 7.0 - nx * 4.5, s.y + uy * 7.0 - ny * 4.5);
            cairo_close_path(cr);
            cairo_hex(cr, type == ConnectorType::Composition ? tok().Secondary : tok().SurfaceLowest);
            cairo_fill_preserve(cr);
            cairo_hex(cr, tok().Secondary);
            cairo_stroke(cr);
        }
    } else if (type == ConnectorType::Message) {
        if (isSeqMsg && (msgSort == sequence::MessageSort::Reply || msgSort == sequence::MessageSort::Asynchronous ||
                         msgSort == sequence::MessageSort::Create)) {
            // Open arrowhead for Reply / Asynchronous / Create messages (UML 2.5.1 §17.4.4)
            cairo_move_to(cr, x1, y1);
            cairo_line_to(cr, tip.x, tip.y);
            cairo_line_to(cr, x2, y2);
            cairo_stroke(cr);
        } else {
            // Filled arrowhead for Synchronous / Delete calls
            cairo_move_to(cr, tip.x, tip.y);
            cairo_line_to(cr, x1, y1);
            cairo_line_to(cr, x2, y2);
            cairo_close_path(cr);
            cairo_hex(cr, isSeqMsg ? tok().OnSurfaceVariant : tok().Secondary);
            cairo_fill(cr);
        }
    } else if (type == ConnectorType::Dependency || type == ConnectorType::Usage ||
               type == ConnectorType::Abstraction || type == ConnectorType::ControlFlow ||
               type == ConnectorType::ObjectFlow || type == ConnectorType::InterruptFlow ||
               type == ConnectorType::Transition ||
               type == ConnectorType::UseCaseLink || type == ConnectorType::CommunicationMessage ||
               conn->GetDirection() == "Source -> Destination" || conn->GetDirection() == "Bi-Directional") {
        cairo_move_to(cr, x1, y1);
        cairo_line_to(cr, tip.x, tip.y);
        cairo_line_to(cr, x2, y2);
        cairo_stroke(cr);
    }

    std::string label;
    if (isSeqMsg) {
        label = sequence::message_label(*conn);
    } else if (!conn->GetName().empty() || !conn->GetStereotype().empty()) {
        if (!conn->GetStereotype().empty()) label += "«" + conn->GetStereotype() + "» ";
        label += conn->GetName();
    }
    if (!label.empty()) {
        double mx = 0.0, my = 0.0;
        bool leftAligned = false;
        if (isSeqMsg && pts.size() == 4) {
            // Self-call: place label cleanly to the right of the loop
            mx = pts[1].x + 6.0;
            my = (pts[1].y + pts[2].y) / 2.0 + 4.0;
            leftAligned = true;
        } else {
            const size_t midIdx = pts.size() / 2;
            mx = (pts[midIdx - 1].x + pts[midIdx].x) / 2.0;
            my = (pts[midIdx - 1].y + pts[midIdx].y) / 2.0 - 6.0;
        }
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 11.0);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, label.c_str(), &ext);
        const double tx = leftAligned ? mx : (mx - ext.width / 2.0);
        // Subtle halo behind sequence labels so text stays legible across vertical dashed lifelines
        if (isSeqMsg) {
            cairo_hex_alpha(cr, tok().SurfaceLowest, 0.88);
            cairo_rectangle(cr, tx - 3.0, my - ext.height - 2.0, ext.width + 6.0, ext.height + 5.0);
            cairo_fill(cr);
        }
        cairo_hex(cr, isSeqMsg ? tok().OnSurface : tok().OnSurfaceVariant);
        cairo_move_to(cr, tx, my);
        cairo_show_text(cr, label.c_str());
    }
    if (!isSeqMsg && pts.size() >= 2) {
        auto drawEnd = [&](const ScreenPoint& anchor, const ScreenPoint& neighbor,
                           const std::string& role, const std::string& mult) {
            const std::string text = format_end_label(role, mult);
            if (text.empty()) return;
            const ScreenPoint pos = end_label_pos(anchor, neighbor);
            cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 10.5);
            cairo_text_extents_t ext;
            cairo_text_extents(cr, text.c_str(), &ext);
            cairo_hex_alpha(cr, tok().SurfaceLowest, 0.85);
            cairo_rectangle(cr, pos.x - ext.width / 2.0 - 2.0, pos.y - ext.height / 2.0 - 2.0,
                            ext.width + 4.0, ext.height + 4.0);
            cairo_fill(cr);
            cairo_hex(cr, tok().Primary);
            cairo_move_to(cr, pos.x - ext.width / 2.0, pos.y + ext.height / 2.0 - 1.0);
            cairo_show_text(cr, text.c_str());
        };
        drawEnd(pts.front(), pts[1], conn->GetClientRole(), conn->GetClientMultiplicity());
        drawEnd(pts.back(), pts[pts.size() - 2], conn->GetSupplierRole(), conn->GetSupplierMultiplicity());
    }
    cairo_restore(cr);
}

} // namespace

// ---- TikZ backend (ea::tikz): same geometry, Z-order, Nord tokens and M3 metrics as the SVG above.
// Gradients and the drop shadow are not reproduced; the header is a flat band with a divider.
namespace {

namespace tikz = ea::tikz;

tikz::Color tikz_hex(const char* value) { return tikz::Color::FromHex(value); }

tikz::Style tikz_shape(const char* fill, const char* stroke, double width = 1.0) {
    tikz::Style style;
    style.fill = tikz_hex(fill);
    style.stroke = tikz_hex(stroke);
    style.thickness = width;
    return style;
}

tikz::Style tikz_line(const char* stroke, double width = 1.0) {
    tikz::Style style;
    style.stroke = tikz_hex(stroke);
    style.thickness = width;
    return style;
}

// Visibility glyph and signature on one monospace line; the type follows after " : "
void tikz_feature(tikz::Document& doc, const ScreenRect& r, double top, Scope scope, const std::string& signature,
                  const std::string& type, const char* signature_color, const char* custom_ink = nullptr) {
    const tikz::TextFormat mono{false, false, false, true};
    doc.Text({r.x + m3::PadX, top}, std::string(1, visibility_char(scope)),
             tikz_hex(custom_ink ? custom_ink : visibility_color(scope)), mono);

    std::string text = signature;
    if (!type.empty()) text += " : " + type;
    doc.Text({r.x + m3::PadX + m3::Gutter, top}, text, tikz_hex(custom_ink ? custom_ink : signature_color), mono);
}

// Arrow tips and dash pattern per connector type, mirroring RenderSVGConnector's marker choice
void tikz_connector_style(const Connector& conn, tikz::Style& style) {
    const ConnectorType type = conn.GetType();
    constexpr const char* Stealth = "{Stealth}";
    constexpr const char* OpenTriangle = "{Triangle[open]}";

    if (type == ConnectorType::Generalization) {
        style.arrowEnd = OpenTriangle;
    } else if (type == ConnectorType::Realization) {
        style.arrowEnd = OpenTriangle;
        style.dash = "on 6pt off 4pt";
    } else if (type == ConnectorType::Dependency || type == ConnectorType::Usage ||
               type == ConnectorType::Abstraction || type == ConnectorType::UseCaseLink) {
        style.arrowEnd = Stealth;
        style.dash = "on 5pt off 5pt";
    } else if (type == ConnectorType::ControlFlow || type == ConnectorType::ObjectFlow ||
               type == ConnectorType::InterruptFlow ||
               type == ConnectorType::Transition || type == ConnectorType::CommunicationMessage ||
               type == ConnectorType::Message) {
        style.arrowEnd = Stealth;
    } else if (type == ConnectorType::Composition) {
        style.arrowStart = "{Diamond}";
    } else if (type == ConnectorType::Aggregation) {
        style.arrowStart = "{Diamond[open]}";
    } else if (type == ConnectorType::NoteLink) {
        style.dash = "on 3pt off 3pt";
    } else if (conn.GetDirection() == "Source -> Destination" || conn.GetDirection() == "Bi-Directional") {
        style.arrowEnd = Stealth;
    }
}

void tikz_object(tikz::Document& doc, const DiagramObject& dobj, Repository& repo, const CoordinateSystem& coords,
                 bool is_sequence = false, const ActivationMap* activations = nullptr) {
    auto elem = repo.GetElementByID(dobj.GetElementID());
    const ScreenRect r = coords.ToScreenRect(dobj);

    const std::string name = elem ? elem->GetName() : ("ID: " + std::to_string(dobj.GetElementID()));
    const ObjectType type = elem ? elem->GetType() : ObjectType::Class;
    std::string stereotype = elem ? elem->GetStereotype() : "";
    if (type == ObjectType::Interface && stereotype.empty()) stereotype = "interface";
    const NodeStyle style = node_style(type, dobj);

    const tikz::Point center{r.x + r.width / 2.0, r.y + r.height / 2.0};
    const tikz::Point corner{r.x, r.y};

    if (sequence::is_interaction_frame(type)) {
        doc.Rectangle(corner, r.width, r.height, tikz_shape(tok().Surface, tok().Secondary, 1.2));
        const std::string op = (type == ObjectType::InteractionOccurrence)
            ? "ref" : sequence::fragment_operator(elem ? elem->GetNType() : 0);
        doc.Text({r.x + 8.0, r.y + 8.0}, op + (name.empty() ? "" : (" [" + name + "]")),
                 tikz_hex(tok().Primary), tikz::TextFormat{true, false, false, false});
        return;
    }

    if (type == ObjectType::Lifeline || (is_sequence && sequence::is_lifeline_kind(type))) {
        const double hh = std::min(46.0, r.height);
        const double cx = r.x + r.width / 2.0;
        tikz::Style dashed = tikz_line(tok().Outline, 1.2);
        dashed.dash = "on 5pt off 4pt";
        doc.Line({cx, r.y + hh}, {cx, r.y + r.height}, dashed);
        if (activations) {
            if (auto it = activations->find(dobj.GetElementID()); it != activations->end()) {
                for (const auto& a : it->second) {
                    const double top = std::max(coords.ToScreenPoint(0, -a.top).y, r.y + hh);
                    const double bottom = std::min(coords.ToScreenPoint(0, -a.bottom).y, r.y + r.height);
                    if (bottom > top) {
                        doc.Rectangle({cx - 6.0 + a.depth * 6.0, top}, 12.0, bottom - top,
                                      tikz_shape(tok().SurfaceHigh, tok().Primary, 1.0));
                    }
                }
            }
        }
        doc.RoundedRectangle(corner, r.width, hh, 6.0, tikz_shape(tok().SurfaceHigh, tok().Primary, 1.3));
        doc.Text({cx, r.y + hh / 2.0}, name, tikz_hex(tok().OnSurface),
                 tikz::TextFormat{true, false, false, false}, tikz::Anchor::Center);
        return;
    }

    if (type == ObjectType::UseCase) {
        doc.Ellipse(center, r.width / 2.0, r.height / 2.0, tikz_shape(style.body.c_str(), style.accent.c_str()));
        doc.Text(center, name, tikz_hex(style.ink.c_str()), {}, tikz::Anchor::Center);
        return;
    }

    if (type == ObjectType::Note) {
        doc.Rectangle(corner, r.width, r.height, tikz_shape(style.body.c_str(), style.accent.c_str()));
        const std::string text = elem ? elem->GetNotes() : name;
        doc.Text({r.x + m3::PadX, r.y + m3::PadY}, text, tikz_hex(style.ink.c_str()));
        return;
    }

    if (type == ObjectType::InitialNode || type == ObjectType::FinalState) {
        const double radius = std::min(r.width, r.height) / 2.0;
        if (type == ObjectType::InitialNode) {
            const auto c = shape_colors(dobj, tok().OnSurface, tok().Primary, tok().OnSurface);
            doc.Ellipse(center, radius, radius, tikz_shape(c.fill.c_str(), c.line.c_str(), 1.5));
        } else {
            const auto c = shape_colors(dobj, tok().SurfaceLowest, tok().OnSurface, tok().OnSurface);
            doc.Ellipse(center, radius, radius, tikz_shape(c.fill.c_str(), c.line.c_str(), 1.8));
            doc.Ellipse(center, radius * 0.6, radius * 0.6, tikz_shape(c.line.c_str(), c.line.c_str()));
        }
        if (!name.empty()) {
            doc.Text({center.x, r.y + r.height + 4.0}, name, tikz_hex(tok().OnSurface), {}, tikz::Anchor::North);
        }
        return;
    }

    if (type == ObjectType::ForkNode || type == ObjectType::JoinNode) {
        const auto bar = symbols::sync_bar({r.x, r.y, r.width, r.height});
        const auto c = shape_colors(dobj, tok().OnSurface, tok().OnSurface, tok().OnSurface);
        const std::string& one = c.single();
        doc.RoundedRectangle({bar.x, bar.y}, bar.width, bar.height, symbols::SyncBarCornerRadius,
                             tikz_shape(one.c_str(), one.c_str(), 0.1));
        return;
    }

    if (type == ObjectType::Decision || type == ObjectType::MergeNode) {
        const auto c = shape_colors(dobj, tok().SurfaceContainer, tok().Warning, tok().OnSurface);
        doc.Polyline({{center.x, r.y}, {r.x + r.width, center.y}, {center.x, r.y + r.height}, {r.x, center.y}},
                     tikz_shape(c.fill.c_str(), c.line.c_str(), 1.5), true);
        return;
    }

    if (type == ObjectType::Action) {
        const double radius = std::min(16.0, std::min(r.width, r.height) * 0.35);
        const auto c = shape_colors(dobj, tok().SurfaceContainer, tok().Primary, tok().OnSurface);
        doc.RoundedRectangle(corner, r.width, r.height, radius, tikz_shape(c.fill.c_str(), c.line.c_str(), 1.3));
        doc.Text(center, name, tikz_hex(c.ink.c_str()), {}, tikz::Anchor::Center);
        return;
    }

    // UML card (class, interface, package, component, ...)
    doc.RoundedRectangle(corner, r.width, r.height, m3::CornerRadius, tikz_shape(style.body.c_str(), style.accent.c_str()));

    const double headerH = stereotype.empty() ? m3::HeaderH : m3::HeaderStereoH;
    doc.Line({r.x, r.y + headerH}, {r.x + r.width, r.y + headerH}, tikz_line(tok().Secondary, 1.2));

    double top = r.y + (stereotype.empty() ? 9.0 : 3.0);
    if (!stereotype.empty()) {
        const char* stColor = style.customFill
            ? style.ink.c_str()
            : (type == ObjectType::Class ? tok().Primary : style.accent.c_str());
        doc.Text({center.x, top}, "<<" + stereotype + ">>",
                 tikz_hex(stColor), {}, tikz::Anchor::North);
        top += 18.0;
    }
    doc.Text({center.x, top}, name, tikz_hex(style.ink.c_str()), tikz::TextFormat{true, false, false, false},
             tikz::Anchor::North);

    // Attribute and method compartments on the 4 px grid
    double y = r.y + headerH;
    const double bottom = r.y + r.height;
    if (elem) {
        const char* customInk = style.customFill ? style.ink.c_str() : nullptr;
        const auto& attrs = elem->GetAttributes();
        if (attrs.size() > 0) y += m3::PadY;
        for (size_t i = 0; i < attrs.size() && y + m3::LineH <= bottom; ++i) {
            const auto& attr = attrs[i];
            if (!attr) continue;
            tikz_feature(doc, r, y, attr->GetVisibility(), attr->GetName(), attr->GetType(), tok().OnSurfaceVariant, customInk);
            y += m3::LineH;
        }
        if (attrs.size() > 0) y += m3::PadY;

        const auto& methods = elem->GetMethods();
        if (methods.size() > 0 && y + m3::PadY + m3::LineH <= bottom) {
            doc.Line({r.x, y}, {r.x + r.width, y}, tikz_line(tok().OutlineVariant));
            y += m3::PadY;
            for (size_t i = 0; i < methods.size() && y + m3::LineH <= bottom; ++i) {
                const auto& meth = methods[i];
                if (!meth) continue;
                tikz_feature(doc, r, y, meth->GetVisibility(), meth->GetName() + "()", meth->GetReturnType(), tok().OnSurface, customInk);
                y += m3::LineH;
            }
        }
    }
}

void tikz_connector(tikz::Document& doc, const DiagramLink& dlink, Repository& repo, const CoordinateSystem& coords) {
    auto conn = repo.GetConnectorByID(dlink.GetConnectorID());
    if (!conn) return;

    auto diag = repo.GetDiagramByID(dlink.GetDiagramID());
    std::vector<ScreenPoint> screen_pts = diag
        ? build_connector_screen_points(*diag, dlink, *conn, coords)
        : std::vector<ScreenPoint>{};
    if (screen_pts.size() < 2) {
        for (const auto& wp : dlink.ParseWaypoints()) {
            screen_pts.push_back(coords.ToScreenPoint(wp.x, wp.y));
        }
    }
    if (screen_pts.size() < 2) return;

    tikz::Style style = tikz_line(tok().Secondary, 1.5);
    tikz_connector_style(*conn, style);
    const bool isSeqMsg = (diag && diag->GetType() == DiagramType::Sequence && conn->GetType() == ConnectorType::Message);
    if (isSeqMsg) {
        const auto sort = sequence::message_sort(*conn);
        if (sort == sequence::MessageSort::Reply || sort == sequence::MessageSort::Create) {
            style.dash = "on 5pt off 4pt";
        }
    }

    std::vector<tikz::Point> path;
    path.reserve(screen_pts.size());
    for (const auto& p : screen_pts) path.push_back({p.x, p.y});
    doc.Polyline(path, style);

    const std::string label = isSeqMsg ? sequence::message_label(*conn) : conn->GetName();
    if (!label.empty()) {
        const tikz::Point mid = (isSeqMsg && screen_pts.size() == 4)
            ? tikz::Point{screen_pts[1].x + 8.0, (screen_pts[1].y + screen_pts[2].y) / 2.0}
            : tikz::Point{(screen_pts[0].x + screen_pts[1].x) / 2.0,
                          (screen_pts[0].y + screen_pts[1].y) / 2.0 - 6.0};
        doc.Text(mid, label, tikz_hex(tok().OnSurfaceVariant), {},
                 (isSeqMsg && screen_pts.size() == 4) ? tikz::Anchor::TopLeft : tikz::Anchor::Center);
    }
    if (!isSeqMsg && screen_pts.size() >= 2) {
        const std::string srcText = format_end_label(conn->GetClientRole(), conn->GetClientMultiplicity());
        if (!srcText.empty()) {
            const ScreenPoint p = end_label_pos(screen_pts.front(), screen_pts[1]);
            doc.Text({p.x, p.y}, srcText, tikz_hex(tok().Primary), tikz::TextFormat{true, false, false, false}, tikz::Anchor::Center);
        }
        const std::string dstText = format_end_label(conn->GetSupplierRole(), conn->GetSupplierMultiplicity());
        if (!dstText.empty()) {
            const ScreenPoint p = end_label_pos(screen_pts.back(), screen_pts[screen_pts.size() - 2]);
            doc.Text({p.x, p.y}, dstText, tikz_hex(tok().Primary), tikz::TextFormat{true, false, false, false}, tikz::Anchor::Center);
        }
    }
}

} // namespace

DiagramRenderer::DiagramRenderer() = default;
DiagramRenderer::~DiagramRenderer() = default;

std::string DiagramRenderer::RenderToSVG(const Diagram& diagram, Repository& repo) {
    const TokenScope theme(m_theme);
    std::vector<std::shared_ptr<DiagramObject>> objects;
    for (size_t i = 0; i < diagram.GetDiagramObjects().size(); ++i) {
        objects.push_back(diagram.GetDiagramObjects()[i]);
    }

    std::vector<std::shared_ptr<DiagramLink>> links;
    for (size_t i = 0; i < diagram.GetDiagramLinks().size(); ++i) {
        links.push_back(diagram.GetDiagramLinks()[i]);
    }

    CoordinateSystem coords(50.0);
    coords.ComputeBounds(objects, links);

    double width = coords.GetCanvasWidth();
    double height = coords.GetCanvasHeight();

    std::ostringstream svg;
    svg << "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>\n";
    svg << "<svg xmlns=\"http://www.w3.org/2000/svg\" version=\"1.1\" "
        << "width=\"" << width << "\" height=\"" << height << "\" "
        << "viewBox=\"0 0 " << width << " " << height << "\">\n";

    // Defs: UML markers in Nord Frost, M3 elevation-1 shadow, Gemini header gradient
    svg << "<defs>\n"
        << "  <marker id=\"generalization\" markerWidth=\"12\" markerHeight=\"12\" refX=\"12\" refY=\"6\" orient=\"auto\">\n"
        << "    <polygon points=\"0 0, 12 6, 0 12\" fill=\"" << tok().SurfaceLowest << "\" stroke=\"" << tok().Secondary << "\" stroke-width=\"1.5\" />\n"
        << "  </marker>\n"
        << "  <marker id=\"arrow\" markerWidth=\"10\" markerHeight=\"10\" refX=\"10\" refY=\"5\" orient=\"auto\">\n"
        << "    <path d=\"M0,0 L10,5 L0,10\" fill=\"none\" stroke=\"" << tok().Secondary << "\" stroke-width=\"1.5\" />\n"
        << "  </marker>\n"
        << "  <marker id=\"arrow-filled\" markerWidth=\"11\" markerHeight=\"10\" refX=\"10\" refY=\"5\" orient=\"auto\">\n"
        << "    <polygon points=\"0 0, 10 5, 0 10\" fill=\"" << tok().OnSurfaceVariant << "\" />\n"
        << "  </marker>\n"
        << "  <marker id=\"composition\" markerWidth=\"16\" markerHeight=\"10\" refX=\"16\" refY=\"5\" orient=\"auto\">\n"
        << "    <polygon points=\"0 5, 8 0, 16 5, 8 10\" fill=\"" << tok().Secondary << "\" stroke=\"" << tok().Secondary << "\" stroke-width=\"1\" />\n"
        << "  </marker>\n"
        << "  <marker id=\"aggregation\" markerWidth=\"16\" markerHeight=\"10\" refX=\"16\" refY=\"5\" orient=\"auto\">\n"
        << "    <polygon points=\"0 5, 8 0, 16 5, 8 10\" fill=\"" << tok().SurfaceLowest << "\" stroke=\"" << tok().Secondary << "\" stroke-width=\"1.5\" />\n"
        << "  </marker>\n"
        << "  <filter id=\"drop-shadow\" x=\"-5%\" y=\"-5%\" width=\"115%\" height=\"120%\">\n"
        << "    <feDropShadow dx=\"0\" dy=\"3\" stdDeviation=\"3\" flood-color=\"" << tok().ShadowColor << "\" flood-opacity=\"" << tok().ShadowOpacity << "\" />\n"
        << "  </filter>\n"
        << "  <linearGradient id=\"m3-header\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\">\n"
        << "    <stop offset=\"0\" stop-color=\"" << tok().SurfaceHigh << "\" /><stop offset=\"1\" stop-color=\"" << tok().HeaderEnd << "\" />\n"
        << "  </linearGradient>\n"
        << "</defs>\n\n";

    // Background: M3 surface-container-lowest
    // (absolute size: SVG Tiny viewers such as QtSvg read "100%" as 100 user units)
    svg << "<rect x=\"0\" y=\"0\" width=\"" << width << "\" height=\"" << height << "\" fill=\"" << tok().SurfaceLowest << "\" />\n";

    // Diagram title: M3 headline medium
    svg << "<text x=\"20\" y=\"36\" font-family=\"" << SansFamily << "\" font-size=\"24\" font-weight=\"600\" letter-spacing=\"-0.2\" fill=\"" << tok().OnSurfaceVariant << "\">"
        << utils::escape_xml(diagram.GetName()) << " (" << to_string(diagram.GetType()) << ")</text>\n";

    // Sort elements by EA Z-order (containers & higher Sequence first, frontmost last)
    std::stable_sort(objects.begin(), objects.end(), [&](const auto& a, const auto& b) {
        if (!a || !b) return static_cast<bool>(a);
        return z_layer_order(*a, objects, repo) < z_layer_order(*b, objects, repo);
    });

    const ActivationMap seq_activations = collect_sequence_activations(diagram, repo);
    const bool is_seq = (diagram.GetType() == DiagramType::Sequence);

    // Render Elements first (containers behind nodes)
    for (const auto& obj : objects) {
        if (!obj) continue;
        auto elem = repo.GetElementByID(obj->GetElementID());
        const ObjectType otype = elem ? elem->GetType() : ObjectType::Class;
        if (sequence::is_interaction_frame(otype)) {
            const ScreenRect r = coords.ToScreenRect(*obj);
            const std::string op = (otype == ObjectType::InteractionOccurrence)
                ? "ref" : sequence::fragment_operator(elem ? elem->GetNType() : 0);
            const std::string title = elem ? elem->GetName() : "";
            const double tag_w = std::max(44.0, static_cast<double>(op.size()) * 9.0 + 18.0);
            constexpr double tag_h = 22.0;
            svg << "<rect x=\"" << r.x << "\" y=\"" << r.y << "\" width=\"" << r.width << "\" height=\"" << r.height
                << "\" fill=\"" << tok().Primary << "\" fill-opacity=\"0.06\" stroke=\"" << tok().Secondary
                << "\" stroke-width=\"1.3\" />\n"
                << "<polygon points=\"" << r.x << "," << r.y << " " << (r.x + tag_w) << "," << r.y << " "
                << (r.x + tag_w) << "," << (r.y + tag_h - 6.0) << " " << (r.x + tag_w - 6.0) << "," << (r.y + tag_h)
                << " " << r.x << "," << (r.y + tag_h) << "\" fill=\"" << tok().SurfaceContainer << "\" stroke=\""
                << tok().Secondary << "\" stroke-width=\"1.2\" />\n"
                << "<text x=\"" << (r.x + 8.0) << "\" y=\"" << (r.y + 15.0) << "\" font-family=\"" << SansFamily
                << "\" font-size=\"11\" font-weight=\"700\" fill=\"" << tok().Primary << "\">" << utils::escape_xml(op) << "</text>\n";
            if (!title.empty()) {
                svg << "<text x=\"" << (r.x + 10.0) << "\" y=\"" << (r.y + tag_h + 15.0) << "\" font-family=\"" << SansFamily
                    << "\" font-size=\"11\" fill=\"" << tok().OnSurfaceVariant << "\">[" << utils::escape_xml(title) << "]</text>\n";
            }
            continue;
        }
        if (otype == ObjectType::Lifeline || (is_seq && sequence::is_lifeline_kind(otype))) {
            const ScreenRect r = coords.ToScreenRect(*obj);
            const std::string name = elem ? elem->GetName() : ("ID:" + std::to_string(obj->GetElementID()));
            const std::string stereo = elem ? elem->GetStereotype() : "";
            const double cx = r.x + r.width / 2.0;
            const bool is_actor = (otype == ObjectType::Actor);
            const double hh = std::min(is_actor ? 74.0 : 46.0, r.height);
            const double head_w = std::clamp(std::max(r.width, static_cast<double>(name.size()) * 7.5 + 24.0), 96.0, 260.0);
            const double head_x = cx - head_w / 2.0;

            // Dashed vertical lifeline
            svg << "<line x1=\"" << cx << "\" y1=\"" << (r.y + hh) << "\" x2=\"" << cx << "\" y2=\"" << (r.y + r.height)
                << "\" stroke=\"" << tok().OnSurfaceVariant << "\" stroke-opacity=\"0.65\" stroke-width=\"1.3\" stroke-dasharray=\"6,4\" />\n";

            // Activation bars
            if (auto it = seq_activations.find(obj->GetElementID()); it != seq_activations.end()) {
                for (const auto& a : it->second) {
                    const double top = std::max(coords.ToScreenPoint(0, -a.top).y, r.y + hh);
                    const double bottom = std::min(coords.ToScreenPoint(0, -a.bottom).y, r.y + r.height);
                    if (bottom > top) {
                        const double ax = cx - 6.0 + a.depth * 6.0;
                        svg << "<rect x=\"" << ax << "\" y=\"" << top << "\" width=\"12\" height=\"" << (bottom - top)
                            << "\" rx=\"2\" fill=\"" << tok().SurfaceHigh << "\" stroke=\"" << tok().Primary
                            << "\" stroke-width=\"1.1\" />\n";
                    }
                }
            }

            if (is_actor) {
                svg_actor(svg, {head_x, r.y, head_w, hh}, name, tok().Primary);
            } else {
                svg << "<rect x=\"" << head_x << "\" y=\"" << r.y << "\" width=\"" << head_w << "\" height=\"" << hh
                    << "\" rx=\"8\" ry=\"8\" fill=\"" << tok().SurfaceHigh << "\" stroke=\"" << tok().Primary
                    << "\" stroke-width=\"1.4\" filter=\"url(#drop-shadow)\" />\n";
                double ty = r.y + (stereo.empty() ? (hh / 2.0 + 4.5) : (hh / 2.0 + 9.0));
                if (!stereo.empty()) {
                    svg << "<text x=\"" << cx << "\" y=\"" << (r.y + 15.0) << "\" font-family=\"" << SansFamily
                        << "\" font-size=\"10\" text-anchor=\"middle\" fill=\"" << tok().Primary << "\">&#171;"
                        << utils::escape_xml(stereo) << "&#187;</text>\n";
                }
                svg << "<text x=\"" << cx << "\" y=\"" << ty << "\" font-family=\"" << SansFamily
                    << "\" font-size=\"12\" font-weight=\"600\" text-decoration=\"underline\" text-anchor=\"middle\" fill=\""
                    << tok().OnSurface << "\">" << utils::escape_xml(name) << "</text>\n";
            }
            continue;
        }
        RenderSVGObject(svg, *obj, repo, coords);
    }

    // Render Connectors on top so arrowheads and labels are never obscured by element cards
    for (const auto& link : links) {
        if (link && !link->IsHidden()) {
            RenderSVGConnector(svg, *link, repo, coords);
        }
    }

    svg << "</svg>\n";
    return svg.str();
}

void DiagramRenderer::RenderSVGObject(std::ostringstream& svg, const DiagramObject& dobj, Repository& repo, const CoordinateSystem& coords) {
    auto elem = repo.GetElementByID(dobj.GetElementID());
    ScreenRect r = coords.ToScreenRect(dobj);

    std::string name = elem ? elem->GetName() : ("ID: " + std::to_string(dobj.GetElementID()));
    ObjectType type = elem ? elem->GetType() : ObjectType::Class;
    std::string stereotype = elem ? elem->GetStereotype() : "";
    if (type == ObjectType::Interface && stereotype.empty()) stereotype = "interface";
    const NodeStyle style = node_style(type, dobj);

    if (type == ObjectType::UseCase) {
        double cx = r.x + r.width / 2.0;
        double cy = r.y + r.height / 2.0;
        svg << "<ellipse cx=\"" << cx << "\" cy=\"" << cy << "\" rx=\"" << (r.width / 2.0) << "\" ry=\"" << (r.height / 2.0) << "\" "
            << "fill=\"" << style.body.c_str() << "\" stroke=\"" << style.accent.c_str() << "\" stroke-width=\"1\" filter=\"url(#drop-shadow)\" />\n";
        svg << "<text x=\"" << cx << "\" y=\"" << (cy + 5) << "\" font-family=\"" << SansFamily << "\" font-size=\"13\" font-weight=\"500\" "
            << "text-anchor=\"middle\" fill=\"" << style.ink.c_str() << "\">" << utils::escape_xml(name) << "</text>\n";
        return;
    }

    if (type == ObjectType::Note) {
        constexpr double Fold = 12.0;
        svg << "<polygon points=\""
            << r.x << " " << r.y << ", "
            << (r.x + r.width - Fold) << " " << r.y << ", "
            << (r.x + r.width) << " " << (r.y + Fold) << ", "
            << (r.x + r.width) << " " << (r.y + r.height) << ", "
            << r.x << " " << (r.y + r.height) << "\" "
            << "fill=\"" << style.body.c_str() << "\" stroke=\"" << style.accent.c_str() << "\" stroke-width=\"1\" filter=\"url(#drop-shadow)\" />\n";
        svg << "<polygon points=\""
            << (r.x + r.width - Fold) << " " << r.y << ", "
            << (r.x + r.width - Fold) << " " << (r.y + Fold) << ", "
            << (r.x + r.width) << " " << (r.y + Fold) << "\" "
            << "fill=\"" << (style.customFill ? style.body.c_str() : tok().SurfaceHigh) << "\" stroke=\"" << style.accent.c_str() << "\" stroke-width=\"1\" />\n";

        svg_note_text(svg, r, elem ? elem->GetNotes() : name, Fold, style.customFill ? style.ink.c_str() : nullptr);
        return;
    }

    if (type == ObjectType::Actor) {
        svg_actor(svg, r, name, tok().Success);
        return;
    }

    if (type == ObjectType::ActivityPartition || type == ObjectType::Boundary) {
        const double header_h = (type == ObjectType::ActivityPartition) ? std::min(26.0, r.height) : 0.0;
        svg << "<rect x=\"" << r.x << "\" y=\"" << r.y << "\" width=\"" << r.width << "\" height=\"" << r.height
            << "\" rx=\"8\" ry=\"8\" fill=\"" << tok().SurfaceContainer << "\" fill-opacity=\"0.18\" stroke=\""
            << tok().Secondary << "\" stroke-width=\"1.3\" />\n";
        if (header_h > 0.0) {
            svg << "<line x1=\"" << r.x << "\" y1=\"" << (r.y + header_h) << "\" x2=\"" << (r.x + r.width)
                << "\" y2=\"" << (r.y + header_h) << "\" stroke=\"" << tok().Secondary << "\" stroke-width=\"1.2\" />\n";
        }
        svg << "<text x=\"" << (r.x + r.width / 2.0) << "\" y=\"" << (r.y + 18.0) << "\" font-family=\"" << SansFamily
            << "\" font-size=\"13\" font-weight=\"600\" text-anchor=\"middle\" fill=\"" << tok().OnSurface << "\">"
            << utils::escape_xml(name) << "</text>\n";
        return;
    }

    if (type == ObjectType::InitialNode || type == ObjectType::FinalState) {
        const double d = std::min(r.width, r.height);
        const double cx = r.x + r.width / 2.0, cy = r.y + r.height / 2.0;
        if (type == ObjectType::InitialNode) {
            const auto c = shape_colors(dobj, tok().OnSurface, tok().Primary, tok().OnSurface);
            svg << "<circle cx=\"" << cx << "\" cy=\"" << cy << "\" r=\"" << (d / 2.0)
                << "\" fill=\"" << c.fill << "\" stroke=\"" << c.line << "\" stroke-width=\"1.5\" />\n";
        } else {
            const auto c = shape_colors(dobj, tok().SurfaceLowest, tok().OnSurface, tok().OnSurface);
            svg << "<circle cx=\"" << cx << "\" cy=\"" << cy << "\" r=\"" << (d / 2.0)
                << "\" fill=\"" << c.fill << "\" stroke=\"" << c.line << "\" stroke-width=\"1.8\" />\n"
                << "<circle cx=\"" << cx << "\" cy=\"" << cy << "\" r=\"" << (d * 0.3)
                << "\" fill=\"" << c.line << "\" />\n";
        }
        if (!name.empty()) {
            svg << "<text x=\"" << cx << "\" y=\"" << (r.y + r.height + 14.0) << "\" font-family=\"" << SansFamily
                << "\" font-size=\"11\" text-anchor=\"middle\" fill=\"" << tok().OnSurface << "\">"
                << utils::escape_xml(name) << "</text>\n";
        }
        return;
    }

    if (type == ObjectType::ForkNode || type == ObjectType::JoinNode) {
        const auto bar = symbols::sync_bar({r.x, r.y, r.width, r.height});
        const auto c = shape_colors(dobj, tok().OnSurface, tok().OnSurface, tok().OnSurface);
        const std::string& one = c.single();
        svg << "<rect x=\"" << bar.x << "\" y=\"" << bar.y << "\" width=\"" << bar.width << "\" height=\"" << bar.height
            << "\" rx=\"" << symbols::SyncBarCornerRadius << "\" ry=\"" << symbols::SyncBarCornerRadius
            << "\" fill=\"" << one << "\" />\n";
        return;
    }

    if (type == ObjectType::Decision || type == ObjectType::MergeNode) {
        const double cx = r.x + r.width / 2.0, cy = r.y + r.height / 2.0;
        const auto c = shape_colors(dobj, tok().SurfaceContainer, tok().Warning, tok().OnSurface);
        svg << "<polygon points=\"" << cx << "," << r.y << " " << (r.x + r.width) << "," << cy << " "
            << cx << "," << (r.y + r.height) << " " << r.x << "," << cy << "\" fill=\""
            << c.fill << "\" stroke=\"" << c.line << "\" stroke-width=\"1.5\" />\n";
        return;
    }

    if (type == ObjectType::Action || type == ObjectType::Activity || type == ObjectType::ExceptionHandler) {
        const double rad = std::min(16.0, std::min(r.width, r.height) * 0.35);
        const auto c = shape_colors(dobj, tok().SurfaceContainer,
                                    (type == ObjectType::ExceptionHandler) ? tok().Warning : tok().Primary, tok().OnSurface);
        svg << "<rect x=\"" << r.x << "\" y=\"" << r.y << "\" width=\"" << r.width << "\" height=\"" << r.height
            << "\" rx=\"" << rad << "\" ry=\"" << rad << "\" fill=\"" << c.fill
            << "\" stroke=\"" << c.line << "\" stroke-width=\"1.3\" />\n";
        const auto max_chars = static_cast<size_t>(std::max(1.0, (r.width - 12.0) / (10.0 * SansAdvanceEm)));
        const auto max_lines = static_cast<size_t>(std::max(1.0, (r.height - 8.0) / 13.0));
        const auto lines = wrap_text(name, max_chars, max_lines);
        const double total_h = static_cast<double>(lines.size()) * 13.0;
        double y = r.y + (r.height - total_h) / 2.0 + 10.0;
        for (const auto& line : lines) {
            svg << "<text x=\"" << (r.x + r.width / 2.0) << "\" y=\"" << y
                << "\" font-family=\"" << SansFamily << "\" font-size=\"10\" text-anchor=\"middle\" fill=\""
                << c.ink << "\">" << utils::escape_xml(line) << "</text>\n";
            y += 13.0;
        }
        return;
    }

    if (type == ObjectType::Node || type == ObjectType::Device || type == ObjectType::ExecutionEnvironment) {
        const double d = std::clamp(std::min(r.width, r.height) * 0.14, 10.0, 16.0);
        const double fw = std::max(16.0, r.width - d), fh = std::max(16.0, r.height - d);
        const char* stroke = (type == ObjectType::Device) ? tok().Primary
                             : (type == ObjectType::ExecutionEnvironment ? tok().Tertiary : tok().Secondary);
        svg << "<polygon points=\"" << r.x << "," << (r.y + d) << " " << (r.x + d) << "," << r.y << " "
            << (r.x + r.width) << "," << r.y << " " << (r.x + fw) << "," << (r.y + d) << "\" fill=\""
            << tok().SurfaceHigh << "\" stroke=\"" << stroke << "\" stroke-width=\"1.2\" />\n"
            << "<polygon points=\"" << (r.x + fw) << "," << (r.y + d) << " " << (r.x + r.width) << "," << r.y << " "
            << (r.x + r.width) << "," << (r.y + fh) << " " << (r.x + fw) << "," << (r.y + r.height) << "\" fill=\""
            << tok().Surface << "\" stroke=\"" << stroke << "\" stroke-width=\"1.2\" />\n"
            << "<rect x=\"" << r.x << "\" y=\"" << (r.y + d) << "\" width=\"" << fw << "\" height=\"" << fh
            << "\" fill=\"" << tok().SurfaceContainer << "\" stroke=\"" << stroke << "\" stroke-width=\"1.2\" />\n";
        std::string st = stereotype;
        if (st.empty()) {
            if (type == ObjectType::Device) st = "device";
            else if (type == ObjectType::ExecutionEnvironment) st = "executionEnvironment";
        }
        double ty = r.y + d + 20.0;
        if (!st.empty()) {
            svg << "<text x=\"" << (r.x + fw / 2.0) << "\" y=\"" << ty << "\" font-family=\"" << SansFamily
                << "\" font-size=\"11\" text-anchor=\"middle\" fill=\"" << stroke << "\">&#171;"
                << utils::escape_xml(st) << "&#187;</text>\n";
            ty += 18.0;
        }
        svg << "<text x=\"" << (r.x + fw / 2.0) << "\" y=\"" << ty << "\" font-family=\"" << SansFamily
            << "\" font-size=\"13\" font-weight=\"600\" text-anchor=\"middle\" fill=\"" << tok().OnSurface << "\">"
            << utils::escape_xml(name) << "</text>\n";
        return;
    }

    if (type == ObjectType::Artifact) {
        svg << "<rect x=\"" << r.x << "\" y=\"" << r.y << "\" width=\"" << r.width << "\" height=\"" << r.height
            << "\" rx=\"8\" ry=\"8\" fill=\"" << tok().SurfaceContainer << "\" stroke=\"" << tok().Tertiary
            << "\" stroke-width=\"1.2\" />\n";
        const double dx = r.x + r.width - 24.0, dy = r.y + 8.0;
        svg << "<polygon points=\"" << dx << "," << dy << " " << (dx + 9.0) << "," << dy << " "
            << (dx + 14.0) << "," << (dy + 5.0) << " " << (dx + 14.0) << "," << (dy + 18.0) << " "
            << dx << "," << (dy + 18.0) << "\" fill=\"" << tok().SurfaceHigh << "\" stroke=\"" << tok().Tertiary
            << "\" stroke-width=\"1\" />\n";
        const std::string st = stereotype.empty() ? "artifact" : stereotype;
        svg << "<text x=\"" << (r.x + (r.width - 18.0) / 2.0) << "\" y=\"" << (r.y + 20.0) << "\" font-family=\"" << SansFamily
            << "\" font-size=\"11\" text-anchor=\"middle\" fill=\"" << tok().Tertiary << "\">&#171;"
            << utils::escape_xml(st) << "&#187;</text>\n"
            << "<text x=\"" << (r.x + (r.width - 18.0) / 2.0) << "\" y=\"" << (r.y + r.height / 2.0 + 8.0)
            << "\" font-family=\"" << SansFamily << "\" font-size=\"13\" font-weight=\"600\" text-anchor=\"middle\" fill=\""
            << tok().OnSurface << "\">" << utils::escape_xml(name) << "</text>\n";
        return;
    }

    if (type == ObjectType::ObjectNode) {
        const bool is_pin = (r.width <= 28.0 && r.height <= 28.0);
        svg << "<rect x=\"" << r.x << "\" y=\"" << r.y << "\" width=\"" << r.width << "\" height=\"" << r.height
            << "\" rx=\"" << (is_pin ? 2.0 : 5.0) << "\" ry=\"" << (is_pin ? 2.0 : 5.0) << "\" fill=\""
            << (is_pin ? tok().SurfaceHigh : tok().SurfaceContainer) << "\" stroke=\""
            << (is_pin ? tok().Warning : tok().Primary) << "\" stroke-width=\"1.3\" />\n";
        return;
    }

    // UML card (class, interface, package, component, ...): 12 px corners, header gradient clipped to them
    // unique within this document even for symbols not saved yet (instance id 0)
    const std::string clip_id = "card-" + std::to_string(reinterpret_cast<std::uintptr_t>(&dobj));
    svg << "<clipPath id=\"" << clip_id << "\"><rect x=\"" << r.x << "\" y=\"" << r.y << "\" width=\"" << r.width << "\" height=\"" << r.height
        << "\" rx=\"" << m3::CornerRadius << "\" ry=\"" << m3::CornerRadius << "\" /></clipPath>\n";
    svg << "<rect x=\"" << r.x << "\" y=\"" << r.y << "\" width=\"" << r.width << "\" height=\"" << r.height << "\" "
        << "rx=\"" << m3::CornerRadius << "\" ry=\"" << m3::CornerRadius << "\" fill=\"" << style.body.c_str() << "\" filter=\"url(#drop-shadow)\" />\n";

    const double header_h = stereotype.empty() ? m3::HeaderH : m3::HeaderStereoH;
    if (!style.customFill) {
        svg << "<rect x=\"" << r.x << "\" y=\"" << r.y << "\" width=\"" << r.width << "\" height=\"" << header_h
            << "\" fill=\"url(#m3-header)\" clip-path=\"url(#" << clip_id << ")\" />\n";
    }

    const double cx = r.x + r.width / 2.0;
    double baseline = r.y + (stereotype.empty() ? 23.0 : 17.0);
    if (!stereotype.empty()) {
        const char* stColor = style.customFill
            ? style.ink.c_str()
            : (type == ObjectType::Class ? tok().Primary : style.accent.c_str());
        svg << "<text x=\"" << cx << "\" y=\"" << baseline << "\" font-family=\"" << SansFamily << "\" font-size=\"11\" font-weight=\"500\" letter-spacing=\"0.5\" "
            << "text-anchor=\"middle\" fill=\"" << stColor << "\">&#171;"
            << utils::escape_xml(stereotype) << "&#187;</text>\n";
        baseline += 18.0;
    }
    svg << "<text x=\"" << cx << "\" y=\"" << baseline << "\" font-family=\"" << SansFamily << "\" font-size=\"14\" font-weight=\"600\" letter-spacing=\"0.15\" "
        << "text-anchor=\"middle\" fill=\"" << style.ink.c_str() << "\">" << utils::escape_xml(name) << "</text>\n";
    svg_divider(svg, r, r.y + header_h);

    // Attribute and operation compartments on the 4 px grid
    double y = r.y + header_h;
    const double bottom = r.y + r.height;
    if (elem) {
        const char* customInk = style.customFill ? style.ink.c_str() : nullptr;
        const auto& attrs = elem->GetAttributes();
        if (attrs.size() > 0) y += m3::PadY;
        for (size_t i = 0; i < attrs.size() && y + m3::LineH <= bottom; ++i) {
            const auto& attr = attrs[i];
            if (!attr) continue;
            svg_feature(svg, r, y, attr->GetVisibility(), attr->GetName(), attr->GetType(), tok().OnSurfaceVariant, customInk);
            y += m3::LineH;
        }
        if (attrs.size() > 0) y += m3::PadY;

        const auto& methods = elem->GetMethods();
        if (methods.size() > 0 && y + m3::PadY + m3::LineH <= bottom) {
            svg_divider(svg, r, y);
            y += m3::PadY;
            for (size_t i = 0; i < methods.size() && y + m3::LineH <= bottom; ++i) {
                const auto& meth = methods[i];
                if (!meth) continue;
                svg_feature(svg, r, y, meth->GetVisibility(), meth->GetName() + "()", meth->GetReturnType(), tok().OnSurface, customInk);
                y += m3::LineH;
            }
        }
    }

    if (type == ObjectType::Component) svg_component_glyph(svg, r, style.accent.c_str());

    // 1 px M3 outline on top
    svg << "<rect x=\"" << r.x << "\" y=\"" << r.y << "\" width=\"" << r.width << "\" height=\"" << r.height << "\" "
        << "rx=\"" << m3::CornerRadius << "\" ry=\"" << m3::CornerRadius << "\" fill=\"none\" stroke=\"" << style.accent.c_str() << "\" stroke-width=\"1\" />\n";
}

void DiagramRenderer::RenderSVGConnector(std::ostringstream& svg, const DiagramLink& dlink, Repository& repo, const CoordinateSystem& coords) {
    auto conn = repo.GetConnectorByID(dlink.GetConnectorID());
    if (!conn) return;

    auto diag = repo.GetDiagramByID(dlink.GetDiagramID());
    std::vector<ScreenPoint> screen_pts = diag
        ? build_connector_screen_points(*diag, dlink, *conn, coords)
        : std::vector<ScreenPoint>{};
    if (screen_pts.size() < 2) {
        for (const auto& wp : dlink.ParseWaypoints()) {
            screen_pts.push_back(coords.ToScreenPoint(wp.x, wp.y));
        }
    }

    if (screen_pts.size() < 2) return;

    // Marker selection
    std::string marker_end = "";
    std::string stroke_dash = "";
    std::string stroke_color = tok().Secondary;
    ConnectorType type = conn->GetType();
    const bool isSeqMsg = (diag && diag->GetType() == DiagramType::Sequence && type == ConnectorType::Message);

    if (isSeqMsg) {
        stroke_color = tok().OnSurfaceVariant;
        const auto sort = sequence::message_sort(*conn);
        if (sort == sequence::MessageSort::Reply || sort == sequence::MessageSort::Create) {
            stroke_dash = "stroke-dasharray=\"6,4\"";
            marker_end = "marker-end=\"url(#arrow)\"";
        } else if (sort == sequence::MessageSort::Asynchronous) {
            marker_end = "marker-end=\"url(#arrow)\"";
        } else {
            marker_end = "marker-end=\"url(#arrow-filled)\"";
        }
    } else if (type == ConnectorType::Generalization) {
        marker_end = "marker-end=\"url(#generalization)\"";
    } else if (type == ConnectorType::Realization) {
        marker_end = "marker-end=\"url(#generalization)\"";
        stroke_dash = "stroke-dasharray=\"6,4\"";
    } else if (type == ConnectorType::Dependency || type == ConnectorType::Usage ||
               type == ConnectorType::Abstraction || type == ConnectorType::UseCaseLink) {
        marker_end = "marker-end=\"url(#arrow)\"";
        stroke_dash = "stroke-dasharray=\"5,5\"";
    } else if (type == ConnectorType::ControlFlow || type == ConnectorType::ObjectFlow ||
               type == ConnectorType::InterruptFlow ||
               type == ConnectorType::Transition || type == ConnectorType::CommunicationMessage ||
               type == ConnectorType::Message) {
        marker_end = "marker-end=\"url(#arrow)\"";
    } else if (type == ConnectorType::Composition) {
        marker_end = "marker-start=\"url(#composition)\"";
    } else if (type == ConnectorType::Aggregation) {
        marker_end = "marker-start=\"url(#aggregation)\"";
    } else if (type == ConnectorType::NoteLink) {
        stroke_dash = "stroke-dasharray=\"3,3\"";
    } else {
        if (conn->GetDirection() == "Source -> Destination" || conn->GetDirection() == "Bi-Directional") {
            marker_end = "marker-end=\"url(#arrow)\"";
        }
    }

    svg << "<polyline points=\"";
    for (size_t i = 0; i < screen_pts.size(); ++i) {
        svg << screen_pts[i].x << "," << screen_pts[i].y << (i + 1 < screen_pts.size() ? " " : "");
    }
    svg << "\" fill=\"none\" stroke=\"" << stroke_color << "\" stroke-width=\"1.5\" "
        << marker_end << " " << stroke_dash << " />\n";

    // Connector Name Label
    const std::string label = isSeqMsg ? sequence::message_label(*conn) : conn->GetName();
    if (!label.empty() && screen_pts.size() >= 2) {
        double mid_x = (screen_pts[0].x + screen_pts[1].x) / 2.0;
        double mid_y = (screen_pts[0].y + screen_pts[1].y) / 2.0 - 6.0;
        const char* anchor = "middle";
        if (isSeqMsg && screen_pts.size() == 4) {
            mid_x = screen_pts[1].x + 6.0;
            mid_y = (screen_pts[1].y + screen_pts[2].y) / 2.0 + 4.0;
            anchor = "start";
        }
        svg << "<text x=\"" << mid_x << "\" y=\"" << mid_y << "\" font-family=\"" << SansFamily << "\" font-size=\"11\" font-weight=\"500\" "
            << "text-anchor=\"" << anchor << "\" fill=\"" << (isSeqMsg ? tok().OnSurface : tok().OnSurfaceVariant) << "\">"
            << utils::escape_xml(label) << "</text>\n";
    }
    if (!isSeqMsg && screen_pts.size() >= 2) {
        auto emitEnd = [&](const ScreenPoint& anchorPt, const ScreenPoint& neighborPt,
                           const std::string& role, const std::string& mult) {
            const std::string text = format_end_label(role, mult);
            if (text.empty()) return;
            const ScreenPoint p = end_label_pos(anchorPt, neighborPt);
            svg << "<text x=\"" << p.x << "\" y=\"" << p.y << "\" font-family=\"" << SansFamily
                << "\" font-size=\"10.5\" font-weight=\"600\" text-anchor=\"middle\" fill=\"" << tok().Primary << "\">"
                << utils::escape_xml(text) << "</text>\n";
        };
        emitEnd(screen_pts.front(), screen_pts[1], conn->GetClientRole(), conn->GetClientMultiplicity());
        emitEnd(screen_pts.back(), screen_pts[screen_pts.size() - 2], conn->GetSupplierRole(), conn->GetSupplierMultiplicity());
    }
}

std::string DiagramRenderer::RenderToTikZ(const Diagram& diagram, Repository& repo) {
    const TokenScope theme(m_theme);
    std::vector<std::shared_ptr<DiagramObject>> objects;
    for (size_t i = 0; i < diagram.GetDiagramObjects().size(); ++i) {
        objects.push_back(diagram.GetDiagramObjects()[i]);
    }

    std::vector<std::shared_ptr<DiagramLink>> links;
    for (size_t i = 0; i < diagram.GetDiagramLinks().size(); ++i) {
        links.push_back(diagram.GetDiagramLinks()[i]);
    }

    CoordinateSystem coords(50.0);
    coords.ComputeBounds(objects, links);

    std::stable_sort(objects.begin(), objects.end(), [&](const auto& a, const auto& b) {
        if (!a || !b) return static_cast<bool>(a);
        return z_layer_order(*a, objects, repo) < z_layer_order(*b, objects, repo);
    });

    ea::tikz::Document doc;
    // Background: M3 surface-container-lowest, as in the SVG; without it the light Nord text is unreadable on paper
    ea::tikz::Style background;
    background.fill = tikz_hex(tok().SurfaceLowest);
    doc.Rectangle({0.0, 0.0}, coords.GetCanvasWidth(), coords.GetCanvasHeight(), background);
    doc.Text({20.0, 20.0}, diagram.GetName() + " (" + to_string(diagram.GetType()) + ")",
             tikz_hex(tok().OnSurfaceVariant), ea::tikz::TextFormat{true, false, false, false});

    const ActivationMap seq_activations = collect_sequence_activations(diagram, repo);
    const bool is_seq = (diagram.GetType() == DiagramType::Sequence);
    for (const auto& obj : objects) {
        if (obj) tikz_object(doc, *obj, repo, coords, is_seq, &seq_activations);
    }
    // Connectors last so arrowheads and labels are never hidden by element cards
    for (const auto& link : links) {
        if (link && !link->IsHidden()) tikz_connector(doc, *link, repo, coords);
    }

    return doc.Render(ea::tikz::Output::Standalone);
}

bool DiagramRenderer::RenderToTikZFile(const Diagram& diagram, Repository& repo, const std::string& output_path) {
    const std::string content = RenderToTikZ(diagram, repo);
    std::ofstream out(output_path);
    if (!out.is_open()) return false;
    out << content;
    return static_cast<bool>(out);
}

bool DiagramRenderer::RenderToSVGFile(const Diagram& diagram, Repository& repo, const std::string& output_path) {
    std::string content = RenderToSVG(diagram, repo);
    std::ofstream out(output_path);
    if (!out.is_open()) return false;
    out << content;
    return true;
}

bool DiagramRenderer::RenderToPNGFile(const Diagram& diagram, Repository& repo, const std::string& output_path) {
    const TokenScope theme(m_theme);
    std::vector<std::shared_ptr<DiagramObject>> objects;
    objects.reserve(diagram.GetDiagramObjects().size());
    for (size_t i = 0; i < diagram.GetDiagramObjects().size(); ++i) {
        objects.push_back(diagram.GetDiagramObjects()[i]);
    }
    std::vector<std::shared_ptr<DiagramLink>> links;
    links.reserve(diagram.GetDiagramLinks().size());
    for (size_t i = 0; i < diagram.GetDiagramLinks().size(); ++i) {
        links.push_back(diagram.GetDiagramLinks()[i]);
    }

    CoordinateSystem coords(50.0);
    coords.ComputeBounds(objects, links);

    int width = static_cast<int>(std::ceil(coords.GetCanvasWidth()));
    int height = static_cast<int>(std::ceil(coords.GetCanvasHeight()));

    // RAII owners: the Cairo context and surface are released even if drawing throws.
    // Declaration order matters: the context (declared last) is destroyed before its surface.
    const std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> surfaceOwner(
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height), &cairo_surface_destroy);
    const std::unique_ptr<cairo_t, decltype(&cairo_destroy)> crOwner(cairo_create(surfaceOwner.get()), &cairo_destroy);
    cairo_surface_t* const surface = surfaceOwner.get();
    cairo_t* const cr = crOwner.get();

    // Background: M3 surface-container-lowest
    cairo_hex(cr, tok().SurfaceLowest);
    cairo_paint(cr);

    // Title: headline medium
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 24.0);
    cairo_hex(cr, tok().OnSurfaceVariant);
    cairo_move_to(cr, 20.0, 36.0);
    cairo_show_text(cr, diagram.GetName().c_str());

    // Sort objects by EA Z-order (containers behind child nodes)
    std::stable_sort(objects.begin(), objects.end(), [&](const auto& a, const auto& b) {
        if (!a || !b) return static_cast<bool>(a);
        return z_layer_order(*a, objects, repo) < z_layer_order(*b, objects, repo);
    });

    const ActivationMap seq_activations = collect_sequence_activations(diagram, repo);
    const bool is_seq = (diagram.GetType() == DiagramType::Sequence);

    // Render nodes
    for (const auto& obj : objects) {
        if (!obj) continue;
        ScreenRect r = coords.ToScreenRect(*obj);
        auto elem = repo.GetElementByID(obj->GetElementID());
        std::string name = elem ? elem->GetName() : ("ID:" + std::to_string(obj->GetElementID()));
        const ObjectType otype = elem ? elem->GetType() : ObjectType::Class;
        const NodeStyle style = node_style(otype, *obj);

        // UML 2.5.1 Combined Fragment / Interaction Use frame
        if (sequence::is_interaction_frame(otype)) {
            const std::string op = (otype == ObjectType::InteractionOccurrence)
                ? "ref" : sequence::fragment_operator(elem ? elem->GetNType() : 0);
            cairo_rectangle(cr, r.x, r.y, r.width, r.height);
            cairo_hex_alpha(cr, tok().Primary, 0.06);
            cairo_fill_preserve(cr);
            cairo_hex(cr, tok().Secondary);
            cairo_set_line_width(cr, 1.3);
            cairo_stroke(cr);

            const double tag_w = std::max(44.0, static_cast<double>(op.size()) * 9.0 + 18.0);
            constexpr double tag_h = 22.0;
            cairo_move_to(cr, r.x, r.y);
            cairo_line_to(cr, r.x + tag_w, r.y);
            cairo_line_to(cr, r.x + tag_w, r.y + tag_h - 6.0);
            cairo_line_to(cr, r.x + tag_w - 6.0, r.y + tag_h);
            cairo_line_to(cr, r.x, r.y + tag_h);
            cairo_close_path(cr);
            cairo_hex(cr, tok().SurfaceContainer);
            cairo_fill_preserve(cr);
            cairo_hex(cr, tok().Secondary);
            cairo_stroke(cr);

            cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 11.0);
            cairo_hex(cr, tok().Primary);
            cairo_move_to(cr, r.x + 8.0, r.y + 15.0);
            cairo_show_text(cr, op.c_str());

            if (!name.empty()) {
                const std::string guard = "[" + name + "]";
                cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
                cairo_hex(cr, tok().OnSurfaceVariant);
                cairo_move_to(cr, r.x + 10.0, r.y + tag_h + 15.0);
                cairo_show_text(cr, guard.c_str());
            }
            continue;
        }

        // UML 2.5.1 Sequence Lifeline (head box or Actor stick figure + dashed lifeline + activation bars)
        if (otype == ObjectType::Lifeline || (is_seq && sequence::is_lifeline_kind(otype))) {
            const double cx = r.x + r.width / 2.0;
            const bool is_actor = (otype == ObjectType::Actor);
            const double hh = std::min(is_actor ? 74.0 : 46.0, r.height);
            cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 12.0);
            cairo_text_extents_t ext;
            cairo_text_extents(cr, name.c_str(), &ext);
            const double head_w = std::clamp(std::max(r.width, ext.width + 26.0), 96.0, 260.0);
            const double head_x = cx - head_w / 2.0;

            // Dashed vertical lifeline
            cairo_save(cr);
            const double dashes[] = {6.0, 4.0};
            cairo_set_dash(cr, dashes, 2, 0.0);
            cairo_hex_alpha(cr, tok().OnSurfaceVariant, 0.70);
            cairo_set_line_width(cr, 1.3);
            cairo_move_to(cr, cx, r.y + hh);
            cairo_line_to(cr, cx, r.y + r.height);
            cairo_stroke(cr);
            cairo_restore(cr);

            // Activation bars (execution specifications)
            if (auto it = seq_activations.find(obj->GetElementID()); it != seq_activations.end()) {
                for (const auto& a : it->second) {
                    const double top = std::max(coords.ToScreenPoint(0, -a.top).y, r.y + hh);
                    const double bottom = std::min(coords.ToScreenPoint(0, -a.bottom).y, r.y + r.height);
                    if (bottom > top) {
                        const double ax = cx - 6.0 + a.depth * 6.0;
                        cairo_rounded_rect(cr, ax, top, 12.0, bottom - top, 2.0);
                        cairo_hex(cr, tok().SurfaceHigh);
                        cairo_fill_preserve(cr);
                        cairo_hex(cr, tok().Primary);
                        cairo_set_line_width(cr, 1.1);
                        cairo_stroke(cr);
                    }
                }
            }

            if (is_actor) {
                // Stick figure + bold label below feet
                const double head_r = 7.0;
                const double head_cy = r.y + 10.0;
                cairo_hex(cr, tok().Primary);
                cairo_set_line_width(cr, 2.0);
                cairo_new_sub_path(cr);
                cairo_arc(cr, cx, head_cy, head_r, 0.0, 2.0 * std::numbers::pi);
                cairo_stroke(cr);
                cairo_move_to(cr, cx, head_cy + head_r);
                cairo_line_to(cr, cx, head_cy + 24.0);
                cairo_move_to(cr, cx - 11.0, head_cy + 13.0);
                cairo_line_to(cr, cx + 11.0, head_cy + 13.0);
                cairo_move_to(cr, cx, head_cy + 24.0);
                cairo_line_to(cr, cx - 9.0, head_cy + 36.0);
                cairo_move_to(cr, cx, head_cy + 24.0);
                cairo_line_to(cr, cx + 9.0, head_cy + 36.0);
                cairo_stroke(cr);
                cairo_draw_wrapped_centered(cr, {head_x, r.y + 48.0, head_w, 24.0}, name, 11.5, tok().OnSurface);
            } else {
                cairo_rounded_rect(cr, head_x, r.y, head_w, hh, 8.0);
                cairo_hex(cr, tok().SurfaceHigh);
                cairo_fill_preserve(cr);
                cairo_hex(cr, tok().Primary);
                cairo_set_line_width(cr, 1.4);
                cairo_stroke(cr);
                cairo_draw_wrapped_centered(cr, {head_x, r.y, head_w, hh}, name, 12.0, tok().OnSurface);
            }
            continue;
        }

        if (otype == ObjectType::ActivityPartition || otype == ObjectType::Boundary) {
            cairo_rounded_rect(cr, r.x, r.y, r.width, r.height, 8.0);
            cairo_hex_alpha(cr, tok().SurfaceContainer, 0.18);
            cairo_fill_preserve(cr);
            cairo_hex(cr, tok().Secondary);
            cairo_set_line_width(cr, 1.3);
            cairo_stroke(cr);
            cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 13.0);
            cairo_hex(cr, tok().OnSurface);
            cairo_text_extents_t ext;
            cairo_text_extents(cr, name.c_str(), &ext);
            cairo_move_to(cr, r.x + (r.width - ext.width) / 2.0, r.y + 18.0);
            cairo_show_text(cr, name.c_str());
            continue;
        }

        if (otype == ObjectType::InitialNode || otype == ObjectType::FinalState) {
            const double d = std::min(r.width, r.height);
            const double cx = r.x + r.width / 2.0, cy = r.y + r.height / 2.0;
            cairo_new_sub_path(cr);
            cairo_arc(cr, cx, cy, d / 2.0, 0, 2 * std::numbers::pi);
            if (otype == ObjectType::InitialNode) {
                cairo_hex(cr, shape_colors(*obj, tok().OnSurface, tok().Primary, "").fill.c_str());
                cairo_fill(cr);
            } else {
                const auto c = shape_colors(*obj, tok().SurfaceLowest, tok().OnSurface, "");
                cairo_hex(cr, c.fill.c_str());
                cairo_fill_preserve(cr);
                cairo_hex(cr, c.line.c_str());
                cairo_set_line_width(cr, 1.8);
                cairo_stroke(cr);
                cairo_new_sub_path(cr);
                cairo_arc(cr, cx, cy, d * 0.3, 0, 2 * std::numbers::pi);
                cairo_fill(cr);
            }
            continue;
        }

        if (otype == ObjectType::ForkNode || otype == ObjectType::JoinNode) {
            const auto bar = symbols::sync_bar({r.x, r.y, r.width, r.height});
            const double rad = symbols::SyncBarCornerRadius;
            cairo_new_sub_path(cr);
            cairo_arc(cr, bar.x + bar.width - rad, bar.y + rad, rad, -std::numbers::pi / 2, 0);
            cairo_arc(cr, bar.x + bar.width - rad, bar.y + bar.height - rad, rad, 0, std::numbers::pi / 2);
            cairo_arc(cr, bar.x + rad, bar.y + bar.height - rad, rad, std::numbers::pi / 2, std::numbers::pi);
            cairo_arc(cr, bar.x + rad, bar.y + rad, rad, std::numbers::pi, 3 * std::numbers::pi / 2);
            cairo_close_path(cr);
            const auto c = shape_colors(*obj, tok().OnSurface, tok().OnSurface, "");
            cairo_hex(cr, c.single().c_str());
            cairo_fill(cr);
            continue;
        }

        if (otype == ObjectType::Decision || otype == ObjectType::MergeNode) {
            const double cx = r.x + r.width / 2.0, cy = r.y + r.height / 2.0;
            cairo_move_to(cr, cx, r.y);
            cairo_line_to(cr, r.x + r.width, cy);
            cairo_line_to(cr, cx, r.y + r.height);
            cairo_line_to(cr, r.x, cy);
            cairo_close_path(cr);
            const auto c = shape_colors(*obj, tok().SurfaceContainer, tok().Warning, "");
            cairo_hex(cr, c.fill.c_str());
            cairo_fill_preserve(cr);
            cairo_hex(cr, c.line.c_str());
            cairo_set_line_width(cr, 1.5);
            cairo_stroke(cr);
            continue;
        }

        if (otype == ObjectType::Action || otype == ObjectType::Activity || otype == ObjectType::ExceptionHandler) {
            const bool is_container = (otype == ObjectType::Activity && diagram_object_contains_child(*obj, objects, repo));
            const double rad = std::min(16.0, std::min(r.width, r.height) * 0.35);
            cairo_rounded_rect(cr, r.x, r.y, r.width, r.height, rad);
            if (is_container) {
                cairo_hex_alpha(cr, tok().SurfaceContainer, 0.28);
                cairo_fill_preserve(cr);
                cairo_hex(cr, tok().Primary);
                cairo_set_line_width(cr, 1.3);
                cairo_stroke(cr);
                cairo_draw_wrapped_centered(cr, {r.x, r.y + 2.0, r.width, std::min(28.0, r.height * 0.30)},
                                            name, 10.0, tok().OnSurface);
            } else {
                const auto c = shape_colors(*obj, tok().SurfaceContainer,
                                            otype == ObjectType::ExceptionHandler ? tok().Warning : tok().Primary,
                                            tok().OnSurface);
                cairo_hex(cr, c.fill.c_str());
                cairo_fill_preserve(cr);
                cairo_hex(cr, c.line.c_str());
                cairo_set_line_width(cr, 1.3);
                cairo_stroke(cr);
                cairo_draw_wrapped_centered(cr, r, name, 11.0, c.ink.c_str());
            }
            continue;
        }

        if (otype == ObjectType::Node || otype == ObjectType::Device || otype == ObjectType::ExecutionEnvironment) {
            const double d = std::clamp(std::min(r.width, r.height) * 0.14, 10.0, 16.0);
            const double fw = std::max(16.0, r.width - d), fh = std::max(16.0, r.height - d);
            const char* stroke = (otype == ObjectType::Device) ? tok().Primary
                                 : (otype == ObjectType::ExecutionEnvironment ? tok().Tertiary : tok().Secondary);
            // Top 3D face
            cairo_move_to(cr, r.x, r.y + d);
            cairo_line_to(cr, r.x + d, r.y);
            cairo_line_to(cr, r.x + r.width, r.y);
            cairo_line_to(cr, r.x + fw, r.y + d);
            cairo_close_path(cr);
            cairo_hex(cr, tok().SurfaceHigh);
            cairo_fill_preserve(cr);
            cairo_hex(cr, stroke);
            cairo_set_line_width(cr, 1.2);
            cairo_stroke(cr);
            // Right 3D face
            cairo_move_to(cr, r.x + fw, r.y + d);
            cairo_line_to(cr, r.x + r.width, r.y);
            cairo_line_to(cr, r.x + r.width, r.y + fh);
            cairo_line_to(cr, r.x + fw, r.y + r.height);
            cairo_close_path(cr);
            cairo_hex(cr, tok().Surface);
            cairo_fill_preserve(cr);
            cairo_hex(cr, stroke);
            cairo_stroke(cr);
            // Front face
            cairo_rectangle(cr, r.x, r.y + d, fw, fh);
            cairo_hex(cr, tok().SurfaceContainer);
            cairo_fill_preserve(cr);
            cairo_hex(cr, stroke);
            cairo_stroke(cr);
            cairo_draw_wrapped_centered(cr, {r.x, r.y + d + 4.0, fw, fh - 8.0}, name, 12.0, tok().OnSurface);
            continue;
        }

        if (otype == ObjectType::Artifact) {
            cairo_rounded_rect(cr, r.x, r.y, r.width, r.height, 8.0);
            cairo_hex(cr, tok().SurfaceContainer);
            cairo_fill_preserve(cr);
            cairo_hex(cr, tok().Tertiary);
            cairo_set_line_width(cr, 1.2);
            cairo_stroke(cr);
            const double dx = r.x + r.width - 22.0, dy = r.y + 8.0;
            cairo_move_to(cr, dx, dy);
            cairo_line_to(cr, dx + 9.0, dy);
            cairo_line_to(cr, dx + 14.0, dy + 5.0);
            cairo_line_to(cr, dx + 14.0, dy + 18.0);
            cairo_line_to(cr, dx, dy + 18.0);
            cairo_close_path(cr);
            cairo_hex(cr, tok().SurfaceHigh);
            cairo_fill_preserve(cr);
            cairo_hex(cr, tok().Tertiary);
            cairo_stroke(cr);
            cairo_draw_wrapped_centered(cr, {r.x + 6.0, r.y + 18.0, r.width - 26.0, r.height - 22.0}, name, 12.0, tok().OnSurface);
            continue;
        }

        if (otype == ObjectType::ObjectNode) {
            const bool is_pin = (r.width <= 28.0 && r.height <= 28.0);
            cairo_rounded_rect(cr, r.x, r.y, r.width, r.height, is_pin ? 2.0 : 5.0);
            cairo_hex(cr, is_pin ? tok().SurfaceHigh : tok().SurfaceContainer);
            cairo_fill_preserve(cr);
            cairo_hex(cr, is_pin ? tok().Warning : tok().Primary);
            cairo_set_line_width(cr, 1.3);
            cairo_stroke(cr);
            if (!is_pin) cairo_draw_wrapped_centered(cr, r, name, 10.0, tok().OnSurface);
            continue;
        }

        if (otype == ObjectType::UseCase) {
            cairo_save(cr);
            cairo_translate(cr, r.x + r.width / 2.0, r.y + r.height / 2.0);
            cairo_scale(cr, r.width / 2.0, r.height / 2.0);
            cairo_new_sub_path(cr);
            cairo_arc(cr, 0.0, 0.0, 1.0, 0.0, 2.0 * std::numbers::pi);
            cairo_restore(cr);
            cairo_hex(cr, style.body.c_str());
            cairo_fill_preserve(cr);
            cairo_hex(cr, style.accent.c_str());
            cairo_set_line_width(cr, 1.2);
            cairo_stroke(cr);
            const double mx = r.width * 0.12, my = r.height * 0.10;
            cairo_draw_wrapped_centered(cr, {r.x + mx, r.y + my, r.width - 2.0 * mx, r.height - 2.0 * my},
                                        name, 11.0, style.ink.c_str());
            continue;
        }

        cairo_rounded_rect(cr, r.x, r.y, r.width, r.height, m3::CornerRadius);
        cairo_hex(cr, style.body.c_str());
        cairo_fill_preserve(cr);
        if (!style.customFill) {
            cairo_save(cr);
            cairo_clip(cr);
            cairo_hex(cr, tok().SurfaceHigh);
            cairo_rectangle(cr, r.x, r.y, r.width, m3::HeaderH);
            cairo_fill(cr);
            cairo_restore(cr);
        }

        // Name: title medium
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 14.0);
        cairo_hex(cr, style.ink.c_str());
        cairo_text_extents_t ext;
        cairo_text_extents(cr, name.c_str(), &ext);
        cairo_move_to(cr, r.x + (r.width - ext.width) / 2.0, r.y + 23.0);
        cairo_show_text(cr, name.c_str());

        cairo_hex(cr, tok().OutlineVariant);
        cairo_set_line_width(cr, 1.0);
        cairo_move_to(cr, r.x, r.y + m3::HeaderH);
        cairo_line_to(cr, r.x + r.width, r.y + m3::HeaderH);
        cairo_stroke(cr);

        // Attributes & operations
        if (elem) {
            double top = r.y + m3::HeaderH + m3::PadY;
            cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 12.0);
            for (size_t i = 0; i < elem->GetAttributes().size(); ++i) {
                if (top + m3::LineH > r.y + r.height) break;
                const auto& attr = elem->GetAttributes()[i];
                if (!attr) continue;
                const char vis[2] = {visibility_char(attr->GetVisibility()), '\0'};
                cairo_hex(cr, style.customFill ? style.ink.c_str() : visibility_color(attr->GetVisibility()));
                cairo_move_to(cr, r.x + m3::PadX, top + m3::TextBaseline);
                cairo_show_text(cr, vis);
                const std::string line = attr->GetName() + (attr->GetType().empty() ? "" : (" : " + attr->GetType()));
                cairo_hex(cr, style.customFill ? style.ink.c_str() : tok().OnSurfaceVariant);
                cairo_move_to(cr, r.x + m3::PadX + m3::Gutter, top + m3::TextBaseline);
                cairo_show_text(cr, line.c_str());
                top += m3::LineH;
            }
            if (elem->GetMethods().size() > 0 && top + m3::PadY + m3::LineH <= r.y + r.height) {
                cairo_hex(cr, tok().OutlineVariant);
                cairo_move_to(cr, r.x, top);
                cairo_line_to(cr, r.x + r.width, top);
                cairo_stroke(cr);
                top += m3::PadY;
                for (size_t i = 0; i < elem->GetMethods().size(); ++i) {
                    if (top + m3::LineH > r.y + r.height) break;
                    const auto& meth = elem->GetMethods()[i];
                    if (!meth) continue;
                    const char vis[2] = {visibility_char(meth->GetVisibility()), '\0'};
                    cairo_hex(cr, style.customFill ? style.ink.c_str() : visibility_color(meth->GetVisibility()));
                    cairo_move_to(cr, r.x + m3::PadX, top + m3::TextBaseline);
                    cairo_show_text(cr, vis);
                    const std::string line = meth->GetName() + "()" + (meth->GetReturnType().empty() ? "" : (" : " + meth->GetReturnType()));
                    cairo_hex(cr, style.ink.c_str());
                    cairo_move_to(cr, r.x + m3::PadX + m3::Gutter, top + m3::TextBaseline);
                    cairo_show_text(cr, line.c_str());
                    top += m3::LineH;
                }
            }
        }

        cairo_rounded_rect(cr, r.x, r.y, r.width, r.height, m3::CornerRadius);
        cairo_hex(cr, style.accent.c_str());
        cairo_set_line_width(cr, 1.0);
        cairo_stroke(cr);
    }

    // Render all visible connectors on top with arrowheads & labels
    for (const auto& link : links) {
        if (link && !link->IsHidden()) {
            cairo_draw_connector(cr, diagram, *link, repo, coords);
        }
    }

    const cairo_status_t status = cairo_surface_write_to_png(surface, output_path.c_str());

    return status == CAIRO_STATUS_SUCCESS;
}

} // namespace ea
