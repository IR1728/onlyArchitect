#include "ProjectExport.hpp"
#include <QFileInfo>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <memory>
#include "DarkTheme.hpp"
#include "DiagramView.hpp"
#include "TikzPaintDevice.hpp"
#include "ea/export/Exporters.hpp"

namespace ea::gui {

namespace {

using project_export::Format;
using project_export::Rendered;
using project_export::Target;

QString text(const std::string& s) { return QString::fromStdString(s); }

// One page per diagram, the size of the diagram: the page IS the canvas export, at 1:1 (vector)
class PdfBook {
public:
    PdfBook(QIODevice* device, const QString& project) : m_writer(device) {
        m_writer.setResolution(72); // painter units = PDF points
        m_writer.setTitle(project);
        m_writer.setCreator(QStringLiteral("onlyArchitect Studio"));
    }

    void add(DiagramView& view) {
        constexpr qreal PtPerPx = 0.75;    // 96 dpi canvas
        constexpr qreal MaxSidePt = 14400; // PDF limit: 200 inches per side
        const QSizeF size = view.exportSize();
        const qreal scale = std::min({PtPerPx, MaxSidePt / size.width(), MaxSidePt / size.height()});
        const QPageLayout layout(QPageSize(size * scale, QPageSize::Point), QPageLayout::Portrait, QMarginsF());
        m_writer.setPageLayout(layout);
        if (m_pages++ > 0) m_writer.newPage();
        if (!m_painter.isActive()) m_painter.begin(&m_writer);
        m_painter.save();
        m_painter.scale(scale, scale);
        view.paintExport(m_painter);
        m_painter.restore();
    }

    bool finish() { return m_painter.isActive() ? m_painter.end() : false; }

private:
    QPdfWriter m_writer;
    QPainter m_painter;
    int m_pages{0};
};

std::string renderText(Repository& repo, const Diagram& diagram, Format format) {
    switch (format) {
        case Format::PlantUml: return PlantUMLExporter::ExportDiagram(diagram, repo);
        case Format::Mermaid: return MermaidExporter::ExportDiagram(diagram, repo);
        case Format::Pdf:
        case Format::Html:
        case Format::TikZ: break; // drawn by the canvas
    }
    return {};
}

// QSvgGenerator writes an XML prolog; inside HTML only the <svg> element is wanted
std::string inlineSvg(const QByteArray& svg) {
    const int at = svg.indexOf("<svg");
    return at < 0 ? std::string() : svg.mid(at).toStdString();
}

} // namespace

QString projectName(Repository& repo) {
    const QString name = QFileInfo(text(repo.GetConnectionString())).completeBaseName();
    return name.isEmpty() ? QStringLiteral("Proyecto") : name;
}

ProjectExportReport exportProject(Repository& repo, const ProjectExportOptions& options,
                                  const std::function<bool(int done, int total)>& progress) {
    ProjectExportReport report;
    const auto targets = project_export::diagrams(repo.GetModels());
    report.total = static_cast<int>(targets.size());
    if (targets.empty()) return report;

    // QSaveFile: written to a temporary file and renamed on commit, so a cancelled or failed export
    // never leaves a half-written file (or truncates an older one)
    QSaveFile file(options.filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        report.failed << options.filePath;
        return report;
    }
    const QString project = projectName(repo);
    std::unique_ptr<PdfBook> pdf;
    if (options.format == Format::Pdf) pdf = std::make_unique<PdfBook>(&file, project);
    std::vector<Rendered> rendered;
    rendered.reserve(targets.size()); // one per diagram, known up front
    TikzGlyphTable glyphs; // each glyph outline written once for the whole document

    for (size_t i = 0; i < targets.size(); ++i) {
        const auto& target = targets[i];
        const auto diagram = repo.GetDiagramByID(target.diagramId);
        bool ok = false;
        if (diagram) {
            if (options.format == Format::Pdf || options.format == Format::Html || options.format == Format::TikZ) {
                DiagramView view(diagram, repo); // never shown: draws the canvas the user would see
                if (pdf) {
                    pdf->add(view);
                    ok = true;
                } else if (options.format == Format::TikZ) {
                    rendered.push_back({target, view.tikzPicture(glyphs)});
                    ok = true;
                } else {
                    std::string svg = inlineSvg(view.svgMarkup());
                    ok = !svg.empty();
                    if (ok) rendered.push_back({target, std::move(svg)});
                }
            } else {
                rendered.push_back({target, renderText(repo, *diagram, options.format)});
                ok = true;
            }
        }
        if (ok) ++report.exported;
        else report.failed << text(target.packagePath + " / " + target.title);
        if (progress && !progress(static_cast<int>(i) + 1, report.total)) {
            report.cancelled = true;
            if (pdf) pdf->finish();
            file.cancelWriting();
            return report;
        }
    }

    bool ok = false;
    if (pdf) {
        ok = pdf->finish();
        pdf.reset(); // the writer flushes the PDF trailer to the file here
    } else {
        const QByteArray bytes =
            QByteArray::fromStdString(project_export::assemble(options.format, project.toStdString(), rendered));
        ok = file.write(bytes) == bytes.size();
    }
    report.written = ok && report.exported > 0 && file.commit();
    return report;
}

} // namespace ea::gui
