#include "MultiplicityCombo.hpp"
#include <QLineEdit>
#include "ea/validation/ConnectionRules.hpp"

namespace ea::gui {

namespace {
QString fromView(std::string_view text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }
} // namespace

QComboBox* createMultiplicityCombo(QWidget* parent, const QString& current) {
    auto* combo = new QComboBox(parent);
    combo->setEditable(true);
    combo->setInsertPolicy(QComboBox::NoInsert);
    for (const auto& preset : ea::validation::multiplicity_presets()) {
        const QString value = fromView(preset.value);
        combo->addItem(QStringLiteral("%1  —  %2").arg(value, fromView(preset.meaning)), value);
    }
    combo->lineEdit()->setPlaceholderText(QStringLiteral("Sin especificar · o escribe n..m (ej. 2..5)"));
    combo->setEditText(current);
    QObject::connect(combo, &QComboBox::activated, combo,
                     [combo](int index) { combo->setEditText(combo->itemData(index).toString()); });
    return combo;
}

QWidget* MultiplicityDelegate::createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex&) const {
    return createMultiplicityCombo(parent);
}

void MultiplicityDelegate::setEditorData(QWidget* editor, const QModelIndex& index) const {
    if (auto* combo = qobject_cast<QComboBox*>(editor)) combo->setEditText(index.data(Qt::EditRole).toString());
}

void MultiplicityDelegate::setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const {
    if (auto* combo = qobject_cast<QComboBox*>(editor)) model->setData(index, combo->currentText().trimmed(), Qt::EditRole);
}

} // namespace ea::gui
