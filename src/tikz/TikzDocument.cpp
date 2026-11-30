#include "ea/tikz/TikzDocument.hpp"

#include <cctype>
#include <cstdio>
#include <sstream>
#include <stdexcept>

namespace ea::tikz {

namespace {

// Base-26 letters only: xcolor names with digits are fragile, letters are always safe.
std::string LetterSuffix(std::size_t index) {
    std::string out;
    do {
        out.insert(out.begin(), static_cast<char>('A' + index % 26));
        index /= 26;
    } while (index > 0);
    return out;
}

std::string LengthPt(double value) {
    return Document::FormatNumber(value) + "pt";
}

// Splits on '\n' so each line can be formatted and placed on its own row
std::vector<std::string> SplitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::string current;
    for (char c : text) {
        if (c == '\n') {
            lines.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    lines.push_back(current);
    return lines;
}

std::string FormatLine(const std::string& escaped, const TextFormat& format) {
    std::string body = escaped;
    if (format.underline) body = "\\underline{" + body + "}";
    if (format.italic)    body = "\\textit{" + body + "}";
    if (format.bold)      body = "\\textbf{" + body + "}";
    if (format.monospace) body = "\\texttt{" + body + "}";
    return body;
}

} // namespace

Color Color::FromHex(const std::string& hex) {
    const std::string digits = (!hex.empty() && hex.front() == '#') ? hex.substr(1) : hex;
    if (digits.size() != 6) {
        throw std::invalid_argument("TikZ color must be RRGGBB or #RRGGBB: " + hex);
    }
    for (char c : digits) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) {
            throw std::invalid_argument("Invalid hex digit in TikZ color: " + hex);
        }
    }
    auto byteAt = [&](std::size_t pos) {
        return static_cast<std::uint8_t>(std::stoi(digits.substr(pos, 2), nullptr, 16));
    };
    return Color{byteAt(0), byteAt(2), byteAt(4)};
}

std::string Color::ToHex() const {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "%02X%02X%02X", r, g, b);
    return buffer;
}

std::string Document::FormatNumber(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.4f", value);
    std::string text(buffer);
    if (text.find('.') != std::string::npos) {
        while (!text.empty() && text.back() == '0') text.pop_back();
        if (!text.empty() && text.back() == '.') text.pop_back();
    }
    if (text == "-0") text = "0";
    return text;
}

std::string Document::EscapeLatex(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        switch (c) {
            case '\\': out += "\\textbackslash{}"; break;
            case '{':  out += "\\{"; break;
            case '}':  out += "\\}"; break;
            case '$':  out += "\\$"; break;
            case '&':  out += "\\&"; break;
            case '#':  out += "\\#"; break;
            case '%':  out += "\\%"; break;
            case '_':  out += "\\_"; break;
            case '^':  out += "\\textasciicircum{}"; break;
            case '~':  out += "\\textasciitilde{}"; break;
            case '\n': out += ' '; break;  // line breaks are handled by Text()
            default:   out += c; break;
        }
    }
    return out;
}

std::string Document::ColorName(const Color& color) {
    const std::string hex = color.ToHex();
    auto it = m_colorNames.find(hex);
    if (it != m_colorNames.end()) return it->second;
    std::string name = "ea" + LetterSuffix(m_colorOrder.size());
    m_colorNames.emplace(hex, name);
    m_colorOrder.push_back(hex);
    return name;
}

std::string Document::Coordinate(Point p) const {
    return "(" + LengthPt(p.x) + "," + LengthPt(p.y) + ")";
}

// Colour, fill, line width, dash and arrow tips in one option list
std::string Document::DrawOptions(const Style& style) {
    std::ostringstream opts;
    if (style.stroke) {
        opts << "draw=" << ColorName(*style.stroke);
    } else {
        opts << "draw=none";
    }
    if (style.fill) {
        opts << ",fill=" << ColorName(*style.fill);
    }
    opts << ",line width=" << LengthPt(style.thickness);
    if (!style.dash.empty()) {
        opts << ",dash pattern=" << style.dash;
    }
    if (!style.arrowStart.empty() || !style.arrowEnd.empty()) {
        opts << ",arrows={" << style.arrowStart << "-" << style.arrowEnd << "}";
    }
    return opts.str();
}

void Document::Rectangle(Point origin, double width, double height, const Style& style) {
    std::ostringstream cmd;
    cmd << "\\draw[" << DrawOptions(style) << "] " << Coordinate(origin)
        << " rectangle " << Coordinate({origin.x + width, origin.y + height}) << ";";
    m_commands.push_back(cmd.str());
}

void Document::RoundedRectangle(Point origin, double width, double height, double radius, const Style& style) {
    std::ostringstream cmd;
    cmd << "\\draw[" << DrawOptions(style) << ",rounded corners=" << LengthPt(radius) << "] "
        << Coordinate(origin) << " rectangle " << Coordinate({origin.x + width, origin.y + height}) << ";";
    m_commands.push_back(cmd.str());
}

void Document::Ellipse(Point center, double radiusX, double radiusY, const Style& style) {
    std::ostringstream cmd;
    cmd << "\\draw[" << DrawOptions(style) << "] " << Coordinate(center)
        << " ellipse (" << LengthPt(radiusX) << " and " << LengthPt(radiusY) << ");";
    m_commands.push_back(cmd.str());
}

void Document::Line(Point from, Point to, const Style& style) {
    Polyline({from, to}, style);
}

void Document::Polyline(const std::vector<Point>& points, const Style& style, bool closed) {
    if (points.size() < 2) return;
    std::ostringstream cmd;
    cmd << "\\draw[" << DrawOptions(style) << "] ";
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (i > 0) cmd << " -- ";
        cmd << Coordinate(points[i]);
    }
    if (closed) cmd << " -- cycle";
    cmd << ";";
    m_commands.push_back(cmd.str());
}

void Document::Text(Point anchor, const std::string& text, std::optional<Color> color,
                    TextFormat format, Anchor placement) {
    const std::vector<std::string> lines = SplitLines(text);

    std::string body;
    if (lines.size() == 1) {
        body = FormatLine(EscapeLatex(lines.front()), format);
    } else {
        // \shortstack is the one row-stacking construct that works inside a plain \node
        const char* alignment = placement == Anchor::TopLeft ? "l" : "c";
        body = std::string("\\shortstack[") + alignment + "]{";
        for (std::size_t i = 0; i < lines.size(); ++i) {
            if (i > 0) body += "\\\\";
            body += FormatLine(EscapeLatex(lines[i]), format);
        }
        body += "}";
    }

    std::string position;
    switch (placement) {
        case Anchor::TopLeft: position = "below right"; break;
        case Anchor::Center:  position = "anchor=center"; break;
        case Anchor::North:   position = "below"; break;
    }

    std::ostringstream cmd;
    cmd << "\\node[" << position << ",inner sep=0";
    if (color) cmd << ",color=" << ColorName(*color);
    cmd << "] at " << Coordinate(anchor) << " {" << body << "};";
    m_commands.push_back(cmd.str());
}

std::string Document::Render(Output output, double scale) const {
    std::ostringstream out;
    const bool standalone = output == Output::Standalone;

    if (standalone) {
        out << "\\documentclass[tikz]{standalone}\n"
            << "\\usepackage[T1]{fontenc}\n"
            << "\\usetikzlibrary{arrows.meta}\n"
            << "\\begin{document}\n";
    }
    out << "% generated by onlyArchitect (TikZ backend)\n";

    for (const auto& hex : m_colorOrder) {
        out << "\\definecolor{" << m_colorNames.at(hex) << "}{HTML}{" << hex << "}\n";
    }

    const bool wrapScale = scale != 1.0;
    if (wrapScale) out << "\\scalebox{" << FormatNumber(scale) << "}{%\n";

    out << "\\begin{tikzpicture}[yscale=-1]\n";
    for (const auto& cmd : m_commands) out << cmd << "\n";
    out << "\\end{tikzpicture}%\n";

    if (wrapScale) out << "}%\n";
    if (standalone) out << "\\end{document}\n";
    return out.str();
}

} // namespace ea::tikz
