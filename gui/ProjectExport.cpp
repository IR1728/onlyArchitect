#include "ProjectExport.hpp"
#include <QDir>
#include <QFileInfo>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QSaveFile>
#include <memory>
#include "DarkTheme.hpp"
#include "DiagramView.hpp"
#include "TikzPaintDevice.hpp"
#include "ea/diagram/DiagramRenderer.hpp"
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

std::string extractTikzBody(const std::string& standaloneTex) {
    const std::string beginTag = "\\begin{document}";
    const std::string endTag = "\\end{document}";
    const auto beginPos = standaloneTex.find(beginTag);
    if (beginPos == std::string::npos) return standaloneTex;
    auto start = beginPos + beginTag.size();
    if (start < standaloneTex.size() && standaloneTex[start] == '\n') ++start;
    const auto endPos = standaloneTex.find(endTag, start);
    if (endPos == std::string::npos) return standaloneTex.substr(start);
    return standaloneTex.substr(start, endPos - start);
}

std::string renderText(Repository& repo, const Diagram& diagram, Format format) {
    switch (format) {
        case Format::TikZEditable: {
            DiagramRenderer renderer;
            renderer.SetTheme(m3().isLight ? DiagramRenderer::Theme::Light : DiagramRenderer::Theme::Dark);
            return extractTikzBody(renderer.RenderToTikZ(diagram, repo));
        }
        case Format::PlantUml: return PlantUMLExporter::ExportDiagram(diagram, repo);
        case Format::Mermaid: return MermaidExporter::ExportDiagram(diagram, repo);
        case Format::Pdf:
        case Format::Html:
        case Format::TikZ: break; // drawn by the canvas
    }
    return {};
}

// QSvgGenerator writes an XML prolog; inside HTML only the <svg> element is wanted.
// Each QSvgGenerator starts IDs at gradient1/clipPath1, so prefix every id and fragment ref
// to prevent collisions across diagrams embedded in the same HTML document.
std::string inlineSvg(const QByteArray& svg, int diagramIndex) {
    const int at = svg.indexOf("<svg");
    if (at < 0) return {};
    QString markup = QString::fromUtf8(svg.mid(at));
    const QString prefix = QStringLiteral("d%1_").arg(diagramIndex);
    static const QRegularExpression kIdAttr(QStringLiteral(R"re(\bid="([^"]+)")re"));
    static const QRegularExpression kUrlRef(QStringLiteral(R"re(url\(#([^)]+)\))re"));
    static const QRegularExpression kHrefRef(QStringLiteral(R"re(\b(xlink:href|href)="#([^"]+)")re"));
    markup.replace(kIdAttr, QStringLiteral(R"re(id="%1\1")re").arg(prefix));
    markup.replace(kUrlRef, QStringLiteral(R"re(url(#%1\1))re").arg(prefix));
    markup.replace(kHrefRef, QStringLiteral(R"re(\1="#%1\2")re").arg(prefix));
    return markup.toStdString();
}

QString safePngBaseName(const std::string& title) {
    QString name = QString::fromStdString(title).trimmed();
    static const QRegularExpression kInvalid(QStringLiteral(R"re([\\/:*?"<>|\s]+)re"));
    name.replace(kInvalid, QStringLiteral("_"));
    name.remove(QRegularExpression(QStringLiteral(R"re(^_+|_+$)re")));
    return name.isEmpty() ? QStringLiteral("diagrama") : name;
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
    QString pngDirPath;
    if (options.alsoExportPngFolder) {
        const QFileInfo outInfo(options.filePath);
        pngDirPath = outInfo.absoluteDir().filePath(outInfo.completeBaseName() + "_PNG");
        if (!QDir().mkpath(pngDirPath)) pngDirPath.clear();
    }

    for (size_t i = 0; i < targets.size(); ++i) {
        const auto& target = targets[i];
        const auto diagram = repo.GetDiagramByID(target.diagramId);
        bool ok = false;
        if (diagram) {
            const bool needView = (options.format == Format::Pdf || options.format == Format::Html ||
                                   options.format == Format::TikZ || !pngDirPath.isEmpty());
            std::unique_ptr<DiagramView> view;
            if (needView) view = std::make_unique<DiagramView>(diagram, repo); // never shown

            if (options.format == Format::Pdf || options.format == Format::Html || options.format == Format::TikZ) {
                if (pdf) {
                    pdf->add(*view);
                    ok = true;
                } else if (options.format == Format::TikZ) {
                    rendered.push_back({target, view->tikzPicture(glyphs)});
                    ok = true;
                } else {
                    std::string svg = inlineSvg(view->svgMarkup(), static_cast<int>(i));
                    ok = !svg.empty();
                    if (ok) rendered.push_back({target, std::move(svg)});
                }
            } else {
                rendered.push_back({target, renderText(repo, *diagram, options.format)});
                ok = true;
            }
            if (view && !pngDirPath.isEmpty()) {
                const QString pngName = QString("%1_%2.png")
                                            .arg(static_cast<int>(i) + 1, 2, 10, QLatin1Char('0'))
                                            .arg(safePngBaseName(target.title));
                view->exportToPng(QDir(pngDirPath).filePath(pngName));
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
    if (report.written && !pngDirPath.isEmpty()) report.pngFolderPath = pngDirPath;
    return report;
}

QString safePngBaseName(const std::string& title) {
    QString name = QString::fromStdString(title).trimmed();
    static const QRegularExpression kInvalid(QStringLiteral(R"re([\\/:*?"<>|\s]+)re"));
    name.replace(kInvalid, QStringLiteral("_"));
    name.remove(QRegularExpression(QStringLiteral(R"re(^_+|_+$)re")));
    return name.isEmpty() ? QStringLiteral("diagrama") : name;
}

} // namespace ea::gui
