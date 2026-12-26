#pragma once

#include <QWidget>
#include "ea/repository/Repository.hpp"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTextBrowser;
class QTreeWidget;

namespace ea::gui {

// Clean, honest UML Templates Catalog (replaces the old fake EA Model Builder chrome)
class ModelBuilderWidget : public QWidget {
    Q_OBJECT
public:
    explicit ModelBuilderWidget(ea::Repository& repo, QWidget* parent = nullptr);

    void refreshPackages();

signals:
    void modelCreated(int newPackageId, int newDiagramId);

private slots:
    void onItemSelectionChanged();
    void onCreateModelClicked();
    void onFilterChanged(const QString& text);

private:
    void setupUi();
    void populateTemplatesTree();
    void populatePackageCombo(const ea::Package& pkg, int depth);
    QString selectedPatternId() const;

    ea::Repository& m_repo;

    QComboBox* m_packageCombo{nullptr};
    QLineEdit* m_nameEdit{nullptr};
    QPushButton* m_createBtn{nullptr};
    QLineEdit* m_filterEdit{nullptr};
    QTreeWidget* m_tree{nullptr};
    QTextBrowser* m_previewBrowser{nullptr};
    QLabel* m_titleLbl{nullptr};
    QLabel* m_subLbl{nullptr};
    QLabel* m_pkgLbl{nullptr};
    QLabel* m_nameLbl{nullptr};
};

} // namespace ea::gui
