#pragma once

#include "ThemeManager.hpp"

#include <QWidget>
#include <QTabBar>
#include <QToolButton>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QStackedWidget>
#include <QLabel>
#include <QMenu>

namespace ea::gui {

class RibbonGroupWidget : public QWidget {
    Q_OBJECT
public:
    explicit RibbonGroupWidget(const QString& title, QWidget* parent = nullptr);

    void addLargeButton(const QString& text, const QString& symbol, const std::function<void()>& onClick = nullptr);
    void addSmallButton(const QString& text, const QString& symbol, const std::function<void()>& onClick = nullptr);
    void addDropdownButton(const QString& text, const QString& symbol, QMenu* menu = nullptr);

private:
    static constexpr int SmallButtonsPerColumn = 3;
    QVBoxLayout* smallButtonColumn();

    QVBoxLayout* m_mainLayout{nullptr};
    QHBoxLayout* m_contentLayout{nullptr};
    QVBoxLayout* m_smallButtonsLayout{nullptr};
    QLabel* m_titleLabel{nullptr};
};

class RibbonBarWidget : public QWidget {
    Q_OBJECT
public:
    enum TabIndex {
        TabStart = 0,
        TabDesign = 1,
        TabPublish = 2,
        TabTeam = 3,
        TabTools = 4,
        // Backward-compatible aliases
        TabLayout = TabDesign,
        TabDevelop = TabDesign,
        TabSimulate = TabTools,
        TabSettings = TabTools
    };

    explicit RibbonBarWidget(QWidget* parent = nullptr);
    int currentTab() const;
    QMenu* workspaceMenu() const { return m_workspaceMenu; }
    void setConnectedUser(const QString& username);

signals:
    void openFileClicked();
    void newFileClicked();
    void saveFileClicked();
    void showStartPageClicked();
    void serverConnectionClicked();
    void showWhiteboardClicked();
    void showChatClicked();
    void showJournalClicked();
    void showDiscussClicked();
    void showReviewClicked();
    void showKanbanClicked();
    void showGanttClicked();
    void showCalendarClicked();
    void showSqlConsoleClicked();
    void visualStyleClicked();
    void themeModeRequested(ea::gui::ThemeMode mode);
    void themeToggleRequested();
    void fullScreenClicked();
    void checkUpdatesClicked();
    void helpClicked();
    void showModelBuilderClicked();
    void windowSelectorRequested(int selector);
    void perspectiveChanged(const QString& perspective);

    void showSearchClicked();
    void showTraceabilityClicked();
    void showRelationshipMatrixClicked();
    void showSpecificationClicked();
    void showToolboxClicked();

    void addClassClicked();
    void addInterfaceClicked();
    void addComponentClicked();
    void addNoteClicked();
    void connectClicked();

    void newDiagramClicked();
    void validateModelClicked();
    void undoClicked();
    void redoClicked();

    void zoomInClicked();
    void zoomOutClicked();
    void zoomResetClicked();
    void fitDiagramClicked();
    void autoLayoutClicked();

    void generateCodeClicked();

    void simulationStartClicked();
    void simulationStepClicked();
    void simulationPauseClicked();
    void simulationStopClicked();

    void exportSvgClicked();
    void exportPngClicked();
    void exportPdfClicked();
    void copyImageClicked();
    void exportTikzClicked();
    void exportMermaidClicked();
    void exportPlantUmlClicked();
    void importPlantUmlClicked();
    void exportJsonClicked();
    void exportXmiClicked();
    void exportProjectClicked(); // every diagram of the project, one file each
    void importXmiClicked();
    void autoFitClicked();
    void duplicateSelectionClicked();
    void alignSelectionRequested(int mode);
    void distributeSelectionRequested(bool horizontal);
    void migrateEapClicked();

public slots:
    void setCurrentTab(int index);

private:
    void setupUi();
    QWidget* createInicioTab();
    QWidget* createDesignTab();
    QWidget* createPublishTab();
    QWidget* createTeamTab();
    QWidget* createToolsTab();

    QTabBar* m_ribbonTabBar{nullptr};
    QStackedWidget* m_ribbonStack{nullptr};
    QLabel* m_perspectivesLabel{nullptr};
    QLabel* m_userLabel{nullptr};
    QMenu* m_workspaceMenu{nullptr};
    QMenu* m_themeMenu{nullptr};
    QMenu* m_langMenu{nullptr};
    QToolButton* m_themeButton{nullptr};
    QToolButton* m_langButton{nullptr};
    void buildThemeMenu();
    void buildLanguageMenu();
    void syncThemeControls(); // icon, tooltip and checked mode follow ThemeManager
    void syncLanguageControls();
    void retranslateUi();
};

} // namespace ea::gui
