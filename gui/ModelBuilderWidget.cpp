#include "ModelBuilderWidget.hpp"
#include "DarkTheme.hpp"
#include "M3Icons.hpp"
#include "ea/editor/ModelPatternService.hpp"
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <unordered_map>

namespace ea::gui {

namespace {
constexpr int PatternIdRole = Qt::UserRole;
} // namespace

ModelBuilderWidget::ModelBuilderWidget(ea::Repository& repo, QWidget* parent)
    : QWidget(parent), m_repo(repo) {
    setupUi();
    populateTemplatesTree();
    refreshPackages();
}

void ModelBuilderWidget::setupUi() {
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(12, 10, 12, 10);
    mainLayout->setSpacing(10);

    // Header
    auto* headerCol = new QVBoxLayout();
    headerCol->setSpacing(2);
    auto* titleLbl = new QLabel("Catálogo de Plantillas UML", this);
    setThemedStyleSheet(titleLbl, "color: @onSurface; font-size: 18px; font-weight: 700;");
    auto* subLbl = new QLabel("Crea diagramas listos para editar y entregar en Ingeniería de Software (UV — FEI), sin enlaces rotos ni ejemplos vacíos.", this);
    subLbl->setWordWrap(true);
    setThemedStyleSheet(subLbl, "color: @onSurfaceMuted; font-size: 12px;");
    headerCol->addWidget(titleLbl);
    headerCol->addWidget(subLbl);
    mainLayout->addLayout(headerCol);

    // Action bar: target package + optional name + Create button
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(8);

    auto* pkgLbl = new QLabel("Paquete destino:", this);
    setThemedStyleSheet(pkgLbl, "color: @onSurfaceVariant; font-size: 12px; font-weight: 600;");
    topBar->addWidget(pkgLbl);

    m_packageCombo = new QComboBox(this);
    m_packageCombo->setMinimumWidth(190);
    setThemedStyleSheet(m_packageCombo,
        "QComboBox { background-color: @surfaceLow; color: @onSurface; border: 1px solid @outlineVariant; border-radius: 6px; padding: 4px 10px; font-size: 12px; }");
    topBar->addWidget(m_packageCombo);

    auto* nameLbl = new QLabel("Nombre (opcional):", this);
    setThemedStyleSheet(nameLbl, "color: @onSurfaceVariant; font-size: 12px; font-weight: 600;");
    topBar->addWidget(nameLbl);

    m_nameEdit = new QLineEdit(this);
    m_nameEdit->setPlaceholderText("Usar nombre sugerido por la plantilla");
    m_nameEdit->setClearButtonEnabled(true);
    setThemedStyleSheet(m_nameEdit,
        "QLineEdit { background-color: @surfaceLow; color: @onSurface; border: 1px solid @outlineVariant; border-radius: 6px; padding: 4px 10px; font-size: 12px; }");
    topBar->addWidget(m_nameEdit, 1);

    m_createBtn = new QPushButton("Crear plantilla", this);
    M3Icons::decorate(m_createBtn, "auto_awesome", 16);
    m_createBtn->setCursor(Qt::PointingHandCursor);
    setThemedStyleSheet(m_createBtn,
        "QPushButton { background-color: @primaryStrong; color: white; border: none; border-radius: 8px; padding: 6px 18px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background-color: @primary; }"
        "QPushButton:disabled { background-color: @surfaceContainer; color: @onSurfaceDisabled; }");
    topBar->addWidget(m_createBtn);
    mainLayout->addLayout(topBar);

    // Main splitter: filter + tree | honest preview
    auto* splitter = new QSplitter(Qt::Horizontal, this);

    auto* leftWidget = new QWidget(splitter);
    auto* leftLayout = new QVBoxLayout(leftWidget);
    leftLayout->setContentsMargins(0, 0, 4, 0);
    leftLayout->setSpacing(6);

    m_filterEdit = new QLineEdit(leftWidget);
    m_filterEdit->setPlaceholderText("Buscar plantilla (ej. MVC, secuencia, SAD)...");
    M3Icons::addSearchIcon(m_filterEdit);
    m_filterEdit->setClearButtonEnabled(true);
    setThemedStyleSheet(m_filterEdit,
        "QLineEdit { background-color: @surfaceContainer; color: @onSurface; border: 1px solid @outline; border-radius: 14px; padding: 5px 12px; font-size: 12px; }"
        "QLineEdit:focus { border-color: @primary; }");
    leftLayout->addWidget(m_filterEdit);

    m_tree = new QTreeWidget(leftWidget);
    m_tree->setHeaderHidden(true);
    m_tree->setAnimated(true);
    m_tree->setIndentation(18);
    setThemedStyleSheet(m_tree,
        "QTreeWidget { background-color: @surfaceLow; color: @onSurfaceVariant; border: 1px solid @outlineVariant; border-radius: 10px; padding: 6px; font-size: 12.5px; }"
        "QTreeWidget::item { padding: 5px 6px; }"
        "QTreeWidget::item:hover { background-color: @surfaceContainer; color: @onSurface; }"
        "QTreeWidget::branch:hover { background-color: @surfaceContainer; }"
        "QTreeWidget::item:selected { background-color: @primaryContainer; color: @onPrimaryContainer; font-weight: 600; }"
        "QTreeWidget::branch:selected { background-color: @primaryContainer; }");
    leftLayout->addWidget(m_tree, 1);

    splitter->addWidget(leftWidget);

    m_previewBrowser = new QTextBrowser(splitter);
    m_previewBrowser->setOpenExternalLinks(false);
    setThemedStyleSheet(m_previewBrowser,
        "QTextBrowser { background-color: @surfaceLow; color: @onSurface; border: 1px solid @outlineVariant; border-radius: 10px; padding: 18px; font-size: 13px; }");
    splitter->addWidget(m_previewBrowser);

    splitter->setStretchFactor(0, 4);
    splitter->setStretchFactor(1, 5);
    mainLayout->addWidget(splitter, 1);

    connect(m_createBtn, &QPushButton::clicked, this, &ModelBuilderWidget::onCreateModelClicked);
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, &ModelBuilderWidget::onItemSelectionChanged);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        if (item && !item->data(0, PatternIdRole).toString().isEmpty()) onCreateModelClicked();
    });
    connect(m_filterEdit, &QLineEdit::textChanged, this, &ModelBuilderWidget::onFilterChanged);
}

void ModelBuilderWidget::populatePackageCombo(const ea::Package& pkg, int depth) {
    const QString indent(depth * 3, QChar(' '));
    m_packageCombo->addItem(indent + QString::fromStdString(pkg.GetName()), pkg.GetPackageID());
    for (const auto& sub : pkg.GetPackages()) {
        if (sub) populatePackageCombo(*sub, depth + 1);
    }
}

void ModelBuilderWidget::refreshPackages() {
    if (!m_packageCombo) return;
    const int prevId = m_packageCombo->currentData().toInt();
    m_packageCombo->clear();
    if (!m_repo.IsOpen() || m_repo.GetModels().size() == 0) {
        m_packageCombo->addItem("(Se creará paquete raíz al abrir un proyecto)", 0);
        return;
    }
    for (const auto& model : m_repo.GetModels()) {
        if (model) populatePackageCombo(*model, 0);
    }
    if (prevId > 0) {
        const int idx = m_packageCombo->findData(prevId);
        if (idx >= 0) m_packageCombo->setCurrentIndex(idx);
    }
}

void ModelBuilderWidget::populateTemplatesTree() {
    m_tree->clear();
    std::unordered_map<std::string, QTreeWidgetItem*> groups;
    QTreeWidgetItem* firstLeaf = nullptr;

    for (const auto& p : ea::editor::ModelPatternService::catalog()) {
        QTreeWidgetItem* grp = nullptr;
        auto it = groups.find(p.category);
        if (it == groups.end()) {
            grp = new QTreeWidgetItem(m_tree);
            grp->setText(0, QString::fromStdString(p.category));
            grp->setIcon(0, M3Icons::icon(p.isMultiDiagram ? "auto_awesome" : "folder", m3().primary));
            QFont f = grp->font(0);
            f.setBold(true);
            grp->setFont(0, f);
            grp->setExpanded(true);
            groups[p.category] = grp;
        } else {
            grp = it->second;
        }

        auto* leaf = new QTreeWidgetItem(grp);
        leaf->setText(0, QString::fromStdString(p.name));
        leaf->setData(0, PatternIdRole, QString::fromStdString(p.id));
        leaf->setIcon(0, M3Icons::icon(p.isMultiDiagram ? "grid_view" : "schema", m3().secondary));
        if (!firstLeaf) firstLeaf = leaf;
    }

    if (firstLeaf) m_tree->setCurrentItem(firstLeaf);
}

QString ModelBuilderWidget::selectedPatternId() const {
    auto* current = m_tree ? m_tree->currentItem() : nullptr;
    return current ? current->data(0, PatternIdRole).toString() : QString();
}

void ModelBuilderWidget::onItemSelectionChanged() {
    const QString id = selectedPatternId();
    const auto* desc = id.isEmpty() ? nullptr : ea::editor::ModelPatternService::findById(id.toStdString());
    m_createBtn->setEnabled(desc != nullptr);
    if (!desc) {
        m_previewBrowser->setHtml(themed(
            "<p style='color: @onSurfaceMuted;'>Selecciona una plantilla de la lista izquierda para ver exactamente qué elementos y relaciones creará.</p>"));
        return;
    }

    QString itemsHtml;
    for (const auto& line : desc->includes) {
        itemsHtml += QString("<li style='margin: 5px 0;'>%1</li>").arg(QString::fromStdString(line).toHtmlEscaped());
    }
    const QString badge = desc->isMultiDiagram
                              ? QStringLiteral("Paquete completo con 4 diagramas")
                              : QStringLiteral("Diagrama individual editable");

    const QString html = themed(
        "<div style='color: @primary; font-size: 11px; font-weight: 700; text-transform: uppercase; letter-spacing: 0.6px;'>%1 · %2</div>"
        "<h2 style='color: @onSurface; margin: 6px 0 10px 0;'>%3</h2>"
        "<p style='color: @onSurfaceVariant; font-size: 13px; line-height: 1.55;'>%4</p>"
        "<hr style='border: 0; border-top: 1px solid @outlineVariant; margin: 16px 0;'>"
        "<h3 style='color: @primary; font-size: 13.5px; margin-bottom: 8px;'>Qué crea exactamente esta plantilla:</h3>"
        "<ul style='color: @onSurfaceVariant; line-height: 1.6; font-size: 12.5px; padding-left: 18px;'>%5</ul>"
        "<p style='color: @onSurfaceMuted; font-size: 11.5px; margin-top: 20px;'>"
        "Haz doble clic en la plantilla o pulsa <b>Crear plantilla</b> para agregarla al paquete seleccionado.</p>")
        .arg(QString::fromStdString(desc->category).toHtmlEscaped(),
             badge,
             QString::fromStdString(desc->name).toHtmlEscaped(),
             QString::fromStdString(desc->summary).toHtmlEscaped(),
             itemsHtml);

    m_previewBrowser->setHtml(html);
}

void ModelBuilderWidget::onCreateModelClicked() {
    if (!m_repo.IsOpen()) {
        QMessageBox::information(this, "Plantillas UML",
                                 "Abre o crea un proyecto (.qea) primero para insertar una plantilla.");
        return;
    }
    const QString id = selectedPatternId();
    if (id.isEmpty()) return;

    const int targetPkgId = m_packageCombo ? m_packageCombo->currentData().toInt() : 0;
    const QString customName = m_nameEdit ? m_nameEdit->text().trimmed() : QString();
    const auto res = ea::editor::ModelPatternService::instantiateById(
        m_repo, targetPkgId, id.toStdString(), customName.toStdString());

    if (res.ok) {
        if (m_nameEdit) m_nameEdit->clear();
        refreshPackages();
        emit modelCreated(res.packageId, res.diagramId);
    } else {
        QMessageBox::warning(this, "No se pudo crear la plantilla", QString::fromStdString(res.error));
    }
}

void ModelBuilderWidget::onFilterChanged(const QString& text) {
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        auto* grp = m_tree->topLevelItem(i);
        bool anyChildMatch = grp->text(0).contains(text, Qt::CaseInsensitive);
        bool visibleChild = false;
        for (int c = 0; c < grp->childCount(); ++c) {
            auto* child = grp->child(c);
            const bool match = text.isEmpty() || child->text(0).contains(text, Qt::CaseInsensitive) || anyChildMatch;
            child->setHidden(!match);
            if (match) visibleChild = true;
        }
        grp->setHidden(!visibleChild);
        if (visibleChild && !text.isEmpty()) grp->setExpanded(true);
    }
}

} // namespace ea::gui
