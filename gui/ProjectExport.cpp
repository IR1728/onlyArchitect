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
#include "ea/diagram/DiagramRenderer.hpp"
#include "ea/export/Exporters.hpp"

namespace ea::gui {

namespace {

using project_export::Format;
using project_export::Rendered;
using project_export::Target;

QString text(const std::string& s) { return QString::fromStdString(s); }

// One A4 landscape page per diagram: project / package line, the diagram scaled to fit, page number
class PdfBook {
public:
    PdfBook(QIODevice* device, const QString& project) : m_writer(device), m_project(project) {
        m_writer.setPageLayout(QPageLayout(QPageSize(QPageSize::A4), QPageLayout::Landscape, QMarginsF(12, 12, 12, 12),
                                           QPageLayout::Millimeter));
        m_writer.setResolution(96); // painter units ~ screen pixels, like the canvas
        m_writer.setTitle(project);
        m_writer.setCreator(QStringLiteral("onlyArchitect Studio"));
    }

    void add(DiagramView& view, const Target& target) {
        if (m_pages > 0) m_writer.newPage();
        if (!m_painter.isActive()) m_painter.begin(&m_writer);
        ++m_pages;
        const QRectF page(0, 0, m_writer.width(), m_writer.height());
        constexpr qreal header = 22.0, footer = 18.0;

        m_painter.setRenderHint(QPainter::Antialiasing, true);
        m_painter.setPen(QColor(0x5b, 0x62, 0x70));
        QFont small = m_painter.font();
        small.setPixelSize(11);
        m_painter.setFont(small);
        m_painter.drawText(QRectF(0, 0, page.width(), header), Qt::AlignLeft | Qt::AlignVCenter,
                           m_project + QStringLiteral("  ·  ") + text(target.packagePath));
        m_painter.drawText(QRectF(0, page.height() - footer, page.width(), footer), Qt::AlignRight | Qt::AlignVCenter,
                           QString::number(m_pages));

        const QRectF area(0, header + 4, page.width(), page.height() - header - footer - 8);
        const QSizeF size = view.exportSize();
        const qreal scale = std::min({area.width() / size.width(), area.height() / size.height(), 1.25});
        const QSizeF drawn = size * scale;
        m_painter.save();
        m_painter.translate(area.x() + (area.width() - drawn.width()) / 2.0, area.y());
        m_painter.scale(scale, scale);
        m_painter.setClipRect(QRectF(QPointF(0, 0), size));
        view.paintExport(m_painter);
        m_painter.restore();
    }

    bool finish() { return m_painter.isActive() ? m_painter.end() : false; }

private:
    QPdfWriter m_writer;
    QPainter m_painter;
    QString m_project;
    int m_pages{0};
};

std::string renderText(Repository& repo, const Diagram& diagram, Format format) {
    switch (format) {
        case Format::TikZ: {
            DiagramRenderer renderer; // same colors as the canvas, like the single-diagram export
            renderer.SetTheme(m3().isLight ? DiagramRenderer::Theme::Light : DiagramRenderer::Theme::Dark);
            return renderer.RenderToTikZ(diagram, repo, false);
        }
        case Format::PlantUml: return PlantUMLExporter::ExportDiagram(diagram, repo);
        case Format::Mermaid: return MermaidExporter::ExportDiagram(diagram, repo);
        case Format::Pdf:
        case Format::Html: break;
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

    for (size_t i = 0; i < targets.size(); ++i) {
        const auto& target = targets[i];
        const auto diagram = repo.GetDiagramByID(target.diagramId);
        bool ok = false;
        if (diagram) {
            if (options.format == Format::Pdf || options.format == Format::Html) {
                DiagramView view(diagram, repo); // never shown: draws the canvas the user would see
                if (pdf) {
                    pdf->add(view, target);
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
