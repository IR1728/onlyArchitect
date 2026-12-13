#pragma once

#include <QComboBox>
#include <QDialog>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QLineEdit>
#include <QTextEdit>
#include <memory>
#include "ea/model/Connector.hpp"
#include "ea/repository/Repository.hpp"

class EditConnectorDialog : public QDialog {
    Q_OBJECT
public:
    EditConnectorDialog(std::shared_ptr<ea::Connector> conn, ea::Repository& repo, QWidget* parent = nullptr);

    bool isModified() const { return m_modified; }

    // Collects callable method signatures from target element, its classifier, and matching classes in the model
    static QStringList operationsForTarget(ea::Repository& repo, int targetId);

private slots:
    void onSave();

private:
    // Shows the association ends only for association kinds, labels the whole of a composition /
    // aggregation, explains each multiplicity and blocks saving an invalid one
    void refreshEnds();

private:
    std::shared_ptr<ea::Connector> m_conn;
    ea::Repository& m_repo;
    bool m_isMessage{false};
    bool m_modified{false};

    // Shared / Message fields
    QComboBox* m_nameCombo{nullptr};      // Editable combo: offers target class operations for Sequence Messages
    QComboBox* m_messageSortCombo{nullptr};
    QComboBox* m_typeCombo{nullptr};
    QComboBox* m_stereotypeCombo{nullptr};
    QComboBox* m_directionCombo{nullptr};

    // Domain / Relationship end fields (Roles & Multiplicities)
    QLineEdit* m_sourceRoleEdit{nullptr};
    QComboBox* m_sourceMultCombo{nullptr};
    QLineEdit* m_targetRoleEdit{nullptr};
    QComboBox* m_targetMultCombo{nullptr};
    QWidget* m_endsBox{nullptr};
    QGroupBox* m_sourceGroup{nullptr};
    QGroupBox* m_targetGroup{nullptr};
    QLabel* m_sourceMultHint{nullptr};
    QLabel* m_targetMultHint{nullptr};
    QPushButton* m_saveBtn{nullptr};

    QTextEdit* m_notesEdit{nullptr};
};
