#pragma once
// Editable multiplicity field shared by the relationship dialog (association ends) and the
// attributes table: the list shows each standard multiplicity with its meaning, the field keeps
// only the value ("0..1"), and any other n..m can still be typed.
#include <QComboBox>
#include <QStyledItemDelegate>

namespace ea::gui {

QComboBox* createMultiplicityCombo(QWidget* parent, const QString& current = QString());

// Table column editor that uses createMultiplicityCombo
class MultiplicityDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void setEditorData(QWidget* editor, const QModelIndex& index) const override;
    void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override;
};

} // namespace ea::gui
