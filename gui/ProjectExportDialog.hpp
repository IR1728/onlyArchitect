#pragma once
// Asks how to export the whole project into one file: format and destination file.
#include <QDialog>
#include "ProjectExport.hpp"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace ea::gui {

class ProjectExportDialog : public QDialog {
    Q_OBJECT
public:
    ProjectExportDialog(Repository& repo, QWidget* parent = nullptr);
    ProjectExportOptions options() const;

private:
    void formatChanged(); // the file keeps its name and takes the format's extension
    void refresh();       // Exportar only with diagrams to export and a file

    QComboBox* m_format{nullptr};
    QLineEdit* m_file{nullptr};
    QCheckBox* m_pngFolderCheck{nullptr};
    QLabel* m_summary{nullptr};
    QPushButton* m_exportBtn{nullptr};
    int m_diagramCount{0};
};

} // namespace ea::gui
