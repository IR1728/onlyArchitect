#include "EditConnectorDialog.hpp"
#include "DarkTheme.hpp"
#include "M3Icons.hpp"
#include "MultiplicityCombo.hpp"
#include "ea/diagram/SequenceModel.hpp"
#include "ea/editor/FeatureText.hpp"
#include "ea/validation/ConnectionRules.hpp"
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <functional>

namespace {

const QStringList kDirections = {
    "Unspecified",
    "Source -> Destination",
    "Destination -> Source",
    "Bi-Directional"
};
const QStringList kStereotypes = {"", "include", "extend", "uses", "create", "destroy", "deploy", "manifest", "import"};

QString elementLabel(ea::Repository& repo, int id) {
    if (auto e = repo.GetElementByID(id)) {
        return QString("%1 (%2)").arg(QString::fromStdString(e->GetName()), QString::fromStdString(to_string(e->GetType())));
    }
    return QString("#%1").arg(id);
}

} // namespace

QStringList EditConnectorDialog::operationsForTarget(ea::Repository& repo, int targetId) {
    QStringList ops;
    auto target = repo.GetElementByID(targetId);
    if (!target) return ops;

    auto collect = [&](const ea::Element& elem) {
        for (size_t i = 0; i < elem.GetMethods().size(); ++i) {
            if (auto m = elem.GetMethods()[i]) {
                const QString params = QString::fromStdString(ea::editor::format_parameters(m->GetParameters()));
                QString sig = QString("%1(%2)").arg(QString::fromStdString(m->GetName()), params);
                if (!m->GetReturnType().empty() && m->GetReturnType() != "void") {
                    sig += QString(" : %1").arg(QString::fromStdString(m->GetReturnType()));
                }
                if (!ops.contains(sig)) ops.append(sig);
            }
        }
    };

    collect(*target);
    if (target->GetClassifierID() > 0) {
        if (auto cls = repo.GetElementByID(target->GetClassifierID())) collect(*cls);
    }

    // Also match Classes/Interfaces/Components in the model by lifeline name or ":ClassifierName" suffix
    const QString rawName = QString::fromStdString(target->GetName()).trimmed();
    QStringList candidateNames;
    if (!rawName.isEmpty()) candidateNames.append(rawName);
    const int colonIdx = rawName.indexOf(':');
    if (colonIdx >= 0) {
        const QString clsName = rawName.mid(colonIdx + 1).trimmed();
        if (!clsName.isEmpty() && !candidateNames.contains(clsName, Qt::CaseInsensitive)) {
            candidateNames.append(clsName);
        }
    }

    std::function<void(const ea::Package&)> scanPkg = [&](const ea::Package& pkg) {
        for (size_t i = 0; i < pkg.GetElements().size(); ++i) {
            auto e = pkg.GetElements().GetAt(static_cast<short>(i));
            if (!e || e->GetElementID() == targetId) continue;
            const auto t = e->GetType();
            if (t != ea::ObjectType::Class && t != ea::ObjectType::Interface &&
                t != ea::ObjectType::Component && t != ea::ObjectType::Object) continue;
            const QString en = QString::fromStdString(e->GetName()).trimmed();
            for (const QString& cand : candidateNames) {
                if (en.compare(cand, Qt::CaseInsensitive) == 0) {
                    collect(*e);
                    break;
                }
            }
        }
        for (size_t i = 0; i < pkg.GetPackages().size(); ++i) {
            if (auto sub = pkg.GetPackages().GetAt(static_cast<short>(i))) scanPkg(*sub);
        }
    };
    for (size_t i = 0; i < repo.GetModels().size(); ++i) {
        if (auto m = repo.GetModels().GetAt(static_cast<short>(i))) scanPkg(*m);
    }
    return ops;
}

EditConnectorDialog::EditConnectorDialog(std::shared_ptr<ea::Connector> conn, ea::Repository& repo, QWidget* parent)
    : QDialog(parent), m_conn(std::move(conn)), m_repo(repo) {
    m_isMessage = m_conn && m_conn->GetType() == ea::ConnectorType::Message;
    setWindowTitle(m_isMessage ? "Editar Mensaje de Secuencia" : "Editar Relación / Conector UML");
    resize(500, m_isMessage ? 360 : 500);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(10);

    if (m_conn) {
        const QString srcName = elementLabel(m_repo, m_conn->GetClientID());
        const QString dstName = elementLabel(m_repo, m_conn->GetSupplierID());
        auto* banner = new QLabel(QString("<b>%1</b>  →  <b>%2</b>").arg(srcName.toHtmlEscaped(), dstName.toHtmlEscaped()), this);
        banner->setWordWrap(true);
        ea::gui::setThemedStyleSheet(banner, "background-color: @surfaceContainer; color: @primary; padding: 8px 12px; border-radius: 8px; font-size: 12px;");
        root->addWidget(banner);
    }

    auto* form = new QFormLayout();
    form->setSpacing(8);

    m_nameCombo = new QComboBox(this);
    m_nameCombo->setEditable(true);
    if (m_conn && m_isMessage) {
        const QStringList targetOps = operationsForTarget(m_repo, m_conn->GetSupplierID());
        for (const QString& sig : targetOps) m_nameCombo->addItem(sig);
    }
    m_nameCombo->setEditText(m_conn ? QString::fromStdString(m_conn->GetName()) : QString());
    m_nameCombo->lineEdit()->setPlaceholderText(m_isMessage ? "Ej. autenticar(usuario, clave) o elige una operación..."
                                                            : "Ej. contiene, gestiona, [condición]...");
    form->addRow(m_isMessage ? "Mensaje / Operación:" : "Nombre / Etiqueta:", m_nameCombo);

    if (m_isMessage) {
        m_messageSortCombo = new QComboBox(this);
        m_messageSortCombo->addItem("Síncrono (llamada)", static_cast<int>(ea::sequence::MessageSort::Synchronous));
        m_messageSortCombo->addItem("Asíncrono", static_cast<int>(ea::sequence::MessageSort::Asynchronous));
        m_messageSortCombo->addItem("Respuesta (Reply)", static_cast<int>(ea::sequence::MessageSort::Reply));
        m_messageSortCombo->addItem("Crear instancia («create»)", static_cast<int>(ea::sequence::MessageSort::Create));
        m_messageSortCombo->addItem("Destruir instancia («destroy»)", static_cast<int>(ea::sequence::MessageSort::Delete));
        if (m_conn) {
            const int sortVal = static_cast<int>(ea::sequence::message_sort(*m_conn));
            const int idx = m_messageSortCombo->findData(sortVal);
            if (idx >= 0) m_messageSortCombo->setCurrentIndex(idx);
        }
        form->addRow("Tipo de mensaje:", m_messageSortCombo);
    } else {
        m_typeCombo = new QComboBox(this);
        const QStringList types = {
            "Association", "Aggregation", "Composition", "Generalization",
            "Realization", "Dependency", "UseCase", "ControlFlow",
            "ObjectFlow", "StateFlow", "Assembly", "Delegate", "NoteLink"
        };
        m_typeCombo->addItems(types);
        if (m_conn) {
            const QString cur = QString::fromStdString(to_string(m_conn->GetType()));
            if (m_typeCombo->findText(cur) < 0 && !cur.isEmpty()) m_typeCombo->addItem(cur);
            m_typeCombo->setCurrentText(cur);
        }
        form->addRow("Tipo UML:", m_typeCombo);

        m_stereotypeCombo = new QComboBox(this);
        m_stereotypeCombo->setEditable(true);
        m_stereotypeCombo->addItems(kStereotypes);
        if (m_conn) m_stereotypeCombo->setEditText(QString::fromStdString(m_conn->GetStereotype()));
        m_stereotypeCombo->lineEdit()->setPlaceholderText("Ej. include, extend, uses...");
        form->addRow("Estereotipo («...»):", m_stereotypeCombo);

        m_directionCombo = new QComboBox(this);
        m_directionCombo->addItems(kDirections);
        if (m_conn && !m_conn->GetDirection().empty()) {
            const QString dir = QString::fromStdString(m_conn->GetDirection());
            if (m_directionCombo->findText(dir) < 0) m_directionCombo->addItem(dir);
            m_directionCombo->setCurrentText(dir);
        }
        form->addRow("Navegabilidad:", m_directionCombo);
    }

    root->addLayout(form);

    // Source & Target Roles + Multiplicities: association ends of class / domain model diagrams
    if (!m_isMessage) {
        m_endsBox = new QWidget(this);
        auto* endsRow = new QHBoxLayout(m_endsBox);
        endsRow->setContentsMargins(0, 0, 0, 0);
        endsRow->setSpacing(10);

        auto addEnd = [&](QGroupBox*& group, QLineEdit*& roleEdit, QComboBox*& multCombo, QLabel*& hint,
                          const std::string& role, const std::string& mult, const QString& rolePlaceholder) {
            group = new QGroupBox(m_endsBox);
            auto* endForm = new QFormLayout(group);
            roleEdit = new QLineEdit(QString::fromStdString(role), group);
            roleEdit->setPlaceholderText(rolePlaceholder);
            multCombo = ea::gui::createMultiplicityCombo(group, QString::fromStdString(mult));
            hint = new QLabel(group);
            hint->setWordWrap(true);
            endForm->addRow("Rol:", roleEdit);
            endForm->addRow("Multiplicidad:", multCombo);
            endForm->addRow(QString(), hint);
            endsRow->addWidget(group, 1);
            connect(multCombo, &QComboBox::editTextChanged, this, &EditConnectorDialog::refreshEnds);
        };
        addEnd(m_sourceGroup, m_sourceRoleEdit, m_sourceMultCombo, m_sourceMultHint,
               m_conn ? m_conn->GetClientRole() : std::string(), m_conn ? m_conn->GetClientMultiplicity() : std::string(),
               "Ej. pedido");
        addEnd(m_targetGroup, m_targetRoleEdit, m_targetMultCombo, m_targetMultHint,
               m_conn ? m_conn->GetSupplierRole() : std::string(), m_conn ? m_conn->GetSupplierMultiplicity() : std::string(),
               "Ej. items");
        root->addWidget(m_endsBox);
        if (m_typeCombo) connect(m_typeCombo, &QComboBox::currentTextChanged, this, &EditConnectorDialog::refreshEnds);
    }

    auto* notesLabel = new QLabel(m_isMessage ? "Guarda / Notas del mensaje:" : "Notas / Condición de extensión:", this);
    ea::gui::setThemedStyleSheet(notesLabel, "color: @onSurfaceVariant; font-size: 11.5px; font-weight: 600;");
    root->addWidget(notesLabel);

    m_notesEdit = new QTextEdit(this);
    m_notesEdit->setMaximumHeight(82);
    if (m_conn) m_notesEdit->setPlainText(QString::fromStdString(m_conn->GetNotes()));
    root->addWidget(m_notesEdit);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto* cancelBtn = new QPushButton("Cancelar", this);
    cancelBtn->setAutoDefault(false);
    cancelBtn->setDefault(false);
    m_saveBtn = new QPushButton("Guardar cambios", this);
    m_saveBtn->setAutoDefault(true);
    m_saveBtn->setDefault(true);
    ea::gui::M3Icons::decorate(m_saveBtn, "save", 16);
    ea::gui::setThemedStyleSheet(m_saveBtn, "QPushButton { background-color: @primaryStrong; color: white; font-weight: bold; padding: 7px 16px; border-radius: 12px; }"
                                            "QPushButton:disabled { background-color: @surfaceContainer; color: @onSurfaceMuted; }");
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(m_saveBtn);
    root->addLayout(btnRow);

    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_saveBtn, &QPushButton::clicked, this, &EditConnectorDialog::onSave);
    refreshEnds();
    connect(m_nameCombo->lineEdit(), &QLineEdit::returnPressed, this, &EditConnectorDialog::onSave);
    m_nameCombo->lineEdit()->setFocus();
    m_nameCombo->lineEdit()->selectAll();
}

void EditConnectorDialog::refreshEnds() {
    if (!m_endsBox) return;
    const auto type = m_typeCombo ? ea::connector_type_from_string(m_typeCombo->currentText().toStdString())
                                  : ea::ConnectorType::Association;
    const bool hasEnds = ea::validation::has_end_multiplicity(type);
    m_endsBox->setVisible(hasEnds);

    const bool whole = type == ea::ConnectorType::Composition || type == ea::ConnectorType::Aggregation;
    const QString diamond = type == ea::ConnectorType::Composition ? "◆" : "◇";
    m_sourceGroup->setTitle(whole ? QString("Origen · el todo %1").arg(diamond) : QString("Extremo Origen (Client)"));
    m_targetGroup->setTitle(whole ? QString("Destino · la parte") : QString("Extremo Destino (Supplier)"));

    bool valid = true;
    auto explain = [&](QComboBox* combo, QLabel* hint, bool compositeWhole) {
        const std::string text = combo->currentText().trimmed().toStdString();
        if (const auto verdict = ea::validation::check_multiplicity(text); !verdict) {
            valid = false;
            hint->setText(QString::fromStdString(verdict.reason));
            ea::gui::setThemedStyleSheet(hint, "color: @error; font-size: 11px;");
        } else if (const auto composite = ea::validation::check_composite_end(text); compositeWhole && !composite) {
            hint->setText(QString::fromStdString(composite.reason)); // UML rule, but saving is still allowed
            ea::gui::setThemedStyleSheet(hint, "color: @warning; font-size: 11px;");
        } else {
            hint->setText(QString::fromStdString(ea::validation::describe_multiplicity(text)));
            ea::gui::setThemedStyleSheet(hint, "color: @onSurfaceVariant; font-size: 11px;");
        }
    };
    explain(m_sourceMultCombo, m_sourceMultHint, type == ea::ConnectorType::Composition);
    explain(m_targetMultCombo, m_targetMultHint, false);
    if (m_saveBtn) m_saveBtn->setEnabled(valid || !hasEnds);
}

void EditConnectorDialog::onSave() {
    if (!m_conn) {
        reject();
        return;
    }
    if (m_saveBtn && !m_saveBtn->isEnabled()) return; // an invalid multiplicity (Enter in the name field)

    m_conn->SetName(m_nameCombo->currentText().trimmed().toStdString());
    m_conn->SetNotes(m_notesEdit->toPlainText().trimmed().toStdString());

    if (m_isMessage && m_messageSortCombo) {
        const auto sort = static_cast<ea::sequence::MessageSort>(m_messageSortCombo->currentData().toInt());
        ea::sequence::set_message_sort(*m_conn, sort);
    } else {
        if (m_typeCombo) {
            const auto newType = ea::connector_type_from_string(m_typeCombo->currentText().toStdString());
            if (newType != ea::ConnectorType::Unknown) m_conn->SetType(newType);
        }
        if (m_stereotypeCombo) m_conn->SetStereotype(m_stereotypeCombo->currentText().trimmed().toStdString());
        if (m_directionCombo) m_conn->SetDirection(m_directionCombo->currentText().toStdString());
        if (m_sourceRoleEdit) m_conn->SetClientRole(m_sourceRoleEdit->text().trimmed().toStdString());
        if (m_sourceMultCombo) m_conn->SetClientMultiplicity(m_sourceMultCombo->currentText().trimmed().toStdString());
        if (m_targetRoleEdit) m_conn->SetSupplierRole(m_targetRoleEdit->text().trimmed().toStdString());
        if (m_targetMultCombo) m_conn->SetSupplierMultiplicity(m_targetMultCombo->currentText().trimmed().toStdString());
    }

    m_repo.SaveConnector(*m_conn);
    m_modified = true;
    accept();
}
