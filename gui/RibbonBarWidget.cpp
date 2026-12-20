#include "RibbonBarWidget.hpp"
#include <QMenu>
#include <QActionGroup>
#include "DarkTheme.hpp"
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

    QStringList tabs = {
        "Inicio", "Diagramar", "Exportar", "Equipo", "Herramientas"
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
    m_userLabel = new QLabel("Local", headerWidget);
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
        m_themeButton->setToolTip(light ? tr("Cambiar a modo oscuro (Ctrl+Shift+T)") : tr("Cambiar a modo claro (Ctrl+Shift+T)"));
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
    auto grpProject = new RibbonGroupWidget("Proyecto", tabWidget);
    grpProject->addLargeButton("Abrir", "folder_open", [this]() { emit openFileClicked(); });
    grpProject->addLargeButton("Nuevo", "note_add", [this]() { emit newFileClicked(); });
    grpProject->addLargeButton("Guardar", "save", [this]() { emit saveFileClicked(); });
    grpProject->addSmallButton("Inicio", "home", [this]() { emit showStartPageClicked(); });
    grpProject->addSmallButton("Nuevo Diagrama", "schema", [this]() { emit newDiagramClicked(); });
    grpProject->addSmallButton("Plantillas", "auto_awesome", [this]() { emit showModelBuilderClicked(); });
    tabLayout->addWidget(grpProject);

    // 2. Edición rápida
    auto grpEdit = new RibbonGroupWidget("Edición", tabWidget);
    grpEdit->addLargeButton("Deshacer", "undo", [this]() { emit undoClicked(); });
    grpEdit->addLargeButton("Rehacer", "redo", [this]() { emit redoClicked(); });
    grpEdit->addSmallButton("Copiar imagen", "content_copy", [this]() { emit copyImageClicked(); });
    grpEdit->addSmallButton("Buscar en proyecto", "search", [this]() { emit showSearchClicked(); });
    tabLayout->addWidget(grpEdit);

    // 3. Ventanas y paneles
    auto grpWindows = new RibbonGroupWidget("Ventanas", tabWidget);
    grpWindows->addLargeButton("Diseño", "dashboard", [this]() { emit windowSelectorRequested(0); });
    grpWindows->addSmallButton("Propiedades", "description", [this]() { emit windowSelectorRequested(1); });
    grpWindows->addSmallButton("Herramientas", "home_repair_service", [this]() { emit showToolboxClicked(); });
    m_workspaceMenu = new QMenu(this);
    grpWindows->addDropdownButton("Espacio de trabajo", "grid_view", m_workspaceMenu);
    tabLayout->addWidget(grpWindows);

    // 4. Vista
    auto grpAppearance = new RibbonGroupWidget("Vista", tabWidget);
    grpAppearance->addSmallButton("Pantalla completa", "fullscreen", [this]() { emit fullScreenClicked(); });
    grpAppearance->addSmallButton("Color de acento", "palette", [this]() { emit visualStyleClicked(); });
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
    auto grpElement = new RibbonGroupWidget("Elementos", tabWidget);
    grpElement->addLargeButton("Conectar", "link", [this]() { emit connectClicked(); });
    grpElement->addSmallButton("Clase", "view_agenda", [this]() { emit addClassClicked(); });
    grpElement->addSmallButton("Interfaz", "radio_button_unchecked", [this]() { emit addInterfaceClicked(); });
    grpElement->addSmallButton("Componente", "extension", [this]() { emit addComponentClicked(); });
    grpElement->addSmallButton("Nota", "sticky_note_2", [this]() { emit addNoteClicked(); });
    grpElement->addSmallButton("Nuevo Diagrama", "schema", [this]() { emit newDiagramClicked(); });
    grpElement->addSmallButton("Plantillas", "auto_awesome", [this]() { emit showModelBuilderClicked(); });
    tabLayout->addWidget(grpElement);

    // 2. Acomodo y Vista
    auto grpLayout = new RibbonGroupWidget("Acomodo y Vista", tabWidget);
    grpLayout->addLargeButton("Auto-Layout", "auto_awesome", [this]() { emit autoLayoutClicked(); });
    grpLayout->addLargeButton("Ajustar vista", "fit_screen", [this]() { emit fitDiagramClicked(); });
    auto* alignMenu = new QMenu(this);
    alignMenu->addAction("Alinear a la izquierda", [this]() { emit alignSelectionRequested(0); });
    alignMenu->addAction("Centrar horizontalmente", [this]() { emit alignSelectionRequested(1); });
    alignMenu->addAction("Alinear a la derecha", [this]() { emit alignSelectionRequested(2); });
    alignMenu->addSeparator();
    alignMenu->addAction("Alinear arriba", [this]() { emit alignSelectionRequested(3); });
    alignMenu->addAction("Centrar verticalmente", [this]() { emit alignSelectionRequested(4); });
    alignMenu->addAction("Alinear abajo", [this]() { emit alignSelectionRequested(5); });
    alignMenu->addSeparator();
    alignMenu->addAction("Distribuir horizontalmente", [this]() { emit distributeSelectionRequested(true); });
    alignMenu->addAction("Distribuir verticalmente", [this]() { emit distributeSelectionRequested(false); });
    grpLayout->addDropdownButton("Alinear", "align_horizontal_left", alignMenu);
    grpLayout->addSmallButton("Auto-ajustar cajas", "view_compact", [this]() { emit autoFitClicked(); });
    grpLayout->addSmallButton("Duplicar", "content_copy", [this]() { emit duplicateSelectionClicked(); });
    grpLayout->addSmallButton("Zoom +", "zoom_in", [this]() { emit zoomInClicked(); });
    grpLayout->addSmallButton("Zoom −", "zoom_out", [this]() { emit zoomOutClicked(); });
    grpLayout->addSmallButton("Zoom 100%", "search", [this]() { emit zoomResetClicked(); });
    tabLayout->addWidget(grpLayout);

    // 3. Calidad y Código
    auto grpQuality = new RibbonGroupWidget("Calidad y Código", tabWidget);
    grpQuality->addLargeButton("Validar UML", "check_circle", [this]() { emit validateModelClicked(); });
    grpQuality->addLargeButton("Generar código", "code", [this]() { emit generateCodeClicked(); });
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
    auto grpQuick = new RibbonGroupWidget("Entrega rápida", tabWidget);
    grpQuick->addLargeButton("Copiar imagen", "content_copy", [this]() { emit copyImageClicked(); });
    grpQuick->addLargeButton("PDF rápido", "picture_as_pdf", [this]() { emit exportPdfClicked(); });
    grpQuick->addLargeButton("Exportar proyecto", "file_export", [this]() { emit exportProjectClicked(); });
    tabLayout->addWidget(grpQuick);

    // 2. Imagen y LaTeX
    auto grpImage = new RibbonGroupWidget("Imagen y LaTeX", tabWidget);
    grpImage->addLargeButton("PNG", "photo", [this]() { emit exportPngClicked(); });
    grpImage->addLargeButton("SVG", "image", [this]() { emit exportSvgClicked(); });
    grpImage->addLargeButton("TikZ (LaTeX)", "functions", [this]() { emit exportTikzClicked(); });
    tabLayout->addWidget(grpImage);

    // 3. Texto e Intercambio
    auto grpText = new RibbonGroupWidget("Texto e Intercambio", tabWidget);
    grpText->addSmallButton("PlantUML", "eco", [this]() { emit exportPlantUmlClicked(); });
    grpText->addSmallButton("Mermaid", "account_tree", [this]() { emit exportMermaidClicked(); });
    grpText->addSmallButton("JSON", "data_object", [this]() { emit exportJsonClicked(); });
    grpText->addSmallButton("Exportar XMI", "upload_file", [this]() { emit exportXmiClicked(); });
    grpText->addSmallButton("Importar XMI", "download", [this]() { emit importXmiClicked(); });
    grpText->addSmallButton("Importar PlantUML", "file_open", [this]() { emit importPlantUmlClicked(); });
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
    auto grpCollab = new RibbonGroupWidget("Colaboración", tabWidget);
    grpCollab->addLargeButton("LAN / VPN", "dns", [this]() { emit serverConnectionClicked(); });
    grpCollab->addLargeButton("Chat", "chat", [this]() { emit showChatClicked(); });
    grpCollab->addSmallButton("Bitácora", "book", [this]() { emit showJournalClicked(); });
    grpCollab->addSmallButton("Discusión", "forum", [this]() { emit showDiscussClicked(); });
    grpCollab->addSmallButton("Revisión", "rate_review", [this]() { emit showReviewClicked(); });
    tabLayout->addWidget(grpCollab);

    // 2. Planificación
    auto grpPlan = new RibbonGroupWidget("Planificación", tabWidget);
    grpPlan->addLargeButton("Kanban", "view_kanban", [this]() { emit showKanbanClicked(); });
    grpPlan->addLargeButton("Pizarra", "draw", [this]() { emit showWhiteboardClicked(); });
    grpPlan->addSmallButton("Gantt", "view_timeline", [this]() { emit showGanttClicked(); });
    grpPlan->addSmallButton("Calendario", "calendar_month", [this]() { emit showCalendarClicked(); });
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
    auto grpAnalysis = new RibbonGroupWidget("Análisis", tabWidget);
    grpAnalysis->addLargeButton("Trazabilidad", "explore", [this]() { emit showTraceabilityClicked(); });
    grpAnalysis->addLargeButton("Matriz", "grid_on", [this]() { emit showRelationshipMatrixClicked(); });
    grpAnalysis->addLargeButton("Especificaciones", "article", [this]() { emit showSpecificationClicked(); });
    tabLayout->addWidget(grpAnalysis);

    // 2. Simulación
    auto grpSim = new RibbonGroupWidget("Simulación", tabWidget);
    grpSim->addLargeButton("Simular", "play_arrow", [this]() { emit simulationStartClicked(); });
    grpSim->addSmallButton("Paso", "skip_next", [this]() { emit simulationStepClicked(); });
    grpSim->addSmallButton("Pausar", "pause", [this]() { emit simulationPauseClicked(); });
    grpSim->addSmallButton("Detener", "stop", [this]() { emit simulationStopClicked(); });
    tabLayout->addWidget(grpSim);

    // 3. Utilidades
    auto grpUtils = new RibbonGroupWidget("Utilidades", tabWidget);
    grpUtils->addLargeButton("Migrar .eap/.eapx", "swap_horiz", [this]() { emit migrateEapClicked(); });
    grpUtils->addLargeButton("Consola SQL", "database", [this]() { emit showSqlConsoleClicked(); });
    grpUtils->addSmallButton("Buscar actualizaciones", "system_update", [this]() { emit checkUpdatesClicked(); });
    grpUtils->addSmallButton("Acerca de", "help", [this]() { emit helpClicked(); });
    tabLayout->addWidget(grpUtils);

    tabLayout->addStretch();
    return tabWidget;
}

} // namespace ea::gui
