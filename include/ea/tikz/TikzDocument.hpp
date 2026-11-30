#pragma once

// TikZ/LaTeX output backend, modelled on PlantUML's net.sourceforge.plantuml.tikz.TikzGraphics.
// Pure C++ (no Qt, no core dependencies): primitives are accumulated and rendered to LaTeX source.
// Arrow tips use the arrows.meta TikZ library, which the standalone preamble loads.

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ea::tikz {

struct Color {
    std::uint8_t r{0};
    std::uint8_t g{0};
    std::uint8_t b{0};

    // Accepts "#RRGGBB" or "RRGGBB". Throws std::invalid_argument otherwise.
    static Color FromHex(const std::string& hex);
    std::string ToHex() const;  // "RRGGBB", uppercase

    bool operator==(const Color& other) const = default;
};

struct Style {
    std::optional<Color> stroke;  // empty -> outline not drawn
    std::optional<Color> fill;    // empty -> not filled
    double thickness{1.0};        // line width in pt
    std::string dash;             // TikZ dash pattern, e.g. "on 3pt off 2pt"
    std::string arrowStart;       // arrow tip at the first point, e.g. "{Diamond}"; empty -> none
    std::string arrowEnd;         // arrow tip at the last point, e.g. "{Stealth}"; empty -> none
};

struct TextFormat {
    bool bold{false};
    bool italic{false};
    bool underline{false};
    bool monospace{false};
};

// Where the text sits relative to the given point
enum class Anchor {
    TopLeft,  // point is the upper-left corner of the text
    Center,   // point is the centre of the text
    North     // point is the top-centre of the text
};

struct Point {
    double x{0.0};
    double y{0.0};
};

enum class Output {
    Standalone,  // full \documentclass[tikz]{standalone} document
    Fragment     // bare tikzpicture; the caller must load \usetikzlibrary{arrows.meta} if arrows are used
};

class Document {
public:
    void Rectangle(Point origin, double width, double height, const Style& style);
    void RoundedRectangle(Point origin, double width, double height, double radius, const Style& style);
    void Ellipse(Point center, double radiusX, double radiusY, const Style& style);
    void Line(Point from, Point to, const Style& style);
    void Polyline(const std::vector<Point>& points, const Style& style, bool closed = false);
    void Text(Point anchor, const std::string& text, std::optional<Color> color = std::nullopt,
              TextFormat format = {}, Anchor placement = Anchor::TopLeft);

    // Renders the accumulated primitives. scale != 1 wraps the figure in \scalebox.
    std::string Render(Output output = Output::Fragment, double scale = 1.0) const;

    // Escapes LaTeX special characters so arbitrary text can be placed in a node.
    static std::string EscapeLatex(const std::string& text);

    // Formats a coordinate or length with up to 4 decimals and no trailing zeros.
    static std::string FormatNumber(double value);

private:
    std::string ColorName(const Color& color);
    std::string DrawOptions(const Style& style);
    std::string Coordinate(Point p) const;

    std::vector<std::string> m_commands;
    std::map<std::string, std::string> m_colorNames;  // hex -> LaTeX name
    std::vector<std::string> m_colorOrder;            // hex values in definition order
};

} // namespace ea::tikz
