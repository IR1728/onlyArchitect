#include "ModelBuilderWidget.hpp"
#include "DarkTheme.hpp"
#include "LanguageManager.hpp"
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
    m_titleLbl = new QLabel(trq("templates.title"), this);
    setThemedStyleSheet(m_titleLbl, "color: @onSurface; font-size: 18px; font-weight: 700;");
    m_subLbl = new QLabel(trq("templates.subtitle"), this);
    m_subLbl->setWordWrap(true);
    setThemedStyleSheet(m_subLbl, "color: @onSurfaceMuted; font-size: 12px;");
    headerCol->addWidget(m_titleLbl);
    headerCol->addWidget(m_subLbl);
    mainLayout->addLayout(headerCol);

    // Action bar: target package + optional name + Create button
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(8);

    m_pkgLbl = new QLabel(trq("templates.target_package"), this);
    setThemedStyleSheet(m_pkgLbl, "color: @onSurfaceVariant; font-size: 12px; font-weight: 600;");
    topBar->addWidget(m_pkgLbl);

    m_packageCombo = new QComboBox(this);
    m_packageCombo->setMinimumWidth(190);
    setThemedStyleSheet(m_packageCombo,
        "QComboBox { background-color: @surfaceLow; color: @onSurface; border: 1px solid @outlineVariant; border-radius: 6px; padding: 4px 10px; font-size: 12px; }");
    topBar->addWidget(m_packageCombo);

    m_nameLbl = new QLabel(trq("templates.custom_name"), this);
    setThemedStyleSheet(m_nameLbl, "color: @onSurfaceVariant; font-size: 12px; font-weight: 600;");
    topBar->addWidget(m_nameLbl);

    m_nameEdit = new QLineEdit(this);
    m_nameEdit->setPlaceholderText(trq("templates.custom_name_placeholder"));
    m_nameEdit->setClearButtonEnabled(true);
    setThemedStyleSheet(m_nameEdit,
        "QLineEdit { background-color: @surfaceLow; color: @onSurface; border: 1px solid @outlineVariant; border-radius: 6px; padding: 4px 10px; font-size: 12px; }");
    topBar->addWidget(m_nameEdit, 1);

    m_createBtn = new QPushButton(trq("templates.create_btn"), this);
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
    m_filterEdit->setPlaceholderText(trq("templates.search_placeholder"));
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
    connect(&LanguageManager::instance(), &LanguageManager::languageChanged, this, [this]() {
        if (m_titleLbl) m_titleLbl->setText(trq("templates.title"));
        if (m_subLbl) m_subLbl->setText(trq("templates.subtitle"));
        if (m_pkgLbl) m_pkgLbl->setText(trq("templates.target_package"));
        if (m_nameLbl) m_nameLbl->setText(trq("templates.custom_name"));
        if (m_nameEdit) m_nameEdit->setPlaceholderText(trq("templates.custom_name_placeholder"));
        if (m_createBtn) m_createBtn->setText(trq("templates.create_btn"));
        if (m_filterEdit) m_filterEdit->setPlaceholderText(trq("templates.search_placeholder"));
        const QString prevId = selectedPatternId();
        populateTemplatesTree();
        if (!prevId.isEmpty()) {
            for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
                auto* grp = m_tree->topLevelItem(i);
                for (int c = 0; c < grp->childCount(); ++c) {
                    if (grp->child(c)->data(0, PatternIdRole).toString() == prevId) {
                        m_tree->setCurrentItem(grp->child(c));
                        break;
                    }
                }
            }
        }
        refreshPackages();
    });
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
        m_packageCombo->addItem(trq("templates.root_placeholder"), 0);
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
            QString("<p style='color: @onSurfaceMuted;'>%1</p>").arg(trq("templates.select_hint"))));
        return;
    }

    QString itemsHtml;
    for (const auto& line : desc->includes) {
        itemsHtml += QString("<li style='margin: 5px 0;'>%1</li>").arg(QString::fromStdString(line).toHtmlEscaped());
    }
    const QString badge = desc->isMultiDiagram ? trq("templates.badge_multi") : trq("templates.badge_single");

    const QString html = themed(
        "<div style='color: @primary; font-size: 11px; font-weight: 700; text-transform: uppercase; letter-spacing: 0.6px;'>%1 · %2</div>"
        "<h2 style='color: @onSurface; margin: 6px 0 10px 0;'>%3</h2>"
        "<p style='color: @onSurfaceVariant; font-size: 13px; line-height: 1.55;'>%4</p>"
        "<hr style='border: 0; border-top: 1px solid @outlineVariant; margin: 16px 0;'>"
        "<h3 style='color: @primary; font-size: 13.5px; margin-bottom: 8px;'>%5</h3>"
        "<ul style='color: @onSurfaceVariant; line-height: 1.6; font-size: 12.5px; padding-left: 18px;'>%6</ul>"
        "<p style='color: @onSurfaceMuted; font-size: 11.5px; margin-top: 20px;'>%7</p>")
        .arg(QString::fromStdString(desc->category).toHtmlEscaped(),
             badge,
             QString::fromStdString(desc->name).toHtmlEscaped(),
             QString::fromStdString(desc->summary).toHtmlEscaped(),
             trq("templates.includes_heading"),
             itemsHtml,
             trq("templates.preview_footer"));

    m_previewBrowser->setHtml(html);
}

void ModelBuilderWidget::onCreateModelClicked() {
    if (!m_repo.IsOpen()) {
        QMessageBox::information(this, trq("templates.title"), trq("templates.need_project"));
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
        QMessageBox::warning(this, trq("templates.error_title"), QString::fromStdString(res.error));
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
