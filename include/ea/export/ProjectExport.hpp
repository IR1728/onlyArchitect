#pragma once

// Exporting a whole project (every diagram of every model) into ONE file, instead of the diagram on
// screen. This part lists the diagrams in project-tree order and assembles the text formats; the GUI
// renders each diagram (SVG for HTML, the canvas for PDF) and writes the file.

#include <string>
#include <string_view>
#include <vector>
#include "ea/core/Collection.hpp"
#include "ea/model/Package.hpp"

namespace ea::project_export {

enum class Format { Pdf, Html, TikZ, TikZEditable, PlantUml, Mermaid };

std::string_view extension(Format format); // "pdf", "html", "tex", "puml", "md"
std::string_view label(Format format);     // "PDF (una página por diagrama)", ...

struct Target {
    int diagramId{0};
    std::string title;       // the diagram's name as shown in the project
    std::string packagePath; // "Modelo / Ventas / Pedidos"
};

// Every diagram under `models`, in the order of the project tree
std::vector<Target> diagrams(const Collection<Package>& models);

// One diagram already rendered for the format: TikZ picture, PlantUML / Mermaid source, SVG markup
struct Rendered {
    Target target;
    std::string body;
};

// The single file for a text format (Html, TikZ, PlantUml, Mermaid); Pdf is drawn by the caller
std::string assemble(Format format, std::string_view projectName, const std::vector<Rendered>& diagrams);

} // namespace ea::project_export
