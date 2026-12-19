#pragma once
// Export every diagram of the open project into ONE file: PDF (a page per diagram, drawn like the
// canvas), HTML (index + every diagram as inline SVG), LaTeX/TikZ, PlantUML or Markdown + Mermaid.
#include <QString>
#include <QStringList>
#include <functional>
#include "ea/export/ProjectExport.hpp"
#include "ea/repository/Repository.hpp"

namespace ea::gui {

struct ProjectExportOptions {
    project_export::Format format{project_export::Format::Pdf};
    QString filePath;
    bool alsoExportPngFolder{false};
};

struct ProjectExportReport {
    int total{0};
    int exported{0};
    QStringList failed; // diagrams left out of the file ("Paquete / Diagrama")
    QString pngFolderPath;
    bool cancelled{false};
    bool written{false}; // the file exists and is complete
};

// `progress(done, total)` after each diagram; returning false cancels and leaves no file behind
ProjectExportReport exportProject(Repository& repo, const ProjectExportOptions& options,
                                  const std::function<bool(int done, int total)>& progress = {});

QString projectName(Repository& repo); // the .qea's base name

} // namespace ea::gui
