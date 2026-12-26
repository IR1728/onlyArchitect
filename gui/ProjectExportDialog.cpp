#include "ProjectExportDialog.hpp"
#include "LanguageManager.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include "DarkTheme.hpp"
#include "M3Icons.hpp"

namespace ea::gui {

namespace {
QString ext(project_export::Format f) {
    const auto e = project_export::extension(f);
    return QString::fromLatin1(e.data(), static_cast<qsizetype>(e.size()));
}
} // namespace

ProjectExportDialog::ProjectExportDialog(Repository& repo, QWidget* parent)
    : QDialog(parent), m_diagramCount(static_cast<int>(project_export::diagrams(repo.GetModels()).size())) {
    setWindowTitle(trq("export_project.title"));
    setMinimumWidth(560);
    auto* root = new QVBoxLayout(this);
    root->setSpacing(10);

    auto* intro = new QLabel(trq("export_project.intro"), this);
    intro->setWordWrap(true);
    root->addWidget(intro);

    auto* form = new QFormLayout();
    form->setSpacing(8);
    m_format = new QComboBox(this);
    using project_export::Format;
    for (Format f : {Format::Pdf, Format::Html, Format::TikZ, Format::TikZEditable, Format::PlantUml, Format::Mermaid}) {
        const auto label = project_export::label(f);
        m_format->addItem(QString::fromUtf8(label.data(), static_cast<qsizetype>(label.size())), static_cast<int>(f));
    }
    form->addRow(trq("export_project.format"), m_format);

    // Default: next to the .qea, named after the project
    const QFileInfo qea(QString::fromStdString(repo.GetConnectionString()));
    m_file = new QLineEdit(qea.absoluteDir().filePath(projectName(repo) + "." + ext(Format::Pdf)), this);
    auto* browse = new QPushButton(trq("export_project.browse"), this);
    M3Icons::decorate(browse, "folder_open", 16);
    connect(browse, &QPushButton::clicked, this, [this]() {
        const QString e = ext(options().format);
        const QString path = QFileDialog::getSaveFileName(this, trq("export_project.title"), m_file->text(),
                                                          QString("%1 (*.%2)").arg(e.toUpper(), e));
        if (!path.isEmpty()) m_file->setText(path.endsWith("." + e, Qt::CaseInsensitive) ? path : path + "." + e);
    });
    auto* fileRow = new QHBoxLayout();
    fileRow->addWidget(m_file, 1);
    fileRow->addWidget(browse);
    form->addRow(trq("export_project.file"), fileRow);
    root->addLayout(form);

    m_pngFolderCheck = new QCheckBox(trq("export_project.png_folder_check"), this);
    m_pngFolderCheck->setChecked(false);
    root->addWidget(m_pngFolderCheck);

    m_summary = new QLabel(this);
    setThemedStyleSheet(m_summary, "color: @onSurface; font-weight: 600;");
    root->addWidget(m_summary);

    auto* buttons = new QHBoxLayout();
    buttons->addStretch();
    auto* cancel = new QPushButton(trq("export_project.cancel"), this);
    m_exportBtn = new QPushButton(trq("export_project.export"), this);
    m_exportBtn->setDefault(true);
    M3Icons::decorate(m_exportBtn, "file_export", 16);
    setThemedStyleSheet(m_exportBtn, "QPushButton { background-color: @primaryStrong; color: white; font-weight: bold; "
                                     "padding: 7px 16px; border-radius: 12px; }"
                                     "QPushButton:disabled { background-color: @surfaceContainer; color: @onSurfaceMuted; }");
    buttons->addWidget(cancel);
    buttons->addWidget(m_exportBtn);
    root->addLayout(buttons);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_exportBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_format, &QComboBox::currentIndexChanged, this, &ProjectExportDialog::formatChanged);
    connect(m_file, &QLineEdit::textChanged, this, &ProjectExportDialog::refresh);
    refresh();
}

ProjectExportOptions ProjectExportDialog::options() const {
    ProjectExportOptions o;
    o.format = static_cast<project_export::Format>(m_format->currentData().toInt());
    o.filePath = m_file->text().trimmed();
    o.alsoExportPngFolder = m_pngFolderCheck && m_pngFolderCheck->isChecked();
    return o;
}

void ProjectExportDialog::formatChanged() {
    const QFileInfo current(m_file->text().trimmed());
    if (current.fileName().isEmpty()) return;
    m_file->setText(current.dir().filePath(current.completeBaseName() + "." + ext(options().format)));
}

void ProjectExportDialog::refresh() {
    m_summary->setText(m_diagramCount == 0 ? trq("export_project.no_diagrams")
                                           : trqf("export_project.summary_fmt", {std::to_string(m_diagramCount)}));
    m_exportBtn->setEnabled(m_diagramCount > 0 && !m_file->text().trimmed().isEmpty());
}

} // namespace ea::gui
