#pragma once

#include <QWidget>
#include <QString>
#include <vector>

class QLabel;
class QPushButton;
class QVBoxLayout;

namespace ea::gui {

class StartPageWidget : public QWidget {
    Q_OBJECT
public:
    explicit StartPageWidget(QWidget* parent = nullptr);

    void refreshRecentProjects();
    static void addRecentProject(const QString& path);

signals:
    void openProjectRequested(const QString& path);
    void openFileBrowseRequested();
    void newProjectRequested();
    void templatesCatalogRequested();
    void manageProjectsRequested();
    void serverConnectionRequested();

private:
    void setupUi();
    void rebuildActions();
    QWidget* createActionLink(const QString& title, const QString& symbol, const std::function<void()>& onClick);

    QLabel* m_subtitleLabel{nullptr};
    QLabel* m_startHeader{nullptr};
    QLabel* m_recentHeader{nullptr};
    QLabel* m_pinnedHeader{nullptr};
    QVBoxLayout* m_actionsLayout{nullptr};
    QVBoxLayout* m_recentsLayout{nullptr};
    QVBoxLayout* m_pinnedLayout{nullptr};
};

} // namespace ea::gui
