#pragma once

#include <string>
#include <memory>
#include <vector>
#include "ea/model/Diagram.hpp"
#include "ea/repository/Repository.hpp"
#include "ea/diagram/CoordinateSystem.hpp"

namespace ea {

class DiagramRenderer {
public:
    // Colors of the exported drawing: dark (Nord, as the canvas by default) or light (Gemini, also
    // what printed documentation usually wants)
    enum class Theme { Dark, Light };

    DiagramRenderer();
    ~DiagramRenderer();

    void SetTheme(Theme theme) { m_theme = theme; }
    Theme GetTheme() const { return m_theme; }

    // Renders the diagram directly to an SVG string or file
    std::string RenderToSVG(const Diagram& diagram, Repository& repo);
    bool RenderToSVGFile(const Diagram& diagram, Repository& repo, const std::string& output_path);

    // Renders the diagram to a PNG image using Cairo
    bool RenderToPNGFile(const Diagram& diagram, Repository& repo, const std::string& output_path);

    // Renders the diagram as a standalone LaTeX/TikZ document (requires pdflatex or lualatex with tikz)
    // standalone: a full LaTeX document; otherwise only the tikzpicture, to place in a larger document
    std::string RenderToTikZ(const Diagram& diagram, Repository& repo, bool standalone = true);
    bool RenderToTikZFile(const Diagram& diagram, Repository& repo, const std::string& output_path);

private:
    void RenderSVGObject(std::ostringstream& svg, const DiagramObject& dobj, Repository& repo, const CoordinateSystem& coords);
    void RenderSVGConnector(std::ostringstream& svg, const DiagramLink& dlink, Repository& repo, const CoordinateSystem& coords);

    void RenderCairoObject(void* cr, const DiagramObject& dobj, Repository& repo, const CoordinateSystem& coords);
    void RenderCairoConnector(void* cr, const DiagramLink& dlink, Repository& repo, const CoordinateSystem& coords);

    Theme m_theme{Theme::Dark};
};

} // namespace ea
