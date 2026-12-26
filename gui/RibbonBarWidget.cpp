#include "RibbonBarWidget.hpp"
#include <QMenu>
#include <QActionGroup>
#include "DarkTheme.hpp"
#include "LanguageManager.hpp"
#include "M3Icons.hpp"
#include <QFrame>
#include <QScrollArea>

namespace ea::gui {

RibbonGroupWidget::RibbonGroupWidget(const QString& title, QWidget* parent)
    : QWidget(parent) {
    m_mainLayout = new QVBoxLayout(this);
    m_mainLayout->setContentsMargins(6, 2, 6, 2);
    m_mainLayout->setSpacing(1);

    m_contentLayout = new QHBoxLayout();
    m_contentLayout->setContentsMargins(0, 0, 0, 0);
    m_contentLayout->setSpacing(2);
    m_mainLayout->addLayout(m_contentLayout, 1);

    m_titleLabel = new QLabel(title, this);
    m_titleLabel->setAlignment(Qt::AlignCenter);
    ea::gui::setThemedStyleSheet(m_titleLabel, "color: @onSurfaceDisabled; font-size: 9.5px; font-weight: 600; letter-spacing: 0.4px; margin-top: 1px;");
    m_mainLayout->addWidget(m_titleLabel);

    ea::gui::setThemedStyleSheet(this,
        "RibbonGroupWidget { border-right: 1px solid @outlineVariant; background: transparent; }"
    );
}

namespace {

constexpr int RibbonContentHeight = 98; // Fits large icon + label + group title without vertical clipping
constexpr int LargeIconSize = 22;
constexpr int SmallIconSize = 15;

QWidget* wrapScrollableRibbonPage(QWidget* content, QWidget* parent) {
    auto* scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setMinimumWidth(0);
    scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    scroll->setStyleSheet("QScrollArea { background: transparent; border: none; }");
    content->setStyleSheet("background: transparent;");
    scroll->setWidget(content);
    return scroll;
}

QToolButton* makeRibbonButton(QWidget* parent, const QString& text, const QString& symbol, int iconSize) {
    auto btn = new QToolButton(parent);
    btn->setText(text);
    btn->setToolTip(text);
    btn->setIcon(M3Icons::icon(symbol));
    btn->setIconSize(QSize(iconSize, iconSize));
    btn->setAutoRaise(true);
    return btn;
}

} // namespace

void RibbonGroupWidget::addLargeButton(const QString& text, const QString& symbol, const std::function<void()>& onClick) {
    auto btn = makeRibbonButton(this, text, symbol, LargeIconSize);
    btn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    btn->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
    ea::gui::setThemedStyleSheet(btn,
        "QToolButton { background-color: transparent; color: @onSurfaceVariant; border: 1px solid transparent; border-radius: 10px; padding: 4px 8px; font-size: 11px; font-weight: 500; }"
        "QToolButton:hover { background-color: @surfaceHighest; color: @onSurface; }"
        "QToolButton:pressed { background-color: @primaryContainer; color: @onPrimaryContainer; border: 1px solid @primary; }"
    );
    if (onClick) {
        connect(btn, &QToolButton::clicked, onClick);
    } else {
        btn->setEnabled(false);
        btn->setToolTip(QString("%1 — Próximamente en onlyArchitect").arg(text));
    }
    m_contentLayout->addWidget(btn);
}

// Small buttons stack in columns of SmallButtonsPerColumn, like the Office / EA ribbon, so a
// group with many of them grows sideways instead of overlapping inside the fixed-height bar
QVBoxLayout* RibbonGroupWidget::smallButtonColumn() {
    if (!m_smallButtonsLayout || m_smallButtonsLayout->count() >= SmallButtonsPerColumn) {
        m_smallButtonsLayout = new QVBoxLayout();
        m_smallButtonsLayout->setContentsMargins(0, 0, 0, 0);
        m_smallButtonsLayout->setSpacing(1);
        m_smallButtonsLayout->setAlignment(Qt::AlignTop);
        m_contentLayout->addLayout(m_smallButtonsLayout);
    }
    return m_smallButtonsLayout;
}

void RibbonGroupWidget::addSmallButton(const QString& text, const QString& symbol, const std::function<void()>& onClick) {
    auto btn = makeRibbonButton(this, text, symbol, SmallIconSize);
    btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    ea::gui::setThemedStyleSheet(btn,
        "QToolButton { background-color: transparent; color: @onSurfaceMuted; border: none; border-radius: 10px; padding: 2px 8px; font-size: 11px; text-align: left; }"
        "QToolButton:hover { background-color: @surfaceHighest; color: @onSurface; }"
        "QToolButton:pressed { background-color: @primaryContainer; color: @onPrimaryContainer; }"
    );
    if (onClick) {
        connect(btn, &QToolButton::clicked, onClick);
    } else {
        btn->setEnabled(false);
        btn->setToolTip(QString("%1 — Próximamente en onlyArchitect").arg(text));
    }
    smallButtonColumn()->addWidget(btn);
}

void RibbonGroupWidget::addDropdownButton(const QString& text, const QString& symbol, QMenu* menu) {
    auto btn = makeRibbonButton(this, text, symbol, SmallIconSize);
    btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    ea::gui::setThemedStyleSheet(btn,
        "QToolButton { background-color: transparent; color: @onSurfaceVariant; border: 1px solid transparent; border-radius: 10px; padding: 2px 8px; font-size: 11px; }"
        "QToolButton:hover { background-color: @surfaceHighest; color: @onSurface; }"
        "QToolButton::menu-indicator { subcontrol-position: right center; }"
    );
    if (menu) {
        btn->setMenu(menu);
        btn->setPopupMode(QToolButton::InstantPopup);
    } else {
        btn->setEnabled(false);
        btn->setToolTip(QString("%1 — Próximamente en onlyArchitect").arg(text));
    }
    if (m_smallButtonsLayout) {
        smallButtonColumn()->addWidget(btn);
    } else {
        m_contentLayout->addWidget(btn);
    }
}

// ---------------------------------------------------------------------------
// RibbonBarWidget
// ---------------------------------------------------------------------------

RibbonBarWidget::RibbonBarWidget(QWidget* parent)
    : QWidget(parent) {
    setupUi();
}

void RibbonBarWidget::setConnectedUser(const QString& username) {
    if (!m_userLabel) return;
    const QString clean = username.trimmed();
    m_userLabel->setText(clean.isEmpty() ? QStringLiteral("Local") : clean);
}

void RibbonBarWidget::setupUi() {
    auto topLayout = new QVBoxLayout(this);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->setSpacing(0);

    // Barra superior de Pestañas Ribbon
    auto headerWidget = new QWidget(this);
    ea::gui::setThemedStyleSheet(headerWidget, "background-color: @surfaceContainer;");
    auto headerLayout = new QHBoxLayout(headerWidget);
    headerLayout->setContentsMargins(M3Spacing::Medium, M3Spacing::ExtraSmall, M3Spacing::Medium, 0);
    headerLayout->setSpacing(M3Spacing::Small);

    m_ribbonTabBar = new QTabBar(headerWidget);
    m_ribbonTabBar->setDrawBase(false);
    m_ribbonTabBar->setUsesScrollButtons(true);
    m_ribbonTabBar->setExpanding(false);
    m_ribbonTabBar->setMinimumWidth(0);
    m_ribbonTabBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    ea::gui::setThemedStyleSheet(m_ribbonTabBar,
        "QTabBar::tab { background-color: transparent; color: @onSurfaceMuted; padding: 6px 12px; font-size: 12px; font-weight: 500; margin: 2px 2px 0px 0px; border: none; border-top-left-radius: 10px; border-top-right-radius: 10px; }"
        "QTabBar::tab:selected { color: @primary; font-weight: 600; border-bottom: 2px solid @primary; background-color: @surfaceHigh; }"
        "QTabBar::tab:hover:!selected { color: @onSurface; background-color: @surfaceHigh; }"
    );

    m_workspaceMenu = new QMenu(this);

    const QStringList tabs = {
        trq("ribbon.tab.start"), trq("ribbon.tab.modeling"), trq("ribbon.tab.export"),
        trq("ribbon.tab.team"), trq("ribbon.tab.tools")
    };
    for (const auto& t : tabs) {
        m_ribbonTabBar->addTab(t);
    }

    headerLayout->addWidget(m_ribbonTabBar, 1);

    auto addIconLabel = [&](const QString& symbol, const QColor& tint) {
        auto icon = new QLabel(headerWidget);
        M3Icons::setLabelIcon(icon, symbol, M3Icons::SmallSize, tint);
        headerLayout->addWidget(icon);
    };

    // Language switcher (ES / EN) backed by resources/i18n/*.json
    buildLanguageMenu();
    m_langButton = new QToolButton(headerWidget);
    m_langButton->setObjectName("LanguageToggle");
    m_langButton->setAutoRaise(true);
    m_langButton->setIcon(M3Icons::icon("language"));
    m_langButton->setIconSize(QSize(M3Icons::SmallSize, M3Icons::SmallSize));
    m_langButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_langButton->setMenu(m_langMenu);
    m_langButton->setPopupMode(QToolButton::InstantPopup);
    ea::gui::setThemedStyleSheet(m_langButton,
        "QToolButton { background: transparent; color: @onSurfaceVariant; border: none; border-radius: 12px; padding: 2px 6px; font-size: 11px; font-weight: 600; }"
        "QToolButton:hover { background-color: @surfaceHigh; color: @onSurface; }"
        "QToolButton::menu-indicator { width: 0px; }");
    headerLayout->addWidget(m_langButton);
    syncLanguageControls();

    // Light / dark / system: quick toggle on click, the three modes in its menu (Ctrl+Shift+T)
    buildThemeMenu();
    m_themeButton = new QToolButton(headerWidget);
    m_themeButton->setObjectName("ThemeToggle");
    m_themeButton->setAutoRaise(true);
    m_themeButton->setIconSize(QSize(M3Icons::SmallSize, M3Icons::SmallSize));
    m_themeButton->setMenu(m_themeMenu);
    m_themeButton->setPopupMode(QToolButton::MenuButtonPopup);
    ea::gui::setThemedStyleSheet(m_themeButton,
        "QToolButton { background: transparent; border: none; border-radius: 12px; padding: 2px 4px; }"
        "QToolButton:hover { background-color: @surfaceHigh; }"
        "QToolButton::menu-button { border: none; width: 12px; }");
    connect(m_themeButton, &QToolButton::clicked, this, [this]() { emit themeToggleRequested(); });
    headerLayout->addWidget(m_themeButton);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this]() { syncThemeControls(); });
    syncThemeControls();

    addIconLabel("person", m3().primary);
    m_userLabel = new QLabel(trq("ribbon.header.local_user"), headerWidget);
    ea::gui::setThemedStyleSheet(m_userLabel, "color: @onSurfaceVariant; font-size: 11px; font-weight: 500; padding-right: 4px;");
    headerLayout->addWidget(m_userLabel);

    topLayout->addWidget(headerWidget);

    // Contenedor de contenido Ribbon según la pestaña seleccionada
    m_ribbonStack = new QStackedWidget(this);
    m_ribbonStack->setMinimumWidth(0);
    m_ribbonStack->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    ea::gui::setThemedStyleSheet(m_ribbonStack, "background-color: @surfaceHigh; border-bottom: 1px solid @outlineVariant;");
    m_ribbonStack->setFixedHeight(RibbonContentHeight);

    // One scrollable page per tab so the ribbon adapts cleanly to any screen width (1024px..4K)
    m_ribbonStack->addWidget(wrapScrollableRibbonPage(createInicioTab(), m_ribbonStack));
    m_ribbonStack->addWidget(wrapScrollableRibbonPage(createDesignTab(), m_ribbonStack));
    m_ribbonStack->addWidget(wrapScrollableRibbonPage(createPublishTab(), m_ribbonStack));
    m_ribbonStack->addWidget(wrapScrollableRibbonPage(createTeamTab(), m_ribbonStack));
    m_ribbonStack->addWidget(wrapScrollableRibbonPage(createToolsTab(), m_ribbonStack));

    topLayout->addWidget(m_ribbonStack);

    connect(m_ribbonTabBar, &QTabBar::currentChanged, this, &RibbonBarWidget::setCurrentTab);
    connect(&LanguageManager::instance(), &LanguageManager::languageChanged, this, [this]() { retranslateUi(); });
}

void RibbonBarWidget::buildLanguageMenu() {
    m_langMenu = new QMenu(this);
    auto* group = new QActionGroup(m_langMenu);
    group->setExclusive(true);
    for (const auto& [code, name] : ea::i18n::available_languages()) {
        const QString qCode = QString::fromStdString(code);
        const QString qName = QString::fromStdString(name);
        auto* action = m_langMenu->addAction(qName);
        action->setCheckable(true);
        action->setData(qCode);
        group->addAction(action);
        connect(action, &QAction::triggered, this, [qCode]() {
            LanguageManager::instance().setLanguage(qCode);
        });
    }
}

void RibbonBarWidget::syncLanguageControls() {
    const QString active = LanguageManager::instance().currentLanguage();
    if (m_langMenu) {
        for (auto* action : m_langMenu->actions()) {
            action->setChecked(action->data().toString() == active);
        }
    }
    if (m_langButton) {
        m_langButton->setText(active.toUpper());
        m_langButton->setToolTip(trq("ribbon.header.language_tooltip"));
    }
}

void RibbonBarWidget::retranslateUi() {
    const int savedTab = currentTab();
    m_ribbonTabBar->setTabText(TabStart, trq("ribbon.tab.start"));
    m_ribbonTabBar->setTabText(TabDesign, trq("ribbon.tab.modeling"));
    m_ribbonTabBar->setTabText(TabPublish, trq("ribbon.tab.export"));
    m_ribbonTabBar->setTabText(TabTeam, trq("ribbon.tab.team"));
    m_ribbonTabBar->setTabText(TabTools, trq("ribbon.tab.tools"));

    while (m_ribbonStack->count() > 0) {
        QWidget* page = m_ribbonStack->widget(0);
        m_ribbonStack->removeWidget(page);
        page->deleteLater();
    }
    m_ribbonStack->addWidget(wrapScrollableRibbonPage(createInicioTab(), m_ribbonStack));
    m_ribbonStack->addWidget(wrapScrollableRibbonPage(createDesignTab(), m_ribbonStack));
    m_ribbonStack->addWidget(wrapScrollableRibbonPage(createPublishTab(), m_ribbonStack));
    m_ribbonStack->addWidget(wrapScrollableRibbonPage(createTeamTab(), m_ribbonStack));
    m_ribbonStack->addWidget(wrapScrollableRibbonPage(createToolsTab(), m_ribbonStack));
    setCurrentTab(savedTab);

    if (m_userLabel && (m_userLabel->text() == "Local" || m_userLabel->text().isEmpty())) {
        m_userLabel->setText(trq("ribbon.header.local_user"));
    }
    if (m_themeMenu) {
        for (auto* action : m_themeMenu->actions()) {
            action->setText(ThemeManager::modeLabel(static_cast<ThemeMode>(action->data().toInt())));
        }
    }
    syncThemeControls();
    syncLanguageControls();
}

void RibbonBarWidget::setCurrentTab(int index) {
    if (index < 0 || index >= m_ribbonStack->count()) index = TabStart;
    m_ribbonStack->setCurrentIndex(index);
    if (m_ribbonTabBar->currentIndex() != index) {
        m_ribbonTabBar->setCurrentIndex(index);
    }
}

void RibbonBarWidget::buildThemeMenu() {
    m_themeMenu = new QMenu(this);
    auto* group = new QActionGroup(m_themeMenu);
    group->setExclusive(true);
    const std::pair<ThemeMode, const char*> modes[] = {
        {ThemeMode::Light, "light_mode"}, {ThemeMode::Dark, "dark_mode"}, {ThemeMode::System, "contrast"}};
    for (const auto& [mode, symbol] : modes) {
        auto* action = m_themeMenu->addAction(M3Icons::icon(symbol), ThemeManager::modeLabel(mode));
        action->setCheckable(true);
        action->setData(static_cast<int>(mode));
        group->addAction(action);
        const ThemeMode m = mode;
        connect(action, &QAction::triggered, this, [this, m]() { emit themeModeRequested(m); });
    }
}

void RibbonBarWidget::syncThemeControls() {
    const auto& theme = ThemeManager::instance();
    if (m_themeMenu) {
        for (auto* action : m_themeMenu->actions()) action->setChecked(action->data().toInt() == static_cast<int>(theme.mode()));
    }
    if (m_themeButton) {
        const bool light = theme.isLight();
        m_themeButton->setIcon(M3Icons::icon(light ? "dark_mode" : "light_mode"));
        m_themeButton->setToolTip(trq(light ? "ribbon.header.theme_to_dark" : "ribbon.header.theme_to_light"));
    }
}

int RibbonBarWidget::currentTab() const {
    return m_ribbonStack->currentIndex();
}

QWidget* RibbonBarWidget::createInicioTab() {
    auto tabWidget = new QWidget(this);
    auto tabLayout = new QHBoxLayout(tabWidget);
    tabLayout->setContentsMargins(M3Spacing::Medium, M3Spacing::ExtraSmall, M3Spacing::Medium, M3Spacing::ExtraSmall);
    tabLayout->setSpacing(M3Spacing::Small);

    // 1. Proyecto
    auto grpProject = new RibbonGroupWidget(trq("ribbon.group.project"), tabWidget);
    grpProject->addLargeButton(trq("ribbon.btn.open"), "folder_open", [this]() { emit openFileClicked(); });
    grpProject->addLargeButton(trq("ribbon.btn.new"), "note_add", [this]() { emit newFileClicked(); });
    grpProject->addLargeButton(trq("ribbon.btn.save"), "save", [this]() { emit saveFileClicked(); });
    grpProject->addSmallButton(trq("ribbon.btn.home"), "home", [this]() { emit showStartPageClicked(); });
    grpProject->addSmallButton(trq("ribbon.btn.new_diagram"), "schema", [this]() { emit newDiagramClicked(); });
    grpProject->addSmallButton(trq("ribbon.btn.templates"), "auto_awesome", [this]() { emit showModelBuilderClicked(); });
    tabLayout->addWidget(grpProject);

    // 2. Edición rápida
    auto grpEdit = new RibbonGroupWidget(trq("ribbon.group.edit"), tabWidget);
    grpEdit->addLargeButton(trq("ribbon.btn.undo"), "undo", [this]() { emit undoClicked(); });
    grpEdit->addLargeButton(trq("ribbon.btn.redo"), "redo", [this]() { emit redoClicked(); });
    grpEdit->addSmallButton(trq("ribbon.btn.copy_image"), "content_copy", [this]() { emit copyImageClicked(); });
    grpEdit->addSmallButton(trq("ribbon.btn.search_project"), "search", [this]() { emit showSearchClicked(); });
    tabLayout->addWidget(grpEdit);

    // 3. Ventanas y paneles
    auto grpWindows = new RibbonGroupWidget(trq("ribbon.group.windows"), tabWidget);
    grpWindows->addLargeButton(trq("ribbon.btn.design"), "dashboard", [this]() { emit windowSelectorRequested(0); });
    grpWindows->addSmallButton(trq("ribbon.btn.properties"), "description", [this]() { emit windowSelectorRequested(1); });
    grpWindows->addSmallButton(trq("ribbon.btn.toolbox"), "home_repair_service", [this]() { emit showToolboxClicked(); });
    grpWindows->addDropdownButton(trq("ribbon.btn.workspace"), "grid_view", m_workspaceMenu);
    tabLayout->addWidget(grpWindows);

    // 4. Vista
    auto grpAppearance = new RibbonGroupWidget(trq("ribbon.group.view"), tabWidget);
    grpAppearance->addSmallButton(trq("ribbon.btn.fullscreen"), "fullscreen", [this]() { emit fullScreenClicked(); });
    grpAppearance->addSmallButton(trq("ribbon.btn.accent_color"), "palette", [this]() { emit visualStyleClicked(); });
    tabLayout->addWidget(grpAppearance);

    tabLayout->addStretch();
    return tabWidget;
}

QWidget* RibbonBarWidget::createDesignTab() {
    auto tabWidget = new QWidget(this);
    auto tabLayout = new QHBoxLayout(tabWidget);
    tabLayout->setContentsMargins(M3Spacing::Medium, M3Spacing::ExtraSmall, M3Spacing::Medium, M3Spacing::ExtraSmall);
    tabLayout->setSpacing(M3Spacing::Small);

    // 1. Elementos y relaciones
    auto grpElement = new RibbonGroupWidget(trq("ribbon.group.elements"), tabWidget);
    grpElement->addLargeButton(trq("ribbon.btn.connect"), "link", [this]() { emit connectClicked(); });
    grpElement->addSmallButton(trq("ribbon.btn.class"), "view_agenda", [this]() { emit addClassClicked(); });
    grpElement->addSmallButton(trq("ribbon.btn.interface"), "radio_button_unchecked", [this]() { emit addInterfaceClicked(); });
    grpElement->addSmallButton(trq("ribbon.btn.component"), "extension", [this]() { emit addComponentClicked(); });
    grpElement->addSmallButton(trq("ribbon.btn.note"), "sticky_note_2", [this]() { emit addNoteClicked(); });
    grpElement->addSmallButton(trq("ribbon.btn.new_diagram"), "schema", [this]() { emit newDiagramClicked(); });
    grpElement->addSmallButton(trq("ribbon.btn.templates"), "auto_awesome", [this]() { emit showModelBuilderClicked(); });
    tabLayout->addWidget(grpElement);

    // 2. Acomodo y Vista
    auto grpLayout = new RibbonGroupWidget(trq("ribbon.group.layout"), tabWidget);
    grpLayout->addLargeButton(trq("ribbon.btn.auto_layout"), "auto_awesome", [this]() { emit autoLayoutClicked(); });
    grpLayout->addLargeButton(trq("ribbon.btn.fit_view"), "fit_screen", [this]() { emit fitDiagramClicked(); });
    auto* alignMenu = new QMenu(tabWidget);
    alignMenu->addAction(trq("ribbon.btn.align_left"), [this]() { emit alignSelectionRequested(0); });
    alignMenu->addAction(trq("ribbon.btn.align_center_h"), [this]() { emit alignSelectionRequested(1); });
    alignMenu->addAction(trq("ribbon.btn.align_right"), [this]() { emit alignSelectionRequested(2); });
    alignMenu->addSeparator();
    alignMenu->addAction(trq("ribbon.btn.align_top"), [this]() { emit alignSelectionRequested(3); });
    alignMenu->addAction(trq("ribbon.btn.align_center_v"), [this]() { emit alignSelectionRequested(4); });
    alignMenu->addAction(trq("ribbon.btn.align_bottom"), [this]() { emit alignSelectionRequested(5); });
    alignMenu->addSeparator();
    alignMenu->addAction(trq("ribbon.btn.dist_h"), [this]() { emit distributeSelectionRequested(true); });
    alignMenu->addAction(trq("ribbon.btn.dist_v"), [this]() { emit distributeSelectionRequested(false); });
    grpLayout->addDropdownButton(trq("ribbon.btn.align"), "align_horizontal_left", alignMenu);
    grpLayout->addSmallButton(trq("ribbon.btn.auto_fit"), "view_compact", [this]() { emit autoFitClicked(); });
    grpLayout->addSmallButton(trq("ribbon.btn.duplicate"), "content_copy", [this]() { emit duplicateSelectionClicked(); });
    grpLayout->addSmallButton(trq("ribbon.btn.zoom_in"), "zoom_in", [this]() { emit zoomInClicked(); });
    grpLayout->addSmallButton(trq("ribbon.btn.zoom_out"), "zoom_out", [this]() { emit zoomOutClicked(); });
    grpLayout->addSmallButton(trq("ribbon.btn.zoom_reset"), "search", [this]() { emit zoomResetClicked(); });
    tabLayout->addWidget(grpLayout);

    // 3. Calidad y Código
    auto grpQuality = new RibbonGroupWidget(trq("ribbon.group.quality_code"), tabWidget);
    grpQuality->addLargeButton(trq("ribbon.btn.validate_uml"), "check_circle", [this]() { emit validateModelClicked(); });
    grpQuality->addLargeButton(trq("ribbon.btn.generate_code"), "code", [this]() { emit generateCodeClicked(); });
    tabLayout->addWidget(grpQuality);

    tabLayout->addStretch();
    return tabWidget;
}

QWidget* RibbonBarWidget::createPublishTab() {
    auto tabWidget = new QWidget(this);
    auto tabLayout = new QHBoxLayout(tabWidget);
    tabLayout->setContentsMargins(M3Spacing::Medium, M3Spacing::ExtraSmall, M3Spacing::Medium, M3Spacing::ExtraSmall);
    tabLayout->setSpacing(M3Spacing::Small);

    // 1. Entrega rápida
    auto grpQuick = new RibbonGroupWidget(trq("ribbon.group.quick_delivery"), tabWidget);
    grpQuick->addLargeButton(trq("ribbon.btn.copy_image"), "content_copy", [this]() { emit copyImageClicked(); });
    grpQuick->addLargeButton(trq("ribbon.btn.quick_pdf"), "picture_as_pdf", [this]() { emit exportPdfClicked(); });
    grpQuick->addLargeButton(trq("ribbon.btn.export_project"), "file_export", [this]() { emit exportProjectClicked(); });
    tabLayout->addWidget(grpQuick);

    // 2. Imagen y LaTeX
    auto grpImage = new RibbonGroupWidget(trq("ribbon.group.image_latex"), tabWidget);
    grpImage->addLargeButton(trq("ribbon.btn.png"), "photo", [this]() { emit exportPngClicked(); });
    grpImage->addLargeButton(trq("ribbon.btn.svg"), "image", [this]() { emit exportSvgClicked(); });
    grpImage->addLargeButton(trq("ribbon.btn.tikz"), "functions", [this]() { emit exportTikzClicked(); });
    tabLayout->addWidget(grpImage);

    // 3. Texto e Intercambio
    auto grpText = new RibbonGroupWidget(trq("ribbon.group.text_interchange"), tabWidget);
    grpText->addSmallButton(trq("ribbon.btn.plantuml"), "eco", [this]() { emit exportPlantUmlClicked(); });
    grpText->addSmallButton(trq("ribbon.btn.mermaid"), "account_tree", [this]() { emit exportMermaidClicked(); });
    grpText->addSmallButton(trq("ribbon.btn.json"), "data_object", [this]() { emit exportJsonClicked(); });
    grpText->addSmallButton(trq("ribbon.btn.export_xmi"), "upload_file", [this]() { emit exportXmiClicked(); });
    grpText->addSmallButton(trq("ribbon.btn.import_xmi"), "download", [this]() { emit importXmiClicked(); });
    grpText->addSmallButton(trq("ribbon.btn.import_plantuml"), "file_open", [this]() { emit importPlantUmlClicked(); });
    tabLayout->addWidget(grpText);

    tabLayout->addStretch();
    return tabWidget;
}

QWidget* RibbonBarWidget::createTeamTab() {
    auto tabWidget = new QWidget(this);
    auto tabLayout = new QHBoxLayout(tabWidget);
    tabLayout->setContentsMargins(M3Spacing::Medium, M3Spacing::ExtraSmall, M3Spacing::Medium, M3Spacing::ExtraSmall);
    tabLayout->setSpacing(M3Spacing::Small);

    // 1. Colaboración
    auto grpCollab = new RibbonGroupWidget(trq("ribbon.group.collaboration"), tabWidget);
    grpCollab->addLargeButton(trq("ribbon.btn.lan_vpn"), "dns", [this]() { emit serverConnectionClicked(); });
    grpCollab->addLargeButton(trq("ribbon.btn.chat"), "chat", [this]() { emit showChatClicked(); });
    grpCollab->addSmallButton(trq("ribbon.btn.journal"), "book", [this]() { emit showJournalClicked(); });
    grpCollab->addSmallButton(trq("ribbon.btn.discussion"), "forum", [this]() { emit showDiscussClicked(); });
    grpCollab->addSmallButton(trq("ribbon.btn.review"), "rate_review", [this]() { emit showReviewClicked(); });
    tabLayout->addWidget(grpCollab);

    // 2. Planificación
    auto grpPlan = new RibbonGroupWidget(trq("ribbon.group.planning"), tabWidget);
    grpPlan->addLargeButton(trq("ribbon.btn.kanban"), "view_kanban", [this]() { emit showKanbanClicked(); });
    grpPlan->addLargeButton(trq("ribbon.btn.whiteboard"), "draw", [this]() { emit showWhiteboardClicked(); });
    grpPlan->addSmallButton(trq("ribbon.btn.gantt"), "view_timeline", [this]() { emit showGanttClicked(); });
    grpPlan->addSmallButton(trq("ribbon.btn.calendar"), "calendar_month", [this]() { emit showCalendarClicked(); });
    tabLayout->addWidget(grpPlan);

    tabLayout->addStretch();
    return tabWidget;
}

QWidget* RibbonBarWidget::createToolsTab() {
    auto tabWidget = new QWidget(this);
    auto tabLayout = new QHBoxLayout(tabWidget);
    tabLayout->setContentsMargins(M3Spacing::Medium, M3Spacing::ExtraSmall, M3Spacing::Medium, M3Spacing::ExtraSmall);
    tabLayout->setSpacing(M3Spacing::Small);

    // 1. Análisis
    auto grpAnalysis = new RibbonGroupWidget(trq("ribbon.group.analysis"), tabWidget);
    grpAnalysis->addLargeButton(trq("ribbon.btn.traceability"), "explore", [this]() { emit showTraceabilityClicked(); });
    grpAnalysis->addLargeButton(trq("ribbon.btn.matrix"), "grid_on", [this]() { emit showRelationshipMatrixClicked(); });
    grpAnalysis->addLargeButton(trq("ribbon.btn.specifications"), "article", [this]() { emit showSpecificationClicked(); });
    tabLayout->addWidget(grpAnalysis);

    // 2. Simulación
    auto grpSim = new RibbonGroupWidget(trq("ribbon.group.simulation"), tabWidget);
    grpSim->addLargeButton(trq("ribbon.btn.simulate"), "play_arrow", [this]() { emit simulationStartClicked(); });
    grpSim->addSmallButton(trq("ribbon.btn.step"), "skip_next", [this]() { emit simulationStepClicked(); });
    grpSim->addSmallButton(trq("ribbon.btn.pause"), "pause", [this]() { emit simulationPauseClicked(); });
    grpSim->addSmallButton(trq("ribbon.btn.stop"), "stop", [this]() { emit simulationStopClicked(); });
    tabLayout->addWidget(grpSim);

    // 3. Utilidades
    auto grpUtils = new RibbonGroupWidget(trq("ribbon.group.utilities"), tabWidget);
    grpUtils->addLargeButton(trq("ribbon.btn.migrate_eap"), "swap_horiz", [this]() { emit migrateEapClicked(); });
    grpUtils->addLargeButton(trq("ribbon.btn.sql_console"), "database", [this]() { emit showSqlConsoleClicked(); });
    grpUtils->addSmallButton(trq("ribbon.btn.check_updates"), "system_update", [this]() { emit checkUpdatesClicked(); });
    grpUtils->addSmallButton(trq("ribbon.btn.about"), "help", [this]() { emit helpClicked(); });
    tabLayout->addWidget(grpUtils);

    tabLayout->addStretch();
    return tabWidget;
}

} // namespace ea::gui
